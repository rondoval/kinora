/* SPDX-License-Identifier: MPL-2.0 */
/*
 * engine_audio.c - the engine's audio decoder: the queue's packets go in,
 * samples come out and go into the sound output's ring.
 *
 * The output is opened at the first decoded samples, since only they say the
 * true rate (an AAC stream may play at twice the rate its container names).
 * For a unit whose mode is stereo the decoder mixes down to two channels;
 * for one whose mode is 7.1 it gives the stream's channels and they are
 * placed in AHI's order here.  Samples are 32-bit where ahi.device takes
 * them (version 6 on), else 16-bit, and 7.1, which only has a 32-bit sample
 * type, comes with them.  A failure of the sound drops the audio and leaves
 * the film playing.
 *
 * After the open and every move the sound starts with the picture: its
 * packets wait until the file's first video packet is read, and those that
 * end before that picture's time are passed over.  A move in a transport or
 * programme stream lands between key frames, and its video goes on from the
 * next one, up to a group of pictures after the sound.
 *
 * A film's sound can start later than its pictures, stop for a while, or
 * never come.  The film plays on in silence then, and the sound waits until
 * the film gets to it (sound_early(), sound_missing()).
 */
#include <proto/exec.h>
#include <proto/demuxer.h>
#include <proto/audiocodec.h>

#include "engine_private.h"

#define PIECE_FRAMES 256u /* sample frames converted on the stack at a time */
#define PICTURE_WAIT_MOST 12000000 /* microseconds of sound read that wait for the first picture at most: after a move a
                                      transport stream's is at the next key frame, and the film may have no pictures */
#define SOUND_WAIT_MOST 3000000 /* and of pictures read that wait for sound: the film may have none there */
#define SOUND_EARLY_MOST 200000 /* microseconds: sound further ahead of the film than this has nothing before it, and waits */
#define SOUND_LEAD 60000        /* and goes to the output this long before its time: AHI plays what it holds first */

/**
 * audio_open() - Open the decoder for the file's audio stream.
 * @engine: the engine, the file open
 *
 * A stream no decoder takes is left out: the film plays silent, and the
 * statistics say why.
 */
void audio_open(struct engine *engine)
{
	const struct DMXStream *stream = &engine->audio_stream;
	engine->audio_loss = AUDIO_KEPT;
	engine->audio_loss_code = 0;
	if (engine->audio_index == NO_STREAM)
		return;
	struct audio_abilities abilities;
	audio_out_abilities(engine->setup.audio_unit, &abilities);
	engine->audio_32bit = abilities.wide;
	engine->audio_surround = abilities.surround;
	audio_out_placement(0, &engine->placement);
	engine->sound_waits = engine->video_decoder != NULL;
	engine->audio_decoder = AC_OpenSessionTags(ACA_Codec, stream->Codec,
	                                           ACA_Extradata, (ULONG)stream->Extradata,
	                                           ACA_ExtradataSize, stream->ExtradataSize,
	                                           ACA_SampleRate, stream->SampleRate,
	                                           ACA_Channels, stream->Channels,
	                                           ACA_Bits, stream->Bits,
	                                           ACA_PcmFlags, stream->PcmFlags,
	                                           ACA_OutputFormat, engine->audio_32bit ? ACF_S32 : ACF_S16,
	                                           ACA_OutputChannels, engine->audio_surround ? 0 : AUDIO_STEREO_CHANNELS,
	                                           ACA_BlockAlign, stream->BlockAlign,
	                                           ACA_BackendName, (ULONG)engine->audio_backend,
	                                           ACA_ErrorPtr, (ULONG)&engine->audio_loss_code,
	                                           TAG_DONE);
	if (engine->audio_decoder == NULL)
		engine->audio_loss = AUDIO_REFUSED;
}

/**
 * audio_close() - Close the decoder and the sound output.
 * @engine: the engine; without them nothing happens
 */
void audio_close(struct engine *engine)
{
	audio_out_close(engine->audio_out);
	engine->audio_out = NULL;
	if (engine->audio_decoder != NULL)
		AC_CloseSession(engine->audio_decoder);
	engine->audio_decoder = NULL;
	engine->pending_held = FALSE;
	engine->sound_later = FALSE;
	engine->audio_end_sent = FALSE;
	engine->audio_done = FALSE;
}

/**
 * audio_drop() - Give the sound up and let the film play without it.
 * @engine: the engine
 * @loss:   why
 * @code:   the library's word on it
 *
 * The packets read ahead for it are released, and a clock that waited for
 * the sound starts by itself.
 */
static void audio_drop(struct engine *engine, enum audio_loss loss, LONG code)
{
	audio_close(engine);
	engine->audio_loss = loss;
	engine->audio_loss_code = code;
	reader_drop(engine, &engine->audio_queue);
	film_clock_start(engine);
}

/**
 * output_open() - Open the sound output for the first decoded samples.
 * @engine: the engine
 * @frame:  the samples
 * @error:  gets the reason of a refusal: a dos.library or ahi.device error code
 *
 * Return: TRUE with the output open, FALSE when ahi.device refused.
 */
static BOOL output_open(struct engine *engine, const struct ACFrame *frame, LONG *error)
{
	struct audio_setup setup = {
	    .unit = engine->setup.audio_unit,
	    .shared = engine->setup.audio_shared,
	    .rate = frame->SampleRate,
	    .channels = engine->audio_surround ? AUDIO_SURROUND_CHANNELS : AUDIO_STEREO_CHANNELS,
	    .wide = engine->audio_32bit,
	    .delay = engine->audio_delay,
	    .clock = &engine->clock,
	    .listener = FindTask(NULL),
	    .signal = 1UL << engine->audio_signal,
	};
	engine->audio_out = audio_out_open(&setup, error);
	if (engine->audio_out == NULL)
		return FALSE;
	audio_out_volume(engine->audio_out, engine->volume);
	/* one that buffers starts its sound once it has (film_clock_start()) */
	audio_out_run(engine->audio_out, engine->state == ENGINE_PLAYING && !engine->buffering);
	return TRUE;
}

/**
 * mono_spread() - Put one channel's samples on both sides of stereo sample frames.
 * @samples: the channel's samples, LONG when @wide, else WORD
 * @frames:  how many
 * @wide:    32-bit samples
 * @stereo:  gets @frames stereo sample frames of the same width
 */
static void mono_spread(CONST_APTR samples, ULONG frames, BOOL wide, APTR stereo)
{
	if (wide)
	{
		const LONG *from = samples;
		LONG *to = stereo;
		for (ULONG frame = 0; frame < frames; frame++)
			to[frame * AUDIO_STEREO_CHANNELS] = to[frame * AUDIO_STEREO_CHANNELS + 1] = from[frame];
		return;
	}
	const WORD *from = samples;
	WORD *to = stereo;
	for (ULONG frame = 0; frame < frames; frame++)
		to[frame * AUDIO_STEREO_CHANNELS] = to[frame * AUDIO_STEREO_CHANNELS + 1] = from[frame];
}

/**
 * piece_convert() - Make the next sample frames of the pending samples what the output takes.
 * @engine: the engine
 * @frames: how many, PIECE_FRAMES at most
 * @piece:  room for them in the output's shape
 *
 * Return: the sample frames to write: @piece, or the decoder's own memory where they are right as they are.
 */
static CONST_APTR piece_convert(struct engine *engine, ULONG frames, LONG *piece)
{
	const struct ACFrame *from = &engine->pending_samples;
	if (engine->audio_surround)
	{
		if (engine->placement.layout != from->Layout)
			audio_out_placement(from->Layout, &engine->placement);
		audio_out_place((const LONG *)from->Data + engine->pending_written * from->Channels, frames, &engine->placement, piece);
		return piece;
	}
	ULONG sample_bytes = engine->audio_32bit ? sizeof(LONG) : sizeof(WORD);
	const UBYTE *samples = (const UBYTE *)from->Data + engine->pending_written * from->Channels * sample_bytes;
	if (from->Channels == AUDIO_STEREO_CHANNELS)
		return samples;
	mono_spread(samples, frames, engine->audio_32bit, piece); /* one channel: the same on both sides */
	return piece;
}

/**
 * picture_awaited() - Whether the sound waits for the first picture after a move: the decoder is still on its way from
 * the key frame to the time asked for, passing pictures over (film_seek()).
 * @engine: the engine, a decoder for the pictures
 *
 * Sound played meanwhile would run ahead of a picture that stands still.  A film whose pictures do not come is let go
 * on, as in sound_before_picture().
 *
 * Return: TRUE while it waits.
 */
static BOOL picture_awaited(struct engine *engine)
{
	if (engine->first_shown || engine->move_target == VC_TIME_UNKNOWN)
		return FALSE;
	ObtainSemaphore(&engine->queue_lock);
	BOOL waited_enough = engine->file_end || queue_duration(&engine->audio_queue) > PICTURE_WAIT_MOST;
	ReleaseSemaphore(&engine->queue_lock);
	return !waited_enough;
}

/**
 * sound_early() - Whether the pending samples have to wait, as their time is ahead of the film.
 * @engine: the engine, samples pending, none of them written yet
 *
 * What is written to the output is played at once, and the clock follows the sound: written too early, it would take
 * the film along, and the pictures up to there would be dropped.  Without pictures nothing is lost, and the sound goes
 * straight on.  After a move the sound waits for the first picture, too (picture_awaited()).
 *
 * Return: TRUE while they have to wait.
 */
static BOOL sound_early(struct engine *engine)
{
	const struct ACFrame *from = &engine->pending_samples;
	BOOL pictures = engine->video_decoder != NULL && !engine->video_done;
	BOOL waited = engine->sound_later;
	engine->sound_later = FALSE;
	if (!pictures || from->Pts == VC_TIME_UNKNOWN)
		return FALSE;
	VCTime before_it = (VCTime)audio_out_queued(engine->audio_out) * MICROSECONDS_PER_SECOND / from->SampleRate;
	VCTime ahead = from->Pts + engine->audio_delay - before_it - clock_now(&engine->clock);
	engine->sound_later = picture_awaited(engine) || ahead > (waited ? SOUND_LEAD : SOUND_EARLY_MOST);
	if (engine->sound_later && !waited)
		film_clock_start(engine); /* it may be waiting for this sound */
	return engine->sound_later;
}

/**
 * pending_write() - Move the pending samples into the output's ring, as far as it has room.
 * @engine: the engine, samples pending
 *
 * Return: TRUE when all are in, FALSE when the ring is full.
 */
static BOOL pending_write(struct engine *engine)
{
	const struct ACFrame *from = &engine->pending_samples;
	if (engine->pending_written == 0 && sound_early(engine))
		return FALSE;
	while (engine->pending_written < from->Samples)
	{
		LONG piece[PIECE_FRAMES * AUDIO_SURROUND_CHANNELS];
		ULONG frames = from->Samples - engine->pending_written;
		if (frames > PIECE_FRAMES)
			frames = PIECE_FRAMES;
		ULONG room = audio_out_room(engine->audio_out);
		if (frames > room)
			frames = room;
		if (frames == 0)
			return FALSE;
		VCTime time = from->Pts;
		if (time != VC_TIME_UNKNOWN)
			time += (VCTime)engine->pending_written * MICROSECONDS_PER_SECOND / from->SampleRate;
		audio_out_write(engine->audio_out, piece_convert(engine, frames, piece), frames, time);
		engine->pending_written += frames;
	}
	engine->pending_held = FALSE;
	return TRUE;
}

/**
 * picture_first() - The time of the first picture after the open or a move, which the sound starts with.
 * @engine: the engine
 * @read:   the time of the first video packet read since, VC_TIME_UNKNOWN for none
 *
 * After a move it is the time asked for, as the pictures from the key frame up to it are passed over; unless the move
 * landed later (film_seek()).
 *
 * Return: the time, VC_TIME_UNKNOWN for none known.
 */
static VCTime picture_first(const struct engine *engine, VCTime read)
{
	VCTime target = engine->move_target;
	return target != VC_TIME_UNKNOWN && (read == VC_TIME_UNKNOWN || read < target) ? target : read;
}

/**
 * sound_before_picture() - Whether the sound's next packet is passed over: it ends before the first picture since the
 * open or the move.
 * @engine: the engine
 * @packet: the audio queue's first packet
 * @wait:   gets TRUE when that cannot be told yet: no video packet read, and not too much sound waiting
 *
 * The first packet that goes on to the decoder ends the wait.
 *
 * Return: TRUE to pass it over.
 */
static BOOL sound_before_picture(struct engine *engine, const struct DMXPacket *packet, BOOL *wait)
{
	*wait = FALSE;
	if (!engine->sound_waits)
		return FALSE;
	ObtainSemaphore(&engine->queue_lock); /* the reader notes the first video packet's time meanwhile */
	VCTime picture = engine->reads.video.first;
	BOOL waited_enough = engine->file_end || queue_duration(&engine->audio_queue) > PICTURE_WAIT_MOST;
	ReleaseSemaphore(&engine->queue_lock);
	if (picture == VC_TIME_UNKNOWN && !waited_enough)
	{
		*wait = TRUE;
		return FALSE;
	}
	picture = picture_first(engine, picture);
	VCTime end = packet->Pts + (packet->Duration != VC_TIME_UNKNOWN ? packet->Duration : 0);
	if (picture != VC_TIME_UNKNOWN && packet->Pts != VC_TIME_UNKNOWN && end <= picture)
		return TRUE;
	engine->sound_waits = FALSE;
	return FALSE;
}

/**
 * sound_missing() - See whether the clock waits for sound the film does not have here.
 * @engine: the engine, its audio queue empty and the file not at its end
 *
 * The streams of a film are mixed in its file, so the sound of a place is read with its pictures.  When no sound came
 * with SOUND_WAIT_MOST of pictures, there is none, and the film starts in silence.
 */
static void sound_missing(struct engine *engine)
{
	if (!engine->clock.waiting)
		return;
	ObtainSemaphore(&engine->queue_lock);
	engine->sound_later = queue_duration(&engine->video_queue) > SOUND_WAIT_MOST;
	ReleaseSemaphore(&engine->queue_lock);
	if (engine->sound_later)
		film_clock_start(engine);
}

/**
 * audio_end_send() - Tell the decoder, once, that the sound has ended.
 * @engine: the engine, its audio queue empty and the file at its end
 *
 * Return: TRUE when the decoder may have more samples to give, FALSE when it was told before.
 */
static BOOL audio_end_send(struct engine *engine)
{
	if (engine->audio_end_sent)
		return FALSE;
	struct ACPacket end = {.Size = sizeof(end), .Pts = VC_TIME_UNKNOWN}; /* Length 0: the end */
	engine->audio_end_sent = AC_SendPacket(engine->audio_decoder, &end) != ACERR_AGAIN;
	return TRUE;
}

/**
 * audio_feed() - Give the decoder the queue's next packet, or the stream's end.
 * @engine: the engine
 *
 * Return: TRUE to go on: the decoder got something, or has samples to give first, or a packet was passed over;
 * FALSE when there is nothing to give it now.
 */
static BOOL audio_feed(struct engine *engine)
{
	BOOL ended;
	const struct DMXPacket *packet = reader_next(engine, &engine->audio_queue, &ended);
	if (packet == NULL && ended)
		return audio_end_send(engine);
	if (packet == NULL)
	{
		sound_missing(engine);
		return FALSE;
	}
	BOOL wait;
	BOOL passed_over = sound_before_picture(engine, packet, &wait);
	if (wait)
		return FALSE;
	struct ACPacket given = {.Size = sizeof(given), .Data = packet->Data, .Length = packet->Length, .Pts = packet->Pts};
	if (!passed_over && AC_SendPacket(engine->audio_decoder, &given) == ACERR_AGAIN)
		return TRUE; /* the decoder has frames to give first; the packet stays */
	reader_take(engine, &engine->audio_queue);
	return TRUE;
}

/**
 * frame_take() - Take the decoder's next samples as the pending ones.
 * @engine: the engine, nothing pending
 *
 * Return: TRUE to go on: samples were taken, or the decoder was fed, or a bad
 * packet was passed over; FALSE to stop: nothing to feed it, its end, or the
 * sound given up.
 */
static BOOL frame_take(struct engine *engine)
{
	struct ACFrame frame = {.Size = sizeof(frame)};
	LONG error = AC_ReceiveFrame(engine->audio_decoder, &frame);
	if (error == ACERR_AGAIN)
		return audio_feed(engine);
	if (error == ACERR_DATA)
		return TRUE;
	if (error == ACERR_END)
	{
		engine->audio_done = TRUE;
		film_clock_start(engine); /* it may still be waiting for sound: there was none */
		return FALSE;
	}
	enum audio_loss loss = error != 0 ? AUDIO_FAILED : frame.SampleRate == 0 ? AUDIO_RATELESS : AUDIO_KEPT;
	if (loss == AUDIO_KEPT && engine->audio_out == NULL && !output_open(engine, &frame, &error))
		loss = AUDIO_UNHEARD;
	if (loss != AUDIO_KEPT)
	{
		audio_drop(engine, loss, error);
		return FALSE;
	}
	engine->pending_samples = frame;
	engine->pending_written = 0;
	engine->pending_held = TRUE;
	return TRUE;
}

/**
 * audio_pump() - One pass of the audio decoder: decode until the output's ring is full or the queue is empty.
 * @engine: the engine
 */
void audio_pump(struct engine *engine)
{
	if (engine->audio_out != NULL)
		audio_out_watch(engine->audio_out);
	while (engine->audio_decoder != NULL && !engine->audio_done)
	{
		if (engine->pending_held && !pending_write(engine))
			break;
		if (!frame_take(engine))
			break;
	}
}

/**
 * audio_flush() - Drop what the decoder and the output hold, for a seek.
 * @engine: the engine
 */
void audio_flush(struct engine *engine)
{
	if (engine->audio_decoder == NULL)
		return;
	AC_Flush(engine->audio_decoder);
	if (engine->audio_out != NULL)
		audio_out_flush(engine->audio_out);
	engine->pending_held = FALSE;
	engine->sound_later = FALSE;
	engine->audio_end_sent = FALSE;
	engine->audio_done = FALSE;
	engine->sound_waits = engine->video_decoder != NULL;
}
