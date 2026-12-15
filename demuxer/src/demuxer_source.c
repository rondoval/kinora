/* SPDX-License-Identifier: LGPL-2.1-or-later */
/*
 * demuxer_source.c - a source, the film a caller opened: its open and its close, and why a call
 * for it failed.
 *
 * The open goes through these:
 *
 * 1. The input: the film's file (demuxer_file.c), or what is at its address (demuxer_url.c).  If
 *    that is an HLS film in several sizes, one is chosen (demuxer_hls.c).
 * 2. FFmpeg's demuxer, over the input (demuxer_io.c).  It takes the film apart.
 * 3. What is done to its packets (demuxer_packets.c).
 * 4. The description of the film, which the caller gets in the public structures
 *    (demuxer_describe.c).
 *
 * Everything here runs under FFmpeg's lock (demuxer_private.h has the reason).
 *
 * Errors: FFmpeg has its own error numbers, only tells that a read failed, and often goes on
 * after it.  So what failed is kept in DMXSource.failure (source_fail()), and every call that
 * reads asks source_failure() for its result.  A break signal has to end the whole call, however
 * FFmpeg takes the first failed read: after one, every read, move and open that FFmpeg tries
 * fails at once (source_break_kept()).
 */
#include <string.h>
#include <proto/exec.h>
#include <proto/dos.h>

#include "demuxer_private.h"

/* ---- failures --------------------------------------------------------------------- */

/**
 * source_break_kept() - Whether one of the caller's break signals came, and the source has not been moved since.
 * @source: the source
 *
 * The signal itself is gone: the wait that it ended cleared it.  But FFmpeg goes on after some failed reads, to look
 * for its place again or to try the next piece of an HLS film.  So the break is kept in failure, and every read, move
 * and open that FFmpeg tries after it fails at once.  It stays until DMX_Seek(), as FFmpeg may have stopped in the
 * middle of a packet, and can go on only from a new place.
 *
 * Return: TRUE when one did.
 */
BOOL source_break_kept(const struct DMXSource *source)
{
	return source->failure == DMXERR_BREAK;
}

/**
 * interrupt_check() - FFmpeg's interrupt callback: whether it should stop what it is doing.
 * @opaque: the source
 *
 * Most waits for the network are in demuxer_net.c, which looks at the break signals itself.  FFmpeg has one of its own:
 * at the end of a live HLS playlist its hls demuxer waits until it is time to read the playlist again, and calls this
 * over and over.  A break signal found here is cleared and kept, as the other waits do it.  A source that never went to
 * the network has no session, and leaves the caller's signals alone.
 *
 * Return: 1 to stop, 0 to go on.
 */
static int interrupt_check(void *opaque)
{
	struct DMXSource *source = opaque;
	if (source->session != NULL && (SetSignal(0, source->break_signals) & source->break_signals) != 0)
		source->failure = DMXERR_BREAK;
	return source_break_kept(source);
}

/**
 * averror_of() - FFmpeg's error for one of the library's.
 * @error: the DMXERR_*
 *
 * Return: AVERROR_EXIT for a break, which has FFmpeg stop rather than try again; AVERROR(ENOMEM) for no memory; else
 * AVERROR(EIO).
 */
static int averror_of(LONG error)
{
	if (error == DMXERR_BREAK)
		return AVERROR_EXIT;
	return error == DMXERR_NOMEM ? AVERROR(ENOMEM) : AVERROR(EIO);
}

/**
 * source_fail() - Keep why a read or an open failed, for source_failure().
 * @source: the source
 * @error:  the DMXERR_*
 * @detail: for DMXERR_NETWORK a DMXNE_* or the HTTP status, for DMXERR_FILE the IoErr()
 *
 * Return: the error for FFmpeg.
 */
int source_fail(struct DMXSource *source, LONG error, LONG detail)
{
	source->failure = error;
	source->failure_detail = detail;
	return averror_of(error);
}

/**
 * source_failure() - The DMXERR_* for a call that FFmpeg failed.
 * @source:  the source
 * @usually: the error when all the bytes asked for came
 *
 * A failed read counts until bytes arrive again (demuxer_io.c's input_read()).  FFmpeg does not stop at it: it still gives
 * the packets it had, or it calls the film ended.
 *
 * Return: the failure kept, its detail given to the caller: DMXERR_NETWORK's in DMXA_DetailPtr, DMXERR_FILE's as
 * IoErr(); @usually when there is none.
 */
LONG source_failure(const struct DMXSource *source, LONG usually)
{
	if (source->failure == 0)
		return usually;
	if (source->failure == DMXERR_FILE)
		SetIoErr(source->failure_detail);
	if (source->failure == DMXERR_NETWORK && source->detail != NULL)
		*source->detail = source->failure_detail;
	return source->failure;
}

/* ---- opening and closing ---------------------------------------------------------- */

/**
 * url_input() - Open the source's resource by URL, in a session of its own, and have the input read it.
 * @source:  the source
 * @options: what DMX_OpenTagList() was given
 *
 * Return: 0, DMXERR_NOMEM, or url_open()'s error, a DMXERR_NETWORK's detail handed to the caller.
 */
static LONG url_input(struct DMXSource *source, const struct source_options *options)
{
	LONG error = net_session_open(&source->session, &options->net);
	if (error != 0)
		return error;
	struct net_channel *film = NULL;
	LONG detail = 0;
	error = url_open(&film, source->session, options->url, options->playlist_text, &detail);
	if (error == 0)
		return io_input_channel(&source->input, film, (const char *)options->url);
	source_fail(source, error, detail);
	return source_failure(source, error);
}

/**
 * input_open() - Open the source's input, an HLS master playlist's variant chosen.
 * @source:  the source
 * @options: what DMX_OpenTagList() was given
 *
 * Return: 0, or the DMXERR_*.
 */
static LONG input_open(struct DMXSource *source, const struct source_options *options)
{
	source->input.source = source;
	source->break_signals = options->net.break_signals; /* a file's too: its playlist may name addresses */
	source->detail = options->detail;
	LONG error = options->file != NULL ? io_input_file(&source->input, (const char *)options->file)
	                                   : url_input(source, options);
	return error != 0 ? error : hls_choose(source, options->variant_hook);
}

/**
 * film_start() - The film's first time, as its file has it.
 * @format: FFmpeg's demuxer, the streams known
 *
 * The times of a container count from 0.  Those of a stream, as a TV channel sends it, count from anywhere: FFmpeg
 * marks such formats (transport and programme streams, hls, Ogg) with AVFMT_TS_DISCONT.  Its start_time is good for
 * them only, as it needs the decode times, which Matroska does not have.
 *
 * Return: the time, 0 for a container.
 */
static VCTime film_start(const AVFormatContext *format)
{
	BOOL from_anywhere = (format->iformat->flags & AVFMT_TS_DISCONT) != 0;
	return from_anywhere && format->start_time != AV_NOPTS_VALUE ? format->start_time : 0;
}

/**
 * open_failure() - The DMXERR_* for a film that FFmpeg did not open.
 * @source: the source
 * @result: FFmpeg's error
 *
 * Return: DMXERR_SEEK for an MP4 film with its index at the end, in an input that cannot be moved in (FFmpeg patch
 * 0010); else why the input could not be read, or DMXERR_FORMAT.
 */
static LONG open_failure(const struct DMXSource *source, int result)
{
	return source_failure(source, result == AVERROR(ESPIPE) ? DMXERR_SEEK : DMXERR_FORMAT);
}

/**
 * format_open() - Put FFmpeg's demuxer over the open input, and have it find the streams.
 * @source: the source, its input open
 *
 * FFmpeg gets the input's address or path, as the relative addresses in an HLS playlist start from it, and
 * hls_file_open() for the files its hls demuxer opens itself.
 *
 * It finds the film's format by itself, but for an HLS playlist: it knows one only by a name that ends in .m3u8 or a
 * type that says so, and many servers give neither.  The library knows it by its content (hls_choose()).
 *
 * Return: 0, DMXERR_NOMEM, open_failure()'s error, or DMXERR_FORMAT for a film whose streams FFmpeg cannot make out.
 */
static LONG format_open(struct DMXSource *source)
{
	source->io = io_make(&source->input);
	source->format = source->io != NULL ? avformat_alloc_context() : NULL;
	if (source->format == NULL)
		return DMXERR_NOMEM;
	source->format->pb = source->io;
	source->format->opaque = source;
	source->format->io_open = hls_file_open;
	source->format->io_close2 = hls_file_close;
	source->format->interrupt_callback = (AVIOInterruptCB){.callback = interrupt_check, .opaque = source};
	const AVInputFormat *known = source->hls ? av_find_input_format(HLS_FORMAT) : NULL;
	int result = avformat_open_input(&source->format, source->input.location, known, NULL);
	if (result < 0) /* it has freed the format */
		return open_failure(source, result);
	if (avformat_find_stream_info(source->format, NULL) < 0 || source_break_kept(source))
		return source_failure(source, DMXERR_FORMAT);
	if (strcmp(source->format->iformat->name, "avi") != 0)
		source->format->flags |= AVFMT_FLAG_GENPTS; /* AVI's times are frame numbers: demuxer_order.c reads them */
	source->start = film_start(source->format);
	return 0;
}

/**
 * source_close() - Close a source and free everything it holds.
 * @source: the source, as far as source_open() got with it
 */
void source_close(struct DMXSource *source)
{
	packets_free(source);
	avformat_close_input(&source->format); /* does nothing without one */
	io_free(&source->io);
	io_input_close(&source->input);
	if (source->session != NULL)
		net_session_close(source->session);
	descriptions_free(source);
	av_free(source);
}

/**
 * source_open() - Open a file, or a resource by URL, as a source.
 * @options: the file or the URL, and how
 * @error:   gets the DMXERR_* when it fails
 *
 * Return: the source, NULL when it does not open or is no container this library reads.
 */
struct DMXSource *source_open(const struct source_options *options, LONG *error)
{
	struct DMXSource *source = av_mallocz(sizeof(*source));
	if (source == NULL)
	{
		*error = DMXERR_NOMEM;
		return NULL;
	}
	InitSemaphore(&source->lock);
	*error = input_open(source, options);
	if (*error == 0)
		*error = format_open(source);
	if (*error == 0)
		*error = packets_prepare(source);
	if (*error == 0)
		*error = descriptions_make(source);
	if (*error != 0)
	{
		LONG file_error = IoErr(); /* the caller looks there after DMXERR_FILE, and closing the file changes it */
		source_close(source);
		SetIoErr(file_error);
		return NULL;
	}
	packets_start(source);
	return source;
}
