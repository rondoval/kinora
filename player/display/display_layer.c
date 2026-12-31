/* SPDX-License-Identifier: MPL-2.0 */
/*
 * display_layer.c - the layer over the overlay's pictures: what is drawn
 * over the film there (docs/architecture.md 7.5).
 *
 * The overlay shows the decoder's own frames (display_plane.c), and nothing
 * can be written into those.  So subtitles and the statistics go into a
 * frame of a second presenter, one plane up: 32 bits a pixel, the fourth
 * byte saying how much of the pixel hides the film, a pixel of all zeros
 * none of it.  The layer is as large as the place, so that a subtitle can
 * stand beside the picture too.
 *
 * It has two frames: one on the display, one to draw the next into.  The
 * engine asks for the free one before each picture (layer_frame()), draws
 * what changed, and has it shown if anything did (layer_show()); the one on
 * the display comes back a refresh later.  A frame keeps what was drawn
 * into it, so the engine writes each only what it lacks.
 */
#include <string.h>
#include <proto/videocodec.h>

#include "display_private.h"

/**
 * layer_place() - Show the layer's rows above those the front has taken, where the place is on its screen.
 * @display: the display, its layer open, the place's origin noted
 */
void layer_place(struct display *display)
{
	struct VCRect rows = {.X = 0, .Y = 0, .Width = display->place.width, .Height = display->place.height};
	struct VCRect there = {.X = display->plane.origin_x, .Y = display->plane.origin_y, .Width = rows.Width, .Height = rows.Height};
	VC_SetAttrsTags(display->layer.session, VCA_SourceRect, (ULONG)&rows, VCA_DestRect, (ULONG)&there, TAG_DONE);
}

/**
 * layer_open() - Open the layer over a place.
 * @display: the display, its place set and the place's origin noted
 * @refusal: gets why not
 *
 * It is not on the screen before it is sent a frame.
 *
 * Return: TRUE, FALSE when the display shows no layer over this screen.
 */
BOOL layer_open(struct display *display, struct display_refusal *refusal)
{
	const struct display_place *place = &display->place;
	LONG error = 0;
	display->layer.drawn = NO_FRAME;
	display->layer.session =
	    VC_OpenSessionTags(VCA_Codec, VCC_Raw, VCA_Kind, VCK_Presenter, VCA_Screen, (ULONG)place_screen(place), VCA_Layer, LAYER_OVER,
	                       VCA_InputFormat, VCF_BGRA32, VCA_Width, (ULONG)place->width, VCA_Height, place_rows(place),
	                       VCA_InputCount, LAYER_FRAMES, VCA_SigTask, (ULONG)display->task, VCA_SigMask, display->signal,
	                       VCA_ErrorPtr, (ULONG)&error, TAG_DONE);
	if (display->layer.session == NULL)
		return display_refuse(refusal, REFUSAL_OVERLAY, error);
	if (place->foot > 0 || place->window != NULL)
		layer_place(display);
	return TRUE;
}

/**
 * layer_close() - Close the layer: it leaves the screen.
 * @display: the display; one without a layer does nothing
 */
void layer_close(struct display *display)
{
	if (display->layer.session != NULL)
		VC_CloseSession(display->layer.session);
	display->layer.session = NULL;
}

/**
 * layer_forget() - Note that the layer's frames hold what is to be shown no more.
 * @display: the display
 *
 * Each is wiped before it is next drawn into (layer_frame()); frames
 * nothing was drawn into yet are empty as they are.
 */
void layer_forget(struct display *display)
{
	for (ULONG i = 0; i < LAYER_FRAMES; i++)
		display->layer.stale[i] = display->layer.used;
}

/**
 * layer_clear() - Take the layer off the screen.
 * @display: the display; one without a layer does nothing
 *
 * Its frames come back to be drawn into, and what they hold is forgotten.
 */
void layer_clear(struct display *display)
{
	if (display->layer.session == NULL)
		return;
	VC_Flush(display->layer.session);
	layer_forget(display);
}

/**
 * frame_back() - The layer has a frame for the engine: a new one, or one the display reads no more.
 * @display: the display
 * @frame:   the frame
 */
static void frame_back(struct display *display, struct VCFrame *frame)
{
	struct display_layer *layer = &display->layer;
	for (ULONG i = 0; i < layer->count; i++)
	{
		if (layer->frames[i] != frame)
			continue;
		layer->out[i] = FALSE;
		return;
	}
	if (layer->count < LAYER_FRAMES)
		layer->frames[layer->count++] = frame;
}

/**
 * layer_poll() - Take the frames the layer's presenter hands out.
 * @display: the display; one without a layer does nothing
 */
void layer_poll(struct display *display)
{
	struct VCItem item;
	while (display->layer.session != NULL && VC_Poll(display->layer.session, &item))
		if (item.Type == VCIT_FrameReturned)
			frame_back(display, item.u.Frame);
}

/**
 * frame_free() - A frame of the layer the display does not have.
 * @display: the display
 *
 * Return: its number, NO_FRAME while the display has them all.
 */
static LONG frame_free(struct display *display)
{
	layer_poll(display);
	for (ULONG i = 0; i < display->layer.count; i++)
		if (!display->layer.out[i])
			return (LONG)i;
	return NO_FRAME;
}

/**
 * layer_frame() - The layer's frame to draw into what stands over the next picture.
 * @display: the display
 * @picture: where in the place the film's picture stands
 *
 * The frame holds what was drawn into it since the layer's frames were
 * last forgotten (layer_forget()); one from before is wiped first.  It is
 * the caller's until layer_show().
 *
 * Return: the frame as the engine sees it, its visible picture @picture;
 * NULL without a layer and while the display has both frames.
 */
struct VCFrame *layer_frame(struct display *display, const struct VCRect *picture)
{
	struct display_layer *layer = &display->layer;
	LONG free = frame_free(display);
	if (free == NO_FRAME)
		return NULL;
	const struct VCFrame *frame = layer->frames[free];
	layer->wiped = layer->stale[free];
	if (layer->wiped)
		memset((UBYTE *)frame->Data + frame->Offset[0], 0, frame->Pitch[0] * frame->Height);
	layer->stale[free] = FALSE;
	layer->used = TRUE;
	layer->drawn = free;
	layer->view = *frame;
	layer->view.Crop = *picture;
	return &layer->view;
}

/**
 * layer_show() - The drawing into the layer's frame is done: show it, if it changed.
 * @display: the display; one that handed out no frame does nothing
 * @written: something was drawn into the frame
 *
 * A frame nothing was drawn into holds what the one on the display holds,
 * and stays to be drawn into; one that was wiped is shown all the same.
 * The frame on the display comes back a refresh later, and gets what it
 * lacks when it is next drawn into.
 */
void layer_show(struct display *display, BOOL written)
{
	struct display_layer *layer = &display->layer;
	if (layer->drawn == NO_FRAME)
		return;
	LONG drawn = layer->drawn;
	layer->drawn = NO_FRAME;
	if ((written || layer->wiped) && VC_SendFrame(layer->session, layer->frames[drawn]) == 0)
		layer->out[drawn] = TRUE;
}
