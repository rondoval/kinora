/* SPDX-License-Identifier: MPL-2.0 */
/*
 * film_name_test.c - player/gui/film_name.c on the host: what is shown of a film's path or address, its label and its
 * drawer, and that a password in an address never is.
 *
 * Each check prints "ok" or "FAIL name: what was found"; the program returns 1 when one failed.  test_units.py builds
 * and runs it.
 */
#include <string.h>

#include "gui/film_name.h"
#include "check.h"

#define ROOM 256  /* room for the names here */
#define NARROW 16 /* a label's room that most names do not fit in */

/* A film's name, and how it is shown */
struct shown_name
{
	const char *name;   /* its path or address */
	const char *whole;  /* what is shown of it */
	const char *label;  /* its short name */
	const char *drawer; /* where it is */
};

static const struct shown_name shown_names[] = {
    {"RAM:kinora/a.mkv", "RAM:kinora/a.mkv", "a.mkv", "RAM:kinora"},
    {"RAM:a.mkv", "RAM:a.mkv", "a.mkv", "RAM:"},
    {"a.mkv", "a.mkv", "a.mkv", ""},
    {"/a.mkv", "/a.mkv", "a.mkv", "/"},
    {"//a.mkv", "//a.mkv", "a.mkv", "//"},
    {"films/a.mkv", "films/a.mkv", "a.mkv", "films"},
    {"RAM:", "RAM:", "RAM:", ""},
    {"RAM:u:p@h", "RAM:u:p@h", "p@h", "RAM:u:"}, /* no address: its '@' parts no password off */
    {"http://host:8000", "http://host:8000", "http://host:8000", ""},
    {"http://host:8000/", "http://host:8000/", "http://host:8000/", ""},
    {"http://host/?a=b/c", "http://host/?a=b/c", "http://host/?a=b/c", ""},
    {"HTTPS://host/a/b.m3u8?token=x/y:z", "HTTPS://host/a/b.m3u8?token=x/y:z", "b.m3u8?token=x/y:z", "HTTPS://host/a/"},
    {"http://user@host:80/", "http://user@host:80/", "http://user@host:80/", ""},
    {"http://user:secret@host", "http://user@host", "http://user@host", ""},
    {"http://user:se@cr:et@host:80/live", "http://user@host:80/live", "live", "http://user@host:80/"},
};

/**
 * check_text() - Check a text.
 * @name:  the check's name
 * @found: the text
 * @right: what it has to be
 */
static void check_text(const char *name, const char *found, const char *right)
{
	check(name, strcmp(found, right) == 0, found);
}

/**
 * test_names() - Each name of shown_names[]: what is shown of it, its label and its drawer.
 */
static void test_names(void)
{
	for (size_t i = 0; i < sizeof(shown_names) / sizeof(shown_names[0]); i++)
	{
		const struct shown_name *film = &shown_names[i];
		char found[ROOM];
		size_t length = film_name_shown(film->name, found, sizeof(found));
		check_text(film->name, found, film->whole);
		check("its length", length == strlen(film->whole), "not the characters shown");
		film_label(film->name, "", found, sizeof(found));
		check_text("its label", found, film->label);
		film_drawer(film->name, found, sizeof(found));
		check_text("its drawer", found, film->drawer);
	}
}

/**
 * test_labels() - A title goes before the file's name, and a label that does not fit ends in "...".
 */
static void test_labels(void)
{
	char label[NARROW];
	film_label("RAM:a.mkv", "A title", label, sizeof(label));
	check_text("a title", label, "A title");
	film_label("RAM:012345678901234", "", label, sizeof(label));
	check_text("a name that just fits", label, "012345678901234");
	film_label("RAM:0123456789012345", "", label, sizeof(label));
	check_text("a name one too long", label, "012345678901...");
	film_label("RAM:a.mkv", "0123456789012345", label, sizeof(label));
	check_text("a title one too long", label, "012345678901...");
	film_label("http://u:secret@longhost/", "", label, sizeof(label));
	check_text("an address too long", label, "http://u@lon...");
}

/**
 * test_passwords() - Which names hold a password.
 */
static void test_passwords(void)
{
	check("a password", film_has_password("http://user:secret@host/"), "not seen");
	check("a user alone", !film_has_password("http://user@host:80/"), "taken for a password");
	check("an '@' in the path", !film_has_password("http://host:80/a@b"), "taken for a password's");
	check("a path", !film_has_password("RAM:u:p@h"), "taken for an address");
}

/**
 * main() - Run the checks.
 *
 * Return: 1 when one failed, else 0.
 */
int main(void)
{
	test_names();
	test_labels();
	test_passwords();
	return failures != 0;
}
