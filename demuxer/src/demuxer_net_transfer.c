/* SPDX-License-Identifier: LGPL-2.1-or-later */
/*
 * demuxer_net_transfer.c - a channel's downloads: its requests, sent, ended and tried again.
 * What comes back, the headers and the body, is in demuxer_net_answer.c.  Both run in the
 * network process (demuxer_net_process.c) and use libcurl; demuxer_net.h has the terms.
 *
 * A channel has one struct net_transfer for its whole life, with one curl "easy" handle:
 * curl's name for a request's settings and state.  Each new request uses it again, so there
 * is never more than one under way for a channel.
 *
 * The way of a request
 *
 * 1. The reader asks for a transfer: by opening the channel, or by a move the ring cannot
 *    serve.  net_transfer_serve() sees it, and transfer_start() gives the handle to curl.
 * 2. curl_multi_perform(), in the process's loop, does the rest and calls back:
 *    answer_header() for each header line, then answer_body() for each piece of the body.
 * 3. When the headers end, answer_take() tells the reader what the server said, which ends
 *    the wait in net_open().
 * 4. answer_body() puts the body into the ring.  If there is no room for a piece, it tells curl
 *    to pause, and curl keeps the piece until the reader has made room (ring_resume()).
 * 5. When the transfer is over, net_transfers_finish() gets curl's result, and transfer_end()
 *    makes it the resource's end, a failure, or another try.
 *
 * Every request asks for a range, also the first ("bytes=0-", all of it), as the answer then
 * tells whether the server supports them.
 */
#include <stdio.h>
#include <exec/memory.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <libraries/demuxer.h>

#include "demuxer_net.h"
#include "demuxer_net_transfer.h"

#define CERTIFICATES "AmiSSL:Certs"     /* the authorities whose certificates are trusted, as AmiSSL installs them */
#define REDIRECTS_MOST 8L               /* followed in a row; one more is DMXNE_REDIRECTS */
#define CONNECT_SECONDS 10L             /* to look up the name, connect and agree on TLS; then DMXNE_TIMEOUT */
#define STALL_SECONDS 20L               /* without a byte, then DMXNE_TIMEOUT; a paused transfer does not count */
#define CURL_BUFFER (64L * 1024L)       /* curl's receive buffer: the largest piece answer_body() gets */
_Static_assert(CURL_BUFFER <= NET_RING_SIZE - NET_PEEK_MOST, "a paused ring holds what net_peek() may wait for");
#define TRIES_MOST 3u                   /* new requests in a row for a broken connection, with no byte in between */
#define RANGE_SIZE 48                   /* "N-M": two 64-bit numbers of 19 digits, the dash and the NUL */
#define ICY_REQUEST "Icy-MetaData: 1"   /* the request header that asks a radio for its titles */
/*
 * The ciphers offered, in order of preference.  ChaCha20-Poly1305 is first: on the 68k it is 1.5 times as fast as
 * AES-GCM, for which AmiSSL has no assembly code.  TLS 1.3 and the versions before it have a list each.
 */
#define TLS13_CIPHERS "TLS_CHACHA20_POLY1305_SHA256:TLS_AES_128_GCM_SHA256:TLS_AES_256_GCM_SHA384"
#define TLS12_CIPHERS                                                                                                  \
	"ECDHE-ECDSA-CHACHA20-POLY1305:ECDHE-RSA-CHACHA20-POLY1305:ECDHE-ECDSA-AES128-GCM-SHA256:"                         \
	"ECDHE-RSA-AES128-GCM-SHA256:ECDHE-ECDSA-AES256-GCM-SHA384:ECDHE-RSA-AES256-GCM-SHA384"

/* ---- starting and stopping ----------------------------------------------------------- */

/**
 * easy_make() - Make a channel's easy handle, with the settings all its requests share.
 * @transfer: the channel's downloads
 *
 * Return: FALSE for no memory; net_transfer_close() frees what was made.
 */
static BOOL easy_make(struct net_transfer *transfer)
{
	const struct net_channel *net = transfer->net;
	const struct net_session *session = net->session;
	CURL *easy = curl_easy_init();
	transfer->easy = easy;
	transfer->headers = curl_slist_append(NULL, ICY_REQUEST);
	if (easy == NULL || transfer->headers == NULL)
		return FALSE;
	/* The request */
	const char *url = net->url, *user_agent = session->user_agent; /* curl's macro checks types, and wants no arrays */
	curl_easy_setopt(easy, CURLOPT_URL, url);
	curl_easy_setopt(easy, CURLOPT_USERAGENT, user_agent);
	curl_easy_setopt(easy, CURLOPT_HTTPHEADER, transfer->headers);
	curl_easy_setopt(easy, CURLOPT_HTTPAUTH, (long)(CURLAUTH_BASIC | CURLAUTH_DIGEST)); /* a password in the address */
	curl_easy_setopt(easy, CURLOPT_PROTOCOLS_STR, "http,https");
	curl_easy_setopt(easy, CURLOPT_REDIR_PROTOCOLS_STR, "http,https");
	curl_easy_setopt(easy, CURLOPT_FOLLOWLOCATION, 1L);
	curl_easy_setopt(easy, CURLOPT_MAXREDIRS, REDIRECTS_MOST);
	/* The answer */
	curl_easy_setopt(easy, CURLOPT_PRIVATE, transfer); /* for net_transfers_finish() */
	curl_easy_setopt(easy, CURLOPT_HEADERFUNCTION, answer_header);
	curl_easy_setopt(easy, CURLOPT_HEADERDATA, transfer);
	curl_easy_setopt(easy, CURLOPT_WRITEFUNCTION, answer_body);
	curl_easy_setopt(easy, CURLOPT_WRITEDATA, transfer);
	curl_easy_setopt(easy, CURLOPT_BUFFERSIZE, CURL_BUFFER);
	curl_easy_setopt(easy, CURLOPT_FAILONERROR, 1L);    /* a status from 400 on ends the transfer */
	curl_easy_setopt(easy, CURLOPT_HTTP09_ALLOWED, 1L); /* SHOUTcast 1 */
	/* Time */
	curl_easy_setopt(easy, CURLOPT_CONNECTTIMEOUT, CONNECT_SECONDS);
	curl_easy_setopt(easy, CURLOPT_LOW_SPEED_LIMIT, 1L); /* bytes a second: fewer is a stall */
	curl_easy_setopt(easy, CURLOPT_LOW_SPEED_TIME, STALL_SECONDS);
	curl_easy_setopt(easy, CURLOPT_NOSIGNAL, 1L); /* no Unix signals for time-outs */
	/* TLS */
	curl_easy_setopt(easy, CURLOPT_CAPATH, CERTIFICATES);
	curl_easy_setopt(easy, CURLOPT_SSL_VERIFYPEER, session->trust_all ? 0L : 1L); /* signed by an authority trusted */
	curl_easy_setopt(easy, CURLOPT_SSL_VERIFYHOST, session->trust_all ? 0L : 2L); /* made out to this server */
	curl_easy_setopt(easy, CURLOPT_TLS13_CIPHERS, TLS13_CIPHERS);
	curl_easy_setopt(easy, CURLOPT_SSL_CIPHER_LIST, TLS12_CIPHERS);
	return TRUE;
}

/**
 * transfer_stop() - Take the present request from curl, finished or not.
 * @transfer: the channel's downloads
 *
 * curl closes the connection of an unfinished one: the rest of the body would still come on it.
 */
static void transfer_stop(struct net_transfer *transfer)
{
	if (transfer->added)
		curl_multi_remove_handle(transfer->multi, transfer->easy);
	transfer->added = FALSE;
}

/**
 * transfer_start() - Send a request, in place of the present one.
 * @transfer:   the channel's downloads
 * @offset:     the resource's offset to ask from
 * @generation: the generation it is for
 *
 * The range ends where the part the opener asked for ends, or is open ("bytes=N-").
 */
static void transfer_start(struct net_transfer *transfer, int64_t offset, ULONG generation)
{
	struct net_channel *net = transfer->net;
	transfer_stop(transfer);
	transfer->generation = generation;
	transfer->offset = offset;
	answer_start(transfer);
	char range[RANGE_SIZE];
	if (net->range_end == NET_SIZE_UNKNOWN)
		snprintf(range, sizeof(range), "%lld-", (long long)offset);
	else
		snprintf(range, sizeof(range), "%lld-%lld", (long long)offset, (long long)net->range_end - 1);
	curl_easy_setopt(transfer->easy, CURLOPT_RANGE, range); /* curl copies it */
	transfer->added = curl_multi_add_handle(transfer->multi, transfer->easy) == CURLM_OK;
	if (transfer->added)
		return;
	ObtainSemaphore(&net->lock);
	if (generation == net->generation)
		channel_fail(net, NET_DETAIL_NOMEM);
	ReleaseSemaphore(&net->lock);
}

/* ---- the end of a transfer ----------------------------------------------------------- */

/* The details for curl's results.  Any other result is a connection that broke: DMXNE_CLOSED. */
static const struct
{
	CURLcode result; /* curl's */
	LONG detail;     /* ours */
} details[] = {
    {CURLE_OUT_OF_MEMORY, NET_DETAIL_NOMEM},
    {CURLE_COULDNT_RESOLVE_HOST, DMXNE_HOST},
    {CURLE_COULDNT_CONNECT, DMXNE_CONNECT},
    {CURLE_OPERATION_TIMEDOUT, DMXNE_TIMEOUT},
    {CURLE_TOO_MANY_REDIRECTS, DMXNE_REDIRECTS},
    {CURLE_SSL_CONNECT_ERROR, DMXNE_TLS},
    {CURLE_PEER_FAILED_VERIFICATION, DMXNE_CERTIFICATE},
    {CURLE_UNSUPPORTED_PROTOCOL, DMXNE_PROTOCOL},
    {CURLE_URL_MALFORMAT, DMXNE_PROTOCOL},
    {CURLE_WEIRD_SERVER_REPLY, DMXNE_PROTOCOL},
};

/**
 * detail_of() - Why a transfer failed, for the reader.
 * @transfer: the transfer
 * @result:   curl's result, not CURLE_OK
 *
 * Return: the HTTP status when the server answered with an error, else a DMXNE_* or NET_DETAIL_NOMEM.
 */
static LONG detail_of(const struct net_transfer *transfer, CURLcode result)
{
	if (result == CURLE_HTTP_RETURNED_ERROR)
	{
		long http = 0;
		curl_easy_getinfo(transfer->easy, CURLINFO_RESPONSE_CODE, &http);
		return (LONG)http;
	}
	for (ULONG i = 0; i < sizeof(details) / sizeof(details[0]); i++)
		if (details[i].result == result)
			return details[i].detail;
	return DMXNE_CLOSED;
}

/**
 * connection_lost() - Whether a result means that the connection broke, or could not be made.
 * @result: curl's result
 *
 * Return: FALSE for a result that a new request would only bring again, such as an error from the server.
 */
static BOOL connection_lost(CURLcode result)
{
	switch (result)
	{
	case CURLE_PARTIAL_FILE: /* closed before the body's end */
	case CURLE_RECV_ERROR:
	case CURLE_SEND_ERROR:
	case CURLE_GOT_NOTHING:
	case CURLE_OPERATION_TIMEDOUT:
	case CURLE_COULDNT_RESOLVE_HOST: /* this and the next two: on a try after a break */
	case CURLE_COULDNT_CONNECT:
	case CURLE_SSL_CONNECT_ERROR:
		return TRUE;
	default:
		return FALSE;
	}
}

/**
 * worth_a_try() - Whether to send a new request for a transfer that is over.
 * @transfer: the transfer
 * @net:      its channel, the lock held
 * @result:   curl's result
 *
 * Yes for a connection lost in the body, if the server supports ranges, so that the body can go on where it broke, or
 * if the stream is live and just goes on.  Yes also for a radio that ends: servers close their listeners' connections
 * when they restart.
 *
 * Not for a request that got no answer, the opener's or a move's: the user is waiting for it, and had better hear
 * that the server cannot be reached.  But once a body has broken (net_transfer.tries), no answer is a reason to try
 * again: a server or a WLAN that went away takes a moment to come back.
 *
 * Return: TRUE to try, TRIES_MOST times in a row at most.
 */
static BOOL worth_a_try(const struct net_transfer *transfer, const struct net_channel *net, CURLcode result)
{
	BOOL begun = transfer->answered || transfer->tries > 0;
	if (!begun || transfer->tries == TRIES_MOST)
		return FALSE;
	BOOL live = !net->seekable && net->size == NET_SIZE_UNKNOWN;
	if (result == CURLE_OK)
		return net->radio && live;
	return connection_lost(result) && (net->seekable || live);
}

/**
 * result_tell() - Tell the reader how the transfer ended.
 * @transfer: the transfer
 * @net:      its channel, the lock held
 * @result:   curl's result
 */
static void result_tell(const struct net_transfer *transfer, struct net_channel *net, CURLcode result)
{
	if (result != CURLE_OK)
		channel_fail(net, detail_of(transfer, result));
	else if (transfer->answered)
		channel_end(net);
	else
		channel_fail(net, DMXNE_PROTOCOL); /* neither a 2xx nor a body: a redirect to nowhere */
}

/**
 * transfer_end() - A transfer is over: the resource's end, a failure, or a new request for the rest.
 * @transfer: the transfer, taken from curl
 * @result:   curl's result
 *
 * Nothing is done for a transfer the reader has moved away from, nor for one whose channel has failed already
 * (body_take()), which keeps its reason.
 *
 * A new request is sent after a second.  The process serves no other channel in that time; their rings last longer.
 * The reader notices nothing but a longer wait, if it empties the ring.
 */
static void transfer_end(struct net_transfer *transfer, CURLcode result)
{
	struct net_channel *net = transfer->net;
	BOOL again = FALSE;
	ObtainSemaphore(&net->lock);
	if (transfer->generation == net->generation && net->state != NET_FAILED)
	{
		if (ring_whole(net))
			result = CURLE_OK; /* it broke after the last byte */
		again = worth_a_try(transfer, net, result);
		if (!again)
			result_tell(transfer, net, result);
	}
	int64_t offset = net->seekable ? ring_end(net) : 0; /* a live stream is asked for as it was the first time */
	ReleaseSemaphore(&net->lock);
	if (!again)
		return;
	transfer->tries++;
	Delay(TICKS_PER_SECOND);
	transfer_start(transfer, offset, transfer->generation);
}

/* ---- for the process's loop ---------------------------------------------------------- */

/**
 * net_transfer_fail() - Fail a channel that gets no transfer.
 * @net:    the channel
 * @detail: why: a DMXNE_* or NET_DETAIL_NOMEM
 */
void net_transfer_fail(struct net_channel *net, LONG detail)
{
	ObtainSemaphore(&net->lock);
	channel_fail(net, detail);
	ReleaseSemaphore(&net->lock);
}

/**
 * net_transfer_open() - Get a new channel ready for its downloads.
 * @net:   the channel
 * @multi: the process's multi handle
 *
 * Sends nothing yet: the channel comes with net_channel.start_asked set, and net_transfer_serve() starts its first
 * transfer like any other.  Without memory the channel fails, and net_channel.transfer stays NULL.
 */
void net_transfer_open(struct net_channel *net, CURLM *multi)
{
	struct net_transfer *transfer = AllocVec(sizeof(*transfer), MEMF_ANY | MEMF_CLEAR);
	net->transfer = transfer;
	if (transfer != NULL)
	{
		transfer->net = net;
		transfer->multi = multi;
		if (easy_make(transfer))
			return;
		net_transfer_close(net);
	}
	net_transfer_fail(net, NET_DETAIL_NOMEM);
}

/**
 * net_transfer_serve() - Do what the reader asked for since the last look.
 * @net: the channel
 *
 * The requests are read under the lock and carried out without it.  curl_easy_pause() above all must not be called with
 * the lock held: it calls answer_body() with the bytes curl kept, and may decrypt more, while the reader would wait.
 *
 * A move to the end of the resource needs no transfer; a server would answer it with an error (416).
 *
 * Return: FALSE when the channel is closed: the caller frees it.
 */
BOOL net_transfer_serve(struct net_channel *net)
{
	struct net_transfer *transfer = net->transfer;
	ObtainSemaphore(&net->lock);
	BOOL closed = net->closed;
	BOOL start = net->start_asked && transfer != NULL;
	BOOL resume = net->resume_asked;
	BOOL whole = start && ring_whole(net);
	int64_t position = net->position;
	ULONG generation = net->generation;
	net->start_asked = FALSE;
	net->resume_asked = FALSE;
	if (whole)
		channel_end(net);
	ReleaseSemaphore(&net->lock);
	if (closed)
		return FALSE;
	if (start)
		transfer->tries = 0;
	if (whole)
		transfer_stop(transfer);
	else if (start)
		transfer_start(transfer, position, generation);
	else if (resume && transfer->added)
		curl_easy_pause(transfer->easy, CURLPAUSE_CONT);
	return TRUE;
}

/**
 * net_transfers_finish() - Deal with the transfers curl has finished.
 * @multi: the process's multi handle
 */
void net_transfers_finish(CURLM *multi)
{
	int left = 0; /* the messages still waiting: curl wants to tell, the loop does not need it */
	CURLMsg *message;
	while ((message = curl_multi_info_read(multi, &left)) != NULL)
	{
		struct net_transfer *transfer = NULL;
		CURLcode result = message->data.result; /* read now: the message is not valid after transfer_stop() */
		curl_easy_getinfo(message->easy_handle, CURLINFO_PRIVATE, (char **)&transfer);
		transfer_stop(transfer);
		transfer_end(transfer, result);
	}
}

/**
 * net_transfer_close() - Stop a channel's transfer and free what its downloads needed.
 * @net: the channel, which the caller still has to free
 */
void net_transfer_close(struct net_channel *net)
{
	struct net_transfer *transfer = net->transfer;
	if (transfer == NULL)
		return;
	transfer_stop(transfer);
	curl_easy_cleanup(transfer->easy);      /* this and the next take NULL */
	curl_slist_free_all(transfer->headers);
	FreeVec(transfer);
	net->transfer = NULL;
}
