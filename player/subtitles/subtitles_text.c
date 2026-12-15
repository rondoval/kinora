/* SPDX-License-Identifier: MPL-2.0 */
/*
 * subtitles_text.c - a cue's text made plain: sound UTF-8, the markup of
 * SubRip (<i>...</i>) and ASS ({\i1}, {\an8}, \N) turned into marks where it
 * says italic, bold or "at the top", and dropped where it says anything else.
 */
#include <libraries/demuxer.h>

#include "subtitles_private.h"
#include "utf8.h"

#define ASS_FIELDS_BEFORE_TEXT 8u /* the commas before an ASS event's text in a Matroska packet */
#define MOVTEXT_LENGTH_BYTES 2u   /* an MP4 timed text sample starts with its text's length, high byte first */
#define ASCII_LOWER_CASE 0x20u    /* set in an ASCII letter makes it lower case; '/' has it already */

/**
 * bracket_skip() - Step over markup between two brackets, if it starts here.
 * @from:   the text
 * @length: its bytes
 * @open:   the character that opens the markup
 * @close:  the one that closes it
 *
 * Return: the bytes of the markup, 0 when none starts here or it never closes.
 */
static ULONG bracket_skip(const UBYTE *from, ULONG length, UBYTE open, UBYTE close)
{
	if (from[0] != open)
		return 0;
	for (ULONG i = 1; i < length; i++)
		if (from[i] == close)
			return i + 1;
	return 0;
}

/**
 * ass_text() - The text of an ASS event, which stands behind the event's other fields.
 * @event: the event, as a Matroska packet holds it
 *
 * Return: the text; all of the event when it has fewer fields than an event must.
 */
static struct text_span ass_text(const struct text_span *event)
{
	ULONG commas = 0;
	for (size_t offset = 0; offset < event->length; offset++)
		if (event->start[offset] == ',' && ++commas == ASS_FIELDS_BEFORE_TEXT)
			return (struct text_span){.start = event->start + offset + 1, .length = event->length - offset - 1};
	return *event;
}

/**
 * movtext_text() - The text of an MP4 timed text sample: its length, the text, and records of its style behind it.
 * @sample: the sample
 *
 * Return: the text; what there is of it when the sample is shorter than it says.
 */
static struct text_span movtext_text(const struct text_span *sample)
{
	if (sample->length < MOVTEXT_LENGTH_BYTES)
		return (struct text_span){.start = sample->start, .length = 0};
	const UBYTE *bytes = (const UBYTE *)sample->start;
	ULONG said = (ULONG)bytes[0] << 8 | bytes[1];
	ULONG there = sample->length - MOVTEXT_LENGTH_BYTES;
	return (struct text_span){.start = sample->start + MOVTEXT_LENGTH_BYTES, .length = said < there ? said : there};
}

/**
 * text_of() - The text of a cue, without what its kind of stream puts around it.
 * @from:  the packet, or the cue's part of a SubRip file
 * @codec: DMXS_*
 *
 * Return: the text.
 */
static struct text_span text_of(const struct text_span *from, ULONG codec)
{
	if (codec == DMXS_ASS)
		return ass_text(from);
	if (codec == DMXS_MovText)
		return movtext_text(from);
	return *from;
}

/**
 * word_is() - Whether a tag's name is a word.
 * @from:   the tag's inside, between its < and >
 * @length: its bytes
 * @word:   the word, in lower case: "i", "/b"
 *
 * The name is the inside up to its first space: "i" is the name of <i>, <I>
 * and <i class="x">, not of <img>.
 *
 * Return: TRUE if it is.
 */
static BOOL word_is(const UBYTE *from, ULONG length, const char *word)
{
	ULONG i = 0;
	for (; word[i] != 0; i++)
		if (i >= length || (from[i] | ASCII_LOWER_CASE) != (UBYTE)word[i])
			return FALSE;
	return i == length || from[i] == ' ';
}

/**
 * tag_mark() - The mark an HTML-like tag of SubRip stands for.
 * @from:   the tag's inside, behind its <
 * @length: its bytes, up to its >
 *
 * Return: MARK_*, 0 for a tag that changes nothing here.
 */
static char tag_mark(const UBYTE *from, ULONG length)
{
	if (word_is(from, length, "i"))
		return MARK_ITALIC_ON;
	if (word_is(from, length, "/i"))
		return MARK_ITALIC_OFF;
	if (word_is(from, length, "b"))
		return MARK_BOLD_ON;
	if (word_is(from, length, "/b"))
		return MARK_BOLD_OFF;
	return 0;
}

/**
 * digit_between() - Whether a byte is a digit in a range.
 * @byte:  the byte
 * @first: the range's first digit
 * @last:  and its last
 *
 * Return: TRUE if it is.
 */
static BOOL digit_between(UBYTE byte, char first, char last)
{
	return byte >= (UBYTE)first && byte <= (UBYTE)last;
}

/**
 * override_top() - Whether an ASS override puts the cue at the top: an7 to an9, or the older a5 to a7.
 * @from:   behind the override's backslash
 * @length: the bytes up to the block's end
 *
 * Return: TRUE if it does.
 */
static BOOL override_top(const UBYTE *from, ULONG length)
{
	if (length < 2 || from[0] != 'a')
		return FALSE;
	return digit_between(from[1], '5', '7') || (length >= 3 && from[1] == 'n' && digit_between(from[2], '7', '9'));
}

/**
 * override_mark() - The mark one ASS override stands for.
 * @from:   behind the override's backslash
 * @length: the bytes up to the block's end
 *
 * i and b with a number switch a style on or off.
 *
 * Return: MARK_*, 0 for an override that changes nothing here.
 */
static char override_mark(const UBYTE *from, ULONG length)
{
	if (override_top(from, length))
		return MARK_TOP;
	if (length < 2 || !digit_between(from[1], '0', '9'))
		return 0;
	BOOL on = from[1] != '0';
	if (from[0] == 'i')
		return on ? MARK_ITALIC_ON : MARK_ITALIC_OFF;
	if (from[0] == 'b')
		return on ? MARK_BOLD_ON : MARK_BOLD_OFF;
	return 0;
}

/**
 * marks_put() - Write the marks a piece of markup stands for.
 * @from:   the markup, with what opens and closes it: <...> or {...}
 * @length: its bytes
 * @to:     where the marks go
 * @room:   how many fit there
 *
 * The markup leaves the plain text; what of it the renderer honours stays in
 * its place as MARK_* bytes.  A SubRip tag (<i>, </b>) stands for one mark at
 * most.  An ASS override block ({\i1\an8}) holds any number of overrides, each
 * behind a backslash, and each may stand for one: here italic on, then the cue
 * at the top.  Tags and overrides not honoured (<font>, \fs20, \pos) leave
 * nothing.
 *
 * Return: the marks written.
 */
static ULONG marks_put(const UBYTE *from, ULONG length, char *to, ULONG room)
{
	ULONG used = 0;
	/* a tag: its inside, between the < and the >, names one mark or none */
	char mark = from[0] == '<' ? tag_mark(from + 1, length - 2) : 0;
	if (mark != 0 && used < room)
		to[used++] = mark;
	/* a block: each backslash between the braces starts an override.  override_mark() gets the rest of the
	   block, from behind the backslash up to the }, and reads only the override's first letters */
	for (ULONG i = 1; from[0] == '{' && i + 1 < length; i++)
	{
		mark = from[i] == '\\' ? override_mark(from + i + 1, length - i - 2) : 0;
		if (mark != 0 && used < room)
			to[used++] = mark;
	}
	return used;
}

/**
 * markup_skip() - Step over markup that starts here: {...}, <...>.
 * @from:   the text
 * @length: its bytes
 *
 * Return: the bytes of the markup, 0 when the text here is to be kept.
 */
static ULONG markup_skip(const UBYTE *from, ULONG length)
{
	ULONG skip = bracket_skip(from, length, '{', '}');
	return skip != 0 ? skip : bracket_skip(from, length, '<', '>');
}

/**
 * line_break_here() - Whether ASS's line break, a backslash and N, starts here.
 * @from:   the text
 * @length: its bytes
 *
 * Return: TRUE if it does.
 */
static BOOL line_break_here(const UBYTE *from, ULONG length)
{
	return length >= 2 && from[0] == '\\' && (from[1] == 'N' || from[1] == 'n');
}

/**
 * plain_end() - End a plain text behind its last character that shows.
 * @plain: the text
 * @used:  its characters so far
 */
static void plain_end(char *plain, ULONG used)
{
	while (used != 0 && (plain[used - 1] == '\n' || plain[used - 1] == ' '))
		used--;
	plain[used] = 0;
}

/**
 * cue_text_plain() - Make a cue's text plain.
 * @plain: gets the text: sound UTF-8, newlines between its lines, MARK_* for the markup that is honoured, cut to fit
 * @room:  its bytes
 * @from:  the text as the file or the packet holds it, in UTF-8 or ISO-8859-1
 * @codec: DMXS_*: what stands around the text, and what kind of markup it may hold
 */
void cue_text_plain(char *plain, ULONG room, const struct text_span *from, ULONG codec)
{
	const struct text_span span = text_of(from, codec);
	const UBYTE *text = (const UBYTE *)span.start;
	ULONG offset = 0, used = 0;
	while (offset < span.length && text[offset] != 0 && used + UTF8_BYTES_MOST < room)
	{
		uint32_t code = '\n';
		ULONG skip = markup_skip(text + offset, span.length - offset);
		if (skip != 0)
		{
			used += marks_put(text + offset, skip, plain + used, room - used - UTF8_BYTES_MOST);
			offset += skip;
			continue;
		}
		if (line_break_here(text + offset, span.length - offset))
			offset += 2;
		else
			offset += utf8_next(span.start + offset, span.length - offset, &code);
		if (code != '\r' && (code > MARK_LAST || code == '\n'))
			used += utf8_put(plain + used, code);
	}
	plain_end(plain, used);
}
