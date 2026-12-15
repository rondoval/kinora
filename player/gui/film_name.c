/* SPDX-License-Identifier: MPL-2.0 */
/*
 * film_name.c - a film's name as people see it (film_name.h).
 */
#include <stdio.h>
#include <string.h>

#include "film_name.h"
#include "text.h"

#define CUT_MARK "..." /* ends a name cut to fit */

/**
 * password_find() - Find the password in an address: http://user:password@host/...
 * @name:  the film's name
 * @start: gets the ':' before the password
 * @end:   gets the '@' behind it
 *
 * Return: 1 for an address with a password.
 */
static int password_find(const char *name, const char **start, const char **end)
{
	if (!text_is_address(name, strlen(name)))
		return 0;
	const char *server = strstr(name, "//") + strlen("//"); /* "user:password@host:port" */
	size_t length = strcspn(server, "/?#");
	*start = memchr(server, ':', length);
	*end = NULL;
	for (const char *at = server; at < server + length; at++)
		if (*at == '@')
			*end = at; /* the last one: a password may hold a '@' of its own */
	return *start != NULL && *end != NULL && *start < *end; /* a ':' behind the '@' is the port's */
}

/**
 * file_at() - Where in a film's name the file's own name starts.
 * @name: the film's name
 *
 * In a path that is behind the last '/' or ':'.  In an address it is behind the last '/' of its path, and the file's
 * name has the query ("?...") with it.  Some names have no file's own name: a path that ends in a drawer, and the
 * address of many a radio ("http://host:8000/").
 *
 * Return: how many characters come before it; 0 for a name that names no file, which is then taken whole.
 */
static size_t file_at(const char *name)
{
	size_t first = 0, end = strlen(name);
	int address = text_is_address(name, end);
	if (address)
	{
		first = strcspn(name, "/") + strlen("//"); /* the host: what stands before it is no path */
		end = first + strcspn(name + first, "?#");
	}
	size_t at = end;
	while (at > first && name[at - 1] != '/' && (address || name[at - 1] != ':'))
		at--;
	return at > first && at < end ? at : 0;
}

/**
 * film_has_password() - Whether a film's name is an address with a password: the recent films never keep such a one.
 * @name: the name
 *
 * Return: 1 for http://user:password@host/...
 */
int film_has_password(const char *name)
{
	const char *start, *end;
	return password_find(name, &start, &end);
}

/**
 * film_name_shown() - A film's whole name as Kinora shows it: an address without its password.
 * @name:  the film's path or address
 * @shown: gets it, cut to fit
 * @room:  its bytes; those of @name hold every one
 *
 * Return: its characters before the cut: @room or more when it was cut.
 */
size_t film_name_shown(const char *name, char *shown, size_t room)
{
	const char *start, *end;
	if (password_find(name, &start, &end))
		return (size_t)snprintf(shown, room, "%.*s%s", (int)(start - name), name, end);
	return (size_t)snprintf(shown, room, "%s", name);
}

/**
 * film_label() - A film's short name, for a list, a menu or a requester: its title, else its file's name.
 * @name:  the film's path or address
 * @title: its title from its playlist, ISO-8859-1, empty for none
 * @label: gets it, with "..." at its end when it is cut to fit
 * @room:  its bytes
 */
void film_label(const char *name, const char *title, char *label, size_t room)
{
	size_t file = file_at(name), length;
	if (title[0] != 0)
		length = (size_t)snprintf(label, room, "%s", title);
	else if (file != 0)
		length = (size_t)snprintf(label, room, "%s", name + file);
	else
		length = film_name_shown(name, label, room);
	if (length >= room)
		strcpy(label + room - sizeof(CUT_MARK), CUT_MARK);
}

/**
 * film_drawer() - Where a film is: its drawer, or its address up to the file's name.
 * @name:   the film's path or address
 * @drawer: gets it; empty for a name that names no file
 * @room:   its bytes; those of @name hold every one
 */
void film_drawer(const char *name, char *drawer, size_t room)
{
	film_name_shown(name, drawer, room);
	size_t length = file_at(drawer);
	/* A drawer's name goes without the '/' behind it.  One that follows nothing, or another '/', is a name: "the drawer
	   above". */
	if (length > 1 && drawer[length - 1] == '/' && drawer[length - 2] != '/' && !text_is_address(drawer, strlen(drawer)))
		length--;
	drawer[length] = 0;
}
