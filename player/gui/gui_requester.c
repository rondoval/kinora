/* SPDX-License-Identifier: MPL-2.0 */
/*
 * gui_requester.c - the requesters Kinora puts up beside the player's window:
 *
 * - why a film did not open, or why its video stopped;
 * - why the full screen was left: it did not take the pictures;
 * - About: Kinora's version, and those of the libraries it runs with;
 * - the question whether to go on where a film was left.  The answer opens the film.
 *
 * Nothing waits in a requester.  It is put up with BuildEasyRequestArgs(), and the event loop
 * gives its input to SysReqHandler(), so the film, the ARexx port and the other windows go on
 * while it is up.  There is one at a time: a new one takes the place of the one before, and a
 * question that goes that way stays unanswered.
 */
#include <stdio.h>
#include <string.h>
#include <proto/exec.h>
#include <proto/intuition.h>

#include "gui_private.h"

#define REQUESTER_UNANSWERED (-2)              /* SysReqHandler(): the input did not answer the requester */
#define REQUESTER_ALERTED ((struct Window *)1) /* BuildEasyRequestArgs(): this or NULL when no requester came up */
#define RESUME_BUTTONS "Continue|From the start"
#define RESUME_CONTINUE 1 /* SysReqHandler()'s answer for the first button; the last one's is 0 */
/* The room for a film's name in a requester, with its NUL.  Longer ones are cut: a requester wider than the screen does
   not come up, and an address can be 2000 characters long. */
#define REQUESTER_NAME_SIZE 64
#define ABOUT_TITLE "About Kinora"

extern struct Library *DemuxerBase;
extern struct Library *AudioCodecBase;
extern struct Library *VideoCodecBase;

/**
 * requester_close() - Take the requester away, if one is up.
 * @gui: the front
 */
void requester_close(struct gui *gui)
{
	if (gui->requester != NULL)
		FreeSysRequest(gui->requester);
	gui->requester = NULL;
	gui->question.asked = FALSE;
}

/**
 * requester_show() - Put a requester up on the player's window's screen, in place of the one up.
 * @gui:       the front
 * @title:     its title
 * @format:    its text, with RawDoFmt()'s placeholders
 * @buttons:   its buttons' words, with '|' between them
 * @arguments: the values for the placeholders, a longword each
 *
 * The full screen is left first: it would hide the requester.
 */
static void requester_show(struct gui *gui, const char *title, const char *format, const char *buttons,
                           ULONG *arguments)
{
	if (gui->screen != NULL)
		full_screen_toggle(gui);
	requester_close(gui);
	struct EasyStruct easy = {
	    .es_StructSize = sizeof(easy),
	    .es_Title = (UBYTE *)title,
	    .es_TextFormat = (UBYTE *)format,
	    .es_GadgetFormat = (UBYTE *)buttons,
	};
	struct Window *requester = BuildEasyRequestArgs(gui->player.window, &easy, 0, arguments);
	gui->requester = requester != REQUESTER_ALERTED ? requester : NULL;
}

/**
 * failure_tell() - Say in a requester why a film does not play.
 * @gui:    the front
 * @name:   the film's path or address
 * @title:  its title, ISO-8859-1, empty for none
 * @reason: why, as a sentence
 */
void failure_tell(struct gui *gui, const char *name, const char *title, const char *reason)
{
	char label[REQUESTER_NAME_SIZE];
	film_label(name, title, label, sizeof(label));
	ULONG arguments[] = {(ULONG)label, (ULONG)reason};
	requester_show(gui, "Kinora", "%s\n\n%s", "OK", arguments);
}

/**
 * failure_follow() - Tell a failure the engine has newly come to: the film did not open, or its video or its server
 * stopped.
 * @gui:    the front
 * @status: the engine's status, just asked
 *
 * Each failure is told once.  film_play_from() clears gui->error_seen, so that the next film's is told even when it is
 * the same.
 */
void failure_follow(struct gui *gui, const struct engine_status *status)
{
	if (status->error == gui->error_seen)
		return;
	gui->error_seen = status->error;
	if (status->error == 0 || status->error == ENGINE_ERR_ENDED) /* an open the user ended did not fail */
		return;
	char reason[ENGINE_FAILURE_SIZE];
	engine_failure(gui->engine, reason, sizeof(reason));
	failure_tell(gui, gui->film_name, gui->film_title, reason);
}

/**
 * refusal_tell() - Say in a requester why the full screen was left: it does not take the pictures.
 * @gui:    the front, the full screen left
 * @reason: why, as a sentence (display_refusal_write())
 */
void refusal_tell(struct gui *gui, const char *reason)
{
	ULONG arguments[] = {(ULONG)reason};
	requester_show(gui, "Kinora", "Kinora cannot go full screen.\n\n%s", "OK", arguments);
}

/**
 * about_text() - Write what About says: the version and date of Kinora, and the versions of the libraries it runs with.
 * @text: gets it
 * @room: its bytes; ABOUT_TEXT_SIZE holds it
 */
void about_text(char *text, ULONG room)
{
	snprintf(text, room,
	         "Kinora %s %s\n"
	         "A film player for AmigaOS 3.2 on a PiStorm with Emu68\n\n"
	         "demuxer.library %u.%u\naudiocodec.library %u.%u\nvideocodec.library %u.%u\n\n"
	         "https://github.com/rondoval/kinora",
	         KINORA_VERSION_TEXT, KINORA_DATE, DemuxerBase->lib_Version, DemuxerBase->lib_Revision,
	         AudioCodecBase->lib_Version, AudioCodecBase->lib_Revision, VideoCodecBase->lib_Version,
	         VideoCodecBase->lib_Revision);
}

/**
 * about_show() - Put the About requester up.
 * @gui: the front
 */
void about_show(struct gui *gui)
{
	char text[ABOUT_TEXT_SIZE];
	about_text(text, sizeof(text));
	ULONG arguments[] = {(ULONG)text};
	requester_show(gui, ABOUT_TITLE, "%s", "OK", arguments);
}

/**
 * resume_ask() - Ask whether to go on where a film was left, or to play it from its start.  The answer opens the film.
 * @gui:     the front
 * @index:   the film's place in the playlist
 * @left_at: where it was left, in milliseconds
 *
 * Where no requester comes up, the film plays from its start.
 */
void resume_ask(struct gui *gui, ULONG index, ULONG left_at)
{
	const struct playlist_film *film = &gui->playlist.films[index];
	char label[REQUESTER_NAME_SIZE], time[FILM_TIME_SIZE];
	film_label(film->name, film->title, label, sizeof(label));
	film_time_text((VCTime)left_at * MICROSECONDS_PER_MILLISECOND, time, sizeof(time));
	ULONG arguments[] = {(ULONG)label, (ULONG)time};
	requester_show(gui, "Kinora", "%s\n\nwas left at %s. Go on from there?", RESUME_BUTTONS, arguments);
	if (gui->requester == NULL)
	{
		film_play_from(gui, index, 0);
		return;
	}
	gui->question = (struct resume_question){.asked = TRUE, .index = index, .left_at = left_at};
	strcpy(gui->question.name, film->name);
}

/**
 * resume_answered() - Open the film asked about, from where it was left or from its start.
 * @gui:   the front, its question answered
 * @go_on: from where it was left
 *
 * The playlist may have changed since the question.  When the film is no longer at its place there, it is looked for
 * by its name; a film that is gone is not opened.
 */
static void resume_answered(struct gui *gui, BOOL go_on)
{
	const struct playlist *playlist = &gui->playlist;
	const struct resume_question *question = &gui->question;
	ULONG index = question->index;
	if (index >= playlist->count || strcmp(playlist->films[index].name, question->name) != 0)
	{
		index = 0;
		while (index < playlist->count && strcmp(playlist->films[index].name, question->name) != 0)
			index++;
	}
	film_play_from(gui, index, go_on ? (VCTime)question->left_at * MICROSECONDS_PER_MILLISECOND : 0);
}

/**
 * requester_signals() - What the requester signals the front with.
 * @gui: the front
 *
 * Return: the signal bit, 0 without a requester.
 */
ULONG requester_signals(const struct gui *gui)
{
	return gui->requester != NULL ? 1UL << gui->requester->UserPort->mp_SigBit : 0;
}

/**
 * requester_input_take() - Take what came to the requester; once answered it goes.
 * @gui: the front
 */
void requester_input_take(struct gui *gui)
{
	if (gui->requester == NULL)
		return;
	LONG answer = SysReqHandler(gui->requester, NULL, FALSE);
	if (answer == REQUESTER_UNANSWERED)
		return;
	BOOL asked = gui->question.asked;
	requester_close(gui);
	if (asked)
		resume_answered(gui, answer == RESUME_CONTINUE);
}
