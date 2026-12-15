/* SPDX-License-Identifier: MPL-2.0 */
/*
 * film_name.h - a film's name as people see it: in the windows, the menus, the requesters and
 * ARexx's answers.
 *
 * A film is opened by a path ("Work:Films/a.mkv") or by an address
 * ("http://user:password@host/live/a.m3u8").  That is its name.  A password in it is never shown.
 *
 * Plain C without Amiga calls, so that the host can test it (tests/host/film_name_test.c).
 */
#ifndef KINORA_FILM_NAME_H
#define KINORA_FILM_NAME_H

#include <stddef.h>

int film_has_password(const char *name);
size_t film_name_shown(const char *name, char *shown, size_t room);
void film_label(const char *name, const char *title, char *label, size_t room);
void film_drawer(const char *name, char *drawer, size_t room);

#endif /* KINORA_FILM_NAME_H */
