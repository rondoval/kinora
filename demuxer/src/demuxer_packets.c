/* SPDX-License-Identifier: LGPL-2.1-or-later */
/*
 * demuxer_packets.c - a source's packets: which streams', and their way from FFmpeg to the caller.
 *
 * On the way a packet goes through these:
 *
 * - Its times are counted from the film's start.  A recording of a TV channel, or a later part of
 *   a DVD's film, starts anywhere, at hours even.
 * - The timeline (demuxer_timeline.c): a live source's times can jump, and are shifted to run
 *   on.
 * - The stream's filter (filter_name()): MP4 and Matroska hold H.264 and H.265 in a form of
 *   their own, which is turned into the byte stream the decoders take.  MPEG-4 Part 2 may have
 *   two pictures in one packet, which are put in a packet each.
 * - The stream's order (demuxer_order.c), for MPEG-1, MPEG-2 and MPEG-4 Part 2: every video
 *   packet has to say when its picture is shown, and some files say when it is decoded.  That is
 *   settled only when the next reference picture is read, so these packets leave a few at a time.
 * - For every other video stream, the wait for a key frame (key_frame_awaited()): the first packet
 *   the caller gets is one its decoder can start at.
 *
 * FFmpeg can add streams to a film while it reads, such as a TV channel's new sound track.  The
 * caller knows only of those found at the open, so the packets of the others are dropped.
 *
 * Everything here but source_select() runs under FFmpeg's lock (demuxer_private.h has the
 * reason).
 */
#include <proto/exec.h>

#include "demuxer_private.h"

#define SOURCE_STREAMS_MAX 32u /* the streams DMX_SelectStreams()'s mask can name */
#define KEY_WAIT_MOST 300u     /* video packets dropped at most for want of a key frame: a stream may mark none */
#define RECORD_VERSION 1       /* the first byte of an avcC or hvcC record: the file holds length-prefixed NAL units */

_Static_assert(TIMELINE_STREAMS >= SOURCE_STREAMS_MAX, "a timeline keeps every stream a selection names");
_Static_assert(VC_TIME_UNKNOWN == TIMELINE_UNKNOWN, "the timeline takes a VCTime as it is");

/* ---- which streams ---------------------------------------------------------------- */

/**
 * source_select() - Choose the streams whose packets DMX_ReadPacket() gives: outside FFmpeg's lock.
 * @source: the source
 * @mask:   a bit for each stream, bit 0 for the first
 *
 * Only notes the choice.  The next read or move takes it up (selection_take()), as FFmpeg has to be told of it.
 *
 * Return: 0.
 */
LONG source_select(struct DMXSource *source, ULONG mask)
{
	ObtainSemaphore(&source->lock);
	source->selection_asked = mask;
	source->selection_new = TRUE;
	ReleaseSemaphore(&source->lock);
	return 0;
}

/**
 * stream_selected() - Whether a stream's packets go to the caller.
 * @source: the source
 * @index:  the stream's number, also of one FFmpeg added after the open: the caller does not know it
 *
 * Return: TRUE if they do.
 */
static BOOL stream_selected(const struct DMXSource *source, unsigned int index)
{
	return index < source->streams_made && index < SOURCE_STREAMS_MAX && (source->selected & (1UL << index)) != 0;
}

/**
 * selection_apply() - Read the packets of these streams, and no others.
 * @source: the source
 * @mask:   a bit for each stream, bit 0 for the first
 *
 * FFmpeg is told too, so that it does not keep packets nobody reads, or download a sound track nobody hears (hls).  A
 * stream not selected loses the packets in its order and its place on the timeline: it starts afresh if it is selected
 * again.
 */
static void selection_apply(struct DMXSource *source, ULONG mask)
{
	source->selected = mask;
	for (unsigned int i = 0; i < source->format->nb_streams; i++)
	{
		BOOL selected = stream_selected(source, i);
		source->format->streams[i]->discard = selected ? AVDISCARD_DEFAULT : AVDISCARD_ALL;
		if (selected || i >= source->streams_made)
			continue;
		if (source->orders[i] != NULL)
			order_flush(source->orders[i]);
		timeline_forget(&source->timeline, i);
	}
}

/**
 * selection_take() - Take up the selection DMX_SelectStreams() noted, if there is a new one.
 * @source: the source
 */
void selection_take(struct DMXSource *source)
{
	ObtainSemaphore(&source->lock);
	BOOL take = source->selection_new;
	ULONG mask = source->selection_asked;
	source->selection_new = FALSE;
	ReleaseSemaphore(&source->lock);
	if (take)
		selection_apply(source, mask);
}

/**
 * selection_default() - Select what a player plays: every video, audio and subtitle stream the mask can name.
 * @source: the source, its streams known
 */
static void selection_default(struct DMXSource *source)
{
	ULONG mask = 0;
	for (unsigned int i = 0; i < source->streams_made && i < SOURCE_STREAMS_MAX; i++)
		if (codec_kind(source->format->streams[i]->codecpar->codec_type) != DMXK_Other)
			mask |= 1UL << i;
	selection_apply(source, mask);
}

/**
 * video_selected() - Whether a video stream's packets are read.
 * @source: the source
 *
 * Return: FALSE for a film without video, and where the caller reads its sound only.
 */
BOOL video_selected(const struct DMXSource *source)
{
	for (unsigned int i = 0; i < source->streams_made; i++)
		if (stream_selected(source, i) && source->format->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_VIDEO)
			return TRUE;
	return FALSE;
}

/* ---- reading ---------------------------------------------------------------------- */

/**
 * packet_place() - Count a packet's times from the film's start, and shift those of a live source, so that they run on
 * where the server's jump.
 * @source: the source
 * @packet: the packet, as FFmpeg read it
 * @stream: its stream
 *
 * The timeline looks for jumps in sound and video only.  Subtitles come seconds apart, so a gap in their times means
 * nothing, but the shift is theirs too.
 */
static void packet_place(struct DMXSource *source, AVPacket *packet, const AVStream *stream)
{
	struct timeline *timeline = &source->timeline;
	AVRational base = stream->time_base;
	enum AVMediaType kind = stream->codecpar->codec_type;
	if (kind == AVMEDIA_TYPE_VIDEO || kind == AVMEDIA_TYPE_AUDIO)
		timeline_note(timeline, (unsigned int)packet->stream_index, time_of(packet->dts, base),
		              time_of(packet->pts, base), packet->duration > 0 ? time_of(packet->duration, base) : 0);
	int64_t ticks = av_rescale_q(timeline->shift - source->start, AV_TIME_BASE_Q, base);
	if (packet->dts != AV_NOPTS_VALUE)
		packet->dts += ticks;
	if (packet->pts != AV_NOPTS_VALUE)
		packet->pts += ticks;
}

/**
 * packet_next() - Read the film's next packet of a selected stream, on the timeline and through the stream's filter.
 * @source: the source
 * @packet: an empty FFmpeg packet to fill
 *
 * Return: 0 with the packet; DMXERR_END at the film's end; DMXERR_FORMAT where its bytes make no sense; DMXERR_FILE when
 * the file could not be read; DMXERR_BREAK, DMXERR_NETWORK or DMXERR_NOMEM from the network.
 */
LONG packet_next(struct DMXSource *source, AVPacket *packet)
{
	for (;;)
	{
		int result = av_read_frame(source->format, packet);
		if (source_break_kept(source))
		{
			av_packet_unref(packet); /* one that FFmpeg still had, or none */
			return DMXERR_BREAK;
		}
		if (result < 0)
			return source_failure(source, result == AVERROR_EOF ? DMXERR_END : DMXERR_FORMAT);
		unsigned int index = (unsigned int)packet->stream_index;
		if (!stream_selected(source, index))
		{
			av_packet_unref(packet);
			continue;
		}
		packet_place(source, packet, source->format->streams[index]);
		AVBSFContext *filter = source->filters[index];
		if (filter == NULL)
			return 0;
		if (av_bsf_send_packet(filter, packet) == 0 && av_bsf_receive_packet(filter, packet) == 0)
			return 0;
		av_packet_unref(packet); /* the filter kept it or made nothing of it: the next one */
	}
}

/**
 * key_frame_awaited() - Whether a packet is dropped, as it belongs to a picture decoded from others that were not read.
 * @source: the source
 * @packet: a packet of a stream without an order, which does this for its own stream
 *
 * A recording of a TV channel starts anywhere, and not every move lands on a key frame (demuxer_move.c).  So after the
 * open and every move the video starts at the first key frame.  In most files it is the first packet.
 *
 * Return: TRUE to drop it.
 */
static BOOL key_frame_awaited(struct DMXSource *source, const AVPacket *packet)
{
	const AVStream *stream = source->format->streams[packet->stream_index];
	if (source->key_wait == 0 || stream->codecpar->codec_type != AVMEDIA_TYPE_VIDEO)
		return FALSE;
	source->key_wait = (packet->flags & AV_PKT_FLAG_KEY) != 0 ? 0 : source->key_wait - 1;
	return source->key_wait != 0;
}

/**
 * orders_take() - A packet whose time is settled, from any stream's order.
 * @source: the source
 *
 * Return: the packet, the caller's; NULL for none.
 */
static AVPacket *orders_take(struct DMXSource *source)
{
	for (unsigned int i = 0; i < source->streams_made; i++)
	{
		AVPacket *packet = source->orders[i] != NULL ? order_take(source->orders[i]) : NULL;
		if (packet != NULL)
			return packet;
	}
	return NULL;
}

/**
 * orders_end() - The film has ended: every order gives out the packets it still holds.
 * @source: the source
 */
static void orders_end(struct DMXSource *source)
{
	for (unsigned int i = 0; i < source->streams_made; i++)
		if (source->orders[i] != NULL)
			order_end(source->orders[i]);
	source->ended = TRUE;
}

/**
 * packet_ordered() - The next packet for the caller: one an order has settled, else the film's next, which may have to
 * go through an order first.
 * @source: the source
 * @packet: gets the packet, the caller's
 *
 * Return: 0; DMXERR_END once the orders have given out everything; else packet_next()'s error.
 */
static LONG packet_ordered(struct DMXSource *source, AVPacket **packet)
{
	for (;;)
	{
		*packet = orders_take(source);
		if (*packet != NULL)
			return 0;
		if (source->ended)
			return DMXERR_END;
		AVPacket *read = av_packet_alloc();
		LONG error = read != NULL ? packet_next(source, read) : DMXERR_NOMEM;
		if (error != 0)
			av_packet_free(&read);
		if (error == DMXERR_END)
			orders_end(source);
		else if (error != 0)
			return error;
		else if (source->orders[read->stream_index] != NULL)
			order_put(source->orders[read->stream_index], read);
		else if (key_frame_awaited(source, read))
			av_packet_free(&read);
		else
		{
			*packet = read;
			return 0;
		}
	}
}

/**
 * packet_flags() - The DMXPF_* of a packet.
 * @packet:        the packet
 * @title_changed: whether the film's title changed with it
 *
 * Return: the flags.
 */
static ULONG packet_flags(const AVPacket *packet, BOOL title_changed)
{
	ULONG flags = title_changed ? DMXPF_InfoChanged : 0;
	if (packet->flags & AV_PKT_FLAG_KEY)
		flags |= DMXPF_KeyFrame;
	if (packet->flags & AV_PKT_FLAG_CORRUPT)
		flags |= DMXPF_Corrupt;
	return flags;
}

/**
 * source_read() - Give the caller the next packet.
 * @source: the source
 * @packet: the caller's structure, its Size set and large enough for every field
 *
 * Return: 0, DMXERR_END, DMXERR_FORMAT, DMXERR_FILE or DMXERR_NOMEM; from the network also DMXERR_BREAK or
 * DMXERR_NETWORK.
 */
LONG source_read(struct DMXSource *source, struct DMXPacket *packet)
{
	selection_take(source);
	AVPacket *read = NULL;
	LONG error = packet_ordered(source, &read);
	if (error != 0)
		return error;
	BOOL title_changed = title_follow(source, read->pos >= 0 ? read->pos : avio_tell(source->format->pb));
	AVRational base = source->format->streams[read->stream_index]->time_base;
	*packet = (struct DMXPacket){
	    .Size = packet->Size,
	    .Data = read->data,
	    .Length = (ULONG)read->size,
	    .Stream = (ULONG)read->stream_index,
	    .Flags = packet_flags(read, title_changed),
	    .Pts = time_of(read->pts, base),
	    .Dts = time_of(read->dts, base),
	    .Duration = read->duration > 0 ? time_of(read->duration, base) : VC_TIME_UNKNOWN,
	    .Private = read,
	};
	return 0;
}

/**
 * source_release() - Take a packet back.
 * @packet: the caller's structure as source_read() filled it; one released already is left alone
 */
void source_release(struct DMXPacket *packet)
{
	AVPacket *read = packet->Private;
	av_packet_free(&read);
	packet->Private = NULL;
	packet->Data = NULL;
	packet->Length = 0;
}

/**
 * packets_restart() - The source has moved: drop everything read from the old place.
 * @source: the source
 */
void packets_restart(struct DMXSource *source)
{
	for (unsigned int i = 0; i < source->streams_made; i++)
	{
		if (source->filters[i] != NULL)
			av_bsf_flush(source->filters[i]);
		if (source->orders[i] != NULL)
			order_flush(source->orders[i]);
	}
	timeline_start(&source->timeline, source->timeline.follows);
	source->key_wait = KEY_WAIT_MOST;
	source->ended = FALSE;
}

/* ---- before the first packet and after the last ----------------------------------- */

/**
 * filter_name() - The bitstream filter that makes a stream's packets what the decoders take.
 * @parameters: the stream's
 *
 * H.264 and H.265 held as length-prefixed NAL units (an avcC or hvcC record) become an Annex-B byte stream.
 *
 * MPEG-4 Part 2 may have packed B-pictures, DivX's and Xvid's way in AVI and in Matroska's VfW mode: a P- and a
 * B-picture in one packet, a placeholder in the next.  They are put in a packet each, the B-picture with the
 * placeholder's time (demuxer_order.c puts the pair's times in order).  A stream without them passes as it is.
 *
 * Return: its name; NULL for a stream that needs none.
 */
static const char *filter_name(const AVCodecParameters *parameters)
{
	if (parameters->codec_id == AV_CODEC_ID_MPEG4)
		return "mpeg4_unpack_bframes";
	if (parameters->extradata_size == 0 || parameters->extradata[0] != RECORD_VERSION)
		return NULL;
	if (parameters->codec_id == AV_CODEC_ID_H264)
		return "h264_mp4toannexb";
	if (parameters->codec_id == AV_CODEC_ID_HEVC)
		return "hevc_mp4toannexb";
	return NULL;
}

/**
 * filter_make() - Make the bitstream filter of one stream, ready for its packets.
 * @filter: gets the filter, NULL on an error
 * @stream: the stream
 * @name:   the filter's name
 *
 * Return: 0, DMXERR_NOMEM, or DMXERR_FORMAT when the filter refuses the stream's configuration, which is damaged then.
 */
static LONG filter_make(AVBSFContext **filter, const AVStream *stream, const char *name)
{
	const AVBitStreamFilter *kind = av_bsf_get_by_name(name);
	if (kind == NULL || av_bsf_alloc(kind, filter) < 0)
		return DMXERR_NOMEM;
	(*filter)->time_base_in = stream->time_base;
	int refusal = avcodec_parameters_copy((*filter)->par_in, stream->codecpar);
	if (refusal >= 0)
		refusal = av_bsf_init(*filter);
	if (refusal >= 0)
		return 0;
	av_bsf_free(filter);
	return refusal == AVERROR(ENOMEM) ? DMXERR_NOMEM : DMXERR_FORMAT;
}

/**
 * packets_prepare() - Give every stream that needs one its filter (filter_name()) and its order (order_needed()).
 * @source: the source, its streams known
 *
 * Return: 0, DMXERR_NOMEM or DMXERR_FORMAT.
 */
LONG packets_prepare(struct DMXSource *source)
{
	unsigned int count = source->format->nb_streams;
	source->filters = av_calloc(count ? count : 1, sizeof(*source->filters));
	source->orders = av_calloc(count ? count : 1, sizeof(*source->orders));
	if (source->filters == NULL || source->orders == NULL)
		return DMXERR_NOMEM;
	source->streams_made = count;
	for (unsigned int i = 0; i < count; i++)
	{
		const AVStream *stream = source->format->streams[i];
		const char *name = filter_name(stream->codecpar);
		LONG error = name != NULL ? filter_make(&source->filters[i], stream, name) : 0;
		if (error != 0)
			return error;
		if (order_needed(stream->codecpar) && (source->orders[i] = order_make(stream->codecpar)) == NULL)
			return DMXERR_NOMEM;
	}
	return 0;
}

/**
 * packets_start() - Get a source ready for its first read.
 * @source: the source, its packets prepared and its film described
 *
 * A live source's times are followed where they can jump at all: its format has AVFMT_TS_DISCONT, "timestamp
 * discontinuities".
 */
void packets_start(struct DMXSource *source)
{
	BOOL can_jump = (source->format->iformat->flags & AVFMT_TS_DISCONT) != 0;
	timeline_start(&source->timeline, (source->info.Flags & DMXIF_Live) != 0 && can_jump);
	source->key_wait = KEY_WAIT_MOST;
	selection_default(source);
}

/**
 * packets_free() - Free the streams' filters and orders.
 * @source: the source, as far as packets_prepare() got with it, or not prepared at all
 */
void packets_free(struct DMXSource *source)
{
	for (unsigned int i = 0; i < source->streams_made; i++)
	{
		if (source->filters != NULL)
			av_bsf_free(&source->filters[i]);
		if (source->orders != NULL)
			order_free(&source->orders[i]);
	}
	av_freep(&source->filters);
	av_freep(&source->orders);
}
