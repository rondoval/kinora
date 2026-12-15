/* SPDX-License-Identifier: LGPL-2.1-or-later */
/*
 * demuxer_timeline.c - a live source's packet times, kept running on where the server's times
 * jump.
 *
 * Every packet says when it is to be decoded and when it is to be shown.  In a live stream
 * these times can jump: the server's encoder was restarted and counts anew, or the server puts
 * in an advertisement or a "no signal" picture that was recorded with times of its own.  A
 * player shows a picture when its clock gets to the picture's time.  If the times jump ahead,
 * it waits, with a frozen picture.
 *
 * FFmpeg can turn a jump back into a huge one ahead.  A transport stream's clock has 33 bits
 * and starts again from 0 every 26.5 hours, so FFmpeg takes a time far below the stream's
 * first one for that, and adds 26.5 hours to it.
 *
 * The remedy is one number, the shift, which is added to the times of all packets.  The caller
 * tells timeline_note() the times of each sound and video packet as they came.  If a packet
 * jumped, the shift changes by as much, and the packet lands where it was expected.
 *
 * What is a jump:
 *
 * - The packet's decode time is more than TIMELINE_JUMP_MOST from the end of its stream's last
 *   packet, and as far from the last packet of any stream.  The second half is for a stream
 *   that only paused, such as the sound during a silent advertisement.  It comes back far from
 *   where it stopped, but next to the other streams, which ran on.
 * - Or it is more than TIMELINE_BACK_MOST before its stream's last packet, as a stream's decode
 *   times only ever go up.
 *
 * After a jump, the first packet of each stream may need a little more.  All streams share the
 * shift, which puts only the stream that jumped first exactly where it was expected.  Another
 * may land somewhat before the place it had got to.  And a picture is shown some time after it
 * is decoded, which differs between encoders: the first new picture may be decoded in time, and
 * still be shown before the last old one.  In both cases the shift grows by what is missing, so
 * that no stream's times step back.
 */
#include <stdlib.h>

#include "demuxer_timeline.h"

/**
 * timeline_forget() - Forget how far a stream has come: its next packet counts as its first.
 * @timeline: the timeline
 * @index:    the stream's number; nothing happens for one of TIMELINE_STREAMS or more
 */
void timeline_forget(struct timeline *timeline, unsigned int index)
{
	if (index < TIMELINE_STREAMS)
		timeline->streams[index] = (struct timeline_stream){
		    .last = TIMELINE_UNKNOWN,
		    .next = TIMELINE_UNKNOWN,
		    .shown_end = TIMELINE_UNKNOWN,
		    .jumps_seen = timeline->jumps,
		};
}

/**
 * timeline_start() - Start a timeline: no shift, no packet seen.
 * @timeline: the timeline
 * @follows:  whether to look for jumps: the source is live, and of a format whose times can jump
 */
void timeline_start(struct timeline *timeline, bool follows)
{
	timeline->follows = follows;
	timeline->shift = 0;
	timeline->last = TIMELINE_UNKNOWN;
	timeline->jumps = 0;
	for (unsigned int index = 0; index < TIMELINE_STREAMS; index++)
		timeline_forget(timeline, index);
}

/**
 * shifted() - A time with the shift added.
 * @timeline: the timeline
 * @time:     the time as it came, or TIMELINE_UNKNOWN
 *
 * Return: the new time, or TIMELINE_UNKNOWN.
 */
static int64_t shifted(const struct timeline *timeline, int64_t time)
{
	return time != TIMELINE_UNKNOWN ? time + timeline->shift : TIMELINE_UNKNOWN;
}

/**
 * jump_of() - How far a packet jumped.
 * @timeline: the timeline
 * @stream:   the packet's stream
 * @decode:   the packet's decode time, shifted
 *
 * A stream's first packet is expected where the last packet of any stream is.
 *
 * Return: how far it is after the place it was expected at, negative for before; 0 when that is no jump.
 */
static int64_t jump_of(const struct timeline *timeline, const struct timeline_stream *stream, int64_t decode)
{
	int64_t expected = stream->next != TIMELINE_UNKNOWN ? stream->next : timeline->last;
	if (expected == TIMELINE_UNKNOWN)
		return 0; /* the source's very first packet */
	bool far = llabs(decode - expected) > TIMELINE_JUMP_MOST && llabs(decode - timeline->last) > TIMELINE_JUMP_MOST;
	bool back = stream->last != TIMELINE_UNKNOWN && decode + TIMELINE_BACK_MOST < stream->last;
	return far || back ? decode - expected : 0;
}

/**
 * lift_of() - How much the shift has to grow for a stream's first packet after a jump not to step back.
 * @stream: the stream
 * @decode: the packet's decode time, shifted
 * @show:   when it is shown, shifted; TIMELINE_UNKNOWN when not known
 *
 * Return: the larger of what is missing to the stream's next decode time, and to the end of what it has shown; 0 when
 * the packet is behind neither.
 */
static int64_t lift_of(const struct timeline_stream *stream, int64_t decode, int64_t show)
{
	int64_t lift = 0;
	if (stream->next != TIMELINE_UNKNOWN && decode < stream->next)
		lift = stream->next - decode;
	if (show != TIMELINE_UNKNOWN && stream->shown_end != TIMELINE_UNKNOWN && show + lift < stream->shown_end)
		lift = stream->shown_end - show;
	return lift;
}

/**
 * stream_advance() - Note how far a stream has come with a packet.
 * @stream:   the stream
 * @decode:   the packet's decode time, shifted
 * @show:     when it is shown, shifted; TIMELINE_UNKNOWN when not known
 * @duration: how long it lasts, 0 when not known
 */
static void stream_advance(struct timeline_stream *stream, int64_t decode, int64_t show, int64_t duration)
{
	stream->last = decode;
	stream->next = decode + duration;
	if (show != TIMELINE_UNKNOWN && (stream->shown_end == TIMELINE_UNKNOWN || show + duration > stream->shown_end))
		stream->shown_end = show + duration;
}

/**
 * timeline_note() - Look at a sound or video packet's times, and change the shift when they jumped.
 * @timeline: the timeline; its shift is the one for this packet, and all after it, when this returns
 * @index:    the packet's stream; nothing happens for one of TIMELINE_STREAMS or more
 * @decode:   its decode time as it came; nothing happens for TIMELINE_UNKNOWN
 * @show:     when it is shown, as it came; TIMELINE_UNKNOWN when not known
 * @duration: how long it lasts, 0 when not known
 */
void timeline_note(struct timeline *timeline, unsigned int index, int64_t decode, int64_t show, int64_t duration)
{
	if (!timeline->follows || index >= TIMELINE_STREAMS || decode == TIMELINE_UNKNOWN)
		return;
	struct timeline_stream *stream = &timeline->streams[index];
	int64_t jump = jump_of(timeline, stream, shifted(timeline, decode));
	if (jump != 0)
	{
		timeline->shift -= jump;
		timeline->jumps++;
	}
	if (stream->jumps_seen != timeline->jumps)
		timeline->shift += lift_of(stream, shifted(timeline, decode), shifted(timeline, show));
	stream->jumps_seen = timeline->jumps;
	stream_advance(stream, shifted(timeline, decode), shifted(timeline, show), duration);
	timeline->last = stream->last;
}
