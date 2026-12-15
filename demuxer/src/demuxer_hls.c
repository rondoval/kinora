/* SPDX-License-Identifier: LGPL-2.1-or-later */
/*
 * demuxer_hls.c - HLS: the choice among the sizes and bit rates a film comes in, and the opening
 * of the files it is cut into (architecture 4.2).
 *
 * HLS sends a film in files of a few seconds, its segments.  A playlist lists them, a "media
 * playlist".  The film can be there several times, in other sizes and bit rates, its "variants",
 * and then the address leads to a "master playlist", which lists the variants' media playlists
 * (parsers/hls.h has an example).
 *
 * FFmpeg's hls demuxer reads both.  But it opens every variant of a master, a 4K one too, and
 * downloads a piece of each before it gives the first packet.  So the library looks at the
 * playlist first.  If it is a master, the caller chooses a variant (DMXA_VariantHook), and
 * FFmpeg reads a copy of the master that names only this one, and the sound that goes with it.
 * The copy is in memory, but FFmpeg still takes it for what the address answered, so relative
 * addresses in it lead where they did before.
 *
 * Everything else goes to FFmpeg unchanged: any other film, a media playlist, and a master of
 * HLS_MASTER_MOST bytes or more.
 *
 * The hls demuxer then opens the playlists and the segments itself, and a live film's playlist
 * again and again.  It asks hls_file_open() for each, and hls_file_close() to close it.  No other
 * demuxer may open anything.
 */
#include <stdlib.h>
#include <string.h>
#include <proto/dos.h>
#include <proto/utility.h>
#include <utility/hooks.h>
#include <libavutil/mem.h>

#include "demuxer_private.h"
#include "hls.h"
#include "playlist.h"
#include "text.h"

#define HLS_PEEK 4096u                 /* the bytes that tell an HLS playlist from any other film */
#define HLS_MASTER_MOST (256u * 1024u) /* the room for a master playlist; the usual one has a few KB */
_Static_assert(HLS_MASTER_MOST <= NET_PEEK_MOST, "net_peek() gives a master in one piece");
#define HLS_VARIANTS_MOST 64u          /* the variants to choose from at most: a master's first ones */
#define DECIMAL 10

/* The parser's codecs (enum hls_video, enum hls_audio) as the numbers of the public headers */
static const ULONG video_codecs[] = {
    [HLS_VIDEO_UNKNOWN] = DMXV_Unknown,
    [HLS_VIDEO_NONE] = VCC_None,
    [HLS_VIDEO_H264] = VCC_H264,
    [HLS_VIDEO_H265] = VCC_H265,
    [HLS_VIDEO_MPEG4] = VCC_MPEG4,
    [HLS_VIDEO_VP9] = VCC_VP9,
    [HLS_VIDEO_AV1] = VCC_AV1,
    [HLS_VIDEO_OTHER] = DMXV_Other,
};
static const ULONG audio_codecs[] = {
    [HLS_AUDIO_UNKNOWN] = DMXV_Unknown,
    [HLS_AUDIO_NONE] = ACC_None,
    [HLS_AUDIO_AAC] = ACC_AAC,
    [HLS_AUDIO_MP3] = ACC_MP3,
    [HLS_AUDIO_AC3] = ACC_AC3,
    [HLS_AUDIO_EAC3] = ACC_EAC3,
    [HLS_AUDIO_OPUS] = ACC_Opus,
    [HLS_AUDIO_FLAC] = ACC_FLAC,
    [HLS_AUDIO_OTHER] = DMXV_Other,
};

/* A master's variants */
struct variant_list
{
	ULONG count;                                    /* how many */
	struct hls_variant parsed[HLS_VARIANTS_MOST];   /* as the parser describes them */
	struct DMXVariant variants[HLS_VARIANTS_MOST];  /* as the caller's hook gets them */
	struct DMXVariant *pointers[HLS_VARIANTS_MOST]; /* a pointer to each, as the hook's message wants them */
};

/* ---- the choice of a variant ------------------------------------------------------ */

/**
 * variants_read() - List the variants in an HLS playlist.
 * @list:   gets them; none for a media playlist
 * @text:   the playlist
 * @length: its bytes
 */
static void variants_read(struct variant_list *list, const char *text, size_t length)
{
	list->count = (ULONG)hls_variants(text, length, list->parsed, HLS_VARIANTS_MOST);
	for (ULONG i = 0; i < list->count; i++)
	{
		const struct hls_variant *parsed = &list->parsed[i];
		list->variants[i] = (struct DMXVariant){
		    .Size = sizeof(struct DMXVariant),
		    .Bandwidth = parsed->bandwidth,
		    .Width = parsed->width,
		    .Height = parsed->height,
		    .FrameRate = parsed->frame_rate,
		    .VideoCodec = video_codecs[parsed->codecs.video],
		    .VideoDepth = parsed->codecs.video_depth,
		    .AudioCodec = audio_codecs[parsed->codecs.audio],
		};
		list->pointers[i] = &list->variants[i];
	}
}

/**
 * variant_choose() - Choose the variant to play.
 * @list: the variants, one at least
 * @hook: the caller's DMXA_VariantHook, NULL for none
 *
 * Return: the number of the one the hook answers; without a hook, or if there is no such variant, of the one with the
 * highest bandwidth.
 */
static ULONG variant_choose(struct variant_list *list, struct Hook *hook)
{
	if (hook != NULL)
	{
		struct DMXVariantMessage message = {.Size = sizeof(message), .Count = list->count, .Variants = list->pointers};
		ULONG answer = CallHookPkt(hook, NULL, &message);
		if (answer < list->count)
			return answer;
	}
	ULONG highest = 0;
	for (ULONG i = 1; i < list->count; i++)
		if (list->variants[i].Bandwidth > list->variants[highest].Bandwidth)
			highest = i;
	return highest;
}

/**
 * variant_play() - Have a source's input read a master with one variant alone.
 * @source:  the source
 * @text:    the master
 * @length:  its bytes
 * @variant: the variant's number
 *
 * Return: 0 or DMXERR_NOMEM.
 */
static LONG variant_play(struct DMXSource *source, const char *text, size_t length, ULONG variant)
{
	char *cut = av_malloc(length + 1); /* as hls_master_keep() wants it */
	if (cut == NULL)
		return DMXERR_NOMEM;
	source->input.memory = cut;
	source->input.memory_size = hls_master_keep(text, length, variant, cut);
	source->variant = variant;
	return 0;
}

/**
 * variants_offer() - Read an HLS playlist, and if it is a master, choose the variant.
 * @source: the source
 * @text:   HLS_MASTER_MOST bytes to read the playlist into
 * @list:   gets the variants
 * @hook:   the caller's DMXA_VariantHook, NULL for none
 *
 * Return: 0 or DMXERR_NOMEM.
 */
static LONG variants_offer(struct DMXSource *source, char *text, struct variant_list *list, struct Hook *hook)
{
	LONG length = io_input_peek(&source->input, text, HLS_MASTER_MOST);
	if (length <= 0 || (ULONG)length == HLS_MASTER_MOST)
		return 0;
	variants_read(list, text, (size_t)length);
	source->variants = list->count;
	return list->count != 0 ? variant_play(source, text, (size_t)length, variant_choose(list, hook)) : 0;
}

/**
 * hls_choose() - Find out whether a source's input is an HLS playlist, and if it is a master, choose the variant.
 * @source: the source, its input open and nothing read; gets hls, and for a master variants and variant
 * @hook:   the caller's DMXA_VariantHook, NULL for none
 *
 * An input that cannot be read is no error here: FFmpeg is the next to read it, and fails in the same way.
 *
 * Return: 0 or DMXERR_NOMEM.
 */
LONG hls_choose(struct DMXSource *source, struct Hook *hook)
{
	char start[HLS_PEEK];
	LONG length = io_input_peek(&source->input, start, sizeof(start));
	source->hls = length > 0 && playlist_kind(start, (size_t)length) == PLAYLIST_HLS;
	if (!source->hls)
		return 0;
	char *text = av_malloc(HLS_MASTER_MOST);
	struct variant_list *list = av_malloc(sizeof(*list));
	LONG error = text != NULL && list != NULL ? variants_offer(source, text, list, hook) : DMXERR_NOMEM;
	av_free(list);
	av_free(text);
	return error;
}

/* ---- the files FFmpeg opens ------------------------------------------------------- */

/**
 * address_open() - Open an address a playlist names.
 * @input:  the input, empty but for its source
 * @url:    the address
 * @range:  the part of the resource wanted
 * @detail: gets why, for DMXERR_NETWORK
 *
 * All go through the source's one session, so the next segment finds the connection open.  A source opened by URL has
 * had it from the start; a playlist file on a disk starts it here, with the first address it names.
 *
 * Return: 0, or the DMXERR_*.
 */
static LONG address_open(struct io_input *input, const char *url, const struct net_range *range, LONG *detail)
{
	struct DMXSource *source = input->source;
	const struct net_options options = {.break_signals = source->break_signals};
	struct net_channel *net = NULL;
	LONG error = source->session == NULL ? net_session_open(&source->session, &options) : 0;
	if (error == 0)
		error = net_open(&net, source->session, (CONST_STRPTR)url, range, detail);
	if (error == 0)
		error = io_input_channel(input, net, url);
	return error;
}

/**
 * named_open() - Open what a playlist names.
 * @input:  the input, empty but for its source
 * @name:   an address or a path
 * @range:  the part wanted, of an address
 * @detail: gets why, for DMXERR_NETWORK and DMXERR_FILE
 *
 * A path is only opened for a playlist that is a file itself: one that came over the network has no business with this
 * machine's files.
 *
 * Return: 0, or the DMXERR_*.
 */
static LONG named_open(struct io_input *input, const char *name, const struct net_range *range, LONG *detail)
{
	if (text_is_address(name, strlen(name)))
		return address_open(input, name, range, detail);
	if (input->source->input.net != NULL)
		return DMXERR_FILE;
	LONG error = io_input_file(input, name);
	if (error == DMXERR_FILE)
		*detail = IoErr();
	return error;
}

/**
 * option_number() - A number among the options hls gives hls_file_open().
 * @options:   the options
 * @name:      the option's name
 * @otherwise: the number when it is not given
 *
 * Return: the number.
 */
static int64_t option_number(const AVDictionary *options, const char *name, int64_t otherwise)
{
	const AVDictionaryEntry *entry = av_dict_get(options, name, NULL, 0);
	return entry != NULL ? strtoll(entry->value, NULL, DECIMAL) : otherwise;
}

/**
 * hls_file_open() - FFmpeg's io_open callback: open a playlist or a segment for the hls demuxer.
 * @format:  the source's format context, its opaque the source
 * @pb:      gets the context
 * @url:     an address or a path
 * @flags:   AVIO_FLAG_*
 * @options: hls's options, NULL for none; a segment that is a part of a larger resource has "offset" and "end_offset",
 *           its first byte and the one after its last
 *
 * Positions in such a part count from the start of the whole resource, so the new context's has to be set.  In a file
 * hls goes to the part itself.
 *
 * Return: 0; AVERROR(EPERM) for another demuxer, or for writing; else the error of the open.
 */
int hls_file_open(AVFormatContext *format, AVIOContext **pb, const char *url, int flags, AVDictionary **options)
{
	struct DMXSource *source = format->opaque;
	*pb = NULL;
	if (format->iformat == NULL || strcmp(format->iformat->name, HLS_FORMAT) != 0 || (flags & AVIO_FLAG_WRITE) != 0)
		return AVERROR(EPERM);
	if (source_break_kept(source))
		return AVERROR_EXIT;
	struct io_input *input = av_mallocz(sizeof(*input));
	if (input == NULL)
		return AVERROR(ENOMEM);
	input->source = source;
	const AVDictionary *given = options != NULL ? *options : NULL;
	const struct net_range range = {.offset = option_number(given, "offset", 0),
	                                .end = option_number(given, "end_offset", NET_SIZE_UNKNOWN)};
	LONG detail = 0;
	LONG error = named_open(input, url, &range, &detail);
	if (error == 0 && (*pb = io_make(input)) == NULL)
		error = DMXERR_NOMEM;
	if (error != 0)
	{
		io_input_close(input);
		av_free(input);
		return source_fail(source, error, detail);
	}
	if (input->net != NULL)
		(*pb)->pos = range.offset;
	return 0;
}

/**
 * hls_file_close() - FFmpeg's io_close2 callback: close what hls_file_open() opened.
 * @format: the source's format context
 * @pb:     the context
 *
 * Return: 0.
 */
int hls_file_close(AVFormatContext *format, AVIOContext *pb)
{
	(void)format;
	struct io_input *input = pb->opaque;
	io_free(&pb);
	io_input_close(input);
	av_free(input);
	return 0;
}
