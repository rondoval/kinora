/* SPDX-License-Identifier: MPL-2.0 */
/*
 * subrip.h - the cues of a SubRip file (.srt), the subtitles that lie beside a film.
 *
 * A cue is a text and the times it is shown from and to.  In the file it is a
 * number, a line with the two times, the lines of its text, and an empty line:
 *
 *   12
 *   00:01:02,500 --> 00:01:05,000
 *   A line of text
 *   and <i>another</i>
 *
 * Plain C without Amiga calls, as the parsers beside it (text.h).
 */
#ifndef KINORA_PARSERS_SUBRIP_H
#define KINORA_PARSERS_SUBRIP_H

#include <stdint.h>

#include "text.h"

/* One cue, as the file holds it */
struct subrip_cue
{
	int64_t start;         /* it appears at this time of the film, in microseconds */
	int64_t end;           /* and goes at this one */
	struct text_span text; /* its lines, with their line ends and their markup */
};

int subrip_next(const char **text, const char *end, struct subrip_cue *cue);

#endif /* KINORA_PARSERS_SUBRIP_H */
