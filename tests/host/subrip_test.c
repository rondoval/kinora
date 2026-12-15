/* SPDX-License-Identifier: MPL-2.0 */
/*
 * subrip_test.c - host test for parsers/subrip.c: the cues of SubRip files, good ones and those that people's
 * files hold.
 *
 * Built and run on the host by test_units.py; prints "ok" or "FAIL" per check, returns 1 when one failed.
 */
#include <string.h>

#include "check.h"
#include "subrip.h"
#include "time_units.h"

#define CUES_MOST 4 /* the cues a file of these tests holds at most */
#define SECOND ((int64_t)MICROSECONDS_PER_SECOND)

/**
 * cues_check() - Check what a file's cues are.
 * @name:   the file's, for the check
 * @file:   the file
 * @wanted: each cue as "start end text;", the times in milliseconds
 */
static void cues_check(const char *name, const char *file, const char *wanted)
{
	char found[512] = "";
	const char *text = file, *end = file + strlen(file);
	struct subrip_cue cue;
	for (int count = 0; count < CUES_MOST && subrip_next(&text, end, &cue); count++)
	{
		size_t used = strlen(found);
		snprintf(found + used, sizeof(found) - used, "%lld %lld %.*s;", (long long)(cue.start / MICROSECONDS_PER_MILLISECOND),
		         (long long)(cue.end / MICROSECONDS_PER_MILLISECOND), (int)cue.text.length, cue.text.start);
	}
	check(name, strcmp(found, wanted) == 0, found);
}

/**
 * test_files() - Files as they should be, with each of the line ends.
 */
static void test_files(void)
{
	cues_check("two cues",
	           "1\n00:00:01,000 --> 00:00:04,500\nOne\n\n2\n01:02:03,004 --> 01:02:05,000\nTwo\nlines\n",
	           "1000 4500 One\n;3723004 3725000 Two\nlines\n;");
	cues_check("CR and LF", "1\r\n00:00:01,000 --> 00:00:02,000\r\nOne\r\nmore\r\n\r\n2\r\n00:00:03,000 --> 00:00:04,000\r\nTwo\r\n",
	           "1000 2000 One\r\nmore\r\n;3000 4000 Two\r\n;");
	cues_check("a byte-order mark before the first time line", "\xEF\xBB\xBF" "00:00:01,000 --> 00:00:02,000\nOne\n", "1000 2000 One\n;");
	cues_check("no line end at the file's end", "1\n00:00:01,000 --> 00:00:02,000\nOne", "1000 2000 One;");
}

/**
 * test_sloppy_files() - What people's files hold: the cues are read all the same.
 */
static void test_sloppy_files(void)
{
	cues_check("a point before the milliseconds", "00:00:01.250 --> 00:00:02.500\nOne\n", "1250 2500 One\n;");
	cues_check("no blanks round the arrow, a place behind the times", "0:0:1,0-->0:0:2,0 X1:10 X2:20\nOne\n", "1000 2000 One\n;");
	cues_check("more empty lines than one, no number", "\n\n00:00:01,000 --> 00:00:02,000\nOne\n\n\n\n00:00:03,000 --> 00:00:04,000\nTwo\n",
	           "1000 2000 One\n;3000 4000 Two\n;");
	cues_check("a line of blanks is the text's", "00:00:01,000 --> 00:00:02,000\nOne\n \nmore\n\n", "1000 2000 One\n \nmore\n;");
	cues_check("a cue without text", "00:00:01,000 --> 00:00:02,000\n\n2\n00:00:03,000 --> 00:00:04,000\nTwo\n",
	           "1000 2000 ;3000 4000 Two\n;");
}

/**
 * test_no_cues() - Texts that hold no cue, whole or cut off anywhere in a time line.
 */
static void test_no_cues(void)
{
	cues_check("an empty file", "", "");
	cues_check("another text", "#EXTM3U\nfilm.mkv\n12:30 --> 13:00\n", "");
	const char *line = "00:00:01,000 --> 00:00:02,000";
	struct subrip_cue cue;
	int cues = 0;
	for (size_t length = 0; length < strlen(line) - strlen("000"); length++)
	{
		const char *text = line;
		cues += subrip_next(&text, line + length, &cue);
	}
	check("a time line cut off is none", cues == 0, "a cue");
	const char *text = line;
	check("a time line at the file's end",
	      subrip_next(&text, line + strlen(line), &cue) && cue.start == SECOND && cue.end == 2 * SECOND && cue.text.length == 0, "none");
}

/**
 * main() - Run the tests.
 *
 * Return: 0, 1 when a check failed.
 */
int main(void)
{
	test_files();
	test_sloppy_files();
	test_no_cues();
	return failures != 0;
}
