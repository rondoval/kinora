/* SPDX-License-Identifier: LGPL-2.1-or-later */
/*
 * demuxer_url.c - from an address to the film or radio behind it, through the playlists on
 * the way (architecture 4.1).
 *
 * The link to a radio is often not its sound but a small text with the sound's address in
 * it, a playlist: a .pls or an M3U.  A list of TV channels is one too, with many addresses.
 * So what an address answers with is looked at first:
 *
 * - Anything but such a playlist is the film: its channel is the result.  An HLS playlist
 *   counts as a film, as its entries are the film's pieces; FFmpeg's hls demuxer reads it.
 * - A playlist at the address the caller gave is handed over to a caller that asked for its
 *   text (DMXA_PlaylistText), to put the entries in a list of its own.  The open ends there.
 * - For any other caller the entries are opened in order, and the first that opens is the
 *   result.  An entry may be a playlist again and is followed in the same way, PLAYLIST_DEPTH
 *   deep at most, as a playlist can name itself.
 *
 * The content tells what it is (parsers/playlist.c); servers give playlists the wrong name
 * and type too often to trust either.  Only entries that are http:// and https:// addresses
 * count: a server's playlist cannot have the library open a file of this machine.
 *
 * All channels are opened in the one session (demuxer_net.c), so an entry on the playlist's
 * own server comes over the connection that is already open.
 */
#include <string.h>
#include <exec/memory.h>
#include <proto/exec.h>
#include <libavutil/mem.h>

#include "demuxer_private.h"
#include "playlist.h"
#include "text.h"

#define PLAYLIST_PEEK 4096u          /* the bytes that tell a playlist from a film */
#define PLAYLIST_MOST (128u * 1024u) /* the bytes read of a playlist; a longer one is cut after its last whole line */
_Static_assert(PLAYLIST_MOST <= NET_PEEK_MOST, "net_peek() gives a playlist in one piece");
#define PLAYLIST_DEPTH 2u            /* the playlists followed one through the other */

/* The way from the caller's address to the film */
struct search
{
	struct net_session *session; /* where the channels are opened */
	unsigned int depth;          /* the playlists that led to the address looked at now */
	struct net_channel *film;    /* the film's channel, NULL until it is found */
	LONG error;                  /* how the last address ended: 0 with the film, else the DMXERR_* */
	LONG detail;                 /* for DMXERR_NETWORK: a DMXNE_* or the HTTP status */
};

static void address_follow(struct search *search, const char *url, STRPTR *playlist_text);

/**
 * entry_follow() - Try a playlist's entry: playlist_entries()'s callback.
 * @user: the search
 * @item: the entry
 *
 * Return: 0 to go on with the next entry: this one is no address, or the network or its server failed.  Nonzero to
 * stop: the film is found, a break signal came, or there is no memory.
 */
static int entry_follow(void *user, const struct playlist_item *item)
{
	struct search *search = user;
	if (!text_is_address(item->entry, item->length))
		return 0;
	char *url = av_strndup(item->entry, item->length);
	if (url != NULL)
		address_follow(search, url, NULL); /* only a playlist at the caller's own address is handed over */
	else
		search->error = DMXERR_NOMEM;
	av_free(url);
	return search->error != DMXERR_NETWORK;
}

/**
 * playlist_hand_over() - Give the caller a copy of a playlist's text.
 * @search:        the search; search->error gets DMXERR_PLAYLIST, or DMXERR_NOMEM
 * @text:          the playlist
 * @length:        its bytes
 * @playlist_text: the caller's DMXA_PlaylistText, gets the copy
 *
 * The copy is from AllocVec(), as the caller frees it.
 */
static void playlist_hand_over(struct search *search, const char *text, size_t length, STRPTR *playlist_text)
{
	char *copy = AllocVec(length + 1, MEMF_ANY);
	search->error = DMXERR_NOMEM;
	if (copy == NULL)
		return;
	memcpy(copy, text, length);
	copy[length] = 0;
	*playlist_text = (STRPTR)copy;
	search->error = DMXERR_PLAYLIST;
}

/**
 * playlist_follow() - Go on from a playlist: try its entries in order.
 * @search: the search; search->error gets 0 when an entry led to the film, else the last entry's error, or
 *          DMXERR_NETWORK with DMXNE_PLAYLIST when there was none to try
 * @kind:   PLAYLIST_PLS or PLAYLIST_M3U
 * @text:   the playlist
 * @length: its bytes
 */
static void playlist_follow(struct search *search, enum playlist_kind kind, const char *text, size_t length)
{
	search->error = DMXERR_NETWORK;
	search->detail = DMXNE_PLAYLIST;
	if (search->depth == PLAYLIST_DEPTH)
		return;
	search->depth++;
	playlist_entries(kind, text, length, entry_follow, search);
	search->depth--;
}

/**
 * playlist_read() - Find out what a channel brings, and read it if it is a playlist to follow.
 * @net:    the channel, nothing read from it yet
 * @text:   PLAYLIST_MOST bytes, gets the playlist
 * @length: gets its bytes
 * @kind:   gets PLAYLIST_PLS or PLAYLIST_M3U; for a film, HLS included, PLAYLIST_NONE
 *
 * Only looks at the bytes (net_peek()), so a film can still be read from its first one.
 *
 * Return: 0, or DMXERR_BREAK, DMXERR_NETWORK or DMXERR_NOMEM.
 */
static LONG playlist_read(struct net_channel *net, char *text, size_t *length, enum playlist_kind *kind)
{
	LONG got = net_peek(net, text, PLAYLIST_PEEK);
	*length = 0;
	*kind = got > 0 ? playlist_kind(text, (size_t)got) : PLAYLIST_NONE;
	if (*kind == PLAYLIST_HLS)
		*kind = PLAYLIST_NONE;
	if (*kind != PLAYLIST_NONE)
		got = net_peek(net, text, PLAYLIST_MOST);
	if (got < 0)
		return got;
	*length = (size_t)got;
	if (*length == PLAYLIST_MOST || net_detail(net) != 0) /* too long, or cut off: the last line may be incomplete */
		while (*length > 0 && text[*length - 1] != '\n')
			(*length)--;
	return 0;
}

/**
 * address_follow() - Open an address, and go on from it if it is a playlist.
 * @search:        the search; gets the film, or the error
 * @url:           the address
 * @playlist_text: gets a playlist's text instead of its being followed; NULL to follow it
 *
 * Calls itself through playlist_follow() for a playlist's entries, so nothing large is kept on the stack.
 */
static void address_follow(struct search *search, const char *url, STRPTR *playlist_text)
{
	const struct net_range whole = {.offset = 0, .end = NET_SIZE_UNKNOWN};
	struct net_channel *net = NULL;
	search->error = net_open(&net, search->session, (CONST_STRPTR)url, &whole, &search->detail);
	if (search->error != 0)
		return;
	char *text = av_malloc(PLAYLIST_MOST);
	size_t length = 0;
	enum playlist_kind kind = PLAYLIST_NONE;
	search->error = text != NULL ? playlist_read(net, text, &length, &kind) : DMXERR_NOMEM;
	if (search->error == 0 && kind == PLAYLIST_NONE)
		search->film = net;
	else
	{
		search->detail = net_detail(net);
		net_close(net); /* a playlist is in text now */
		if (search->error == 0 && playlist_text != NULL)
			playlist_hand_over(search, text, length, playlist_text);
		else if (search->error == 0)
			playlist_follow(search, kind, text, length);
	}
	av_free(text);
}

/**
 * url_open() - Open the film at an address, or at the end of the playlists it leads through.
 * @opened:        gets the film's channel, NULL on an error
 * @session:       the session to open it in
 * @url:           the address
 * @playlist_text: the caller's DMXA_PlaylistText: gets the text if the address answers with a playlist; NULL for none
 * @detail:        gets why, for DMXERR_NETWORK: a DMXNE_* or the HTTP status
 *
 * Return: 0, DMXERR_NOMEM, DMXERR_BREAK, DMXERR_NETWORK, or DMXERR_PLAYLIST with a playlist's text handed over.
 */
LONG url_open(struct net_channel **opened, struct net_session *session, CONST_STRPTR url, STRPTR *playlist_text,
              LONG *detail)
{
	struct search search = {.session = session};
	address_follow(&search, (const char *)url, playlist_text);
	*opened = search.film;
	*detail = search.detail;
	return search.error;
}
