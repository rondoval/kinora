/* SPDX-License-Identifier: MPL-2.0 */
/*
 * hls_codecs.c - which codecs a variant of an HLS film is in, by the names in its CODECS
 * (hls_codecs.h).
 *
 * A name is a list of fields parted by dots: the codec, then its profile and what else the codec
 * needs to say, which is different for each.
 */
#include <ctype.h>
#include <stdlib.h>

#include "hls_codecs.h"

#define HEXADECIMAL 16

#define FIELD_PROFILE 1u /* avc1.PPCCLL, hvc1.P.: the codec's profile */
#define FIELD_DEPTH 3u   /* vp09.PP.LL.DD, av01.P.LLT.DD: its bits a sample */

/* H.264's and H.265's profiles, as far as they tell the bits a sample */
#define AVC_PROFILE_LEVEL 6 /* the digits of PPCCLL: profile, constraints and level, two hexadecimal ones each */
#define AVC_HIGH_10 110u
#define AVC_HIGH_422 122u   /* 8 to 10 bits; nobody uses it for 8 */
#define AVC_HIGH_444 244u   /* 8 to 14 bits */
#define HEVC_MAIN 1u
#define HEVC_MAIN_10 2u

#define DEPTH_UNKNOWN 0u
#define DEPTH_8 8u
#define DEPTH_10 10u

/* How a codec's name starts, and which codec that is */
struct codec_name
{
	const char *start;    /* the start; upper and lower case are the same */
	enum hls_video video; /* the video codec, HLS_VIDEO_NONE for a name that is not video's */
	enum hls_audio audio; /* the sound codec, HLS_AUDIO_NONE for a name that is not sound's */
};

/* The first one that fits counts, so a longer start is listed before a shorter one */
static const struct codec_name codec_names[] = {
    {"avc1", HLS_VIDEO_H264, HLS_AUDIO_NONE},
    {"avc3", HLS_VIDEO_H264, HLS_AUDIO_NONE},
    {"hvc1", HLS_VIDEO_H265, HLS_AUDIO_NONE},
    {"hev1", HLS_VIDEO_H265, HLS_AUDIO_NONE},
    {"dvh1.05", HLS_VIDEO_OTHER, HLS_AUDIO_NONE}, /* Dolby Vision profile 5: H.265, but in colours of its own, */
    {"dvhe.05", HLS_VIDEO_OTHER, HLS_AUDIO_NONE}, /* which come out green and purple from a plain H.265 decoder */
    {"dvh1", HLS_VIDEO_H265, HLS_AUDIO_NONE},
    {"dvhe", HLS_VIDEO_H265, HLS_AUDIO_NONE},
    {"mp4v.20", HLS_VIDEO_MPEG4, HLS_AUDIO_NONE},
    {"vp09", HLS_VIDEO_VP9, HLS_AUDIO_NONE},
    {"av01", HLS_VIDEO_AV1, HLS_AUDIO_NONE},
    {"mp4a.40.34", HLS_VIDEO_NONE, HLS_AUDIO_MP3},
    {"mp4a.40", HLS_VIDEO_NONE, HLS_AUDIO_AAC},
    {"mp4a.69", HLS_VIDEO_NONE, HLS_AUDIO_MP3},
    {"mp4a.6b", HLS_VIDEO_NONE, HLS_AUDIO_MP3},
    {"mp4a.a5", HLS_VIDEO_NONE, HLS_AUDIO_AC3},
    {"mp4a.a6", HLS_VIDEO_NONE, HLS_AUDIO_EAC3},
    {"mp4a", HLS_VIDEO_NONE, HLS_AUDIO_OTHER},
    {"ac-3", HLS_VIDEO_NONE, HLS_AUDIO_AC3},
    {"ec-3", HLS_VIDEO_NONE, HLS_AUDIO_EAC3},
    {"opus", HLS_VIDEO_NONE, HLS_AUDIO_OPUS},
    {"flac", HLS_VIDEO_NONE, HLS_AUDIO_FLAC},
    /* subtitles and captions, which may be named beside the video and the sound */
    {"stpp", HLS_VIDEO_NONE, HLS_AUDIO_NONE},
    {"wvtt", HLS_VIDEO_NONE, HLS_AUDIO_NONE},
    {"tx3g", HLS_VIDEO_NONE, HLS_AUDIO_NONE},
    {"c608", HLS_VIDEO_NONE, HLS_AUDIO_NONE},
    {"c708", HLS_VIDEO_NONE, HLS_AUDIO_NONE},
};

/**
 * name_field() - One of the fields of a codec's name: field 1 of "avc1.64001f" is "64001f".
 * @name:  the codec's name
 * @index: the field, 0 for the codec itself
 *
 * Return: the field, empty when there is none.
 */
static struct text_span name_field(const struct text_span *name, unsigned int index)
{
	const char *list = name->start, *end = name->start + name->length;
	struct text_span field = {0};
	for (unsigned int i = 0; i <= index; i++)
		text_item_next(&list, end, '.', &field);
	return field;
}

/**
 * field_number() - A field of a codec's name that is a decimal number.
 * @field: the field
 *
 * Return: the number, 0 for an empty field.
 */
static uint32_t field_number(const struct text_span *field)
{
	const char *at = field->start;
	return text_number(&at, field->start + field->length);
}

/**
 * avc_depth() - H.264's bits a sample, by its profile.
 * @name: the codec's name: "avc1.PPCCLL" with the profile in hexadecimal, or the older "avc1.66.30" with the profile
 *        and the level as decimal numbers
 *
 * Return: 8 or 10, or DEPTH_UNKNOWN.
 */
static uint32_t avc_depth(const struct text_span *name)
{
	const struct text_span field = name_field(name, FIELD_PROFILE);
	if (field.length == 0)
		return DEPTH_UNKNOWN;
	uint32_t profile = field_number(&field);
	if (field.length == AVC_PROFILE_LEVEL)
	{
		const char digits[] = {field.start[0], field.start[1], 0};
		profile = (uint32_t)strtoul(digits, NULL, HEXADECIMAL);
	}
	if (profile == AVC_HIGH_444)
		return DEPTH_UNKNOWN;
	return profile == AVC_HIGH_10 || profile == AVC_HIGH_422 ? DEPTH_10 : DEPTH_8;
}

/**
 * hevc_depth() - H.265's bits a sample, by its profile.
 * @name: the codec's name: "hvc1.2.4.L123.B0", the profile 2, or with a letter before it (A to C, the profile space);
 *        or Dolby Vision's, "dvh1.08.06", which is always 10 bits
 *
 * Return: 8 or 10, or DEPTH_UNKNOWN for a profile that is neither Main nor Main 10.
 */
static uint32_t hevc_depth(const struct text_span *name)
{
	if (text_starts_with(name, "dvh"))
		return DEPTH_10;
	struct text_span field = name_field(name, FIELD_PROFILE);
	if (field.length != 0 && isalpha((unsigned char)field.start[0]))
	{
		field.start++;
		field.length--;
	}
	uint32_t profile = field_number(&field);
	if (profile == HEVC_MAIN)
		return DEPTH_8;
	return profile == HEVC_MAIN_10 ? DEPTH_10 : DEPTH_UNKNOWN;
}

/**
 * video_depth() - A video codec's bits a sample.
 * @video: the codec
 * @name:  its name
 *
 * Return: the bits, or DEPTH_UNKNOWN when the name does not tell.
 */
static uint32_t video_depth(enum hls_video video, const struct text_span *name)
{
	if (video == HLS_VIDEO_H264)
		return avc_depth(name);
	if (video == HLS_VIDEO_H265)
		return hevc_depth(name);
	if (video == HLS_VIDEO_VP9 || video == HLS_VIDEO_AV1)
	{
		const struct text_span depth = name_field(name, FIELD_DEPTH);
		return field_number(&depth);
	}
	return video == HLS_VIDEO_MPEG4 ? DEPTH_8 : DEPTH_UNKNOWN;
}

/**
 * name_take() - Note the codec a name stands for.
 * @codecs: the variant's codecs
 * @name:   the name
 *
 * Return: 1 when the name is known, 0 when not: it can be video's or sound's.
 */
static int name_take(struct hls_codecs *codecs, const struct text_span *name)
{
	for (size_t i = 0; i < sizeof(codec_names) / sizeof(codec_names[0]); i++)
	{
		const struct codec_name *known = &codec_names[i];
		if (!text_starts_with(name, known->start))
			continue;
		if (known->video != HLS_VIDEO_NONE)
		{
			codecs->video = known->video;
			codecs->video_depth = video_depth(known->video, name);
		}
		if (known->audio != HLS_AUDIO_NONE)
			codecs->audio = known->audio;
		return 1;
	}
	return 0;
}

/**
 * hls_codecs_read() - The codecs a CODECS attribute names.
 * @names: its value: the names, with commas between them
 *
 * A name not known is taken for the video's when no video is known, else for the sound's when no sound is.
 *
 * Return: the codecs.
 */
struct hls_codecs hls_codecs_read(const struct text_span *names)
{
	struct hls_codecs codecs = {.video = HLS_VIDEO_NONE, .audio = HLS_AUDIO_NONE};
	const char *list = names->start, *end = names->start + names->length;
	struct text_span name;
	int others = 0;
	while (text_item_next(&list, end, ',', &name))
		if (name.length != 0 && !name_take(&codecs, &name))
			others = 1;
	if (others && codecs.video == HLS_VIDEO_NONE)
		codecs.video = HLS_VIDEO_OTHER;
	else if (others && codecs.audio == HLS_AUDIO_NONE)
		codecs.audio = HLS_AUDIO_OTHER;
	return codecs;
}
