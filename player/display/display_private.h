/* SPDX-License-Identifier: MPL-2.0 */
/*
 * display_private.h - the display's own structures.
 *
 *   display.c          a place opened and closed, the picture's shape, the bars made black, and each call sent to the way the place asks for
 *   display_format.c   the pixel formats, and the one to ask a decoder for
 *   display_window.c   pictures copied into a box of a window
 *   display_screen.c   pictures written into the parts of a screen's bitmap and shown by scrolling
 *   display_plane.c    the overlay: the decoder's own frames on the display's plane over a screen or a window's box
 *   display_layer.c    the layer over them, which subtitles are drawn into
 *   display_box.c      whether a window's box is free for the planes
 */
#ifndef KINORA_DISPLAY_PRIVATE_H
#define KINORA_DISPLAY_PRIVATE_H

#include <dos/dosextens.h>
#include <libraries/Picasso96.h>

#include "display.h"

#define NO_PART (-1L) /* part_shown, part_leaving, part_cooling, flip_to: no part */
#define BARS_KNOWN 8u  /* frames the display keeps count of as having black bars: a window's four, or a screen's parts */
#define PLANE_IMPORTS 32u /* decoder frames the plane's presenter knows at most: a picture buffer of 16 and the spare ones */
#define LAYER_FRAMES 2u   /* the frames of the layer over the picture: one on the display, one to draw the next into */
#define LAYER_FILM 0u      /* VCA_Layer: the film's pictures */
#define LAYER_OVER 1u      /* and what stands over them */
#define NO_FRAME (-1L)    /* display_layer.drawn: no frame is being drawn into */

/* One of the decoder's frames as the plane's presenter knows it */
struct plane_import
{
	APTR data;               /* the frame's buffer: what the two have in common */
	struct VCFrame *shown;   /* the presenter's frame over it */
	struct VCFrame *decoder; /* the decoder's frame while the display has the picture, else NULL */
};

/**
 * step_down() - A number down to a whole number of steps.
 * @value: the number
 * @step:  the step
 *
 * Return: the largest multiple of @step that is not above @value.
 */
static inline ULONG step_down(ULONG value, ULONG step)
{
	return value / step * step;
}

/**
 * place_origin() - Where on its screen a place begins.
 * @place: the place
 * @x:     gets the column: 0 for a screen, the box's left edge for a window
 * @y:     gets the row
 */
static inline void place_origin(const struct display_place *place, LONG *x, LONG *y)
{
	*x = place->window != NULL ? place->window->LeftEdge + place->left : 0;
	*y = place->window != NULL ? place->window->TopEdge + place->top : 0;
}

/**
 * place_screen() - The screen a place is on.
 * @place: the place, not nowhere
 *
 * Return: the screen itself, or the one the window is on.
 */
static inline struct Screen *place_screen(const struct display_place *place)
{
	return place->screen != NULL ? place->screen : place->window->WScreen;
}

/**
 * place_rows() - The rows of a whole place: the picture's and those the front has taken at its foot.
 * @place: the place
 *
 * Return: the rows.
 */
static inline ULONG place_rows(const struct display_place *place)
{
	return (ULONG)(place->height + place->foot);
}

/* What a screen shown by scrolling keeps (display_screen.c) */
struct display_screen
{
	/* its bitmap, and the picture heights in it */
	struct RenderInfo bitmap;                   /* where the screen's bitmap is */
	ULONG part_count;                           /* the picture heights it has */
	struct VCFrame *part_frames[DISPLAY_PARTS]; /* each part as the decoder's output frame, NULL while none is attached */

	/* where each part is: one on display, one leaving it, one cooling; the others are the decoder's */
	LONG part_shown;   /* the part on display */
	LONG part_leaving; /* the part the flip under way takes off the display */
	LONG part_cooling; /* a part off the display that the display may still be reading */
	VCTime cool_until; /* the E-clock time from which it is not */

	/* the flipper, the process that scrolls the viewport, and what it and the engine share */
	struct Process *flipper;      /* the process; every screen in use has one */
	volatile LONG flip_to;        /* the part the flipper is to show, NO_PART when it has */
	volatile VCTime flip_done_at; /* the E-clock time its last flip was done */
	volatile BOOL flipper_gone;   /* the flipper has ended */

	/* the front's rows under the picture, its controls: read from the first part, carried to the others */
	UBYTE *foot_kept;    /* the rows as last read, NULL without any */
	UBYTE *foot_fresh;   /* room to read them into again */
	VCTime foot_read_at; /* the E-clock time they were last read */
};

/* What the overlay keeps of the plane the film's pictures are on (display_plane.c) */
struct display_plane
{
	struct VCSession *presenter;                /* shows the decoder's frames; opened for the first one, NULL until then */
	struct VCFrame layout;                      /* a copy of that frame: one of another layout needs another presenter */
	BOOL input_cached;                          /* the 68k writes the decoder's pictures: the presenter is told (VCA_InputCached) */
	struct plane_import imports[PLANE_IMPORTS]; /* the decoder's frames it has shown */
	ULONG import_count;                         /* how many */
	struct VCRect picture;                      /* where in the place the whole picture stands */
	BOOL box_stale;                             /* a window's box still holds what was copied into it: made black once the planes show */
	LONG origin_x, origin_y;                    /* where on the screen the place began when the planes were last put there */
	struct display_refusal refusal;             /* why the plane stopped taking pictures; REFUSAL_NONE while it does */
};

/* What the overlay keeps of the layer over the pictures, which the engine draws subtitles into (display_layer.c) */
struct display_layer
{
	struct VCSession *session;            /* the presenter that shows it; NULL without one */
	struct VCFrame *frames[LAYER_FRAMES]; /* its frames, as they came */
	ULONG count;                          /* how many have come */
	BOOL out[LAYER_FRAMES];               /* each: the display has it */
	BOOL stale[LAYER_FRAMES];             /* each: it holds what was drawn before the decoder was last attached */
	BOOL used;                            /* a frame was handed out to be drawn into: they are not all empty any more */
	LONG drawn;                           /* the one handed out to be drawn into, NO_FRAME for none */
	BOOL wiped;                           /* that one was wiped before it was handed out: it is shown even if nothing is drawn */
	struct VCFrame view;                  /* that one as the engine sees it: the screen's rows, the picture's place */
};

struct display;

/* One way of showing pictures (display.h): what display.c calls for a place of its kind */
struct display_way
{
	/* Take the place into use; FALSE with the reason noted, and close() is called all the same */
	BOOL (*open)(struct display *display, struct display_refusal *refusal);
	/* Give the place up; no decoder is attached */
	void (*close)(struct display *display);
	/* Have a decoder make its pictures for the place, the shape to show them in set; FALSE with the reason noted */
	BOOL (*attach)(struct display *display, struct VCSession *session, ULONG codec, struct display_refusal *refusal);
	/* The decoder's frames are gone, or about to be: let go of them.  display.c forgets the decoder after it */
	void (*detach)(struct display *display);
	/* Show a picture: the frame is the display's from here on */
	void (*show)(struct display *display, struct VCFrame *frame);
	/* What there is to do between pictures; the microseconds after which to be called again, 0 for no need */
	VCTime (*poll)(struct display *display);
	/* Make the place black; no decoder is attached */
	void (*clear)(struct display *display);
};

extern const struct display_way window_way; /* display_window.c */
extern const struct display_way screen_way; /* display_screen.c */
extern const struct display_way plane_way;  /* display_plane.c */

/* A place in use */
struct display
{
	const struct display_way *way; /* how its pictures are shown */
	struct display_place place;    /* the place */
	struct Task *task;             /* the engine's task, which is told when a picture has reached the screen */
	ULONG signal;                  /* the signal bits it is told with */

	/* the pictures shown in it */
	struct VCSession *session; /* the decoder whose pictures are shown, NULL while none is attached */
	ULONG format;              /* VCF_* its pictures come in; for the overlay, of the screen under it */
	ULONG color_space;         /* VCCS_* of the stream */
	struct VCRational shape;   /* the picture's shape as it is to be shown, a ratio: its width to its height; 0:0 to stretch it */

	/* the frames whose bars are black: the decoder never writes beside the picture */
	APTR bars_black[BARS_KNOWN]; /* their buffers, since the decoder's frames were last made */
	ULONG bars_black_count;      /* how many */

	/* each way's own; what the place's way does not use stays cleared */
	struct display_screen screen;
	struct display_plane plane;
	struct display_layer layer;
};

/* display.c */
BOOL display_refuse(struct display_refusal *refusal, enum display_refusal_reason reason, LONG detail);
BOOL shape_fit(const struct display *display, ULONG box_width, ULONG box_height, struct VCRect *picture);
BOOL decoder_set(struct display *display, struct VCSession *session, ULONG codec);
BOOL way_open_as_is(struct display *display, struct display_refusal *refusal);
void way_nothing(struct display *display);
VCTime way_poll_never(struct display *display);

/* display_format.c */
RGBFTYPE format_to_p96(ULONG format);
ULONG format_from_p96(RGBFTYPE p96);
BOOL format_overlay_serves(ULONG codec, RGBFTYPE screen, BOOL *cached);

/* display_window.c */
void window_clear(struct display *display);

/* display_plane.c */
BOOL plane_move(struct display *display, const struct display_place *place);
struct VCFrame *plane_layer_frame(struct display *display);

/* display_layer.c */
BOOL layer_open(struct display *display, struct display_refusal *refusal);
void layer_close(struct display *display);
void layer_place(struct display *display);
void layer_forget(struct display *display);
void layer_clear(struct display *display);
void layer_poll(struct display *display);
struct VCFrame *layer_frame(struct display *display, const struct VCRect *picture);
void layer_show(struct display *display, BOOL written);

#endif /* KINORA_DISPLAY_PRIVATE_H */
