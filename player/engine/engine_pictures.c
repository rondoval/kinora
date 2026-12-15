/* SPDX-License-Identifier: MPL-2.0 */
/*
 * engine_pictures.c - the pictures the video decoder has made: they wait for their time, and are
 * shown when the clock reaches it, or dropped.
 *
 * A picture that waits stays in the decoder's own frame: nothing is copied, and the decoder stops
 * when all its frames are out.  That is what keeps it a few pictures ahead and no more.
 *
 * A picture that comes too late is dropped, as showing it would cost time that the pictures after
 * it need.  Whether that is the decoder's fault is what the skip ladder (skip.h) is told.
 */
#include <proto/exec.h>
#include <proto/videocodec.h>

#include "engine_private.h"
#include "trace.h"

#define LATE_LIMIT 120000 /* microseconds behind the clock from which a picture is not shown: some three pictures */

/* Microseconds: a picture's time up to this much before the last one's is a mistake; further back, the film's times
   start anew */
#define RETIME_REACH 1000000

/**
 * pictures_reset() - No picture waits and none was shown: the decoder is closed, and the film's counts are at 0.
 * @engine: the engine
 */
void pictures_reset(struct engine *engine)
{
	engine->ready_head = 0;
	engine->ready_count = 0;
	engine->video_time_last = VC_TIME_UNKNOWN;
	engine->first_shown = FALSE;
	engine->catching_up = FALSE;
	engine->frames_shown = 0;
	engine->frames_dropped = 0;
	engine->frames_decoded_late = 0;
	engine->frames_retimed = 0;
}

/**
 * pictures_release() - Give every waiting picture back to the decoder unshown.
 * @engine: the engine
 */
void pictures_release(struct engine *engine)
{
	while (engine->ready_count != 0)
	{
		VC_ReleaseFrame(engine->video_decoder, engine->ready_frames[engine->ready_head]);
		engine->ready_head = (engine->ready_head + 1) % READY_FRAMES;
		engine->ready_count--;
	}
}

/**
 * pictures_moved() - The film is moved in: give the pictures waiting back, and show the next one as the first.
 * @engine: the engine, its decoder open
 */
void pictures_moved(struct engine *engine)
{
	pictures_release(engine);
	engine->first_shown = FALSE;
	engine->catching_up = TRUE;
	engine->video_time_last = VC_TIME_UNKNOWN;
}

/**
 * frame_retime() - Correct the time of a picture that does not come after the one before it.
 * @engine: the engine
 * @frame:  the picture, just from the decoder
 *
 * The decoder gives its pictures in the order they are shown, so the time of
 * each must be after the last one's.  If it is not, the file or the demuxer
 * got it wrong, for example with two pictures at the same time, and the first
 * of them would be dropped because the second is due as well.  Such a picture
 * gets the last one's time plus the shortest step seen in the stream: the
 * shortest, so that it does not run into the picture after it.  A time more
 * than RETIME_REACH back is no mistake: the film's times start anew there.
 */
static void frame_retime(struct engine *engine, struct VCFrame *frame)
{
	VCTime last = engine->video_time_last;
	VCTime time = frame->Pts;
	if (time == VC_TIME_UNKNOWN)
		return;
	if (last != VC_TIME_UNKNOWN && time > last)
	{
		if (engine->video_step == 0 || time - last < engine->video_step)
			engine->video_step = time - last;
	}
	else if (last != VC_TIME_UNKNOWN && last - time <= RETIME_REACH && engine->video_step != 0)
	{
		time = last + engine->video_step;
		frame->Pts = time;
		engine->frames_retimed++;
	}
	engine->video_time_last = time;
}

/**
 * pictures_add() - Put a picture from the decoder behind those waiting for their time.
 * @engine: the engine
 * @frame:  the picture
 *
 * One more than can wait is given back unshown.
 *
 * It is noted with the picture whether it was decoded late (skip.h): its time
 * has passed on the running clock, and packets wait for the decoder.  When
 * none wait, the reader was too slow, and leaving pictures out would not help.
 */
void pictures_add(struct engine *engine, struct VCFrame *frame)
{
	if (engine->ready_count == READY_FRAMES)
	{
		VC_ReleaseFrame(engine->video_decoder, frame);
		return;
	}
	frame_retime(engine, frame);
	VCTime early = frame->Pts != VC_TIME_UNKNOWN ? frame->Pts - clock_now(&engine->clock) : 0;
	TRACE_VALUE(early >= 0 ? TRACE_ARRIVED : TRACE_ARRIVED_LATE, early >= 0 ? early : -early);
	ULONG slot = (engine->ready_head + engine->ready_count) % READY_FRAMES;
	engine->ready_frames[slot] = frame;
	engine->ready_decoded_late[slot] = early < 0 && engine->clock.running && reader_waiting(engine, &engine->video_queue);
	engine->ready_count++;
}

/**
 * frame_overlay() - Write what is drawn over the picture into its frame: the subtitle of its time, and the statistics
 * panel while it is on.
 * @engine: the engine
 * @frame:  the picture, about to be shown
 *
 * Without a subtitle, what an earlier one left beside the picture is taken away.
 */
static void frame_overlay(struct engine *engine, struct VCFrame *frame)
{
	BOOL shown = engine->subtitle_index != ENGINE_TRACK_OFF && frame->Pts != VC_TIME_UNKNOWN;
	subtitles_draw(engine->subtitles, shown ? frame->Pts - engine->subtitle_delay : VC_TIME_UNKNOWN, frame, frame->Format);
	if (engine->statistics.panel_on)
		subtitles_draw_panel(engine->subtitles, engine->statistics.text, engine->statistics.text_version, frame, frame->Format);
}

/**
 * frame_count() - Count a picture as shown or dropped.
 * @engine:       the engine
 * @shown:        it was shown
 * @decoded_late: it was decoded late (skip.h); if it was dropped, it counts for the skip ladder
 *
 * After a move the sound may start a little later than the first picture's
 * time, and the pictures between are late: they are not counted as dropped,
 * until a picture other than the first comes in time.
 */
static void frame_count(struct engine *engine, BOOL shown, BOOL decoded_late)
{
	if (shown)
	{
		engine->frames_shown++;
		if (engine->first_shown)
			engine->catching_up = FALSE;
		return;
	}
	if (engine->catching_up)
		return;
	engine->frames_dropped++;
	if (decoded_late)
	{
		engine->frames_decoded_late++;
		skip_picture_dropped(&engine->skip, clock_wall());
	}
}

/**
 * ready_take() - Take the first waiting picture: show it, or give it back to the decoder unshown.
 * @engine: the engine, a picture waiting
 * @show:   show it; else it is dropped as too late
 *
 * The first picture after the file was opened or moved in says where the
 * film goes on from, and starts the clock where no sound does.
 */
static void ready_take(struct engine *engine, BOOL show)
{
	struct VCFrame *frame = engine->ready_frames[engine->ready_head];
	BOOL decoded_late = engine->ready_decoded_late[engine->ready_head];
	engine->ready_head = (engine->ready_head + 1) % READY_FRAMES;
	engine->ready_count--;
	VCTime time = frame->Pts;
	BOOL shown = show && engine->decoder_sized;
	if (shown)
	{
		stats_count_frame(engine, frame);
		display_bars_black(engine->display, frame); /* before anything is written into them */
		frame_overlay(engine, frame);
		display_show(engine->display, frame); /* the display's from here */
	}
	else
	{
		VC_ReleaseFrame(engine->video_decoder, frame);
	}
	frame_count(engine, shown, decoded_late);
	if (!engine->first_shown)
	{
		engine->first_shown = TRUE;
		if (time != VC_TIME_UNKNOWN)
			clock_place(&engine->clock, time); /* a move lands on a key frame before the time asked for: on from there */
		film_clock_start(engine);
	}
}

/**
 * frame_late() - Whether the first waiting picture comes too late to be shown.
 * @engine: the engine
 * @frame:  the picture, its time come
 * @now:    the film's time
 *
 * Return: TRUE when the picture behind it is due as well, or it is further behind the clock than LATE_LIMIT.
 */
static BOOL frame_late(const struct engine *engine, const struct VCFrame *frame, VCTime now)
{
	const struct VCFrame *next = engine->ready_frames[(engine->ready_head + 1) % READY_FRAMES];
	if (engine->ready_count > 1 && next->Pts != VC_TIME_UNKNOWN && next->Pts <= now)
		return TRUE;
	return frame->Pts != VC_TIME_UNKNOWN && now - frame->Pts > LATE_LIMIT;
}

/**
 * pictures_show() - Show the waiting pictures whose time has come.
 * @engine: the engine
 *
 * The first picture after an open or a seek is shown at once, playing or
 * not.  A picture whose successor is due as well is dropped, and so is one
 * further behind the clock than LATE_LIMIT: showing costs time, and only
 * pictures not shown let the video catch the clock up again.  For a picture
 * not yet due the engine's timer is set.  While the display is busy with the
 * last picture nothing is shown; it signals the engine when it is done.
 */
void pictures_show(struct engine *engine)
{
	while (engine->ready_count != 0 && !display_busy(engine->display))
	{
		const struct VCFrame *frame = engine->ready_frames[engine->ready_head];
		if (!engine->first_shown)
		{
			ready_take(engine, TRUE);
			continue;
		}
		if (engine->state != ENGINE_PLAYING)
			break;
		VCTime now = clock_now(&engine->clock);
		if (frame->Pts != VC_TIME_UNKNOWN && frame->Pts > now)
		{
			engine_wake_in(engine, frame->Pts - now);
			break;
		}
		BOOL late = frame_late(engine, frame, now);
		TRACE_TAKEN(!late, frame->Pts, now);
		ready_take(engine, !late);
	}
}
