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
#include <string.h>
#include <proto/dos.h>

#include "engine_private.h"

#define DETAIL_SIZE 96 /* what follows a sentence, with its NUL */
#define FAULT_SIZE 80  /* the file system's word on an IoErr(), with its NUL: within a detail */
#define HOST_SIZE 64   /* a host's name as said, with its NUL: cut to fit */
#define HTTP_UNAUTHORIZED 401
#define HTTP_FORBIDDEN 403
#define HTTP_NOT_FOUND 404

/* What follows a reason's sentence */
enum reason_detail : UBYTE
{
	DETAIL_NONE,  /* nothing */
	DETAIL_DOS,   /* the file system's word on engine->error_cause, an IoErr() */
	DETAIL_VIDEO, /* the video stream's codec and size */
	DETAIL_CODE,  /* engine->error_cause as a number */
	DETAIL_HOST,  /* the host of the film's address */
	DETAIL_HTTP,  /* engine->error_cause, an HTTP status */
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
    {ENGINE_ERR_ENDED,    0,                 "Its opening was ended",                                                        DETAIL_NONE},
    {ENGINE_ERR_PLAYLIST, 0,                 "The playlist at the address names nothing to play",                            DETAIL_NONE},
    {ENGINE_ERR_FILE,     0,                 "The file could not be read",                                                   DETAIL_DOS},
    {ENGINE_ERR_FORMAT,   0,                 "Kinora does not read this kind of file",                                       DETAIL_NONE},
    {ENGINE_ERR_SEEK,     0,                 "Its index is at its end, but the server sends files only from the start",      DETAIL_NONE},
    {ENGINE_ERR_NOSTREAM, 0,                 "Kinora decodes neither its video nor its sound",                               DETAIL_NONE},
    {ENGINE_ERR_VIDEO,    VCERR_UNSUPPORTED, "Its video is more than the decoder can do",                                    DETAIL_VIDEO},
    {ENGINE_ERR_VIDEO,    VCERR_NOBACKEND,   "No decoder takes its video",                                                   DETAIL_VIDEO},
    {ENGINE_ERR_VIDEO,    VCERR_DEVMEM,      "The VideoCore has no memory left for its video; raise gpu_mem in config.txt", DETAIL_NONE},
    {ENGINE_ERR_VIDEO,    VCERR_NOMEM,       "There was not enough memory for its video",                                    DETAIL_NONE},
    {ENGINE_ERR_VIDEO,    VCERR_STREAM,      "Its video breaks the standard or is damaged",                                  DETAIL_VIDEO},
    {ENGINE_ERR_VIDEO,    0,                 "Its video decoder failed",                                                     DETAIL_CODE},
    {ENGINE_ERR_NETWORK,  DMXNE_STACK,       "No TCP/IP stack is running",                                                   DETAIL_NONE},
    {ENGINE_ERR_NETWORK,  DMXNE_AMISSL,      "Films over the network need AmiSSL 6.1 or later",                              DETAIL_NONE},
    {ENGINE_ERR_NETWORK,  DMXNE_HOST,        "No host of that name was found",                                               DETAIL_HOST},
    {ENGINE_ERR_NETWORK,  DMXNE_CONNECT,     "The server could not be reached",                                              DETAIL_HOST},
    {ENGINE_ERR_NETWORK,  DMXNE_TIMEOUT,     "The server did not answer in time",                                            DETAIL_HOST},
    {ENGINE_ERR_NETWORK,  DMXNE_CLOSED,      "The connection to the server broke",                                           DETAIL_HOST},
    {ENGINE_ERR_NETWORK,  DMXNE_REDIRECTS,   "The server sent Kinora on too many times",                                     DETAIL_HOST},
    {ENGINE_ERR_NETWORK,  DMXNE_PROTOCOL,    "The address is not http:// or https://, or the server's answer is no HTTP",   DETAIL_NONE},
    {ENGINE_ERR_NETWORK,  DMXNE_TLS,         "The secure connection to the server failed",                                   DETAIL_HOST},
    {ENGINE_ERR_NETWORK,  DMXNE_CERTIFICATE, "The server's certificate does not verify; the settings can let it through",    DETAIL_NONE},
    {ENGINE_ERR_NETWORK,  DMXNE_PLAYLIST,    "The playlist holds nothing that plays",                                        DETAIL_NONE},
    {ENGINE_ERR_NETWORK,  HTTP_UNAUTHORIZED, "The server asks for a user name and password",                                 DETAIL_NONE},
    {ENGINE_ERR_NETWORK,  HTTP_FORBIDDEN,    "The server refuses it",                                                        DETAIL_NONE},
    {ENGINE_ERR_NETWORK,  HTTP_NOT_FOUND,    "The server has no such film",                                                  DETAIL_NONE},
    {ENGINE_ERR_NETWORK,  0,                 "The server answered with error",                                               DETAIL_HTTP},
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
 * host_write() - Write the host of the film's address, after a colon.
 * @name: the film's address: "http://user:password@host:port/path", the user, the password and the port optional
 * @text: gets ": " and the host; left as it is for an address without one
 * @room: its bytes
 *
 * A password can contain an "@" itself, so the host starts after the last one.
 */
static void host_write(const char *name, char *text, ULONG room)
{
	const char *start = strstr(name, "//");
	if (start == NULL)
		return;
	start += 2;
	const char *end = start + strcspn(start, "/?#");
	for (const char *at = start; at < end; at++)
	{
		if (*at == '@')
			start = at + 1;
	}
	char host[HOST_SIZE];
	snprintf(host, sizeof(host), "%.*s", (int)strcspn(start, ":/?#"), start);
	if (host[0] != 0)
		snprintf(text, room, ": %s", host);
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
	case DETAIL_HOST:
		host_write(engine->film_name, text, room);
		break;
	case DETAIL_HTTP:
		snprintf(text, room, " %ld", (long)engine->error_cause);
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
