/* SPDX-License-Identifier: MPL-2.0 */
/*
 * wake_timer.c - a timer that wakes the task that set it (wake_timer.h).
 */
#include <proto/exec.h>

#include "time_units.h"
#include "wake_timer.h"

/**
 * wake_timer_open() - Get the timer ready for the calling task.
 * @timer: the timer, all zeros
 *
 * Return: TRUE, or FALSE when something could not be had; wake_timer_close() frees the rest.
 */
BOOL wake_timer_open(struct wake_timer *timer)
{
	timer->port = CreateMsgPort();
	if (timer->port == NULL)
		return FALSE;
	timer->request = (struct timerequest *)CreateIORequest(timer->port, sizeof(*timer->request));
	if (timer->request == NULL)
		return FALSE;
	timer->device_open = OpenDevice((CONST_STRPTR)TIMERNAME, UNIT_MICROHZ, &timer->request->tr_node, 0) == 0;
	return timer->device_open;
}

/**
 * request_take_back() - Stop the request if it is still out, and take it from its port.
 * @timer: the timer, running
 */
static void request_take_back(struct wake_timer *timer)
{
	AbortIO(&timer->request->tr_node); /* one that has come back already is left as it is */
	WaitIO(&timer->request->tr_node);
	timer->running = FALSE;
}

/**
 * wake_timer_close() - Stop the timer and free what it has, as far as wake_timer_open() got.
 * @timer: the timer
 */
void wake_timer_close(struct wake_timer *timer)
{
	if (timer->running)
		request_take_back(timer);
	if (timer->device_open)
		CloseDevice(&timer->request->tr_node);
	if (timer->request != NULL)
		DeleteIORequest(&timer->request->tr_node);
	if (timer->port != NULL)
		DeleteMsgPort(timer->port);
	*timer = (struct wake_timer){0};
}

/**
 * wake_timer_signal() - The signal the task gets when the time is up.
 * @timer: the timer, open
 *
 * Return: its mask, for Wait().
 */
ULONG wake_timer_signal(const struct wake_timer *timer)
{
	return 1UL << timer->port->mp_SigBit;
}

/**
 * wake_timer_start() - Have the task woken once, after a while.
 * @timer: the timer, open; a wake-up asked for before and still to come is given up
 * @delay: microseconds from now
 */
void wake_timer_start(struct wake_timer *timer, VCTime delay)
{
	if (timer->running)
		request_take_back(timer);
	timer->request->tr_node.io_Command = TR_ADDREQUEST;
	timer->request->tr_time.tv_secs = (ULONG)(delay / MICROSECONDS_PER_SECOND);
	timer->request->tr_time.tv_micro = (ULONG)(delay % MICROSECONDS_PER_SECOND);
	SendIO(&timer->request->tr_node);
	timer->running = TRUE;
}

/**
 * wake_timer_ran_out() - Whether the time is up.
 * @timer: the timer, open
 *
 * Return: TRUE once for each wake_timer_start(), after its time; FALSE before, and with the timer not started.
 */
BOOL wake_timer_ran_out(struct wake_timer *timer)
{
	if (!timer->running || CheckIO(&timer->request->tr_node) == NULL)
		return FALSE;
	WaitIO(&timer->request->tr_node);
	timer->running = FALSE;
	return TRUE;
}
