/* SPDX-License-Identifier: LGPL-2.1-or-later */
/*
 * codec_session.c - a session: FFmpeg's decoder opened and closed, packets
 * into it and frames out, each through the converter (codec_convert.c) and
 * with its time.
 *
 * AC-3, E-AC-3, DTS and TrueHD decoders are asked to mix down themselves,
 * with the levels their streams carry; the converter mixes only what they
 * leave.  A DTS stream mixed down is decoded from its core alone: the
 * extensions (lossless, extra channels, 96 kHz) are what costs, a lossless
 * one about a quarter of a PiStorm's 68k, and a mix down keeps next to
 * nothing of them.
 */
#include <string.h>

#include <libavutil/channel_layout.h>
#include <libavutil/mem.h>
#include <libavutil/opt.h>

#include "codec_private.h"
#include "decoder_alloc.h"
#include "time_units.h"

/**
 * error_of() - What FFmpeg's decoder answered as an ACERR_*.
 * @code: FFmpeg's: 0, or negative
 *
 * Return: 0 or the ACERR_*.
 */
static LONG error_of(int code)
{
	switch (code)
	{
	case 0:
		return 0;
	case AVERROR(EAGAIN):
		return ACERR_AGAIN;
	case AVERROR_EOF:
		return ACERR_END;
	case AVERROR(ENOMEM):
		return ACERR_NOMEM;
	default:
		return ACERR_DATA;
	}
}

/**
 * decoder_open() - Make and open FFmpeg's decoder for a session.
 * @session: the session, its output_channels set
 * @codec:   FFmpeg's decoder
 * @params:  the session's parameters
 *
 * Return: 0, ACERR_NOMEM or ACERR_UNSUPPORTED.
 */
static LONG decoder_open(struct session *session, const AVCodec *codec, const struct ACSessionParams *params)
{
	AVCodecContext *decoder = decoder_alloc(codec, params->Extradata, params->ExtradataSize);
	session->decoder = decoder;
	if (decoder == NULL)
		return ACERR_NOMEM;

	decoder->sample_rate = (int)params->SampleRate;
	decoder->bits_per_coded_sample = (int)params->Bits;
	if (AC_HAS_FIELD(params->Size, struct ACSessionParams, BlockAlign))
		decoder->block_align = (int)params->BlockAlign; /* ADPCM's blocks: a packet may hold several */
	if (params->Channels != 0)
		av_channel_layout_default(&decoder->ch_layout, (int)params->Channels);
	if (session->output_channels != 0 && decoder->priv_data != NULL)
	{
		/* a decoder without an option says so, and goes on without it: the converter mixes instead */
		AVChannelLayout wanted;
		av_channel_layout_default(&wanted, (int)session->output_channels);
		av_opt_set_chlayout(decoder->priv_data, "downmix", &wanted, 0);
		av_opt_set_int(decoder->priv_data, "core_only", 1, 0);         /* DTS's */
		av_opt_set_int(decoder->priv_data, "normalize_downmix", 0, 0); /* AC-3's and E-AC-3's, from patch 0002 */
	}
	return avcodec_open2(decoder, codec, NULL) == 0 ? 0 : ACERR_UNSUPPORTED;
}

/**
 * session_open() - Open a decoder.
 * @params: the session's parameters
 * @error:  gets the ACERR_* of a refusal
 *
 * Return: the session, NULL when refused.
 */
struct session *session_open(const struct ACSessionParams *params, LONG *error)
{
	const AVCodec *codec = table_decoder(params);
	if (codec == NULL)
	{
		*error = ACERR_UNSUPPORTED;
		return NULL;
	}
	struct session *session = av_mallocz(sizeof(*session));
	if (session == NULL)
	{
		*error = ACERR_NOMEM;
		return NULL;
	}
	session->output_format = params->OutputFormat;
	session->output_channels = params->OutputChannels;
	session->stream_channels = params->Channels;
	session->next_time = AV_NOPTS_VALUE;
	session->input.format = AV_SAMPLE_FMT_NONE;
	session->packet = av_packet_alloc();
	session->frame = av_frame_alloc();

	*error = session->packet != NULL && session->frame != NULL ? decoder_open(session, codec, params) : ACERR_NOMEM;
	if (*error != 0)
	{
		session_close(session);
		return NULL;
	}
	return session;
}

/**
 * session_close() - Close a decoder and free everything of it.
 * @session: the session, whole or half made
 */
void session_close(struct session *session)
{
	converter_free(session);
	av_frame_free(&session->frame);
	av_packet_free(&session->packet);
	avcodec_free_context(&session->decoder);
	av_free(session);
}

/**
 * session_send() - Give the decoder a packet.
 * @session: the session
 * @packet:  the packet; a Length of 0 is the stream's end
 *
 * The bytes are copied: FFmpeg reads past a packet's end, into padding the
 * caller's memory need not have.
 *
 * Return: 0, ACERR_AGAIN, ACERR_END after the end was sent, ACERR_NOMEM or ACERR_DATA.
 */
LONG session_send(struct session *session, const struct ACPacket *packet)
{
	if (packet->Length == 0)
		return error_of(avcodec_send_packet(session->decoder, NULL));
	if (av_new_packet(session->packet, (int)packet->Length) != 0)
		return ACERR_NOMEM;
	memcpy(session->packet->data, packet->Data, packet->Length);
	session->packet->pts = packet->Pts == VC_TIME_UNKNOWN ? AV_NOPTS_VALUE : packet->Pts;
	int code = avcodec_send_packet(session->decoder, session->packet);
	av_packet_unref(session->packet);
	return error_of(code);
}

/**
 * frame_time() - The time of the decoded frame's first sample, and where the next begins.
 * @session: the session
 *
 * A frame without a time continues from the one before.
 *
 * Return: the time, VC_TIME_UNKNOWN when none is known yet.
 */
static VCTime frame_time(struct session *session)
{
	const AVFrame *frame = session->frame;
	int64_t time = frame->pts != AV_NOPTS_VALUE ? frame->pts : session->next_time;
	if (time == AV_NOPTS_VALUE || frame->sample_rate <= 0)
		return VC_TIME_UNKNOWN;
	session->next_time = time + (int64_t)frame->nb_samples * MICROSECONDS_PER_SECOND / frame->sample_rate;
	return time;
}

/**
 * session_receive() - Take the next decoded samples.
 * @session: the session
 * @frame:   the caller's structure, whole
 *
 * Return: 0, ACERR_AGAIN, ACERR_END, ACERR_DATA, ACERR_NOMEM, ACERR_UNSUPPORTED or ACERR_INTERNAL.
 */
LONG session_receive(struct session *session, struct ACFrame *frame)
{
	int code = avcodec_receive_frame(session->decoder, session->frame);
	if (code != 0)
		return error_of(code);

	LONG error = frame_convert(session, frame);
	if (error == 0)
	{
		frame->SampleRate = (ULONG)session->frame->sample_rate;
		frame->Pts = frame_time(session);
	}
	av_frame_unref(session->frame);
	return error;
}

/**
 * session_flush() - Drop what the decoder holds.
 * @session: the session
 *
 * Return: 0.
 */
LONG session_flush(struct session *session)
{
	avcodec_flush_buffers(session->decoder);
	session->next_time = AV_NOPTS_VALUE;
	return 0;
}
