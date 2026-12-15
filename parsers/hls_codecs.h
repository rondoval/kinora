/* SPDX-License-Identifier: MPL-2.0 */
/*
 * hls_codecs.h - which codecs a variant of an HLS film is in (hls.h has the variants).
 *
 * A master playlist names them in a variant's CODECS attribute, such as
 * "avc1.640028,mp4a.40.2": one name for the video and one for the sound, in either order, each
 * written as RFC 6381 has it.  The first part of a name is the codec, the parts behind its dots
 * say more.  The codec's profile is among them, and the profile tells how many bits the video's
 * samples have, which decides whether a decoder can play it.
 *
 * Plain C without Amiga calls, as hls.h.
 */
#ifndef KINORA_PARSERS_HLS_CODECS_H
#define KINORA_PARSERS_HLS_CODECS_H

#include <stdint.h>

#include "text.h"

/* A variant's video codec */
enum hls_video
{
	HLS_VIDEO_UNKNOWN, /* the variant has no CODECS */
	HLS_VIDEO_NONE,    /* CODECS has no video: the variant is sound alone */
	HLS_VIDEO_H264,    /* avc1, avc3 */
	HLS_VIDEO_H265,    /* hvc1, hev1; and Dolby Vision's dvh1 and dvhe, but for its profile 5 */
	HLS_VIDEO_MPEG4,   /* mp4v.20: MPEG-4 Part 2 */
	HLS_VIDEO_VP9,     /* vp09 */
	HLS_VIDEO_AV1,     /* av01 */
	HLS_VIDEO_OTHER,   /* any other name, and Dolby Vision's profile 5, which is H.265 in colours of its own */
};

/* A variant's sound codec */
enum hls_audio
{
	HLS_AUDIO_UNKNOWN, /* the variant has no CODECS */
	HLS_AUDIO_NONE,    /* CODECS has no sound */
	HLS_AUDIO_AAC,     /* mp4a.40, but for mp4a.40.34 */
	HLS_AUDIO_MP3,     /* mp4a.40.34, mp4a.69, mp4a.6B */
	HLS_AUDIO_AC3,     /* ac-3, mp4a.A5 */
	HLS_AUDIO_EAC3,    /* ec-3, mp4a.A6 */
	HLS_AUDIO_OPUS,    /* opus */
	HLS_AUDIO_FLAC,    /* fLaC */
	HLS_AUDIO_OTHER,   /* any other name */
};

/* What CODECS says; all zero for a variant without one */
struct hls_codecs
{
	enum hls_video video; /* the video codec */
	uint32_t video_depth; /* its bits a sample, by the profile: 8, 10 or 12; 0 when the profile does not tell */
	enum hls_audio audio; /* the sound codec; the last one named, as renditions may have several */
};

struct hls_codecs hls_codecs_read(const struct text_span *names);

#endif /* KINORA_PARSERS_HLS_CODECS_H */
