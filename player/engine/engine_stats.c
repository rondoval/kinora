/* SPDX-License-Identifier: MPL-2.0 */
/*
 * engine_stats.c - the statistics: what is counted while a film plays, summed up once a second.
 *
 * engine_stats_text.c writes them as text, for the ARexx command STATISTICS and for the panel drawn
 * into the picture.  This file keeps the panel's text, and has it written anew every second.
 */
#include <string.h>

#include "engine_private.h"

#define BITS_PER_BYTE 8

/**
 * stats_reset() - Start counting anew, for a file just opened.
 * @engine: the engine
 */
void stats_reset(struct engine *engine)
{
	BOOL shown = engine->statistics.panel_on;
	memset(&engine->statistics, 0, sizeof(engine->statistics));
	engine->statistics.panel_on = shown;
	engine->statistics.second_start = clock_wall();
	engine->statistics.seek_target = VC_TIME_UNKNOWN;
}

/**
 * stats_count_frame() - Count a picture shown.
 * @engine: the engine
 * @frame:  the picture, about to be shown
 *
 * With the clock running, how far behind its time the picture is shown is
 * counted too.  pictures_show() takes a picture only once its time has come,
 * so every one is behind by something, never ahead: what is measured is how
 * much, from its time to the engine starting to show it.  That holds the
 * timer's wake-up, the display still busy with the picture before and the
 * engine's other work; the subtitles' drawing and the display's own work
 * come after.  Pictures too late to show never get here: they are dropped
 * and counted apart (frame_count()).
 */
void stats_count_frame(struct engine *engine, const struct VCFrame *frame)
{
	struct statistics *statistics = &engine->statistics;
	statistics->frames++;
	statistics->picture_rect = frame->Crop;
	statistics->frame_width = frame->Width;
	statistics->frame_height = frame->Height;
	if (frame->Pts == VC_TIME_UNKNOWN || !engine->clock.running)
		return;
	VCTime behind = clock_now(&engine->clock) - frame->Pts;
	statistics->behind_sum += behind;
	statistics->behind_measured++;
	if (behind > statistics->behind_most)
		statistics->behind_most = behind;
}

/**
 * panel_write() - Write the panel's text anew.
 * @engine: the engine
 */
static void panel_write(struct engine *engine)
{
	struct statistics *statistics = &engine->statistics;
	stats_write(engine, statistics->text, sizeof(statistics->text), FALSE);
	statistics->text_version++;
}

/**
 * stats_panel_show() - Show or hide the panel, from the next picture on.
 * @engine: the engine
 * @on:     show it
 *
 * Return: TRUE when that is a change.
 */
BOOL stats_panel_show(struct engine *engine, BOOL on)
{
	if (engine->statistics.panel_on == on)
		return FALSE;
	engine->statistics.panel_on = on;
	panel_write(engine);
	return TRUE;
}

/**
 * stats_tick() - Sum up the second that has passed, if one has, and write the panel's text anew.
 * @engine: the engine
 */
void stats_tick(struct engine *engine)
{
	struct statistics *statistics = &engine->statistics;
	VCTime passed = clock_wall() - statistics->second_start;
	if (passed < MICROSECONDS_PER_SECOND)
		return;
	unsigned long long ms = (unsigned long long)(passed / MICROSECONDS_PER_MILLISECOND);
	ULONG video_bytes, audio_bytes;
	reader_bytes_take(engine, &video_bytes, &audio_bytes);

	VCTime behind_mean = 0;
	if (statistics->behind_measured != 0)
		behind_mean = statistics->behind_sum / (VCTime)statistics->behind_measured;
	statistics->last_rate = (ULONG)((unsigned long long)statistics->frames * RATE_HUNDREDTHS * MILLISECONDS_PER_SECOND / ms);
	statistics->last_behind_mean = (LONG)(behind_mean / MICROSECONDS_PER_MILLISECOND);
	statistics->last_behind_most = (LONG)(statistics->behind_most / MICROSECONDS_PER_MILLISECOND);
	statistics->last_video_kbps = (ULONG)((unsigned long long)video_bytes * BITS_PER_BYTE / ms);
	statistics->last_audio_kbps = (ULONG)((unsigned long long)audio_bytes * BITS_PER_BYTE / ms);
	statistics->frames = 0;
	statistics->behind_sum = 0;
	statistics->behind_measured = 0;
	statistics->behind_most = 0;
	statistics->second_start += passed;
	if (statistics->panel_on)
		panel_write(engine);
}
