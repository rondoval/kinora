/* SPDX-License-Identifier: LGPL-2.1-or-later */
/*
 * demuxer_net.c - resources opened by URL, the reader's side: open, read, move, close.
 * demuxer_net.h has the terms and the rules for the locks.
 *
 * The reader is the task that called the library.  It takes the bytes the network process has
 * put into a channel's ring, or sleeps until there are some (net_wait()).  Every call here is
 * made inside FFmpeg's lock (ffmpeg/amiga_library.h), which lets one task in at a time: a
 * channel never has two readers waiting.
 */
#include <string.h>
#include <exec/memory.h>
#include <proto/exec.h>
#include <libraries/demuxer.h>

#include "demuxer_net.h"

/* The User-Agent header, the program's name as servers see and log it, when the caller gives none */
#define USER_AGENT_DEFAULT "demuxer.library/" KINORA_VERSION_TEXT

/*
 * A condition net_wait() waits for: TRUE when the reader can go on.  Called with the channel's lock held; @wanted is
 * the bytes a read or a peek needs, unused by a condition that is not about bytes.
 */
typedef BOOL (*net_ready)(const struct net_channel *net, ULONG wanted);

/* How net_seek() reaches a position, the cheapest first */
enum seek_way
{
	SEEK_IN_RING,      /* its bytes are in the ring already: those before it are dropped */
	SEEK_READ_THROUGH, /* a little past the ring: the running transfer gets there soon, its bytes dropped until then */
	SEEK_RESTART,      /* anywhere else: a new transfer, by a range request */
	SEEK_REFUSED,      /* outside the resource, or the server does not support range requests */
};

/* ---- waiting for the process -------------------------------------------------------- */

/**
 * answered() - A condition for net_wait(): the server has answered, or the request has failed.
 * @net:    the channel, its lock held
 * @wanted: unused
 *
 * The answer is the headers, ahead of any byte of the body: size, type and whether the server supports range requests
 * are known from then on.
 *
 * Return: TRUE once either happened.
 */
static BOOL answered(const struct net_channel *net, ULONG wanted)
{
	(void)wanted;
	return net->state != NET_STARTING;
}

/**
 * readable() - A condition for net_wait(): there are bytes to take, or no more will come.
 * @net:    the channel, its lock held
 * @wanted: the bytes wanted, no more than the ring can hold
 *
 * A transfer that ended or failed may leave fewer than wanted: the caller looks at what it got.
 *
 * Return: TRUE with the bytes in the ring, or the transfer over.
 */
static BOOL readable(const struct net_channel *net, ULONG wanted)
{
	return net->ring_filled >= wanted || net->state == NET_ENDED || net->state == NET_FAILED;
}

/**
 * net_wait() - Sleep until a condition holds, or a break signal comes.
 * @net:    the channel, its lock held by the caller, once
 * @ready:  the condition
 * @wanted: the bytes wanted, for @ready
 *
 * The lock is held again on return, and let go only while the task sleeps: the process needs it to change anything.
 * The caller so acts on the very state @ready saw.
 *
 * No wake-up is lost between the check and Wait().  The process changes the channel and signals net_channel.waiter
 * under the same lock, so it does so after the waiter is set; and a signal that comes before Wait() stays set, and
 * Wait() returns at once.
 *
 * The signal is allocated for each wait, not once for the channel: a signal belongs to the task that allocated it, and
 * the next call may come from another task.  (SIGF_SINGLE, which needs no allocation, is what Exec's semaphores wait
 * on: sent to a task waiting for a lock, it would break the lock.)
 *
 * Return: 0 when @ready holds; DMXERR_BREAK on a break signal, which Wait() has cleared; DMXERR_NOMEM when the task has
 * no free signal.
 */
static LONG net_wait(struct net_channel *net, net_ready ready, ULONG wanted)
{
	if (ready(net, wanted))
		return 0; /* the usual case: the process is ahead of the reader */
	BYTE signal = AllocSignal(-1);
	if (signal < 0)
		return DMXERR_NOMEM;
	net->waiter = FindTask(NULL);
	net->waiter_signal = signal;
	ULONG break_signals = net->session->break_signals;
	LONG result = 0;
	while (result == 0 && !ready(net, wanted))
	{
		ReleaseSemaphore(&net->lock);
		if ((Wait((1UL << signal) | break_signals) & break_signals) != 0)
			result = DMXERR_BREAK;
		ObtainSemaphore(&net->lock);
	}
	net->waiter = NULL; /* first: the process must not send a signal that is free for other uses */
	FreeSignal(signal);
	return result;
}

/**
 * net_failure() - The DMXERR_* for a failed transfer.
 * @net: the channel, its state NET_FAILED, its lock held
 *
 * What exactly failed is in net_channel.detail, which the callers hand on.
 *
 * Return: DMXERR_NOMEM when the process ran out of memory, DMXERR_NETWORK for everything else.
 */
static LONG net_failure(const struct net_channel *net)
{
	return net->detail == NET_DETAIL_NOMEM ? DMXERR_NOMEM : DMXERR_NETWORK;
}

/* ---- opening and closing ------------------------------------------------------------ */

/**
 * opened_wait() - Wait for a new channel's server to answer.
 * @net:    the channel, on its session's list
 * @opened: gets the channel when the server answered
 * @detail: gets why, for DMXERR_NETWORK: a DMXNE_* or the HTTP status
 *
 * On any error, a break included, the channel is closed and @opened left alone.
 *
 * Return: 0, DMXERR_NOMEM, DMXERR_BREAK or DMXERR_NETWORK.
 */
static LONG opened_wait(struct net_channel *net, struct net_channel **opened, LONG *detail)
{
	ObtainSemaphore(&net->lock);
	LONG error = net_wait(net, answered, 0);
	if (error == 0 && net->state == NET_FAILED)
	{
		*detail = net->detail;
		error = net_failure(net);
	}
	ReleaseSemaphore(&net->lock);
	if (error != 0)
	{
		net_close(net);
		return error;
	}
	*opened = net;
	return 0;
}

/**
 * net_session_open() - Start a session: a network process, with no channel yet.
 * @opened:  gets the session
 * @options: what its channels have in common: the User-Agent, the break signals, whether any certificate is taken
 *
 * The process keeps running, and keeps its connections, until net_session_close(), also while no channel is open:
 * FFmpeg closes an HLS segment before it opens the next.
 *
 * Return: 0 or DMXERR_NOMEM.  A process that finds no TCP/IP stack or no AmiSSL still starts; the channels opened on it
 * then fail, with the reason.
 */
LONG net_session_open(struct net_session **opened, const struct net_options *options)
{
	CONST_STRPTR user_agent = options->user_agent != NULL ? options->user_agent : (CONST_STRPTR)USER_AGENT_DEFAULT;
	ULONG user_agent_size = (ULONG)strlen((const char *)user_agent) + 1;
	struct net_session *session = AllocVec(sizeof(*session) + user_agent_size, MEMF_PUBLIC | MEMF_CLEAR);
	if (session == NULL)
		return DMXERR_NOMEM;
	InitSemaphore(&session->lock);
	session->break_signals = options->break_signals;
	session->trust_all = options->trust_all;
	CopyMem(user_agent, session->user_agent, user_agent_size); /* the process reads it after the caller's is gone */
	if (!net_process_start(session))
	{
		FreeVec(session);
		return DMXERR_NOMEM;
	}
	*opened = session;
	return 0;
}

/**
 * net_session_close() - Close a session, its channels closed before it.
 * @session: the session, not to be used after
 *
 * Returns at once: the process frees the channels and the session, and ends.  NET_BREAK_SIGNAL cuts short a call into
 * the TCP/IP stack, so that the process does not stay for a name lookup nobody waits for.
 */
void net_session_close(struct net_session *session)
{
	ObtainSemaphore(&session->lock);
	session->closed = TRUE;
	Signal(&session->process->pr_Task, NET_COMMAND_SIGNAL | NET_BREAK_SIGNAL); /* with the lock: it is freed after */
	ReleaseSemaphore(&session->lock);
}

/**
 * net_open() - Open a resource, and wait for the server's answer.
 * @opened:  gets the channel, NULL on an error
 * @session: the session, not closed
 * @url:     the address, http:// or https://
 * @range:   the part of the resource wanted
 * @detail:  gets why, for DMXERR_NETWORK: a DMXNE_* or the HTTP status
 *
 * Return: 0, DMXERR_NOMEM, DMXERR_BREAK or DMXERR_NETWORK.
 */
LONG net_open(struct net_channel **opened, struct net_session *session, CONST_STRPTR url, const struct net_range *range,
              LONG *detail)
{
	*opened = NULL;
	*detail = 0;
	struct net_channel *net = channel_make(session, url, range);
	if (net == NULL)
		return DMXERR_NOMEM;
	/* The process finds the channel on the list when the signal wakes it, and starts its transfer */
	ObtainSemaphore(&session->lock);
	net->next = session->joining;
	session->joining = net;
	Signal(&session->process->pr_Task, NET_COMMAND_SIGNAL);
	ReleaseSemaphore(&session->lock);
	return opened_wait(net, opened, detail);
}

/**
 * net_close() - Close a channel.
 * @net: the channel, not to be used after
 *
 * Returns at once: the channel is only marked, and the process frees it, as it may be using it for a transfer now.
 */
void net_close(struct net_channel *net)
{
	struct Process *process = net->session->process; /* read now: the channel may be gone once it is marked */
	ObtainSemaphore(&net->lock);
	net->closed = TRUE;
	ReleaseSemaphore(&net->lock);
	Signal(&process->pr_Task, NET_COMMAND_SIGNAL);
}

/* ---- reading ------------------------------------------------------------------------ */

/**
 * ring_resume() - Ask the process to go on with a paused transfer, once there is room enough.
 * @net: the channel, its lock held
 *
 * The process pauses a transfer when the ring has no room for the next piece, at most 64 KB.  Going on as soon as one
 * fits would pause it again after that piece, with a task switch each way, so the reader waits for NET_RESUME_ROOM.
 */
static void ring_resume(struct net_channel *net)
{
	if (!net->paused || NET_RING_SIZE - net->ring_filled < NET_RESUME_ROOM)
		return;
	net->paused = FALSE;
	net->resume_asked = TRUE;
	Signal(&net->session->process->pr_Task, NET_COMMAND_SIGNAL);
}

/**
 * net_read() - Read the resource's next bytes.
 * @net:    the channel
 * @buffer: where they go, NULL to drop them
 * @length: how many at most
 *
 * Waits only when there are none, and then gives what there is: FFmpeg calls again for the rest.  Bytes that came before
 * a failure are given out first; the error follows when the ring is empty.
 *
 * Return: how many bytes, 1 or more; 0 at the resource's end; or DMXERR_BREAK, DMXERR_NETWORK or DMXERR_NOMEM.
 */
LONG net_read(struct net_channel *net, APTR buffer, LONG length)
{
	ObtainSemaphore(&net->lock);
	LONG got = net_wait(net, readable, 1);
	if (got == 0)
	{
		got = (LONG)ring_take(net, buffer, (ULONG)length);
		if (got == 0 && net->state == NET_FAILED)
			got = net_failure(net);
		ring_resume(net);
	}
	ReleaseSemaphore(&net->lock);
	return got;
}

/**
 * net_peek() - Look at the resource's first bytes without taking them.
 * @net:    the channel, nothing read from it yet
 * @buffer: where the copy goes
 * @length: how many at most, no more than NET_PEEK_MOST
 *
 * The library tells a playlist from a film by them; the film is then read from its first byte all the same.
 *
 * Waits for all @length bytes, unless the resource is shorter.  A longer peek could wait for good: the process pauses
 * the transfer when the ring is nearly full, and only a reader that takes bytes has it go on.
 *
 * Return: how many bytes, fewer than @length for a shorter resource; or DMXERR_BREAK, DMXERR_NETWORK or DMXERR_NOMEM.
 */
LONG net_peek(struct net_channel *net, APTR buffer, ULONG length)
{
	ObtainSemaphore(&net->lock);
	LONG result = net_wait(net, readable, length);
	if (result == 0)
	{
		result = (LONG)ring_copy(net, buffer, length);
		if (result == 0 && net->state == NET_FAILED)
			result = net_failure(net);
	}
	ReleaseSemaphore(&net->lock);
	return result;
}

/* ---- moving ------------------------------------------------------------------------- */

/**
 * read_through() - Move forwards by reading bytes and dropping them.
 * @net:   the channel, its lock not held
 * @count: how many
 *
 * Return: 0, DMXERR_SEEK when the resource ends before the place, or net_read()'s error.
 */
static LONG read_through(struct net_channel *net, int64_t count)
{
	while (count > 0)
	{
		LONG got = net_read(net, NULL, count < NET_RING_SIZE ? (LONG)count : (LONG)NET_RING_SIZE);
		if (got <= 0)
			return got == 0 ? DMXERR_SEEK : got;
		count -= got;
	}
	return 0;
}

/**
 * restart() - Ask the process for a new transfer from a position.
 * @net:      the channel, its lock held
 * @position: where it starts
 *
 * Does not wait: the channel is NET_STARTING again, and the next read waits for the bytes.  The new generation has the
 * process drop what the old transfer still brings until it is stopped.
 */
static void restart(struct net_channel *net, int64_t position)
{
	net->generation++;
	net->position = position;
	net->ring_start = 0;
	net->ring_filled = 0;
	net->paused = FALSE;
	net->resume_asked = FALSE;
	net->start_asked = TRUE;
	net->state = NET_STARTING;
	Signal(&net->session->process->pr_Task, NET_COMMAND_SIGNAL);
}

/**
 * seek_way() - Choose how to reach a position.
 * @net:      the channel, its lock held
 * @position: the position, from the resource's start
 *
 * A move backwards always needs a new transfer: the ring does not keep what was read.
 *
 * Return: the way.
 */
static enum seek_way seek_way(const struct net_channel *net, int64_t position)
{
	int64_t ahead = position - net->position;
	if (ahead >= 0 && ahead <= (int64_t)net->ring_filled)
		return SEEK_IN_RING;
	if (position < 0 || (net->size != NET_SIZE_UNKNOWN && position > net->size))
		return SEEK_REFUSED;
	if (ahead > 0 && ahead <= (int64_t)net->ring_filled + NET_READ_THROUGH && net->state == NET_BODY)
		return SEEK_READ_THROUGH; /* sooner there than a new request, which takes a round trip to the server */
	return net->seekable ? SEEK_RESTART : SEEK_REFUSED;
}

/**
 * net_seek() - Move to a position.
 * @net:      the channel
 * @position: the position, from the resource's start
 *
 * Waits only to read through (seek_way()).  After a restart a failure of the new transfer shows in the next read, not
 * here.
 *
 * Return: 0, DMXERR_SEEK where the channel cannot go, or read_through()'s error.
 */
LONG net_seek(struct net_channel *net, int64_t position)
{
	ObtainSemaphore(&net->lock);
	int64_t ahead = position - net->position;
	enum seek_way way = seek_way(net, position);
	if (way == SEEK_IN_RING)
		ring_take(net, NULL, (ULONG)ahead);
	else if (way == SEEK_RESTART)
		restart(net, position);
	ring_resume(net);
	ReleaseSemaphore(&net->lock); /* before read_through(), which takes it for each piece */
	if (way == SEEK_REFUSED)
		return DMXERR_SEEK;
	return way == SEEK_READ_THROUGH ? read_through(net, ahead) : 0;
}

/* ---- what the server said ----------------------------------------------------------- */

/**
 * net_size() - The resource's size in bytes, as the server gave it.
 * @net: the channel
 *
 * Under the lock, as the 68k reads a 64-bit number in two halves and the process could change it in between.
 *
 * Return: the size, NET_SIZE_UNKNOWN when the server gave none, as for a live stream.
 */
int64_t net_size(struct net_channel *net)
{
	ObtainSemaphore(&net->lock);
	int64_t size = net->size;
	ReleaseSemaphore(&net->lock);
	return size;
}

/**
 * net_seekable() - Whether the server supports range requests, so that the reader can move anywhere.
 * @net: the channel
 *
 * Return: TRUE when it does.  Without, short moves forwards still work (seek_way()).
 */
BOOL net_seekable(struct net_channel *net)
{
	ObtainSemaphore(&net->lock);
	BOOL seekable = net->seekable;
	ReleaseSemaphore(&net->lock);
	return seekable;
}

/**
 * net_title_at() - A radio's name, and the title of the song at a place in its sound.
 * @net:      the channel
 * @position: the place: the offset of the packet the caller has just read
 * @station:  gets the station's name, ICY_NAME_SIZE bytes; empty for none
 * @title:    gets the song's title, ICY_TITLE_SIZE bytes; empty for none
 *
 * The process finds a title when it downloads the sound, up to the whole ring ahead of the reader: at 128 kbit/s more
 * than a minute early.  So each waits in net_channel.titles_ahead, with the offset of its sound, until the reader gets
 * there.
 *
 * Return: how often the title has changed so far; a new number tells the caller there is a new title.
 */
ULONG net_title_at(struct net_channel *net, int64_t position, char *station, char *title)
{
	ObtainSemaphore(&net->lock);
	titles_reach(net, position);
	strcpy(station, net->station);
	strcpy(title, net->title);
	ULONG changes = net->title_changes;
	ReleaseSemaphore(&net->lock);
	return changes;
}

/**
 * net_answer() - Where the server's answer came from, and of what type it is.
 * @net:       the channel, answered
 * @location:  gets the address, NET_LOCATION_SIZE bytes: the last one, when the server sent the request on to others
 * @mime_type: gets the Content-Type, such as "video/mp4", NET_TYPE_SIZE bytes; empty for none
 *
 * FFmpeg resolves a playlist's relative addresses against @location.
 */
void net_answer(struct net_channel *net, char *location, char *mime_type)
{
	ObtainSemaphore(&net->lock);
	strcpy(location, net->location);
	strcpy(mime_type, net->mime_type);
	ReleaseSemaphore(&net->lock);
}

/**
 * net_connection_get() - How the channel reached its server: the server's name and IP address, the protocol, and TLS's
 * version and cipher.
 * @net:        the channel, answered
 * @connection: gets a copy
 */
void net_connection_get(struct net_channel *net, struct net_connection *connection)
{
	ObtainSemaphore(&net->lock);
	*connection = net->connection;
	ReleaseSemaphore(&net->lock);
}

/**
 * net_detail() - Why the channel's transfer failed.
 * @net: the channel
 *
 * Return: a DMXNE_*, an HTTP status or NET_DETAIL_NOMEM; 0 when it has not failed.
 */
LONG net_detail(struct net_channel *net)
{
	ObtainSemaphore(&net->lock);
	LONG detail = net->state == NET_FAILED ? net->detail : 0;
	ReleaseSemaphore(&net->lock);
	return detail;
}
