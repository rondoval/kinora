/* SPDX-License-Identifier: MPL-2.0 */
/*
 * gui_rexx_player.c - the ARexx commands for the player, the film and the playlist: those that do
 * something, as the windows and the menus do, and those that answer how things stand.
 */
#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <proto/intuition.h>

#include "gui_rexx.h"
#include "utf8.h"

static const char *const state_words[] = {"EMPTY", "PAUSED", "PLAYING", "ENDED", "OPENING"}; /* by enum engine_state */

/* ---- answers of several lines -------------------------------------------------------- */

/* An answer of several lines, while it is written */
struct answer_lines
{
	char *text;  /* the command's result, REXX_RESULT_SIZE bytes */
	size_t used; /* the characters written so far */
};

static BOOL line_add(struct answer_lines *lines, const char *format, ...) __attribute__((format(printf, 2, 3)));

/**
 * line_add() - Add a line to an answer: the whole of it, or nothing when it does not fit in any more.
 * @lines:  the answer
 * @format: the line, as printf()'s, its newline included
 *
 * Return: TRUE, FALSE when it did not fit.
 */
static BOOL line_add(struct answer_lines *lines, const char *format, ...)
{
	char *end = lines->text + lines->used;
	size_t room = REXX_RESULT_SIZE - lines->used;
	va_list list;
	va_start(list, format);
	int length = vsnprintf(end, room, format, list);
	va_end(list);
	if (length < 0 || (size_t)length >= room)
	{
		*end = 0;
		return FALSE;
	}
	lines->used += (size_t)length;
	return TRUE;
}

/* ---- the film ------------------------------------------------------------------------ */

/**
 * run_play() - PLAY: run the film.
 * @gui:      the front
 * @argument: unused
 * @result:   unused
 */
static void run_play(struct gui *gui, const char *argument, char *result)
{
	(void)argument;
	(void)result;
	engine_play(gui->engine, TRUE);
}

/**
 * run_pause() - PAUSE: stand still.
 * @gui:      the front
 * @argument: unused
 * @result:   unused
 */
static void run_pause(struct gui *gui, const char *argument, char *result)
{
	(void)argument;
	(void)result;
	engine_play(gui->engine, FALSE);
}

/**
 * run_stop() - STOP: stand still at the beginning.
 * @gui:      the front
 * @argument: unused
 * @result:   unused
 */
static void run_stop(struct gui *gui, const char *argument, char *result)
{
	(void)argument;
	(void)result;
	film_stop(gui);
}

/**
 * run_seek() - SEEK ms: move to a time of the film.
 * @gui:      the front
 * @argument: milliseconds
 * @result:   gets 0, or the engine's error
 */
static void run_seek(struct gui *gui, const char *argument, char *result)
{
	sprintf(result, "%ld", (long)engine_seek(gui->engine, (VCTime)strtol(argument, NULL, 10) * MICROSECONDS_PER_MILLISECOND, TRUE));
}

/**
 * run_open() - OPEN file: play a film, a file or an http:// or https:// address, in place of the playlist.
 * @gui:      the front
 * @argument: the film, or a playlist file
 * @result:   gets a number below 0 and why, when nothing can be opened; else the answer comes later
 *
 * An open that has started is answered once the film is open or has failed to open (rexx_open_answer()).  Everything
 * else goes on meanwhile.
 */
static void run_open(struct gui *gui, const char *argument, char *result)
{
	const char *refusal = film_open(gui, (CONST_STRPTR)argument, "", FALSE); /* a script is not asked where to start */
	gui->rexx_keep = refusal == NULL;
	if (refusal != NULL)
		sprintf(result, "%ld %s", (long)ENGINE_ERR_FILE, refusal);
}

/**
 * run_close() - CLOSE: close the film; the playlist stays.
 * @gui:      the front
 * @argument: unused
 * @result:   unused
 */
static void run_close(struct gui *gui, const char *argument, char *result)
{
	(void)argument;
	(void)result;
	film_close(gui);
}

/**
 * track_of() - The track a command's argument names.
 * @argument: a stream's number, OFF or FILE
 *
 * Return: the stream, ENGINE_TRACK_OFF or ENGINE_TRACK_FILE.
 */
static LONG track_of(const char *argument)
{
	if (stricmp(argument, "OFF") == 0)
		return ENGINE_TRACK_OFF;
	if (stricmp(argument, "FILE") == 0)
		return ENGINE_TRACK_FILE;
	return strtol(argument, NULL, 10);
}

/**
 * run_audio() - AUDIO stream|OFF: play another audio track.
 * @gui:      the front
 * @argument: the track
 * @result:   gets 0, or the engine's error
 */
static void run_audio(struct gui *gui, const char *argument, char *result)
{
	sprintf(result, "%ld", (long)track_choose(gui, ENGINE_TRACK_AUDIO, track_of(argument)));
}

/**
 * run_subtitle() - SUBTITLE stream|OFF|FILE: show another subtitle track.
 * @gui:      the front
 * @argument: the track
 * @result:   gets 0, or the engine's error
 */
static void run_subtitle(struct gui *gui, const char *argument, char *result)
{
	sprintf(result, "%ld", (long)track_choose(gui, ENGINE_TRACK_SUBTITLE, track_of(argument)));
}

/**
 * run_subtitles() - SUBTITLES file: show a SubRip file's subtitles.
 * @gui:      the front
 * @argument: the file
 * @result:   gets 0, or the engine's error
 */
static void run_subtitles(struct gui *gui, const char *argument, char *result)
{
	sprintf(result, "%ld", (long)engine_subtitle_file(gui->engine, (CONST_STRPTR)argument));
}

/* ---- the playlist and the recent films ----------------------------------------------- */

/**
 * run_next() - NEXT: the playlist's next film.
 * @gui:      the front
 * @argument: unused
 * @result:   unused
 */
static void run_next(struct gui *gui, const char *argument, char *result)
{
	(void)argument;
	(void)result;
	film_play(gui, playlist_next(&gui->playlist));
}

/**
 * run_previous() - PREVIOUS: the playlist's film before this one.
 * @gui:      the front
 * @argument: unused
 * @result:   unused
 */
static void run_previous(struct gui *gui, const char *argument, char *result)
{
	(void)argument;
	(void)result;
	film_play(gui, playlist_previous(&gui->playlist));
}

/**
 * run_add() - ADD file: put a film, or the films a playlist file names, behind the playlist's.
 * @gui:      the front
 * @argument: the file
 * @result:   unused
 */
static void run_add(struct gui *gui, const char *argument, char *result)
{
	(void)result;
	film_add(gui, (CONST_STRPTR)argument, "");
}

/**
 * playlist_change() - Change the playlist as one of PLAYLIST's words says, as the playlist window's buttons do.
 * @gui:      the front
 * @argument: SHOW, HIDE, CLEAR, or REMOVE, UP or DOWN and a film's number, the first 1; anything else changes nothing
 */
static void playlist_change(struct gui *gui, const char *argument)
{
	char *number = strchr(argument, ' ');
	ULONG film = number != NULL ? (ULONG)strtol(number, NULL, 10) - 1 : (ULONG)-1; /* past any end without a number */
	if (stricmp(argument, "SHOW") == 0)
		playlist_window_open(gui);
	else if (stricmp(argument, "HIDE") == 0)
		playlist_window_close(gui);
	else if (stricmp(argument, "CLEAR") == 0)
		playlist_clear(&gui->playlist);
	else if (strnicmp(argument, "REMOVE ", strlen("REMOVE ")) == 0)
		playlist_remove(&gui->playlist, film);
	else if (strnicmp(argument, "UP ", strlen("UP ")) == 0 || strnicmp(argument, "DOWN ", strlen("DOWN ")) == 0)
		playlist_move(&gui->playlist, film, toupper((unsigned char)argument[0]) == 'U' ? -1 : 1);
}

/**
 * run_playlist() - PLAYLIST [SHOW|HIDE|CLEAR|REMOVE n|UP n|DOWN n]: the films, the open one marked; with a word, the
 *                  playlist window shown or hidden, or the playlist changed first.
 * @gui:      the front
 * @argument: nothing, or the word; n counts the films from 1
 * @result:   gets a line a film: "* path" for the open one, "- path" for the others, then a tab and its title when its
 *            playlist gives it one.  The list stops at the last film that fits in REXX_RESULT_SIZE: only one whose
 *            lines average over 255 characters is too long
 */
static void run_playlist(struct gui *gui, const char *argument, char *result)
{
	playlist_change(gui, argument);
	const struct playlist *playlist = &gui->playlist;
	struct answer_lines lines = {.text = result};
	BOOL fits = TRUE;
	for (ULONG i = 0; i < playlist->count && fits; i++)
	{
		const struct playlist_film *film = &playlist->films[i];
		char shown[FILM_NAME_SIZE];
		film_name_shown(film->name, shown, sizeof(shown)); /* an address without its password */
		fits = line_add(&lines, "%c %s%s%s\n", i == playlist->current && !playlist->open_gone ? '*' : '-', shown,
		                film->title[0] != 0 ? "\t" : "", film->title);
	}
}

/**
 * run_recent() - RECENT [n]: the recent films, newest first; with a number, that one played in place of the playlist.
 * @gui:      the front
 * @argument: nothing, or the film's number, the newest 1
 * @result:   gets a line a film, as the films were before it played: its path, and a tab and its title after it where
 *            its playlist named it
 */
static void run_recent(struct gui *gui, const char *argument, char *result)
{
	struct answer_lines lines = {.text = result};
	for (ULONG i = 0; i < settings_recent_count(&gui->settings); i++)
	{
		const struct settings_recent *recent = &gui->settings.recent[i];
		line_add(&lines, "%s%s%s\n", recent->path, recent->title[0] != 0 ? "\t" : "", recent->title);
	}
	if (argument[0] != 0)
		recent_open(gui, (ULONG)strtol(argument, NULL, 10) - 1);
}

/**
 * run_resume() - RESUME: where the recent films were left, a line each in RECENT's order.
 * @gui:      the front
 * @argument: unused
 * @result:   gets the milliseconds, 0 for a film to play from its start
 */
static void run_resume(struct gui *gui, const char *argument, char *result)
{
	(void)argument;
	struct answer_lines lines = {.text = result};
	for (ULONG i = 0; i < settings_recent_count(&gui->settings); i++)
		line_add(&lines, "%lu\n", (unsigned long)gui->settings.recent[i].resume);
}

/* ---- how things stand ---------------------------------------------------------------- */

/**
 * run_tracks() - TRACKS: the film's audio and subtitle tracks.
 * @gui:      the front
 * @argument: unused
 * @result:   gets a line a track: "AUDIO|SUBTITLE stream selected channels language title", ISO-8859-1
 */
static void run_tracks(struct gui *gui, const char *argument, char *result)
{
	(void)argument;
	tracks_take(gui);
	struct answer_lines lines = {.text = result};
	for (ULONG i = 0; i < gui->track_count; i++)
	{
		const struct engine_track *track = &gui->tracks[i];
		line_add(&lines, "%s %ld %d %lu %s %s\n", track->kind == ENGINE_TRACK_AUDIO ? "AUDIO" : "SUBTITLE",
		         (long)track->stream, track->selected != 0, (unsigned long)track->channels,
		         track->language[0] != 0 ? track->language : "-", track->title);
	}
}

/**
 * run_chapters() - CHAPTERS: the film's chapters.
 * @gui:      the front
 * @argument: unused
 * @result:   gets a line a chapter: "start_ms title", ISO-8859-1
 */
static void run_chapters(struct gui *gui, const char *argument, char *result)
{
	(void)argument;
	chapters_take(gui);
	struct answer_lines lines = {.text = result};
	for (ULONG i = 0; i < gui->chapter_count; i++)
		line_add(&lines, "%ld %s\n", (long)(gui->chapters[i].start / MICROSECONDS_PER_MILLISECOND), gui->chapters[i].title);
}

/**
 * run_title() - TITLE: a radio's station and the title playing, ISO-8859-1, as the window's title names them.
 * @gui:      the front
 * @argument: unused
 * @result:   gets three lines: how often the title changed, the station's name, the title; a line is empty where
 *            there is no name or title
 */
static void run_title(struct gui *gui, const char *argument, char *result)
{
	(void)argument;
	struct engine_status status;
	engine_status(gui->engine, &status);
	char name[ENGINE_TEXT_SIZE], title[ENGINE_TEXT_SIZE];
	utf8_to_latin1(status.name, name, sizeof(name));
	utf8_to_latin1(status.title, title, sizeof(title));
	sprintf(result, "%lu\n%s\n%s", (unsigned long)status.title_count, name, title);
}

/**
 * run_status() - STATUS: what the player is doing.
 * @gui:      the front
 * @argument: unused
 * @result:   gets "state position_ms duration_ms width height shown dropped error fullscreen pointer": pointer 1 while the
 *            full screen shows the pointer (the film not playing, or the picture on the overlay)
 */
static void run_status(struct gui *gui, const char *argument, char *result)
{
	(void)argument;
	struct engine_status status;
	engine_status(gui->engine, &status);
	long duration = status.duration != VC_TIME_UNKNOWN ? (long)(status.duration / MICROSECONDS_PER_MILLISECOND) : -1;
	sprintf(result, "%s %ld %ld %lu %lu %lu %lu %ld %d %d", state_words[status.state],
	        (long)(status.position / MICROSECONDS_PER_MILLISECOND), duration, (unsigned long)status.width,
	        (unsigned long)status.height, (unsigned long)status.frames_shown, (unsigned long)status.frames_dropped,
	        (long)status.error, gui->screen != NULL, full_screen_pointer_shown(gui));
}

/**
 * run_statistics() - STATISTICS [ON|OFF]: the statistics as lines of text; with a word, the panel in the picture shown
 *                    or hidden too.
 * @gui:      the front
 * @argument: ON, OFF or nothing
 * @result:   gets the lines
 */
static void run_statistics(struct gui *gui, const char *argument, char *result)
{
	if (argument[0] != 0)
		gui->statistics_on = stricmp(argument, "ON") == 0;
	engine_statistics(gui->engine, gui->statistics_on, result, REXX_RESULT_SIZE);
}

/* ---- the player ---------------------------------------------------------------------- */

/**
 * run_fullscreen() - FULLSCREEN: move the picture to a screen of its own, or back.
 * @gui:      the front
 * @argument: unused
 * @result:   gets 1 when the picture is on the full screen now, else 0; after a 0 for a full screen refused, why, as
 *            the requester says it, on one line
 */
static void run_fullscreen(struct gui *gui, const char *argument, char *result)
{
	(void)argument;
	full_screen_toggle(gui);
	int length = sprintf(result, "%d", gui->screen != NULL);
	if (gui->screen_refused[0] != 0)
		sprintf(result + length, " %s", gui->screen_refused);
	for (char *at = strchr(result, '\n'); at != NULL; at = strchr(at, '\n'))
		*at = ' ';
}

/**
 * run_size() - SIZE width height: give the player's window another size, as dragging its size gadget does.
 * @gui:      the front
 * @argument: the window's width and height, its borders included
 * @result:   unused
 */
static void run_size(struct gui *gui, const char *argument, char *result)
{
	(void)result;
	LONG width, height;
	rexx_two_numbers(argument, &width, &height);
	struct Window *window = gui->player.window;
	if (width > 0 && height > 0)
		ChangeWindowBox(window, window->LeftEdge, window->TopEdge, (WORD)width, (WORD)height);
}

/**
 * run_about() - ABOUT: the About requester put up.
 * @gui:      the front
 * @argument: unused
 * @result:   gets its text: Kinora's version and date, the libraries' versions
 */
static void run_about(struct gui *gui, const char *argument, char *result)
{
	(void)argument;
	about_text(result, REXX_RESULT_SIZE);
	about_show(gui);
}

/**
 * run_quit() - QUIT: end the player.
 * @gui:      the front
 * @argument: unused
 * @result:   unused
 */
static void run_quit(struct gui *gui, const char *argument, char *result)
{
	(void)argument;
	(void)result;
	gui->quit = TRUE;
}

/* The commands, by their word */
const struct rexx_command player_commands[] = {
    {"PLAY",       run_play},
    {"PAUSE",      run_pause},
    {"STOP",       run_stop},
    {"SEEK",       run_seek},
    {"OPEN",       run_open},
    {"CLOSE",      run_close},
    {"AUDIO",      run_audio},
    {"SUBTITLE",   run_subtitle},
    {"SUBTITLES",  run_subtitles},
    {"NEXT",       run_next},
    {"PREVIOUS",   run_previous},
    {"ADD",        run_add},
    {"PLAYLIST",   run_playlist},
    {"RECENT",     run_recent},
    {"RESUME",     run_resume},
    {"TRACKS",     run_tracks},
    {"CHAPTERS",   run_chapters},
    {"TITLE",      run_title},
    {"STATUS",     run_status},
    {"STATISTICS", run_statistics},
    {"FULLSCREEN", run_fullscreen},
    {"SIZE",       run_size},
    {"ABOUT",      run_about},
    {"QUIT",       run_quit},
    {NULL, NULL},
};
