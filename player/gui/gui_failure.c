/* SPDX-License-Identifier: MPL-2.0 */
/*
 * gui_failure.c - the requester that says why a film did not open or its
 * video stopped: the film's name, and the engine's sentence (engine_failure()).
 *
 * An easy requester served from the front's loop (BuildEasyRequestArgs(),
 * SysReqHandler()), not one waited in: the ARexx port, the engine and the
 * other windows are served while it is up.  A newer failure takes its place.
 */
#include <proto/exec.h>
#include <proto/intuition.h>

#include "gui_private.h"

#define REQUESTER_UNANSWERED (-2) /* SysReqHandler(): the input taken did not answer the requester */
#define REQUESTER_ANSWERED ((struct Window *)1) /* BuildEasyRequestArgs(), like NULL: no window, answered at once */

/**
 * failure_close() - Take the requester away, if one is up.
 * @gui: the front
 */
void failure_close(struct gui *gui)
{
	if (gui->failure_requester != NULL)
		FreeSysRequest(gui->failure_requester);
	gui->failure_requester = NULL;
}

/**
 * failure_tell() - Say why the film did not open or its video stopped, in a requester on the player window's screen.
 * @gui: the front
 *
 * The full screen is left first, for the requester to be seen; one up already goes.
 */
static void failure_tell(struct gui *gui)
{
	char reason[ENGINE_FAILURE_SIZE];
	engine_failure(gui->engine, reason, sizeof(reason));
	if (reason[0] == 0)
		return;
	if (gui->screen != NULL)
		full_screen_toggle(gui);
	failure_close(gui);
	const struct playlist *playlist = &gui->playlist;
	BOOL named = playlist->current < playlist->count && !playlist->open_gone; /* the film failed is the playlist's current */
	struct EasyStruct easy = {
	    .es_StructSize = sizeof(easy),
	    .es_Title = (UBYTE *)"Kinora",
	    .es_TextFormat = (UBYTE *)(named ? "%s\n\n%s" : "%s%s"),
	    .es_GadgetFormat = (UBYTE *)"OK",
	};
	CONST_STRPTR name = named ? playlist_name(playlist, playlist->current) : (CONST_STRPTR) "";
	ULONG arguments[] = {(ULONG)name, (ULONG)reason}; /* RawDoFmt()'s: a longword each */
	struct Window *requester = BuildEasyRequestArgs(gui->player.window, &easy, 0, arguments);
	gui->failure_requester = requester != NULL && requester != REQUESTER_ANSWERED ? requester : NULL;
}

/**
 * failure_follow() - Tell a failure the engine has newly come to: an open that failed, a video that stopped.
 * @gui:    the front
 * @status: the engine's status, just asked
 *
 * film_play() forgets the failure seen, so that the next film's is told even when it is the same.
 */
void failure_follow(struct gui *gui, const struct engine_status *status)
{
	if (status->error == gui->error_seen)
		return;
	gui->error_seen = status->error;
	if (status->error != 0)
		failure_tell(gui);
}

/**
 * failure_signals() - What the requester signals the front with.
 * @gui: the front
 *
 * Return: the signal bit, 0 without a requester.
 */
ULONG failure_signals(const struct gui *gui)
{
	return gui->failure_requester != NULL ? 1UL << gui->failure_requester->UserPort->mp_SigBit : 0;
}

/**
 * failure_input_take() - Take what came to the requester; it goes once answered.
 * @gui: the front
 */
void failure_input_take(struct gui *gui)
{
	if (gui->failure_requester != NULL && SysReqHandler(gui->failure_requester, NULL, FALSE) != REQUESTER_UNANSWERED)
		failure_close(gui);
}
