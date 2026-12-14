/***************************************************************************
 *             __________               __   ___.
 *   Open      \______   \ ____   ____ |  | _\_ |__   _______  ___
 *   Source     |       _//  _ \_/ ___\|  |/ /| __ \ /  _ \  \/  /
 *   Jukebox    |    |   (  <_> )  \___|    < | \_\ (  <_> > <  <
 *   Firmware   |____|_  /\____/ \___  >__|_ \|___  /\____/__/\_ \
 *                     \/            \/     \/    \/            \/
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
#include "config.h"
#include <stdio.h>
#include <string.h>
#include "string-extra.h"
#include "system.h"
#include "kernel.h"
#include "action.h"
#include "audio.h"
#include "backlight.h"
#include "lcd.h"
#include "misc.h"
#include "playback.h"
#include "splash.h"
#include "status.h"
#include "lang.h"
#include "screens.h"
#include "settings.h"
#include "sound.h"
#include "timefuncs.h"
#include "viewport.h"
#include "gui/skin_engine/skin_engine.h"
#include "gui/skin_engine/cover_palette.h"
#include "album_header.h"
#include "night_mode.h"
#include "gui/lyrics.h"
#include "gui/list.h"

/* What the mode has changed, and so what it has the old value of */
#define NIGHT_CHANGED_DARK   0x01
#define NIGHT_CHANGED_WHEEL  0x02
#define NIGHT_CHANGED_DIM    0x04
#define NIGHT_CHANGED_LIMIT  0x08

/* How often the clock is looked at */
#define POLL_TIME (5 * HZ)
/* Off for this long, what the mode was left at no longer says anything */
#define LONG_OFF_MINUTES (12 * 60)
/* And how closely that is kept */
#define SEEN_STEP_MINUTES 60

static bool theme_changed;
/* Loading the settings calls their callbacks as well: night_mode_boot() sorts it all
   out afterwards */
static bool settings_loaded;

static void theme_set_names(bool dark)
{
    ui_theme_to_settings(dark);
}

/* Music goes on: only the images change, and each has the size it had */
void ui_theme_switch(void);
static void theme_apply(void)
{
    /* skins loaded since that aren't the theme's, as a file picked in the
       browser: theirs may be other fonts and covers' sizes */
    if (!ui_theme_in_settings())
    {
        ui_theme_switch();
        return;
    }
    /* whatever the screen shows is drawn anew when it's done */
    splash(0, ID2P(LANG_THEME_APPLYING));
    /* skins that need more memory than they had: the audio buffer gives way,
       and the track starts again where it was, playing or paused */
    cover_palette_theme_changed();
    theme_set_names(global_settings.dark_theme);
    screens[SCREEN_MAIN].set_foreground(global_settings.fg_color);
    screens[SCREEN_MAIN].set_background(global_settings.bg_color);
    skin_reload_while_playing();
    theme_changed = true;
}

void night_mode_colours_changed(void)
{
    theme_changed = true;
}

bool night_mode_theme_changed(void)
{
    const bool changed = theme_changed;
    theme_changed = false;
    return changed;
}

/* Puts what the mode asks for in the settings, and keeps what they were */
static void night_settings_on(void)
{
    struct user_settings *const s = &global_settings;

    s->night_changed = 0;
    if (s->night_dark && !s->dark_theme)
    {
        s->night_changed |= NIGHT_CHANGED_DARK;
        s->dark_theme = true;
    }
    if (s->night_silent)
    {
        s->night_changed |= NIGHT_CHANGED_WHEEL;
        s->night_old_keyclick = s->keyclick;
        s->keyclick = 0;
#ifdef HAVE_HARDWARE_CLICK
        s->night_old_keyclick_hw = s->keyclick_hardware;
        s->keyclick_hardware = false;
#endif
    }
#ifdef HAVE_BACKLIGHT_BRIGHTNESS
    if (s->night_dim)
    {
        s->night_changed |= NIGHT_CHANGED_DIM;
        s->night_old_brightness = s->brightness;
        s->brightness = s->night_brightness;
    }
#endif
    if (s->night_limit)
    {
        s->night_changed |= NIGHT_CHANGED_LIMIT;
        s->night_old_limit = s->volume_limit;
        s->night_old_limit_step = s->volume_limit_step;
        s->night_old_volume = global_status.volume;
        /* the step kept is no longer its volume, if this one is lower: the
           limit is at the night's step meanwhile (volume_limit_step()) */
        s->volume_limit = MIN(s->volume_limit, s->night_volume);
    }
}

/* Puts back what it has changed. The volume goes back too, if the mode brought it down,
   but for at the end of the schedule while music plays: someone may be asleep to it. */
static void night_settings_off(bool by_schedule)
{
    struct user_settings *const s = &global_settings;

    if (s->night_changed & NIGHT_CHANGED_DARK)
        s->dark_theme = false;
    if (s->night_changed & NIGHT_CHANGED_WHEEL)
    {
        s->keyclick = s->night_old_keyclick;
#ifdef HAVE_HARDWARE_CLICK
        s->keyclick_hardware = s->night_old_keyclick_hw;
#endif
    }
#ifdef HAVE_BACKLIGHT_BRIGHTNESS
    if (s->night_changed & NIGHT_CHANGED_DIM)
        s->brightness = s->night_old_brightness;
#endif
    if (s->night_changed & NIGHT_CHANGED_LIMIT)
    {
        const int limit = s->volume_limit;
        s->volume_limit = s->night_old_limit;
        s->volume_limit_step = s->night_old_limit_step;
        if (global_status.volume == limit && s->night_old_volume > limit
            && !(by_schedule && (audio_status() & AUDIO_STATUS_PLAY)))
            global_status.volume = MIN(s->night_old_volume, s->volume_limit);
    }
    s->night_changed = 0;
}

#ifdef HAVE_LCD_TINT
/* Night Shift's green and blue, /256, from 10 to 100 %, red as it is. The
   percent runs evenly in mired from 6500 K at 0 % to 2500 K at 100 %: a
   blackbody's colour there (CIE 1964 10-degree observer, sRGB, gamma 2.2)
   over 6500 K's. A blackbody's values looked red rather than orange on the
   iPod Video's panel, so each is set again by the rule chosen there by eye
   at about 3000 K: green to the power 0.73, blue to 1.07, of its share. One
   table for both iPods */
static const unsigned char night_shift_gains[NIGHT_SHIFT_MAX / NIGHT_SHIFT_STEP][2] =
{
    { 247, 227 }, /*  10 %, 5600 K */
    { 239, 201 }, /*  20 %, 4900 K */
    { 231, 178 }, /*  30 %, 4400 K */
    { 224, 157 }, /*  40 %, 4000 K */
    { 217, 138 }, /*  50 %, 3600 K */
    { 210, 121 }, /*  60 %, 3300 K */
    { 203, 106 }, /*  70 %, 3100 K */
    { 197,  92 }, /*  80 %, 2900 K */
    { 191,  80 }, /*  90 %, 2700 K */
    { 185,  68 }, /* 100 %, 2500 K */
};

/* The screen at this strength in percent, at once if now: the framebuffer's
   picture sent again, as the display took the last one at the old tint.
   Otherwise from the next update on, which goes out whole (lcd_set_tint()) */
static void night_shift_set(int percent, bool now)
{
    const unsigned int old = lcd_tint;
    const int step = percent / NIGHT_SHIFT_STEP;
    if (step > 0 && step <= (int)ARRAYLEN(night_shift_gains))
        lcd_set_tint(night_shift_gains[step - 1][0], night_shift_gains[step - 1][1]);
    else
        lcd_set_tint(256, 256);
    if (now && lcd_tint != old)
        lcd_update();
}

/* The strength in effect: Night Mode's own while the mode is on and it isn't
   Off, Settings > Display's otherwise */
static int night_shift_in_effect(int night_percent, int display_percent)
{
    return global_settings.night_mode && night_percent != NIGHT_SHIFT_OFF
           ? night_percent : display_percent;
}

/* as the settings say */
static void night_shift_apply(bool now)
{
    night_shift_set(night_shift_in_effect(global_settings.night_night_shift,
                                          global_settings.night_shift), now);
}
#else
#define night_shift_apply(now) do { } while (0)
#endif

/* Whether the theme on the screen is the dark one, while a change of it the
   schedule made waits for a screen it can change on (theme_can_change_here):
   -1 for none waiting */
static int theme_shown_dark = -1;

static void apply_theme(void)
{
    theme_shown_dark = -1;
    theme_apply();
}

/* What they now say, on the screen and in the sound: the theme at once only
   if theme_now, the rest at once always */
static void night_apply_settings(bool old_dark, int old_volume, bool theme_now)
{
#ifdef HAVE_BACKLIGHT_BRIGHTNESS
    backlight_set_brightness(global_settings.brightness);
#endif
    /* only if the sound changes: it brings up the volume on Now Playing */
    if (global_status.volume != old_volume
        || global_status.volume > global_settings.volume_limit)
        setvol();
    if (global_settings.dark_theme != old_dark)
    {
        if (theme_now)
            apply_theme();
        else if (theme_shown_dark < 0)
            theme_shown_dark = old_dark;
    }
    /* everywhere, a plugin's screen too, from its next update on; at once
       where the theme would change */
    night_shift_apply(theme_now);
    settings_save();
}

static void night_set(bool on, bool by_schedule, bool theme_now)
{
    const bool old_dark = global_settings.dark_theme;
    const int old_volume = global_status.volume;

    global_settings.night_mode = on;
    night_settings_off(by_schedule);
    if (on)
        night_settings_on();
    night_apply_settings(old_dark, old_volume, theme_now);
}

#if CONFIG_RTC
static bool in_schedule(const struct tm *tm)
{
    const int now = tm->tm_hour * 60 + tm->tm_min;
    const int start = global_settings.night_start, end = global_settings.night_end;

    if (start <= end)
        return start <= now && now < end;
    /* over midnight */
    return now >= start || now < end;
}

/* The minute it is, from some time ago */
static int minutes_now(const struct tm *tm)
{
    struct tm copy = *tm;
    return (int)(mktime(&copy) / 60);
}
#endif

void night_mode_boot(void)
{
    struct user_settings *const s = &global_settings;

    /* one saved in dB of its own is the step of the volume bar nearest it */
    s->night_volume = volume_step_nearest(s->night_volume);
    /* the top, Off, isn't in its list: 0 dB on the Video's and Photo's
       scales, but +12 on the Classic's, where 0 dB is the 60% default */
    if (s->night_volume == volume_steps[0])
        s->night_volume = volume_steps[1];

#if CONFIG_RTC
    /* over midnight or not, and whether it has gone by while it was off */
    struct tm *tm = get_time();
    if (s->night_schedule && valid_time(tm))
    {
        const bool in = in_schedule(tm);
        const int now = minutes_now(tm);
        if (in != s->night_was_in || now - s->night_seen >= LONG_OFF_MINUTES
            || now < s->night_seen)
            s->night_mode = in;
        s->night_was_in = in;
        s->night_seen = now;
    }
#endif
    /* the settings are applied after this, so only they are changed */
    if (s->night_mode && !s->night_changed)
        night_settings_on();
    else if (!s->night_mode && s->night_changed)
        night_settings_off(true);
    ui_theme_set_colour(s->theme_colour, s->tinted_background);
    ui_theme_set_accent(s->classic_colour);
    /* a reset or a loaded file may have changed the theme without
       ui_theme_switch(): an album's cover was read at the old one's size */
    album_header_forget_cover();
    theme_set_names(s->dark_theme);
    /* drawn whole after this, at boot or with the settings */
    night_shift_apply(false);
    settings_loaded = true;
}

/* Only on the screens that draw again on ACTION_REDRAW, and at their top level: the
   skins are read into the plugin buffer, which a plugin, the playlist viewer, a list
   of bookmarks and a list being written all use, and the UI's stack is small. A change
   of schedule can wait for them to be left. */
static bool theme_can_change_here(int context)
{
    const enum current_activity activity = get_current_activity();

    switch (context)
    {
        case CONTEXT_WPS:
            return activity == ACTIVITY_WPS && !status_get_ffmode();
        case CONTEXT_TREE:
            return activity == ACTIVITY_DATABASEBROWSER
                || activity == ACTIVITY_FILEBROWSER;
        case CONTEXT_MAINMENU:
            return activity == ACTIVITY_MAINMENU || activity == ACTIVITY_SETTINGS;
        default:
            return false;
    }
}

/* The schedule goes by on every screen: in a plugin, Cover Flow's say, all the
   night went by without the volume limit or the dimming. Only the theme waits
   for a screen it can change on. */
bool night_mode_poll(int context)
{
#if CONFIG_RTC
    static long next_poll;

    if (!global_settings.night_schedule || TIME_BEFORE(current_tick, next_poll))
        return false;
    next_poll = current_tick + POLL_TIME;
    const bool theme_here = theme_can_change_here(context & ~ALLOW_SOFTLOCK);
    if (theme_here && theme_shown_dark >= 0)
    {
        /* changed and changed back meanwhile, it isn't read again */
        const bool changed = global_settings.dark_theme != theme_shown_dark;
        theme_shown_dark = -1;
        if (changed)
        {
            apply_theme();
            return true;
        }
    }

    struct tm *tm = get_time();
    if (!valid_time(tm))
        return false;
    const bool in = in_schedule(tm);
    /* not at every minute: it's a setting, and would make every save write the file */
    const int now = minutes_now(tm);
    if (now - global_settings.night_seen >= SEEN_STEP_MINUTES
        || now < global_settings.night_seen)
        global_settings.night_seen = now;
    if (in == global_settings.night_was_in)
        return false;
    global_settings.night_was_in = in;
    if (in == global_settings.night_mode)
    {
        settings_save();
        return false;
    }
    night_set(in, true, theme_here);
    return theme_here;
#else
    (void)context;
    return false;
#endif
}

void night_mode_settings_loading(void)
{
    settings_loaded = false;
}

void dark_theme_changed(bool dark)
{
    (void)dark;
    if (settings_loaded)
        apply_theme();
}

/* Another theme, or skins that aren't the table's: other fonts, skins and
   sizes of covers, their memory taken with the music stopped, which then
   goes on from where it was, playing or paused */
void ui_theme_switch(void)
{
    splash(0, ID2P(LANG_THEME_APPLYING));
    audio_reload_begin();
    cover_palette_theme_changed();
    /* the old theme's go before the new one's come, for their places */
    list_unload_fonts();
    /* an album's cover was read at the old theme's size */
    album_header_forget_cover();
    theme_set_names(global_settings.dark_theme);
    screens[SCREEN_MAIN].set_foreground(global_settings.fg_color);
    screens[SCREEN_MAIN].set_background(global_settings.bg_color);
    /* the list's font and the covers' buffers, then the skins and their fonts */
    settings_apply(true);
    settings_apply_skins();
    lyrics_forget();
    theme_changed = true;
    audio_reload_end();
}

void ui_theme_changed(int theme)
{
    (void)theme;
    if (settings_loaded)
        ui_theme_switch();
}

void theme_colour_changed(int colour)
{
    if (!settings_loaded)
        return;
    /* Now Playing's text in a cover's colour was made for the old ground */
    cover_palette_theme_changed();
    ui_theme_set_colour(colour, global_settings.tinted_background);
}

void tinted_background_changed(bool tinted)
{
    if (!settings_loaded)
        return;
    cover_palette_theme_changed();
    ui_theme_set_colour(global_settings.theme_colour, tinted);
}

void classic_colour_changed(int colour)
{
    if (!settings_loaded)
        return;
    ui_theme_set_accent(colour);
}

void dieter_colour_changed(int colour)
{
    (void)colour;
    if (!settings_loaded)
        return;
    ui_theme_signal_changed();
}

void night_mode_changed(bool on)
{
    if (settings_loaded)
        night_set(on, false, true);
}

void dark_theme_toggle(void)
{
    global_settings.dark_theme = !global_settings.dark_theme;
    apply_theme();
    settings_save();
}

void night_mode_toggle(void)
{
    night_set(!global_settings.night_mode, false, true);
}

/* What it does has changed while it's on: from what there was before it, again. A change
   made meanwhile to what it had already changed lasts until then, and no longer. */
void night_settings_chosen(void)
{
    if (global_settings.night_mode)
        night_set(true, false, true);
#ifdef HAVE_BACKLIGHT_BRIGHTNESS
    else
        backlight_set_brightness(global_settings.brightness); /* as it was tried out */
#endif
}

void night_action_changed(bool on)
{
    (void)on;
    if (settings_loaded)
        night_settings_chosen();
}

void night_brightness_changed(int value)
{
#ifdef HAVE_BACKLIGHT_BRIGHTNESS
    if (settings_loaded)
        backlight_set_brightness(value);
#else
    (void)value;
#endif
}

#ifdef HAVE_LCD_TINT
/* Display's, from its list, as the cursor passes each value: seen at once
   and put back by Menu, except while Night Mode's own strength is in effect,
   which the screen keeps rather than flash */
void night_shift_changed(int value)
{
    if (settings_loaded)
        night_shift_set(night_shift_in_effect(global_settings.night_night_shift,
                                              value), true);
}

/* Night Mode's, from its list as well: seen at once while the mode is on,
   Off as Display's strength; while it's off, the screen stays as it is, as
   with Dim Screen. Tried out with the mode off, it would flash on and off */
void night_night_shift_changed(int value)
{
    if (settings_loaded)
        night_shift_set(night_shift_in_effect(value, global_settings.night_shift),
                        true);
}
#endif

/* Turned on, or its times changed, it goes by the time it is now */
void night_schedule_changed(bool on)
{
#if CONFIG_RTC
    struct tm *tm = get_time();
    if (settings_loaded && on && valid_time(tm))
    {
        const bool in = in_schedule(tm);
        global_settings.night_was_in = in;
        global_settings.night_seen = minutes_now(tm);
        if (in != global_settings.night_mode)
            night_set(in, false, true);
    }
#else
    (void)on;
#endif
}

int night_choice;

const char *night_choice_hint(int choice)
{
    return choice == NIGHT_CHOICE_AUTOMATIC ? str(LANG_HINT_NIGHT_AUTOMATIC) : NULL;
}

#if CONFIG_RTC
const char *night_hours_hint(void)
{
    static char hint[192];
    char start[16], end[16];
    if (!global_settings.night_schedule)
        return NULL;
    night_time_format(start, sizeof(start), global_settings.night_start, NULL);
    night_time_format(end, sizeof(end), global_settings.night_end, NULL);
    snprintf(hint, sizeof(hint), str(LANG_HINT_NIGHT_HOURS), start, end);
    return hint;
}
#endif

int night_mode_choice(void)
{
#if CONFIG_RTC
    if (global_settings.night_schedule)
        return NIGHT_CHOICE_AUTOMATIC;
#endif
    return global_settings.night_mode ? NIGHT_CHOICE_ON : NIGHT_CHOICE_OFF;
}

/* Automatic goes by the time it is now. On and Off stop the schedule, which
   would otherwise turn the mode the other way at its next hour */
void night_mode_choose(int choice)
{
    if (choice == night_mode_choice())
        return;
#if CONFIG_RTC
    global_settings.night_schedule = choice == NIGHT_CHOICE_AUTOMATIC;
    if (global_settings.night_schedule)
    {
        night_schedule_changed(true);
        settings_save();
        return;
    }
#endif
    const bool on = choice == NIGHT_CHOICE_ON;
    if (on != global_settings.night_mode)
        night_set(on, false, true);
    else
        settings_save();
}

const char *night_time_format(char *buffer, size_t buffer_size, int value,
                              const char *unit)
{
    (void)unit;
    const int hour = value / 60, minute = value % 60;
    if (global_settings.timeformat)
        snprintf(buffer, buffer_size, "%d:%02d %s", hour % 12 ? hour % 12 : 12, minute,
                 hour < 12 ? "AM" : "PM");
    else
        snprintf(buffer, buffer_size, "%02d:%02d", hour, minute);
    return buffer;
}
