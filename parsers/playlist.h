/* SPDX-License-Identifier: MPL-2.0 */
/*
 * playlist.h - playlists: telling one from a film, and reading its entries (architecture 4.1, 11).
 *
 * The link to a radio often leads to a small text with the radio's address in it, a playlist; a
 * list of TV channels is one too, with hundreds.  There are two kinds:
 *
 * - .pls: "[playlist]", then lines File1=address, Title1=name, File2=...
 * - M3U: a line for each entry, a path or an address.  Lines that start with '#' are comments or
 *   tags.  "#EXTM3U" on the first line is usual, but not always there, and "#EXTINF:seconds
 *   attributes,title" names the entry after it.
 *
 * HLS (parsers/hls.h), a film cut into pieces of a few seconds, has a playlist of the pieces in
 * M3U's form.  It may have the name and the type of an ordinary M3U, so only the tags HLS adds
 * tell it: "#EXT-X-TARGETDURATION", "#EXT-X-STREAM-INF" and "#EXT-X-MEDIA".
 *
 * Plain C without Amiga calls: demuxer.library reads the playlists servers answer with, the
 * player those on a disk, and the host tests (tests/host/parsers_test.c) run it.
 */
#ifndef KINORA_PARSERS_PLAYLIST_H
#define KINORA_PARSERS_PLAYLIST_H

#include <stddef.h>

/* What a text is */
enum playlist_kind
{
	PLAYLIST_NONE, /* no playlist: a film, or anything else */
	PLAYLIST_PLS,  /* a .pls */
	PLAYLIST_M3U,  /* an M3U whose entries are films or radios */
	PLAYLIST_HLS,  /* an M3U that is HLS's: its entries are parts of one film */
};

/* An entry; its texts are in the playlist, not NUL-terminated, and in its character set, which nobody tells */
struct playlist_item
{
	const char *entry;   /* a path or an address */
	size_t length;       /* its bytes */
	const char *title;   /* the name the playlist gives it (M3U's #EXTINF, .pls's TitleN); NULL for none */
	size_t title_length; /* its bytes */
};

/* Takes an entry: called by playlist_entries() for each.  Return: 0 to go on, anything else to stop */
typedef int (*playlist_item_callback)(void *user, const struct playlist_item *item);

enum playlist_kind playlist_kind(const char *text, size_t length);
void playlist_entries(enum playlist_kind kind, const char *text, size_t length, playlist_item_callback take,
                      void *user);

#endif /* KINORA_PARSERS_PLAYLIST_H */
