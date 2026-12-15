/* SPDX-License-Identifier: MPL-2.0 */
/*
 * audio_ring.c - the ring of decoded sound and its film times (audio_ring.h).
 */
#include <string.h>

#include "audio_ring.h"
#include "time_units.h"

#define MARK_TOLERANCE 2000 /* microseconds a write's time may stray and still follow on (Matroska rounds to 1 ms) */

/**
 * at_or_after() - Whether one position is at or after another, across the positions' wrap.
 * @position: the position
 * @other:    the one it is compared with
 *
 * Return: 1 if @position is at @other or after it.
 */
static int at_or_after(uint32_t position, uint32_t other)
{
	return (int32_t)(position - other) >= 0;
}

/**
 * mark_follow() - The film time of a sample frame, following on from a mark.
 * @mark:     a mark at or before the frame
 * @position: the frame's position
 * @rate:     sample frames a second
 *
 * Return: the time.
 */
static int64_t mark_follow(const struct ring_mark *mark, uint32_t position, uint32_t rate)
{
	return mark->time + (int64_t)(position - mark->position) * MICROSECONDS_PER_SECOND / rate;
}

/**
 * mark_add() - Note the film time of a write's first sample frame, unless it follows on from the last mark.
 * @ring: the ring, the write not yet counted
 * @time: the frame's film time
 *
 * With every mark in use the write follows on from the last one all the same.
 */
static void mark_add(struct audio_ring *ring, int64_t time)
{
	uint32_t position = ring->head_position + ring->count; /* the frames taken, and those that wait before it */
	if (ring->mark_count != 0)
	{
		int64_t off = time - mark_follow(&ring->marks[ring->mark_count - 1], position, ring->rate);
		if (off <= MARK_TOLERANCE && off >= -MARK_TOLERANCE)
			return;
	}
	if (ring->mark_count < RING_MARKS)
		ring->marks[ring->mark_count++] = (struct ring_mark){.position = position, .time = time};
}

/**
 * head_time() - The film time of the head sample frame.
 * @ring: the ring
 *
 * The head is timed from the last mark at or before it.  A mark is done
 * with only once the head has reached the one after it, so the marks
 * before that last one are dropped, and it moves up to the first place.
 * It is then moved towards the head in whole seconds: the distance stays
 * short of the positions' wrap, and whole seconds take nothing from the
 * times.
 *
 * Return: the time, RING_TIME_UNKNOWN when no mark is at or before the head.
 */
static int64_t head_time(struct audio_ring *ring)
{
	uint32_t timing = 0; /* the last mark at or before the head: the one that times it */
	while (timing + 1 < ring->mark_count && at_or_after(ring->head_position, ring->marks[timing + 1].position))
		timing++;
	if (timing != 0)
	{
		ring->mark_count -= timing;
		memmove(ring->marks, ring->marks + timing, ring->mark_count * sizeof(ring->marks[0])); /* at a gap only: the head reached a later mark */
	}
	if (ring->mark_count == 0 || !at_or_after(ring->head_position, ring->marks[0].position))
		return RING_TIME_UNKNOWN;
	struct ring_mark *first = &ring->marks[0];
	uint32_t seconds = (ring->head_position - first->position) / ring->rate;
	first->position += seconds * ring->rate;
	first->time += (int64_t)seconds * MICROSECONDS_PER_SECOND;
	return mark_follow(first, ring->head_position, ring->rate);
}

/**
 * audio_ring_room() - How much the ring can take.
 * @ring: the ring
 *
 * Return: sample frames.
 */
uint32_t audio_ring_room(const struct audio_ring *ring)
{
	return ring->capacity - ring->count;
}

/**
 * audio_ring_write() - Put sound into the ring, behind what waits.
 * @ring:    the ring
 * @samples: the sample frames
 * @frames:  how many
 * @time:    the film's time of the first, RING_TIME_UNKNOWN to follow on from the last
 *
 * Return: how many were taken: all, or as many as the ring had room for.
 */
uint32_t audio_ring_write(struct audio_ring *ring, const void *samples, uint32_t frames, int64_t time)
{
	uint32_t room = audio_ring_room(ring);
	if (frames > room)
		frames = room;

	/* the tail, where the first new frame goes, is count frames after the head, round the buffer's end */
	uint32_t tail = (ring->head + ring->count) % ring->capacity;

	/*
	 * The frames may wrap: first those from the tail to the buffer's end,
	 * then the rest from its start, up to the head at most since frames is
	 * no more than room.  With the head after the tail (the waiting frames
	 * wrap) the room is all between the two, so nothing wraps.
	 */
	uint32_t first = ring->capacity - tail;
	if (first > frames)
		first = frames;
	const unsigned char *bytes = samples;
	memcpy(ring->samples + tail * ring->frame_bytes, bytes, first * ring->frame_bytes);
	memcpy(ring->samples, bytes + first * ring->frame_bytes, (frames - first) * ring->frame_bytes); /* 0 bytes when nothing wraps */

	if (frames != 0 && time != RING_TIME_UNKNOWN)
		mark_add(ring, time);
	ring->count += frames;
	return frames;
}

/**
 * audio_ring_take() - Take sound out of the ring, from its head.
 * @ring:    the ring
 * @samples: gets the sample frames
 * @frames:  how many are wanted
 * @time:    gets the film's time of the first, RING_TIME_UNKNOWN for none
 *
 * Return: how many there were: as many as wanted, or all that waited.
 */
uint32_t audio_ring_take(struct audio_ring *ring, void *samples, uint32_t frames, int64_t *time)
{
	if (frames > ring->count)
		frames = ring->count;
	*time = frames != 0 ? head_time(ring) : RING_TIME_UNKNOWN;

	/* the frames may wrap: first those from the head to the buffer's end, then the rest from its start */
	uint32_t first = ring->capacity - ring->head;
	if (first > frames)
		first = frames;
	unsigned char *bytes = samples;
	memcpy(bytes, ring->samples + ring->head * ring->frame_bytes, first * ring->frame_bytes);
	memcpy(bytes + first * ring->frame_bytes, ring->samples, (frames - first) * ring->frame_bytes); /* 0 bytes when nothing wraps */

	ring->head = (ring->head + frames) % ring->capacity;
	ring->count -= frames;
	ring->head_position += frames;
	return frames;
}

/**
 * audio_ring_flush() - Drop what waits in the ring, and its times.
 * @ring: the ring
 */
void audio_ring_flush(struct audio_ring *ring)
{
	ring->head = 0;
	ring->count = 0;
	ring->head_position = 0;
	ring->mark_count = 0;
}
