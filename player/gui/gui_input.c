/* SPDX-License-Identifier: MPL-2.0 */
/*
 * gui_input.c - what the keys and the clicks on the picture do.
 *
 * The keys do the same in the player's window, in the strip over a full screen, on the full
 * screen itself and, but for a few of its own, in the playlist window.  They follow Media Player
 * Classic's where the Amiga's keyboard allows.
 */
#include <proto/intuition.h>

#include "gui_private.h"

#define KEY_STEP (10 * (VCTime)MICROSECONDS_PER_SECOND) /* the cursor keys move by this much */

/**
 * seek_by() - Move in the film by a time, to the key frame at or before it.
 * @gui:  the front
 * @step: microseconds, negative for back
 *
 * A step lands on a key frame, whose picture comes back at once: a move to the time itself would first decode the
 * pictures from that key frame, which the 68k takes seconds for in a film whose key frames are far apart.
 */
static void seek_by(struct gui *gui, VCTime step)
{
	struct engine_status status;
	engine_status(gui->engine, &status);
	VCTime target = status.position + step;
	engine_seek(gui->engine, target < 0 ? 0 : target, FALSE);
}

/**
 * key_moves() - Act on a key that moves in the film or the playlist.
 * @gui:  the front
 * @code: the raw key
 *
 * Return: TRUE if the key was one of them.
 */
static BOOL key_moves(struct gui *gui, ULONG code)
{
	switch (code)
	{
	case RAWKEY_SPACE:
		play_toggle(gui);
		return TRUE;
	case RAWKEY_LEFT:
		seek_by(gui, -KEY_STEP);
		return TRUE;
	case RAWKEY_RIGHT:
		seek_by(gui, KEY_STEP);
		return TRUE;
	case RAWKEY_PAGE_UP:
		film_play(gui, playlist_previous(&gui->playlist));
		return TRUE;
	case RAWKEY_PAGE_DOWN:
		film_play(gui, playlist_next(&gui->playlist));
		return TRUE;
	default:
		return FALSE;
	}
}

/**
 * key_used() - Act on a key.
 * @gui:  the front
 * @code: the raw key; a key going up does nothing
 */
void key_used(struct gui *gui, ULONG code)
{
	if (key_moves(gui, code))
		return;
	switch (code)
	{
	case RAWKEY_F:
		full_screen_toggle(gui);
		break;
	case RAWKEY_A:
		track_cycle(gui, ENGINE_TRACK_AUDIO);
		break;
	case RAWKEY_I:
		statistics_toggle(gui);
		break;
	case RAWKEY_S:
		track_cycle(gui, ENGINE_TRACK_SUBTITLE);
		break;
	case RAWKEY_L:
		playlist_window_open(gui);
		break;
	case RAWKEY_ESCAPE:
		if (gui->screen != NULL)
			full_screen_toggle(gui);
		else
			gui->quit = TRUE;
		break;
	default:
		break;
	}
}

/**
 * click_doubled() - Note a click on the picture, and say whether it is the second of a double click.
 * @gui: the front
 *
 * Return: TRUE for the second click; a third one starts anew.
 */
BOOL click_doubled(struct gui *gui)
{
	ULONG seconds = 0, micros = 0;
	CurrentTime(&seconds, &micros);
	BOOL second = gui->click_seconds != 0 && DoubleClick(gui->click_seconds, gui->click_micros, seconds, micros);
	gui->click_seconds = second ? 0 : seconds;
	gui->click_micros = second ? 0 : micros;
	return second;
}

/**
 * window_clicked() - A click in the player's window: on the picture it plays or pauses; a double click goes to the full
 * screen.
 * @gui:  the front, its window open
 * @code: the button's code; only the left button going down counts
 *
 * The two clicks of a double click play and pause, or pause and play: the film is left as it was.
 */
void window_clicked(struct gui *gui, UWORD code)
{
	struct display_place place;
	picture_box(gui, &place);
	LONG x = gui->player.window->MouseX, y = gui->player.window->MouseY;
	if (code != SELECTDOWN || x < place.left || x >= place.left + place.width || y < place.top || y >= place.top + place.height)
		return;
	play_toggle(gui);
	if (click_doubled(gui))
		full_screen_toggle(gui);
}
