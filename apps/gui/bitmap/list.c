/***************************************************************************
 *             __________               __   ___.
 *   Open      \______   \ ____   ____ |  | _\_ |__   _______  ___
 *   Source     |       _//  _ \_/ ___\|  |/ /| __ \ /  _ \  \/  /
 *   Jukebox    |    |   (  <_> )  \___|    < | \_\ (  <_> > <  <
 *   Firmware   |____|_  /\____/ \___  >__|_ \|___  /\____/__/\_ \
 *                     \/            \/     \/    \/            \/
 *
 * Copyright (C) 2007 by Jonathan Gordon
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

/* This file contains the code to draw the list widget on BITMAP LCDs. */

#include "config.h"
#include "system.h"
#include "lcd.h"
#include "font.h"
#include "button.h"
#include "string.h"
#include "string-extra.h"
#include "settings.h"
#include "kernel.h"
#include "file.h"

#include "action.h"
#include "screen_access.h"
#include "list.h"
#include "cover_caution.h"
#include "scrollbar.h"
#include "lang.h"
#include "language.h"
#include "sound.h"
#include "misc.h"
#include "viewport.h"
#include "statusbar-skinned.h"
#include "debug.h"
#include "line.h"
#include "menu.h"
#include "fixedpoint.h"
#include "rbunicode.h"
#include "rbpaths.h"

#define ICON_PADDING 1
#define ICON_PADDING_S "1"

#ifdef HAVE_TOUCHSCREEN
/* used in gui_synclist->scroll_mode */
enum {
    SCROLL_NONE = 0,        /* no scrolling */
    SCROLL_BAR,             /* scroll by using the scrollbar */
    SCROLL_SWIPE,           /* scroll by wiping over the screen */
    SCROLL_KINETIC,         /* state after releasing swipe */
};
#endif

/* these are static to make scrolling work */
static struct viewport list_text[NB_SCREENS], title_text[NB_SCREENS];

/* list-private helpers from the generic list.c (move to header?) */
int gui_list_get_item_offset(struct gui_synclist * gui_list, int item_width,
                             int text_pos, struct screen * display,
                             struct viewport *vp);
bool list_display_title(struct gui_synclist *list, enum screen_type screen);
int list_get_nb_lines(struct gui_synclist *list, enum screen_type screen);

void gui_synclist_scroll_stop(struct gui_synclist *lists)
{
    FOR_NB_SCREENS(i)
    {
        screens[i].scroll_stop_viewport(&list_text[i]);
        screens[i].scroll_stop_viewport(&title_text[i]);
        line_scroll_stop_parts(&screens[i]);
        screens[i].scroll_stop_viewport(lists->parent[i]);
    }
}

/* Draw the list...
    internal screen layout:
        -----------------
        |TI|  title     |   TI is title icon
        -----------------
        | | |            |
        |S|I|            |   S - scrollbar
        | | | items      |   I - icons
        | | |            |
        ------------------

        Note: This image is flipped horizontally when the language is a
        right-to-left one (Hebrew, Arabic)
*/

static int list_icon_width(enum screen_type screen)
{
    return get_icon_width(screen) + ICON_PADDING * 2;
}

static void _default_listdraw_fn(struct list_putlineinfo_t *list_info)
{
    struct screen *display = list_info->display; 
    int x = list_info->x;
    int y = list_info->y;
    int item_indent = list_info->item_indent;
    int item_offset = list_info->item_offset;
    int icon = list_info->icon;
    bool is_selected = list_info->is_selected;
    bool is_title = list_info->is_title;
    bool show_cursor = list_info->show_cursor;
    bool have_icons = list_info->have_icons;
    struct line_desc *linedes = list_info->linedes;
    const char *dsp_text = list_info->dsp_text;

    if (is_title)
    {
        if (have_icons)
            display->put_line(x, y, linedes, "$"ICON_PADDING_S"I$t",
                    icon, dsp_text);
        else
            display->put_line(x, y, linedes, "$t", dsp_text);
    }
    else if (show_cursor && have_icons)
    {
    /* the list can have both, one of or neither of cursor and item icons,
     * if both don't apply icon padding twice between the icons */
        display->put_line(x, y, 
                linedes, "$*s$"ICON_PADDING_S"I$i$"ICON_PADDING_S"s$*t",
                item_indent, is_selected ? Icon_Cursor : Icon_NOICON,
                icon, item_offset, dsp_text);
    }
    else if (show_cursor || have_icons)
    {
        display->put_line(x, y, linedes, "$*s$"ICON_PADDING_S"I$*t", item_indent,
                show_cursor ? (is_selected ? Icon_Cursor:Icon_NOICON):icon,
                item_offset, dsp_text);
    }
    else
    {
        display->put_line(x, y, linedes, "$*s$*t", item_indent, item_offset, dsp_text);
    }
}

static bool draw_title(struct screen *display,
                       struct gui_synclist *list,
                       list_draw_item *callback_draw_item)
{
    const int screen = display->screen_type;
    struct viewport *title_text_vp = &title_text[screen];
    struct line_desc linedes = LINE_DESC_DEFINIT;

    if (sb_set_title_text(list->title, list->title_icon, screen))
        return false; /* the sbs is handling the title */
    display->scroll_stop_viewport(title_text_vp);
    if (!list_display_title(list, screen))
        return false;
    *title_text_vp = *(list->parent[screen]);
    linedes.height = list->line_height[screen];
    title_text_vp->height = linedes.height;

#if LCD_DEPTH > 1
    /* XXX: Do we want to support the separator on remote displays? */
    if (display->screen_type == SCREEN_MAIN && global_settings.list_separator_height != 0)
        linedes.separator_height = abs(global_settings.list_separator_height)
                                + (lcd_get_dpi() > 200 ? 2 : 1);
#endif

#ifdef HAVE_LCD_COLOR
    if (list->title_color >= 0)
        linedes.style |= (STYLE_COLORED|list->title_color);
#endif
    linedes.scroll = true;

    display->set_viewport(title_text_vp);
    int icon = list->title_icon;
    int icon_w = list_icon_width(display->screen_type);
    bool have_icons = false;
    if (icon != Icon_NOICON && list->show_icons)
    {
        have_icons = true;
    }

    struct list_putlineinfo_t list_info =
    {
        .x = 0, .y = 0, .item_indent = 0, .item_offset = 0,
         .line = -1, .icon = icon, .icon_width = icon_w,
        .display = display, .vp = title_text_vp, .linedes = &linedes, .list = list,
        .dsp_text = list->title,
        .is_selected = false, .is_title = true, .show_cursor = false,
        .have_icons = have_icons
    };
    callback_draw_item(&list_info);

    return true;
}

/* The lists' fonts other than the names', by the theme's table: loaded after
   the skins', music stopped, and kept until another theme comes, the lists'
   own whatever skin names them too */
#define HINT_FONT    ui_font_file(UI_FONT_HINT)
#define LEAD_FONT    ui_font_file(UI_FONT_LEAD)
#define VALUE_FONT   ui_font_file(UI_FONT_VALUE)
#define SUBLINE_FONT ui_font_file(UI_FONT_SUBLINE) /* the status bar's too */

static int list_font_ids[UI_FONT_INITIAL - UI_FONT_HINT];
static const struct ui_theme *list_fonts_theme;

void list_unload_fonts(void)
{
    for (size_t i = 0; list_fonts_theme && i < ARRAYLEN(list_font_ids); i++)
    {
        if (list_font_ids[i] >= 0)
            font_unload(list_font_ids[i]);
    }
    list_fonts_theme = NULL;
}

void list_load_fonts(void)
{
    /* every role but the list's own and Quick Scroll's: a file of two roles,
       or of a skin's too, is loaded once and counted for each */
    const struct ui_theme *const theme = ui_theme_current();
    if (list_fonts_theme != theme)
        list_unload_fonts();
    /* one refused before is asked for again */
    for (size_t i = 0; i < ARRAYLEN(list_font_ids); i++)
    {
        if (list_fonts_theme != theme || list_font_ids[i] < 0)
            list_font_ids[i] = font_load_ex(ui_font_file(UI_FONT_HINT + i), 0,
                                            global_settings.glyphs_to_cache);
    }
    list_fonts_theme = theme;
}

/* the one list that pins its groups' names, or NULL */
static const struct gui_synclist *pinned_groups;

#ifdef HAVE_LCD_COLOR
/* whether the list's selected row is in the theme's colours for Settings */
static bool settings_selection(const struct gui_synclist *list)
{
    return list->selection_look == LIST_SELECTION_SETTINGS
           && ui_metric(UI_METRIC_SETTINGS_SELECTION);
}
#endif

void list_pin_groups(const struct gui_synclist *list)
{
    pinned_groups = list;
}

/* the one list that pins its sections' names, and how it finds a row's
   section (list_pin_sections()), or NULL */
static const struct gui_synclist *pinned_sections;
static list_section_of *pinned_section_of;

void list_pin_sections(const struct gui_synclist *list,
                       list_section_of *section_of)
{
    pinned_sections = section_of ? list : NULL;
    pinned_section_of = section_of;
}

void list_unpin_sections(const struct gui_synclist *list)
{
    if (pinned_sections == list)
        list_pin_sections(NULL, NULL);
}

int list_pinned_row(const struct gui_synclist *list, int start)
{
    if ((list != pinned_groups && list != pinned_sections)
        || !list->callback_is_group || list_groups_light(list)
        || start <= 0 || start >= list->nb_items
        || list->callback_is_group(start, list->data)
        || (start >= list->selected_item
            && start < list->selected_item + list->selected_size))
        return -1;
    /* over a group's or a section's last row too, the next one's name under
       it: two names in a row for that step, rather than one that vanishes */
    if (list == pinned_sections)
        return pinned_section_of(start, list->data);
    int pinned = start - 1;
    while (pinned >= 0 && !list->callback_is_group(pinned, list->data))
        pinned--;
    return pinned;
}

/* A group's or a section's name in Classic: the status line's ground
   (approved mockup 8a), its rows over its hairline as its skin's backdrop
   has them, drawn out between a hairline of the bar's own over and under
   them (UI_CLASSIC_BAR_LINE): over the bar's height less two, or less one
   at the list's top, where none is over it, under the status line's
   hairline or Search's rule, and the first row is drawn twice. Each
   row from the dither of 8 columns no glyph is over, which the brightness
   strip takes too (brightness_strip.c). In the dark look the dark one's.
   Without that backdrop, or under a status skin or a backdrop not
   Classic's own (one picked in the file browser), whose ground the name's
   colour may not suit, UI_COLOUR_GROUP_BAR's grey */
void list_group_ground(struct screen *display, int y, int width, int height)
{
#if LCD_DEPTH >= 16
    const fb_data *backdrop = skin_status_backdrop();
    const int status = UI_CLASSIC_STATUS_ROWS;
    if (backdrop && height > 2 && width <= LCD_WIDTH && ui_theme_status_own())
    {
        static fb_data line[LCD_WIDTH];
        const int phase = (*display->current_viewport)->x;
        const bool top_line = y > 0;
        /* by the look loaded, as the ground is: its ground colour, set with
           the skins, which Night Mode's schedule loads after it sets the
           dark look (as the name's colour, menu.c) */
        const bool dark = RGB_UNPACK_GREEN(global_settings.bg_color) < 128;
        const fb_data edge = FB_SCALARPACK(dark ? UI_CLASSIC_BAR_LINE_DARK
                                                : UI_CLASSIC_BAR_LINE);
        for (int i = 0; i < height; i++)
        {
            if ((i == 0 && top_line) || i == height - 1)
            {
                for (int x = 0; x < 8; x++)
                    line[x] = edge;
            }
            else
            {
                /* its first and last rows as the status line's */
                const int r = height > 3
                              ? MAX(i - 1, 0) * (status - 2) / (height - 3) : 0;
                const fb_data *src = backdrop + r * LCD_WIDTH + 100;
                for (int x = 0; x < 8; x++)
                    line[x] = src[(phase + x) & 7];
            }
            /* the 8 repeated by doubling copies: each step of the wheel
               draws this for every name shown */
            for (int n = 8; n < width; n *= 2)
                memcpy(&line[n], line, MIN(n, width - n) * sizeof(*line));
            display->bitmap_part(line, 0, 0, LCD_WIDTH, 0, y + i, width, 1);
        }
        return;
    }
#endif
    const unsigned fg = display->get_foreground();
    display->set_drawmode(DRMODE_SOLID);
    display->set_foreground(LIST_GROUP_BAR_COLOUR);
    display->fillrect(0, y, width, height);
    display->set_foreground(fg);
}

/* The band of hints under a list of settings: the hint of the row selected,
   in three lines at most. 14 px in two lines was too small to read at a
   glance, and 17 px hardly larger. */
#define HINT_X      ui_metric(UI_METRIC_HINT_X)
#define HINT_TOP    ui_metric(UI_METRIC_HINT_TOP)
#define HINT_PITCH  ui_metric(UI_METRIC_HINT_PITCH)
#define HINT_LINES  3
/* between a hint's text and a line's thumb beside it; none in the iPod
   photo's narrower band, whose every column the text keeps: a gap of 1 to
   4 px there cut 8 to 32 more of the languages' hints short of three lines */
#ifdef UI_220X176
#define HINT_BAR_GAP 0
#else
#define HINT_BAR_GAP 4
#endif
#define HINT_BYTES  192

static int hint_font(void)
{
    return font_find(HINT_FONT); /* -1 without its file: the band empty */
}

/* Albums' years and songs' numbers, lighter than the names they're before.
   In the list's own without its file. */
static int list_lead_font(int list_font)
{
    const int font = font_find(LEAD_FONT);
    return font < 0 ? list_font : font;
}

/* Songs' lengths at the right of an album's rows: lighter than the numbers
   before the names, whose column is narrow. In the list's own without its
   file. */
static int list_value_font(int list_font)
{
    const int font = font_find(VALUE_FONT);
    return font < 0 ? list_font : font;
}

/* The second line of a row of two, as an album's year and artist: smaller
   and lighter than the name over it. In the list's own as the theme loads,
   or with a theme without it. */
int list_subline_font(int list_font)
{
    const int font = font_find(SUBLINE_FONT);
    return font < 0 ? list_font : font;
}

/* A row of two lines: the name's part, as high as the name's capitals, its
   accents and what goes below the line take, which its font's cell has some
   rows more than, and the second line's under it, its cell and a gap. With
   the theme's 24 and 14 px fonts, 19 and 17: six rows on the screen, and its
   two lines read as one row, closer than to the next one's name. The name's
   cell starts a row above its part and ends four rows into the next, which
   it draws nothing in (line.c keeps it to its part) */
#define NAME_PART_CUT  ui_metric(UI_METRIC_NAME_PART_CUT) /* the name's cell's rows outside what it draws */
#define SUBLINE_GAP    ui_metric(UI_METRIC_SUBLINE_GAP)
#define NAME_TEXT_DY   ui_metric(UI_METRIC_NAME_TEXT_DY) /* its cell's rows lower than in the middle of its part */
#define SUBLINE_TOP_DY ui_metric(UI_METRIC_SUBLINE_TOP_DY)
#define COVER_GAP      ui_metric(UI_METRIC_ROW_COVER_GAP) /* from a cover to the text */
static int list_name_height(int font)
{
    return font_get(font)->height - NAME_PART_CUT;
}

int list_two_lines_height(int font)
{
    return list_name_height(font) + font_get(list_subline_font(font))->height
           + SUBLINE_GAP;
}

/* A light group's name (list_light_groups()): alone on the row's ground, in
   the group's font and colour, or the accent in a theme whose headings are
   in it (Modern's), its font's cell LIGHT_GROUP_UNDER rows over the row's
   end, the rest of the row over it; cut with an ellipsis at the values'
   margin */
#define LIGHT_GROUP_UNDER 2
static void draw_light_group(struct list_putlineinfo_t *info)
{
    struct screen *display = info->display;
    struct line_desc linedes = *info->linedes;
    linedes.style = STYLE_DEFAULT;
    display->put_line(info->x, info->y, &linedes, "");
    const int name_font = info->vp->font;
    const int font = font_find(ui_font_file(UI_FONT_GROUP));
    const unsigned old_fg = display->get_foreground();
    display->set_foreground(ui_metric(UI_METRIC_GROUP_BAR) == 3 ?
                            ui_colour(UI_COLOUR_ACCENT) : LIST_GROUP_COLOUR);
    display->set_drawmode(DRMODE_FG);
    if (font >= 0)
        info->vp->font = font;
    char fitted[MAX_PATH];
    const char *text = line_fit(info->dsp_text, info->vp->font,
                                info->vp->width - info->x - info->item_indent
                                - ui_metric(UI_METRIC_VALUE_MARGIN),
                                fitted, sizeof(fitted));
    if (text)
        display->putsxy(info->x + info->item_indent,
                        info->y + linedes.height - LIGHT_GROUP_UNDER
                        - (int)font_get(info->vp->font)->height, text);
    info->vp->font = name_font;
    display->set_drawmode(DRMODE_SOLID);
    display->set_foreground(old_fg);
}

/* Quick Scroll's letter over a list, in Inter of 52 px, its capitals three
   times as tall as the list's: loaded whole after the theme's fonts, music
   stopped, and kept as they are, so that a fast turn of the wheel never waits
   for the disk. It gives its place up to any font loaded later with every
   place taken, a theme's or the library's, and comes again with the theme
   next; meanwhile the letter is in the list's own font. */
#define INITIAL_FONT   ui_font_file(UI_FONT_INITIAL)
#define INITIAL_GLYPHS 160 /* more than it has: all of it read */

void list_load_initial_font(void)
{
    if (font_find(INITIAL_FONT) < 0)
        font_set_yielding(font_load_ex(INITIAL_FONT, 0, INITIAL_GLYPHS));
}

/* Whether Quick Scroll shows a letter and steps by it: its own font has it,
   as the capitals of Latin, Greek and Cyrillic; another alphabet's, its rows
   go by as rows. Any while that font is away, in the list's. */
bool list_initial_drawn(const char *letter)
{
    const int font = font_find(INITIAL_FONT);
    return font < 0 || line_font_has(font, letter);
}

/* the letter for the row selected while it's due, NULL if it isn't or the
   row has none */
static const char *list_initial(struct gui_synclist *list, enum screen_type screen,
                                char *buf, size_t size)
{
    if (screen != SCREEN_MAIN || !list->callback_get_initial || !list->initial_until
        || !TIME_BEFORE(current_tick, list->initial_until))
        return NULL;
    const char *text = list->callback_get_initial(list->selected_item, list->data,
                                                  buf, size);
    return text && *text && list_initial_drawn(text) ? text : NULL;
}

/* What doesn't start a line of Chinese or Japanese: the punctuation that
   closes what's before it and Japanese's small kana. "。" went to a line of
   its own once its font's spacing made it as wide as a letter. */
static bool keeps_with_before(ucschar_t ch)
{
    switch (ch)
    {
    case 0x3001: case 0x3002:                           /* 、。 */
    case 0x3009: case 0x300b: case 0x300d: case 0x300f: /* 〉》」』 */
    case 0x3011: case 0x3015: case 0x3017: case 0x3019: /* 】〕〗〙 */
    case 0x301b: case 0x30fb: case 0x30fc:              /* 〛・ー */
    case 0x3041: case 0x3043: case 0x3045: case 0x3047: /* ぁぃぅぇ */
    case 0x3049: case 0x3063: case 0x3083: case 0x3085: /* ぉっゃゅ */
    case 0x3087: case 0x308e:                           /* ょゎ */
    case 0x30a1: case 0x30a3: case 0x30a5: case 0x30a7: /* ァィゥェ */
    case 0x30a9: case 0x30c3: case 0x30e3: case 0x30e5: /* ォッャュ */
    case 0x30e7: case 0x30ee: case 0x30f5: case 0x30f6: /* ョヮヵヶ */
    case 0xff01: case 0xff09: case 0xff0c: case 0xff0e: /* ！），． */
    case 0xff1a: case 0xff1b: case 0xff1f:              /* ：；？ */
    case 0xff3d: case 0xff5d:                           /* ］｝ */
        return true;
    }
    return false;
}

/* Chinese and Japanese, which have no spaces: a line may end before any of
   their letters but those */
static bool breaks_before(ucschar_t ch)
{
    return ((ch >= 0x2e80 && ch <= 0x9fff) || (ch >= 0xf900 && ch <= 0xfaff)
            || (ch >= 0xff00 && ch <= 0xffef)) && !keeps_with_before(ch);
}

/* A line of the text from p, as wide as width at most: up to the last space,
   or letter of Chinese or Japanese, where it fits, or, for a word longer than
   a line, as many of its letters, one at least. Measured as it's drawn, by
   the parts between the places a line may end, where Arabic's letters stop
   joining: they take the forms of the letters beside them, and a mark drawn
   over the letter before it, as Hindi's vowels, takes no width. Its end.
   tools/check_hints.py wraps them the same. */
static const char *hint_line(const char *p, int font, int width)
{
    const char *q = p, *end = NULL;
    int sum = 0;
    while (true)
    {
        ucschar_t ch;
        const char *next = (const char *)utf8decode((const unsigned char *)q, &ch);
        if (ch == 0 || (q > p && (ch == ' ' || breaks_before(ch))))
        {
            const char *from = end ? end : p;
            int w;
            /* no longer than the line's buffer, whatever its width */
            if (q - p > HINT_BYTES - 4)
                break;
            font_getstringnsize((const unsigned char *)from, q - from, &w, NULL, font);
            if (sum + w > width)
                break;
            sum += w;
            end = q;
            if (ch == 0)
                break;
        }
        q = next;
    }
    if (end)
        return end;
    /* the letters that fit, of those that start and end within the buffer */
    int n = font_measurestring((const unsigned char *)p, HINT_BYTES - 4, width,
                               NULL, NULL, font);
    while (n > HINT_BYTES - 4)
    {
        do
            n--;
        while (n > 0 && (p[n] & 0xc0) == 0x80);
    }
    if (n > 0)
        return p + n;
    ucschar_t ch;
    return (const char *)utf8decode((const unsigned char *)p, &ch);
}

const char *list_line_end(const char *p, int font, int width)
{
    return hint_line(p, font, width);
}

void list_draw_hint(struct screen *display, struct viewport *band,
                    const char *text, int bar_room)
{
    const int font = hint_font();
    band->font = font < 0 ? FONT_UI : font;
    display->set_viewport(band);
    /* its own grey, as a group's bar, over the theme's backdrop; or, where
       the band is the ground's and a backdrop is that ground, the backdrop */
#if defined(HAVE_BACKDROP_IMAGE)
    if (display->screen_type == SCREEN_MAIN && lcd_get_backdrop()
        && ui_colour(UI_COLOUR_HINT_BAND) == ui_colour(UI_COLOUR_GROUND))
    {
        display->set_drawmode(DRMODE_SOLID|DRMODE_INVERSEVID);
        display->fillrect(0, 0, band->width, band->height);
        display->set_drawmode(DRMODE_SOLID);
    }
    else
#endif
    {
        display->set_foreground(ui_colour(UI_COLOUR_HINT_BAND));
        display->set_drawmode(DRMODE_SOLID);
        display->fillrect(0, 0, band->width, band->height);
    }
    if (!text || !*text || font < 0)
        return;
    if (ui_metric(UI_METRIC_HINT_RULE))
    {
        display->set_foreground(ui_colour(UI_COLOUR_SEARCH_RULE));
        display->hline(HINT_X, band->width - HINT_X - 1, 0);
    }
    /* and at the bar's end, HINT_BAR_GAP from the thumb at least (Dieter's
       lines ended in the column before it) */
    const int width = band->width - HINT_X
                      - MAX(HINT_X, bar_room > 0 ? bar_room + HINT_BAR_GAP : 0);
    display->set_foreground(ui_colour(UI_COLOUR_HINT_TEXT));
    display->set_drawmode(DRMODE_FG);
    const char *p = text;
    for (int i = 0; i < HINT_LINES && *p; i++)
    {
        while (*p == ' ')
            p++;
        int w;
        const char *end = hint_line(p, font, width);
        char line[HINT_BYTES];
        size_t n = MIN((size_t)(end - p), sizeof(line) - 4);
        memcpy(line, p, n);
        line[n] = '\0';
        p = end;
        while (*p == ' ')
            p++;
        if (i == HINT_LINES - 1 && *p)
        {
            /* more than three lines' worth, as a translation too long: cut
               short where "…" still fits */
            static const char ellipsis[] = "\xe2\x80\xa6";
            int ew;
            font_getstringsize(ellipsis, &ew, NULL, band->font);
            while (n > 0 && font_getstringnsize(line, n, &w, NULL, band->font)
                            + ew > width)
            {
                do
                    n--;
                while (n > 0 && (line[n] & 0xc0) == 0x80);
            }
            memcpy(line + n, ellipsis, sizeof(ellipsis));
        }
        /* at the right end in a language written so: the viewport's, a copy
           of the list's, aligns it there */
        display->putsxy(HINT_X, HINT_TOP + i * HINT_PITCH, line);
    }
    display->set_drawmode(DRMODE_SOLID);
}

#ifdef HAVE_LCD_COLOR
/* thumb at least square: of 13000 songs it'd be a fraction of a pixel */
static void list_draw_scrollbar(struct screen *display, int w, int h, bool left,
                                int items, int first, int last)
{
    const int track_w = w - 1;
    if (track_w < 1 || h < 1 || items <= 0)
        return;
    const int thumb_h = MAX(h * (last - first) / items, MIN(track_w, h));
    const int rest = items - (last - first);
    const int thumb_y = rest > 0 ? (h - thumb_h) * MAX(MIN(first, rest), 0) / rest : 0;
    /* the theme's: the track from inner to outer, the thumb across */
    const unsigned char (*track)[3] = ui_theme_scrollbar_track();
    const unsigned *const scrollbar_thumb = ui_theme_scrollbar_thumb();
    const int d = MAX(track_w - 1, 1);

    display->set_drawmode(DRMODE_SOLID);
    display->set_foreground(ui_colour(UI_COLOUR_SCROLLBAR_EDGE));
    display->vline(left ? track_w : 0, 0, h - 1);
    for (int i = 0; i < track_w; i++)
    {
        const int x = left ? track_w - 1 - i : 1 + i;
        display->set_foreground(LCD_RGBPACK(
            track[0][0] + (track[1][0] - track[0][0]) * i / d,
            track[0][1] + (track[1][1] - track[0][1]) * i / d,
            track[0][2] + (track[1][2] - track[0][2]) * i / d));
        display->vline(x, 0, h - 1);
        display->set_foreground(
            scrollbar_thumb[i * UI_SCROLLBAR_THUMB_STEPS / track_w]);
        display->vline(x, thumb_y, thumb_y + thumb_h - 1);
    }
}
#endif

static const struct gui_synclist *empty_list;
static const unsigned char *empty_text;

void gui_synclist_set_empty_text(struct gui_synclist *lists,
                                 const unsigned char *text)
{
    if (text)
    {
        empty_list = lists;
        empty_text = text;
    }
    else if (empty_list == lists)
        empty_list = NULL;
}

/* the theme's capsule 1 px from the list's edge, or at it where the
   selection's side leaves fewer than 3 columns beside the capsule */
static int capsule_edge(int capsule)
{
    return ui_metric(UI_METRIC_SELECTION_INSET_X) - capsule >= 3;
}

int list_scrollbar_room(struct gui_synclist *list, int rows)
{
    if (list->scrollbar == SCROLLBAR_OFF || ui_metric(UI_METRIC_SCROLLBAR_CAPSULE)
        || ui_metric(UI_METRIC_SCROLLBAR_LINE))
        return 0;
    return list_get_nb_lines(list, SCREEN_MAIN) < rows ? SCROLLBAR_WIDTH : 0;
}

void list_draw(struct screen *display, struct gui_synclist *list)
{
    int start, end, item_offset, i;
    const int screen = display->screen_type;
    list_draw_item *callback_draw_item;

    const int list_start_item = list->start_item[screen];
    const bool scrollbar_in_left = (list->scrollbar == SCROLLBAR_LEFT);
    const bool scrollbar_in_right = (list->scrollbar == SCROLLBAR_RIGHT);
    const bool show_cursor = (list->cursor_style == SYNCLIST_CURSOR_NOSTYLE);
    const bool have_icons = list->callback_get_item_icon && list->show_icons;

    struct viewport *parent = (list->parent[screen]);
    struct line_desc linedes = LINE_DESC_DEFINIT;
    bool show_title;
    struct viewport *list_text_vp = &list_text[screen];
    int indent = 0;

    if (list->callback_draw_item != NULL)
        callback_draw_item = list->callback_draw_item;
    else
        callback_draw_item = _default_listdraw_fn;

    struct viewport * last_vp = display->set_viewport(parent);
    display->clear_viewport();
    if (!list->scroll_all)
        display->scroll_stop_viewport(list_text_vp);
    line_scroll_stop_parts(display);
    *list_text_vp = *parent;
    if ((show_title = draw_title(display, list, callback_draw_item)))
    {
        int title_height = title_text[screen].height;
        list_text_vp->y += title_height;
        list_text_vp->height -= title_height;
    }

    const int nb_lines = list_get_nb_lines(list, screen);
    int draw_lines = nb_lines;

    /* a list of hints: its rows, and the band below them to the end with the
       hint of the row selected. A row without one has the rows go on over the
       band, though the list scrolls as if it were there: no row moves as the
       hints come and go, and the selection never goes under it. So do they
       while the hint waits for the wheel to rest (list_hint_waits()) */
    struct viewport band = *list_text_vp;
    const char *hint = NULL;
    if (list_hint_band(list, screen) > 0)
    {
        hint = list_hint_waits(list) ? NULL
               : list->callback_get_hint(list->selected_item, list->data);
        if (hint && *hint)
        {
            list_text_vp->height = nb_lines * list->line_height[screen];
            band.y = list_text_vp->y + list_text_vp->height;
            band.height = parent->y + parent->height - band.y;
        }
        else
        {
            hint = NULL;
            draw_lines = list_text_vp->height / list->line_height[screen];
        }
    }

    linedes.height = list->line_height[screen];
    const int row_text_dy = screen == SCREEN_MAIN ? ui_metric(UI_METRIC_ROW_TEXT_DY) : 0;
    linedes.text_dy = row_text_dy;
    /* a list may show no selection, a size of 0, as Search's while its
       letters are typed: then its lines are each of one, as when it shows one */
    const int item_lines = MAX(list->selected_size, 1);
    linedes.nlines = item_lines;
#if LCD_DEPTH > 1
    /* XXX: Do we want to support the separator on remote displays? */
    if (display->screen_type == SCREEN_MAIN)
        linedes.separator_height = abs(global_settings.list_separator_height);
#endif
    start = list_start_item;
    end = start + draw_lines;

#ifdef HAVE_TOUCHSCREEN
    /* y_pos needs to be clamped now since it can overflow the maximum
     * in some cases, and we have no easy way to prevent this beforehand */
    int max_y_pos = list->nb_items * linedes.height - list_text[screen].height;
    if (max_y_pos > 0 && list->y_pos > max_y_pos)
        list->y_pos = max_y_pos;

    int draw_offset = list_start_item * linedes.height - list->y_pos;
    /* draw some extra items to not have empty lines at the top and bottom */
    if (draw_offset > 0)
    {
        /* make it negative for more consistent apparence when switching
         * directions */
        draw_offset -= linedes.height;
        if (start > 0)
            start--;
    }
    else if (draw_offset < 0) {
        if(end < list->nb_items)
            end++;
    }

    /* If the viewport is not an exact multiple of the line height, then
     * there will be space for one more partial line. */
    int spare_space = list_text_vp->height - linedes.height * nb_lines;
    if(nb_lines < list->nb_items && spare_space > 0 && end < list->nb_items)
        if(end < list->nb_items)
            end++;
#else
    #define draw_offset 0
#endif

    /* draw the scrollbar if its needed */
    const int capsule = screen == SCREEN_MAIN ? ui_metric(UI_METRIC_SCROLLBAR_CAPSULE) : 0;
    const int bar_line = screen == SCREEN_MAIN ? ui_metric(UI_METRIC_SCROLLBAR_LINE) : 0;
    if (list->scrollbar != SCROLLBAR_OFF && !capsule && !bar_line)
    {
        /* if the scrollbar is shown the text viewport needs to shrink */
        if (nb_lines < list->nb_items)
        {
            struct viewport vp = *list_text_vp;
            vp.width = SCROLLBAR_WIDTH;
#ifndef HAVE_TOUCHSCREEN
            /* touchscreens must use full viewport height
             * due to pixelwise rendering */
            vp.height = linedes.height * nb_lines;
#endif
#ifdef HAVE_LCD_COLOR
            /* to the bottom, beside the hints' band too: the same on each row */
            if (screen == SCREEN_MAIN)
                vp.height = parent->y + parent->height - list_text_vp->y;
#endif
            list_text_vp->width -= SCROLLBAR_WIDTH;
            band.width -= SCROLLBAR_WIDTH;
            if (scrollbar_in_right)
                vp.x += list_text_vp->width;
            else /* left */
            {
                list_text_vp->x += SCROLLBAR_WIDTH;
                band.x += SCROLLBAR_WIDTH;
            }
            struct viewport *last = display->set_viewport(&vp);

#ifndef HAVE_TOUCHSCREEN
            /* button targets go itemwise */
            int scrollbar_items = list->nb_items;
            int scrollbar_min = list_start_item;
            int scrollbar_max = list_start_item + nb_lines;
#else
            /* touchscreens use pixelwise scrolling */
            int scrollbar_items = list->nb_items * linedes.height;
            int scrollbar_min = list->y_pos;
            int scrollbar_max = list->y_pos + list_text_vp->height;
#endif
#ifdef HAVE_LCD_COLOR
            if (screen == SCREEN_MAIN)
                list_draw_scrollbar(display, vp.width, vp.height, scrollbar_in_left,
                                    scrollbar_items, scrollbar_min, scrollbar_max);
            else
#endif
            gui_scrollbar_draw(display,
                    (scrollbar_in_left? 0: 1), 0, SCROLLBAR_WIDTH-1, vp.height,
                    scrollbar_items, scrollbar_min, scrollbar_max, VERTICAL);
            display->set_viewport(last);
        }
        /* shift everything a bit in relation to the title */
        else if (!VP_IS_RTL(list_text_vp) && scrollbar_in_left)
            indent += SCROLLBAR_WIDTH;
    }

    /* the theme's capsule (below) beside rows that keep their width, but
       where the selection's side leaves fewer columns before it than the
       theme's gap (UI_METRIC_SCROLLBAR_GAP): then the rows are that much
       narrower while it shows. A group's band, a row's whole ground, keeps
       the width (below) */
    int narrowed = 0;
    if (capsule && list->scrollbar != SCROLLBAR_OFF && nb_lines < list->nb_items)
    {
        const int room = ui_metric(UI_METRIC_SELECTION_INSET_X) - capsule
                         - capsule_edge(capsule);
        narrowed = MAX(ui_metric(UI_METRIC_SCROLLBAR_GAP) - room, 0);
        list_text_vp->width -= narrowed;
        if (VP_IS_RTL(list_text_vp))
            list_text_vp->x += narrowed;
    }

    display->set_viewport(list_text_vp);
    int icon_w = list_icon_width(screen);
    int character_width = display->getcharwidth();

    struct list_putlineinfo_t list_info =
    {
        .x = 0, .y = 0, .vp = list_text_vp, .list = list,
        .icon_width = icon_w, .is_title = false, .show_cursor = show_cursor,
        .have_icons = have_icons, .linedes = &linedes, .display = display
    };

    /* the column of the texts before the names, as albums' years, measured
       once for the list in its font; its height against the names' once a
       frame, two glyphs looked at */
    int lead_w = 0, lead_font = -1, lead_shift = 0;
    if (list->callback_get_lead && list->lead_digits > 0 && screen == SCREEN_MAIN)
    {
        lead_font = list_lead_font(list_text_vp->font);
        if (list->lead_font != lead_font)
        {
            list->lead_width = line_lead_width(display, lead_font,
                                               list->lead_digits,
                                               &list->lead_digit);
            list->lead_font = lead_font;
        }
        lead_w = list->lead_width;
        lead_shift = line_lead_shift(list_text_vp->font, lead_font);
    }

    /* the column of the values at the right end, as songs' lengths: as the
       lead's, none right to left, where the names run to that end */
    linedes.value[0] = '\0';
    const bool values = list->callback_get_value && list->value_widest[0]
                        && screen == SCREEN_MAIN && !VP_IS_RTL(list_text_vp);
    if (values)
    {
        const int value_font = list_value_font(list_text_vp->font);
        if (list->value_font != value_font)
        {
            list->value_width = line_value_width(value_font, list->value_widest);
            list->value_font = value_font;
        }
        linedes.value_font = value_font;
        linedes.value_width = list->value_width;
        linedes.value_shift = line_lead_shift(list_text_vp->font, value_font);
    }

    /* Quick Scroll's letter over the rows, if it's due and the row selected
       has one: that row doesn't scroll meanwhile, which would draw its text
       over the box */
    char initial_buf[16];
    const char *initial = list_initial(list, screen, initial_buf, sizeof(initial_buf));

#ifdef HAVE_LCD_COLOR
    /* the theme's line of a pixel over the rows' end, on a track as long as
       the rows' room but a pixel at each end: at least 14 px. Drawn after
       the rows, and by a row that scrolls after itself */
    struct line_bar bar;
    const bool has_bar = bar_line && list->scrollbar != SCROLLBAR_OFF
                         && nb_lines < list->nb_items;
    if (has_bar)
    {
        const int top = (show_title ? title_text[screen].height : 0) + 1;
        /* the list's whole height always, beside a band of hints too, as
           Classic's: it doesn't change as the hints come and go */
        const int track = parent->height - (show_title ? title_text[screen].height : 0) - 2;
        const int thumb = MAX(14, track * nb_lines / list->nb_items);
        const int rest = list->nb_items - nb_lines;
        const int ty = top + (track - thumb) * MAX(MIN(list_start_item, rest), 0) / rest;
        bar.x = parent->x + (VP_IS_RTL(parent) ? bar_line
                                               : parent->width - 1 - bar_line);
        bar.top = parent->y + top;
        bar.bottom = bar.top + track - 1;
        bar.thumb_top = parent->y + ty;
        bar.thumb_bottom = bar.thumb_top + thumb - 1;
        bar.sel_top = 0;
        bar.sel_bottom = -1;
    }
    line_set_bar(has_bar ? &bar : NULL);
#endif
    /* the block at the top, as much of it as shows: what's above the
       viewport cut off */
    if (start < list->block_rows && screen == SCREEN_MAIN)
        list->callback_draw_block(display, -start * linedes.height + draw_offset,
                                  list->data);

    /* rows of two lines: the name's part, then the second line's, in its
       font; and their covers' column, if the list has one */
    const int row_h = linedes.height;
    const bool two_lines = list->callback_get_subline && screen == SCREEN_MAIN;
    const int name_h = two_lines ? list_name_height(list_text_vp->font) : 0;
    const int subline_font = two_lines ? list_subline_font(list_text_vp->font) : -1;
    const bool covers = two_lines && list->callback_get_cover;

    /* A list that pins its groups' or its sections' names: where the top row
       is a row of a group whose name has gone up past the screen, that name
       is drawn there in the row's place (list_pinned_row()), over the
       group's last row too, the next name under it, so the group one is in
       is named unless that row is the selected one. The list stays of whole rows: the name takes the
       row's place whole, and the next one takes it from it as whole, with
       nothing moved */
    const int pinned = screen == SCREEN_MAIN ? list_pinned_row(list, start) : -1;
    /* Up Next's light groups' names (list_light_groups()), drawn here; none
       pinned there */
    const bool light = screen == SCREEN_MAIN && list_groups_light(list);
    /* Classic's sections' names on the status line's ground (8a) */
    const bool classic_sections = list == pinned_sections && list->callback_is_group
                                  && screen == SCREEN_MAIN
                                  && global_settings.ui_theme == UI_THEME_CLASSIC;

    for (int row = MAX(start, list->block_rows); row < end && row < list->nb_items; row++)
    {
        i = row == start && pinned >= 0 ? pinned : row;
        const bool light_group = light && list->callback_is_group(i, list->data);
        const bool section_name = classic_sections
                                  && list->callback_is_group(i, list->data);
        /* do the text */
        enum themable_icons icon;
        unsigned const char *s;
        extern char simplelist_buffer[SIMPLELIST_MAX_LINES * SIMPLELIST_MAX_LINELENGTH];
        /*char entry_buffer[MAX_PATH]; use the buffer from gui/list.c instead */
        unsigned char *entry_name;
        int line = row - start;
        int line_indent = 0;
        int style = STYLE_DEFAULT;
        bool is_selected = false;
        s = list->callback_get_item_name(i, list->data, simplelist_buffer,
                                         sizeof(simplelist_buffer));
        if (P2ID((unsigned char *)s) > VOICEONLY_DELIMITER)
            entry_name = "";
        else
            entry_name = P2STR(s);

        while (*entry_name == '\t')
        {
            line_indent++;
            entry_name++;
        }
        if (line_indent)
        {
            if (list->show_icons)
                line_indent *= icon_w;
            else
                line_indent *= character_width;
        }
        /* the padding moves the text only, the selection stays full width;
           a list with covers has its own in a theme that names one, for its
           rows without a cover */
        const int row_start = line_indent + indent;
        line_indent = row_start + (covers && ui_metric(UI_METRIC_ROW_COVER_INSET) ?
                                   ui_metric(UI_METRIC_ROW_COVER_INSET)
                                   : global_settings.list_text_padding);
        /* an album's cover, or the note in its place, at the row's start and
           as high as the row, the selection's bar beside it and the text
           COVER_GAP after it; at the right end right to left, as the text
           starts there */
        const fb_data *cover_pixels = NULL;
        const int cover = covers ? list->callback_get_cover(i, list->data,
                                                            &cover_pixels)
                                 : LIST_COVER_NONE;
        const int cover_x = VP_IS_RTL(list_text_vp) ?
            list_text_vp->width - row_start - LINE_COVER_SIZE : row_start;
        if (cover != LIST_COVER_NONE)
            line_indent = row_start + LINE_COVER_SIZE + COVER_GAP;
        /* in a list of covers, every row's bar the whole row's, as in a row
           of two lines */
        linedes.bar_whole = covers;
        /* a playlist's or folder's mark, its name after its column */
        const int mark_x = line_indent;
        const int mark = list->callback_get_mark ?
                         list->callback_get_mark(i, list->data) : LINE_MARK_NONE;
        const int mark_w = mark != LINE_MARK_NONE ?
                           line_mark_column(display, mark) : 0;
        line_indent += mark_w;
        /* an album's year or a song's number, its name after their column,
           even with its cell empty */
        char lead_buf[12];
        const int lead_x = line_indent;
        const char *lead = lead_w && mark == LINE_MARK_NONE ?
            list->callback_get_lead(i, list->data, lead_buf, sizeof(lead_buf)) : NULL;
        if (lead)
            line_indent += lead_w;

        /* position the string at the correct offset place */
        int item_width,h;
        display->getstringsize(entry_name, &item_width, &h);
        item_offset = gui_list_get_item_offset(list, item_width, indent + (list->show_icons ? icon_w : 0),
                display, list_text_vp);

        /* draw the selected line */
        if(
#ifdef HAVE_TOUCHSCREEN
            /* don't draw it during scrolling */
            list->scroll_mode == SCROLL_NONE &&
#endif
                i >= list->selected_item
                && i <  list->selected_item + list->selected_size)
        {/* The selected item must be displayed scrolling */
#ifdef HAVE_LCD_COLOR
            if (list->selection_color)
            {
                /* Display gradient line selector */
                style = STYLE_GRADIENT;
                linedes.text_color = list->selection_color->text_color;
                linedes.line_color = list->selection_color->line_color;
                linedes.line_end_color = list->selection_color->line_end_color;
            }
            else
#endif
            if (list->cursor_style == SYNCLIST_CURSOR_INVERT
#ifdef HAVE_REMOTE_LCD
                    /* the global_settings.cursor_style check is here to make
                    * sure if they want the cursor instead of bar it will work
                    */
                    || (display->depth < 16 && list->cursor_style)
#endif
            )
            {
                /* Display inverted-line-style */
                style = STYLE_INVERT;
            }
#ifdef HAVE_LCD_COLOR
            else if (list->cursor_style == SYNCLIST_CURSOR_COLOR)
            {
                /* Display colour line selector */
                style = STYLE_COLORBAR;
                linedes.text_color = global_settings.lst_color;
                linedes.line_color = global_settings.lss_color;
            }
            else if (list->cursor_style == SYNCLIST_CURSOR_GRADIENT)
            {
                /* Display gradient line selector */
                style = STYLE_GRADIENT;
                linedes.text_color = global_settings.lst_color;
                linedes.line_color = global_settings.lss_color;
                linedes.line_end_color = global_settings.lse_color;
            }
            /* or in Settings' colours of the theme, where it has them:
               the row's and its name's alone */
            if (settings_selection(list) && !list->selection_color
                && (style & (STYLE_COLORBAR|STYLE_GRADIENT)))
            {
                style |= STYLE_NAME_ONLY;
                linedes.line_color = ui_colour(UI_COLOUR_SETTINGS_SELECTOR);
                linedes.line_end_color = linedes.line_color;
                linedes.text_color = ui_colour(UI_COLOUR_ACCENT);
            }
#endif
            is_selected = true;
#ifdef HAVE_LCD_COLOR
            /* a theme's selected name in its signal colour on the band
               (Dieter's): the name, and a setting's value beside it
               (menu_draw_value_line()); its subline keeps its tone */
            if (ui_metric(UI_METRIC_SELECTION_SIGNAL) && (style & STYLE_GRADIENT))
                linedes.text_color = ui_colour(UI_COLOUR_SIGNAL);
#endif
#ifdef HAVE_LCD_COLOR
            /* the scrollbar over it in its text's colour, for it too when
               it scrolls */
            if (has_bar && ui_metric(UI_METRIC_SELECTION_INK)
                && !(style & STYLE_NAME_ONLY))
            {
                bar.sel_top = list_text_vp->y + line * linedes.height + draw_offset;
                bar.sel_bottom = bar.sel_top + linedes.height - 1;
                bar.sel_ground = linedes.line_color;
                bar.sel_ink = linedes.text_color;
                line_set_bar(&bar);
            }
#endif
        }
        
#ifdef HAVE_LCD_COLOR
        /* if the list has a color callback */
        if (list->callback_get_item_color)
        {
            int c = list->callback_get_item_color(i, list->data);
            if (c >= 0)
            {   /* if color selected */
                linedes.text_color = c;
                style |= STYLE_COLORED;
            }
        }
#endif
        /* the song playing, a speaker at the right end, on any row */
        if (list->callback_is_playing && list->callback_is_playing(i, list->data))
            style |= STYLE_PLAYING;

        /* it's at the right end, over the start of right-to-left text */
        if ((is_selected || ui_metric(UI_METRIC_CHEVRON_ALL))
            && global_settings.list_selector_chevron
            && !lang_is_rtl()
            && list->callback_has_children
            && list->callback_has_children(i, list->data))
            style |= STYLE_CHEVRON;
#ifdef HAVE_LCD_COLOR
        /* a section's name in Classic: on the status line's ground, drawn
           under it below, in the list's text colour, its second line too;
           the loaded look's, as the ground is (menu_draw_value_line()) */
        if (section_name)
        {
            style = STYLE_NONE | STYLE_COLORED;
            linedes.text_color = global_settings.fg_color;
        }
#endif
        linedes.style = style;
        /* of two lines, only the selected row's name: it's drawn in its part
           alone (line.c); none under Quick Scroll's letter */
        linedes.scroll = !initial && (is_selected || (list->scroll_all && !two_lines));
        linedes.line = i % item_lines;
        if (values)
        {
            char value_buf[sizeof(linedes.value)];
            const char *value = list->callback_get_value(i, list->data, value_buf,
                                                         sizeof(value_buf));
            strlcpy(linedes.value, value ? value : "", sizeof(linedes.value));
        }
        icon = list->callback_get_item_icon ?
                    list->callback_get_item_icon(i, list->data) : Icon_NOICON;


        list_info.y = line * row_h + draw_offset;
        list_info.is_selected = is_selected;
        list_info.item_indent = line_indent;
        list_info.line = i;
        list_info.icon = icon;
        list_info.dsp_text = entry_name;
        list_info.item_offset = item_offset;
        if (section_name)
            list_group_ground(display, list_info.y, list_text_vp->width, row_h);

        /* A row of two lines: the second line's part, its background or the
           selection's gradient there; the name's part over it, whose speaker
           and chevron, in the row's middle, go down into it; then the second
           line's text. Each part is drawn in its own rows only. A row of one
           line is one part, its text in the middle */
        char subline_buf[MAX_PATH];
        const char *subline = two_lines ?
            list->callback_get_subline(i, list->data, subline_buf,
                                       sizeof(subline_buf)) : NULL;
        if (subline)
        {
            struct line_desc part = linedes;
            part.style &= ~(STYLE_CHEVRON|STYLE_PLAYING);
            part.value[0] = '\0';
            part.scroll = false;
            part.height = row_h - name_h;
            part.row_top = name_h;
            part.row_height = row_h;
            display->put_line(list_info.x, list_info.y + name_h, &part, "");
            linedes.height = name_h;
            linedes.row_height = row_h;
            linedes.text_dy = NAME_TEXT_DY;
        }

        /* a group's band, and its name pinned at the top, to the screen's
           edge under the capsule as without it: the columns the rows gave up
           are the list's own while this draws (the current viewport) */
        const int band = narrowed && !light && list->callback_is_group
                         && list->callback_is_group(i, list->data) ? narrowed : 0;
        if (band)
        {
            list_text_vp->width += band;
            if (VP_IS_RTL(list_text_vp))
                list_text_vp->x -= band;
        }
        if (light_group)
            draw_light_group(&list_info);
        else if (section_name)
            /* its text alone, not a group's bar */
            _default_listdraw_fn(&list_info);
        else
            callback_draw_item(&list_info);
        if (band)
        {
            list_text_vp->width -= band;
            if (VP_IS_RTL(list_text_vp))
                list_text_vp->x += band;
        }
        if (subline)
            line_draw_subline(display, subline_font,
                              list_info.x + line_indent + (have_icons ? icon_w : 0)
                              /* its first letter's ink under the name's: the
                                 two fonts' glyphs start at other columns */
                              + (ui_metric(UI_METRIC_SUBLINE_INK) && !VP_IS_RTL(list_text_vp) ?
                                 line_ink_left(list_text_vp->font, entry_name)
                                 - line_ink_left(subline_font, subline) : 0),
                              list_info.y + name_h, SUBLINE_TOP_DY, &linedes,
                              subline, menu_value_colour(list));
        /* an episode's right to left too, from the other end */
        if (mark != LINE_MARK_NONE)
            line_draw_mark(display, list_info.x
                           + (VP_IS_RTL(list_text_vp) && mark >= LINE_MARK_NEW ?
                              list_text_vp->width - mark_x - mark_w : mark_x),
                           list_info.y, &linedes, mark);
        if (lead && *lead)
            line_draw_lead(display, lead_font, lead_shift, list_info.x + lead_x,
                           list_info.y, &linedes, lead, lead_w,
                           list->lead_digit);
        if (cover != LIST_COVER_NONE)
        {
            /* the row's whole height, over the bar's first columns; of a row
               lower than the cover (Modern's and Neo's 35 on the Video), the
               cover's top rows */
            const int cover_h = MIN(LINE_COVER_SIZE, row_h);
            const int cover_y = list_info.y + (row_h - cover_h) / 2;
            if (cover == LIST_COVER_UNSUPPORTED)
                cover_caution_tile(display, list_info.x + cover_x, cover_y,
                                   LINE_COVER_SIZE, cover_h, false);
            else if (cover == LIST_COVER_FOLDER)
                line_draw_folder_tile(display, list_info.x + cover_x, cover_y,
                                      cover_h);
            else
                line_draw_cover(display, list_info.x + cover_x, cover_y, cover_h,
                                cover == LIST_COVER_PIXELS ? cover_pixels : NULL);
#ifdef HAVE_LCD_COLOR
            const int radius = ui_metric(UI_METRIC_ROW_COVER_RADIUS);
            if (radius > 0)
            {
                /* its corners in what is under it, the selection's colour
                   on the selected row */
                const unsigned ground = display->get_background();
                if (is_selected)
                    display->set_background(linedes.line_color);
                line_round_corners(display, list_info.x + cover_x, cover_y,
                                   LINE_COVER_SIZE, cover_h, radius);
                display->set_background(ground);
            }
#endif
        }
#ifdef HAVE_LCD_COLOR
        /* the theme's hairline on the last row of a row not selected, from
           where its name starts to the list's end; none under a group's name */
        if (screen == SCREEN_MAIN && ui_metric(UI_METRIC_ROW_RULE) && !is_selected
            /* nor over the selected row's bar, where everything on it is
               in one colour */
            && !(ui_metric(UI_METRIC_SELECTION_INK) && show_cursor
                 && i + 1 == list->selected_item)
            && !(list->callback_is_group && list->callback_is_group(i, list->data))
            /* nor over a group's band, which has its own */
            && !(ui_metric(UI_METRIC_GROUP_BAR) == 2 && !light && list->callback_is_group
                 && i + 1 < list->nb_items
                 && list->callback_is_group(i + 1, list->data)))
        {
            const int from = list_info.x + line_indent;
            display->set_foreground(ui_colour(UI_COLOUR_ROW_RULE));
            display->set_drawmode(DRMODE_SOLID);
            if (VP_IS_RTL(list_text_vp))
                display->hline(0, list_text_vp->width - 1 - from, list_info.y + row_h - 1);
            else
                display->hline(from, list_text_vp->width - 1, list_info.y + row_h - 1);
            display->set_foreground(global_settings.fg_color);
        }
#endif
        linedes.height = row_h;
        linedes.row_height = 0;
        linedes.text_dy = row_text_dy;
    }
#ifdef HAVE_LCD_COLOR
    line_set_bar(NULL);
#endif
    if (hint)
    {
        /* its text its margin from the line's thumb too, which goes down
           beside the band (has_bar), at its start right to left */
        int bar_room = 0;
#ifdef HAVE_LCD_COLOR
        if (has_bar)
        {
            const int left = bar.x - (MAX(ui_metric(UI_METRIC_SCROLLBAR_THUMB_W), 1) - 1) / 2;
            const int right = left + MAX(ui_metric(UI_METRIC_SCROLLBAR_THUMB_W), 1) - 1;
            bar_room = VP_IS_RTL(parent) ? right + 1 - band.x
                                         : band.x + band.width - left;
        }
#endif
        list_draw_hint(display, &band, hint, bar_room);
    }
#ifdef HAVE_LCD_COLOR
    /* the theme's capsule in the gutter right of the rows, which keep their
       width but where it would touch them (above): no track, at least 14 px,
       2 px from the list's top and foot */
    if (capsule && list->scrollbar != SCROLLBAR_OFF && nb_lines < list->nb_items)
    {
        display->set_viewport(parent);
        /* the list's whole height, as the line's track (has_bar) */
        const int room = parent->height - (show_title ? title_text[screen].height : 0);
        const int top = show_title ? title_text[screen].height : 0;
        const int thumb = MAX(14, room * nb_lines / list->nb_items);
        const int rest = list->nb_items - nb_lines;
        const int ty = top + 2 + (room - 4 - thumb) * MAX(MIN(list_start_item, rest), 0) / rest;
        const int edge = capsule_edge(capsule);
        const int tx = VP_IS_RTL(parent) ? edge : parent->width - capsule - edge;
        display->set_foreground(ui_colour(UI_COLOUR_SCROLLBAR_THUMB));
        display->set_drawmode(DRMODE_SOLID);
        if (capsule < 3) /* too narrow for round ends: square ones */
            display->fillrect(tx, ty, capsule, thumb);
        else
        {
            display->fillrect(tx, ty + 1, capsule, thumb - 2);
            display->hline(tx + 1, tx + capsule - 2, ty);
            display->hline(tx + 1, tx + capsule - 2, ty + thumb - 1);
        }
        display->set_foreground(global_settings.fg_color);
    }
#endif
#ifdef HAVE_LCD_COLOR
    if (has_bar)
    {
        display->set_viewport(parent);
        line_draw_bar(display, &bar, bar.top, bar.bottom - bar.top + 1);
        display->set_foreground(global_settings.fg_color);
    }
#endif
    if (initial)
    {
        /* in the middle of the rows and of the list's width, from the left
           of a copy of its viewport, as in a language written right to left:
           of as many rows as fit */
        struct viewport vp = *list_text_vp;
        vp.x = parent->x;
        vp.width = parent->width;
        vp.height = list_text_vp->height / row_h * row_h;
        vp.flags &= ~VP_FLAG_ALIGNMENT_MASK;
        display->set_viewport(&vp);
        line_draw_initial(display, vp.width / 2, vp.height / 2, initial,
                          font_find(INITIAL_FONT), vp.font);
        list->initial_shown = true;
        /* the copy ends with this block: not left as the display's */
        display->set_viewport(parent);
    }
    if (list->nb_items == 0 && list == empty_list && screen == SCREEN_MAIN)
    {
        /* in the middle of the rows' room, in a hint's grey */
        struct viewport vp = *list_text_vp;
        vp.x = parent->x;
        vp.width = parent->width;
        vp.flags &= ~VP_FLAG_ALIGNMENT_MASK;
        display->set_viewport(&vp);
        const char *text = P2STR(empty_text);
        int w, h;
        font_getstringsize(text, &w, &h, vp.font);
        display->set_foreground(LIST_GROUP_COLOUR);
        display->set_drawmode(DRMODE_FG);
        display->putsxy(MAX((vp.width - w) / 2, 0), MAX((vp.height - h) / 2, 0),
                        text);
        display->set_drawmode(DRMODE_SOLID);
        display->set_viewport(parent);
    }
    display->set_viewport(last_vp);
}

#if defined(HAVE_TOUCHSCREEN)
/* This needs to be fixed if we ever get more than 1 touchscreen on a target. */

static void do_touch_scroll(struct gui_synclist *gui_list, int new_y_pos)
{
    if (new_y_pos < 0)
        new_y_pos = 0;

    int line_height = gui_list->line_height[SCREEN_MAIN];
    int new_start = new_y_pos / line_height;
    int nb_lines = list_get_nb_lines(gui_list, SCREEN_MAIN);
    if (new_start > gui_list->nb_items - nb_lines)
    {
        new_start = gui_list->nb_items - nb_lines;
        new_y_pos = new_start * line_height;
    }

    int new_item = new_start + nb_lines/2;
    if (gui_list->selected_size > 1)
        new_item -= new_item % gui_list->selected_size;

    gui_list->selected_item = new_item;
    gui_list->start_item[SCREEN_MAIN] = new_start;
    gui_list->y_pos = new_y_pos;
}

/* Handle touch scrolling using the scrollbar. Pass the screen y-coordinate
 * of the current touch position. */
static int scrollbar_scroll(struct gui_synclist *gui_list, int y)
{
    const enum screen_type screen = SCREEN_MAIN;
    const int nb_lines = list_get_nb_lines(gui_list, screen);

    if (nb_lines < gui_list->nb_items)
    {
        const int line_height = gui_list->line_height[screen];
        int bar_height = list_text[screen].height;
        int bar_y = y - list_text[screen].y;

        if (bar_y < 0)
            bar_y = 0;
        else if(bar_y >= bar_height)
            bar_y = bar_height - 1;

        int new_y_pos = (bar_y * gui_list->nb_items * line_height) / bar_height;
        new_y_pos -= (nb_lines * line_height) / 2;

        do_touch_scroll(gui_list, new_y_pos);

        return ACTION_REDRAW;
    }

    return ACTION_NONE;
}

/* Handle swipe scrolling on a list. 'delta' is the distance to scroll
 * relative to gui_list->scroll_base_y, which should be set up at the
 * beginning of scrolling. */
static int swipe_scroll(struct gui_synclist *gui_list, int delta)
{
    /* nothing to do if the list does not scroll */
    const int nb_lines = list_get_nb_lines(gui_list, SCREEN_MAIN);
    if (nb_lines >= gui_list->nb_items)
        return ACTION_NONE;

    do_touch_scroll(gui_list, gui_list->scroll_base_y - delta);

    return ACTION_REDRAW;
}

/* kinetic scrolling, based on
 *
 * v = a*t + v0 and ds = v*dt
 *
 * In each (fixed interval) timeout, the list is advanced by ds, then
 * the v is reduced by a.
 * This way we get a linear and smooth deceleration of the scrolling
 *
 * As v is the difference of distance per time unit, v is passed (as
 * pixels moved since the last call) to the scrolling function which takes
 * care of the pixel accurate drawing
 *
 * v0 is dertermined by averaging the last 4 movements of the list
 * (the pixel and time difference is used to compute each v)
 *
 * influenced by http://stechz.com/tag/kinetic/
 * We take the easy and smooth first approach (until section "Drawbacks"),
 * since its drawbacks don't apply for us since our timers seem to be
 * relatively accurate
 */

#define SIGN(a) ((a) < 0 ? -1 : 1)
#define RELOAD_INTERVAL (HZ/25)
#define RELOAD_INTERVAL_FP ((RELOAD_INTERVAL << LIST_KINETIC_FRACBITS) / HZ)

struct kinetic_cb_data {
    struct gui_synclist *list;
    long velocity;
    long distance;
    long scroll_duration;
    long press_duration;
};

struct kinetic {
    /* callback for performing the scroll animation */
    struct kinetic_cb_data cb_data;
    struct timeout tmo;
};

static struct kinetic kinetic;
static struct gesture_vel list_gvel;

/*
 * NOTE: defaults were chosen for the Shanling Q1, and may need
 *       tuning for other devices
 */

const struct list_kinetic_scroll_settings list_kinetic_scroll_accel_default = {
    .a0 = 200 << LIST_KINETIC_FRACBITS,         /* 200.0 */
    .a1 = (6 << LIST_KINETIC_FRACBITS) / 5,     /* 1.2 */
};

const struct list_kinetic_scroll_settings list_kinetic_scroll_brake_default = {
    .a0 = 200 << LIST_KINETIC_FRACBITS,         /* 200.0 */
    .a1 = (1 << LIST_KINETIC_FRACBITS) / 2,     /* 0.5 */
};

const struct list_kinetic_scroll_settings list_kinetic_scroll_decel_default = {
    .a0 = 2000 << LIST_KINETIC_FRACBITS,        /* 2000.0 */
    .a1 = (1 << LIST_KINETIC_FRACBITS) / 2,     /* 0.5 */
    .delay = 125 * HZ / 1000,                   /* 125 ms */
};

const struct list_kinetic_scroll_settings list_kinetic_scroll_press_default = {
    .a0 = 35000 << LIST_KINETIC_FRACBITS,       /* 35000.0 */
    .a1 = 4 << LIST_KINETIC_FRACBITS,           /* 4.0 */
    .delay = 250 * HZ / 1000,                   /* 250 ms */
};

static void kinetic_stop_scrolling(struct kinetic *k, struct gui_synclist *list)
{
    if (k->cb_data.list == list)
    {
        k->cb_data.list = NULL;
        k->cb_data.velocity = 0;
        k->cb_data.distance = 0;
        timeout_cancel(&k->tmo);
    }
}

/* helper for gui/list.c to cancel scrolling if a normal button event comes */
void _gui_synclist_stop_kinetic_scrolling(struct gui_synclist *list)
{
    if (list->scroll_mode == SCROLL_KINETIC)
    {
        kinetic_stop_scrolling(&kinetic, list);
        list->scroll_mode = SCROLL_NONE;
    }
}

static long kinetic_calc_accel(long input, long duration,
                               const struct list_kinetic_scroll_settings *param)
{
    if (duration < param->delay)
        return 0;

    long x1 = input < 0 ? -input : input;
    long r = fp_mul(param->a1, x1, LIST_KINETIC_FRACBITS) +
             param->a0 + (1 << (LIST_KINETIC_FRACBITS - 1));

    return SIGN(input) * r;
}

static int kinetic_callback(struct timeout *tmo)
{
    struct kinetic_cb_data *data = (struct kinetic_cb_data*)tmo->data;
    struct gui_synclist *list = data->list;
    int pixel_diff, action;

    /* deal with cancellation */
    if (!list || list->scroll_mode != SCROLL_KINETIC)
        return 0;

    long abs_vel = data->velocity < 0 ? -data->velocity : data->velocity;
    long vel_sgn = SIGN(data->velocity);

    data->distance += fp_mul(abs_vel, RELOAD_INTERVAL_FP, LIST_KINETIC_FRACBITS);
    data->scroll_duration += RELOAD_INTERVAL;

    pixel_diff = data->distance >> LIST_KINETIC_FRACBITS;
    data->distance -= pixel_diff << LIST_KINETIC_FRACBITS;

    action = swipe_scroll(list, pixel_diff * vel_sgn);
    if (action == ACTION_REDRAW)
    {
        /* force the list to redraw */
        button_queue_post(BUTTON_REDRAW, 0);
    }

    /* calculate and apply deceleration */
    long abs_decel = 0;
    abs_decel += kinetic_calc_accel(abs_vel, data->scroll_duration,
                                    &global_settings.kinetic_scroll_decel);
    abs_decel += kinetic_calc_accel(abs_vel, data->press_duration,
                                    &global_settings.kinetic_scroll_press);
    abs_decel = fp_mul(abs_decel, RELOAD_INTERVAL_FP, LIST_KINETIC_FRACBITS);

    /*
     * Ensure velocity is smoothly reduced to zero to avoid jerky
     * scrolling near the end of scrolling.
     */
    if (abs_vel < (3 << LIST_KINETIC_FRACBITS))
        data->velocity = 0;
    else if (abs_vel < abs_decel)
        data->velocity /= 3;
    else
        data->velocity -= SIGN(data->velocity) * abs_decel;

    /* stop scrolling if we didn't move, it means we hit the end */
    if (list->y_pos == list->scroll_base_y && pixel_diff != 0)
        data->velocity = 0;
    else
        /* update base y since our scroll distance doesn't accumulate. */
        list->scroll_base_y = list->y_pos;

    if (data->velocity == 0)
    {
        list->scroll_mode = SCROLL_NONE;
        return 0;
    }

    return RELOAD_INTERVAL;
}

/* Computes the initial velocity v0 and sets up the timer */
static bool kinetic_start_scrolling(struct kinetic *k, struct gui_synclist *list)
{
    int xvel, yvel;
    gesture_vel_get(&list_gvel, &xvel, &yvel);
    if (yvel == 0)
        return false;

    long yvel_fp = yvel << LIST_KINETIC_FRACBITS;
    int vel_sgn = SIGN(k->cb_data.velocity);

    if (list->scroll_mode == SCROLL_KINETIC)
    {
        long accel;
        if (SIGN(yvel) == vel_sgn)
            accel = kinetic_calc_accel(k->cb_data.velocity, LONG_MAX,
                                       &global_settings.kinetic_scroll_accel);
        else
            accel = -kinetic_calc_accel(k->cb_data.velocity, LONG_MAX,
                                        &global_settings.kinetic_scroll_brake);

        yvel_fp += accel;
    }

    k->cb_data.list = list;
    k->cb_data.velocity += yvel_fp;
    /* also reset distance & scroll duration after a direction change */
    if (list->scroll_mode != SCROLL_KINETIC ||
        vel_sgn != SIGN(k->cb_data.velocity))
    {
        k->cb_data.distance = 0;
        k->cb_data.scroll_duration = 0;
    }

    list->scroll_mode = SCROLL_KINETIC;
    list->scroll_base_y = list->y_pos;
    timeout_register(&k->tmo, kinetic_callback, RELOAD_INTERVAL,
                     (intptr_t)&k->cb_data);
    return true;
}

#define OUTSIDE    0
#define TITLE_TEXT (1<<0)
#define TITLE_ICON (1<<1)
#define SCROLLBAR  (1<<2)
#define LIST_TEXT  (1<<3)
#define LIST_ICON  (1<<4)

#define TITLE      (TITLE_TEXT|TITLE_ICON)
#define LIST       (LIST_TEXT|LIST_ICON)

static int get_click_location(struct gui_synclist *list, int x, int y)
{
    const enum screen_type screen = SCREEN_MAIN;
    int retval = OUTSIDE;

    struct viewport *parent = list->parent[screen];
    struct viewport *text = &list_text[screen];
    struct viewport *title = &title_text[screen];

    if (viewport_point_within_vp(parent, x, y))
    {
        /* see if the title was clicked */
        if (viewport_point_within_vp(title, x, y))
            retval = TITLE_TEXT;

        /* check the title icon */
        if (list->title_icon != Icon_NOICON && list->show_icons)
        {
            int width = list_icon_width(screen);
            struct viewport vp = *title;
            if (VP_IS_RTL(&vp))
                vp.x += vp.width;
            else
                vp.x -= width;
            vp.width = width;
            if (viewport_point_within_vp(&vp, x, y))
                retval = TITLE_ICON;
        }

        /* check scrollbar if shown */
        if (retval == OUTSIDE)
        {
            bool on_scrollbar_clicked;
            int adj_x = x - text->x;
            switch (list->scrollbar)
            {
                case SCROLLBAR_OFF:
                    /*fall-through*/
                default:
                    on_scrollbar_clicked = false;
                    break;
                case SCROLLBAR_LEFT:
                    on_scrollbar_clicked = adj_x <= SCROLLBAR_WIDTH;
                    break;
                case SCROLLBAR_RIGHT:
                    on_scrollbar_clicked = adj_x > (text->x + text->width - SCROLLBAR_WIDTH);
                    break;
            }
            if (on_scrollbar_clicked)
                retval = SCROLLBAR;
        }

        /* check the text area */
        if (retval == OUTSIDE)
        {
            text = &list_text[screen];
            if (viewport_point_within_vp(text, x, y))
                retval = LIST_TEXT;
            else /* if all fails, it must be on the list icons */
                retval = LIST_ICON;
        }
    }
    return retval;
}


static int list_do_flick(const struct gesture_event *gevent)
{
    if (!global_settings.touch_enable_flick_shortcuts)
        return ACTION_NONE;

    switch (gesture_flick_get(gevent))
    {
    case GESTURE_FLICK_TOP:
        return ACTION_STD_QUICKSCREEN;
    case GESTURE_FLICK_LEFT:
        return ACTION_STD_CANCEL;
    case GESTURE_FLICK_RIGHT:
        return ACTION_TREE_WPS;
    default:
        return ACTION_NONE;
    }
}

unsigned gui_synclist_do_touchscreen(struct gui_synclist *list)
{
    struct touchevent tevent;
    struct gesture_event gevent;

    action_get_touch_event(&tevent);
    if (!action_gesture_get_event(&gevent))
        return ACTION_NONE;

    const enum screen_type screen = SCREEN_MAIN;
    struct viewport *list_vp = list->parent[screen];
    int adj_x = gevent.x - list_vp->x;
    int adj_y = gevent.y - list_vp->y;
    int line_height = list->line_height[screen];
    int start_item = list->start_item[screen];
    int start_y = start_item * line_height;
    int action = ACTION_NONE;
    int click_loc;

    if (action_gesture_is_pressed())
        kinetic.cb_data.press_duration = gevent.last_tick - gevent.start_tick;
    else
        kinetic.cb_data.press_duration = -1;

    switch (gevent.id)
    {
    case GESTURE_NONE:
        if (!action_gesture_is_pressed())
            break;
        /* fallthrough */

    case GESTURE_TAP:
    case GESTURE_LONG_PRESS:
        /* In kinetic mode taps and presses only decelerate scrolling.
         * User needs to wait until scrolling stops to select an item. */
        if (list->scroll_mode == SCROLL_KINETIC)
        {
            if (gevent.id != GESTURE_NONE)
                gesture_vel_reset(&list_gvel);
            break;
        }

        click_loc = get_click_location(list, gevent.x, gevent.y);
        if (click_loc & LIST)
        {
            int line;
            if(!skinlist_get_item(&screens[screen], list, adj_x, adj_y, &line))
            {
                line = (adj_y - (start_y - list->y_pos)) / line_height;
                if (list_display_title(list, screen))
                    line -= 1;
            }

            int new_item = start_item + line;
            if (new_item < list->nb_items)
            {
                if (list->selected_size > 1)
                    new_item -= new_item % list->selected_size;

                list->selected_item = new_item;
                gui_synclist_speak_item(list);

                if (gevent.id == GESTURE_TAP)
                    action = ACTION_STD_OK;
                else if (gevent.id == GESTURE_LONG_PRESS)
                    action = ACTION_STD_CONTEXT;
                else
                    action = ACTION_REDRAW;
            }
        }
        else if ((click_loc & TITLE) && gevent.id == GESTURE_TAP)
        {
            if (click_loc & TITLE_TEXT)
                action = ACTION_STD_CANCEL;
            else if (click_loc & TITLE_ICON)
                action = ACTION_STD_MENU;
        }
        else if (gevent.id != GESTURE_NONE && (click_loc & SCROLLBAR))
        {
            action = scrollbar_scroll(list, gevent.y);

            /* allow long press to become a motion event */
            if (gevent.id != GESTURE_TAP)
                break;
        }

        if (action != ACTION_REDRAW)
            gui_synclist_select_item(list, list->selected_item);
        if (gevent.id != GESTURE_NONE)
            action_gesture_reset();
        break;

    case GESTURE_DRAGSTART:
        gesture_vel_reset(&list_gvel);
        /* fallthrough */

    case GESTURE_DRAG:
        gesture_vel_process(&list_gvel, &tevent);

        action = list_do_flick(&gevent);
        if (action != ACTION_NONE)
        {
            action_gesture_reset();
            break;
        }

        if (list->scroll_mode == SCROLL_NONE)
        {
            list->scroll_base_y = list->y_pos;
            click_loc = get_click_location(list, gevent.ox, gevent.oy);

            if (click_loc & SCROLLBAR)
                list->scroll_mode = SCROLL_BAR;
            else if (click_loc & LIST)
                list->scroll_mode = SCROLL_SWIPE;
        }

        if (list->scroll_mode == SCROLL_BAR)
            action = scrollbar_scroll(list, gevent.y);
        else if (list->scroll_mode == SCROLL_SWIPE)
            action = swipe_scroll(list, gevent.y - gevent.oy);
        break;

    case GESTURE_RELEASE:
        if (list->scroll_mode == SCROLL_BAR)
            list->scroll_mode = SCROLL_NONE;
        else if(!kinetic_start_scrolling(&kinetic, list) &&
                list->scroll_mode != SCROLL_KINETIC)
            list->scroll_mode = SCROLL_NONE;

        action_gesture_reset();
        action = ACTION_REDRAW;
        break;

    default:
        break;
    }

    return action;
}

#endif
