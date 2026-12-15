/* SPDX-License-Identifier: LGPL-2.1-or-later */
/*
 * decoder_alloc.h - an FFmpeg decoder for a session of one of the codec libraries (decoder_alloc.c).
 */
#ifndef KINORA_FFMPEG_DECODER_ALLOC_H
#define KINORA_FFMPEG_DECODER_ALLOC_H

#include <exec/types.h>
#include <libavcodec/avcodec.h>

AVCodecContext *decoder_alloc(const AVCodec *codec, const void *extradata, ULONG extradata_size);

#endif /* KINORA_FFMPEG_DECODER_ALLOC_H */
