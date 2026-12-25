/* SPDX-License-Identifier: MPL-2.0 */
/*
 * trace.h - where the engine's time goes, printed on Emu68's debug port.
 *
 * Only a build made with KINORA_TRACE (player/CMakeLists.txt) has any of this; it
 * is for diagnosis and never goes into a release.  In every other build the
 * macros below are empty and trace.c is not compiled.
 *
 * Every two seconds it prints emu68-common's perf slots, which
 * scripts/perf-report.py there reads.  In between it prints a note
 *
 *   - for a video packet whose time jumps from the one before, since a film's
 *     times can be wrong;
 *   - for each picture dropped, with what the engine's task did since the
 *     picture before: it ran, it was preempted (ready to run while another task
 *     had the CPU), or it waited.  Exec's switch hooks (tc_Switch, tc_Launch)
 *     measure that.
 */
#ifndef KINORA_TRACE_H
#define KINORA_TRACE_H

/* What is timed: the slots of the [kinora] report */
enum trace_slot
{
	TRACE_READ,         /* one DMX_ReadPacket() */
	TRACE_AUDIO,        /* a pass's sound decoding */
	TRACE_VIDEO,        /* a pass's pictures: decoder, queue, display */
	TRACE_PASS,         /* a whole pass */
	TRACE_ARRIVED,      /* a picture from the decoder, its time still to come: how early */
	TRACE_ARRIVED_LATE, /* a picture from the decoder, its time gone: how late */
	TRACE_SHOWN,        /* a picture shown: how far behind the clock */
	TRACE_DROPPED,      /* a picture dropped: how far behind the clock */
	TRACE_FLIP,         /* the flipper's ScrollVPort() */
	TRACE_WOKE,         /* the engine woken by its timer: how long after the time it was set for */
	TRACE_PREEMPTED,    /* a picture shown or dropped: how long the engine was preempted since the one before */
	TRACE_SLOTS,        /* the last: the slots before it */
};

#ifdef KINORA_TRACE
#include <exec/types.h>
#include <libraries/videocodec.h>
/* emu68-common's headers stay in trace.c: their struct clock is another than the film's (clock.h) */
#define TRACE_OPEN() trace_open()
#define TRACE_T0(var) ULONG var = trace_now()
#define TRACE_ADD(slot, var) trace_add((slot), trace_now() - (var))
#define TRACE_VALUE(slot, us) trace_add((slot), (ULONG)(us)) /* a value, not a time taken */
#define TRACE_READ_ADD(var) trace_read_add(trace_now() - (var))
#define TRACE_PACKET(pts, dts) trace_packet((pts), (dts))
#define TRACE_WATCH() trace_watch()
#define TRACE_UNWATCH() trace_unwatch()
#define TRACE_WOKE(due, now) trace_woke((due), (now))
#define TRACE_TAKEN(shown, pts, now) trace_taken((shown), (pts), (now))
BOOL trace_open(void);
ULONG trace_now(void);
void trace_add(enum trace_slot slot, ULONG us);
void trace_read_add(ULONG us);
void trace_report(void);
void trace_packet(VCTime pts, VCTime dts);
void trace_watch(void);
void trace_unwatch(void);
void trace_woke(VCTime due, VCTime now);
void trace_taken(BOOL shown, VCTime pts, VCTime now);
#else
#define TRACE_OPEN() TRUE
#define TRACE_T0(var) ((void)0)
#define TRACE_ADD(slot, var) ((void)0)
#define TRACE_VALUE(slot, us) ((void)0)
#define TRACE_READ_ADD(var) ((void)0)
#define TRACE_PACKET(pts, dts) ((void)0)
#define TRACE_WATCH() ((void)0)
#define TRACE_UNWATCH() ((void)0)
#define TRACE_WOKE(due, now) ((void)0)
#define TRACE_TAKEN(shown, pts, now) ((void)0)
#define trace_report() ((void)0)
#endif

#endif /* KINORA_TRACE_H */
