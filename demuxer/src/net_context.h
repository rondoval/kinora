/* SPDX-License-Identifier: LGPL-2.1-or-later */
/*
 * net_context.h - what a network process of demuxer.library has of its own: its
 * bsdsocket.library base and its errno.
 *
 * A shared library has one copy of its globals, and a bsdsocket.library base belongs to
 * the process that opened it.  So this header comes first in the network process's
 * file and in every file of libcurl (gcc -include, demuxer/CMakeLists.txt):
 * bsdsocket.library's inline calls find their base, and errno its place, through the
 * calling process's tc_UserData, never through a global.  The process points
 * tc_UserData at its context before its first socket call (demuxer_net_process.c).
 * Only code that runs in a network process may include it: anywhere else errno would
 * be read through the calling task's tc_UserData, which is not a context.
 *
 * AmiSSL's bases stay the library's globals: one AmiSSL base the network processes
 * share, each having called InitAmiSSL() with its own socket base and errno, as
 * AmiSSL's SDK asks.
 */
#ifndef DEMUXER_NET_CONTEXT_H
#define DEMUXER_NET_CONTEXT_H

#include <errno.h>
#include <exec/types.h>
#include <exec/execbase.h>

/* What a network process keeps of its own; its tc_UserData points here */
struct net_context
{
	struct Library *socket_base; /* its bsdsocket.library base */
	LONG error;                  /* its errno: bsdsocket.library's (SBTC_ERRNOLONGPTR), AmiSSL's and curl's */
};

extern struct ExecBase *SysBase;

/**
 * net_context() - The calling network process's context.
 *
 * Return: the context its tc_UserData points to.
 */
static inline struct net_context *net_context(void)
{
	return (struct net_context *)SysBase->ThisTask->tc_UserData;
}

#undef errno
#define errno (net_context()->error)
#define BSDSOCKET_BASE_NAME (net_context()->socket_base)

#endif /* DEMUXER_NET_CONTEXT_H */
