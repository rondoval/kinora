/* SPDX-License-Identifier: MPL-2.0 */
/*
 * text.c - reading text: spans, words, numbers, lists and lines (text.h).
 */
#include <ctype.h>
#include <string.h>

#include "text.h"

#define DECIMAL 10u

/*
 * The byte-order mark, which some editors put before a text to say that it is UTF-8.  It is no part of the first line.
 */
#define BYTE_ORDER_MARK "\xEF\xBB\xBF"

/* ---- spans --------------------------------------------------------------------------- */

/**
 * text_trim() - A part of a text without the blanks around it.
 * @start: its first byte
 * @end:   the byte after its last
 *
 * Return: the span, of length 0 when there are only blanks.
 */
struct text_span text_trim(const char *start, const char *end)
{
	while (start < end && isspace((unsigned char)*start))
		start++;
	while (end > start && isspace((unsigned char)end[-1]))
		end--;
	return (struct text_span){.start = start, .length = (size_t)(end - start)};
}

/**
 * text_starts_with() - Whether a text starts with a word; upper and lower case are the same.
 * @text: the text
 * @word: the word
 *
 * Return: 1 when it does.
 */
int text_starts_with(const struct text_span *text, const char *word)
{
	size_t length = strlen(word);
	if (text->length < length)
		return 0;
	for (size_t at = 0; at < length; at++)
		if (tolower((unsigned char)text->start[at]) != tolower((unsigned char)word[at]))
			return 0;
	return 1;
}

/**
 * text_is_address() - Whether a text is an address opened over the network.
 * @text:   the text
 * @length: its bytes
 *
 * Return: 1 for http:// and https://, letters in either case.
 */
int text_is_address(const char *text, size_t length)
{
	const struct text_span span = {.start = text, .length = length};
	return text_starts_with(&span, "http://") || text_starts_with(&span, "https://");
}

/**
 * text_number() - Read a decimal number.
 * @text: where its digits start; moved past them
 * @end:  the text's end
 *
 * Return: the number; 0 when there is no digit, UINT32_MAX when it is larger than that.
 */
uint32_t text_number(const char **text, const char *end)
{
	uint32_t number = 0;
	for (; *text < end && isdigit((unsigned char)**text); (*text)++)
	{
		uint32_t digit = (uint32_t)(**text - '0');
		number = number > (UINT32_MAX - digit) / DECIMAL ? UINT32_MAX : number * DECIMAL + digit;
	}
	return number;
}

/**
 * text_item_next() - The next item of a list.
 * @list:      where the rest of the list starts; moved past the item and the separator behind it
 * @end:       the list's end
 * @separator: the character between two items
 * @item:      gets the item, without the blanks around it; empty at the list's end
 *
 * Return: 1 with an item, 0 at the list's end.
 */
int text_item_next(const char **list, const char *end, char separator, struct text_span *item)
{
	const char *start = *list;
	const char *stop = memchr(start, separator, (size_t)(end - start));
	*list = stop != NULL ? stop + 1 : end;
	*item = text_trim(start, stop != NULL ? stop : end);
	return start < end;
}

/* ---- lines --------------------------------------------------------------------------- */

/**
 * text_byte_order_mark_skip() - Pass over a byte-order mark at a text's start.
 * @text: the text; moved past the mark if it has one
 * @end:  its end
 */
void text_byte_order_mark_skip(const char **text, const char *end)
{
	const size_t length = sizeof(BYTE_ORDER_MARK) - 1;
	if ((size_t)(end - *text) >= length && memcmp(*text, BYTE_ORDER_MARK, length) == 0)
		*text += length;
}

/**
 * text_line_next() - The next line of a text, without the blanks around it.
 * @text: where the rest of the text starts; moved past the line
 * @end:  the text's end
 * @line: gets the line
 *
 * A line ends at a CR or an LF.  The two together give an empty line between them, which the parsers pass over as they
 * do any other.
 *
 * Return: 1 with a line, 0 at the text's end.
 */
int text_line_next(const char **text, const char *end, struct text_span *line)
{
	const char *start = *text;
	if (start >= end)
		return 0;
	const char *stop = start;
	while (stop < end && *stop != '\n' && *stop != '\r')
		stop++;
	*text = stop < end ? stop + 1 : end;
	*line = text_trim(start, stop);
	return 1;
}

/**
 * text_line_is_entry() - Whether a line of an M3U names something: a path or an address.
 * @line: the line
 *
 * Return: 1 when it does; 0 for an empty line, and for one that starts with '#', a tag or a comment.
 */
int text_line_is_entry(const struct text_span *line)
{
	return line->length != 0 && line->start[0] != '#';
}
