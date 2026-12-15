/* SPDX-License-Identifier: MPL-2.0 */
/*
 * display_refusal_test.c - player/display/display_refusal.c on the host: the sentence for each reason a full screen does
 * not take the pictures, its values, and that every line of it fits a requester.
 *
 * Each check prints "ok" or "FAIL name: what was found"; the program returns 1 when one failed.  test_units.py builds
 * and runs it.
 */
#include <stdint.h>
#include <string.h>

#include "display/display_refusal.h"
#include "check.h"

#define LINE_MOST 80u /* characters a requester's line holds on a screen 640 pixels wide */

/* The screen a refusal is written for */
static const struct display_mode_size full_hd = {1920, 1080, 32};

/**
 * check_text() - Check a sentence.
 * @name:  the check's name
 * @found: the sentence
 * @right: what it has to be
 */
static void check_text(const char *name, const char *found, const char *right)
{
	check(name, strcmp(found, right) == 0, found);
}

/**
 * longest_line() - The characters of a text's longest line.
 * @text: the text
 *
 * Return: the count.
 */
static size_t longest_line(const char *text)
{
	size_t longest = 0;
	while (*text != 0)
	{
		size_t length = strcspn(text, "\n");
		if (length > longest)
			longest = length;
		text += length + (text[length] == '\n');
	}
	return longest;
}

/**
 * test_every_reason() - Each reason has a sentence that ends in a full stop and whose lines fit a requester, even with
 * the longest values the Amiga's 32 bits hold; nothing refused has none.
 */
static void test_every_reason(void)
{
	const struct display_mode_size widest = {UINT32_MAX, UINT32_MAX, UINT32_MAX};
	char text[DISPLAY_REFUSAL_SIZE];
	for (int reason = REFUSAL_NO_SCREEN; reason < REFUSAL_REASONS; reason++)
	{
		const struct display_refusal refusal = {(enum display_refusal_reason)reason, INT32_MIN};
		display_refusal_write(&refusal, &widest, text, sizeof(text));
		size_t length = strlen(text);
		check("a sentence", length != 0 && text[length - 1] == '.', text);
		check("whole", length + 1 < sizeof(text), text);
		check("its lines fit", longest_line(text) <= LINE_MOST, text);
	}
	const struct display_refusal taken = {REFUSAL_NONE, 0};
	display_refusal_write(&taken, &full_hd, text, sizeof(text));
	check_text("nothing refused", text, "");
}

/**
 * test_values() - The sentences name the screen asked for, its depth, a row's pixels, the bitmap's address and the
 * decoder's error, and each memory by the setting that makes it larger.
 */
static void test_values(void)
{
	char text[DISPLAY_REFUSAL_SIZE];
	const struct display_refusal no_screen = {REFUSAL_NO_SCREEN, 0};
	display_refusal_write(&no_screen, &full_hd, text, sizeof(text));
	check_text("no screen", text,
	           "Picasso96 opened no 1920x1080 screen of 32 bits;\n"
	           "its screen memory may be too small (videocore,mem in config.txt).");
	const struct display_refusal format = {REFUSAL_FORMAT, 0};
	display_refusal_write(&format, &full_hd, text, sizeof(text));
	check_text("format", text,
	           "No decoder of the film writes screens of 32 bits;\n"
	           "another screen mode in the settings may do.");
	const struct display_refusal output = {REFUSAL_OUTPUT, 0};
	display_refusal_write(&output, &full_hd, text, sizeof(text));
	check_text("output", text,
	           "The decoder cannot write a 1920x1080 screen of 32 bits;\n"
	           "another screen mode in the settings may do.");
	const struct display_refusal decoder_memory = {REFUSAL_DECODER_MEMORY, 0};
	display_refusal_write(&decoder_memory, &full_hd, text, sizeof(text));
	check_text("decoder memory", text,
	           "The VideoCore's own memory has no room for the decoder's pictures;\n"
	           "raise gpu_mem in config.txt.");
	const struct display_refusal rows = {REFUSAL_ROWS, 1366};
	display_refusal_write(&rows, &full_hd, text, sizeof(text));
	check_text("rows", text,
	           "The screen's rows of 1366 pixels are not whole groups of 32,\n"
	           "as the decoder writes them; another screen mode in the settings may do.");
	const struct display_refusal address = {REFUSAL_ADDRESS, 0x327e9012};
	display_refusal_write(&address, &full_hd, text, sizeof(text));
	check_text("address", text, "The screen's bitmap at 0x327e9012 does not start on a long word.");
	const struct display_refusal decoder = {REFUSAL_DECODER_ERROR, -9};
	display_refusal_write(&decoder, &full_hd, text, sizeof(text));
	check_text("decoder", text, "The decoder failed when told of the screen (error -9).");
}

/**
 * test_small_room() - A sentence cut to a small room still ends in its NUL.
 */
static void test_small_room(void)
{
	char text[8];
	const struct display_refusal no_memory = {REFUSAL_NO_MEMORY, 0};
	display_refusal_write(&no_memory, &full_hd, text, sizeof(text));
	check_text("cut", text, "The Ami");
}

/**
 * main() - Run the checks.
 *
 * Return: 1 when one failed, else 0.
 */
int main(void)
{
	test_every_reason();
	test_values();
	test_small_room();
	return failures != 0;
}
