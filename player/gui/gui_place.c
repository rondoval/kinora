/* SPDX-License-Identifier: MPL-2.0 */
/*
 * gui_place.c - where the picture goes: the place the front names the engine.
 *
 * That is the box in the player's window, or the full screen (gui_screen.c
 * opens and closes it).  Either can be shown on the display's overlay, where
 * the settings ask for it and the display has one (display.h): a full screen
 * for as long as it is open, the window's box only while nothing covers it.
 * So the box is looked at with every tick, and changes its way when a
 * window or a menu comes over it or leaves it.
 *
 * A film whose decoder the overlay does not serve is shown the other way
 * until another film opens (gui->overlay_refused).
 */
#include <gadgets/space.h>
#include <proto/intuition.h>

#include "gui_private.h"

#define BOX_CLEAR_TICKS 2u /* ticks the picture box must be clear before it goes back onto the overlay: half a second */

/**
 * picture_box() - Where the picture box is in the player's window now.
 * @gui:   the front, its window open
 * @place: filled in
 */
void picture_box(struct gui *gui, struct display_place *place)
{
	struct IBox *box = NULL;
	GetAttr(SPACE_AreaBox, (Object *)gui->player.gadgets[GID_PICTURE], (ULONG *)&box);
	*place = (struct display_place){.window = gui->player.window, .overlay = gui->box_overlay};
	if (box != NULL)
	{
		place->left = box->Left;
		place->top = box->Top;
		place->width = box->Width;
		place->height = box->Height;
	}
}

/**
 * picture_place() - Where the picture goes at the moment: on the full screen while there is one, else in the window's
 * box.
 * @gui:   the front
 * @place: filled in
 */
void picture_place(struct gui *gui, struct display_place *place)
{
	if (gui->screen == NULL)
		picture_box(gui, place);
	else
		full_screen_place(gui, place);
}

/**
 * overlay_wanted() - Whether this film's picture is to go onto the display's overlay where it can.
 * @gui: the front
 *
 * Return: TRUE while the settings ask for it, the display has an overlay,
 * and this film's decoder has not refused it (gui->overlay_refused).
 */
BOOL overlay_wanted(const struct gui *gui)
{
	return gui->settings.overlay && !gui->overlay_refused && display_overlay_usable();
}

/**
 * box_tell() - Tell the engine where the picture box is, and which way it is shown.
 * @gui: the front, its window open
 */
static void box_tell(struct gui *gui)
{
	struct display_place place;
	picture_box(gui, &place);
	engine_place(gui->engine, &place);
}

/**
 * box_overlay_possible() - Whether the picture box could be shown on the display's overlay just now.
 * @gui: the front, its window open
 *
 * The overlay is wanted for this film (overlay_wanted()), and nothing
 * covers the box (display_box_clear()).
 *
 * Return: TRUE when it could.
 */
static BOOL box_overlay_possible(struct gui *gui)
{
	struct display_place place;
	if (!overlay_wanted(gui))
		return FALSE;
	picture_box(gui, &place);
	return display_box_clear(&place);
}

/**
 * box_way_set() - Note how the picture box is shown from here on: on the overlay, or by copies into the window.
 * @gui:     the front
 * @overlay: on the overlay
 */
static void box_way_set(struct gui *gui, BOOL overlay)
{
	gui->box_overlay = overlay;
	gui->box_clear_ticks = 0;
}

/**
 * box_show() - Show the picture box one way or the other, and tell the engine.
 * @gui:     the front, the picture in its window
 * @overlay: on the overlay
 */
static void box_show(struct gui *gui, BOOL overlay)
{
	box_way_set(gui, overlay);
	box_tell(gui);
}

/**
 * picture_to_box() - The picture goes into the window's box, or the box changed: tell the engine the place.
 * @gui: the front, its window open
 *
 * On the overlay when that is possible now; else the picture is copied into
 * the window, and the ticks look again.
 */
void picture_to_box(struct gui *gui)
{
	box_show(gui, box_overlay_possible(gui));
}

/**
 * place_for_film() - Where the picture of a film about to open goes.
 * @gui:   the front
 * @place: filled in: the full screen while there is one, else the window's box, its way decided anew
 *
 * Another film has another decoder, so the overlay is tried again where
 * the last film's did not serve it.
 */
void place_for_film(struct gui *gui, struct display_place *place)
{
	gui->overlay_refused = FALSE;
	if (gui->screen == NULL)
		box_way_set(gui, box_overlay_possible(gui));
	picture_place(gui, place);
}

/**
 * box_overlay_tick() - A tick has passed: see whether the picture box can still, or again, be shown on the overlay.
 * @gui: the front
 *
 * A plane of the display hides what the screen has under it, so the box
 * leaves the overlay as soon as something covers it, and the picture is
 * copied into the window as on a machine without an overlay.  It goes back
 * once the box has been clear for BOX_CLEAR_TICKS ticks: a window dragged
 * across it does not make the picture change its way twice a second.
 */
void box_overlay_tick(struct gui *gui)
{
	if (gui->screen != NULL || gui->player.window == NULL)
		return;
	BOOL overlay = gui->box_overlay, possible = box_overlay_possible(gui);
	if (overlay && !possible)
		box_show(gui, FALSE);
	else if (!overlay && possible && ++gui->box_clear_ticks >= BOX_CLEAR_TICKS)
		box_show(gui, TRUE);
	else if (!possible)
		gui->box_clear_ticks = 0;
}

/**
 * box_overlay_follow() - Take the picture box off the overlay once the engine says the overlay does not show it.
 * @gui:    the front
 * @status: the engine's status, just asked
 *
 * The engine looks at the box with every picture, so it notices a window or
 * a menu over it first (REFUSAL_COVERED).  Any other reason is this film's
 * decoder: the overlay is left alone until another film opens.
 */
void box_overlay_follow(struct gui *gui, const struct engine_status *status)
{
	if (gui->screen != NULL || !gui->box_overlay || status->place_refusal.reason == REFUSAL_NONE)
		return;
	if (status->place_refusal.reason != REFUSAL_COVERED)
		gui->overlay_refused = TRUE;
	box_show(gui, FALSE);
}

/**
 * picture_on_overlay() - Whether the picture is shown on the display's overlay now, in the window or on the full screen.
 * @gui: the front
 *
 * Return: TRUE when it is.
 */
BOOL picture_on_overlay(const struct gui *gui)
{
	return gui->screen != NULL ? gui->screen_overlay : gui->box_overlay;
}
