/* SPDX-License-Identifier: MPL-2.0 */
/*
 * gui_film.c - the film that is open: how it is opened, what comes after it, and where it was left.
 *
 * Opening a film takes time, over the network seconds.  The engine does it while the front goes
 * on: film_play_from() only starts it.  film_advance(), called on every pass of the event loop,
 * then sees what came of it:
 *
 * - The film is open.  It goes first among the recent films.
 * - The film did not open.  A requester says why (failure_follow()).
 * - The film's address answered with a playlist.  The playlist's entries take its place, and the
 *   first of them is opened.
 *
 * An ARexx OPEN command is answered only then (rexx_open_answer()).
 *
 * film_advance() also opens the playlist's next film when one has ended.
 *
 * A recent film left before its end keeps its place (film_place_remember()).  When the user opens it
 * again, a requester asks whether to go on from there (resume_ask()).
 */
#include <stdio.h>
#include <string.h>
#include <proto/exec.h>
#include <proto/dos.h>

#include "gui_private.h"

#define RESUME_LEAST (10 * (VCTime)MICROSECONDS_PER_SECOND) /* a film left before this plays from its start next time */
#define RESUME_TAIL (10 * (VCTime)MICROSECONDS_PER_SECOND)  /* and so does one left within this of its end */

/**
 * near_an_end() - Whether a film stands so near its start or its end that it plays from its start next time.
 * @status: the engine's status
 *
 * Return: TRUE in its first RESUME_LEAST and in its last RESUME_TAIL.
 */
static BOOL near_an_end(const struct engine_status *status)
{
	if (status->position < RESUME_LEAST)
		return TRUE;
	return status->duration != VC_TIME_UNKNOWN && status->position + RESUME_TAIL > status->duration;
}

/**
 * film_place_remember() - Note where the open film is, for when it is opened again.
 * @gui: the front
 *
 * Called before the film stops being the open one.
 *
 * Only the recent films keep a place.  A film played to its end, or left near one of its ends, plays from its start
 * next time.  One whose server broke off in the middle has ended too, but with an error: it keeps the place it got to.
 * A film still opening keeps the place it had; a live stream has none.
 */
void film_place_remember(struct gui *gui)
{
	struct engine_status status;
	engine_status(gui->engine, &status);
	BOOL open = status.state != ENGINE_EMPTY && status.state != ENGINE_OPENING;
	BOOL played_out = status.state == ENGINE_ENDED && status.error == 0;
	if (!open || status.live || (!status.seekable && !played_out))
		return;
	BOOL from_start = played_out || near_an_end(&status);
	settings_resume_set(&gui->settings, gui->film_name,
	                    from_start ? 0 : (ULONG)(status.position / MICROSECONDS_PER_MILLISECOND));
}

/**
 * film_play_from() - Open one of the playlist's films, to play from its start or from a place.
 * @gui:   the front
 * @index: the film; one past the playlist's end does nothing
 * @from:  where it starts (at the key frame at or before); 0 for its start
 *
 * The engine opens it while the front goes on; film_advance() sees what came of it, a failure to start included.
 */
void film_play_from(struct gui *gui, ULONG index, VCTime from)
{
	if (index >= gui->playlist.count)
		return;
	if (gui->question.asked)
		requester_close(gui); /* it asks about a film to open in place of this one */
	if (gui->film_opening)
		rexx_open_replaced(gui); /* the film that was opening comes to nothing, and so does its OPEN */
	film_place_remember(gui);
	playlist_choose(&gui->playlist, index);
	const struct playlist_film *film = &gui->playlist.films[index];
	strcpy(gui->film_name, film->name);
	snprintf(gui->film_title, sizeof(gui->film_title), "%s", film->title);
	gui->error_seen = 0; /* this film's failure is news, even when the last film failed the same way */

	ULONG screen_width, screen_height;
	full_screen_size(gui, &screen_width, &screen_height);
	engine_screen(gui->engine, screen_width, screen_height); /* of an HLS film's picture sizes, none larger is chosen */
	struct display_place place;
	picture_place(gui, &place);
	engine_open(gui->engine, (CONST_STRPTR)gui->film_name, &place, from, !film->listed);
	engine_play(gui->engine, TRUE);
	gui->film_opening = TRUE;
	menus_make(gui);
}

/**
 * film_play() - Open one of the playlist's films and play it.  For a film left on its way, ask first whether to go on
 * from there.
 * @gui:   the front
 * @index: the film; one past the playlist's end does nothing
 */
void film_play(struct gui *gui, ULONG index)
{
	if (index >= gui->playlist.count)
		return;
	film_place_remember(gui); /* now: the film asked about may be the open one */
	ULONG left_at = settings_resume_get(&gui->settings, gui->playlist.films[index].name);
	if (left_at == 0)
		film_play_from(gui, index, 0);
	else
		resume_ask(gui, index, left_at);
}

/**
 * film_add() - Put a film behind the playlist's films; for a playlist file, the films it names.
 * @gui:   the front
 * @name:  the film's path or address, or the playlist file's path
 * @title: the film's title, ISO-8859-1, empty for none
 *
 * When nothing goes in, a requester says why.
 *
 * Return: NULL, or why nothing went in, as a sentence.
 */
const char *film_add(struct gui *gui, CONST_STRPTR name, const char *title)
{
	const char *refusal = playlist_add(&gui->playlist, name, title);
	if (refusal != NULL)
		failure_tell(gui, (const char *)name, title, refusal);
	return refusal;
}

/**
 * file_path() - The whole path of a file the Workbench or a file requester names.
 * @drawer_lock: a lock on the file's drawer; 0 for none
 * @drawer_name: the drawer's name, taken when @drawer_lock is 0
 * @name:        the file's name in that drawer
 * @path:        gets the path, PATH_SIZE bytes
 *
 * Return: TRUE, FALSE when the path does not fit.
 */
BOOL file_path(BPTR drawer_lock, CONST_STRPTR drawer_name, CONST_STRPTR name, char *path)
{
	if (drawer_lock != 0)
	{
		if (!NameFromLock(drawer_lock, (STRPTR)path, PATH_SIZE))
			return FALSE;
	}
	else
	{
		if (strlen((const char *)drawer_name) >= PATH_SIZE)
			return FALSE;
		strcpy(path, (const char *)drawer_name);
	}
	return AddPart((STRPTR)path, name, PATH_SIZE) != 0;
}

/**
 * films_add() - Put films behind the playlist's: icons the Workbench gives, or files chosen in the file requester.
 * @gui:    the front
 * @films:  the films, each a lock on its drawer and its name there
 * @count:  how many
 * @drawer: the drawer of those that come without a lock on it
 *
 * One whose path does not fit in PATH_SIZE is left out.
 */
void films_add(struct gui *gui, const struct WBArg *films, LONG count, CONST_STRPTR drawer)
{
	for (LONG i = 0; i < count; i++)
	{
		char path[PATH_SIZE];
		if (file_path(films[i].wa_Lock, drawer, (CONST_STRPTR)films[i].wa_Name, path))
			film_add(gui, (CONST_STRPTR)path, "");
	}
}

/**
 * film_open() - Play a film, or the films a playlist file names, in place of the playlist's.
 * @gui:     the front
 * @name:    the film's path or address, or the playlist file's path
 * @title:   the film's title, ISO-8859-1, empty for none
 * @may_ask: for a film left on its way, ask whether to go on from there; FALSE plays it from its start
 *
 * Return: NULL when a film is being opened, or why nothing went into the playlist, as a sentence.
 */
const char *film_open(struct gui *gui, CONST_STRPTR name, const char *title, BOOL may_ask)
{
	playlist_clear(&gui->playlist);
	const char *refusal = film_add(gui, name, title);
	if (refusal == NULL && may_ask)
		film_play(gui, 0);
	else if (refusal == NULL)
		film_play_from(gui, 0, 0);
	return refusal;
}

/**
 * recent_open() - Play one of the recent films in place of the playlist.
 * @gui:   the front
 * @place: its place among the recent films, the newest 0; one past the last does nothing
 */
void recent_open(struct gui *gui, ULONG place)
{
	const struct settings_recent *recent = &gui->settings.recent[place];
	if (place < settings_recent_count(&gui->settings))
		film_open(gui, (CONST_STRPTR)recent->path, recent->title, TRUE);
}

/**
 * film_close() - Close the film: the player stands empty, its picture black, the full screen left; the playlist stays.
 * @gui: the front
 */
void film_close(struct gui *gui)
{
	film_place_remember(gui);
	engine_close(gui->engine);
	if (gui->screen != NULL)
		full_screen_toggle(gui);
	menus_make(gui);
	film_follow(gui);
}

/**
 * film_stop() - Stand still at the film's beginning.  A film still opening is closed: it has no beginning yet.
 * @gui: the front
 */
void film_stop(struct gui *gui)
{
	if (gui->film_opening)
	{
		film_close(gui);
		return;
	}
	engine_play(gui->engine, FALSE);
	engine_seek(gui->engine, 0);
}

/**
 * play_toggle() - Play, pause, or start an ended film again; with none open, the playlist's film.
 * @gui: the front
 */
void play_toggle(struct gui *gui)
{
	struct engine_status status;
	engine_status(gui->engine, &status);
	if (status.state == ENGINE_EMPTY)
	{
		film_play(gui, gui->playlist.current); /* closed, or it did not open: open it (again) */
		return;
	}
	if (status.state == ENGINE_ENDED)
		engine_seek(gui->engine, 0);
	engine_play(gui->engine, status.state != ENGINE_PLAYING);
}

/**
 * entries_play() - Put the entries of the playlist the film's address answered with in its place, and play the first.
 * @gui: the front, the open failed with ENGINE_ERR_PLAYLIST
 *
 * An ARexx OPEN waiting for the address is answered once the first entry is open.
 *
 * Return: TRUE; FALSE when no entry went in, or when the address was taken out of the playlist while it opened.  That
 * is a failure to tell.
 */
static BOOL entries_play(struct gui *gui)
{
	char *text = engine_playlist(gui->engine);
	ULONG first = gui->playlist.current;
	BOOL taken = text != NULL && !gui->playlist.open_gone && playlist_replace(&gui->playlist, first, text);
	FreeVec(text);
	if (!taken)
		return FALSE;
	gui->error_seen = ENGINE_ERR_PLAYLIST; /* dealt with: no requester tells it, nor takes resume_ask()'s place */
	if (gui->rexx_opening != NULL)
		film_play_from(gui, first, 0); /* a script is not asked */
	else
		film_play(gui, first);
	return TRUE;
}

/**
 * film_opened() - The film is open, or it did not open.
 * @gui:    the front
 * @status: the engine's status, no longer ENGINE_OPENING
 *
 * Return: TRUE when its address answered with a playlist, whose first entry comes next.
 */
static BOOL film_opened(struct gui *gui, const struct engine_status *status)
{
	gui->film_opening = FALSE;
	if (status->error == ENGINE_ERR_PLAYLIST && entries_play(gui))
		return TRUE;
	BOOL open = status->error == 0 && status->state != ENGINE_EMPTY;
	if (open && !film_has_password(gui->film_name))
		settings_recent_add(&gui->settings, gui->film_name, gui->film_title);
	menus_make(gui); /* they list the film's tracks and chapters, and the recent films */
	rexx_open_answer(gui, status->error);
	return FALSE;
}

/**
 * film_advance() - Act on a film that has opened, has failed to open or has ended.  At a film's end the playlist's next
 * one is opened.
 * @gui:    the front
 * @status: the engine's status, just asked
 *
 * Return: TRUE when another film comes next: @status is out of date then.
 */
BOOL film_advance(struct gui *gui, const struct engine_status *status)
{
	if (gui->film_opening && status->state != ENGINE_OPENING && film_opened(gui, status))
		return TRUE;
	ULONG next = playlist_next(&gui->playlist);
	if (status->state != ENGINE_ENDED || next >= gui->playlist.count || gui->question.asked)
		return FALSE; /* while resume_ask()'s question is up the ended film stays: the answer opens one */
	film_play(gui, next);
	return TRUE;
}
