/* SPDX-License-Identifier: MPL-2.0 */
/*
 * display_plane.c - pictures on the display's overlay, over a screen or over
 * a window's box: the decoder's own frames on a plane of the display
 * (docs/architecture.md 7.5).
 *
 * The display has planes it lays over a screen as it draws it; a presenter
 * of videocodec.library (VCK_Presenter) shows frames on one.  The decoder is
 * asked for its pictures as it decoded them (VCA_Unconverted), and each goes
 * to the presenter at its time: the display scales it and converts its
 * colours, and the 68k touches no pixel.  A picture changes at a vertical
 * blank, so nothing tears and nothing is scrolled.
 *
 * A frame shown is the display's until the presenter gives it back, which
 * is a refresh after the next picture took its place; only then does the
 * decoder get it back to write again.
 *
 * The picture's place is worked out for the whole screen.  When the front
 * takes rows at the screen's foot for its controls, the picture is cut
 * there and stays where it is: the controls cover the picture's foot.
 *
 * A window's box is shown the same way, the planes put where the box is on
 * its screen.  A plane hides whatever the screen has there, so that holds
 * only while nothing covers the box and Intuition is not drawing over it
 * (display_box_clear(), display_box.c): at each poll the box is looked at, the planes
 * follow a window that moved, and a box that is covered takes the pictures
 * off the planes and refuses (REFUSAL_COVERED).  The front then has the
 * picture copied into the window, and comes back when the box is clear.
 *
 * Nothing can be written into the decoder's frames, so what is drawn over
 * the picture goes into a layer one plane up (display_layer.c), which is
 * opened, placed and closed with the picture's plane.
 */
#include <string.h>
#include <proto/exec.h>
#include <proto/graphics.h>
#include <proto/Picasso96.h>
#include <proto/videocodec.h>

#include "display_private.h"

/**
 * origin_note() - Note where on its screen the place begins now.
 * @display: the display
 *
 * A screen begins at its own first pixel; a window's box moves with the
 * window.
 *
 * Return: TRUE when that is another spot than the one noted before.
 */
static BOOL origin_note(struct display *display)
{
	LONG x, y;
	place_origin(&display->place, &x, &y);
	BOOL moved = x != display->plane.origin_x || y != display->plane.origin_y;
	display->plane.origin_x = x;
	display->plane.origin_y = y;
	return moved;
}

/**
 * plane_refuse() - Note why the overlay shows no pictures any more.
 * @display: the display
 * @error:   the VCERR_* that says why, 0 for none
 *
 * The engine passes the reason on (display_refusal_copy()), and the front
 * names a place the decoder writes into: a screen of several picture
 * heights, or the window's box itself.  Pictures that still come are given
 * back unshown.
 *
 * Return: FALSE, for the caller to return.
 */
static BOOL plane_refuse(struct display *display, LONG error)
{
	return display_refuse(&display->plane.refusal, REFUSAL_OVERLAY, error);
}

/**
 * picture_rects() - The part of a frame to show and where in the place, the rows the front has taken cut off.
 * @display: the display, its picture's place set
 * @crop:    the visible picture in the decoder's frame
 * @source:  gets the part of the frame
 * @dest:    gets where in the place it goes
 *
 * The whole picture, unless the front's rows reach into it: then the
 * picture ends where they begin, and as much of the frame is left out, in
 * whole pairs of rows, as a frame's colour has one row for two.
 */
static void picture_rects(const struct display *display, const struct VCRect *crop, struct VCRect *source, struct VCRect *dest)
{
	*source = *crop;
	*dest = display->plane.picture;
	LONG below = dest->Y + dest->Height - display->place.height;
	if (below <= 0 || dest->Height <= 0)
		return;
	LONG shown = dest->Height - below > 0 ? dest->Height - below : (LONG)DISPLAY_EVEN_STEP;
	source->Height = (LONG)step_down((ULONG)(crop->Height * shown / dest->Height), DISPLAY_EVEN_STEP);
	if (source->Height < (LONG)DISPLAY_EVEN_STEP)
		source->Height = (LONG)DISPLAY_EVEN_STEP;
	dest->Height = shown;
}

/**
 * picture_rects_on_screen() - picture_rects(), the place on the screen counted from the screen's first pixel.
 * @display: the display, its picture's place and its origin set
 * @crop:    the visible picture in the decoder's frame
 * @source:  gets the part of the frame
 * @dest:    gets its place on the screen
 */
static void picture_rects_on_screen(const struct display *display, const struct VCRect *crop, struct VCRect *source,
                                    struct VCRect *dest)
{
	picture_rects(display, crop, source, dest);
	dest->X += display->plane.origin_x;
	dest->Y += display->plane.origin_y;
}

/**
 * picture_place() - Tell the presenter the part of its frames to show, and where.
 * @display: the display, its presenter open
 *
 * Return: TRUE, FALSE when the display does not show the picture there.
 */
static BOOL picture_place(struct display *display)
{
	struct VCRect source, dest;
	picture_rects_on_screen(display, &display->plane.layout.Crop, &source, &dest);
	return VC_SetAttrsTags(display->plane.presenter, VCA_SourceRect, (ULONG)&source, VCA_DestRect, (ULONG)&dest, TAG_DONE) == 0;
}

/**
 * planes_place() - Put the layer and the picture where the place is on its screen now.
 * @display: the display, its layer open, its origin noted
 */
static void planes_place(struct display *display)
{
	layer_place(display);
	if (display->plane.presenter != NULL)
		picture_place(display);
}

/**
 * plane_open() - Take the overlay of a screen or of a window's box into use: open the layer over the picture.
 * @display: the display, its place set
 * @refusal: gets why not
 *
 * The presenter of the pictures opens with the first one, whose frame says
 * what it has to show (presenter_open()).  Neither plane is on the screen
 * before it is sent a frame, and whether a window's box is free for them is
 * looked at when a decoder is attached and at every poll (box_follow()).
 *
 * Return: TRUE, FALSE when the display shows no layer over this screen.
 */
static BOOL plane_open(struct display *display, struct display_refusal *refusal)
{
	if (display->place.width <= 0 || display->place.height <= 0)
		return display_refuse(refusal, REFUSAL_TOO_SMALL, 0);
	origin_note(display);
	return layer_open(display, refusal);
}

/**
 * presenter_close() - Close the pictures' presenter, and give the decoder the frames the display had.
 * @display: the display
 *
 * The picture leaves the screen with the presenter, so the decoder may
 * write the frames again.
 */
static void presenter_close(struct display *display)
{
	if (display->plane.presenter != NULL)
		VC_CloseSession(display->plane.presenter);
	display->plane.presenter = NULL;
	for (ULONG i = 0; i < display->plane.import_count; i++)
		if (display->plane.imports[i].decoder != NULL && display->session != NULL)
			VC_ReleaseFrame(display->session, display->plane.imports[i].decoder);
	display->plane.import_count = 0;
}

/**
 * plane_close() - Give the overlay up.
 * @display: the display, no decoder attached
 */
static void plane_close(struct display *display)
{
	presenter_close(display);
	layer_close(display);
}

/**
 * plane_clear() - Take what stands over the picture off the screen, and make a window's box black.
 * @display: the display, no decoder attached
 *
 * The picture itself left with its decoder (plane_detach()).  The box is
 * what shows when the planes leave it.
 */
static void plane_clear(struct display *display)
{
	layer_clear(display);
	if (display->place.window != NULL)
		window_clear(display);
}

/**
 * box_follow() - Keep the planes on a window's box, or take them off it when it is covered.
 * @display: the display
 *
 * A window that moved takes picture and layer along.  A box that is not
 * clear (display_box_clear()) loses both at once, and the overlay refuses
 * from then on: the front names the place anew, for pictures copied into
 * the window.
 */
static void box_follow(struct display *display)
{
	if (display->place.window == NULL || display->plane.refusal.reason != REFUSAL_NONE)
		return;
	if (!display_box_clear(&display->place))
	{
		if (display->plane.presenter != NULL)
			VC_Flush(display->plane.presenter);
		layer_clear(display);
		display_refuse(&display->plane.refusal, REFUSAL_COVERED, 0);
		return;
	}
	if (!origin_note(display))
		return;
	planes_place(display);
}

/**
 * plane_detach() - Forget the decoder: the picture leaves the screen, and the decoder gets its frames back.
 * @display: the display
 */
static void plane_detach(struct display *display)
{
	presenter_close(display);
	display->session = NULL; /* before display.c does: plane_attach() calls this too */
	display->plane.refusal = (struct display_refusal){.reason = REFUSAL_NONE};
}

/**
 * plane_attach() - Have a decoder give its own frames, to be shown on the overlay.
 * @display: the display, its shape set
 * @session: the decoder
 * @codec:   VCC_*: its stream's codec
 * @refusal: gets why the overlay is refused
 *
 * A decoder that has no frames of its own to show, or none the display's
 * planes take, is refused before it gives a picture
 * (format_overlay_serves()).  The pictures on the display stay while the
 * decoder is the same one: only their place may have changed, with the
 * shape.  The engine draws what stands over the picture anew after every
 * attach (subtitles_frames_new()), so what the layer's frames hold is
 * forgotten (layer_forget()).
 *
 * A window's box that is covered just now is attached all the same, so
 * that the film opens, and the overlay refuses its pictures from the start
 * (REFUSAL_COVERED, box_follow()).
 *
 * Return: TRUE, FALSE with the reason noted.
 */
static BOOL plane_attach(struct display *display, struct VCSession *session, ULONG codec, struct display_refusal *refusal)
{
	RGBFTYPE screen = (RGBFTYPE)p96GetBitMapAttr(place_screen(&display->place)->RastPort.BitMap, P96BMA_RGBFORMAT);
	if (display->session != session)
		plane_detach(display);
	display->format = format_from_p96(screen);
	if (!format_overlay_serves(codec, screen, &display->plane.input_cached))
		return display_refuse(refusal, REFUSAL_OVERLAY, 0);
	LONG error = VC_SetAttrsTags(session, VCA_Unconverted, TRUE, TAG_DONE);
	if (error != 0)
		return display_refuse(refusal, REFUSAL_OVERLAY, error);
	if (!shape_fit(display, (ULONG)display->place.width, place_rows(&display->place), &display->plane.picture))
		return display_refuse(refusal, REFUSAL_TOO_SMALL, 0);
	display->session = session;
	display->plane.box_stale = display->place.window != NULL; /* black only once a picture is on the plane: nothing flashes */
	layer_forget(display);
	box_follow(display); /* a box that is covered refuses before the first picture */
	if (display->plane.refusal.reason == REFUSAL_NONE && display->plane.presenter != NULL && !picture_place(display))
		return display_refuse(refusal, REFUSAL_OVERLAY, 0);
	return TRUE;
}

/**
 * frame_fits_presenter() - Whether a frame has the layout the presenter was opened for.
 * @display: the display, its presenter open
 * @frame:   the frame
 *
 * Return: TRUE when its format, sizes, rows and visible picture are the same.
 */
static BOOL frame_fits_presenter(const struct display *display, const struct VCFrame *frame)
{
	const struct VCFrame *layout = &display->plane.layout;
	return frame->Format == layout->Format && frame->Width == layout->Width && frame->Height == layout->Height &&
	       frame->Pitch[0] == layout->Pitch[0] && memcmp(&frame->Crop, &layout->Crop, sizeof(frame->Crop)) == 0;
}

/**
 * presenter_open() - Open the presenter for frames like one the decoder gave.
 * @display: the display, no presenter open
 * @frame:   the frame
 *
 * A frame of pixels the screen has (a decoder that gave no frames of its
 * own after all) is not one for the display's plane.
 *
 * Return: TRUE, FALSE with the overlay refused.
 */
static BOOL presenter_open(struct display *display, const struct VCFrame *frame)
{
	struct VCRect source, dest;
	LONG error = 0;
	if (display_format_bytes(frame->Format) != 0)
		return plane_refuse(display, 0);
	picture_rects_on_screen(display, &frame->Crop, &source, &dest);
	display->plane.presenter =
	    VC_OpenSessionTags(VCA_Codec, VCC_Raw, VCA_Kind, VCK_Presenter, VCA_Screen, (ULONG)place_screen(&display->place), VCA_Layer,
	                       LAYER_FILM, VCA_InputFormat, frame->Format, VCA_Width, frame->Width, VCA_Height, frame->Height,
	                       VCA_InputPitch, frame->Pitch[0], VCA_ColorSpace, display->color_space, VCA_SourceRect, (ULONG)&source,
	                       VCA_DestRect, (ULONG)&dest, VCA_InputCached, (ULONG)display->plane.input_cached, VCA_SigTask, (ULONG)display->task,
	                       VCA_SigMask, display->signal, VCA_ErrorPtr, (ULONG)&error, TAG_DONE);
	if (display->plane.presenter == NULL)
		return plane_refuse(display, error);
	display->plane.layout = *frame;
	return TRUE;
}

/**
 * import_of() - The presenter's record of one of the decoder's frames, made when the frame first comes.
 * @display: the display, its presenter open
 * @frame:   the decoder's frame
 *
 * Return: the record; NULL when the presenter does not take the frame: the
 * display cannot read its memory, or the presenter knows as many as it can.
 */
static struct plane_import *import_of(struct display *display, const struct VCFrame *frame)
{
	for (ULONG i = 0; i < display->plane.import_count; i++)
		if (display->plane.imports[i].data == frame->Data)
			return &display->plane.imports[i];
	if (display->plane.import_count == PLANE_IMPORTS)
		return NULL;
	struct VCFrame *shown = VC_ImportFrame(display->plane.presenter, VCS_Input, frame->Data);
	if (shown == NULL)
		return NULL;
	struct plane_import *import = &display->plane.imports[display->plane.import_count++];
	*import = (struct plane_import){.data = frame->Data, .shown = shown};
	return import;
}

/**
 * import_for() - The presenter's record of a frame, with a presenter that shows frames like it.
 * @display: the display, the overlay not refused
 * @frame:   the decoder's frame
 *
 * A frame of another layout than the last (the stream changed its shape)
 * gets a new presenter.  So does one the presenter does not take, once:
 * the decoder may have made its frames anew at other addresses, until the
 * presenter knew too many.
 *
 * Return: the record; NULL with the overlay refused.
 */
static struct plane_import *import_for(struct display *display, const struct VCFrame *frame)
{
	if (display->plane.presenter != NULL && !frame_fits_presenter(display, frame))
		presenter_close(display);
	if (display->plane.presenter == NULL && !presenter_open(display, frame))
		return NULL;
	struct plane_import *import = import_of(display, frame);
	if (import != NULL)
		return import;
	if (display->plane.import_count != 0)
	{
		presenter_close(display);
		if (!presenter_open(display, frame))
			return NULL;
		import = import_of(display, frame);
	}
	if (import == NULL)
		plane_refuse(display, VCERR_DEVMEM); /* the display cannot read the frame's memory */
	return import;
}

/**
 * picture_send() - Send one of the decoder's frames to the display.
 * @display: the display, the overlay not refused
 * @frame:   the frame
 *
 * Return: TRUE with the frame the display's; FALSE when it could not be
 * sent, and the overlay is refused.
 */
static BOOL picture_send(struct display *display, struct VCFrame *frame)
{
	struct plane_import *import = import_for(display, frame);
	if (import == NULL)
		return FALSE;
	if (import->decoder != NULL)
		return TRUE; /* the display still has it: the decoder cannot have given it again, and it comes back as it is */
	import->shown->Pts = frame->Pts;
	LONG error = VC_SendFrame(display->plane.presenter, import->shown);
	if (error != 0)
		return plane_refuse(display, error);
	import->decoder = frame;
	return TRUE;
}

/**
 * plane_show() - Show a picture on the overlay.
 * @display: the display
 * @frame:   the decoder's frame; the display's from here on, and the decoder's again when the display reads it no more
 *
 * It is on the screen from the next vertical blank on.  A frame that
 * cannot be shown goes back to the decoder at once.
 */
static void plane_show(struct display *display, struct VCFrame *frame)
{
	if (display->plane.refusal.reason != REFUSAL_NONE || !picture_send(display, frame))
		VC_ReleaseFrame(display->session, frame);
}

/**
 * picture_back() - The display reads a frame no more: give it back to the decoder.
 * @display: the display
 * @shown:   the presenter's frame
 */
static void picture_back(struct display *display, const struct VCFrame *shown)
{
	for (ULONG i = 0; i < display->plane.import_count; i++)
	{
		struct plane_import *import = &display->plane.imports[i];
		if (import->shown != shown || import->decoder == NULL)
			continue;
		VC_ReleaseFrame(display->session, import->decoder);
		import->decoder = NULL;
		return;
	}
}

/**
 * box_blacken() - Make a window's box black under the planes, once the planes show a picture.
 * @display: the display
 *
 * The box still holds the last picture copied into it when the planes
 * come.  It stays until the display has given a frame back, which says a
 * later one is on the screen: then black takes its place, which is what
 * shows for a moment when the planes leave.
 */
static void box_blacken(struct display *display)
{
	if (!display->plane.box_stale || display->plane.refusal.reason != REFUSAL_NONE)
		return;
	for (ULONG i = 0; i < display->plane.import_count; i++)
	{
		if (display->plane.imports[i].decoder != NULL)
			continue;
		window_clear(display);
		display->plane.box_stale = FALSE;
		return;
	}
}

/**
 * plane_poll() - Take back the frames the display reads no more, and look after a window's box.
 * @display: the display
 *
 * The presenters signal the engine when one comes back.
 *
 * Return: 0: the display need not be called again by the clock.
 */
static VCTime plane_poll(struct display *display)
{
	struct VCItem item;
	box_follow(display);
	while (display->plane.presenter != NULL && VC_Poll(display->plane.presenter, &item))
		if (item.Type == VCIT_FrameReturned)
			picture_back(display, item.u.Frame);
	box_blacken(display);
	layer_poll(display);
	return 0;
}

/**
 * plane_move() - Put an overlay at another place of the same size on the same screen or window.
 * @display: the display, on the overlay
 * @place:   the new place, on the overlay too
 *
 * Return: TRUE; FALSE when the place is another screen's or window's, or
 * of another size (display_move()).
 */
BOOL plane_move(struct display *display, const struct display_place *place)
{
	const struct display_place *old = &display->place;
	if (place->screen != old->screen || place->window != old->window || place->width != old->width ||
	    place->height + place->foot != old->height + old->foot)
		return FALSE;
	display->place = *place;
	origin_note(display);
	planes_place(display);
	return TRUE;
}

/**
 * plane_layer_frame() - The layer's frame to draw into what stands over the next picture (display_draw_frame()).
 * @display: the display, on the overlay
 *
 * Return: the frame; NULL before a decoder is attached, while the overlay
 * refuses (nothing of it is on the screen then), and while the display has
 * both frames.
 */
struct VCFrame *plane_layer_frame(struct display *display)
{
	if (display->plane.picture.Width == 0 || display->plane.refusal.reason != REFUSAL_NONE)
		return NULL;
	return layer_frame(display, &display->plane.picture);
}

const struct display_way plane_way = {
    .open = plane_open,
    .close = plane_close,
    .attach = plane_attach,
    .detach = plane_detach,
    .show = plane_show,
    .poll = plane_poll,
    .clear = plane_clear,
};
