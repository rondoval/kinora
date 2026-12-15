/* SPDX-License-Identifier: LGPL-2.1-or-later */
/*
 * codec_decoder.c - FFmpeg's part of a session (docs/architecture.md, section 14.1): its decoder
 * opened and closed, the client's packets put together to pictures and decoded, the pictures
 * handed out.
 *
 * A framed session's packet is a picture or a piece of one; an unframed one's is any cut of the
 * stream, which FFmpeg's parser finds the pictures in.  Either way a picture is copied once, into
 * FFmpeg's packet (session->picture), whole or put together from its pieces there.
 *
 * Every function here is called between FFMPEG_ENTER() and ffmpeg_leave() (amiga_library.h): with
 * FFmpeg's lock held, and left for good when FFmpeg calls exit().
 */
#include <string.h>

#include <proto/exec.h>

#include "codec_private.h"
#include "decoder_alloc.h"

/* ---- the open and the close ------------------------------------------------------------- */

/**
 * ffmpeg_tag() - A FourCC as FFmpeg keeps one: the first character in the low byte.
 * @tag: VC_FOURCC(), the first character in the top byte
 *
 * Return: FFmpeg's codec_tag.
 */
static unsigned int ffmpeg_tag(ULONG tag)
{
	return (unsigned int)(((tag >> 24) & 0xffu) | ((tag >> 8) & 0xff00u) | ((tag << 8) & 0xff0000u) | ((tag << 24) & 0xff000000u));
}

/**
 * decoder_make() - Open FFmpeg's decoder for a session, and its parser where one is needed.
 * @session: the session; FFmpeg's lock held
 * @params:  its parameters
 *
 * The container's FourCC goes to FFmpeg as the codec tag, which picks bug workarounds and the
 * IDCT (Xvid's for XVID); its size goes as the picture's, which MS-MPEG4 streams do not carry.
 *
 * Return: 0, VCERR_NOMEM or VCERR_UNSUPPORTED; decoder_free() frees what was made.
 */
LONG decoder_make(struct session *session, const struct VCSessionParams *params)
{
	const AVCodec *codec = table_decoder(params->Codec, params->CodecTag);
	if (codec == NULL)
		return VCERR_UNSUPPORTED;
	AVCodecContext *decoder = decoder_alloc(codec, params->Extradata, params->ExtradataSize);
	session->decoder = decoder;
	session->picture = av_packet_alloc();
	session->decoded = av_frame_alloc();
	if (decoder == NULL || session->picture == NULL || session->decoded == NULL)
		return VCERR_NOMEM;
	decoder->opaque = session;
	decoder->get_buffer2 = frames_get_buffer;
	decoder->thread_count = 1;
	decoder->codec_tag = ffmpeg_tag(params->CodecTag);
	decoder->width = (int)params->Width;
	decoder->height = (int)params->Height;
	if (avcodec_open2(decoder, codec, NULL) != 0)
		return VCERR_UNSUPPORTED;
	if (!params->Framed && table_parsed(params->Codec))
	{
		session->parser = av_parser_init((int)codec->id);
		if (session->parser == NULL)
			return VCERR_NOMEM;
	}
	return 0;
}

/**
 * decoder_free() - Close FFmpeg's decoder and its parser.
 * @session: the session; FFmpeg's lock held
 *
 * Every reference FFmpeg holds to a frame goes, so the frames are FFmpeg's no more.
 */
void decoder_free(struct session *session)
{
	if (session->parser != NULL)
		av_parser_close(session->parser);
	session->parser = NULL;
	av_frame_free(&session->decoded);
	av_packet_free(&session->picture);
	avcodec_free_context(&session->decoder);
}

/* ---- packets in, pictures out ------------------------------------------------------------ */

/**
 * skip_discard() - FFmpeg's skip_frame for a VCSK_*.
 * @skip: VCSK_*
 *
 * Return: the AVDISCARD_*.
 */
static enum AVDiscard skip_discard(ULONG skip)
{
	switch (skip)
	{
	case VCSK_NonReference:
		return AVDISCARD_NONREF;
	case VCSK_NonKey:
		return AVDISCARD_NONKEY;
	default:
		return AVDISCARD_DEFAULT;
	}
}

/**
 * pictures_take() - Hand out every picture the decoder has ready.
 * @session: the session; FFmpeg's lock held
 */
static void pictures_take(struct session *session)
{
	while (avcodec_receive_frame(session->decoder, session->decoded) == 0)
	{
		frames_hand_out(session, session->decoded);
		av_frame_unref(session->decoded);
	}
}

/**
 * picture_send() - Send the picture built in session->picture to the decoder, or the end to drain it, and hand out what comes.
 * @session: the session; FFmpeg's lock held
 * @drain:   send the end instead: the decoder gives the pictures it still holds
 *
 * What the session may skip is set in the decoder first, read without the session's lock:
 * a ULONG is read whole, and a change taken a picture early or late makes no difference.  A
 * picture FFmpeg cannot decode is counted (it conceals and goes on); the process is the
 * count's only writer.  One whose wait for a frame a flush or a close ended is not
 * (AVERROR_EXIT, frames_get_buffer()).  session->picture is empty afterwards.
 */
static void picture_send(struct session *session, BOOL drain)
{
	session->decoder->skip_frame = skip_discard(session->skip);
	int code = avcodec_send_packet(session->decoder, drain ? NULL : session->picture);
	av_packet_unref(session->picture);
	if (code != 0 && code != AVERROR_EXIT)
		session->counts.damaged++;
	pictures_take(session);
}

/**
 * picture_finish() - Send the picture built so far; one without bytes is dropped.
 * @session: the session; FFmpeg's lock held
 *
 * A packet of no bytes is no picture, and FFmpeg would take it for the end.
 */
static void picture_finish(struct session *session)
{
	if (session->picture->size > 0)
		picture_send(session, FALSE);
	av_packet_unref(session->picture);
}

/**
 * stream_end() - The end mark: the last pictures out, VCEV_EndOfStream, and the decoder ready for a stream again.
 * @session: the session; FFmpeg's lock held
 */
static void stream_end(struct session *session)
{
	picture_send(session, TRUE);
	avcodec_flush_buffers(session->decoder);
	ObtainSemaphore(&session->lock);
	if (!session->flush_pending)
		items_event(session, VCEV_EndOfStream, 0, NULL);
	ReleaseSemaphore(&session->lock);
}

/**
 * time_of() - A packet's time as FFmpeg's.
 * @time: VCTime
 *
 * Return: microseconds, AV_NOPTS_VALUE for VC_TIME_UNKNOWN.
 */
static int64_t time_of(VCTime time)
{
	return time == VC_TIME_UNKNOWN ? AV_NOPTS_VALUE : (int64_t)time;
}

/**
 * picture_add() - Put bytes behind the picture being built in session->picture, starting it when none is.
 * @session: the session; FFmpeg's lock held
 * @data:    the bytes
 * @length:  how many
 * @pts:     the picture's time, FFmpeg's, taken when this starts it
 *
 * The packet keeps FFmpeg's padding zeroed behind the bytes, which its decoders read into.
 *
 * Return: TRUE, FALSE without memory.
 */
static BOOL picture_add(struct session *session, const UBYTE *data, ULONG length, int64_t pts)
{
	AVPacket *picture = session->picture;
	int at = picture->size;
	if (picture->buf == NULL)
	{
		if (av_new_packet(picture, (int)length) != 0)
			return FALSE;
		picture->pts = pts;
	}
	else if (av_grow_packet(picture, (int)length) != 0)
		return FALSE;
	memcpy(picture->data + at, data, length);
	return TRUE;
}

/**
 * framed_take() - Take a framed session's packet: a picture, or a piece of one.
 * @session: the session; FFmpeg's lock held
 * @packet:  the packet
 *
 * VCPF_FrameStart marks a picture's first bytes and VCPF_FrameEnd its last: a start ends a
 * picture left unfinished, a piece marked neither continues the one being built, and with
 * none being built it is a whole picture, as one marked both is.  The picture's time is its
 * first piece's.
 *
 * Return: TRUE, FALSE without memory.
 */
static BOOL framed_take(struct session *session, const struct VCPacket *packet)
{
	BOOL starts = (packet->Flags & VCPF_FrameStart) != 0, ends = (packet->Flags & VCPF_FrameEnd) != 0;
	if (starts)
		picture_finish(session);
	BOOL more = !ends && (starts || session->picture->buf != NULL); /* more pieces of this picture come */
	if (!picture_add(session, packet->Data, packet->Length, time_of(packet->Pts)))
		return FALSE;
	if (!more)
		picture_finish(session);
	return TRUE;
}

/**
 * parsed_take() - Take an unframed session's packet, any cut of the stream, through FFmpeg's parser.
 * @session: the session; FFmpeg's lock held
 * @packet:  the packet, read in place: FFmpeg's padding behind its bytes is zeroed first (the
 *           session's packets have room for it); with VCPF_EndOfStream the parser gives what
 *           it still holds as well
 *
 * Return: TRUE, FALSE without memory.
 */
static BOOL parsed_take(struct session *session, struct VCPacket *packet)
{
	const UBYTE *data = packet->Data;
	int left = (int)packet->Length;
	BOOL end = (packet->Flags & VCPF_EndOfStream) != 0;
	memset((UBYTE *)packet->Data + packet->Length, 0, AV_INPUT_BUFFER_PADDING_SIZE);
	while (left > 0 || end)
	{
		uint8_t *picture = NULL;
		int size = 0;
		int used = av_parser_parse2(session->parser, session->decoder, &picture, &size, data, left, time_of(packet->Pts),
		                            AV_NOPTS_VALUE, 0);
		if (size > 0)
		{
			if (!picture_add(session, picture, (ULONG)size, session->parser->pts))
				return FALSE;
			picture_finish(session);
		}
		if (used <= 0 && size <= 0)
			break; /* nothing more comes of what is left */
		data += used;
		left -= used;
	}
	return TRUE;
}

/**
 * decoder_take() - Decode what a packet completes, and the stream's end with it.
 * @session: the session; FFmpeg's lock held
 * @packet:  the packet; its bytes are no longer needed afterwards
 *
 * Return: TRUE, FALSE without memory.
 */
BOOL decoder_take(struct session *session, struct VCPacket *packet)
{
	BOOL ok = session->parser != NULL ? parsed_take(session, packet) : framed_take(session, packet);
	if (ok && (packet->Flags & VCPF_EndOfStream) != 0)
	{
		picture_finish(session); /* a picture left unfinished */
		stream_end(session);
	}
	return ok;
}

/**
 * decoder_flush() - Forget the stream so far: FFmpeg's decoder and parser flushed, the picture being built dropped.
 * @session: the session; FFmpeg's lock held
 *
 * Return: TRUE, FALSE without memory.
 */
BOOL decoder_flush(struct session *session)
{
	avcodec_flush_buffers(session->decoder);
	av_packet_unref(session->picture);
	if (session->parser == NULL)
		return TRUE;
	av_parser_close(session->parser);
	session->parser = av_parser_init((int)session->decoder->codec_id);
	return session->parser != NULL;
}
