/* SPDX-License-Identifier: MPL-2.0 */
/*
 * timeline_test.c - the host tests of a live source's timeline (demuxer/src/demuxer_timeline.h,
 * architecture 4.2), built with the host's compiler by tests/host/test_units.py.
 *
 * Each check prints "ok name" or "FAIL name: why"; the program returns 1 when one failed.
 * A stream is played as demuxer_packets.c notes it: the audio and video packets in the order a
 * transport stream interleaves them, each noted with its decode time and length, and every
 * packet's time then shifted by the timeline's shift.  Times are microseconds.
 */

#include "check.h"
#include "demuxer_timeline.h"

#define SECOND 1000000LL                 /* microseconds */
#define VIDEO 0u                         /* the video stream's number */
#define AUDIO 1u                         /* the audio stream's number */
#define PICTURE (SECOND / 25)            /* a picture's length at 25 a second */
#define FRAME (1024 * SECOND / 48000)    /* an AAC frame's length at 48 kHz */
#define AUDIO_LEADS (SECOND / 2)         /* how far a transport stream's sound runs ahead of its pictures */
#define WRAP (95443717688LL)             /* 2^33 ticks of 90 kHz: what FFmpeg adds to a time it reads as gone round */
#define BEFORE (20000 * SECOND)          /* where the server's first times start */
#define AFTER (600 * SECOND)             /* and where they start again: a "no signal" stub */
#define PART (8 * SECOND)                /* how long each part plays */
#define GAP_SHORT (5 * SECOND)           /* a gap in the times shorter than a jump: kept */
#define PAUSE (15 * SECOND)              /* how long a stream stops while the other runs on: longer than a jump */
#define STEP_SMALL (SECOND / 20)         /* a step back within TIMELINE_BACK_MOST */
#define STEP_BACK (SECOND / 2)           /* one past it */
#define STEP_MOST SECOND                 /* how far a stream's shifted time may move on from one packet to the next */
#define TIMED_EVERY 2u                   /* a sound stream whose packets come timed one in this many, untimed between */
#define REORDER (2 * PICTURE)            /* how long after its decoding an encoder that reorders shows a picture */

/* What a stream's shifted times did, packet to packet */
struct steps
{
	int64_t last[2];    /* each stream's last shifted decode time, TIMELINE_UNKNOWN before its first */
	int64_t most;       /* the longest step on, of either stream */
	int64_t least;      /* the shortest, negative for a step back */
};

/**
 * steps_start() - No packet yet.
 * @steps: the record
 */
static void steps_start(struct steps *steps)
{
	*steps = (struct steps){.last = {TIMELINE_UNKNOWN, TIMELINE_UNKNOWN}, .most = 0, .least = 0};
}

/**
 * play() - Note one packet as demuxer_packets.c does and record the step its shifted time takes.
 * @timeline: the timeline
 * @steps:    the record
 * @stream:   VIDEO or AUDIO
 * @decode:   its decode time as the server gives it (after FFmpeg's wrap guard)
 * @duration: its length
 *
 * Return: its shifted time.
 */
static int64_t play(struct timeline *timeline, struct steps *steps, unsigned int stream, int64_t decode,
                    int64_t duration)
{
	timeline_note(timeline, stream, decode, decode, duration);
	int64_t shifted = decode + timeline->shift;
	if (steps->last[stream] != TIMELINE_UNKNOWN)
	{
		int64_t step = shifted - steps->last[stream];
		steps->most = step > steps->most ? step : steps->most;
		steps->least = step < steps->least ? step : steps->least;
	}
	steps->last[stream] = shifted;
	return shifted;
}

/**
 * play_part() - Play a part of a stream: pictures and sound from where each starts, interleaved as a transport stream
 * does.
 * @timeline: the timeline
 * @steps:    the record
 * @start:    the first picture's decode time; the sound's runs AUDIO_LEADS ahead
 * @length:   how long it plays
 */
static void play_part(struct timeline *timeline, struct steps *steps, int64_t start, int64_t length)
{
	int64_t picture = start, sound = start + AUDIO_LEADS;
	while (picture < start + length)
	{
		if (sound < picture + AUDIO_LEADS)
		{
			play(timeline, steps, AUDIO, sound, FRAME);
			sound += FRAME;
		}
		else
		{
			play(timeline, steps, VIDEO, picture, PICTURE);
			picture += PICTURE;
		}
	}
}

/**
 * steps_smooth() - Whether both streams' shifted times ran on: no step back past TIMELINE_BACK_MOST, none on past
 * STEP_MOST.
 * @steps: the record
 *
 * Return: nonzero if they did.
 */
static int steps_smooth(const struct steps *steps)
{
	return steps->least >= -TIMELINE_BACK_MOST && steps->most <= STEP_MOST;
}

/**
 * play_sparse() - Play a part as a transport stream read without an audio decoder gives it: the sound first, as long
 * as the pictures, timed one packet in TIMED_EVERY and without lengths.
 * @timeline: the timeline
 * @steps:    the record
 * @start:    the first packet's decode time, the sound's and the pictures'
 * @length:   how long it plays
 */
static void play_sparse(struct timeline *timeline, struct steps *steps, int64_t start, int64_t length)
{
	int64_t picture = start, sound = start;
	for (unsigned int frame = 0; picture < start + length; )
	{
		if (sound <= picture)
		{
			if (frame++ % TIMED_EVERY == 0)
				play(timeline, steps, AUDIO, sound, 0);
			else
				timeline_note(timeline, AUDIO, TIMELINE_UNKNOWN, TIMELINE_UNKNOWN, 0);
			sound += FRAME;
		}
		else
		{
			play(timeline, steps, VIDEO, picture, PICTURE);
			picture += PICTURE;
		}
	}
}

/**
 * test_lifted() - The jump shows first in a sound stream timed now and then, which is expected at its last timed
 * packet: the pictures then land a little behind theirs, and lift the shift; no stream steps back.
 */
static void test_lifted(void)
{
	struct timeline timeline;
	struct steps steps;
	timeline_start(&timeline, true);
	steps_start(&steps);
	play_sparse(&timeline, &steps, BEFORE, PART);
	int64_t picture_next = steps.last[VIDEO] + PICTURE;
	timeline_note(&timeline, AUDIO, AFTER + WRAP, AFTER + WRAP, 0);
	int64_t sound_shift = timeline.shift;
	int64_t picture = play(&timeline, &steps, VIDEO, AFTER + WRAP, PICTURE);
	check("lifted: the jump shows in the sound first", sound_shift != 0 && AFTER + WRAP + sound_shift < picture_next,
	      "the pictures would not land behind");
	check("lifted: the first picture lands where the pictures were expected, lifted, not as a jump of its own",
	      picture == picture_next && timeline.jumps == 1, "not there");
	play_sparse(&timeline, &steps, AFTER + WRAP + PICTURE, PART);
	check("lifted: no stream steps back", steps.least >= 0 && steps.most <= STEP_MOST, "a step back or a gap");
}

/**
 * test_shown_after() - A stream cut after a reference picture whose B-pictures never came: its last picture is shown
 * a picture later after its decode time than the new part's first, so decode times that run on would show that one at
 * the time of the last; the shift lifts it a picture further.
 */
static void test_shown_after(void)
{
	struct timeline timeline;
	timeline_start(&timeline, true);
	int64_t decode = BEFORE;
	for (; decode < BEFORE + PART; decode += PICTURE)
		timeline_note(&timeline, VIDEO, decode, decode + REORDER, PICTURE);
	timeline_note(&timeline, VIDEO, decode, decode + REORDER + PICTURE, PICTURE); /* a reference, its B-pictures cut */
	int64_t shown_end = decode + REORDER + 2 * PICTURE;
	timeline_note(&timeline, VIDEO, AFTER + WRAP, AFTER + WRAP + REORDER, PICTURE);
	int64_t shown = AFTER + WRAP + REORDER + timeline.shift;
	check("shown after: the new part's first picture is shown after the last before the jump", shown == shown_end,
	      "shown with it or before it");
	check("shown after: decoded after the last too", AFTER + WRAP + timeline.shift >= decode + PICTURE,
	      "decoded before it");
}

/**
 * test_not_followed() - A source the timeline does not follow (one that can be moved in) keeps its times.
 */
static void test_not_followed(void)
{
	struct timeline timeline;
	struct steps steps;
	timeline_start(&timeline, false);
	steps_start(&steps);
	play_part(&timeline, &steps, BEFORE, PART);
	play_part(&timeline, &steps, AFTER, PART);
	check("not followed: the file's times are kept", timeline.shift == 0, "a shift");
}

/**
 * test_steady() - A stream whose times run on is left as it is.
 */
static void test_steady(void)
{
	struct timeline timeline;
	struct steps steps;
	timeline_start(&timeline, true);
	steps_start(&steps);
	play_part(&timeline, &steps, BEFORE, 3 * PART);
	check("steady: no shift", timeline.shift == 0, "a shift");
	check("steady: smooth", steps_smooth(&steps), "a step");
}

/**
 * test_wrap_guessed() - The times start again at 600 s, which FFmpeg reads as 26.5 hours later (seen on a TV channel).
 */
static void test_wrap_guessed(void)
{
	struct timeline timeline;
	struct steps steps;
	timeline_start(&timeline, true);
	steps_start(&steps);
	play_part(&timeline, &steps, BEFORE, PART);
	int64_t picture_end = steps.last[VIDEO] + PICTURE;
	play_part(&timeline, &steps, AFTER + WRAP, PART);
	check("wrap guessed: shifted back", timeline.shift < -(WRAP - BEFORE), "not shifted");
	check("wrap guessed: smooth", steps_smooth(&steps), "a step");
	check("wrap guessed: the pictures run on", steps.last[VIDEO] < picture_end + PART + STEP_MOST,
	      "the pictures moved away");
}

/**
 * test_started_again() - The times start again lower, without FFmpeg's guess (a restart above the stream's first).
 */
static void test_started_again(void)
{
	struct timeline timeline;
	struct steps steps;
	timeline_start(&timeline, true);
	steps_start(&steps);
	play_part(&timeline, &steps, BEFORE, PART);
	play_part(&timeline, &steps, BEFORE - 60 * SECOND, PART);
	check("started again: shifted on", timeline.shift > 0, "not shifted");
	check("started again: smooth", steps_smooth(&steps), "a step");
}

/**
 * test_small_moves() - A gap shorter than a jump is kept; a step back within TIMELINE_BACK_MOST too; one past it is a
 * jump.
 */
static void test_small_moves(void)
{
	struct timeline timeline;
	struct steps steps;
	timeline_start(&timeline, true);
	steps_start(&steps);
	play(&timeline, &steps, VIDEO, BEFORE, PICTURE);
	play(&timeline, &steps, VIDEO, BEFORE + PICTURE + GAP_SHORT, PICTURE);
	check("a gap shorter than a jump is kept", timeline.shift == 0, "shifted");
	int64_t at = BEFORE + 2 * PICTURE + GAP_SHORT;
	play(&timeline, &steps, VIDEO, at, PICTURE);
	play(&timeline, &steps, VIDEO, at - STEP_SMALL, PICTURE);
	check("a small step back is kept", timeline.shift == 0, "shifted");
	play(&timeline, &steps, VIDEO, at - STEP_SMALL - STEP_BACK, PICTURE);
	check("a step back past the limit is a jump, to after the latest packet shown",
	      at - STEP_SMALL - STEP_BACK + timeline.shift == at + PICTURE, "not shifted there");
}

/**
 * test_paused() - The sound stops for longer than a jump, the pictures run on, and the sound comes back beside them.
 * It is far from where it stopped, but nothing jumped.
 */
static void test_paused(void)
{
	struct timeline timeline;
	struct steps steps;
	timeline_start(&timeline, true);
	steps_start(&steps);
	play_part(&timeline, &steps, BEFORE, PART);
	int64_t picture = BEFORE + PART;
	for (; picture < BEFORE + PART + PAUSE; picture += PICTURE)
		play(&timeline, &steps, VIDEO, picture, PICTURE);
	play_part(&timeline, &steps, picture, PART);
	check("paused: no shift", timeline.shift == 0 && timeline.jumps == 0, "taken for a jump");
}

/**
 * test_first_packets() - A stream's first packet is held against the last of any stream: one chosen again far off is
 * shifted, one close is not.
 */
static void test_first_packets(void)
{
	struct timeline timeline;
	struct steps steps;
	timeline_start(&timeline, true);
	steps_start(&steps);
	play_part(&timeline, &steps, BEFORE, PART);
	timeline_forget(&timeline, AUDIO);
	play(&timeline, &steps, AUDIO, steps.last[VIDEO] + AUDIO_LEADS, FRAME);
	check("a stream chosen again close to the others is kept", timeline.shift == 0, "shifted");
	timeline_forget(&timeline, AUDIO);
	int64_t others = timeline.last;
	int64_t shifted = play(&timeline, &steps, AUDIO, others + 3600 * SECOND, FRAME);
	check("a stream chosen again an hour off is brought to the others", shifted == others, "left off");
}

/**
 * test_unknown() - A packet without a decode time, and a stream past those kept, are not noted.
 */
static void test_unknown(void)
{
	struct timeline timeline;
	timeline_start(&timeline, true);
	timeline_note(&timeline, VIDEO, BEFORE, BEFORE, PICTURE);
	timeline_note(&timeline, VIDEO, TIMELINE_UNKNOWN, TIMELINE_UNKNOWN, PICTURE);
	timeline_note(&timeline, TIMELINE_STREAMS, AFTER, AFTER, PICTURE);
	check("unknown times and streams past those kept are passed over", timeline.shift == 0 && timeline.last == BEFORE,
	      "noted");
}

int main(void)
{
	test_not_followed();
	test_steady();
	test_wrap_guessed();
	test_started_again();
	test_small_moves();
	test_paused();
	test_lifted();
	test_shown_after();
	test_first_packets();
	test_unknown();
	return failures != 0;
}
