/* SPDX-License-Identifier: LGPL-2.1-or-later */
/*
 * demuxer_net.h - resources opened by URL: the bytes of HTTP and HTTPS resources, fetched by a
 * network process of the library's own and handed to FFmpeg through a ring each.
 *
 * Two tasks work on this, and each file belongs to one of them:
 *
 *   the reader, the task that called DMX_OpenTagList(), DMX_ReadPacket() or DMX_Seek()
 *     demuxer_net.c           opens and closes, reads from the ring, moves
 *   the network process
 *     demuxer_net_process.c   its start and end, its libraries, its loop
 *     demuxer_net_transfer.c  a channel's requests: sending, ending, trying again
 *     demuxer_net_answer.c    what a server sends back: the headers, and the body into the ring
 *     demuxer_net_shims.c     what libcurl wants that libnix and AmiSSL 6.1 do not have
 *   either one, with the channel's lock held
 *     demuxer_net_channel.c   a channel: its state, its ring, a radio's titles
 *
 * The process owns the network: its bsdsocket.library base (net_context.h), its part of
 * AmiSSL, its curl handles.  The reader never calls any of them.  The two meet only in the
 * structures below.
 *
 * Terms
 *
 * - Resource: what one address names: a film, a playlist, one segment of an HLS film.  (HLS
 *   cuts a film into files of a few seconds, the segments, and lists them in a playlist.)
 * - Channel (struct net_channel): one resource being read: the bytes on their way, and what
 *   the server said about them.
 * - Session (struct net_session): one network process and the channels it serves, all of one
 *   source (DMX_OpenTagList()): the address opened, the playlists followed on the way to it, and
 *   what FFmpeg's hls demuxer opens.  They share the process's open connections, so an HLS
 *   film's next segment needs no new process, name lookup or TLS handshake.
 * - Transfer: one HTTP request and its answer.  A channel has one at a time; a move to a far
 *   place, or a broken connection, starts another.
 * - Range request: an HTTP request for a resource's bytes from an offset on.  A server that
 *   does not support them sends the whole resource, which can only be read forwards.
 * - Generation: a count of the moves that needed a new transfer.  Bytes that still come in
 *   for an older generation are from the place the reader left: the process drops them.
 * - Ring: a channel's buffer of NET_RING_SIZE bytes.  The process adds at the end, the reader
 *   takes from the start, and both go on at the buffer's first byte after its last.  The reader
 *   waits while the ring is empty; the process stops the transfer (curl's pause) while it is
 *   full.
 * - Break signals: the signals the library's caller chose to cut a wait short
 *   (DMXA_BreakSignals), as a player does when the user presses Stop.
 * - ICY: what internet radios speak (SHOUTcast, Icecast): HTTP with the titles of the songs
 *   mixed into the sound.  The process takes them out (parsers/icy.c).
 *
 * Locks
 *
 * A channel's lock guards what the reader and the process share; a session's lock guards its
 * list of new channels.  Nothing takes both at once, and no task sleeps with either held:
 * net_wait() lets go of the channel's lock while it waits.
 *
 * The end
 *
 * net_close() only marks a channel closed and returns; the process frees it.  The source closes
 * its channels, then the session (net_session_close()), and the process frees that and ends.  It
 * keeps the library open until then, so the library is never expunged under it.
 */
#ifndef DEMUXER_NET_H
#define DEMUXER_NET_H

#include <stdint.h>
#include <exec/types.h>
#include <exec/semaphores.h>
#include <dos/dosextens.h>

#include "icy.h"

#define NET_RING_SIZE (1024u * 1024u)       /* the bytes on their way from the server to FFmpeg */
#define NET_RESUME_ROOM (256u * 1024u)      /* a paused transfer goes on once the ring has this much room */
#define NET_READ_THROUGH (512u * 1024u)     /* a move forward up to this far past the ring's bytes is read through */
#define NET_PEEK_MOST (NET_RING_SIZE / 2)   /* the most net_peek() waits for: the process pauses a transfer only when
                                               the ring has no room for curl's next piece, so it fills this far */
#define NET_SIZE_UNKNOWN (-1)               /* net_channel.size: the server did not say */
#define NET_DETAIL_NOMEM 1                  /* net_channel.detail: no memory (DMXERR_NOMEM, not DMXERR_NETWORK) */
#define NET_TITLES_AHEAD 16                 /* ICY titles taken ahead of the reader's place, waiting for it */
#define NET_LOCATION_SIZE 1024              /* net_channel.location, with its NUL */
#define NET_TYPE_SIZE 64                    /* net_channel.mime_type, with its NUL */
#define NET_TEXT_SIZE 128                   /* net_connection's server and encryption, with their NULs */
#define NET_ADDRESS_SIZE 48                 /* net_connection.address, with its NUL */
#define NET_PROTOCOL_SIZE 16                /* net_connection.protocol, with its NUL */

/* Where a channel's present transfer stands, as the reader sees it */
enum net_state
{
	NET_STARTING, /* the request is on its way: no answer yet */
	NET_BODY,     /* the server answered: its body comes into the ring */
	NET_ENDED,    /* the body came whole: what the ring holds is the end */
	NET_FAILED,   /* the transfer failed for good: net_channel.detail says why */
};

/* How a session's channels are opened and read (DMX_OpenTagList()'s tags) */
struct net_options
{
	CONST_STRPTR user_agent; /* the User-Agent, NULL for the library's own */
	ULONG break_signals;     /* the waiting task's signals that end a wait */
	BOOL trust_all;          /* take a certificate that does not verify */
};

/* A part of a resource, from the byte at offset up to the one before end (HLS's byte ranges) */
struct net_range
{
	int64_t offset; /* the first byte */
	int64_t end;    /* the byte after the last, NET_SIZE_UNKNOWN for the resource's end */
};

struct net_channel;
struct net_transfer; /* demuxer_net_transfer.h */

/* An ICY title the network process took, waiting for the reader to get to the sound it names */
struct net_title
{
	int64_t at;                /* the resource's offset of the first sound byte it names */
	char text[ICY_TITLE_SIZE]; /* the title, UTF-8 */
};

/* How a channel reached its server, as the last answer says */
struct net_connection
{
	char server[NET_TEXT_SIZE];         /* the server's name, and a port the address names; no user or password */
	char address[NET_ADDRESS_SIZE];     /* its IP address */
	char protocol[NET_PROTOCOL_SIZE];   /* "HTTP/1.1", "HTTP/1.0", "ICY" */
	char encryption[NET_TEXT_SIZE];     /* TLS's version and cipher, empty for plain HTTP */
};

struct net_session;

/* The network process's start message: its session */
struct net_start
{
	struct Message message;         /* to the process's pr_MsgPort, never replied */
	struct net_session *session;    /* the session */
};

/* A network process and the channels it serves: one DMXSource's */
struct net_session
{
	/* Read-only after net_session_open() */
	ULONG break_signals;            /* the reader's signals that end a wait */
	BOOL trust_all;                 /* certificates are not checked */

	struct SignalSemaphore lock;    /* guards joining and closed */
	struct Process *process;        /* the network process */
	struct Library *library;        /* demuxer.library, opened for the process, which closes it last */
	struct net_start start_message; /* how the process learns its session */
	struct net_channel *joining;    /* channels opened and not yet taken up by the process, by net_channel.next */
	BOOL closed;                    /* the source is done with it, its channels closed before: the process ends */
	char user_agent[];              /* the User-Agent; read-only too, last as its length varies */
};

/* A channel: one resource opened by URL, shared by its network process and the task that reads it */
struct net_channel
{
	struct SignalSemaphore lock; /* guards every field from the reader's requests on */

	/* Read-only after the open, as is url at the end */
	struct net_session *session; /* the process that serves it, with the session's other channels */
	int64_t range_end;           /* the byte after the part asked for, NET_SIZE_UNKNOWN for the resource's end */

	/* The process's own, under no lock, once it has taken the channel from the session's list */
	struct net_channel *next;      /* on the session's list (under the session's lock), then on the process's */
	struct net_transfer *transfer; /* its downloads; NULL before they are set up, or when that failed */

	/* The reader's requests: the process looks at them when signalled (NET_COMMAND_SIGNAL) */
	BOOL closed;       /* the reader is done with it: the process frees it */
	BOOL start_asked;  /* start a transfer from position, for generation: the first, or one after a move */
	BOOL resume_asked; /* the ring has room again: the paused transfer goes on */

	/* The reader waiting, NULL for none: the process signals it when the state or the ring changes */
	struct Task *waiter; /* the waiting task */
	BYTE waiter_signal;  /* the signal it waits on */

	/* The ring: the resource's bytes from position on, put in by the process, taken out by the reader */
	UBYTE *ring;         /* NET_RING_SIZE bytes */
	ULONG ring_start;    /* the index of position's byte */
	ULONG ring_filled;   /* the bytes held */
	int64_t position;    /* the resource's offset of the next byte the reader takes */
	ULONG generation;    /* counted up by every move that restarts: the transfer made for it writes, older ones do not */
	BOOL paused;         /* the process stopped the transfer for want of room */

	/* The server's answer to the present generation's transfer */
	enum net_state state;             /* how far the transfer is */
	LONG detail;                      /* NET_FAILED: a DMXNE_*, the HTTP status, or NET_DETAIL_NOMEM */
	LONG http_status;                 /* the last answer's status, 0 before one came */
	int64_t size;                     /* the resource's bytes, NET_SIZE_UNKNOWN when the server did not say */
	BOOL seekable;                    /* the server answers range requests (206) */
	BOOL radio;                       /* the server speaks ICY (Icecast, SHOUTcast): an end is taken up as a break is */
	char location[NET_LOCATION_SIZE]; /* the address that answered, redirects followed; empty before an answer */
	char mime_type[NET_TYPE_SIZE];    /* the answer's Content-Type, empty for none */
	struct net_connection connection; /* how the server was reached */

	/* ICY: the station and its titles, each title the reader's once it reaches the sound it names */
	char station[ICY_NAME_SIZE];                     /* the station's name, UTF-8, empty for none */
	char title[ICY_TITLE_SIZE];                      /* the title at the reader's place, UTF-8, empty for none */
	ULONG title_changes;                             /* how often it changed */
	struct net_title titles_ahead[NET_TITLES_AHEAD]; /* the titles of the sound ahead of the reader's place, in order */
	ULONG titles_ahead_count;                        /* how many */

	char url[]; /* the address; last as its length varies */
};

/* The reader's side (demuxer_net.c) */
LONG net_session_open(struct net_session **opened, const struct net_options *options);
void net_session_close(struct net_session *session);
LONG net_open(struct net_channel **opened, struct net_session *session, CONST_STRPTR url, const struct net_range *range,
              LONG *detail);
void net_close(struct net_channel *net);
LONG net_read(struct net_channel *net, APTR buffer, LONG length);
LONG net_seek(struct net_channel *net, int64_t position);
int64_t net_size(struct net_channel *net);
BOOL net_seekable(struct net_channel *net);
LONG net_detail(struct net_channel *net);
ULONG net_title_at(struct net_channel *net, int64_t position, char *station, char *title);
LONG net_peek(struct net_channel *net, APTR buffer, ULONG length);
void net_answer(struct net_channel *net, char *location, char *mime_type);
void net_connection_get(struct net_channel *net, struct net_connection *connection);

/* The process (demuxer_net_process.c), both called outside it: its start by the reader, its part of the library's init */
#define NET_COMMAND_SIGNAL SIGBREAKF_CTRL_F /* the reader has a request for the process */
#define NET_BREAK_SIGNAL SIGBREAKF_CTRL_C   /* the process's socket base's break mask: ends a name lookup on quit */

BOOL net_process_start(struct net_session *session);
void net_library_open(void);

/* A channel (demuxer_net_channel.c), for both sides; from channel_wake() on with its lock held */
struct net_channel *channel_make(struct net_session *session, CONST_STRPTR url, const struct net_range *range);
void channel_free(struct net_channel *net);
void channel_wake(struct net_channel *net);
void channel_end(struct net_channel *net);
void channel_fail(struct net_channel *net, LONG detail);
int64_t ring_end(const struct net_channel *net);
BOOL ring_whole(const struct net_channel *net);
void ring_put(struct net_channel *net, const char *data, ULONG length);
ULONG ring_copy(const struct net_channel *net, UBYTE *buffer, ULONG length);
ULONG ring_take(struct net_channel *net, UBYTE *buffer, ULONG length);
void titles_put(struct net_channel *net, const char *title);
void titles_reach(struct net_channel *net, int64_t position);

#endif /* DEMUXER_NET_H */
