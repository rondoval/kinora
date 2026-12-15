/* SPDX-License-Identifier: MPL-2.0 */
/*
 * engine_tracks.c - an open film's tracks: which of its streams are played and shown, the tracks
 * and the chapters listed, another track chosen.
 *
 * A stream is one of the film's videos, sounds or subtitles as the file numbers them.  A track is a
 * sound or a subtitle the user can choose: a stream that is decoded here, or the SubRip file beside
 * the film.
 *
 * All of this runs in the engine's task.  It makes only those calls of demuxer.library that are
 * answered at once; the reader (engine_reader.c) makes the others.
 */
#include <string.h>
#include <proto/dos.h>
#include <proto/demuxer.h>

#include "engine_private.h"
#include "languages.h"
#include "text.h"

/**
 * stream_better() - Whether a stream is a better choice than the one chosen so far.
 * @stream:    the stream looked at
 * @kind:      DMXK_*: the kind wanted
 * @chosen:    the choice so far, valid when @have
 * @have:      a stream was chosen already
 * @preferred: the languages the user prefers, best first; empty for none
 *
 * The language decides first, then whether the file calls the stream its default one, then the order in the file.
 *
 * Return: TRUE when it is; a stream of another kind or without a decoder never is.
 */
static BOOL stream_better(const struct DMXStream *stream, ULONG kind, const struct DMXStream *chosen, BOOL have,
                          const char *preferred)
{
	if (stream->Kind != kind || stream->Codec == 0)
		return FALSE;
	if (!have)
		return TRUE;
	size_t rank = language_rank(stream->Language, preferred), chosen_rank = language_rank(chosen->Language, preferred);
	if (rank != chosen_rank)
		return rank < chosen_rank;
	return (stream->Flags & DMXSF_Default) != 0 && (chosen->Flags & DMXSF_Default) == 0;
}

/**
 * streams_choose() - Choose the video and the audio stream to play.
 * @engine: the engine, its source open
 */
static void streams_choose(struct engine *engine)
{
	engine->video_index = NO_STREAM;
	engine->audio_index = NO_STREAM;
	for (ULONG index = 0; index < engine->file_info.Streams && index < SOURCE_STREAMS; index++)
	{
		struct DMXStream stream = {.Size = sizeof(stream)};
		if (DMX_GetStream(engine->source, index, &stream) != 0)
			continue;
		if (stream_better(&stream, DMXK_Video, &engine->video_stream, engine->video_index != NO_STREAM, ""))
		{
			engine->video_stream = stream;
			engine->video_index = (LONG)index;
		}
		if (stream_better(&stream, DMXK_Audio, &engine->audio_stream, engine->audio_index != NO_STREAM,
		                  engine->setup.audio_languages))
		{
			engine->audio_stream = stream;
			engine->audio_index = (LONG)index;
		}
	}
}

/**
 * streams_request() - Tell the demuxer which streams' packets are wanted, from the reader's next read on.
 * @engine: the engine, its source open
 */
static void streams_request(struct engine *engine)
{
	ULONG mask = 0;
	if (engine->video_index != NO_STREAM)
		mask |= 1UL << engine->video_index;
	if (engine->audio_index != NO_STREAM)
		mask |= 1UL << engine->audio_index;
	if (engine->subtitle_index >= 0)
		mask |= 1UL << engine->subtitle_index;
	DMX_SelectStreams(engine->source, mask);
}

/**
 * subtitle_stream_set() - Show other subtitles: those of a stream, of the subtitle file, or none.
 * @engine: the engine, a film open
 * @index:  the stream's number, ENGINE_TRACK_FILE or ENGINE_TRACK_OFF
 * @codec:  the stream's DMXS_*; 0 without a stream
 *
 * The index is changed before the queue is dropped: from then on the reader adds no packet of the stream shown before,
 * so none of them can be taken for one of the new stream.
 */
static void subtitle_stream_set(struct engine *engine, LONG index, ULONG codec)
{
	engine->subtitle_index = index;
	engine->subtitle_codec = codec;
	reader_drop(engine, &engine->subtitle_queue);
	streams_request(engine);
}

/**
 * tracks_subtitle_file() - Take a SubRip file as the film's subtitles and show them.
 * @engine: the engine, a file open
 * @name:   the SubRip file
 *
 * Return: 0, ENGINE_ERR_FILE when it does not open or holds no cue; what was shown before then stays.
 */
LONG tracks_subtitle_file(struct engine *engine, CONST_STRPTR name)
{
	if (!film_is_open(engine) || strlen((const char *)name) >= SUBTITLE_NAME_SIZE)
		return ENGINE_ERR_FILE;
	if (subtitles_load(engine->subtitles, name) != 0)
		return ENGINE_ERR_FILE;
	strcpy(engine->subtitle_name, (const char *)name);
	subtitle_stream_set(engine, ENGINE_TRACK_FILE, 0);
	return 0;
}

/**
 * subtitle_file_find() - Take the SubRip file that lies beside the film, if there is one.
 * @engine: the engine, the film open
 * @name:   the film's name; the SubRip file's is the same with .srt for its last part
 */
static void subtitle_file_find(struct engine *engine, CONST_STRPTR name)
{
	char beside[SUBTITLE_NAME_SIZE];
	size_t length = strlen((const char *)name);
	if (length + sizeof(".srt") > sizeof(beside))
		return;
	strcpy(beside, (const char *)name);
	char *dot = strrchr(beside, '.');
	if (dot != NULL && strpbrk(dot, "/:") == NULL)
		*dot = 0;
	strcat(beside, ".srt");
	tracks_subtitle_file(engine, (CONST_STRPTR)beside);
}

/**
 * track_playable() - Whether a stream is a track the engine can play or show.
 * @stream: the stream
 *
 * Return: TRUE for an audio stream a decoder is named for, and for a subtitle stream of text.
 */
static BOOL track_playable(const struct DMXStream *stream)
{
	if (stream->Kind == DMXK_Audio)
		return stream->Codec != 0;
	BOOL is_text = stream->Codec == DMXS_Text || stream->Codec == DMXS_ASS || stream->Codec == DMXS_MovText;
	return stream->Kind == DMXK_Subtitle && is_text;
}

/**
 * subtitles_choose() - Show the film's subtitle track in the language the user prefers most.
 * @engine: the engine, its source open, no subtitles shown
 *
 * Without a track in one of the languages preferred, none is shown.
 */
static void subtitles_choose(struct engine *engine)
{
	const char *preferred = engine->setup.subtitle_languages;
	struct DMXStream chosen = {.Size = sizeof(chosen)};
	for (ULONG index = 0; index < engine->file_info.Streams && index < SOURCE_STREAMS; index++)
	{
		struct DMXStream stream = {.Size = sizeof(stream)};
		if (DMX_GetStream(engine->source, index, &stream) != 0 || !track_playable(&stream) ||
		    language_rank(stream.Language, preferred) == LANGUAGE_UNRANKED)
			continue;
		BOOL have = engine->subtitle_index != ENGINE_TRACK_OFF;
		if (stream_better(&stream, DMXK_Subtitle, &chosen, have, preferred))
		{
			chosen = stream;
			engine->subtitle_index = (LONG)index;
			engine->subtitle_codec = stream.Codec;
		}
	}
}

/**
 * tracks_choose() - Choose what to play of the film the reader opened.
 * @engine: the engine, engine->file_info filled in
 *
 * The subtitles shown are those of a SubRip file beside a film on disk, else the film's own in a language the user
 * prefers.
 *
 * Return: 0, or ENGINE_ERR_NOSTREAM.
 */
LONG tracks_choose(struct engine *engine)
{
	streams_choose(engine);
	if (engine->video_index == NO_STREAM && engine->audio_index == NO_STREAM)
		return ENGINE_ERR_NOSTREAM;
	engine->subtitle_index = ENGINE_TRACK_OFF;
	engine->subtitle_name[0] = 0;
	if (!text_is_address(engine->film_name, strlen(engine->film_name)))
		subtitle_file_find(engine, (CONST_STRPTR)engine->film_name);
	if (engine->subtitle_index == ENGINE_TRACK_OFF)
		subtitles_choose(engine);
	streams_request(engine);
	return 0;
}

/**
 * track_fill() - Describe a stream as a track.
 * @engine: the engine
 * @index:  the stream's number
 * @stream: the stream
 * @track:  filled in
 */
static void track_fill(const struct engine *engine, ULONG index, const struct DMXStream *stream,
                       struct engine_track *track)
{
	BOOL is_audio = stream->Kind == DMXK_Audio;
	LONG audio_playing = engine->audio_decoder != NULL ? engine->audio_index : NO_STREAM;
	LONG playing = is_audio ? audio_playing : engine->subtitle_index;
	*track = (struct engine_track){
	    .stream = (LONG)index,
	    .kind = is_audio ? ENGINE_TRACK_AUDIO : ENGINE_TRACK_SUBTITLE,
	    .channels = stream->Channels,
	    .selected = playing == (LONG)index,
	};
	memcpy(track->language, stream->Language, sizeof(track->language) - 1); /* the last byte stays the NUL */
	memcpy(track->title, stream->Title, sizeof(track->title) - 1);
}

/**
 * tracks_list() - List the file's audio and subtitle tracks.
 * @engine: the engine
 * @tracks: filled in
 * @room:   how many it holds
 *
 * The subtitle file, when one was given, is listed last.
 *
 * Return: how many were listed; 0 without a file.
 */
ULONG tracks_list(struct engine *engine, struct engine_track *tracks, ULONG room)
{
	ULONG count = 0;
	if (!film_is_open(engine))
		return 0;
	for (ULONG index = 0; index < engine->file_info.Streams && index < SOURCE_STREAMS && count < room; index++)
	{
		struct DMXStream stream = {.Size = sizeof(stream)};
		if (DMX_GetStream(engine->source, index, &stream) == 0 && track_playable(&stream))
			track_fill(engine, index, &stream, &tracks[count++]);
	}
	if (engine->subtitle_name[0] != 0 && count < room)
	{
		tracks[count] = (struct engine_track){
		    .stream = ENGINE_TRACK_FILE,
		    .kind = ENGINE_TRACK_SUBTITLE,
		    .selected = engine->subtitle_index == ENGINE_TRACK_FILE,
		};
		strcpy(tracks[count++].title, "File");
	}
	return count;
}

/**
 * track_stream() - Describe the stream of a track the front chose.
 * @engine: the engine, a film open
 * @track:  the stream's number, or ENGINE_TRACK_OFF
 * @kind:   DMXK_Audio or DMXK_Subtitle: the kind it is to be
 * @stream: filled in; its Codec is 0 for ENGINE_TRACK_OFF
 *
 * Return: 0, or ENGINE_ERR_NOSTREAM when the film has no such track that can be played or shown.
 */
static LONG track_stream(const struct engine *engine, LONG track, ULONG kind, struct DMXStream *stream)
{
	*stream = (struct DMXStream){.Size = sizeof(*stream)};
	if (track == ENGINE_TRACK_OFF)
		return 0;
	BOOL found = track >= 0 && DMX_GetStream(engine->source, (ULONG)track, stream) == 0;
	return found && stream->Kind == kind && track_playable(stream) ? 0 : ENGINE_ERR_NOSTREAM;
}

/**
 * subtitle_select() - Show another subtitle track, or none.
 * @engine: the engine, a film open
 * @track:  the stream's number, ENGINE_TRACK_OFF or ENGINE_TRACK_FILE
 *
 * Return: 0, ENGINE_ERR_NOSTREAM for a stream that is no text subtitle, ENGINE_ERR_FILE when the file no longer reads.
 */
static LONG subtitle_select(struct engine *engine, LONG track)
{
	if (track == ENGINE_TRACK_FILE)
		return tracks_subtitle_file(engine, (CONST_STRPTR)engine->subtitle_name);
	struct DMXStream stream;
	LONG error = track_stream(engine, track, DMXK_Subtitle, &stream);
	if (error != 0)
		return error;
	subtitles_flush(engine->subtitles);
	subtitle_stream_set(engine, track, stream.Codec);
	return 0;
}

/**
 * audio_select() - Play another audio track, or none.
 * @engine: the engine, a film open
 * @track:  the stream's number, or ENGINE_TRACK_OFF
 *
 * The decoder and the sound output are closed and made again for the new
 * track; the packets read of the one before are dropped.  In between there is
 * no decoder, and the reader adds nothing to the queue.
 *
 * Return: 0, ENGINE_ERR_NOSTREAM for a stream that is no audio a decoder is named for.
 */
static LONG audio_select(struct engine *engine, LONG track)
{
	struct DMXStream stream;
	LONG error = track_stream(engine, track, DMXK_Audio, &stream);
	if (error != 0)
		return error;
	audio_close(engine);
	reader_drop(engine, &engine->audio_queue);
	engine->audio_index = track == ENGINE_TRACK_OFF ? NO_STREAM : track;
	engine->audio_stream = stream;
	streams_request(engine);
	audio_open(engine);
	reader_wake(engine);
	return 0;
}

/**
 * tracks_select() - Choose the audio or the subtitle track.
 * @engine: the engine
 * @kind:   audio or subtitle
 * @track:  the track's stream, ENGINE_TRACK_OFF, or for subtitles ENGINE_TRACK_FILE
 *
 * Return: 0, ENGINE_ERR_NOSTREAM or ENGINE_ERR_FILE.
 */
LONG tracks_select(struct engine *engine, enum engine_track_kind kind, LONG track)
{
	if (!film_is_open(engine))
		return ENGINE_ERR_NOSTREAM;
	return kind == ENGINE_TRACK_AUDIO ? audio_select(engine, track) : subtitle_select(engine, track);
}

/**
 * chapters_list() - List the film's chapters.
 * @engine:   the engine
 * @chapters: filled in
 * @room:     how many it holds
 *
 * Return: how many were listed; 0 without a file.
 */
ULONG chapters_list(struct engine *engine, struct engine_chapter *chapters, ULONG room)
{
	ULONG count = 0;
	if (!film_is_open(engine))
		return 0;
	for (ULONG index = 0; index < engine->file_info.Chapters && count < room; index++)
	{
		struct DMXChapter chapter = {.Size = sizeof(chapter)};
		if (DMX_GetChapter(engine->source, index, &chapter) != 0 || chapter.Start == VC_TIME_UNKNOWN)
			continue;
		chapters[count] = (struct engine_chapter){.start = chapter.Start};
		memcpy(chapters[count].title, chapter.Title, sizeof(chapters[count].title) - 1);
		count++;
	}
	return count;
}
