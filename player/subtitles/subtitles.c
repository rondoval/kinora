/* SPDX-License-Identifier: MPL-2.0 */
/*
 * subtitles.c - the subtitles of a film made and freed, the font they are
 * drawn with, and the frames they are written into made anew.
 */
#include <exec/memory.h>
#include <proto/exec.h>

#include "subtitles_private.h"
#include "../engine/engine.h"

/**
 * subtitles_open() - Make the subtitles of a film, with no cues and no font, at the normal size and distance.
 *
 * Return: the subtitles, NULL without memory.
 */
struct subtitles *subtitles_open(void)
{
	struct subtitles *subtitles = AllocVec(sizeof(struct subtitles), MEMF_ANY | MEMF_CLEAR);
	if (subtitles != NULL)
	{
		subtitles->size = SUBTITLE_SIZE_NORMAL;
		subtitles->distance = SUBTITLE_DISTANCE_NORMAL;
	}
	return subtitles;
}

/**
 * subtitles_close() - Free the subtitles.
 * @subtitles: the subtitles; NULL does nothing
 */
void subtitles_close(struct subtitles *subtitles)
{
	if (subtitles == NULL)
		return;
	subtitles_flush(subtitles);
	FreeVec(subtitles->cues);
	for (enum edge edge = EDGE_BOTTOM; edge < EDGES; edge++)
		FreeVec(subtitles->stacks[edge].text_plane.bytes);
	panel_free(&subtitles->panel);
	font_close(subtitles->font);
	FreeVec(subtitles);
}

/**
 * subtitles_set_font() - Draw the cues with another font.
 * @subtitles: the subtitles
 * @name:      the font file: TrueType or OpenType
 *
 * Return: 0, ENGINE_ERR_FILE when the file is no font; the font before then stays.
 */
LONG subtitles_set_font(struct subtitles *subtitles, CONST_STRPTR name)
{
	struct font *font = font_open(name);
	if (font == NULL)
		return ENGINE_ERR_FILE;
	font_close(subtitles->font);
	panel_free(&subtitles->panel);
	subtitles->font = font;
	for (enum edge edge = EDGE_BOTTOM; edge < EDGES; edge++)
		subtitles->stacks[edge].drawn_width = 0; /* drawn anew with the new font */
	return 0;
}

/**
 * subtitles_set_look() - Draw the cues at another size, or stand them at another distance from the frame's edge.
 * @subtitles: the subtitles
 * @size:      the font's size in percent of the normal one, SUBTITLE_SIZE_LEAST to SUBTITLE_SIZE_MOST
 * @distance:  the gap between a stack and the frame's edge, in percent of the frame's rows, up to SUBTITLE_DISTANCE_MOST
 *
 * The stacks are drawn anew at another size; at another distance they are
 * only written elsewhere, which stack_write() sees for itself.
 */
void subtitles_set_look(struct subtitles *subtitles, ULONG size, ULONG distance)
{
	if (size != subtitles->size)
		for (enum edge edge = EDGE_BOTTOM; edge < EDGES; edge++)
			subtitles->stacks[edge].drawn_width = 0;
	subtitles->size = size;
	subtitles->distance = distance;
}

/**
 * subtitles_frames_new() - Forget what was written into the frames: the decoder has new ones.
 * @subtitles: the subtitles; NULL does nothing
 * @layer:     the frames written from now on lie over the pictures (display_draw_frame()); else they are the
 *             pictures' own
 *
 * The display makes each new frame's bars black when it first comes, and
 * wipes a layer's, so nothing a stack wrote there before is left.
 */
void subtitles_frames_new(struct subtitles *subtitles, BOOL layer)
{
	if (subtitles == NULL)
		return;
	subtitles->canvas_count = 0;
	subtitles->layer = layer;
}
