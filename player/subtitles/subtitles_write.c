/* SPDX-License-Identifier: MPL-2.0 */
/*
 * subtitles_write.c - the stacks' masks written into each picture's frame,
 * and what each stack left in each frame kept.
 *
 * A frame holds more than the picture where the picture's shape is not the
 * place's: bars beside it, which the display makes black.  A stack that fits
 * the bar under the picture (over it, for the top's) lies there, as plain
 * coverage on black, smooth all round, and is written once into each frame,
 * not once a picture.  One that does not fit stands over bar and picture.
 * What a stack left in a bar is blacked out when the frame comes round again
 * without it: the subtitles keep, for each of the decoder's frames, what
 * each stack last wrote there.
 *
 * A layer over the pictures (the overlay) keeps what is written into
 * it: a stack is written into each of its frames once, and taken away whole
 * when the frame comes round without it, by pixels that hide nothing.
 */
#include <string.h>

#include "subtitles_private.h"
#include "../display/display.h"

#define PERCENT 100

/**
 * beside_black() - Make black what of a rectangle lies over or under the picture.
 * @frame: the frame
 * @rect:  the rectangle
 */
static void beside_black(const struct VCFrame *frame, const struct VCRect *rect)
{
	LONG picture_bottom = frame->Crop.Y + frame->Crop.Height, bottom = rect->Y + rect->Height;
	if (rect->Y < frame->Crop.Y)
	{
		LONG end = bottom < frame->Crop.Y ? bottom : frame->Crop.Y;
		display_rect_black(frame, &(struct VCRect){.X = rect->X, .Y = rect->Y, .Width = rect->Width, .Height = end - rect->Y});
	}
	if (bottom > picture_bottom)
	{
		LONG start = rect->Y > picture_bottom ? rect->Y : picture_bottom;
		display_rect_black(frame, &(struct VCRect){.X = rect->X, .Y = start, .Width = rect->Width, .Height = bottom - start});
	}
}

/**
 * pixel_kind_of() - The kind of pixel a frame to write into has.
 * @subtitles: the subtitles
 * @frame:     the frame
 *
 * Return: the kind; PIXEL_NONE for a format nothing is drawn into.
 */
enum pixel_kind pixel_kind_of(const struct subtitles *subtitles, const struct VCFrame *frame)
{
	switch (display_format_bytes(frame->Format)) /* the bytes of a pixel; 0 for a format that is no RGB */
	{
	case 2:
		return PIXEL_RGB16;
	case 3:
		return PIXEL_RGB24;
	case 4:
		return subtitles->layer ? PIXEL_LAYER32 : PIXEL_RGB32;
	default:
		return PIXEL_NONE;
	}
}

/**
 * canvas_of() - The record kept of a frame.
 * @subtitles: the subtitles
 * @frame:     the frame; one not seen since the decoder's frames were made has its bars black (display_bars_black())
 *
 * Return: the record; with more frames than records, one that is used anew every time.
 */
struct canvas *canvas_of(struct subtitles *subtitles, const struct VCFrame *frame)
{
	for (ULONG i = 0; i < subtitles->canvas_count; i++)
		if (subtitles->canvases[i].data == frame->Data)
			return &subtitles->canvases[i];
	struct canvas *canvas = &subtitles->canvases[subtitles->canvas_count < CANVASES ? subtitles->canvas_count++ : CANVASES - 1];
	*canvas = (struct canvas){.data = frame->Data};
	return canvas;
}

/**
 * stack_place() - Where a stack goes in a frame.
 * @stack:    the stack, drawn
 * @edge:     its edge
 * @distance: the gap from the frame's edge, in percent of its rows; halved where there is a bar
 * @frame:    the frame
 * @place:    gets the rectangle
 *
 * At the frame's foot, or at its top, the gap kept: in the bar beside the
 * picture when the stack fits there, else over bar and picture.  The gap
 * does not follow the stack's height, so a cue stays put while others come
 * and go.  A stack is at most half the frame's rows and the gap under a
 * third, so it always fits the frame.
 *
 * Return: TRUE when all of it lies in the bar.
 */
static BOOL stack_place(const struct stack *stack, enum edge edge, ULONG distance, const struct VCFrame *frame, struct VCRect *place)
{
	LONG height = (LONG)stack->mask.height, rows = (LONG)frame->Height;
	LONG bar = edge == EDGE_TOP ? frame->Crop.Y : rows - (frame->Crop.Y + frame->Crop.Height);
	LONG gap = rows * (LONG)distance / PERCENT / (bar > 0 ? 2 : 1);
	*place = (struct VCRect){
	    .X = frame->Crop.X + (frame->Crop.Width - (LONG)stack->mask.width) / 2,
	    .Y = edge == EDGE_TOP || rows < gap + height ? gap : rows - gap - height,
	    .Width = (LONG)stack->mask.width,
	    .Height = height,
	};
	return bar >= gap + height;
}

/**
 * written_take_away() - Take away what a stack left in a frame.
 * @subtitles: the subtitles
 * @written:   what it left
 * @frame:     the frame
 *
 * All of it out of a layer's frame, by pixels that hide nothing.  In a
 * picture's own frame only what lies beside the picture: the decoder writes
 * the picture anew.
 */
static void written_take_away(const struct subtitles *subtitles, const struct written *written, const struct VCFrame *frame)
{
	if (written->rect.Height == 0)
		return;
	if (subtitles->layer)
		display_rect_black(frame, &written->rect);
	else
		beside_black(frame, &written->rect);
}

/**
 * panel_note_damage() - Note that the statistics' panel has to be written again, if a stack changes under it.
 * @subtitles: the subtitles
 * @canvas:    the frame's record
 * @old:       where the stack was in the frame
 * @place:     where it goes now
 *
 * Only a layer's frame keeps the panel.  It is drawn after the stacks
 * (subtitles_draw_panel()), so it is whole again before the frame is shown.
 */
static void panel_note_damage(const struct subtitles *subtitles, struct canvas *canvas, const struct VCRect *old,
                              const struct VCRect *place)
{
	if (subtitles->layer && (rects_touch(old, &canvas->panel.rect) || rects_touch(place, &canvas->panel.rect)))
		canvas->panel_damaged = TRUE;
}

/**
 * stack_write() - Write a stack into a frame, and take away what it left there before beside the picture.
 * @subtitles: the subtitles
 * @canvas:    the frame's record
 * @edge:      the stack's edge
 * @frame:     the frame
 * @kind:      the kind of its pixels
 *
 * A picture's own frame gets the stack with every picture, unless it lies
 * beside the picture; a layer's frame keeps it.  In a layer's frame the
 * statistics' panel lies over the stacks: where one is written or taken
 * away under it, the panel is marked to be written again.
 *
 * Return: TRUE when the frame was written.
 */
static BOOL stack_write(const struct subtitles *subtitles, struct canvas *canvas, enum edge edge, const struct VCFrame *frame,
                        enum pixel_kind kind)
{
	const struct stack *stack = &subtitles->stacks[edge];
	struct written *written = &canvas->written[edge];
	struct VCRect place = {0};
	BOOL drawn = stack->text_plane.bytes != NULL;
	BOOL beside = drawn && stack_place(stack, edge, subtitles->distance, frame, &place);
	BOOL kept = !drawn || written->beside || subtitles->layer;
	if (written->version == stack->version && memcmp(&written->rect, &place, sizeof(place)) == 0 && kept)
		return FALSE; /* nothing to change: what the frame holds is right */
	panel_note_damage(subtitles, canvas, &written->rect, &place);
	written_take_away(subtitles, written, frame);
	*written = (struct written){.version = stack->version, .rect = place, .beside = beside};
	if (drawn)
		plane_put(beside ? &stack->text_plane : &stack->mask, frame, kind, (ULONG)place.X, (ULONG)place.Y, beside);
	return TRUE;
}

/**
 * subtitles_draw() - Write the cues of a picture's time into the picture's frame, or into the layer's over it.
 * @subtitles: the subtitles; NULL does nothing
 * @time:      the picture's time, VC_TIME_UNKNOWN to show no cue
 * @frame:     the frame, about to be shown
 *
 * Return: TRUE when the frame was written: a layer's then differs from what it held.
 */
BOOL subtitles_draw(struct subtitles *subtitles, VCTime time, const struct VCFrame *frame)
{
	if (subtitles == NULL)
		return FALSE;
	enum pixel_kind kind = pixel_kind_of(subtitles, frame);
	if (kind == PIXEL_NONE)
		return FALSE;
	BOOL written = FALSE;
	struct canvas *canvas = canvas_of(subtitles, frame);
	const struct cue *shown[SHOWN_MOST];
	ULONG count = time != VC_TIME_UNKNOWN ? cues_at(subtitles, time, shown, SHOWN_MOST) : 0;
	for (enum edge edge = EDGE_BOTTOM; edge < EDGES; edge++)
	{
		stack_update(subtitles, edge, shown, count, frame);
		written |= stack_write(subtitles, canvas, edge, frame, kind);
	}
	return written;
}
