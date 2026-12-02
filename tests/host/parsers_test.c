/* SPDX-License-Identifier: MPL-2.0 */
/*
 * parsers_test.c - the host tests of parsers/ (architecture 13): the ICY layer, the
 * playlists, HLS master playlists and the languages preferred, built with the
 * host's compiler by tests/host/test_parsers.py.
 *
 * Each check prints "ok name" or "FAIL name: why"; the program returns 1 when one
 * failed.  A body is fed in every piece size from one byte up, as reads split it.
 */
#include <stdio.h>
#include <string.h>

#include "hls.h"
#include "icy.h"
#include "languages.h"
#include "playlist.h"

#define SOUND_MOST 4096  /* the sound a test body holds at most */
#define ENTRIES_MOST 8   /* the entries a test playlist holds at most */
#define ENTRY_SIZE 128   /* an entry, with its NUL */
#define LATIN1_E_ACUTE "\xe9"
#define UTF8_E_ACUTE "\xc3\xa9"
#define VARIANTS_MOST 8  /* the variants a test master holds at most */
#define MASTER_MOST 2048 /* a test master's bytes at most */

static int failures; /* checks that failed */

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
	size_t count;                           /* how many */
	size_t stop_after;                      /* stop at this many; 0 never */
};

/**
 * check() - Note one check's outcome.
 * @name: what is checked
 * @good: it holds
 * @why:  what was found instead, for a failure
 */
static void check(const char *name, int good, const char *why)
{
	if (good)
		printf("ok %s\n", name);
	else
	{
		printf("FAIL %s: %s\n", name, why);
		failures++;
	}
}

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
	size_t length = strlen(text);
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
 * test_titles() - Titles: an apostrophe inside, valid UTF-8 kept, sound alone without a metaint.
 */
static void test_titles(void)
{
	char body[SOUND_MOST];
	struct icy icy = {0};
	icy_start(&icy, 0);
	static const char metaint[] = "icy-metaint:4";
	icy_header(&icy, metaint, sizeof(metaint) - 1);
	memset(body, 'x', 4);
	size_t length = block_add(body, 4, "StreamTitle='Rock 'n' Roll';");
	memset(body + length, 'x', 4);
	length = block_add(body, length + 4, "StreamTitle='Za\xc5\xbc\xc3\xb3\xc5\x82\xc4\x87';");
	struct gathered gathered;
	feed(&icy, body, length, 7, &gathered);
	check("a title holds an apostrophe; UTF-8 is kept", strcmp(icy.title, "Za\xc5\xbc\xc3\xb3\xc5\x82\xc4\x87") == 0 && icy.titles == 2,
	      icy.title);
	struct icy plain = {0};
	icy_start(&plain, 0);
	static const char unblocked[] = "no blocks here";
	feed(&plain, unblocked, sizeof(unblocked) - 1, 3, &gathered);
	check("without a metaint the body is sound alone", gathered.length == sizeof(unblocked) - 1 && plain.titles == 0, "blocks read");
}

/**
 * entry_list() - The playlist's entry callback: keep, and stop after stop_after.
 * @user:   the list
 * @entry:  the entry
 * @length: its bytes
 *
 * Return: nonzero to stop.
 */
static int entry_list(void *user, const char *entry, size_t length)
{
	struct listed *listed = user;
	if (listed->count < ENTRIES_MOST)
		snprintf(listed->entries[listed->count], ENTRY_SIZE, "%.*s", (int)length, entry);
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
	kind = entries_of("#EXTM3U\n#EXTINF:-1,Radio Kinora\nhttp://a/stream\n\n#EXTINF:-1,Other\nhttps://b/x.aac\n", 0, &listed);
	check("an M3U with its head: the lines that are no comments", kind == PLAYLIST_M3U && listed.count == 2 &&
	      strcmp(listed.entries[1], "https://b/x.aac") == 0, "entries wrong");
	kind = entries_of("  http://a/x.mp3\r\nhttp://b/y.mp3\r\n", 1, &listed);
	check("an M3U without its head, by its first address; the caller stops at one", kind == PLAYLIST_M3U && listed.count == 1 &&
	      strcmp(listed.entries[0], "http://a/x.mp3") == 0, "entries wrong");
	static const char media[] = "#EXTM3U\n#EXT-X-VERSION:3\n#EXT-X-TARGETDURATION:6\nseg.ts\n";
	static const char master[] = "#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=1\nlow.m3u8\n";
	static const char sound[] = "ID3\x03\0\0\0http://";
	static const char words[] = "hello\nworld\n";
	static const char paths[] = "films/a.mkv\r\n# a comment\r\nb.mp4\r\n";
	check("HLS by its media playlist's tag", playlist_kind(media, sizeof(media) - 1) == PLAYLIST_HLS, "not HLS");
	check("HLS by its master playlist's tag", playlist_kind(master, sizeof(master) - 1) == PLAYLIST_HLS, "not HLS");
	check("sound with a NUL in it is no playlist", playlist_kind(sound, sizeof(sound) - 1) == PLAYLIST_NONE, "taken");
	check("a text without an address first is no playlist", playlist_kind(words, sizeof(words) - 1) == PLAYLIST_NONE, "taken");
	memset(&listed, 0, sizeof(listed));
	playlist_entries(PLAYLIST_M3U, paths, sizeof(paths) - 1, entry_list, &listed);
	check("a local M3U of paths, read as one by its name", listed.count == 2 && strcmp(listed.entries[0], "films/a.mkv") == 0 &&
	      strcmp(listed.entries[1], "b.mp4") == 0, "entries wrong");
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
 * test_hls_variants() - A master's variants: bandwidth, picture, frame rate, codecs with their depth, groups.
 */
static void test_hls_variants(void)
{
	struct hls_variant variants[VARIANTS_MOST];
	size_t length = sizeof(apple_master) - 1;
	check("a master is told", hls_is_master(apple_master, length), "not a master");
	static const char media[] = "#EXTM3U\n#EXT-X-TARGETDURATION:6\n#EXTINF:6,\nseg0.ts\n";
	check("a media playlist is no master", !hls_is_master(media, sizeof(media) - 1), "taken for one");
	size_t count = hls_variants(apple_master, length, variants, VARIANTS_MOST);
	check("four variants, the I-frame playlist none of them", count == 4, "count wrong");
	const struct hls_variant *low = &variants[0], *hd = &variants[1], *uhd = &variants[2], *sound = &variants[3];
	check("BANDWIDTH, not AVERAGE-BANDWIDTH", low->bandwidth == 2000000, "bandwidth wrong");
	check("RESOLUTION and FRAME-RATE", low->width == 960 && low->height == 540 && low->frame_rate == 29970,
	      "picture wrong");
	check("H.264 Main is 8 bits, with AAC", low->video == HLS_VIDEO_H264 && low->video_depth == 8 && low->audio == HLS_AUDIO_AAC,
	      "codecs wrong");
	check("the audio group", strcmp(low->audio_group, "aac") == 0, "group wrong");
	check("H.265 Main 10 is 10 bits, with E-AC-3", hd->video == HLS_VIDEO_H265 && hd->video_depth == 10 &&
	      hd->audio == HLS_AUDIO_EAC3 && hd->frame_rate == 25000, "codecs wrong");
	check("H.264 High is 8 bits, no sound named", uhd->video == HLS_VIDEO_H264 && uhd->video_depth == 8 &&
	      uhd->audio == HLS_AUDIO_NONE && uhd->width == 3840, "codecs wrong");
	check("sound alone, no picture", sound->video == HLS_VIDEO_NONE && sound->audio == HLS_AUDIO_AAC && sound->width == 0,
	      "codecs wrong");
	static const char plain[] = "#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=1\nx.m3u8\n";
	hls_variants(plain, sizeof(plain) - 1, variants, VARIANTS_MOST);
	check("no CODECS: unknown, judged by the picture", variants[0].video == HLS_VIDEO_UNKNOWN &&
	      variants[0].audio == HLS_AUDIO_UNKNOWN, "codecs wrong");
	static const char others[] = "#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=1,CODECS=\"vp09.02.10.10, opus, stpp.ttml.im1t\"\nx\n"
	                             "#EXT-X-STREAM-INF:BANDWIDTH=1,CODECS=\"avc1.6E0028,mp4a.40.34\"\ny\n"
	                             "#EXT-X-STREAM-INF:BANDWIDTH=1,CODECS=\"xyz1.0\"\nz\n";
	hls_variants(others, sizeof(others) - 1, variants, VARIANTS_MOST);
	check("VP9 with its depth field, Opus, a text track passed over", variants[0].video == HLS_VIDEO_VP9 &&
	      variants[0].video_depth == 10 && variants[0].audio == HLS_AUDIO_OPUS, "codecs wrong");
	check("H.264 High 10, MP3", variants[1].video_depth == 10 && variants[1].audio == HLS_AUDIO_MP3, "codecs wrong");
	check("a codec not known here", variants[2].video == HLS_VIDEO_OTHER, "codecs wrong");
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
	    "#EXT-X-MEDIA:TYPE=CLOSED-CAPTIONS,GROUP-ID=\"cc\",NAME=\"CC1\",INSTREAM-ID=\"CC1\"\n"
	    "#EXT-X-STREAM-INF:BANDWIDTH=2000000,AVERAGE-BANDWIDTH=1500000,RESOLUTION=960x540,FRAME-RATE=29.970,"
	    "CODECS=\"avc1.4d401f,mp4a.40.2\",AUDIO=\"aac\",SUBTITLES=\"subs\",CLOSED-CAPTIONS=\"cc\"\n"
	    "v/540.m3u8\n";
	check("the first variant with its audio group, its captions; no subtitles", strcmp(out, low) == 0, out);
	written = hls_master_keep(apple_master, length, 2, out);
	out[written] = 0;
	static const char uhd[] =
	    "#EXTM3U\n#EXT-X-VERSION:6\n#EXT-X-INDEPENDENT-SEGMENTS\n"
	    "#EXT-X-MEDIA:TYPE=CLOSED-CAPTIONS,GROUP-ID=\"cc\",NAME=\"CC1\",INSTREAM-ID=\"CC1\"\n"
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
	test_icecast();
	test_shoutcast();
	test_refused();
	test_titles();
	test_playlists();
	test_hls_variants();
	test_hls_keep();
	test_languages();
	return failures != 0;
}
