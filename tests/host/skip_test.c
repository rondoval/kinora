/* SPDX-License-Identifier: MPL-2.0 */
/*
 * skip_test.c - the host tests of the engine's skip ladder (player/engine/skip.h,
 * architecture 6.3), built with the host's compiler by tests/host/test_units.py.
 *
 * Each check prints "ok name" or "FAIL name: why"; the program returns 1 when one
 * failed.  The tests call the ladder as the engine would while it plays a film: late
 * drops come a tenth of a second apart, and pictures go to the decoder and come back
 * by the dozen.  Times are microseconds from the film's open.
 */
#include "check.h"
#include "skip.h"

#define SECOND 1000000                 /* microseconds */
#define DROP_GAP (SECOND / 10)         /* between two drops of a run */
#define KEY_GAP_DENSE SECOND           /* a film with a key frame a second: the ladder may go to the key frames only */
#define KEY_GAP_SPARSE (10 * SECOND)   /* a DivX film's: too far apart for that */
#define RUNS_MANY 6                    /* more runs of late drops than it takes to get to the key frames only */
#define RUN_LONG (2 * SKIP_WINDOW + SECOND / 2) /* late drops for this long make two bad windows in a row */
#define BURST (SKIP_WINDOW / 2)        /* how long late drops come after a hold-up when the decoder is fast enough */

/**
 * drops_for() - Have late drops come for a while, whatever the ladder does.
 * @ladder:   the ladder
 * @now:      the first drop's time
 * @duration: how long they come
 *
 * Return: the time after the last.
 */
static int64_t drops_for(struct skip_ladder *ladder, int64_t now, int64_t duration)
{
	for (int64_t end = now + duration; now < end; now += DROP_GAP)
		skip_picture_dropped(ladder, now);
	return now;
}

/**
 * drops_run() - Have late drops come until the ladder takes a step or jumps, for RUN_LONG at most.
 * @ladder: the ladder
 * @now:    the first drop's time
 *
 * Return: the time after the last.
 */
static int64_t drops_run(struct skip_ladder *ladder, int64_t now)
{
	enum skip_step step = ladder->step;
	uint32_t jumps = ladder->jumps;
	for (int64_t end = now + RUN_LONG; now < end && ladder->step == step && ladder->jumps == jumps; now += DROP_GAP)
		skip_picture_dropped(ladder, now);
	return now;
}

/**
 * pictures_flow() - Send pictures to the decoder, none a key frame, and have some come back.
 * @ladder:   the ladder
 * @sent:     how many go
 * @received: how many come back
 */
static void pictures_flow(struct skip_ladder *ladder, uint32_t sent, uint32_t received)
{
	for (uint32_t i = 0; i < sent; i++)
		skip_picture_sent(ladder, false, SKIP_TIME_UNKNOWN);
	for (uint32_t i = 0; i < received; i++)
		skip_picture_received(ladder);
}

/**
 * film_start() - Open a film whose key frames come a gap apart.
 * @ladder:  the ladder
 * @key_gap: the key frames' gap
 * @useless: the film has no B-pictures, and a proof has shown it already
 */
static void film_start(struct skip_ladder *ladder, int64_t key_gap, bool useless)
{
	skip_reset(ladder, 0);
	skip_picture_sent(ladder, true, 0);
	skip_picture_sent(ladder, true, key_gap);
	if (useless)
		ladder->proofs[SKIP_DECODE_REFERENCE] = SKIP_USELESS;
}

/**
 * test_calm_and_first_step() - Late drops take no step during a calm, and leave the B-pictures out after it.
 */
static void test_calm_and_first_step(void)
{
	struct skip_ladder ladder;
	skip_reset(&ladder, 0);
	drops_for(&ladder, SECOND / 2, SKIP_CALM - SECOND);
	check("drops in the calm after the open take no step", ladder.step == SKIP_STEP_NONE, "stepped");
	int64_t now = drops_run(&ladder, SKIP_CALM);
	check("late drops in two windows in a row leave the B-pictures out",
	      ladder.step == SKIP_STEP_B && skip_decoding(&ladder) == SKIP_DECODE_REFERENCE && !skip_jump_take(&ladder),
	      "not at SKIP_STEP_B, or it jumped");
	now = drops_for(&ladder, now, RUN_LONG);
	check("no step before the last one is proved", ladder.step == SKIP_STEP_B, "stepped");
	pictures_flow(&ladder, SKIP_PROOF_PICTURES, 0);
	skip_tick(&ladder, now);
	skip_calm(&ladder, now);
	now = drops_for(&ladder, now, SKIP_CALM - DROP_GAP);
	check("no step during another calm", ladder.step == SKIP_STEP_B, "stepped");
	drops_for(&ladder, now + DROP_GAP, BURST);
	check("a window before a calm and one after it are not in a row", ladder.step == SKIP_STEP_B, "stepped");
}

/**
 * test_hold_up_burst() - A burst of late drops after a hold-up takes no step; late drops that go on do.
 */
static void test_hold_up_burst(void)
{
	struct skip_ladder ladder;
	film_start(&ladder, KEY_GAP_DENSE, true);
	int64_t now = drops_for(&ladder, SKIP_CALM, BURST);
	check("a burst of late drops takes no step", ladder.step == SKIP_STEP_NONE && !skip_jump_take(&ladder), "stepped");
	now = drops_for(&ladder, now + 2 * SKIP_WINDOW, BURST);
	check("nor does a second burst later on", ladder.step == SKIP_STEP_NONE && !skip_jump_take(&ladder), "stepped");
	drops_run(&ladder, now + 2 * SKIP_WINDOW);
	check("late drops that go on jump", ladder.step == SKIP_STEP_JUMPS && skip_jump_take(&ladder), "no jump");
}

/**
 * test_b_pictures_useful() - A step that left pictures out stays, and the next run jumps with them still left out.
 */
static void test_b_pictures_useful(void)
{
	struct skip_ladder ladder;
	skip_reset(&ladder, 0);
	pictures_flow(&ladder, SKIP_HELD_MOST, 0); /* the decoder is full */
	int64_t now = drops_run(&ladder, SKIP_CALM);
	pictures_flow(&ladder, SKIP_PROOF_PICTURES, SKIP_PROOF_PICTURES / 3); /* two in three left out */
	skip_tick(&ladder, now);
	check("a step that left pictures out stays",
	      ladder.step == SKIP_STEP_B && ladder.proofs[SKIP_DECODE_REFERENCE] == SKIP_HELPS, "undone, or not judged");
	now = drops_run(&ladder, now);
	check("the next run jumps, the B-pictures still left out",
	      ladder.step == SKIP_STEP_JUMPS && skip_jump_take(&ladder) &&
	          skip_decoding(&ladder) == SKIP_DECODE_REFERENCE,
	      "no jump, or the B-pictures decoded");
	check("a jump is taken once", !skip_jump_take(&ladder), "taken twice");
	drops_for(&ladder, now, SKIP_WINDOW - DROP_GAP);
	check("no second jump within a window of the last", !skip_jump_take(&ladder) && ladder.jumps == 1, "jumped again");
}

/**
 * test_b_pictures_useless() - A step that left nothing out is undone and passed over: the next run jumps.
 */
static void test_b_pictures_useless(void)
{
	struct skip_ladder ladder;
	skip_reset(&ladder, 0);
	int64_t now = drops_run(&ladder, SKIP_CALM);
	pictures_flow(&ladder, SKIP_PROOF_PICTURES, SKIP_PROOF_PICTURES - SKIP_HELD_MOST + 1);
	skip_tick(&ladder, now);
	check("a step that left nothing out is undone",
	      ladder.step == SKIP_STEP_NONE && ladder.proofs[SKIP_DECODE_REFERENCE] == SKIP_USELESS,
	      "kept, or not marked useless");
	now = drops_run(&ladder, now);
	check("the next run jumps, every picture decoded",
	      ladder.step == SKIP_STEP_JUMPS && skip_jump_take(&ladder) && skip_decoding(&ladder) == SKIP_DECODE_ALL,
	      "no jump");
	now = ladder.quiet_since + SKIP_WAIT_FIRST;
	skip_tick(&ladder, now);
	check("a step back passes the B-pictures over", ladder.step == SKIP_STEP_NONE, "not back at SKIP_STEP_NONE");
	drops_run(&ladder, now);
	check("and so does a later run", ladder.step == SKIP_STEP_JUMPS && skip_jump_take(&ladder), "no jump");
}

/**
 * climb_to_keys() - Have runs of late drops come from a film's start on, until the ladder decodes the key frames only.
 * @ladder: the ladder, the film started
 * @now:    gets the time after the last run
 *
 * Return: the jumps on the way.
 */
static uint32_t climb_to_keys(struct skip_ladder *ladder, int64_t *now)
{
	uint32_t jumps = 0;
	int64_t at = SKIP_CALM;
	for (int run = 0; run < RUNS_MANY && ladder->step != SKIP_STEP_KEYS_ONLY; run++)
	{
		at = drops_run(ladder, at);
		jumps += skip_jump_take(ladder) ? 1u : 0u;
	}
	*now = at;
	return jumps;
}

/**
 * test_key_frames_only() - SKIP_JUMPS_FOR_KEYS jumps lead to the key frames only, in a film that has enough of them.
 */
static void test_key_frames_only(void)
{
	struct skip_ladder ladder;
	int64_t now;
	film_start(&ladder, KEY_GAP_DENSE, true);
	uint32_t jumps = climb_to_keys(&ladder, &now);
	check("after the jumps, the key frames only",
	      ladder.step == SKIP_STEP_KEYS_ONLY && jumps == SKIP_JUMPS_FOR_KEYS &&
	          skip_decoding(&ladder) == SKIP_DECODE_KEYS,
	      "not at SKIP_STEP_KEYS_ONLY after three jumps");
	pictures_flow(&ladder, SKIP_PROOF_PICTURES, SKIP_PROOF_PICTURES / 10);
	skip_tick(&ladder, now);
	drops_run(&ladder, now);
	check("late drops still jump there", ladder.step == SKIP_STEP_KEYS_ONLY && skip_jump_take(&ladder), "no jump");

	film_start(&ladder, KEY_GAP_SPARSE, true);
	jumps = climb_to_keys(&ladder, &now);
	check("with few key frames it stays at the jumps", ladder.step == SKIP_STEP_JUMPS && jumps == RUNS_MANY,
	      "left the jumps");
}

/**
 * test_jump_is_no_key_gap() - A jump may leave key frames out, so the way it goes is no gap between two of them.
 */
static void test_jump_is_no_key_gap(void)
{
	struct skip_ladder ladder;
	film_start(&ladder, KEY_GAP_DENSE, true);
	drops_run(&ladder, SKIP_CALM);
	check("late drops jump", skip_jump_take(&ladder), "no jump");
	skip_picture_sent(&ladder, true, KEY_GAP_SPARSE);
	check("the key frame after a jump measures nothing", ladder.key_gap_most == KEY_GAP_DENSE, "taken for a gap");
	skip_picture_sent(&ladder, true, 2 * KEY_GAP_SPARSE);
	check("the one after that does", ladder.key_gap_most == KEY_GAP_SPARSE, "not measured");
}

/**
 * test_decoder_that_ignores_skipping() - A hardware decoder leaves nothing out: the step is undone.
 */
static void test_decoder_that_ignores_skipping(void)
{
	struct skip_ladder ladder;
	int64_t now;
	film_start(&ladder, KEY_GAP_DENSE, true);
	climb_to_keys(&ladder, &now);
	pictures_flow(&ladder, SKIP_PROOF_PICTURES, SKIP_PROOF_PICTURES);
	skip_tick(&ladder, now);
	check("the key frames only, with nothing left out, are undone",
	      ladder.step == SKIP_STEP_JUMPS && ladder.proofs[SKIP_DECODE_KEYS] == SKIP_USELESS, "kept");
	drops_run(&ladder, now);
	check("and the next run jumps", ladder.step == SKIP_STEP_JUMPS && skip_jump_take(&ladder), "no jump");
}

/**
 * test_steps_back() - Enough quiet takes a step back.
 *
 * Late drops soon after it double the wait for the next one; a step back that holds halves it again.
 */
static void test_steps_back(void)
{
	struct skip_ladder ladder;
	skip_reset(&ladder, 0);
	drops_run(&ladder, SKIP_CALM);
	pictures_flow(&ladder, SKIP_PROOF_PICTURES, 0);
	int64_t quiet_until = ladder.quiet_since + SKIP_WAIT_FIRST;
	skip_tick(&ladder, quiet_until - 1);
	check("no step back before the wait is over", ladder.step == SKIP_STEP_B, "stepped back");
	skip_tick(&ladder, quiet_until);
	check("a step back after it", ladder.step == SKIP_STEP_NONE, "not back");

	int64_t now = quiet_until + SKIP_WAIT_FIRST - SECOND; /* the decoder fell behind slowly */
	skip_tick(&ladder, now);
	now = drops_run(&ladder, now);
	check("late drops that begin soon after a step back double the wait",
	      ladder.step == SKIP_STEP_B && ladder.quiet_wait == 2 * SKIP_WAIT_FIRST, "no step, or the wait kept");
	quiet_until = ladder.quiet_since + 2 * SKIP_WAIT_FIRST;
	skip_tick(&ladder, quiet_until - 1);
	check("the longer wait is kept to", ladder.step == SKIP_STEP_B, "stepped back");
	skip_tick(&ladder, quiet_until);
	skip_tick(&ladder, quiet_until + SKIP_WAIT_FIRST);
	check("a step back that holds halves the wait again",
	      ladder.step == SKIP_STEP_NONE && ladder.quiet_wait == SKIP_WAIT_FIRST, "not back, or the wait kept");
}

/**
 * test_calm_is_no_quiet() - A calm hides late drops, so the quiet that takes a step back begins after it.
 */
static void test_calm_is_no_quiet(void)
{
	struct skip_ladder ladder;
	skip_reset(&ladder, 0);
	int64_t now = drops_run(&ladder, SKIP_CALM) + SKIP_WAIT_FIRST - SECOND;
	skip_calm(&ladder, now);
	skip_tick(&ladder, now + SKIP_CALM + SKIP_WAIT_FIRST - 1);
	check("a calm does not count as quiet", ladder.step == SKIP_STEP_B, "stepped back");
	skip_tick(&ladder, now + SKIP_CALM + SKIP_WAIT_FIRST);
	check("the quiet after it does", ladder.step == SKIP_STEP_NONE, "not back");
}

/**
 * test_move_during_proof() - A move drops what the decoder held: those pictures are not taken for ones it left out.
 */
static void test_move_during_proof(void)
{
	struct skip_ladder ladder;
	film_start(&ladder, KEY_GAP_DENSE, false);
	int64_t now = drops_run(&ladder, SKIP_CALM);
	pictures_flow(&ladder, 2 * SKIP_HELD_MOST, 0);
	skip_moved(&ladder, now);
	skip_picture_sent(&ladder, true, KEY_GAP_SPARSE);
	check("the length of a move is no gap between key frames", ladder.key_gap_most == KEY_GAP_DENSE, "taken for one");
	pictures_flow(&ladder, SKIP_PROOF_PICTURES - 2, SKIP_PROOF_PICTURES - 1);
	skip_tick(&ladder, now);
	check("the proof counts its pictures from the move", ladder.proofs[SKIP_DECODE_REFERENCE] == SKIP_UNPROVED,
	      "judged early");
	pictures_flow(&ladder, 1, 1);
	skip_tick(&ladder, now);
	check("and judges by what came back after it",
	      ladder.step == SKIP_STEP_NONE && ladder.proofs[SKIP_DECODE_REFERENCE] == SKIP_USELESS,
	      "the dropped pictures were taken for ones left out");
}

/**
 * main() - Run every test.
 *
 * Return: 0, or 1 when a check failed.
 */
int main(void)
{
	test_calm_and_first_step();
	test_hold_up_burst();
	test_b_pictures_useful();
	test_b_pictures_useless();
	test_key_frames_only();
	test_jump_is_no_key_gap();
	test_decoder_that_ignores_skipping();
	test_steps_back();
	test_calm_is_no_quiet();
	test_move_during_proof();
	return failures != 0;
}
