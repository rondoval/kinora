/* SPDX-License-Identifier: MPL-2.0 */
/*
 * Kinora - a film player for AmigaOS 3.2 on a PiStorm with Emu68.
 *
 *   Kinora FILE/M
 *
 * The files are played one after the other.
 */
#include <stdio.h>
#include <dos/dos.h>
#include <dos/rdargs.h>
#include <exec/libraries.h>
#include <workbench/startup.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/intuition.h>
#include <proto/graphics.h>

#include "engine/clock.h"
#include "engine/trace.h"
#include "gui/gui.h"
#include "array_count.h"

unsigned long __stack = 65536; /* ReAction and the ASL requester want more than a shell's default */

static const char version_cookie[] __attribute__((used)) = "$VER: Kinora " KINORA_VERSION_TEXT " " KINORA_DATE;
static const char template[] = "FILE/M";

enum
{
	ARG_FILE,
	ARG_COUNT
};

/* The libraries' bases, which the calls into them are made through */
struct IntuitionBase *IntuitionBase;
struct GfxBase *GfxBase;
struct Library *GadToolsBase;
struct Library *AslBase;
struct Library *P96Base;
struct Library *VideoCodecBase;
struct Library *DemuxerBase;
struct Library *AudioCodecBase;
struct Library *IFFParseBase;
struct Library *WindowBase;
struct Library *LayoutBase;
struct Library *SpaceBase;
struct Library *ButtonBase;
struct Library *SliderBase;
struct Library *StringBase;
struct Library *ListBrowserBase;
struct Library *ChooserBase;
struct Library *CheckBoxBase;
struct Library *GetFileBase;
struct Library *GetScreenModeBase;
struct Library *LabelBase;

/* A library the player needs */
struct needed_library
{
	struct Library **base; /* where its base goes */
	const char *name;      /* its name */
	ULONG version;         /* the lowest version that will do */
};

static const struct needed_library libraries[] = {
    {(struct Library **)&IntuitionBase, "intuition.library", 44},
    {(struct Library **)&GfxBase, "graphics.library", 40},
    {&GadToolsBase, "gadtools.library", 40},
    {&AslBase, "asl.library", 40},
    {&IFFParseBase, "iffparse.library", 39},
    {&P96Base, "Picasso96API.library", 2},
    {&WindowBase, "window.class", 44},
    {&LayoutBase, "gadgets/layout.gadget", 44},
    {&SpaceBase, "gadgets/space.gadget", 44},
    {&ButtonBase, "gadgets/button.gadget", 44},
    {&SliderBase, "gadgets/slider.gadget", 44},
    {&StringBase, "gadgets/string.gadget", 44},
    {&ListBrowserBase, "gadgets/listbrowser.gadget", 44},
    {&ChooserBase, "gadgets/chooser.gadget", 44},
    {&CheckBoxBase, "gadgets/checkbox.gadget", 44},
    {&GetFileBase, "gadgets/getfile.gadget", 44},
    {&GetScreenModeBase, "gadgets/getscreenmode.gadget", 44},
    {&LabelBase, "images/label.image", 44},
    {&VideoCodecBase, "videocodec.library", 0},
    {&DemuxerBase, "demuxer.library", 0},
    {&AudioCodecBase, "audiocodec.library", 0},
};

/**
 * libraries_close() - Close the libraries that are open.
 */
static void libraries_close(void)
{
	for (ULONG i = 0; i < ARRAY_COUNT(libraries); i++)
	{
		if (*libraries[i].base != NULL)
			CloseLibrary(*libraries[i].base);
		*libraries[i].base = NULL;
	}
}

/**
 * libraries_open() - Open every library the player needs.
 *
 * Return: TRUE, FALSE when one is missing; its name is printed.
 */
static BOOL libraries_open(void)
{
	for (ULONG i = 0; i < ARRAY_COUNT(libraries); i++)
	{
		*libraries[i].base = OpenLibrary((CONST_STRPTR)libraries[i].name, libraries[i].version);
		if (*libraries[i].base == NULL)
		{
			printf("Kinora needs %s version %lu\n", libraries[i].name, (unsigned long)libraries[i].version);
			return FALSE;
		}
	}
	return TRUE;
}

/**
 * main() - Read the arguments, open the libraries and run the player.
 * @argc: the argument count; 0 when started from the Workbench
 * @argv: the Workbench's start-up message then; else the arguments, read with ReadArgs() instead
 *
 * Return: RETURN_OK, or RETURN_FAIL for bad arguments, a missing library or a window that does not open.
 */
int main(int argc, char **argv)
{
	LONG args[ARG_COUNT] = {0};
	struct RDArgs *parsed = argc != 0 ? ReadArgs((CONST_STRPTR)template, args, NULL) : NULL;
	if (argc != 0 && parsed == NULL)
	{
		PrintFault(IoErr(), (CONST_STRPTR) "Kinora");
		return RETURN_FAIL;
	}
	struct gui_setup setup = {0};
	int result = RETURN_FAIL;
	if (libraries_open() && TRACE_OPEN() && clock_open())
	{
		if (argc == 0)
		{
			const struct WBStartup *startup = (const struct WBStartup *)argv;
			setup.icons = startup->sm_ArgList + 1; /* the first one is the program's own */
			setup.icon_count = startup->sm_NumArgs - 1;
		}
		else
			setup.files = (CONST_STRPTR *)args[ARG_FILE];
		result = gui_run(&setup);
	}
	clock_close();
	libraries_close();
	if (parsed != NULL)
		FreeArgs(parsed);
	return result;
}
