/* SPDX-License-Identifier: MPL-2.0 */
/*
 * parsers_test.c - the host tests of parsers/ (architecture 13): reading text, UTF-8, a radio's
 * titles (ICY), playlists, HLS master playlists and the languages preferred, built with
 * the host's compiler by tests/host/test_units.py.
 *
 * Each check prints "ok name" or "FAIL name: why"; the program returns 1 when one
 * failed.  A body is fed in every piece size from one byte up, as reads split it.
 */
#include <stdio.h>
#include <string.h>

#include "check.h"
#include "hls.h"
#include "icy.h"
#include "languages.h"
#include "playlist.h"
#include "text.h"
#include "utf8.h"

#define SOUND_MOST 4096  /* the sound a test body holds at most */
#define ENTRIES_MOST 8   /* the entries a test playlist holds at most */
#define ENTRY_SIZE 128   /* an entry, with its NUL */
#define LATIN1_E_ACUTE "\xe9"
#define UTF8_E_ACUTE "\xc3\xa9"
#define VARIANTS_MOST 8  /* the variants a test master holds at most */
#define TEXT_SIZE 16     /* room for a short text made UTF-8, with its NUL */
#define MASTER_MOST 2048 /* a test master's bytes at most */

/* The sound the layer handed on */
struct gathered
{
	char sound[SOUND_MOST]; /* the bytes */
	size_t length;          /* how many */
};

/* The entries a playlist handed on */
struct listed
{
	char entries[ENTRIES_MOST][ENTRY_SIZE]; /* each, NUL-terminated */
	char titles[ENTRIES_MOST][ENTRY_SIZE];  /* each one's title, NUL-terminated; "(none)" for none */
	size_t count;                           /* how many */
	size_t stop_after;                      /* stop at this many; 0 never */
};

/**
 * sound_gather() - The layer's sound callback: append.
 * @user:   the gathered sound
 * @data:   the bytes
 * @length: how many
 */
static void sound_gather(void *user, const char *data, size_t length)
{
	struct gathered *gathered = user;
	if (gathered->length + length <= sizeof(gathered->sound))
		memcpy(gathered->sound + gathered->length, data, length);
	gathered->length += length;
}

/**
 * feed() - Feed a body to a fresh layer in pieces of one size.
 * @icy:       the layer, its headers taken (metaint) or not
 * @body:      the body
 * @length:    its bytes
 * @piece:     the size of each piece
 * @gathered:  gets the sound
 */
static void feed(struct icy *icy, const char *body, size_t length, size_t piece, struct gathered *gathered)
{
	memset(gathered, 0, sizeof(*gathered));
	for (size_t at = 0; at < length; at += piece)
		icy_take(icy, body + at, length - at < piece ? length - at : piece, sound_gather, gathered);
}

/**
 * block_add() - Append a metadata block (its length byte, its text padded with NULs) to a body.
 * @body: the body; gets the block at @at
 * @at:   where
 * @text: the block's text
 *
 * Return: the body's length after it.
 */
static size_t block_add(char *body, size_t at, const char *text)
{
	size_t length = strlen(text); /* ICY_BLOCK_MOST at most */
	size_t units = (length + ICY_BLOCK_UNIT - 1) / ICY_BLOCK_UNIT;
	body[at++] = (char)units;
	memset(body + at, 0, units * ICY_BLOCK_UNIT);
	memcpy(body + at, text, length);
	return at + units * ICY_BLOCK_UNIT;
}

/**
 * test_icecast() - An Icecast answer: its headers through icy_header(), blocks between the sound, in every piece size.
 */
static void test_icecast(void)
{
	char body[SOUND_MOST];
	size_t length = 0;
	memset(body + length, 'A', 16);
	length = block_add(body, length + 16, "StreamTitle='First';StreamUrl='';");
	memset(body + length, 'B', 16);
	body[length + 16] = 0; /* a block of length 0: nothing changed */
	length += 17;
	memset(body + length, 'C', 16);
	length = block_add(body, length + 16, "StreamTitle='Second';");
	memset(body + length, 'D', 5);
	length += 5;
	int all_good = 1;
	for (size_t piece = 1; piece <= length; piece++)
	{
		struct icy icy = {0};
		icy_start(&icy, 0);
		static const char metaint[] = "icy-metaint:16\r\n";
		static const char name[] = "icy-name: Radio Kinora\r\n";
		icy_header(&icy, metaint, sizeof(metaint) - 1);
		icy_header(&icy, name, sizeof(name) - 1);
		struct gathered gathered;
		feed(&icy, body, length, piece, &gathered);
		int good = gathered.length == 16 * 3 + 5 && memcmp(gathered.sound, "AAAAAAAAAAAAAAAABBBBBBBBBBBBBBBB", 32) == 0 &&
		           gathered.sound[48] == 'D' && strcmp(icy.title, "Second") == 0 && icy.titles == 2 &&
		           strcmp(icy.name, "Radio Kinora") == 0;
		if (!good && all_good)
			printf("  piece %zu: sound %zu, title '%s' (%u), name '%s'\n", piece, gathered.length, icy.title, icy.titles, icy.name);
		all_good &= good;
	}
	check("icecast: sound, two titles, the name, in every piece size", all_good, "see above");
}

/**
 * test_shoutcast() - SHOUTcast 1's answer: its status and headers in the body, read there, in every piece size.
 */
static void test_shoutcast(void)
{
	static const char head[] = "ICY 200 OK\r\nicy-name:Station \xe9t\xe9\r\nicy-metaint:8\r\nicy-br:128\r\n\r\n";
	char body[SOUND_MOST];
	size_t length = sizeof(head) - 1;
	memcpy(body, head, length);
	memset(body + length, 'S', 8);
	length = block_add(body, length + 8, "StreamTitle='Caf" LATIN1_E_ACUTE " del Mar';");
	memset(body + length, 'T', 8);
	length += 8;
	int all_good = 1;
	for (size_t piece = 1; piece <= length; piece++)
	{
		struct icy icy = {0};
		icy_start(&icy, 1);
		struct gathered gathered;
		feed(&icy, body, length, piece, &gathered);
		all_good &= gathered.length == 16 && memcmp(gathered.sound, "SSSSSSSSTTTTTTTT", 16) == 0 &&
		            strcmp(icy.title, "Caf" UTF8_E_ACUTE " del Mar") == 0 && strcmp(icy.name, "Station " UTF8_E_ACUTE "t" UTF8_E_ACUTE) == 0;
	}
	check("shoutcast: headers in the body, ISO-8859-1 made UTF-8, in every piece size", all_good, "sound or title wrong");
}

/**
 * test_refused() - A body that is no ICY answer gives nothing.
 */
static void test_refused(void)
{
	static const char body[] = "HTTP/1.0 404 Not Found\r\n\r\nnothing";
	struct icy icy = {0};
	icy_start(&icy, 1);
	struct gathered gathered;
	feed(&icy, body, sizeof(body) - 1, 4, &gathered);
	check("a body that is no ICY answer is refused", icy.phase == ICY_REFUSED && gathered.length == 0, "taken");
}

/**
 * title_after() - Feed an answer of 4 bytes of sound and one block.
 * @icy:  the state
 * @text: the block's text
 *
 * Return: the title after it.
 */
static const char *title_after(struct icy *icy, const char *text)
{
	static const char metaint[] = "icy-metaint:4";
	static char body[4 + 1 + ICY_BLOCK_MOST] = "xxxx";
	struct gathered gathered;
	icy_start(icy, 0);
	icy_header(icy, metaint, sizeof(metaint) - 1);
	feed(icy, body, block_add(body, 4, text), 7, &gathered);
	return icy->title;
}

/**
 * test_titles() - Titles: what may be in them, how they are cut, and when one counts as new.
 */
static void test_titles(void)
{
	struct icy icy = {0};
	title_after(&icy, "StreamTitle='Rock 'n' Roll';StreamUrl='x';");
	check("a title with apostrophes in it", strcmp(icy.title, "Rock 'n' Roll") == 0, icy.title);
	title_after(&icy, "StreamUrl='x';StreamTitle='Za\xc5\xbc\xc3\xb3\xc5\x82\xc4\x87';");
	check("a title behind another field, in UTF-8", strcmp(icy.title, "Za\xc5\xbc\xc3\xb3\xc5\x82\xc4\x87") == 0,
	      icy.title);
	title_after(&icy, "StreamTitle='Third");
	check("a title without its end", strcmp(icy.title, "Third") == 0, icy.title);
	title_after(&icy, "StreamUrl='x';");
	check("a block without a title leaves the title", strcmp(icy.title, "Third") == 0 && icy.titles == 3, icy.title);
	title_after(&icy, "StreamTitle='Third';");
	check("the same title again, in another answer, is no new one", icy.titles == 3, "counted");
	title_after(&icy, "StreamTitle='';");
	check("an empty title", icy.title[0] == 0 && icy.titles == 4, icy.title);
	char text[ICY_BLOCK_MOST + 1];
	memset(text, 'a', sizeof(text));
	memcpy(text, "StreamTitle='", 13);
	memcpy(text + 13 + ICY_TITLE_SIZE - 2, UTF8_E_ACUTE, 2);
	text[ICY_BLOCK_MOST] = 0;
	check("the longest block, its title cut before the character that does not fit",
	      strlen(title_after(&icy, text)) == ICY_TITLE_SIZE - 2 && icy.phase == ICY_SOUND, icy.title);
}

/**
 * test_icy_headers() - The header lines: the two that count, however they are written, and bad answers in the body.
 */
static void test_icy_headers(void)
{
	struct icy icy = {0};
	struct gathered gathered;
	static const char unblocked[] = "no blocks here";
	icy_start(&icy, 0);
	feed(&icy, unblocked, sizeof(unblocked) - 1, 3, &gathered);
	check("without a metaint the body is sound alone", gathered.length == sizeof(unblocked) - 1 && icy.titles == 0,
	      "blocks read");
	static const char metaint[] = "Icy-MetaInt:  8192 \r\n", name[] = "ICY-NAME: A B \r\n", other[] = "icy-names:x";
	icy_header(&icy, metaint, sizeof(metaint) - 1);
	icy_header(&icy, name, sizeof(name) - 1);
	icy_header(&icy, other, sizeof(other) - 1);
	check("header lines in capitals, with blanks", icy.metaint == 8192 && strcmp(icy.name, "A B") == 0, icy.name);
	static const char busy[] = "ICY 401 Service Unavailable\r\n\r\nsound";
	icy_start(&icy, 1);
	feed(&icy, busy, sizeof(busy) - 1, 5, &gathered);
	check("SHOUTcast 1's error is refused", icy.phase == ICY_REFUSED && gathered.length == 0, "taken");
	char body[SOUND_MOST] = "ICY 200 OK\nicy-url:";
	size_t length = strlen(body);
	memset(body + length, 'u', ICY_LINE_SIZE);
	strcpy(body + length + ICY_LINE_SIZE, "\nicy-name:Long\n\nsound");
	icy_start(&icy, 1);
	feed(&icy, body, strlen(body), 100, &gathered);
	check("a header line too long to keep, and lines ended by LF alone", gathered.length == 5 &&
	      strcmp(icy.name, "Long") == 0, icy.name);
}

/**
 * entry_list() - The playlist's entry callback: keep, and stop after stop_after.
 * @user: the list
 * @item: the entry and its title
 *
 * Return: nonzero to stop.
 */
static int entry_list(void *user, const struct playlist_item *item)
{
	struct listed *listed = user;
	if (listed->count < ENTRIES_MOST)
	{
		snprintf(listed->entries[listed->count], ENTRY_SIZE, "%.*s", (int)item->length, item->entry);
		if (item->title != NULL)
			snprintf(listed->titles[listed->count], ENTRY_SIZE, "%.*s", (int)item->title_length, item->title);
		else
			snprintf(listed->titles[listed->count], ENTRY_SIZE, "(none)");
	}
	listed->count++;
	return listed->stop_after != 0 && listed->count >= listed->stop_after;
}

/**
 * entries_of() - A playlist's kind and entries.
 * @text:       the playlist
 * @stop_after: stop at this many entries; 0 never
 * @listed:     gets them
 *
 * Return: the kind.
 */
static enum playlist_kind entries_of(const char *text, size_t stop_after, struct listed *listed)
{
	memset(listed, 0, sizeof(*listed));
	listed->stop_after = stop_after;
	enum playlist_kind kind = playlist_kind(text, strlen(text));
	playlist_entries(kind, text, strlen(text), entry_list, listed);
	return kind;
}

/**
 * test_playlists() - Each kind told by its content, and the entries of a .pls and of an M3U.
 */
static void test_playlists(void)
{
	struct listed listed;
	enum playlist_kind kind = entries_of("\xEF\xBB\xBF[Playlist]\r\nNumberOfEntries=2\r\nFile1=http://a/1\r\nTitle1=One\r\n"
	                                     "File2=http://b/2\r\nLength1=-1\r\nVersion=2\r\n", 0, &listed);
	check("a .pls, a byte-order mark first: its two File entries", kind == PLAYLIST_PLS && listed.count == 2 &&
	      strcmp(listed.entries[0], "http://a/1") == 0 && strcmp(listed.entries[1], "http://b/2") == 0, "entries wrong");
	check("a .pls: the first titled by its Title1, the second without one", strcmp(listed.titles[0], "One") == 0 &&
	      strcmp(listed.titles[1], "(none)") == 0, listed.titles[1]);
	kind = entries_of("#EXTM3U\n#EXTINF:-1,Radio Kinora\nhttp://a/stream\n\n#EXTINF:-1,Other\nhttps://b/x.aac\n", 0, &listed);
	check("an M3U with its head: the lines that are no comments", kind == PLAYLIST_M3U && listed.count == 2 &&
	      strcmp(listed.entries[1], "https://b/x.aac") == 0, "entries wrong");
	check("an M3U: each entry titled by its #EXTINF", strcmp(listed.titles[0], "Radio Kinora") == 0 &&
	      strcmp(listed.titles[1], "Other") == 0, listed.titles[0]);
	kind = entries_of("  http://a/x.mp3\r\nhttp://b/y.mp3\r\n", 1, &listed);
	check("an M3U without its head, by its first address; the caller stops at one", kind == PLAYLIST_M3U && listed.count == 1 &&
	      strcmp(listed.entries[0], "http://a/x.mp3") == 0, "entries wrong");
	static const char media[] = "#EXTM3U\n#EXT-X-VERSION:3\n#EXT-X-TARGETDURATION:6\nseg.ts\n";
	static const char master[] = "#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=1\nlow.m3u8\n";
	static const char sound[] = "ID3\x03\0\0\0http://";
	static const char words[] = "hello\nworld\n";
	static const char paths[] = "films/a.mkv\r\n# a comment\r\nb.mp4\r\n";
	static const char renditions[] = "#EXTM3U\n#EXT-X-VERSION:6\n"
	                                 "#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID=\"a\",URI=\"pl.m3u8\"\n#EXT-X-ME";
	check("HLS by a master's renditions, its variants past the bytes looked at",
	      playlist_kind(renditions, sizeof(renditions) - 1) == PLAYLIST_HLS, "not HLS");
	check("HLS by its media playlist's tag", playlist_kind(media, sizeof(media) - 1) == PLAYLIST_HLS, "not HLS");
	check("HLS by its master playlist's tag", playlist_kind(master, sizeof(master) - 1) == PLAYLIST_HLS, "not HLS");
	check("sound with a NUL in it is no playlist", playlist_kind(sound, sizeof(sound) - 1) == PLAYLIST_NONE, "taken");
	check("a text without an address first is no playlist", playlist_kind(words, sizeof(words) - 1) == PLAYLIST_NONE, "taken");
	memset(&listed, 0, sizeof(listed));
	playlist_entries(PLAYLIST_M3U, paths, sizeof(paths) - 1, entry_list, &listed);
	check("a local M3U of paths, read as one by its name", listed.count == 2 && strcmp(listed.entries[0], "films/a.mkv") == 0 &&
	      strcmp(listed.entries[1], "b.mp4") == 0, "entries wrong");
}

/**
 * test_playlist_titles() - A TV channel list's titles past attributes and commas in quotes, a title kept only for the
 * entry after it, and a .pls's titles wherever they stand.
 */
static void test_playlist_titles(void)
{
	struct listed listed;
	entries_of("#EXTM3U x-tvg-url=\"http://e/a.xml, http://e/b.xml\"\r\n"
	           "#EXTINF:-1 tvg-name=\"Fun, Dance\" tvg-logo=\"http://i/l.png\" group-title=\"Poland\",4 Fun Dance \xE2\x93\x88\r\n"
	           "#EXTVLCOPT:http-referrer=http://r/\r\n"
	           "http://a/index.m3u8\r\n"
	           "https://b/live.m3u8\r\n"
	           "#EXTINF:-1 tvg-id=\"x\"\r\n"
	           "https://c/master.m3u8?id=1,2\r\n"
	           "#EXTINF:5,  Spaced\r\n"
	           "https://d/x.mpd\r\n", 0, &listed);
	check("a channel list: four entries", listed.count == 4, "count wrong");
	check("the title after the attributes, a comma in quotes passed over, past another tag",
	      strcmp(listed.titles[0], "4 Fun Dance \xE2\x93\x88") == 0, listed.titles[0]);
	check("an entry without an #EXTINF of its own has no title", strcmp(listed.titles[1], "(none)") == 0, listed.titles[1]);
	check("an #EXTINF without a comma gives none", strcmp(listed.titles[2], "(none)") == 0 &&
	      strcmp(listed.entries[2], "https://c/master.m3u8?id=1,2") == 0, listed.titles[2]);
	check("the blanks before a title are not its", strcmp(listed.titles[3], "Spaced") == 0, listed.titles[3]);
	entries_of("[playlist]\nTitle2=Second\nFile1=http://a/1\nFile2=http://b/2\nTitle1=First\nFile3=http://c/3\nTitle3=\n", 0,
	           &listed);
	check("a .pls's titles before and after their files, an empty one none", listed.count == 3 &&
	      strcmp(listed.titles[0], "First") == 0 && strcmp(listed.titles[1], "Second") == 0 &&
	      strcmp(listed.titles[2], "(none)") == 0, listed.titles[0]);
}

/**
 * test_playlist_forms() - Playlists as people's programs write them: marks, line ends, comments, blanks.
 */
static void test_playlist_forms(void)
{
	struct listed listed;
	enum playlist_kind kind = entries_of("\xEF\xBB\xBFhttp://a/1\r\nhttp://b/2\r\n", 0, &listed);
	check("an M3U without its head, a byte-order mark first", kind == PLAYLIST_M3U && listed.count == 2 &&
	      strcmp(listed.entries[0], "http://a/1") == 0, listed.entries[0]);
	kind = entries_of("\xEF\xBB\xBF#EXTM3U\r\n#EXTINF:1,One\r\na.mp3\r\n", 0, &listed);
	check("an M3U with its head, a byte-order mark first: the head is no entry", kind == PLAYLIST_M3U &&
	      listed.count == 1 && strcmp(listed.entries[0], "a.mp3") == 0 && strcmp(listed.titles[0], "One") == 0,
	      listed.entries[0]);
	kind = entries_of("#EXTM3U\r#EXTINF:1,One\rhttp://a/1\rhttp://b/2", 0, &listed);
	check("an M3U whose lines end in CR alone", kind == PLAYLIST_M3U && listed.count == 2 &&
	      strcmp(listed.titles[0], "One") == 0 && strcmp(listed.entries[1], "http://b/2") == 0, listed.entries[0]);
	kind = entries_of("# my radios\n#EXTINF:-1,One\nhttp://a/1\n", 0, &listed);
	check("an M3U without its head, comments and a title before the first address", kind == PLAYLIST_M3U &&
	      listed.count == 1 && strcmp(listed.titles[0], "One") == 0, listed.titles[0]);
	check("comments alone, or nothing, are no playlist", entries_of("# http://a/1\n\n", 0, &listed) == PLAYLIST_NONE &&
	      entries_of("", 0, &listed) == PLAYLIST_NONE, "taken");
	kind = entries_of("[playlist]\r\nFile2 = http://b/2\r\nFILE1= http://a/1\r\n"
	                  "Files=3\r\nFile3\r\nFile4=\r\ntitle1 = One\r\n", 0, &listed);
	check("a .pls with blanks around its '=', out of order", kind == PLAYLIST_PLS &&
	      strcmp(listed.entries[0], "http://b/2") == 0 && strcmp(listed.entries[1], "http://a/1") == 0 &&
	      strcmp(listed.titles[0], "(none)") == 0 && strcmp(listed.titles[1], "One") == 0, listed.entries[0]);
	check("lines of a .pls that are no entries: another word, no '=', no value", listed.count == 2, "taken");
	entries_of("[playlist]\nFile=http://a/1\nTitle=One\n", 0, &listed);
	check("a .pls without numbers", listed.count == 1 && strcmp(listed.titles[0], "One") == 0, listed.titles[0]);
}

/* A master after Apple's examples: two audio groups, subtitles, I-frame playlists, CRLF, a byte-order mark */
static const char apple_master[] =
    "\xEF\xBB\xBF#EXTM3U\r\n"
    "#EXT-X-VERSION:6\r\n"
    "#EXT-X-INDEPENDENT-SEGMENTS\r\n"
    "#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID=\"aac\",NAME=\"English\",LANGUAGE=\"en\",DEFAULT=YES,URI=\"a/en.m3u8\"\r\n"
    "#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID=\"aac\",NAME=\"Polski\",LANGUAGE=\"pl\",URI=\"a/pl.m3u8\"\r\n"
    "#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID=\"ec3\",NAME=\"English 5.1\",LANGUAGE=\"en\",URI=\"a/en51.m3u8\"\r\n"
    "#EXT-X-MEDIA:TYPE=SUBTITLES,GROUP-ID=\"subs\",NAME=\"English\",URI=\"s/en.m3u8\"\r\n"
    "#EXT-X-MEDIA:TYPE=CLOSED-CAPTIONS,GROUP-ID=\"cc\",NAME=\"CC1\",INSTREAM-ID=\"CC1\"\r\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=2000000,AVERAGE-BANDWIDTH=1500000,RESOLUTION=960x540,FRAME-RATE=29.970,"
    "CODECS=\"avc1.4d401f,mp4a.40.2\",AUDIO=\"aac\",SUBTITLES=\"subs\",CLOSED-CAPTIONS=\"cc\"\r\n"
    "v/540.m3u8\r\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=8000000,RESOLUTION=1920x1080,FRAME-RATE=25,CODECS=\"hvc1.2.4.L123.B0,ec-3\",AUDIO=\"ec3\"\r\n"
    "v/1080.m3u8\r\n"
    "#EXT-X-I-FRAME-STREAM-INF:BANDWIDTH=200000,URI=\"v/540i.m3u8\"\r\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=20000000,RESOLUTION=3840x2160,CODECS=\"avc1.640033\"\r\n"
    "\r\n"
    "v/2160.m3u8\r\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=64000,CODECS=\"mp4a.40.5\"\r\n"
    "a/only.m3u8";

/**
 * codecs_are() - Whether a variant's codecs are these.
 * @codecs: the variant's
 * @video:  the video codec expected
 * @depth:  its bits a sample
 * @audio:  the sound codec
 *
 * Return: 1 when they are.
 */
static int codecs_are(const struct hls_codecs *codecs, enum hls_video video, uint32_t depth, enum hls_audio audio)
{
	return codecs->video == video && codecs->video_depth == depth && codecs->audio == audio;
}

/**
 * test_hls_variants() - A master's variants: bandwidth, picture, frame rate, codecs with their depth.
 */
static void test_hls_variants(void)
{
	struct hls_variant variants[VARIANTS_MOST];
	size_t length = sizeof(apple_master) - 1;
	static const char media[] = "#EXTM3U\n#EXT-X-TARGETDURATION:6\n#EXTINF:6,\nseg0.ts\n";
	check("a media playlist has no variants", hls_variants(media, sizeof(media) - 1, variants, VARIANTS_MOST) == 0, "found");
	size_t count = hls_variants(apple_master, length, variants, VARIANTS_MOST);
	check("four variants, the I-frame playlist none of them", count == 4, "count wrong");
	const struct hls_variant *low = &variants[0], *hd = &variants[1], *uhd = &variants[2], *sound = &variants[3];
	check("BANDWIDTH, not AVERAGE-BANDWIDTH", low->bandwidth == 2000000, "bandwidth wrong");
	check("RESOLUTION and FRAME-RATE", low->width == 960 && low->height == 540 && low->frame_rate == 29970,
	      "picture wrong");
	check("H.264 Main is 8 bits, with AAC", codecs_are(&low->codecs, HLS_VIDEO_H264, 8, HLS_AUDIO_AAC), "codecs wrong");
	check("H.265 Main 10 is 10 bits, with E-AC-3", codecs_are(&hd->codecs, HLS_VIDEO_H265, 10, HLS_AUDIO_EAC3) &&
	      hd->frame_rate == 25000, "codecs wrong");
	check("H.264 High is 8 bits, no sound named", codecs_are(&uhd->codecs, HLS_VIDEO_H264, 8, HLS_AUDIO_NONE) &&
	      uhd->width == 3840, "codecs wrong");
	check("sound alone, no picture", codecs_are(&sound->codecs, HLS_VIDEO_NONE, 0, HLS_AUDIO_AAC) && sound->width == 0,
	      "codecs wrong");
	static const char plain[] = "#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=1\nx.m3u8\n";
	hls_variants(plain, sizeof(plain) - 1, variants, VARIANTS_MOST);
	check("no CODECS: unknown, judged by the picture", codecs_are(&variants[0].codecs, HLS_VIDEO_UNKNOWN, 0, HLS_AUDIO_UNKNOWN),
	      "codecs wrong");
	static const char others[] = "#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=1,CODECS=\"vp09.02.10.10, opus, stpp.ttml.im1t\"\nx\n"
	                             "#EXT-X-STREAM-INF:BANDWIDTH=1,CODECS=\"avc1.6E0028,mp4a.40.34\"\ny\n"
	                             "#EXT-X-STREAM-INF:BANDWIDTH=1,CODECS=\"xyz1.0\"\nz\n";
	hls_variants(others, sizeof(others) - 1, variants, VARIANTS_MOST);
	check("VP9 with its depth field, Opus, a text track passed over",
	      codecs_are(&variants[0].codecs, HLS_VIDEO_VP9, 10, HLS_AUDIO_OPUS), "codecs wrong");
	check("H.264 High 10, MP3", codecs_are(&variants[1].codecs, HLS_VIDEO_H264, 10, HLS_AUDIO_MP3), "codecs wrong");
	check("a codec not known here", variants[2].codecs.video == HLS_VIDEO_OTHER, "codecs wrong");
}

/* A CODECS value, and what it says */
struct codecs_case
{
	const char *names;        /* the value */
	struct hls_codecs codecs; /* the codecs: the video's, its bits a sample, the sound's */
};

static const struct codecs_case codecs_cases[] = {
    {"avc1.66.30,mp4a.40.2", {HLS_VIDEO_H264, 8, HLS_AUDIO_AAC}}, /* the profile and the level as decimal numbers */
    {"avc1.110.40", {HLS_VIDEO_H264, 10, HLS_AUDIO_NONE}},
    {"avc3.7A0029", {HLS_VIDEO_H264, 10, HLS_AUDIO_NONE}},
    {"avc1.f4001f", {HLS_VIDEO_H264, 0, HLS_AUDIO_NONE}}, /* High 4:4:4 does not tell */
    {"avc1", {HLS_VIDEO_H264, 0, HLS_AUDIO_NONE}},
    {"hev1.1.6.L93.B0,ac-3", {HLS_VIDEO_H265, 8, HLS_AUDIO_AC3}},
    {"HVC1.A2.4.L123.B0,mp4a.A6", {HLS_VIDEO_H265, 10, HLS_AUDIO_EAC3}}, /* a profile space; capitals */
    {"hvc1.4.10.L120.9D", {HLS_VIDEO_H265, 0, HLS_AUDIO_NONE}},          /* range extensions: any depth */
    {"dvh1.08.06,ec-3", {HLS_VIDEO_H265, 10, HLS_AUDIO_EAC3}},
    {"dvh1.05.06,ec-3", {HLS_VIDEO_OTHER, 0, HLS_AUDIO_EAC3}}, /* colours no plain decoder shows right */
    {"av01.0.08M.10.0.110.09,fLaC", {HLS_VIDEO_AV1, 10, HLS_AUDIO_FLAC}},
    {"vp09.00.31.08", {HLS_VIDEO_VP9, 8, HLS_AUDIO_NONE}},
    {"mp4v.20.9,mp4a.6B", {HLS_VIDEO_MPEG4, 8, HLS_AUDIO_MP3}},
    {"avc1.64001f,dtsc", {HLS_VIDEO_H264, 8, HLS_AUDIO_OTHER}}, /* a name not known beside the video is the sound's */
    {"dtsc,avc1.64001f", {HLS_VIDEO_H264, 8, HLS_AUDIO_OTHER}}, /* in either order */
    {"mp4a.40.2,xyz1", {HLS_VIDEO_OTHER, 0, HLS_AUDIO_AAC}},    /* beside the sound, the video's */
    {"avc1.64001f,mp4a.40.2,ec-3", {HLS_VIDEO_H264, 8, HLS_AUDIO_EAC3}},
    {"mp4a.40.2,wvtt", {HLS_VIDEO_NONE, 0, HLS_AUDIO_AAC}}, /* subtitles are neither */
    {" , avc1.64001f ,", {HLS_VIDEO_H264, 8, HLS_AUDIO_NONE}},
    {"", {HLS_VIDEO_NONE, 0, HLS_AUDIO_NONE}},
};

/**
 * variant_of() - The one variant of a master that has the attributes given.
 * @attributes: the attributes, without CODECS
 * @codecs:     the value of CODECS, NULL for none
 *
 * Return: the variant.
 */
static struct hls_variant variant_of(const char *attributes, const char *codecs)
{
	char master[MASTER_MOST];
	struct hls_variant variant = {0};
	int length = snprintf(master, sizeof(master), "#EXTM3U\n#EXT-X-STREAM-INF:%s%s%s%s\nx.m3u8\n", attributes,
	                      codecs != NULL ? ",CODECS=\"" : "", codecs != NULL ? codecs : "", codecs != NULL ? "\"" : "");
	if (hls_variants(master, (size_t)length, &variant, 1) != 1)
		printf("  no variant: %s\n", attributes);
	return variant;
}

/**
 * test_hls_codecs() - What CODECS says, each form of it.
 */
static void test_hls_codecs(void)
{
	for (size_t i = 0; i < sizeof(codecs_cases) / sizeof(codecs_cases[0]); i++)
	{
		const struct codecs_case *expected = &codecs_cases[i];
		const struct hls_codecs found = variant_of("BANDWIDTH=1", expected->names).codecs;
		char name[ENTRY_SIZE], why[ENTRY_SIZE];
		snprintf(name, sizeof(name), "CODECS \"%s\"", expected->names);
		snprintf(why, sizeof(why), "video %d of %u bits, sound %d", (int)found.video, (unsigned int)found.video_depth,
		         (int)found.audio);
		check(name, codecs_are(&found, expected->codecs.video, expected->codecs.video_depth, expected->codecs.audio), why);
	}
}

/**
 * test_hls_attributes() - An attribute list's forms: quotes, blanks, unknown names, numbers too large or not there.
 */
static void test_hls_attributes(void)
{
	struct hls_variant variant = variant_of("NAME=\"a,BANDWIDTH=5,b\",X-MINE=1.5x, BANDWIDTH=700 ,SCORE=2,"
	                                        "RESOLUTION=640X360", NULL);
	check("a name in a quoted value is none, unknown attributes and blanks are passed over", variant.bandwidth == 700 &&
	      variant.width == 640 && variant.height == 360 && variant.codecs.video == HLS_VIDEO_UNKNOWN, "attributes wrong");
	variant = variant_of("BANDWIDTH=99999999999,FRAME-RATE=99999999,RESOLUTION=640", NULL);
	check("a number too large is the largest, a senseless frame rate none, a size of one number no picture",
	      variant.bandwidth == UINT32_MAX && variant.frame_rate == 0 && variant.height == 0, "numbers wrong");
	check("a frame rate with three decimals", variant_of("FRAME-RATE=23.976", NULL).frame_rate == 23976, "wrong");
	check("with more", variant_of("FRAME-RATE=59.9400599", NULL).frame_rate == 59940, "wrong");
	check("with one", variant_of("FRAME-RATE=12.5,BANDWIDTH=1", NULL).frame_rate == 12500, "wrong");
	check("with a point alone", variant_of("FRAME-RATE=50.", NULL).frame_rate == 50000, "wrong");
	check("no number", variant_of("FRAME-RATE=x", NULL).frame_rate == 0, "wrong");
	variant = variant_of("BANDWIDTH=,CODECS=\"avc1.64001f", NULL);
	check("an empty value, and one whose quotes do not end", variant.bandwidth == 0 && variant.codecs.video == HLS_VIDEO_H264,
	      "wrong");
}

/**
 * test_hls_odd_masters() - Masters with a variant that has no URI, with lines ended by CR, and cut off.
 */
static void test_hls_odd_masters(void)
{
	struct hls_variant variants[VARIANTS_MOST];
	char out[MASTER_MOST];
	static const char gap[] = "#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=1\n"
	                          "#EXT-X-STREAM-INF:BANDWIDTH=2\n# a comment\nb\nstray\n"
	                          "#EXT-X-STREAM-INF:BANDWIDTH=3\nc\n";
	size_t count = hls_variants(gap, sizeof(gap) - 1, variants, VARIANTS_MOST);
	out[hls_master_keep(gap, sizeof(gap) - 1, 0, out)] = 0;
	check("a variant without a URI is none, and the others keep their places", count == 2 && variants[0].bandwidth == 2 &&
	      strcmp(out, "#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=2\n# a comment\nb\n") == 0, out);
	out[hls_master_keep(gap, sizeof(gap) - 1, 1, out)] = 0;
	check("the one after it", strcmp(out, "#EXTM3U\n# a comment\n#EXT-X-STREAM-INF:BANDWIDTH=3\nc\n") == 0, out);
	static const char returns[] = "#EXTM3U\r#EXT-X-STREAM-INF:BANDWIDTH=1\ra\r#EXT-X-STREAM-INF:BANDWIDTH=2\rb";
	out[hls_master_keep(returns, sizeof(returns) - 1, 1, out)] = 0;
	check("lines ended by CR alone", hls_variants(returns, sizeof(returns) - 1, variants, VARIANTS_MOST) == 2 &&
	      strcmp(out, "#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=2\nb\n") == 0, out);
	static const char no_uri[] = "#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=1\n";
	count = hls_variants(no_uri, sizeof(no_uri) - 1, variants, VARIANTS_MOST);
	check("a master cut off before its first URI has no variant", count == 0, "taken");
	count = hls_variants(apple_master, sizeof(apple_master) - 1, variants, 2);
	check("no more variants than there is room for", count == 2, "count wrong");
	int all_good = 1;
	for (size_t length = 0; length < sizeof(apple_master) - 1; length++)
	{
		count = hls_variants(apple_master, length, variants, VARIANTS_MOST);
		for (size_t index = 0; index <= count; index++)
			all_good &= (hls_master_keep(apple_master, length, index, out) != 0) == (index < count);
	}
	check("a master cut off anywhere: each variant described can be kept", all_good, "cannot");
}

/**
 * test_hls_keep() - The master again with one variant: its line, URI and groups, nothing of the others.
 */
static void test_hls_keep(void)
{
	char out[MASTER_MOST];
	size_t length = sizeof(apple_master) - 1;
	size_t written = hls_master_keep(apple_master, length, 0, out);
	out[written] = 0;
	static const char low[] =
	    "#EXTM3U\n#EXT-X-VERSION:6\n#EXT-X-INDEPENDENT-SEGMENTS\n"
	    "#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID=\"aac\",NAME=\"English\",LANGUAGE=\"en\",DEFAULT=YES,URI=\"a/en.m3u8\"\n"
	    "#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID=\"aac\",NAME=\"Polski\",LANGUAGE=\"pl\",URI=\"a/pl.m3u8\"\n"
	    "#EXT-X-STREAM-INF:BANDWIDTH=2000000,AVERAGE-BANDWIDTH=1500000,RESOLUTION=960x540,FRAME-RATE=29.970,"
	    "CODECS=\"avc1.4d401f,mp4a.40.2\",AUDIO=\"aac\",SUBTITLES=\"subs\",CLOSED-CAPTIONS=\"cc\"\n"
	    "v/540.m3u8\n"
	    "#EXT-X-I-FRAME-STREAM-INF:BANDWIDTH=200000,URI=\"v/540i.m3u8\"\n"; /* FFmpeg passes it over */
	check("the first variant with its audio group; no subtitles, no captions", strcmp(out, low) == 0, out);
	written = hls_master_keep(apple_master, length, 2, out);
	out[written] = 0;
	static const char uhd[] =
	    "#EXTM3U\n#EXT-X-VERSION:6\n#EXT-X-INDEPENDENT-SEGMENTS\n"
	    "#EXT-X-I-FRAME-STREAM-INF:BANDWIDTH=200000,URI=\"v/540i.m3u8\"\n"
	    "#EXT-X-STREAM-INF:BANDWIDTH=20000000,RESOLUTION=3840x2160,CODECS=\"avc1.640033\"\n"
	    "v/2160.m3u8\n";
	check("a variant without groups, its URI past an empty line", strcmp(out, uhd) == 0, out);
	written = hls_master_keep(apple_master, length, 3, out);
	out[written] = 0;
	check("the last variant, its URI without a line end", written > 0 && strstr(out, "a/only.m3u8\n") != NULL &&
	      strstr(out, "v/540.m3u8") == NULL, out);
	check("no such variant", hls_master_keep(apple_master, length, 4, out) == 0, "written");
}

/**
 * is_address() - Whether a text is an address.
 * @text: the text
 *
 * Return: what text_is_address() says.
 */
static int is_address(const char *text)
{
	return text_is_address(text, strlen(text));
}

/**
 * number_at() - What text_number() makes of a text.
 * @text: the text
 * @used: gets how many bytes it took
 *
 * Return: the number.
 */
static uint32_t number_at(const char *text, size_t *used)
{
	const char *at = text;
	uint32_t number = text_number(&at, text + strlen(text));
	*used = (size_t)(at - text);
	return number;
}

/**
 * test_text() - Addresses, numbers and lists.
 */
static void test_text(void)
{
	check("an address by its scheme, in either case", is_address("http://a") && is_address("HTTPS://a") &&
	      !is_address("http:/a") && !is_address("films/http://a") && !text_is_address("http://", 4), "wrong");
	size_t used = 0;
	check("a number, up to the first other character", number_at("42x", &used) == 42 && used == 2, "wrong");
	check("no number", number_at("x", &used) == 0 && used == 0, "wrong");
	check("the largest number", number_at("4294967295", &used) == UINT32_MAX && used == 10, "wrong");
	check("a number too large is the largest", number_at("42949672960", &used) == UINT32_MAX && used == 11, "wrong");

	static const char items[] = " a b ,,c";
	const char *list = items, *end = items + sizeof(items) - 1;
	struct text_span item[3];
	int three = text_item_next(&list, end, ',', &item[0]) && text_item_next(&list, end, ',', &item[1]) &&
	            text_item_next(&list, end, ',', &item[2]);
	check("a list's items, one of them empty, the blanks around them left out", three && item[0].length == 3 &&
	      memcmp(item[0].start, "a b", 3) == 0 && item[1].length == 0 && item[2].start == end - 1, "wrong");
	check("its end", !text_item_next(&list, end, ',', &item[0]) && item[0].length == 0, "more items");
}

/**
 * character_is() - Whether a text starts with a character.
 * @text:      the text, NUL-terminated
 * @character: its number
 * @length:    the bytes it has to take
 *
 * Return: 1 if utf8_next() takes it so, and utf8_put() writes the same bytes again if it is more than one.
 */
static int character_is(const char *text, uint32_t character, size_t length)
{
	uint32_t found = 0;
	char again[UTF8_BYTES_MOST];
	if (utf8_next(text, strlen(text), &found) != length || found != character)
		return 0;
	return length == 1 || (utf8_put(again, found) == length && memcmp(again, text, length) == 0);
}

/**
 * test_utf8() - Characters read and written, and texts turned into UTF-8 and ISO-8859-1.
 */
static void test_utf8(void)
{
	check("characters of one to four bytes", character_is("a", 'a', 1) && character_is(UTF8_E_ACUTE, 0xE9, 2) &&
	      character_is("\xe2\x82\xac", 0x20AC, 3) && character_is("\xf0\x9f\x8e\xac", 0x1F3AC, 4), "wrong");
	check("a byte that starts no character", character_is(LATIN1_E_ACUTE "a", 0xE9, 1) && character_is("\xbf", 0xBF, 1), "wrong");
	check("a character cut off", character_is("\xc3", 0xC3, 1) && character_is("\xe2\x82", 0xE2, 1), "wrong");
	check("more bytes than needed", character_is("\xc0\xaf", 0xC0, 1) && character_is("\xe0\x80\xaf", 0xE0, 1), "wrong");
	check("a number no character has", character_is("\xf4\x90\x80\x80", 0xF4, 1) && character_is("\xff\xbf\xbf\xbf", 0xFF, 1), "wrong");

	char text[TEXT_SIZE];
	utf8_from_text("a" UTF8_E_ACUTE "b", 4, text, 4);
	check("UTF-8 cut behind a character that just fits", strcmp(text, "a" UTF8_E_ACUTE) == 0, text);
	utf8_from_text("a" UTF8_E_ACUTE "b", 4, text, 3);
	check("UTF-8 cut before one that does not", strcmp(text, "a") == 0, text);
	utf8_from_text("a" LATIN1_E_ACUTE "b", 3, text, 3);
	check("ISO-8859-1 cut before a character that needs two bytes", strcmp(text, "a") == 0, text);
	utf8_from_text(UTF8_E_ACUTE "\xc3", 3, text, sizeof(text));
	check("UTF-8 whose last character is cut off keeps the others", strcmp(text, UTF8_E_ACUTE "\xc3\x83") == 0, text);
	utf8_from_text(NULL, 0, text, 1);
	check("no text", text[0] == 0, text);

	strcpy(text, "\xc5\xbb" UTF8_E_ACUTE "\xe2\x82\xac" "b");
	utf8_to_latin1(text, text, sizeof(text));
	check("to ISO-8859-1, in its own place", strcmp(text, "?" LATIN1_E_ACUTE "?b") == 0, text);
	utf8_to_latin1("a" UTF8_E_ACUTE "b", text, 3);
	check("ISO-8859-1 cut to fit", strcmp(text, "a" LATIN1_E_ACUTE) == 0, text);
}

/**
 * test_languages() - A stream's language ranked among those preferred, by any of its codes.
 */
static void test_languages(void)
{
	check("the first preferred", language_rank("pol", "pol, eng") == 0, "rank wrong");
	check("the second preferred", language_rank("eng", "pol,eng") == 1, "rank wrong");
	check("Matroska's bibliographic code against the terminologic", language_rank("ger", "deu") == 0, "rank wrong");
	check("and against the two-letter one, in capitals", language_rank("GER", "fr de") == 1, "rank wrong");
	check("HLS's tag with its region", language_rank("pt-BR", "por") == 0, "rank wrong");
	check("Chinese by all three codes", language_rank("chi", "zh") == 0 && language_rank("zho", "chi") == 0, "rank wrong");
	check("a code without a two-letter one matches itself", language_rank("haw", "haw") == 0 &&
	      language_rank("haw", "eng") == LANGUAGE_UNRANKED, "rank wrong");
	check("not preferred", language_rank("eng", "pol;fra") == LANGUAGE_UNRANKED, "ranked");
	check("no language, undetermined, nothing preferred", language_rank("", "pol") == LANGUAGE_UNRANKED &&
	      language_rank("und", "und") == LANGUAGE_UNRANKED && language_rank("pol", "") == LANGUAGE_UNRANKED &&
	      language_rank("pol", " , ") == LANGUAGE_UNRANKED, "ranked");
}

/**
 * main() - Run every test.
 *
 * Return: 0, or 1 when a check failed.
 */
int main(void)
{
	test_text();
	test_utf8();
	test_icecast();
	test_shoutcast();
	test_refused();
	test_titles();
	test_icy_headers();
	test_playlists();
	test_playlist_titles();
	test_playlist_forms();
	test_hls_variants();
	test_hls_codecs();
	test_hls_attributes();
	test_hls_odd_masters();
	test_hls_keep();
	test_languages();
	return failures != 0;
}
