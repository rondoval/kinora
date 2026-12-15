/* SPDX-License-Identifier: MPL-2.0 */
/*
 * hls.c - HLS master playlists: their variants, and cutting one down to one variant (hls.h).
 *
 * A tag's line has a list of attributes behind its colon: NAME=value,NAME="value, with a comma".
 */
#include <ctype.h>
#include <string.h>

#include "hls.h"
#include "text.h"

#define DECIMAL 10u
#define FRAME_RATE_SCALE 1000u /* hls_variant.frame_rate counts thousandths */
#define FRAME_RATE_MOST 1000u  /* pictures a second; a higher rate is nonsense, and taken as not given */

static const char variant_tag[] = "#EXT-X-STREAM-INF:";
static const char rendition_tag[] = "#EXT-X-MEDIA:";

/* An attribute of a tag's list */
struct attribute
{
	struct text_span name;  /* its name */
	struct text_span value; /* its value, without the quotes */
};

/* ---- attributes ---------------------------------------------------------------------- */

/**
 * attribute_next() - The next attribute of a tag's list.
 * @list:      where the rest of the list starts; moved past the attribute
 * @end:       the list's end
 * @attribute: gets it
 *
 * Return: 1 with an attribute, 0 at the list's end.
 */
static int attribute_next(const char **list, const char *end, struct attribute *attribute)
{
	while (*list < end && (**list == ',' || isspace((unsigned char)**list)))
		(*list)++; /* the comma is still there after a value in quotes */
	const char *equals = memchr(*list, '=', (size_t)(end - *list));
	if (equals == NULL)
		return 0;
	attribute->name = text_trim(*list, equals);
	*list = equals + 1;
	char separator = ',';
	if (*list < end && **list == '"')
	{
		separator = '"';
		(*list)++;
	}
	text_item_next(list, end, separator, &attribute->value);
	return 1;
}

/**
 * attribute_find() - Find an attribute of a tag.
 * @line:  the tag's line
 * @tag:   the tag, with its colon
 * @name:  the attribute's name
 * @value: gets its value
 *
 * Return: 1 when the tag has it.
 */
static int attribute_find(const struct text_span *line, const char *tag, const char *name, struct text_span *value)
{
	const char *list = line->start + strlen(tag), *end = line->start + line->length;
	struct attribute attribute;
	while (attribute_next(&list, end, &attribute))
		if (attribute.name.length == strlen(name) && memcmp(attribute.name.start, name, attribute.name.length) == 0)
		{
			*value = attribute.value;
			return 1;
		}
	return 0;
}

/* ---- variants ------------------------------------------------------------------------ */

/**
 * resolution_take() - Note a variant's picture size.
 * @variant: the variant
 * @value:   the value of RESOLUTION: "1920x1080"
 */
static void resolution_take(struct hls_variant *variant, const struct text_span *value)
{
	const char *at = value->start, *end = value->start + value->length;
	variant->width = text_number(&at, end);
	if (at < end && (*at == 'x' || *at == 'X'))
	{
		at++;
		variant->height = text_number(&at, end);
	}
}

/**
 * frame_rate_of() - A frame rate in thousandths.
 * @value: the value of FRAME-RATE: "25", "29.970"
 *
 * Return: the rate, 0 for a nonsensical one.
 */
static uint32_t frame_rate_of(const struct text_span *value)
{
	const char *at = value->start, *end = value->start + value->length;
	uint32_t rate = text_number(&at, end);
	if (rate > FRAME_RATE_MOST)
		return 0;
	rate *= FRAME_RATE_SCALE;
	if (at < end && *at == '.')
		at++;
	for (uint32_t scale = FRAME_RATE_SCALE / DECIMAL; scale != 0; scale /= DECIMAL)
		if (at < end && isdigit((unsigned char)*at))
			rate += (uint32_t)(*at++ - '0') * scale;
	return rate;
}

/**
 * variant_describe() - Read what a variant's tag says.
 * @line:    the #EXT-X-STREAM-INF line
 * @variant: gets it
 */
static void variant_describe(const struct text_span *line, struct hls_variant *variant)
{
	*variant = (struct hls_variant){0};
	struct text_span value;
	if (attribute_find(line, variant_tag, "BANDWIDTH", &value))
		variant->bandwidth = text_number(&value.start, value.start + value.length);
	if (attribute_find(line, variant_tag, "RESOLUTION", &value))
		resolution_take(variant, &value);
	if (attribute_find(line, variant_tag, "FRAME-RATE", &value))
		variant->frame_rate = frame_rate_of(&value);
	if (attribute_find(line, variant_tag, "CODECS", &value))
		variant->codecs = hls_codecs_read(&value);
}

/* A variant's two lines in the master */
struct variant_lines
{
	struct text_span tag; /* the #EXT-X-STREAM-INF line, which describes it */
	struct text_span uri; /* the first line after it that is no tag or comment: where its media playlist is */
};

/**
 * variant_next() - The next variant of a master.
 * @text:    where the rest of the master starts; moved past the variant
 * @end:     the master's end
 * @variant: gets its lines
 *
 * A tag that no URI follows before the next one describes nothing, and is passed over.
 *
 * Return: 1 with a variant, 0 when there is no other.
 */
static int variant_next(const char **text, const char *end, struct variant_lines *variant)
{
	struct text_span line;
	int described = 0;
	while (text_line_next(text, end, &line))
	{
		if (text_starts_with(&line, variant_tag))
		{
			variant->tag = line;
			described = 1;
		}
		else if (described && text_line_is_entry(&line))
		{
			variant->uri = line;
			return 1;
		}
	}
	return 0;
}

/**
 * hls_variants() - Describe a master's variants, in the order they are in.
 * @text:     the master
 * @length:   its bytes
 * @variants: gets them
 * @most:     how many there is room for
 *
 * Return: how many were described.
 */
size_t hls_variants(const char *text, size_t length, struct hls_variant *variants, size_t most)
{
	const char *end = text + length;
	struct variant_lines lines;
	size_t count = 0;
	while (count < most && variant_next(&text, end, &lines))
		variant_describe(&lines.tag, &variants[count++]);
	return count;
}

/* ---- the master cut down to one variant ---------------------------------------------- */

/**
 * rendition_kept() - Whether a rendition goes with the chosen variant.
 * @line:    the rendition's #EXT-X-MEDIA line
 * @variant: the variant's #EXT-X-STREAM-INF line
 *
 * It does when it is in the group the variant names for its type: the attribute that names the group is called as the
 * type is.  Only sound and video are of use: FFmpeg here has no WebVTT, which the subtitles are in.
 *
 * Return: 1 when it does.
 */
static int rendition_kept(const struct text_span *line, const struct text_span *variant)
{
	static const char *const types[] = {"AUDIO", "VIDEO"};
	struct text_span type, group, wanted;
	if (!attribute_find(line, rendition_tag, "TYPE", &type) || !attribute_find(line, rendition_tag, "GROUP-ID", &group))
		return 0;
	for (size_t i = 0; i < sizeof(types) / sizeof(types[0]); i++)
		if (text_starts_with(&type, types[i]))
			return attribute_find(variant, variant_tag, types[i], &wanted) && wanted.length == group.length &&
			       memcmp(wanted.start, group.start, group.length) == 0;
	return 0;
}

/**
 * line_kept() - Whether a line of the master stays when it is cut down to one variant.
 * @line:   the line
 * @chosen: the variant's lines
 *
 * Return: 1 for the variant's own lines, its renditions, and every line that belongs to no variant.
 */
static int line_kept(const struct text_span *line, const struct variant_lines *chosen)
{
	if (text_starts_with(line, variant_tag) || text_line_is_entry(line))
		return line->start == chosen->tag.start || line->start == chosen->uri.start;
	if (text_starts_with(line, rendition_tag))
		return rendition_kept(line, &chosen->tag);
	return line->length != 0;
}

/**
 * hls_master_keep() - Cut a master down to one variant.
 * @text:   the master
 * @length: its bytes
 * @index:  the variant, as hls_variants() counts them
 * @out:    gets the new master: @length + 1 bytes are enough, as only the end of the last line can be new
 *
 * A byte-order mark is left out: FFmpeg wants "#EXTM3U" as the very first bytes.
 *
 * Return: the bytes of the new master; 0 when there is no such variant.
 */
size_t hls_master_keep(const char *text, size_t length, size_t index, char *out)
{
	const char *end = text + length;
	text_byte_order_mark_skip(&text, end);
	const char *at = text;
	struct variant_lines chosen;
	for (size_t i = 0; i <= index; i++)
		if (!variant_next(&at, end, &chosen))
			return 0;
	struct text_span line;
	size_t written = 0;
	while (text_line_next(&text, end, &line))
	{
		if (!line_kept(&line, &chosen))
			continue;
		memcpy(out + written, line.start, line.length);
		written += line.length;
		out[written++] = '\n';
	}
	return written;
}
