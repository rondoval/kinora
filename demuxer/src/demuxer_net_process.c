/* SPDX-License-Identifier: LGPL-2.1-or-later */
/*
 * demuxer_net_process.c - the network process of a session (demuxer_net.h): its start, its
 * libraries, its loop and its end.  What it does for a channel, the download itself, is in
 * demuxer_net_transfer.c.
 *
 * Why a process of its own
 *
 * - A bsdsocket.library base works only in the task that opened it.
 * - AmiSSL, the TLS library, keeps part of its state per task.
 * - A name lookup does not return before the answer is there, which takes seconds when a
 *   server is out of reach.
 *
 * The loop (process_run())
 *
 * One process serves all the session's channels at once, so it never waits for a single one
 * of them.  curl's "multi" interface is made for that: the transfers are put on one multi
 * handle, curl_multi_perform() does what can be done on any of them without waiting, and
 * the process then sleeps until one of their sockets is ready, a curl time-out is due, or a
 * reader has a request.  That sleep is WaitSelect(), which waits for sockets and Exec
 * signals together.  The multi handle also keeps finished connections open for the next
 * transfer to the same server.
 *
 * What is whose
 *
 * A shared library has one copy of its global variables, but there may be several network
 * processes.  So what a process must have of its own, its socket base and its errno, is in a
 * struct net_context that its tc_UserData points to, and net_context.h, which the compiler
 * is told to read first in this file, has bsdsocket.library's calls and errno use it.
 * AmiSSL and curl's global state are shared: the first process opens them, the last one
 * closes them, and every process between registers its socket base and errno with AmiSSL.
 */
#include <stdio.h>
#include <devices/timer.h>
#include <dos/dostags.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/bsdsocket.h>
#include <proto/amisslmaster.h>
#include <proto/amissl.h>
#include <libraries/amisslmaster.h>
#include <libraries/amissl.h>
#include <amissl/amissl.h>
#include <libraries/demuxer.h>

#include "demuxer_net.h"
#include "demuxer_net_transfer.h"
#include "time_units.h"

#define PROCESS_STACK (64u * 1024u)       /* bytes: a TLS handshake and curl run on it */
#define PROCESS_SUFFIX " network"         /* added to the caller's task's name */
#define PROCESS_NAME_SIZE 64              /* the whole name, with its NUL */
#define SOCKET_LIBRARY "bsdsocket.library"
#define SOCKET_VERSION 4                  /* the first version with SocketBaseTags() and WaitSelect() */
#define AMISSL_MASTER "amisslmaster.library"
#define WAIT_MS_MOST 1000                 /* the longest sleep while curl has work: its manual allows a few seconds */

extern const char LibName[]; /* demuxer_lib.c: the library, held open by each process */

/* The library's one AmiSSL: curl's calls into it go through these bases, whichever process makes them */
struct Library *AmiSSLMasterBase;
struct Library *AmiSSLBase;
struct Library *AmiSSLExtBase;
static struct SignalSemaphore amissl_lock; /* guards the bases above, amissl_users, and curl's global start and stop */
static ULONG amissl_users;                 /* the network processes using AmiSSL and curl now */

/* One network process's own data, on its stack */
struct net_process
{
	struct net_session *session;   /* the session it serves */
	struct net_context context;    /* its socket base and errno; its tc_UserData points here */
	BOOL joined;                   /* it is counted in amissl_users */
	CURLM *multi;                  /* curl's multi handle: the transfers under way and the connections kept */
	LONG failure;                  /* 0, or why it could not start (DMXNE_*, NET_DETAIL_NOMEM): channels fail with it */
	struct net_channel *channels;  /* the channels it has taken up, by net_channel.next */
};

/**
 * net_library_open() - The network side's part of the library's start.
 */
void net_library_open(void)
{
	InitSemaphore(&amissl_lock);
}

/* ---- AmiSSL and curl, shared by the processes ---------------------------------------- */

/**
 * amissl_open() - Open AmiSSL for the library.
 * @context: the calling process's context, its socket base open
 *
 * AMISSL_V4xx asks for the OpenSSL 4 interface, which AmiSSL 6.1 was the first to have.
 *
 * Return: FALSE when AmiSSL is missing or older.
 */
static BOOL amissl_open(struct net_context *context)
{
	AmiSSLMasterBase = OpenLibrary((CONST_STRPTR)AMISSL_MASTER, AMISSLMASTER_MIN_VERSION);
	if (AmiSSLMasterBase == NULL)
		return FALSE;
	if (OpenAmiSSLTags(AMISSL_V4xx, AmiSSL_UsesOpenSSLStructs, FALSE, AmiSSL_GetAmiSSLBase, (ULONG)&AmiSSLBase,
	                   AmiSSL_GetAmiSSLExtBase, (ULONG)&AmiSSLExtBase, AmiSSL_SocketBase, (ULONG)context->socket_base,
	                   AmiSSL_ErrNoPtr, (ULONG)&context->error, TAG_DONE) == 0)
		return TRUE;
	CloseLibrary(AmiSSLMasterBase);
	AmiSSLMasterBase = AmiSSLBase = AmiSSLExtBase = NULL;
	return FALSE;
}

/**
 * amissl_close() - Close what amissl_open() opened.
 */
static void amissl_close(void)
{
	CloseAmiSSL();
	CloseLibrary(AmiSSLMasterBase);
	AmiSSLMasterBase = AmiSSLBase = AmiSSLExtBase = NULL;
}

/**
 * amissl_first() - Open AmiSSL and start curl, for the first process that needs them.
 * @context: the process's context, its socket base open
 *
 * In this order, for plain HTTP too: curl calls AmiSSL as soon as it starts, for random numbers.
 *
 * Return: 0, DMXNE_AMISSL, or NET_DETAIL_NOMEM when curl does not start.
 */
static LONG amissl_first(struct net_context *context)
{
	if (!amissl_open(context))
		return DMXNE_AMISSL;
	if (curl_global_init(CURL_GLOBAL_ALL) == CURLE_OK)
		return 0;
	amissl_close();
	return NET_DETAIL_NOMEM;
}

/**
 * amissl_join() - Have AmiSSL and curl ready for the calling process.
 * @context: the process's context, its socket base open
 *
 * The first process opens them for all; a later one registers its own socket base and errno with the open AmiSSL.
 *
 * Return: 0, DMXNE_AMISSL or NET_DETAIL_NOMEM.
 */
static LONG amissl_join(struct net_context *context)
{
	ObtainSemaphore(&amissl_lock);
	LONG detail = 0;
	if (amissl_users == 0)
		detail = amissl_first(context);
	else if (InitAmiSSL(AmiSSL_SocketBase, (ULONG)context->socket_base, AmiSSL_ErrNoPtr, (ULONG)&context->error,
	                    TAG_DONE) != 0)
		detail = DMXNE_AMISSL;
	if (detail == 0)
		amissl_users++;
	ReleaseSemaphore(&amissl_lock);
	return detail;
}

/**
 * amissl_leave() - Undo amissl_join(): the last process stops curl and closes AmiSSL.
 */
static void amissl_leave(void)
{
	ObtainSemaphore(&amissl_lock);
	if (--amissl_users == 0)
	{
		curl_global_cleanup();
		amissl_close();
	}
	else
		CleanupAmiSSL(TAG_DONE);
	ReleaseSemaphore(&amissl_lock);
}

/* ---- the loop ------------------------------------------------------------------------ */

/**
 * channels_join() - Take up the channels opened since the last look, and start their transfers.
 * @process: the process
 *
 * Return: FALSE when the session is closed.  Its channels were all closed before it, so those just taken up were the
 * last, and net_transfer_serve() finds every one closed.
 */
static BOOL channels_join(struct net_process *process)
{
	struct net_session *session = process->session;
	ObtainSemaphore(&session->lock);
	struct net_channel *joining = session->joining;
	session->joining = NULL;
	BOOL open = !session->closed;
	ReleaseSemaphore(&session->lock);
	while (joining != NULL)
	{
		struct net_channel *net = joining;
		joining = net->next;
		net->next = process->channels;
		process->channels = net;
		if (process->failure == 0)
			net_transfer_open(net, process->multi);
		else
			net_transfer_fail(net, process->failure);
	}
	return open;
}

/**
 * channels_serve() - Do what the readers asked for since the last look: new channels, moves, closes.
 * @process: the process
 *
 * Return: FALSE when the session is closed; every channel is freed then, and the process is to end.
 */
static BOOL channels_serve(struct net_process *process)
{
	BOOL open = channels_join(process);
	struct net_channel **link = &process->channels; /* what points to the channel looked at, to take it off the list */
	while (*link != NULL)
	{
		struct net_channel *net = *link;
		if (net_transfer_serve(net))
			link = &net->next;
		else
		{
			*link = net->next;
			net_transfer_close(net);
			channel_free(net);
		}
	}
	return open;
}

/**
 * process_wait() - Sleep until a socket is ready, a curl time-out is due, or a reader has a request.
 * @process: the process
 *
 * A request that came since channels_serve() looked is not missed: its signal is still set, and ends the wait at once.
 */
static void process_wait(struct net_process *process)
{
	fd_set readable, writable, failed;
	FD_ZERO(&readable);
	FD_ZERO(&writable);
	FD_ZERO(&failed);
	int highest = -1;     /* the highest socket curl waits for, -1 for none */
	long timeout_ms = -1; /* when curl wants to be called at the latest, -1 for no such time */
	if (process->multi != NULL)
	{
		curl_multi_fdset(process->multi, &readable, &writable, &failed, &highest);
		curl_multi_timeout(process->multi, &timeout_ms);
	}
	if (highest < 0 && timeout_ms < 0)
	{
		Wait(NET_COMMAND_SIGNAL); /* every transfer has ended, failed or is paused: only a reader changes that */
		return;
	}
	ULONG wait_ms = timeout_ms < 0 || timeout_ms > WAIT_MS_MOST ? WAIT_MS_MOST : (ULONG)timeout_ms;
	struct timeval timeout = {.tv_secs = wait_ms / MILLISECONDS_PER_SECOND,
	                          .tv_micro = wait_ms % MILLISECONDS_PER_SECOND * MICROSECONDS_PER_MILLISECOND};
	ULONG signals = NET_COMMAND_SIGNAL;
	WaitSelect(highest + 1, &readable, &writable, &failed, &timeout, &signals);
}

/**
 * process_run() - Serve the session's channels until it is closed.
 * @process: the process, set up, or not (net_process.failure)
 */
static void process_run(struct net_process *process)
{
	while (channels_serve(process))
	{
		if (process->multi != NULL)
		{
			int running = 0;
			curl_multi_perform(process->multi, &running); /* the bytes that came go into the rings from here */
			net_transfers_finish(process->multi);
		}
		process_wait(process);
	}
}

/* ---- start and end ------------------------------------------------------------------- */

/**
 * process_setup() - Open what the process needs: a socket base, AmiSSL, curl and its multi handle.
 * @process: the process, its tc_UserData pointing to its context already
 *
 * The socket base gets the address of the process's errno, and NET_BREAK_SIGNAL as the signal that ends a call that
 * waits, such as a name lookup.
 *
 * Return: 0; DMXNE_STACK without a TCP/IP stack; DMXNE_AMISSL; or NET_DETAIL_NOMEM.  process_teardown() closes what
 * was opened before the failure.
 */
static LONG process_setup(struct net_process *process)
{
	struct net_context *context = &process->context;
	context->socket_base = OpenLibrary((CONST_STRPTR)SOCKET_LIBRARY, SOCKET_VERSION);
	if (context->socket_base == NULL)
		return DMXNE_STACK;
	SocketBaseTags(SBTM_SETVAL(SBTC_ERRNOLONGPTR), (ULONG)&context->error, SBTM_SETVAL(SBTC_BREAKMASK),
	               NET_BREAK_SIGNAL, TAG_DONE);
	LONG detail = amissl_join(context);
	if (detail != 0)
		return detail;
	process->joined = TRUE;
	process->multi = curl_multi_init();
	return process->multi != NULL ? 0 : NET_DETAIL_NOMEM;
}

/**
 * process_teardown() - Close what process_setup() opened, as far as it got.
 * @process: the process, its channels freed
 */
static void process_teardown(struct net_process *process)
{
	if (process->multi != NULL)
		curl_multi_cleanup(process->multi); /* closes the connections kept */
	if (process->joined)
		amissl_leave();
	if (process->context.socket_base != NULL)
		CloseLibrary(process->context.socket_base);
}

/**
 * process_main() - The network process, from its first instruction to its last.
 *
 * It gets its session by a message, as CreateNewProc() cannot hand over a pointer.  The message is fetched before any
 * call of dos.library, which uses the same port for its own messages.
 *
 * A process that cannot be set up runs all the same, and fails each channel with the reason: so the reader learns it
 * the way it learns any other failure.
 *
 * The library's code must stay in memory until the process has left it, but the process has to close the library
 * itself.  Forbid() solves that: no other task, so no expunge, runs between CloseLibrary() and the process's end.
 */
static void process_main(void)
{
	struct Process *self = (struct Process *)FindTask(NULL);
	WaitPort(&self->pr_MsgPort);
	struct net_session *session = ((struct net_start *)GetMsg(&self->pr_MsgPort))->session;
	struct Library *library = session->library; /* read now: the session is freed first */
	struct net_process process = {.session = session};
	self->pr_Task.tc_UserData = &process.context; /* before the first use of errno or a socket call */
	process.failure = process_setup(&process);
	process_run(&process);
	process_teardown(&process);
	self->pr_Task.tc_UserData = NULL;
	FreeVec(session);
	Forbid();
	CloseLibrary(library);
}

/**
 * net_process_start() - Start a session's network process.
 * @session: the session, new
 *
 * Called by the reader.  The library is opened once more for the process, which closes it when it ends.  The process is
 * named after the reader's task, so that a task list shows whose it is.
 *
 * It gets the reader's priority, not a higher one.  A player reads at a lower priority than the task that shows its
 * pictures.  When a server sends as fast as the network carries, this process is busy without a break, mostly with
 * TLS decryption; at the priority of the task that shows pictures it would take turns with it, and pictures would be
 * late.
 *
 * Return: FALSE for no memory.
 */
BOOL net_process_start(struct net_session *session)
{
	const struct Task *caller = FindTask(NULL);
	const char *caller_name = caller->tc_Node.ln_Name != NULL ? caller->tc_Node.ln_Name : LibName;
	char name[PROCESS_NAME_SIZE];
	snprintf(name, sizeof(name), "%.*s" PROCESS_SUFFIX, (int)(sizeof(name) - sizeof(PROCESS_SUFFIX)), caller_name);
	session->library = OpenLibrary((CONST_STRPTR)LibName, 0);
	if (session->library == NULL)
		return FALSE;
	session->start_message.message.mn_Node.ln_Type = NT_MESSAGE;
	session->start_message.message.mn_Length = sizeof(session->start_message);
	session->start_message.session = session;
	session->process = CreateNewProcTags(NP_Entry, (ULONG)process_main, NP_Name, (ULONG)name, NP_Priority,
	                                     (ULONG)caller->tc_Node.ln_Pri, NP_StackSize, PROCESS_STACK, TAG_DONE);
	if (session->process == NULL)
	{
		CloseLibrary(session->library);
		return FALSE;
	}
	PutMsg(&session->process->pr_MsgPort, &session->start_message.message);
	return TRUE;
}
