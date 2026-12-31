/* SPDX-License-Identifier: MPL-2.0 */
/*
 * settings.h - what the player remembers from one run to the next, kept as
 * lines of name=value in ENVARC:Kinora.prefs (and ENV:).
 */
#ifndef KINORA_SETTINGS_H
#define KINORA_SETTINGS_H

#include <exec/types.h>
#include <graphics/modeid.h>
#include <intuition/intuition.h>

#include "../engine/engine.h"

#define SETTINGS_DRAWER_SIZE 256 /* the last drawer a film was opened from, with its NUL */
#define SETTINGS_FONT_SIZE 256   /* the subtitles' font file, with its NUL */
#define FILM_TITLE_SIZE 128      /* the title a film's playlist gives it, ISO-8859-1, with its NUL */
#define SETTINGS_RECENT 5u       /* the recent films kept */
#define SETTINGS_VOLUME_FULL 100u
#define SETTINGS_UNITS 4u        /* ahi.device has units 0 to 3 */
#define SETTINGS_WORKBENCH_MODE ((ULONG)INVALID_ID) /* settings.screen_mode: the full screen takes the Workbench's mode */
#define SETTINGS_READ_AHEAD_LEAST 2u   /* seconds a film by URL is read ahead, at least */
#define SETTINGS_READ_AHEAD_MOST 60u   /* and at most */
#define SETTINGS_LANGUAGES_SIZE ENGINE_LANGUAGES_SIZE /* a list of languages preferred, with its NUL */

/* A film among the recent ones */
struct settings_recent
{
	char path[FILM_NAME_SIZE];   /* its path or address; empty past the last */
	char title[FILM_TITLE_SIZE]; /* the title its playlist gives it (a TV channel's name), ISO-8859-1; empty for none */
	ULONG resume;                /* where it was left, in milliseconds; 0 for its start */
};

/* The settings */
struct settings
{
	ULONG audio_unit;                   /* the ahi.device unit the sound goes to */
	BOOL shared;                        /* share that unit with other programs, 6 dB low; else take its hardware */
	ULONG volume;                       /* 0 to SETTINGS_VOLUME_FULL */
	char drawer[SETTINGS_DRAWER_SIZE];  /* where the file requester starts */
	char font[SETTINGS_FONT_SIZE];      /* the font file subtitles are drawn with; empty for Kinora's own */
	ULONG subtitle_size;                /* the subtitles' size in percent of the normal one, SUBTITLE_SIZE_LEAST to _MOST */
	ULONG subtitle_distance;            /* their gap from the frame's edge in percent of its rows, up to SUBTITLE_DISTANCE_MOST */
	ULONG screen_mode;                  /* the full screen's display ID; SETTINGS_WORKBENCH_MODE for the Workbench's */
	BOOL overlay;                       /* the picture goes onto the display's overlay where it can: the full screen, and the window's box while nothing covers it */
	struct settings_recent recent[SETTINGS_RECENT]; /* the films that last started playing, newest first */
	struct IBox playlist_box;           /* where the playlist window last stood and its size; Width 0 for never opened */
	ULONG read_ahead;                   /* seconds a film by URL is read ahead of what plays */
	BOOL trust_all;                     /* a film by URL: accept a server certificate that does not verify */
	char audio_languages[SETTINGS_LANGUAGES_SIZE];    /* the audio track's languages preferred, best first; empty for none */
	char subtitle_languages[SETTINGS_LANGUAGES_SIZE]; /* the subtitles' */
};

void settings_load(struct settings *settings);
void settings_save(const struct settings *settings);
ULONG settings_recent_count(const struct settings *settings);
void settings_recent_add(struct settings *settings, const char *path, const char *title);
ULONG settings_resume_get(const struct settings *settings, const char *path);
void settings_resume_set(struct settings *settings, const char *path, ULONG milliseconds);

#endif /* KINORA_SETTINGS_H */
