/* SPDX-License-Identifier: MPL-2.0 */
/*
 * playlist.c - playlists: telling one from a film, and reading its entries (playlist.h).
 */
#include <string.h>

#include "playlist.h"
#include "text.h"

static const char pls_head[] = "[playlist]";
static const char m3u_head[] = "#EXTM3U";
static const char title_tag[] = "#EXTINF:";

/*
 * The tags that tell HLS.  Every HLS playlist has one of the first two.  But a master can have so many "#EXT-X-MEDIA:"
 * lines before them, for other languages and subtitles, that they are past the bytes playlist_kind() is given.
 */
static const char *const hls_tags[] = {"#EXT-X-TARGETDURATION", "#EXT-X-STREAM-INF", "#EXT-X-MEDIA"};

/* ---- what a text is ------------------------------------------------------------------ */

/**
 * m3u_kind() - Whether an M3U is HLS's.
 * @text: the M3U
 * @end:  its end
 *
 * Return: PLAYLIST_HLS when one of HLS's tags is in it, else PLAYLIST_M3U.
 */
static enum playlist_kind m3u_kind(const char *text, const char *end)
{
	struct text_span line;
	while (text_line_next(&text, end, &line))
		for (size_t i = 0; i < sizeof(hls_tags) / sizeof(hls_tags[0]); i++)
			if (text_starts_with(&line, hls_tags[i]))
				return PLAYLIST_HLS;
	return PLAYLIST_M3U;
}

/**
 * playlist_kind() - Tell what a text is by its content: servers give playlists wrong names and types.
 * @text:   the text, or the start of a longer one; it may be the start of a film
 * @length: its bytes
 *
 * The first line that is no comment decides.  An M3U without its "#EXTM3U" is only told when that line is an address:
 * any text could be a list of paths.
 *
 * Return: the kind, PLAYLIST_NONE for anything that is no playlist.
 */
enum playlist_kind playlist_kind(const char *text, size_t length)
{
	const char *end = text + length;
	if (memchr(text, 0, length) != NULL)
		return PLAYLIST_NONE; /* a film or sound: no text has a NUL in it */
	text_byte_order_mark_skip(&text, end);
	struct text_span line;
	while (text_line_next(&text, end, &line))
	{
		if (text_starts_with(&line, pls_head))
			return PLAYLIST_PLS;
		if (text_starts_with(&line, m3u_head))
			return m3u_kind(text, end);
		if (text_line_is_entry(&line))
			return text_is_address(line.start, line.length) ? PLAYLIST_M3U : PLAYLIST_NONE;
	}
	return PLAYLIST_NONE;
}

/* ---- the entries of a .pls ----------------------------------------------------------- */

/* A line of a .pls: "FileN=value" or "TitleN=value" */
struct pls_line
{
	uint32_t number;        /* N, which a file and its title have in common; 0 when the line has none */
	struct text_span value; /* what comes after the '=' */
};

/**
 * pls_line_read() - Read a line of a .pls.
 * @line: the line
 * @word: the word the line has to start with: "File" or "Title"
 * @read: gets its number and its value
 *
 * Return: 1 when the line has this form, and a value.
 */
static int pls_line_read(const struct text_span *line, const char *word, struct pls_line *read)
{
	if (!text_starts_with(line, word))
		return 0;
	const char *at = line->start + strlen(word), *end = line->start + line->length;
	read->number = text_number(&at, end);
	const struct text_span rest = text_trim(at, end);
	if (!text_starts_with(&rest, "="))
		return 0;
	read->value = text_trim(rest.start + 1, end);
	return read->value.length != 0;
}

/**
 * pls_title_find() - Find the title of a .pls's entry in a part of the .pls.
 * @text:   the part
 * @end:    its end
 * @number: the entry's number
 * @item:   the entry; gets the title
 *
 * Return: 1 when the title is there.
 */
static int pls_title_find(const char *text, const char *end, uint32_t number, struct playlist_item *item)
{
	struct text_span line;
	struct pls_line read;
	while (text_line_next(&text, end, &line))
		if (pls_line_read(&line, "Title", &read) && read.number == number)
		{
			item->title = read.value.start;
			item->title_length = read.value.length;
			return 1;
		}
	return 0;
}

/**
 * pls_item_read() - Read an entry of a .pls: a "FileN" line, and the "TitleN" line that belongs to it.
 * @line: the line
 * @text: the .pls
 * @end:  its end
 * @item: gets the entry
 *
 * The title may be anywhere.  It is looked for behind the entry first, as it is the next line in nearly every .pls.
 *
 * Return: 1 for an entry, 0 for any other line.
 */
static int pls_item_read(const struct text_span *line, const char *text, const char *end, struct playlist_item *item)
{
	struct pls_line read;
	if (!pls_line_read(line, "File", &read))
		return 0;
	*item = (struct playlist_item){.entry = read.value.start, .length = read.value.length};
	if (!pls_title_find(line->start, end, read.number, item))
		pls_title_find(text, line->start, read.number, item);
	return 1;
}

/* ---- the entries of an M3U ----------------------------------------------------------- */

/**
 * m3u_title_read() - Read the title from an M3U's "#EXTINF:seconds attributes,title".
 * @line: the line
 * @item: the entry that will follow; gets the title, none when the line has no comma or nothing after it
 *
 * The title starts after the first comma outside quotes: attributes (name="value") may have commas in their values.
 */
static void m3u_title_read(const struct text_span *line, struct playlist_item *item)
{
	const char *at = line->start + strlen(title_tag), *end = line->start + line->length;
	int quoted = 0;
	for (; at < end && (quoted || *at != ','); at++)
		if (*at == '"')
			quoted = !quoted;
	struct text_span title = {0};
	if (at < end)
		title = text_trim(at + 1, end);
	item->title = title.length != 0 ? title.start : NULL;
	item->title_length = title.length;
}

/**
 * m3u_item_read() - Read a line of an M3U: an entry, or the title of the entry after it.
 * @line: the line
 * @item: the entry being read: gets its title from one line, the rest from a later one
 *
 * Return: 1 when the entry is complete.
 */
static int m3u_item_read(const struct text_span *line, struct playlist_item *item)
{
	if (text_starts_with(line, title_tag))
		m3u_title_read(line, item);
	if (!text_line_is_entry(line))
		return 0;
	item->entry = line->start;
	item->length = line->length;
	return 1;
}

/* ---- the entries of either ----------------------------------------------------------- */

/**
 * playlist_entries() - Go through a playlist's entries in the order they are written.
 * @kind:   PLAYLIST_PLS or PLAYLIST_M3U; the other kinds have no entries
 * @text:   the playlist
 * @length: its bytes
 * @take:   called with each entry, until it returns anything but 0
 * @user:   for @take
 */
void playlist_entries(enum playlist_kind kind, const char *text, size_t length, playlist_item_callback take, void *user)
{
	if (kind != PLAYLIST_PLS && kind != PLAYLIST_M3U)
		return;
	const char *at = text, *end = text + length;
	text_byte_order_mark_skip(&at, end);
	struct playlist_item item = {0};
	struct text_span line;
	while (text_line_next(&at, end, &line))
	{
		int complete = kind == PLAYLIST_PLS ? pls_item_read(&line, text, end, &item) : m3u_item_read(&line, &item);
		if (!complete)
			continue;
		if (take(user, &item))
			return;
		item = (struct playlist_item){0}; /* a title belongs to one entry only */
	}
}
