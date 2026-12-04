/***************************************************************************
 *             __________               __   ___.
 *   Open      \______   \ ____   ____ |  | _\_ |__   _______  ___
 *   Source     |       _//  _ \_/ ___\|  |/ /| __ \ /  _ \  \/  /
 *   Jukebox    |    |   (  <_> )  \___|    < | \_\ (  <_> > <  <
 *   Firmware   |____|_  /\____/ \___  >__|_ \|___  /\____/__/\_ \
 *                     \/            \/     \/    \/            \/
 *
 * Copyright (C) 2005 by Kevin Ferrare
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * This software is distributed on an "AS IS" basis, WITHOUT WARRANTY OF ANY
 * KIND, either express or implied.
 *
 ****************************************************************************/

#ifndef _GUI_LIST_H_
#define _GUI_LIST_H_

#include "config.h"
#include "action.h"
#include "icon.h"
#include "screen_access.h"
#ifndef __PCTOOL__
#include "skin_engine/skin_engine.h"
#endif
#include "line.h"
#include "ui_theme.h"

#define SCROLLBAR_WIDTH global_settings.scrollbar_width

enum synclist_cursor
{
    SYNCLIST_CURSOR_NOSTYLE = 0,
    SYNCLIST_CURSOR_INVERT,
    SYNCLIST_CURSOR_COLOR,
    SYNCLIST_CURSOR_GRADIENT,
};

/*
 * The gui_list is based on callback functions, if you want the list
 * to display something you have to provide it a function that
 * tells it what to display.
 * There are three callback function :
 * one to get the text, one to get the icon and one to get the color
 */

/*
 * Icon callback
 *  - selected_item : an integer that tells the number of the item to display
 *  - data : a void pointer to the data you gave to the list when you
 *           initialized it
 *  Returns a pointer to the icon, the value inside it is used to display the
 *          icon after the function returns.
 * Note : we use the ICON type because the real type depends of the plateform
 */
typedef enum themable_icons list_get_icon(int selected_item, void * data);
/* whether an item leads to more (a menu, a folder), for the chevron on the
   selected one */
typedef bool list_has_children(int selected_item, void * data);
/* whether a row is the name of a group of rows, which can't be selected */
typedef bool list_is_group(int item, void * data);
/* whether a row is the song playing, paused too: a speaker at its right end */
typedef bool list_is_playing(int item, void * data);
/* the hint shown under the list while an item is selected, NULL for none */
typedef const char *list_get_hint(int item, void * data);

/* the theme's colours (gui/ui_theme.c): a group's bar in a list of settings
   and the band of hints under one, and their text; a value's grey, as a
   setting's at the right end of its row, and an album's year or a song's
   number before its name; Quick Scroll's box over a list, with its letter in
   white, and how much of the list it hides, in sixteenths */
#define LIST_GROUP_COLOUR     ui_colour(UI_COLOUR_GROUP_TEXT)
#define LIST_GROUP_BAR_COLOUR ui_colour(UI_COLOUR_GROUP_BAR)
#define LIST_VALUE_COLOUR     ui_colour(UI_COLOUR_VALUE)
#define LIST_INITIAL_COLOUR   ui_colour(UI_COLOUR_INITIAL_BOX)
#define LIST_INITIAL_OPACITY  ui_metric(UI_METRIC_INITIAL_OPACITY)
/*
 * Text callback
 *  - selected_item : an integer that tells the number of the item to display
 *  - data : a void pointer to the data you gave to the list when you
 *           initialized it
 *  - buffer : a buffer to put the resulting text on it
 *             (The content of the buffer may not be used by the list, we use
 *             the return value of the function in all cases to avoid filling
 *             a buffer when it's not necessary)
 *  - buffer_len : length of the buffer
 * Returns a pointer to a string that contains the text to display
 */
typedef const char * list_get_name(int selected_item, void * data,
                                   char * buffer, size_t buffer_len);
/*
 * Draw callback
 *  - display : functions supplied depends on the screen call originated from (typ: MAIN)
 *  - list_info : a pointer to an internal struct containing item display information
 */
/* owner drawn lists need to know this info */
struct list_putlineinfo_t {
    int x;
    int y;
    int item_indent;
    int item_offset;
    int line;

    int icon;
    int icon_width;

    struct screen *display;
    struct viewport *vp;
    struct line_desc *linedes;
    struct gui_synclist * list;
    const char *dsp_text;

    bool is_selected;
    bool is_title;
    bool show_cursor;
    bool have_icons;
};

typedef void list_draw_item(struct list_putlineinfo_t *list_info);
/*
 * Voice callback
 *  - selected_item : an integer that tells the number of the item to speak
 *  - data : a void pointer to the data you gave to the list when you
 *           initialized it
 * Returns an integer, 0 means success, ignored really...
 */
typedef int list_speak_item(int selected_item, void * data);
#ifdef HAVE_LCD_COLOR
/*
 * Color callback
 *  - selected_item : an integer that tells the number of the item to display
 *  - data : a void pointer to the data you gave to the list when you
 *           initialized it
 *  Returns an int with the lower 16 bits representing the color to display the
 *          selected item, negative value for default coloring.
 */
typedef int list_get_color(int selected_item, void * data);

struct list_selection_color
{
    /* text color, in native lcd format
     * (convert with LCD_RGBPACK() if necessary) */
    unsigned text_color;
    /* only STYLE_GRADIENT supported set line_color & line_end_color the same
     * for solid color, in native
     * lcd format (convert with LCD_RGBPACK() if necessary) */
    unsigned line_color;
    unsigned line_end_color;
    /* viewport foreground and background, in native
     * lcd format (convert with LCD_RGBPACK() if necessary) */
    unsigned fg_color;
    unsigned bg_color;
    /* To enable:
     * call gui_synclist_set_sel_color(gui_synclist*, list_selection_color*)
     * If using the default viewport you should call
     * gui_synclist_set_sel_color(gui_synclist*, NULL) when finished */
};
#endif

#ifdef HAVE_LCD_COLOR
/* A list's selected row: in the theme's colours, as the settings have them
   (lss_color, lse_color, lst_color), or in those the theme has for Settings
   (UI_METRIC_SETTINGS_SELECTION), where it has them */
enum list_selection { LIST_SELECTION_THEME, LIST_SELECTION_SETTINGS };
#endif

struct gui_synclist
{
    /*flags to hold settings show: icons, scrollbar etc..*/
    int scrollbar;
    int cursor_style;
    bool show_icons;
    bool keyclick;
    bool talk_menu;
    bool wraparound;
    bool scroll_paginated;
    /* whether the text of the whole items of the list have to be
     * scrolled or only for the selected item */
    bool scroll_all;
    int nb_items;
    int selected_item;

    int start_item[NB_SCREENS]; /* the item that is displayed at the top of the screen */
    /* the number of lines that are selected at the same time */
    int selected_size;
    /* the number of pixels each line occupies (including optional padding on touchscreen */
    int line_height[NB_SCREENS];
    int offset_position[NB_SCREENS]; /* the list's screen scroll placement in pixels */
    long scheduled_talk_tick, last_talked_tick, dirty_tick;

    list_get_icon *callback_get_item_icon;
    list_get_name *callback_get_item_name;
    list_speak_item *callback_speak_item;
    list_draw_item *callback_draw_item;
    list_has_children *callback_has_children; /* can be NULL */
    list_is_group *callback_is_group; /* can be NULL */
    list_is_playing *callback_is_playing; /* can be NULL */
    /* the mark before a row's name, as enum line_mark (line.h); can be NULL */
    int (*callback_get_mark)(int item, void *data);
    /* a short text before a row's name, in a column of its own, as an
       album's year or a song's number; written to buf, "" for an empty cell
       of the column, or NULL for a row without it. Can be NULL */
    const char *(*callback_get_lead)(int item, void *data, char *buf, size_t size);
    /* the column's width, in digits: those of its widest text */
    int lead_digits;
    /* and as measured once for the list, in the font of lead_font: its
       pixels, and its widest digit's (line_lead_width()) */
    int lead_font, lead_width, lead_digit;
    /* a short text at the right end of a row, as a song's length on an
       album's screen (line_desc.value): written to buf, or NULL for a row
       without it. Can be NULL */
    const char *(*callback_get_value)(int item, void *data, char *buf, size_t size);
    /* its column as wide as the widest of its texts, as the longest length,
       would be with each digit the font's widest: measured once for the list,
       in the font of value_font */
    char value_widest[24];
    int value_font, value_width;
    /* the rows at the list's top drawn as one, as an album's header, which
       scrolls away with the list: none of them selected, nor drawn as rows.
       Drawn with its top at y in the list's viewport, above it as the list
       has scrolled. 0 for none */
    int block_rows;
    void (*callback_draw_block)(struct screen *display, int y, void *data);
    /* Rows of two lines, as an album's name over its year and artist: the
       second line's text written to buf, or NULL for a row of one line in
       the middle of the row's height. Can be NULL, for rows of one line */
    const char *(*callback_get_subline)(int item, void *data, char *buf, size_t size);
    /* and in such rows a column of covers at the left, LINE_COVER_SIZE a side:
       what a row has there (enum list_cover), the cover's pixels in *pixels
       for LIST_COVER_PIXELS, which stay where they are. Can be NULL */
    int (*callback_get_cover)(int item, void *data, const fb_data **pixels);
    /* a list with hints has a band for them under its rows, can be NULL */
    list_get_hint *callback_get_hint;
    /* the song playing as the list was last drawn (gui_synclist_playing()) */
    long playing_shown;
    /* what its owner does as it's about to be drawn, can be NULL */
    void (*callback_before_draw)(struct gui_synclist *lists);
    /* Quick Scroll: the letter a row is listed under, shown large over a
       long list while the wheel turns fast, written to buf; NULL for a row
       without one. Can be NULL, for a list not in such an order */
    const char *(*callback_get_initial)(int item, void *data, char *buf, size_t size);
    /* the tick until which it shows, 0 for none; and whether it showed in
       the last frame drawn */
    long initial_until;
    bool initial_shown;
    /* whether the wheel goes by the letters as it shows: not through a list
       in chunks, whose rows far off are read from the disk */
    bool initial_steps;

    /* The data that will be passed to the callback function YOU implement */
    void * data;
    /* The optional title, set to NULL for none */
    const char * title;
    /* Optional title icon */
    enum themable_icons title_icon;

#ifdef HAVE_LCD_COLOR
    int title_color;
    list_get_color *callback_get_item_color;
    struct list_selection_color *selection_color;
    /* its selected row's look, enum list_selection: a list made in Settings
       has Settings' (menu_in_settings()) */
    unsigned char selection_look;
#endif
    struct viewport *parent[NB_SCREENS];

#ifdef HAVE_TOUCHSCREEN
    int y_pos; /* absolute Y coordinate, used for smooth scrolling */
    int scroll_base_y; /* used for swipe scrolling */
    int scroll_mode; /* see apps/gui/bitmap/list.c */
#endif
};

#ifdef HAVE_TOUCHSCREEN
#define LIST_KINETIC_FRACBITS 8

struct list_kinetic_scroll_settings
{
    /* Coefficients for a polynomial a1*x + a0, in fixed point.
     * x is the kinetic scroll speed in pixels/sec (always positive) */
    long a0;
    long a1;

    /* Delay (in ticks) during which the acceleration is not applied. */
    long delay;
};

/*
 * accel: Extra impulse applied when swiping in the direction of scrolling,
 *        proportional to the current velocity. This is what allows for high
 *        scroll speeds. Delay is ignored.
 *
 * brake: Braking impulse applied when swiping in the opposite direction of
 *        scrolling, which helps to change direction quickly even at high
 *        speed. Delay is ignored.
 *
 * decel: Deceleration applied during scrolling. The delay is measured from
 *        the start of scrolling or last change of direction.
 *
 * press: Deceleration applied while the screen is pressed (motion is not
 *        needed to trigger). Additive with "decel". The delay is measured
 *        from the start of the press.
 */
extern const struct list_kinetic_scroll_settings list_kinetic_scroll_accel_default;
extern const struct list_kinetic_scroll_settings list_kinetic_scroll_brake_default;
extern const struct list_kinetic_scroll_settings list_kinetic_scroll_decel_default;
extern const struct list_kinetic_scroll_settings list_kinetic_scroll_press_default;
#endif

extern void list_init(void);

extern void gui_synclist_init(
    struct gui_synclist * lists,
    list_get_name callback_get_item_name,
    void * data,
    bool scroll_all,
    int selected_size,
    struct viewport parent[NB_SCREENS] /* NOTE: new screens should NOT set this to NULL */
    );
extern void gui_synclist_set_nb_items(struct gui_synclist * lists, int nb_items);
extern void gui_synclist_set_icon_callback(struct gui_synclist * lists, list_get_icon icon_callback);
extern void gui_synclist_set_has_children_callback(struct gui_synclist * lists,
                                              list_has_children has_children_callback);
extern void gui_synclist_set_playing_callback(struct gui_synclist * lists,
                                              list_is_playing is_playing_callback);
extern void gui_synclist_set_mark_callback(struct gui_synclist * lists,
                                           int (*get_mark)(int item, void *data));
extern void gui_synclist_set_lead_callback(struct gui_synclist * lists,
        const char *(*get_lead)(int item, void *data, char *buf, size_t size),
        int digits);
extern void gui_synclist_set_value_callback(struct gui_synclist * lists,
        const char *(*get_value)(int item, void *data, char *buf, size_t size),
        const char *widest);
extern void gui_synclist_set_block(struct gui_synclist * lists, int rows,
        void (*draw_block)(struct screen *display, int y, void *data));
/* How much narrower the rows' text is drawn with a scrollbar beside them,
   for the list with so many rows: the scrollbar's width, or 0 if it doesn't
   scroll or the theme's scrollbar is a capsule or a line, as list_draw() has
   it. A capsule may still narrow the rows by a pixel or two, where the
   selection's side leaves less than the theme's gap: less than a block's
   margin. For a block measuring its texts before the list is drawn */
extern int list_scrollbar_room(struct gui_synclist *list, int rows);
/* Rows of two lines, their height that of the name's part and the second
   line's, in its font (list_two_lines_height()); and their covers */
extern void gui_synclist_set_subline_callback(struct gui_synclist * lists,
        const char *(*get_subline)(int item, void *data, char *buf, size_t size));
/* what a row has in the column of covers: nothing, as a list's heading,
   which has no column; the note, as an album without a cover or with one not
   read yet; or its cover */
enum list_cover { LIST_COVER_NONE, LIST_COVER_NOTE, LIST_COVER_PIXELS,
                  /* its picture isn't shown: the "?" (cover_caution.h) */
                  LIST_COVER_UNSUPPORTED,
                  /* a folder of Playlists: its mark on the tile */
                  LIST_COVER_FOLDER };
extern void gui_synclist_set_cover_callback(struct gui_synclist * lists,
        int (*get_cover)(int item, void *data, const fb_data **pixels));
/* the height of a row of two lines in a list in font; and the font of their
   second lines, lighter than the list's own */
extern int list_two_lines_height(int font);
extern int list_subline_font(int list_font);
extern void gui_synclist_set_hint_callback(struct gui_synclist * lists,
                                           list_get_hint get_hint_callback);
extern void gui_synclist_set_initial_callback(struct gui_synclist *lists,
    const char *(*get_initial)(int item, void *data, char *buf, size_t size));
/* the lists' lighter fonts, then Quick Scroll's: each loaded once for good as
   the theme is, music stopped */
extern void list_load_fonts(void);
extern void list_unload_fonts(void);
/* this list, and no other from then on, keeps the name of the group its top
   row is in on the screen: drawn in the top row's place once the name itself
   has scrolled up past it, over the group's last row too, the next group's
   name under it (Search). NULL for none */
extern void list_pin_groups(const struct gui_synclist *list);
/* All Songs' sections (tree.c): this list, and no other from then on, keeps
   the name of the section of its top row in that row's place, as
   list_pin_groups() does: over a section's last row too, the next
   section's name under it. section_of gives the row of the name of a row's
   section at once, -1 for none. In Classic the names are on the status
   line's ground. NULL for none */
typedef int list_section_of(int row, void *data);
extern void list_pin_sections(const struct gui_synclist *list,
                              list_section_of *section_of);
/* the list initialised again, as on the stack, has none (gui_synclist_init()) */
extern void list_unpin_sections(const struct gui_synclist *list);
/* the ground of a group's or a section's name in Classic, the status line's
   (8a): height rows from y, width columns from the current viewport's left */
extern void list_group_ground(struct screen *display, int y, int width,
                              int height);
/* the row whose name is drawn in the place of the list's top row, start, of
   the main screen: its group's or its section's, as the list pins them; -1
   for none, as where that row is a name itself or is selected, the top one
   of a page with paginated scrolling. A group's or a section's last row has
   one too, the next name under it */
extern int list_pinned_row(const struct gui_synclist *list, int start);
/* Up Next's: this list, and no other from then on, has its groups' names as
   light headings, the name alone in the group's font and the theme's colour
   for it, at the foot of its row, a row as high as the others, with no bar,
   band or hairline in any theme, and none pinned. NULL for none; the list
   initialised again has none (gui_synclist_init()) */
extern void list_light_groups(const struct gui_synclist *list);
extern bool list_groups_light(const struct gui_synclist *list);
extern void list_load_initial_font(void);
extern bool list_initial_drawn(const char *letter);
/* the least height of the band of hints, which takes as many rows of the list
   as it needs for three lines of them; 0 for a list without */
extern int list_hint_band(struct gui_synclist *list, enum screen_type screen);
/* whether the hint of the list's selected row is held back, as the wheel
   turns: the rows go on over its band as for a row without one */
extern bool list_hint_waits(const struct gui_synclist *list);
/* three lines of hints and their margins in the theme's font and pitch:
   Classic's 72, less in a theme of smaller hints, which leaves a row more */
#define LIST_HINT_BAND (ui_metric(UI_METRIC_HINT_TOP) \
                        + 3 * ui_metric(UI_METRIC_HINT_PITCH) + 3)
/* a band of hints with this text, as under Settings' folders, in a viewport
   of the screen: for a screen other than a list's too. bar_room: the
   columns at the band's end to a list's scrollbar's thumb, which the text
   keeps a gap from, 0 for none */
extern void list_draw_hint(struct screen *display, struct viewport *band,
                           const char *text, int bar_room);
/* Of a text from p, a line as wide as width at most in font, broken where a
   hint's lines are, as between words: its end */
extern const char *list_line_end(const char *p, int font, int width);
/* the rows a list shows at once on a screen */
extern int list_get_nb_lines(struct gui_synclist *list, enum screen_type screen);
/* The song playing or paused, as its number in the database plus one (its
   id3's tagcache_idx), 0 if none or none known: as the list being drawn saw
   it, for its rows' is_playing callbacks */
extern long gui_synclist_playing(void);
/* the same now, as for a Select on a row */
extern long gui_synclist_song_playing(void);
#ifdef HAVE_RW_PLAYLIST_FILE_VIEW
/* gui_synclist_song_playing()'s for a song the database hasn't, by its
   path: below 0, never an entry's */
extern long gui_synclist_path_id(const char *path);
#endif
extern void gui_synclist_set_voice_callback(struct gui_synclist * lists, list_speak_item voice_callback);
extern void gui_synclist_set_viewport_defaults(struct viewport *vp, enum screen_type screen);
#ifdef HAVE_LCD_COLOR
extern void gui_synclist_set_color_callback(struct gui_synclist * lists, list_get_color color_callback);
extern void gui_synclist_set_sel_color(struct gui_synclist * lists, struct list_selection_color *list_sel_color);
#endif
extern void gui_synclist_speak_item(struct gui_synclist * lists);
extern int gui_synclist_get_nb_items(struct gui_synclist * lists);

extern int  gui_synclist_get_sel_pos(struct gui_synclist * lists);

extern void gui_synclist_draw(struct gui_synclist * lists);
/* As the list is about to be drawn, as the main menu has its panel drawn for
   the selection first: the two go on the screen together then */
/* what the list says in its middle while it has no rows, a phrase or a
   text; NULL for nothing. Of one list at a time: Music's. */
extern void gui_synclist_set_empty_text(struct gui_synclist *lists,
                                        const unsigned char *text);
extern void gui_synclist_set_before_draw(struct gui_synclist *lists,
                                         void (*fn)(struct gui_synclist *lists));
extern void gui_synclist_scroll_stop(struct gui_synclist *lists);
extern void gui_synclist_select_item(struct gui_synclist * lists,
                                     int item_number);
extern void gui_synclist_add_item(struct gui_synclist * lists);
extern void gui_synclist_del_item(struct gui_synclist * lists);
extern void gui_synclist_set_title(struct gui_synclist * lists, const char * title,
                                   enum themable_icons icon);

extern bool gui_synclist_keyclick_callback(int action, void* data);
/*
 * Do the action implied by the given button,
 * returns true if the action was handled.
 * NOTE: *action may be changed regardless of return value
 */
extern bool gui_synclist_do_button(struct gui_synclist * lists, int *action);
/* ⏮ and ⏭ as every list has them: the music's previous track (its start
   or the chapter's, past the first seconds) and its next; true if the
   action was one of them. For a screen that replaces a list, as Settings >
   Brightness's slider */
extern bool gui_list_skip_track(int action);
#if !defined(PLUGIN)
struct listitem_viewport_cfg;

bool skinlist_get_item(struct screen *display, struct gui_synclist *list, int x, int y, int *item);
bool skinlist_draw(struct screen *display, struct gui_synclist *list);
bool skinlist_is_selected_item(void);
void skinlist_set_cfg(enum screen_type screen,
                      struct listitem_viewport_cfg *cfg);
const char* skinlist_get_item_text(int offset, bool wrap, char* buf, size_t buf_size);
int skinlist_get_item_number(void);
int skinlist_get_item_row(void);
int skinlist_get_item_column(void);
enum themable_icons skinlist_get_item_icon(int offset, bool wrap);
bool skinlist_needs_scrollbar(enum screen_type screen);
void skinlist_get_scrollbar(int* nb_item, int* first_shown, int* last_shown);
int skinlist_get_line_count(enum screen_type screen, struct gui_synclist *list);
#endif /* !PLUGIN) */

#if  defined(HAVE_TOUCHSCREEN)
/* this needs to be fixed if we ever get more than 1 touchscreen on a target */
extern unsigned gui_synclist_do_touchscreen(struct gui_synclist * gui_list);
/* only for private use in gui/list.c */
extern void _gui_synclist_stop_kinetic_scrolling(struct gui_synclist * gui_list);
#endif

/* If the list has a pending postponed scheduled announcement, that
   may become due before the next get_action tmieout. This function
   adjusts the get_action timeout appropriately. */
extern int list_do_action_timeout(struct gui_synclist *lists, int timeout);
/* This one combines a get_action call (with timeout overridden by
   list_do_action_timeout) with the gui_synclist_do_button call, for
   convenience. */
extern bool list_do_action(int context, int timeout,
                           struct gui_synclist *lists, int *action);


/** Simplelist implementation.
    USe this if you dont need to reimplement the list code,
    and just need to show a list
 **/

struct simplelist_info {
    const char *title; /* title to show on the list */
    int  count; /* number of items in the list, each item is selection_size high */
    int selection_size; /* list selection size, usually 1 */
    bool scroll_all;
    bool hide_theme;
    bool speak_onshow; /* list speaks first item or 'empty list' */
    int  timeout;
    int  selection; /* the item to select when the list is first displayed */
                    /* when the list is exited, this will be set to the
                       index of the last item selected, or -1 if the list
                       was exited with ACTION_STD_CANCEL                  */
    int (*action_callback)(int action, struct gui_synclist *lists); /* can be NULL */
        /* action_callback notes:
            action == the action pressed by the user
                _after_ gui_synclist_do_button returns.
            lists == the lists struct so the callback can get selection and count etc. */
    enum themable_icons title_icon;
    list_get_icon *get_icon; /* can be NULL */
    list_get_name *get_name; /* NULL if you're using simplelist_addline() */
    list_speak_item *get_talk; /* can be NULL to not speak */
#ifdef HAVE_LCD_COLOR
    list_get_color *get_color;
    struct list_selection_color *selection_color;
#endif
    void *callback_data; /* data for callbacks */
};

#define SIMPLELIST_MAX_LINES 32
#ifdef HAVE_ATA_SMART
#define SIMPLELIST_MAX_LINELENGTH 48
#else
#define SIMPLELIST_MAX_LINELENGTH 32
#endif

/** The next three functions are used if the text is mostly static.
    These should be called in the action callback for the list.
 **/
/* reset the amount of lines shown in the list to 0
   Only needed if simplelist_info.get_name == NULL */
void simplelist_reset_lines(void);
/* get the current amount of lines shown */
int simplelist_get_line_count(void);
/* add a line in the list. */
void simplelist_addline(const char *fmt, ...) ATTRIBUTE_PRINTF(1,2);
void simplelist_setline(const char *text);
/* setup the info struct. members not setup in this function need to be assigned manually
   members set in this function:
    info.selection_size = 1;
    info.scroll_all = false;
    info.hide_theme = false;
    info.speak_onshow = true;
    info.action_callback = NULL;
    info.title_icon = Icon_NOICON;
    info.get_icon = NULL;
    info.get_name = NULL;
    info.get_voice = NULL;
    info.get_color = NULL;
    info.list_selection_color = NULL;
    info.timeout = HZ/10;
    info.selection = 0;
*/
void simplelist_info_init(struct simplelist_info *info, char* title,
                          int count, void* data);

/* show a list.
   if list->action_callback != NULL it is called with the action ACTION_REDRAW
    before the list is dislplayed for the first time */
bool simplelist_show_list(struct simplelist_info *info);

#endif /* _GUI_LIST_H_ */
