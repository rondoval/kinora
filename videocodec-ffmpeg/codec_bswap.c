/* SPDX-License-Identifier: LGPL-2.1-or-later */
/*
 * codec_bswap.c - ff_bswapdsp_init(), which FFmpeg's configure leaves out of this build.
 *
 * The H.264 decoder brings in h274.c for its SEI messages, and that file's
 * check of a picture's hash (an H.265 and H.266 message, which no decoder in
 * this build reads) swaps bytes through FFmpeg's "bswapdsp".  configure
 * selects bswapdsp only for decoders that swap pictures themselves, so the
 * link has a caller and no function.  This is the function, with the plain
 * loops of FFmpeg's own C version, written here from its header.
 */
#include <stdint.h>

#include "libavcodec/bswapdsp.h"

/**
 * swap32() - Words with their four bytes in reverse order.
 * @dst:   where they go; may be @src
 * @src:   the words
 * @count: how many
 */
static void swap32(uint32_t *dst, const uint32_t *src, int count)
{
	for (int i = 0; i < count; i++)
	{
		uint32_t v = src[i];
		dst[i] = v >> 24 | (v >> 8 & 0xff00u) | (v << 8 & 0xff0000u) | v << 24;
	}
}

/**
 * swap16() - Words of 16 bits with their two bytes exchanged.
 * @dst:   where they go; may be @src
 * @src:   the words
 * @count: how many
 */
static void swap16(uint16_t *dst, const uint16_t *src, int count)
{
	for (int i = 0; i < count; i++)
		dst[i] = (uint16_t)(src[i] >> 8 | src[i] << 8);
}

/**
 * ff_bswapdsp_init() - FFmpeg's table of byte swappers, filled in.
 * @c: the table
 */
void ff_bswapdsp_init(BswapDSPContext *c)
{
	c->bswap_buf = swap32;
	c->bswap16_buf = swap16;
}
