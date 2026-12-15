/* SPDX-License-Identifier: LGPL-2.1-or-later */
/*
 * codec_convert.c - a decoded frame made into the samples the client asked
 * for: FFmpeg's converter turns whatever the decoder gives (planar or not,
 * float or integer, any channel order) into interleaved float samples in the
 * WAVE order and mixes down when the client asked for fewer channels; the
 * samples are then scaled to the signed integers asked for.
 *
 * Nothing is resampled, so every frame converts to as many sample frames as
 * it has.
 *
 * A mix down keeps its sources' levels.  FFmpeg scales its mixes so that
 * the loudest moment cannot pass full scale, which puts dialogue in a 5.1
 * film 10.7 dB down; the AC-3 decoders are told not to (Kinora's FFmpeg
 * patch 0002) and the converter is never let to.  What then passes full
 * scale is bent back below it (sample_limit()).
 */
#include <libavutil/channel_layout.h>
#include <libavutil/mem.h>
#include <libavutil/opt.h>

#include "codec_private.h"

#define NAMED_CHANNELS 0x7ffu      /* the channels libraries/audiocodec.h has ACCH_* bits for */
#define REMATRIX_UNBOUNDED 1000.0  /* the converter's rematrix_maxval at its largest: a mix it makes is never scaled down */
#define LIMIT_KNEE 0.75f           /* of full scale: a mixed sample up to this far from silence passes as it is */
#define S16_SCALE 32768.0f         /* full scale in 16-bit samples */
#define S16_MOST 32767
#define S16_LEAST (-32768)
#define S32_SCALE 2147483648.0f    /* and in 32-bit ones */
#define S32_MOST 0x7fffffffL
#define S32_LEAST (-0x7fffffffL - 1)
#define ROUNDING 0.5f

/**
 * layout_named() - Whether a channel layout is one this API can name as it is.
 * @layout: the layout
 *
 * Return: TRUE for channels in FFmpeg's native order that all have an ACCH_* bit.
 */
static BOOL layout_named(const AVChannelLayout *layout)
{
	return layout->order == AV_CHANNEL_ORDER_NATIVE && (layout->u.mask & ~(uint64_t)NAMED_CHANNELS) == 0;
}

/**
 * output_layout_set() - Choose the channels the converter gives for the decoder's.
 * @session: the session, its input layout set
 *
 * The decoder's own when the client takes that many and they can be named;
 * else the usual layout of the number wanted.
 */
static void output_layout_set(struct session *session)
{
	ULONG decoded = (ULONG)session->input.layout.nb_channels;
	ULONG wanted = session->output_channels != 0 && session->output_channels < decoded ? session->output_channels : decoded;

	av_channel_layout_uninit(&session->output_layout);
	if (wanted == decoded && layout_named(&session->input.layout))
		av_channel_layout_copy(&session->output_layout, &session->input.layout);
	else
		av_channel_layout_default(&session->output_layout, (int)wanted);
}

/**
 * converter_current() - Whether the converter is set up for a frame's samples.
 * @session: the session
 * @frame:   the decoded frame
 *
 * Return: TRUE if it is.
 */
static BOOL converter_current(const struct session *session, const AVFrame *frame)
{
	return session->converter != NULL && session->input.format == frame->format && session->input.rate == frame->sample_rate &&
	       av_channel_layout_compare(&session->input.layout, &frame->ch_layout) == 0;
}

/**
 * converter_make() - Set the converter up for a frame's samples.
 * @session: the session
 * @frame:   the decoded frame
 *
 * A decoder that names no order for its channels gets the usual layout of
 * their number.
 *
 * Return: 0, ACERR_NOMEM or ACERR_UNSUPPORTED.
 */
static LONG converter_make(struct session *session, const AVFrame *frame)
{
	swr_free(&session->converter);
	av_channel_layout_uninit(&session->input.layout);
	if (av_channel_layout_copy(&session->input.layout, &frame->ch_layout) != 0)
		return ACERR_NOMEM;
	session->input.format = frame->format;
	session->input.rate = frame->sample_rate;

	AVChannelLayout source = session->input.layout;
	if (source.order != AV_CHANNEL_ORDER_NATIVE)
		av_channel_layout_default(&source, source.nb_channels);
	output_layout_set(session);
	session->converter_mixes = session->output_layout.nb_channels < source.nb_channels;
	int code = swr_alloc_set_opts2(&session->converter, &session->output_layout, AV_SAMPLE_FMT_FLT, frame->sample_rate, &source,
	                               frame->format, frame->sample_rate, 0, NULL);
	if (code == 0 && session->converter_mixes)
		code = av_opt_set_double(session->converter, "rematrix_maxval", REMATRIX_UNBOUNDED, 0);
	if (code == 0)
		code = swr_init(session->converter);
	if (code != 0)
		swr_free(&session->converter);
	return code == 0 ? 0 : code == AVERROR(ENOMEM) ? ACERR_NOMEM : ACERR_UNSUPPORTED;
}

/**
 * sample_limit() - Bend a sample that passes the knee back towards full scale, never to it.
 * @sample: the sample, full scale at 1
 *
 * Beyond the knee a sample's excess over it is squeezed into what is left up
 * to full scale, by excess / (1 + excess) of that room: a sample just past
 * the knee is nearly unchanged, and one however far beyond stays short of
 * full scale.  The curve meets the straight line at the knee with the same
 * slope, so nothing clicks there.
 *
 * Return: the sample, within full scale.
 */
static float sample_limit(float sample)
{
	float size = sample < 0 ? -sample : sample;
	if (size <= LIMIT_KNEE)
		return sample;
	float room = 1.0f - LIMIT_KNEE;
	float excess = (size - LIMIT_KNEE) / room;
	float bent = LIMIT_KNEE + room * excess / (1.0f + excess);
	return sample < 0 ? -bent : bent;
}

/**
 * samples_put() - Scale float samples to the 16-bit or 32-bit ones asked for.
 * @from:   the samples, full scale at 1
 * @count:  how many
 * @format: ACF_S16 or ACF_S32
 * @limit:  they were mixed down and may pass full scale: bend them back (sample_limit()); else cut them at it
 * @to:     gets @count samples of @format
 */
static void samples_put(const float *from, ULONG count, ULONG format, BOOL limit, APTR to)
{
	for (ULONG i = 0; i < count; i++)
	{
		float sample = limit ? sample_limit(from[i]) : from[i];
		if (format == ACF_S32)
		{
			float scaled = sample * S32_SCALE;
			((LONG *)to)[i] = scaled >= S32_SCALE ? S32_MOST : scaled <= -S32_SCALE ? S32_LEAST : (LONG)scaled;
		}
		else
		{
			float scaled = sample * S16_SCALE + (sample < 0 ? -ROUNDING : ROUNDING);
			((WORD *)to)[i] = (WORD)(scaled >= S16_MOST ? S16_MOST : scaled <= S16_LEAST ? S16_LEAST : (LONG)scaled);
		}
	}
}

/**
 * frame_mixed() - Whether the decoded frame's channels were mixed down, by the decoder or by the converter.
 * @session: the session, its converter current
 *
 * Return: TRUE if they were.
 */
static BOOL frame_mixed(const struct session *session)
{
	ULONG decoded = (ULONG)session->frame->ch_layout.nb_channels;
	return session->converter_mixes || (session->stream_channels != 0 && decoded < session->stream_channels);
}

/**
 * frame_convert() - Convert the decoded frame into the session's sample buffer.
 * @session: the session
 * @answer:  gets Data, Samples, Channels, Layout and Format
 *
 * Return: 0, ACERR_NOMEM, ACERR_UNSUPPORTED or ACERR_INTERNAL.
 */
LONG frame_convert(struct session *session, struct ACFrame *answer)
{
	const AVFrame *frame = session->frame;
	LONG error = converter_current(session, frame) ? 0 : converter_make(session, frame);
	if (error != 0)
		return error;

	ULONG channels = (ULONG)session->output_layout.nb_channels;
	ULONG sample_bytes = session->output_format == ACF_S32 ? sizeof(LONG) : sizeof(WORD);
	size_t count = (size_t)frame->nb_samples * channels;

	av_fast_malloc(&session->mixed, &session->mixed_room, count * sizeof(float));
	av_fast_malloc(&session->samples, &session->samples_room, count * sample_bytes);
	if (session->mixed == NULL || session->samples == NULL)
		return ACERR_NOMEM;
	uint8_t *planes[1] = {(uint8_t *)session->mixed};
	int converted = swr_convert(session->converter, planes, frame->nb_samples, (const uint8_t **)frame->extended_data, frame->nb_samples);
	if (converted < 0)
		return ACERR_INTERNAL;
	samples_put(session->mixed, (ULONG)converted * channels, session->output_format, frame_mixed(session), session->samples);

	answer->Data = session->samples;
	answer->Samples = (ULONG)converted;
	answer->Channels = channels;
	answer->Layout = (ULONG)session->output_layout.u.mask;
	answer->Format = session->output_format;
	return 0;
}

/**
 * converter_free() - Free the converter and the sample buffers.
 * @session: the session, whole or half made
 */
void converter_free(struct session *session)
{
	swr_free(&session->converter);
	av_channel_layout_uninit(&session->input.layout);
	av_channel_layout_uninit(&session->output_layout);
	av_free(session->mixed);
	av_free(session->samples);
}
