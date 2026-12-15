/* SPDX-License-Identifier: MPL-2.0 */
/*
 * skip.h - the skip ladder: what a video decoder that is too slow for a film
 * leaves out (docs/architecture.md 6.3).
 *
 * The engine drops a picture that comes too late to be shown.  That saves
 * showing it, but not decoding it, so a decoder that fell behind stays
 * behind.  The ladder gives it less to decode, one step at a time, and steps
 * back once the decoder keeps up again.
 *
 * The terms:
 *
 *   B-picture     a picture that no other picture is decoded from, so leaving
 *                 it out does the others no harm
 *   key frame     a picture decoded without any other: decoding can start there
 *   decoded late  said of a picture that came out of the decoder after its
 *                 time, although packets were waiting for the decoder: the
 *                 decoder was too slow, not the reader of the file
 *   late drop     a dropped picture that was decoded late.  Only these move the
 *                 ladder: a drop for any other reason says nothing about the
 *                 decoder's speed.
 *   jump          the engine drops what the decoder holds and every packet
 *                 before the first key frame whose time is still to come, and
 *                 goes on decoding there.  The last picture stands until that
 *                 time, then the film plays on with a decoder that is on time
 *                 again.
 *
 * The steps:
 *
 *   SKIP_STEP_NONE       every picture is decoded
 *   SKIP_STEP_B          the decoder leaves the B-pictures out
 *   SKIP_STEP_JUMPS      the same, and the engine jumps, once on coming to this
 *                        step and again whenever late drops go on
 *   SKIP_STEP_KEYS_ONLY  the decoder decodes the key frames only.  This is the
 *                        last resort: it takes SKIP_JUMPS_FOR_KEYS jumps first,
 *                        and a film with a key frame at least every
 *                        SKIP_KEY_GAP_MOST.  In any other film one picture
 *                        would stand for many seconds at a time.
 *
 * A step up takes SKIP_DROPS late drops in each of two windows (SKIP_WINDOW)
 * in a row.  One window is not enough: after something held the machine up
 * for a moment, a decoder that is fast enough also gives a burst of late
 * pictures, but it has caught up within a window.
 *
 * A step back takes some seconds without a late drop (skip_ladder.quiet_wait).
 * When late drops return soon after it, that wait doubles, so a film that is
 * too much for the machine stays at the step that plays it best, instead of
 * going up and down all the time.
 *
 * A proof shows whether a step helps.  A film may have no B-pictures, and a
 * hardware decoder ignores the request to leave pictures out.  So the first
 * time a film comes to a level of decoding, the pictures sent to the decoder
 * are counted against those it gives back.  If it left nothing out, the step
 * is undone at once and passed over for the rest of the film.
 *
 * This is plain C without Amiga calls, so that the host can test it
 * (tests/host/skip_test.c).  Every time is in microseconds, as VCTime: "now" is
 * clock_wall()'s, which only ever goes forward; a key frame's time is the film's.
 */
#ifndef KINORA_ENGINE_SKIP_H
#define KINORA_ENGINE_SKIP_H

#include <stdbool.h>
#include <stdint.h>

#define SKIP_CALM 3000000         /* after the engine disturbed the pictures itself, drops do not count for this long */
#define SKIP_WINDOW 2000000       /* late drops are counted over this long */
#define SKIP_DROPS 4u             /* this many late drops make a window a bad one */
#define SKIP_JUMPS_FOR_KEYS 3u    /* SKIP_STEP_KEYS_ONLY takes this many jumps since the last step back */
#define SKIP_KEY_GAP_MOST 2000000 /* and a film whose key frames are never further apart than this */
#define SKIP_WAIT_FIRST 5000000   /* the shortest quiet that takes a step back, and that shows that one holds */
#define SKIP_WAIT_MOST 40000000   /* the longest quiet asked for */
/* The most pictures a decoder can hold while it leaves none out: 8 input packets, those it keeps
   to put the pictures in order, its frames and its converter's */
#define SKIP_HELD_MOST 24
/* The pictures sent before a proof is judged: enough that SKIP_HELD_MOST are left out when only
   every third one is a B-picture */
#define SKIP_PROOF_PICTURES (3u * SKIP_HELD_MOST)
#define SKIP_TIME_UNKNOWN INT64_MIN /* a key frame without a time: VC_TIME_UNKNOWN */

/* The ladder's steps (above) */
enum skip_step
{
	SKIP_STEP_NONE,      /* every picture is decoded */
	SKIP_STEP_B,         /* the B-pictures are left out */
	SKIP_STEP_JUMPS,     /* the B-pictures are left out, where that helps, and the engine jumps */
	SKIP_STEP_KEYS_ONLY, /* only the key frames are decoded */
};

/* The levels of decoding the decoder can be asked for; the values are VCA_Skip's VCSK_* */
enum skip_decode
{
	SKIP_DECODE_ALL,       /* every picture (VCSK_None) */
	SKIP_DECODE_REFERENCE, /* the pictures others are decoded from: all but the B-pictures (VCSK_NonReference) */
	SKIP_DECODE_KEYS,      /* the key frames only (VCSK_NonKey) */
	SKIP_DECODE_LEVELS,    /* the last: how many levels there are */
};

/* What a proof showed of a level of decoding */
enum skip_proof
{
	SKIP_UNPROVED, /* nothing yet */
	SKIP_HELPS,    /* the decoder left pictures out */
	SKIP_USELESS,  /* it left nothing out: the level is not asked for again */
};

/* The ladder: the step it stands on, and what decides the next one */
struct skip_ladder
{
	enum skip_step step; /* the step it stands on */

	/* The late drops, which take it a step up */
	int64_t calm_until;     /* drops before this time do not count (skip_calm()) */
	int64_t window_start;   /* when the window being counted began */
	uint32_t window_drops;  /* the late drops in it so far */
	bool window_before_bad; /* the window right before it was a bad one */

	/* The quiet, a time without late drops, which takes it a step back */
	int64_t quiet_since; /* it runs from here: the last late drop, the last step back, or the end of a calm */
	int64_t quiet_wait;  /* how long it must last: SKIP_WAIT_FIRST to SKIP_WAIT_MOST */
	bool back_on_trial;  /* the last step was one back, and no quiet of SKIP_WAIT_FIRST has shown yet that it holds */

	/* The proofs */
	enum skip_proof proofs[SKIP_DECODE_LEVELS]; /* what they showed of each level of decoding in this film */
	uint32_t proof_sent;                        /* the pictures sent to the decoder since the last step */
	uint32_t proof_received;                    /* the pictures it gave back since then */

	/* The film's key frames */
	int64_t key_last;     /* the film time of the last one sent, SKIP_TIME_UNKNOWN after an open, a move or a jump */
	int64_t key_gap_most; /* the longest time from one to the next, 0 before two were sent */

	/* The jumps */
	uint32_t jumps;         /* since the film was opened */
	uint32_t jumps_running; /* since the last step back */
	bool jump_due;          /* one is asked for and not made yet (skip_jump_take()) */
};

void skip_reset(struct skip_ladder *ladder, int64_t now);
void skip_calm(struct skip_ladder *ladder, int64_t now);
void skip_moved(struct skip_ladder *ladder, int64_t now);
void skip_picture_sent(struct skip_ladder *ladder, bool key_frame, int64_t time);
void skip_picture_received(struct skip_ladder *ladder);
void skip_picture_dropped(struct skip_ladder *ladder, int64_t now);
void skip_tick(struct skip_ladder *ladder, int64_t now);
enum skip_decode skip_decoding(const struct skip_ladder *ladder);
bool skip_jump_take(struct skip_ladder *ladder);

#endif /* KINORA_ENGINE_SKIP_H */
