/* SPDX-License-Identifier: LGPL-2.1-or-later */
/*
 * demuxer_private.h - demuxer.library's own structures, and what each file does.
 *
 *   the library
 *     demuxer_lib.c       its name, its function table, the calls' entry points
 *   a source: the film a caller opened
 *     demuxer_source.c    its open and its close, and why a call for it failed
 *     demuxer_describe.c  what it tells about the film: the streams, the chapters, the titles
 *     demuxer_packets.c   its packets: which streams', and their way to the caller
 *     demuxer_move.c      moves in it, to a key frame
 *   what some packets pass on that way
 *     demuxer_order.c     when MPEG video's pictures are shown, where the file only tells the
 *                         order they are decoded in
 *     demuxer_timeline.c  a live source's times, kept running on where the server's times jump
 *   where the film comes from
 *     demuxer_url.c       from the address a caller gave to the film, through any playlists between
 *     demuxer_hls.c       HLS: the choice among the sizes and bit rates of a film, and the opening
 *                         of the files it is cut into
 *     demuxer_io.c        how FFmpeg reads: a file, a network channel, or a text in memory
 *     demuxer_file.c      a file on a disk, through dos.library, also past 2 GiB
 *     demuxer_net*.c      a resource on the network (demuxer_net.h)
 *   demuxer_codecs.c      FFmpeg's codecs, colours and times as the public headers have them
 *
 * All of it runs in the task that calls the library, but for the network process's part of
 * demuxer_net*.c: demuxer_net.h says which file runs where.
 *
 * FFmpeg's code is not made for several callers, so a call that uses it takes FFmpeg's lock for as
 * long as it runs (FFMPEG_ENTER(), in demuxer_lib.c).  Such a call can wait for the network for
 * seconds.  DMX_GetInfo(), DMX_GetStream(), DMX_GetChapter() and DMX_SelectStreams() must not wait
 * that long, so they keep away from FFmpeg and its lock: they give out descriptions made at the
 * open, and note a selection for the next read to take up.
 */
#ifndef DEMUXER_PRIVATE_H
#define DEMUXER_PRIVATE_H

#include <stdint.h>
#include <exec/types.h>
#include <dos/dos.h>
#include <utility/hooks.h>
#include <libraries/demuxer.h>

#include <libavformat/avformat.h>
#include <libavcodec/bsf.h>

#include "demuxer_net.h"
#include "demuxer_timeline.h"

#define HLS_FORMAT "hls" /* the name of FFmpeg's demuxer for HLS */

/* A file on a disk (demuxer_file.c); all zero for none open */
struct file
{
	BPTR handle;      /* the open file */
	int64_t position; /* where the next read starts */
	int64_t size;     /* the file's bytes */
	BOOL wide;        /* its handler takes the 64-bit position packets */
	UBYTE *scratch;   /* memory for reading forward, made when first needed */
};

BOOL file_open(struct file *file, CONST_STRPTR name);
void file_close(struct file *file);
LONG file_read(struct file *file, APTR buffer, LONG length);
BOOL file_seek(struct file *file, int64_t position);
BOOL file_seekable(const struct file *file);

/*
 * What FFmpeg reads through one of its I/O contexts (demuxer_io.c): a file, a channel (a resource on the network), or a
 * text in memory.  The text is an HLS playlist that came from a file or a channel and was changed (demuxer_hls.c); that
 * file or channel stays in its field, and memory goes before it.
 */
struct io_input
{
	const AVClass *class;     /* FFmpeg's description of the two fields below, which its hls demuxer asks for by name */
	char *location;           /* the file's path, or the address the answer came from (from av_malloc()) */
	char *mime_type;          /* the answer's type, such as "video/mp4"; empty for a file (from av_malloc()) */
	struct DMXSource *source; /* the source it belongs to, which keeps its failures */
	struct net_channel *net;  /* the channel, NULL for a file */
	struct file file;         /* the file, when there is no channel */
	char *memory;             /* the text to read instead, NULL for none (from av_malloc()) */
	size_t memory_size;       /* the text's bytes */
	size_t memory_at;         /* how many of them were read */
};

LONG io_input_file(struct io_input *input, const char *path);
LONG io_input_channel(struct io_input *input, struct net_channel *net, const char *url);
void io_input_close(struct io_input *input);
LONG io_input_peek(struct io_input *input, char *buffer, ULONG length);
int64_t io_input_size(const struct io_input *input);
BOOL io_input_seekable(const struct io_input *input);
AVIOContext *io_make(struct io_input *input);
void io_free(AVIOContext **io);

/* What DMX_OpenTagList() was given */
struct source_options
{
	CONST_STRPTR file;          /* DMXA_FileName: the file, NULL for an address */
	CONST_STRPTR url;           /* DMXA_URL: the address, NULL for a file */
	struct net_options net;     /* how to reach the network */
	LONG *detail;               /* DMXA_DetailPtr: gets why, with each DMXERR_NETWORK; NULL for none */
	struct Hook *variant_hook;  /* DMXA_VariantHook: chooses one of an HLS film's variants; NULL for none */
	STRPTR *playlist_text;      /* DMXA_PlaylistText: gets the text of a playlist the address answers with; NULL for none */
};

/* A source: what DMX_OpenTagList() opened */
struct DMXSource
{
	/*
	 * For the calls that must not wait for FFmpeg.  Another task may make them while one reads.  The lock is held for
	 * moments only, and guards the title in info and the selection asked for.  The rest is made at the open and never
	 * changes after it, so it needs none.
	 */
	struct SignalSemaphore lock;
	struct DMXInfo info;         /* what DMX_GetInfo() answers */
	struct DMXStream *streams;   /* what DMX_GetStream() answers, info.Streams of them; they own their Extradata */
	struct DMXChapter *chapters; /* what DMX_GetChapter() answers, info.Chapters of them */
	ULONG selection_asked;       /* the streams DMX_SelectStreams() asked for, a bit each */
	BOOL selection_new;          /* the next read or move has to take them up */

	/* Where the film comes from */
	struct io_input input;       /* what FFmpeg reads: the film's file or channel, or an HLS playlist cut to one variant */
	struct net_session *session; /* the network process and its channels; NULL until something is opened by address,
	                                which a playlist that is a file can ask for too */
	ULONG break_signals;         /* the caller's signals that end a wait for the network */
	BOOL hls;                    /* the input is an HLS playlist */
	ULONG variants;              /* how many variants an HLS master playlist offered, 0 for a film without one */
	ULONG variant;               /* the number of the one that plays */

	ULONG radio_titles;          /* a radio's count of titles at the last packet read (net_title_at()) */

	/* The last failed read or open, of a file or on the network: FFmpeg has error numbers of its own, so a call that
	   failed looks here for why */
	LONG failure;                /* the DMXERR_*, 0 for none: it counts until bytes arrive again, a DMXERR_BREAK until
	                                DMX_Seek() */
	LONG failure_detail;         /* for DMXERR_NETWORK a DMXNE_* or the HTTP status, for DMXERR_FILE the IoErr() */
	LONG *detail;                /* where the caller wants that (DMXA_DetailPtr), NULL for nowhere */

	/* FFmpeg, and what is done to its packets.  Only under FFmpeg's lock, as the two groups above */
	AVIOContext *io;             /* FFmpeg's way to the input */
	AVFormatContext *format;     /* FFmpeg's demuxer */
	unsigned int streams_made;   /* how many streams the open found, each described and with an entry in filters and
	                                orders; FFmpeg may add more while it reads, and those are passed over */
	AVBSFContext **filters;      /* for each stream, the filter that gives its packets the form the decoders want
	                                (demuxer_packets.c), NULL for none */
	struct order **orders;       /* for each stream, what finds out when its pictures are shown (demuxer_order.c), NULL
	                                for none */
	ULONG selected;              /* the streams whose packets are read, a bit each */
	BOOL ended;                  /* FFmpeg gave its last packet; the orders may still hold some */
	VCTime start;                /* the film's first time as the file has it (film_start()): the times the caller gets count
	                                from it */
	ULONG key_wait;              /* while the video waits for its first key frame: how many more packets are dropped at
	                                most; 0 once it came (key_frame_awaited()) */
	struct timeline timeline;    /* keeps a live source's times running on where they jump */
};

/* demuxer_source.c: under FFmpeg's lock */
struct DMXSource *source_open(const struct source_options *options, LONG *error);
void source_close(struct DMXSource *source);
BOOL source_break_kept(const struct DMXSource *source);
int source_fail(struct DMXSource *source, LONG error, LONG detail);
LONG source_failure(const struct DMXSource *source, LONG usually);

/* demuxer_describe.c: the first three under FFmpeg's lock, the others, the calls that never wait, outside it */
LONG descriptions_make(struct DMXSource *source);
void descriptions_free(struct DMXSource *source);
BOOL title_follow(struct DMXSource *source, int64_t position);
LONG source_info(struct DMXSource *source, struct DMXInfo *info);
LONG source_stream(const struct DMXSource *source, ULONG index, struct DMXStream *stream);
LONG source_chapter(const struct DMXSource *source, ULONG index, struct DMXChapter *chapter);

/* demuxer_packets.c: under FFmpeg's lock, but for source_select(), which never waits */
LONG packets_prepare(struct DMXSource *source);
void packets_start(struct DMXSource *source);
void packets_free(struct DMXSource *source);
LONG source_read(struct DMXSource *source, struct DMXPacket *packet);
void source_release(struct DMXPacket *packet);
LONG source_select(struct DMXSource *source, ULONG mask);
void selection_take(struct DMXSource *source);
BOOL video_selected(const struct DMXSource *source);
LONG packet_next(struct DMXSource *source, AVPacket *packet);
void packets_restart(struct DMXSource *source);

/* demuxer_move.c: under FFmpeg's lock */
LONG source_seek(struct DMXSource *source, VCTime time, ULONG flags);

/* demuxer_url.c */
LONG url_open(struct net_channel **opened, struct net_session *session, CONST_STRPTR url, STRPTR *playlist_text,
              LONG *detail);

/* demuxer_hls.c: the choice of a variant, and FFmpeg's callbacks for the files its hls demuxer opens */
LONG hls_choose(struct DMXSource *source, struct Hook *hook);
int hls_file_open(AVFormatContext *format, AVIOContext **pb, const char *url, int flags, AVDictionary **options);
int hls_file_close(AVFormatContext *format, AVIOContext *pb);

/* demuxer_codecs.c */
ULONG codec_kind(enum AVMediaType type);
ULONG codec_number(const AVCodecParameters *parameters);
ULONG codec_tag(uint32_t tag);
ULONG codec_color_space(const AVCodecParameters *parameters);
ULONG codec_pcm_flags(enum AVCodecID id);
VCTime time_of(int64_t value, AVRational base);

/* demuxer_order.c: one MPEG video stream's pictures on their way, held until their times are settled */
struct order;
BOOL order_needed(const AVCodecParameters *parameters);
struct order *order_make(const AVCodecParameters *parameters);
void order_free(struct order **order);
void order_flush(struct order *order);
void order_put(struct order *order, AVPacket *packet);
void order_end(struct order *order);
AVPacket *order_take(struct order *order);

#endif /* DEMUXER_PRIVATE_H */
