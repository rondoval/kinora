/* SPDX-License-Identifier: MPL-2.0 */
/*
 * engine_failure.c - why the last open failed or the film's video stopped,
 * as one sentence: what engine_failure() answers, for the front's requester
 * and the ARexx OPEN command.
 *
 * engine->error says what failed and engine->error_cause the library's word
 * on it; the table gives each pair its sentence and what follows it.
 */
#include <stdio.h>
#include <proto/dos.h>

#include "engine_private.h"

#define ARRAY_COUNT(array) (sizeof(array) / sizeof((array)[0]))
#define DETAIL_SIZE 96 /* what follows a sentence, with its NUL */
#define FAULT_SIZE 80  /* the file system's word on an IoErr(), with its NUL: within a detail */

/* What follows a reason's sentence */
enum reason_detail : UBYTE
{
	DETAIL_NONE,  /* nothing */
	DETAIL_DOS,   /* the file system's word on engine->error_cause, an IoErr() */
	DETAIL_VIDEO, /* the video stream's codec and size */
	DETAIL_CODE,  /* engine->error_cause as a number */
};

/* One reason: the failure it is for and how it is said */
struct reason
{
	LONG error;                /* the engine->error it is for: ENGINE_ERR_* */
	LONG cause;                /* the engine->error_cause it is for; 0 for any */
	const char *sentence;      /* what is said, without its full stop */
	enum reason_detail detail; /* what follows it */
};

/* The reasons, a cause's own before its error's row for any cause */
static const struct reason reasons[] = {
    {ENGINE_ERR_NOMEM,    0,                 "There was not enough memory",                                                  DETAIL_NONE},
    {ENGINE_ERR_FILE,     0,                 "The file could not be read",                                                   DETAIL_DOS},
    {ENGINE_ERR_FORMAT,   0,                 "Kinora does not read this kind of file",                                       DETAIL_NONE},
    {ENGINE_ERR_NOSTREAM, 0,                 "Kinora decodes neither its video nor its sound",                               DETAIL_NONE},
    {ENGINE_ERR_VIDEO,    VCERR_UNSUPPORTED, "Its video is more than the decoder can do",                                    DETAIL_VIDEO},
    {ENGINE_ERR_VIDEO,    VCERR_NOBACKEND,   "No decoder takes its video",                                                   DETAIL_VIDEO},
    {ENGINE_ERR_VIDEO,    VCERR_DEVMEM,      "The VideoCore has no memory left for its video; raise gpu_mem in config.txt", DETAIL_NONE},
    {ENGINE_ERR_VIDEO,    VCERR_NOMEM,       "There was not enough memory for its video",                                    DETAIL_NONE},
    {ENGINE_ERR_VIDEO,    VCERR_STREAM,      "Its video breaks the standard or is damaged",                                  DETAIL_VIDEO},
    {ENGINE_ERR_VIDEO,    0,                 "Its video decoder failed",                                                     DETAIL_CODE},
};

/**
 * reason_for() - The reason said for a failure.
 * @error: ENGINE_ERR_*
 * @cause: the library's word on it
 *
 * Return: the reason, NULL for a failure the table does not know.
 */
static const struct reason *reason_for(LONG error, LONG cause)
{
	for (ULONG i = 0; i < ARRAY_COUNT(reasons); i++)
		if (reasons[i].error == error && (reasons[i].cause == 0 || reasons[i].cause == cause))
			return &reasons[i];
	return NULL;
}

/**
 * fault_write() - Write the file system's word on an IoErr() code, after a colon.
 * @code: the code
 * @text: gets ": " and the message; left as it is for code 0
 * @room: its bytes
 */
static void fault_write(LONG code, char *text, ULONG room)
{
	char fault[FAULT_SIZE];
	LONG length = Fault(code, NULL, (STRPTR)fault, sizeof(fault)); /* 0 for code 0 */
	if (length > 0 && fault[length - 1] == '\n')
		fault[--length] = 0; /* a code without a message: "Error code <n>\n" */
	if (length > 0)
		snprintf(text, room, ": %s", fault);
}

/**
 * detail_write() - Write what follows a reason's sentence.
 * @engine: the engine
 * @detail: what to write
 * @text:   gets it, empty for nothing
 * @room:   its bytes
 */
static void detail_write(const struct engine *engine, enum reason_detail detail, char *text, ULONG room)
{
	const struct DMXStream *stream = &engine->video_stream;
	text[0] = 0;
	switch (detail)
	{
	case DETAIL_DOS:
		fault_write(engine->error_cause, text, room);
		break;
	case DETAIL_VIDEO:
		if (stream->Width != 0 && stream->Height != 0)
			snprintf(text, room, ": %s, %lux%lu", video_codec_name(stream->Codec), (unsigned long)stream->Width,
			         (unsigned long)stream->Height);
		else
			snprintf(text, room, ": %s", video_codec_name(stream->Codec));
		break;
	case DETAIL_CODE:
		if (engine->error_cause != 0)
			snprintf(text, room, " (error %ld)", (long)engine->error_cause);
		break;
	case DETAIL_NONE:
		break;
	}
}

/**
 * failure_write() - Write why the last open failed or the film's video stopped, as one sentence.
 * @engine: the engine
 * @text:   gets the sentence, empty while nothing failed
 * @room:   its bytes; ENGINE_FAILURE_SIZE holds every one
 */
void failure_write(const struct engine *engine, char *text, ULONG room)
{
	if (room == 0)
		return;
	text[0] = 0;
	if (engine->error == 0)
		return;
	const struct reason *reason = reason_for(engine->error, engine->error_cause);
	if (reason == NULL)
	{
		snprintf(text, room, "Kinora's error %ld.", (long)engine->error);
		return;
	}
	char detail[DETAIL_SIZE];
	detail_write(engine, reason->detail, detail, sizeof(detail));
	snprintf(text, room, "%s%s.", reason->sentence, detail);
}
