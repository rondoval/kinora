/* SPDX-License-Identifier: LGPL-2.1-or-later */
/*
 * demuxer_net_answer.c - what a server sends back to a request: the headers, which tell the
 * reader what the resource is, and the body, which goes into the ring.  It runs in the network
 * process: curl calls back here from curl_multi_perform() and curl_easy_pause().
 *
 * The reader may move at any time, so what comes can belong to a place it has left.  Each
 * transfer remembers the generation it was started for (demuxer_net_transfer.c), and whatever
 * changes the channel first compares the two, under the same lock as the change.
 *
 * Every request asks for a range, and the answer's status tells whether the server supports
 * them: 206 (Partial Content) if so, 200 (OK) and the whole resource if not.
 *
 * Radio
 *
 * A radio that is asked to puts blocks with the song's title between the sound's bytes.  The
 * body goes through parsers/icy.c, which takes them out, so the ring only holds sound.
 * SHOUTcast 1 answers "ICY 200 OK" instead of "HTTP/1.1 200 OK".  curl takes such an answer for
 * one of HTTP/0.9, which had no headers, and gives all of it as the body; parsers/icy.c then
 * reads the header lines from the body's start.
 */
#include <stdio.h>
#include <string.h>
#include <proto/exec.h>
#include <proto/amissl.h>
#include <libraries/amissl.h>
#include <openssl/ssl.h>
#include <libraries/demuxer.h>

#include "demuxer_net.h"
#include "demuxer_net_transfer.h"
#include "text.h"

#define DECIMAL 10
#define TOTAL_MOST (INT64_MAX / DECIMAL - 1) /* a resource larger than this is none: the number is taken as not given */
#define HTTP_OK 200L                         /* the first status that is an answer: those below only announce one */
#define HTTP_PARTIAL 206L                    /* a range was asked for, and this is it */
#define HTTP_REDIRECT 300L                   /* the first status of the redirects; the errors follow */

/**
 * answer_start() - Begin with the answer to a new request: nothing has come.
 * @transfer: the transfer
 */
void answer_start(struct net_transfer *transfer)
{
	transfer->answered = FALSE;
	transfer->total = NET_SIZE_UNKNOWN;
	transfer->skip = 0;
	icy_start(&transfer->icy, 0);
}

/* ---- the headers --------------------------------------------------------------------- */

/**
 * text_put() - Copy a text from curl into a field, cut to the field's size.
 * @field: the field
 * @size:  its size in bytes
 * @text:  the text; NULL, curl's way to say it has none, empties the field
 */
static void text_put(char *field, size_t size, const char *text)
{
	snprintf(field, size, "%s", text != NULL ? text : "");
}

/**
 * server_of() - The server in an address: its name, and the port if the address has one.
 * @location: the address
 * @server:   gets "example.org" or "example.org:8000"; empty when the address cannot be read
 * @size:     its size in bytes
 *
 * Not simply a copy of the address's part between the slashes, which may hold a user's name and password.
 */
static void server_of(const char *location, char *server, size_t size)
{
	server[0] = 0;
	CURLU *url = curl_url();
	char *host = NULL, *port = NULL;
	if (url != NULL && curl_url_set(url, CURLUPART_URL, location, 0) == CURLUE_OK &&
	    curl_url_get(url, CURLUPART_HOST, &host, 0) == CURLUE_OK)
	{
		curl_url_get(url, CURLUPART_PORT, &port, 0); /* leaves port NULL when the address has none */
		snprintf(server, size, "%s%s%s", host, port != NULL ? ":" : "", port != NULL ? port : "");
	}
	curl_free(host);
	curl_free(port);
	curl_url_cleanup(url);
}

/**
 * protocol_of() - The protocol the server answered in.
 * @transfer: the transfer, its answer complete
 *
 * Return: its name.  curl is built without HTTP/2 and HTTP/3, so there are no others.
 */
static const char *protocol_of(const struct net_transfer *transfer)
{
	if (transfer->icy.header_lines != 0)
		return "ICY"; /* header lines in the body: SHOUTcast 1 */
	long version = 0;
	curl_easy_getinfo(transfer->easy, CURLINFO_HTTP_VERSION, &version);
	return version == CURL_HTTP_VERSION_1_0 ? "HTTP/1.0" : "HTTP/1.1";
}

/**
 * encryption_of() - The TLS version and cipher of a transfer's connection.
 * @easy: the transfer's easy handle, its answer complete
 * @text: gets them, such as "TLSv1.3 TLS_CHACHA20_POLY1305_SHA256"; empty for plain HTTP
 * @size: its size in bytes
 */
static void encryption_of(CURL *easy, char *text, size_t size)
{
	struct curl_tlssessioninfo *session = NULL;
	text[0] = 0;
	if (curl_easy_getinfo(easy, CURLINFO_TLS_SSL_PTR, &session) != CURLE_OK || session == NULL ||
	    session->backend != CURLSSLBACKEND_OPENSSL || session->internals == NULL)
		return;
	SSL *ssl = session->internals;
	const SSL_CIPHER *cipher = SSL_get_current_cipher(ssl);
	snprintf(text, size, "%s %s", SSL_get_version(ssl), cipher != NULL ? SSL_CIPHER_get_name(cipher) : "");
}

/**
 * connection_take() - Note how the server was reached, for the player's information window.
 * @transfer: the transfer, its answer complete
 * @net:      its channel, the lock held, net_channel.location set
 */
static void connection_take(const struct net_transfer *transfer, struct net_channel *net)
{
	struct net_connection *connection = &net->connection;
	char *address = NULL;
	curl_easy_getinfo(transfer->easy, CURLINFO_PRIMARY_IP, &address);
	server_of(net->location, connection->server, sizeof(connection->server));
	text_put(connection->address, sizeof(connection->address), address);
	text_put(connection->protocol, sizeof(connection->protocol), protocol_of(transfer));
	encryption_of(transfer->easy, connection->encryption, sizeof(connection->encryption));
}

/**
 * extent_take() - Note the resource's size, and whether the reader can move in it.
 * @transfer: the transfer, its answer complete
 * @net:      its channel, the lock held
 * @partial:  the status was 206: the server sends the range asked for
 *
 * A server without ranges sends the resource from its start.  If the reader is further on, the bytes up to its place
 * are dropped (net_transfer.skip).  Not so when the length is unknown: that is a live stream, which has no start, only
 * what is sent now.
 */
static void extent_take(struct net_transfer *transfer, struct net_channel *net, BOOL partial)
{
	curl_off_t length = -1; /* the body's, -1 when the server does not say */
	curl_easy_getinfo(transfer->easy, CURLINFO_CONTENT_LENGTH_DOWNLOAD_T, &length);
	net->seekable = partial;
	if (partial && transfer->total != NET_SIZE_UNKNOWN)
		net->size = transfer->total;
	else if (length >= 0)
		net->size = partial ? transfer->offset + length : length;
	transfer->skip = !partial && length >= 0 ? transfer->offset : 0;
}

/**
 * answer_take() - The server has answered: tell the reader what it said.
 * @transfer: the transfer, its headers complete
 * @net:      its channel, the lock held, the generation the transfer's
 * @http:     the status, 200 to 299
 */
static void answer_take(struct net_transfer *transfer, struct net_channel *net, LONG http)
{
	const struct icy *icy = &transfer->icy;
	char *location = NULL, *type = NULL;
	curl_easy_getinfo(transfer->easy, CURLINFO_EFFECTIVE_URL, &location);
	curl_easy_getinfo(transfer->easy, CURLINFO_CONTENT_TYPE, &type);
	text_put(net->location, sizeof(net->location), location);
	text_put(net->mime_type, sizeof(net->mime_type), type);
	connection_take(transfer, net);
	extent_take(transfer, net, http == HTTP_PARTIAL);
	strcpy(net->station, icy->name);
	net->radio = icy->metaint != 0 || icy->name[0] != 0 || icy->header_lines != 0;
	net->http_status = http;
	net->state = NET_BODY;
	channel_wake(net);
}

/**
 * range_total() - The resource's size from a header line "Content-Range: bytes 0-99/12345".
 * @line:   the line, without a NUL at its end
 * @length: its bytes
 *
 * Return: the number after the slash; NET_SIZE_UNKNOWN for any other header line, for "*", a size the server does not
 * know, and for a number past TOTAL_MOST.
 */
static int64_t range_total(const char *line, size_t length)
{
	const struct text_span header = {.start = line, .length = length};
	const char *slash = text_starts_with(&header, "content-range:") ? memchr(line, '/', length) : NULL;
	if (slash == NULL)
		return NET_SIZE_UNKNOWN;
	int64_t total = 0;
	BOOL digits = FALSE;
	for (const char *at = slash + 1; at < line + length && *at >= '0' && *at <= '9'; at++)
	{
		total = total * DECIMAL + (*at - '0');
		if (total > TOTAL_MOST)
			return NET_SIZE_UNKNOWN;
		digits = TRUE;
	}
	return digits ? total : NET_SIZE_UNKNOWN;
}

/**
 * answer_header() - curl's header callback: one line of an answer's headers.
 * @data:  the line with its CR LF, without a NUL
 * @size:  always 1
 * @count: the line's bytes
 * @user:  the transfer
 *
 * An empty line ends the headers.  One request can bring several sets of them: an announcement (1xx) and redirects
 * (3xx), which curl follows, come before the answer itself.  Those, and errors, are passed over here; an error ends the
 * transfer (CURLOPT_FAILONERROR) and comes to transfer_end().
 *
 * Return: the bytes taken: all, as anything else would end the transfer.
 */
size_t answer_header(char *data, size_t size, size_t count, void *user)
{
	struct net_transfer *transfer = user;
	struct net_channel *net = transfer->net;
	size_t length = size * count;
	int64_t total = range_total(data, length);
	if (total != NET_SIZE_UNKNOWN)
		transfer->total = total;
	icy_header(&transfer->icy, data, length);
	if (data[0] != '\r' && data[0] != '\n')
		return length;
	long http = 0;
	curl_easy_getinfo(transfer->easy, CURLINFO_RESPONSE_CODE, &http);
	if (http < HTTP_OK || http >= HTTP_REDIRECT)
		return length;
	transfer->answered = TRUE;
	ObtainSemaphore(&net->lock);
	if (transfer->generation == net->generation)
		answer_take(transfer, net, (LONG)http);
	ReleaseSemaphore(&net->lock);
	return length;
}

/* ---- the body ------------------------------------------------------------------------ */

/**
 * sound_put() - Put a piece of the resource into the ring: icy_take()'s callback.
 * @user:   the transfer, its channel's lock held
 * @data:   the bytes, without the titles that came between them
 * @length: how many
 *
 * For a film too: its body has no titles, and comes here in one piece.
 */
static void sound_put(void *user, const char *data, size_t length)
{
	struct net_transfer *transfer = user;
	if (transfer->icy.titles != transfer->titles_seen)
	{
		transfer->titles_seen = transfer->icy.titles;
		titles_put(transfer->net, transfer->icy.title); /* it came just before this sound */
	}
	size_t skipped = transfer->skip < (int64_t)length ? (size_t)transfer->skip : length;
	transfer->skip -= (int64_t)skipped;
	ring_put(transfer->net, data + skipped, (ULONG)(length - skipped));
	transfer->tries = 0; /* the connection works */
}

/**
 * body_take() - Take a piece of the body.
 * @transfer: the transfer
 * @net:      its channel, the lock held, the generation the transfer's, the ring with room for the piece
 * @data:     the piece
 * @length:   its bytes
 *
 * Return: FALSE when the body began like an answer of HTTP/0.9, but is not SHOUTcast 1's: the channel has failed.
 */
static BOOL body_take(struct net_transfer *transfer, struct net_channel *net, const char *data, size_t length)
{
	BOOL in_headers = transfer->icy.phase == ICY_HEADERS;
	icy_take(&transfer->icy, data, length, sound_put, transfer);
	if (transfer->icy.phase == ICY_REFUSED)
	{
		channel_fail(net, DMXNE_PROTOCOL);
		return FALSE;
	}
	if (in_headers && transfer->icy.phase != ICY_HEADERS)
		answer_take(transfer, net, HTTP_OK); /* SHOUTcast 1's headers ended in this piece */
	channel_wake(net);
	return TRUE;
}

/**
 * answer_body() - curl's write callback: a piece of the body.
 * @data:  the piece
 * @size:  always 1
 * @count: its bytes, CURL_BUFFER at most
 * @user:  the transfer
 *
 * A piece for a place the reader has left is dropped: the new request is about to stop this transfer.
 *
 * Return: the bytes taken, which is all of them; CURL_WRITEFUNC_PAUSE when the ring has no room, on which curl keeps
 * the piece and brings it again after curl_easy_pause(); 0 to have curl end the transfer.
 */
size_t answer_body(char *data, size_t size, size_t count, void *user)
{
	struct net_transfer *transfer = user;
	struct net_channel *net = transfer->net;
	size_t length = size * count;
	size_t taken = length;
	if (!transfer->answered)
	{
		transfer->answered = TRUE;
		icy_start(&transfer->icy, 1); /* a body without headers before it: they may be in it */
	}
	ObtainSemaphore(&net->lock);
	if (transfer->generation == net->generation)
	{
		if (NET_RING_SIZE - net->ring_filled < length)
		{
			net->paused = TRUE;
			taken = CURL_WRITEFUNC_PAUSE;
		}
		else if (!body_take(transfer, net, data, length))
			taken = 0;
	}
	ReleaseSemaphore(&net->lock);
	return taken;
}
