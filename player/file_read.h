/* SPDX-License-Identifier: MPL-2.0 */
/*
 * file_read.h - a file read whole into memory: a font, a SubRip file.
 *
 * It is for the small files that lie beside a film.  The films themselves are demuxer.library's.
 */
#ifndef KINORA_FILE_READ_H
#define KINORA_FILE_READ_H

#include <exec/types.h>

void *file_read(CONST_STRPTR name, LONG *length);

#endif /* KINORA_FILE_READ_H */
