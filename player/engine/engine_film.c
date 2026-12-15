/* SPDX-License-Identifier: MPL-2.0 */
/*
 * engine_film.c - a film's life in the engine: opened, played, moved in, ended, closed.
 *
 * What a film is doing is engine->state:
 *
 * 1. ENGINE_OPENING: the reader opens it (film_load()).  Each pass looks whether it is done
 *    (opening_follow()).  If the film did not open, the engine stands empty again, and
 *    engine->error says why.
 * 2. ENGINE_PAUSED or ENGINE_PLAYING: it is open, with its decoders made, and stands still or runs
 *    (film_run()).  A pass decodes ahead in both, but only a running film's clock lets its
 *    pictures come due.
 * 3. ENGINE_ENDED: it was played to its end.  A move in it (film_seek()) makes it ENGINE_PAUSED.
 * 4. ENGINE_EMPTY: it is closed (film_unload()).
 *
 * The front is signalled at whatever happens without its asking: the film has opened or failed to,
 * it has ended, another title plays, something fails.
 */
#include <string.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/demuxer.h>

#include "engine_private.h"
#include "trace.h"

/**
 * film_is_open() - Whether a film is open, not just opening.
 * @engine: the engine
 *
 * Return: TRUE while there is one, whatever it is doing; engine->source and engine->file_info are good then.
 */
BOOL film_is_open(const struct engine *engine)
{
	return engine->state != ENGINE_EMPTY && engine->state != ENGINE_OPENING;
}

/**
 * film_by_url() - Whether the film comes over the network.
 * @engine: the engine, a film open
 *
 * Return: TRUE for one opened by URL, and for an HLS playlist in a file that names addresses.
 */
BOOL film_by_url(const struct engine *engine)
{
	return (engine->file_info.Flags & DMXIF_Network) != 0;
}

/* ---- running and standing still ------------------------------------------------------- */

/**
 * film_clock_start() - Start the clock, if the engine is playing and the clock can start.
 * @engine: the engine
 *
 * With sound the clock waits for the audio output to say where the sound is.
 * Without, or where the film has none (engine->sound_later), it starts once the
 * first picture is shown, at that picture's time.
 * While the film buffers it does not start; buffer_follow() calls this again
 * when that is over.
 */
void film_clock_start(struct engine *engine)
{
	if (engine->state != ENGINE_PLAYING || engine->buffering)
		return;
	if (engine->audio_out != NULL)
		audio_out_run(engine->audio_out, TRUE);
	if (engine->audio_decoder != NULL && !engine->audio_done && !engine->sound_later)
		clock_run(&engine->clock, TRUE);
	else if (engine->video_decoder == NULL || engine->first_shown)
		clock_run(&engine->clock, FALSE);
}

/**
 * film_clock_stop() - Stop the clock and the sound; the picture shown stays.
 * @engine: the engine
 */
void film_clock_stop(struct engine *engine)
{
	clock_stop(&engine->clock);
	if (engine->audio_out != NULL)
		audio_out_run(engine->audio_out, FALSE);
}

/**
 * stand_still() - Stop the clock and the sound.
 * @engine: the engine
 * @state:  what the engine is doing from now: ENGINE_PAUSED or ENGINE_ENDED
 */
static void stand_still(struct engine *engine, enum engine_state state)
{
	engine->state = state;
	film_clock_stop(engine);
}

/**
 * film_run() - Run or stand still.
 * @engine: the engine
 * @run:    run
 *
 * A film that has ended stays ended until it is moved in; one that still opens
 * does what was asked last once it is open (opening_follow()).  Pictures late
 * just after the start do not make the decoder skip (video_calm()).
 */
void film_run(struct engine *engine, BOOL run)
{
	engine->play_wanted = run;
	if (!film_is_open(engine) || engine->state == ENGINE_ENDED)
		return;
	if (!run)
	{
		stand_still(engine, ENGINE_PAUSED);
		return;
	}
	if (engine->state != ENGINE_PLAYING)
		video_calm(engine); /* the clock starts again: what is late meanwhile is the start's */
	engine->state = ENGINE_PLAYING;
	film_clock_start(engine);
}

/**
 * film_seek() - Move to a time, or to the key frame at or before it.
 * @engine: the engine
 * @time:   the film's time
 * @exact:  to the time itself
 *
 * The reader makes the move (reader_move()) to the key frame at or before
 * the time; until then the queues count as empty.  The decoder starts at
 * that key frame.  A move to the time passes the pictures up to it over
 * (engine_pictures.c), the B-pictures among them not even decoded
 * (engine_video.c), and the sound with them (engine_audio.c): the film goes on
 * from the time itself, and the clock stays there.  A move to the key frame
 * shows its picture at once, which moves the clock to its time.  A film that
 * has ended stands still at the new place.
 *
 * Return: 0 or ENGINE_ERR_SEEK.
 */
LONG film_seek(struct engine *engine, VCTime time, BOOL exact)
{
	if (!film_is_open(engine) || !engine->file_info.Seekable)
		return ENGINE_ERR_SEEK;
	if (engine->error != ENGINE_ERR_VIDEO)
	{
		engine->error = 0; /* a read failed: the move tries the server or the disk again, and may work */
		engine->error_cause = 0;
	}
	buffer_begin(engine);
	reader_move(engine, time);
	engine->move_target = exact ? time : VC_TIME_UNKNOWN;
	engine->move_skipping = exact;
	engine->statistics.seek_target = time;
	video_flush(engine);
	audio_flush(engine);
	if (engine->state == ENGINE_ENDED)
		engine->state = ENGINE_PAUSED;
	clock_set(&engine->clock, time);
	film_clock_start(engine);
	return 0;
}

/**
 * film_reseek() - Start again from where the film is.
 * @engine: the engine
 *
 * After something changed that the decoders cannot take in passing: another
 * track, another sound unit, another place for a film that stands still.
 * A film that cannot be moved in plays on from what was read.  Its clock may
 * have waited for a sound that is gone now, so it is started again.
 */
void film_reseek(struct engine *engine)
{
	if (film_seek(engine, clock_now(&engine->clock), TRUE) != 0)
		film_clock_start(engine);
}

/* ---- opening and closing --------------------------------------------------------------- */

/**
 * film_unload() - Close the film, its decoders and its subtitles, or end its opening: the engine stands empty.
 * @engine: the engine
 */
void film_unload(struct engine *engine)
{
	video_close(engine);
	audio_close(engine);
	reader_end(engine);
	subtitles_flush(engine->subtitles);
	engine->subtitle_index = ENGINE_TRACK_OFF;
	if (engine->state != ENGINE_EMPTY)
		display_clear(engine->display);
	engine->state = ENGINE_EMPTY;
	engine->buffering = FALSE;
	engine->buffer_count = 0;
	clock_set(&engine->clock, 0);
	memset(&engine->pending_samples, 0, sizeof(engine->pending_samples));
}

/**
 * opening_start() - Have the reader open the film engine->film_name.
 * @engine: the engine, no film open
 *
 * Return: 0, the engine ENGINE_OPENING; or ENGINE_ERR_NOMEM when the reader could not be started.
 */
static LONG opening_start(struct engine *engine)
{
	BOOL started = reader_start(engine);
	if (started)
		engine->state = ENGINE_OPENING;
	engine->move_target = VC_TIME_UNKNOWN; /* the film starts at its first picture */
	engine->move_skipping = FALSE;
	engine->error = started ? 0 : ENGINE_ERR_NOMEM;
	engine->error_cause = 0;
	return engine->error;
}

/**
 * film_load() - Open a film; it stands still at its first picture then.
 * @engine:        the engine, no film open
 * @name:          the film's path or address
 * @from:          where it starts
 * @keep_playlist: keep a playlist the address answers with for the front (engine_playlist())
 *
 * The reader opens it meanwhile: the film is ENGINE_OPENING until opening_follow() signals the front.
 *
 * Return: 0; ENGINE_ERR_FILE for a name too long, or ENGINE_ERR_NOMEM: no film opens then.
 */
LONG film_load(struct engine *engine, CONST_STRPTR name, VCTime from, BOOL keep_playlist)
{
	stats_reset(engine);
	variant_forget(engine);
	if (strlen((const char *)name) >= sizeof(engine->film_name))
	{
		engine->error = ENGINE_ERR_FILE;
		engine->error_cause = ERROR_INVALID_COMPONENT_NAME;
		return ENGINE_ERR_FILE;
	}
	strcpy(engine->film_name, (const char *)name);
	FreeVec(engine->playlist_text); /* one the front did not take */
	engine->playlist_text = NULL;
	engine->keep_playlist = keep_playlist;
	engine->open_from = from;
	engine->play_wanted = FALSE;
	return opening_start(engine);
}

/**
 * variant_replace() - The video decoder refused the film: if it is an HLS film with another variant to try, open that
 * one in its place (engine_variant.c).
 * @engine: the engine, the film open
 *
 * Return: TRUE when the film was closed for it: it opens again, or the front was told that there was no memory for
 * that.  FALSE when there is nothing else to try.
 */
static BOOL variant_replace(struct engine *engine)
{
	if (!variant_refuse(engine))
		return FALSE;
	film_unload(engine);
	if (opening_start(engine) != 0)
		Signal(engine->setup.listener, engine->setup.signal);
	return TRUE;
}

/**
 * film_error() - The engine's error for a film that demuxer.library did not open, or could not read on.
 * @demuxer_error: the library's, a DMXERR_*
 *
 * Return: ENGINE_ERR_FORMAT, ENGINE_ERR_SEEK, ENGINE_ERR_NOMEM, ENGINE_ERR_NETWORK or ENGINE_ERR_PLAYLIST; for any
 * other reason ENGINE_ERR_FILE.
 */
static LONG film_error(LONG demuxer_error)
{
	switch (demuxer_error)
	{
	case DMXERR_FORMAT:
		return ENGINE_ERR_FORMAT;
	case DMXERR_SEEK:
		return ENGINE_ERR_SEEK;
	case DMXERR_PLAYLIST:
		return ENGINE_ERR_PLAYLIST;
	case DMXERR_NETWORK:
		return ENGINE_ERR_NETWORK;
	case DMXERR_NOMEM:
		return ENGINE_ERR_NOMEM;
	default:
		return ENGINE_ERR_FILE;
	}
}

/**
 * film_ready() - The reader has opened the film: choose its streams and make the decoders.
 * @engine: the engine, ENGINE_OPENING
 *
 * The film stands still from then on, and shows its first picture.
 *
 * Return: 0 or the ENGINE_ERR_* of what failed.
 */
static LONG film_ready(struct engine *engine)
{
	engine->state = ENGINE_PAUSED;
	engine->file_info = (struct DMXInfo){.Size = sizeof(engine->file_info)};
	DMX_GetInfo(engine->source, &engine->file_info);
	LONG error = tracks_choose(engine);
	if (error == 0)
	{
		buffer_begin(engine);
		reader_titles_start(engine);
		error = video_open(engine);
	}
	if (error == 0)
		audio_open(engine);
	if (error == 0 && engine->video_decoder == NULL && engine->audio_decoder == NULL)
		error = ENGINE_ERR_NOSTREAM;
	return error;
}

/**
 * opening_follow() - Once the reader has opened the film, or failed to, go on from there and signal the front.
 * @engine: the engine, ENGINE_OPENING
 *
 * An open film plays if the front has asked for that meanwhile.  A failure is kept in engine->error and
 * engine->error_cause, for engine_status() and engine_failure().
 */
static void opening_follow(struct engine *engine)
{
	enum reader_open opened = reader_opened(engine);
	if (opened == READER_OPENING)
		return;
	LONG error;
	if (opened == READER_OPENED)
		error = film_ready(engine);
	else
	{
		error = film_error(engine->open_error);
		engine->error_cause = engine->open_cause;
	}
	if (error == ENGINE_ERR_VIDEO && variant_replace(engine))
		return;
	if (error != 0)
	{
		film_unload(engine); /* engine->error_cause stays: the front asks why next */
		engine->error = error;
	}
	else
	{
		if (engine->open_from > 0)
			film_seek(engine, engine->open_from, TRUE); /* a film that cannot be moved in starts at its beginning */
		reader_wake(engine); /* the decoders want packets now */
		if (engine->play_wanted)
			film_run(engine, TRUE);
	}
	Signal(engine->setup.listener, engine->setup.signal);
}

/* ---- playing on ------------------------------------------------------------------------ */

/**
 * played_out() - Whether everything of the file has been shown and heard.
 * @engine: the engine
 *
 * Return: TRUE at the file's end with both decoders empty and the sound output's ring played.
 */
static BOOL played_out(struct engine *engine)
{
	if (!engine->file_end)
		return FALSE;
	BOOL video_over = engine->video_decoder == NULL || (engine->video_done && engine->ready_count == 0);
	BOOL ring_empty = engine->audio_out == NULL || audio_out_queued(engine->audio_out) == 0;
	BOOL audio_over = engine->audio_decoder == NULL || (engine->audio_done && !engine->pending_held && ring_empty);
	return video_over && audio_over;
}

/**
 * read_failure_take() - Make the engine's error of a read or a move that failed, on the disk or the network.
 * @engine: the engine, a film open
 *
 * The front tells the user at once; what was read before still plays out.
 */
static void read_failure_take(struct engine *engine)
{
	if (!engine->file_end || engine->error != 0)
		return;
	ObtainSemaphore(&engine->queue_lock);
	if (engine->read_error != 0)
	{
		engine->error = film_error(engine->read_error);
		engine->error_cause = engine->read_cause;
	}
	ReleaseSemaphore(&engine->queue_lock);
}

/**
 * open_film_pass() - One pass over an open film: the subtitles read, both decoders, and what came of it.
 * @engine: the engine, a film open
 *
 * The reader fills the queues meanwhile and wakes the engine for another pass
 * as it does.  The front is signalled when the film ends, its title changes or
 * something fails.
 */
static void open_film_pass(struct engine *engine)
{
	LONG error_before = engine->error;
	TRACE_T0(started);
	read_failure_take(engine);
	buffer_follow(engine);
	reader_subtitles(engine);
	TRACE_T0(heard);
	audio_pump(engine);
	TRACE_ADD(TRACE_AUDIO, heard);
	TRACE_T0(seen);
	video_pump(engine);
	TRACE_ADD(TRACE_VIDEO, seen);
	TRACE_ADD(TRACE_PASS, started);

	/* Some decoders refuse a film only when they see its first picture; video_shape is what they say of it */
	BOOL video_failed = engine->error == ENGINE_ERR_VIDEO && error_before != ENGINE_ERR_VIDEO;
	if (video_failed && engine->video_shape.Crop.Width == 0 && variant_replace(engine))
		return;

	trace_report();
	stats_tick(engine);
	BOOL ended = engine->state == ENGINE_PLAYING && played_out(engine);
	BOOL titled = reader_titles_follow(engine, clock_now(&engine->clock));
	if (ended)
		stand_still(engine, ENGINE_ENDED);
	if (ended || titled || engine->error != error_before)
		Signal(engine->setup.listener, engine->setup.signal);
}

/**
 * film_pass() - One pass over the film there is: see whether it has opened, or play it on.
 * @engine: the engine
 */
void film_pass(struct engine *engine)
{
	if (engine->state == ENGINE_OPENING)
		opening_follow(engine);
	else if (engine->state != ENGINE_EMPTY)
		open_film_pass(engine);
}
