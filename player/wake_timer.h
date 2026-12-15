/* SPDX-License-Identifier: MPL-2.0 */
/*
 * wake_timer.h - a timer that wakes the task that set it, by a signal.
 *
 * The engine sleeps on one until the next picture is due, the front on another for its ticks.  It
 * is one request to timer.device: one task opens, starts and closes it, and one wake-up is asked for
 * at a time.
 */
#ifndef KINORA_WAKE_TIMER_H
#define KINORA_WAKE_TIMER_H

#include <exec/ports.h>
#include <devices/timer.h>
#include <libraries/videocodec.h>

struct wake_timer
{
	struct MsgPort *port;        /* where the request comes back when the time is up */
	struct timerequest *request; /* the request */
	BOOL device_open;            /* timer.device is open on it */
	BOOL running;                /* the request is out, or back and not yet taken by wake_timer_ran_out() */
};

BOOL wake_timer_open(struct wake_timer *timer);
void wake_timer_close(struct wake_timer *timer);
ULONG wake_timer_signal(const struct wake_timer *timer);
void wake_timer_start(struct wake_timer *timer, VCTime delay);
BOOL wake_timer_ran_out(struct wake_timer *timer);

#endif /* KINORA_WAKE_TIMER_H */
