/* SPDX-License-Identifier: MPL-2.0 */
/*
 * engine_reader_process.c - the reader's process: opens the film, reads it ahead into the queues,
 * moves in it, and closes it.
 *
 * engine_reader.c says what the reader is for, how it and the engine talk, and what the terms mean.
 * All of this file runs in the reader's process.  It touches a field of the engine only with
 * engine->queue_lock held, unless engine_private.h says that the field needs no lock.  The lock is
 * never held in a call to demuxer.library, as that may wait for the disk or the network.
 *
 * Once the film is open, the reader does one thing after another (reader_step()): it releases what
 * the engine is done with, and then makes a move, reads a packet, or sleeps until the engine signals.
 */
#include <string.h>
#include <dos/dos.h>
#include <dos/dostags.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/demuxer.h>

#include "engine_private.h"
#include "text.h"
#include "trace.h"

#define READER_STACK (512 * 1024) /* bytes: FFmpeg's demuxers run on it */

static struct engine *reader_engine; /* for the reader being started: the engine it works for */

_Static_assert(ENGINE_TEXT_SIZE == DMX_INFO_TEXT_SIZE, "a station's name and a title are copied without cutting them");

/**
 * engine_tell() - Tell the engine that there is news.
 * @engine: the engine
 */
static void engine_tell(const struct engine *engine)
{
	Signal(&engine->process->pr_Task, 1UL << engine->reader_signal);
}

/**
 * move_pending() - Whether the engine asked for a move that is not yet made.
 * @engine: the engine
 *
 * Return: TRUE until the reader has made the last move asked for.
 */
static BOOL move_pending(const struct engine *engine)
{
	return engine->moves_made != engine->moves_asked;
}

/**
 * failure_cause() - What was behind a call to demuxer.library that failed.
 * @engine: the engine
 * @error:  the DMXERR_* it failed with, just now: the next call to a library can change the cause
 *
 * Return: a DMXNE_* or an HTTP status for DMXERR_NETWORK, the file system's IoErr() for DMXERR_FILE, 0 for the others.
 */
static LONG failure_cause(const struct engine *engine, LONG error)
{
	if (error == DMXERR_NETWORK)
		return engine->net_detail;
	return error == DMXERR_FILE ? IoErr() : 0;
}

/* ---- packets read ---------------------------------------------------------------------- */

/**
 * queue_of() - The queue a stream's packets go into: queue_lock held.
 * @engine: the engine
 * @stream: the stream's number
 *
 * Return: the queue; NULL for a stream that is neither decoded nor shown as subtitles.
 */
static struct queue *queue_of(struct engine *engine, LONG stream)
{
	if (engine->video_decoder != NULL && stream == engine->video_index)
		return &engine->video_queue;
	if (engine->audio_decoder != NULL && stream == engine->audio_index)
		return &engine->audio_queue;
	return stream == engine->subtitle_index ? &engine->subtitle_queue : NULL;
}

/**
 * decode_time() - When a packet is decoded, worked out when the film does not say it.
 * @packet: the packet
 * @last:   the decode time of the packet before it in the stream
 *
 * How much playing time a queue holds is the time from its first packet to its last (queue_duration()), so each needs
 * a time.
 *
 * Return: the time.
 */
static VCTime decode_time(const struct DMXPacket *packet, VCTime last)
{
	if (packet->Dts != VC_TIME_UNKNOWN)
		return packet->Dts;
	if (packet->Pts != VC_TIME_UNKNOWN)
		return packet->Pts;
	return packet->Duration != VC_TIME_UNKNOWN ? last + packet->Duration : last;
}

/**
 * packet_count() - Count a packet read for a decoder, and give it a decode time: queue_lock held.
 * @reads:  what is noted of its stream
 * @packet: the packet; its Dts is set where the film has none
 */
static void packet_count(struct stream_reads *reads, struct DMXPacket *packet)
{
	reads->packets++;
	reads->bytes += packet->Length;
	if (reads->first == VC_TIME_UNKNOWN)
		reads->first = packet->Pts;
	packet->Dts = decode_time(packet, reads->last);
	reads->last = packet->Dts;
}

/**
 * packet_queue() - Put a packet just read into its queue: queue_lock held.
 * @engine: the engine
 * @packet: the packet
 *
 * Return: TRUE when the queue took it.  FALSE when the engine does not want it, for example because it asked for a
 * move while the packet was read; then it is to be released.
 */
static BOOL packet_queue(struct engine *engine, struct DMXPacket *packet)
{
	struct queue *queue = queue_of(engine, (LONG)packet->Stream);
	if (queue == NULL || queue->dropped)
		return FALSE;
	if (queue == &engine->video_queue)
		TRACE_PACKET(packet->Pts, packet->Dts);
	if (queue != &engine->subtitle_queue)
		packet_count(queue == &engine->video_queue ? &engine->reads.video : &engine->reads.audio, packet);
	return queue_push(queue, packet);
}

/**
 * title_read() - Note the new title a packet brought, for when the clock reaches the packet.
 * @engine: the engine
 * @time:   the packet's time
 *
 * The station's name counts at once.  A title from before a move is not kept.
 */
static void title_read(struct engine *engine, VCTime time)
{
	struct DMXInfo info = {.Size = sizeof(info)};
	DMX_GetInfo(engine->source, &info);
	ObtainSemaphore(&engine->queue_lock);
	strcpy(engine->station, info.Name);
	if (!move_pending(engine))
	{
		if (engine->titles_ahead_count == TITLES_AHEAD)
		{
			engine->titles_ahead_head = (engine->titles_ahead_head + 1) % TITLES_AHEAD;
			engine->titles_ahead_count--;
		}
		struct title_ahead *ahead =
		    &engine->titles_ahead[(engine->titles_ahead_head + engine->titles_ahead_count) % TITLES_AHEAD];
		engine->titles_ahead_count++;
		ahead->time = time;
		strcpy(ahead->title, info.Title);
	}
	ReleaseSemaphore(&engine->queue_lock);
}

/**
 * end_read() - No packet follows: the film's end, or a read that failed.
 * @engine: the engine
 * @error:  the DMXERR_* of the read
 * @cause:  what was behind it
 *
 * For the decoders a failed read is the end too: what was read before it plays out.  DMXERR_FORMAT is the film's end and
 * no failure, as many files have rubbish behind their last packet, or are cut off, and play well up to there.  When a
 * move was asked for meanwhile, all that no longer matters.
 */
static void end_read(struct engine *engine, LONG error, LONG cause)
{
	BOOL failed = error != DMXERR_END && error != DMXERR_FORMAT;
	ObtainSemaphore(&engine->queue_lock);
	if (!move_pending(engine))
	{
		engine->file_end = TRUE;
		engine->read_error = failed ? error : 0;
		engine->read_cause = cause;
	}
	ReleaseSemaphore(&engine->queue_lock);
	engine_tell(engine);
}

/**
 * packet_read() - Read the film's next packet into its queue.
 * @engine: the engine
 *
 * Only a move or the end breaks a read, and reader_step() finds it next.  That is as it must be: after a broken read
 * the library cannot read on from where it was.
 */
static void packet_read(struct engine *engine)
{
	struct DMXPacket packet = {.Size = sizeof(packet)};
	TRACE_T0(asked);
	LONG error = DMX_ReadPacket(engine->source, &packet);
	LONG cause = failure_cause(engine, error);
	TRACE_ADD(TRACE_READ, asked);
	TRACE_READ_ADD(asked);
	if (error == DMXERR_BREAK)
		return;
	if (error != 0)
	{
		end_read(engine, error, cause);
		return;
	}
	ObtainSemaphore(&engine->queue_lock);
	BOOL queued = packet_queue(engine, &packet);
	ReleaseSemaphore(&engine->queue_lock);
	if ((packet.Flags & DMXPF_InfoChanged) != 0)
		title_read(engine, packet.Pts);
	if (!queued)
		DMX_ReleasePacket(engine->source, &packet);
	engine_tell(engine);
}

/* ---- packets released, moves, and the process --------------------------------------------- */

/**
 * releases_collect() - Take out of the engine's reach what is to be released: the packets it is done with and those
 * of the queues dropped.  queue_lock held.
 * @engine: the engine
 * @all:    empty every queue, dropped or not
 *
 * Return: how many packets are in engine->releasing.
 */
static ULONG releases_collect(struct engine *engine, BOOL all)
{
	struct queue *const queues[] = {&engine->video_queue, &engine->audio_queue, &engine->subtitle_queue};
	ULONG count = engine->done_count;
	memcpy(engine->releasing, engine->done, count * sizeof(engine->done[0]));
	engine->done_count = 0;
	for (ULONG i = 0; i < ARRAY_COUNT(queues); i++)
	{
		if (all || queues[i]->dropped)
			count += queue_empty(queues[i], engine->releasing + count);
	}
	return count;
}

/**
 * releases_make() - Release the packets releases_collect() took.
 * @engine: the engine
 * @count:  how many
 */
static void releases_make(struct engine *engine, ULONG count)
{
	for (ULONG i = 0; i < count; i++)
	{
		struct DMXPacket packet = {.Size = sizeof(packet), .Private = engine->releasing[i]};
		DMX_ReleasePacket(engine->source, &packet);
	}
}

/**
 * move_make() - Make the move asked for.
 * @engine: the engine
 * @asked:  engine->moves_asked when the move was taken
 * @time:   where to
 *
 * When the film cannot go there (DMXERR_SEEK), it plays on from where it has been read to.  Any other failure ends it,
 * as a failed read does.  A move that was broken, or that the engine has replaced meanwhile, stays pending: the
 * reader's next step makes the one asked for last.
 */
static void move_make(struct engine *engine, ULONG asked, VCTime time)
{
	LONG error = DMX_Seek(engine->source, &time, DMXSEEK_Before);
	LONG cause = failure_cause(engine, error);
	if (error == DMXERR_BREAK)
		return;
	ObtainSemaphore(&engine->queue_lock);
	if (engine->moves_asked == asked)
	{
		engine->moves_made = asked;
		engine->file_end = error != 0 && error != DMXERR_SEEK;
		engine->read_error = engine->file_end ? error : 0;
		engine->read_cause = cause;
	}
	ReleaseSemaphore(&engine->queue_lock);
	engine_tell(engine);
}

/**
 * reader_step() - Do the next thing there is to do: end, move, read a packet, or sleep until something changes.
 * @engine: the engine, the film open
 *
 * A break signal left over from a job already seen would break the next read for nothing, so the signals are cleared
 * where the jobs are looked at.  The engine writes a job and signals it inside the same lock, so none is missed.
 *
 * Return: FALSE when the film is to be closed.
 */
static BOOL reader_step(struct engine *engine)
{
	ObtainSemaphore(&engine->queue_lock);
	SetSignal(0, READER_END | READER_MOVE);
	ULONG release_count = releases_collect(engine, FALSE);
	BOOL end = engine->end_asked;
	BOOL move = move_pending(engine);
	ULONG asked = engine->moves_asked;
	VCTime time = engine->move_time;
	BOOL wanted = reading_wanted(engine);
	ReleaseSemaphore(&engine->queue_lock);
	releases_make(engine, release_count);
	if (end)
		return FALSE;
	if (move)
		move_make(engine, asked, time);
	else if (wanted)
		packet_read(engine);
	else
		Wait(READER_LOOK | READER_END | READER_MOVE);
	return TRUE;
}

/**
 * reader_open_film() - Open the film and tell the engine how that went.
 * @engine: the engine
 *
 * Return: TRUE when it opened.
 */
static BOOL reader_open_film(struct engine *engine)
{
	LONG error = 0;
	const char *name = engine->film_name;
	/* The tags for the network are given for a file too: a playlist on a disk can name addresses.  The library writes
	   DMXA_DetailPtr's variable until the close, so that is the engine's and not one of this function. */
	struct DMXSource *source =
	    DMX_OpenTags(text_is_address(name, strlen(name)) ? DMXA_URL : DMXA_FileName, (ULONG)name, DMXA_BreakSignals,
	                 READER_END | READER_MOVE, DMXA_TrustAll, (ULONG)engine->setup.trust_all, DMXA_ErrorPtr,
	                 (ULONG)&error, DMXA_DetailPtr, (ULONG)&engine->net_detail, DMXA_VariantHook,
	                 (ULONG)&engine->variant_hook, engine->keep_playlist ? DMXA_PlaylistText : TAG_IGNORE,
	                 (ULONG)&engine->playlist_text, TAG_DONE);
	LONG cause = failure_cause(engine, error);
	ObtainSemaphore(&engine->queue_lock);
	engine->source = source;
	engine->open_error = error;
	engine->open_cause = cause;
	engine->opened = source != NULL ? READER_OPENED : READER_REFUSED;
	ReleaseSemaphore(&engine->queue_lock);
	engine_tell(engine);
	return source != NULL;
}

/**
 * reader_close_film() - Release the packets still out, and close the film.
 * @engine: the engine, which has asked for the end and takes no more packets
 */
static void reader_close_film(struct engine *engine)
{
	ObtainSemaphore(&engine->queue_lock);
	ULONG count = releases_collect(engine, TRUE);
	ReleaseSemaphore(&engine->queue_lock);
	releases_make(engine, count);
	DMX_Close(engine->source);
}

/**
 * reader_entry() - The reader process: open the film, do what there is to do until the end, close it.
 */
static void reader_entry(void)
{
	struct engine *engine = reader_engine;
	if (reader_open_film(engine))
	{
		while (reader_step(engine))
			;
		reader_close_film(engine);
	}
	else
	{
		while (!engine->end_asked) /* a single word, so read without the lock */
			Wait(READER_END);
	}
	Forbid(); /* until the process is gone: the engine's program may be unloaded as soon as it sees reader_gone */
	engine->reader_gone = TRUE;
	engine_tell(engine);
}

/**
 * reader_process_start() - Start the reader's process.
 * @engine: the engine it works for: its task calls this, with no other reader running
 *
 * It runs one priority below the engine, so reading never holds up the pictures.
 *
 * Return: the process, NULL when it could not be made.
 */
struct Process *reader_process_start(struct engine *engine)
{
	reader_engine = engine;
	return CreateNewProcTags(NP_Entry, (ULONG)reader_entry, NP_Name, (ULONG) "Kinora reader", NP_Priority,
	                         (ULONG)(LONG)(engine->process->pr_Task.tc_Node.ln_Pri - 1), NP_StackSize, READER_STACK,
	                         TAG_DONE);
}
