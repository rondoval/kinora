/* SPDX-License-Identifier: MPL-2.0 */
/*
 * utf8.h - the character sets of titles and subtitles: UTF-8 and ISO-8859-1.
 *
 * - UTF-8 writes every character there is, in one to four bytes.  demuxer.library gives its
 *   texts in it, and Kinora keeps them so.
 * - ISO-8859-1 ("Latin-1") has 256 characters of a byte each, those of Western Europe.  The
 *   Amiga's screen fonts are in it, so a text becomes ISO-8859-1 only to be shown there or to be
 *   answered to ARexx.
 *
 * Where a text comes from, nothing says which of the two it is in: not a radio's titles, not a
 * playlist, not a SubRip file.  But the bytes tell.  A character past ASCII is a row of bytes
 * with a pattern in UTF-8, which text in ISO-8859-1 practically never has.  So whatever has the
 * pattern is read as UTF-8, and any other byte as a character of ISO-8859-1.
 *
 * Plain C without Amiga calls: the library and the player use it, and the host tests run it.
 */
#ifndef KINORA_PARSERS_UTF8_H
#define KINORA_PARSERS_UTF8_H

#include <stddef.h>
#include <stdint.h>

#define UTF8_BYTES_MOST 4u /* the longest a character is */

size_t utf8_next(const char *text, size_t length, uint32_t *character);
size_t utf8_put(char *to, uint32_t character);

void utf8_from_text(const char *from, size_t length, char *to, size_t room);
void utf8_to_latin1(const char *from, char *to, size_t room);

#endif /* KINORA_PARSERS_UTF8_H */
