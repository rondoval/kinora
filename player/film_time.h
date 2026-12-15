/* SPDX-License-Identifier: MPL-2.0 */
/*
 * film_time.h - a film's times as people read and type them: "12:05", "1:02:05".
 *
 * Times are in microseconds, as VCTime.  This is plain C without Amiga calls, so that the host can
 * test it (tests/host/film_time_test.c).
 */
#ifndef KINORA_FILM_TIME_H
#define KINORA_FILM_TIME_H

#include <stddef.h>
#include <stdint.h>

#define FILM_TIME_SIZE 16 /* room for a time as text, with its NUL */

void film_time_text(int64_t time, char *text, size_t size);
int64_t film_time_typed(const char *text);

#endif /* KINORA_FILM_TIME_H */
