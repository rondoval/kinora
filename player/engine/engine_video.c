/* SPDX-License-Identifier: MPL-2.0 */
/*
 * engine_video.c - the engine's video decoder: opened for the film and for the place its pictures
 * are shown in, and fed with the queue's packets.  The pictures it makes go to engine_pictures.c.
 *
 * The session is framed: a packet of the file is one picture, cut over as
 * many of the decoder's input packets as it needs and marked at its start
 * and end.
 *
 * When the decoder is too slow for the film, the skip ladder (skip.h) decides
 * what it leaves out and when the engine jumps ahead to a key frame; this file
 * does what it asks for.  A move to a time leaves the B-pictures out, too,
 * while it passes the pictures before the time over (decoding_wanted()).
 */
#include <string.h>
#include <proto/exec.h>
#include <proto/demuxer.h>
#include <proto/videocodec.h>

#include "engine_private.h"

#define INPUT_PACKETS 8u  /* the decoder's input packets asked for: fewer than FREE_PACKETS */
#define ITEMS_A_PASS 64u  /* VC_Poll() items taken in one pass, so a busy decoder cannot keep the engine from its commands */
/* A move to a time decodes every picture from this long before it: enough for the B-pictures of a film whose packets
   carry their times in the order they are decoded in (AVI), up to the picture of the time */
#define MOVE_WHOLE_BEFORE (MICROSECONDS_PER_SECOND / 2)

_Static_assert(SKIP_DECODE_ALL == VCSK_None && SKIP_DECODE_REFERENCE == VCSK_NonReference &&
                   SKIP_DECODE_KEYS == VCSK_NonKey,
               "skip.h's levels of decoding are VCA_Skip's values");
_Static_assert(SKIP_TIME_UNKNOWN == VC_TIME_UNKNOWN, "skip.h's unknown time is VCTime's");

/**
 * video_calm() - The engine disturbs the pictures itself: leave the skip ladder alone for a moment (SKIP_CALM).
 * @engine: the engine
 *
 * A new place (another window size, the full screen, its strip) makes the
 * display and the converter anew, and the end of a pause starts the clock
 * again.  Pictures that come late because of that do not show that the decoder
 * is too slow.  They are still counted as dropped.
 */
void video_calm(struct engine *engine)
{
	skip_calm(&engine->skip, clock_wall());
}

/**
 * frame_step() - The time from one picture of a stream to the next, by its frame rate.
 * @stream: the stream
 *
 * Return: microseconds; 0 when the file does not give the rate.
 */
static VCTime frame_step(const struct DMXStream *stream)
{
	if (stream->FrameRate.Num <= 0 || stream->FrameRate.Den <= 0)
		return 0;
	return (VCTime)MICROSECONDS_PER_SECOND * stream->FrameRate.Den / stream->FrameRate.Num;
}

/**
 * tag_if() - A tag that counts only when its value was given.
 * @given: the value was given
 * @tag:   the tag
 *
 * Return: the tag, or TAG_IGNORE.
 */
static Tag tag_if(BOOL given, Tag tag)
{
	return given ? tag : TAG_IGNORE;
}

/**
 * video_fail() - The video stops: its decoder refused or failed.
 * @engine: the engine
 * @cause:  the VCERR_* it gave, 0 for none
 *
 * The first cause is the one the user is told: a decoder that has failed
 * refuses everything after it with VCERR_BADSTATE, which explains nothing.
 */
static void video_fail(struct engine *engine, LONG cause)
{
	if (engine->error == ENGINE_ERR_VIDEO)
		return;
	engine->error = ENGINE_ERR_VIDEO;
	engine->error_cause = cause;
}

/**
 * video_open() - Open the decoder for the file's video stream.
 * @engine: the engine, the file open
 *
 * Without a video stream or a window to show it in there is no decoder, and
 * that is no error.  A refusal leaves its VCERR_* in engine->error_cause.
 *
 * Return: 0 or ENGINE_ERR_VIDEO.
 */
LONG video_open(struct engine *engine)
{
	const struct DMXStream *stream = &engine->video_stream;
	if (engine->video_index == NO_STREAM || engine->display == NULL)
		return 0;
	ULONG format = display_choose_format(engine->display, stream->Codec);
	if (format == VCF_Unknown)
	{
		engine->error_cause = VCERR_NOBACKEND; /* no decoder writes a format the place shows */
		return ENGINE_ERR_VIDEO;
	}

	BOOL has_rate = stream->FrameRate.Num > 0 && stream->FrameRate.Den > 0;
	BOOL has_extradata = stream->ExtradataSize != 0;
	BOOL overlay = engine->overlay || display_on_plane(engine->display);
	struct TagItem tags[] = {
	    {VCA_Codec, stream->Codec},
	    {VCA_Kind, VCK_Decoder},
	    {VCA_CodecTag, stream->Tag},
	    {VCA_OutputFormat, format},
	    /* the overlay shows the decoder's own frames: it keeps some for that, and gives them from the start
	       when that is where the film opens */
	    {tag_if(overlay, VCA_UnconvertedCount), DISPLAY_OVERLAY_FRAMES},
	    {VCA_Unconverted, (ULONG)display_on_plane(engine->display)},
	    {VCA_SigTask, (ULONG)FindTask(NULL)},
	    {VCA_SigMask, 1UL << engine->video_signal},
	    {VCA_Framed, TRUE},
	    {VCA_InputCount, INPUT_PACKETS},
	    {tag_if(stream->Width != 0, VCA_Width), stream->Width}, /* the container's word on the size: MS-MPEG4 carries none */
	    {tag_if(stream->Height != 0, VCA_Height), stream->Height},
	    {tag_if(has_extradata, VCA_Extradata), (ULONG)stream->Extradata},
	    {tag_if(has_extradata, VCA_ExtradataSize), stream->ExtradataSize},
	    {tag_if(has_rate, VCA_FrameRateNum), (ULONG)stream->FrameRate.Num},
	    {tag_if(has_rate, VCA_FrameRateDen), (ULONG)stream->FrameRate.Den},
	    {tag_if(stream->ColorSpace != VCCS_Unknown, VCA_ColorSpace), stream->ColorSpace},
	    {VCA_BackendName, (ULONG)engine->video_backend},
	    {VCA_ConverterName, (ULONG)engine->video_converter},
	    {VCA_ErrorPtr, (ULONG)&engine->error_cause},
	    {TAG_DONE, 0},
	};
	engine->video_decoder = VC_OpenSessionTagList(tags);
	skip_reset(&engine->skip, clock_wall());
	engine->skip_applied = SKIP_DECODE_ALL;
	engine->video_step = frame_step(stream);
	return engine->video_decoder != NULL ? 0 : ENGINE_ERR_VIDEO;
}

/**
 * video_close() - Close the decoder.
 * @engine: the engine; without a decoder nothing happens
 *
 * The session's packets and frames go with it.
 */
void video_close(struct engine *engine)
{
	display_detach(engine->display);
	if (engine->video_decoder != NULL)
		VC_CloseSession(engine->video_decoder);
	engine->video_decoder = NULL;
	engine->free_packet_count = 0;
	engine->head_sent_bytes = 0;
	engine->video_end_sent = FALSE;
	engine->video_done = FALSE;
	engine->decoder_sized = FALSE;
	engine->jumping = FALSE;
	memset(&engine->video_shape, 0, sizeof(engine->video_shape));
	pictures_reset(engine);
}

/**
 * video_attach() - Have the decoder make its pictures for the display.
 * @engine: the engine, the stream's shape known
 *
 * The pictures waiting are released first: the decoder gets new frames,
 * and what the subtitles wrote into the old ones is forgotten; on the
 * overlay they write into the layer over the pictures from here on.  Without a
 * display the decoder goes on at the stream's own size and its pictures are
 * passed over.  A full screen or an overlay the decoder does not take is the
 * front's to leave (engine->place_refusal); its pictures are passed over
 * meanwhile, and they come again in the place the front names next.  A
 * window's box it cannot write into stops the video.
 */
void video_attach(struct engine *engine)
{
	if (engine->display == NULL)
		return;
	pictures_release(engine);
	engine->decoder_sized = display_attach(engine->display, engine->video_decoder, engine->video_stream.Codec,
	                                       &engine->video_shape, &engine->aspect, &engine->place_refusal);
	subtitles_frames_new(engine->subtitles, display_on_plane(engine->display));
	if (!engine->decoder_sized && engine->place_refusal.reason == REFUSAL_NONE)
		video_fail(engine, 0);
}

/**
 * video_move() - Put the pictures at another place the display reaches without the decoder being told.
 * @engine: the engine
 * @place:  the place, NULL for nowhere
 *
 * That is an overlay whose rows the front takes for its controls or gives
 * back, or whose window moved: the display puts its planes there, and the
 * picture on them stays (display_move()).  Why the place before was
 * refused is forgotten then.
 *
 * Return: TRUE when the pictures are there; FALSE for any other place, which is video_place()'s.
 */
BOOL video_move(struct engine *engine, const struct display_place *place)
{
	if (!display_move(engine->display, place))
		return FALSE;
	engine->place_refusal = (struct display_refusal){.reason = REFUSAL_NONE};
	return TRUE;
}

/**
 * video_place() - Show the pictures in another place: the display there is opened, and the decoder attached to it.
 * @engine: the engine
 * @place:  the place, NULL for nowhere
 *
 * Why the place before was refused is forgotten.
 */
void video_place(struct engine *engine, const struct display_place *place)
{
	engine->place_refusal = (struct display_refusal){.reason = REFUSAL_NONE};
	if (engine->video_decoder != NULL)
		pictures_release(engine);
	display_detach(engine->display);
	display_close(engine->display);
	engine->display = display_open(place, FindTask(NULL), 1UL << engine->video_signal, &engine->place_refusal);
	engine->decoder_sized = FALSE;
	video_calm(engine);
	if (engine->video_decoder != NULL && engine->video_shape.Crop.Width != 0)
		video_attach(engine);
}

/**
 * event_take() - Act on something the decoder says.
 * @engine: the engine
 * @event:  the event
 */
static void event_take(struct engine *engine, const struct VCEvent *event)
{
	if (event->Event == VCEV_StreamInfo)
	{
		engine->video_shape = event->Stream;
		if (engine->video_stream.Par.Num > 0 && engine->video_stream.Par.Den > 0)
			engine->video_shape.Par = engine->video_stream.Par; /* the file's word on the shape counts before the stream's */
		video_attach(engine);
	}
	else if (event->Event == VCEV_EndOfStream)
	{
		engine->video_done = TRUE;
		pictures_ended(engine);
	}
	else if (event->Event == VCEV_Error)
	{
		video_fail(engine, event->Status);
		engine->video_done = TRUE;
	}
}

/**
 * item_take() - Take one thing the decoder hands out.
 * @engine: the engine
 * @item:   what VC_Poll() filled
 *
 * An empty input packet is kept to be filled, a picture joins those waiting
 * for their time (engine_pictures.c).
 */
static void item_take(struct engine *engine, const struct VCItem *item)
{
	if (item->Type == VCIT_PacketReturned && engine->free_packet_count < FREE_PACKETS)
	{
		engine->free_packets[engine->free_packet_count++] = item->u.Packet;
	}
	else if (item->Type == VCIT_Frame)
	{
		skip_picture_received(&engine->skip);
		pictures_add(engine, item->u.Frame);
	}
	else if (item->Type == VCIT_Event)
	{
		event_take(engine, &item->u.Event);
	}
}

/**
 * end_send() - Tell the decoder the stream is over.
 * @engine: the engine, an empty input packet in hand
 */
static void end_send(struct engine *engine)
{
	struct VCPacket *packet = engine->free_packets[--engine->free_packet_count];
	packet->Length = 0;
	packet->Pts = VC_TIME_UNKNOWN;
	packet->Flags = VCPF_EndOfStream;
	if (VC_SendPacket(engine->video_decoder, packet) != 0)
		engine->video_done = TRUE; /* no end mark will come back */
	engine->video_end_sent = TRUE;
}

/**
 * decoding_wanted() - The level of decoding the decoder is to be at now (skip.h).
 * @engine: the engine, its decoder open
 *
 * The skip ladder's, but while a move to a time passes the pictures before it
 * over.  No one sees those, so the B-pictures among them are left out, as no
 * other picture is decoded from them; from MOVE_WHOLE_BEFORE before the time
 * every picture is decoded again, whatever the ladder leaves out, so that the
 * picture of the time itself is there to be shown.
 *
 * Return: the level.
 */
static enum skip_decode decoding_wanted(const struct engine *engine)
{
	if (engine->move_target == VC_TIME_UNKNOWN || engine->first_shown)
		return skip_decoding(&engine->skip);
	return engine->move_skipping ? SKIP_DECODE_REFERENCE : SKIP_DECODE_ALL;
}

/**
 * decoding_apply() - Tell the decoder the level of decoding wanted, when it changed.
 * @engine: the engine, its decoder open
 *
 * The decoder reads it as it decodes each picture, so a change reaches the
 * packets it holds, too.
 */
static void decoding_apply(struct engine *engine)
{
	enum skip_decode level = decoding_wanted(engine);
	if (level != engine->skip_applied)
	{
		VC_SetAttrsTags(engine->video_decoder, VCA_Skip, (ULONG)level, TAG_DONE);
		engine->skip_applied = level;
	}
}

/**
 * move_follow() - Before a packet goes to the decoder: whether a move to a time still leaves its B-pictures out.
 * @engine: the engine, its decoder open
 * @from:   the packet
 *
 * The B-pictures stop being left out at the first packet within
 * MOVE_WHOLE_BEFORE of the time, or without a time, and are not left out
 * again until the next move.
 */
static void move_follow(struct engine *engine, const struct DMXPacket *from)
{
	if (!engine->move_skipping)
		return;
	if (from->Pts == VC_TIME_UNKNOWN || from->Pts >= engine->move_target - MOVE_WHOLE_BEFORE)
		engine->move_skipping = FALSE;
	decoding_apply(engine);
}

/**
 * piece_send() - Send the next piece of the queue's first packet to the decoder.
 * @engine: the engine, an empty input packet in hand
 * @from:   the queue's first packet
 *
 * When its last byte is sent the packet leaves the queue, handed back to the reader.
 * A refusal ends the video (packet_left_out()).
 */
static void piece_send(struct engine *engine, const struct DMXPacket *from)
{
	struct VCPacket *packet = engine->free_packets[--engine->free_packet_count];
	ULONG left = from->Length - engine->head_sent_bytes;
	ULONG piece = left < packet->Capacity ? left : packet->Capacity;

	if (engine->head_sent_bytes == 0)
	{
		skip_picture_sent(&engine->skip, (from->Flags & DMXPF_KeyFrame) != 0, from->Pts);
		move_follow(engine, from);
	}
	memcpy(packet->Data, (const UBYTE *)from->Data + engine->head_sent_bytes, piece);
	packet->Length = piece;
	packet->Pts = from->Pts;
	packet->Flags = (engine->head_sent_bytes == 0 ? VCPF_FrameStart : 0) | (piece == left ? VCPF_FrameEnd : 0) |
	                ((from->Flags & DMXPF_KeyFrame) != 0 ? VCPF_KeyFrame : 0);
	LONG refusal = VC_SendPacket(engine->video_decoder, packet);
	if (refusal != 0)
	{
		video_fail(engine, refusal);
		engine->video_done = TRUE;
		engine->head_sent_bytes = 0;
		engine->free_packet_count++; /* a packet refused stays the engine's */
		return;
	}
	engine->head_sent_bytes += piece;
	if (piece == left)
	{
		reader_take(engine, &engine->video_queue);
		engine->head_sent_bytes = 0;
	}
}

/**
 * packet_left_out() - Whether the queue's first packet goes back to the reader without being decoded.
 * @engine: the engine, the decoder not yet told the film's end
 * @from:   the packet
 *
 * A jump leaves out everything before the first key frame whose time is still
 * to come, which ends it.  From a key frame whose time has passed, the decoder
 * would be late again at once.
 *
 * A decoder that has failed (video_done before the film's end) takes nothing
 * more.  Its packets still leave the queue once their time has passed: if they
 * stayed, the queue would fill up, the reader would stop, and the sound would
 * stop with it.
 *
 * Return: TRUE to leave it out.
 */
static BOOL packet_left_out(struct engine *engine, const struct DMXPacket *from)
{
	if (!engine->jumping && !engine->video_done)
		return FALSE;
	VCTime now = clock_now(&engine->clock);
	if (engine->video_done)
		return from->Pts == VC_TIME_UNKNOWN || from->Pts < now;
	if ((from->Flags & DMXPF_KeyFrame) != 0 && (from->Pts == VC_TIME_UNKNOWN || from->Pts >= now))
		engine->jumping = FALSE;
	return engine->jumping;
}

/**
 * video_feed() - Fill the decoder's empty input packets from the queue.
 * @engine: the engine
 *
 * With the queue empty and the file read to its end, the decoder is told so, once.
 */
static void video_feed(struct engine *engine)
{
	while (!engine->video_end_sent && (engine->free_packet_count != 0 || engine->video_done))
	{
		BOOL ended;
		const struct DMXPacket *from = reader_next(engine, &engine->video_queue, &ended);
		if (from != NULL && packet_left_out(engine, from))
			reader_take(engine, &engine->video_queue);
		else if (engine->video_done)
			break;
		else if (from != NULL)
			piece_send(engine, from);
		else if (ended)
			end_send(engine);
		else
			break;
	}
}

/**
 * video_jump() - Begin a jump (skip.h): drop what the decoder holds, and have video_feed() go on at a key frame.
 * @engine: the engine, its decoder open
 *
 * The pictures waiting are late, too, and are dropped.  The last one shown
 * stands until the key frame's time.  When the decoder has been told that the
 * film is over, no key frame follows, and there is no jump.
 */
static void video_jump(struct engine *engine)
{
	if (engine->video_end_sent)
		return;
	if (engine->head_sent_bytes != 0) /* the decoder drops the part of the packet it has: the rest is of no use */
	{
		reader_take(engine, &engine->video_queue);
		engine->head_sent_bytes = 0;
	}
	pictures_release(engine);
	VC_Flush(engine->video_decoder);
	engine->jumping = TRUE;
	Signal(FindTask(NULL), 1UL << engine->video_signal); /* another pass, to feed the decoder from the key frame on */
}

/**
 * skip_follow() - Let the skip ladder take a step back if it is time, and do what it asks for now.
 * @engine: the engine, its decoder open
 *
 * While the clock stands (a pause, a film by URL that buffers, sound that has
 * not started), no picture can be late.  That does not show that the decoder is
 * fast enough again, so the ladder is left alone until the clock runs.
 */
static void skip_follow(struct engine *engine)
{
	if (engine->clock.running)
		skip_tick(&engine->skip, clock_wall());
	else
		video_calm(engine);
	decoding_apply(engine);
	if (skip_jump_take(&engine->skip))
		video_jump(engine);
}

/**
 * place_refusal_follow() - Take up the reason an overlay stopped taking pictures, and tell the front at once.
 * @engine: the engine
 *
 * An overlay can refuse after it was attached: the first picture's frame
 * says whether the display can read it, and a window's box can be covered
 * at any time.  The front then names another place, and the pictures wait
 * for it.
 */
static void place_refusal_follow(struct engine *engine)
{
	BOOL accepted = engine->place_refusal.reason == REFUSAL_NONE;
	display_refusal_copy(engine->display, &engine->place_refusal);
	if (accepted && engine->place_refusal.reason != REFUSAL_NONE)
		Signal(engine->setup.listener, engine->setup.signal);
}

/**
 * video_pump() - One pass of the video decoder: take what it hands out, feed it, show what is due.
 * @engine: the engine
 */
void video_pump(struct engine *engine)
{
	if (engine->video_decoder == NULL)
		return;
	struct VCItem item;
	ULONG taken = 0;
	while (taken < ITEMS_A_PASS && VC_Poll(engine->video_decoder, &item))
	{
		item_take(engine, &item);
		taken++;
	}
	if (taken == ITEMS_A_PASS)
		Signal(FindTask(NULL), 1UL << engine->video_signal); /* more may wait: another pass, after the commands */
	video_feed(engine);
	pictures_show(engine);
	skip_follow(engine);
	VCTime again = display_poll(engine->display);
	place_refusal_follow(engine);
	if (again > 0)
		engine_wake_in(engine, again);
}

/**
 * video_flush() - Drop what the decoder holds, for a seek.
 * @engine: the engine
 */
void video_flush(struct engine *engine)
{
	if (engine->video_decoder == NULL)
		return;
	pictures_moved(engine);
	VC_Flush(engine->video_decoder);
	engine->head_sent_bytes = 0;
	engine->video_end_sent = FALSE;
	engine->video_done = FALSE;
	engine->jumping = FALSE;
	skip_moved(&engine->skip, clock_wall());
}
