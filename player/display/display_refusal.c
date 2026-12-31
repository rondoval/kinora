/* SPDX-License-Identifier: MPL-2.0 */
/*
 * display_refusal.c - the sentence that says why a full screen or an overlay does not take the pictures (display_refusal.h).
 */
#include <stdio.h>

#include "display_refusal.h"

#define VALUE_SIZE 48u /* the most a sentence's value takes as text, with its NUL */

/* What a sentence names between its words */
enum sentence_value
{
	VALUE_NONE,    /* nothing */
	VALUE_MODE,    /* the screen asked for: its size and depth */
	VALUE_DEPTH,   /* the screen asked for: its depth */
	VALUE_ROWS,    /* a row's pixels, and the group the decoder writes */
	VALUE_ADDRESS, /* the bitmap's address */
	VALUE_ERROR,   /* the decoder's error */
};

/* The sentence for a reason: its words before the value, the value, its words after it.  A line of a requester stays
   within some 80 characters, as one wider than the screen does not come up: a longer sentence breaks in two. */
struct refusal_sentence
{
	enum display_refusal_reason reason; /* the reason */
	const char *before;                 /* the words before the value */
	enum sentence_value value;          /* the value */
	const char *after;                  /* the words after it, without the full stop */
};

static const struct refusal_sentence sentences[] = {
    {REFUSAL_NO_SCREEN, "Picasso96 opened no ", VALUE_MODE,
     ";\nits screen memory may be too small (videocore,mem in config.txt)"},
    {REFUSAL_NO_MEMORY, "The Amiga ran out of memory", VALUE_NONE, ""},
    {REFUSAL_NO_LOCK, "Picasso96 did not say where the screen's bitmap is", VALUE_NONE, ""},
    {REFUSAL_OFF_CARD, "The decoder cannot write the screen's bitmap: Picasso96 keeps it outside its\nscreen memory, "
                       "which may be too small (videocore,mem in config.txt)",
     VALUE_NONE, ""},
    {REFUSAL_ROWS, "The screen's rows of ", VALUE_ROWS,
     ",\nas the decoder writes them; another screen mode in the settings may do"},
    {REFUSAL_ADDRESS, "The screen's bitmap at ", VALUE_ADDRESS, " does not start on a long word"},
    {REFUSAL_TOO_SMALL, "The screen is too small for the picture;\nanother screen mode in the settings may do",
     VALUE_NONE, ""},
    {REFUSAL_NO_FLIPPER, "The process that shows the screen's pictures did not start", VALUE_NONE, ""},
    {REFUSAL_FORMAT, "No decoder of the film writes screens of ", VALUE_DEPTH,
     ";\nanother screen mode in the settings may do"},
    {REFUSAL_OUTPUT, "The decoder cannot write a ", VALUE_MODE,
     ";\nanother screen mode in the settings may do"},
    {REFUSAL_FRAMES, "The decoder did not take the screen's memory to write its pictures in", VALUE_NONE, ""},
    {REFUSAL_DECODER_MEMORY, "The VideoCore's own memory has no room for the decoder's pictures;\n"
                             "raise gpu_mem in config.txt",
     VALUE_NONE, ""},
    {REFUSAL_DECODER_ERROR, "The decoder failed when told of the screen", VALUE_ERROR, ""},
    {REFUSAL_OVERLAY, "The display's overlay did not take the decoder's pictures", VALUE_ERROR, ""},
    {REFUSAL_COVERED, "Something covers the picture, which the display's overlay cannot show then", VALUE_NONE, ""},
};

/**
 * sentence_for() - The sentence for a reason.
 * @reason: the reason
 *
 * Return: the sentence, NULL for REFUSAL_NONE and any reason the table does not know.
 */
static const struct refusal_sentence *sentence_for(enum display_refusal_reason reason)
{
	for (size_t i = 0; i < sizeof(sentences) / sizeof(sentences[0]); i++)
		if (sentences[i].reason == reason)
			return &sentences[i];
	return NULL;
}

/**
 * value_write() - Write a sentence's value.
 * @value:   what it is
 * @refusal: the refusal, its detail
 * @mode:    the screen asked for
 * @text:    gets the value, empty for none
 * @room:    its bytes
 */
static void value_write(enum sentence_value value, const struct display_refusal *refusal,
                        const struct display_mode_size *mode, char *text, size_t room)
{
	text[0] = 0;
	switch (value)
	{
	case VALUE_MODE:
		snprintf(text, room, "%lux%lu screen of %lu bits", mode->width, mode->height, mode->depth);
		break;
	case VALUE_DEPTH:
		snprintf(text, room, "%lu bits", mode->depth);
		break;
	case VALUE_ROWS:
		snprintf(text, room, "%ld pixels are not whole groups of %u", refusal->detail, DISPLAY_ROW_GROUP);
		break;
	case VALUE_ADDRESS:
		snprintf(text, room, "0x%08lx", (unsigned long)refusal->detail);
		break;
	case VALUE_ERROR:
		snprintf(text, room, " (error %ld)", refusal->detail);
		break;
	case VALUE_NONE:
		break;
	}
}

/**
 * display_refusal_write() - Write why a screen does not take the pictures, as one sentence.
 * @refusal: the refusal
 * @mode:    the screen the front asked for
 * @text:    gets the sentence, with its full stop, in one or two lines; empty for REFUSAL_NONE
 * @room:    its bytes; DISPLAY_REFUSAL_SIZE holds every one
 */
void display_refusal_write(const struct display_refusal *refusal, const struct display_mode_size *mode, char *text,
                           size_t room)
{
	if (room == 0)
		return;
	text[0] = 0;
	const struct refusal_sentence *sentence = sentence_for(refusal->reason);
	if (sentence == NULL)
		return;
	char value[VALUE_SIZE];
	value_write(sentence->value, refusal, mode, value, sizeof(value));
	snprintf(text, room, "%s%s%s.", sentence->before, value, sentence->after);
}
