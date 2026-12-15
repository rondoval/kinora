/* SPDX-License-Identifier: MPL-2.0 */
/*
 * film_time.c - a film's times as people read and type them (film_time.h).
 */
#include <stdio.h>
#include <stdlib.h>

#include "film_time.h"
#include "time_units.h"

/**
 * film_time_text() - Write a time as minutes:seconds, from an hour on as hours:minutes:seconds.
 * @time: the time; one before the film's start counts as its start
 * @text: gets it, cut to fit and NUL-terminated
 * @size: the text's room; FILM_TIME_SIZE holds any film's time
 */
void film_time_text(int64_t time, char *text, size_t size)
{
	unsigned long seconds = time > 0 ? (unsigned long)(time / MICROSECONDS_PER_SECOND) : 0;
	unsigned long minutes = seconds / SECONDS_PER_MINUTE, hours = minutes / MINUTES_PER_HOUR;
	if (hours == 0)
		snprintf(text, size, "%lu:%02lu", minutes, seconds % SECONDS_PER_MINUTE);
	else
		snprintf(text, size, "%lu:%02lu:%02lu", hours, minutes % MINUTES_PER_HOUR, seconds % SECONDS_PER_MINUTE);
}

/**
 * film_time_typed() - The time a text names.
 * @text: seconds, minutes:seconds or hours:minutes:seconds
 *
 * Return: the time; 0 for a text that names none.
 */
int64_t film_time_typed(const char *text)
{
	int64_t seconds = 0;
	while (*text != 0)
	{
		char *rest = NULL;
		seconds = seconds * SECONDS_PER_MINUTE + strtol(text, &rest, 10); /* what stood before a ':' was of the next larger unit */
		text = *rest == ':' ? rest + 1 : "";
	}
	return seconds * MICROSECONDS_PER_SECOND;
}
