/* SPDX-License-Identifier: MPL-2.0 */
/*
 * display.c - a place for pictures: opened and closed, the shape the picture
 * is shown in, the bars beside it made black, and each call sent to the
 * window's or the screen's way of showing (display.h).
 */
#include <string.h>
#include <exec/memory.h>
#include <proto/exec.h>

#include "display_private.h"

#define START_BYTES 16u /* the picture's first byte in a row is on a multiple of this: where every converter can start one */

/**
 * display_refuse() - Note why a screen does not take the pictures.
 * @refusal: gets it
 * @reason:  why
 * @detail:  what the reason says of the screen (display_refusal.h), else 0
 *
 * Return: FALSE, for the caller to return.
 */
BOOL display_refuse(struct display_refusal *refusal, enum display_refusal_reason reason, LONG detail)
{
	*refusal = (struct display_refusal){.reason = reason, .detail = detail};
	return FALSE;
}

/**
 * display_open() - Take a place into use.
 * @place:   the place; NULL, or one with neither a window nor a screen, is nowhere
 * @task:    the engine's task
 * @signal:  what to signal it with when a picture has reached the screen
 * @refusal: gets why a screen is refused; left as it is otherwise
 *
 * Return: the display, NULL for nowhere, without memory, or for a screen whose bitmap the decoder cannot write or
 * whose flipper did not start.
 */
struct display *display_open(const struct display_place *place, struct Task *task, ULONG signal,
                             struct display_refusal *refusal)
{
	if (place == NULL || (place->window == NULL && place->screen == NULL))
		return NULL;
	struct display *display = AllocVec(sizeof(*display), MEMF_PUBLIC | MEMF_CLEAR);
	if (display == NULL)
	{
		if (place->screen != NULL)
			display_refuse(refusal, REFUSAL_NO_MEMORY, 0);
		return NULL;
	}
	display->place = *place;
	display->task = task;
	display->signal = signal;
	display->part_shown = 0;
	display->part_leaving = NO_PART;
	display->part_cooling = NO_PART;
	display->flip_to = NO_PART;
	if (place->screen != NULL && !screen_open(display, refusal))
	{
		display_close(display);
		return NULL;
	}
	return display;
}

/**
 * display_close() - Give a place up.
 * @display: the display, no decoder attached; NULL does nothing
 */
void display_close(struct display *display)
{
	if (display == NULL)
		return;
	if (display->place.screen != NULL)
		screen_close(display);
	FreeVec(display->foot_kept);
	FreeVec(display->foot_fresh);
	FreeVec(display);
}

/**
 * shape_set() - Note the shape the picture is to be shown in: its width to its height.
 * @display: the display
 * @stream:  the stream: its visible picture and its pixel aspect
 * @aspect:  the shape picked in the View menu (16:9, 4:3, ...), Num 0 for the film's own, or Num DISPLAY_ASPECT_FILL
 *
 * A shape is a ratio, not a size: shape_fit() makes the largest picture of
 * it that a place holds.  The film's own is its visible picture with its
 * pixels' aspect counted: 1440 by 1080 pixels of 4:3 are 5760:3240, 16:9.
 */
static void shape_set(struct display *display, const struct VCStreamInfo *stream, const struct VCRational *aspect)
{
	if (aspect->Num == DISPLAY_ASPECT_FILL)
	{
		display->shape = (struct VCRational){0, 0}; /* none: stretched over the whole place */
		return;
	}
	if (aspect->Num > 0 && aspect->Den > 0)
	{
		display->shape = *aspect; /* the one picked, in place of the film's */
		return;
	}
	BOOL has_pixel_aspect = stream->Par.Num > 0 && stream->Par.Den > 0; /* a stream that names none has square pixels */
	display->shape.Num = stream->Crop.Width * (has_pixel_aspect ? stream->Par.Num : 1);
	display->shape.Den = stream->Crop.Height * (has_pixel_aspect ? stream->Par.Den : 1);
}

/**
 * scaled() - A size times a ratio.
 * @size:  the size
 * @times: the ratio's top
 * @over:  its bottom, not 0
 *
 * The product is taken in 64 bits: a shape is a picture's size times its
 * pixels' aspect, and both can be large.
 *
 * Return: @size * @times / @over, rounded down.
 */
static ULONG scaled(ULONG size, ULONG times, ULONG over)
{
	return (ULONG)((unsigned long long)size * times / over);
}

/**
 * start_step() - The pixels a picture's left edge is a multiple of, in a pixel format.
 * @format: VCF_*
 *
 * The fewest pixels that are whole multiples of START_BYTES: 4 of 32 bits, 8 of 16, 16 of 24.  The VideoCore's
 * converter starts a row on a long word, the Pi 5's on 16 bytes (VCA_DestRect, libraries/videocodec.h).
 *
 * Return: the step; START_BYTES for a format not in the table.
 */
static ULONG start_step(ULONG format)
{
	ULONG bytes = display_format_bytes(format);
	ULONG step = START_BYTES;
	while (bytes != 0 && bytes % 2 == 0 && step > 1)
	{
		bytes /= 2;
		step /= 2;
	}
	return step;
}

/**
 * shape_fit() - The largest picture of the shape to show that fits a box, and where it stands in it.
 * @display:    the display, its shape set
 * @box_width:  the box's pixels
 * @box_height: the box's rows
 * @picture:    gets the picture, centred in the box, its sizes even, its left edge where a converter can start a row (start_step())
 *
 * The picture takes the box's whole width, unless its shape then makes it
 * taller than the box: then it takes the box's whole height, and its width
 * follows from that.  Without a shape (stretched to fill) it is the whole box.
 *
 * Return: TRUE, FALSE for a box too small for any picture.
 */
BOOL shape_fit(const struct display *display, ULONG box_width, ULONG box_height, struct VCRect *picture)
{
	ULONG width = step_down(box_width, DISPLAY_EVEN_STEP);
	ULONG height = step_down(box_height, DISPLAY_EVEN_STEP);
	if (display->shape.Num > 0 && display->shape.Den > 0)
	{
		/* as wide as the box, and as tall as the shape makes that */
		height = step_down(scaled(width, (ULONG)display->shape.Den, (ULONG)display->shape.Num), DISPLAY_EVEN_STEP);
		if (height > box_height)
		{
			/* too tall: as tall as the box, and as wide as the shape makes that */
			height = step_down(box_height, DISPLAY_EVEN_STEP);
			width = step_down(scaled(height, (ULONG)display->shape.Num, (ULONG)display->shape.Den), DISPLAY_EVEN_STEP);
		}
	}
	/* centred: half of what is left over on each side, the left edge moved left to where the decoder can start a row */
	*picture = (struct VCRect){
	    .X = (LONG)step_down((box_width - width) / 2, start_step(display->format)),
	    .Y = (LONG)step_down((box_height - height) / 2, DISPLAY_EVEN_STEP),
	    .Width = (LONG)width,
	    .Height = (LONG)height,
	};
	return width != 0 && height != 0;
}

/**
 * display_attach() - Have a decoder make its pictures for the place.
 * @display: the display; NULL does nothing
 * @session: the decoder
 * @codec:   VCC_*: its stream's codec
 * @stream:  its stream's shape
 * @aspect:  the shape to show the picture in, width to height; Num 0 for the stream's own, DISPLAY_ASPECT_FILL to
 *           stretch it over the whole place
 * @refusal: gets why a screen is refused; left as it is otherwise
 *
 * The decoder's output frames are replaced: pictures it gave before are gone.
 *
 * Return: TRUE, FALSE when there is no display, the place is too small or the decoder refused.
 */
BOOL display_attach(struct display *display, struct VCSession *session, ULONG codec, const struct VCStreamInfo *stream,
                    const struct VCRational *aspect, struct display_refusal *refusal)
{
	if (display == NULL)
		return FALSE;
	display_detach(display);
	display->session = session;
	display->bars_black_count = 0; /* the decoder's frames are made anew */
	display->format = display_choose_format(display, codec);
	shape_set(display, stream, aspect);
	BOOL attached;
	if (display->place.screen == NULL)
		attached = display->format != VCF_Unknown && window_attach(display);
	else if (display->format == VCF_Unknown)
		attached = display_refuse(refusal, REFUSAL_FORMAT, 0);
	else
		attached = screen_attach(display, refusal);
	if (!attached)
		display->session = NULL;
	return attached;
}

/**
 * display_detach() - Forget the decoder: its frames are gone, or about to be.
 * @display: the display; NULL does nothing
 */
void display_detach(struct display *display)
{
	if (display == NULL)
		return;
	if (display->place.screen != NULL)
		screen_detach(display);
	display->session = NULL;
}

/**
 * display_busy() - Whether the display cannot take a picture just now.
 * @display: the display; NULL is never busy
 *
 * Return: TRUE while the last picture is still on its way to the screen.
 */
BOOL display_busy(const struct display *display)
{
	return display != NULL && display->flip_to != NO_PART;
}

/**
 * display_parts() - The picture heights a screen's bitmap has.
 * @display: the display; NULL has none
 *
 * Return: the parts; 0 for a window's box.
 */
ULONG display_parts(const struct display *display)
{
	return display != NULL && display->place.screen != NULL ? display->part_count : 0;
}

/**
 * display_show() - Show a picture.
 * @display: the display, a decoder attached and not busy
 * @frame:   the picture; the display's from here on, and the decoder's again when it can be written
 */
void display_show(struct display *display, struct VCFrame *frame)
{
	if (display->place.screen != NULL)
		screen_show(display, frame);
	else
		window_show(display, frame);
}

/**
 * display_poll() - Do what the display has to do between pictures.
 * @display: the display; NULL does nothing
 *
 * Return: the microseconds after which it wants to be called again, 0 for no need.
 */
VCTime display_poll(struct display *display)
{
	return display != NULL && display->place.screen != NULL ? screen_poll(display) : 0;
}

/**
 * display_clear() - Make the place black.
 * @display: the display, no decoder attached; NULL does nothing
 */
void display_clear(struct display *display)
{
	if (display == NULL)
		return;
	if (display->place.screen != NULL)
		screen_clear(display);
	else
		window_clear(display);
}

/**
 * display_rect_black() - Make a rectangle of a frame black.
 * @frame: the frame
 * @rect:  the pixels; what lies outside the frame is left out
 */
void display_rect_black(const struct VCFrame *frame, const struct VCRect *rect)
{
	ULONG bytes = display_format_bytes(frame->Format);
	LONG left = rect->X > 0 ? rect->X : 0;
	LONG top = rect->Y > 0 ? rect->Y : 0;
	LONG right = rect->X + rect->Width < (LONG)frame->Width ? rect->X + rect->Width : (LONG)frame->Width;
	LONG bottom = rect->Y + rect->Height < (LONG)frame->Height ? rect->Y + rect->Height : (LONG)frame->Height;
	if (bytes == 0 || right <= left)
		return;
	UBYTE *first = (UBYTE *)frame->Data + frame->Offset[0] + (ULONG)left * bytes; /* the left edge's pixel in the frame's first row */
	for (LONG row = top; row < bottom; row++)
		memset(first + (ULONG)row * frame->Pitch[0], 0, (ULONG)(right - left) * bytes);
}

/**
 * bars_make_black() - Make black everything of a frame beside its picture.
 * @frame: the frame
 */
static void bars_make_black(const struct VCFrame *frame)
{
	const struct VCRect *picture = &frame->Crop;
	LONG width = (LONG)frame->Width;
	LONG height = (LONG)frame->Height;
	LONG right = picture->X + picture->Width;
	display_rect_black(frame, &(struct VCRect){.X = 0, .Y = 0, .Width = width, .Height = picture->Y});
	display_rect_black(frame, &(struct VCRect){.X = 0, .Y = picture->Y + picture->Height, .Width = width, .Height = height});
	display_rect_black(frame, &(struct VCRect){.X = 0, .Y = picture->Y, .Width = picture->X, .Height = picture->Height});
	display_rect_black(frame, &(struct VCRect){.X = right, .Y = picture->Y, .Width = width - right, .Height = picture->Height});
}

/**
 * display_bars_black() - Make a frame's bars black, the first time it comes after the decoder's frames were made.
 * @display: the display; NULL does nothing
 * @frame:   the picture, before anything is drawn over it
 *
 * The decoder writes the picture only and leaves beside it what the memory
 * held.  A frame beyond those the display keeps count of is made black
 * every time it comes.
 */
void display_bars_black(struct display *display, const struct VCFrame *frame)
{
	if (display == NULL)
		return;
	for (ULONG i = 0; i < display->bars_black_count; i++)
		if (display->bars_black[i] == frame->Data)
			return;
	if (display->bars_black_count < BARS_KNOWN)
		display->bars_black[display->bars_black_count++] = frame->Data;
	bars_make_black(frame);
}
