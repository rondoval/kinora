/* SPDX-License-Identifier: LGPL-2.1-or-later */
/*
 * demuxer_describe.c - what a source tells about its film: the film as a whole, its streams, its
 * chapters, and the title a radio plays.
 *
 * The descriptions are made once, at the open, in the public structures.  DMX_GetInfo(),
 * DMX_GetStream() and DMX_GetChapter() give out copies of them, so they need neither FFmpeg nor
 * its lock and never wait (demuxer_private.h).  Only the title changes later: each read looks
 * whether the song did (title_follow()), and puts its title in under the source's own lock.
 */
#include <stdio.h>
#include <string.h>
#include <proto/exec.h>
#include <libavutil/avstring.h>

#include "demuxer_private.h"
#include "utf8.h"

_Static_assert(DMX_INFO_TEXT_SIZE >= ICY_NAME_SIZE && DMX_INFO_TEXT_SIZE >= ICY_TITLE_SIZE,
               "DMXInfo has room for a radio's name and title");

/* ---- titles ----------------------------------------------------------------------- */

/**
 * metadata_title() - What a dictionary of tags says plays: "artist - title", or the title alone.
 * @metadata: the tags
 * @title:    gets it, UTF-8
 * @size:     its bytes, DMX_INFO_TEXT_SIZE at most
 *
 * snprintf() may cut the text in the middle of a character, so it gets room for twice as much as @title holds.
 *
 * Return: TRUE when the tags name a title.
 */
static BOOL metadata_title(AVDictionary *metadata, char *title, size_t size)
{
	const AVDictionaryEntry *name = av_dict_get(metadata, "title", NULL, 0);
	const AVDictionaryEntry *artist = av_dict_get(metadata, "artist", NULL, 0);
	if (name == NULL)
		return FALSE;
	char whole[2 * DMX_INFO_TEXT_SIZE];
	snprintf(whole, sizeof(whole), "%s%s%s", artist != NULL ? artist->value : "", artist != NULL ? " - " : "", name->value);
	utf8_from_text(whole, strlen(whole), title, size);
	return TRUE;
}

/**
 * tags_title() - What the film's own tags say plays: the container's, else the first stream's that name a title.
 * @source: the source, open
 * @title:  gets it, empty for none
 * @size:   its bytes
 */
static void tags_title(struct DMXSource *source, char *title, size_t size)
{
	title[0] = 0;
	if (metadata_title(source->format->metadata, title, size))
		return;
	for (unsigned int i = 0; i < source->format->nb_streams; i++)
		if (metadata_title(source->format->streams[i]->metadata, title, size))
			return;
}

/**
 * metadata_updated() - Whether FFmpeg found new tags since the last call, and clear the flags that tell it.
 * @source: the source
 *
 * A radio that sends Ogg does it so: each song starts with tags of its own.
 *
 * Return: TRUE when it did.
 */
static BOOL metadata_updated(struct DMXSource *source)
{
	AVFormatContext *format = source->format;
	BOOL updated = (format->event_flags & AVFMT_EVENT_FLAG_METADATA_UPDATED) != 0;
	format->event_flags &= ~AVFMT_EVENT_FLAG_METADATA_UPDATED;
	for (unsigned int i = 0; i < format->nb_streams; i++)
	{
		updated |= (format->streams[i]->event_flags & AVSTREAM_EVENT_FLAG_METADATA_UPDATED) != 0;
		format->streams[i]->event_flags &= ~AVSTREAM_EVENT_FLAG_METADATA_UPDATED;
	}
	return updated;
}

/**
 * title_follow() - Put a new title into the source's description when the sound it names has come.
 * @source:   the source
 * @position: where the packet just read starts in the resource: a radio's title counts from its own place on
 *
 * A title comes from the radio's server (ICY, parsers/icy.h) or from the film's tags; if both change, the server's
 * counts.  One like the title before is no change.  Nothing else writes the title after the open, so only the writing
 * here needs the lock.
 *
 * Return: TRUE when the title changed.
 */
BOOL title_follow(struct DMXSource *source, int64_t position)
{
	char station[DMX_INFO_TEXT_SIZE]; /* known since the open */
	char title[DMX_INFO_TEXT_SIZE];
	BOOL changed = FALSE;
	if (source->input.net != NULL)
	{
		ULONG titles = net_title_at(source->input.net, position, station, title);
		changed = titles != source->radio_titles;
		source->radio_titles = titles;
	}
	if (metadata_updated(source) && !changed)
	{
		tags_title(source, title, sizeof(title));
		changed = TRUE;
	}
	if (!changed || strcmp(title, source->info.Title) == 0)
		return FALSE;
	ObtainSemaphore(&source->lock);
	strcpy(source->info.Title, title);
	source->info.TitleCount++;
	ReleaseSemaphore(&source->lock);
	return TRUE;
}

/* ---- making the descriptions ------------------------------------------------------ */

/**
 * connection_copy() - Describe how the server was reached.
 * @net:  the film's channel, answered
 * @info: the description, gets the server's name and address, the protocol and the encryption
 */
static void connection_copy(struct net_channel *net, struct DMXInfo *info)
{
	struct net_connection connection;
	net_connection_get(net, &connection);
	av_strlcpy(info->Server, connection.server, sizeof(info->Server));
	av_strlcpy(info->Address, connection.address, sizeof(info->Address));
	av_strlcpy(info->Protocol, connection.protocol, sizeof(info->Protocol));
	av_strlcpy(info->Encryption, connection.encryption, sizeof(info->Encryption));
}

/**
 * describe_info() - Describe the film as a whole, into the source's copy.
 * @source: the source, open
 *
 * The input of an HLS film is only the playlist, so its size says nothing, and neither does whether one can move in it.
 * The playlist names the film's end unless the film is live, and then FFmpeg knows no duration.
 *
 * There is a session once anything was opened by address: the film, or what a playlist in a file names.
 */
static void describe_info(struct DMXSource *source)
{
	const AVFormatContext *format = source->format;
	struct net_channel *net = source->input.net;
	int64_t size = source->hls ? NET_SIZE_UNKNOWN : io_input_size(&source->input);
	BOOL seekable = source->hls ? format->duration != AV_NOPTS_VALUE : io_input_seekable(&source->input);
	BOOL live = !seekable && size == NET_SIZE_UNKNOWN;
	if (size == NET_SIZE_UNKNOWN)
		size = 0;
	struct DMXInfo answer = {
	    .Streams = format->nb_streams,
	    .Chapters = format->nb_chapters,
	    .Duration = time_of(format->duration, AV_TIME_BASE_Q),
	    .FileSizeHigh = (ULONG)(size >> 32),
	    .FileSizeLow = (ULONG)size,
	    .Seekable = seekable,
	    .Flags = (source->session != NULL ? DMXIF_Network : 0) | (live ? DMXIF_Live : 0),
	    .Variants = source->variants,
	    .Variant = source->variant,
	};
	av_strlcpy(answer.Format, format->iformat->name, sizeof(answer.Format));
	if (net != NULL)
	{
		source->radio_titles = net_title_at(net, 0, answer.Name, answer.Title); /* the title at the start */
		connection_copy(net, &answer);
	}
	if (answer.Title[0] == 0)
		tags_title(source, answer.Title, sizeof(answer.Title));
	source->info = answer;
}

/**
 * stream_flags() - The DMXSF_* of a stream.
 * @stream: the stream
 *
 * Return: the flags.
 */
static ULONG stream_flags(const AVStream *stream)
{
	ULONG flags = 0;
	if (stream->disposition & AV_DISPOSITION_DEFAULT)
		flags |= DMXSF_Default;
	if (stream->disposition & AV_DISPOSITION_FORCED)
		flags |= DMXSF_Forced;
	return flags;
}

/**
 * extradata_copy() - Give a stream's description a copy of the codec's configuration.
 * @stream:     the description, gets Extradata and ExtradataSize
 * @parameters: the codec's parameters
 *
 * The caller may use the configuration until DMX_Close(), but FFmpeg frees its own when a new one comes, as with each
 * song of a radio that sends Ogg.  Decoders read some bytes past the end, so zeros follow, as they do in FFmpeg's.
 *
 * Return: 0 or DMXERR_NOMEM.
 */
static LONG extradata_copy(struct DMXStream *stream, const AVCodecParameters *parameters)
{
	if (parameters->extradata_size <= 0)
		return 0;
	size_t size = (size_t)parameters->extradata_size;
	UBYTE *copy = av_mallocz(size + AV_INPUT_BUFFER_PADDING_SIZE);
	if (copy == NULL)
		return DMXERR_NOMEM;
	memcpy(copy, parameters->extradata, size);
	stream->Extradata = copy;
	stream->ExtradataSize = (ULONG)size;
	return 0;
}

/**
 * text_copy() - Copy a metadata entry into a fixed field as UTF-8, cut to fit.
 * @field: the field
 * @size:  its bytes
 * @from:  the dictionary
 * @key:   the entry's name
 */
static void text_copy(char *field, size_t size, AVDictionary *from, const char *key)
{
	const AVDictionaryEntry *entry = av_dict_get(from, key, NULL, 0);
	if (entry != NULL)
		utf8_from_text(entry->value, strlen(entry->value), field, size);
}

/**
 * describe_stream() - Describe one stream, into the source's copy.
 * @source: the source, open
 * @index:  the stream's number
 *
 * A stream with a filter is described as the packets leave it, which may need another configuration.
 *
 * Return: 0 or DMXERR_NOMEM.
 */
static LONG describe_stream(struct DMXSource *source, ULONG index)
{
	AVStream *from = source->format->streams[index];
	const AVBSFContext *filter = source->filters[index];
	const AVCodecParameters *parameters = filter != NULL ? filter->par_out : from->codecpar;
	AVRational aspect = av_guess_sample_aspect_ratio(source->format, from, NULL);
	struct DMXStream answer = {
	    .Kind = codec_kind(parameters->codec_type),
	    .Codec = codec_number(parameters),
	    .Tag = codec_tag(from->codecpar->codec_tag),
	    .Flags = stream_flags(from),
	    .Duration = time_of(from->duration, from->time_base),
	    .Width = (ULONG)parameters->width,
	    .Height = (ULONG)parameters->height,
	    .Par = {aspect.num, aspect.den},
	    .FrameRate = {from->avg_frame_rate.num, from->avg_frame_rate.den},
	    .ColorSpace = codec_color_space(parameters),
	    .SampleRate = (ULONG)parameters->sample_rate,
	    .Channels = (ULONG)parameters->ch_layout.nb_channels,
	    .Bits = (ULONG)parameters->bits_per_coded_sample,
	    .PcmFlags = codec_pcm_flags(parameters->codec_id),
	    .BlockAlign = (ULONG)parameters->block_align,
	};
	text_copy(answer.Language, sizeof(answer.Language), from->metadata, "language");
	text_copy(answer.Title, sizeof(answer.Title), from->metadata, "title");
	source->streams[index] = answer;
	return extradata_copy(&source->streams[index], parameters);
}

/**
 * chapter_time() - One of a chapter's times, counted from the film's start as a packet's are.
 * @source: the source, open
 * @value:  the timestamp, AV_NOPTS_VALUE for none
 * @base:   its time base
 *
 * Return: the time, VC_TIME_UNKNOWN for none.
 */
static VCTime chapter_time(const struct DMXSource *source, int64_t value, AVRational base)
{
	return value != AV_NOPTS_VALUE ? time_of(value, base) - source->start : VC_TIME_UNKNOWN;
}

/**
 * describe_chapter() - Describe one chapter, into the source's copy.
 * @source: the source, open
 * @index:  the chapter's number
 */
static void describe_chapter(struct DMXSource *source, ULONG index)
{
	const AVChapter *from = source->format->chapters[index];
	struct DMXChapter answer = {
	    .Start = chapter_time(source, from->start, from->time_base),
	    .End = chapter_time(source, from->end, from->time_base),
	};
	text_copy(answer.Title, sizeof(answer.Title), from->metadata, "title");
	source->chapters[index] = answer;
}

/**
 * descriptions_make() - Describe the film, its streams and its chapters: what source_info() and the others give out.
 * @source: the source, open, its filters made
 *
 * Return: 0 or DMXERR_NOMEM.
 */
LONG descriptions_make(struct DMXSource *source)
{
	unsigned int streams = source->format->nb_streams;
	unsigned int chapters = source->format->nb_chapters;
	source->streams = av_calloc(streams ? streams : 1, sizeof(*source->streams));
	source->chapters = av_calloc(chapters ? chapters : 1, sizeof(*source->chapters));
	if (source->streams == NULL || source->chapters == NULL)
		return DMXERR_NOMEM;
	describe_info(source);
	for (ULONG index = 0; index < chapters; index++)
		describe_chapter(source, index);
	LONG error = 0;
	for (ULONG index = 0; index < streams && error == 0; index++)
		error = describe_stream(source, index);
	return error;
}

/**
 * descriptions_free() - Free what descriptions_make() made.
 * @source: the source, as far as descriptions_make() got with it, or not described at all
 */
void descriptions_free(struct DMXSource *source)
{
	for (ULONG index = 0; index < source->info.Streams; index++)
		av_free((APTR)source->streams[index].Extradata);
	av_free(source->streams);
	av_free(source->chapters);
}

/* ---- giving them out -------------------------------------------------------------- */

/**
 * answer_copy() - Hand a filled structure to the caller, as much of it as the caller's has room for.
 * @to:    the caller's structure, its Size set
 * @from:  the library's, filled
 * @size:  the library's size of it
 *
 * Both start with their Size word; the caller's is kept.
 */
static void answer_copy(APTR to, CONST_APTR from, ULONG size)
{
	ULONG room = *(const ULONG *)to;
	ULONG length = room < size ? room : size;
	memcpy((UBYTE *)to + sizeof(ULONG), (const UBYTE *)from + sizeof(ULONG), length - sizeof(ULONG));
}

/**
 * source_info() - Give the film's description to the caller: outside FFmpeg's lock.
 * @source: the source
 * @info:   the caller's structure, its Size set
 *
 * Return: 0.
 */
LONG source_info(struct DMXSource *source, struct DMXInfo *info)
{
	ObtainSemaphoreShared(&source->lock); /* a read under way may change the title */
	answer_copy(info, &source->info, sizeof(source->info));
	ReleaseSemaphore(&source->lock);
	return 0;
}

/**
 * source_stream() - Give a stream's description to the caller: outside FFmpeg's lock, and needing no other, as it never
 * changes after the open.
 * @source: the source
 * @index:  the stream's number
 * @stream: the caller's structure, its Size set
 *
 * Return: 0, or DMXERR_BADPARAM for a number past the last stream.
 */
LONG source_stream(const struct DMXSource *source, ULONG index, struct DMXStream *stream)
{
	if (index >= source->info.Streams)
		return DMXERR_BADPARAM;
	answer_copy(stream, &source->streams[index], sizeof(source->streams[index]));
	return 0;
}

/**
 * source_chapter() - Give a chapter's description to the caller: without a lock, as source_stream().
 * @source:  the source
 * @index:   the chapter's number
 * @chapter: the caller's structure, its Size set
 *
 * Return: 0, or DMXERR_BADPARAM for a number past the last chapter.
 */
LONG source_chapter(const struct DMXSource *source, ULONG index, struct DMXChapter *chapter)
{
	if (index >= source->info.Chapters)
		return DMXERR_BADPARAM;
	answer_copy(chapter, &source->chapters[index], sizeof(source->chapters[index]));
	return 0;
}
