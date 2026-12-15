/* SPDX-License-Identifier: MPL-2.0 */
/*
 * icy.c - the titles between the sound of an internet radio (icy.h).
 */
#include <string.h>

#include "icy.h"
#include "text.h"
#include "utf8.h"

#define STATUS_OK 200u /* "ICY 200 OK" */

static const char status_start[] = "ICY ";
static const char title_start[] = "StreamTitle='";
static const char title_end[] = "';"; /* both characters, as a title may have an apostrophe in it */

/* ---- the headers --------------------------------------------------------------------- */

/**
 * icy_start() - Begin with an answer.
 * @icy:             the state; all zero before the first answer
 * @headers_in_body: 1 when the body starts with header lines (SHOUTcast 1), 0 when they come through icy_header()
 *
 * The station's name and the title stay, so a radio that is connected again keeps them until new ones come.
 */
void icy_start(struct icy *icy, int headers_in_body)
{
	icy->phase = headers_in_body ? ICY_HEADERS : ICY_SOUND;
	icy->metaint = 0;
	icy->sound_left = 0;
	icy->block_left = 0;
	icy->block_length = 0;
	icy->line_length = 0;
	icy->header_lines = 0;
}

/**
 * icy_header() - Take a header line of the answer.
 * @icy:    the state
 * @line:   the line, with or without its CR LF
 * @length: its bytes
 *
 * Only icy-metaint and icy-name mean something here; any other line is passed over.
 */
void icy_header(struct icy *icy, const char *line, size_t length)
{
	static const char metaint[] = "icy-metaint:";
	static const char name[] = "icy-name:";
	const struct text_span header = {.start = line, .length = length};
	const char *end = line + length;
	if (text_starts_with(&header, metaint))
	{
		struct text_span value = text_trim(line + strlen(metaint), end);
		icy->metaint = text_number(&value.start, end);
		icy->sound_left = icy->metaint;
	}
	else if (text_starts_with(&header, name))
	{
		struct text_span value = text_trim(line + strlen(name), end);
		utf8_from_text(value.start, value.length, icy->name, sizeof(icy->name));
	}
}

/**
 * header_line_end() - A header line at the body's start is complete: the status line, another one, or the empty line
 * that ends them.
 * @icy: the state, with the line
 */
static void header_line_end(struct icy *icy)
{
	const struct text_span line = text_trim(icy->line, icy->line + icy->line_length);
	icy->line_length = 0;
	if (icy->header_lines++ == 0)
	{
		const char *status = line.start + strlen(status_start);
		if (!text_starts_with(&line, status_start) || text_number(&status, line.start + line.length) != STATUS_OK)
			icy->phase = ICY_REFUSED;
	}
	else if (line.length != 0)
		icy_header(icy, line.start, line.length);
	else
		icy->phase = ICY_SOUND;
}

/**
 * headers_take() - Take the header lines at the body's start.
 * @icy:    the state, its phase ICY_HEADERS
 * @data:   the next bytes of the body
 * @length: how many
 *
 * Return: the bytes taken: up to the end of the headers, or all of them.
 */
static size_t headers_take(struct icy *icy, const char *data, size_t length)
{
	size_t at = 0;
	while (at < length && icy->phase == ICY_HEADERS)
	{
		char byte = data[at++];
		if (byte == '\n')
			header_line_end(icy);
		else if (icy->line_length + 1 < sizeof(icy->line))
			icy->line[icy->line_length++] = byte;
	}
	return at;
}

/* ---- the sound and the blocks between it --------------------------------------------- */

/**
 * sound_take() - Hand on the sound up to the next block.
 * @icy:    the state, its phase ICY_SOUND
 * @data:   the next bytes of the body
 * @length: how many
 * @sound:  takes the sound
 * @user:   for @sound
 *
 * Return: the bytes taken.
 */
static size_t sound_take(struct icy *icy, const char *data, size_t length, icy_sound_callback sound, void *user)
{
	if (icy->metaint == 0) /* no blocks: all of the body */
	{
		sound(user, data, length);
		return length;
	}
	size_t count = length < icy->sound_left ? length : icy->sound_left;
	sound(user, data, count);
	icy->sound_left -= (uint32_t)count;
	if (icy->sound_left == 0)
		icy->phase = ICY_LENGTH;
	return count;
}

/**
 * block_start() - Take the length byte of a block.
 * @icy:         the state, its phase ICY_LENGTH
 * @length_byte: the byte; 0 for a block without text: the title stays, and sound follows
 */
static void block_start(struct icy *icy, char length_byte)
{
	icy->block_left = (uint32_t)(unsigned char)length_byte * ICY_BLOCK_UNIT;
	icy->block_length = 0;
	icy->sound_left = icy->metaint;
	icy->phase = icy->block_left != 0 ? ICY_BLOCK : ICY_SOUND;
}

/**
 * title_take() - Take the title out of a block.
 * @icy: the state, the block complete
 *
 * A server may send the same title again and again: only another one counts as a change.
 */
static void title_take(struct icy *icy)
{
	const char *start = strstr(icy->block, title_start);
	if (start == NULL)
		return;
	start += strlen(title_start);
	const char *end = strstr(start, title_end);
	size_t length = end != NULL ? (size_t)(end - start) : strlen(start);
	char title[ICY_TITLE_SIZE];
	utf8_from_text(start, length, title, sizeof(title));
	if (strcmp(title, icy->title) == 0)
		return;
	strcpy(icy->title, title);
	icy->titles++;
}

/**
 * block_take() - Take a block's text.
 * @icy:    the state, its phase ICY_BLOCK
 * @data:   the next bytes of the body
 * @length: how many
 *
 * Return: the bytes taken.
 */
static size_t block_take(struct icy *icy, const char *data, size_t length)
{
	size_t count = length < icy->block_left ? length : icy->block_left;
	memcpy(icy->block + icy->block_length, data, count);
	icy->block_length += (uint32_t)count;
	icy->block_left -= (uint32_t)count;
	if (icy->block_left == 0)
	{
		icy->block[icy->block_length] = 0;
		title_take(icy);
		icy->phase = ICY_SOUND;
	}
	return count;
}

/**
 * icy_take() - Take the next piece of the body.
 * @icy:    the state
 * @data:   the bytes
 * @length: how many
 * @sound:  takes the sound, in runs as long as they are in @data
 * @user:   for @sound
 *
 * The title is taken before the sound behind its block is handed on.  With the phase ICY_REFUSED afterwards the body is
 * not a radio's, and nothing more is taken from it.
 */
void icy_take(struct icy *icy, const char *data, size_t length, icy_sound_callback sound, void *user)
{
	while (length > 0 && icy->phase != ICY_REFUSED)
	{
		size_t taken = 1;
		if (icy->phase == ICY_HEADERS)
			taken = headers_take(icy, data, length);
		else if (icy->phase == ICY_SOUND)
			taken = sound_take(icy, data, length, sound, user);
		else if (icy->phase == ICY_LENGTH)
			block_start(icy, data[0]);
		else
			taken = block_take(icy, data, length);
		data += taken;
		length -= taken;
	}
}
