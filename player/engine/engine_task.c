/* SPDX-License-Identifier: MPL-2.0 */
/*
 * engine_task.c - the engine's task: its start, its loop and its end.
 *
 * The task sleeps until one of five things happens: the front sends a command,
 * the video decoder signals, the sound output has room again, the reader
 * signals, or the timer set for the next picture runs out.  Whatever woke it,
 * it does the commands there are (engine_command.c) and then makes one pass
 * over the film (film_pass()).
 *
 * The task does not wait inside a pass or a command, as the pictures would stop
 * meanwhile: what can take long with a film the reader does (engine_reader.c).
 * It waits in two places only: when a film closes, until the reader is gone,
 * and for the disk while it reads a font or a SubRip file, which are small.
 */
#include <dos/dos.h>
#include <dos/dostags.h>
#include <proto/exec.h>
#include <proto/dos.h>

#include "engine_private.h"
#include "engine_command.h"
#include "trace.h"

#define TASK_STACK (512 * 1024)    /* the audio decoders run on the engine's stack */
#define TASK_PRIORITY 1            /* below ahi.device's unit process (2): held up by the engine's work, AHI would stop
                                      playing linked writes */
#define WAKE_LONGEST 500000        /* microseconds: the longest the timer sleeps for a picture, as the clock may be
                                      corrected meanwhile */

/**
 * engine_wake_in() - Set the timer to wake the engine.
 * @engine: the engine
 * @delay:  microseconds from now
 *
 * A timer already set for an earlier time is left alone; one set for later is set again.
 */
void engine_wake_in(struct engine *engine, VCTime delay)
{
	if (delay > WAKE_LONGEST)
		delay = WAKE_LONGEST;
	VCTime wake_time = clock_wall() + delay;
	if (engine->timer.running && engine->wake_time <= wake_time)
		return;
	wake_timer_start(&engine->timer, delay);
	engine->wake_time = wake_time;
}

/**
 * task_setup() - Get what the engine's task needs: its signals, its port, the timer and the subtitles.
 * @engine: the engine
 *
 * Return: TRUE, FALSE when something could not be had.
 */
static BOOL task_setup(struct engine *engine)
{
	engine->video_signal = AllocSignal(-1);
	engine->audio_signal = AllocSignal(-1);
	engine->reader_signal = AllocSignal(-1);
	InitSemaphore(&engine->queue_lock);
	engine->port = CreateMsgPort();
	engine->subtitles = subtitles_open();
	engine->subtitle_index = ENGINE_TRACK_OFF;
	BOOL has_signals = engine->video_signal != -1 && engine->audio_signal != -1 && engine->reader_signal != -1;
	return has_signals && engine->port != NULL && engine->subtitles != NULL && wake_timer_open(&engine->timer);
}

/**
 * task_cleanup() - Let go of what task_setup() got, as far as it got.
 * @engine: the engine, no file open
 */
static void task_cleanup(struct engine *engine)
{
	wake_timer_close(&engine->timer);
	if (engine->port != NULL)
		DeleteMsgPort(engine->port);
	subtitles_close(engine->subtitles);
	FreeSignal(engine->reader_signal);
	FreeSignal(engine->audio_signal);
	FreeSignal(engine->video_signal);
}

/**
 * task_loop() - The engine's loop: sleep, do the front's commands, make a pass over the film.
 * @engine: the engine
 *
 * Return: the COMMAND_END message, still to be answered.
 */
static struct Message *task_loop(struct engine *engine)
{
	struct MsgPort *control = engine->port;
	ULONG signals = 1UL << control->mp_SigBit | 1UL << engine->video_signal | 1UL << engine->audio_signal |
	                1UL << engine->reader_signal | wake_timer_signal(&engine->timer);
	for (;;)
	{
		Wait(signals);
		struct engine_message *message;
		while ((message = (struct engine_message *)GetMsg(control)) != NULL)
		{
			if (message->command == COMMAND_END)
				return &message->message;
			command_do(engine, message);
			ReplyMsg(&message->message);
		}
		if (wake_timer_ran_out(&engine->timer))
			TRACE_WOKE(engine->wake_time, clock_wall());
		film_pass(engine);
	}
}

/**
 * task_entry() - The engine's task: set up, answer the start, serve until the end command, let go, answer it.
 */
static void task_entry(void)
{
	struct MsgPort *own = &((struct Process *)FindTask(NULL))->pr_MsgPort; /* for the start; from then on dos.library's */
	WaitPort(own);
	struct engine_message *start = (struct engine_message *)GetMsg(own);
	struct engine *engine = start->with.engine;
	struct Message *last = &start->message; /* what is answered when the task is gone */
	TRACE_WATCH();
	BOOL ready = task_setup(engine);
	start->result = ready ? 0 : ENGINE_ERR_NOMEM;
	if (ready)
	{
		ReplyMsg(&start->message);
		last = task_loop(engine);
		film_unload(engine);
		FreeVec(engine->playlist_text); /* one the front did not take */
		video_place(engine, NULL);
	}
	task_cleanup(engine);
	TRACE_UNWATCH();
	Forbid(); /* until the task is gone: the front frees what it runs on */
	ReplyMsg(last);
}

/**
 * engine_task_start() - Start the engine's task.
 *
 * It waits for the first message at its process's own port, which names the engine it serves, and answers that once it
 * is ready or has failed to get what it needs (engine_start()).
 *
 * Return: its process, NULL when that could not be made.
 */
struct Process *engine_task_start(void)
{
	return CreateNewProcTags(NP_Entry, (ULONG)task_entry, NP_Name, (ULONG) "Kinora engine", NP_StackSize, TASK_STACK,
	                         NP_Priority, TASK_PRIORITY, TAG_DONE);
}
