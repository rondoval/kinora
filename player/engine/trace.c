/* SPDX-License-Identifier: MPL-2.0 */
/*
 * trace.c - the engine's perf slots, their report and the notes between
 * (trace.h); built only with KINORA_TRACE.
 */
#include <stdio.h>

#include <debug.h>
#include <devtree.h>
#include <exec/tasks.h>
#include <perf.h>
#include <proto/exec.h>
#include <timing.h>

#include "trace.h"
#include "time_units.h"

#define REPORT_EVERY 2000000u /* microseconds between two reports */
#define PACKET_JUMP 1000000   /* microseconds: a video packet's time further than this from the last one's is noted */

static const char *const slot_names[TRACE_SLOTS] = {
    [TRACE_READ] = "read",
    [TRACE_AUDIO] = "audio",
    [TRACE_VIDEO] = "video",
    [TRACE_PASS] = "pass",
    [TRACE_ARRIVED] = "arrived_early",
    [TRACE_ARRIVED_LATE] = "arrived_late",
    [TRACE_SHOWN] = "shown_behind",
    [TRACE_DROPPED] = "dropped_behind",
    [TRACE_FLIP] = "flip",
    [TRACE_WOKE] = "woke_late",
    [TRACE_PREEMPTED] = "preempted",
};

static const u32 read_bounds[] = {1000, 2000, 4000, 8000, 16000, 32000, 64000, 128000}; /* microseconds */
#define READ_BOUNDS (sizeof(read_bounds) / sizeof(read_bounds[0]))

static struct perf_counter slots[TRACE_SLOTS];
static u32 read_buckets[READ_BOUNDS + 1];
static u32 reported_at;

static struct clock trace_clock; /* what every time here is read from; trace_open() finds it */
static struct perf trace_perf = {&trace_clock, "kinora", slot_names, slots, TRACE_SLOTS};
static struct perf_hist trace_reads = {"kinora", "read", read_bounds, read_buckets, READ_BOUNDS};

/**
 * trace_open() - Find the clock the times are read from; before anything else here is called.
 *
 * Return: TRUE, FALSE when the device tree has none; that is printed.
 */
BOOL trace_open(void)
{
	APTR tree = OpenResource((CONST_STRPTR) "devicetree.resource");
	if (tree != NULL && CDT_GetClock(tree, &trace_clock))
		return TRUE;
	printf("Kinora's trace build needs the device tree's clock\n");
	return FALSE;
}

/**
 * trace_now() - The time, for a stage's start and end.
 *
 * Return: microseconds; they wrap.
 */
ULONG trace_now(void)
{
	return get_time(&trace_clock);
}

/**
 * trace_add() - Count a time or a value in a slot.
 * @slot: the slot
 * @us:   microseconds
 */
void trace_add(enum trace_slot slot, ULONG us)
{
	PERF_ADD(&trace_perf, slot, get_time(&trace_clock) - us);
}

/**
 * trace_read_add() - Count a read in the reads' spread.
 * @us: how long it took
 */
void trace_read_add(ULONG us)
{
	PERF_HIST_ADD(&trace_reads, us);
}

/**
 * trace_report() - Print the slots and the reads' spread, every REPORT_EVERY.
 *
 * Called from the engine's passes; the flipper only adds to its own slot.
 */
void trace_report(void)
{
	u32 now = get_time(&trace_clock);
	if (now - reported_at < REPORT_EVERY)
		return;
	reported_at = now;
	perf_report(&trace_perf);
	perf_hist_report(&trace_reads);
}

/**
 * jumped() - Whether a time lies more than PACKET_JUMP from the one before it.
 * @before: the time before, VC_TIME_UNKNOWN for none
 * @time:   the time, likewise
 *
 * Return: TRUE when both are known and that far apart.
 */
static BOOL jumped(VCTime before, VCTime time)
{
	if (before == VC_TIME_UNKNOWN || time == VC_TIME_UNKNOWN)
		return FALSE;
	return time - before > PACKET_JUMP || before - time > PACKET_JUMP;
}

/**
 * milliseconds() - A time as a note prints it.
 * @time: the time
 *
 * Return: whole milliseconds, -1 for VC_TIME_UNKNOWN.
 */
static long milliseconds(VCTime time)
{
	return time != VC_TIME_UNKNOWN ? (long)(time / MICROSECONDS_PER_MILLISECOND) : -1L;
}

/**
 * trace_packet() - Note a video packet whose times jump from the last known ones.
 * @pts: when its picture is shown, VC_TIME_UNKNOWN for none
 * @dts: when it is decoded, likewise
 *
 * The reader calls this for every video packet it queues.
 */
void trace_packet(VCTime pts, VCTime dts)
{
	static VCTime pts_before = VC_TIME_UNKNOWN;
	static VCTime dts_before = VC_TIME_UNKNOWN;
	if (jumped(pts_before, pts) || jumped(dts_before, dts))
		KprintfP("[kinora] video packet jumps: pts %ld -> %ld ms, dts %ld -> %ld ms\n", milliseconds(pts_before),
		         milliseconds(pts), milliseconds(dts_before), milliseconds(dts));
	if (pts != VC_TIME_UNKNOWN)
		pts_before = pts;
	if (dts != VC_TIME_UNKNOWN)
		dts_before = dts;
}

/* ---- the engine's task, watched -------------------------------------------------- */

static struct Task *watched; /* the engine's task */

/* Its last switch away from the CPU, for the hook that sees it come back */
static u32 switched_at;      /* when that was */
static UBYTE switched_state; /* its tc_State then: TS_READY when it was preempted, TS_WAIT in Wait() */

/* What it did since the last picture was shown or dropped; the hooks add to it */
static volatile struct
{
	u32 from;            /* when that picture was */
	u32 preempted_us;    /* preempted, all together */
	u32 preempted_count; /* how often */
	u32 waited_us;       /* in Wait(), all together */
	LONG woke_late_us;   /* how late the timer last woke it, -1 for not at all */
} since_picture;

void trace_switched(void);
void trace_launched(void);

/**
 * trace_switched() - The engine's task loses the CPU: tc_Switch, through trace_switch_entry.
 */
__attribute__((used)) void trace_switched(void)
{
	switched_at = get_time(&trace_clock);
	switched_state = watched->tc_State;
}

/**
 * trace_launched() - The engine's task gets the CPU back: tc_Launch, through trace_launch_entry.
 */
__attribute__((used)) void trace_launched(void)
{
	u32 away = get_time(&trace_clock) - switched_at;
	if (switched_state == TS_READY)
	{
		since_picture.preempted_us += away;
		since_picture.preempted_count++;
	}
	else if (switched_state == TS_WAIT)
	{
		since_picture.waited_us += away;
	}
	switched_state = 0;
}

/* Exec calls the hooks from its dispatcher, in supervisor mode, and wants every register kept */
void trace_switch_entry(void);
void trace_launch_entry(void);
__asm__("	.text\n"
        "	.even\n"
        "	.globl	_trace_switch_entry\n"
        "_trace_switch_entry:\n"
        "	movem.l	%d0-%d1/%a0-%a1,-(%sp)\n"
        "	jsr	_trace_switched\n"
        "	movem.l	(%sp)+,%d0-%d1/%a0-%a1\n"
        "	rts\n"
        "	.globl	_trace_launch_entry\n"
        "_trace_launch_entry:\n"
        "	movem.l	%d0-%d1/%a0-%a1,-(%sp)\n"
        "	jsr	_trace_launched\n"
        "	movem.l	(%sp)+,%d0-%d1/%a0-%a1\n"
        "	rts\n");

/**
 * since_picture_start() - Begin the time since a picture anew.
 */
static void since_picture_start(void)
{
	since_picture.from = get_time(&trace_clock);
	since_picture.preempted_us = 0;
	since_picture.preempted_count = 0;
	since_picture.waited_us = 0;
	since_picture.woke_late_us = -1;
}

/**
 * trace_watch() - Watch the calling task, the engine's, through exec's switch hooks.
 */
void trace_watch(void)
{
	watched = FindTask(NULL);
	since_picture_start();
	Disable();
	watched->tc_Switch = (APTR)trace_switch_entry;
	watched->tc_Launch = (APTR)trace_launch_entry;
	watched->tc_Flags |= TF_SWITCH | TF_LAUNCH;
	Enable();
}

/**
 * trace_unwatch() - Take the switch hooks off the engine's task, before it ends.
 */
void trace_unwatch(void)
{
	Disable();
	watched->tc_Flags &= (UBYTE)~(TF_SWITCH | TF_LAUNCH);
	Enable();
}

/**
 * trace_woke() - The engine's timer woke it: count how late.
 * @due: when it was set for, clock_wall()
 * @now: clock_wall()
 */
void trace_woke(VCTime due, VCTime now)
{
	LONG late = now > due ? (LONG)(now - due) : 0;
	TRACE_VALUE(TRACE_WOKE, late);
	since_picture.woke_late_us = late;
}

/**
 * trace_taken() - A picture was shown or dropped: count how late it was, and note a drop.
 * @shown: it was shown
 * @pts:   its time, VC_TIME_UNKNOWN for none
 * @now:   the film's time
 *
 * The note splits the time since the picture before into the engine's running, preempted and
 * waiting.  A wait lasts until the engine has the CPU again, so it hides a preemption right after the
 * signal that ended it; the timer's lateness shows that one.
 */
void trace_taken(BOOL shown, VCTime pts, VCTime now)
{
	u32 late = pts != VC_TIME_UNKNOWN && now > pts ? (u32)(now - pts) : 0;
	u32 since = get_time(&trace_clock) - since_picture.from;
	u32 preempted = since_picture.preempted_us;
	u32 waited = since_picture.waited_us;
	TRACE_VALUE(shown ? TRACE_SHOWN : TRACE_DROPPED, late);
	TRACE_VALUE(TRACE_PREEMPTED, preempted);
	if (!shown)
		KprintfP("[kinora] dropped %lu us late; %lu us since the picture before: running %ld, "
		         "preempted %lu (%lu times), waiting %lu; timer %ld us late\n",
		         late, since, (long)(since - preempted - waited), preempted, since_picture.preempted_count, waited,
		         since_picture.woke_late_us);
	since_picture_start();
}
