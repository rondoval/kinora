/* SPDX-License-Identifier: MPL-2.0 */
/*
 * gui_rexx.c - the ARexx port KINORA: the messages scripts send it taken, and answered.
 *
 * What the commands do is in gui_rexx_player.c and gui_rexx_options.c; here their words are looked
 * up.  A command is answered once it is done, but for OPEN: opening a film can take seconds, so the
 * OPEN's message is kept until the film is open or has failed to open, and everything else goes on
 * meanwhile.
 */
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <rexx/storage.h>
#include <rexx/errors.h>
#include <proto/exec.h>
#include <proto/rexxsyslib.h>

#include "gui_rexx.h"

#define PORT_NAME "KINORA"
#define WORD_SIZE 32                                /* a command's word, with its NUL */
#define OPEN_ANSWER_SIZE (ENGINE_FAILURE_SIZE + 16) /* an OPEN's answer: the error's number, a space and why */

struct RxsLib *RexxSysBase;

/**
 * rexx_two_numbers() - Read the two numbers of a command's argument.
 * @argument: the numbers, blanks between them
 * @first:    gets the first, 0 when there is none
 * @second:   gets the second, 0 when there is none
 */
void rexx_two_numbers(const char *argument, LONG *first, LONG *second)
{
	char *rest = NULL;
	*first = strtol(argument, &rest, 10);
	*second = strtol(rest, NULL, 10);
}

/**
 * command_find() - The command a word names.
 * @commands: the table to look in, ended by one without a name
 * @word:     the word, in capitals
 *
 * Return: the command, NULL when the table has none of that name.
 */
static const struct rexx_command *command_find(const struct rexx_command *commands, const char *word)
{
	while (commands->name != NULL && strcmp(commands->name, word) != 0)
		commands++;
	return commands->name != NULL ? commands : NULL;
}

/**
 * command_run() - Run one command line.
 * @gui:    the front
 * @line:   the line: a word, then its argument
 * @result: gets the answer, REXX_RESULT_SIZE bytes; empty for a command that has none
 *
 * Return: TRUE, FALSE for a word that is no command.
 */
static BOOL command_run(struct gui *gui, const char *line, char *result)
{
	char word[WORD_SIZE];
	size_t length = 0;
	while (line[length] != 0 && line[length] != ' ' && length + 1 < sizeof(word))
	{
		word[length] = (char)toupper((unsigned char)line[length]);
		length++;
	}
	word[length] = 0;
	const char *argument = line + length;
	while (*argument == ' ')
		argument++;
	const struct rexx_command *command = command_find(player_commands, word);
	if (command == NULL)
		command = command_find(option_commands, word);
	if (command != NULL)
		command->run(gui, argument, result);
	return command != NULL;
}

/**
 * rexx_open() - Make the ARexx port.
 * @gui: the front
 *
 * Without rexxsyslib.library, or with the name taken by another Kinora, there is no port.
 */
void rexx_open(struct gui *gui)
{
	RexxSysBase = (struct RxsLib *)OpenLibrary((CONST_STRPTR) "rexxsyslib.library", 0);
	if (RexxSysBase == NULL)
		return;
	Forbid();
	if (FindPort((CONST_STRPTR)PORT_NAME) == NULL)
	{
		gui->rexx_port = CreateMsgPort();
		if (gui->rexx_port != NULL)
		{
			gui->rexx_port->mp_Node.ln_Name = (char *)PORT_NAME;
			AddPort(gui->rexx_port);
		}
	}
	Permit();
}

/**
 * answer() - Answer an ARexx command.
 * @message: its message
 * @code:    RC_*
 * @result:  the answer, given when the caller asked for one (RXFF_RESULT) and @code is RC_OK
 */
static void answer(struct RexxMsg *message, LONG code, const char *result)
{
	message->rm_Result1 = code;
	message->rm_Result2 = 0;
	if (code == RC_OK && (message->rm_Action & RXFF_RESULT) != 0)
		message->rm_Result2 = (LONG)CreateArgstring((CONST_STRPTR)result, strlen(result));
	ReplyMsg(&message->rm_Node);
}

/**
 * rexx_close() - Take the ARexx port away, the commands still waiting at it refused.
 * @gui: the front
 */
void rexx_close(struct gui *gui)
{
	if (gui->rexx_opening != NULL)
		answer(gui->rexx_opening, RC_FATAL, "");
	gui->rexx_opening = NULL;
	if (gui->rexx_port != NULL)
	{
		RemPort(gui->rexx_port);
		struct RexxMsg *message;
		while ((message = (struct RexxMsg *)GetMsg(gui->rexx_port)) != NULL)
			answer(message, RC_FATAL, "");
		DeleteMsgPort(gui->rexx_port);
	}
	gui->rexx_port = NULL;
	if (RexxSysBase != NULL)
		CloseLibrary((struct Library *)RexxSysBase);
	RexxSysBase = NULL;
}

/**
 * opening_keep() - Keep an OPEN's message until its film is open or has failed to open.
 * @gui:     the front
 * @message: the OPEN's message
 *
 * None is kept by now: film_play_from() has answered the one before (rexx_open_replaced()).
 */
static void opening_keep(struct gui *gui, struct RexxMsg *message)
{
	gui->rexx_opening = message;
	gui->rexx_keep = FALSE;
}

/**
 * rexx_take() - Run the commands that came to the ARexx port and answer them.
 * @gui: the front
 *
 * An OPEN whose film is being opened is answered later (rexx_open_answer()).
 */
void rexx_take(struct gui *gui)
{
	struct RexxMsg *message;
	while (gui->rexx_port != NULL && (message = (struct RexxMsg *)GetMsg(gui->rexx_port)) != NULL)
	{
		static char result[REXX_RESULT_SIZE];
		result[0] = 0;
		BOOL known = command_run(gui, (const char *)message->rm_Args[0], result);
		if (known && gui->rexx_keep)
			opening_keep(gui, message);
		else
			answer(message, known ? RC_OK : RC_ERROR, result);
	}
}

/**
 * rexx_open_answer() - Answer the OPEN that waits for its film, which is open now or has failed to open.
 * @gui:   the front
 * @error: the engine's error, 0 for none
 *
 * The answer is 0, or the error and why, as the requester says it ("-6 Kinora does not read this kind of file.").
 */
void rexx_open_answer(struct gui *gui, LONG error)
{
	if (gui->rexx_opening == NULL)
		return;
	char result[OPEN_ANSWER_SIZE] = "0";
	if (error != 0)
	{
		char reason[ENGINE_FAILURE_SIZE];
		engine_failure(gui->engine, reason, sizeof(reason));
		snprintf(result, sizeof(result), "%ld %s", (long)error, reason);
	}
	answer(gui->rexx_opening, RC_OK, result);
	gui->rexx_opening = NULL;
}

/**
 * rexx_open_replaced() - Answer the OPEN that waits with RC_WARN: another film is opened in place of its film.
 * @gui: the front
 */
void rexx_open_replaced(struct gui *gui)
{
	if (gui->rexx_opening != NULL)
		answer(gui->rexx_opening, RC_WARN, "");
	gui->rexx_opening = NULL;
}
