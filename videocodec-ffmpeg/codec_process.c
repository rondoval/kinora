/* SPDX-License-Identifier: LGPL-2.1-or-later */
/*
 * codec_process.c - a session's process (docs/architecture.md, section 14.1): it takes the
 * client's packets in order, has FFmpeg decode them (codec_decoder.c), and gives them back.
 *
 * It is named after the client's task with " decoder" behind and runs one priority below
 * it.  A packet is read in place and goes back to the client once its bytes are used, so the
 * client is held to the decoder's pace.  It sleeps on WORK_SIGNAL, which every call that
 * gives it something to do sends.  Each step that calls FFmpeg holds FFmpeg's lock for that
 * step; FFmpeg calling exit() fails the session.
 */
#include <string.h>

#include <dos/dostags.h>
#include <proto/dos.h>
#include <proto/exec.h>

#include <amiga_library.h>

#include "codec_private.h"

#define PROCESS_STACK (128u << 10) /* FFmpeg's decoders and the parser */
#define PROCESS_SUFFIX " decoder"
#define PRIORITY_LEAST (-128)

/* What the process does next */
enum work
{
	WORK_NONE,   /* nothing: wait */
	WORK_QUIT,   /* the session closes */
	WORK_FLUSH,  /* flush FFmpeg before the next packet */
	WORK_PACKET, /* take a packet */
};

/**
 * work_next() - What to do next, and the packet when it is one.
 * @session: the session
 * @packet:  gets the packet taken from the queue with WORK_PACKET
 *
 * A failed session does nothing but wait for its close.  A flush comes before any packet:
 * the ones queued before it went back to the client already.
 *
 * Return: WORK_*.
 */
static enum work work_next(struct session *session, struct packet **packet)
{
	enum work work = WORK_NONE;
	ObtainSemaphore(&session->lock);
	if (session->quit)
		work = WORK_QUIT;
	else if (session->failed)
		work = WORK_NONE;
	else if (session->flush_pending)
	{
		session->flush_pending = FALSE;
		session->decode_generation = session->generation;
		work = WORK_FLUSH;
	}
	else if (session->queue.mlh_Head->mln_Succ != NULL)
	{
		*packet = packet_of_node(RemHead((struct List *)&session->queue));
		work = WORK_PACKET;
	}
	ReleaseSemaphore(&session->lock);
	return work;
}

/**
 * packet_take() - Take a packet: its pictures decoded, then the packet given back.
 * @session: the session
 * @packet:  the packet, out of the queue
 *
 * The packet is read in place and goes back to the client once its bytes are used: sent to
 * the decoder, or kept in the picture being built.  FFmpeg calling exit() fails the session
 * (VCERR_STREAM), and so does a lack of memory.
 */
static void packet_take(struct session *session, struct packet *packet)
{
	volatile LONG failure = VCERR_STREAM; /* set after setjmp(), read after a longjmp() */
	if (FFMPEG_ENTER())
		failure = decoder_take(session, &packet->pub) ? 0 : VCERR_NOMEM;
	ffmpeg_leave();
	ObtainSemaphore(&session->lock);
	packet_return(session, packet);
	if (failure != 0)
		session_fail(session, failure);
	ReleaseSemaphore(&session->lock);
}

/**
 * flush_take() - Flush FFmpeg after VCB_Flush(); the session fails when that does not work out.
 * @session: the session
 */
static void flush_take(struct session *session)
{
	volatile BOOL done = FALSE; /* set after setjmp(), read after a longjmp() */
	if (FFMPEG_ENTER())
		done = decoder_flush(session);
	ffmpeg_leave();
	if (!done)
	{
		ObtainSemaphore(&session->lock);
		session_fail(session, VCERR_NOMEM);
		ReleaseSemaphore(&session->lock);
	}
}

/**
 * process_run() - The process's work, until the session closes.
 * @session: the session
 */
static void process_run(struct session *session)
{
	for (;;)
	{
		struct packet *packet = NULL;
		enum work work = work_next(session, &packet);
		if (work == WORK_QUIT)
			return;
		if (work == WORK_FLUSH)
			flush_take(session);
		else if (work == WORK_PACKET)
			packet_take(session, packet);
		else
			Wait(WORK_SIGNAL);
	}
}

/**
 * process_main() - The process's entry: its session from its start message, its work, its end.
 *
 * It ends with Forbid() on, the closer signalled: the closer runs, and may let the library
 * go, only once the process is gone.
 */
static void process_main(void)
{
	struct Process *me = (struct Process *)FindTask(NULL);
	WaitPort(&me->pr_MsgPort);
	struct session *session = ((struct start_message *)GetMsg(&me->pr_MsgPort))->session;
	process_run(session);
	Forbid();
	session->process = NULL;
	Signal(session->closer, 1UL << session->closer_signal);
}

/**
 * name_make() - The process's name: the client's task's, PROCESS_SUFFIX behind.
 * @session: the session
 * @client:  the client's task
 */
static void name_make(struct session *session, const struct Task *client)
{
	const char *from = client->tc_Node.ln_Name != NULL ? client->tc_Node.ln_Name : BACKEND_NAME;
	ULONG room = sizeof(session->process_name) - sizeof(PROCESS_SUFFIX);
	ULONG length = 0;
	while (from[length] != 0 && length < room)
	{
		session->process_name[length] = from[length];
		length++;
	}
	memcpy(session->process_name + length, PROCESS_SUFFIX, sizeof(PROCESS_SUFFIX));
}

/**
 * process_start() - Start the session's process, one priority below the client's task.
 * @session: the session, its decoder open
 *
 * Return: 0, or VCERR_NOMEM.
 */
LONG process_start(struct session *session)
{
	struct Task *client = session->sig_task != NULL ? session->sig_task : FindTask(NULL);
	LONG priority = client->tc_Node.ln_Pri > PRIORITY_LEAST ? client->tc_Node.ln_Pri - 1 : PRIORITY_LEAST;
	name_make(session, client);
	session->start.message.mn_Node.ln_Type = NT_MESSAGE;
	session->start.message.mn_Length = sizeof(session->start);
	session->start.session = session;
	struct Process *process = CreateNewProcTags(NP_Entry, (ULONG)process_main, NP_Name, (ULONG)session->process_name,
	                                            NP_Priority, (ULONG)priority, NP_StackSize, PROCESS_STACK, TAG_DONE);
	if (process == NULL)
		return VCERR_NOMEM;
	session->process = process;
	PutMsg(&process->pr_MsgPort, &session->start.message);
	return 0;
}

/**
 * process_stop() - End the session's process and wait until it is gone.
 * @session: the session
 *
 * The process ends its step first: a decode under way, or a wait for a free frame, which the
 * quit ends.
 */
void process_stop(struct session *session)
{
	if (session->process == NULL)
		return;
	BYTE signal = AllocSignal(-1);
	session->closer = FindTask(NULL);
	session->closer_signal = signal >= 0 ? signal : SIGBREAKB_CTRL_E;
	ObtainSemaphore(&session->lock);
	session->quit = TRUE;
	ReleaseSemaphore(&session->lock);
	Signal(&session->process->pr_Task, WORK_SIGNAL);
	while (session->process != NULL)
		Wait(1UL << session->closer_signal);
	if (signal >= 0)
		FreeSignal(signal);
}
