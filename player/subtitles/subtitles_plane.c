/* SPDX-License-Identifier: MPL-2.0 */
/*
 * subtitles_plane.c - planes (struct plane): coverage blended into one, the
 * mask of a text made from two, and a plane written into a frame.
 *
 * Text is drawn into planes, a byte a pixel, in Fast RAM.  A mask is a plane
 * whose bytes are the greys to write into the picture; a 0 leaves the
 * picture's pixel as it is.  So a plane goes into a frame with writes alone:
 * nothing is read back, since reading video memory is what costs.
 */
#include <string.h>

#include "subtitles_private.h"

#define COVERED 128u             /* coverage from which a pixel belongs to the text */
#define GREY_DARKEST 1u          /* a mask's black: 0 says "not the text's" */
#define GREY_TO_LONG 0x01010101u /* a grey times this: the same byte in all four of a long word */
#define RUN_CHUNK 256u           /* pixels of a run made in Fast RAM before one copy into the frame */

/**
 * plane_blend() - Blend a rectangle of coverage into a plane: each pixel keeps the larger of the two.
 * @plane: the plane
 * @left:  where the rectangle's left edge goes; what falls outside the plane is cut off
 * @top:   and its top
 * @from:  the rectangle, a byte a pixel
 * @width: its pixels
 * @rows:  its rows
 * @pitch: from one of its rows to the next
 */
void plane_blend(struct plane *plane, LONG left, LONG top, const UBYTE *from, ULONG width, ULONG rows, LONG pitch)
{
	for (ULONG row = 0; row < rows; row++, from += pitch)
	{
		LONG y = top + (LONG)row;
		if (y < 0 || y >= (LONG)plane->height)
			continue;
		UBYTE *to = plane->bytes + (ULONG)y * plane->width;
		for (ULONG x = 0; x < width; x++)
		{
			LONG across = left + (LONG)x;
			if (across >= 0 && across < (LONG)plane->width && from[x] > to[across])
				to[across] = from[x];
		}
	}
}

/**
 * mask_make() - Make the mask of the two planes, in the outline plane's place.
 * @text_plane:    the glyphs' coverage
 * @outline_plane: the coverage of the glyphs with their outline; becomes the mask
 *
 * Where the outline plane covers half a pixel or more, the mask has the grey
 * of white text over a black outline; elsewhere nothing.  So the text's edge
 * against its outline is smooth and the outline's edge against the picture
 * is hard, which is what can be had without reading the picture.
 */
void mask_make(const struct plane *text_plane, struct plane *outline_plane)
{
	ULONG pixels = text_plane->width * text_plane->height;
	for (ULONG i = 0; i < pixels; i++)
	{
		if (outline_plane->bytes[i] < COVERED)
			outline_plane->bytes[i] = 0;
		else
			outline_plane->bytes[i] = text_plane->bytes[i] < GREY_DARKEST ? GREY_DARKEST : text_plane->bytes[i];
	}
}

/**
 * pixel_put() - Write a grey into a pixel.
 * @pixel: the pixel, on a long word for 4 bytes
 * @grey:  0 for black to 255 for white
 * @bytes: the pixel's bytes: 2 for R5G6B5 with the low byte first, else a byte a channel
 */
static inline void pixel_put(UBYTE *pixel, UBYTE grey, ULONG bytes)
{
	switch (bytes)
	{
	case 4:
		*(ULONG *)pixel = grey * GREY_TO_LONG;
		return;
	case 3:
		pixel[0] = pixel[1] = pixel[2] = grey;
		return;
	default:
		pixel[0] = (UBYTE)((grey >> 2 << 5 & 0xe0) | grey >> 3);
		pixel[1] = (UBYTE)((grey & 0xf8) | grey >> 5);
		return;
	}
}

/**
 * run_put() - Write a run of greys into a frame as pixels.
 * @to:    the run's first pixel in the frame
 * @greys: its greys, 0 for black to 255 for white
 * @count: how many
 * @bytes: the bytes of a pixel, as pixel_put() takes them
 *
 * The pixels are made in Fast RAM, RUN_CHUNK at a time, and copied into
 * the frame whole: video memory takes one copy far faster than a store a
 * pixel.
 */
static void run_put(UBYTE *to, const UBYTE *greys, ULONG count, ULONG bytes)
{
	ULONG made[RUN_CHUNK]; /* a long word a pixel at most */
	while (count != 0)
	{
		ULONG part = count < RUN_CHUNK ? count : RUN_CHUNK;
		UBYTE *pixel = (UBYTE *)made;
		for (ULONG i = 0; i < part; i++, pixel += bytes)
			pixel_put(pixel, greys[i], bytes);
		memcpy(to, made, part * bytes);
		to += part * bytes;
		greys += part;
		count -= part;
	}
}

/**
 * row_put() - Write one row of a plane into a frame's row.
 * @to:    the frame's pixel under the row's first
 * @greys: the row
 * @width: its pixels
 * @bytes: the bytes of a pixel
 * @whole: write every pixel; else only the runs that are not 0
 */
static void row_put(UBYTE *to, const UBYTE *greys, ULONG width, ULONG bytes, BOOL whole)
{
	if (whole)
	{
		run_put(to, greys, width, bytes);
		return;
	}
	ULONG x = 0;
	while (x < width)
	{
		while (x < width && greys[x] == 0)
			x++;
		ULONG start = x;
		while (x < width && greys[x] != 0)
			x++;
		if (x > start)
			run_put(to + start * bytes, greys + start, x - start, bytes);
	}
}

/**
 * plane_put() - Write a plane into a frame.
 * @plane: the plane: a mask, or coverage
 * @frame: the frame
 * @bytes: the bytes of one of its pixels
 * @left:  where in the frame the plane's left edge goes
 * @top:   and its top; a plane that does not fit there is not written
 * @whole: write every pixel, as the grey its byte says; else only those that are not 0
 *
 * Nothing is read from the frame.
 */
void plane_put(const struct plane *plane, const struct VCFrame *frame, ULONG bytes, ULONG left, ULONG top, BOOL whole)
{
	if (left + plane->width > frame->Width || top + plane->height > frame->Height)
		return;
	for (ULONG row = 0; row < plane->height; row++)
	{
		UBYTE *to = (UBYTE *)frame->Data + frame->Offset[0] + (top + row) * frame->Pitch[0] + left * bytes;
		row_put(to, plane->bytes + row * plane->width, plane->width, bytes, whole);
	}
}
