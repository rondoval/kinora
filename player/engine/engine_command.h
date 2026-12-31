/* SPDX-License-Identifier: MPL-2.0 */
/*
 * engine_command.h - the messages the front sends the engine's task.
 *
 * Each call of engine.h is one command: engine.c fills in a message and waits until it comes back
 * with the answer, engine_task.c takes it from the engine's port, and engine_command.c carries it
 * out.  As the front waits meanwhile, what a command points to is the front's own memory.
 */
#ifndef KINORA_ENGINE_COMMAND_H
#define KINORA_ENGINE_COMMAND_H

#include <exec/ports.h>

#include "engine.h"

/* What the front asks for */
enum engine_command
{
	COMMAND_OPEN,
	COMMAND_CLOSE,
	COMMAND_PLAY,
	COMMAND_SEEK,
	COMMAND_VOLUME,
	COMMAND_PLACE,
	COMMAND_STATUS,
	COMMAND_TRACKS,
	COMMAND_SELECT,
	COMMAND_UNIT,
	COMMAND_SUBTITLE_FILE,
	COMMAND_SUBTITLE_FONT,
	COMMAND_SUBTITLE_LOOK,
	COMMAND_CHAPTERS,
	COMMAND_DELAYS,
	COMMAND_ASPECT,
	COMMAND_STATISTICS,
	COMMAND_FAILURE,
	COMMAND_NETWORK,
	COMMAND_SCREEN,
	COMMAND_OVERLAY,
	COMMAND_LANGUAGES,
	COMMAND_PLAYLIST,
	COMMAND_END, /* end the task.  The last: the commands before it index engine_command.c's table */
};

/* What a command carries: the member named for it */
union engine_arguments
{
	struct engine *engine; /* the start message: the engine the task serves */
	struct
	{
		CONST_STRPTR name;                 /* the file */
		const struct display_place *place; /* the box for its pictures */
		VCTime from;                       /* where it starts */
		BOOL keep_playlist;                /* keep a playlist the address answers with for the front */
	} open; /* COMMAND_OPEN */
	BOOL play;                         /* COMMAND_PLAY: run, else stand still */
	struct
	{
		VCTime time; /* where to */
		BOOL exact;  /* to the time itself, not to the key frame at or before it */
	} seek; /* COMMAND_SEEK */
	ULONG volume;                      /* COMMAND_VOLUME: 0 to AUDIO_VOLUME_FULL */
	const struct display_place *place; /* COMMAND_PLACE: the new box, NULL for none */
	struct engine_status *status;      /* COMMAND_STATUS: filled in */
	struct
	{
		struct engine_track *list; /* filled in */
		ULONG room;                /* how many it holds */
	} tracks; /* COMMAND_TRACKS */
	struct
	{
		enum engine_track_kind kind; /* audio or subtitle */
		LONG track;                  /* the track's stream, ENGINE_TRACK_OFF or ENGINE_TRACK_FILE */
	} select; /* COMMAND_SELECT */
	struct
	{
		ULONG number; /* the ahi.device unit */
		BOOL shared;  /* share it with other programs */
	} unit; /* COMMAND_UNIT */
	CONST_STRPTR subtitle_file; /* COMMAND_SUBTITLE_FILE: the SubRip file */
	CONST_STRPTR subtitle_font; /* COMMAND_SUBTITLE_FONT: the font file */
	struct
	{
		ULONG size;     /* the font's size in percent of the normal one */
		ULONG distance; /* the gap from the frame's edge, in percent of its rows */
	} subtitle_look; /* COMMAND_SUBTITLE_LOOK */
	struct
	{
		struct engine_chapter *list; /* filled in */
		ULONG room;                  /* how many it holds */
	} chapters; /* COMMAND_CHAPTERS */
	struct
	{
		VCTime audio;     /* the sound behind the picture by this much */
		VCTime subtitles; /* the subtitles behind it by this much */
	} delays; /* COMMAND_DELAYS */
	struct VCRational aspect; /* COMMAND_ASPECT: the shape to show the picture in */
	struct
	{
		BOOL panel; /* draw the panel into the pictures */
		char *text; /* gets the statistics as text; NULL for none */
		ULONG room; /* its bytes */
	} statistics; /* COMMAND_STATISTICS */
	struct
	{
		char *text; /* gets the sentence */
		ULONG room; /* its bytes */
	} failure; /* COMMAND_FAILURE */
	struct
	{
		ULONG read_ahead; /* seconds */
		BOOL trust_all;   /* accept a server certificate that does not verify */
	} network; /* COMMAND_NETWORK */
	struct
	{
		ULONG width;  /* the full screen's pixels */
		ULONG height; /* and rows */
	} screen; /* COMMAND_SCREEN */
	BOOL overlay; /* COMMAND_OVERLAY: the front may name the display's overlay as the pictures' place */
	struct
	{
		CONST_STRPTR audio;     /* the audio track's languages preferred */
		CONST_STRPTR subtitles; /* the subtitles' */
	} languages; /* COMMAND_LANGUAGES */
	char **playlist; /* COMMAND_PLAYLIST: gets the playlist kept, NULL for none */
};

/* One command and its answer */
struct engine_message
{
	struct Message message;      /* Exec's part */
	enum engine_command command; /* what to do */
	LONG result;                 /* the answer: 0 or ENGINE_ERR_*; how many were listed for TRACKS and CHAPTERS */
	union engine_arguments with; /* what the command carries */
};

void command_do(struct engine *engine, struct engine_message *message);

#endif /* KINORA_ENGINE_COMMAND_H */
