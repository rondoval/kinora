/* SPDX-License-Identifier: MPL-2.0 */
/*
 * audio_ring_test.c - host test for the ring of decoded sound (player/audio/audio_ring.c): the frames come out as they
 * went in, round and round the buffer, each with its film time.
 *
 * Built and run on the host by test_units.py; prints "ok" or "FAIL" per check, returns 1 when one failed.
 */
#include <string.h>

#include "audio_ring.h"
#include "check.h"

#define RATE 1000        /* sample frames a second: a frame is a millisecond */
#define CAPACITY 100     /* the ring's frames */
#define MILLISECOND 1000 /* in microseconds, as the times are */

static uint32_t buffer[CAPACITY]; /* the ring's memory: a sample frame here is one number */
static uint32_t written;          /* the frames written since ring_new(): the next one's number */
static uint32_t taken;            /* the frames taken: the number of the next to come out */

/**
 * ring_new() - An empty ring.
 *
 * Return: the ring.
 */
static struct audio_ring ring_new(void)
{
	written = 0;
	taken = 0;
	return (struct audio_ring){
	    .samples = (unsigned char *)buffer, .capacity = CAPACITY, .frame_bytes = sizeof(buffer[0]), .rate = RATE};
}

/**
 * put() - Write frames, each the next number.
 * @ring:   the ring
 * @frames: how many
 * @time:   the first one's time
 *
 * Return: how many the ring took.
 */
static uint32_t put(struct audio_ring *ring, uint32_t frames, int64_t time)
{
	uint32_t samples[2 * CAPACITY];
	for (uint32_t i = 0; i < frames; i++)
		samples[i] = written + i;
	uint32_t took = audio_ring_write(ring, samples, frames, time);
	written += took;
	return took;
}

/**
 * take() - Take frames, and see that they are the next numbers.
 * @name:   the check
 * @ring:   the ring
 * @frames: how many to ask for
 * @wanted: how many are to come
 * @time:   the first one's time expected
 */
static void take(const char *name, struct audio_ring *ring, uint32_t frames, uint32_t wanted, int64_t time)
{
	uint32_t samples[CAPACITY];
	char why[128];
	int64_t first;
	uint32_t got = audio_ring_take(ring, samples, frames, &first);
	uint32_t right = 0;
	while (right < got && samples[right] == taken + right)
		right++;
	taken += got;
	snprintf(why, sizeof(why), "%u frames, %u of them right, from %lld", got, right, (long long)first);
	check(name, got == wanted && right == got && first == time, why);
}

/**
 * test_frames() - Frames in and out, as many as fit and as many as there are.
 */
static void test_frames(void)
{
	struct audio_ring ring = ring_new();
	take("an empty ring", &ring, 10, 0, RING_TIME_UNKNOWN);
	check("no more is taken in than fits", put(&ring, CAPACITY + 1, 0) == CAPACITY && audio_ring_room(&ring) == 0, "more");
	take("the first of them", &ring, 70, 70, 0);
	put(&ring, 60, 100 * MILLISECOND);
	take("round the buffer's end", &ring, 80, 80, 70 * MILLISECOND);
	take("no more than there are", &ring, 80, 10, 150 * MILLISECOND);

	put(&ring, 50, 5000 * MILLISECOND);
	audio_ring_flush(&ring);
	taken = written;
	check("nothing is left after a flush", audio_ring_room(&ring) == CAPACITY, "some");
	put(&ring, 10, 7000 * MILLISECOND);
	take("a flush forgets the times", &ring, 10, 10, 7000 * MILLISECOND);
}

/**
 * test_times() - The times: they follow on, stray a little, jump at gaps.
 */
static void test_times(void)
{
	struct audio_ring ring = ring_new();
	put(&ring, 10, RING_TIME_UNKNOWN);
	put(&ring, 10, 500 * MILLISECOND);
	take("sound without a time", &ring, 5, 5, RING_TIME_UNKNOWN);
	take("and the rest of it", &ring, 5, 5, RING_TIME_UNKNOWN);
	take("then the first time", &ring, 5, 5, 500 * MILLISECOND);

	put(&ring, 10, 511 * MILLISECOND); /* it follows on at 510: 1 ms is the file's rounding */
	put(&ring, 10, RING_TIME_UNKNOWN);
	put(&ring, 10, 900 * MILLISECOND); /* a gap: 530 would follow on */
	take("a time that strays follows on", &ring, 5 + 10, 15, 505 * MILLISECOND);
	take("so does one that is not known", &ring, 10, 10, 520 * MILLISECOND);
	take("a gap", &ring, 4, 4, 900 * MILLISECOND);
	take("and the frames behind it", &ring, 6, 6, 904 * MILLISECOND);
}

/**
 * test_many_gaps() - More gaps than the ring has marks: the last ones lose their times, later ones have theirs again.
 */
static void test_many_gaps(void)
{
	struct audio_ring ring = ring_new();
	for (int64_t i = 0; i <= RING_MARKS; i++)
		put(&ring, 2, i * 1000 * MILLISECOND);
	for (int64_t i = 0; i < RING_MARKS; i++)
		take("a gap among many", &ring, 2, 2, i * 1000 * MILLISECOND);
	take("the one too many follows on", &ring, 2, 2, ((RING_MARKS - 1) * 1000 + 2) * MILLISECOND);
	put(&ring, 2, 99000 * MILLISECOND);
	take("the next gap has its time", &ring, 2, 2, 99000 * MILLISECOND);
}

/**
 * test_long_film() - A film so long that the frames' numbers wrap: at 48 kHz that takes a day.
 */
static void test_long_film(void)
{
	struct audio_ring ring = ring_new();
	ring.head_position = UINT32_MAX - 50;
	put(&ring, 40, 0);
	take("before the wrap", &ring, 40, 40, 0);
	put(&ring, 40, 40 * MILLISECOND);
	take("over it", &ring, 40, 40, 40 * MILLISECOND);

	int late = 0;
	int64_t time = 80 * MILLISECOND;
	uint32_t samples[CAPACITY] = {0};
	for (int turn = 0; turn < 100000; turn++)
	{
		int64_t first;
		audio_ring_write(&ring, samples, CAPACITY, time);
		audio_ring_take(&ring, samples, CAPACITY, &first);
		late += first != time;
		time += CAPACITY * MILLISECOND;
	}
	check("hours without a gap", late == 0 && ring.mark_count == 1, "another time");
}

/**
 * main() - Run the tests.
 *
 * Return: 0, 1 when a check failed.
 */
int main(void)
{
	test_frames();
	test_times();
	test_many_gaps();
	test_long_film();
	return failures != 0;
}
