/* SPDX-License-Identifier: MPL-2.0 */
/*
 * engine_stats_text.c - the statistics written as lines of text.
 *
 * There are two texts.  The panel is drawn into the picture, and one that is
 * too wide for it is not drawn at all, so its lines stay under 90 characters
 * (docs/architecture.md 11).  The ARexx command STATISTICS answers the same
 * lines with every detail, and further ones on the engine's inner workings:
 * @inside says which of the two is written.
 */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <proto/exec.h>

#include "engine_private.h"
#include "../film_time.h"

#define KILO 1000
#define BYTES_PER_KB 1024
#define MB_PER_HIGH_WORD 4096 /* megabytes a unit of a file size's upper 32 bits stands for */
#define BYTES_PER_MB_SHIFT 20
#define PANEL_HOST_MOST 60  /* characters of a server's name the panel's line has room for */
#define MICROSECONDS_PER_TENTH 100000
#define TENTHS_PER_SECOND 10

/* The text being written */
struct text
{
	char *chars; /* the buffer */
	ULONG room;  /* its bytes */
	ULONG used;  /* the characters in it */
};

static const char *const video_codec_names[] = {
    [VCC_H264]    = "H.264",
    [VCC_MJPEG]   = "MJPEG",
    [VCC_H265]    = "H.265",
    [VCC_MPEG1]   = "MPEG-1",
    [VCC_MPEG2]   = "MPEG-2",
    [VCC_MPEG4]   = "MPEG-4",
    [VCC_MSMPEG4] = "MS-MPEG4",
    [VCC_H263]    = "H.263",
    [VCC_Theora]  = "Theora",
};

/* What the decoder leaves out (skip.h's levels of decoding), for the pictures' line */
static const char *const skip_names[] = {
    [SKIP_DECODE_ALL]       = "",
    [SKIP_DECODE_REFERENCE] = "; skipping B-pictures",
    [SKIP_DECODE_KEYS]      = "; key frames only",
};

static const char *const audio_codec_names[] = {
    [ACC_AAC]       = "AAC",
    [ACC_AAC_LATM]  = "AAC (LATM)",
    [ACC_AC3]       = "AC-3",
    [ACC_EAC3]      = "E-AC-3",
    [ACC_DTS]       = "DTS",
    [ACC_MP3]       = "MP3",
    [ACC_MP2]       = "MP2",
    [ACC_Opus]      = "Opus",
    [ACC_Vorbis]    = "Vorbis",
    [ACC_FLAC]      = "FLAC",
    [ACC_TrueHD]    = "TrueHD",
    [ACC_PCM]       = "PCM",
    [ACC_ADPCM_IMA] = "IMA ADPCM",
    [ACC_ADPCM_MS]  = "MS ADPCM",
    [ACC_ALaw]      = "A-law",
    [ACC_MuLaw]     = "mu-law",
    [ACC_PCM_DVD]   = "DVD LPCM",
};

/* What the statistics say of a sound given up, by its enum audio_loss */
static const char *const audio_losses[] = {
    [AUDIO_REFUSED]  = "no decoder takes it",
    [AUDIO_FAILED]   = "its decoder failed",
    [AUDIO_RATELESS] = "its decoder gave no sample rate",
    [AUDIO_UNHEARD]  = "the AHI unit did not open",
};

static void text_add(struct text *text, const char *format, ...) __attribute__((format(printf, 2, 3)));

/**
 * text_add() - Add formatted text.
 * @text:   the text
 * @format: as printf()'s
 */
static void text_add(struct text *text, const char *format, ...)
{
	va_list list;
	va_start(list, format);
	int length = vsnprintf(text->chars + text->used, text->room - text->used, format, list);
	va_end(list);
	if (length > 0)
		text->used = text->used + (ULONG)length < text->room ? text->used + (ULONG)length : text->room - 1;
}

/**
 * text_add_time() - Add a time as film_time_text() writes it.
 * @text: the text
 * @time: the time, VC_TIME_UNKNOWN for one not known
 */
static void text_add_time(struct text *text, VCTime time)
{
	if (time == VC_TIME_UNKNOWN)
	{
		text_add(text, "?");
		return;
	}
	char written[FILM_TIME_SIZE];
	film_time_text(time, written, sizeof(written));
	text_add(text, "%s", written);
}

/**
 * text_add_seconds() - Add a length of time as seconds with their tenths.
 * @text: the text
 * @time: the time, not negative
 */
static void text_add_seconds(struct text *text, VCTime time)
{
	unsigned long tenths = time > 0 ? (unsigned long)(time / MICROSECONDS_PER_TENTH) : 0;
	text_add(text, "%lu.%lu s", tenths / TENTHS_PER_SECOND, tenths % TENTHS_PER_SECOND);
}

/**
 * name_of() - A codec's name.
 * @names: the names by codec
 * @count: how many
 * @codec: the codec
 *
 * Return: the name, "?" for a codec without one.
 */
static const char *name_of(const char *const *names, ULONG count, ULONG codec)
{
	return codec < count && names[codec] != NULL ? names[codec] : "?";
}

/**
 * video_codec_name() - A video codec's name, as the statistics and the failures say it.
 * @codec: VCC_*
 *
 * Return: the name, "?" for a codec without one.
 */
const char *video_codec_name(ULONG codec)
{
	return name_of(video_codec_names, ARRAY_COUNT(video_codec_names), codec);
}

/**
 * line_file() - The film: its container, its length, and its size unless the server does not say it.
 * @engine: the engine
 * @text:   the text
 */
static void line_file(struct engine *engine, struct text *text)
{
	const struct DMXInfo *info = &engine->file_info;
	text_add(text, "File: %s, ", info->Format);
	text_add_time(text, info->Duration);
	if (info->FileSizeHigh != 0 || info->FileSizeLow != 0)
		text_add(text, ", %lu MB", (unsigned long)info->FileSizeHigh * MB_PER_HIGH_WORD +
		                               ((unsigned long)info->FileSizeLow >> BYTES_PER_MB_SHIFT));
	text_add(text, "\n");
}

/**
 * line_video() - The video stream and the size its pictures are shown at.
 * @engine: the engine
 * @text:   the text
 */
static void line_video(struct engine *engine, struct text *text)
{
	const struct DMXStream *stream = &engine->video_stream;
	if (engine->video_decoder == NULL)
	{
		text_add(text, "Video: none\n");
		return;
	}
	text_add(text, "Video: %s %ldx%ld",
	         video_codec_name(stream->Codec),
	         (long)engine->video_shape.Crop.Width,
	         (long)engine->video_shape.Crop.Height);
	if (stream->FrameRate.Num > 0 && stream->FrameRate.Den > 0)
	{
		unsigned long long rate = (unsigned long long)stream->FrameRate.Num * KILO / (ULONG)stream->FrameRate.Den;
		text_add(text, ", %lu.%03lu pictures a second", (unsigned long)(rate / KILO), (unsigned long)(rate % KILO));
	}
	const struct VCRect *picture = &engine->statistics.picture_rect;
	if (picture->Width != 0)
		text_add(text, ", shown at %ldx%ld", (long)picture->Width, (long)picture->Height);
	text_add(text, "\n");
}

/**
 * sound_shape() - The sound's rate and channels.
 * @engine:   the engine
 * @rate:     gets the samples a second, 0 before any were decoded where the stream does not say
 * @channels: gets the channels, 0 likewise
 *
 * The rate is the decoder's, once it has made samples: the header of HE-AAC sound can say half of it.  The channels are
 * the stream's, as the decoder may have mixed them down to two; where it does not say (a DVD's LPCM says them in its
 * packets only, AAC in ADTS not for sure), they are the decoder's.
 */
static void sound_shape(const struct engine *engine, ULONG *rate, ULONG *channels)
{
	const struct DMXStream *stream = &engine->audio_stream;
	*rate = engine->pending_samples.SampleRate != 0 ? engine->pending_samples.SampleRate : stream->SampleRate;
	*channels = stream->Channels != 0 ? stream->Channels : engine->pending_samples.Channels;
}

/**
 * line_audio_lost() - The audio stream that is not played, and why.
 * @engine: the engine, the sound given up or never had
 * @text:   the text
 */
static void line_audio_lost(struct engine *engine, struct text *text)
{
	if (engine->audio_loss == AUDIO_KEPT || engine->audio_index == NO_STREAM)
	{
		text_add(text, "Audio: none\n");
		return;
	}
	text_add(text, "Audio: %s not played: %s (error %ld)\n",
	         name_of(audio_codec_names, ARRAY_COUNT(audio_codec_names), engine->audio_stream.Codec),
	         audio_losses[engine->audio_loss], (long)engine->audio_loss_code);
}

/**
 * line_audio() - The audio stream and where its sound goes.
 * @engine: the engine
 * @text:   the text
 *
 * "shared" is ahi.device's writes in place of the unit's own hardware: by
 * the user's choice, or because another program held the unit.
 */
static void line_audio(struct engine *engine, struct text *text)
{
	const struct DMXStream *stream = &engine->audio_stream;
	if (engine->audio_decoder == NULL)
	{
		line_audio_lost(engine, text);
		return;
	}
	ULONG rate;
	ULONG channels;
	sound_shape(engine, &rate, &channels);
	text_add(text, "Audio: %s %lu Hz, %lu channels, to AHI unit %lu as %s in %u bits%s\n",
	         name_of(audio_codec_names, ARRAY_COUNT(audio_codec_names), stream->Codec),
	         (unsigned long)rate,
	         (unsigned long)channels,
	         (unsigned long)engine->setup.audio_unit,
	         engine->audio_surround ? "7.1" : "stereo",
	         engine->audio_32bit ? 32u : 16u,
	         engine->audio_out != NULL && !audio_out_low_level(engine->audio_out) ? ", shared" : "");
}

/**
 * line_codecs() - The backends that decode, as the libraries chose them, and the converter behind the video's.
 * @engine: the engine
 * @text:   the text
 */
static void line_codecs(struct engine *engine, struct text *text)
{
	text_add(text, "Codecs:");
	if (engine->video_decoder != NULL)
	{
		text_add(text, " video %s", engine->video_backend);
		if (engine->video_converter[0] != 0 && !display_on_plane(engine->display))
			text_add(text, ", converted by %s", engine->video_converter);
	}
	if (engine->audio_decoder != NULL)
		text_add(text, "%s audio %s", engine->video_decoder != NULL ? ";" : "", engine->audio_backend);
	text_add(text, "\n");
}

/**
 * line_pictures() - The pictures: how many a second, the drops, how late they were shown, what the decoder leaves out.
 * @engine: the engine
 * @text:   the text
 * @inside: also the counts that explain the drops
 *
 * The rate and the lateness are the last second's, the counts the film's.  Those that explain the drops are left out
 * when they are 0: the dropped pictures that were decoded late (skip.h), the pictures whose time was corrected
 * (frame_retime()), and the jumps to a key frame.
 */
static void line_pictures(struct engine *engine, struct text *text, BOOL inside)
{
	const struct statistics *statistics = &engine->statistics;
	if (engine->video_decoder == NULL)
		return;
	text_add(text, "Pictures: %lu.%02lu a second, %lu dropped",
	         (unsigned long)statistics->last_rate / RATE_HUNDREDTHS,
	         (unsigned long)statistics->last_rate % RATE_HUNDREDTHS,
	         (unsigned long)engine->frames_dropped);
	if (inside && engine->frames_decoded_late != 0)
		text_add(text, " (%lu decoded late)", (unsigned long)engine->frames_decoded_late);
	if (inside && engine->frames_retimed != 0)
		text_add(text, ", %lu retimed", (unsigned long)engine->frames_retimed);
	text_add(text, "; %ld ms late, %ld at most%s",
	         (long)statistics->last_behind_mean,
	         (long)statistics->last_behind_most,
	         name_of(skip_names, ARRAY_COUNT(skip_names), (ULONG)engine->skip_applied));
	if (inside && engine->skip.jumps != 0)
		text_add(text, "; %lu jumps to a key frame", (unsigned long)engine->skip.jumps);
	text_add(text, "\n");
}

/**
 * line_bit_rate() - The last second's bit rate of each stream played, as read.
 * @engine: the engine
 * @text:   the text
 */
static void line_bit_rate(struct engine *engine, struct text *text)
{
	const struct statistics *statistics = &engine->statistics;
	BOOL has_video = engine->video_decoder != NULL;
	text_add(text, "Bit rate:");
	if (has_video)
		text_add(text, " video %lu kbit/s", (unsigned long)statistics->last_video_kbps);
	if (engine->audio_decoder != NULL)
		text_add(text, "%s audio %lu kbit/s", has_video ? "," : "", (unsigned long)statistics->last_audio_kbps);
	text_add(text, "\n");
}

/**
 * line_ahead() - How far the reading and the decoding are ahead of the clock: the film up to the last packet read, the
 * pictures waiting, the sound in the output's ring.
 * @engine: the engine
 * @text:   the text
 */
static void line_ahead(struct engine *engine, struct text *text)
{
	unsigned long ring = 0;
	if (engine->audio_out != NULL) /* it plays at the rate of the samples decoded, which can differ from the stream's */
		ring = (unsigned long)((unsigned long long)audio_out_queued(engine->audio_out) * MILLISECONDS_PER_SECOND /
		                       engine->pending_samples.SampleRate);
	struct read_ahead ahead;
	reader_ahead(engine, &ahead);
	text_add(text, "Read ahead: video ");
	text_add_seconds(text, ahead.video != VC_TIME_UNKNOWN ? ahead.video : 0);
	text_add(text, ", audio ");
	text_add_seconds(text, ahead.audio != VC_TIME_UNKNOWN ? ahead.audio : 0);
	text_add(text, "; decoded: %lu pictures, %lu ms of sound\n", (unsigned long)engine->ready_count, ring);
}

/**
 * line_network() - A film by URL: how far it is read ahead and how often it buffered; for an HLS film also which of
 * its variants plays (engine_variant.c).
 * @engine: the engine
 * @text:   the text
 */
static void line_network(struct engine *engine, struct text *text)
{
	const struct DMXInfo *info = &engine->file_info;
	if (!film_by_url(engine))
		return;
	text_add(text, "Network: read ahead %lu s, buffered %lu times%s%s\n",
	         (unsigned long)(engine->ahead_time / MICROSECONDS_PER_SECOND),
	         (unsigned long)engine->buffer_count,
	         engine->buffering ? ", buffering now" : "",
	         (info->Flags & DMXIF_Live) != 0 ? ", live" : "");
	if (info->Variants != 0)
		text_add(text, "HLS: variant %lu of %lu\n", (unsigned long)info->Variant + 1, (unsigned long)info->Variants);
}

/**
 * line_server() - A film by URL: the server that answered and how it was reached.
 * @engine: the engine
 * @text:   the text
 * @inside: also the server's IP address, the protocol and TLS's cipher.  The panel's line has the server's name, cut
 *          to fit, and only the version of TLS, or the protocol when nothing is encrypted
 */
static void line_server(struct engine *engine, struct text *text, BOOL inside)
{
	const struct DMXInfo *info = &engine->file_info;
	if (!film_by_url(engine) || info->Server[0] == 0)
		return; /* no server is known for a playlist on a disk that names addresses */
	BOOL encrypted = info->Encryption[0] != 0;
	int version_length = (int)strcspn(info->Encryption, " "); /* "TLSv1.3 TLS_AES_128_GCM_SHA256": the cipher after it */
	if (inside)
		text_add(text, "Server: %s (%s), %s%s%s\n", info->Server, info->Address, info->Protocol,
		         encrypted ? ", " : "", info->Encryption);
	else if (encrypted)
		text_add(text, "Server: %.*s, %.*s\n", PANEL_HOST_MOST, info->Server, version_length, info->Encryption);
	else
		text_add(text, "Server: %.*s, %s\n", PANEL_HOST_MOST, info->Server, info->Protocol);
}

/**
 * line_frame() - The frame the last picture was shown in, the picture's place in it, and a full screen's parts.
 * @engine: the engine
 * @text:   the text
 */
static void line_frame(struct engine *engine, struct text *text)
{
	const struct statistics *statistics = &engine->statistics;
	if (engine->video_decoder == NULL)
		return;
	text_add(text, "Frame: %lux%lu, the picture at %ld,%ld",
	         (unsigned long)statistics->frame_width,
	         (unsigned long)statistics->frame_height,
	         (long)statistics->picture_rect.X,
	         (long)statistics->picture_rect.Y);
	ULONG parts = display_parts(engine->display);
	if (parts != 0)
		text_add(text, ", a screen of %lu parts", (unsigned long)parts);
	if (display_on_plane(engine->display))
		text_add(text, ", on the overlay");
	text_add(text, "\n");
}

/**
 * line_queues() - The packets read ahead, counted.
 * @engine: the engine
 * @text:   the text
 */
static void line_queues(struct engine *engine, struct text *text)
{
	ObtainSemaphore(&engine->queue_lock); /* the reader adds to the queues meanwhile */
	text_add(text, "Queues: video %lu packets, %lu KB; audio %lu packets\n",
	         (unsigned long)engine->video_queue.count,
	         (unsigned long)engine->video_queue.bytes / BYTES_PER_KB,
	         (unsigned long)engine->audio_queue.count);
	ReleaseSemaphore(&engine->queue_lock);
}

/**
 * line_sound() - What the audio output has done: the chunks AHI played, and its restarts.
 * @engine: the engine
 * @text:   the text
 */
static void line_sound(struct engine *engine, struct text *text)
{
	if (engine->audio_out == NULL)
		return;
	ULONG chunks;
	ULONG restarts;
	ULONG step;
	audio_out_counts(engine->audio_out, &chunks, &restarts, &step);
	text_add(text, "Sound: %lu chunks played, started anew %lu times (step %lu)\n",
	         (unsigned long)chunks,
	         (unsigned long)restarts,
	         (unsigned long)step);
}

/**
 * line_clock() - The film's time and what the clock is doing.
 * @engine: the engine
 * @text:   the text
 */
static void line_clock(struct engine *engine, struct text *text)
{
	static const char *const states[] = {"no film", "paused", "playing", "ended"};
	VCTime now = clock_now(&engine->clock);
	text_add(text, "Clock: ");
	text_add_time(text, now);
	text_add(text, ".%03ld, %s, %s\n",
	         (long)(now / MICROSECONDS_PER_MILLISECOND % MILLISECONDS_PER_SECOND),
	         states[engine->state],
	         engine->clock.running ? "running" : engine->clock.waiting ? "waiting for the sound" : "stopped");
}

/**
 * line_seek() - The last move in the film: where to, and where the file's packets went on from.
 * @engine: the engine
 * @text:   the text
 */
static void line_seek(struct engine *engine, struct text *text)
{
	if (engine->statistics.seek_target == VC_TIME_UNKNOWN)
		return;
	ObtainSemaphore(&engine->queue_lock); /* the reader notes these two meanwhile */
	VCTime video = engine->reads.video.first;
	VCTime audio = engine->reads.audio.first;
	ReleaseSemaphore(&engine->queue_lock);
	text_add(text, "Last move: to ");
	text_add_time(text, engine->statistics.seek_target);
	text_add(text, ", video from ");
	text_add_time(text, video);
	text_add(text, ", audio from ");
	text_add_time(text, audio);
	text_add(text, "\n");
}

/**
 * line_state() - Where the engine's parts stand, for finding out why a film does not move.
 * @engine: the engine
 * @text:   the text
 */
static void line_state(struct engine *engine, struct text *text)
{
	text_add(text, "State: file %s; ", engine->file_end ? "read to its end" : "being read");
	text_add(text, "video %lu packets to fill, %s%s%s%s; ",
	         (unsigned long)engine->free_packet_count,
	         display_busy(engine->display) ? "display busy" : "display free",
	         engine->first_shown ? "" : ", no picture yet",
	         engine->video_end_sent ? ", end sent" : "",
	         engine->video_done ? ", done" : "");
	text_add(text, "audio %s%s%s\n",
	         engine->pending_held ? "samples pending" : "nothing pending",
	         engine->audio_end_sent ? ", end sent" : "",
	         engine->audio_done ? ", done" : "");
}

/**
 * stats_write() - Write the statistics as lines of text.
 * @engine: the engine
 * @to:     gets the text, lines separated by newlines; empty without an open film
 * @room:   its bytes
 * @inside: for ARexx's STATISTICS: every detail, and the lines on the engine's inner workings; else the panel's text
 *
 * The panel's lines say what is played, by what, and whether it keeps up;
 * the others are for looking into a film that does not play as it should.
 */
void stats_write(struct engine *engine, char *to, ULONG room, BOOL inside)
{
	struct text text = {.chars = to, .room = room};
	to[0] = 0;
	if (!film_is_open(engine))
		return;
	line_file(engine, &text);
	line_video(engine, &text);
	line_audio(engine, &text);
	line_codecs(engine, &text);
	line_pictures(engine, &text, inside);
	line_bit_rate(engine, &text);
	line_ahead(engine, &text);
	line_network(engine, &text);
	line_server(engine, &text, inside);
	if (!inside)
		return;
	line_frame(engine, &text);
	line_queues(engine, &text);
	line_sound(engine, &text);
	line_clock(engine, &text);
	line_seek(engine, &text);
	line_state(engine, &text);
}
