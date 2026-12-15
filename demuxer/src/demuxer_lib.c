/* SPDX-License-Identifier: LGPL-2.1-or-later */
/*
 * demuxer_lib.c - demuxer.library itself: its name, its function table and the calls' entry points.
 *
 * libnix's library start-up supplies the resident tag and the standard vectors;
 * ffmpeg/amiga_library.c brings libnix up and lets one caller into FFmpeg at a time.  Each entry
 * point checks its arguments and calls the source_*() function that does the work (demuxer_private.h).
 *
 * A call that uses FFmpeg is between FFMPEG_ENTER(), which waits until no other caller is in it, and
 * ffmpeg_leave().  If FFmpeg calls exit() or abort(), FFMPEG_ENTER() returns a second time, with
 * FALSE, and the call fails with DMXERR_INTERNAL.  DMX_GetInfo(), DMX_GetStream(), DMX_GetChapter()
 * and DMX_SelectStreams() do not use FFmpeg, so that they never wait for a read that waits for the
 * network (demuxer_private.h).
 */
#include <exec/libraries.h>
#include <dos/dos.h>
#include <utility/tagitem.h>
#include <proto/utility.h>

#include <amiga_library.h>

#include "demuxer_private.h"

/* What libnix's library start-up asks for */
const char LibName[] = "demuxer.library";
const char LibIdString[] = "demuxer.library " KINORA_VERSION_TEXT " " KINORA_DATE;
const UWORD LibVersion = KINORA_VERSION;
const UWORD LibRevision = KINORA_REVISION;

/* The version cookie the Version command finds */
static const char version_cookie[] __attribute__((used)) = "$VER: demuxer.library " KINORA_VERSION_TEXT " " KINORA_DATE;

struct DMXSource *DMX_OpenTagList(struct TagItem *tags asm("a0"));
VOID DMX_Close(struct DMXSource *source asm("a0"));
LONG DMX_GetInfo(struct DMXSource *source asm("a0"), struct DMXInfo *info asm("a1"));
LONG DMX_GetStream(struct DMXSource *source asm("a0"), ULONG index asm("d0"), struct DMXStream *stream asm("a1"));
LONG DMX_SelectStreams(struct DMXSource *source asm("a0"), ULONG mask asm("d0"));
LONG DMX_ReadPacket(struct DMXSource *source asm("a0"), struct DMXPacket *packet asm("a1"));
VOID DMX_ReleasePacket(struct DMXSource *source asm("a0"), struct DMXPacket *packet asm("a1"));
LONG DMX_Seek(struct DMXSource *source asm("a0"), const VCTime *time asm("a1"), ULONG flags asm("d0"));
LONG DMX_GetChapter(struct DMXSource *source asm("a0"), ULONG index asm("d0"), struct DMXChapter *chapter asm("a1"));

/* The library's functions as sfd/demuxer_lib.sfd has them, after the standard vectors, which libnix's start-up lists */
__attribute__((section(".list___FuncTable__"), used)) APTR demuxer_functions[] = {
    (APTR)DMX_OpenTagList, (APTR)DMX_Close,         (APTR)DMX_GetInfo, (APTR)DMX_GetStream,  (APTR)DMX_SelectStreams,
    (APTR)DMX_ReadPacket,  (APTR)DMX_ReleasePacket, (APTR)DMX_Seek,
    (APTR)DMX_GetChapter, KINORA_PGO_DUMP_ENTRY (APTR)-1,
};

/**
 * library_open() - The library's own init, libnix up.
 *
 * Return: TRUE.
 */
BOOL library_open(void)
{
	av_log_set_level(AV_LOG_QUIET); /* a library has nowhere to print */
	net_library_open();
	return TRUE;
}

/**
 * library_close() - The library's own cleanup, before libnix goes down.
 */
void library_close(void)
{
}

/**
 * has_room() - Whether a caller's structure is large enough to answer into.
 * @structure: the structure, starting with its Size word; NULL for none given
 *
 * Return: TRUE when it holds more than the Size word.
 */
static BOOL has_room(CONST_APTR structure)
{
	return structure != NULL && *(const ULONG *)structure > sizeof(ULONG);
}

/**
 * options_take() - What DMX_OpenTagList()'s tags ask for.
 * @options: filled in
 * @tags:    the tags
 *
 * Return: TRUE with a file or a URL named, not both.
 */
static BOOL options_take(struct source_options *options, struct TagItem *tags)
{
	options->file = (CONST_STRPTR)GetTagData(DMXA_FileName, 0, tags);
	options->url = (CONST_STRPTR)GetTagData(DMXA_URL, 0, tags);
	options->net.user_agent = (CONST_STRPTR)GetTagData(DMXA_UserAgent, 0, tags);
	options->net.break_signals = GetTagData(DMXA_BreakSignals, SIGBREAKF_CTRL_C, tags);
	options->net.trust_all = GetTagData(DMXA_TrustAll, FALSE, tags) != 0;
	options->detail = (LONG *)GetTagData(DMXA_DetailPtr, 0, tags);
	options->variant_hook = (struct Hook *)GetTagData(DMXA_VariantHook, 0, tags);
	options->playlist_text = (STRPTR *)GetTagData(DMXA_PlaylistText, 0, tags);
	if (options->playlist_text != NULL)
		*options->playlist_text = NULL;
	return (options->file != NULL) != (options->url != NULL);
}

/**
 * DMX_OpenTagList() - Open a film or a radio, by its file's name or its address.
 * @tags: DMXA_FileName or DMXA_URL, and any other DMXA_* (A0)
 *
 * Return: the source, NULL when it does not open or is no container the library reads.
 */
struct DMXSource *DMX_OpenTagList(struct TagItem *tags asm("a0"))
{
	struct source_options options;
	BOOL named = options_take(&options, tags);
	LONG *error_out = (LONG *)GetTagData(DMXA_ErrorPtr, 0, tags);
	volatile LONG error = named ? DMXERR_INTERNAL : DMXERR_BADPARAM; /* set after setjmp(), read after a longjmp() */
	struct DMXSource *volatile source = NULL;

	if (named)
	{
		if (FFMPEG_ENTER())
		{
			LONG reason = 0;
			source = source_open(&options, &reason);
			error = reason;
		}
		ffmpeg_leave();
	}
	if (error_out != NULL)
		*error_out = source != NULL ? 0 : error;
	return source;
}

/**
 * DMX_Close() - Close a source.
 * @source: the source; NULL does nothing (A0)
 *
 * Packets still out are the caller's to release first.
 */
VOID DMX_Close(struct DMXSource *source asm("a0"))
{
	if (source == NULL)
		return;
	if (FFMPEG_ENTER())
		source_close(source);
	ffmpeg_leave();
}

/**
 * DMX_GetInfo() - Describe the file as a whole, as the open found it; never waits.
 * @source: the source (A0)
 * @info:   filled in, as far as its Size reaches (A1)
 *
 * Return: 0 or DMXERR_BADPARAM.
 */
LONG DMX_GetInfo(struct DMXSource *source asm("a0"), struct DMXInfo *info asm("a1"))
{
	if (source == NULL || !has_room(info))
		return DMXERR_BADPARAM;
	return source_info(source, info);
}

/**
 * DMX_GetStream() - Describe one stream, as the open found it; never waits.
 * @source: the source (A0)
 * @index:  the stream's number, below DMXInfo.Streams (D0)
 * @stream: filled in, as far as its Size reaches (A1)
 *
 * Return: 0 or DMXERR_BADPARAM.
 */
LONG DMX_GetStream(struct DMXSource *source asm("a0"), ULONG index asm("d0"), struct DMXStream *stream asm("a1"))
{
	if (source == NULL || !has_room(stream))
		return DMXERR_BADPARAM;
	return source_stream(source, index, stream);
}

/**
 * DMX_SelectStreams() - Choose the streams whose packets DMX_ReadPacket() gives, from the next read or move on;
 * never waits.
 * @source: the source (A0)
 * @mask:   a bit a stream, bit 0 the first; a new source gives every video, audio and subtitle stream (D0)
 *
 * Return: 0 or DMXERR_BADPARAM.
 */
LONG DMX_SelectStreams(struct DMXSource *source asm("a0"), ULONG mask asm("d0"))
{
	if (source == NULL)
		return DMXERR_BADPARAM;
	return source_select(source, mask);
}

/**
 * DMX_ReadPacket() - Read the next packet of the selected streams, in file order.
 * @source: the source (A0)
 * @packet: filled in; its Data is the library's until DMX_ReleasePacket() (A1)
 *
 * Return: 0, DMXERR_END at the film's end, DMXERR_FORMAT, DMXERR_FILE, DMXERR_NOMEM, DMXERR_BADPARAM or DMXERR_INTERNAL;
 * from the network also DMXERR_BREAK or DMXERR_NETWORK.
 */
LONG DMX_ReadPacket(struct DMXSource *source asm("a0"), struct DMXPacket *packet asm("a1"))
{
	if (source == NULL || packet == NULL || packet->Size < sizeof(*packet))
		return DMXERR_BADPARAM;
	volatile LONG error = DMXERR_INTERNAL; /* set after setjmp(), read after a longjmp() */
	if (FFMPEG_ENTER())
		error = source_read(source, packet);
	ffmpeg_leave();
	return error;
}

/**
 * DMX_ReleasePacket() - Give a packet's memory back.
 * @source: the source it came from (A0)
 * @packet: the packet as DMX_ReadPacket() filled it; one released already is left alone (A1)
 */
VOID DMX_ReleasePacket(struct DMXSource *source asm("a0"), struct DMXPacket *packet asm("a1"))
{
	if (source == NULL || packet == NULL || packet->Size < sizeof(*packet) || packet->Private == NULL)
		return;
	if (FFMPEG_ENTER())
		source_release(packet);
	ffmpeg_leave();
}

/**
 * DMX_Seek() - Move to a key frame near a time.
 * @source: the source (A0)
 * @time:   the time (A1)
 * @flags:  DMXSEEK_Before or DMXSEEK_After (D0)
 *
 * The next packet's time says where the source went.  Packets read before
 * stay good until released.
 *
 * Return: 0, DMXERR_SEEK when the file or its handler cannot go there, DMXERR_FILE, DMXERR_BADPARAM or DMXERR_INTERNAL;
 * from the network also DMXERR_BREAK, DMXERR_NETWORK or DMXERR_NOMEM.
 */
LONG DMX_Seek(struct DMXSource *source asm("a0"), const VCTime *time asm("a1"), ULONG flags asm("d0"))
{
	if (source == NULL || time == NULL || flags > DMXSEEK_After)
		return DMXERR_BADPARAM;
	volatile LONG error = DMXERR_INTERNAL; /* set after setjmp(), read after a longjmp() */
	if (FFMPEG_ENTER())
		error = source_seek(source, *time, flags);
	ffmpeg_leave();
	return error;
}

/**
 * DMX_GetChapter() - Describe one chapter, as the open found it; never waits.
 * @source:  the source (A0)
 * @index:   the chapter's number, below DMXInfo.Chapters (D0)
 * @chapter: filled in, as far as its Size reaches (A1)
 *
 * Return: 0 or DMXERR_BADPARAM.
 */
LONG DMX_GetChapter(struct DMXSource *source asm("a0"), ULONG index asm("d0"), struct DMXChapter *chapter asm("a1"))
{
	if (source == NULL || !has_room(chapter))
		return DMXERR_BADPARAM;
	return source_chapter(source, index, chapter);
}
