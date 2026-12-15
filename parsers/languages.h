/* SPDX-License-Identifier: MPL-2.0 */
/*
 * languages.h - which of a film's sound tracks or subtitles is in a language the viewer prefers.
 *
 * Containers write a language as a code, but not all in the same one.  ISO 639-2 has three
 * letters, and for twenty languages two such codes: Matroska writes the bibliographic one
 * ("ger" for German), MP4 the terminologic one ("deu").  HLS has the tags of BCP 47: the two
 * letters of ISO 639-1, with a region behind them or not ("de", "pt-BR").  The viewer may write
 * any of them.  So the codes are compared by the language they stand for, for the 183
 * languages that have a two-letter code; any other code is only the same as itself.
 *
 * Plain C without Amiga calls: Kinora uses it, and the host tests (tests/host/parsers_test.c)
 * run it.
 */
#ifndef KINORA_PARSERS_LANGUAGES_H
#define KINORA_PARSERS_LANGUAGES_H

#include <stddef.h>

#define LANGUAGE_UNRANKED ((size_t)-1) /* language_rank()'s answer for a language that is not preferred */

size_t language_rank(const char *language, const char *preferred);

#endif /* KINORA_PARSERS_LANGUAGES_H */
