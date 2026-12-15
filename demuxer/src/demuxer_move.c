/* SPDX-License-Identifier: LGPL-2.1-or-later */
/*
 * demuxer_move.c - moves in the film: DMX_Seek().
 *
 * A film is played on from a key frame, a picture decoded without any other.  Most files have an
 * index that says where each of them is, and FFmpeg goes by it.
 *
 * Transport and programme streams, a TV channel's and a DVD's, have none.  FFmpeg finds a time in
 * them by trying places in the file until the packets there have that time, and so lands between
 * two key frames.  The last one before the time is then looked for here:
 *
 * 1. Land LOOK_BACK_FIRST before the time, and read on up to the time.  The last key frame on the
 *    way is the one.
 * 2. If there was none, the key frames are further apart: land LOOK_BACK_GROWTH times as far
 *    before the time, and read again.
 * 3. Move to the packet of the stream before the one the key frame starts in.  A picture can start
 *    in the middle of a packet, behind the end of another.  Read from that packet on, the end
 *    would pass for a picture of its own, and take the key frame's time.  The pictures before the
 *    key frame are dropped then, as after every move (demuxer_packets.c).
 *
 * With no key frame up to LOOK_BACK_MOST before the time, the film goes on from where FFmpeg lands
 * for the time itself, and its video from the first key frame after it.
 *
 * Everything here runs under FFmpeg's lock (demuxer_private.h has the reason).
 */
#include <string.h>

#include "demuxer_private.h"

/* In microseconds.  TV channels send a key frame every second or two, other encoders every ten seconds at most */
#define LOOK_BACK_FIRST 1000000
#define LOOK_BACK_GROWTH 4
#define LOOK_BACK_MOST 16000000
#define SOUND_AHEAD_MOST 1000000 /* how far the sound may lie ahead of the picture of the same time in a file */

/**
 * source_land() - Have FFmpeg move, and forget everything read from the old place.
 * @source: the source
 * @place:  a time in microseconds as the file counts it, or a position in bytes with AVSEEK_FLAG_BYTE
 * @flags:  AVSEEK_FLAG_*
 *
 * Return: 0; DMXERR_SEEK when the file or its handler cannot go there, or why it could not be read.
 */
static LONG source_land(struct DMXSource *source, int64_t place, int flags)
{
	int result = av_seek_frame(source->format, -1, place, flags);
	if (result < 0 || source_break_kept(source))
		return source_failure(source, DMXERR_SEEK);
	packets_restart(source);
	return 0;
}

/**
 * key_frame_until() - Whether a packet of the video is a key frame shown by a time.
 * @packet: the packet
 * @stream: its stream
 * @time:   the time
 *
 * Return: TRUE if it is one.
 */
static BOOL key_frame_until(const AVPacket *packet, const AVStream *stream, VCTime time)
{
	VCTime shown = time_of(packet->pts, stream->time_base);
	return (packet->flags & AV_PKT_FLAG_KEY) != 0 && shown != VC_TIME_UNKNOWN && shown <= time;
}

/**
 * time_reached() - Whether a packet shows that the video has been read up to a time.
 * @packet: the packet
 * @stream: its stream
 * @time:   the time
 *
 * A picture decoded after the time shows it.  Where the video has a gap, or has ended, the sound tells.
 *
 * Return: TRUE if it does.
 */
static BOOL time_reached(const AVPacket *packet, const AVStream *stream, VCTime time)
{
	VCTime decoded = time_of(packet->dts, stream->time_base);
	switch (stream->codecpar->codec_type)
	{
	case AVMEDIA_TYPE_VIDEO:
		return decoded > time;
	case AVMEDIA_TYPE_AUDIO:
		return decoded > time + SOUND_AHEAD_MOST;
	default:
		return FALSE;
	}
}

/**
 * key_frame_search() - Read on up to a time, and note where the last key frame on the way is.
 * @source: the source, landed before the time
 * @time:   the time
 * @place:  gets the position in the file to read the key frame from; left alone when there was none
 *
 * The packet where the source landed has the end of a picture in it, which takes the next one's time.  So a key frame
 * counts only after a second packet, and one missed here is found from further back.
 *
 * Return: 0, also when the film ended or is damaged on the way; else why it could not be read.
 */
static LONG key_frame_search(struct DMXSource *source, VCTime time, int64_t *place)
{
	AVPacket *packet = av_packet_alloc();
	if (packet == NULL)
		return DMXERR_NOMEM;
	LONG error = 0;
	int64_t last = avio_tell(source->format->pb); /* where the last picture's packet starts; at first, where the source is */
	int64_t before = last;                        /* where the one before that starts: several pictures can share one */
	for (BOOL reached = FALSE; !reached && (error = packet_next(source, packet)) == 0; av_packet_unref(packet))
	{
		const AVStream *stream = source->format->streams[packet->stream_index];
		reached = time_reached(packet, stream, time);
		if (stream->codecpar->codec_type != AVMEDIA_TYPE_VIDEO)
			continue;
		if (packet->pos >= 0 && packet->pos != last)
		{
			before = last;
			last = packet->pos;
		}
		if (before != last && key_frame_until(packet, stream, time))
			*place = before;
	}
	av_packet_free(&packet);
	return error == DMXERR_END || error == DMXERR_FORMAT ? 0 : error;
}

/**
 * key_frame_before() - Find the last key frame at or before a time, in a film without an index.
 * @source: the source
 * @time:   the time
 * @place:  gets the position in the file to read it from, the film's start when no key frame comes before the time;
 *          left alone when there is none near enough
 *
 * The film's start is found by its position, not by its time: FFmpeg goes by the time a picture is decoded, and the
 * first one is decoded before the film's first time, when it is shown.
 *
 * Return: 0, or why the film could not be read.
 */
static LONG key_frame_before(struct DMXSource *source, VCTime time, int64_t *place)
{
	for (VCTime back = LOOK_BACK_FIRST; *place < 0 && back <= LOOK_BACK_MOST; back *= LOOK_BACK_GROWTH)
	{
		BOOL from_start = time <= back;
		LONG error = from_start ? source_land(source, 0, AVSEEK_FLAG_BYTE)
		                        : source_land(source, source->start + time - back, AVSEEK_FLAG_BACKWARD);
		if (error == 0)
			error = key_frame_search(source, time, place);
		if (error != 0)
			return error;
		if (from_start && *place < 0)
			*place = 0;
	}
	return 0;
}

/**
 * index_missing() - Whether FFmpeg has only the packets' times to find a place by.
 * @source: the source
 *
 * Return: TRUE for a transport stream and a programme stream.
 */
static BOOL index_missing(const struct DMXSource *source)
{
	const char *format = source->format->iformat->name;
	return strcmp(format, "mpegts") == 0 || strcmp(format, "mpeg") == 0;
}

/**
 * source_seek() - Move to a key frame near a time.
 * @source: the source
 * @time:   the time
 * @flags:  DMXSEEK_*
 *
 * The failures before the move are forgotten, a break among them.  FFmpeg's I/O context keeps the error of a failed
 * read, and would give it in place of the film's end: it is cleared too.  The next packet's time tells where the source
 * went.
 *
 * Return: 0; DMXERR_SEEK when the file or its handler cannot go there; DMXERR_FILE when the file could not be read; from
 * the network also DMXERR_BREAK, DMXERR_NETWORK or DMXERR_NOMEM.
 */
LONG source_seek(struct DMXSource *source, VCTime time, ULONG flags)
{
	selection_take(source);
	source->failure = 0;
	source->io->error = 0;
	if (flags == DMXSEEK_After)
		return source_land(source, source->start + time, 0);
	int64_t place = -1;
	if (index_missing(source) && video_selected(source))
	{
		LONG error = key_frame_before(source, time, &place);
		if (error != 0)
			return error;
	}
	if (place >= 0)
		return source_land(source, place, AVSEEK_FLAG_BYTE);
	return source_land(source, source->start + time, AVSEEK_FLAG_BACKWARD);
}
