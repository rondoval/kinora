/* SPDX-License-Identifier: LGPL-2.1-or-later */
/*
 * demuxer_net_channel.c - a channel itself, the structure the network process and the reader
 * share: its memory, its state, its ring, and a radio's titles that wait beside the ring.
 *
 * The process puts bytes into the ring and says how far the transfer is (demuxer_net_answer.c,
 * demuxer_net_transfer.c), and the reader takes them out (demuxer_net.c).  Nothing here waits.
 * Every function but the making and the freeing is called with the channel's lock held.
 * demuxer_net.h has the terms.
 */
#include <string.h>
#include <exec/memory.h>
#include <proto/exec.h>

#include "demuxer_net.h"

/* ---- memory -------------------------------------------------------------------------- */

/**
 * channel_make() - Make a channel, not yet on its session's list.
 * @session: the session
 * @url:     the address, copied: the process reads it after the caller's is gone
 * @range:   the part of the resource wanted
 *
 * Return: the channel, NULL for no memory.
 */
struct net_channel *channel_make(struct net_session *session, CONST_STRPTR url, const struct net_range *range)
{
	ULONG url_size = (ULONG)strlen((const char *)url) + 1;
	struct net_channel *net = AllocVec(sizeof(*net) + url_size, MEMF_PUBLIC | MEMF_CLEAR);
	if (net == NULL)
		return NULL;
	InitSemaphore(&net->lock);
	net->session = session;
	net->position = range->offset;
	net->range_end = range->end;
	net->size = NET_SIZE_UNKNOWN;
	net->state = NET_STARTING;
	net->start_asked = TRUE;
	CopyMem(url, net->url, url_size);
	net->ring = AllocVec(NET_RING_SIZE, MEMF_PUBLIC); /* not cleared: read only where the process has written */
	if (net->ring == NULL)
	{
		channel_free(net);
		return NULL;
	}
	return net;
}

/**
 * channel_free() - Free a channel's memory.
 * @net: the channel, in no one's use any more; its ring may be NULL
 */
void channel_free(struct net_channel *net)
{
	FreeVec(net->ring);
	FreeVec(net);
}

/* ---- the state ----------------------------------------------------------------------- */

/**
 * channel_wake() - Wake the reader if it waits (net_wait()): the state or the ring has changed.
 * @net: the channel
 */
void channel_wake(struct net_channel *net)
{
	if (net->waiter != NULL)
		Signal(net->waiter, 1UL << net->waiter_signal);
}

/**
 * channel_end() - The channel's body is complete.
 * @net: the channel
 */
void channel_end(struct net_channel *net)
{
	net->state = NET_ENDED;
	channel_wake(net);
}

/**
 * channel_fail() - The channel's transfer failed, and no other will be tried.
 * @net:    the channel
 * @detail: why: a DMXNE_*, an HTTP status, or NET_DETAIL_NOMEM
 */
void channel_fail(struct net_channel *net, LONG detail)
{
	net->state = NET_FAILED;
	net->detail = detail;
	channel_wake(net);
}

/* ---- the ring ------------------------------------------------------------------------ */

/**
 * ring_end() - The resource's offset of the next byte that will come into the ring.
 * @net: the channel
 *
 * Return: the offset.  After a move the ring is empty, and it is the reader's new position.
 */
int64_t ring_end(const struct net_channel *net)
{
	return net->position + (int64_t)net->ring_filled;
}

/**
 * ring_whole() - Whether there is nothing to fetch behind the ring's last byte.
 * @net: the channel
 *
 * Return: TRUE at the end of the resource, or of the part asked for (net_channel.range_end).  FALSE while neither is
 * known.
 */
BOOL ring_whole(const struct net_channel *net)
{
	int64_t end = ring_end(net);
	return (net->size != NET_SIZE_UNKNOWN && end >= net->size) ||
	       (net->range_end != NET_SIZE_UNKNOWN && end >= net->range_end);
}

/**
 * ring_put() - Add bytes at the ring's end.
 * @net:    the channel
 * @data:   the bytes
 * @length: how many, no more than the ring has room for
 *
 * In two pieces, as they may run past the buffer's end and go on at its start; the second is often empty.
 */
void ring_put(struct net_channel *net, const char *data, ULONG length)
{
	ULONG end = (net->ring_start + net->ring_filled) % NET_RING_SIZE;
	ULONG before_wrap = NET_RING_SIZE - end;
	ULONG part = length < before_wrap ? length : before_wrap;
	CopyMem((APTR)data, net->ring + end, part);
	CopyMem((APTR)(data + part), net->ring, length - part);
	net->ring_filled += length;
}

/**
 * ring_copy() - Copy the ring's first bytes, leaving them in it.
 * @net:    the channel
 * @buffer: where they go
 * @length: how many at most
 *
 * In two pieces, as ring_put().
 *
 * Return: how many: fewer than @length when the ring holds fewer.
 */
ULONG ring_copy(const struct net_channel *net, UBYTE *buffer, ULONG length)
{
	ULONG count = length < net->ring_filled ? length : net->ring_filled;
	ULONG before_wrap = NET_RING_SIZE - net->ring_start;
	ULONG part = count < before_wrap ? count : before_wrap;
	CopyMem(net->ring + net->ring_start, buffer, part);
	CopyMem(net->ring, buffer + part, count - part);
	return count;
}

/**
 * ring_take() - Take the ring's first bytes out of it, and move the reader's position past them.
 * @net:    the channel
 * @buffer: where they go, NULL to drop them
 * @length: how many at most
 *
 * Return: how many: fewer than @length when the ring held fewer.
 */
ULONG ring_take(struct net_channel *net, UBYTE *buffer, ULONG length)
{
	ULONG count = length < net->ring_filled ? length : net->ring_filled;
	if (buffer != NULL)
		ring_copy(net, buffer, count);
	net->ring_start = (net->ring_start + count) % NET_RING_SIZE;
	net->ring_filled -= count;
	net->position += count;
	return count;
}

/* ---- a radio's titles ---------------------------------------------------------------- */

/**
 * title_arrive() - Make the first of the titles ahead the present one.
 * @net: the channel, with a title ahead
 */
static void title_arrive(struct net_channel *net)
{
	strcpy(net->title, net->titles_ahead[0].text);
	net->title_changes++;
	net->titles_ahead_count--;
	memmove(&net->titles_ahead[0], &net->titles_ahead[1], net->titles_ahead_count * sizeof(net->titles_ahead[0]));
}

/**
 * titles_put() - Add a title behind those ahead.
 * @net:   the channel
 * @title: the title, UTF-8, ICY_TITLE_SIZE bytes at most: it belongs to the sound that comes into the ring next
 *
 * With NET_TITLES_AHEAD waiting, the first of them arrives early, to make room.
 */
void titles_put(struct net_channel *net, const char *title)
{
	if (net->titles_ahead_count == NET_TITLES_AHEAD)
		title_arrive(net);
	struct net_title *ahead = &net->titles_ahead[net->titles_ahead_count++];
	ahead->at = ring_end(net);
	strcpy(ahead->text, title);
}

/**
 * titles_reach() - The reader has got to a place: the titles of the sound up to there arrive.
 * @net:      the channel
 * @position: the place, an offset in the resource
 */
void titles_reach(struct net_channel *net, int64_t position)
{
	while (net->titles_ahead_count > 0 && net->titles_ahead[0].at <= position)
		title_arrive(net);
}
