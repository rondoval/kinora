/* SPDX-License-Identifier: MPL-2.0 */
/*
 * filminfo_file.c - FilmInfo film: the container as demuxer.library reads it, its streams and
 * chapters, and its packets listed or counted.
 */
#include <stdio.h>
#include <dos/dos.h>
#include <proto/exec.h>
#include <proto/demuxer.h>

#include "filminfo.h"

#define STREAMS_COUNTED 32       /* the streams ALL and READ count the packets of: those from 0 to 31 */
#define PACKETS_ALL 0xFFFFFFFFUL /* ALL: more packets than any film has */

static const char *const kind_names[] = {"?", "video", "audio", "subtitle", "other"};

/**
 * show_streams() - Print the file's streams.
 * @source: the source
 * @count:  how many it has
 */
static void show_streams(struct DMXSource *source, ULONG count)
{
	for (ULONG i = 0; i < count; i++)
	{
		struct DMXStream stream = {.Size = sizeof(stream)};
		if (DMX_GetStream(source, i, &stream) != 0)
			continue;
		const char *kind = kind_names[stream.Kind < sizeof(kind_names) / sizeof(kind_names[0]) ? stream.Kind : 0];
		printf("stream %lu: %s codec=%lu tag=%08lx flags=%lx language=%s extradata=%lu duration_ms=%ld", (unsigned long)i, kind,
		       (unsigned long)stream.Codec, (unsigned long)stream.Tag, (unsigned long)stream.Flags, stream.Language,
		       (unsigned long)stream.ExtradataSize, milliseconds(stream.Duration));
		if (stream.Kind == DMXK_Video)
			printf(" %lux%lu par=%ld/%ld rate=%ld/%ld colorspace=%lu", (unsigned long)stream.Width, (unsigned long)stream.Height,
			       (long)stream.Par.Num, (long)stream.Par.Den, (long)stream.FrameRate.Num, (long)stream.FrameRate.Den,
			       (unsigned long)stream.ColorSpace);
		if (stream.Kind == DMXK_Audio)
			printf(" rate=%lu channels=%lu bits=%lu pcm=%lx align=%lu", (unsigned long)stream.SampleRate,
			       (unsigned long)stream.Channels, (unsigned long)stream.Bits, (unsigned long)stream.PcmFlags,
			       (unsigned long)stream.BlockAlign);
		printf(" title=%s\n", stream.Title);
	}
}

/**
 * show_chapters() - Print the file's chapters.
 * @source: the source
 * @count:  how many it has
 */
static void show_chapters(struct DMXSource *source, ULONG count)
{
	for (ULONG i = 0; i < count; i++)
	{
		struct DMXChapter chapter = {.Size = sizeof(chapter)};
		if (DMX_GetChapter(source, i, &chapter) == 0)
			printf("chapter %lu: start_ms=%ld end_ms=%ld title=%s\n", (unsigned long)i, milliseconds(chapter.Start),
			       milliseconds(chapter.End), chapter.Title);
	}
}

/**
 * show_film() - Print what is known of the film as a whole.
 * @info: the film's, as DMX_GetInfo() fills it
 */
static void show_film(const struct DMXInfo *info)
{
	printf("format=%s streams=%lu chapters=%lu duration_ms=%ld size=%08lx:%08lx seekable=%d network=%d live=%d\n",
	       info->Format, (unsigned long)info->Streams, (unsigned long)info->Chapters, milliseconds(info->Duration),
	       (unsigned long)info->FileSizeHigh, (unsigned long)info->FileSizeLow, info->Seekable != 0,
	       (info->Flags & DMXIF_Network) != 0, (info->Flags & DMXIF_Live) != 0);
	printf("name: %s\ntitle: %s\n", info->Name, info->Title);
	if (info->Variants != 0)
		printf("variant played: %lu of %lu\n", (unsigned long)info->Variant, (unsigned long)info->Variants);
	if ((info->Flags & DMXIF_Network) != 0)
		printf("server: %s\naddress: %s\nprotocol: %s\nencryption: %s\n", info->Server, info->Address, info->Protocol,
		       info->Encryption);
}

/* Reading the film's packets: how far, and what came */
struct reading
{
	ULONG listed;                     /* PACKETS: print this many, the first ones */
	ULONG most;                       /* end after this many */
	ULONG packets;                    /* read so far */
	ULONG of_stream[STREAMS_COUNTED]; /* each stream's */
	ULONG titles;                     /* those that came with a new title (DMXPF_InfoChanged) */
};

/**
 * take_packet() - Count a packet, and print it if it is one to list, and the title if it comes with a new one.
 * @source:  the source
 * @packet:  the packet
 * @reading: the counts
 */
static void take_packet(struct DMXSource *source, const struct DMXPacket *packet, struct reading *reading)
{
	ULONG number = reading->packets++;
	if (packet->Stream < STREAMS_COUNTED)
		reading->of_stream[packet->Stream]++;
	if (number < reading->listed)
		printf("packet %lu: stream=%lu bytes=%lu pts_ms=%ld dts_ms=%ld flags=%lx\n", (unsigned long)number,
		       (unsigned long)packet->Stream, (unsigned long)packet->Length, milliseconds(packet->Pts),
		       milliseconds(packet->Dts), (unsigned long)packet->Flags);
	if ((packet->Flags & DMXPF_InfoChanged) != 0)
	{
		struct DMXInfo info = {.Size = sizeof(info)};
		DMX_GetInfo(source, &info);
		printf("title %lu at packet %lu: %s\n", (unsigned long)info.TitleCount, (unsigned long)number, info.Title);
		reading->titles++;
	}
}

/**
 * read_packets() - Read packets, as many as asked for.
 * @source:  the source
 * @reading: how many; gets the counts
 *
 * Return: 0 when as many were read; DMXERR_END for the film's end, DMXERR_BREAK for Ctrl-C, or what else ended it.
 */
static LONG read_packets(struct DMXSource *source, struct reading *reading)
{
	while (reading->packets < reading->most)
	{
		if ((SetSignal(0, 0) & SIGBREAKF_CTRL_C) != 0)
			return DMXERR_BREAK;
		struct DMXPacket packet = {.Size = sizeof(packet)};
		LONG error = DMX_ReadPacket(source, &packet);
		if (error != 0)
			return error;
		take_packet(source, &packet, reading);
		DMX_ReleasePacket(source, &packet);
	}
	return 0;
}

/**
 * show_packets() - Read the packets the arguments ask for, and print what came.
 * @source: the source
 * @args:   the template's: PACKETS, READ, ALL
 *
 * Return: how read_packets() ended.
 */
static LONG show_packets(struct DMXSource *source, const LONG *args)
{
	ULONG listed = number_of(args, ARG_PACKETS), counted = args[ARG_ALL] != 0 ? PACKETS_ALL : number_of(args, ARG_READ);
	struct reading reading = {.listed = listed, .most = counted > listed ? counted : listed};
	LONG error = read_packets(source, &reading);
	for (ULONG i = 0; i < STREAMS_COUNTED; i++)
		if (counted != 0 && reading.of_stream[i] != 0)
			printf("packets %lu = %lu\n", (unsigned long)i, (unsigned long)reading.of_stream[i]);
	printf("read=%ld titles=%lu\n", (long)error, (unsigned long)reading.titles);
	return error;
}

/**
 * file_show() - Print the container, its streams and chapters, and the packets the arguments ask for.
 * @source: the source
 * @args:   the template's: SEEK, PACKETS, READ, ALL
 *
 * Return: RETURN_OK, or RETURN_FAIL when a call fails or Ctrl-C ended the reading.
 */
int file_show(struct DMXSource *source, const LONG *args)
{
	struct DMXInfo info = {.Size = sizeof(info)};
	DMX_GetInfo(source, &info);
	show_film(&info);
	show_streams(source, info.Streams);
	show_chapters(source, info.Chapters);
	if (args[ARG_SEEK] != 0)
	{
		VCTime time = (VCTime)number_of(args, ARG_SEEK) * MICROSECONDS_PER_MILLISECOND;
		LONG error = DMX_Seek(source, &time, DMXSEEK_Before);
		printf("seek=%ld\n", (long)error);
		if (error != 0)
			return RETURN_FAIL;
	}
	return read_ended_well(show_packets(source, args)) ? RETURN_OK : RETURN_FAIL;
}
