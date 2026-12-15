/* SPDX-License-Identifier: MPL-2.0 */
/*
 * film_time_test.c - the host tests of a film's times as text (player/film_time.h), run by
 * tests/host/test_units.py.
 */
#include <string.h>

#include "check.h"
#include "film_time.h"
#include "time_units.h"

#define SHORT_SIZE 5 /* room for "1:02" alone */

/**
 * written_as() - Check how a time is written.
 * @time:     the time, in microseconds
 * @expected: its text
 */
static void written_as(int64_t time, const char *expected)
{
	char text[FILM_TIME_SIZE];
	film_time_text(time, text, sizeof(text));
	check(expected, strcmp(text, expected) == 0, text);
}

/**
 * typed_as() - Check what time a text names.
 * @text:    the text
 * @seconds: the time expected
 */
static void typed_as(const char *text, int64_t seconds)
{
	check(text, film_time_typed(text) == seconds * MICROSECONDS_PER_SECOND, "another time");
}

/**
 * main() - Run every test.
 *
 * Return: 0 when every check held.
 */
int main(void)
{
	written_as(0, "0:00");
	written_as(59 * MICROSECONDS_PER_SECOND + 999999, "0:59"); /* the second that runs, not the nearest */
	written_as(60 * MICROSECONDS_PER_SECOND, "1:00");
	written_as(3599LL * MICROSECONDS_PER_SECOND, "59:59");
	written_as(3600LL * MICROSECONDS_PER_SECOND, "1:00:00");
	written_as(36000LL * MICROSECONDS_PER_SECOND, "10:00:00");
	written_as(-1, "0:00");
	written_as(INT64_MIN, "0:00"); /* VC_TIME_UNKNOWN */

	char cut[SHORT_SIZE];
	film_time_text(3723LL * MICROSECONDS_PER_SECOND, cut, sizeof(cut));
	check("cut to fit", strcmp(cut, "1:02") == 0, cut);

	typed_as("", 0);
	typed_as("x", 0);
	typed_as("90", 90);
	typed_as("1:30", 90);
	typed_as("1:00:05", 3605);
	typed_as("1:30x", 90);
	return failures != 0;
}
