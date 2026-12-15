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
 * canvas_of() - The record kept of a frame.
 * @subtitles: the subtitles
 * @frame:     the frame; one not seen since the decoder's frames were made has its bars black (display_bars_black())
 *
 * Return: the record; with more frames than records, one that is used anew every time.
 */
static struct canvas *canvas_of(struct subtitles *subtitles, const struct VCFrame *frame)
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
 * stack_write() - Write a stack into a frame, and take away what it left there before beside the picture.
 * @subtitles: the subtitles
 * @canvas:    the frame's record
 * @edge:      the stack's edge
 * @frame:     the frame
 * @bytes:     the bytes of one of its pixels
 */
static void stack_write(const struct subtitles *subtitles, struct canvas *canvas, enum edge edge, const struct VCFrame *frame, ULONG bytes)
{
	const struct stack *stack = &subtitles->stacks[edge];
	struct written *written = &canvas->written[edge];
	struct VCRect place = {0};
	BOOL drawn = stack->text_plane.bytes != NULL;
	BOOL beside = drawn && stack_place(stack, edge, subtitles->distance, frame, &place);
	if (written->version == stack->version && memcmp(&written->rect, &place, sizeof(place)) == 0 && (!drawn || written->beside))
		return; /* nothing to change: what the frame holds beside its picture is right */
	if (written->rect.Height != 0)
		beside_black(frame, &written->rect);
	*written = (struct written){.version = stack->version, .rect = place, .beside = beside};
	if (drawn)
		plane_put(beside ? &stack->text_plane : &stack->mask, frame, bytes, (ULONG)place.X, (ULONG)place.Y, beside);
}

/**
 * subtitles_draw() - Write the cues of a picture's time into the picture's frame.
 * @subtitles: the subtitles; NULL does nothing
 * @time:      the picture's time, VC_TIME_UNKNOWN to show no cue
 * @frame:     the frame, about to be shown
 * @format:    VCF_* of its pixels
 */
void subtitles_draw(struct subtitles *subtitles, VCTime time, const struct VCFrame *frame, ULONG format)
{
	ULONG bytes = display_format_bytes(format);
	if (subtitles == NULL || bytes == 0)
		return;
	struct canvas *canvas = canvas_of(subtitles, frame);
	const struct cue *shown[SHOWN_MOST];
	ULONG count = time != VC_TIME_UNKNOWN ? cues_at(subtitles, time, shown, SHOWN_MOST) : 0;
	for (enum edge edge = EDGE_BOTTOM; edge < EDGES; edge++)
	{
		stack_update(subtitles, edge, shown, count, frame);
		stack_write(subtitles, canvas, edge, frame, bytes);
	}
}
