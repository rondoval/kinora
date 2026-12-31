/* SPDX-License-Identifier: MPL-2.0 */
/*
 * gui.c - the player's front, from the first window to the last: the engine and the windows
 * started, the event loop, and the end.
 *
 * The front's task sleeps until something comes to one of the windows, the ARexx port or the
 * Workbench, until the engine signals it, or until the tick runs out, four times a second.  Each
 * time it takes all that has come, then asks the engine how the film is and brings the windows up
 * to it.
 *
 * The engine draws into the window from its own task: the place is taken away from it before the
 * window closes.
 */
#include <stdio.h>
#include <string.h>
#include <dos/dos.h>
#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/asl.h>
#include <proto/gadtools.h>

#include "gui_private.h"
#include "utf8.h"

#define TICK_MICROSECONDS 250000 /* how often the status line and the slider follow the film */

/**
 * window_title_follow() - Name the player's window after what plays: "Kinora: station - title" for a radio, "Kinora"
 * for a file.
 * @gui:    the front
 * @status: the engine's status
 */
static void window_title_follow(struct gui *gui, const struct engine_status *status)
{
	char wanted[WINDOW_TITLE_SIZE] = "Kinora";
	if (status->network && (status->name[0] != 0 || status->title[0] != 0))
	{
		char name[ENGINE_TEXT_SIZE], title[ENGINE_TEXT_SIZE];
		utf8_to_latin1(status->name, name, sizeof(name));
		utf8_to_latin1(status->title, title, sizeof(title));
		snprintf(wanted, sizeof(wanted), "Kinora: %s%s%s", name, name[0] != 0 && title[0] != 0 ? " - " : "", title);
	}
	if (strcmp(wanted, gui->window_title) == 0)
		return;
	strcpy(gui->window_title, wanted);
	CONST_STRPTR screen_title = (CONST_STRPTR)~0UL; /* this value leaves it as it is */
	SetWindowTitles(gui->player.window, (CONST_STRPTR)gui->window_title, screen_title);
}

/**
 * film_follow() - Ask the engine how the film is, and bring the windows up to it: the title, the controls and the full
 * screen's pointer.
 * @gui: the front
 *
 * A film that has opened, failed or ended is acted on first (film_advance(), failure_follow()).
 */
void film_follow(struct gui *gui)
{
	struct engine_status status;
	engine_status(gui->engine, &status);
	if (film_advance(gui, &status))
		return; /* the next pass shows the film that comes */
	failure_follow(gui, &status);
	full_screen_follow(gui, &status);
	box_overlay_follow(gui, &status);
	window_title_follow(gui, &status);
	BOOL playing = status.state == ENGINE_PLAYING;
	if (playing != gui->film_playing)
	{
		gui->film_playing = playing;
		full_screen_pointer(gui);
	}
	controls_follow(&gui->player, &status, gui->settings.volume);
	controls_follow(&gui->strip, &status, gui->settings.volume);
}

/**
 * events_wait() - Sleep until there is something to do.
 * @gui: the front, its window open
 *
 * Ctrl-C asks the player to quit.
 */
static void events_wait(struct gui *gui)
{
	ULONG windows = window_signals(gui->player.window_object) | window_signals(gui->settings_window.window_object) |
	                window_signals(gui->playlist_window.window_object) | full_screen_signals(gui) | requester_signals(gui);
	ULONG ports = (gui->rexx_port != NULL ? 1UL << gui->rexx_port->mp_SigBit : 0) |
	              (gui->drop_port != NULL ? 1UL << gui->drop_port->mp_SigBit : 0);
	ULONG got = Wait(windows | ports | wake_timer_signal(&gui->tick) | 1UL << gui->engine_signal | SIGBREAKF_CTRL_C);
	if (got & SIGBREAKF_CTRL_C)
		gui->quit = TRUE;
}

/**
 * events_loop() - Serve the windows until the player is asked to quit.
 * @gui: the front, its window open
 */
static void events_loop(struct gui *gui)
{
	wake_timer_start(&gui->tick, TICK_MICROSECONDS);
	while (!gui->quit)
	{
		events_wait(gui);
		if (wake_timer_ran_out(&gui->tick))
		{
			wake_timer_start(&gui->tick, TICK_MICROSECONDS);
			full_screen_tick(gui);
			box_overlay_tick(gui);
		}
		controls_input_take(gui, &gui->player);
		full_screen_input_take(gui);
		settings_window_input_take(gui);
		playlist_window_input_take(gui);
		requester_input_take(gui);
		rexx_take(gui);
		drop_take(gui);
		if (gui->quit)
			break;
		film_follow(gui);
		playlist_window_follow(gui);
	}
}

/**
 * gui_serve() - Start the engine, open the window and serve it.
 * @gui:   the front, its signal and its tick's timer made, its settings read
 * @setup: what the player was started with
 *
 * Return: RETURN_OK, RETURN_FAIL when the engine or the window did not come up.
 */
static int gui_serve(struct gui *gui, const struct gui_setup *setup)
{
	struct settings *settings = &gui->settings;
	struct engine_setup engine_setup = {
	    .listener = FindTask(NULL),
	    .signal = 1UL << gui->engine_signal,
	    .audio_unit = settings->audio_unit,
	    .audio_shared = settings->shared,
	    .read_ahead = settings->read_ahead,
	    .trust_all = settings->trust_all,
	};
	strcpy(engine_setup.audio_languages, settings->audio_languages);
	strcpy(engine_setup.subtitle_languages, settings->subtitle_languages);
	gui->engine = engine_start(&engine_setup);
	if (gui->engine == NULL || !controls_make(&gui->player, NULL, settings->volume))
		return RETURN_FAIL;

	volume_set(gui, settings->volume);
	overlay_set(gui, settings->overlay);
	font_set_again(gui, (CONST_STRPTR)settings->font);
	look_set(gui, settings->subtitle_size, settings->subtitle_distance);
	for (CONST_STRPTR *file = setup->files; file != NULL && *file != NULL; file++)
		film_add(gui, *file, "");
	films_add(gui, setup->icons, setup->icon_count, (CONST_STRPTR) "");

	rexx_open(gui);
	drop_open(gui);
	menus_make(gui);

	film_play(gui, 0);
	events_loop(gui);

	film_place_remember(gui);
	settings_window_close(gui, FALSE); /* what it changed and did not save goes back */
	playlist_window_close(gui);        /* its place remembered */
	requester_close(gui);
	drop_close(gui);
	rexx_close(gui);
	engine_end(gui->engine); /* before the window and the screen go: it draws, and its decoder writes, into them */
	gui->engine = NULL;
	full_screen_close(gui);
	menus_free(gui);
	return RETURN_OK;
}

/**
 * gui_run() - The player's front, from the first window to the last.
 * @setup: what the player was started with
 *
 * Return: RETURN_OK, RETURN_FAIL when something did not come up.
 */
int gui_run(const struct gui_setup *setup)
{
	static struct gui gui;
	int result = RETURN_FAIL;

	playlist_clear(&gui.playlist); /* says that no film is open; zeroed alone, its first film would count as open */
	settings_load(&gui.settings);
	gui.engine_signal = AllocSignal(-1);
	if (gui.engine_signal != -1 && wake_timer_open(&gui.tick))
		result = gui_serve(&gui, setup);
	if (result == RETURN_OK)
		settings_save(&gui.settings);

	engine_end(gui.engine);
	controls_free(&gui.player);

	if (gui.visual_info != NULL)
		FreeVisualInfo(gui.visual_info);
	FreeVec(gui.new_menus);
	FreeVec(gui.labels);
	if (gui.film_requester != NULL)
		FreeAslRequest(gui.film_requester);
	if (gui.subtitle_requester != NULL)
		FreeAslRequest(gui.subtitle_requester);
	playlist_clear(&gui.playlist);
	wake_timer_close(&gui.tick);
	FreeSignal(gui.engine_signal);
	return result;
}
