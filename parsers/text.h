/* SPDX-License-Identifier: MPL-2.0 */
/*
 * text.h - reading text: what the parsers of playlists (playlist.c, hls.c), of a radio's
 * titles (icy.c) and of subtitles (subrip.c) have in common.
 *
 * The parsers work on text as it came from a file or a server: a pointer and a length, with no
 * NUL at its end, and nothing is copied out of it.  So what they find is a span, a pointer into
 * the text with a length of its own.
 *
 * Plain C without Amiga calls, as the parsers that use it.
 */
#ifndef KINORA_PARSERS_TEXT_H
#define KINORA_PARSERS_TEXT_H

#include <stddef.h>
#include <stdint.h>

/* A part of a text: a line, a word, a value; not NUL-terminated */
struct text_span
{
	const char *start; /* its first byte */
	size_t length;     /* its bytes */
};

struct text_span text_trim(const char *start, const char *end);
int text_starts_with(const struct text_span *text, const char *word);
int text_is_address(const char *text, size_t length);
uint32_t text_number(const char **text, const char *end);
int text_item_next(const char **list, const char *end, char separator, struct text_span *item);

void text_byte_order_mark_skip(const char **text, const char *end);
int text_line_next(const char **text, const char *end, struct text_span *line);
int text_line_is_entry(const struct text_span *line);

#endif /* KINORA_PARSERS_TEXT_H */
