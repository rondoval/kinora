/* SPDX-License-Identifier: MPL-2.0 */
/*
 * gui_rexx_options.c - the ARexx commands that set how films are played, as the settings window and
 * the menus do: each through its function in gui_options.c.
 *
 * Where the settings window shows what was set, it is brought up to it.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gui_rexx.h"

#define MODE_TEXT_SIZE 16 /* a screen mode as SCREENMODE answers it, with its NUL */

/**
 * number_or() - The number a command's argument names, or the one in use.
 * @argument: the number, or nothing
 * @now:      the one in use
 *
 * Return: the number.
 */
static ULONG number_or(const char *argument, ULONG now)
{
	return argument[0] != 0 ? (ULONG)strtol(argument, NULL, 10) : now;
}

/**
 * run_unit() - UNIT n [SHARED]: send the sound to another ahi.device unit.
 * @gui:      the front
 * @argument: the unit, and SHARED to share it with other programs (6 dB low) rather than take its hardware
 * @result:   unused
 */
static void run_unit(struct gui *gui, const char *argument, char *result)
{
	(void)result;
	unit_set(gui, (ULONG)strtol(argument, NULL, 10), strstr(argument, "SHARED") != NULL || strstr(argument, "shared") != NULL);
	settings_window_show(gui);
}

/**
 * run_volume() - VOLUME n: set the level.
 * @gui:      the front
 * @argument: 0 to 100
 * @result:   unused
 */
static void run_volume(struct gui *gui, const char *argument, char *result)
{
	(void)result;
	volume_set(gui, (ULONG)strtol(argument, NULL, 10));
}

/**
 * run_aspect() - ASPECT width height: show the picture in another shape; 0 0 for the film's own, -1 0 to stretch.
 * @gui:      the front
 * @argument: the two numbers
 * @result:   unused
 */
static void run_aspect(struct gui *gui, const char *argument, char *result)
{
	(void)result;
	LONG width, height;
	rexx_two_numbers(argument, &width, &height);
	aspect_set(gui, width, height);
	menus_make(gui);
}

/**
 * run_delay() - DELAY audio_ms subtitle_ms: put the sound and the subtitles behind the picture.
 * @gui:      the front
 * @argument: the two numbers
 * @result:   unused
 */
static void run_delay(struct gui *gui, const char *argument, char *result)
{
	(void)result;
	LONG audio, subtitles;
	rexx_two_numbers(argument, &audio, &subtitles);
	delays_set(gui, audio, subtitles);
	menus_make(gui);
}

/**
 * run_font() - FONT file: draw the subtitles with a font file; without a file, with Kinora's own.
 * @gui:      the front
 * @argument: the file, or nothing
 * @result:   gets 0, or the engine's error
 */
static void run_font(struct gui *gui, const char *argument, char *result)
{
	sprintf(result, "%ld", (long)font_set(gui, (CONST_STRPTR)argument));
	settings_window_show(gui);
}

/**
 * run_subtitle_size() - SUBTITLESIZE [percent]: the subtitles' size, in percent of the normal one; with a number, set
 *                       first (within 50 and 200).
 * @gui:      the front
 * @argument: nothing, or the size
 * @result:   gets the size in use
 */
static void run_subtitle_size(struct gui *gui, const char *argument, char *result)
{
	look_set(gui, number_or(argument, gui->settings.subtitle_size), gui->settings.subtitle_distance);
	sprintf(result, "%lu", (unsigned long)gui->settings.subtitle_size);
	settings_window_show(gui);
}

/**
 * run_subtitle_distance() - SUBTITLEDISTANCE [percent]: the subtitles' gap from the frame's edge, in percent of its
 *                           rows; with a number, set first (up to 30).
 * @gui:      the front
 * @argument: nothing, or the distance
 * @result:   gets the distance in use
 */
static void run_subtitle_distance(struct gui *gui, const char *argument, char *result)
{
	look_set(gui, gui->settings.subtitle_size, number_or(argument, gui->settings.subtitle_distance));
	sprintf(result, "%lu", (unsigned long)gui->settings.subtitle_distance);
	settings_window_show(gui);
}

/**
 * languages_command() - AUDIOLANGUAGES and SUBTITLELANGUAGES: set one of the lists of languages preferred, and answer
 * it.
 * @gui:      the front
 * @kind:     the audio track's or the subtitles'
 * @argument: the languages' codes, the preferred one first ("pol, eng"), from the next film on; NONE for none; nothing
 *            leaves the list as it is
 * @result:   gets the list in use
 */
static void languages_command(struct gui *gui, enum engine_track_kind kind, const char *argument, char *result)
{
	if (argument[0] != 0)
		languages_set(gui, kind, (CONST_STRPTR)(stricmp(argument, "NONE") == 0 ? "" : argument));
	strcpy(result, kind == ENGINE_TRACK_AUDIO ? gui->settings.audio_languages : gui->settings.subtitle_languages);
	settings_window_show(gui);
}

/**
 * run_audio_languages() - AUDIOLANGUAGES [list|NONE]: the languages preferred for the audio track.
 * @gui:      the front
 * @argument: nothing, the list, or NONE
 * @result:   gets the list in use
 */
static void run_audio_languages(struct gui *gui, const char *argument, char *result)
{
	languages_command(gui, ENGINE_TRACK_AUDIO, argument, result);
}

/**
 * run_subtitle_languages() - SUBTITLELANGUAGES [list|NONE]: the languages preferred for the subtitles.
 * @gui:      the front
 * @argument: nothing, the list, or NONE
 * @result:   gets the list in use
 */
static void run_subtitle_languages(struct gui *gui, const char *argument, char *result)
{
	languages_command(gui, ENGINE_TRACK_SUBTITLE, argument, result);
}

/**
 * run_screen_mode() - SCREENMODE [WORKBENCH|id]: the full screen's mode; with a word, the Workbench's or a display ID
 *                     taken first (one the full screen cannot be in is refused).
 * @gui:      the front
 * @argument: nothing, WORKBENCH, or the ID (0x for hexadecimal)
 * @result:   gets "setting mode": the setting, WORKBENCH or the ID chosen, and the mode the full screen opens in
 */
static void run_screen_mode(struct gui *gui, const char *argument, char *result)
{
	if (stricmp(argument, "WORKBENCH") == 0)
		gui->settings.screen_mode = SETTINGS_WORKBENCH_MODE;
	else if (argument[0] != 0 && display_mode_usable((ULONG)strtoul(argument, NULL, 0)))
		gui->settings.screen_mode = (ULONG)strtoul(argument, NULL, 0);
	char setting[MODE_TEXT_SIZE] = "WORKBENCH";
	if (gui->settings.screen_mode != SETTINGS_WORKBENCH_MODE)
		sprintf(setting, "0x%08lx", (unsigned long)gui->settings.screen_mode);
	sprintf(result, "%s 0x%08lx", setting, (unsigned long)full_screen_mode(gui));
	settings_window_show(gui);
}

/**
 * run_overlay() - OVERLAY [ON|OFF]: whether the picture goes onto the display's overlay where it can; with a word,
 *                 that set first.
 * @gui:      the front
 * @argument: nothing, ON or OFF
 * @result:   gets "setting usable shown", each 1 or 0: the setting, whether this machine's display has an overlay, and
 *            whether the picture is shown on it now, in the window or on the full screen
 */
static void run_overlay(struct gui *gui, const char *argument, char *result)
{
	if (stricmp(argument, "ON") == 0 || stricmp(argument, "OFF") == 0)
		overlay_set(gui, stricmp(argument, "ON") == 0);
	sprintf(result, "%d %d %d", gui->settings.overlay != 0, display_overlay_usable() != 0, picture_on_overlay(gui) != 0);
	settings_window_show(gui);
}

/**
 * run_settings() - SETTINGS [SAVE|CANCEL]: open the settings window; with a word, do what its button does.
 * @gui:      the front
 * @argument: nothing, SAVE (keep the settings for later runs, close the window) or CANCEL (put back what the window
 *            opened with, close it)
 * @result:   gets 1 while the window is open, else 0
 */
static void run_settings(struct gui *gui, const char *argument, char *result)
{
	if (stricmp(argument, "SAVE") == 0)
	{
		settings_save(&gui->settings);
		settings_window_close(gui, TRUE);
	}
	else if (stricmp(argument, "CANCEL") == 0)
		settings_window_close(gui, FALSE);
	else
		settings_window_open(gui);
	sprintf(result, "%d", gui->settings_window.window != NULL);
}

/* The commands, by their word */
const struct rexx_command option_commands[] = {
    {"UNIT",              run_unit},
    {"VOLUME",            run_volume},
    {"ASPECT",            run_aspect},
    {"DELAY",             run_delay},
    {"FONT",              run_font},
    {"SUBTITLESIZE",      run_subtitle_size},
    {"SUBTITLEDISTANCE",  run_subtitle_distance},
    {"AUDIOLANGUAGES",    run_audio_languages},
    {"SUBTITLELANGUAGES", run_subtitle_languages},
    {"SCREENMODE",        run_screen_mode},
    {"OVERLAY",           run_overlay},
    {"SETTINGS",          run_settings},
    {NULL, NULL},
};
