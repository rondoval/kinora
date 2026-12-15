/* SPDX-License-Identifier: MPL-2.0 */
/*
 * gui_tracks.c - the open film's audio and subtitle tracks and its chapters: the lists the menus
 * and ARexx show them from, and another track chosen.
 *
 * The engine gives titles in UTF-8, as the film has them.  The screen's fonts and ARexx scripts
 * want ISO-8859-1, so the lists have them in that.
 */
#include "gui_private.h"
#include "utf8.h"

/**
 * tracks_take() - List the film's audio and subtitle tracks in gui->tracks, as they are now.
 * @gui: the front
 */
void tracks_take(struct gui *gui)
{
	gui->track_count = engine_tracks(gui->engine, gui->tracks, ENGINE_TRACKS);
	for (ULONG i = 0; i < gui->track_count; i++)
		utf8_to_latin1(gui->tracks[i].title, gui->tracks[i].title, sizeof(gui->tracks[i].title));
}

/**
 * chapters_take() - List the film's chapters in gui->chapters.
 * @gui: the front
 */
void chapters_take(struct gui *gui)
{
	gui->chapter_count = engine_chapters(gui->engine, gui->chapters, ENGINE_CHAPTERS);
	for (ULONG i = 0; i < gui->chapter_count; i++)
		utf8_to_latin1(gui->chapters[i].title, gui->chapters[i].title, sizeof(gui->chapters[i].title));
}

/**
 * track_choose() - Play another audio track, or show other subtitles, and mark it in the menus.
 * @gui:    the front
 * @kind:   audio or subtitle
 * @stream: the track, ENGINE_TRACK_OFF or ENGINE_TRACK_FILE
 *
 * Return: 0, or the engine's error.
 */
LONG track_choose(struct gui *gui, enum engine_track_kind kind, LONG stream)
{
	LONG error = engine_select(gui->engine, kind, stream);
	menus_make(gui);
	return error;
}

/**
 * track_cycle() - Go on to the film's next track of a kind.
 * @gui:  the front
 * @kind: audio or subtitle
 *
 * Behind the last subtitle track comes "off"; behind the last audio track the first.
 */
void track_cycle(struct gui *gui, enum engine_track_kind kind)
{
	LONG first = ENGINE_TRACK_OFF, next = ENGINE_TRACK_OFF;
	BOOL passed = FALSE;
	tracks_take(gui);
	for (ULONG i = 0; i < gui->track_count; i++)
	{
		const struct engine_track *track = &gui->tracks[i];
		if (track->kind != kind)
			continue;
		if (first == ENGINE_TRACK_OFF)
			first = track->stream;
		if (passed && next == ENGINE_TRACK_OFF)
			next = track->stream;
		passed = passed || track->selected;
	}
	if (next == ENGINE_TRACK_OFF && (kind == ENGINE_TRACK_AUDIO || !passed))
		next = first;
	track_choose(gui, kind, next);
}
