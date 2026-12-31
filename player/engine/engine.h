/* SPDX-License-Identifier: MPL-2.0 */
/*
 * engine.h - the player's engine, as its front sees it.
 *
 * The engine is a process of its own: it reads the film, feeds both decoders,
 * hands sound to the audio output and shows each picture when the clock
 * reaches it (docs/architecture.md section 6).  The front, the part with the
 * window and the menus, sends it commands: each call here is one message,
 * answered when the engine has done it.
 *
 * Opening a film can take long, so engine_open() is answered at once, and the
 * film opens while the front goes on.  When it is open or has failed to open,
 * and whenever else there is something for the front to look at (the film has
 * ended, its video has failed, a radio plays another title), the engine signals
 * the front.  The front then asks with engine_status(), and for the reason of a
 * failure with engine_failure().
 *
 *   engine = engine_start(&setup);
 *   engine_open(engine, name, &place, 0, TRUE);
 *   engine_play(engine, TRUE);
 *   ...
 *   engine_end(engine);
 */
#ifndef KINORA_ENGINE_H
#define KINORA_ENGINE_H

#include <exec/types.h>
#include <exec/tasks.h>
#include <libraries/videocodec.h>

#include "../display/display.h"

struct engine; /* the engine; its own */

/* What the engine is doing (engine_status.state) */
enum engine_state
{
	ENGINE_EMPTY,   /* no file */
	ENGINE_PAUSED,  /* a file, standing still */
	ENGINE_PLAYING, /* a file, running */
	ENGINE_ENDED,   /* a file, played to its end */
	ENGINE_OPENING, /* a film is being opened; the front is signalled when it is open or has failed to open */
};

/* Why something failed (engine_open(), engine_status.error): negative, 0 for nothing */
#define ENGINE_ERR_NOMEM (-1)    /* out of memory */
#define ENGINE_ERR_FILE (-2)     /* the file did not open or could not be read; a subtitle or font file holds none */
#define ENGINE_ERR_NOSTREAM (-3) /* nothing in the file that can be played here */
#define ENGINE_ERR_VIDEO (-4)    /* the video decoder refused or failed */
#define ENGINE_ERR_SEEK (-5)     /* the file cannot be moved in; an MP4 film with its index at the end does not open then */
#define ENGINE_ERR_FORMAT (-6)   /* the file is no container demuxer.library reads */
#define ENGINE_ERR_NETWORK (-7)  /* the network or the server failed (engine_failure() says how) */
#define ENGINE_ERR_ENDED (-8)    /* engine_close() came before the film was open: nothing failed */
#define ENGINE_ERR_PLAYLIST (-9) /* the address answered with a playlist: engine_playlist() gives it */

#define FILM_NAME_SIZE 2048      /* a film's path or address, with its NUL: the longest engine_open() takes */
#define ENGINE_FAILURE_SIZE 160  /* engine_failure()'s sentence, with its NUL */
#define ENGINE_TEXT_SIZE 128     /* engine_status's name and title, UTF-8, with its NUL */
#define ENGINE_LANGUAGES_SIZE 64 /* a list of languages, with its NUL */

#define ENGINE_READ_AHEAD_DEFAULT 10 /* seconds a film by URL is read ahead when the user has not said */

/* What engine_start() needs to know */
struct engine_setup
{
	struct Task *listener; /* the front's task */
	ULONG signal;          /* the bits it is signalled with */
	ULONG audio_unit;      /* the ahi.device unit */
	BOOL audio_shared;     /* share the unit with other programs, 6 dB low; else take its hardware, at the file's level */
	BOOL trust_all;        /* a film by URL: accept a server certificate that does not verify */
	ULONG read_ahead;      /* a film by URL: the seconds read ahead of what plays; 0 for ENGINE_READ_AHEAD_DEFAULT */
	char audio_languages[ENGINE_LANGUAGES_SIZE];    /* the languages the audio track is chosen by, best first
	                                                   ("pol, eng"); empty for the film's default track */
	char subtitle_languages[ENGINE_LANGUAGES_SIZE]; /* the subtitle track's; empty for none of the film's own */
};

/* The engine's answer to engine_status() */
struct engine_status
{
	enum engine_state state; /* what it is doing */
	LONG error;              /* ENGINE_ERR_* of what stopped the playing or the last open, 0 for nothing */
	VCTime position;         /* the film's time now */
	VCTime duration;         /* its length, VC_TIME_UNKNOWN when the file does not say */
	BOOL seekable;           /* engine_seek() can work */
	BOOL has_video;          /* a video stream is decoded */
	BOOL has_audio;          /* an audio stream is decoded */
	ULONG width;             /* the picture's pixels as the stream has them */
	ULONG height;            /* and rows */
	ULONG frames_shown;      /* pictures shown since the file was opened */
	ULONG frames_dropped;    /* pictures that came too late and were not shown */
	VCTime audio_delay;      /* how far the sound is put behind the picture */
	VCTime subtitle_delay;   /* how far the subtitles are */
	BOOL network;            /* the film came by URL */
	BOOL live;               /* a broadcast: it has no length and cannot be moved in */
	BOOL buffering;          /* the film stands until enough of it has come over the network */
	ULONG buffered;          /* how much of that has come while it does, in percent */
	char name[ENGINE_TEXT_SIZE];  /* a radio station's name, empty for none */
	char title[ENGINE_TEXT_SIZE]; /* what plays now: a radio's title, or a file's own; empty for none */
	ULONG title_count;            /* how often the title changed since the open */
	struct display_refusal place_refusal; /* why the place named last (engine_place()), a full screen or an overlay, does not take
	                                         the pictures, now or since; REFUSAL_NONE while it does, and for pictures copied into a window */
};

#define STATISTICS_TEXT_SIZE 1024 /* the statistics as text, with its NUL */
#define ENGINE_TRACKS 24          /* the tracks engine_tracks() lists at most */
#define ENGINE_TRACK_OFF (-1L)    /* engine_select(): no track of the kind */
#define ENGINE_TRACK_FILE (-2L)   /* engine_select(), subtitles: the SubRip file given with engine_subtitle_file() */

/* What a track is (engine_track.kind, engine_select()) */
enum engine_track_kind
{
	ENGINE_TRACK_AUDIO,
	ENGINE_TRACK_SUBTITLE,
};

/* One audio or subtitle track of the file (engine_tracks()) */
struct engine_track
{
	LONG stream;      /* its number in the file, for engine_select(); ENGINE_TRACK_FILE for the subtitle file */
	enum engine_track_kind kind; /* audio or subtitle */
	ULONG channels;   /* an audio track's channels */
	BOOL selected;    /* it is the one played or shown */
	char language[4]; /* empty when the file does not say */
	char title[64];   /* UTF-8, empty when the file does not say */
};

#define ENGINE_CHAPTERS 64 /* the chapters engine_chapters() lists at most */

/* One chapter of the film (engine_chapters()) */
struct engine_chapter
{
	VCTime start;   /* where it begins */
	char title[64]; /* UTF-8, empty when the file does not say */
};

struct engine *engine_start(const struct engine_setup *setup);
void engine_end(struct engine *engine);

LONG engine_open(struct engine *engine, CONST_STRPTR name, const struct display_place *place, VCTime from,
                 BOOL keep_playlist);
void engine_close(struct engine *engine);
void engine_play(struct engine *engine, BOOL play);
LONG engine_seek(struct engine *engine, VCTime time, BOOL exact);

void engine_status(struct engine *engine, struct engine_status *status);
void engine_failure(struct engine *engine, char *text, ULONG room);
char *engine_playlist(struct engine *engine);
ULONG engine_tracks(struct engine *engine, struct engine_track *tracks, ULONG room);
LONG engine_select(struct engine *engine, enum engine_track_kind kind, LONG stream);
ULONG engine_chapters(struct engine *engine, struct engine_chapter *chapters, ULONG room);

LONG engine_place(struct engine *engine, const struct display_place *place);
void engine_aspect(struct engine *engine, LONG width, LONG height);
void engine_volume(struct engine *engine, ULONG volume);
void engine_audio_unit(struct engine *engine, ULONG unit, BOOL shared);
void engine_delays(struct engine *engine, VCTime audio, VCTime subtitles);
LONG engine_subtitle_file(struct engine *engine, CONST_STRPTR name);
LONG engine_subtitle_font(struct engine *engine, CONST_STRPTR name);
void engine_subtitle_look(struct engine *engine, ULONG size, ULONG distance);
void engine_statistics(struct engine *engine, BOOL panel, char *text, ULONG room);

void engine_network(struct engine *engine, ULONG read_ahead, BOOL trust_all);
void engine_screen(struct engine *engine, ULONG width, ULONG height);
void engine_overlay(struct engine *engine, BOOL overlay);
void engine_languages(struct engine *engine, CONST_STRPTR audio, CONST_STRPTR subtitles);

#endif /* KINORA_ENGINE_H */
