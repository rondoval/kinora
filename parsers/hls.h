/* SPDX-License-Identifier: MPL-2.0 */
/*
 * hls.h - HLS master playlists (RFC 8216): what they offer, and cutting one down to one variant
 * (architecture 4.2).
 *
 * HLS sends a film in files of a few seconds, the segments, which a media playlist lists.  A
 * film can be there several times, in other sizes and bit rates, for slow and fast connections:
 * its variants, each with a media playlist of its own.  A master playlist lists the variants:
 *
 *   #EXTM3U
 *   #EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID="sound",LANGUAGE="en",URI="en.m3u8"
 *   #EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID="sound",LANGUAGE="pl",URI="pl.m3u8"
 *   #EXT-X-STREAM-INF:BANDWIDTH=2000000,RESOLUTION=960x540,CODECS="avc1.4d401f,mp4a.40.2",AUDIO="sound"
 *   540.m3u8
 *   #EXT-X-STREAM-INF:BANDWIDTH=8000000,RESOLUTION=1920x1080,CODECS="avc1.640028,mp4a.40.2",AUDIO="sound"
 *   1080.m3u8
 *
 * The #EXT-X-MEDIA lines are renditions: sound in other languages, other camera angles,
 * subtitles, each in a media playlist of its own.  They are in groups, and a variant names the
 * groups that go with it.
 *
 * FFmpeg's hls demuxer opens the first segment of every variant and rendition before it gives
 * the first packet, which takes long and most of which is not wanted.  So demuxer.library
 * reads the master itself: hls_variants() for the choice among the variants, and
 * hls_master_keep() for a master with the chosen one alone, which FFmpeg is then given.
 *
 * Plain C without Amiga calls: demuxer.library uses it, and the host tests
 * (tests/host/parsers_test.c) run it.
 */
#ifndef KINORA_PARSERS_HLS_H
#define KINORA_PARSERS_HLS_H

#include <stddef.h>
#include <stdint.h>

#include "hls_codecs.h"

/* A variant, as its #EXT-X-STREAM-INF line describes it */
struct hls_variant
{
	uint32_t bandwidth;       /* BANDWIDTH: its highest bit rate, in bits a second */
	uint32_t width;           /* RESOLUTION: the picture's width in pixels, 0 when not given */
	uint32_t height;          /* and its height */
	uint32_t frame_rate;      /* FRAME-RATE, in thousandths of a frame a second; 0 when not given */
	struct hls_codecs codecs; /* CODECS: its video's and its sound's */
};

size_t hls_variants(const char *text, size_t length, struct hls_variant *variants, size_t most);
size_t hls_master_keep(const char *text, size_t length, size_t index, char *out);

#endif /* KINORA_PARSERS_HLS_H */
