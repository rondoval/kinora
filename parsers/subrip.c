/* SPDX-License-Identifier: MPL-2.0 */
/*
 * subrip.c - the cues of a SubRip file, one after another (subrip.h).
 *
 * A cue starts at its time line, the one thing that only a cue has.  What
 * stands between two cues is passed over: the number before the time line,
 * which files get wrong, more than one empty line, a byte-order mark.
 */
#include <ctype.h>
#include <string.h>

#include "subrip.h"
#include "time_units.h"

#define TIME_ARROW "-->" /* in a time line, between the start and the end */

/**
 * line_take() - The next line of a file, whole.
 * @text: where the rest of the file starts; moved past the line
 * @end:  the file's end
 *
 * A line ends behind its LF.  A CR before that stays in the line, so a line
 * with nothing else in it is an empty one, not two.
 *
 * Return: the line with its line end; of length 0 at the file's end.
 */
static struct text_span line_take(const char **text, const char *end)
{
	const char *start = *text;
	const char *feed = memchr(start, '\n', (size_t)(end - start));
	*text = feed != NULL ? feed + 1 : end;
	return (struct text_span){.start = start, .length = (size_t)(*text - start)};
}

/**
 * word_skip() - Step over a word and the blanks before it.
 * @text: the text; moved behind the word when it is there
 * @end:  its end
 * @word: the word
 *
 * Return: 1 when the text went on with the word.
 */
static int word_skip(const char **text, const char *end, const char *word)
{
	struct text_span rest = text_trim(*text, end);
	if (!text_starts_with(&rest, word))
		return 0;
	*text = rest.start + strlen(word);
	return 1;
}

/**
 * number_read() - Read a number and the blanks before it.
 * @text:   the text; moved behind the number
 * @end:    its end
 * @number: gets it
 *
 * Return: 1, 0 when the text does not go on with a digit.
 */
static int number_read(const char **text, const char *end, uint32_t *number)
{
	while (*text < end && isspace((unsigned char)**text))
		(*text)++;
	if (*text == end || !isdigit((unsigned char)**text))
		return 0;
	*number = text_number(text, end);
	return 1;
}

/**
 * time_read() - Read one of a time line's two times.
 * @text: "hh:mm:ss,mmm"; moved behind it
 * @end:  its end
 * @time: gets the time, in microseconds
 *
 * Some files write a point where the comma belongs: any character will do.
 *
 * Return: 1 when the text is a time.
 */
static int time_read(const char **text, const char *end, int64_t *time)
{
	uint32_t hours, minutes, seconds, milliseconds;
	if (!number_read(text, end, &hours) || !word_skip(text, end, ":") || !number_read(text, end, &minutes) ||
	    !word_skip(text, end, ":") || !number_read(text, end, &seconds) || *text == end)
		return 0;
	(*text)++; /* the comma */
	if (!number_read(text, end, &milliseconds))
		return 0;
	int64_t whole = ((int64_t)hours * MINUTES_PER_HOUR + minutes) * SECONDS_PER_MINUTE + seconds;
	*time = (whole * MILLISECONDS_PER_SECOND + milliseconds) * MICROSECONDS_PER_MILLISECOND;
	return 1;
}

/**
 * times_read() - Read a cue's time line.
 * @line: "00:00:01,000 --> 00:00:04,000"; what follows is passed over: some files give the cue a place there
 * @cue:  gets the two times
 *
 * Return: 1 when the line is one.
 */
static int times_read(const struct text_span *line, struct subrip_cue *cue)
{
	const char *text = line->start, *end = line->start + line->length;
	return time_read(&text, end, &cue->start) && word_skip(&text, end, TIME_ARROW) && time_read(&text, end, &cue->end);
}

/**
 * subrip_next() - The next cue of a SubRip file.
 * @text: where the rest of the file starts; moved past the cue
 * @end:  the file's end
 * @cue:  gets the cue; its text points into the file and may be empty
 *
 * The cue's text ends before an empty line.  A line of blanks is not empty:
 * files use one for a gap within a text.
 *
 * Return: 1 with a cue, 0 when the file holds no more.
 */
int subrip_next(const char **text, const char *end, struct subrip_cue *cue)
{
	text_byte_order_mark_skip(text, end);
	struct text_span line;
	do
	{
		line = line_take(text, end);
		if (line.length == 0)
			return 0;
	} while (!times_read(&line, cue));

	cue->text = (struct text_span){.start = *text, .length = 0};
	for (;;)
	{
		line = line_take(text, end);
		if (line.length == 0 || line.start[0] == '\n' || line.start[0] == '\r')
			return 1;
		cue->text.length += line.length;
	}
}
