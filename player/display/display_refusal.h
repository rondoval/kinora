/* SPDX-License-Identifier: MPL-2.0 */
/*
 * display_refusal.h - why a full screen or an overlay cannot take the film's pictures, and the sentence that says so.
 *
 * Three refuse one: the front, when Picasso96 opens no screen of the mode (gui_screen.c); the display, when the
 * screen's bitmap is one the decoder cannot write or its flipper does not start (display_screen.c); and the decoder,
 * when it does not write pictures of the screen's size or does not take its parts as its frames.  The front then puts
 * the picture back into the window and says why in a requester.
 *
 * Plain C without Amiga calls, so that the host can test it (tests/host/display_refusal_test.c).
 */
#ifndef KINORA_DISPLAY_REFUSAL_H
#define KINORA_DISPLAY_REFUSAL_H

#include <stddef.h>

#define DISPLAY_ROW_GROUP 32u     /* the decoder writes rows of whole groups of this many pixels */
#define DISPLAY_REFUSAL_SIZE 160u /* the longest sentence, with its NUL */

/* Why a screen does not take the pictures.  Two memories on the Pi are named apart: Picasso96's screen memory, set by
   videocore,mem in config.txt, holds the screens' bitmaps; the VideoCore's own, set by gpu_mem, holds what its decoder
   works with. */
enum display_refusal_reason
{
	REFUSAL_NONE,           /* nothing refused: the screen takes the pictures */
	REFUSAL_NO_SCREEN,      /* Picasso96 opened no screen of the mode, not even one picture tall */
	REFUSAL_NO_MEMORY,      /* the Amiga's own memory ran out */
	REFUSAL_NO_LOCK,        /* Picasso96 did not lock the screen's bitmap, to say where it is */
	REFUSAL_OFF_CARD,       /* the bitmap is outside Picasso96's screen memory */
	REFUSAL_ROWS,           /* its rows are not whole groups of DISPLAY_ROW_GROUP pixels */
	REFUSAL_ADDRESS,        /* its memory does not start on a long word */
	REFUSAL_TOO_SMALL,      /* it is too small for a picture */
	REFUSAL_NO_FLIPPER,     /* the process that flips its parts did not start */
	REFUSAL_FORMAT,         /* no decoder of the film writes its pixel format */
	REFUSAL_OUTPUT,         /* the decoder does not write pictures of the screen's size, rows and format */
	REFUSAL_FRAMES,         /* the decoder did not take the screen's parts as the frames it writes */
	REFUSAL_DECODER_MEMORY, /* the VideoCore's own memory had no room for the decoder's pictures */
	REFUSAL_DECODER_ERROR,  /* the decoder failed otherwise when told of the screen */
	REFUSAL_OVERLAY,        /* the overlay, of a screen or of a window's box: the display's plane does not show this
	                           decoder's frames.  The front then names a place the decoder writes into (gui_place.c,
	                           gui_screen.c), and says nothing */
	REFUSAL_COVERED,        /* a window's box on the overlay: something covers a part of the box, or its screen's layers
	                           are locked (a menu is open, a window is dragged).  The front has the picture copied
	                           into the window meanwhile, and says nothing */
	REFUSAL_REASONS,        /* how many reasons there are; not one itself */
};

/* A refusal, and what it says of the screen */
struct display_refusal
{
	enum display_refusal_reason reason; /* why */
	long detail;                        /* REFUSAL_ROWS: a row's pixels; REFUSAL_ADDRESS: the bitmap's address;
	                                       REFUSAL_DECODER_ERROR, REFUSAL_OVERLAY: the error, a VCERR_*; else 0 */
};

/* The screen the front asked for, as the sentence names it */
struct display_mode_size
{
	unsigned long width;  /* its pixels */
	unsigned long height; /* the rows of one picture height */
	unsigned long depth;  /* its bits a pixel */
};

void display_refusal_write(const struct display_refusal *refusal, const struct display_mode_size *mode, char *text,
                           size_t room);

#endif /* KINORA_DISPLAY_REFUSAL_H */
