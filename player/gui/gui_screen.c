/* SPDX-License-Identifier: MPL-2.0 */
/*
 * gui_screen.c - full screen: the picture on a screen of its own, and the
 * controls shown over its foot while the pointer moves.
 *
 * The screen is in the mode chosen in the settings, else in the
 * Workbench's, and up to DISPLAY_PARTS pictures tall; the decoder writes
 * the pictures into it and the display scrolls (display_screen.c).  A
 * borderless window over its first picture height takes the keys and the
 * pointer's moves.
 *
 * A moving pointer brings up a strip of controls along the screen's foot,
 * a window at the foot of the first picture height.  While it shows, the
 * picture stands in the rows above it in every picture height and is
 * scrolled as ever; the display copies the strip's rows from the first
 * into the others (docs/architecture.md 7.1).  When the pointer has been
 * still for a few seconds the strip goes and the picture has the whole
 * screen again.
 *
 * Where the display has an overlay and the settings ask for it, the screen
 * is one picture tall, and the decoder's own frames are shown on the
 * display's plane over it (display_plane.c): nothing is scrolled, and the
 * strip covers the picture's foot while it shows.  A film whose decoder
 * has no such frames is refused there (REFUSAL_OVERLAY); the screen is then
 * opened anew the tall way, and nothing is said.
 *
 * A screen Picasso96 does not open, or one the engine refuses, now or once
 * the decoder knows the picture's size, is left: the picture stays in the
 * window, and a requester says why (display_refusal.h).
 *
 * The pointer itself shows only while the film stands still, the strip up
 * or not.  While the film plays the picture heights flip, and VideoCore.card
 * moves the view at once but the pointer only at the next blank: a pointer
 * shown then jumps between two places.  On the overlay nothing flips, and
 * the pointer shows all the time.
 */
#include <intuition/screens.h>
#include <libraries/Picasso96.h>
#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <proto/Picasso96.h>

#include "gui_private.h"

#define POINTER_WORDS 6  /* an empty pointer image: two control words, one line of two planes, two end words */
#define POINTER_HEIGHT 1 /* its lines */
#define POINTER_WIDTH 16 /* and its pixels across: a sprite's */
#define STRIP_IDLE_TICKS 12u /* ticks with the pointer still and no control used after which the strip goes: three seconds */

static UWORD __chip blank_pointer[POINTER_WORDS]; /* the empty pointer: every pixel clear; in Chip RAM, as SetPointer() wants */

/**
 * full_screen_place() - Where on the full screen the picture goes: all of it, or above the strip.
 * @gui:   the front, the full screen open
 * @place: filled in; with the strip up, the picture's rows are rounded down to DISPLAY_EVEN_STEP and the rest are the foot
 */
void full_screen_place(const struct gui *gui, struct display_place *place)
{
	*place = (struct display_place){.screen = gui->screen, .width = (LONG)gui->screen_width, .height = (LONG)gui->screen_height,
	                                .overlay = gui->screen_overlay};
	if (gui->strip.window == NULL)
		return;
	ULONG above = gui->screen_height - (ULONG)gui->strip.window->Height;
	place->height = (LONG)(above / DISPLAY_EVEN_STEP * DISPLAY_EVEN_STEP);
	place->foot = (LONG)gui->screen_height - place->height;
}

/**
 * place_set() - Tell the engine where on the full screen the picture goes.
 * @gui: the front, the full screen open
 *
 * Return: 0, or the engine's refusal of the screen.
 */
static LONG place_set(struct gui *gui)
{
	struct display_place place;
	full_screen_place(gui, &place);
	return engine_place(gui->engine, &place);
}

/**
 * full_screen_pointer_shown() - Whether the pointer shows on the full screen.
 * @gui: the front
 *
 * Return: TRUE on a full screen whose film stands still, and always on the
 * display's overlay: nothing is scrolled there, so the pointer does not
 * jump.  FALSE without a full screen.
 */
BOOL full_screen_pointer_shown(const struct gui *gui)
{
	return gui->screen != NULL && (!gui->film_playing || gui->screen_overlay);
}

/**
 * pointer_set() - Show or hide the pointer in a window of the full screen (full_screen_pointer_shown()).
 * @gui:    the front, the full screen open
 * @window: the window; NULL does nothing
 */
static void pointer_set(const struct gui *gui, struct Window *window)
{
	if (window == NULL)
		return;
	if (full_screen_pointer_shown(gui))
		ClearPointer(window);
	else
		SetPointer(window, blank_pointer, POINTER_HEIGHT, POINTER_WIDTH, 0, 0);
}

/**
 * full_screen_pointer() - Bring the full screen's pointer up to the film: hidden while it plays (gui->film_playing).
 * @gui: the front; without a full screen nothing happens
 *
 * Both of the screen's windows take it: the strip's has a pointer of its own once it is the active one.
 */
void full_screen_pointer(const struct gui *gui)
{
	pointer_set(gui, gui->screen_window);
	pointer_set(gui, gui->strip.window);
}

/**
 * strip_hide() - Take the controls off the full screen and give the picture the whole of it.
 * @gui:          the front
 * @screen_stays: the screen stays: tell the engine its new place
 */
static void strip_hide(struct gui *gui, BOOL screen_stays)
{
	if (gui->strip.window_object == NULL)
		return;
	controls_free(&gui->strip);
	if (screen_stays)
		place_set(gui);
}

/**
 * strip_show() - Bring the controls up along the full screen's foot.
 * @gui: the front, the full screen open
 */
static void strip_show(struct gui *gui)
{
	gui->strip_idle_ticks = 0;
	if (gui->strip.window_object != NULL)
		return;
	if (!controls_make(&gui->strip, gui->screen, gui->settings.volume))
	{
		controls_free(&gui->strip);
		return;
	}
	struct Window *window = gui->strip.window;
	ChangeWindowBox(window, 0, (WORD)((LONG)gui->screen_height - window->Height), (WORD)gui->screen_width, window->Height);
	pointer_set(gui, window); /* a new window shows the pointer */
	place_set(gui);
	film_follow(gui); /* its status line and seek slider as the film is now */
}

/**
 * full_screen_close() - Close the full screen, its strip and its window.
 * @gui: the front; the engine no longer shows pictures on the screen
 */
void full_screen_close(struct gui *gui)
{
	strip_hide(gui, FALSE);
	if (gui->screen_window != NULL)
		CloseWindow(gui->screen_window);
	gui->screen_window = NULL;
	if (gui->screen != NULL)
		p96CloseScreen(gui->screen);
	gui->screen = NULL;
	gui->screen_overlay = FALSE;
}

/**
 * full_screen_mode() - The screen mode the full screen opens in.
 * @gui: the front, its window open
 *
 * Return: the mode the settings name; with none named, or one the display
 * cannot use (gone with another monitor, say), the Workbench's.
 */
ULONG full_screen_mode(const struct gui *gui)
{
	ULONG mode = gui->settings.screen_mode;
	return display_mode_usable(mode) ? mode : (ULONG)GetVPModeID(&gui->player.window->WScreen->ViewPort);
}

/**
 * full_screen_size() - The size of the full screen's mode.
 * @gui:    the front, its window open
 * @width:  gets its pixels
 * @height: gets its rows
 */
void full_screen_size(const struct gui *gui, ULONG *width, ULONG *height)
{
	ULONG mode = full_screen_mode(gui);
	*width = p96GetModeIDAttr(mode, P96IDA_WIDTH);
	*height = p96GetModeIDAttr(mode, P96IDA_HEIGHT);
}

/**
 * full_screen_open() - Open a screen in its mode (full_screen_mode()), as many pictures tall as the card's memory allows.
 * @gui:     the front
 * @overlay: the picture goes onto the display's overlay: the screen is one picture tall
 * @refusal: gets why, when no screen or window opened
 *
 * The screen is black, and a borderless window on it takes the keys and the
 * pointer's moves; the pointer shows on it while the film stands still.
 *
 * Return: TRUE, FALSE when no screen or window opened.
 */
static BOOL full_screen_open(struct gui *gui, BOOL overlay, struct display_refusal *refusal)
{
	ULONG mode = full_screen_mode(gui);
	ULONG depth = p96GetModeIDAttr(mode, P96IDA_DEPTH);
	full_screen_size(gui, &gui->screen_width, &gui->screen_height);
	gui->screen_overlay = overlay;
	for (ULONG parts = overlay ? 1 : DISPLAY_PARTS; parts >= 1 && gui->screen == NULL; parts--)
		gui->screen = p96OpenScreenTags(P96SA_DisplayID, mode,
		                                P96SA_Width, gui->screen_width,
		                                P96SA_Height, gui->screen_height * parts,
		                                P96SA_Depth, depth,
		                                P96SA_Quiet, TRUE,
		                                P96SA_ShowTitle, FALSE,
		                                P96SA_AutoScroll, FALSE,
		                                P96SA_Title, (ULONG) "Kinora",
		                                TAG_DONE);
	if (gui->screen == NULL)
	{
		*refusal = (struct display_refusal){.reason = REFUSAL_NO_SCREEN};
		return FALSE;
	}
	p96RectFill(&gui->screen->RastPort, 0, 0, (UWORD)(gui->screen->Width - 1), (UWORD)(gui->screen->Height - 1), 0);
	gui->screen_window = OpenWindowTags(NULL,
	                                    WA_CustomScreen, (ULONG)gui->screen,
	                                    WA_Left, 0,
	                                    WA_Top, 0,
	                                    WA_Width, gui->screen_width,
	                                    WA_Height, gui->screen_height,
	                                    WA_Backdrop, TRUE,
	                                    WA_Borderless, TRUE,
	                                    WA_Activate, TRUE,
	                                    WA_RMBTrap, TRUE,
	                                    WA_ReportMouse, TRUE,
	                                    WA_IDCMP, IDCMP_RAWKEY | IDCMP_MOUSEMOVE | IDCMP_MOUSEBUTTONS,
	                                    TAG_DONE);
	if (gui->screen_window == NULL)
	{
		*refusal = (struct display_refusal){.reason = REFUSAL_NO_MEMORY};
		return FALSE;
	}
	pointer_set(gui, gui->screen_window);
	return TRUE;
}

/**
 * full_screen_leave() - Move the picture back into the window, and close the full screen.
 * @gui: the front
 *
 * The engine is given the window before the screen closes.
 */
static void full_screen_leave(struct gui *gui)
{
	picture_to_box(gui);
	full_screen_close(gui);
}

/**
 * full_screen_refused() - Leave a full screen that does not take the pictures, and say why in a requester.
 * @gui:     the front, its full screen's size set
 * @refusal: why
 *
 * The reason is kept for ARexx FULLSCREEN (gui->screen_refused).
 */
static void full_screen_refused(struct gui *gui, const struct display_refusal *refusal)
{
	struct display_mode_size mode = {.width = gui->screen_width, .height = gui->screen_height,
	                                 .depth = p96GetModeIDAttr(full_screen_mode(gui), P96IDA_DEPTH)};
	full_screen_leave(gui);
	display_refusal_write(refusal, &mode, gui->screen_refused, sizeof(gui->screen_refused));
	if (gui->screen_refused[0] != 0)
		refusal_tell(gui, gui->screen_refused);
}

/**
 * full_screen_enter() - Open the full screen one of the two ways, and move the picture to it.
 * @gui:     the front, no full screen open
 * @overlay: the picture goes onto the display's overlay
 * @refusal: gets why not: the front's reason, or the engine's
 *
 * Return: TRUE with the picture on the screen; FALSE with the screen open or not, for the caller to leave.
 */
static BOOL full_screen_enter(struct gui *gui, BOOL overlay, struct display_refusal *refusal)
{
	*refusal = (struct display_refusal){.reason = REFUSAL_NONE};
	if (full_screen_open(gui, overlay, refusal) && place_set(gui) == 0)
		return TRUE;
	if (refusal->reason == REFUSAL_NONE)
	{
		struct engine_status status;
		engine_status(gui->engine, &status);
		*refusal = status.place_refusal; /* the engine refused the screen */
	}
	return FALSE;
}

/**
 * full_screen_without_overlay() - The display's overlay did not take the film: open the full screen the tall way.
 * @gui: the front, the full screen open on the overlay
 *
 * The picture goes back into the window while the screen is opened anew.
 * Nothing is said, unless the tall screen is refused as well.
 */
static void full_screen_without_overlay(struct gui *gui)
{
	struct display_refusal refusal;
	gui->overlay_refused = TRUE; /* nor is the window's box tried on it for this film */
	full_screen_leave(gui);
	if (!full_screen_enter(gui, FALSE, &refusal))
		full_screen_refused(gui, &refusal);
}

/**
 * full_screen_toggle() - Move the picture to a screen of its own, or back into the window.
 * @gui: the front
 *
 * The engine is given the new place before the old one closes.  A screen
 * that does not open, or that the engine refuses, is closed again: the
 * picture stays in the window, and a requester says why.  The display's
 * overlay is tried first where it is wanted (overlay_wanted()); a film it
 * does not take gets the tall screen, at once and whenever the full screen
 * is opened again for it.
 */
void full_screen_toggle(struct gui *gui)
{
	gui->screen_refused[0] = 0;
	if (gui->screen != NULL)
	{
		full_screen_leave(gui);
		return;
	}
	struct display_refusal refusal;
	BOOL overlay = overlay_wanted(gui);
	if (full_screen_enter(gui, overlay, &refusal))
		return;
	if (overlay && refusal.reason == REFUSAL_OVERLAY)
		full_screen_without_overlay(gui);
	else
		full_screen_refused(gui, &refusal);
}

/**
 * full_screen_follow() - Leave the full screen once the engine says it does not take the pictures, and say why.
 * @gui:    the front
 * @status: the engine's status, just asked
 *
 * The decoder can refuse a screen the engine took when it learns the
 * picture's size: when a film opens, or when its picture changes shape.
 */
void full_screen_follow(struct gui *gui, const struct engine_status *status)
{
	if (gui->screen == NULL || status->place_refusal.reason == REFUSAL_NONE)
		return;
	if (gui->screen_overlay && status->place_refusal.reason == REFUSAL_OVERLAY)
		full_screen_without_overlay(gui); /* this film's decoder has no frames the overlay shows */
	else
		full_screen_refused(gui, &status->place_refusal);
}

/**
 * full_screen_signals() - What the full screen's windows signal the front with.
 * @gui: the front
 *
 * Return: the signal bits, 0 without a full screen.
 */
ULONG full_screen_signals(const struct gui *gui)
{
	ULONG signals = window_signals(gui->strip.window_object);
	if (gui->screen_window != NULL)
		signals |= 1UL << gui->screen_window->UserPort->mp_SigBit;
	return signals;
}

/**
 * full_screen_input_take() - Take the keys typed on the full screen, the pointer's moves and clicks, and what the strip says.
 * @gui: the front
 *
 * A key may close the screen, and its window with it: the port is looked up anew for every message.
 */
void full_screen_input_take(struct gui *gui)
{
	struct IntuiMessage *message;
	while (gui->screen_window != NULL && (message = (struct IntuiMessage *)GetMsg(gui->screen_window->UserPort)) != NULL)
	{
		ULONG class = message->Class;
		UWORD code = message->Code;
		BOOL moved = message->MouseX != gui->pointer_x || message->MouseY != gui->pointer_y;
		gui->pointer_x = message->MouseX;
		gui->pointer_y = message->MouseY;
		ReplyMsg(&message->ExecMessage);
		if (class == IDCMP_RAWKEY)
			key_used(gui, code);
		else if (class == IDCMP_MOUSEBUTTONS && code == SELECTDOWN && click_doubled(gui))
			full_screen_toggle(gui); /* a double click on the full screen: back into the window */
		else if (class == IDCMP_MOUSEMOVE && moved) /* an event that moves nothing (another program's) shows no strip */
			strip_show(gui);
	}
	controls_input_take(gui, &gui->strip);
}

/**
 * full_screen_tick() - A tick has passed: take the strip away once the pointer has been still and no control used for long enough.
 * @gui: the front
 */
void full_screen_tick(struct gui *gui)
{
	if (gui->strip.window_object != NULL && ++gui->strip_idle_ticks >= STRIP_IDLE_TICKS)
		strip_hide(gui, TRUE);
}
