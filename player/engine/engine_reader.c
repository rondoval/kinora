/* SPDX-License-Identifier: MPL-2.0 */
/*
 * engine_reader.c - the engine's side of the reader: gives it its jobs, and takes what it has read.
 *
 * The reader is a process that does what may take long with the film, so that neither a slow disk
 * nor a slow network stops the pictures, the sound or the window (docs/architecture.md 6.1).  It is
 * in engine_reader_process.c; all of this file runs in the engine's task.
 *
 * A reader lives for one film:
 *
 * 1. The engine starts it (reader_start()).  It opens the film and tells the engine whether that
 *    worked (reader_opened()).
 * 2. It reads the film's packets into queues, ahead of the decoders.  Once enough has been read
 *    it sleeps, until the engine has taken packets out.
 * 3. A move in the film (reader_move()) empties the queues, and the reading goes on from the new
 *    place.  Once the film has been read to its end, or a read has failed, only a move makes it
 *    read again.
 * 4. The engine ends it (reader_end()).  It closes the film and is gone.  A reader whose film did
 *    not open waits for that end too, so that there is only one way to go.
 *
 * Terms
 *
 * - Packet: a piece of one stream as it is in the file, still compressed: usually one picture, or
 *   a few hundredths of a second of sound.  Its bytes are demuxer.library's until it is released.
 * - Queue (queue.h): one stream's packets, waiting for their decoder.
 * - Drop: to throw away what a queue holds, as it is of another place or another track.  The engine
 *   marks the queue, which counts as empty from then on, and the reader empties it.
 * - Read ahead: what is in the queues, measured in playing time.
 *
 * Who tells whom
 *
 * The engine writes down what it wants (a move, queues to drop, the end) and signals the reader.
 * Two of these signals, READER_MOVE and READER_END, are also the film's break signals
 * (DMXA_BreakSignals): when one comes, demuxer.library stops waiting for the network and its call
 * fails with DMXERR_BREAK.  So neither a move nor the end has to wait for a slow server.
 *
 * The reader has a single signal for everything it tells the engine: the film opened or did not, a
 * packet was read, a move was made, the reader is gone.  The engine then looks what has changed.
 * It waits for the reader in one place only, reader_end().
 *
 * Who calls demuxer.library
 *
 * Only one call at a time can be inside the library, and a read stays inside while it waits for
 * the network.  So the reader makes all the calls that work on the film: the open, the reads, the
 * moves, the releases and the close.  The engine makes only those the library answers at once:
 * DMX_GetInfo(), DMX_GetStream(), DMX_GetChapter() and DMX_SelectStreams().  It hands the packets
 * it is done with back to the reader (reader_take()), which releases them before it reads on.
 *
 * The lock
 *
 * engine->queue_lock guards the queues, the jobs and what the reader tells (engine_private.h says
 * which fields).  Nobody holds it longer than it takes to copy a few of them, and never in a call
 * that waits.
 */
#include <string.h>
#include <proto/exec.h>

#include "engine_private.h"

#define AHEAD_PACKETS 16u /* a decoder's queue always holds at least these, however long they last */

/* ---- the jobs -------------------------------------------------------------------------- */

/**
 * reader_send() - Signal the reader, if there is one.
 * @engine:  the engine
 * @signals: READER_*
 */
static void reader_send(const struct engine *engine, ULONG signals)
{
	if (engine->reader != NULL)
		Signal(&engine->reader->pr_Task, signals);
}

/**
 * reads_reset() - Forget what was noted of the packets read: the film was opened or moved in.
 * @engine: the engine; queue_lock held, or no reader running
 * @time:   the film's time it goes on from
 */
static void reads_reset(struct engine *engine, VCTime time)
{
	struct stream_reads none = {.first = VC_TIME_UNKNOWN, .last = time};
	engine->reads = (struct reads){.video = none, .audio = none};
}

/**
 * reader_start() - Start the reader, which opens the film engine->film_name.
 * @engine: the engine, no reader running, its queues empty
 *
 * Its signal tells when the film is open or did not open (reader_opened()).
 *
 * Return: TRUE, FALSE when the process could not be made.
 */
BOOL reader_start(struct engine *engine)
{
	engine->opened = READER_OPENING;
	engine->open_error = 0;
	engine->open_cause = 0;
	engine->end_asked = FALSE;
	engine->moves_asked = engine->moves_made = 0;
	engine->done_count = 0;
	engine->file_end = FALSE;
	engine->read_error = 0;
	engine->net_detail = 0;
	reads_reset(engine, 0);
	engine->reader_gone = FALSE;
	engine->reader = reader_process_start(engine);
	return engine->reader != NULL;
}

/**
 * reader_opened() - How far the reader is with opening the film.
 * @engine: the engine, its reader started
 *
 * Return: READER_OPENING; READER_OPENED, engine->source being the film; or READER_REFUSED, engine->open_error and
 * open_cause saying why.
 */
enum reader_open reader_opened(struct engine *engine)
{
	ObtainSemaphore(&engine->queue_lock);
	enum reader_open opened = engine->opened;
	ReleaseSemaphore(&engine->queue_lock);
	return opened;
}

/**
 * reader_end() - Have the reader close the film, and wait until it is gone.
 * @engine: the engine; without a reader nothing happens
 *
 * The wait is short: the end breaks a wait on the network, also that of an open.
 */
void reader_end(struct engine *engine)
{
	if (engine->reader == NULL)
		return;
	ObtainSemaphore(&engine->queue_lock);
	engine->end_asked = TRUE;
	reader_send(engine, READER_END);
	ReleaseSemaphore(&engine->queue_lock);
	while (!engine->reader_gone)
		Wait(1UL << engine->reader_signal);
	engine->reader = NULL;
	engine->source = NULL;
}

/**
 * reader_move() - Have the reader move to the key frame at or before a time, and read on from there.
 * @engine: the engine, a film open
 * @time:   the film's time
 *
 * A key frame is a picture that needs no other to be decoded: decoding can start only there.  The queues count as
 * empty from now on.  When a move is under way already, this one takes its place.
 */
void reader_move(struct engine *engine, VCTime time)
{
	ObtainSemaphore(&engine->queue_lock);
	engine->moves_asked++;
	engine->move_time = time;
	engine->video_queue.dropped = TRUE;
	engine->audio_queue.dropped = TRUE;
	engine->subtitle_queue.dropped = TRUE;
	engine->file_end = FALSE;
	engine->read_error = 0;
	engine->titles_ahead_count = 0;
	reads_reset(engine, time);
	reader_send(engine, READER_MOVE); /* inside the lock: reader_step() relies on it */
	ReleaseSemaphore(&engine->queue_lock);
}

/**
 * reader_drop() - Have the reader release what a queue holds; the queue counts as empty from now on.
 * @engine: the engine
 * @queue:  one of its three queues
 */
void reader_drop(struct engine *engine, struct queue *queue)
{
	ObtainSemaphore(&engine->queue_lock);
	queue->dropped = TRUE;
	if (queue == &engine->audio_queue)
		engine->reads.audio.packets = 0; /* what is read next is another track's */
	reader_send(engine, READER_LOOK);
	ReleaseSemaphore(&engine->queue_lock);
}

/**
 * reader_wake() - Have the reader look whether there is something to read: decoders were made.
 * @engine: the engine
 */
void reader_wake(struct engine *engine)
{
	reader_send(engine, READER_LOOK);
}

/* ---- what was read --------------------------------------------------------------------- */

/**
 * queue_first() - A queue's first packet, and whether more can follow.
 * @engine: the engine
 * @queue:  the queue
 * @ended:  gets whether the film was read to its end, so that nothing follows what the queue holds
 *
 * The packet stays where it is until reader_take(): the reader only adds behind the last one.
 *
 * Return: the packet, NULL when the queue is empty or counts as empty.
 */
static const struct DMXPacket *queue_first(struct engine *engine, struct queue *queue, BOOL *ended)
{
	ObtainSemaphore(&engine->queue_lock);
	const struct DMXPacket *packet = queue->dropped ? NULL : queue_peek(queue);
	*ended = engine->file_end;
	ReleaseSemaphore(&engine->queue_lock);
	return packet;
}

/**
 * reader_next() - The next packet for a decoder.
 * @engine: the engine
 * @queue:  the video or the audio queue
 * @ended:  gets whether the film was read to its end, so that nothing follows what the queue holds
 *
 * When there is none, the reader is woken: it may sleep since before this decoder was made.
 *
 * Return: the packet, the queue's until reader_take(); NULL for none now.
 */
const struct DMXPacket *reader_next(struct engine *engine, struct queue *queue, BOOL *ended)
{
	const struct DMXPacket *packet = queue_first(engine, queue, ended);
	if (packet == NULL && !*ended)
		reader_send(engine, READER_LOOK);
	return packet;
}

/**
 * reader_waiting() - Whether a packet waits for a decoder.
 * @engine: the engine
 * @queue:  the video or the audio queue
 *
 * Return: TRUE if one does.
 */
BOOL reader_waiting(struct engine *engine, struct queue *queue)
{
	BOOL ended;
	return queue_first(engine, queue, &ended) != NULL;
}

/**
 * reader_take() - Take a queue's first packet out, as the engine is done with it: the reader releases it.
 * @engine: the engine
 * @queue:  the queue, its first packet given by reader_next() and no move or drop asked for since
 */
void reader_take(struct engine *engine, struct queue *queue)
{
	ObtainSemaphore(&engine->queue_lock);
	engine->done[engine->done_count++] = queue_peek(queue)->Private;
	queue_pop(queue);
	ReleaseSemaphore(&engine->queue_lock);
	reader_send(engine, READER_LOOK);
}

/**
 * reader_subtitles() - Make cues (subtitles.h) of the subtitle packets read.
 * @engine: the engine, a film open
 */
void reader_subtitles(struct engine *engine)
{
	BOOL ended;
	const struct DMXPacket *packet;
	if (engine->subtitle_index < 0)
		return; /* none are shown, or those of a SubRip file */
	while ((packet = queue_first(engine, &engine->subtitle_queue, &ended)) != NULL)
	{
		subtitles_add_packet(engine->subtitles, engine->subtitle_codec, packet);
		reader_take(engine, &engine->subtitle_queue);
	}
}

/**
 * queue_stuffed() - Whether a decoder's queue has no room left: queue_lock held.
 * @queue: the queue
 *
 * Return: TRUE when it is full; a dropped one is about to be emptied.
 */
static BOOL queue_stuffed(const struct queue *queue)
{
	return !queue->dropped && queue_full(queue);
}

/**
 * queue_short() - Whether a decoder's queue holds too little: queue_lock held.
 * @engine: the engine
 * @queue:  the queue
 *
 * Return: TRUE for a dropped one, fewer than AHEAD_PACKETS, or less playing time than is to be read ahead.
 */
static BOOL queue_short(const struct engine *engine, const struct queue *queue)
{
	return queue->dropped || queue->count < AHEAD_PACKETS || queue_duration(queue) < engine->ahead_time;
}

/**
 * reading_wanted() - Whether the reader is to read another packet: queue_lock held.
 * @engine: the engine
 *
 * A file can keep the sound far from its pictures.  Then one queue grows while the reader looks for packets for the
 * other, and the reading has to stop when that one is full.
 *
 * Return: TRUE while a decoder's queue holds too little, unless one is full or the film has been read to its end.
 */
BOOL reading_wanted(const struct engine *engine)
{
	const struct queue *video = &engine->video_queue, *audio = &engine->audio_queue;
	BOOL has_video = engine->video_decoder != NULL, has_audio = engine->audio_decoder != NULL;
	if (engine->file_end || (has_video && queue_stuffed(video)) || (has_audio && queue_stuffed(audio)))
		return FALSE;
	return (has_video && queue_short(engine, video)) || (has_audio && queue_short(engine, audio));
}

/**
 * stream_ahead() - How far a stream is read ahead of a time: queue_lock held.
 * @reads: what was noted of its packets
 * @now:   the film's time
 *
 * Return: microseconds, 0 for a stream that is behind; VC_TIME_UNKNOWN when no packet of it was read.
 */
static VCTime stream_ahead(const struct stream_reads *reads, VCTime now)
{
	if (reads->packets == 0)
		return VC_TIME_UNKNOWN;
	return reads->last > now ? reads->last - now : 0;
}

/**
 * reader_ahead() - How far the film is read ahead of what plays.
 * @engine: the engine, a film open
 * @ahead:  filled in
 *
 * What a queue holds would not tell it: a decoder in hardware takes in seconds of video and keeps them itself.  Until
 * the first picture is shown the clock does not stand where the film goes on from yet: a move lands before the time
 * asked for.  The first video packet tells it.
 */
void reader_ahead(struct engine *engine, struct read_ahead *ahead)
{
	BOOL has_video = engine->video_decoder != NULL, has_audio = engine->audio_decoder != NULL;
	VCTime now = clock_now(&engine->clock);
	ObtainSemaphore(&engine->queue_lock);
	const struct reads *reads = &engine->reads;
	if (has_video && !engine->first_shown && reads->video.first != VC_TIME_UNKNOWN)
		now = reads->video.first;
	*ahead = (struct read_ahead){
	    .video = has_video ? stream_ahead(&reads->video, now) : VC_TIME_UNKNOWN,
	    .audio = has_audio ? stream_ahead(&reads->audio, now - engine->audio_delay) : VC_TIME_UNKNOWN,
	    .complete = !reading_wanted(engine),
	};
	ReleaseSemaphore(&engine->queue_lock);
}

/**
 * reader_bytes_take() - Get how many bytes were read since the last call, or since the film was opened or moved in.
 * @engine: the engine
 * @video:  gets those of the video stream
 * @audio:  gets those of the audio stream
 */
void reader_bytes_take(struct engine *engine, ULONG *video, ULONG *audio)
{
	ObtainSemaphore(&engine->queue_lock);
	*video = engine->reads.video.bytes;
	*audio = engine->reads.audio.bytes;
	engine->reads.video.bytes = 0;
	engine->reads.audio.bytes = 0;
	ReleaseSemaphore(&engine->queue_lock);
}

/**
 * reader_titles_start() - Take the station's name and the title the film was opened with.
 * @engine: the engine, engine->file_info filled in
 */
void reader_titles_start(struct engine *engine)
{
	ObtainSemaphore(&engine->queue_lock);
	strcpy(engine->station, engine->file_info.Name);
	strcpy(engine->title, engine->file_info.Title);
	engine->title_count = 0;
	engine->titles_ahead_count = 0;
	ReleaseSemaphore(&engine->queue_lock);
}

/**
 * reader_titles_follow() - Make each title read ahead the current one once the clock reaches its sound.
 * @engine: the engine
 * @now:    the film's time now
 *
 * Return: TRUE when the title changed.
 */
BOOL reader_titles_follow(struct engine *engine, VCTime now)
{
	ULONG count_before = engine->title_count;
	ObtainSemaphore(&engine->queue_lock);
	while (engine->titles_ahead_count != 0)
	{
		const struct title_ahead *next = &engine->titles_ahead[engine->titles_ahead_head];
		if (next->time != VC_TIME_UNKNOWN && next->time > now)
			break;
		if (strcmp(engine->title, next->title) != 0)
		{
			strcpy(engine->title, next->title);
			engine->title_count++;
		}
		engine->titles_ahead_head = (engine->titles_ahead_head + 1) % TITLES_AHEAD;
		engine->titles_ahead_count--;
	}
	ReleaseSemaphore(&engine->queue_lock);
	return engine->title_count != count_before;
}
