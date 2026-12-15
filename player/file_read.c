/* SPDX-License-Identifier: MPL-2.0 */
/*
 * file_read.c - a file read whole into memory (file_read.h).
 *
 * It goes through dos.library, and its memory comes from exec.library: the player's tasks cannot share
 * libnix's malloc(), which its fopen() uses too.
 */
#include <dos/dos.h>
#include <exec/memory.h>
#include <proto/dos.h>
#include <proto/exec.h>

#include "file_read.h"

/**
 * file_read() - Read a file whole into memory.
 * @name:   the file
 * @length: gets its bytes
 *
 * Return: the bytes, for FreeVec(); NULL when the file does not open, is empty or does not fit the memory.
 */
void *file_read(CONST_STRPTR name, LONG *length)
{
	BPTR file = Open(name, MODE_OLDFILE);
	if (file == 0)
		return NULL;
	void *bytes = NULL;
	Seek(file, 0, OFFSET_END);
	*length = Seek(file, 0, OFFSET_BEGINNING);
	if (*length > 0)
		bytes = AllocVec((ULONG)*length, MEMF_ANY);
	if (bytes != NULL && Read(file, bytes, *length) != *length)
	{
		FreeVec(bytes);
		bytes = NULL;
	}
	Close(file);
	return bytes;
}
