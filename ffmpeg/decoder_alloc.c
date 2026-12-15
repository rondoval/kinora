/* SPDX-License-Identifier: LGPL-2.1-or-later */
/*
 * decoder_alloc.c - what the two codec libraries with FFmpeg's decoders, ffmpegaudio.codec and
 * ffmpegvideo.codec, do alike as they make a decoder.
 */
#include <string.h>
#include <libavutil/mem.h>

#include "decoder_alloc.h"
#include "time_units.h"

/**
 * decoder_alloc() - Allocate FFmpeg's decoder for a codec, its times in microseconds.
 * @codec:          FFmpeg's decoder
 * @extradata:      the codec's configuration, as the container has it; the decoder gets its own copy.  NULL for none
 * @extradata_size: its bytes, 0 for none
 *
 * Return: the decoder, not yet open, for avcodec_free_context(); NULL without memory.
 */
AVCodecContext *decoder_alloc(const AVCodec *codec, const void *extradata, ULONG extradata_size)
{
	AVCodecContext *decoder = avcodec_alloc_context3(codec);
	if (decoder == NULL)
		return NULL;
	decoder->pkt_timebase = (AVRational){1, MICROSECONDS_PER_SECOND};
	if (extradata == NULL || extradata_size == 0)
		return decoder;
	decoder->extradata = av_mallocz(extradata_size + AV_INPUT_BUFFER_PADDING_SIZE); /* FFmpeg reads a little past the end */
	if (decoder->extradata == NULL)
	{
		avcodec_free_context(&decoder);
		return NULL;
	}
	memcpy(decoder->extradata, extradata, extradata_size);
	decoder->extradata_size = (int)extradata_size;
	return decoder;
}
