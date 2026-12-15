/* SPDX-License-Identifier: MPL-2.0 */
/*
 * gui_controls.c - the controls: the seek slider, and under it a row with the buttons, the volume
 * and a status line.
 *
 * Two windows have them, both ReAction's:
 *
 * - the player's window, with the picture above them: a space gadget the engine draws into;
 * - the strip, a window without a border along a full screen's foot (gui_screen.c).
 *
 * Here they are made and freed, brought up to the film, and what their gadgets do is done.  What
 * comes to the windows besides goes on to the menus (gui_menu.c), and the keys and the clicks on
 * the picture to gui_input.c.
 */
#include <stdio.h>
#include <string.h>
#include <intuition/gadgetclass.h>
#include <classes/window.h>
#include <gadgets/layout.h>
#include <gadgets/space.h>
#include <gadgets/button.h>
#include <gadgets/slider.h>
#include <clib/alib_protos.h>
#include <proto/intuition.h>
#include <proto/window.h>
#include <proto/layout.h>
#include <proto/space.h>
#include <proto/button.h>
#include <reaction/reaction_macros.h>

#include "gui_private.h"

#define STATUS_PART_SIZE 24   /* the status line's part that says what the engine does */
#define PICTURE_MIN_WIDTH 320 /* the smallest picture box */
#define PICTURE_MIN_HEIGHT 180
#define PICTURE_WIDTH 960     /* the box the window opens with */
#define PICTURE_HEIGHT 540
#define SEEK_STEPS 1000       /* the seek slider's range */
#define VOLUME_WEIGHT 25      /* the volume slider's share of the row, the status line's being 100 */
#define PLAY_LABEL "Play"     /* the play button while the film stands still */
#define PAUSE_LABEL "Pause"   /* and while it plays */

/* What the status line calls each enum engine_state */
static const char *const state_names[] = {"No film", "Paused", "Playing", "Ended", "Opening"};

/* ---- the controls made and freed ----------------------------------------------------- */

/**
 * gadgets_make() - Make a window's gadgets.
 * @controls: the window
 * @picture:  with the picture box
 * @volume:   where the volume slider stands, 0 to SETTINGS_VOLUME_FULL
 *
 * Return: TRUE, FALSE when one could not be made; those made are freed then.
 */
static BOOL gadgets_make(struct controls *controls, BOOL picture, ULONG volume)
{
	struct Gadget **gadgets = controls->gadgets;
	if (picture)
		gadgets[GID_PICTURE] = (struct Gadget *)NewObject(SPACE_GetClass(), NULL, GA_ID, GID_PICTURE,
		                                                  SPACE_MinWidth, PICTURE_MIN_WIDTH,
		                                                  SPACE_MinHeight, PICTURE_MIN_HEIGHT, TAG_END);
	gadgets[GID_SEEK] = slider_make(GID_SEEK, 0, SEEK_STEPS, 0, NULL);
	gadgets[GID_PREVIOUS] = button_make(GID_PREVIOUS, (CONST_STRPTR) "|<");
	gadgets[GID_PLAY] = button_make(GID_PLAY, (CONST_STRPTR)PAUSE_LABEL); /* the longer label sizes it for both */
	gadgets[GID_STOP] = button_make(GID_STOP, (CONST_STRPTR) "Stop");
	gadgets[GID_NEXT] = button_make(GID_NEXT, (CONST_STRPTR) ">|");
	gadgets[GID_VOLUME] = slider_make(GID_VOLUME, 0, SETTINGS_VOLUME_FULL, volume, NULL);
	gadgets[GID_STATUS] = (struct Gadget *)NewObject(BUTTON_GetClass(), NULL, GA_ID, GID_STATUS, GA_ReadOnly, TRUE, GA_Text,
	                                                 (ULONG)state_names[ENGINE_EMPTY], BUTTON_Justification, BCJ_LEFT, TAG_END);
	controls->volume = volume;
	return gadgets_made(gadgets, picture ? GID_PICTURE : GID_SEEK, GID_COUNT);
}

/**
 * root_make() - Lay a window's gadgets out: the picture box where there is one, the seek slider, the row.
 * @gadgets: the gadgets, made
 *
 * Return: the layout, NULL without memory.
 */
static Object *root_make(struct Gadget **gadgets)
{
	Object *row = NewObject(LAYOUT_GetClass(), NULL,
	                        LAYOUT_Orientation, LAYOUT_ORIENT_HORIZ,
	                        LAYOUT_AddChild, (ULONG)gadgets[GID_PREVIOUS], CHILD_WeightedWidth, 0,
	                        LAYOUT_AddChild, (ULONG)gadgets[GID_PLAY], CHILD_WeightedWidth, 0,
	                        LAYOUT_AddChild, (ULONG)gadgets[GID_STOP], CHILD_WeightedWidth, 0,
	                        LAYOUT_AddChild, (ULONG)gadgets[GID_NEXT], CHILD_WeightedWidth, 0,
	                        LAYOUT_AddChild, (ULONG)gadgets[GID_VOLUME], CHILD_WeightedWidth, VOLUME_WEIGHT,
	                        LAYOUT_AddChild, (ULONG)gadgets[GID_STATUS],
	                        TAG_END);
	return NewObject(LAYOUT_GetClass(), NULL,
	                 LAYOUT_Orientation, LAYOUT_ORIENT_VERT,
	                 LAYOUT_SpaceOuter, TRUE,
	                 gadgets[GID_PICTURE] != NULL ? LAYOUT_AddChild : TAG_IGNORE, (ULONG)gadgets[GID_PICTURE],
	                 LAYOUT_AddChild, (ULONG)gadgets[GID_SEEK],
	                 CHILD_WeightedHeight, 0,
	                 LAYOUT_AddChild, (ULONG)row,
	                 CHILD_WeightedHeight, 0,
	                 TAG_END);
}

/**
 * controls_make() - Make and open a window with the controls.
 * @controls: the window to make
 * @screen:   NULL for the player's window, with the picture box above the controls; else the full screen, for the
 *            borderless strip of controls along its foot
 * @volume:   where the volume slider stands, 0 to SETTINGS_VOLUME_FULL
 *
 * Return: TRUE with the window open, FALSE when it could not be made or opened.
 */
BOOL controls_make(struct controls *controls, struct Screen *screen, ULONG volume)
{
	controls->status[0] = 0;
	Object *root = gadgets_make(controls, screen == NULL, volume) ? root_make(controls->gadgets) : NULL;
	if (root == NULL)
		return FALSE;
	if (screen == NULL)
		controls->window_object = NewObject(WINDOW_GetClass(), NULL,
		                                    WA_Title, (ULONG) "Kinora",
		                                    WA_DragBar, TRUE,
		                                    WA_DepthGadget, TRUE,
		                                    WA_CloseGadget, TRUE,
		                                    WA_SizeGadget, TRUE,
		                                    WA_Activate, TRUE,
		                                    WA_NewLookMenus, TRUE,
		                                    WA_InnerWidth, PICTURE_WIDTH,
		                                    WA_InnerHeight, PICTURE_HEIGHT,
		                                    WA_IDCMP, IDCMP_RAWKEY | IDCMP_MENUPICK | IDCMP_NEWSIZE | IDCMP_MOUSEBUTTONS,
		                                    WINDOW_Position, WPOS_CENTERSCREEN,
		                                    WINDOW_ParentGroup, (ULONG)root,
		                                    TAG_END);
	else
		controls->window_object = NewObject(WINDOW_GetClass(), NULL,
		                                    WA_CustomScreen, (ULONG)screen,
		                                    WA_Borderless, TRUE,
		                                    WA_Left, 0,
		                                    WA_Width, screen->Width,
		                                    WA_Activate, FALSE,
		                                    WA_IDCMP, IDCMP_RAWKEY,
		                                    WINDOW_ParentGroup, (ULONG)root,
		                                    TAG_END);
	if (controls->window_object == NULL)
		DisposeObject(root);
	else
		controls->window = (struct Window *)RA_OpenWindow(controls->window_object);
	return controls->window != NULL;
}

/**
 * controls_free() - Close a window with the controls and free its gadgets.
 * @controls: the window; one that was not made is left alone
 */
void controls_free(struct controls *controls)
{
	if (controls->window_object != NULL)
		DisposeObject(controls->window_object); /* closes the window, frees the gadgets */
	*controls = (struct controls){0};
}

/* ---- the controls brought up to the film --------------------------------------------- */

/**
 * status_line() - Write the status line: where the film is, its length ("live" for a stream without an end), what the
 * engine does, the picture's size, and the pictures dropped.
 * @status: the engine's status
 * @text:   gets the line, STATUS_SIZE bytes
 *
 * While a film by URL waits for its queues to fill, the engine's part is "Buffering 40 %".
 */
static void status_line(const struct engine_status *status, char *text)
{
	char position_text[FILM_TIME_SIZE], length_text[FILM_TIME_SIZE] = "live";
	film_time_text(status->position, position_text, sizeof(position_text));
	if (!status->live)
		film_time_text(status->duration, length_text, sizeof(length_text)); /* 0:00 for one not known */
	char state_text[STATUS_PART_SIZE];
	if (status->buffering)
		snprintf(state_text, sizeof(state_text), "Buffering %lu %%", (unsigned long)status->buffered);
	else
		strcpy(state_text, state_names[status->state]);
	BOOL failed = status->error != 0 && status->error != ENGINE_ERR_ENDED; /* an open the user ended did not fail */
	snprintf(text, STATUS_SIZE, "%s / %s  %s%s  %lux%lu  %lu dropped", position_text, length_text, state_text,
	         failed ? " (error)" : "", (unsigned long)status->width, (unsigned long)status->height,
	         (unsigned long)status->frames_dropped);
}

/**
 * slider_put() - Put a slider at a level, unless the user holds it.
 * @controls: its window
 * @id:       the slider
 * @level:    the level
 *
 * Return: TRUE, FALSE when the user holds it.
 */
static BOOL slider_put(struct controls *controls, enum gadget_id id, ULONG level)
{
	if ((controls->gadgets[id]->Flags & GFLG_SELECTED) != 0)
		return FALSE;
	SetGadgetAttrs(controls->gadgets[id], controls->window, NULL, SLIDER_Level, level, TAG_DONE);
	return TRUE;
}

/**
 * controls_follow() - Bring one window's status line, play button and sliders up to the film and the volume.
 * @controls: the window; one that is not open is left alone
 * @status:   the engine's status
 * @volume:   the volume, 0 to SETTINGS_VOLUME_FULL: the other window or an ARexx script may have changed it
 */
void controls_follow(struct controls *controls, const struct engine_status *status, ULONG volume)
{
	if (controls->window == NULL)
		return;
	CONST_STRPTR play_label = status->state == ENGINE_PLAYING ? (CONST_STRPTR)PAUSE_LABEL : (CONST_STRPTR)PLAY_LABEL;
	if (play_label != controls->play_label)
	{
		controls->play_label = play_label;
		gadget_set(controls->gadgets[GID_PLAY], controls->window, GA_Text, (ULONG)play_label);
	}
	char text[STATUS_SIZE];
	status_line(status, text);
	if (strcmp(text, controls->status) != 0)
	{
		strcpy(controls->status, text);
		SetGadgetAttrs(controls->gadgets[GID_STATUS], controls->window, NULL, GA_Text, (ULONG)controls->status, TAG_DONE);
	}
	if (status->duration != VC_TIME_UNKNOWN && status->duration > 0 && status->position >= 0)
		slider_put(controls, GID_SEEK, (ULONG)(status->position * SEEK_STEPS / status->duration));
	if (volume != controls->volume && slider_put(controls, GID_VOLUME, volume))
		controls->volume = volume;
}

/**
 * picture_box() - Where the picture box is in the player's window now.
 * @gui:   the front, its window open
 * @place: filled in
 */
void picture_box(struct gui *gui, struct display_place *place)
{
	struct IBox *box = NULL;
	GetAttr(SPACE_AreaBox, (Object *)gui->player.gadgets[GID_PICTURE], (ULONG *)&box);
	*place = (struct display_place){.window = gui->player.window};
	if (box != NULL)
	{
		place->left = box->Left;
		place->top = box->Top;
		place->width = box->Width;
		place->height = box->Height;
	}
}

/* ---- what comes to the windows ------------------------------------------------------- */

/**
 * seek_to_level() - Move in the film to where a seek slider was put.
 * @gui:   the front
 * @level: the slider's level, 0 to SEEK_STEPS
 */
static void seek_to_level(struct gui *gui, ULONG level)
{
	struct engine_status status;
	engine_status(gui->engine, &status);
	if (status.duration != VC_TIME_UNKNOWN)
		engine_seek(gui->engine, status.duration * (VCTime)level / SEEK_STEPS, TRUE);
}

/**
 * gadget_used() - Act on a gadget.
 * @gui:  the front
 * @id:   the gadget's number
 * @code: its value: a slider's level
 */
static void gadget_used(struct gui *gui, ULONG id, ULONG code)
{
	gui->strip_idle_ticks = 0;
	switch (id)
	{
	case GID_PLAY:
		play_toggle(gui);
		break;
	case GID_STOP:
		film_stop(gui);
		break;
	case GID_PREVIOUS:
		film_play(gui, playlist_previous(&gui->playlist));
		break;
	case GID_NEXT:
		film_play(gui, playlist_next(&gui->playlist));
		break;
	case GID_SEEK:
		seek_to_level(gui, code);
		break;
	case GID_VOLUME:
		volume_set(gui, code);
		break;
	default:
		break;
	}
}

/**
 * window_resized() - The player's window has another size: tell the engine where the picture box is.
 * @gui: the front
 */
static void window_resized(struct gui *gui)
{
	struct display_place place;
	if (gui->screen != NULL)
		return; /* the picture is on the full screen */
	picture_box(gui, &place);
	engine_place(gui->engine, &place);
}

/**
 * controls_input_take() - Take what one of the windows has to say.
 * @gui:      the front
 * @controls: the window; one that is not open says nothing
 *
 * A key or gadget may close the window asked: it is looked at anew for every message.
 */
void controls_input_take(struct gui *gui, struct controls *controls)
{
	ULONG result;
	UWORD code = 0;
	while (!gui->quit && controls->window_object != NULL &&
	       (result = RA_HandleInput(controls->window_object, &code)) != WMHI_LASTMSG)
	{
		switch (result & WMHI_CLASSMASK)
		{
		case WMHI_CLOSEWINDOW:
			gui->quit = TRUE;
			break;
		case WMHI_GADGETUP:
			gadget_used(gui, result & WMHI_GADGETMASK, code);
			break;
		case WMHI_MENUPICK:
			menu_used(gui, (UWORD)(result & WMHI_MENUMASK));
			break;
		case WMHI_RAWKEY:
			key_used(gui, result & WMHI_KEYMASK);
			break;
		case WMHI_NEWSIZE:
			window_resized(gui);
			break;
		case WMHI_MOUSEBUTTONS:
			window_clicked(gui, code); /* only the player's window asks for the buttons */
			break;
		default:
			break;
		}
	}
}
