/* SPDX-License-Identifier: MPL-2.0 */
/*
 * gui.h - the player's front: one window with the picture above and the
 * controls below, the rest in the menus (docs/architecture.md section 11).
 */
#ifndef KINORA_GUI_H
#define KINORA_GUI_H

#include <exec/types.h>
#include <workbench/startup.h>

/* The films the player was started with: named in a shell, or the icons it was started with from the Workbench */
struct gui_setup
{
	CONST_STRPTR *files;       /* their paths and addresses, a NULL at their end; NULL for none */
	const struct WBArg *icons; /* their icons */
	LONG icon_count;           /* how many; 0 for none */
};

int gui_run(const struct gui_setup *setup);

#endif /* KINORA_GUI_H */
