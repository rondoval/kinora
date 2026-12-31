/* SPDX-License-Identifier: MPL-2.0 */
/*
 * settings.c - the player's settings, read and written (settings.h).
 *
 * Numbers and texts go by tables; a name not known and a value out of range
 * are passed over, so a file from another version reads as far as it goes.
 * A recent film has a recentfilm line.  When its playlist gave it a title, a
 * recenttitle line follows; an older Kinora does not know that name and
 * passes it over.
 */
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "settings.h"
#include "../subtitles/subtitles.h"
#include "../engine/engine.h"
#include "array_count.h"

#define LINE_SIZE (FILM_NAME_SIZE + 32) /* a line of the settings file: "recentfilm=", a number and a path, the NUL */

static const char *const files[] = {"ENV:Kinora.prefs", "ENVARC:Kinora.prefs"};

/* A setting that is a number */
struct number_setting
{
	const char *name; /* its name in the file */
	size_t offset;    /* its ULONG in struct settings */
	ULONG least;      /* the lowest value taken */
	ULONG most;       /* the highest */
};

static const struct number_setting numbers[] = {
    {"unit", offsetof(struct settings, audio_unit), 0, SETTINGS_UNITS - 1},
    {"volume", offsetof(struct settings, volume), 0, SETTINGS_VOLUME_FULL},
    {"subtitlesize", offsetof(struct settings, subtitle_size), SUBTITLE_SIZE_LEAST, SUBTITLE_SIZE_MOST},
    {"subtitledistance", offsetof(struct settings, subtitle_distance), 0, SUBTITLE_DISTANCE_MOST},
    {"readahead", offsetof(struct settings, read_ahead), SETTINGS_READ_AHEAD_LEAST, SETTINGS_READ_AHEAD_MOST},
};

/* A setting that is a text */
struct text_setting
{
	const char *name; /* its name in the file */
	size_t offset;    /* its characters in struct settings */
	size_t size;      /* and their room, with the NUL */
};

static const struct text_setting texts[] = {
    {"drawer", offsetof(struct settings, drawer), SETTINGS_DRAWER_SIZE},
    {"font", offsetof(struct settings, font), SETTINGS_FONT_SIZE},
    {"audiolanguages", offsetof(struct settings, audio_languages), SETTINGS_LANGUAGES_SIZE},
    {"subtitlelanguages", offsetof(struct settings, subtitle_languages), SETTINGS_LANGUAGES_SIZE},
};

/**
 * number_take() - Take a line that is one of the numbers.
 * @settings: the settings
 * @name:     the line's name
 * @value:    its value
 *
 * Return: TRUE if the name is one of numbers[], taken or, out of range, passed over.
 */
static BOOL number_take(struct settings *settings, const char *name, const char *value)
{
	for (ULONG i = 0; i < ARRAY_COUNT(numbers); i++)
		if (strcmp(name, numbers[i].name) == 0)
		{
			ULONG number = strtoul(value, NULL, 10);
			if (number >= numbers[i].least && number <= numbers[i].most)
				*(ULONG *)((char *)settings + numbers[i].offset) = number;
			return TRUE;
		}
	return FALSE;
}

/**
 * text_take() - Take a line that is one of the texts.
 * @settings: the settings
 * @name:     the line's name
 * @value:    its value
 *
 * Return: TRUE if the name is one of texts[], taken or, too long, passed over.
 */
static BOOL text_take(struct settings *settings, const char *name, const char *value)
{
	for (ULONG i = 0; i < ARRAY_COUNT(texts); i++)
		if (strcmp(name, texts[i].name) == 0)
		{
			if (strlen(value) < texts[i].size)
				strcpy((char *)settings + texts[i].offset, value);
			return TRUE;
		}
	return FALSE;
}

/**
 * settings_recent_count() - How many recent films there are.
 * @settings: the settings
 *
 * Return: the count, SETTINGS_RECENT at most: they are the first ones of settings.recent.
 */
ULONG settings_recent_count(const struct settings *settings)
{
	ULONG count = 0;
	while (count < SETTINGS_RECENT && settings->recent[count].path[0] != 0)
		count++;
	return count;
}

/**
 * recent_take() - Take a recent film: behind the ones taken so far.
 * @settings: the settings
 * @path:     the film's path or address; one too long, or past SETTINGS_RECENT, is passed over
 * @resume:   where it was left, in milliseconds
 *
 * Return: its place among the recent films, SETTINGS_RECENT when passed over.
 */
static ULONG recent_take(struct settings *settings, const char *path, ULONG resume)
{
	ULONG place = settings_recent_count(settings);
	if (path[0] == 0 || strlen(path) >= FILM_NAME_SIZE || place == SETTINGS_RECENT)
		return SETTINGS_RECENT;
	strcpy(settings->recent[place].path, path);
	settings->recent[place].resume = resume;
	return place;
}

/**
 * recent_film_take() - Take a recentfilm line: where the film was left, a space, and its path or address.
 * @settings: the settings
 * @value:    the line's value
 *
 * The place comes first: a path may hold any character but the line's end.
 *
 * Return: the film's place among the recent films, SETTINGS_RECENT when passed over.
 */
static ULONG recent_film_take(struct settings *settings, const char *value)
{
	char *path;
	ULONG resume = strtoul(value, &path, 10);
	if (path != value && *path == ' ')
		return recent_take(settings, path + 1, resume);
	return SETTINGS_RECENT;
}

/**
 * recent_title_take() - Take a recenttitle line: the title of the recent film the line before took.
 * @settings: the settings
 * @place:    that film's place; SETTINGS_RECENT when the line before took none: the title is passed over then
 * @value:    the title; one too long is passed over
 */
static void recent_title_take(struct settings *settings, ULONG place, const char *value)
{
	if (place < SETTINGS_RECENT && strlen(value) < FILM_TITLE_SIZE)
		strcpy(settings->recent[place].title, value);
}

/**
 * box_take() - Take a window's place and size.
 * @box:   gets them; left as it is when the value does not hold four numbers, the size above 0
 * @value: "left top width height"
 */
static void box_take(struct IBox *box, const char *value)
{
	char *rest = NULL;
	LONG left = strtol(value, &rest, 10), top = strtol(rest, &rest, 10);
	LONG width = strtol(rest, &rest, 10), height = strtol(rest, NULL, 10);
	if (width > 0 && height > 0)
		*box = (struct IBox){.Left = (WORD)left, .Top = (WORD)top, .Width = (WORD)width, .Height = (WORD)height};
}

/**
 * choice_take() - Take a line that is one of the other single settings: a yes or no, the screen mode, a window.
 * @settings: the settings
 * @name:     the line's name
 * @value:    its value
 *
 * Return: TRUE if the name is one of them.
 */
static BOOL choice_take(struct settings *settings, const char *name, const char *value)
{
	if (strcmp(name, "shared") == 0)
		settings->shared = strtoul(value, NULL, 10) != 0;
	else if (strcmp(name, "trustall") == 0)
		settings->trust_all = strtoul(value, NULL, 10) != 0;
	else if (strcmp(name, "overlay") == 0)
		settings->overlay = strtoul(value, NULL, 10) != 0;
	else if (strcmp(name, "screenmode") == 0)
		settings->screen_mode = value[0] != 0 ? strtoul(value, NULL, 0) : SETTINGS_WORKBENCH_MODE;
	else if (strcmp(name, "playlistwindow") == 0)
		box_take(&settings->playlist_box, value);
	else
		return FALSE;
	return TRUE;
}

/**
 * line_take() - Take one name=value line into the settings.
 * @settings:    the settings
 * @name:        the name
 * @value:       the value, without the line's end
 * @recent_last: the recent film the line before took, which a recenttitle line gives its title to; SETTINGS_RECENT for
 *               none
 *
 * Return: the recent film this line took, SETTINGS_RECENT for none.
 */
static ULONG line_take(struct settings *settings, const char *name, const char *value, ULONG recent_last)
{
	if (number_take(settings, name, value) || text_take(settings, name, value) || choice_take(settings, name, value))
		return SETTINGS_RECENT;
	if (strcmp(name, "recentfilm") == 0)
		return recent_film_take(settings, value);
	if (strcmp(name, "recent") == 0)
		return recent_take(settings, value, 0); /* an older Kinora's line, the path alone, which it still reads */
	if (strcmp(name, "recenttitle") == 0)
		recent_title_take(settings, recent_last, value);
	return SETTINGS_RECENT;
}

/**
 * settings_load() - Read the settings, or take the defaults where there are none.
 * @settings: filled in
 */
void settings_load(struct settings *settings)
{
	*settings = (struct settings){
	    .volume = SETTINGS_VOLUME_FULL,
	    .subtitle_size = SUBTITLE_SIZE_NORMAL,
	    .subtitle_distance = SUBTITLE_DISTANCE_NORMAL,
	    .screen_mode = SETTINGS_WORKBENCH_MODE,
	    .overlay = TRUE,
	    .read_ahead = ENGINE_READ_AHEAD_DEFAULT,
	};
	FILE *file = fopen(files[0], "r");
	if (file == NULL)
		return;
	char line[LINE_SIZE];
	ULONG recent_last = SETTINGS_RECENT;
	while (fgets(line, sizeof(line), file) != NULL)
	{
		line[strcspn(line, "\r\n")] = 0;
		char *equals = strchr(line, '=');
		if (equals == NULL)
			continue;
		*equals = 0;
		recent_last = line_take(settings, line, equals + 1, recent_last);
	}
	fclose(file);
}

/**
 * settings_write() - Write the settings into one file.
 * @settings: the settings
 * @file:     the file, open for writing
 */
static void settings_write(const struct settings *settings, FILE *file)
{
	for (ULONG i = 0; i < ARRAY_COUNT(numbers); i++)
		fprintf(file, "%s=%lu\n", numbers[i].name, (unsigned long)*(const ULONG *)((const char *)settings + numbers[i].offset));
	for (ULONG i = 0; i < ARRAY_COUNT(texts); i++)
		fprintf(file, "%s=%s\n", texts[i].name, (const char *)settings + texts[i].offset);
	fprintf(file, "shared=%d\n", settings->shared != 0);
	fprintf(file, "trustall=%d\n", settings->trust_all != 0);
	fprintf(file, "overlay=%d\n", settings->overlay != 0);
	if (settings->screen_mode == SETTINGS_WORKBENCH_MODE)
		fprintf(file, "screenmode=\n");
	else
		fprintf(file, "screenmode=0x%08lx\n", (unsigned long)settings->screen_mode);
	for (ULONG i = 0; i < settings_recent_count(settings); i++)
	{
		fprintf(file, "recentfilm=%lu %s\n", (unsigned long)settings->recent[i].resume, settings->recent[i].path);
		if (settings->recent[i].title[0] != 0)
			fprintf(file, "recenttitle=%s\n", settings->recent[i].title);
	}
	const struct IBox *box = &settings->playlist_box;
	if (box->Width > 0)
		fprintf(file, "playlistwindow=%d %d %d %d\n", box->Left, box->Top, box->Width, box->Height);
}

/**
 * settings_save() - Write the settings for this run and the next.
 * @settings: the settings
 */
void settings_save(const struct settings *settings)
{
	for (ULONG i = 0; i < ARRAY_COUNT(files); i++)
	{
		FILE *file = fopen(files[i], "w");
		if (file == NULL)
			continue;
		settings_write(settings, file);
		fclose(file);
	}
}

/**
 * recent_find() - A film's place among the recent ones.
 * @settings: the settings
 * @path:     the film
 *
 * Return: its place, SETTINGS_RECENT when it is none of them.
 */
static ULONG recent_find(const struct settings *settings, const char *path)
{
	for (ULONG i = 0; i < settings_recent_count(settings); i++)
		if (strcmp(settings->recent[i].path, path) == 0)
			return i;
	return SETTINGS_RECENT;
}

/**
 * settings_recent_add() - Put a film first among the recent ones.
 * @settings: the settings
 * @path:     the film's path; one too long to keep is passed over
 * @title:    the title its playlist gives it, ISO-8859-1, cut to FILM_TITLE_SIZE; empty for none
 *
 * A film that is there already moves to the front and keeps where it was left; its title stays when @title is empty.
 * For a new film the oldest goes.
 */
void settings_recent_add(struct settings *settings, const char *path, const char *title)
{
	if (strlen(path) >= FILM_NAME_SIZE)
		return;
	ULONG place = recent_find(settings, path);
	struct settings_recent film = {0};
	if (place < SETTINGS_RECENT)
		film = settings->recent[place];
	strcpy(film.path, path);
	if (title[0] != 0)
		snprintf(film.title, sizeof(film.title), "%s", title);
	ULONG dropped = place < SETTINGS_RECENT ? place : SETTINGS_RECENT - 1; /* the entry that makes room */
	memmove(&settings->recent[1], &settings->recent[0], dropped * sizeof(settings->recent[0]));
	settings->recent[0] = film;
}

/**
 * settings_resume_get() - Where a recent film was left.
 * @settings: the settings
 * @path:     the film
 *
 * Return: the milliseconds; 0 for its start, and for a film that is none of the recent ones.
 */
ULONG settings_resume_get(const struct settings *settings, const char *path)
{
	ULONG place = recent_find(settings, path);
	return place < SETTINGS_RECENT ? settings->recent[place].resume : 0;
}

/**
 * settings_resume_set() - Keep where a recent film was left; a film that is none of them keeps nothing.
 * @settings:     the settings
 * @path:         the film
 * @milliseconds: where, 0 for its start
 */
void settings_resume_set(struct settings *settings, const char *path, ULONG milliseconds)
{
	ULONG place = recent_find(settings, path);
	if (place < SETTINGS_RECENT)
		settings->recent[place].resume = milliseconds;
}
