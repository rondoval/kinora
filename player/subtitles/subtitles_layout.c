/* SPDX-License-Identifier: MPL-2.0 */
/*
 * subtitles_layout.c - one cue laid out and drawn: its characters measured
 * and cut into lines no wider than the picture allows, each line centred.
 */
#include <string.h>

#include "subtitles_private.h"
#include "utf8.h"

#define ROUNDING_SLACK 2u /* pixels beyond the widest line: its width is cut to whole pixels, each pen rounded */

/**
 * mark_take() - Take a mark of a cue's text.
 * @code:  the character
 * @style: the style the characters behind it are drawn in, changed by a style's mark
 *
 * MARK_TOP is taken too: the cue's edge is known from it already (cue.top).
 *
 * Return: TRUE when the character was a mark.
 */
static BOOL mark_take(ULONG code, UBYTE *style)
{
	switch (code)
	{
	case MARK_ITALIC_ON:
		*style |= STYLE_ITALIC;
		return TRUE;
	case MARK_ITALIC_OFF:
		*style &= (UBYTE)~STYLE_ITALIC;
		return TRUE;
	case MARK_BOLD_ON:
		*style |= STYLE_BOLD;
		return TRUE;
	case MARK_BOLD_OFF:
		*style &= (UBYTE)~STYLE_BOLD;
		return TRUE;
	case MARK_TOP:
		return TRUE;
	default:
		return FALSE;
	}
}

/**
 * glyphs_from_text() - Turn a cue's text into glyphs, each with its style and its advance.
 * @font:   the font, its size set
 * @text:   the cue's text, UTF-8, with its style marks
 * @glyphs: gets the characters; the marks are taken out and left as each one's style
 * @room:   how many it holds; the text is cut there
 *
 * Return: how many there are.
 */
static ULONG glyphs_from_text(struct font *font, const char *text, struct glyph *glyphs, ULONG room)
{
	ULONG count = 0;
	size_t length = strlen(text);
	UBYTE style = 0;

	while (length != 0 && count < room)
	{
		struct glyph *glyph = &glyphs[count];
		size_t used = utf8_next(text, length, &glyph->code);
		text += used;
		length -= used;
		if (mark_take(glyph->code, &style))
			continue;
		glyph->advance = 0;
		glyph->style = style;
		if (glyph->code != '\n')
			font_measure(font, glyph, count != 0 && glyph[-1].code != '\n' ? glyph - 1 : NULL);
		count++;
	}
	return count;
}

/**
 * line_fit() - How many of a cue's glyphs make its next line.
 * @glyphs: the glyphs left
 * @count:  how many
 * @most:   the widest the line may be, in 1/64 pixel
 * @width:  gets the line's width, in 1/64 pixel
 *
 * The line ends at a newline, or at the last space before the width runs
 * out; a first word too wide is taken whole.
 *
 * Return: the line's glyphs.
 */
static ULONG line_fit(const struct glyph *glyphs, ULONG count, LONG most, LONG *width)
{
	ULONG fits = 0, length = 0;
	LONG fits_width = 0;
	*width = 0;
	for (; length < count && glyphs[length].code != '\n'; length++)
	{
		if (glyphs[length].code == ' ')
		{
			fits = length;
			fits_width = *width;
		}
		*width += glyphs[length].advance;
		if (*width > most && fits != 0)
		{
			*width = fits_width;
			return fits;
		}
	}
	return length;
}

/**
 * line_cut() - Take the next line off a cue's glyphs, no wider than allowed.
 * @glyphs: the glyphs left
 * @count:  how many
 * @most:   the widest the line may be, in 1/64 pixel
 * @line:   gets the line's count and width
 *
 * Return: the glyphs used up: the line's and the spaces or the newline behind it.
 */
static ULONG line_cut(const struct glyph *glyphs, ULONG count, LONG most, struct line *line)
{
	LONG width;
	line->count = line_fit(glyphs, count, most, &width);
	line->width = (ULONG)(width / PIXEL_UNITS);
	ULONG used = line->count;
	while (used < count && glyphs[used].code == ' ')
		used++;
	if (used < count && glyphs[used].code == '\n')
		used++;
	return used;
}

/**
 * lines_cut() - Cut a cue's glyphs into lines.
 * @layout: the cue, its glyphs set; gets the lines
 * @count:  the glyphs
 * @most:   the widest a line may be, in pixels
 *
 * Return: the widest line's pixels.
 */
static ULONG lines_cut(struct layout *layout, ULONG count, ULONG most)
{
	ULONG first = 0, widest = 0;
	layout->line_count = 0;
	while (first < count && layout->line_count < LINES_MOST)
	{
		struct line *line = &layout->lines[layout->line_count++];
		line->first = first;
		first += line_cut(layout->glyphs + first, count - first, (LONG)most * PIXEL_UNITS, line);
		if (line->width > widest)
			widest = line->width;
	}
	return widest;
}

/**
 * layout_make() - Lay a cue out.
 * @layout: gets the cue's lines and size
 * @font:   the font, its size set
 * @text:   the cue's text, UTF-8, with its style marks
 * @most:   the widest a line may be, in pixels
 * @glyphs: room for the cue's characters, which the layout points to
 * @room:   how many it holds; the text is cut there
 *
 * Return: the glyphs used.
 */
ULONG layout_make(struct layout *layout, struct font *font, const char *text, ULONG most, struct glyph *glyphs, ULONG room)
{
	ULONG count = glyphs_from_text(font, text, glyphs, room);
	layout->glyphs = glyphs;
	ULONG widest = lines_cut(layout, count, most);
	layout->width = widest + 2 * font_outline(font) + ROUNDING_SLACK;
	layout->height = layout->line_count * font_line_height(font) + 2 * font_outline(font);
	return count;
}

/**
 * layout_draw() - Draw a cue into the two planes, each line centred.
 * @layout: the cue
 * @font:   the font, its size as the cue was laid out with
 * @top:    the planes' row where the cue's rows begin
 * @text_plane:    gets the glyphs
 * @outline_plane: gets the glyphs with their outline
 */
void layout_draw(const struct layout *layout, struct font *font, ULONG top, struct plane *text_plane, struct plane *outline_plane)
{
	for (ULONG i = 0; i < layout->line_count; i++)
	{
		const struct line *line = &layout->lines[i];
		LONG pen_x = (LONG)(text_plane->width - line->width) / 2 * PIXEL_UNITS; /* where the next glyph goes: 1/64 pixel, the line centred */
		LONG baseline_row = (LONG)(top + font_outline(font) + i * font_line_height(font) + font_ascent(font)); /* the row the letters sit on */
		for (ULONG j = 0; j < line->count; j++)
		{
			const struct glyph *glyph = &layout->glyphs[line->first + j];
			if (glyph->code != ' ')
				font_draw(font, glyph, (pen_x + PIXEL_UNITS / 2) / PIXEL_UNITS, baseline_row, text_plane, outline_plane);
			pen_x += glyph->advance;
		}
	}
}
