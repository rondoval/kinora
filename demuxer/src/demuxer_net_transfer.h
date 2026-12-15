/* SPDX-License-Identifier: LGPL-2.1-or-later */
/*
 * demuxer_net_transfer.h - a channel's downloads, inside the network process: what its loop
 * (demuxer_net_process.c) calls for a channel, and what the requests (demuxer_net_transfer.c)
 * and their answers (demuxer_net_answer.c) share.  Apart from demuxer_net.h because it needs
 * curl's header.
 *
 * Every function here is called in the network process, with no lock held.
 */
#ifndef DEMUXER_NET_TRANSFER_H
#define DEMUXER_NET_TRANSFER_H

#include <exec/types.h>
#include <curl/curl.h>

#include "demuxer_net.h"
#include "icy.h"

/*
 * A channel's downloads, for its whole life; the requests are sent one after the other.  Used by the network process
 * alone, so under no lock.
 */
struct net_transfer
{
	struct net_channel *net;    /* the channel */
	CURLM *multi;               /* the process's multi handle */
	CURL *easy;                 /* the channel's easy handle */
	struct curl_slist *headers; /* the request's extra header lines (ICY_REQUEST), in curl's list */
	ULONG tries;                /* new requests for a broken connection since the last byte came */

	/* The present request */
	BOOL added;       /* it is on the multi handle */
	ULONG generation; /* the generation it was started for (net_channel.generation) */
	int64_t offset;   /* the resource's offset it asks from */

	/* Its answer (demuxer_net_answer.c) */
	BOOL answered;     /* the headers are complete, or a body without headers began */
	int64_t total;     /* the resource's size by its Content-Range, NET_SIZE_UNKNOWN without one */
	int64_t skip;      /* bytes still to drop: the server sends from the start, the reader is further on */
	struct icy icy;    /* the state of taking the titles out of the sound */
	ULONG titles_seen; /* icy.titles as of the last title handed on */
};

/* For the process's loop (demuxer_net_transfer.c) */
void net_transfer_open(struct net_channel *net, CURLM *multi);
void net_transfer_fail(struct net_channel *net, LONG detail);
BOOL net_transfer_serve(struct net_channel *net);
void net_transfers_finish(CURLM *multi);
void net_transfer_close(struct net_channel *net);

/* The answer to the present request (demuxer_net_answer.c): its start, and curl's callbacks for the headers and the body */
void answer_start(struct net_transfer *transfer);
size_t answer_header(char *data, size_t size, size_t count, void *user);
size_t answer_body(char *data, size_t size, size_t count, void *user);

#endif /* DEMUXER_NET_TRANSFER_H */
