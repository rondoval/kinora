/* SPDX-License-Identifier: MPL-2.0 */
/*
 * audio_out.c - the player's sound (audio_out.h has the model): the
 * engine's calls, and the audio task, which plays what they put into the ring
 * through one of the two ways to AHI (audio_private.h).
 *
 * The engine and the audio task share the ring, the run flag, the volume,
 * the delay and the chunks' times under one semaphore.  The task is started
 * and ended with one message: it answers it when AHI is open (or did not
 * open), and again, sent a second time, when it has let go of everything.
 * The start comes to the task's pr_MsgPort, before it calls anything; the
 * end to a port of its own.  pr_MsgPort is dos.library's: AHI reads its
 * prefs and loads its drivers in the task, and a message arriving there in
 * the middle of that ends in "unexpected packet received".
 */
#include <string.h>
#include <exec/memory.h>
#include <dos/dos.h>
#include <dos/dostags.h>
#include <devices/ahi.h>
#include <proto/exec.h>
#include <proto/dos.h>

#include "audio_private.h"

#define RING_PART_OF_SECOND 2 /* the ring holds half a second */
#define TASK_PRIORITY 10      /* above the priorities AmiKit's Executive moves tasks between */
#define TASK_STACK 16384
#define STALL_TIME 2000000    /* microseconds without a block coming back from AHI, or a buffer starting, after which AHI is started anew */

/**
 * chunk_make() - Give a chunk room for its sample frames, silent.
 * @out:   the output, chunk_frames set by the way to AHI taken
 * @chunk: the chunk
 *
 * Return: TRUE, FALSE without memory.
 */
BOOL chunk_make(struct audio_out *out, struct chunk *chunk)
{
	chunk->samples = AllocVec(out->chunk_frames * out->ring.frame_bytes, MEMF_PUBLIC | MEMF_CLEAR);
	chunk->time = VC_TIME_UNKNOWN;
	return chunk->samples != NULL;
}

/**
 * chunk_free() - Free a chunk's room.
 * @chunk: the chunk, made or not
 */
void chunk_free(struct chunk *chunk)
{
	FreeVec(chunk->samples);
	chunk->samples = NULL;
}

/**
 * chunk_fill() - Fill a chunk from the ring, silence for what it cannot give, and tell the engine there is room again.
 * @out:   the output
 * @chunk: the chunk, not with AHI
 */
void chunk_fill(struct audio_out *out, struct chunk *chunk)
{
	ObtainSemaphore(&out->lock);
	chunk->time = VC_TIME_UNKNOWN;
	ULONG frames = out->running ? audio_ring_take(&out->ring, chunk->samples, out->chunk_frames, &chunk->time) : 0;
	ReleaseSemaphore(&out->lock);
	memset((UBYTE *)chunk->samples + frames * out->ring.frame_bytes, 0, (out->chunk_frames - frames) * out->ring.frame_bytes);
	Signal(out->setup.listener, out->setup.signal);
}

/**
 * output_open() - Take AHI: its low-level calls, or ahi.device's writes where the setup shares the unit or those are refused.
 * @out: the output, in the audio task
 *
 * Return: 0, or ahi.device's reason for refusing its writes.
 */
static LONG output_open(struct audio_out *out)
{
	if (!out->setup.shared)
	{
		out->chunk_frames = out->setup.rate / LOW_BUFFERS_A_SECOND;
		out->low_level = low_open(out) == 0;
		if (out->low_level)
			return 0;
		low_close(out);
	}
	out->chunk_frames = out->setup.rate / BLOCKS_A_SECOND;
	return device_open(out);
}

/**
 * task_entry() - The audio task: take AHI, answer, play, let go, answer again.
 */
static void task_entry(void)
{
	struct MsgPort *own = &((struct Process *)FindTask(NULL))->pr_MsgPort; /* for the start only: dos.library's from then on */
	WaitPort(own);
	struct task_message *start = (struct task_message *)GetMsg(own);
	struct audio_out *out = start->out;

	out->control = CreateMsgPort();
	start->error = out->control != NULL ? output_open(out) : ERROR_NO_FREE_STORE;
	struct Message *end = &start->message;
	if (start->error == 0)
	{
		ReplyMsg(&start->message);
		end = out->low_level ? low_play(out, out->control) : device_play(out, out->control);
	}
	if (out->low_level)
		low_close(out);
	else
		device_close(out);
	Forbid(); /* until the task is gone: the engine frees what it runs on */
	DeleteMsgPort(out->control);
	out->control = NULL;
	ReplyMsg(end);
}

/**
 * task_start() - Start the audio task and wait until it has ahi.device.
 * @out: the output
 *
 * Return: 0, or the reason the task did not come up.
 */
static LONG task_start(struct audio_out *out)
{
	out->reply_port = CreateMsgPort();
	if (out->reply_port == NULL)
		return ERROR_NO_FREE_STORE;
	out->task = CreateNewProcTags(NP_Entry, (ULONG)task_entry, NP_Name, (ULONG) "Kinora audio", NP_Priority, TASK_PRIORITY,
	                              NP_StackSize, TASK_STACK, TAG_DONE);
	if (out->task == NULL)
		return ERROR_NO_FREE_STORE;
	out->message.message.mn_ReplyPort = out->reply_port;
	out->message.message.mn_Length = sizeof(out->message);
	out->message.out = out;
	PutMsg(&out->task->pr_MsgPort, &out->message.message);
	WaitPort(out->reply_port);
	GetMsg(out->reply_port);
	if (out->message.error != 0)
		out->task = NULL; /* it answered once and is gone */
	return out->message.error;
}

/**
 * audio_out_open() - Open the sound output and start its task.
 * @setup: the unit, the samples' shape, the clock and whom to signal
 * @error: gets the reason of a refusal: a dos.library or ahi.device error code
 *
 * Return: the output, stopped and empty; NULL when refused.
 */
struct audio_out *audio_out_open(const struct audio_setup *setup, LONG *error)
{
	struct audio_out *out = AllocVec(sizeof(*out), MEMF_PUBLIC | MEMF_CLEAR);
	*error = ERROR_NO_FREE_STORE;
	if (out == NULL)
		return NULL;
	out->setup = *setup;
	out->delay = setup->delay;
	InitSemaphore(&out->lock);
	out->sample_type = setup->channels == AUDIO_SURROUND_CHANNELS ? AHIST_L7_1 : setup->wide ? AHIST_S32S : AHIST_S16S;
	out->chunk_frames = setup->rate / BLOCKS_A_SECOND; /* the larger of the two ways' sizes; the task sets its own */
	out->volume = AUDIO_VOLUME_FULL;
	out->ring.rate = setup->rate;
	out->ring.capacity = setup->rate / RING_PART_OF_SECOND;
	out->ring.frame_bytes = setup->channels * (setup->wide ? sizeof(LONG) : sizeof(WORD));
	out->ring.samples = AllocVec(out->ring.capacity * out->ring.frame_bytes, MEMF_PUBLIC);
	if (out->ring.samples != NULL && out->chunk_frames != 0)
		*error = task_start(out);
	if (*error != 0)
	{
		audio_out_close(out);
		return NULL;
	}
	return out;
}

/**
 * audio_out_close() - End the audio task and free the output.
 * @out: the output, whole or half made; NULL does nothing
 */
void audio_out_close(struct audio_out *out)
{
	if (out == NULL)
		return;
	if (out->task != NULL)
	{
		PutMsg(out->control, &out->message.message);
		WaitPort(out->reply_port);
		GetMsg(out->reply_port);
	}
	if (out->reply_port != NULL)
		DeleteMsgPort(out->reply_port);
	FreeVec(out->ring.samples);
	FreeVec(out);
}

/**
 * audio_out_room() - How much the ring can take.
 * @out: the output
 *
 * Return: sample frames.
 */
ULONG audio_out_room(struct audio_out *out)
{
	ObtainSemaphore(&out->lock);
	ULONG room = audio_ring_room(&out->ring);
	ReleaseSemaphore(&out->lock);
	return room;
}

/**
 * audio_out_queued() - How much the ring holds.
 * @out: the output
 *
 * Return: sample frames not yet handed to AHI.
 */
ULONG audio_out_queued(struct audio_out *out)
{
	return out->ring.capacity - audio_out_room(out);
}

/**
 * audio_out_write() - Put decoded samples into the ring.
 * @out:     the output
 * @samples: the sample frames, in the shape the setup named
 * @frames:  how many
 * @time:    the film's time of the first, VC_TIME_UNKNOWN to follow on from the last
 *
 * Return: how many were taken: all, or as many as the ring had room for.
 */
ULONG audio_out_write(struct audio_out *out, CONST_APTR samples, ULONG frames, VCTime time)
{
	ObtainSemaphore(&out->lock);
	ULONG taken = audio_ring_write(&out->ring, samples, frames, time);
	ReleaseSemaphore(&out->lock);
	return taken;
}

/**
 * audio_out_watch() - See that AHI still plays, and have the audio task start it anew when it does not.
 * @out: the output
 *
 * Called by the engine on its passes.  The audio task gives AHI silence
 * when there is nothing to play, so its chunks come back, or start, all the
 * time.
 */
void audio_out_watch(struct audio_out *out)
{
	VCTime now = clock_wall();
	if (out->watch.chunks_done != out->watch.seen_done || out->watch.seen_at == 0)
	{
		out->watch.seen_done = out->watch.chunks_done;
		out->watch.seen_at = now;
	}
	else if (now - out->watch.seen_at > STALL_TIME)
	{
		out->watch.seen_at = now;
		out->watch.step = RESTART_ASKED;
		Signal(&out->task->pr_Task, RESTART_SIGNAL);
	}
}

/**
 * audio_out_counts() - What the output has done, for the statistics.
 * @out:      the output
 * @chunks:   gets the chunks AHI played: blocks that came back, or buffers that started
 * @restarts: gets the times AHI was started anew because none did
 * @step:     gets how far the last of those got: an enum restart_step, RESTART_DONE when it was done
 */
void audio_out_counts(const struct audio_out *out, ULONG *chunks, ULONG *restarts, ULONG *step)
{
	*chunks = out->watch.chunks_done;
	*restarts = out->watch.restarts;
	*step = out->watch.step;
}

/**
 * audio_out_low_level() - Whether the sound goes through AHI's low-level calls, at the file's level.
 * @out: the output
 *
 * Return: TRUE for the low-level calls, FALSE for ahi.device's writes.
 */
BOOL audio_out_low_level(const struct audio_out *out)
{
	return out->low_level;
}

/**
 * audio_out_run() - Play what the ring holds, or silence.
 * @out: the output
 * @run: play
 *
 * What AHI already holds, 80 ms at most, is heard either way.
 */
void audio_out_run(struct audio_out *out, BOOL run)
{
	ObtainSemaphore(&out->lock);
	out->running = run;
	ReleaseSemaphore(&out->lock);
}

/**
 * audio_out_flush() - Drop what the ring holds, as at a seek.
 * @out: the output
 *
 * What AHI already holds, 80 ms at most, is still heard, but no longer says what time it is.
 */
void audio_out_flush(struct audio_out *out)
{
	ObtainSemaphore(&out->lock);
	audio_ring_flush(&out->ring);
	/* what AHI holds is sound from before: the clock is not to follow it */
	for (ULONG i = 0; i < BLOCKS; i++)
		out->device.blocks[i].chunk.time = VC_TIME_UNKNOWN;
	for (ULONG i = 0; i < LOW_BUFFERS; i++)
		out->low.buffers[i].time = VC_TIME_UNKNOWN;
	ReleaseSemaphore(&out->lock);
}

/**
 * audio_out_volume() - Set the level from the next chunk on.
 * @out:    the output
 * @volume: 0 to AUDIO_VOLUME_FULL
 */
void audio_out_volume(struct audio_out *out, ULONG volume)
{
	out->volume = volume > AUDIO_VOLUME_FULL ? AUDIO_VOLUME_FULL : volume;
}

/**
 * audio_out_delay() - Put the sound behind the picture, or ahead of it.
 * @out:   the output
 * @delay: microseconds the sound comes later; negative for earlier
 */
void audio_out_delay(struct audio_out *out, VCTime delay)
{
	ObtainSemaphore(&out->lock);
	out->delay = delay;
	ReleaseSemaphore(&out->lock);
}
