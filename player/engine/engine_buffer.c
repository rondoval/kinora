/* SPDX-License-Identifier: MPL-2.0 */
/*
 * engine_buffer.c - how far a film is read ahead, and the buffering of one that comes over the
 * network (docs/architecture.md 6.6).
 *
 * A network is not steady: a server answers late, WiFi drops out for a moment.  So a film by URL
 * is read ahead by as many seconds as the user has set (engine_network()), a file by only one.
 *
 * If the network is too slow for longer than that, what plays catches up with what was read: the
 * film runs dry.  To play on would not help: each packet would come too late.  The film buffers
 * instead: the clock and the sound stop, the last picture stays, and the reader reads on.  The
 * film goes on when
 *
 * - every stream that is decoded is read far enough ahead (buffer_target());
 * - or one is twice as far ahead.  The streams of a film are mixed in its file, so if the other
 *   still is not, the film has nothing for it here: its sound starts later, pauses or has ended;
 * - or no more is read for now: the queues hold all that is to be read ahead, the film was read to
 *   its end, a read failed, or a queue is full.
 *
 * A film by URL that was just opened or moved in has nothing read and starts by buffering.  A file
 * never buffers.
 *
 * An audio track chosen while a live film plays begins where the film is read, seconds ahead of
 * the picture.  Until its first packet comes it is no reason to buffer.
 */
#include <stdint.h>
#include <proto/exec.h>

#include "engine_private.h"

#define AHEAD_FILE MICROSECONDS_PER_SECOND           /* how far a file is read ahead */
#define BUFFER_ENOUGH (3 * MICROSECONDS_PER_SECOND)  /* how far each stream is read ahead when the buffering ends */
#define ONE_STREAM_FACTOR 2                          /* or this many times as far one of them, wherever the other is */
#define BUFFER_DRY (MICROSECONDS_PER_SECOND / 2)     /* and when it begins: the sound decoded ahead is as much, and a
                                                        decoder that puts pictures in order holds some back */
#define PERCENT 100

/* How far the streams that are decoded are read ahead */
struct streams_ahead
{
	VCTime least; /* microseconds, of the one read the least far */
	VCTime most;  /* of the one read furthest: the same one when only one is decoded */
	BOOL unread;  /* there is one no packet was read of yet; it does not count in least */
};

/**
 * ahead_add() - Take one stream into account.
 * @streams: what the streams before it gave
 * @ahead:   how far it is read ahead, VC_TIME_UNKNOWN when no packet of it was read
 */
static void ahead_add(struct streams_ahead *streams, VCTime ahead)
{
	if (ahead == VC_TIME_UNKNOWN)
	{
		streams->unread = TRUE;
		return;
	}
	if (ahead < streams->least)
		streams->least = ahead;
	if (ahead > streams->most)
		streams->most = ahead;
}

/**
 * ahead_get() - How far the streams that are decoded are read ahead.
 * @engine:  the engine, a film open
 * @streams: filled in
 *
 * Return: TRUE while more is read, FALSE when the film plays with what there is.
 */
static BOOL ahead_get(struct engine *engine, struct streams_ahead *streams)
{
	struct read_ahead ahead;
	reader_ahead(engine, &ahead);
	*streams = (struct streams_ahead){.least = INT64_MAX};
	if (engine->video_decoder != NULL)
		ahead_add(streams, ahead.video);
	if (engine->audio_decoder != NULL)
		ahead_add(streams, ahead.audio);
	if (streams->least > streams->most)
		streams->least = streams->most; /* nothing was read of any: both are 0 */
	return !ahead.complete;
}

/**
 * buffer_target() - How far each stream is to be read ahead before the film plays on.
 * @engine: the engine, a film by URL open
 *
 * Return: BUFFER_ENOUGH, or what is read ahead at all when that is less.
 */
static VCTime buffer_target(const struct engine *engine)
{
	return engine->ahead_time < BUFFER_ENOUGH ? engine->ahead_time : BUFFER_ENOUGH;
}

/**
 * buffer_begin() - The film was opened, or is about to be moved in: take the setting for how far it is read ahead,
 * and buffer if it comes over the network.
 * @engine: the engine, a film open
 */
void buffer_begin(struct engine *engine)
{
	ULONG seconds = engine->setup.read_ahead != 0 ? engine->setup.read_ahead : ENGINE_READ_AHEAD_DEFAULT;
	BOOL by_url = film_by_url(engine);
	ObtainSemaphore(&engine->queue_lock);
	engine->ahead_time = by_url ? (VCTime)seconds * MICROSECONDS_PER_SECOND : AHEAD_FILE;
	ReleaseSemaphore(&engine->queue_lock);
	engine->buffering = by_url;
}

/**
 * buffer_filled() - How far the buffering is.
 * @engine: the engine, a film by URL open
 *
 * Return: percent of what ends it; PERCENT when the film can play on.
 */
ULONG buffer_filled(struct engine *engine)
{
	struct streams_ahead streams;
	if (!ahead_get(engine, &streams))
		return PERCENT;
	VCTime target = buffer_target(engine);
	VCTime every = streams.unread ? 0 : streams.least;
	VCTime one = streams.most / ONE_STREAM_FACTOR;
	VCTime read = every > one ? every : one;
	return read >= target ? PERCENT : (ULONG)(read * PERCENT / target);
}

/**
 * runs_dry() - Whether the film has to buffer.
 * @engine: the engine, a film by URL playing
 *
 * Return: TRUE when what plays has caught up with what was read of a stream, and more of it is to come.  While the
 * other stream is read far enough ahead, the film just has nothing for this one here.
 */
static BOOL runs_dry(struct engine *engine)
{
	struct streams_ahead streams;
	return ahead_get(engine, &streams) && streams.least < BUFFER_DRY && streams.most < buffer_target(engine);
}

/**
 * buffer_follow() - Begin to buffer when a film by URL runs dry while it plays, and end it once enough was read.
 * @engine: the engine, a film open
 *
 * A film that is paused ends its buffering too, and waits for the user then.  The front is signalled at each change,
 * for its status line.
 */
void buffer_follow(struct engine *engine)
{
	if (engine->buffering)
	{
		if (buffer_filled(engine) < PERCENT)
			return;
		engine->buffering = FALSE;
		film_clock_start(engine);
	}
	else
	{
		if (engine->state != ENGINE_PLAYING || !film_by_url(engine) || !runs_dry(engine))
			return;
		engine->buffering = TRUE;
		engine->buffer_count++;
		film_clock_stop(engine);
	}
	Signal(engine->setup.listener, engine->setup.signal);
}
