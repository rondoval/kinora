/* SPDX-License-Identifier: LGPL-2.1-or-later */
/*
 * demuxer_timeline.h - a live source's packet times, kept running on where the server's times
 * jump (demuxer_timeline.c says why they do).
 *
 * All times are microseconds.  Plain C without Amiga or FFmpeg calls: the host tests
 * (tests/host/timeline_test.c) run it.
 */
#ifndef DEMUXER_TIMELINE_H
#define DEMUXER_TIMELINE_H

#include <stdbool.h>
#include <stdint.h>

#include "time_units.h"

#define TIMELINE_STREAMS 32u       /* the streams a timeline keeps, numbered from 0 */
#define TIMELINE_UNKNOWN INT64_MIN /* a time that is not known */
/* A packet further than this from where it was expected jumped */
#define TIMELINE_JUMP_MOST (10 * MICROSECONDS_PER_SECOND)
/* So did one further than this before its stream's last packet */
#define TIMELINE_BACK_MOST (MICROSECONDS_PER_SECOND / 10)

/* How far one stream has come.  The times have the shift in them */
struct timeline_stream
{
	int64_t last;            /* its last packet's decode time, TIMELINE_UNKNOWN before the first */
	int64_t next;            /* where the next packet's decode time is expected: the end of the last one */
	int64_t shown_end;       /* the latest time any of its packets is shown until, TIMELINE_UNKNOWN before the first */
	unsigned int jumps_seen; /* timeline.jumps at its last packet: when they differ, this stream is new to the jump */
};

/* A live source's times */
struct timeline
{
	bool follows;       /* whether jumps are looked for at all; if not, the shift stays 0 */
	int64_t shift;      /* what has to be added to the times of every packet, of all streams */
	int64_t last;       /* the last packet's decode time, of any stream, the shift in it; TIMELINE_UNKNOWN before one */
	unsigned int jumps; /* how many jumps were found */
	struct timeline_stream streams[TIMELINE_STREAMS]; /* each stream, by its number */
};

void timeline_start(struct timeline *timeline, bool follows);
void timeline_forget(struct timeline *timeline, unsigned int index);
void timeline_note(struct timeline *timeline, unsigned int index, int64_t decode, int64_t show, int64_t duration);

#endif /* DEMUXER_TIMELINE_H */
