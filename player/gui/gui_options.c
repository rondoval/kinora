/* SPDX-License-Identifier: MPL-2.0 */
/*
 * gui_options.c - how films are played, as far as the user has a say in it: the volume and the
 * sound unit, the picture's shape, the overlay, the delays, the subtitles' font and
 * look, the languages preferred, the network, the statistics panel.
 *
 * Each has a function here that notes it in the front and tells the engine.  The controls, the
 * menus, the settings window and ARexx all go through it.  What is noted in gui->settings is kept
 * for later runs (settings.c); the shape, the delays and the panel last until the player quits.
 */
#include <stdio.h>
#include <string.h>
#include <proto/dos.h>

#include "gui_private.h"
#include "../audio/audio_out.h"

#define OWN_FONT "Fonts/DejaVuSans.ttf" /* Kinora's own font, from the program's drawer: the one unless another is chosen */

/* ---- the sound ----------------------------------------------------------------------- */

/**
 * volume_set() - Play louder or softer, and remember it.
 * @gui:    the front
 * @volume: 0 to SETTINGS_VOLUME_FULL; a higher one is brought down to that
 */
void volume_set(struct gui *gui, ULONG volume)
{
	gui->settings.volume = volume > SETTINGS_VOLUME_FULL ? SETTINGS_VOLUME_FULL : volume;
	engine_volume(gui->engine, gui->settings.volume * AUDIO_VOLUME_FULL / SETTINGS_VOLUME_FULL);
}

/**
 * unit_set() - Send the sound to another ahi.device unit, or share it otherwise, and remember it.
 * @gui:    the front
 * @unit:   the unit; one past the last is the last
 * @shared: share it with other programs (6 dB low) rather than take its hardware
 */
void unit_set(struct gui *gui, ULONG unit, BOOL shared)
{
	gui->settings.audio_unit = unit < SETTINGS_UNITS ? unit : SETTINGS_UNITS - 1;
	gui->settings.shared = shared;
	engine_audio_unit(gui->engine, gui->settings.audio_unit, gui->settings.shared);
}

/* ---- the picture --------------------------------------------------------------------- */

/**
 * aspect_set() - Show the picture in another shape.
 * @gui:    the front
 * @width:  the shape's width to its @height; 0 for the film's own; DISPLAY_ASPECT_FILL to stretch it
 * @height: see @width
 */
void aspect_set(struct gui *gui, LONG width, LONG height)
{
	gui->aspect_width = width;
	gui->aspect_height = height;
	engine_aspect(gui->engine, width, height);
}

/**
 * overlay_set() - Show the picture on the display's overlay, or have the decoder write it for the window or the
 * screen, and remember it.
 * @gui:     the front
 * @overlay: on the overlay
 *
 * It counts from the next full screen on, and for the films opened from now
 * on (engine_overlay()).  The window's box leaves the overlay at once, and
 * goes onto it with the next ticks if the film's decoder serves it.  On a
 * machine whose display has no overlay (display_overlay_usable()) the
 * setting is kept and does nothing.
 */
void overlay_set(struct gui *gui, BOOL overlay)
{
	gui->settings.overlay = overlay;
	engine_overlay(gui->engine, overlay && display_overlay_usable());
	box_overlay_tick(gui);
}

/**
 * delays_set() - Put the sound and the subtitles behind the picture, or ahead of it.
 * @gui:       the front
 * @audio:     milliseconds the sound comes later
 * @subtitles: milliseconds the subtitles come later
 */
void delays_set(struct gui *gui, LONG audio, LONG subtitles)
{
	gui->audio_delay = audio;
	gui->subtitle_delay = subtitles;
	engine_delays(gui->engine, (VCTime)audio * MICROSECONDS_PER_MILLISECOND,
	              (VCTime)subtitles * MICROSECONDS_PER_MILLISECOND);
}

/**
 * statistics_toggle() - Show the statistics panel in the picture, or take it away.
 * @gui: the front
 */
void statistics_toggle(struct gui *gui)
{
	gui->statistics_on = !gui->statistics_on;
	engine_statistics(gui->engine, gui->statistics_on, NULL, 0);
}

/* ---- the subtitles ------------------------------------------------------------------- */

/**
 * font_file() - The font file a font's name in the settings stands for.
 * @name: the settings' name: a file; empty for Kinora's own font, in the drawer Fonts beside the program
 * @path: gets the file's path, PATH_SIZE bytes
 *
 * Return: TRUE, FALSE when the path does not fit.
 */
BOOL font_file(CONST_STRPTR name, char *path)
{
	if (name[0] != 0)
	{
		if (strlen((const char *)name) >= PATH_SIZE)
			return FALSE;
		strcpy(path, (const char *)name);
		return TRUE;
	}
	return NameFromLock(GetProgramDir(), (STRPTR)path, PATH_SIZE) && AddPart((STRPTR)path, (CONST_STRPTR)OWN_FONT, PATH_SIZE);
}

/**
 * font_set() - Draw the subtitles with a font, and remember it.
 * @gui:  the front
 * @name: the font file; an empty name is Kinora's own font (font_file())
 *
 * Return: 0, the engine's error when the file is no font; the font before then stays.
 */
LONG font_set(struct gui *gui, CONST_STRPTR name)
{
	char file[PATH_SIZE];
	if (strlen((const char *)name) >= sizeof(gui->settings.font) || !font_file(name, file))
		return ENGINE_ERR_FILE;
	LONG error = engine_subtitle_font(gui->engine, (CONST_STRPTR)file);
	if (error == 0)
		memmove(gui->settings.font, name, strlen((const char *)name) + 1); /* @name may be this very text */
	return error;
}

/**
 * font_set_again() - Draw the subtitles with a font chosen earlier; with Kinora's own when that one is gone meanwhile.
 * @gui:  the front
 * @name: the font file, empty for Kinora's own
 */
void font_set_again(struct gui *gui, CONST_STRPTR name)
{
	if (font_set(gui, name) != 0)
		font_set(gui, (CONST_STRPTR) "");
}

/**
 * look_set() - Draw the subtitles at another size, or stand them at another distance from the edge, and remember it.
 * @gui:      the front
 * @size:     the size in percent of the normal one; brought into SUBTITLE_SIZE_LEAST to SUBTITLE_SIZE_MOST
 * @distance: the gap from the frame's edge in percent of its rows; brought down to SUBTITLE_DISTANCE_MOST
 */
void look_set(struct gui *gui, ULONG size, ULONG distance)
{
	size = size < SUBTITLE_SIZE_LEAST ? SUBTITLE_SIZE_LEAST : size > SUBTITLE_SIZE_MOST ? SUBTITLE_SIZE_MOST : size;
	distance = distance > SUBTITLE_DISTANCE_MOST ? SUBTITLE_DISTANCE_MOST : distance;
	gui->settings.subtitle_size = size;
	gui->settings.subtitle_distance = distance;
	engine_subtitle_look(gui->engine, size, distance);
}

/* ---- the films to come --------------------------------------------------------------- */

/**
 * languages_set() - Say which languages the next films' audio or subtitle track is chosen by, and remember them.
 * @gui:       the front
 * @kind:      audio or subtitle
 * @languages: their codes, the preferred one first ("pol, eng"), cut to SETTINGS_LANGUAGES_SIZE; empty for none
 */
void languages_set(struct gui *gui, enum engine_track_kind kind, CONST_STRPTR languages)
{
	struct settings *settings = &gui->settings;
	char *kept = kind == ENGINE_TRACK_AUDIO ? settings->audio_languages : settings->subtitle_languages;
	snprintf(kept, SETTINGS_LANGUAGES_SIZE, "%s", (const char *)languages);
	engine_languages(gui->engine, (CONST_STRPTR)settings->audio_languages, (CONST_STRPTR)settings->subtitle_languages);
}

/**
 * network_set() - Say how films by URL are fetched, from the next open or move on, and remember it.
 * @gui:        the front
 * @read_ahead: seconds read ahead of what plays, SETTINGS_READ_AHEAD_LEAST to SETTINGS_READ_AHEAD_MOST
 * @trust_all:  accept a server certificate that does not verify
 */
void network_set(struct gui *gui, ULONG read_ahead, BOOL trust_all)
{
	gui->settings.read_ahead = read_ahead;
	gui->settings.trust_all = trust_all;
	engine_network(gui->engine, read_ahead, trust_all);
}
