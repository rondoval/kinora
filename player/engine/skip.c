/* SPDX-License-Identifier: MPL-2.0 */
/*
 * skip.c - the skip ladder: what a video decoder that is too slow for a film
 * leaves out (skip.h explains the steps and the terms).
 */
#include "skip.h"

/**
 * level_useless() - Whether the proof showed that a level of decoding leaves nothing out in this film.
 * @ladder: the ladder
 * @level:  the level
 *
 * Return: true if it did.
 */
static bool level_useless(const struct skip_ladder *ladder, enum skip_decode level)
{
	return ladder->proofs[level] == SKIP_USELESS;
}

/**
 * skip_reset() - Start a film: every picture is decoded, and its first seconds are calm.
 * @ladder: the ladder
 * @now:    clock_wall()
 */
void skip_reset(struct skip_ladder *ladder, int64_t now)
{
	*ladder = (struct skip_ladder){
	    .step = SKIP_STEP_NONE,
	    .quiet_wait = SKIP_WAIT_FIRST,
	    .key_last = SKIP_TIME_UNKNOWN,
	};
	skip_calm(ladder, now);
}

/**
 * skip_calm() - The engine disturbed the pictures itself: leave the ladder alone for SKIP_CALM.
 * @ladder: the ladder
 * @now:    clock_wall()
 *
 * Pictures dropped meanwhile are the engine's fault, so they do not count as late drops.  For the
 * same reason a calm without drops proves nothing: the quiet before a step back starts after it.
 */
void skip_calm(struct skip_ladder *ladder, int64_t now)
{
	ladder->calm_until = now + SKIP_CALM;
	ladder->quiet_since = ladder->calm_until;
	ladder->window_drops = 0; /* the late drops after the calm do not continue those before it */
}

/**
 * skip_moved() - The film was moved in: the decoder dropped what it held and starts at another key frame.
 * @ladder: the ladder
 * @now:    clock_wall()
 *
 * The pictures it held never come back, so a proof under way starts again.  The time from the last
 * key frame to the next is the length of the move, not a gap of the film's.
 */
void skip_moved(struct skip_ladder *ladder, int64_t now)
{
	ladder->proof_sent = 0;
	ladder->proof_received = 0;
	ladder->key_last = SKIP_TIME_UNKNOWN;
	skip_calm(ladder, now);
}

/**
 * skip_picture_sent() - Count a picture going to the decoder, and measure how far apart the film's key frames are.
 * @ladder:    the ladder
 * @key_frame: the picture is a key frame
 * @time:      its time in the film, SKIP_TIME_UNKNOWN for none
 */
void skip_picture_sent(struct skip_ladder *ladder, bool key_frame, int64_t time)
{
	ladder->proof_sent++;
	if (!key_frame || time == SKIP_TIME_UNKNOWN)
		return;
	if (ladder->key_last != SKIP_TIME_UNKNOWN && time - ladder->key_last > ladder->key_gap_most)
		ladder->key_gap_most = time - ladder->key_last;
	ladder->key_last = time;
}

/**
 * skip_picture_received() - Count a picture the decoder gave back.
 * @ladder: the ladder
 */
void skip_picture_received(struct skip_ladder *ladder)
{
	ladder->proof_received++;
}

/**
 * skip_decoding() - The level of decoding the ladder asks of the decoder.
 * @ladder: the ladder
 *
 * Return: the level.
 */
enum skip_decode skip_decoding(const struct skip_ladder *ladder)
{
	if (ladder->step == SKIP_STEP_KEYS_ONLY)
		return SKIP_DECODE_KEYS;
	if (ladder->step == SKIP_STEP_NONE || level_useless(ladder, SKIP_DECODE_REFERENCE))
		return SKIP_DECODE_ALL;
	return SKIP_DECODE_REFERENCE;
}

/**
 * proof_running() - Whether the level of decoding asked for now still has to prove itself.
 * @ladder: the ladder
 *
 * Return: true until proof_judge() has judged it; false where every picture is decoded.
 */
static bool proof_running(const struct skip_ladder *ladder)
{
	enum skip_decode level = skip_decoding(ladder);
	return level != SKIP_DECODE_ALL && ladder->proofs[level] == SKIP_UNPROVED;
}

/**
 * keys_allowed() - Whether the ladder may go on from the jumps to the key frames only.
 * @ladder: the ladder
 *
 * Return: true after SKIP_JUMPS_FOR_KEYS jumps, in a film whose key frames are never more than
 * SKIP_KEY_GAP_MOST apart, unless the decoder is known to ignore the request.
 */
static bool keys_allowed(const struct skip_ladder *ladder)
{
	bool keys_dense = ladder->key_gap_most != 0 && ladder->key_gap_most <= SKIP_KEY_GAP_MOST;
	return keys_dense && ladder->jumps_running >= SKIP_JUMPS_FOR_KEYS && !level_useless(ladder, SKIP_DECODE_KEYS);
}

/**
 * step_above() - The step that late drops take the ladder to.
 * @ladder: the ladder
 *
 * Return: the step; the one it stands on when it may not go further up.
 */
static enum skip_step step_above(const struct skip_ladder *ladder)
{
	if (ladder->step == SKIP_STEP_NONE && !level_useless(ladder, SKIP_DECODE_REFERENCE))
		return SKIP_STEP_B;
	if (ladder->step == SKIP_STEP_KEYS_ONLY || (ladder->step == SKIP_STEP_JUMPS && keys_allowed(ladder)))
		return SKIP_STEP_KEYS_ONLY;
	return SKIP_STEP_JUMPS;
}

/**
 * step_below() - The step that a step back takes the ladder to.
 * @ladder: the ladder
 *
 * Return: the step.  SKIP_STEP_B is passed over in a film where it leaves nothing out.
 */
static enum skip_step step_below(const struct skip_ladder *ladder)
{
	if (ladder->step == SKIP_STEP_KEYS_ONLY)
		return SKIP_STEP_JUMPS;
	if (ladder->step == SKIP_STEP_JUMPS && !level_useless(ladder, SKIP_DECODE_REFERENCE))
		return SKIP_STEP_B;
	return SKIP_STEP_NONE;
}

/**
 * step_take() - Put the ladder on a step, and begin the counts of its proof.
 * @ladder: the ladder
 * @step:   the step
 */
static void step_take(struct skip_ladder *ladder, enum skip_step step)
{
	ladder->step = step;
	ladder->proof_sent = 0;
	ladder->proof_received = 0;
}

/**
 * step_up() - Late drops came in two windows in a row: take the next step, or jump, or both.
 * @ladder: the ladder
 * @now:    clock_wall()
 *
 * Coming to SKIP_STEP_JUMPS makes a jump, and so do late drops when the ladder may not go further up.
 * That holds for SKIP_STEP_KEYS_ONLY, too: should the proof be wrong and the decoder still decode every
 * picture, the jumps let it catch up.
 */
static void step_up(struct skip_ladder *ladder, int64_t now)
{
	enum skip_step next = step_above(ladder);
	if (next == SKIP_STEP_JUMPS || next == ladder->step)
	{
		ladder->jump_due = true;
		ladder->jumps++;
		ladder->jumps_running++;
		ladder->key_last = SKIP_TIME_UNKNOWN; /* the jump may leave key frames out: the next one sent is no measure */
	}
	if (ladder->back_on_trial)
		ladder->quiet_wait = ladder->quiet_wait * 2 < SKIP_WAIT_MOST ? ladder->quiet_wait * 2 : SKIP_WAIT_MOST;
	ladder->back_on_trial = false;
	ladder->window_start = now; /* the next step takes two windows of its own */
	ladder->window_drops = 0;
	ladder->window_before_bad = false;
	step_take(ladder, next);
}

/**
 * skip_picture_dropped() - Count a late drop; two bad windows in a row take a step up.
 * @ladder: the ladder
 * @now:    clock_wall()
 *
 * The first late drop after the end of a window begins the next one.  When it comes more than a
 * whole window after that end, there was a pause, and the two windows are not in a row.
 */
void skip_picture_dropped(struct skip_ladder *ladder, int64_t now)
{
	if (now < ladder->calm_until)
		return;
	ladder->quiet_since = now;
	if (now - ladder->window_start > SKIP_WINDOW)
	{
		bool in_a_row = now - ladder->window_start <= 2 * SKIP_WINDOW;
		ladder->window_before_bad = in_a_row && ladder->window_drops >= SKIP_DROPS;
		ladder->window_start = now;
		ladder->window_drops = 0;
	}
	ladder->window_drops++;
	if (ladder->window_before_bad && ladder->window_drops >= SKIP_DROPS && !proof_running(ladder))
		step_up(ladder, now);
}

/**
 * proof_judge() - Judge whether the decoder leaves pictures out, once SKIP_PROOF_PICTURES were sent.
 * @ladder: the ladder
 *
 * When fewer than SKIP_HELD_MOST are missing, the decoder may simply hold them.  A step that left
 * nothing out is undone; the next late drops then pass it over.
 */
static void proof_judge(struct skip_ladder *ladder)
{
	if (!proof_running(ladder) || ladder->proof_sent < SKIP_PROOF_PICTURES)
		return;
	int32_t missing = (int32_t)(ladder->proof_sent - ladder->proof_received); /* negative when it held more before */
	bool helps = missing >= SKIP_HELD_MOST;
	ladder->proofs[skip_decoding(ladder)] = helps ? SKIP_HELPS : SKIP_USELESS;
	if (!helps)
		step_take(ladder, step_below(ladder));
}

/**
 * skip_tick() - Judge a proof, and take a step back after enough quiet.
 * @ladder: the ladder
 * @now:    clock_wall()
 *
 * The engine calls this on each pass while the film's clock runs.  A step back that holds halves
 * the wait for the next one again.
 */
void skip_tick(struct skip_ladder *ladder, int64_t now)
{
	proof_judge(ladder);
	int64_t quiet = now - ladder->quiet_since; /* negative during a calm */
	if (ladder->back_on_trial && quiet >= SKIP_WAIT_FIRST)
	{
		ladder->back_on_trial = false;
		ladder->quiet_wait = ladder->quiet_wait / 2 > SKIP_WAIT_FIRST ? ladder->quiet_wait / 2 : SKIP_WAIT_FIRST;
	}
	if (ladder->step == SKIP_STEP_NONE || quiet < ladder->quiet_wait)
		return;
	step_take(ladder, step_below(ladder));
	ladder->back_on_trial = true;
	ladder->quiet_since = now;
	ladder->jumps_running = 0;
}

/**
 * skip_jump_take() - Whether the ladder asks for a jump; the engine makes it now.
 * @ladder: the ladder
 *
 * Return: true once for each jump asked for.
 */
bool skip_jump_take(struct skip_ladder *ladder)
{
	bool due = ladder->jump_due;
	ladder->jump_due = false;
	return due;
}
