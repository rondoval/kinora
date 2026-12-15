/* SPDX-License-Identifier: MPL-2.0 */
/*
 * utf8.c - characters of UTF-8 read and written, and texts turned into UTF-8 and into
 * ISO-8859-1 (utf8.h).
 *
 * In UTF-8 a character is a lead byte and up to three follow bytes.  The lead starts with as
 * many ones as the character has bytes, then a zero; a character of one byte, ASCII, has none.
 * Each follow byte is 10xxxxxx.  The character's number fills the bits left, the highest in the
 * lead.  An e with an acute accent, number 0xE9, is 11000011 10101001.
 */
#include <string.h>

#include "utf8.h"

#define FOLLOW_BITS 6u         /* the bits of the character in a follow byte */
#define FOLLOW_MASK 0x3Fu      /* which they are */
#define FOLLOW_TAG 0x80u       /* the 10 a follow byte starts with */
#define TAG_MASK 0xC0u         /* the two bits that hold it */
#define CHARACTER_LAST 0x10FFFFu /* the highest number a character has */
#define LATIN1_LAST 0xFFu      /* the highest ISO-8859-1 has: its characters have the same numbers */
#define LATIN1_MISSING '?'     /* stands for a character ISO-8859-1 does not have */

/* The ones a lead byte starts with, by how many follow bytes come behind it */
static const unsigned char leads[UTF8_BYTES_MOST] = {0x00, 0xC0, 0xE0, 0xF0};

/* The first character that needs so many follow bytes */
static const uint32_t firsts[UTF8_BYTES_MOST] = {0x0, 0x80, 0x800, 0x10000};

/**
 * utf8_next() - Take the next character of a text.
 * @text:      the text
 * @length:    its bytes, 1 at least
 * @character: gets the character's number
 *
 * A byte that starts no character of UTF-8 is one of ISO-8859-1.  So is the lead of one that is cut off, that takes more
 * bytes than it needs, or whose number no character has.
 *
 * Return: the bytes taken.
 */
size_t utf8_next(const char *text, size_t length, uint32_t *character)
{
	const unsigned char *bytes = (const unsigned char *)text;
	size_t follow = UTF8_BYTES_MOST - 1;
	while (follow > 0 && bytes[0] < leads[follow])
		follow--;
	*character = bytes[0];
	if (follow == 0 || follow >= length)
		return 1;
	uint32_t number = (uint32_t)(bytes[0] - leads[follow]);
	for (size_t at = 1; at <= follow; at++)
	{
		if ((bytes[at] & TAG_MASK) != FOLLOW_TAG)
			return 1;
		number = number << FOLLOW_BITS | (bytes[at] & FOLLOW_MASK);
	}
	if (number < firsts[follow] || number > CHARACTER_LAST)
		return 1;
	*character = number;
	return follow + 1;
}

/**
 * utf8_put() - Write a character in UTF-8.
 * @to:        where to; UTF8_BYTES_MOST bytes are free there
 * @character: its number, as utf8_next() gives it
 *
 * Return: the bytes written.
 */
size_t utf8_put(char *to, uint32_t character)
{
	size_t follow = 0; /* the follow bytes it needs */
	while (follow + 1 < UTF8_BYTES_MOST && character >= firsts[follow + 1])
		follow++;
	to[0] = (char)(leads[follow] | character >> (FOLLOW_BITS * follow));
	for (size_t at = 1; at <= follow; at++)
		to[at] = (char)(FOLLOW_TAG | (character >> (FOLLOW_BITS * (follow - at)) & FOLLOW_MASK));
	return follow + 1;
}

/**
 * utf8_from_text() - Copy a text that is in UTF-8 or in ISO-8859-1 as UTF-8.
 * @from:   the text; may be NULL when @length is 0
 * @length: its bytes
 * @to:     gets it, with a NUL; cut between two characters if there is no room for all of it
 * @room:   the bytes there, 1 at least
 */
void utf8_from_text(const char *from, size_t length, char *to, size_t room)
{
	size_t written = 0;
	for (size_t at = 0; at < length;)
	{
		uint32_t character;
		char bytes[UTF8_BYTES_MOST];
		at += utf8_next(from + at, length - at, &character);
		size_t count = utf8_put(bytes, character);
		if (written + count >= room)
			break;
		memcpy(to + written, bytes, count);
		written += count;
	}
	to[written] = 0;
}

/**
 * utf8_to_latin1() - Copy a text in UTF-8 as ISO-8859-1, with a '?' for each character that does not have.
 * @from: the text, with its NUL
 * @to:   gets it, cut to fit, with a NUL; may be @from itself, as the text gets no longer
 * @room: the bytes there, 1 at least
 */
void utf8_to_latin1(const char *from, char *to, size_t room)
{
	size_t length = strlen(from), written = 0;
	for (size_t at = 0; at < length && written + 1 < room;)
	{
		uint32_t character;
		at += utf8_next(from + at, length - at, &character);
		to[written++] = character <= LATIN1_LAST ? (char)character : LATIN1_MISSING;
	}
	to[written] = 0;
}
