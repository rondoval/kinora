/* SPDX-License-Identifier: LGPL-2.1-or-later */
/*
 * demuxer_file.c - a file on a disk, read through dos.library, also past 2 GiB.  What comes over
 * the network is read through demuxer_net.c in its place; demuxer_io.c has FFmpeg read either.
 *
 * Seek() takes a signed 32-bit offset.  A handler that knows the 64-bit position packets (smb2fs
 * and every other filesysbox handler, the large-file build of PFS3) goes anywhere with them.  One
 * that does not is moved with Seek(): from the beginning below 2 GiB, and forward from where it is
 * in steps where the handler follows (PFS3 19 and 20 do not, past 2 GiB); a forward move it still
 * cannot make is read through.  A move backwards to 2 GiB or beyond on such a handler fails.
 */
#include <string.h>
#include <exec/memory.h>
#include <dos/dosextens.h>
#include <proto/exec.h>
#include <proto/dos.h>

#include "demuxer_private.h"

#define ACTION_CHANGE_FILE_POSITION64 8001 /* dp_Arg2: the position, dp_Arg3: OFFSET_* */
#define ACTION_GET_FILE_SIZE64 8004        /* dp_Res1: the size */
#define SEEK_LIMIT 0x7fffffffLL            /* the furthest Seek() goes in one call */
#define SEEK_STEP 0x40000000LL             /* a relative step where more are needed */
#define SCRATCH_SIZE (256u * 1024u)        /* bytes read and dropped at a time, to go forward where Seek() cannot */

/* The packet of the 64-bit actions: struct DosPacket with dp_Res1 and dp_Arg2 widened */
struct DosPacket64
{
	struct Message *dp_Link; /* its message */
	struct MsgPort *dp_Port; /* where the answer goes */
	LONG dp_Type;            /* ACTION_* */
	LONG dp_Res0;            /* where struct DosPacket has dp_Res1: a handler that does not know the action answers here */
	LONG dp_Res2;            /* IoErr() */
	LONG dp_Pad1;            /* keeps dp_Res1 on 8 bytes */
	int64_t dp_Res1;         /* the result */
	LONG dp_Arg1;            /* the file's fh_Arg1 */
	LONG dp_Pad2;            /* keeps dp_Arg2 on 8 bytes */
	int64_t dp_Arg2;         /* a position or size */
	LONG dp_Arg3;            /* a mode */
	LONG dp_Arg4;            /* unused */
	int64_t dp_Arg5;         /* unused */
};

/* A 64-bit packet with the message that carries it */
struct wide_packet
{
	struct Message message;    /* sent to the handler */
	struct DosPacket64 packet; /* its ln_Name */
};

/**
 * wide_send() - Send a 64-bit packet to the file's handler and wait for the answer.
 * @file:     the file
 * @wide:     the packet, filled in here
 * @action:   ACTION_*
 * @position: its dp_Arg2
 * @mode:     its dp_Arg3
 *
 * The caller is a Process: the answer comes to its pr_MsgPort.
 */
static void wide_send(const struct file *file, struct wide_packet *wide, LONG action, int64_t position, LONG mode)
{
	struct FileHandle *handle = BADDR(file->handle);
	struct Process *self = (struct Process *)FindTask(NULL);

	memset(wide, 0, sizeof(*wide));
	wide->message.mn_Node.ln_Name = (char *)&wide->packet; /* the handler finds it here, as in a StandardPacket */
	wide->packet.dp_Link = &wide->message;
	wide->packet.dp_Port = &self->pr_MsgPort;
	wide->packet.dp_Type = action;
	wide->packet.dp_Arg1 = handle->fh_Arg1;
	wide->packet.dp_Arg2 = position;
	wide->packet.dp_Arg3 = mode;
	PutMsg(handle->fh_Type, &wide->message);
	WaitPort(&self->pr_MsgPort);
	GetMsg(&self->pr_MsgPort);
}

/**
 * file_measure() - Learn the file's size and whether its handler takes the 64-bit packets.
 * @file: the file, open
 *
 * Return: FALSE (IoErr() says why) when neither the packet nor ExamineFH() gives a size.
 */
static BOOL file_measure(struct file *file)
{
	const struct FileHandle *handle = BADDR(file->handle);
	if (handle->fh_Type == NULL)
	{
		SetIoErr(ERROR_OBJECT_WRONG_TYPE); /* NIL:, which has no handler to send a packet to */
		return FALSE;
	}
	struct wide_packet wide;
	wide_send(file, &wide, ACTION_GET_FILE_SIZE64, 0, 0);
	if (wide.packet.dp_Res2 == 0 && wide.packet.dp_Res1 > 0)
	{
		file->wide = TRUE;
		file->size = wide.packet.dp_Res1;
		return TRUE;
	}

	struct FileInfoBlock *info = AllocDosObject(DOS_FIB, NULL);
	if (info == NULL)
		return FALSE;
	BOOL examined = ExamineFH(file->handle, info) != 0;
	file->size = (int64_t)(ULONG)info->fib_Size; /* up to 4 GiB less one */
	FreeDosObject(DOS_FIB, info);
	return examined;
}

/**
 * file_open() - Open a file for reading.
 * @file: filled in
 * @name: its path
 *
 * Return: FALSE (IoErr() says why) when it does not open or has no size.
 */
BOOL file_open(struct file *file, CONST_STRPTR name)
{
	memset(file, 0, sizeof(*file));
	file->handle = Open(name, MODE_OLDFILE);
	if (file->handle == 0)
		return FALSE;
	if (file_measure(file))
		return TRUE;
	LONG why = IoErr(); /* the close has an IoErr() of its own */
	file_close(file);
	SetIoErr(why);
	return FALSE;
}

/**
 * file_close() - Close a file and free what was made for reading it.
 * @file: the file; one that is closed, or was never opened (all zero), is left alone
 */
void file_close(struct file *file)
{
	if (file->handle != 0)
		Close(file->handle);
	file->handle = 0;
	if (file->scratch != NULL)
		FreeMem(file->scratch, SCRATCH_SIZE);
	file->scratch = NULL;
}

/**
 * file_read() - Read from where the file is.
 * @file:   the file
 * @buffer: where the bytes go
 * @length: how many at most
 *
 * Return: the bytes read, 0 at the end, -1 for an error (IoErr()).
 */
LONG file_read(struct file *file, APTR buffer, LONG length)
{
	LONG got = Read(file->handle, buffer, length);
	if (got > 0)
		file->position += got;
	return got;
}

/**
 * file_seekable() - Whether the file can be moved in at all.
 * @file: the file
 *
 * Return: TRUE with the 64-bit packets, or for a file Seek() covers whole.
 */
BOOL file_seekable(const struct file *file)
{
	return file->wide || file->size <= SEEK_LIMIT;
}

/**
 * seek_forward() - Move forward with Seek() from where the file is, a step at a time.
 * @file:     the file
 * @position: where to, past the file's position
 *
 * Return: FALSE at the first step the handler refuses; the position then is where the steps before it led.
 */
static BOOL seek_forward(struct file *file, int64_t position)
{
	while (file->position < position)
	{
		int64_t step = position - file->position < SEEK_STEP ? position - file->position : SEEK_STEP;
		SetIoErr(0);
		if (Seek(file->handle, (LONG)step, OFFSET_CURRENT) == -1 && IoErr() != 0)
			return FALSE;
		file->position += step;
	}
	return TRUE;
}

/**
 * read_forward() - Move forward by reading and dropping what lies between.
 * @file:     the file
 * @position: where to, past the file's position
 *
 * Return: FALSE when the file ends or fails before that, or for no memory.
 */
static BOOL read_forward(struct file *file, int64_t position)
{
	if (file->scratch == NULL)
		file->scratch = AllocMem(SCRATCH_SIZE, MEMF_ANY);
	if (file->scratch == NULL)
		return FALSE;
	while (file->position < position)
	{
		int64_t left = position - file->position;
		LONG want = left < (int64_t)SCRATCH_SIZE ? (LONG)left : (LONG)SCRATCH_SIZE;
		if (file_read(file, file->scratch, want) <= 0)
			return FALSE;
	}
	return TRUE;
}

/**
 * seek_wide() - Move with the 64-bit position packet.
 * @file:     the file, its handler one that takes the packet
 * @position: where to, from the file's beginning
 *
 * Return: FALSE when the handler refuses.
 */
static BOOL seek_wide(struct file *file, int64_t position)
{
	struct wide_packet wide;
	wide_send(file, &wide, ACTION_CHANGE_FILE_POSITION64, position, OFFSET_BEGINNING);
	if (wide.packet.dp_Res1 == 0)
		return FALSE;
	file->position = position;
	return TRUE;
}

/**
 * seek_near() - Move with one Seek() from the file's beginning.
 * @file:     the file
 * @position: where to, SEEK_LIMIT at most
 *
 * Return: FALSE when the handler refuses.
 */
static BOOL seek_near(struct file *file, int64_t position)
{
	SetIoErr(0);
	if (Seek(file->handle, (LONG)position, OFFSET_BEGINNING) == -1 && IoErr() != 0)
		return FALSE;
	file->position = position;
	return TRUE;
}

/**
 * file_seek() - Move the file to a position.
 * @file:     the file
 * @position: where to, from the file's beginning
 *
 * Return: FALSE when the handler cannot go there; file.position is then where the file really is.
 */
BOOL file_seek(struct file *file, int64_t position)
{
	if (position < 0 || position > file->size)
		return FALSE;
	if (position == file->position)
		return TRUE;

	if (file->wide)
		return seek_wide(file, position);
	if (position <= SEEK_LIMIT)
		return seek_near(file, position);
	if (position < file->position)
		return FALSE;
	return seek_forward(file, position) || read_forward(file, position);
}
