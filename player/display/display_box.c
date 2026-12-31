/* SPDX-License-Identifier: MPL-2.0 */
/*
 * display_box.c - whether a window's box is free for the display's planes.
 *
 * A plane of the display hides whatever the screen has at its place
 * (display_plane.c), so a box is shown on one only while it lies open on
 * its screen.  The front asks before it names such a place, and the display
 * asks again at every poll.
 *
 * "Layer" here is Intuition's: the part of a screen a window draws into,
 * cut in pieces by the windows over it.  Elsewhere in the display it is the
 * plane of subtitles over the picture.
 */
#include <graphics/clip.h>
#include <graphics/layers.h>
#include <proto/exec.h>
#include <proto/graphics.h>

#include "display_private.h"

/**
 * span_shared() - The pixels two spans of a row or a column share.
 * @first_min:  the first one's first pixel
 * @first_max:  its last
 * @second_min: the second one's first pixel
 * @second_max: its last
 *
 * Return: how many; 0 when they do not touch.
 */
static LONG span_shared(LONG first_min, LONG first_max, LONG second_min, LONG second_max)
{
	LONG from = first_min > second_min ? first_min : second_min;
	LONG to = first_max < second_max ? first_max : second_max;
	return to >= from ? to - from + 1 : 0;
}

/**
 * box_unobscured() - Whether no other window hides a part of a rectangle of a window.
 * @window_layer: the window's layer (Intuition's: the window's pixels on its screen), locked
 * @box:          the rectangle, in the screen's pixels
 *
 * The layer's pieces that are on the screen must cover the rectangle
 * between them.  A hidden piece is marked as such, or is not listed at all
 * (a layer that redraws what was hidden), so the visible ones are counted.
 *
 * Return: TRUE when all of the rectangle is on the screen.
 */
static BOOL box_unobscured(const struct Layer *window_layer, const struct Rectangle *box)
{
	LONG seen = 0;
	for (const struct ClipRect *piece = window_layer->ClipRect; piece != NULL; piece = piece->Next)
	{
		const struct Rectangle *bounds = &piece->bounds;
		if (piece->obscured == 0)
			seen += span_shared(bounds->MinX, bounds->MaxX, box->MinX, box->MaxX) *
			        span_shared(bounds->MinY, bounds->MaxY, box->MinY, box->MaxY);
	}
	return seen == (LONG)(box->MaxX - box->MinX + 1) * (box->MaxY - box->MinY + 1);
}

/**
 * display_box_clear() - Whether a window's box can be shown on the display's plane just now.
 * @place: the place; a screen's is always clear
 *
 * A plane hides whatever the screen has at its place.  So the box must lie
 * on its screen whole, the screen must stand where the display shows it, no
 * other window may cover a part of the box, and the screen's layers must be
 * free: Intuition holds them all (the lock of the screen's Layer_Info) while
 * a menu is open and while a window is dragged or sized, and what it draws
 * then would be hidden too.  The window's own layer is locked for a moment
 * by whoever draws into the window, the front's gadgets four times a
 * second: its pieces cannot be read then, and the box counts as clear.
 *
 * Return: TRUE when it can.
 */
BOOL display_box_clear(const struct display_place *place)
{
	const struct Window *window = place->window;
	if (window == NULL)
		return TRUE;
	const struct Screen *screen = window->WScreen;
	LONG left, top;
	place_origin(place, &left, &top);
	struct Rectangle box = {(WORD)left, (WORD)top, (WORD)(left + place->width - 1), (WORD)(top + place->height - 1)};
	if (screen->LeftEdge != 0 || screen->TopEdge != 0 || left < 0 || top < 0 || box.MaxX >= screen->Width || box.MaxY >= screen->Height)
		return FALSE;
	struct SignalSemaphore *layers = &window->WScreen->LayerInfo.Lock;
	if (!AttemptSemaphore(layers))
		return FALSE;
	BOOL clear = TRUE;
	if (AttemptLockLayerRom(window->WLayer))
	{
		clear = box_unobscured(window->WLayer, &box);
		UnlockLayerRom(window->WLayer);
	}
	ReleaseSemaphore(layers);
	return clear;
}
