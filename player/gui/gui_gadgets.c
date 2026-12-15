/* SPDX-License-Identifier: MPL-2.0 */
/*
 * gui_gadgets.c - what Kinora's ReAction windows have in common: the gadgets more than one of them
 * has, an attribute of a gadget set, and the window's signals.
 *
 * ReAction is AmigaOS's set of classes for gadgets and windows.  A window is an object of
 * window.class, which holds a layout, which holds the gadgets.  Disposing of the window object
 * frees them all.
 */
#include <classes/window.h>
#include <gadgets/button.h>
#include <gadgets/slider.h>
#include <intuition/gadgetclass.h>
#include <libraries/gadtools.h>
#include <clib/alib_protos.h>
#include <proto/intuition.h>
#include <proto/button.h>
#include <proto/slider.h>

#include "gui_private.h"

#define LEVEL_CHARACTERS 5 /* a slider's level as it shows: up to "200 %", or "60 s" */

/**
 * button_make() - Make a button.
 * @id:   its number
 * @text: its label
 *
 * Return: the gadget, NULL without memory.
 */
struct Gadget *button_make(ULONG id, CONST_STRPTR text)
{
	return (struct Gadget *)NewObject(BUTTON_GetClass(), NULL, GA_ID, id, GA_RelVerify, TRUE, GA_Text, (ULONG)text, TAG_END);
}

/**
 * slider_make() - Make a horizontal slider.
 * @id:     its number
 * @least:  its lowest level
 * @most:   its highest level
 * @level:  the level it starts at
 * @format: how the level shows at its right: "%ld %%" for percent, "%ld s" for seconds; NULL for no level shown
 *
 * Return: the gadget, NULL without memory.
 */
struct Gadget *slider_make(ULONG id, ULONG least, ULONG most, ULONG level, CONST_STRPTR format)
{
	const struct TagItem level_shown[] = {
	    {SLIDER_LevelFormat, (ULONG)format}, {SLIDER_LevelPlace, PLACETEXT_RIGHT}, {SLIDER_LevelMaxLen, LEVEL_CHARACTERS},
	    {TAG_DONE, 0},
	};
	return (struct Gadget *)NewObject(SLIDER_GetClass(), NULL, GA_ID, id, GA_RelVerify, TRUE, SLIDER_Min, least,
	                                  SLIDER_Max, most, SLIDER_Level, level, SLIDER_Orientation, SLIDER_HORIZONTAL,
	                                  format != NULL ? TAG_MORE : TAG_DONE, (ULONG)level_shown);
}

/**
 * gadgets_made() - Whether all of a window's gadgets could be made; if one could not, the others are freed.
 * @gadgets: the gadgets by their numbers, NULL for one not made
 * @first:   the first one's number
 * @count:   one past the last one's
 *
 * Return: TRUE, FALSE when one is missing.
 */
BOOL gadgets_made(struct Gadget **gadgets, ULONG first, ULONG count)
{
	ULONG made = first;
	while (made < count && gadgets[made] != NULL)
		made++;
	if (made == count)
		return TRUE;
	for (ULONG id = first; id < count; id++)
	{
		DisposeObject((Object *)gadgets[id]); /* NULL is passed over */
		gadgets[id] = NULL;
	}
	return FALSE;
}

/**
 * gadget_set() - Set one attribute of a gadget in an open window, and draw it again where that is wanted.
 * @gadget: the gadget
 * @window: its window
 * @tag:    the attribute
 * @value:  its value
 */
void gadget_set(struct Gadget *gadget, struct Window *window, Tag tag, ULONG value)
{
	if (SetGadgetAttrs(gadget, window, NULL, tag, value, TAG_DONE) != 0)
		RefreshGList(gadget, window, NULL, 1);
}

/**
 * window_signals() - The signals a ReAction window's input comes with.
 * @window_object: the window.class object; NULL for a window not open
 *
 * Return: the signal mask, 0 for none.
 */
ULONG window_signals(Object *window_object)
{
	ULONG signals = 0;
	if (window_object != NULL)
		GetAttr(WINDOW_SigMask, window_object, &signals);
	return signals;
}

/**
 * window_raise() - Bring a window that is open already before the user: in front of the others, and active.
 * @window: the window
 */
void window_raise(struct Window *window)
{
	WindowToFront(window);
	ActivateWindow(window);
}
