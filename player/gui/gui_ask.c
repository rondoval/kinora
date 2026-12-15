/* SPDX-License-Identifier: MPL-2.0 */
/*
 * gui_ask.c - the requesters the user asks for, to say what to open or where to go:
 *
 * - the file requester, for films ("Open films") and for a SubRip file ("Open subtitles");
 * - a line of text, for an address ("Open URL") and for a time ("Jump to time").
 *
 * Kinora waits in them until they are answered; the film plays on meanwhile, in the engine's task.
 * The requesters Kinora puts up of its own accord are in gui_requester.c, and nothing waits in
 * those.
 */
#include <stdio.h>
#include <string.h>
#include <exec/memory.h>
#include <intuition/gadgetclass.h>
#include <classes/window.h>
#include <gadgets/layout.h>
#include <gadgets/string.h>
#include <clib/alib_protos.h>
#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/asl.h>
#include <proto/window.h>
#include <proto/layout.h>
#include <proto/string.h>
#include <reaction/reaction_macros.h>

#include "gui_private.h"

/* What the file requesters show at first; their pattern gadget can show others.  For films that is what
   demuxer.library reads: films (Matroska, MP4 and QuickTime, MPEG-TS, AVI, MPEG-PS, MPEG-1 and MPEG-2 video alone),
   sound files, and playlists. */
#define FILM_PATTERN \
	"#?.(mkv|webm|mp4|m4v|mov|ts|m2ts|mts|avi|divx|mpg|mpeg|vob|m1v|m2v|mp3|aac|ogg|oga|opus|flac|m3u|m3u8|pls)"
#define SUBTITLE_PATTERN "#?.srt" /* SubRip */

#define URL_CHARS 80   /* how many characters of an address the URL requester shows at once */
#define LINE_BUFFERS 3 /* the string gadget's buffers: the line, the line as it is edited, and the one for undo */

/* A line requester's gadgets */
enum line_gadget
{
	LINE_TEXT = 1,
	LINE_GO,
	LINE_CANCEL,
};

/* What a line requester asks for */
struct line_question
{
	const char *title;   /* the window's title */
	const char *action;  /* the button that takes the line */
	const char *initial; /* the line it starts with */
	ULONG size;          /* the line's room, with its NUL */
	ULONG chars;         /* how many of its characters show at once; 0 for as many as the buttons leave room for */
};

/* ---- files --------------------------------------------------------------------------- */

/**
 * files_ask() - Put a file requester up and wait for its answer.
 * @gui:       the front
 * @requester: the requester, kept for the next time: it opens where the user left it; made here the first time
 * @title:     its title
 * @pattern:   the files it shows at first
 * @several:   several files can be chosen at once
 *
 * The first time it shows the drawer films were last opened from.
 *
 * Return: the requester, answered; NULL when it was cancelled or did not come up.
 */
static const struct FileRequester *files_ask(struct gui *gui, struct FileRequester **requester, CONST_STRPTR title,
                                             CONST_STRPTR pattern, BOOL several)
{
	if (*requester == NULL)
		*requester = AllocAslRequestTags(ASL_FileRequest,
		                                 ASLFR_TitleText, (ULONG)title,
		                                 ASLFR_RejectIcons, TRUE,
		                                 ASLFR_DoMultiSelect, several,
		                                 ASLFR_DoPatterns, TRUE,
		                                 ASLFR_InitialPattern, (ULONG)pattern,
		                                 ASLFR_InitialDrawer, (ULONG)gui->settings.drawer,
		                                 TAG_DONE);
	BOOL answered = *requester != NULL && AslRequestTags(*requester, ASLFR_Window, (ULONG)gui->player.window,
	                                                     ASLFR_SleepWindow, TRUE, TAG_DONE);
	return answered ? *requester : NULL;
}

/**
 * films_ask() - Ask for films with the file requester and play them.
 * @gui: the front
 * @add: put them behind the playlist's films; else in their place, and play the first
 */
void films_ask(struct gui *gui, BOOL add)
{
	const struct FileRequester *answered =
	    files_ask(gui, &gui->film_requester, (CONST_STRPTR) "Open films", (CONST_STRPTR)FILM_PATTERN, TRUE);
	if (answered == NULL)
		return;
	if (strlen((const char *)answered->fr_Drawer) < sizeof(gui->settings.drawer))
		strcpy(gui->settings.drawer, (const char *)answered->fr_Drawer);
	if (!add)
		playlist_clear(&gui->playlist);
	const struct WBArg one = {.wa_Name = answered->fr_File}; /* several files come as a list, one by its name */
	if (answered->fr_NumArgs == 0)
		films_add(gui, &one, 1, answered->fr_Drawer);
	else
		films_add(gui, answered->fr_ArgList, answered->fr_NumArgs, answered->fr_Drawer);
	if (!add)
		film_play(gui, 0);
}

/**
 * subtitle_ask() - Ask for a SubRip file with the file requester and show its subtitles.
 * @gui: the front
 */
void subtitle_ask(struct gui *gui)
{
	const struct FileRequester *answered =
	    files_ask(gui, &gui->subtitle_requester, (CONST_STRPTR) "Open subtitles", (CONST_STRPTR)SUBTITLE_PATTERN, FALSE);
	if (answered == NULL)
		return;
	char path[PATH_SIZE];
	if (!file_path(0, answered->fr_Drawer, answered->fr_File, path) ||
	    engine_subtitle_file(gui->engine, (CONST_STRPTR)path) != 0)
		DisplayBeep(gui->player.window->WScreen);
}

/* ---- a line of text ------------------------------------------------------------------ */

/**
 * line_serve() - Serve a line requester until it is answered.
 * @requester: its window object, open
 *
 * Return: TRUE when the line is to be taken: Return in the string gadget, or the button that takes it.
 */
static BOOL line_serve(Object *requester)
{
	for (;;)
	{
		Wait(window_signals(requester));
		ULONG result;
		UWORD code = 0;
		while ((result = RA_HandleInput(requester, &code)) != WMHI_LASTMSG)
		{
			ULONG class = result & WMHI_CLASSMASK, gadget = result & WMHI_GADGETMASK;
			if (class == WMHI_CLOSEWINDOW || (class == WMHI_GADGETUP && gadget == LINE_CANCEL))
				return FALSE;
			if (class == WMHI_GADGETUP && (gadget == LINE_GO || gadget == LINE_TEXT))
				return TRUE;
		}
	}
}

/**
 * line_window_make() - Make the requester: the string gadget, and under it the button that takes the line and Cancel.
 * @gui:      the front
 * @question: what is asked
 * @buffers:  LINE_BUFFERS buffers of @question->size bytes for the string gadget; they outlive the requester
 * @line:     gets the string gadget
 * @root:     gets the layout that holds the gadgets
 *
 * Return: the window.class object, NULL without memory.
 */
static Object *line_window_make(const struct gui *gui, const struct line_question *question, char *buffers,
                                struct Gadget **line, Object **root)
{
	*line = (struct Gadget *)NewObject(
	    STRING_GetClass(), NULL, GA_ID, LINE_TEXT, GA_RelVerify, TRUE, STRINGA_MaxChars, question->size, STRINGA_Buffer,
	    (ULONG)buffers, STRINGA_WorkBuffer, (ULONG)(buffers + question->size), STRINGA_UndoBuffer,
	    (ULONG)(buffers + 2 * question->size), STRINGA_TextVal, (ULONG)question->initial, TAG_END);
	if (*line == NULL)
		return NULL;
	Object *buttons = NewObject(
	    LAYOUT_GetClass(), NULL, LAYOUT_Orientation, LAYOUT_ORIENT_HORIZ, LAYOUT_EvenSize, TRUE, LAYOUT_AddChild,
	    (ULONG)button_make(LINE_GO, (CONST_STRPTR)question->action), LAYOUT_AddChild,
	    (ULONG)button_make(LINE_CANCEL, (CONST_STRPTR) "Cancel"), TAG_END);
	*root = NewObject(LAYOUT_GetClass(), NULL, LAYOUT_Orientation, LAYOUT_ORIENT_VERT, LAYOUT_SpaceOuter, TRUE,
	                  LAYOUT_AddChild, (ULONG)*line, LAYOUT_AddChild, (ULONG)buttons, TAG_END);
	if (*root == NULL)
		return NULL; /* the gadgets made are lost: there is no memory left to go on with either */
	struct Screen *screen = gui->player.window->WScreen;
	ULONG width = question->chars * screen->RastPort.Font->tf_XSize; /* the gadgets draw in the screen's font */
	Object *requester =
	    NewObject(WINDOW_GetClass(), NULL, WA_Title, (ULONG)question->title, WA_DragBar, TRUE, WA_DepthGadget, TRUE,
	              WA_CloseGadget, TRUE, WA_Activate, TRUE, WA_PubScreen, (ULONG)screen,
	              question->chars != 0 ? WA_InnerWidth : TAG_IGNORE, width, WINDOW_Position, WPOS_CENTERWINDOW,
	              WINDOW_RefWindow, (ULONG)gui->player.window, WINDOW_ParentGroup, (ULONG)*root, TAG_END);
	if (requester == NULL)
		DisposeObject(*root);
	return requester;
}

/**
 * line_ask() - Ask for a line in a small requester over the player's window.
 * @gui:      the front
 * @question: what is asked
 * @typed:    gets the line, @question->size bytes
 *
 * Return: TRUE with a line taken, FALSE when the requester was cancelled or did not open.
 */
static BOOL line_ask(struct gui *gui, const struct line_question *question, char *typed)
{
	/* string.gadget's own buffers hold 128 bytes, whatever STRINGA_MaxChars says: an address needs larger ones */
	char *buffers = AllocVec(LINE_BUFFERS * question->size, MEMF_ANY | MEMF_CLEAR);
	if (buffers == NULL)
		return FALSE;
	STRPTR text = NULL;
	struct Gadget *line;
	Object *root;
	Object *requester = line_window_make(gui, question, buffers, &line, &root);
	struct Window *window = requester != NULL ? (struct Window *)RA_OpenWindow(requester) : NULL;
	if (window != NULL)
	{
		ActivateLayoutGadget((struct Gadget *)root, window, NULL, (ULONG)line);
		if (line_serve(requester))
			GetAttr(STRINGA_TextVal, (Object *)line, (ULONG *)&text);
	}
	BOOL taken = text != NULL;
	if (taken)
		snprintf(typed, question->size, "%s", (const char *)text);
	DisposeObject(requester); /* closes the window, frees the gadgets; NULL is passed over */
	FreeVec(buffers);
	return taken;
}

/**
 * jump_ask() - Ask for a time and move the film there.
 * @gui: the front
 */
void jump_ask(struct gui *gui)
{
	static const struct line_question question = {"Jump to time (minutes:seconds)", "Jump", "0:00", FILM_TIME_SIZE, 0};
	char typed[FILM_TIME_SIZE];
	if (line_ask(gui, &question, typed))
		engine_seek(gui->engine, film_time_typed(typed), TRUE);
}

/**
 * url_ask() - Ask for an address and play the film there in place of the playlist.
 * @gui: the front
 */
void url_ask(struct gui *gui)
{
	static const struct line_question question = {"Open URL (http:// or https://)", "Open", "https://", FILM_NAME_SIZE,
	                                              URL_CHARS};
	char typed[FILM_NAME_SIZE];
	if (line_ask(gui, &question, typed) && typed[0] != 0)
		film_open(gui, (CONST_STRPTR)typed, "", TRUE);
}
