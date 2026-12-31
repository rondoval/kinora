/* SPDX-License-Identifier: MPL-2.0 */
/*
 * engine.c - the front's calls (engine.h).
 *
 * All of this runs in the front's task.  Beside the start and the end of the engine, each call
 * sends the engine's task one command (engine_command.h) and waits for its answer.  The answer comes
 * soon, as what can take long only begins with the command: engine_open() does not wait for the film.
 */
#include <exec/memory.h>
#include <proto/exec.h>

#include "engine_private.h"
#include "engine_command.h"

/**
 * command_send() - Send the engine a command and wait for its answer.
 * @engine:  the engine
 * @message: the command, filled in
 *
 * The start goes to the process's own port, before the engine's exists.
 *
 * Return: the command's result.
 */
static LONG command_send(struct engine *engine, struct engine_message *message)
{
	message->message.mn_ReplyPort = engine->reply_port;
	message->message.mn_Length = sizeof(*message);
	PutMsg(engine->port != NULL ? engine->port : &engine->process->pr_MsgPort, &message->message);
	WaitPort(engine->reply_port);
	GetMsg(engine->reply_port);
	return message->result;
}

/**
 * engine_start() - Start the engine's task.
 * @setup: whom to signal, and the sound unit
 *
 * Return: the engine, with no file; NULL when it did not come up.
 */
struct engine *engine_start(const struct engine_setup *setup)
{
	struct engine *engine = AllocVec(sizeof(*engine), MEMF_PUBLIC | MEMF_CLEAR);
	if (engine == NULL)
		return NULL;
	engine->setup = *setup;
	engine->volume = AUDIO_VOLUME_FULL;
	variant_setup(engine);
	engine->reply_port = CreateMsgPort();
	if (engine->reply_port != NULL)
		engine->process = engine_task_start();
	if (engine->process != NULL)
	{
		struct engine_message start = {.with.engine = engine};
		if (command_send(engine, &start) != 0)
			engine->process = NULL; /* it answered once and is gone */
	}
	if (engine->process == NULL)
	{
		engine_end(engine);
		return NULL;
	}
	return engine;
}

/**
 * engine_end() - Close the file, end the engine's task and free the engine.
 * @engine: the engine, whole or half made; NULL does nothing
 */
void engine_end(struct engine *engine)
{
	if (engine == NULL)
		return;
	if (engine->process != NULL)
	{
		struct engine_message message = {.command = COMMAND_END};
		command_send(engine, &message);
	}
	if (engine->reply_port != NULL)
		DeleteMsgPort(engine->reply_port);
	FreeVec(engine);
}

/**
 * engine_open() - Open a film; it stands at its first picture then.
 * @engine: the engine
 * @name:   the film: a file, or an http:// or https:// address
 * @place:  the box for its pictures; NULL or one without a window plays the sound only
 * @from:   the time it starts at; 0, or a film that cannot be moved in, starts at its beginning
 * @keep_playlist: what happens when the address answers with a playlist.  TRUE: the open fails with
 *                 ENGINE_ERR_PLAYLIST, and engine_playlist() gives the playlist.  FALSE: the first entry that opens
 *                 is the film
 *
 * The answer comes at once.  The engine is ENGINE_OPENING until the film is open or has failed to open, and signals
 * the front then, which asks with engine_status() and engine_failure().  A film that engine_play() was called for
 * meanwhile starts as soon as it is open.
 *
 * Return: 0; ENGINE_ERR_FILE for a name too long, or ENGINE_ERR_NOMEM: no film opens then.
 */
LONG engine_open(struct engine *engine, CONST_STRPTR name, const struct display_place *place, VCTime from,
                 BOOL keep_playlist)
{
	struct engine_message message = {
	    .command = COMMAND_OPEN,
	    .with.open = {.name = name, .place = place, .from = from, .keep_playlist = keep_playlist},
	};
	return command_send(engine, &message);
}

/**
 * engine_close() - Close the film, or give up opening it; the picture's place is made black.
 * @engine: the engine
 */
void engine_close(struct engine *engine)
{
	struct engine_message message = {.command = COMMAND_CLOSE};
	command_send(engine, &message);
}

/**
 * engine_play() - Run or stand still.
 * @engine: the engine
 * @play:   run
 */
void engine_play(struct engine *engine, BOOL play)
{
	struct engine_message message = {.command = COMMAND_PLAY, .with.play = play};
	command_send(engine, &message);
}

/**
 * engine_seek() - Move to a time, or to the key frame at or before it.
 * @engine: the engine
 * @time:   the film's time
 * @exact:  TRUE: to the time itself, the pictures from the key frame before it decoded unshown first.  FALSE: to the
 *          key frame, whose picture comes back at once (the cursor keys' steps)
 *
 * Return: 0 or ENGINE_ERR_SEEK.
 */
LONG engine_seek(struct engine *engine, VCTime time, BOOL exact)
{
	struct engine_message message = {.command = COMMAND_SEEK, .with.seek = {.time = time, .exact = exact}};
	return command_send(engine, &message);
}

/**
 * engine_status() - Ask what the engine is doing.
 * @engine: the engine
 * @status: filled in
 */
void engine_status(struct engine *engine, struct engine_status *status)
{
	struct engine_message message = {.command = COMMAND_STATUS, .with.status = status};
	command_send(engine, &message);
}

/**
 * engine_failure() - Say why the last open failed or the film's video stopped (engine_status.error), as one sentence.
 * @engine: the engine
 * @text:   gets the sentence, empty while nothing failed
 * @room:   its bytes; ENGINE_FAILURE_SIZE holds every one
 */
void engine_failure(struct engine *engine, char *text, ULONG room)
{
	struct engine_message message = {.command = COMMAND_FAILURE, .with.failure = {.text = text, .room = room}};
	command_send(engine, &message);
}

/**
 * engine_playlist() - Take the playlist the last address answered with (ENGINE_ERR_PLAYLIST).
 * @engine: the engine
 *
 * Return: its text, for parsers/playlist.h to read; the caller's to FreeVec().  NULL when there is none, or it was taken
 * before.
 */
char *engine_playlist(struct engine *engine)
{
	char *text = NULL;
	struct engine_message message = {.command = COMMAND_PLAYLIST, .with.playlist = &text};
	command_send(engine, &message);
	return text;
}

/**
 * engine_tracks() - List the file's audio and subtitle tracks.
 * @engine: the engine
 * @tracks: filled in
 * @room:   how many it holds
 *
 * Return: how many were listed.
 */
ULONG engine_tracks(struct engine *engine, struct engine_track *tracks, ULONG room)
{
	struct engine_message message = {.command = COMMAND_TRACKS, .with.tracks = {.list = tracks, .room = room}};
	return (ULONG)command_send(engine, &message);
}

/**
 * engine_select() - Choose the audio or the subtitle track.
 * @engine: the engine
 * @kind:   audio or subtitle
 * @stream: an engine_track's stream, or ENGINE_TRACK_OFF
 *
 * Return: 0, ENGINE_ERR_NOSTREAM or ENGINE_ERR_FILE.
 */
LONG engine_select(struct engine *engine, enum engine_track_kind kind, LONG stream)
{
	struct engine_message message = {.command = COMMAND_SELECT, .with.select = {.kind = kind, .track = stream}};
	return command_send(engine, &message);
}

/**
 * engine_chapters() - List the film's chapters.
 * @engine:   the engine
 * @chapters: filled in
 * @room:     how many it holds
 *
 * Return: how many were listed.
 */
ULONG engine_chapters(struct engine *engine, struct engine_chapter *chapters, ULONG room)
{
	struct engine_message message = {.command = COMMAND_CHAPTERS, .with.chapters = {.list = chapters, .room = room}};
	return (ULONG)command_send(engine, &message);
}

/**
 * engine_place() - Show the pictures in another place.
 * @engine: the engine
 * @place:  the new place: a window's box or a screen
 *
 * The old place's window or screen may close once this has returned.
 *
 * Return: 0, ENGINE_ERR_VIDEO for a place pictures cannot be shown in; they then go nowhere.
 */
LONG engine_place(struct engine *engine, const struct display_place *place)
{
	struct engine_message message = {.command = COMMAND_PLACE, .with.place = place};
	return command_send(engine, &message);
}

/**
 * engine_aspect() - Show the picture in another shape.
 * @engine: the engine
 * @width:  the shape's width to its @height; 0 for the film's own; DISPLAY_ASPECT_FILL to stretch it over the place
 * @height: see @width
 */
void engine_aspect(struct engine *engine, LONG width, LONG height)
{
	struct engine_message message = {.command = COMMAND_ASPECT, .with.aspect = {width, height}};
	command_send(engine, &message);
}

/**
 * engine_volume() - Set the sound's level.
 * @engine: the engine
 * @volume: 0 to AUDIO_VOLUME_FULL
 */
void engine_volume(struct engine *engine, ULONG volume)
{
	struct engine_message message = {.command = COMMAND_VOLUME, .with.volume = volume};
	command_send(engine, &message);
}

/**
 * engine_audio_unit() - Send the sound to another ahi.device unit, or to the same one another way.
 * @engine: the engine
 * @unit:   the unit
 * @shared: share it with other programs, 6 dB low; else take its hardware, at the file's level
 */
void engine_audio_unit(struct engine *engine, ULONG unit, BOOL shared)
{
	struct engine_message message = {.command = COMMAND_UNIT, .with.unit = {.number = unit, .shared = shared}};
	command_send(engine, &message);
}

/**
 * engine_delays() - Put the sound and the subtitles behind the picture, or ahead of it.
 * @engine:    the engine
 * @audio:     microseconds the sound comes later; negative for earlier
 * @subtitles: microseconds the subtitles come later; negative for earlier
 */
void engine_delays(struct engine *engine, VCTime audio, VCTime subtitles)
{
	struct engine_message message = {.command = COMMAND_DELAYS, .with.delays = {.audio = audio, .subtitles = subtitles}};
	command_send(engine, &message);
}

/**
 * engine_subtitle_file() - Take a SubRip file as the film's subtitles and show them.
 * @engine: the engine
 * @name:   the file
 *
 * Return: 0, ENGINE_ERR_FILE when it does not open or holds no cue.
 */
LONG engine_subtitle_file(struct engine *engine, CONST_STRPTR name)
{
	struct engine_message message = {.command = COMMAND_SUBTITLE_FILE, .with.subtitle_file = name};
	return command_send(engine, &message);
}

/**
 * engine_subtitle_font() - Draw the subtitles with another font.
 * @engine: the engine
 * @name:   the font file: TrueType or OpenType
 *
 * Return: 0, ENGINE_ERR_FILE when the file is no font; the font before then stays.
 */
LONG engine_subtitle_font(struct engine *engine, CONST_STRPTR name)
{
	struct engine_message message = {.command = COMMAND_SUBTITLE_FONT, .with.subtitle_font = name};
	return command_send(engine, &message);
}

/**
 * engine_subtitle_look() - Draw the subtitles at another size, or stand them at another distance from the frame's edge.
 * @engine:   the engine
 * @size:     the font's size in percent of the normal one, SUBTITLE_SIZE_LEAST to SUBTITLE_SIZE_MOST (subtitles.h)
 * @distance: the gap from the frame's edge, in percent of its rows, up to SUBTITLE_DISTANCE_MOST
 */
void engine_subtitle_look(struct engine *engine, ULONG size, ULONG distance)
{
	struct engine_message message = {
	    .command = COMMAND_SUBTITLE_LOOK, .with.subtitle_look = {.size = size, .distance = distance}};
	command_send(engine, &message);
}

/**
 * engine_statistics() - Show or hide the statistics panel in the picture, and get the statistics as text.
 * @engine: the engine
 * @panel:  draw the panel into the pictures
 * @text:   gets the statistics as lines of text; NULL for none
 * @room:   its bytes
 */
void engine_statistics(struct engine *engine, BOOL panel, char *text, ULONG room)
{
	struct engine_message message = {
	    .command = COMMAND_STATISTICS, .with.statistics = {.panel = panel, .text = text, .room = room}};
	command_send(engine, &message);
}

/**
 * engine_network() - Say how films by URL are fetched, from the next open or move on.
 * @engine:     the engine
 * @read_ahead: seconds read ahead of what plays; 0 for ENGINE_READ_AHEAD_DEFAULT
 * @trust_all:  accept a server certificate that does not verify
 */
void engine_network(struct engine *engine, ULONG read_ahead, BOOL trust_all)
{
	struct engine_message message = {
	    .command = COMMAND_NETWORK, .with.network = {.read_ahead = read_ahead, .trust_all = trust_all}};
	command_send(engine, &message);
}

/**
 * engine_screen() - Say the full screen's size, from the next open on.  Of an HLS film offered in several sizes, the
 * best one no larger is played.
 * @engine: the engine
 * @width:  its pixels
 * @height: its rows
 */
void engine_screen(struct engine *engine, ULONG width, ULONG height)
{
	struct engine_message message = {.command = COMMAND_SCREEN, .with.screen = {.width = width, .height = height}};
	command_send(engine, &message);
}

/**
 * engine_overlay() - Say whether the display's overlay may be named as the pictures' place (display_place.overlay), from
 * the next open on.
 * @engine:  the engine
 * @overlay: it may
 *
 * The video decoder then keeps DISPLAY_OVERLAY_FRAMES frames of its own to
 * hand out unconverted, which costs their memory.  A film opened before
 * shows on an overlay too, with fewer frames ahead.
 */
void engine_overlay(struct engine *engine, BOOL overlay)
{
	struct engine_message message = {.command = COMMAND_OVERLAY, .with.overlay = overlay};
	command_send(engine, &message);
}

/**
 * engine_languages() - Say which languages the tracks are chosen by, from the next open on.
 * @engine:    the engine
 * @audio:     the audio track's languages, the best first ("pol, eng"); empty for none
 * @subtitles: the subtitle track's
 *
 * A film with no audio track in these languages plays its default one.  One with no such subtitles shows none.  A
 * SubRip file beside the film is shown before any of its own subtitles.
 */
void engine_languages(struct engine *engine, CONST_STRPTR audio, CONST_STRPTR subtitles)
{
	struct engine_message message = {
	    .command = COMMAND_LANGUAGES, .with.languages = {.audio = audio, .subtitles = subtitles}};
	command_send(engine, &message);
}
