/* SPDX-License-Identifier: MPL-2.0 */
/*
 * gui_private.h - the front's own structures, and what its units call in each other.
 *
 * The front and its windows:
 *
 *   gui.c                  the front started, its event loop, its end
 *   gui_controls.c         the controls, in the player's window and in the strip over a full screen: made, brought up to
 *                          the film, and what their gadgets do
 *   gui_input.c            what the keys and the clicks on the picture do
 *   gui_menu.c             the menus, made again whenever the film, its tracks or the recent films change
 *   gui_place.c            where the picture goes, the window's box or the full screen, and whether onto the display's overlay
 *   gui_screen.c           full screen: the screen, and the strip shown over the picture's foot while the pointer moves
 *   gui_playlist_window.c  the playlist window
 *   gui_settings_window.c  the settings window
 *   gui_ask.c              the requesters the user asks for and Kinora waits in: the files to open, an address, a time
 *   gui_requester.c        the requesters nothing waits in: why a film did not open, About, where to go on
 *   gui_gadgets.c          what the ReAction windows have in common
 *
 * What the user plays, and how:
 *
 *   gui_film.c             the film that is open: how it is opened, what comes after it, where it was left
 *   gui_tracks.c           its tracks and chapters
 *   gui_options.c          how films are played: each thing the user can set, noted here and told the engine
 *
 * Where commands come from besides the windows:
 *
 *   gui_rexx.c             the ARexx port; its commands are in the next two (gui_rexx.h)
 *   gui_rexx_player.c      the commands for the player, the film and the playlist
 *   gui_rexx_options.c     the commands for what gui_options.c sets
 *   gui_wb.c               icons dropped on the windows
 *
 * Beside them, knowing nothing of the front:
 *
 *   gui_playlist.c         the films to play, one after the other
 *   film_name.c            a film's path or address as people see it (film_name.h)
 *   settings.c             what is remembered between runs, and its file (settings.h)
 *
 * The front's task only sends the engine commands (engine.h) and asks it
 * four times a second where the film is.
 */
#ifndef KINORA_GUI_PRIVATE_H
#define KINORA_GUI_PRIVATE_H

#include <exec/ports.h>
#include <intuition/intuition.h>
#include <intuition/classusr.h>
#include <libraries/asl.h>
#include <libraries/gadtools.h>
#include <utility/hooks.h>
#include <workbench/startup.h>
#include <exec/lists.h>

#include "gui.h"
#include "time_units.h"
#include "film_name.h"
#include "settings.h"
#include "../film_time.h"
#include "../wake_timer.h"
#include "../engine/engine.h"
#include "../subtitles/subtitles.h" /* SUBTITLE_SIZE_ and SUBTITLE_DISTANCE_: the limits of their look */

#define STATUS_SIZE 96        /* the status line, with its NUL */
#define WINDOW_TITLE_SIZE 300 /* the player's window's title: "Kinora: ", a station's name and a title, with its NUL */
#define PATH_SIZE 512         /* a file's path as a requester or the Workbench gives it, with its NUL */
#define MENU_LABEL_SIZE 80    /* a menu item's text, with its NUL */
#define PLAYLIST_FILMS 256u   /* the films a playlist holds */

/* Keys by their raw codes: a raw code is a key's place on the keyboard, whatever the keymap puts there */
#define RAWKEY_I 0x17
#define RAWKEY_A 0x20
#define RAWKEY_S 0x21
#define RAWKEY_F 0x23
#define RAWKEY_L 0x28
#define RAWKEY_SPACE 0x40
#define RAWKEY_RETURN 0x44
#define RAWKEY_ESCAPE 0x45
#define RAWKEY_DELETE 0x46
#define RAWKEY_PAGE_UP 0x48
#define RAWKEY_PAGE_DOWN 0x49
#define RAWKEY_RIGHT 0x4E
#define RAWKEY_LEFT 0x4F

/* The controls' gadgets */
enum gadget_id
{
	GID_PICTURE = 1,
	GID_SEEK,
	GID_PREVIOUS,
	GID_PLAY,
	GID_STOP,
	GID_NEXT,
	GID_VOLUME,
	GID_STATUS,
	GID_COUNT
};

/* The settings window's gadgets */
enum setting_gadget
{
	SETTING_UNIT = 1,
	SETTING_SHARED,
	SETTING_FONT,
	SETTING_FONT_OWN,
	SETTING_SIZE,
	SETTING_DISTANCE,
	SETTING_AS_WORKBENCH,
	SETTING_MODE,
	SETTING_OVERLAY,
	SETTING_READ_AHEAD,
	SETTING_TRUST_ALL,
	SETTING_AUDIO_LANGUAGES,
	SETTING_SUBTITLE_LANGUAGES,
	SETTING_SAVE,
	SETTING_CANCEL,
	SETTING_COUNT
};

/* The playlist window's gadgets */
enum list_gadget
{
	LIST_FILMS = 1,
	LIST_ADD,
	LIST_REMOVE,
	LIST_UP,
	LIST_DOWN,
	LIST_CLEAR,
	LIST_COUNT
};

/* Where the Workbench says icons were dropped (AppMessage.am_ID) */
enum drop_place
{
	DROP_PLAYER,   /* the player's window: they replace the playlist and the first plays */
	DROP_PLAYLIST, /* the playlist window: they go behind its films */
};

/* A window with the controls: the player's window, or the strip shown over a full screen's foot */
struct controls
{
	Object *window_object;             /* the window.class object, NULL while there is none */
	struct Window *window;             /* its window while open */
	struct Gadget *gadgets[GID_COUNT]; /* its gadgets by their numbers; the strip has no picture box */
	char status[STATUS_SIZE];          /* its status line's text */
	ULONG volume;                      /* where its volume slider stands */
	CONST_STRPTR play_label;           /* the play button's label: "Play" while the film stands still, "Pause" while it plays */
};

/* One film of the playlist */
struct playlist_film
{
	char *name;  /* its path or address, shorter than FILM_NAME_SIZE; one allocation with its title */
	char *title; /* the title its playlist gives it, ISO-8859-1, as the screen's fonts are; empty for none */
	BOOL listed; /* it is an entry of a playlist (a file's or an address's), not a film the user named: when its address
	                answers with another playlist, demuxer.library plays that one's first film (gui_playlist.c) */
};

/* The films to play */
struct playlist
{
	struct playlist_film films[PLAYLIST_FILMS]; /* in their order */
	ULONG count;                                /* how many */
	ULONG current;                              /* the one open; with open_gone, where it stood */
	BOOL open_gone;                             /* the open film was taken out: the one at current is the next */
	ULONG changes;                              /* counts every change, for the playlist window to follow */
};

/* The settings window, while open */
struct settings_window
{
	Object *window_object;                /* the window.class object, NULL while closed */
	struct Window *window;                /* its window while open */
	struct Gadget *gadgets[SETTING_COUNT]; /* its gadgets by their numbers */
	struct settings before;               /* the settings as it found them: Cancel puts them back */
	struct Hook mode_filter;              /* keeps the screen mode requester to the modes the full screen can be in */
	char font_path[PATH_SIZE];            /* the font file its gadget shows, kept while it shows it */
};

/* The playlist window, while open */
struct playlist_window
{
	Object *window_object;              /* the window.class object, NULL while closed */
	struct Window *window;              /* its window while open */
	struct Gadget *gadgets[LIST_COUNT]; /* its gadgets by their numbers */
	struct List lines;                  /* the list browser's nodes, a film each */
	ULONG shown_changes;                /* the playlist's changes the lines were made at */
	LONG selected;                      /* the film selected, -1 for none */
	struct AppWindow *drop_window;      /* the window as one icons can be dropped on */
};

/* The question whether to go on where a film was left, while its requester is up (gui_requester.c) */
struct resume_question
{
	BOOL asked;                /* it is up */
	ULONG index;               /* the film's place in the playlist when it was asked */
	ULONG left_at;             /* where the film was left, in milliseconds */
	char name[FILM_NAME_SIZE]; /* the film's path or address */
};

/* The front */
struct gui
{
	/* The engine */
	struct engine *engine;       /* the engine */
	BYTE engine_signal;          /* what the engine signals the front's task with */

	/* The player's window and its menus */
	struct controls player;      /* the player's window */
	struct Menu *menus;          /* the window's menus */
	APTR visual_info;            /* for making them */
	struct NewMenu *new_menus;   /* what they are made from */
	char (*labels)[MENU_LABEL_SIZE]; /* their items' texts, copied */
	struct FileRequester *film_requester;     /* the Open requester, kept for its drawer */
	struct FileRequester *subtitle_requester; /* the subtitle file's */
	ULONG click_seconds;          /* when the picture was last clicked, for telling a double click; 0 for not lately */
	ULONG click_micros;           /* and the microseconds of that */
	BOOL quit;                    /* the window was asked to close */

	/* The picture on the display's overlay (gui_place.c) */
	BOOL overlay_refused;         /* this film's decoder has no frames the overlay shows: not tried again for this film,
	                                 in the window or on the full screen */
	BOOL box_overlay;             /* the window's box shows the picture on the overlay; else the picture is copied into the window */
	ULONG box_clear_ticks;        /* ticks in a row in which the box could have gone onto the overlay */

	/* The full screen */
	struct Screen *screen;        /* the full screen while the picture is on it, else NULL */
	struct Window *screen_window; /* the window on it that takes the keys and the pointer's moves */
	BOOL screen_overlay;          /* the picture is on the display's overlay over it, and it is one picture tall */
	struct controls strip;        /* the controls over a full screen's foot, while shown */
	ULONG screen_width;           /* the screen's visible pixels */
	ULONG screen_height;          /* and rows */
	WORD pointer_x;               /* where the pointer last was on it */
	WORD pointer_y;               /* and how far down */
	ULONG strip_idle_ticks;       /* ticks since the pointer last moved or a control was used over the full screen */
	char screen_refused[DISPLAY_REFUSAL_SIZE]; /* why the last full screen asked for was refused, as the requester says
	                                              it; empty when it was not */

	/* The tick, and what it keeps going */
	struct wake_timer tick;      /* runs out every TICK_MICROSECONDS */

	/* Where else commands come from */
	struct MsgPort *rexx_port;    /* the ARexx port, NULL when another Kinora has the name */
	struct RexxMsg *rexx_opening; /* an ARexx OPEN that waits for its film to be open or to fail; NULL for none */
	BOOL rexx_keep;               /* the command just run was an OPEN that waits: its message goes to rexx_opening */
	struct MsgPort *drop_port;    /* where the Workbench says what was dropped on the window */
	struct AppWindow *drop_window; /* the window as one icons can be dropped on */

	/* The other windows */
	struct settings_window settings_window; /* the settings window */
	struct playlist_window playlist_window; /* the playlist window */

	/* The films and the one that is open */
	struct playlist playlist;     /* the films */
	struct engine_track tracks[ENGINE_TRACKS]; /* the open film's tracks, their titles in ISO-8859-1 (tracks_take()) */
	ULONG track_count;            /* how many */
	struct engine_chapter chapters[ENGINE_CHAPTERS]; /* its chapters, their titles too (chapters_take()) */
	ULONG chapter_count;          /* how many */
	LONG error_seen;              /* the engine's error (engine_status.error) the front last looked at; a change is told */
	char film_name[FILM_NAME_SIZE];   /* the film the front last opened: its path or address */
	char film_title[FILM_TITLE_SIZE]; /* its title from its playlist, ISO-8859-1; empty for none */
	BOOL film_opening;            /* what came of opening it is still to be seen (film_advance()) */
	char window_title[WINDOW_TITLE_SIZE]; /* the player's window's title: Intuition keeps the pointer, not the text */
	struct Window *requester;     /* the requester that is up (gui_requester.c), NULL for none */
	struct resume_question question; /* what it asks, when it is the question where to start a film */

	/* How it is played */
	struct settings settings;     /* what is remembered between runs */
	LONG aspect_width;            /* the shape the picture is shown in: 0 for the film's own, DISPLAY_ASPECT_FILL to stretch */
	LONG aspect_height;           /* to this height */
	LONG audio_delay;             /* milliseconds the sound is put behind the picture */
	LONG subtitle_delay;          /* milliseconds the subtitles are */
	BOOL statistics_on;           /* the statistics panel is drawn into the picture */
	BOOL film_playing;            /* the film played when the front last looked (film_follow()); the full screen's pointer hides while it does */
};

/* gui.c */
void film_follow(struct gui *gui);

/* gui_controls.c */
BOOL controls_make(struct controls *controls, struct Screen *screen, ULONG volume);
void controls_free(struct controls *controls);
void controls_follow(struct controls *controls, const struct engine_status *status, ULONG volume);
void controls_input_take(struct gui *gui, struct controls *controls);

/* gui_place.c */
void picture_box(struct gui *gui, struct display_place *place);
void picture_place(struct gui *gui, struct display_place *place);
BOOL picture_on_overlay(const struct gui *gui);
BOOL overlay_wanted(const struct gui *gui);
void place_for_film(struct gui *gui, struct display_place *place);
void picture_to_box(struct gui *gui);
void box_overlay_tick(struct gui *gui);
void box_overlay_follow(struct gui *gui, const struct engine_status *status);

/* gui_input.c */
void key_used(struct gui *gui, ULONG code);
void window_clicked(struct gui *gui, UWORD code);
BOOL click_doubled(struct gui *gui);

/* gui_gadgets.c */
struct Gadget *button_make(ULONG id, CONST_STRPTR text);
struct Gadget *slider_make(ULONG id, ULONG least, ULONG most, ULONG level, CONST_STRPTR format);
BOOL gadgets_made(struct Gadget **gadgets, ULONG first, ULONG count);
void gadget_set(struct Gadget *gadget, struct Window *window, Tag tag, ULONG value);
ULONG window_signals(Object *window_object);
void window_raise(struct Window *window);

/* gui_options.c */
void volume_set(struct gui *gui, ULONG volume);
void unit_set(struct gui *gui, ULONG unit, BOOL shared);
void aspect_set(struct gui *gui, LONG width, LONG height);
void delays_set(struct gui *gui, LONG audio, LONG subtitles);
void statistics_toggle(struct gui *gui);
BOOL font_file(CONST_STRPTR name, char *path);
LONG font_set(struct gui *gui, CONST_STRPTR name);
void font_set_again(struct gui *gui, CONST_STRPTR name);
void look_set(struct gui *gui, ULONG size, ULONG distance);
void languages_set(struct gui *gui, enum engine_track_kind kind, CONST_STRPTR languages);
void network_set(struct gui *gui, ULONG read_ahead, BOOL trust_all);
void overlay_set(struct gui *gui, BOOL overlay);

/* gui_tracks.c */
void tracks_take(struct gui *gui);
void chapters_take(struct gui *gui);
LONG track_choose(struct gui *gui, enum engine_track_kind kind, LONG stream);
void track_cycle(struct gui *gui, enum engine_track_kind kind);

/* gui_film.c */
void film_play(struct gui *gui, ULONG index);
void film_play_from(struct gui *gui, ULONG index, VCTime from);
const char *film_add(struct gui *gui, CONST_STRPTR name, const char *title);
void films_add(struct gui *gui, const struct WBArg *films, LONG count, CONST_STRPTR drawer);
BOOL file_path(BPTR drawer_lock, CONST_STRPTR drawer_name, CONST_STRPTR name, char *path);
const char *film_open(struct gui *gui, CONST_STRPTR name, const char *title, BOOL may_ask);
void recent_open(struct gui *gui, ULONG place);
void film_close(struct gui *gui);
void film_stop(struct gui *gui);
void play_toggle(struct gui *gui);
BOOL film_advance(struct gui *gui, const struct engine_status *status);
void film_place_remember(struct gui *gui);

/* gui_menu.c */
void menus_make(struct gui *gui);
void menus_free(struct gui *gui);
void menu_used(struct gui *gui, UWORD code);

/* gui_screen.c */
void full_screen_toggle(struct gui *gui);
void full_screen_follow(struct gui *gui, const struct engine_status *status);
void full_screen_close(struct gui *gui);
void full_screen_place(const struct gui *gui, struct display_place *place);
BOOL full_screen_pointer_shown(const struct gui *gui);
void full_screen_input_take(struct gui *gui);
void full_screen_tick(struct gui *gui);
void full_screen_pointer(const struct gui *gui);
ULONG full_screen_mode(const struct gui *gui);
void full_screen_size(const struct gui *gui, ULONG *width, ULONG *height);
ULONG full_screen_signals(const struct gui *gui);

/* gui_rexx.c */
void rexx_open(struct gui *gui);
void rexx_close(struct gui *gui);
void rexx_take(struct gui *gui);
void rexx_open_answer(struct gui *gui, LONG error);
void rexx_open_replaced(struct gui *gui);

/* gui_wb.c */
void drop_open(struct gui *gui);
void drop_close(struct gui *gui);
void drop_take(struct gui *gui);
struct AppWindow *drop_add(struct gui *gui, struct Window *window, enum drop_place place);
void drop_remove(struct AppWindow *drop_window);

/* gui_ask.c */
void films_ask(struct gui *gui, BOOL add);
void subtitle_ask(struct gui *gui);
void url_ask(struct gui *gui);
void jump_ask(struct gui *gui);

/* gui_requester.c */
#define ABOUT_TEXT_SIZE 512 /* About's text, with its NUL */
void failure_tell(struct gui *gui, const char *name, const char *title, const char *reason);
void failure_follow(struct gui *gui, const struct engine_status *status);
void refusal_tell(struct gui *gui, const char *reason);
void about_text(char *text, ULONG room);
void about_show(struct gui *gui);
void resume_ask(struct gui *gui, ULONG index, ULONG left_at);
ULONG requester_signals(const struct gui *gui);
void requester_input_take(struct gui *gui);
void requester_close(struct gui *gui);

/* gui_playlist.c */
const char *playlist_add(struct playlist *playlist, CONST_STRPTR name, const char *title);
BOOL playlist_replace(struct playlist *playlist, ULONG at, const char *text);
void playlist_clear(struct playlist *playlist);
void playlist_choose(struct playlist *playlist, ULONG index);
void playlist_remove(struct playlist *playlist, ULONG index);
ULONG playlist_move(struct playlist *playlist, ULONG index, LONG step);
ULONG playlist_next(const struct playlist *playlist);
ULONG playlist_previous(const struct playlist *playlist);

/* gui_playlist_window.c */
void playlist_window_open(struct gui *gui);
void playlist_window_close(struct gui *gui);
void playlist_window_follow(struct gui *gui);
void playlist_window_input_take(struct gui *gui);

/* gui_settings_window.c */
void settings_window_open(struct gui *gui);
void settings_window_close(struct gui *gui, BOOL keep);
void settings_window_show(struct gui *gui);
void settings_window_input_take(struct gui *gui);

#endif /* KINORA_GUI_PRIVATE_H */
