/***************************************************************************
 *             __________               __   ___.
 *   Open      \______   \ ____   ____ |  | _\_ |__   _______  ___
 *   Source     |       _//  _ \_/ ___\|  |/ /| __ \ /  _ \  \/  /
 *   Jukebox    |    |   (  <_> )  \___|    < | \_\ (  <_> > <  <
 *   Firmware   |____|_  /\____/ \___  >__|_ \|___  /\____/__/\_ \
 *                     \/            \/     \/    \/            \/
 *
 * Copyright (C) 2002 Björn Stenberg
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

#include <stdio.h>
#include "night_mode.h"
#include <stdbool.h>
#include "action.h"
#include "font.h"
#ifdef HAVE_REMOTE_LCD
#include "lcd-remote.h"
#endif
#include "lang.h"
#include "usb.h"
#if defined(HAVE_USBSTACK)
#include "usb_core.h"
#ifdef USB_ENABLE_HID
#include "usb_keymaps.h"
#endif
#endif
#include "settings.h"
#include "led.h"
#include "appevents.h"
#include "usb_screen.h"
#include "skin_engine/skin_engine.h"
#include "playlist.h"
#include "misc.h"
#include "bidi.h"
#include "icons.h"
#include "skin_engine/cover_palette.h"

#ifdef HAVE_RW_USB_SCREENS
#include "power.h"
#include "powermgmt.h"
#include "itunesdb.h"
#include "transition.h"
#include "string-extra.h"
#include "gui/ui_theme.h"
#include "skin_engine/skin_display.h"
#include "line.h"
#include "classic_power.h"
#else
#include "bitmaps/usblogo.h"
#endif

#ifdef HAVE_REMOTE_LCD
#include "bitmaps/remote_usblogo.h"
#endif

#if (CONFIG_STORAGE & STORAGE_MMC)
#include "ata_mmc.h"
#endif
#include "health_log.h"
#ifdef HAVE_USB_ASK
#include "charge_glyphs.h"
#include "root_menu.h"
#include "list.h"
#include "menu.h"
#endif

struct usb_screen_vps_t
{
    struct viewport parent;
    struct viewport logo;
#ifndef USB_ENABLE_HID
};
#else
    struct viewport title;
};

int usb_keypad_mode;
static void draw_usb_keypad_mode(struct viewport *title)
{
    struct screen *screen = &screens[SCREEN_MAIN];
    struct viewport *last_vp = screen->set_viewport(title);
    screen->clear_viewport();
    title->flags |= VP_FLAG_ALIGN_CENTER;
    if (title->width > 1)
        screen->puts_scroll(0, 0, str(keypad_mode_name_get(usb_keypad_mode)));
    screen->set_viewport(last_vp);
}
#endif /* USB_ENABLE_HID */

#ifdef HAVE_RW_USB_SCREENS
static void ipod_usb_update(void);
#endif

static void handle_usb_events(struct viewport *title)
{
#if (CONFIG_STORAGE & STORAGE_MMC) && !defined(SIMULATOR)
    int next_update = 0;
#endif /* STORAGE_MMC */
    int button;

    /* Don't return until we get SYS_USB_DISCONNECTED */
    while(1)
    {
#ifndef USB_ENABLE_HID
        (void)title;
#else
        if (global_settings.usb_hid)
        {
            button = get_hid_usb_action();
            if (button == ACTION_USB_HID_MODE_SWITCH_NEXT ||
                button == ACTION_USB_HID_MODE_SWITCH_PREV)
                draw_usb_keypad_mode(title);
        }
        else
#endif
        {
            /* hid emits the event in get_action */
            send_event(GUI_EVENT_ACTIONUPDATE, NULL);
            button = button_get_w_tmo(HZ/2);
        }
        if (button == SYS_USB_DISCONNECTED)
            return;
        if (button == SYS_CHARGER_DISCONNECTED)
            reset_runtime();
#ifdef HAVE_RW_USB_SCREENS
        ipod_usb_update();
#endif

/* USB-MMC bridge can report activity */
#if (CONFIG_STORAGE & STORAGE_MMC) && !defined(SIMULATOR)
        if(TIME_AFTER(current_tick,next_update))
        {
            if(usb_inserted()) {
                led(mmc_usb_active(HZ));
            }
            next_update=current_tick+HZ/2;
        }
#endif /* STORAGE_MMC */
    }
}

#ifdef HAVE_RW_USB_SCREENS
/* The screen of a stock iPod in this mode. It's all drawn here and not by the
   theme, which has the screen split in two, and can't read its files by then. */
static const char *ipod_usb_name = "iPod";
static bool ipod_usb_charging;
static bool ipod_usb_ejected;
static struct viewport *ipod_usb_parent;

/* There's no ejecting in the simulator, which has no USB storage: the screen
   after it shows if RBSIM_USB_EJECTED is set */
#ifdef SIMULATOR
#include <stdlib.h>
#define ipod_usb_is_ejected() (getenv("RBSIM_USB_EJECTED") != NULL)
#else
#define ipod_usb_is_ejected() usb_storage_ejected()
#endif

#ifdef HAVE_USB_ASK
static bool ipod_usb_session;   /* gui_usb_screen_run(): the host has the disk */
static long ipod_usb_handback;  /* the eject seen and the disk asked back; 0 not */
static bool ipod_usb_handed_back; /* this session asked it */

/* Ejected, the cable still in: the disk given back to the player, which ends
   the session as an unplug does (usb_hand_back()), and the charging screen
   follows (usb_charge_after_session()). "OK to disconnect." only if that
   hasn't come in 3 s. Not outside a session: what was ejected is of the last
   one until the host chooses a configuration again. */
static bool ipod_usb_ejected_now(void)
{
    if (!ipod_usb_session || !ipod_usb_is_ejected())
        return false;
    if (!ipod_usb_handback)
    {
        ipod_usb_handback = current_tick | 1;
        ipod_usb_handed_back = true;
        usb_hand_back();
    }
    return TIME_AFTER(current_tick, ipod_usb_handback + 3 * HZ);
}
#else
#define ipod_usb_ejected_now() ipod_usb_is_ejected()
#endif

/* While files can still be read: what's measured stays in the font's cache */
/* The fonts' files are closed during USB, so what's shown has to be in their caches by
   then. Arabic is drawn with other letters than its text has, in their joined forms. */
void ipod_usb_cache_letters(const char *text, int font)
{
    struct font *pf = font_get(font);
    const ucschar_t *ucs = bidi_l2v(text, 1);
    const int form = font_han_form(ucs);
    for (; *ucs; ucs++)
    {
        ucschar_t glyph;
        font_get_width(font_for_char(pf, *ucs, form, &glyph), glyph);
    }
}

static void ipod_usb_draw_centred(struct screen *screen, const char *text,
                                  int middle)
{
    int width, height;
    screen->getstringsize(text, &width, &height);
    screen->putsxy((LCD_WIDTH - width) / 2, middle - height / 2, text);
}

#ifdef UI_220X176
/* The words under the sign in the theme's font, or in its smaller one where
   either is wider than the screen leaves them (Japanese's "Do not
   disconnect."), so both are the same size */
#define IPOD_USB_WORDS_ROOM (LCD_WIDTH - 2 * 6)
static int ipod_usb_words_font = FONT_UI;
#define IPOD_USB_WORDS_FONT ipod_usb_words_font
#else
#define IPOD_USB_WORDS_FONT FONT_UI
#endif

/* Neo's: its status line with the name and the battery over a hairline, a
   bold sign in the notes' two tones and the words under it, on the theme's
   ground. The places are its skins' (themes/tools/make_neo_theme.py) and its
   mockup's. */
#include "neo_usb_glyphs.h"
#ifdef UI_220X176
/* The iPod photo's: its 220x176 skin's status line, the Video's glyphs as
   they are, as everywhere in the theme there, and the sign and the words a
   block in the middle of the rows under the hairline */
#define NEO_USB_STATUS  15  /* the status line's rows; the hairline is the next */
#define NEO_USB_MARGIN  10
#define NEO_USB_NAME_Y  1
#define NEO_USB_FOOT    12  /* the row under the battery's feet */
#define NEO_USB_GAP     6   /* between the name and the battery */
#define NEO_USB_SIGN_X  ((LCD_WIDTH - NEO_USB_USB_W) / 2)
#define NEO_USB_SIGN_Y  39
#define NEO_USB_TEXT_Y  145 /* the middle of it */
#define NEO_USB_FONT    FONT_DIR "/14-Inter-SemiBold.fnt"
#else
#define NEO_USB_STATUS  28  /* the status line's rows; the hairline is the next */
#define NEO_USB_MARGIN  14
#define NEO_USB_NAME_Y  6
#define NEO_USB_FOOT    18  /* the row under the battery's feet */
#define NEO_USB_GAP     6   /* between the name and the battery */
#define NEO_USB_SIGN_X  118
#define NEO_USB_SIGN_Y  56
#define NEO_USB_TEXT_Y  162 /* the middle of it */
#define NEO_USB_FONT    FONT_DIR "/15-Inter-SemiBold.fnt"
#endif
#define NEO_USB_BATTERY_X (LCD_WIDTH - NEO_USB_MARGIN - NEO_USB_BATTERY_W)

extern void lcd_alpha_bitmap_part(const unsigned char *src, int src_x,
                                  int src_y, int stride, int x, int y,
                                  int width, int height);

static char neo_usb_name[64];
static int neo_usb_font;

/* the name in the status line's font, whole letters of it and an ellipsis if
   it is wider than the room left of the battery: fitted now, for the cache */
static void neo_usb_prepare(void)
{
    neo_usb_font = font_find(NEO_USB_FONT);
    if (neo_usb_font < 0)
        neo_usb_font = font_find(ui_font_file(UI_FONT_HINT));
    if (neo_usb_font < 0)
        neo_usb_font = FONT_UI;
    const int room = NEO_USB_BATTERY_X - NEO_USB_GAP - NEO_USB_MARGIN;
    int width;
    strmemccpy(neo_usb_name, ipod_usb_name, sizeof(neo_usb_name));
    font_getstringsize(neo_usb_name, &width, NULL, neo_usb_font);
    if (width > room)
        skin_fit_with_ellipsis(neo_usb_name, strlen(neo_usb_name), sizeof(neo_usb_name),
                               neo_usb_font, room);
    ipod_usb_cache_letters(neo_usb_name, neo_usb_font);
}

static void neo_usb_draw(struct screen *screen)
{
    /* the surfaces in the theme's tone, as on every screen */
    ipod_usb_charging = charging_state();
    screen->set_drawmode(DRMODE_SOLID);
    screen->set_foreground(ui_colour(UI_COLOUR_GROUND));
    screen->fillrect(0, 0, LCD_WIDTH, LCD_HEIGHT);
    /* the hairlines' */
    screen->set_foreground(ui_colour(UI_COLOUR_SEARCH_RULE));
    screen->hline(0, LCD_WIDTH - 1, NEO_USB_STATUS);

    screen->set_drawmode(DRMODE_FG);
    screen->set_foreground(ui_colour(UI_COLOUR_VALUE));
    lcd_alpha_bitmap_part(neo_usb_battery_alpha, 0,
                          ipod_usb_charging ? 0 : NEO_USB_BATTERY_H, NEO_USB_BATTERY_W,
                          NEO_USB_BATTERY_X, NEO_USB_FOOT - NEO_USB_BATTERY_H,
                          NEO_USB_BATTERY_W, NEO_USB_BATTERY_H);
    /* the sign, one mask a state, as a missing cover's note is drawn: its
       rows from the note's top colour to its foot's, over the ground just
       filled */
    if (ipod_usb_ejected)
        line_draw_note(neo_usb_usb_check_alpha, NEO_USB_USB_CHECK_W,
                       NEO_USB_USB_CHECK_H, NEO_USB_SIGN_X, NEO_USB_SIGN_Y);
    else
        line_draw_note(neo_usb_usb_alpha, NEO_USB_USB_W, NEO_USB_USB_H,
                       NEO_USB_SIGN_X, NEO_USB_SIGN_Y);
    screen->set_drawmode(DRMODE_FG);

    screen->set_foreground(ui_colour(UI_COLOUR_TEXT));
    screen->setfont(neo_usb_font);
    screen->putsxy(NEO_USB_MARGIN, NEO_USB_NAME_Y, neo_usb_name);
    screen->setfont(IPOD_USB_WORDS_FONT);
    ipod_usb_draw_centred(screen, str(ipod_usb_ejected ? LANG_USB_OK_TO_DISCONNECT
                                                       : LANG_USB_DO_NOT_DISCONNECT),
                          NEO_USB_TEXT_Y);
    screen->set_drawmode(DRMODE_SOLID);
}

/* Modern's: its status bar, a band over a hairline, with the name in its
   middle, or from the left where it is too wide for that, and the battery;
   on the theme's ground a computer in the quiet grey, on its screen a
   prohibition mark in the theme's accent or, once it may be unplugged, a check in the
   green of a switch that is on, and the words under it. The sign and the
   words are one block in the middle of the rows under the bar: as much
   ground over the sign as under the words' baseline.
   The places and the bar's two colours are its skins'
   (themes/tools/make_modern_theme.py). */
#include "modern_usb_glyphs.h"
#ifdef UI_220X176
/* the iPod photo's: its 220x176 skin's bar, and the Video's glyphs as they
   are, as everywhere in the theme there */
#define MODERN_USB_STATUS  15  /* the bar's rows; the hairline is the next */
#define MODERN_USB_MARGIN  6   /* the name's left, as the skin's clock */
#define MODERN_USB_END     6   /* the battery's right end from the screen's */
#define MODERN_USB_NAME_Y  1
#define MODERN_USB_BATTERY_Y 3
#else
#define MODERN_USB_STATUS  29  /* the bar's rows; the hairline is the next */
#define MODERN_USB_MARGIN  8   /* the name's left, as the skin's clock */
#define MODERN_USB_END     8   /* the battery's right end from the screen's */
#define MODERN_USB_NAME_Y  8
#define MODERN_USB_BATTERY_Y 10
#endif
#define MODERN_USB_GAP     6   /* between the name and the battery */
#define MODERN_USB_TEXT_GAP 16 /* from the sign's foot to the words' cell */
#define MODERN_USB_BATTERY_X (LCD_WIDTH - MODERN_USB_END - MODERN_USB_BATTERY_FRAME_W)

static char modern_usb_name[64];
static int modern_usb_font, modern_usb_name_x;

/* fitted and measured now, for the cache, as Neo's */
static void modern_usb_prepare(void)
{
    modern_usb_font = font_find(FONT_DIR "/14-Inter-SemiBold.fnt");
    if (modern_usb_font < 0)
        modern_usb_font = FONT_UI;
    const int room = MODERN_USB_BATTERY_X - MODERN_USB_GAP - MODERN_USB_MARGIN;
    int width;
    strmemccpy(modern_usb_name, ipod_usb_name, sizeof(modern_usb_name));
    font_getstringsize(modern_usb_name, &width, NULL, modern_usb_font);
    if (width > room)
    {
        skin_fit_with_ellipsis(modern_usb_name, strlen(modern_usb_name),
                               sizeof(modern_usb_name), modern_usb_font, room);
        font_getstringsize(modern_usb_name, &width, NULL, modern_usb_font);
    }
    /* in the middle if that is clear of the battery */
    modern_usb_name_x = (LCD_WIDTH - width) / 2;
    if (modern_usb_name_x + width > MODERN_USB_BATTERY_X - MODERN_USB_GAP)
        modern_usb_name_x = MODERN_USB_MARGIN;
    ipod_usb_cache_letters(modern_usb_name, modern_usb_font);
}

static void modern_usb_draw(struct screen *screen)
{
    const bool dark = global_settings.dark_theme;
    const struct ui_theme_look *const look = ui_theme_look(dark);
    ipod_usb_charging = charging_state();
    screen->set_drawmode(DRMODE_SOLID);
    screen->set_foreground(look->colour[UI_COLOUR_GROUND]);
    screen->fillrect(0, MODERN_USB_STATUS, LCD_WIDTH, LCD_HEIGHT - MODERN_USB_STATUS);
    screen->set_foreground(dark ? LCD_RGBPACK(0x10, 0x10, 0x10)
                                : LCD_RGBPACK(0xf7, 0xf7, 0xf7));
    screen->fillrect(0, 0, LCD_WIDTH, MODERN_USB_STATUS);
    screen->set_foreground(dark ? LCD_RGBPACK(0x20, 0x24, 0x29)
                                : LCD_RGBPACK(0xe6, 0xe7, 0xef));
    screen->hline(0, LCD_WIDTH - 1, MODERN_USB_STATUS);

    /* the battery's frame, and its charge in the green of a switch that is on */
    screen->set_drawmode(DRMODE_FG);
    screen->set_foreground(look->colour[UI_COLOUR_QUIET]);
    lcd_alpha_bitmap_part(modern_usb_battery_frame_alpha, 0, 0,
                          MODERN_USB_BATTERY_FRAME_W, MODERN_USB_BATTERY_X,
                          MODERN_USB_BATTERY_Y, MODERN_USB_BATTERY_FRAME_W,
                          MODERN_USB_BATTERY_FRAME_H);
    /* the sign's three masks are of one canvas, each kept as its ink's box */
    const int ascent = font_get(IPOD_USB_WORDS_FONT)->ascent;
    const int ground = LCD_HEIGHT - (MODERN_USB_STATUS + 1);
    const int sign_x = (LCD_WIDTH - MODERN_USB_SIGN_W) / 2;
    const int sign_y = MODERN_USB_STATUS + 1 - MODERN_USB_USB_Y
        + (ground - (MODERN_USB_USB_H + MODERN_USB_TEXT_GAP + ascent)) / 2;
    const int text_y = sign_y + MODERN_USB_USB_Y + MODERN_USB_USB_H + MODERN_USB_TEXT_GAP;
    lcd_alpha_bitmap_part(modern_usb_usb_alpha, 0, 0, MODERN_USB_USB_W,
                          sign_x + MODERN_USB_USB_X, sign_y + MODERN_USB_USB_Y,
                          MODERN_USB_USB_W, MODERN_USB_USB_H);
    screen->set_foreground(look->colour[UI_COLOUR_ACCENT]);
    if (!ipod_usb_ejected)
        lcd_alpha_bitmap_part(modern_usb_usb_stop_alpha, 0, 0, MODERN_USB_USB_STOP_W,
                              sign_x + MODERN_USB_USB_STOP_X,
                              sign_y + MODERN_USB_USB_STOP_Y,
                              MODERN_USB_USB_STOP_W, MODERN_USB_USB_STOP_H);
    screen->set_foreground(look->colour[UI_COLOUR_SWITCH_ON]);
    if (ipod_usb_ejected)
        lcd_alpha_bitmap_part(modern_usb_usb_check_alpha, 0, 0, MODERN_USB_USB_CHECK_W,
                              sign_x + MODERN_USB_USB_CHECK_X,
                              sign_y + MODERN_USB_USB_CHECK_Y,
                              MODERN_USB_USB_CHECK_W, MODERN_USB_USB_CHECK_H);
    lcd_alpha_bitmap_part(modern_usb_battery_charge_alpha, 0,
                          ipod_usb_charging ? 0 : MODERN_USB_BATTERY_CHARGE_H,
                          MODERN_USB_BATTERY_CHARGE_W, MODERN_USB_BATTERY_X,
                          MODERN_USB_BATTERY_Y, MODERN_USB_BATTERY_CHARGE_W,
                          MODERN_USB_BATTERY_CHARGE_H);

    screen->set_foreground(look->colour[UI_COLOUR_TEXT]);
    screen->setfont(modern_usb_font);
    screen->putsxy(modern_usb_name_x, MODERN_USB_NAME_Y, modern_usb_name);
    screen->setfont(IPOD_USB_WORDS_FONT);
    const char *const words = str(ipod_usb_ejected ? LANG_USB_OK_TO_DISCONNECT
                                                   : LANG_USB_DO_NOT_DISCONNECT);
    int width;
    screen->getstringsize(words, &width, NULL);
    screen->putsxy((LCD_WIDTH - width) / 2, text_y, words);
    screen->set_drawmode(DRMODE_SOLID);
}

/* Dieter's: its status line's strip and hairline with the name in its
   middle, or from the margin where it is too wide for that, and the battery
   at the margin; the sync sign in ink on the ground, grey once it may be
   unplugged, as Now Playing's needle is while nothing moves; the words
   under it. Flat, built in: no picture of the theme can be read now. The
   places are its skins' (themes/tools/make_dieter_theme.py) */
#include "dieter_glyphs.h"
#define DIETER_USB_GAP 6 /* between the name and the battery */
#define DIETER_USB_BATTERY_X (LCD_WIDTH - DIETER_MARGIN - DIETER_USB_BATTERY_W)

static char dieter_usb_name[64];
static int dieter_usb_name_x;

static void dieter_usb_prepare(void)
{
    const int room = DIETER_USB_BATTERY_X - DIETER_USB_GAP - DIETER_MARGIN;
    const int font = font_find(ui_font_file(UI_FONT_GROUP));
    int width;
    strmemccpy(dieter_usb_name, ipod_usb_name, sizeof(dieter_usb_name));
    font_getstringsize(dieter_usb_name, &width, NULL, font >= 0 ? font : FONT_UI);
    if (width > room)
    {
        skin_fit_with_ellipsis(dieter_usb_name, strlen(dieter_usb_name),
                               sizeof(dieter_usb_name), font >= 0 ? font : FONT_UI, room);
        font_getstringsize(dieter_usb_name, &width, NULL, font >= 0 ? font : FONT_UI);
    }
    dieter_usb_name_x = (LCD_WIDTH - width) / 2;
    if (dieter_usb_name_x + width > DIETER_USB_BATTERY_X - DIETER_USB_GAP)
        dieter_usb_name_x = DIETER_MARGIN;
    ipod_usb_cache_letters(dieter_usb_name, font >= 0 ? font : FONT_UI);
}

static void dieter_usb_draw(struct screen *screen)
{
    const bool dark = global_settings.dark_theme;
    ipod_usb_charging = charging_state();
    screen->set_drawmode(DRMODE_SOLID);
    screen->set_foreground(ui_colour(UI_COLOUR_GROUND));
    screen->fillrect(0, 0, LCD_WIDTH, LCD_HEIGHT);
    /* the strip and its hairline, the skins' STRIP and HAIR as the screen
       has them, flat */
    screen->set_foreground(dark ? LCD_RGBPACK(0x21, 0x20, 0x21) : LCD_RGBPACK(0xef, 0xeb, 0xe7));
    screen->fillrect(0, 0, LCD_WIDTH, DIETER_STATUS);
    screen->set_foreground(dark ? LCD_RGBPACK(0x08, 0x08, 0x08) : LCD_RGBPACK(0xc6, 0xc3, 0xbd));
    screen->hline(0, LCD_WIDTH - 1, DIETER_STATUS);

    screen->set_drawmode(DRMODE_FG);
    screen->set_foreground(ui_colour(UI_COLOUR_TEXT));
    lcd_alpha_bitmap_part(dieter_usb_battery_alpha, 0,
                          ipod_usb_charging ? 0 : DIETER_GLYPH_H, DIETER_USB_BATTERY_W,
                          DIETER_USB_BATTERY_X, DIETER_STATUS / 2 - DIETER_GLYPH_MID,
                          DIETER_USB_BATTERY_W, DIETER_GLYPH_H);
    const int font = font_find(ui_font_file(UI_FONT_GROUP));
    screen->setfont(font >= 0 ? font : FONT_UI);
    int name_h;
    screen->getstringsize(dieter_usb_name, NULL, &name_h);
    screen->putsxy(dieter_usb_name_x, (DIETER_STATUS - name_h) / 2, dieter_usb_name);
    /* the sign a little over the middle, the words under it */
    screen->set_foreground(ipod_usb_ejected ? ui_colour(UI_COLOUR_VALUE)
                                            : ui_colour(UI_COLOUR_TEXT));
    lcd_alpha_bitmap_part(dieter_usb_alpha, 0, 0, DIETER_USB_W,
                          (LCD_WIDTH - DIETER_USB_W) / 2,
                          LCD_HEIGHT * 44 / 100 - DIETER_USB_H / 2,
                          DIETER_USB_W, DIETER_USB_H);
    screen->set_foreground(ui_colour(UI_COLOUR_TEXT));
    screen->setfont(IPOD_USB_WORDS_FONT);
    int words_h;
    screen->getstringsize("H", NULL, &words_h);
    ipod_usb_draw_centred(screen, str(ipod_usb_ejected ? LANG_USB_OK_TO_DISCONNECT
                                                       : LANG_USB_DO_NOT_DISCONNECT),
                          LCD_HEIGHT * 72 / 100 + words_h / 2);
    screen->set_drawmode(DRMODE_SOLID);
}

/* a theme's own look of the screen, where it has one: Classic's is below */
static bool theme_usb_look(void)
{
    return global_settings.ui_theme == UI_THEME_NEO
        || global_settings.ui_theme == UI_THEME_MODERN
        || global_settings.ui_theme == UI_THEME_DIETER;
}

static void theme_usb_draw(struct screen *screen)
{
    if (global_settings.ui_theme == UI_THEME_MODERN)
        modern_usb_draw(screen);
    else if (global_settings.ui_theme == UI_THEME_DIETER)
        dieter_usb_draw(screen);
    else
        neo_usb_draw(screen);
}

/* Classic's, in the iPod classic's form (classic_power.c): the bar's
   font is its status bar's, which its skin loads, the UI's without it; the
   line under the bold one in the theme's values' font, which the lists
   load, the bold one's without it */
#define CLASSIC_USB_MARGIN 6 /* the name's from the bar's left, and before its battery */

static int classic_bar_font(void)
{
    const int font = font_find(FONT_DIR "/14-Inter-Bold.fnt");
    return font >= 0 ? font : FONT_UI;
}

static int classic_sub_font(void)
{
    const int font = font_find(ui_font_file(UI_FONT_VALUE));
    return font >= 0 ? font : IPOD_USB_WORDS_FONT;
}

/* the battery's level for the bar's battery */
static int classic_usb_level(void)
{
    return MAX(0, battery_level());
}

/* Classic's name: whole letters of it and an ellipsis where it is wider than
   the room left of the battery, as Neo's and Modern's, fitted now for the
   cache; in the middle where that is clear of the battery */
static char classic_usb_name[64];
static int classic_usb_name_x, classic_usb_fill;

static void classic_usb_prepare(void)
{
    const int font = classic_bar_font();
    const int right = classic_usb_icon_left() - CLASSIC_USB_MARGIN;
    int width;
    strmemccpy(classic_usb_name, ipod_usb_name, sizeof(classic_usb_name));
    font_getstringsize(classic_usb_name, &width, NULL, font);
    if (width > right - CLASSIC_USB_MARGIN)
    {
        skin_fit_with_ellipsis(classic_usb_name, strlen(classic_usb_name),
                               sizeof(classic_usb_name), font, right - CLASSIC_USB_MARGIN);
        font_getstringsize(classic_usb_name, &width, NULL, font);
    }
    classic_usb_name_x = LCD_WIDTH / 2 - width / 2;
    if (classic_usb_name_x + width > right)
        classic_usb_name_x = CLASSIC_USB_MARGIN;
    ipod_usb_cache_letters(classic_usb_name, font);
    ipod_usb_cache_letters(str(LANG_USB_EJECT_FIRST), classic_sub_font());
}

static void ipod_usb_prepare(void)
{
#ifdef HAVE_TAGCACHE
    ipod_usb_name = itunesdb_device_name();
#endif
    /* the bold words of the theme's screen: Classic's own */
    const bool classic = !theme_usb_look();
    const int busy = classic ? LANG_USB_CONNECTED : LANG_USB_DO_NOT_DISCONNECT;
    const int done = classic ? LANG_USB_OK_TO_DISCONNECT_TITLE : LANG_USB_OK_TO_DISCONNECT;
    font_getstringsize(ipod_usb_name, NULL, NULL, FONT_UI);
    ipod_usb_cache_letters(str(busy), FONT_UI);
    ipod_usb_cache_letters(str(done), FONT_UI);
#ifdef UI_220X176
    int widest, width;
    font_getstringsize(str(busy), &widest, NULL, FONT_UI);
    font_getstringsize(str(done), &width, NULL, FONT_UI);
    ipod_usb_words_font = FONT_UI;
    if (MAX(widest, width) > IPOD_USB_WORDS_ROOM)
    {
        const int small = font_find(ui_font_file(UI_FONT_HINT));
        if (small >= 0)
        {
            ipod_usb_words_font = small;
            ipod_usb_cache_letters(str(busy), small);
            ipod_usb_cache_letters(str(done), small);
        }
    }
#endif
    if (global_settings.ui_theme == UI_THEME_NEO)
        neo_usb_prepare();
    else if (global_settings.ui_theme == UI_THEME_MODERN)
        modern_usb_prepare();
    else if (global_settings.ui_theme == UI_THEME_DIETER)
        dieter_usb_prepare();
    else
        classic_usb_prepare();
}

/* the disc with the connector, "Connected" and "Eject before
   disconnecting."; once ejected its arrow and "OK to Disconnect" */
static void classic_usb_draw_screen(void)
{
    classic_usb_fill = classic_usb_icon_fill(classic_usb_level());
    classic_usb_draw(classic_usb_name, classic_bar_font(), classic_usb_name_x,
                     classic_usb_level(), ipod_usb_ejected,
                     str(ipod_usb_ejected ? LANG_USB_OK_TO_DISCONNECT_TITLE : LANG_USB_CONNECTED),
                     IPOD_USB_WORDS_FONT,
                     ipod_usb_ejected ? NULL : str(LANG_USB_EJECT_FIRST), classic_sub_font());
}

static void ipod_usb_draw(struct screen *screen, struct viewport *parent)
{
    struct viewport *last_vp = screen->set_viewport(parent);

    ipod_usb_parent = parent;
    ipod_usb_ejected = ipod_usb_ejected_now();
    screen->backlight_on();
    screen->set_drawmode(DRMODE_SOLID);
    if (theme_usb_look())
        theme_usb_draw(screen);
    else
    {
        classic_usb_draw_screen();
        screen->setfont(FONT_UI);
    }
    screen->update();
    screen->set_viewport(last_vp);
}

static void ipod_usb_update(void)
{
    struct screen *screen = &screens[SCREEN_MAIN];

    if (ipod_usb_ejected_now() != ipod_usb_ejected)
    {
        ipod_usb_draw(screen, ipod_usb_parent);
        return;
    }

    struct viewport *last_vp = screen->set_viewport(ipod_usb_parent);
    if (!theme_usb_look())
    {
        /* the bar's battery alone, as its level shows another column */
        if (classic_usb_icon_fill(classic_usb_level()) != classic_usb_fill)
        {
            classic_usb_fill = classic_usb_icon_fill(classic_usb_level());
            classic_usb_icon_redraw(classic_usb_level());
        }
    }
    else if (charging_state() != ipod_usb_charging)
    {
        /* all of it, a few fills, without the backlight coming on */
        theme_usb_draw(screen);
        screen->update();
    }
    screen->set_viewport(last_vp);
}
#endif /* HAVE_RW_USB_SCREENS */

static void usb_screen_fix_viewports(struct screen *screen,
        struct usb_screen_vps_t *usb_screen_vps)
{
#ifdef HAVE_RW_USB_SCREENS
    /* The whole of the screen, without the theme */
    viewportmanager_theme_enable(screen->screen_type, false,
                                 &usb_screen_vps->parent);
    ipod_usb_prepare();
#ifdef USB_ENABLE_HID
    if (global_settings.usb_hid)
    {
        /* Below the text, if the keypad mode has been turned on */
        struct viewport *title = &usb_screen_vps->title;
        *title = usb_screen_vps->parent;
        int char_height = font_get(title->font)->height;
        title->y = LCD_HEIGHT - char_height;
        title->height = char_height;

        int i = 0, langid = LANG_USB_KEYPAD_MODE;
        while (langid >= 0) /* ensure the USB mode strings get cached */
        {
            font_getstringsize(str(langid), NULL, NULL, title->font);
            langid = keypad_mode_name_get(i++);
        }
    }
#endif
#else
    int logo_width, logo_height;
    struct viewport *parent = &usb_screen_vps->parent;
    struct viewport *logo = &usb_screen_vps->logo;

#ifdef HAVE_REMOTE_LCD
    if (screen->screen_type == SCREEN_REMOTE)
    {
        logo_width = BMPWIDTH_remote_usblogo;
        logo_height = BMPHEIGHT_remote_usblogo;
    }
    else
#endif
    {
        logo_width = BMPWIDTH_usblogo;
        logo_height = BMPHEIGHT_usblogo;
    }

    viewportmanager_theme_enable(screen->screen_type, true, parent);

    if (logo_width  > parent->width)
        logo_width  = parent->width;
    if (logo_height > parent->height)
        logo_height = parent->height;

    *logo = *parent;
    logo->x = parent->x + parent->width - logo_width;
#ifdef HAVE_LCD_SPLIT
    switch (statusbar_position(screen))
    {
         /* start beyond split */
         case STATUSBAR_OFF:
             logo->y = parent->y + LCD_SPLIT_POS;
             break;
         case STATUSBAR_TOP:
             logo->y = parent->y + LCD_SPLIT_POS - STATUSBAR_HEIGHT;
             break;
         /* start at the top for maximum space */
         default:
             logo->y = parent->y;
             break;
    }
#else
    logo->y = parent->y + (parent->height - logo_height) / 2;
#endif
    logo->width = logo_width;
    logo->height = logo_height;

#ifdef USB_ENABLE_HID
    if (global_settings.usb_hid)
    {
        struct viewport *title = &usb_screen_vps->title;
        int char_height = font_get(parent->font)->height;
        *title = *parent;
        title->y = logo->y + logo->height + char_height;
        title->height = char_height;
        /* try to fit logo and title to parent */
        if (parent->y + parent->height < title->y + title->height)
        {
            logo->y = parent->y;
            title->y = parent->y + logo->height;
        }

        int i =0, langid = LANG_USB_KEYPAD_MODE;
        while (langid >= 0) /* ensure the USB mode strings get cached */
        {
            font_getstringsize(str(langid), NULL, NULL, title->font);
            langid = keypad_mode_name_get(i++);
        }
    }
#endif
#endif /* HAVE_RW_USB_SCREENS */
}

static void usb_screens_draw(struct usb_screen_vps_t *usb_screen_vps_ar)
{
#ifdef HAVE_RW_USB_SCREENS
    ipod_usb_draw(&screens[SCREEN_MAIN], &usb_screen_vps_ar[SCREEN_MAIN].parent);
#else
    struct viewport *last_vp;
    static const struct bitmap* logos[NB_SCREENS] = {
        &bm_usblogo,
#ifdef HAVE_REMOTE_LCD
        &bm_remote_usblogo,
#endif
    };
    FOR_NB_SCREENS(i)
    {
        struct screen *screen = &screens[i];
        struct usb_screen_vps_t *usb_screen_vps = &usb_screen_vps_ar[i];
        struct viewport *parent = &usb_screen_vps->parent;
        struct viewport *logo = &usb_screen_vps->logo;

        last_vp = screen->set_viewport(parent);
        screen->clear_viewport();
        screen->backlight_on();
        screen->set_viewport(logo);
        screen->bmp(logos[i], 0, 0);
        screen->set_viewport(last_vp);
    }
#endif /* HAVE_RW_USB_SCREENS */
#ifdef USB_ENABLE_HID
    if (global_settings.usb_hid)
        draw_usb_keypad_mode(&usb_screen_vps_ar[SCREEN_MAIN].title);
#endif
}

void gui_usb_screen_run(bool early_usb, intptr_t seqnum)
{
#ifdef SIMULATOR /* the sim allows toggling USB fast enough to overflow viewportmanagers stack */
    static bool in_usb_screen = false;
    if (in_usb_screen)
        return;
    in_usb_screen = true;
#endif
#if defined(HAVE_ALBUMART) && (LCD_DEPTH >= 16)
    /* over Now Playing, which is left only after this: not in its cover's tone */
    cover_palette_leave();
#endif

    struct usb_screen_vps_t usb_screen_vps_ar[NB_SCREENS];
    struct viewport *title = NULL;
#if defined HAVE_TOUCHSCREEN
    enum touchscreen_mode old_mode = touchscreen_get_mode();

    /* TODO: Paint buttons on screens OR switch to point mode and use
     * touchscreen as a touchpad to move the host's mouse cursor */
    touchscreen_set_mode(TOUCHSCREEN_BUTTON);
#endif

    push_current_activity(ACTIVITY_USBSCREEN);
#ifdef HAVE_USB_ASK
    ipod_usb_session = true;
    ipod_usb_handback = 0;
    ipod_usb_handed_back = false;
#endif

#ifdef USB_ENABLE_HID
    usb_keypad_mode = global_settings.usb_keypad_mode;
    title = &usb_screen_vps_ar[SCREEN_MAIN].title;
#else
    title = NULL;
#endif

    FOR_NB_SCREENS(i)
    {
        struct screen *screen = &screens[i];
        /* we might be coming from anywhere, and the originating screen
         * can't be practically expected to cleanup the UI because
         * we're invoked via default_event_handler(), therefore we make a
         * generic cleanup here */
        screen->set_viewport(NULL);
        screen->scroll_stop();
        usb_screen_fix_viewports(screen, &usb_screen_vps_ar[i]);
    }

#if 0 /* handled in usb_screen_fix_viewports() */
    /* update the UI before disabling fonts, this maximizes the propability
     * that font cache lookups succeed during USB */
    send_event(GUI_EVENT_ACTIONUPDATE, NULL);
#endif

    if(!early_usb)
    {
        /* The font system leaves the .fnt fd's open, so we need for force close them all */
        font_disable_all();
    }
    usb_acknowledge(SYS_USB_CONNECTED_ACK, seqnum);
    usb_screens_draw(usb_screen_vps_ar);
    handle_usb_events(title);
#ifdef HAVE_USB_ASK
    ipod_usb_session = false;
#endif
    health_usb_ended();

#if defined(USB_ENABLE_HID)
    if (global_settings.usb_hid)
        screens[SCREEN_MAIN].scroll_stop_viewport(title);
    if (global_settings.usb_keypad_mode != usb_keypad_mode)
    {
        global_settings.usb_keypad_mode = usb_keypad_mode;
        settings_save();
    }
#endif

#ifdef HAVE_TOUCHSCREEN
    touchscreen_set_mode(old_mode);
#endif

    if(!early_usb)
    {
        font_enable_all();
        /* Not pretty, reload all settings so fonts are loaded again correctly */
        settings_apply(true);
        /* Reload playlist */
        playlist_resume();
    }

    FOR_NB_SCREENS(i)
    {
        /* The light at boot only. After a session it comes with the screen
           next, once that is drawn (misc.c): lit here, a Video's panel asleep
           woke onto the theme given back below without its list, which
           showed while the work after USB ran */
        if (early_usb)
            screens[i].backlight_on();
        viewportmanager_theme_undo(i, false);
    }

    pop_current_activity();
#ifdef SIMULATOR
    in_usb_screen = false;
#endif
}

#ifdef HAVE_USB_ASK
/* The charging screen: the state in the middle of the bar and no icons, a
   big battery in the middle, a bolt while charging or a plug once charged,
   and no words but Charge Only's line. Shown after an eject the cable still
   in, in Charge Only, and after Ask Every Time's question answered Charge
   Only, or not at all. Classic's in the iPod classic's form, its green to
   the battery's level (classic_power.c); the other themes' as a stock 5G's
   (mockup sheet 3 v2, "3S"), green whole and flat in their own colours, in
   their USB screen's frame. Any button, or the cable out, goes to the main
   menu. */
#define CHARGE_TERMINAL_Y ((CHARGE_BODY_H - CHARGE_TERMINAL_H + 3) / 2)

static unsigned int charge_shown;  /* usb_charge_host()'s number shown last */
static bool charge_up;             /* the question or its screen up */
static int charge_words;           /* the line under the battery, -1 none */
static bool charge_charging;       /* as drawn: a bolt, or a plug */
static bool charge_low;            /* Classic's: below the disk's safe level */
static int charge_fill;            /* Classic's: its green's end */

static void charge_draw(struct viewport *parent);

/* A row of the body: its ends from their mask, the middle at the row's one
   alpha */
static void charge_capped_row(const unsigned char *caps, const unsigned char *mid,
                              int row, int x0, int y0)
{
    static unsigned char middle[(CHARGE_BODY_W - 2 * CHARGE_CAP_W + 1) / 2];
    const int w = CHARGE_BODY_W - 2 * CHARGE_CAP_W;
    lcd_alpha_bitmap_part(caps, 0, row, 2 * CHARGE_CAP_W, x0, y0 + row,
                          CHARGE_CAP_W, 1);
    lcd_alpha_bitmap_part(caps, CHARGE_CAP_W, row, 2 * CHARGE_CAP_W,
                          x0 + CHARGE_CAP_W + w, y0 + row, CHARGE_CAP_W, 1);
    if (mid[row] == 15)
        return;
    memset(middle, mid[row] | mid[row] << 4, sizeof(middle));
    lcd_alpha_bitmap_part(middle, 0, 0, w, x0 + CHARGE_CAP_W, y0 + row, w, 1);
}

/* The battery, the body's top left at x0, y0, flat: body and terminal in a
   colour each. The sign black. */
static void charge_battery(struct screen *screen, int x0, int y0,
                           unsigned body, unsigned terminal)
{
    const int tx = x0 + CHARGE_BODY_W - 2, ty = y0 + CHARGE_TERMINAL_Y;
    screen->set_drawmode(DRMODE_FG);
    screen->set_foreground(terminal);
    lcd_alpha_bitmap_part(charge_terminal_alpha, 0, 0, CHARGE_TERMINAL_W,
                          tx, ty, CHARGE_TERMINAL_W, CHARGE_TERMINAL_H);
    screen->set_foreground(body);
    for (int row = 0; row < CHARGE_BODY_H; row++)
        charge_capped_row(charge_body_caps_alpha, charge_body_mid, row, x0, y0);
    screen->set_foreground(LCD_BLACK);
    if (charge_charging)
        lcd_alpha_bitmap_part(charge_bolt_alpha, 0, 0, CHARGE_BOLT_W,
                              x0 + (CHARGE_BODY_W - CHARGE_BOLT_W) / 2,
                              y0 + (CHARGE_BODY_H - CHARGE_BOLT_H) / 2,
                              CHARGE_BOLT_W, CHARGE_BOLT_H);
    else
        lcd_alpha_bitmap_part(charge_plug_alpha, 0, 0, CHARGE_PLUG_W,
                              x0 + (CHARGE_BODY_W - CHARGE_PLUG_W) / 2,
                              y0 + (CHARGE_BODY_H - CHARGE_PLUG_H) / 2,
                              CHARGE_PLUG_W, CHARGE_PLUG_H);
    screen->set_drawmode(DRMODE_SOLID);
}

/* the battery with its middle at cx, cy, as the theme's sign has it */
static void charge_battery_at(struct screen *screen, int cx, int cy,
                              unsigned body, unsigned terminal)
{
    charge_battery(screen, cx - CHARGE_BODY_W / 2, cy - CHARGE_BODY_H / 2,
                   body, terminal);
}

static const char *charge_title(void)
{
    return str(charge_charging ? LANG_CHARGE_SCREEN_CHARGING : LANG_CHARGE_SCREEN_CHARGED);
}

/* the line under the battery, in "Do not disconnect."'s font and row */
static void charge_draw_words(struct screen *screen, int middle, unsigned colour)
{
    if (charge_words < 0)
        return;
    screen->set_drawmode(DRMODE_FG);
    screen->set_foreground(colour);
    screen->setfont(IPOD_USB_WORDS_FONT);
    ipod_usb_draw_centred(screen, str(charge_words), middle);
    screen->set_drawmode(DRMODE_SOLID);
}

/* the battery's level, 0..100 */
static int charge_level(void)
{
    return MAX(0, battery_level());
}

/* Classic's: on a battery below the disk's safe level the red sliver and
   the warning triangle, under "Charging" */
static void charge_draw_classic(struct screen *screen)
{
    (void)screen;
    charge_low = !battery_level_safe();
    charge_fill = classic_charge_fill(charge_level());
    classic_charge_draw(str(charge_charging || charge_low ? LANG_CHARGE_SCREEN_CHARGING
                                                          : LANG_CHARGE_SCREEN_CHARGED),
                        classic_bar_font(), charge_charging, charge_level(), charge_low,
                        charge_words < 0 ? NULL : str(charge_words), IPOD_USB_WORDS_FONT);
}

static void charge_draw_neo(struct screen *screen)
{
    screen->set_drawmode(DRMODE_SOLID);
    screen->set_foreground(ui_colour(UI_COLOUR_GROUND));
    screen->fillrect(0, 0, LCD_WIDTH, LCD_HEIGHT);
    screen->set_foreground(ui_colour(UI_COLOUR_SEARCH_RULE));
    screen->hline(0, LCD_WIDTH - 1, NEO_USB_STATUS);
    /* the state where the status line has the name */
    screen->set_drawmode(DRMODE_FG);
    screen->set_foreground(ui_colour(UI_COLOUR_TEXT));
    screen->setfont(neo_usb_font);
    screen->putsxy(NEO_USB_MARGIN, NEO_USB_NAME_Y, charge_title());
    /* Neo has no green of its own: Modern's, a switch's that is on; the
       terminal in its battery glyph's grey */
    charge_battery_at(screen, LCD_WIDTH / 2, NEO_USB_SIGN_Y + NEO_USB_USB_H / 2,
                      LCD_RGBPACK(0x34, 0xc7, 0x59), ui_colour(UI_COLOUR_VALUE));
    charge_draw_words(screen, NEO_USB_TEXT_Y, ui_colour(UI_COLOUR_TEXT));
}

static void charge_draw_modern(struct screen *screen)
{
    const bool dark = global_settings.dark_theme;
    const struct ui_theme_look *const look = ui_theme_look(dark);
    screen->set_drawmode(DRMODE_SOLID);
    screen->set_foreground(look->colour[UI_COLOUR_GROUND]);
    screen->fillrect(0, MODERN_USB_STATUS, LCD_WIDTH, LCD_HEIGHT - MODERN_USB_STATUS);
    screen->set_foreground(dark ? LCD_RGBPACK(0x10, 0x10, 0x10)
                                : LCD_RGBPACK(0xf7, 0xf7, 0xf7));
    screen->fillrect(0, 0, LCD_WIDTH, MODERN_USB_STATUS);
    screen->set_foreground(dark ? LCD_RGBPACK(0x20, 0x24, 0x29)
                                : LCD_RGBPACK(0xe6, 0xe7, 0xef));
    screen->hline(0, LCD_WIDTH - 1, MODERN_USB_STATUS);
    /* the state in the bar's middle, where the name is; the battery and the
       words a block as the sign and its words are (modern_usb_draw()) */
    screen->set_drawmode(DRMODE_FG);
    screen->set_foreground(look->colour[UI_COLOUR_TEXT]);
    screen->setfont(modern_usb_font);
    int width;
    screen->getstringsize(charge_title(), &width, NULL);
    screen->putsxy((LCD_WIDTH - width) / 2, MODERN_USB_NAME_Y, charge_title());
    const int ascent = font_get(IPOD_USB_WORDS_FONT)->ascent;
    const int ground = LCD_HEIGHT - (MODERN_USB_STATUS + 1);
    const int sign_y = MODERN_USB_STATUS + 1 - MODERN_USB_USB_Y
        + (ground - (MODERN_USB_USB_H + MODERN_USB_TEXT_GAP + ascent)) / 2;
    charge_battery_at(screen, LCD_WIDTH / 2, sign_y + MODERN_USB_USB_Y + MODERN_USB_USB_H / 2,
                      look->colour[UI_COLOUR_SWITCH_ON], look->colour[UI_COLOUR_QUIET]);
    if (charge_words >= 0)
    {
        const char *const words = str(charge_words);
        screen->set_drawmode(DRMODE_FG);
        screen->set_foreground(look->colour[UI_COLOUR_TEXT]);
        screen->setfont(IPOD_USB_WORDS_FONT);
        screen->getstringsize(words, &width, NULL);
        screen->putsxy((LCD_WIDTH - width) / 2,
                       sign_y + MODERN_USB_USB_Y + MODERN_USB_USB_H + MODERN_USB_TEXT_GAP,
                       words);
    }
    screen->set_drawmode(DRMODE_SOLID);
}

static void charge_draw_dieter(struct screen *screen)
{
    const bool dark = global_settings.dark_theme;
    screen->set_drawmode(DRMODE_SOLID);
    screen->set_foreground(ui_colour(UI_COLOUR_GROUND));
    screen->fillrect(0, 0, LCD_WIDTH, LCD_HEIGHT);
    screen->set_foreground(dark ? LCD_RGBPACK(0x21, 0x20, 0x21) : LCD_RGBPACK(0xef, 0xeb, 0xe7));
    screen->fillrect(0, 0, LCD_WIDTH, DIETER_STATUS);
    screen->set_foreground(dark ? LCD_RGBPACK(0x08, 0x08, 0x08) : LCD_RGBPACK(0xc6, 0xc3, 0xbd));
    screen->hline(0, LCD_WIDTH - 1, DIETER_STATUS);
    const int font = font_find(ui_font_file(UI_FONT_GROUP));
    screen->set_drawmode(DRMODE_FG);
    screen->set_foreground(ui_colour(UI_COLOUR_TEXT));
    screen->setfont(font >= 0 ? font : FONT_UI);
    int width, height;
    screen->getstringsize(charge_title(), &width, &height);
    screen->putsxy((LCD_WIDTH - width) / 2, (DIETER_STATUS - height) / 2, charge_title());
    /* its signal colour in a warm grey terminal, as its knobs are */
    charge_battery_at(screen, LCD_WIDTH / 2, LCD_HEIGHT * 44 / 100,
                      ui_colour(UI_COLOUR_SIGNAL), ui_colour(UI_COLOUR_VALUE));
    screen->setfont(IPOD_USB_WORDS_FONT);
    int words_h;
    screen->getstringsize("H", NULL, &words_h);
    charge_draw_words(screen, LCD_HEIGHT * 72 / 100 + words_h / 2, ui_colour(UI_COLOUR_TEXT));
}

/* The screen again where its look has changed: any theme's whole on a
   change of charging; Classic's whole too on a change of the disk's safe
   level, or its battery alone where only its green has changed */
static void charge_update(struct viewport *parent)
{
    if (charging_state() != charge_charging
        || (!theme_usb_look() && !battery_level_safe() != charge_low))
    {
        charge_draw(parent);
        return;
    }
    if (theme_usb_look() || !charge_charging || charge_low
        || classic_charge_fill(charge_level()) == charge_fill)
        return;
    struct screen *screen = &screens[SCREEN_MAIN];
    struct viewport *last_vp = screen->set_viewport(parent);
    charge_fill = classic_charge_fill(charge_level());
    classic_charge_redraw(charge_level());
    screen->set_viewport(last_vp);
}

static void charge_draw(struct viewport *parent)
{
    struct screen *screen = &screens[SCREEN_MAIN];
    struct viewport *last_vp = screen->set_viewport(parent);
    charge_charging = charging_state();
    if (global_settings.ui_theme == UI_THEME_NEO)
        charge_draw_neo(screen);
    else if (global_settings.ui_theme == UI_THEME_MODERN)
        charge_draw_modern(screen);
    else if (global_settings.ui_theme == UI_THEME_DIETER)
        charge_draw_dieter(screen);
    else
        charge_draw_classic(screen);
    screen->setfont(FONT_UI);
    screen->update();
    screen->set_viewport(last_vp);
}

/* The charging screen's viewports, from its opening to its closing */
static struct viewport charge_parent[NB_SCREENS];

/* The charging screen, with the words given or none (-1), drawn and then
   lit: a Video's panel asleep wakes onto what is drawn. The theme stays off
   until charge_screen_close() */
static void charge_screen_open(int words)
{
    struct viewport *parent = charge_parent;
    /* a slide's held display would hide the screen's first frame; dropped,
       not cancelled, so the slide's own end isn't shown for an instant */
    transition_drop();
#if defined(HAVE_ALBUMART) && (LCD_DEPTH >= 16)
    cover_palette_leave();
#endif
    push_current_activity(ACTIVITY_USBSCREEN);
    FOR_NB_SCREENS(i)
    {
        screens[i].set_viewport(NULL);
        screens[i].scroll_stop();
        viewportmanager_theme_enable(i, false, &parent[i]);
    }
    /* the theme's fonts and the words' as "Do not disconnect." has them */
    ipod_usb_prepare();
    charge_words = words;
#ifdef UI_220X176
    if (words >= 0)
    {
        /* the photo's smaller font where the line is wider than the screen */
        int width;
        font_getstringsize(str(words), &width, NULL, FONT_UI);
        if (width > IPOD_USB_WORDS_ROOM)
        {
            const int small = font_find(ui_font_file(UI_FONT_HINT));
            if (small >= 0)
                ipod_usb_words_font = small;
        }
    }
#endif
    if (!theme_usb_look())
    {
        /* Classic's bar's states, which change while it shows */
        ipod_usb_cache_letters(str(LANG_CHARGE_SCREEN_CHARGING), classic_bar_font());
        ipod_usb_cache_letters(str(LANG_CHARGE_SCREEN_CHARGED), classic_bar_font());
    }
    charge_draw(&parent[SCREEN_MAIN]);
    FOR_NB_SCREENS(i)
        screens[i].backlight_on();
}

/* until a button or the cable out */
static void charge_screen_loop(void)
{
    struct viewport *parent = charge_parent;
    /* the buttons themselves, as the USB screen reads them: get_action()
       would have the theme draw its status bar over this one */
    long button;
    while (usb_inserted())
    {
        button = button_get_w_tmo(HZ / 2);
        if (button == SYS_USB_CONNECTED)
        {
            default_event_handler(button);
            break;
        }
        if (IS_SYSEVENT(button))
            default_event_handler(button);
        /* a press, not the release of one before nor a turn of the wheel */
        else if (button != BUTTON_NONE
                 && !(button & (BUTTON_REL | BUTTON_REPEAT))
#ifdef BUTTON_SCROLL_FWD
                 && !(button & (BUTTON_SCROLL_FWD | BUTTON_SCROLL_BACK))
#endif
                )
            break;
        charge_update(&parent[SCREEN_MAIN]);
    }
    /* its release and repeats aren't the menu's. A connection with the
       button still held, which is Sync's, is answered at once: the USB
       thread waits for this thread's acknowledgement */
    do
    {
        button = button_get_w_tmo(HZ / 50);
        if (button == SYS_USB_CONNECTED)
        {
            default_event_handler(button);
            break;
        }
        if (IS_SYSEVENT(button))
            default_event_handler(button);
    }
    while (button != BUTTON_NONE || button_status() != BUTTON_NONE);
}

static void charge_screen_close(void)
{
    FOR_NB_SCREENS(i)
    {
        screens[i].backlight_on();
        viewportmanager_theme_undo(i, false);
    }
    pop_current_activity();
}

static void charge_screen_run(int words)
{
    charge_screen_open(words);
    charge_screen_loop();
    charge_screen_close();
}

static const char *charge_question_name(int item, void *data, char *buffer,
                                        size_t buffer_len)
{
    (void)data; (void)buffer; (void)buffer_len;
    return str(item == 0 ? LANG_USB_SYNC : LANG_USB_CHARGE_ONLY);
}

enum { ANSWER_NONE, ANSWER_SYNC, ANSWER_CHARGE, ANSWER_USB };

/* Ask Every Time's question, as a stock iPod asks one (its confirmation
   lists): a list in the theme, Sync first and selected, as drawn. Menu is no
   answer, which charges; the cable out, or the host gone, none at all */
static int charge_question(unsigned int seq)
{
    struct gui_synclist lists;
    int answer = ANSWER_NONE;
    /* as in charge_screen_run() */
    transition_drop();
#if defined(HAVE_ALBUMART) && (LCD_DEPTH >= 16)
    cover_palette_leave();
#endif
    FOR_NB_SCREENS(i)
    {
        screens[i].set_viewport(NULL);
        screens[i].scroll_stop();
        viewportmanager_theme_enable(i, true, NULL);
        screens[i].backlight_on();
    }
    /* the whole width, over the main menu's pane too, as a menu over Now
       Playing has it (onplay.c) */
    const bool was_wide = menu_wide();
    menu_set_wide(true);
    push_current_activity(ACTIVITY_OPTIONSELECT);
    gui_synclist_init(&lists, charge_question_name, NULL, false, 1, NULL);
    gui_synclist_set_title(&lists, str(LANG_USB_ASK_TITLE), Icon_NOICON);
    gui_synclist_set_nb_items(&lists, 2);
    gui_synclist_select_item(&lists, 0);
    gui_synclist_draw(&lists);
    while (answer == ANSWER_NONE)
    {
        int action;
        if (list_do_action(CONTEXT_LIST|ALLOW_SOFTLOCK, HZ / 2, &lists, &action))
            continue;
        if (action == ACTION_STD_OK || action == ACTION_STD_CONTEXT)
            answer = gui_synclist_get_sel_pos(&lists) == 0 ? ANSWER_SYNC : ANSWER_CHARGE;
        else if (action == ACTION_STD_CANCEL || action == ACTION_STD_MENU)
            answer = ANSWER_CHARGE;
        else if (action != ACTION_NONE
                 && default_event_handler(action) == SYS_USB_CONNECTED)
            answer = ANSWER_USB;
        else if (usb_charge_host() != seq)
            break;
    }
    action_wait_for_release();
    pop_current_activity();
    /* the screen after it, the main menu, drawn whole anyway */
    menu_set_wide_later(was_wide);
    FOR_NB_SCREENS(i)
        viewportmanager_theme_undo(i, false);
    return answer;
}

/* After Sync: "Do not disconnect." at once, as the iPod shows itself to the
   computer again with its disk (usb_offer_disk()), until that session begins
   (default_event_handler()), 10 s pass or the cable comes out */
static void charge_wait_for_disk(void)
{
    struct usb_screen_vps_t vps[NB_SCREENS];
    FOR_NB_SCREENS(i)
    {
        screens[i].set_viewport(NULL);
        screens[i].scroll_stop();
        usb_screen_fix_viewports(&screens[i], &vps[i]);
    }
    usb_screens_draw(vps);
    usb_offer_disk();
    const long end = current_tick + 10 * HZ;
    while (usb_inserted() && TIME_BEFORE(current_tick, end))
    {
        const long button = button_get_w_tmo(HZ / 2);
        if (button == SYS_USB_CONNECTED)
        {
            default_event_handler(button);
            break;
        }
        if (IS_SYSEVENT(button))
            default_event_handler(button);
    }
    FOR_NB_SCREENS(i)
        viewportmanager_theme_undo(i, false);
}

bool usb_charge_screen_due(void)
{
    const unsigned int seq = usb_charge_host();
    /* none, or shown, or up now; not during the boot's steps nor Updating
       Library's, whose loops pass events on: the main menu's loop shows it
       as they end */
    return seq && seq != charge_shown && !charge_up && root_menu_playlist_ready();
}

long usb_charge_screen(void)
{
    const unsigned int seq = usb_charge_host();
    if (!usb_charge_screen_due())
        return 0;
    charge_shown = seq;
    charge_up = true;
    int answer = usb_charge_host_asks() ? charge_question(seq) : ANSWER_CHARGE;
    if (answer == ANSWER_SYNC)
        charge_wait_for_disk();
    else if (answer == ANSWER_CHARGE && usb_charge_host() == seq)
        charge_screen_run(LANG_USB_NOT_SYNCING);
    charge_up = false;
    return SYS_USB_CONNECTED;
}

bool usb_charge_after_session_open(bool *was_up)
{
    *was_up = charge_up;
    if (!ipod_usb_handed_back)
        return false;
    ipod_usb_handed_back = false;
    /* the cable still in: the disk was given back, the host never had it
       again. A new connection's screen, the cable out and in meanwhile,
       waits for this one to end */
    if (!usb_inserted())
        return false;
    charge_up = true;
    charge_screen_open(-1);
    return true;
}

void usb_charge_after_session(bool wait, bool was_up)
{
    /* the cable pulled meanwhile, as during a long Updating Library: on at
       once to the screen next, never the charging screen again for the
       instant before the loop would see the cable gone */
    if (wait && usb_inserted())
    {
        /* drawn again: Updating Library may have come over it */
        ipod_usb_prepare();
        charge_draw(&charge_parent[SCREEN_MAIN]);
        charge_screen_loop();
    }
    charge_screen_close();
    /* as before this session's screen: one within it, as a session come
       during its loop, restores its own, never the outer one's */
    charge_up = was_up;
}
#endif /* HAVE_USB_ASK */
