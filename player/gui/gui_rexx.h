/* SPDX-License-Identifier: MPL-2.0 */
/*
 * gui_rexx.h - ARexx's commands, as the port (gui_rexx.c) and the units that do them share them.
 *
 * A command is a word and what follows it, its argument.  Each has a function here run_<word>(),
 * which does it and writes the answer; the script gets that as its variable RESULT.  A command
 * without an answer leaves the result empty.
 *
 *   gui_rexx_player.c   the player, the film and the playlist: player_commands[]
 *   gui_rexx_options.c  how films are played (gui_options.c): option_commands[]
 *
 * README.md lists the commands for the user.  Scripts and the hardware tests (tests/hw) read the
 * answers: their form stays as it is.  Titles in them are ISO-8859-1.
 */
#ifndef KINORA_GUI_REXX_H
#define KINORA_GUI_REXX_H

#include "gui_private.h"

#define REXX_RESULT_SIZE 65536 /* an answer, with its NUL: the most an ARexx string holds; PLAYLIST's is the longest */

/* One command */
struct rexx_command
{
	const char *name; /* its word, in capitals; NULL ends a table */
	void (*run)(struct gui *gui, const char *argument, char *result); /* what does it; result holds REXX_RESULT_SIZE bytes */
};

extern const struct rexx_command player_commands[];
extern const struct rexx_command option_commands[];

void rexx_two_numbers(const char *argument, LONG *first, LONG *second);

#endif /* KINORA_GUI_REXX_H */
