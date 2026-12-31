/* SPDX-License-Identifier: MPL-2.0 */
/*
 * engine_command.c - the front's commands carried out (engine_command.h).
 *
 * The engine's task calls command_do() for each, between two passes.  Every command has a handler,
 * found by its number: it keeps what the front has set, and has the unit whose matter it is do the
 * rest.  What the handler returns is the front's answer.
 *
 * Some changes the decoders cannot take in passing, such as another track, and a film that stands
 * still does not show one by itself, such as another size of the subtitles.  Those handlers have
 * the film start again from where it is (film_reseek()).
 */
#include <string.h>
#include <proto/exec.h>

#include "engine_private.h"
#include "engine_command.h"

/**
 * handle_open() - COMMAND_OPEN: close the film there is, and have the reader open another.
 * @engine:  the engine
 * @message: the command
 *
 * The answer comes at once.  The film is ENGINE_OPENING until film_pass() signals the front.
 *
 * Return: 0; ENGINE_ERR_FILE for a name too long, or ENGINE_ERR_NOMEM: no film opens then.
 */
static LONG handle_open(struct engine *engine, struct engine_message *message)
{
	film_unload(engine);
	if (!video_move(engine, message->with.open.place))
		video_place(engine, message->with.open.place);
	return film_load(engine, message->with.open.name, message->with.open.from, message->with.open.keep_playlist);
}

/**
 * handle_close() - COMMAND_CLOSE: close the film, or give up opening it.
 * @engine:  the engine
 * @message: the command
 *
 * What stopped the film is forgotten.  An opening given up leaves ENGINE_ERR_ENDED, for the front to answer an ARexx
 * OPEN that waits for the film.
 *
 * Return: 0.
 */
static LONG handle_close(struct engine *engine, struct engine_message *message)
{
	(void)message;
	BOOL opening = engine->state == ENGINE_OPENING;
	film_unload(engine);
	engine->error = opening ? ENGINE_ERR_ENDED : 0;
	engine->error_cause = 0;
	return 0;
}

/**
 * handle_play() - COMMAND_PLAY: run or stand still.
 * @engine:  the engine
 * @message: the command
 *
 * Return: 0.
 */
static LONG handle_play(struct engine *engine, struct engine_message *message)
{
	film_run(engine, message->with.play);
	return 0;
}

/**
 * handle_seek() - COMMAND_SEEK.
 * @engine:  the engine
 * @message: the command
 *
 * Return: 0 or ENGINE_ERR_SEEK.
 */
static LONG handle_seek(struct engine *engine, struct engine_message *message)
{
	return film_seek(engine, message->with.seek.time, message->with.seek.exact);
}

/**
 * handle_volume() - COMMAND_VOLUME.
 * @engine:  the engine
 * @message: the command
 *
 * Return: 0.
 */
static LONG handle_volume(struct engine *engine, struct engine_message *message)
{
	engine->volume = message->with.volume;
	if (engine->audio_out != NULL)
		audio_out_volume(engine->audio_out, engine->volume);
	return 0;
}

/**
 * handle_place() - COMMAND_PLACE: show the pictures in another place.
 * @engine:  the engine
 * @message: the command
 *
 * A film that stands still is started again from where it is first, so
 * that the new place gets a picture.  Why a place is refused (a full screen, or
 * an overlay), now or once the decoder knows the picture's size, is kept for the front
 * (engine_status()).
 *
 * Return: 0, ENGINE_ERR_VIDEO for a place pictures cannot be shown in.
 */
static LONG handle_place(struct engine *engine, struct engine_message *message)
{
	if (video_move(engine, message->with.place))
		return 0; /* the same overlay, its rows changed or its window moved: the picture on it stays */
	if (engine->video_decoder != NULL && engine->state != ENGINE_PLAYING)
		film_reseek(engine); /* before the decoder is told its new frames: it takes no flush between that and making them */
	video_place(engine, message->with.place);
	BOOL refused = engine->display == NULL || engine->place_refusal.reason != REFUSAL_NONE;
	return refused ? ENGINE_ERR_VIDEO : 0;
}

/**
 * handle_status() - COMMAND_STATUS: say what the engine is doing.
 * @engine:  the engine
 * @message: the command
 *
 * Return: 0.
 */
static LONG handle_status(struct engine *engine, struct engine_message *message)
{
	BOOL open = film_is_open(engine);
	*message->with.status = (struct engine_status){
	    .network = open && film_by_url(engine),
	    .live = open && (engine->file_info.Flags & DMXIF_Live) != 0,
	    .buffering = engine->buffering,
	    .buffered = engine->buffering ? buffer_filled(engine) : 0,
	    .title_count = engine->title_count,
	    .state = engine->state,
	    .error = engine->error,
	    .position = clock_now(&engine->clock),
	    .duration = open ? engine->file_info.Duration : VC_TIME_UNKNOWN,
	    .seekable = open && engine->file_info.Seekable,
	    .has_video = engine->video_decoder != NULL,
	    .has_audio = engine->audio_decoder != NULL,
	    .width = (ULONG)engine->video_shape.Crop.Width,
	    .height = (ULONG)engine->video_shape.Crop.Height,
	    .frames_shown = engine->frames_shown,
	    .frames_dropped = engine->frames_dropped,
	    .audio_delay = engine->audio_delay,
	    .subtitle_delay = engine->subtitle_delay,
	    .place_refusal = engine->place_refusal,
	};
	ObtainSemaphore(&engine->queue_lock); /* the reader may write the station's name */
	strcpy(message->with.status->name, open ? engine->station : "");
	strcpy(message->with.status->title, open ? engine->title : "");
	ReleaseSemaphore(&engine->queue_lock);
	return 0;
}

/**
 * handle_tracks() - COMMAND_TRACKS.
 * @engine:  the engine
 * @message: the command
 *
 * Return: how many tracks were listed.
 */
static LONG handle_tracks(struct engine *engine, struct engine_message *message)
{
	return (LONG)tracks_list(engine, message->with.tracks.list, message->with.tracks.room);
}

/**
 * track_change() - Play or show another track, from where the film is.
 * @engine: the engine
 * @kind:   audio or subtitle
 * @track:  the track's stream, ENGINE_TRACK_OFF or ENGINE_TRACK_FILE
 *
 * Return: 0, ENGINE_ERR_NOSTREAM or ENGINE_ERR_FILE.
 */
static LONG track_change(struct engine *engine, enum engine_track_kind kind, LONG track)
{
	LONG error = tracks_select(engine, kind, track);
	if (error == 0)
		film_reseek(engine);
	return error;
}

/**
 * handle_select() - COMMAND_SELECT: another audio or subtitle track.
 * @engine:  the engine
 * @message: the command
 *
 * Return: 0, ENGINE_ERR_NOSTREAM or ENGINE_ERR_FILE.
 */
static LONG handle_select(struct engine *engine, struct engine_message *message)
{
	return track_change(engine, message->with.select.kind, message->with.select.track);
}

/**
 * handle_unit() - COMMAND_UNIT: the sound goes to another ahi.device unit, or to the same one another way.
 * @engine:  the engine
 * @message: the command
 *
 * Return: 0.
 */
static LONG handle_unit(struct engine *engine, struct engine_message *message)
{
	engine->setup.audio_unit = message->with.unit.number;
	engine->setup.audio_shared = message->with.unit.shared;
	if (film_is_open(engine) && engine->audio_index != NO_STREAM)
		track_change(engine, ENGINE_TRACK_AUDIO, engine->audio_index); /* the same track, its output made anew */
	return 0;
}

/**
 * handle_subtitle_file() - COMMAND_SUBTITLE_FILE: a SubRip file as the film's subtitles.
 * @engine:  the engine
 * @message: the command
 *
 * Return: 0 or ENGINE_ERR_FILE.
 */
static LONG handle_subtitle_file(struct engine *engine, struct engine_message *message)
{
	return tracks_subtitle_file(engine, message->with.subtitle_file);
}

/**
 * handle_subtitle_font() - COMMAND_SUBTITLE_FONT: draw the subtitles with another font.
 * @engine:  the engine
 * @message: the command
 *
 * Return: 0 or ENGINE_ERR_FILE.
 */
static LONG handle_subtitle_font(struct engine *engine, struct engine_message *message)
{
	LONG error = subtitles_set_font(engine->subtitles, message->with.subtitle_font);
	if (error == 0)
		film_reseek(engine);
	return error;
}

/**
 * handle_subtitle_look() - COMMAND_SUBTITLE_LOOK: draw the subtitles at another size or distance from the edge.
 * @engine:  the engine
 * @message: the command
 *
 * A film that stands still is shown again with them; a playing one shows
 * them from its next picture.
 *
 * Return: 0.
 */
static LONG handle_subtitle_look(struct engine *engine, struct engine_message *message)
{
	subtitles_set_look(engine->subtitles, message->with.subtitle_look.size, message->with.subtitle_look.distance);
	if (engine->state != ENGINE_PLAYING)
		film_reseek(engine);
	return 0;
}

/**
 * handle_chapters() - COMMAND_CHAPTERS.
 * @engine:  the engine
 * @message: the command
 *
 * Return: how many chapters were listed.
 */
static LONG handle_chapters(struct engine *engine, struct engine_message *message)
{
	return (LONG)chapters_list(engine, message->with.chapters.list, message->with.chapters.room);
}

/**
 * handle_delays() - COMMAND_DELAYS: put the sound and the subtitles behind the picture.
 * @engine:  the engine
 * @message: the command
 *
 * Return: 0.
 */
static LONG handle_delays(struct engine *engine, struct engine_message *message)
{
	engine->audio_delay = message->with.delays.audio;
	engine->subtitle_delay = message->with.delays.subtitles;
	if (engine->audio_out != NULL)
		audio_out_delay(engine->audio_out, engine->audio_delay);
	return 0;
}

/**
 * handle_aspect() - COMMAND_ASPECT: show the picture in another shape.
 * @engine:  the engine
 * @message: the command
 *
 * Return: 0.
 */
static LONG handle_aspect(struct engine *engine, struct engine_message *message)
{
	engine->aspect = message->with.aspect;
	if (engine->video_decoder != NULL && engine->video_shape.Crop.Width != 0)
	{
		if (engine->state != ENGINE_PLAYING)
			film_reseek(engine); /* before the decoder is told its new frames, as in handle_place() */
		video_attach(engine);
	}
	return 0;
}

/**
 * handle_statistics() - COMMAND_STATISTICS: show or hide the panel, and say the statistics.
 * @engine:  the engine
 * @message: the command
 *
 * A film that stands still is drawn again, with the panel or without.
 *
 * Return: 0.
 */
static LONG handle_statistics(struct engine *engine, struct engine_message *message)
{
	if (message->with.statistics.text != NULL)
		stats_write(engine, message->with.statistics.text, message->with.statistics.room, TRUE);
	if (stats_panel_show(engine, message->with.statistics.panel) && engine->state != ENGINE_PLAYING)
		film_reseek(engine);
	return 0;
}

/**
 * handle_failure() - COMMAND_FAILURE: say why the film did not open or its video stopped.
 * @engine:  the engine
 * @message: the command
 *
 * Return: 0.
 */
static LONG handle_failure(struct engine *engine, struct engine_message *message)
{
	failure_write(engine, message->with.failure.text, message->with.failure.room);
	return 0;
}

/**
 * handle_network() - COMMAND_NETWORK: how films by URL are fetched, from the next open or move on.
 * @engine:  the engine
 * @message: the command
 *
 * Return: 0.
 */
static LONG handle_network(struct engine *engine, struct engine_message *message)
{
	engine->setup.read_ahead = message->with.network.read_ahead;
	engine->setup.trust_all = message->with.network.trust_all;
	return 0;
}

/**
 * handle_screen() - COMMAND_SCREEN: the full screen's size, by which an HLS film's variant is chosen from the next open
 * on (engine_variant.c).
 * @engine:  the engine
 * @message: the command
 *
 * Return: 0.
 */
static LONG handle_screen(struct engine *engine, struct engine_message *message)
{
	engine->screen_width = message->with.screen.width;
	engine->screen_height = message->with.screen.height;
	return 0;
}

/**
 * handle_overlay() - COMMAND_OVERLAY: whether the front may name the display's overlay, from the next open on
 * (video_open()).
 * @engine:  the engine
 * @message: the command
 *
 * Return: 0.
 */
static LONG handle_overlay(struct engine *engine, struct engine_message *message)
{
	engine->overlay = message->with.overlay;
	return 0;
}

/**
 * handle_languages() - COMMAND_LANGUAGES: the languages preferred for the tracks, from the next open on.
 * @engine:  the engine
 * @message: the command
 *
 * Return: 0.
 */
static LONG handle_languages(struct engine *engine, struct engine_message *message)
{
	struct engine_setup *setup = &engine->setup;
	const char *audio = (const char *)message->with.languages.audio;
	const char *subtitles = (const char *)message->with.languages.subtitles;
	strncpy(setup->audio_languages, audio, sizeof(setup->audio_languages) - 1);
	strncpy(setup->subtitle_languages, subtitles, sizeof(setup->subtitle_languages) - 1);
	return 0;
}

/**
 * handle_playlist() - COMMAND_PLAYLIST: give the front the playlist the last address answered with.
 * @engine:  the engine
 * @message: the command
 *
 * Return: 0.
 */
static LONG handle_playlist(struct engine *engine, struct engine_message *message)
{
	*message->with.playlist = engine->playlist_text;
	engine->playlist_text = NULL;
	return 0;
}

/* What does each command, by its number */
static LONG (*const handlers[COMMAND_END])(struct engine *engine, struct engine_message *message) = {
    [COMMAND_OPEN]          = handle_open,
    [COMMAND_CLOSE]         = handle_close,
    [COMMAND_PLAY]          = handle_play,
    [COMMAND_SEEK]          = handle_seek,
    [COMMAND_VOLUME]        = handle_volume,
    [COMMAND_PLACE]         = handle_place,
    [COMMAND_STATUS]        = handle_status,
    [COMMAND_TRACKS]        = handle_tracks,
    [COMMAND_SELECT]        = handle_select,
    [COMMAND_UNIT]          = handle_unit,
    [COMMAND_SUBTITLE_FILE] = handle_subtitle_file,
    [COMMAND_SUBTITLE_FONT] = handle_subtitle_font,
    [COMMAND_SUBTITLE_LOOK] = handle_subtitle_look,
    [COMMAND_CHAPTERS]      = handle_chapters,
    [COMMAND_DELAYS]        = handle_delays,
    [COMMAND_ASPECT]        = handle_aspect,
    [COMMAND_STATISTICS]    = handle_statistics,
    [COMMAND_FAILURE]       = handle_failure,
    [COMMAND_NETWORK]       = handle_network,
    [COMMAND_SCREEN]        = handle_screen,
    [COMMAND_OVERLAY]       = handle_overlay,
    [COMMAND_LANGUAGES]     = handle_languages,
    [COMMAND_PLAYLIST]      = handle_playlist,
};

/**
 * command_do() - Carry out one command of the front.
 * @engine:  the engine
 * @message: the command, any but COMMAND_END; its result is set
 */
void command_do(struct engine *engine, struct engine_message *message)
{
	message->result = message->command < COMMAND_END ? handlers[message->command](engine, message) : 0;
}
