/* SPDX-License-Identifier: LGPL-2.1-or-later */
/*
 * demuxer_io.c - how FFmpeg reads: everything it wants to read comes through here.
 *
 * FFmpeg does its file access through "I/O contexts" (AVIOContext): a buffer, and callbacks
 * that fill it and move in what is read.  FFmpeg has its own for files and for HTTP, but
 * they use C's file calls and BSD sockets, so the library gives FFmpeg contexts of its own.
 * Behind each is a struct io_input, which reads one of three things:
 *
 * - a file on a disk (demuxer_file.c);
 * - a channel: a resource opened by URL (demuxer_net.c);
 * - a text in memory: an HLS playlist the library has changed (demuxer_hls.c).
 *
 * A source has one input of its own, the film DMX_OpenTagList() was given (demuxer_source.c).  An
 * HLS film is in many files, so FFmpeg opens more inputs while it reads one (demuxer_hls.c).
 *
 * A read that fails is kept for the caller of the library (source_fail()), and after a break
 * every read and move here fails at once (source_break_kept()).
 */
#include <string.h>
#include <proto/dos.h>
#include <libavutil/mem.h>
#include <libavutil/opt.h>

#include "demuxer_private.h"

#define IO_BUFFER_SIZE (256u * 1024u) /* a context's buffer: what FFmpeg reads from an input at a time */

/* ---- what hls asks about an answer ---------------------------------------------------- */

/*
 * FFmpeg's objects can have "options": fields that other code reads by name, with av_opt_get().  The hls demuxer reads
 * two of them from a context, which FFmpeg's own HTTP context has too:
 *
 * - "location": the address the answer came from, after any redirects.  The relative addresses in a playlist start from
 *   it.
 * - "mime_type": the answer's type.  It knows a playlist by it when the address does not end in .m3u8.
 *
 * An AVClass describes an object's options, and has to be its first field.  AVIOContext's layout is FFmpeg's, so the
 * options are fields of the input, and the context's class names the input as its "child", where av_opt_get() looks too.
 */
static const AVOption input_options[] = {
    {.name = "location", .help = "the address that answered", .offset = offsetof(struct io_input, location),
     .type = AV_OPT_TYPE_STRING, .flags = AV_OPT_FLAG_DECODING_PARAM},
    {.name = "mime_type", .help = "the answer's type", .offset = offsetof(struct io_input, mime_type),
     .type = AV_OPT_TYPE_STRING, .flags = AV_OPT_FLAG_DECODING_PARAM},
    {.name = NULL},
};

static const AVClass input_class = {
    .class_name = "demuxer.library input",
    .item_name = av_default_item_name,
    .option = input_options,
    .version = LIBAVUTIL_VERSION_INT,
};

/**
 * context_child_next() - The children of a context, one a call: its input alone.
 * @object:   the context
 * @previous: the child the call before gave, NULL for the first
 *
 * Return: the input, then NULL.
 */
static void *context_child_next(void *object, void *previous)
{
	const AVIOContext *io = object;
	return previous == NULL ? io->opaque : NULL;
}

/**
 * context_child_classes() - The classes a context's children can have, one a call: the input's alone.
 * @iterator: where FFmpeg keeps how far it is, NULL at the start
 *
 * Return: the input's class, then NULL.
 */
static const AVClass *context_child_classes(void **iterator)
{
	const AVClass *class = *iterator == NULL ? &input_class : NULL;
	*iterator = (void *)(uintptr_t)class;
	return class;
}

static const AVClass context_class = {
    .class_name = "demuxer.library I/O",
    .item_name = av_default_item_name,
    .version = LIBAVUTIL_VERSION_INT,
    .child_next = context_child_next,
    .child_class_iterate = context_child_classes,
};

/* ---- inputs ----------------------------------------------------------------------- */

/**
 * input_describe() - Give an input its two options.
 * @input:     the input, without options yet
 * @location:  the path, or the address that answered
 * @mime_type: the type, empty for none
 *
 * Return: 0 or DMXERR_NOMEM.
 */
static LONG input_describe(struct io_input *input, const char *location, const char *mime_type)
{
	input->class = &input_class;
	input->location = av_strdup(location);
	input->mime_type = av_strdup(mime_type);
	return input->location != NULL && input->mime_type != NULL ? 0 : DMXERR_NOMEM;
}

/**
 * io_input_file() - Have an input read a file.
 * @input: the input, empty but for its source
 * @path:  the file's path
 *
 * Return: 0; DMXERR_FILE when the file does not open, IoErr() says why; DMXERR_NOMEM.
 */
LONG io_input_file(struct io_input *input, const char *path)
{
	return file_open(&input->file, (CONST_STRPTR)path) ? input_describe(input, path, "") : DMXERR_FILE;
}

/**
 * io_input_channel() - Have an input read a channel.
 * @input: the input, empty but for its source
 * @net:   the channel, open; the input's from here on, also when this fails
 * @url:   the address it was opened with, for an answer that names none
 *
 * Return: 0 or DMXERR_NOMEM.
 */
LONG io_input_channel(struct io_input *input, struct net_channel *net, const char *url)
{
	char location[NET_LOCATION_SIZE], type[NET_TYPE_SIZE];
	net_answer(net, location, type);
	input->net = net;
	return input_describe(input, location[0] != 0 ? location : url, type);
}

/**
 * io_input_close() - Close what an input reads, and free its memory.
 * @input: the input, as far as it was filled; one all zero is left alone
 *
 * The struct io_input itself is the caller's.
 */
void io_input_close(struct io_input *input)
{
	if (input->net != NULL)
		net_close(input->net);
	input->net = NULL;
	file_close(&input->file);
	av_freep(&input->location);
	av_freep(&input->mime_type);
	av_freep(&input->memory);
}

/**
 * io_input_size() - The size of what an input reads.
 * @input: the input
 *
 * Return: the bytes, NET_SIZE_UNKNOWN when a server did not say.
 */
int64_t io_input_size(const struct io_input *input)
{
	if (input->memory != NULL)
		return (int64_t)input->memory_size;
	return input->net != NULL ? net_size(input->net) : input->file.size;
}

/**
 * io_input_seekable() - Whether an input can be moved in.
 * @input: the input
 *
 * Return: FALSE for a server that does not support range requests, and a file on a device that only streams.
 */
BOOL io_input_seekable(const struct io_input *input)
{
	if (input->memory != NULL)
		return TRUE;
	return input->net != NULL ? net_seekable(input->net) : file_seekable(&input->file);
}

/**
 * io_input_peek() - Copy the first bytes of an input, and leave them there for FFmpeg to read.
 * @input:  the input, a file or a channel, nothing read yet
 * @buffer: where they go
 * @length: how many at most
 *
 * Waits until that many have come, or the end.  A break signal that ends the wait is kept in failure, where FFmpeg's
 * first read finds it, and the open then fails with it.
 *
 * Return: how many bytes were copied; negative when reading failed.
 */
LONG io_input_peek(struct io_input *input, char *buffer, ULONG length)
{
	if (input->net == NULL)
	{
		LONG read = file_read(&input->file, buffer, (LONG)length);
		return file_seek(&input->file, 0) ? read : -1;
	}
	LONG peeked = net_peek(input->net, buffer, length);
	if (peeked == DMXERR_BREAK)
		source_fail(input->source, DMXERR_BREAK, 0);
	return peeked;
}

/* ---- FFmpeg's reads and moves ----------------------------------------------------- */

/**
 * memory_read() - Read the next bytes of a text in memory.
 * @input:  the input
 * @buffer: where they go
 * @size:   how many at most
 *
 * Return: how many, 0 at the end.
 */
static LONG memory_read(struct io_input *input, uint8_t *buffer, int size)
{
	size_t left = input->memory_size - input->memory_at;
	size_t count = (size_t)size < left ? (size_t)size : left;
	memcpy(buffer, input->memory + input->memory_at, count);
	input->memory_at += count;
	return (LONG)count;
}

/**
 * memory_seek() - Move in a text in memory.
 * @input:    the input
 * @position: the position, from the start
 *
 * Return: the position; AVERROR(EINVAL) for one past the end.
 */
static int64_t memory_seek(struct io_input *input, int64_t position)
{
	if (position > (int64_t)input->memory_size)
		return AVERROR(EINVAL);
	input->memory_at = (size_t)position;
	return position;
}

/**
 * input_read() - FFmpeg's read callback: fill its buffer with the next bytes.
 * @opaque: the input
 * @buffer: the buffer
 * @size:   how many bytes at most
 *
 * The memory comes first, as an input that has one also still has the file or channel the text came from.
 *
 * A failure is kept until bytes arrive again, not until the next packet: after a failed read FFmpeg still gives out the
 * packets it had, and only then reports the end.  The source must still know the reason by then.
 *
 * Return: how many bytes, 1 or more; AVERROR_EOF at the end; or the error for FFmpeg.
 */
static int input_read(void *opaque, uint8_t *buffer, int size)
{
	struct io_input *input = opaque;
	if (source_break_kept(input->source))
		return AVERROR_EXIT;
	LONG got;
	if (input->memory != NULL)
		got = memory_read(input, buffer, size);
	else if (input->net != NULL)
		got = net_read(input->net, buffer, size);
	else
		got = file_read(&input->file, buffer, size);
	if (got == 0)
		return AVERROR_EOF;
	if (got < 0 && input->net != NULL)
		return source_fail(input->source, got, net_detail(input->net));
	if (got < 0)
		return source_fail(input->source, DMXERR_FILE, IoErr());
	input->source->failure = 0;
	return (int)got;
}

/**
 * input_seek() - FFmpeg's seek callback: move to a position, or tell the size.
 * @opaque:   the input
 * @position: the position, from the start
 * @whence:   SEEK_SET to move there, AVSEEK_SIZE for the size
 *
 * FFmpeg works out moves from the present position or the end itself (avio_seek()), so no other @whence has to be
 * supported.  It asks for SEEK_END only when there is no AVSEEK_SIZE, to learn the size that way.
 *
 * An input that refuses a move has not failed: FFmpeg tries some moves only to see whether they work, so the refusal is
 * not kept for the caller of the library.
 *
 * Return: the position or the size; a negative number when the input cannot go there, or a server did not say the size.
 */
static int64_t input_seek(void *opaque, int64_t position, int whence)
{
	struct io_input *input = opaque;
	if (whence == AVSEEK_SIZE)
	{
		int64_t size = io_input_size(input);
		return size != NET_SIZE_UNKNOWN ? size : AVERROR(ENOSYS); /* FFmpeg's "not supported" */
	}
	if (whence != SEEK_SET)
		return AVERROR(ENOSYS);
	if (source_break_kept(input->source))
		return AVERROR_EXIT;
	if (input->memory != NULL)
		return memory_seek(input, position);
	if (input->net == NULL)
		return file_seek(&input->file, position) ? position : AVERROR(EIO);
	LONG error = net_seek(input->net, position);
	if (error == 0)
		return position;
	if (error == DMXERR_SEEK)
		return AVERROR(EIO);
	return source_fail(input->source, error, net_detail(input->net));
}

/* ---- contexts --------------------------------------------------------------------- */

/**
 * io_make() - Make the context FFmpeg reads an input through.
 * @input: the input
 *
 * Return: the context, NULL for no memory.
 */
AVIOContext *io_make(struct io_input *input)
{
	uint8_t *buffer = av_malloc(IO_BUFFER_SIZE);
	if (buffer == NULL)
		return NULL;
	AVIOContext *io = avio_alloc_context(buffer, IO_BUFFER_SIZE, 0, input, input_read, NULL, input_seek);
	if (io == NULL)
	{
		av_free(buffer);
		return NULL;
	}
	io->av_class = &context_class;
	io->seekable = io_input_seekable(input) ? AVIO_SEEKABLE_NORMAL : 0;
	return io;
}

/**
 * io_free() - Free a context; its input stays.
 * @io: the context, set to NULL; does nothing for NULL
 *
 * The buffer is read from the context, as FFmpeg may have put another in the place of io_make()'s.
 */
void io_free(AVIOContext **io)
{
	if (*io == NULL)
		return;
	av_freep(&(*io)->buffer);
	avio_context_free(io);
}
