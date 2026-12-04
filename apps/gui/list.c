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
#include <stdarg.h>
#include <stdio.h>
#include "config.h"
#include "lcd.h"
#include "font.h"
#include "button.h"
#include "string.h"
#include "string-extra.h"
#include "settings.h"
#include "kernel.h"
#include "system.h"

#include "action.h"
#include "menu.h"
#include "screen_access.h"
#include "list.h"
#include "skin_engine/menu_cover.h"
#include "scrollbar.h"
#include "lang.h"
#include "sound.h"
#include "misc.h"
#include "talk.h"
#include "viewport.h"
#include "appevents.h"
#include "statusbar-skinned.h"
#include "audio.h"
#include "wps.h"
#include "chapters.h"
#include "wheel_policy.h"
#include "radio.h"
#ifdef HAVE_RW_PLAYLIST_FILE_VIEW
#include "itunesdb.h"
#endif

/* The minimum number of pending button events in queue before starting
 * to limit list drawing interval.
 */
#define FRAMEDROP_TRIGGER 6

void list_draw(struct screen *display, struct gui_synclist *list);

static long last_dirty_tick;
static struct viewport parent[NB_SCREENS];
static struct gui_synclist *current_lists;

static bool list_is_dirty(struct gui_synclist *list)
{
    return TIME_BEFORE(list->dirty_tick, last_dirty_tick);
}

static void list_force_reinit(unsigned short id, void *param)
{
    (void)id;
    (void)param;
    last_dirty_tick = current_tick;
}

void list_init(void)
{
    last_dirty_tick = current_tick;
    add_event(GUI_EVENT_THEME_CHANGED, list_force_reinit);
}

static void list_init_viewports(struct gui_synclist *list)
{
    bool parent_used = (*list->parent == &parent[SCREEN_MAIN]);

    if (parent_used)
    {
        FOR_NB_SCREENS(i)
        {
            gui_synclist_set_viewport_defaults(list->parent[i], i);
        }
    }
    list->dirty_tick = last_dirty_tick;
}

int list_hint_band(struct gui_synclist *list, enum screen_type screen)
{
    if (!list->callback_get_hint || screen != SCREEN_MAIN)
        return 0;
    /* in a list of rows of two lines (the iPod photo's Settings), the
       place of whole rows: every row of a list is the one height */
    if (list->callback_get_subline)
    {
        const int row = list->line_height[screen];
        return (LIST_HINT_BAND + row - 1) / row * row;
    }
    return LIST_HINT_BAND;
}

/* A hint shows once the wheel has rested this long after its last step (the
   owner tunes it on the iPod), the whole list drawn again with it: shown at
   each step, the band came and went as the wheel passed rows with and
   without one. Here, not in struct gui_synclist, which plugins see: the list
   whose hint waits, and when it's due */
#define HINT_DELAY (HZ / 2)
static const struct gui_synclist *hint_waiting;
static long hint_due;

bool list_hint_waits(const struct gui_synclist *list)
{
    return list == hint_waiting && TIME_BEFORE(current_tick, hint_due);
}

static int list_nb_lines(struct gui_synclist *list, enum screen_type screen)
{
    struct viewport *vp = list->parent[screen];
    return (vp->height - list_hint_band(list, screen)) / list->line_height[screen];
}

bool list_display_title(struct gui_synclist *list, enum screen_type screen)
{
    return list->title != NULL &&
        !sb_set_title_text(list->title, list->title_icon, screen) &&
        list_nb_lines(list, screen) > 2;
}

/* Up Next's, whose groups' names are light (list_light_groups()) */
static const struct gui_synclist *light_groups;

void list_light_groups(const struct gui_synclist *list)
{
    light_groups = list;
}

bool list_groups_light(const struct gui_synclist *list)
{
    return list && list == light_groups && list->callback_is_group;
}

int list_get_nb_lines(struct gui_synclist *list, enum screen_type screen)
{
    int lines = skinlist_get_line_count(screen, list);
    if (lines < 0)
    {
        lines = list_nb_lines(list, screen);
        if (list_display_title(list, screen))
            lines -= 1;
    }
    return lines;
}

void list_init_item_height(struct gui_synclist *list, enum screen_type screen)
{
    struct viewport *vp = list->parent[screen];
    /* the theme's, or the font's cell */
    int line_height = ui_metric(UI_METRIC_ROW_HEIGHT);
    if (line_height <= 0)
        line_height = font_get(vp->font)->height;
    if (list->callback_get_subline && screen == SCREEN_MAIN)
        line_height = list_two_lines_height(vp->font);
#ifdef HAVE_TOUCHSCREEN
    /* the 4/12 factor is designed for reasonable item size on a 160dpi screen */
    if (global_settings.list_line_padding == -1)
        list->line_height[screen] = MAX(lcd_get_dpi()*4/12, line_height);
    else
        list->line_height[screen] = line_height + global_settings.list_line_padding;
#else
    list->line_height[screen] = line_height;
#endif
}

static void gui_synclist_init_display_settings(struct gui_synclist * list)
{
    struct user_settings *gs = &global_settings;
    list->scrollbar = gs->list_scrollbar ? gs->scrollbar : SCROLLBAR_OFF;
    list->show_icons = gs->show_icons;
    list->scroll_paginated = gs->scroll_paginated;
    list->keyclick = gs->keyclick;
    list->talk_menu = gs->talk_menu;
    list->wraparound = gs->list_wraparound;
    list->cursor_style = gs->cursor_style;
}

/*
 * Initializes a scrolling list
 *  - gui_list : the list structure to initialize
 *  - callback_get_item_name : pointer to a function that associates a label
 *    to a given item number
 *  - data : extra data passed to the list callback
 *  - scroll_all :
 *  - selected_size :
 *  - parent : the parent viewports to use. NULL means the full screen minus
 *             statusbar if enabled. NOTE: new screens should NOT set this to NULL.
 */
void gui_synclist_init(struct gui_synclist * gui_list,
    list_get_name callback_get_item_name,
    void * data,
    bool scroll_all,
    int selected_size, struct viewport list_parent[NB_SCREENS]
    )
{
    /* another list in its place, as on the stack: its groups as they are,
       and none pinned as sections until its owner pins them again */
    if (light_groups == gui_list)
        light_groups = NULL;
    list_unpin_sections(gui_list);
    gui_list->callback_get_item_icon = NULL;
    gui_list->callback_has_children = NULL;
    gui_list->callback_is_group = NULL;
    gui_list->callback_is_playing = NULL;
    gui_list->callback_get_mark = NULL;
    gui_list->callback_get_lead = NULL;
    gui_list->lead_digits = 0;
    gui_list->lead_font = -1;
    gui_list->callback_get_value = NULL;
    gui_list->value_widest[0] = '\0';
    gui_list->value_font = -1;
    gui_list->block_rows = 0;
    gui_list->callback_draw_block = NULL;
    gui_list->callback_get_subline = NULL;
    gui_list->callback_get_cover = NULL;
    gui_list->callback_get_hint = NULL;
    gui_list->playing_shown = 0;
    gui_list->callback_get_item_name = callback_get_item_name;
    gui_list->callback_speak_item = NULL;
    gui_list->callback_draw_item = NULL;
    gui_list->callback_before_draw = NULL;
    gui_list->callback_get_initial = NULL;
    gui_list->initial_until = 0;
    gui_list->initial_shown = false;
    gui_list->initial_steps = true;
    gui_list->nb_items = 0;
    gui_list->selected_item = 0;
    gui_synclist_init_display_settings(gui_list);
#ifdef HAVE_TOUCHSCREEN
    gui_list->y_pos = 0;
    gui_list->scroll_base_y = 0;
    gui_list->scroll_mode = 0;
#endif
    FOR_NB_SCREENS(i)
    {
        gui_list->start_item[i] = 0;
        gui_list->offset_position[i] = 0;
        if (list_parent)
            gui_list->parent[i] = &list_parent[i];
        else
            gui_list->parent[i] = &parent[i];
    }
    list_init_viewports(gui_list);
    FOR_NB_SCREENS(i)
        list_init_item_height(gui_list, i);
    gui_list->data = data;
    gui_list->scroll_all = scroll_all;
    gui_list->selected_size = selected_size;
    if (selected_size != 1)
        FOR_NB_SCREENS(i)
            skinlist_set_cfg(i, NULL);
    gui_list->title = NULL;
    gui_list->title_icon = Icon_NOICON;

    gui_list->scheduled_talk_tick = gui_list->last_talked_tick = 0;

#ifdef HAVE_LCD_COLOR
    gui_list->title_color = -1;
    gui_list->callback_get_item_color = NULL;
    gui_list->selection_color = NULL;
    gui_list->selection_look = menu_in_settings() ? LIST_SELECTION_SETTINGS
                                                  : LIST_SELECTION_THEME;
#endif
    /* a list made anew, as a folder entered or left or a value changed,
       shows its hint at once */
    if (hint_waiting == gui_list)
        hint_waiting = NULL;
}

int gui_list_get_item_offset(struct gui_synclist * gui_list,
                            int item_width,
                            int text_pos,
                            struct screen * display,
                            struct viewport *vp)
{
    int item_offset = gui_list->offset_position[display->screen_type];

    if (!global_settings.offset_out_of_view)
    {
        int view_width = (vp->width - text_pos);
        /* if text is smaller than view */
        if (item_width <= view_width)
        {
            item_offset = 0;
        }
        /* if text got out of view  */
        else if (item_offset > item_width - view_width)
        {
            item_offset = item_width - view_width;
        }
    }

    return item_offset;
}

/* what its owner has it do as it's about to be drawn, as a menu its panel for
   the selection: the two then go on the screen together */
void gui_synclist_set_before_draw(struct gui_synclist *lists,
                                  void (*fn)(struct gui_synclist *lists))
{
    lists->callback_before_draw = fn;
}

/*
 * Force a full screen update.
 */
/* The song playing, once for each draw of a list that shows it: the track's
   taken under its mutex, not for each row */
static long playing_now;

long gui_synclist_song_playing(void)
{
    if (!(audio_status() & AUDIO_STATUS_PLAY))
        return 0;
    const struct mp3entry *id3 = audio_current_track();
#ifdef HAVE_RW_PLAYLIST_FILE_VIEW
    /* one the database hasn't, as a playlist's in /Playlist-Tracks: by its
       path, so that the speaker moves from one such song to the next */
    if (id3 && id3->tagcache_idx <= 0 && id3->path[0])
        return gui_synclist_path_id(id3->path);
#endif
    return id3 ? MAX(id3->tagcache_idx, 0) : 0;
}

#ifdef HAVE_RW_PLAYLIST_FILE_VIEW
long gui_synclist_path_id(const char *path)
{
    return -1 - (long)(itunesdb_path_hash(path) & 0x3fffffff);
}
#endif

long gui_synclist_playing(void)
{
    return playing_now;
}

void gui_synclist_draw(struct gui_synclist *gui_list)
{
    /* what a splash left beside the list's viewport */
    viewportmanager_outside_restore();
    if (gui_list->callback_before_draw)
        gui_list->callback_before_draw(gui_list);
    if (gui_list->callback_is_playing)
        gui_list->playing_shown = playing_now = gui_synclist_song_playing();
    if (list_is_dirty(gui_list))
    {
        list_init_viewports(gui_list);
        FOR_NB_SCREENS(i)
            list_init_item_height(gui_list, i);
        gui_synclist_select_item(gui_list, gui_list->selected_item);
    }
    /* until list_draw() draws Quick Scroll's letter again, as a skin's list
       doesn't */
    gui_list->initial_shown = false;
    FOR_NB_SCREENS(i)
    {
        if (!skinlist_draw(&screens[i], gui_list))
            list_draw(&screens[i], gui_list);
        skin_mark_dirty(i);
    }
    menu_cover_frame_step();
}

/* The rows above this one are all names of groups, or none: on the first row
   the cursor can be on, as a song under "Disc 1" and an album's header. Asked
   from the row up, the first that isn't one ends it */
static bool gui_list_groups_above(struct gui_synclist *lists, int row)
{
    for (int i = row - 1; i >= 0; i--)
    {
        if (!lists->callback_is_group
            || !lists->callback_is_group(i, lists->data))
            return false;
    }
    return true;
}

/* sets up the list so the selection is shown correctly on the screen */
static void gui_list_put_selection_on_screen(struct gui_synclist * gui_list,
                                             enum screen_type screen)
{
    int nb_lines = list_get_nb_lines(gui_list, screen);
    int bottom = MAX(0, gui_list->nb_items - nb_lines);
    int new_start_item = gui_list->start_item[screen];
    int difference = gui_list->selected_item - gui_list->start_item[screen];
    const int scroll_limit_up   = (nb_lines < gui_list->selected_size+2 ? 0:1);
    const int scroll_limit_down = (scroll_limit_up+gui_list->selected_size);

    if (gui_list->selected_size >= nb_lines)
    {
        new_start_item = gui_list->selected_item;
    }
    else if (gui_list->scroll_paginated)
    {
        nb_lines -= nb_lines % MAX(gui_list->selected_size, 1); /* 0: none shown */
        if (difference < 0 || difference >= nb_lines)
        {
            new_start_item = gui_list->selected_item -
                                (gui_list->selected_item%nb_lines);
        }
    }
    else if (difference <= scroll_limit_up) /* list moved up */
    {
        new_start_item = gui_list->selected_item - scroll_limit_up;
        /* up to the top, past what only names groups: an album's header
           whole again, rather than its last row's worth */
        if (gui_list_groups_above(gui_list, new_start_item))
            new_start_item = 0;
    }
    else if (difference > nb_lines - scroll_limit_down) /* list moved down */
    {
        new_start_item = gui_list->selected_item + scroll_limit_down - nb_lines;
    }
    /* On the first row the cursor can be on, the top if that row shows from
       there: what is above it whole. The rule for a list moved up looks one
       row over the selection, and an album's header is three rows: where
       the list had moved down by fewer rows than the header has, less one,
       as it does when the selection goes just past the screen's end and
       back, or in a list a row longer than the screen, the start stayed
       there and the header was cut */
    if (!gui_list->scroll_paginated && gui_list->selected_size < nb_lines
        && gui_list->selected_item + scroll_limit_down <= nb_lines
        && gui_list_groups_above(gui_list, gui_list->selected_item))
        new_start_item = 0;
    if (new_start_item < 0)
        gui_list->start_item[screen] = 0;
    else if (new_start_item > bottom)
        gui_list->start_item[screen] = bottom;
    else
        gui_list->start_item[screen] = new_start_item;
#ifdef HAVE_TOUCHSCREEN
    gui_list->y_pos = gui_list->start_item[SCREEN_MAIN] * gui_list->line_height[SCREEN_MAIN];
#endif
}

static void edge_beep(struct gui_synclist * gui_list, bool wrap)
{
    if (gui_list->keyclick)
    {
        enum system_sound sound = SOUND_LIST_EDGE_BEEP_WRAP;
        if (!wrap) /* a bounce */
        {
            static long last_bounce_tick = 0;
            if(TIME_BEFORE(current_tick, last_bounce_tick+HZ/4))
                return;
            last_bounce_tick = current_tick;
            sound = SOUND_LIST_EDGE_BEEP_NOWRAP;
        }
        /* Next thing the list code will do is go speak the item, doing
           a talk_shutup() first. Shutup now so the beep is clearer, and
           make sure the subsequent shutup is skipped because otherwise
           it'd kill the pcm buffer. */
        if (gui_list->callback_speak_item) {
            talk_shutup();
            talk_force_enqueue_next();
            system_sound_play(sound);

            /* On at least x5: if, instead of the above shutup, I insert a
               sleep just after the beep_play() call, to delay the subsequent
               shutup and talk, then in some cases the beep is not played: if
               the end of a previous utterance is still playing from the pcm buf,
               the beep fails, even if there would seem to remain enough time
               to the utterance to mix in the beep. */

            /* Somehow, the following voice utterance is suppressed on e200,
               but not on x5. Work around... */
            sleep((40*HZ +999)/1000); // FIXME:  Is this really needed?
            talk_force_shutup();
        }
        else
            system_sound_play(sound);
    }
}

static void _gui_synclist_speak_item(struct gui_synclist *lists)
{
    list_speak_item *cb = lists->callback_speak_item;
    if (cb && lists->nb_items != 0)
    {
        talk_shutup();
        /* If we have just very recently started talking, then we want
           to stay silent for a while until things settle. Likewise if
           we already had a pending scheduled announcement not yet due
           we need to reschedule it. */
        if ((lists->scheduled_talk_tick &&
                TIME_BEFORE(current_tick, lists->scheduled_talk_tick)) ||
            (lists->last_talked_tick &&
                TIME_BEFORE(current_tick, lists->last_talked_tick + HZ/5)))
        {
            lists->scheduled_talk_tick = current_tick + HZ/5;
        }
        else
        {
            lists->scheduled_talk_tick = 0; /* work done */
            cb(lists->selected_item, lists->data);
            lists->last_talked_tick = current_tick;
        }
    }
}

void gui_synclist_speak_item(struct gui_synclist *lists)
{
    if (lists->talk_menu)
    {
        if (lists->nb_items == 0)
            talk_id(VOICE_EMPTY_LIST, true);
        else
            _gui_synclist_speak_item(lists);
    }
}

/*
 * Selects an item in the list
 *  - gui_list : the list structure
 *  - item_number : the number of the item which will be selected
 */
void gui_synclist_select_item(struct gui_synclist * gui_list, int item_number)
{
    if (item_number >= gui_list->nb_items || item_number < 0)
        return;
    if (item_number != gui_list->selected_item)
    {
        gui_list->selected_item = item_number;
        _gui_synclist_speak_item(gui_list);
    }
    FOR_NB_SCREENS(i)
        gui_list_put_selection_on_screen(gui_list, i);
}

static void gui_list_select_at_offset(struct gui_synclist * gui_list,
                                      int offset, bool allow_wrap)
{
    if (gui_list->selected_size > 1)
    {
        offset *= gui_list->selected_size;
    }

    int new_selection = gui_list->selected_item + offset;
    int remain = (gui_list->nb_items - gui_list->selected_size);

    if (new_selection >= gui_list->nb_items)
    {
        new_selection = allow_wrap ? 0 : remain;
        edge_beep(gui_list, allow_wrap);
    }
    else if (new_selection < 0)
    {
        new_selection = allow_wrap ? remain : 0;
        edge_beep(gui_list, allow_wrap);
    }

    /* On past the name of a group, to the nearest row that isn't one: off an
       end, as from the first row's, round to the other end if the list wraps,
       or else back from that end. Where it was if there's none */
    if (gui_list->callback_is_group)
    {
        int step = offset < 0 ? -1 : 1;
        int tries = 2 * gui_list->nb_items; /* each row once each way */
        while (new_selection >= 0 && new_selection < gui_list->nb_items
               && gui_list->callback_is_group(new_selection, gui_list->data)
               && tries-- > 0)
        {
            new_selection += step;
            if (new_selection >= 0 && new_selection <= remain)
                continue;
            const bool top = new_selection < 0;
            if (allow_wrap)
            {
                new_selection = top ? remain : 0;
                edge_beep(gui_list, true);
            }
            else
            {
                new_selection = top ? 0 : remain;
                step = -step;
            }
        }
        if (tries < 0 || new_selection < 0 || new_selection >= gui_list->nb_items)
            new_selection = gui_list->selected_item;
    }

    gui_synclist_select_item(gui_list, new_selection);
}

/*
 * Adds an item to the list (the callback will be asked for one more item)
 * - gui_list : the list structure
 */
void gui_synclist_add_item(struct gui_synclist * gui_list)
{
    gui_list->nb_items++;
    /* if only one item in the list, select it */
    if (gui_list->nb_items == 1)
        gui_list->selected_item = 0;
}

/*
 * Removes an item to the list (the callback will be asked for one less item)
 * - gui_list : the list structure
 */
void gui_synclist_del_item(struct gui_synclist * gui_list)
{
    if (gui_list->nb_items > 0)
    {
        if (gui_list->selected_item == gui_list->nb_items-1)
            gui_list->selected_item--;
        gui_list->nb_items--;
        gui_synclist_select_item(gui_list, gui_list->selected_item);
    }
}

/*
 * Set the title and title icon of the list. Setting title to NULL disables
 * both the title and icon. Use NOICON if there is no icon.
 */
void gui_synclist_set_title(struct gui_synclist * gui_list,
                            const char * title, enum themable_icons icon)
{
    gui_list->title = title;
    gui_list->title_icon = icon;
    FOR_NB_SCREENS(i)
        sb_set_title_text(title, icon, i);
    send_event(GUI_EVENT_ACTIONREDRAW, (void*)1);
}

void gui_synclist_set_nb_items(struct gui_synclist * lists, int nb_items)
{
    lists->nb_items = nb_items;
    FOR_NB_SCREENS(i)
    {
        lists->offset_position[i] = 0;
    }
}
int gui_synclist_get_nb_items(struct gui_synclist * lists)
{
    return lists->nb_items;
}
int  gui_synclist_get_sel_pos(struct gui_synclist * lists)
{
    return lists->selected_item;
}
void gui_synclist_set_icon_callback(struct gui_synclist * lists,
                                    list_get_icon icon_callback)
{
    lists->callback_get_item_icon = icon_callback;
}

void gui_synclist_set_has_children_callback(struct gui_synclist * lists,
                                            list_has_children has_children_callback)
{
    lists->callback_has_children = has_children_callback;
}

void gui_synclist_set_playing_callback(struct gui_synclist * lists,
                                       list_is_playing is_playing_callback)
{
    lists->callback_is_playing = is_playing_callback;
}

void gui_synclist_set_mark_callback(struct gui_synclist * lists,
                                    int (*get_mark)(int item, void *data))
{
    lists->callback_get_mark = get_mark;
}

void gui_synclist_set_lead_callback(struct gui_synclist * lists,
        const char *(*get_lead)(int item, void *data, char *buf, size_t size),
        int digits)
{
    lists->callback_get_lead = get_lead;
    lists->lead_digits = digits;
    lists->lead_font = -1; /* to be measured */
}

void gui_synclist_set_value_callback(struct gui_synclist * lists,
        const char *(*get_value)(int item, void *data, char *buf, size_t size),
        const char *widest)
{
    lists->callback_get_value = get_value;
    strlcpy(lists->value_widest, widest ? widest : "", sizeof(lists->value_widest));
    lists->value_font = -1; /* to be measured */
}

void gui_synclist_set_block(struct gui_synclist * lists, int rows,
        void (*draw_block)(struct screen *display, int y, void *data))
{
    lists->block_rows = draw_block ? rows : 0;
    lists->callback_draw_block = draw_block;
}

void gui_synclist_set_subline_callback(struct gui_synclist * lists,
        const char *(*get_subline)(int item, void *data, char *buf, size_t size))
{
    lists->callback_get_subline = get_subline;
    /* as high as its rows are now, which takes fewer of them on the screen */
    FOR_NB_SCREENS(i)
        list_init_item_height(lists, i);
}

void gui_synclist_set_cover_callback(struct gui_synclist * lists,
        int (*get_cover)(int item, void *data, const fb_data **pixels))
{
    lists->callback_get_cover = get_cover;
}

void gui_synclist_set_initial_callback(struct gui_synclist *lists,
    const char *(*get_initial)(int item, void *data, char *buf, size_t size))
{
    lists->callback_get_initial = get_initial;
}

void gui_synclist_set_hint_callback(struct gui_synclist * lists,
                                    list_get_hint get_hint_callback)
{
    lists->callback_get_hint = get_hint_callback;
}

void gui_synclist_set_voice_callback(struct gui_synclist * lists,
                                     list_speak_item voice_callback)
{
    lists->callback_speak_item = voice_callback;
}

void gui_synclist_set_viewport_defaults(struct viewport *vp,
                                        enum screen_type screen)
{
    viewport_set_defaults(vp, screen);
}

#ifdef HAVE_LCD_COLOR
void gui_synclist_set_color_callback(struct gui_synclist * lists,
                                     list_get_color color_callback)
{
    lists->callback_get_item_color = color_callback;
}

void gui_synclist_set_sel_color(struct gui_synclist * lists,
                                struct list_selection_color *list_sel_color)
{
    lists->selection_color = list_sel_color;
    if(list_sel_color)
    {
        FOR_NB_SCREENS(i) /* might need to be only SCREEN_MAIN */
        {
            lists->parent[i]->fg_pattern = list_sel_color->fg_color;
            lists->parent[i]->bg_pattern = list_sel_color->bg_color;
        }
    }
    else
        list_init_viewports(lists);
}
#endif

static void gui_synclist_select_next_page(struct gui_synclist * lists,
                                          enum screen_type screen,
                                          bool allow_wrap)
{
    int nb_lines = list_get_nb_lines(lists, screen);
    if (lists->selected_size > 1)
        nb_lines = MAX(1, nb_lines/lists->selected_size);

    gui_list_select_at_offset(lists, nb_lines, allow_wrap);
}

static void gui_synclist_select_previous_page(struct gui_synclist * lists,
                                              enum screen_type screen,
                                              bool allow_wrap)
{
    int nb_lines = list_get_nb_lines(lists, screen);
    if (lists->selected_size > 1)
        nb_lines = MAX(1, nb_lines/lists->selected_size);

    gui_list_select_at_offset(lists, -nb_lines, allow_wrap);
}

/*
 * Makes all the item in the list scroll by one step to the right.
 * Should stop increasing the value when reaching the widest item value
 * in the list.
 */
static void gui_synclist_scroll_right(struct gui_synclist * lists)
{
    FOR_NB_SCREENS(i)
    {
        /* FIXME: This is a fake right boundry limiter. there should be some
        * callback function to find the longest item on the list in pixels,
        * to stop the list from scrolling past that point */
        lists->offset_position[i] += global_settings.screen_scroll_step;
        if (lists->offset_position[i] > 1000)
            lists->offset_position[i] = 1000;
    }
}

/*
 * Makes all the item in the list scroll by one step to the left.
 * stops at starting position.
 */
static void gui_synclist_scroll_left(struct gui_synclist * lists)
{
    FOR_NB_SCREENS(i)
    {
        lists->offset_position[i] -= global_settings.screen_scroll_step;
        if (lists->offset_position[i] < 0)
            lists->offset_position[i] = 0;
    }
}

/* Quick Scroll: the wheel turned at its stage of four rows a step or faster,
   through a list of more than a hundred, shows the letter of the row selected
   over it, as on a stock iPod; while it shows, each step goes a letter. It
   stays while the finger is on the wheel, or where that isn't known, as in
   the simulator, a second after the last step */
#define QUICK_SCROLL_SPEED 4
#define QUICK_SCROLL_ROWS  100
#ifdef HAVE_WHEEL_POSITION
/* LIFT: WHEEL_UNTOUCH_TIMEOUT (wheel_policy.c); HOLD caps a missed lift */
#define QUICK_SCROLL_HOLD  (10 * HZ)
#define QUICK_SCROLL_LIFT  (HZ * 15 / 100)
#define QUICK_SCROLL_LOOK  (HZ / 20)
#else
#define QUICK_SCROLL_HOLD  HZ
#endif
/* rows without a letter a step skips at most */
#define QUICK_SCROLL_SKIP  32

static const char *row_initial(struct gui_synclist *lists, int row,
                               char *buf, size_t size)
{
    const char *s = lists->callback_get_initial(row, lists->data, buf, size);
    return s && *s ? s : NULL;
}

static bool row_has_initial(struct gui_synclist *lists, int row,
                            const char *initial)
{
    char buf[16];
    const char *s = row_initial(lists, row, buf, sizeof(buf));
    return s && !strcmp(s, initial);
}

/* From a row with the letter, by steps doubling, then halving between a row
   with it and one without: a row without it next to one with it, -1 or
   nb_items past an end. The nearest one way as the letter's rows are
   together, as the list's order has them */
static int initial_edge(struct gui_synclist *lists, int row, int dir,
                        const char *initial)
{
    int with = row, without, step = 1;
    for (;;)
    {
        without = with + dir * step;
        if (without < 0 || without >= lists->nb_items)
        {
            without = dir > 0 ? lists->nb_items : -1;
            break;
        }
        if (!row_has_initial(lists, without, initial))
            break;
        with = without;
        step *= 2;
    }
    while ((without - with) * dir > 1)
    {
        const int mid = with + (without - with) / 2;
        if (row_has_initial(lists, mid, initial))
            with = mid;
        else
            without = mid;
    }
    return without;
}

/* A step by the letters: down, to the first row of the next one; up, to the
   first of the row's own, or of the one before from there. Past the last or
   the first, to the list's end, as Unknown Artist's row after the letters;
   into a longer run without one, as past the letters the database had room
   for, from where the list goes by rows */
static int initial_step(struct gui_synclist *lists, int row, int dir)
{
    char buf[16], own[16];
    const char *s = row_initial(lists, row, buf, sizeof(buf));
    if (!s)
        return row;
    strlcpy(own, s, sizeof(own));
    if (dir < 0)
    {
        const int first = initial_edge(lists, row, -1, own) + 1;
        if (first < row)
            return first;
    }
    int to = dir > 0 ? initial_edge(lists, row, 1, own) : row - 1;
    for (int n = 0; to >= 0 && to < lists->nb_items
                    && !(s = row_initial(lists, to, buf, sizeof(buf))); n++)
    {
        if (n == QUICK_SCROLL_SKIP)
            return to;
        to += dir;
    }
    if (to < 0 || to >= lists->nb_items)
    {
        to = dir > 0 ? lists->nb_items - 1 : 0;
        while (to != row && lists->callback_is_group
               && lists->callback_is_group(to, lists->data))
            to -= dir;
        return to;
    }
    if (dir > 0)
        return to;
    strlcpy(own, s, sizeof(own));
    return initial_edge(lists, to, -1, own) + 1;
}

static bool row_initial_drawn(struct gui_synclist *lists, int row)
{
    char buf[16];
    const char *s = row_initial(lists, row, buf, sizeof(buf));
    return s && list_initial_drawn(s);
}

static bool steps_by_initials(struct gui_synclist *lists, bool quick_step)
{
    return lists->callback_get_initial && lists->initial_steps
           && global_settings.jump_by_letter
           && (quick_step || (lists->initial_shown && lists->initial_until
                              && TIME_BEFORE(current_tick, lists->initial_until)))
           && row_initial_drawn(lists, lists->selected_item);
}

static void gui_list_select_by_initials(struct gui_synclist *lists, int dir,
                                        int steps)
{
    int row = lists->selected_item;
    while (steps-- > 0)
    {
        const int to = initial_step(lists, row, dir);
        if (to == row)
            break;
        row = to;
        /* a letter not shown: its alphabet goes by rows */
        if (!row_initial_drawn(lists, row))
            break;
    }
    gui_synclist_select_item(lists, row);
}

#ifdef HAVE_WHEEL_ACCELERATION
/* of the wheel's speed, wheel_data_speed() */
static bool quick_scroll_step(struct gui_synclist *lists, int speed)
{
    return speed >= QUICK_SCROLL_SPEED
           && lists->nb_items > QUICK_SCROLL_ROWS;
}
#endif

bool gui_synclist_keyclick_callback(int action, void* data)
{
    struct gui_synclist *lists = (struct gui_synclist *)data;

#ifdef HAVE_WHEEL_ACCELERATION
    /* no click where a letter step can't move */
    const int dir = action == ACTION_STD_NEXT || action == ACTION_STD_NEXTREPEAT ? 1
                  : action == ACTION_STD_PREV || action == ACTION_STD_PREVREPEAT ? -1 : 0;
    if (dir && steps_by_initials(lists, quick_scroll_step(lists,
                                     wheel_data_speed(get_action_data()))))
        return initial_step(lists, lists->selected_item, dir) != lists->selected_item;
#endif

    /* Block the beep if we're at the end of the list and we're not wrapping. */
    if (gui_list_groups_above(lists, lists->selected_item))
    {
        if (action == ACTION_STD_PREVREPEAT)
            return false;
        if (action == ACTION_STD_PREV && !lists->wraparound)
            return false;
    }

    if (lists->selected_item == lists->nb_items - lists->selected_size)
    {
        if (action == ACTION_STD_NEXTREPEAT)
            return false;
        if (action == ACTION_STD_NEXT && !lists->wraparound)
            return false;
    }

    return action != ACTION_NONE && !IS_SYSEVENT(action);
}

/*
 * Magic to make sure the list gets updated correctly if the skin does
 * something naughty like a full screen update when we are in a button
 * loop.
 *
 * The GUI_EVENT_NEED_UI_UPDATE event is registered for in list_do_action_timeout()
 * as a oneshot and current_lists updated. later current_lists is set to NULL
 * in gui_synclist_do_button() effectively disabling the callback.
*  This is done because if something is using the list UI they *must* be calling those
 * two functions in the correct order or the list wont work.
 */

/* a step of the wheel that moved the selection from was: the hint waits until
   it rests. One at an end that didn't, as without wraparound, leaves it */
static void hint_wait(const struct gui_synclist *lists, int was)
{
    if (!lists->callback_get_hint || lists->selected_item == was)
        return;
    hint_waiting = lists;
    hint_due = current_tick + HINT_DELAY;
}

static void _lists_uiviewport_update_callback(unsigned short id,
                                              void *data, void *userdata)
{
    (void)id;
    (void)data;
    (void)userdata;

    if (current_lists)
        gui_synclist_draw(current_lists);
}

bool gui_list_skip_track(int action)
{
    switch (action)
    {
        case ACTION_LIST_SKIPPREV:
            if (audio_status() & AUDIO_STATUS_PLAY)
            {
                struct mp3entry *id3 = audio_current_track();
                if (id3 && id3->elapsed >= DEFAULT_SKIP_THRESH)
                {
                    if (!chapters_skip(id3, -1))
                    {
                        audio_pre_ff_rewind();
                        audio_ff_rewind(0);
                    }
                }
                else
                    audio_prev();
            }
            return true;
        case ACTION_LIST_SKIPNEXT:
            if ((audio_status() & AUDIO_STATUS_PLAY)
                && !chapters_skip(audio_current_track(), 1))
                audio_next();
            return true;
        default:
            return false;
    }
}

bool gui_synclist_do_button(struct gui_synclist * lists, int *actionptr)
{
    int action = *actionptr;
    static bool pgleft_allow_cancel = false;
    bool quick_step = false;

#ifdef HAVE_WHEEL_ACCELERATION
    /* the rows by the list's length (wheel_policy.c): a short one, as a menu,
       a row a step; a long one as far as the wheel went, and further. Its
       lines are counted for the wheel's data only, as before: counting them
       sets the status bar's title (sb_set_title_text) */
    const unsigned int wheel_data = get_action_data();
    const struct wheel_rows wheel = wheel_list_rows(wheel_data, lists->nb_items,
        wheel_data_is_wheel(wheel_data) ? list_get_nb_lines(lists, SCREEN_MAIN)
                                        : 0);
    const int next_item_modifier = wheel.rows;
    quick_step = quick_scroll_step(lists, wheel.speed);
    const int wheel_steps = wheel.steps;
#else
    static int next_item_modifier = 1;
    static int last_accel_tick = 0;
    const int wheel_steps = 1;

    if (IS_SYSEVENT(action))
        return false;

    if (action != ACTION_TOUCHSCREEN)
    {
        if (global_settings.list_accel_start_delay)
        {
            int start_delay = global_settings.list_accel_start_delay * HZ;
            int accel_wait = global_settings.list_accel_wait * HZ;

            if (get_action_statuscode(NULL)&ACTION_REPEAT)
            {
                if (!last_accel_tick)
                    last_accel_tick = current_tick + start_delay;
                else if (TIME_AFTER(current_tick, last_accel_tick + accel_wait))
                {
                    last_accel_tick = current_tick;
                    next_item_modifier++;
                }
            }
            else if (last_accel_tick)
            {
                next_item_modifier = 1;
                last_accel_tick = 0;
            }
        }
    }
#endif
#if defined(HAVE_TOUCHSCREEN)
    if (action == ACTION_TOUCHSCREEN)
        action = *actionptr = gui_synclist_do_touchscreen(lists);
    else if (action > ACTION_TOUCHSCREEN_MODE)
        /* cancel kinetic if we got a normal button event */
        _gui_synclist_stop_kinetic_scrolling(lists);
#endif

    /* Disable the skin redraw callback */
    current_lists = NULL;

    /* the hint held back, as the wheel rests: the whole list again with it,
       where the selected row has one */
    if (hint_waiting == lists && action == ACTION_NONE
        && lists->callback_get_hint && !TIME_BEFORE(current_tick, hint_due))
    {
        hint_waiting = NULL;
        const char *hint = lists->callback_get_hint(lists->selected_item,
                                                    lists->data);
        if (hint && *hint)
            gui_synclist_draw(lists);
    }

    /* Quick Scroll's letter from a fast step on, in the same frame. Any other
       button takes it off at once, before its screen goes on: drawn without
       it, the list is what slides away (transition.c), or what shows as the
       music pauses. */
    bool taken_off = false, by_initials = false;
    if (lists->callback_get_initial)
    {
        switch (action)
        {
            case ACTION_STD_NEXT: case ACTION_STD_NEXTREPEAT:
            case ACTION_STD_PREV: case ACTION_STD_PREVREPEAT:
                by_initials = steps_by_initials(lists, quick_step);
                if (quick_step || by_initials)
                    lists->initial_until = current_tick + QUICK_SCROLL_HOLD;
                break;
            case ACTION_NONE:
#ifdef HAVE_WHEEL_POSITION
                if (lists->initial_until
                    && button_wheel_untouched_ticks() >= QUICK_SCROLL_LIFT)
                    lists->initial_until = 0;
#endif
                break;
            case ACTION_REDRAW:
                break;
            default:
                if (!IS_SYSEVENT(action))
                {
                    lists->initial_until = 0;
                    taken_off = true;
                }
                break;
        }
    }
    if (lists->initial_until && !TIME_BEFORE(current_tick, lists->initial_until))
        lists->initial_until = 0;
    if (lists->initial_shown && !lists->initial_until
        && (taken_off || action == ACTION_NONE))
        gui_synclist_draw(lists);

    /* repeat actions block list wraparound */
    bool allow_wrap = lists->wraparound;
    const int was = lists->selected_item;

    switch (action)
    {
        case ACTION_REDRAW:
            gui_synclist_draw(lists);
            return true;

#ifdef SIMULATOR /* BUGFIX sim doesn't scroll lists from other threads */
        case ACTION_NONE:
        {
            extern struct scroll_screen_info lcd_scroll_info;
            struct scroll_screen_info *si = &lcd_scroll_info;

            for (int index = 0; index < si->lines; index++)
            {
                struct scrollinfo *s = &si->scroll[index];
                if (s->vp && (s->vp->flags & VP_FLAG_VP_DIRTY))
                {
                    s->vp->flags &= ~VP_FLAG_VP_SET_CLEAN;
                    lcd_update_viewport_rect(s->x, s->y, s->width, s->height);
                }
            }

            break;
        }
#endif

#ifdef HAVE_VOLUME_IN_LIST
        case ACTION_LIST_VOLUP:
            adjust_volume(1);
            return true;
        case ACTION_LIST_VOLDOWN:
            adjust_volume(-1);
            return true;
#endif
        case ACTION_LIST_PLAYPAUSE:
            /* a remote's Play with the radio on, which audio_status() doesn't
               show: the radio paused or played on in place, not another
               screen opened; the iPod's own Play as before */
            if ((get_action_statuscode(NULL) & ACTION_REMOTE)
                && radio_play_pause())
            {
                do_sbs_update_callback(0, NULL);
                return true;
            }
            if (!(audio_status() & AUDIO_STATUS_PLAY))
            {
                /* nothing to pause, let the caller resume in the WPS */
                *actionptr = ACTION_TREE_WPS;
                return false;
            }
            wps_do_playpause(false);
            /* show the new play state in the statusbar right away */
            do_sbs_update_callback(0, NULL);
            return true;

        case ACTION_LIST_SKIPPREV:
        case ACTION_LIST_SKIPNEXT:
            gui_list_skip_track(action);
            return true;
        case ACTION_STD_PREVREPEAT:
            allow_wrap = false; /* Prevent list wraparound on repeating actions */
            /*Fallthrough*/
        case ACTION_STD_PREV:
            if (by_initials)
                gui_list_select_by_initials(lists, -1, wheel_steps);
            else
                gui_list_select_at_offset(lists, -next_item_modifier, allow_wrap);
            hint_wait(lists, was);
#ifndef HAVE_WHEEL_ACCELERATION
            if (button_queue_count() < FRAMEDROP_TRIGGER)
#endif
                gui_synclist_draw(lists);
            yield();
            *actionptr = ACTION_STD_PREV;
            return true;

        case ACTION_STD_NEXTREPEAT:
            allow_wrap = false; /* Prevent list wraparound on repeating actions */
            /*Fallthrough*/
        case ACTION_STD_NEXT:
            if (by_initials)
                gui_list_select_by_initials(lists, 1, wheel_steps);
            else
                gui_list_select_at_offset(lists, next_item_modifier, allow_wrap);
            hint_wait(lists, was);
#ifndef HAVE_WHEEL_ACCELERATION
            if (button_queue_count() < FRAMEDROP_TRIGGER)
#endif
                gui_synclist_draw(lists);
            yield();
            *actionptr = ACTION_STD_NEXT;
            return true;

        case ACTION_TREE_PGRIGHT:
            gui_synclist_scroll_right(lists);
            gui_synclist_draw(lists);
            yield();
            return true;
        case ACTION_TREE_ROOT_INIT:
         /* After this button press ACTION_TREE_PGLEFT is allowed
            to skip to root. ACTION_TREE_ROOT_INIT must be defined in the
            keymaps as a repeated button press (the same as the repeated
            ACTION_TREE_PGLEFT) with the pre condition being the non-repeated
            button press. Leave out ACTION_TREE_ROOT_INIT in your keymaps to
            disable cancel action by PGLEFT key (e.g. if PGLEFT and CANCEL
            are mapped to different keys) */
            if (lists->offset_position[0] == 0)
            {
                pgleft_allow_cancel = true;
                *actionptr = ACTION_STD_MENU;
                return true;
            }
            *actionptr = ACTION_TREE_PGLEFT;
            /* fallthrough */
        case ACTION_TREE_PGLEFT:
            if(pgleft_allow_cancel && (lists->offset_position[0] == 0))
            {
                *actionptr = ACTION_STD_CANCEL;
                return false;
            }
            gui_synclist_scroll_left(lists);
            gui_synclist_draw(lists);
            pgleft_allow_cancel = false; /* stop ACTION_TREE_PAGE_LEFT
                                            skipping to root */
            yield();
            return true;
/* for pgup / pgdown, we are obliged to have a different behaviour depending
 * on the screen for which the user pressed the key since for example, remote
 * and main screen doesn't have the same number of lines */
        case ACTION_LISTTREE_PGUP:
        {
            int screen =
#ifdef HAVE_REMOTE_LCD
                get_action_statuscode(NULL)&ACTION_REMOTE ?
                         SCREEN_REMOTE :
#endif
                                          SCREEN_MAIN;
            gui_synclist_select_previous_page(lists, screen, false);
            gui_synclist_draw(lists);
            yield();
            *actionptr = ACTION_STD_NEXT;
        }
        return true;

        case ACTION_LISTTREE_PGDOWN:
        {
            int screen =
#ifdef HAVE_REMOTE_LCD
                get_action_statuscode(NULL)&ACTION_REMOTE ?
                         SCREEN_REMOTE :
#endif
                                          SCREEN_MAIN;
            gui_synclist_select_next_page(lists, screen, false);
            gui_synclist_draw(lists);
            yield();
            *actionptr = ACTION_STD_PREV;
        }
        return true;
    }
    if(lists->scheduled_talk_tick
       && TIME_AFTER(current_tick, lists->scheduled_talk_tick))
        /* scheduled postponed item announcement is due */
        _gui_synclist_speak_item(lists);
    /* another song playing, as by ⏭ or its end: its speaker moves, all of the
       list drawn again, as it is for any change */
    if (lists->callback_is_playing
        && gui_synclist_song_playing() != lists->playing_shown)
        gui_synclist_draw(lists);
    return false;
}

int list_do_action_timeout(struct gui_synclist *lists, int timeout)
/* Returns the lowest of timeout or the delay until a postponed
   scheduled announcement is due (if any). */
{
    add_event_ex(GUI_EVENT_NEED_UI_UPDATE, true, _lists_uiviewport_update_callback, NULL);
    current_lists = lists;
    /* Quick Scroll's letter taken off as it's due */
    if (lists->initial_shown)
    {
        long delay = lists->initial_until ? lists->initial_until - current_tick : 0;
        if (delay < 0)
            delay = 0;
#ifdef HAVE_WHEEL_POSITION
        delay = MIN(delay, QUICK_SCROLL_LOOK);
#endif
        if (timeout > delay || timeout == TIMEOUT_BLOCK)
            timeout = delay;
    }
    /* the hint held back, as it's due */
    if (hint_waiting == lists)
    {
        const long delay = MAX(hint_due - current_tick, 0);
        if (timeout > delay || timeout == TIMEOUT_BLOCK)
            timeout = delay;
    }
    if(lists->scheduled_talk_tick)
    {
        long delay = lists->scheduled_talk_tick -current_tick +1;
        /* +1 because the trigger condition uses TIME_AFTER(), which
           is implemented as strictly greater than. */
        if(delay < 0)
            delay = 0;
        if(timeout > delay || timeout == TIMEOUT_BLOCK)
            timeout = delay;
    }
    return timeout;
}

bool list_do_action(int context, int timeout,
                    struct gui_synclist *lists, int *action)
/* Combines the get_action() (with possibly overridden timeout) and
   gui_synclist_do_button() calls. Returns the list action from
   do_button, and places the action from get_action in *action. */
{
    timeout = list_do_action_timeout(lists, timeout);
    keyclick_set_callback(gui_synclist_keyclick_callback, lists);
    *action = get_action(context, timeout);
    return gui_synclist_do_button(lists, action);
}

/* Simple use list implementation */
static int simplelist_line_count = 0, simplelist_line_remaining;
static int simplelist_line_pos;
/* buffer shared with bitmap/list code */
char simplelist_buffer[SIMPLELIST_MAX_LINES * SIMPLELIST_MAX_LINELENGTH];
static const char *simplelist_text[SIMPLELIST_MAX_LINES];
/* reset the amount of lines shown in the list to 0 */
void simplelist_reset_lines(void)
{
    simplelist_line_pos = 0;
    simplelist_line_remaining = sizeof(simplelist_buffer);
    simplelist_line_count = 0;
}
/* get the current amount of lines shown */
int simplelist_get_line_count(void)
{
    return simplelist_line_count;
}

/* set/edit a line pointer in the list. */
void simplelist_setline(const char *text)
{
    int line_number = simplelist_line_count++;
    if (simplelist_line_count >= SIMPLELIST_MAX_LINES)
        simplelist_line_count = 0;
    simplelist_text[line_number] = text;
}

/* add/edit a line in the list.
   if line_number > number of lines shown it adds the line,
   else it edits the line */
void simplelist_addline(const char *fmt, ...)
{
    va_list ap;
    size_t len = simplelist_line_remaining;

    char *bufpos = &simplelist_buffer[simplelist_line_pos];
    simplelist_setline(bufpos);

    va_start(ap, fmt);
    len = vsnprintf(bufpos, simplelist_line_remaining, fmt, ap);
    va_end(ap);
    len++;
    simplelist_line_remaining -= len;
    simplelist_line_pos += len;
}

static const char* simplelist_static_getname(int item,
                                             void * data,
                                             char *buffer,
                                             size_t buffer_len)
{
    (void)data; (void)buffer; (void)buffer_len;
    /* Note: buffer shouldn't be used..
     *  simplelist_buffer[] is already referenced by simplelist_text[] */
    return simplelist_text[item];
}

bool simplelist_show_list(struct simplelist_info *info)
{
    struct gui_synclist lists;
    int action, old_line_count = simplelist_line_count;
    list_get_name *getname;
    int line_count;
    bool ret = false;

    if (info->get_name)
    {
        getname = info->get_name;
        line_count = info->count;
    }
    else
    {
        getname = simplelist_static_getname;
        line_count = simplelist_line_count;
    }

    FOR_NB_SCREENS(i)
    {
        sb_set_persistent_title(info->title, info->title_icon, i);
        viewportmanager_theme_enable(i, !info->hide_theme, NULL);
    }

    gui_synclist_init(&lists, getname,  info->callback_data,
                      info->scroll_all, info->selection_size, NULL);

    if (info->title)
        gui_synclist_set_title(&lists, info->title, info->title_icon);

    gui_synclist_set_icon_callback(&lists, info->get_icon);
    gui_synclist_set_voice_callback(&lists, info->get_talk);
#ifdef HAVE_LCD_COLOR
    gui_synclist_set_color_callback(&lists, info->get_color);
    if (info->selection_color)
        gui_synclist_set_sel_color(&lists, info->selection_color);
#endif

    if (info->action_callback)
        info->action_callback(ACTION_REDRAW, &lists);

    gui_synclist_set_nb_items(&lists, line_count*info->selection_size);

    gui_synclist_select_item(&lists, info->selection);

    gui_synclist_draw(&lists);

    if (info->speak_onshow)
        gui_synclist_speak_item(&lists);

    while(1)
    {
        list_do_action(CONTEXT_TREE|ALLOW_SOFTLOCK, info->timeout, &lists, &action);

        /* We must yield in this case or no other thread can run */
        if (info->timeout == TIMEOUT_NOBLOCK)
            yield();

        if (info->action_callback)
        {
            bool stdok = action==ACTION_STD_OK;
            action = info->action_callback(action, &lists);
            if (stdok && action == ACTION_STD_CANCEL)
            {
                /* callback asked us to exit */
                info->selection = gui_synclist_get_sel_pos(&lists);
                break;
            }

            if (info->get_name == NULL)
                gui_synclist_set_nb_items(&lists,
                        simplelist_line_count*info->selection_size);
        }
        if (action == ACTION_STD_CANCEL)
        {
            info->selection = -1;
            break;
        }
        else if (action == ACTION_STD_MENU)
        {
            menu_request_root();
            info->selection = -1;
            break;
        }
        else if (action == ACTION_TREE_WPS)
        {
            info->selection = -2;
            break;
        }
        else if (action == ACTION_STD_OK)
        {
            info->selection = gui_synclist_get_sel_pos(&lists);
            break;
        }
        else if ((action == ACTION_REDRAW) ||
                 (list_is_dirty(&lists)) ||
                 (old_line_count != simplelist_line_count))
        {
            if (info->get_name == NULL)
            {
                gui_synclist_set_nb_items(&lists,
                        simplelist_line_count*info->selection_size);
            }
            gui_synclist_draw(&lists);
            old_line_count = simplelist_line_count;
        }
        else if(default_event_handler(action) == SYS_USB_CONNECTED)
        {
            ret = true;
            break;
        }
    }
    talk_shutup();

    gui_synclist_scroll_stop(&lists);

#ifdef HAVE_LCD_COLOR
    if (info->selection_color)
        gui_synclist_set_sel_color(&lists, NULL);
#endif

    FOR_NB_SCREENS(i)
    {
        sb_set_persistent_title(info->title, info->title_icon, i);
        viewportmanager_theme_undo(i, false);
    }
    return ret;
}

void simplelist_info_init(struct simplelist_info *info, char* title,
                          int count, void* data)
{
    info->title = title;
    info->count = count;
    info->selection_size = 1;
    info->scroll_all = false;
    info->hide_theme = false;
    info->speak_onshow = true;
    info->timeout = HZ/10;
    info->selection = 0;
    info->action_callback = NULL;
    info->title_icon = Icon_NOICON;
    info->get_icon = NULL;
    info->get_name = NULL;
    info->get_talk = NULL;
#ifdef HAVE_LCD_COLOR
    info->get_color = NULL;
    info->selection_color = NULL;
#endif
    info->callback_data = data;
    simplelist_line_count = 0;
}
