/* SPDX-License-Identifier: MPL-2.0 */
/*
 * subtitles_stack.c - the cues of a time stacked at the picture's edges.
 *
 * The cues a time lies in stand in two stacks: most at the picture's foot,
 * those marked for the top at its top.  A stack is drawn once each time its
 * cues change.  A cue keeps its place in its stack while it is shown, so it
 * does not move when others come or go; a new one takes the place nearest
 * the edge where it fits.
 */
#include <string.h>
#include <exec/memory.h>
#include <proto/exec.h>

#include "subtitles_private.h"

#define PERCENT 100u
#define FONT_ROWS_PART 18u /* the font's normal size: the frame's rows divided by this */
#define FONT_SMALLEST 12u
#define FONT_LARGEST 120u
#define OUTLINE_PART 14u   /* the outline's width: the font's size divided by this, one pixel at least */
#define WIDTH_PERCENT 92u  /* the widest a line may be, of the picture's width */
#define STACK_PART 2u      /* a stack takes at most the frame's rows divided by this */

/**
 * font_size_for() - Set the font's size and its outline's width for a frame, as its rows and the size chosen make them.
 * @subtitles: the subtitles
 * @rows:      the frame's rows
 *
 * Return: TRUE, FALSE when there is no font to draw with.
 */
static BOOL font_size_for(struct subtitles *subtitles, ULONG rows)
{
	ULONG size = rows * subtitles->size / (FONT_ROWS_PART * PERCENT);
	size = size < FONT_SMALLEST ? FONT_SMALLEST : size > FONT_LARGEST ? FONT_LARGEST : size;
	ULONG outline = size / OUTLINE_PART > 0 ? size / OUTLINE_PART : 1;
	return subtitles->font != NULL && font_set_size(subtitles->font, size, outline);
}

/**
 * kept_offset() - Where a cue stood in the stack drawn before.
 * @kept:   that stack's slots
 * @count:  how many
 * @serial: the cue's
 *
 * Return: its offset, NO_OFFSET for a cue new to the stack or not drawn in it.
 */
static ULONG kept_offset(const struct slot *kept, ULONG count, ULONG serial)
{
	for (ULONG i = 0; i < count; i++)
		if (kept[i].serial == serial)
			return kept[i].offset;
	return NO_OFFSET;
}

/**
 * rows_free() - Whether a band of rows of a stack is free.
 * @slots:  the stack's slots
 * @count:  how many
 * @offset: the first of the rows, from the stack's edge
 * @height: how many
 *
 * Return: TRUE when no cue placed stands there.
 */
static BOOL rows_free(const struct slot *slots, ULONG count, ULONG offset, ULONG height)
{
	for (ULONG i = 0; i < count; i++)
		if (slots[i].offset != NO_OFFSET && offset < slots[i].offset + slots[i].height && slots[i].offset < offset + height)
			return FALSE;
	return TRUE;
}

/**
 * slot_fit() - The place nearest a stack's edge where a cue fits among those placed.
 * @slots:      the stack's slots
 * @count:      how many
 * @height:     the cue's rows
 * @stack_rows: the rows the stack may take in all, from its edge
 *
 * Return: the offset, NO_OFFSET where it does not fit.
 */
static ULONG slot_fit(const struct slot *slots, ULONG count, ULONG height, ULONG stack_rows)
{
	ULONG best = rows_free(slots, count, 0, height) ? 0 : NO_OFFSET;
	for (ULONG i = 0; i < count; i++)
	{
		ULONG offset = slots[i].offset + slots[i].height; /* just past a cue placed */
		if (slots[i].offset != NO_OFFSET && offset < best && rows_free(slots, count, offset, height))
			best = offset;
	}
	return best != NO_OFFSET && best + height <= stack_rows ? best : NO_OFFSET;
}

/**
 * stack_size() - The planes' size for a stack's cues.
 * @stack:   the stack, its slots placed
 * @layouts: its cues laid out
 * @width:   the picture's pixels: the planes are no wider
 *
 * Return: a plane of that size, without bytes; its height 0 for a stack with no cue placed.
 */
static struct plane stack_size(const struct stack *stack, const struct layout *layouts, ULONG width)
{
	struct plane size = {0};
	for (ULONG i = 0; i < stack->slot_count; i++)
	{
		const struct slot *slot = &stack->slots[i];
		if (slot->offset == NO_OFFSET)
			continue;
		if (layouts[i].width > size.width)
			size.width = layouts[i].width;
		ULONG slot_bottom = slot->offset + slot->height;
		if (slot_bottom > size.height)
			size.height = slot_bottom;
	}
	if (size.width > width)
		size.width = width;
	return size;
}

/**
 * stack_draw() - Draw a stack's placed cues into its planes.
 * @subtitles: the subtitles
 * @stack:     the stack, its slots placed; gets the planes and their version
 * @edge:      its edge: the cues stand from the foot up, or from the top down
 * @layouts:   its cues laid out
 * @width:     the picture's pixels
 *
 * Without memory there are no planes and the cues are not shown.
 */
static void stack_draw(struct subtitles *subtitles, struct stack *stack, enum edge edge, const struct layout *layouts, ULONG width)
{
	struct plane text_plane = stack_size(stack, layouts, width);
	if (text_plane.height == 0)
		return;
	text_plane.bytes = AllocVec(2 * text_plane.width * text_plane.height, MEMF_ANY | MEMF_CLEAR); /* the two planes, one behind the other */
	if (text_plane.bytes == NULL)
		return;
	struct plane outline_plane = {
	    .bytes = text_plane.bytes + text_plane.width * text_plane.height,
	    .width = text_plane.width,
	    .height = text_plane.height,
	};
	for (ULONG i = 0; i < stack->slot_count; i++)
	{
		const struct slot *slot = &stack->slots[i];
		if (slot->offset == NO_OFFSET)
			continue;
		ULONG top = edge == EDGE_TOP ? slot->offset : text_plane.height - slot->offset - slot->height;
		layout_draw(&layouts[i], subtitles->font, top, &text_plane, &outline_plane);
	}
	mask_make(&text_plane, &outline_plane);
	stack->text_plane = text_plane;
	stack->mask = outline_plane;
	stack->version = ++subtitles->last_version;
}

/**
 * stack_make() - Draw a stack anew with the cues of the time.
 * @subtitles: the subtitles
 * @stack:     the stack
 * @edge:      its edge
 * @cues:      its cues, by their start
 * @count:     how many
 * @width:     the picture's pixels
 * @rows:      the frame's rows
 * @resized:   the picture or the frame has another size: no cue keeps its place
 *
 * The cues the stack held before keep their places; the new ones take the
 * places nearest the edge where they fit, in the order they started.
 * Without a font or without memory the stack has no planes and its cues are
 * not shown.
 */
static void stack_make(struct subtitles *subtitles, struct stack *stack, enum edge edge, const struct cue *const *cues, ULONG count,
                       ULONG width, ULONG rows, BOOL resized)
{
	/* the places the cues held before, unless the size changed: those are gone */
	struct slot kept[SHOWN_MOST];
	ULONG kept_count = resized ? 0 : stack->slot_count;
	memcpy(kept, stack->slots, kept_count * sizeof(*kept));
	FreeVec(stack->text_plane.bytes);

	/* the stack anew: a slot for each cue of the time, not yet placed */
	*stack = (struct stack){.slot_count = count, .drawn_width = width, .drawn_rows = rows};
	for (ULONG i = 0; i < count; i++)
		stack->slots[i] = (struct slot){.serial = cues[i]->serial, .offset = NO_OFFSET};

	if (count == 0 || !font_size_for(subtitles, rows))
		return;

	/* each cue laid out at the font's size, which gives its height; a cue shown before keeps its place */
	struct layout layouts[SHOWN_MOST];
	ULONG used = 0;
	for (ULONG i = 0; i < count; i++)
	{
		used += layout_make(&layouts[i], subtitles->font, cues[i]->text, width * WIDTH_PERCENT / PERCENT, subtitles->glyphs + used,
		                    GLYPHS_MOST - used);
		stack->slots[i].height = layouts[i].height;
		stack->slots[i].offset = kept_offset(kept, kept_count, cues[i]->serial);
	}

	/* the new cues, in the order they started, take the free places nearest the edge, none past the stack's share of the frame */
	for (ULONG i = 0; i < count; i++)
		if (stack->slots[i].offset == NO_OFFSET)
			stack->slots[i].offset = slot_fit(stack->slots, count, stack->slots[i].height, rows / STACK_PART);

	/* the planes, and the mask the picture gets */
	stack_draw(subtitles, stack, edge, layouts, width);
}

/**
 * stack_holds() - Whether a stack holds just these cues.
 * @stack: the stack
 * @cues:  the cues, by their start
 * @count: how many
 *
 * Return: TRUE if it does.
 */
static BOOL stack_holds(const struct stack *stack, const struct cue *const *cues, ULONG count)
{
	if (stack->slot_count != count)
		return FALSE;
	for (ULONG i = 0; i < count; i++)
		if (stack->slots[i].serial != cues[i]->serial)
			return FALSE;
	return TRUE;
}

/**
 * stack_update() - Draw a stack anew when its cues or the frame's size changed.
 * @subtitles: the subtitles
 * @edge:      the stack's edge
 * @shown:     the cues of the time, by their start
 * @count:     how many
 * @frame:     the frame
 */
void stack_update(struct subtitles *subtitles, enum edge edge, const struct cue *const *shown, ULONG count,
                  const struct VCFrame *frame)
{
	const struct cue *cues[SHOWN_MOST];
	ULONG edge_count = 0;
	for (ULONG i = 0; i < count; i++)
		if (shown[i]->top == (edge == EDGE_TOP))
			cues[edge_count++] = shown[i];

	struct stack *stack = &subtitles->stacks[edge];
	BOOL resized = stack->drawn_width != (ULONG)frame->Crop.Width || stack->drawn_rows != frame->Height;
	if (resized || !stack_holds(stack, cues, edge_count))
		stack_make(subtitles, stack, edge, cues, edge_count, (ULONG)frame->Crop.Width, frame->Height, resized);
}
