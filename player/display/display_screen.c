/* SPDX-License-Identifier: MPL-2.0 */
/*
 * display_screen.c - pictures on a whole screen: the screen's bitmap is
 * several picture heights tall, each height a part the decoder's converter
 * writes by itself, and a picture is shown by scrolling the viewport to its
 * part (docs/architecture.md 7.1).
 *
 * Of the parts one is on display; the others are the decoder's to write.  A
 * part taken off the display stays ours for one more refresh, since the
 * display may still be reading it, and goes back to the decoder then.
 *
 * Picasso96 waits for the vertical blank inside ScrollVPort(), and
 * VideoCore.card does so by polling for the one line where the blank begins:
 * a poller that is not running while that line passes waits a whole refresh
 * more.  So the scroll runs in a process of its own, one priority above the
 * engine: the engine never waits in it, and does not hold it up.
 */
#include <dos/dos.h>
#include <dos/dostags.h>
#include <string.h>
#include <exec/memory.h>
#include <graphics/view.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/graphics.h>
#include <proto/Picasso96.h>
#include <proto/videocodec.h>

#include "display_private.h"
#include "../engine/clock.h"
#include "../engine/trace.h"

#define COOL_TIME 25000        /* microseconds a part off the display may still be read: one refresh at 50 Hz, with margin */
#define FLIPPER_STACK 8192
#define BYTES_ALIGNED 3u       /* a part's address has these bits clear */
#define FOOT_TIME 200000       /* microseconds after which the front's rows are read again, and carried to the other parts if changed */

static struct display *flipper_display; /* the display the flipper being started works for */

/**
 * part_rows() - The rows from one part's first to the next part's: a picture height and the front's rows under it.
 * @display: the display
 *
 * Return: the rows.
 */
static ULONG part_rows(const struct display *display)
{
	return (ULONG)(display->place.height + display->place.foot);
}

/**
 * foot_bytes() - The bytes of the front's rows.
 * @display: the display
 *
 * Return: the bytes, 0 without such rows.
 */
static ULONG foot_bytes(const struct display *display)
{
	return display->place.foot > 0 ? (ULONG)display->place.foot * (ULONG)display->screen.bitmap.BytesPerRow : 0;
}

/**
 * foot_carry() - Write the front's rows, as last read, into every part but the first.
 * @display: the display
 *
 * The front draws its controls in the first part only, which is where
 * Intuition has its window; every part shown must carry them.  The decoder
 * leaves those rows alone, so a part keeps them until they change.
 */
static void foot_carry(struct display *display)
{
	ULONG pitch = (ULONG)display->screen.bitmap.BytesPerRow;
	UBYTE *first = (UBYTE *)display->screen.bitmap.Memory + (ULONG)display->place.height * pitch;
	for (ULONG part = 1; part < display->screen.part_count; part++)
		CopyMem(display->screen.foot_kept, first + part * part_rows(display) * pitch, foot_bytes(display));
}

/**
 * foot_refresh() - Read the front's rows from the first part again, if they are due, and carry them to the other parts if they changed.
 * @display: the display
 *
 * Nothing tells the display when the controls change: ReAction redraws
 * them in the first part by itself (the slider, the time, a pressed
 * button), so the rows it left there are read to see.  Reading and writing
 * video memory is what costs, so the rows are read FOOT_TIME apart and
 * written only when they are not what was read last.
 */
static void foot_refresh(struct display *display)
{
	ULONG bytes = foot_bytes(display);
	VCTime now = clock_wall();
	if (display->screen.foot_fresh == NULL || (display->screen.foot_kept != NULL && now - display->screen.foot_read_at < FOOT_TIME))
		return;

	display->screen.foot_read_at = now;
	CopyMem((UBYTE *)display->screen.bitmap.Memory + (ULONG)display->place.height * (ULONG)display->screen.bitmap.BytesPerRow, display->screen.foot_fresh, bytes);
	if (display->screen.foot_kept != NULL && memcmp(display->screen.foot_kept, display->screen.foot_fresh, bytes) == 0)
		return;

	UBYTE *kept = display->screen.foot_kept != NULL ? display->screen.foot_kept : AllocVec(bytes, MEMF_ANY);
	display->screen.foot_kept = display->screen.foot_fresh;
	display->screen.foot_fresh = kept;
	foot_carry(display);
}

/**
 * part_scroll_to() - Scroll the viewport to a part.
 * @display: the display
 * @part:    the part
 */
static void part_scroll_to(struct display *display, LONG part)
{
	struct ViewPort *port = &display->place.screen->ViewPort;
	port->RasInfo->RyOffset = (WORD)((ULONG)part * part_rows(display));
	TRACE_T0(asked);
	ScrollVPort(port);
	TRACE_ADD(TRACE_FLIP, asked);
	display->screen.flip_done_at = clock_wall();
}

/**
 * flipper_entry() - The flipper process: scroll to the part asked for, tell the engine, until told to end.
 *
 * Ctrl-F asks for display->screen.flip_to; Ctrl-C ends it.
 */
static void flipper_entry(void)
{
	struct display *display = flipper_display;
	for (;;)
	{
		ULONG signals = Wait(SIGBREAKF_CTRL_F | SIGBREAKF_CTRL_C);
		if ((signals & SIGBREAKF_CTRL_F) != 0 && display->screen.flip_to != NO_PART)
		{
			part_scroll_to(display, display->screen.flip_to);
			display->screen.flip_to = NO_PART;
			Signal(display->task, display->signal);
		}
		if ((signals & SIGBREAKF_CTRL_C) != 0)
			break;
	}
	Forbid(); /* until the process is gone: the engine frees the display */
	display->screen.flipper_gone = TRUE;
	Signal(display->task, display->signal);
}

/**
 * flip_wait() - Wait until the flip under way is done.
 * @display: the display
 */
static void flip_wait(struct display *display)
{
	while (display->screen.flip_to != NO_PART)
		Wait(display->signal);
	Signal(display->task, display->signal); /* the engine's loop looks at what else the signal meant */
}

/**
 * bitmap_writable() - Whether the decoder can write the screen's bitmap: in the card's memory, its rows whole groups of
 * DISPLAY_ROW_GROUP pixels, its address on a long word.
 * @display: the display, its bitmap found
 * @bitmap:  the screen's bitmap
 * @refusal: gets why not
 *
 * Return: TRUE, or FALSE with the reason noted.
 */
static BOOL bitmap_writable(const struct display *display, struct BitMap *bitmap, struct display_refusal *refusal)
{
	ULONG pixel_bytes = p96GetBitMapAttr(bitmap, P96BMA_BYTESPERPIXEL);
	ULONG row_pixels = pixel_bytes != 0 ? (ULONG)display->screen.bitmap.BytesPerRow / pixel_bytes : 0;
	if (p96GetBitMapAttr(bitmap, P96BMA_ISONBOARD) == 0)
		return display_refuse(refusal, REFUSAL_OFF_CARD, 0);
	if (row_pixels == 0 || row_pixels % DISPLAY_ROW_GROUP != 0)
		return display_refuse(refusal, REFUSAL_ROWS, (LONG)row_pixels);
	if (((ULONG)display->screen.bitmap.Memory & BYTES_ALIGNED) != 0)
		return display_refuse(refusal, REFUSAL_ADDRESS, (LONG)display->screen.bitmap.Memory);
	return TRUE;
}

/**
 * screen_open() - Find the screen's bitmap and start the flipper.
 * @display: the display, its place set
 * @refusal: gets why the screen is refused
 *
 * The decoder must be able to write the bitmap (bitmap_writable()), and it
 * must be at least one of the place's heights tall.  A flipper that does not
 * start refuses the screen: the engine scrolling for itself waits in
 * ScrollVPort() and drops pictures (docs/architecture.md 7.1).
 *
 * Return: TRUE, FALSE for a bitmap the decoder cannot write or no flipper;
 * display_close() then frees what was made.
 */
static BOOL screen_open(struct display *display, struct display_refusal *refusal)
{
	display->screen.part_leaving = NO_PART;
	display->screen.part_cooling = NO_PART;
	struct BitMap *bitmap = display->place.screen->RastPort.BitMap;
	LONG lock = p96LockBitMap(bitmap, (UBYTE *)&display->screen.bitmap, sizeof(display->screen.bitmap));
	if (lock == 0)
		return display_refuse(refusal, REFUSAL_NO_LOCK, 0);
	p96UnlockBitMap(bitmap, lock); /* a shown bitmap stays where it is */

	if (!bitmap_writable(display, bitmap, refusal))
		return FALSE;
	if (display->place.height <= 0)
		return display_refuse(refusal, REFUSAL_TOO_SMALL, 0);
	display->screen.part_count = (ULONG)display->place.screen->Height / part_rows(display);
	if (display->screen.part_count > DISPLAY_PARTS)
		display->screen.part_count = DISPLAY_PARTS;
	if (display->screen.part_count == 0)
		return display_refuse(refusal, REFUSAL_TOO_SMALL, 0);
	if (foot_bytes(display) != 0)
		display->screen.foot_fresh = AllocVec(foot_bytes(display), MEMF_ANY); /* without it the front's rows show in the first part only */

	flipper_display = display;
	display->screen.flipper = CreateNewProcTags(NP_Entry, (ULONG)flipper_entry,
	                                     NP_Name, (ULONG) "Kinora flipper",
	                                     NP_Priority, (ULONG)(LONG)(display->task->tc_Node.ln_Pri + 1),
	                                     NP_StackSize, FLIPPER_STACK,
	                                     TAG_DONE);
	return display->screen.flipper != NULL || display_refuse(refusal, REFUSAL_NO_FLIPPER, 0);
}

/**
 * flipper_end() - End the flipper, and wait until it is gone.
 * @display: the display, its flipper running
 */
static void flipper_end(struct display *display)
{
	Signal(&display->screen.flipper->pr_Task, SIGBREAKF_CTRL_C);
	while (!display->screen.flipper_gone)
		Wait(display->signal);
	display->screen.flipper = NULL;
	Signal(display->task, display->signal); /* the engine's loop looks at what else the signal meant */
}

/**
 * screen_close() - End the flipper, and free the copies of the front's rows.
 * @display: the display, no decoder attached; as far as screen_open() got
 */
static void screen_close(struct display *display)
{
	if (display->screen.flipper != NULL)
		flipper_end(display);
	FreeVec(display->screen.foot_kept);
	FreeVec(display->screen.foot_fresh);
	display->screen.foot_kept = NULL;
	display->screen.foot_fresh = NULL;
}

/**
 * parts_import() - Import each part as one of the decoder's output frames, which knows its part's number.
 * @display: the display, the decoder told the parts' size and format
 * @refusal: gets why the decoder did not take them
 *
 * The parts imported before one the decoder did not take go to it, to be let go of with the frames it has when it is
 * told the next place.
 *
 * Return: TRUE, or FALSE with the reason noted.
 */
static BOOL parts_import(struct display *display, struct display_refusal *refusal)
{
	ULONG pitch = (ULONG)display->screen.bitmap.BytesPerRow;
	for (ULONG part = 0; part < display->screen.part_count; part++)
	{
		UBYTE *memory = (UBYTE *)display->screen.bitmap.Memory + part * pitch * part_rows(display);
		display->screen.part_frames[part] = VC_ImportFrame(display->session, VCS_Output, memory);
		if (display->screen.part_frames[part] == NULL)
		{
			while (part-- > 0)
			{
				VC_ReleaseFrame(display->session, display->screen.part_frames[part]);
				display->screen.part_frames[part] = NULL;
			}
			return display_refuse(refusal, REFUSAL_FRAMES, 0);
		}
		display->screen.part_frames[part]->UserData = (APTR)part;
	}
	return TRUE;
}

/**
 * output_refused() - Note why the decoder did not take the screen's size, rows and format as what it writes.
 * @refusal: gets why
 * @error:   what VC_SetAttrsTags() answered: a VCERR_*
 *
 * A tag it rejects, or one it cannot do, is a screen it does not write; the
 * two memories have reasons of their own, and any other error keeps its
 * number for a report.
 *
 * Return: FALSE.
 */
static BOOL output_refused(struct display_refusal *refusal, LONG error)
{
	switch (error)
	{
	case VCERR_BADPARAM:
	case VCERR_UNSUPPORTED:
		return display_refuse(refusal, REFUSAL_OUTPUT, 0);
	case VCERR_DEVMEM:
		return display_refuse(refusal, REFUSAL_DECODER_MEMORY, 0);
	case VCERR_NOMEM:
		return display_refuse(refusal, REFUSAL_NO_MEMORY, 0);
	default:
		return display_refuse(refusal, REFUSAL_DECODER_ERROR, error);
	}
}

/**
 * parts_attach() - Have the decoder write its pictures into the bitmap's parts.
 * @display: the display, its session, format and shape set
 * @refusal: gets why the screen is refused
 *
 * The picture's place in a part is worked out here, centred, in the shape
 * it is to be shown in.  Each part is imported as one of the decoder's
 * output frames (parts_import()).  The part on display stays ours; the
 * others go to the decoder to be written.  With one part only there is
 * nothing to scroll between: it is shown while it is written.
 *
 * Return: TRUE, FALSE when the decoder refused the bitmap.
 */
static BOOL parts_attach(struct display *display, struct display_refusal *refusal)
{
	struct VCRect picture;
	if (display->place.width <= 0 || display->place.height <= 0 ||
	    !shape_fit(display, (ULONG)display->place.width, (ULONG)display->place.height, &picture))
		return display_refuse(refusal, REFUSAL_TOO_SMALL, 0);
	/* converted pictures: the decoder may have given its own, for the overlay */
	LONG error = VC_SetAttrsTags(display->session, VCA_Unconverted, FALSE, VCA_OutputFormat, display->format, VCA_OutputWidth,
	                             (ULONG)display->place.width, VCA_OutputHeight, (ULONG)display->place.height,
	                             VCA_OutputPitch, (ULONG)display->screen.bitmap.BytesPerRow, VCA_DestRect, (ULONG)&picture,
	                             TAG_DONE);
	if (error != 0)
		return output_refused(refusal, error);
	if (!parts_import(display, refusal))
		return FALSE;
	/* the decoder gets every part but the one on display, which it would otherwise write while it is seen; with one
	   part only it gets that one too, or it would have none to write */
	BOOL keep_shown = display->screen.part_count > 1;
	for (ULONG part = 0; part < display->screen.part_count; part++)
		if (!keep_shown || (LONG)part != display->screen.part_shown)
			VC_ReleaseFrame(display->session, display->screen.part_frames[part]);
	return TRUE;
}

/**
 * screen_attach() - Have a decoder write its pictures into the screen's parts.
 * @display: the display, its shape set
 * @session: the decoder
 * @codec:   VCC_*: its stream's codec
 * @refusal: gets why the screen is refused
 *
 * Return: TRUE; FALSE with the reason noted and no decoder attached.
 */
static BOOL screen_attach(struct display *display, struct VCSession *session, ULONG codec, struct display_refusal *refusal)
{
	BOOL attached = decoder_set(display, session, codec) ? parts_attach(display, refusal) : display_refuse(refusal, REFUSAL_FORMAT, 0);
	if (!attached)
		display->session = NULL;
	return attached;
}

/**
 * part_give_back() - Give a part that is off the display back to the decoder.
 * @display: the display
 * @part:    the part, NO_PART for none
 */
static void part_give_back(struct display *display, LONG part)
{
	if (part != NO_PART && display->screen.part_frames[part] != NULL)
		VC_ReleaseFrame(display->session, display->screen.part_frames[part]);
}

/**
 * screen_detach() - Forget the decoder's frames over the parts.
 * @display: the display
 *
 * A flip under way is waited for; the part on display stays on display, though the decoder may write it again.
 */
static void screen_detach(struct display *display)
{
	flip_wait(display);
	if (display->session != NULL && display->screen.part_count > 1)
	{
		/* the parts kept from the decoder go back to it: it does not make new frames while old ones are out */
		part_give_back(display, display->screen.part_shown);
		part_give_back(display, display->screen.part_leaving);
		part_give_back(display, display->screen.part_cooling);
	}
	for (ULONG part = 0; part < DISPLAY_PARTS; part++)
		display->screen.part_frames[part] = NULL;
	display->screen.part_leaving = NO_PART;
	display->screen.part_cooling = NO_PART;
}

/**
 * flip_settle() - A flip is done: the part it took off the display cools from then on.
 * @display: the display
 *
 * A part still cooling has by then been off the display for a refresh,
 * since every flip waits for the blank, and goes back to the decoder.
 */
static void flip_settle(struct display *display)
{
	if (display->screen.part_leaving == NO_PART || display->screen.flip_to != NO_PART)
		return;
	part_give_back(display, display->screen.part_cooling);
	display->screen.part_cooling = display->screen.part_leaving;
	display->screen.cool_until = display->screen.flip_done_at + COOL_TIME;
	display->screen.part_leaving = NO_PART;
}

/**
 * screen_show() - Show the picture in a part.
 * @display: the display, no flip under way
 * @frame:   the picture: one of the parts
 *
 * The part on display leaves it.  The flipper is asked for the scroll, and
 * the display is busy until it is done.
 */
static void screen_show(struct display *display, struct VCFrame *frame)
{
	LONG part = (LONG)frame->UserData;
	if (display->screen.part_count == 1)
	{
		VC_ReleaseFrame(display->session, frame);
		return;
	}
	flip_settle(display); /* the flip before this one, if nothing looked since it was done */
	foot_refresh(display);
	display->screen.part_leaving = display->screen.part_shown;
	display->screen.part_shown = part;
	display->screen.flip_to = part;
	Signal(&display->screen.flipper->pr_Task, SIGBREAKF_CTRL_F);
}

/**
 * screen_poll() - Follow the parts off the display: one just hidden cools, one cooled goes back to the decoder.
 * @display: the display
 *
 * While the front has rows under the picture, they are looked at here, and carried to the other parts when they changed.
 *
 * Return: the microseconds after which to call again: until the cooling part is cooled or the rows are due; 0 for no need.
 */
static VCTime screen_poll(struct display *display)
{
	if (display->session == NULL)
		return 0;
	flip_settle(display);
	VCTime again = 0;
	if (display->place.foot > 0)
	{
		foot_refresh(display);
		again = FOOT_TIME;
	}
	if (display->screen.part_cooling == NO_PART)
		return again;
	VCTime left = display->screen.cool_until - clock_wall();
	if (left > 0)
		return again != 0 && again < left ? again : left;
	part_give_back(display, display->screen.part_cooling);
	display->screen.part_cooling = NO_PART;
	return again;
}

/**
 * screen_clear() - Make every part black.
 * @display: the display
 */
static void screen_clear(struct display *display)
{
	struct Screen *screen = display->place.screen;
	p96RectFill(&screen->RastPort, 0, 0, (UWORD)(screen->Width - 1), (UWORD)(screen->Height - 1), 0);
}

const struct display_way screen_way = {
    .open = screen_open,
    .close = screen_close,
    .attach = screen_attach,
    .detach = screen_detach,
    .show = screen_show,
    .poll = screen_poll,
    .clear = screen_clear,
};
