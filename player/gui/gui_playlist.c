/* SPDX-License-Identifier: MPL-2.0 */
/*
 * gui_playlist.c - the films to play, one after the other.
 *
 * The film that is open is the one at playlist.current.  Remove and Clear can take it out of the
 * list while it plays on: current then stays where the film was, so the film there now is the
 * next one, and the film before it the previous one.  Every change counts playlist.changes up,
 * which tells the playlist window (gui_playlist_window.c) to show the list anew.
 *
 * A playlist can also come from somewhere else, as a text with a film a line or so, a .pls or an
 * M3U (parsers/playlist.h).  Its entries go into the list (entries_put()):
 *
 * - those of a playlist file on a disk where the file would have gone (playlist_add()), a name
 *   without a volume being looked for in the file's drawer;
 * - those of a playlist that an address answered with, as a radio's link often does, in place of
 *   the address (playlist_replace()).  Only its http:// and https:// addresses count: a server's
 *   playlist names no file of this machine.
 *
 * Such an entry keeps the title the playlist gives it, and is marked as listed.  An entry can be
 * the address of another playlist; demuxer.library then plays what that one names, and the list
 * stays as it is.  Without the mark a playlist that names itself would be added again and again.
 *
 * An M3U can also be HLS: one film, cut into many small files.  It is played as a film.
 */
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <exec/memory.h>
#include <proto/exec.h>
#include <proto/dos.h>

#include "gui_private.h"
#include "playlist.h"
#include "text.h"
#include "utf8.h"

#define PLAYLIST_FILE_MOST (128 * 1024) /* bytes read of a playlist file, as demuxer.library does of one by address */

/* Why a film does not go into the playlist, where two functions say it */
static const char name_too_long[] = "The film's name is too long.";
static const char no_memory[] = "There was not enough memory.";

/* The entries of a playlist's text on their way into the list */
struct entries
{
	struct playlist *playlist;   /* the list they go to */
	ULONG at;                    /* where the next one goes */
	BOOL from_disk;              /* the text is a file's, else a server's */
	char drawer[FILM_NAME_SIZE]; /* the file's drawer, where names without a volume are looked for */
	const char *refusal;         /* why no entry went in, if none does, as a sentence for the user */
};

/* ---- the list ------------------------------------------------------------------------ */

/**
 * playlist_put() - Put a film in the playlist at a place, the films from there on moving down.
 * @playlist: the playlist
 * @at:       the place, the playlist's count at most (behind the others)
 * @name:     the film's path or address; copied
 * @title:    its title from its playlist, ISO-8859-1, empty for none; copied
 * @listed:   it is a playlist's entry, not a film the user named
 *
 * playlist.current moves with the open film.
 *
 * Return: NULL when it went in, else why not, as a sentence for the user.
 */
static const char *playlist_put(struct playlist *playlist, ULONG at, const char *name, const char *title, BOOL listed)
{
	if (playlist->count == PLAYLIST_FILMS)
		return "The playlist is full.";
	size_t name_size = strlen(name) + 1;
	if (name_size > FILM_NAME_SIZE)
		return name_too_long;
	char *copy = AllocVec(name_size + strlen(title) + 1, MEMF_ANY);
	if (copy == NULL)
		return no_memory;
	strcpy(copy, name);
	strcpy(copy + name_size, title);
	memmove(&playlist->films[at + 1], &playlist->films[at], (playlist->count - at) * sizeof(playlist->films[0]));
	playlist->films[at] = (struct playlist_film){.name = copy, .title = copy + name_size, .listed = listed};
	if (at < playlist->count && (at < playlist->current || (at == playlist->current && !playlist->open_gone)))
		playlist->current++;
	playlist->count++;
	playlist->changes++;
	return NULL;
}

/**
 * playlist_clear() - Forget every film; the open one, if any, is no longer listed.
 * @playlist: the playlist
 */
void playlist_clear(struct playlist *playlist)
{
	for (ULONG i = 0; i < playlist->count; i++)
		FreeVec(playlist->films[i].name);
	playlist->count = 0;
	playlist->current = 0;
	playlist->open_gone = TRUE;
	playlist->changes++;
}

/**
 * playlist_choose() - Make a film the open one.
 * @playlist: the playlist
 * @index:    the film, below the playlist's count
 */
void playlist_choose(struct playlist *playlist, ULONG index)
{
	playlist->current = index;
	playlist->open_gone = FALSE;
	playlist->changes++;
}

/**
 * playlist_remove() - Take a film out.
 * @playlist: the playlist
 * @index:    the film; one past the end does nothing
 */
void playlist_remove(struct playlist *playlist, ULONG index)
{
	if (index >= playlist->count)
		return;
	FreeVec(playlist->films[index].name);
	playlist->count--;
	memmove(&playlist->films[index], &playlist->films[index + 1], (playlist->count - index) * sizeof(playlist->films[0]));
	if (index < playlist->current)
		playlist->current--;
	else if (index == playlist->current)
		playlist->open_gone = TRUE; /* the open film went: the one after it takes its place as the next */
	playlist->changes++;
}

/**
 * playlist_move() - Swap a film with the one before or after it.
 * @playlist: the playlist
 * @index:    the film
 * @step:     -1 for up, 1 for down
 *
 * The open film's place goes with it.
 *
 * Return: where the film is now; @index when it cannot move that way.
 */
ULONG playlist_move(struct playlist *playlist, ULONG index, LONG step)
{
	ULONG other = index + (ULONG)step;
	if (index >= playlist->count || other >= playlist->count)
		return index;
	struct playlist_film film = playlist->films[index];
	playlist->films[index] = playlist->films[other];
	playlist->films[other] = film;
	if (playlist->current == index)
		playlist->current = other;
	else if (playlist->current == other)
		playlist->current = index;
	playlist->changes++;
	return other;
}

/**
 * playlist_next() - The film after the open one.
 * @playlist: the playlist
 *
 * Return: its place; the playlist's count or more when there is none.
 */
ULONG playlist_next(const struct playlist *playlist)
{
	return playlist->open_gone ? playlist->current : playlist->current + 1;
}

/**
 * playlist_previous() - The film before the open one.
 * @playlist: the playlist
 *
 * Return: its place; the playlist's count or more when there is none (it wraps below 0).
 */
ULONG playlist_previous(const struct playlist *playlist)
{
	return playlist->current - 1;
}

/* ---- playlists from a file or an address --------------------------------------------- */

/**
 * name_ends() - Whether a name ends in an ending, letters in either case.
 * @name:   the name
 * @ending: the ending, in lower case
 *
 * Return: TRUE when it does.
 */
static BOOL name_ends(const char *name, const char *ending)
{
	size_t length = strlen(name), tail = strlen(ending);
	if (length < tail)
		return FALSE;
	for (size_t at = 0; at < tail; at++)
		if (tolower((unsigned char)name[length - tail + at]) != ending[at])
			return FALSE;
	return TRUE;
}

/**
 * playlist_file_is() - Whether a film's name is a playlist file's on a disk.
 * @name: the name
 *
 * Return: TRUE for a .pls, .m3u or .m3u8 that is no address.
 */
static BOOL playlist_file_is(const char *name)
{
	return !text_is_address(name, strlen(name)) &&
	       (name_ends(name, ".pls") || name_ends(name, ".m3u") || name_ends(name, ".m3u8"));
}

/**
 * playlist_file_read() - Read a playlist file.
 * @name: the file
 * @text: gets it, PLAYLIST_FILE_MOST bytes; a longer file is cut after its last whole line
 *
 * Return: the bytes read, -1 when the file does not open or cannot be read.
 */
static LONG playlist_file_read(CONST_STRPTR name, char *text)
{
	BPTR file = Open(name, MODE_OLDFILE);
	if (file == 0)
		return -1;
	LONG length = Read(file, text, PLAYLIST_FILE_MOST);
	Close(file);
	if (length == PLAYLIST_FILE_MOST)
		while (length > 0 && text[length - 1] != '\n')
			length--;
	return length;
}

/**
 * entry_name() - The path or address an entry names.
 * @entries: the playlist's entries
 * @item:    the entry
 * @name:    gets it, FILM_NAME_SIZE bytes
 *
 * Return: TRUE, FALSE when it does not fit.
 */
static BOOL entry_name(const struct entries *entries, const struct playlist_item *item, char *name)
{
	char entry[FILM_NAME_SIZE];
	if (item->length >= sizeof(entry))
		return FALSE;
	memcpy(entry, item->entry, item->length);
	entry[item->length] = 0;
	if (strchr(entry, ':') != NULL) /* with a volume, or an address */
	{
		strcpy(name, entry);
		return TRUE;
	}
	strcpy(name, entries->drawer);
	return AddPart((STRPTR)name, (CONST_STRPTR)entry, FILM_NAME_SIZE) != 0;
}

/**
 * entry_put() - Put an entry into the list: playlist_entries()'s callback.
 * @user: the playlist's struct entries
 * @item: the entry
 *
 * A playlist does not say which character set its titles are in (utf8.h).
 *
 * Return: 0 to go on with the next entry; nonzero to stop, the list being full.
 */
static int entry_put(void *user, const struct playlist_item *item)
{
	struct entries *entries = user;
	if (!entries->from_disk && !text_is_address(item->entry, item->length))
		return 0;
	char name[FILM_NAME_SIZE], title_utf8[FILM_TITLE_SIZE], title[FILM_TITLE_SIZE];
	utf8_from_text(item->title, item->title_length, title_utf8, sizeof(title_utf8));
	utf8_to_latin1(title_utf8, title, sizeof(title));
	const char *refusal = name_too_long;
	if (entry_name(entries, item, name))
		refusal = playlist_put(entries->playlist, entries->at, name, title, TRUE);
	if (refusal == NULL)
		entries->at++;
	else
		entries->refusal = refusal;
	return entries->playlist->count == PLAYLIST_FILMS;
}

/**
 * entries_put() - Put the entries of a playlist's text into the list.
 * @playlist: the list
 * @at:       where the first one goes; the others follow it
 * @text:     the text
 * @length:   its bytes
 * @file:     the playlist file it was read from, NULL for a server's answer
 *
 * The text tells which kind of playlist it is: names are often wrong.  Entries that do not fit in are left out.
 *
 * Return: NULL when one went in, else why none did, as a sentence for the user.
 */
static const char *entries_put(struct playlist *playlist, ULONG at, const char *text, size_t length, const char *file)
{
	struct entries entries = {
	    .playlist = playlist, .at = at, .from_disk = file != NULL, .refusal = "The playlist file names no film."};
	if (file != NULL)
	{
		snprintf(entries.drawer, sizeof(entries.drawer), "%s", file);
		*PathPart((CONST_STRPTR)entries.drawer) = 0;
	}
	enum playlist_kind kind = playlist_kind(text, length) == PLAYLIST_PLS ? PLAYLIST_PLS : PLAYLIST_M3U;
	playlist_entries(kind, text, length, entry_put, &entries);
	return entries.at > at ? NULL : entries.refusal;
}

/**
 * playlist_add() - Put a film the user named behind the others; for a playlist file on a disk, the films it names.
 * @playlist: the playlist
 * @name:     the film's path or address, or the playlist file's path; copied
 * @title:    the film's title, ISO-8859-1, empty for none; copied
 *
 * Return: NULL when it went in, else why not, as a sentence for the user.
 */
const char *playlist_add(struct playlist *playlist, CONST_STRPTR name, const char *title)
{
	const char *film = (const char *)name;
	if (!playlist_file_is(film))
		return playlist_put(playlist, playlist->count, film, title, FALSE);
	const char *refusal;
	char *text = AllocVec(PLAYLIST_FILE_MOST, MEMF_ANY);
	LONG length = text != NULL ? playlist_file_read(name, text) : 0;
	if (text == NULL)
		refusal = no_memory;
	else if (length < 0)
		refusal = "The playlist file could not be read.";
	else if (playlist_kind(text, (size_t)length) == PLAYLIST_HLS)
		refusal = playlist_put(playlist, playlist->count, film, title, FALSE);
	else
		refusal = entries_put(playlist, playlist->count, text, (size_t)length, film);
	FreeVec(text);
	return refusal;
}

/**
 * playlist_replace() - Put the entries of the playlist that an address answered with in that address's place.
 * @playlist: the list
 * @at:       the address's place, below the list's count
 * @text:     the playlist's text (engine_playlist())
 *
 * The first of them is at @at then.  Entries that do not fit in are left out.
 *
 * Return: TRUE, FALSE when none went in: the address stays.
 */
BOOL playlist_replace(struct playlist *playlist, ULONG at, const char *text)
{
	if (entries_put(playlist, at + 1, text, strlen(text), NULL) != NULL)
		return FALSE;
	playlist_remove(playlist, at);
	return TRUE;
}
