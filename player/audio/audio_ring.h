/* SPDX-License-Identifier: MPL-2.0 */
/*
 * audio_ring.h - the ring: decoded sound between the engine, which writes it,
 * and the audio task, which takes it to AHI, and the film's time of every
 * piece of it.
 *
 * The sound is sample frames: one sample of each channel, which are heard
 * together.  They wait in one buffer used round and round, from the head, the
 * next to be taken, to the tail, where the next written goes.
 *
 * The clock follows the sound, so the ring has to know the film's time of the
 * frame at its head.  A film's sound nearly always runs on without a gap: a
 * write then starts where the last one ended, and its time follows from the
 * frames before it and the sample rate.  Only where it does not, at the start,
 * at a gap, the ring keeps a mark: a frame and its time.
 *
 * It is plain C without Amiga calls, so that the host can test it
 * (tests/host/audio_ring_test.c).  The caller holds a lock around every call.
 */
#ifndef KINORA_AUDIO_RING_H
#define KINORA_AUDIO_RING_H

#include <stdint.h>

#define RING_TIME_UNKNOWN INT64_MIN /* sound without a time: VC_TIME_UNKNOWN */
#define RING_MARKS 16               /* the marks kept: more gaps than these in one ring full of sound lose their times */

/* The film's time of one sample frame */
struct ring_mark
{
	uint32_t position; /* which frame: its number among those written since the last flush, the first being 0 */
	int64_t time;      /* its time, in microseconds */
};

/* The ring.  Its owner fills in the first four and clears the rest. */
struct audio_ring
{
	unsigned char *samples;             /* the buffer: capacity sample frames of frame_bytes each */
	uint32_t capacity;                  /* its size in sample frames */
	uint32_t frame_bytes;               /* bytes of a sample frame */
	uint32_t rate;                      /* sample frames a second */

	uint32_t head;                      /* index in samples of the next sample frame to take */
	uint32_t count;                     /* sample frames that wait, from head on, past the buffer's end back to its start */
	uint32_t head_position;             /* the position of the frame at head: the sample frames taken since the last flush */
	struct ring_mark marks[RING_MARKS]; /* oldest first; a frame's time follows on from the last mark at or before it */
	uint32_t mark_count;                /* marks in use; 0: the frames have no time */
};

uint32_t audio_ring_room(const struct audio_ring *ring);
uint32_t audio_ring_write(struct audio_ring *ring, const void *samples, uint32_t frames, int64_t time);
uint32_t audio_ring_take(struct audio_ring *ring, void *samples, uint32_t frames, int64_t *time);
void audio_ring_flush(struct audio_ring *ring);

#endif /* KINORA_AUDIO_RING_H */
