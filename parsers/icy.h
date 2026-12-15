/* SPDX-License-Identifier: MPL-2.0 */
/*
 * icy.h - what internet radios (SHOUTcast, Icecast) put between their sound: the titles of the
 * songs (architecture 4.1).
 *
 * ICY is HTTP with an addition.  A client asks for the titles with the request header
 * "Icy-MetaData: 1".  The answer's header lines then have the station's name (icy-name), and in
 * icy-metaint a number n: after every n bytes of sound comes a block of text, the metadata:
 *
 *   n bytes of sound | length L | L x 16 bytes of text | n bytes of sound | length L | ...
 *
 * L is one byte, and 0 as long as the title stays the same.  The text is
 * "StreamTitle='...';", with "StreamUrl='...';" behind it or not, filled up with NULs.
 *
 * struct icy follows one answer through this, in pieces of any size, as the network delivers
 * them: the blocks are taken out, and only the sound is handed on.  An answer without an
 * icy-metaint, such as a film, is handed on as it is.
 *
 * The first SHOUTcast servers answer "ICY 200 OK" where HTTP has "HTTP/1.1 200 OK".  An HTTP
 * client (curl here) does not know that line, and gives it and the header lines behind it as
 * the start of the body.  icy_start() can be told to read them there.
 *
 * Plain C without Amiga calls: demuxer.library's network process uses it, and the host tests
 * (tests/host/parsers_test.c) run it.
 */
#ifndef KINORA_PARSERS_ICY_H
#define KINORA_PARSERS_ICY_H

#include <stddef.h>
#include <stdint.h>

#define ICY_NAME_SIZE 128                     /* a station's name, UTF-8, with its NUL; a longer one is cut */
#define ICY_TITLE_SIZE 128                    /* a title, likewise */
#define ICY_BLOCK_UNIT 16                     /* a block's length byte counts in these */
#define ICY_BLOCK_MOST (255 * ICY_BLOCK_UNIT) /* the longest block: 4080 bytes */
#define ICY_LINE_SIZE 512                     /* a header line at the body's start, with its NUL; a longer one is cut */

/* What the next byte of the body is */
enum icy_phase
{
	ICY_HEADERS, /* part of a header line: SHOUTcast 1's, which an empty line ends */
	ICY_SOUND,   /* sound */
	ICY_LENGTH,  /* the length byte of a block */
	ICY_BLOCK,   /* the text of a block */
	ICY_REFUSED, /* nothing: the body did not start with "ICY 200", and the rest of it is dropped */
};

/* How far one answer has been read, and what it said */
struct icy
{
	enum icy_phase phase;           /* what comes next */
	uint32_t metaint;               /* icy-metaint: the bytes of sound between two blocks; 0 when there are no blocks */
	uint32_t sound_left;            /* the bytes of sound before the next block */
	uint32_t block_left;            /* the bytes of the present block that have not come yet */
	uint32_t block_length;          /* those that have */
	char block[ICY_BLOCK_MOST + 1]; /* the block's text, with a NUL behind it once it is complete */
	char line[ICY_LINE_SIZE];       /* a header line at the body's start, as far as it has come */
	uint32_t line_length;           /* its bytes so far */
	uint32_t header_lines;          /* how many header lines the body started with; 0 for an answer in plain HTTP */
	char name[ICY_NAME_SIZE];       /* the station's name, UTF-8; empty for none */
	char title[ICY_TITLE_SIZE];     /* the title playing, UTF-8; empty until one has come */
	uint32_t titles;                /* how often the title has changed */
};

/* Takes the sound: called by icy_take() with each run of it, @user being what icy_take() was given */
typedef void (*icy_sound_callback)(void *user, const char *data, size_t length);

void icy_start(struct icy *icy, int headers_in_body);
void icy_header(struct icy *icy, const char *line, size_t length);
void icy_take(struct icy *icy, const char *data, size_t length, icy_sound_callback sound, void *user);

#endif /* KINORA_PARSERS_ICY_H */
