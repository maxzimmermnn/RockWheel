/***************************************************************************
 *             __________               __   ___.
 *   Open      \______   \ ____   ____ |  | _\_ |__   _______  ___
 *   Source     |       _//  _ \_/ ___\|  |/ /| __ \ /  _ \  \/  /
 *   Jukebox    |    |   (  <_> )  \___|    < | \_\ (  <_> > <  <
 *   Firmware   |____|_  /\____/ \___  >__|_ \|___  /\____/__/\_ \
 *                     \/            \/     \/    \/            \/
 *
 * Copyright (C) 2002 by Daniel Stenberg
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
#include <stdlib.h>
#include <ctype.h>
#include <stdio.h>
#include <stdarg.h>
#include <errno.h>
#include "string-extra.h"
#include "config.h"
#include "misc.h"
#include "system.h"
#include "lcd.h"
#include "language.h" /* is_lang_rtl() */
#include "iap-usb.h"
#include "usb_iap2.h"
#include "rbpaths.h"

#ifdef HAVE_DIRCACHE
#include "dircache.h"
#endif
#include "file.h"
#ifndef __PCTOOL__
#include "pathfuncs.h"
#include "lang.h"
#include "dir.h"
#ifdef HAVE_REMOTE_LCD
#include "lcd-remote.h"
#endif
#include "action.h"
#include "timefuncs.h"
#include "screens.h"
#include "usb_screen.h"
#include "talk.h"
#include "audio.h"
#include "settings.h"
#include "storage.h"
#include "ata_idle_notify.h"
#include "kernel.h"
#include "power.h"
#include "powermgmt.h"
#include "backlight.h"
#include "font.h"
#include "splash.h"
#include "metadata.h"
#include "tagcache.h"
#ifdef HAVE_TAGCACHE
#include "plugin.h"
#include "root_menu.h"
#endif
#include "sound.h"
#include "playlist.h"
#include "yesno.h"
#include "viewport.h"
#include "list.h"
#include "fixedpoint.h"
#include "open_plugin.h"
#include "drive_info.h"
#include "health_log.h"
#include "acclog.h"
#include "free_space.h"
#include "disk_use.h"
#include "statusbar-skinned.h"
#include "gui/classic_power.h"

#include "debug.h"

#if CONFIG_TUNER
#include "radio.h"
#endif

#ifdef IPOD_ACCESSORY_PROTOCOL
#include "iap.h"
#endif

#if (CONFIG_STORAGE & STORAGE_MMC)
#include "ata_mmc.h"
#endif
#include "tree.h"
#include "eeprom_settings.h"
#if defined(HAVE_RECORDING) && !defined(__PCTOOL__)
#include "recording.h"
#endif
#if !defined(__PCTOOL__)
#include "bmp.h"
#include "icons.h"
#include "lyrics.h"
#include "gui/skin_engine/menu_cover.h"
#endif /* !__PCTOOL__ */
#include "bookmark.h"
#include "wps.h"
#include "playback.h"
#include "voice_thread.h"
#include "scrobbler.h"
#include "codec_cop.h"

#ifdef BOOTFILE
#if !defined(USB_NONE) && !defined(USB_HANDLED_BY_OF) \
        || defined(HAVE_HOTSWAP_STORAGE_AS_MAIN)
#include "rolo.h"
#endif
#endif
#include "hang.h"

#ifndef PLUGIN
#include "core_alloc.h" /*core_load_bmp()*/
#endif

#ifdef HAVE_HARDWARE_CLICK
#include "piezo.h"
#endif

/* units used with output_dyn_value */
const unsigned char * const byte_units[] =
{
    ID2P(LANG_BYTE),
    ID2P(LANG_KIBIBYTE),
    ID2P(LANG_MEBIBYTE),
    ID2P(LANG_GIBIBYTE)
};

const unsigned char * const * const kibyte_units = &byte_units[1];

/* units used with format_time_auto, option_select.c->option_get_valuestring(),
   read with unit_string(): those a language may write in its own letters are
   the menu language's phrases. No setting shows per sec, MB or kb/s (only
   spoken, talk.c); % is the same in every language, and the peak meter's
   units/10ms is in none of RockWheel's menus */
static const unsigned char * const unit_strings_core[] =
{
    [UNIT_INT] = "",    [UNIT_MS]  = ID2P(LANG_UNIT_MS),
    [UNIT_SEC] = ID2P(LANG_UNIT_SEC), [UNIT_MIN] = ID2P(LANG_UNIT_MIN),
    [UNIT_HOUR]= ID2P(LANG_UNIT_HOUR), [UNIT_KHZ] = ID2P(LANG_UNIT_KHZ),
    [UNIT_DB]  = ID2P(LANG_UNIT_DB),  [UNIT_PERCENT] = "%",
    [UNIT_MAH] = ID2P(LANG_UNIT_MAH), [UNIT_PIXEL] = ID2P(LANG_UNIT_PX),
    [UNIT_PER_SEC] = "per sec",
    [UNIT_HERTZ] = ID2P(LANG_UNIT_HZ),
    [UNIT_MB]  = "MB",  [UNIT_KBIT]  = "kb/s",
    [UNIT_PM_TICK] = "units/10ms",
};

const char *unit_string(int unit)
{
    if ((unsigned)unit >= ARRAYLEN(unit_strings_core))
        return NULL;
    return P2STR(unit_strings_core[unit]);
}

/* Format a large-range value for output, using the appropriate unit so that
 * the displayed value is in the range 1 <= display < 1000 (1024 for "binary"
 * units) if possible, and 3 significant digits are shown. If a buffer is
 * given, the result is snprintf()'d into that buffer, otherwise the result is
 * voiced.*/
char *output_dyn_value(char *buf,
                       int buf_size,
                       int64_t value,
                       const unsigned char * const *units,
                       unsigned int unit_count,
                       bool binary_scale)
{
    unsigned int scale = binary_scale ? 1024 : 1000;
    unsigned int fraction = 0;
    unsigned int unit_no = 0;
    uint64_t value_abs = (value < 0) ? -value : value;
    char tbuf[5];
    int value2;

    while (value_abs >= scale && unit_no < (unit_count - 1))
    {
        fraction = value_abs % scale;
        value_abs /= scale;
        unit_no++;
    }

    value2 = (value < 0) ? -value_abs : value_abs; /* preserve sign */
    fraction = (fraction * 1000 / scale) / 10;

    if (value_abs >= 100 || fraction >= 100 || !unit_no)
        tbuf[0] = '\0';
    else if (value_abs >= 10)
        snprintf(tbuf, sizeof(tbuf), "%01u", fraction / 10);
    else
        snprintf(tbuf, sizeof(tbuf), "%02u", fraction);

    if (buf)
    {
        if (*tbuf)
            snprintf(buf, buf_size, "%d%s%s%s", value2, str(LANG_POINT),
                     tbuf, P2STR(units[unit_no]));
        else
            snprintf(buf, buf_size, "%d%s", value2, P2STR(units[unit_no]));
    }
    else
    {
        talk_fractional(tbuf, value2, P2ID(units[unit_no]));
    }
    return buf;
}

bool track_protected_splash(const char *path)
{
    const unsigned int format = probe_file_format(path);
    if (format != AFMT_MP4_ALAC && format != AFMT_MP4_AAC
        && format != AFMT_MP4_AAC_HE)
        return false;
    const int fd = open(path, O_RDONLY);
    if (fd < 0)
        return false;
    const bool locked = mp4_protected(fd);
    close(fd);
    if (locked)
        splash(HZ * 3, ID2P(LANG_TRACK_PROTECTED));
    return locked;
}

/* Ask the user if they really want to erase the current dynamic playlist
 * returns true if the playlist should be replaced */
bool warn_on_pl_erase(void)
{
    if (global_status.resume_index != -1 &&
        global_settings.warnon_erase_dynplaylist &&
        !global_settings.party_mode &&
        playlist_modified(NULL))
    {
        static const char *lines[] =
            {ID2P(LANG_WARN_ERASEDYNPLAYLIST_PROMPT)};
        static const struct text_message message={lines, 1};

        if (gui_syncyesno_run(&message, NULL, NULL) == YESNO_YES)
            return true;
        else
        {
            splash(HZ, ID2P(LANG_CANCEL));
            return false;
        }
    }
    else
        return true;
}

bool show_search_progress(bool init, int display_count, int current, int total)
{
    static long last_tick, talked_tick;

    /* Don't show splashes for 1/2 second after starting search */
    if (init)
    {
        last_tick = current_tick + HZ/2;
        talked_tick = 0;
        return true;
    }

    /* Update progress every 1/10 of a second */
    if (TIME_AFTER(current_tick, last_tick + HZ/10))
    {
        if (total != current)
            /* (voiced) */
            splash_progress(current, total, str(LANG_PLAYLIST_SEARCH_MSG),
                            display_count, str(LANG_OFF_ABORT));
        else
        {
            if (global_settings.talk_menu &&
                TIME_AFTER(current_tick, talked_tick + (HZ * 5)))
            {
                talked_tick = current_tick;
                talk_number(display_count, false);
                talk_id(LANG_PLAYLIST_SEARCH_MSG, true);
            }
            /* (voiced above) */
            splashf(0, str(LANG_PLAYLIST_SEARCH_MSG),
                    display_count, str(LANG_OFF_ABORT));
        }

        if (action_userabort(TIMEOUT_NOBLOCK))
            return false;
        last_tick = current_tick;
        yield();
    }

    return true;
}

/* Performance optimized version of the read_line() (see below) function. */
int fast_readline(int fd, char *buf, int buf_size, void *parameters,
                  int (*callback)(int n, char *buf, void *parameters))
{
    char *p, *next;
    int rc, pos = 0;
    int count = 0;

    while ( 1 )
    {
        next = NULL;

        rc = read(fd, &buf[pos], buf_size - pos - 1);
        if (rc >= 0)
            buf[pos+rc] = '\0';

        if ( (p = strchr(buf, '\n')) != NULL)
        {
            *p = '\0';
            next = ++p;
        }

        if ( (p = strchr(buf, '\r')) != NULL)
        {
            *p = '\0';
            if (!next)
                next = ++p;
        }

        rc = callback(count, buf, parameters);
        if (rc < 0)
            return rc;

        count++;
        if (next)
        {
            pos = buf_size - ((intptr_t)next - (intptr_t)buf) - 1;
            memmove(buf, next, pos);
        }
        else
            break ;
    }

    return 0;
}

#endif /* !defined(__PCTOOL__) */

/* parse a line from a configuration file. the line format is:

   name: value

   Any whitespace before setting name or value (after ':') is ignored.
   A # as first non-whitespace character discards the whole line.
   Function sets pointers to null-terminated setting name and value.
   Returns false if no valid config entry was found.
*/

bool settings_parseline(char* line, char** name, char** value)
{
    char* ptr;

    line = skip_whitespace(line);

    if ( *line == '#' )
        return false;

    ptr = strchr(line, ':');
    if ( !ptr )
        return false;

    *name = line;
    *ptr = '\0'; /* terminate previous */
    ptr++;
    ptr = skip_whitespace(ptr);
    *value = ptr;

    /* strip whitespace from the right side of value */
    ptr += strlen(ptr);
    ptr--;
    while ((ptr > (*value) - 1) && isspace(*ptr))
    {
        *ptr = '\0';
        ptr--;
    }

    return true;
}

#ifndef __PCTOOL__

static void system_flush(void)
{
    scrobbler_flush();
    playlist_shutdown();
    tree_flush();
    open_plugin_cache_flush();
    drive_info_flush();
#ifdef HAVE_CODEC_COP
    codec_cop_note_counts();
#endif
    health_flush();
    acclog_flush();
    call_storage_idle_notifys(true); /*doesnt work on usb and shutdown from ata thread */
}

static void system_restore(void)
{
    tree_restore();
    /* the files may have changed: an .lrc copied for the track playing was
       taken for none, as it was looked for before USB */
    lyrics_forget();
}

/* The screen a USB session returned to, while the work after it runs
   under the charging screen after an eject, the cable still in: that screen
   pushes its own activity, but the work is the one below's */
static bool work_under_set;
static enum current_activity work_under;

enum current_activity usb_work_activity(void)
{
    return work_under_set ? work_under : get_current_activity();
}

#ifdef HAVE_TAGCACHE
/* Updating Library after USB, for a screen that keeps what it has in the
   plugins' buffer, which the update writes over: a plugin, the playlist
   viewer's changes not saved yet, bookmarks, a folder chosen. It comes back
   to the menu first, as a plugin does. */
static bool library_update_waits(void)
{
    if (plugin_is_running())
        return true;
    switch (usb_work_activity())
    {
        case ACTIVITY_MAINMENU:
        case ACTIVITY_WPS:
        case ACTIVITY_FILEBROWSER:
        case ACTIVITY_DATABASEBROWSER:
        case ACTIVITY_PLAYLISTBROWSER:
            return false;
        default:
            return true;
    }
}
#endif

/* the database's pass over the files after the disk was away: after an
   import or check of its own, which come first */
static void system_restore_database(void)
{
#ifdef HAVE_TAGCACHE
    tagcache_start_scan();
#endif
}

/* USB sessions begun: one within the work after another has its own */
static unsigned int usb_sessions;
/* The work after a USB session, owed from the session's end until the screen
   it returned to has drawn itself again and reads its events: SYS_USB_AFTER
   has it done then, the screen with its text up meanwhile. A screen that
   drops the event (button_clear_queue()) leaves it to the main menu's loop
   (usb_after_session_work()), or to the next session's end. */
static bool usb_after_owed;
static unsigned int usb_after_clears; /* button_queue_clears() at its post */

/* The work: true if the screen should be drawn again, the library's screen
   having come over it or changed what the library lists */
static bool usb_after_work(void)
{
    bool redraw = false;
    /* held as the screen it returns to is, whatever USB's screen it runs
       under: every aside lifted, as for the charging screen after an eject
       or a session within Ask Every Time's, and put back after */
    const int aside = backlight_keep_on_aside_lift();
#ifdef HAVE_TAGCACHE
    /* After a sync, the new songs before anything else, as after a boot:
       from within a plugin's screen only once that has closed, as plugins
       do after USB: it took the plugins' buffer from under the plugin
       itself. Once the dircache is built again, as at boot: before it,
       every folder and file was looked up on the disk. The free space is
       counted first, as the room of the library's files goes by it. The
       library isn't checked again after a USB session answered during the
       count: that session's own pass checks it, or leaves it to the main
       menu. */
    library_take_no_room(); /* of before the computer had the disk */
    if (library_update_waits())
        library_update_after_usb();
    else if (!library_free_recount())
        redraw = library_check_after_usb();
#endif
#ifdef ITUNESDB_HAVE_ART
    /* by the library as the check left it */
    menu_cover_resume_look();
#endif
    system_restore_database();
    backlight_keep_on_aside_put(aside);
    return redraw;
}

/* The work owed, the light first, the screen being drawn: true if it should
   be drawn again, as after the library's screen, or another session */
static bool usb_after_run(void)
{
    if (!usb_after_owed)
        return false;
    usb_after_owed = false;
    FOR_NB_SCREENS(i)
        screens[i].backlight_on();
    const unsigned int sessions = usb_sessions;
    const bool redraw = usb_after_work();
    return redraw || usb_sessions != sessions;
}

void usb_after_session_work(void)
{
    /* not while the event waits: the menu is drawn first */
    if (button_queue_clears() != usb_after_clears)
        usb_after_run();
}

/* SYS_USB_AFTER ahead of the events come since the session ended, as keys
   pressed then: the work's own waits (library_playlists_go_on()) read and
   drop them, as when it ran as the session ended */
static void usb_after_post(void)
{
    long events[QUEUE_LENGTH];
    intptr_t data[QUEUE_LENGTH];
    int n = 0;
    while (n < QUEUE_LENGTH && !button_queue_empty())
    {
        events[n] = button_get(false);
        data[n++] = button_get_data();
    }
    button_queue_post(SYS_USB_AFTER, 0);
    for (int i = 0; i < n; i++)
        button_queue_post(events[i], data[i]);
    usb_after_clears = button_queue_clears();
}

static bool clean_shutdown(enum shutdown_type sd_type,
                           void (*callback)(void *), void *parameter)
{
    long msg_id = -1;

    /* a power-off while the Sleep Timer runs, without its message: quietly,
       a refusal's splash too. talk_disable() counts: a refusal undoes it,
       else the voice would stay off until a reboot */
    const bool quiet = !global_settings.show_shutdown_message
                       && get_sleep_timer_active();
    if (quiet)
        talk_disable(true);

    root_menu_power_off();
    status_save(true);

#if CONFIG_CHARGING && !defined(HAVE_POWEROFF_WHILE_CHARGING)
    if(!charger_inserted())
#endif
    {
        bool batt_safe = battery_level_safe();
#if defined(HAVE_RECORDING)
        int audio_stat = audio_status();
#endif

        FOR_NB_SCREENS(i)
            viewportmanager_theme_enable(i, true, NULL);
        clear_screen_buffer(false);
        FOR_NB_SCREENS(i)
        {
            screens[i].update();
            screens[i].scroll_stop();
        }

        if (batt_safe)
        {
            int level;
#ifdef HAVE_TAGCACHE
            if (!tagcache_prepare_shutdown())
            {
                cancel_shutdown();
                splash(HZ, ID2P(LANG_TAGCACHE_BUSY));
                FOR_NB_SCREENS(i)
                    viewportmanager_theme_undo(i, false);
                if (quiet)
                    talk_disable(false);
                return false;
            }
#endif
            level = battery_level();
            if (level > 10 || level < 0)
            {
                if (global_settings.show_shutdown_message)
                    splash(0, str(LANG_SHUTTINGDOWN));
            }
            else
            {
                msg_id = LANG_WARNING_BATTERY_LOW;
                splashf(0, "%s %s", str(LANG_WARNING_BATTERY_LOW),
                                    str(LANG_SHUTTINGDOWN));
            }
        }
        else
        {
            msg_id = LANG_WARNING_BATTERY_EMPTY;
#ifdef HAVE_RW_USB_SCREENS
            /* Classic's: the iPod classic's Connect to Power, its words
               spoken too */
            if (classic_power_empty_screen())
                msg_id = LANG_CONNECT_TO_POWER;
            else
#endif
            splashf(0, "%s %s", str(LANG_WARNING_BATTERY_EMPTY),
                                str(LANG_SHUTTINGDOWN));
        }

#ifdef HAVE_DISK_STORAGE
        if (batt_safe) /* do not save on critical battery */
#endif
        {
#if defined(HAVE_RECORDING)
            if (audio_stat & AUDIO_STATUS_RECORD)
            {
                rec_command(RECORDING_CMD_STOP);
                /* wait for stop to complete */
                while (audio_status() & AUDIO_STATUS_RECORD)
                    sleep(1);
            }
#endif
            bookmark_autobookmark(false);

            /* audio_stop_recording == audio_stop for HWCODEC */
            audio_stop();

            if (callback != NULL)
                callback(parameter);

#if defined(HAVE_RECORDING)
            audio_close_recording();
#endif

#ifdef IPOD_ACCESSORY_PROTOCOL
            /* the settings saved above are only written by system_flush() */
            iap_prepare_shutdown(true);
#endif
            system_flush();
#ifdef HAVE_EEPROM_SETTINGS
            if (firmware_settings.initialized)
            {
                firmware_settings.disk_clean = true;
                firmware_settings.bl_version = 0;
                eeprom_settings_store();
            }
#endif
        }
#ifdef HAVE_DISK_STORAGE
        else
        {
#ifdef IPOD_ACCESSORY_PROTOCOL
            /* the settings saved above may still be written */
            iap_prepare_shutdown(false);
#endif
#ifdef HAVE_DIRCACHE
            dircache_disable();
#endif
        }
#endif

        if(global_settings.talk_menu)
        {
            bool enqueue = false;
            if(msg_id != -1)
            {
                talk_id(msg_id, enqueue);
                enqueue = true;
            }
            talk_id(LANG_SHUTTINGDOWN, enqueue);
            voice_wait();
        }

        shutdown_hw(sd_type);
    }
#if CONFIG_CHARGING && !defined(HAVE_POWEROFF_WHILE_CHARGING)
    else
    {
        /* on a charger nothing was shut down: the shutdown sys_poweroff()
           or sys_reboot() armed is called off, or power_thread_step() would
           cut the power 20 s later with only status_save() done, in USB
           mode too; the backlight is unlocked with it. A charger can come
           between a caller's own check and this one, as during a held Play's
           power-off. */
        cancel_shutdown();
        if (quiet)
            talk_disable(false);
    }
#endif
    return false;
}

bool list_stop_handler(void)
{
    bool ret = false;

#if CONFIG_TUNER
    radio_stop();
#endif

    /* Stop the music if it is playing */
    if(audio_status())
    {
        if (!global_settings.party_mode)
        {
            bookmark_autobookmark(true);
            audio_stop();
            ret = true;  /* bookmarking can make a refresh necessary */
        }
    }
#if CONFIG_CHARGING
#ifndef HAVE_POWEROFF_WHILE_CHARGING
    {
        static long last_off = 0;

        if (TIME_BEFORE(current_tick, last_off + HZ/2))
        {
            if (charger_inserted())
            {
                charging_splash();
                ret = true;  /* screen is dirty, caller needs to refresh */
            }
        }
        last_off = current_tick;
    }
#endif
#endif /* CONFIG_CHARGING */
    return ret;
}

#if CONFIG_CHARGING
static bool waiting_to_resume_play = false;
static bool paused_on_unplugged = false;
static long play_resume_tick;

static void car_adapter_mode_processing(bool inserted)
{
    if (global_settings.car_adapter_mode)
    {
        if(inserted)
        {
            /*
             * Just got plugged in, delay & resume if we were playing
             */
            if ((audio_status() & AUDIO_STATUS_PAUSE) && paused_on_unplugged)
            {
                /* delay resume a bit while the engine is cranking */
                play_resume_tick = current_tick + HZ*global_settings.car_adapter_mode_delay;
                waiting_to_resume_play = true;
            }
        }
        else
        {
            /*
             * Just got unplugged, pause if playing
             */
            if ((audio_status() & AUDIO_STATUS_PLAY) &&
                !(audio_status() & AUDIO_STATUS_PAUSE))
            {
                pause_action(true);
                paused_on_unplugged = true;
            }
            else if (!waiting_to_resume_play)
                paused_on_unplugged = false;
            waiting_to_resume_play = false;
        }
    }
}

static void car_adapter_tick(void)
{
    if (waiting_to_resume_play)
    {
        if ((audio_status() & AUDIO_STATUS_PLAY) &&
                !(audio_status() & AUDIO_STATUS_PAUSE))
                waiting_to_resume_play = false;
        if (TIME_AFTER(current_tick, play_resume_tick))
        {
            if (audio_status() & AUDIO_STATUS_PAUSE)
            {
                queue_broadcast(SYS_CAR_ADAPTER_RESUME, 0);
            }
            waiting_to_resume_play = false;
        }
    }
}

void car_adapter_mode_init(void)
{
    tick_add_task(car_adapter_tick);
}
#endif

#ifdef HAVE_HEADPHONE_DETECTION
static void hp_unplug_change(bool inserted)
{
    static bool headphone_caused_pause = true;

    if (global_settings.unplug_mode)
    {
        int audio_stat = audio_status();
        if (inserted)
        {
            backlight_on();
            if ((audio_stat & AUDIO_STATUS_PLAY) &&
                    headphone_caused_pause &&
                    global_settings.unplug_mode > 1 )
            {
                unpause_action(true);
            }
            headphone_caused_pause = false;
        } else {
            if ((audio_stat & AUDIO_STATUS_PLAY) &&
                    !(audio_stat & AUDIO_STATUS_PAUSE))
            {
                headphone_caused_pause = true;
                pause_action(false);
            }
        }
    }

#ifdef HAVE_SPEAKER
    /* update speaker status */
    audio_enable_speaker(global_settings.speaker_mode);
#endif
}
#endif /*HAVE_HEADPHONE_DETECTION*/

#ifdef HAVE_LINEOUT_DETECTION
static void lo_unplug_change(bool inserted)
{
#ifdef HAVE_LINEOUT_POWEROFF
    lineout_set(inserted);
#else
#ifdef AUDIOHW_HAVE_LINEOUT
    audiohw_set_lineout_volume(0,0); /*hp vol re-set by this function as well*/
#endif
    static bool lineout_caused_pause = true;

    if (global_settings.unplug_mode)
    {
        int audio_stat = audio_status();
        if (inserted)
        {
            backlight_on();
            if ((audio_stat & AUDIO_STATUS_PLAY) &&
                    lineout_caused_pause &&
                    global_settings.unplug_mode > 1 )
                unpause_action(true);
            lineout_caused_pause = false;
        } else {
            if ((audio_stat & AUDIO_STATUS_PLAY) &&
                    !(audio_stat & AUDIO_STATUS_PAUSE))
            {
                lineout_caused_pause = true;
                pause_action(false);
            }
        }
    }
#endif /*HAVE_LINEOUT_POWEROFF*/
}
#endif /*HAVE_LINEOUT_DETECTION*/

long default_event_handler_ex(long event, void (*callback)(void *), void *parameter)
{
#if CONFIG_PLATFORM & (PLATFORM_ANDROID)
    static bool resume = false;
#endif

    switch(event)
    {
        case SYS_BATTERY_UPDATE:
            if(global_settings.talk_battery_level)
            {
                talk_ids(true, VOICE_PAUSE, VOICE_PAUSE,
                         LANG_BATTERY_TIME,
                         TALK_ID(battery_level(), UNIT_PERCENT),
                         VOICE_PAUSE);
                talk_force_enqueue_next();
            }
            break;
        case SYS_USB_CONNECTED:
        {
            intptr_t seqnum = button_get_data();
            usb_sessions++;
            /* the other threads wait on USB, and the flush takes what it
               takes: no hang catcher until the USB screen ends, D2's count
               begun again then, as the calibration's "usb" phase was */
            hang_hold(HANG_HOLD_USB, true);
            if (callback != NULL)
                callback(parameter);
            health_note_free();
            free_space_usb_connected();
            disk_use_usb_connected();
            system_flush();
#ifdef BOOTFILE
#if !defined(USB_NONE) && !defined(USB_HANDLED_BY_OF)
            check_bootfile(false); /* gets initial size */
#endif
#endif
            /* USB's screen, and the charging screen's wait after an eject,
               go by the light's timeout: a hold of the boot's or Updating
               Library's set aside meanwhile (backlight_keep_on()), and back
               for the work after it (usb_after_work()) and the screen it
               returns to */
            backlight_keep_on_aside(true);
            gui_usb_screen_run(false, seqnum);
            hang_hold(HANG_HOLD_USB, false);
#ifdef BOOTFILE
#if !defined(USB_NONE) && !defined(USB_HANDLED_BY_OF)
            check_bootfile(true);
#endif
#endif
            system_restore();
            /* the computer may have left FSInfo's count of free clusters off */
            free_space_usb_ended();
            /* and may have added or removed songs and photos */
            disk_use_usb_ended();
#ifdef ITUNESDB_HAVE_ART
            /* the song to resume, or its cover, may be another after USB: as
               the screen next is drawn, and again after the library's check */
            menu_cover_resume_look();
#endif
            /* The screen next first, whole, then the work after USB, behind
               it: the theme without its list showed for the work's seconds */
#ifdef HAVE_USB_ASK
            /* the disk given back after an eject, the cable still in: the
               charging screen, as a stock 5G's, and the work under it, for
               the screen the session returned to, below the charging
               screen (usb_work_activity()): Updating Library comes over it
               when due. A session within it has its own screen and work */
            const enum current_activity under = usb_work_activity();
            bool charge_was_up;
            if (usb_charge_after_session_open(&charge_was_up))
            {
                const bool was_set = work_under_set;
                const enum current_activity was_under = work_under;
                work_under = under;
                work_under_set = true;
                usb_after_owed = false;
                const unsigned int sessions = usb_sessions;
                usb_after_work();
                usb_charge_after_session(usb_sessions == sessions,
                                         charge_was_up);
                backlight_keep_on_aside(false);
                work_under = was_under;
                work_under_set = was_set;
                return SYS_USB_CONNECTED;
            }
#endif
            backlight_keep_on_aside(false);
            /* the screen the session returned to, drawn by its caller as
               after any session, then the work as it reads SYS_USB_AFTER */
            usb_after_owed = true;
            usb_after_post();
            return SYS_USB_CONNECTED;
        }
        case SYS_USB_AFTER:
            if (!usb_after_run())
                return SYS_USB_AFTER;
            /* as for SYS_USB_CHARGE_HOST: the caller's cleanup (a plugin's,
               exit_on_usb()), then SYS_USB_CONNECTED, so that it draws its
               screen again or leaves */
            if (callback != NULL)
                callback(parameter);
            return SYS_USB_CONNECTED;
#ifdef HAVE_USB_ASK
        /* a computer has the iPod in charge-only: Ask Every Time's question
           or the charging screen, unless it waits for the main menu. As for
           SYS_USB_CONNECTED, the caller's cleanup comes first (a plugin's,
           exit_on_usb()), and once it has, SYS_USB_CONNECTED, so that the
           caller leaves */
        case SYS_USB_CHARGE_HOST:
            if (!usb_charge_screen_due())
                return 0;
            if (callback != NULL)
                callback(parameter);
            usb_charge_screen();
            return SYS_USB_CONNECTED;
#endif

#ifdef HAVE_IDLE_SLEEP
        case SYS_SLEEP_FLUSH:
        {
            /* asleep (powermgmt.c): what a power-off writes, written now, so
               that a reset in the sleep loses none of it. The place paused at,
               which only a track's end or a stop note otherwise; the play log;
               Last.fm's lines, as system_flush() does first (nothing when none
               wait); the drive's and the health log's lines; and the disk's
               idle work: the database's counts, the settings, the place. Not
               on a battery too low to write safely, as the power-off doesn't. */
            if (!battery_level_safe())
                return 0;
            if (audio_status() == (AUDIO_STATUS_PLAY | AUDIO_STATUS_PAUSE))
            {
                struct mp3entry *id3 = audio_current_track();
                if (id3)
                    playlist_update_resume_info(id3);
            }
            status_save(true);
            add_playbacklog(NULL);
            scrobbler_flush();
            drive_info_flush();
#ifdef HAVE_CODEC_COP
            codec_cop_note_counts();
#endif
            health_flush();
            call_storage_idle_notifys(true);
            return 0;
        }
#endif
        case SYS_POWEROFF:
        case SYS_REBOOT:
        {
            enum shutdown_type sd_type;
            if (event == SYS_POWEROFF)
                sd_type = SHUTDOWN_POWER_OFF;
            else
                sd_type = SHUTDOWN_REBOOT;

            if (!clean_shutdown(sd_type, callback, parameter))
                return event;
        }
            break;
#if CONFIG_CHARGING
        case SYS_CHARGER_CONNECTED:
            car_adapter_mode_processing(true);
            return SYS_CHARGER_CONNECTED;

        case SYS_CHARGER_DISCONNECTED:
            car_adapter_mode_processing(false);
            reset_runtime();
            return SYS_CHARGER_DISCONNECTED;

        case SYS_CAR_ADAPTER_RESUME:
            unpause_action(true);
            return SYS_CAR_ADAPTER_RESUME;
#endif
#ifdef IPOD_ACCESSORY_PROTOCOL
        case SYS_IAP_LOAD_PLAYLIST:
            iap_load_playlist_ui();
            return SYS_IAP_LOAD_PLAYLIST;
#endif
#ifdef USB_ENABLE_IAP
        /* a car or dock over USB asked for the music: resumed here, as the
           list to resume is the UI's to load */
        case SYS_IAP_USB_RESUME:
            iap_usb_resume_ui();
            return SYS_IAP_USB_RESUME;
#endif
#ifdef HAVE_USB_IAP2
        /* a car's session over: iPhone Mode's memory given back, if it was
           switched off during it */
        case SYS_IAP2_FREE:
            iap2_session_ended();
            return SYS_IAP2_FREE;
#endif
#ifdef HAVE_HOTSWAP_STORAGE_AS_MAIN
        case SYS_FS_CHANGED:
        {
            /* simple sanity: assume rockbox is on the first hotswappable
             * driver, abort out if that one isn't inserted */
            int i;
            for (i = 0; i < NUM_DRIVES; i++)
            {
                if (storage_removable(i) && !storage_present(i))
                    return SYS_FS_CHANGED;
            }
            system_flush();
            check_bootfile(true); /* state gotten in main.c:init() */
            system_restore();
            system_restore_database();
        }
            return SYS_FS_CHANGED;
#endif
#ifdef HAVE_HEADPHONE_DETECTION
        case SYS_PHONE_PLUGGED:
            hp_unplug_change(true);
            return SYS_PHONE_PLUGGED;

        case SYS_PHONE_UNPLUGGED:
            hp_unplug_change(false);
            return SYS_PHONE_UNPLUGGED;
#endif
#ifdef HAVE_LINEOUT_DETECTION
        case SYS_LINEOUT_PLUGGED:
            lo_unplug_change(true);
            return SYS_LINEOUT_PLUGGED;

        case SYS_LINEOUT_UNPLUGGED:
            lo_unplug_change(false);
            return SYS_LINEOUT_UNPLUGGED;
#endif
#if CONFIG_PLATFORM & (PLATFORM_ANDROID)
        /* stop playback if we receive a call */
        case SYS_CALL_INCOMING:
            resume = audio_status() == AUDIO_STATUS_PLAY;
            list_stop_handler();
            return SYS_CALL_INCOMING;
        /* resume playback if needed */
        case SYS_CALL_HUNG_UP:
            if (resume && playlist_resume() != -1)
            {
                playlist_start(global_status.resume_index,
                               global_status.resume_elapsed,
                               global_status.resume_offset);
            }
            resume = false;
            return SYS_CALL_HUNG_UP;
#endif
#if (CONFIG_PLATFORM & PLATFORM_HOSTED) && defined(PLATFORM_HAS_VOLUME_CHANGE)
        case SYS_VOLUME_CHANGED:
        {
            static bool firstvolume = true;
            /* kludge: since this events go to the button_queue,
             * event data is available in the last button data */
            int volume = button_get_data();
            DEBUGF("SYS_VOLUME_CHANGED: %d\n", volume);
            if (global_status.volume != volume) {
                global_status.volume = volume;
                if (firstvolume) {
                    setvol();
                    firstvolume = false;
                }
            }
            return 0;
        }
#endif
#ifdef HAVE_MULTIMEDIA_KEYS
        /* multimedia keys on keyboards, headsets */
        case BUTTON_MULTIMEDIA_PLAYPAUSE:
        {
            int status = audio_status();
            if (status & AUDIO_STATUS_PLAY)
            {
                if (status & AUDIO_STATUS_PAUSE)
                    unpause_action(true);
                else
                    pause_action(true);
            }
            else
                if (playlist_resume() != -1)
                {
                    playlist_start(global_status.resume_index,
                                   global_status.resume_elapsed,
                                   global_status.resume_offset);
                }
            return event;
        }
        case BUTTON_MULTIMEDIA_NEXT:
            audio_next();
            return event;
        case BUTTON_MULTIMEDIA_PREV:
            audio_prev();
            return event;
        case BUTTON_MULTIMEDIA_STOP:
            list_stop_handler();
            return event;
        /* two of the hundred steps, as before them */
        case BUTTON_MULTIMEDIA_VOLUME_UP:
        case BUTTON_MULTIMEDIA_VOLUME_UP|BUTTON_REPEAT:
            adjust_volume(2);
            return event;
        case BUTTON_MULTIMEDIA_VOLUME_DOWN:
        case BUTTON_MULTIMEDIA_VOLUME_DOWN|BUTTON_REPEAT:
            adjust_volume(-2);
            return event;
        case BUTTON_MULTIMEDIA_REW:
        case BUTTON_MULTIMEDIA_FFWD:
            /* not supported yet, needs to be done in the WPS */
            return 0;
#endif
    }
    return 0;
}

long default_event_handler(long event)
{
    return default_event_handler_ex(event, NULL, NULL);
}

#ifdef BOOTFILE
#if !defined(USB_NONE) && !defined(USB_HANDLED_BY_OF) || defined(HAVE_HOTSWAP_STORAGE_AS_MAIN)
/*
    memorize/compare details about the BOOTFILE
    we don't use dircache because it may not be up to date after
    USB disconnect (scanning in the background)
*/
void check_bootfile(bool do_rolo)
{
    static time_t mtime = 0;
    DIR* dir = NULL;
    struct dirent* entry = NULL;

    /* 1. open BOOTDIR and find the BOOTFILE dir entry */
    dir = opendir(BOOTDIR);

    if(!dir) return; /* do we want an error splash? */

    /* loop all files in BOOTDIR */
    while(0 != (entry = readdir(dir)))
    {
        if(!strcasecmp(entry->d_name, BOOTFILE))
        {
            struct dirinfo info = dir_get_info(dir, entry);
            /* found the bootfile */
            if(mtime && do_rolo)
            {
                if(info.mtime != mtime)
                {
                    /* Straight into the new firmware, with nothing to ask: its
                       Select was hard to press on the wheel without saying no. A
                       file that can't be started says so here and this goes on. */
                    audio_hard_stop();
                    rolo_load(BOOTDIR "/" BOOTFILE);
                }
            }
            mtime = info.mtime;
            break;
        }
    }
    closedir(dir);
}
#endif
#endif

/* set volume and save settings */
static int (*yielding_compare)(const void *, const void *);

static int compare_yielding(const void *a, const void *b)
{
    static long tick;
    if (current_tick != tick)
    {
        tick = current_tick;
        yield();
    }
    return yielding_compare(a, b);
}

void qsort_yielding(void *base, size_t count, size_t size,
                    int (*compare)(const void *, const void *))
{
    if (yielding_compare)
    {
        qsort(base, count, size, compare);
        return;
    }
    yielding_compare = compare;
    qsort(base, count, size, compare_yielding);
    yielding_compare = NULL;
}

void setvol(void)
{
    sound_set_volume(global_status.volume);
    iap_on_volume(global_status.volume);
    global_status.last_volume_change = current_tick;
    status_save(false);
}

#ifdef HAVE_PERCEPTUAL_VOLUME
/* the volume's step of the bar's (volume_get_step()) */
static int volume_step = -1, volume_step_count, volume_step_volume;
static int volume_of_step(int step, int count);
static int volume_top_step(int count);

static short norm_tab[MAX_NORM_VOLUME_STEPS+2];
static int norm_tab_num_steps;
static int norm_tab_size;

static void update_norm_tab(void)
{
    const int lim = global_settings.volume_adjust_norm_steps;
    if (lim == norm_tab_num_steps)
        return;
    norm_tab_num_steps = lim;

    const int min = sound_min(SOUND_VOLUME);
    const int max = sound_max(SOUND_VOLUME);
    const int step = sound_steps(SOUND_VOLUME);

    /* Ensure the table contains the minimum volume */
    norm_tab[0] = min;
    norm_tab_size = 1;

    for (int i = 1; i < lim - 1; ++i)
    {
        int vol = from_normalized_volume(i, min, max, lim);
        int rem = vol % step;

        vol -= rem;
        if (abs(rem) > step/2)
            vol += rem < 0 ? -step : step;

        /* Add volume step, ignoring any duplicate entries that may
         * occur due to rounding */
        if (vol != norm_tab[norm_tab_size-1])
            norm_tab[norm_tab_size++] = vol;
    }

    /* Ensure the table contains the maximum volume */
    if (norm_tab[norm_tab_size-1] != max)
        norm_tab[norm_tab_size++] = max;
}

void set_normalized_volume(int vol)
{
    update_norm_tab();

    if (vol < 0)
        vol = 0;
    if (vol >= norm_tab_size)
        vol = norm_tab_size - 1;

    global_status.volume = norm_tab[vol];
}

int get_normalized_volume(void)
{
    update_norm_tab();

    int a = 0, b = norm_tab_size - 1;
    while (a != b)
    {
        int i = (a + b + 1) / 2;
        if (global_status.volume < norm_tab[i])
            b = i - 1;
        else
            a = i;
    }

    return a;
}
#else
void set_normalized_volume(int vol)
{
    global_status.volume = vol * sound_steps(SOUND_VOLUME);
}

int get_normalized_volume(void)
{
    return global_status.volume / sound_steps(SOUND_VOLUME);
}
#endif

void adjust_volume(int steps)
{
#ifdef HAVE_PERCEPTUAL_VOLUME
    adjust_volume_ex(steps, global_settings.volume_adjust_mode);
#else
    adjust_volume_ex(steps, VOLUME_ADJUST_DIRECT);
#endif
}

void adjust_volume_ex(int steps, enum volume_adjust_mode mode)
{
    switch (mode)
    {
    case VOLUME_ADJUST_PERCEPTUAL:
#ifdef HAVE_PERCEPTUAL_VOLUME
    {
        /* a step of the bar each, up to the limit's step at most */
        int count;
        int step = volume_get_step(&count) + steps;
        step = MAX(0, MIN(step, volume_top_step(count)));
        while (step > 0 && volume_of_step(step, count) > global_settings.volume_limit)
            step--;
        global_status.volume = volume_of_step(step, count);
        volume_step = step;
        volume_step_count = count;
        volume_step_volume = global_status.volume;
        break;
    }
#endif
    case VOLUME_ADJUST_DIRECT:
    default:
        global_status.volume += steps * sound_steps(SOUND_VOLUME);
        break;
    }

    setvol();
}

char* strrsplt(char* str, int c)
{
    char* s = strrchr(str, c);

    if (s != NULL)
    {
        *s++ = '\0';
    }
    else
    {
        s = str;
    }

    return s;
}

/*
 * removes the extension of filename (if it doesn't start with a .)
 * puts the result in buffer
 */
char *strip_extension(char* buffer, int buffer_size, const char *filename)
{
    if (!buffer || !filename || buffer_size <= 0)
    {
        return NULL;
    }

    off_t dotpos = (strrchr(filename, '.') - filename) + 1;

    /* no match on filename beginning with '.' or beyond buffer_size */
    if(dotpos > 1 && dotpos < buffer_size)
        buffer_size = dotpos;
    strmemccpy(buffer, filename, buffer_size);

    return buffer;
}

/* Play a standard sound */
void system_sound_play(enum system_sound sound)
{
    static const struct beep_params
    {
        int *setting;
        unsigned short frequency;
        unsigned short duration;
        unsigned short amplitude;
    } beep_params[] =
    {
        [SOUND_KEYCLICK] =
        { &global_settings.keyclick,
          4000, KEYCLICK_DURATION, 2500 },
        [SOUND_TRACK_SKIP] =
        { &global_settings.beep,
          2000, 100, 2500 },
        [SOUND_TRACK_NO_MORE] =
        { &global_settings.beep,
          1000, 100, 1500 },
        [SOUND_LIST_EDGE_BEEP_NOWRAP] =
        { &global_settings.keyclick,
          1000, 40, 1500 },
        [SOUND_LIST_EDGE_BEEP_WRAP] =
        { &global_settings.keyclick,
          2000, 20, 1500 },

    };

    const struct beep_params *params = &beep_params[sound];

    if (*params->setting)
    {
        beep_play(params->frequency, params->duration,
                  params->amplitude * *params->setting);
    }
}

static keyclick_callback keyclick_current_callback = NULL;
static void* keyclick_data = NULL;
void keyclick_set_callback(keyclick_callback cb, void* data)
{
    keyclick_current_callback = cb;
    keyclick_data = data;
}

/* Produce keyclick based upon button and global settings */
void keyclick_click(bool rawbutton, int action)
{
    int button = action;
    static long last_button = BUTTON_NONE;
    bool do_beep = false;

    if (!rawbutton)
        get_action_statuscode(&button);

    /* Settings filters */
    if (
#ifdef HAVE_HARDWARE_CLICK
        (global_settings.keyclick || global_settings.keyclick_hardware)
#else
        global_settings.keyclick
#endif
        )
    {
        if (global_settings.keyclick_repeats || !(button & BUTTON_REPEAT))
        {
            /* Button filters */
            if (button != BUTTON_NONE && !(button & BUTTON_REL)
                && !(button & (SYS_EVENT|BUTTON_MULTIMEDIA)) )
            {
                do_beep = true;
            }
        }
        else if ((button & BUTTON_REPEAT) && (last_button == BUTTON_NONE))
        {
            do_beep = true;
        }
#ifdef HAVE_SCROLLWHEEL
        else if (button & (BUTTON_SCROLL_BACK | BUTTON_SCROLL_FWD))
        {
            do_beep  = true;
        }
#endif
    }
    if (button&BUTTON_REPEAT)
        last_button = button;
    else
        last_button = BUTTON_NONE;

    if (do_beep && keyclick_current_callback)
        do_beep = keyclick_current_callback(action, keyclick_data);
    keyclick_current_callback = NULL;

    if (do_beep)
    {
#ifdef HAVE_HARDWARE_CLICK
        if (global_settings.keyclick)
        {
            system_sound_play(SOUND_KEYCLICK);
        }
        if (global_settings.keyclick_hardware)
        {
#if !defined(SIMULATOR)
            piezo_button_beep(false, false);
#endif
        }
#else
        system_sound_play(SOUND_KEYCLICK);
#endif
    }
}

/* Return the ReplayGain mode adjusted by other relevant settings */
static int replaygain_setting_mode(int type)
{
    switch (type)
    {
    case REPLAYGAIN_SHUFFLE:
        type = global_settings.playlist_shuffle == SHUFFLE_SONGS ?
            REPLAYGAIN_TRACK : REPLAYGAIN_ALBUM;
    case REPLAYGAIN_ALBUM:
    case REPLAYGAIN_TRACK:
    case REPLAYGAIN_OFF:
    default:
        break;
    }

    return type;
}

/* Return the ReplayGain mode adjusted for display purposes */
int id3_get_replaygain_mode(const struct mp3entry *id3)
{
    if (!id3)
        return -1;

    int type = global_settings.replaygain_settings.type;
    type = replaygain_setting_mode(type);

    return (type != REPLAYGAIN_TRACK && id3->album_gain != 0) ?
        REPLAYGAIN_ALBUM : (id3->track_gain != 0 ? REPLAYGAIN_TRACK : -1);
}

void dsp_change_heard_now(void (*change)(void))
{
    struct mp3entry *id3 = audio_current_track();
    const bool playing = id3 && (audio_status() & AUDIO_STATUS_PLAY);
    if (playing)
        audio_pre_ff_rewind_wait();
    if (change)
        change();
    if (playing)
        audio_ff_rewind(id3->elapsed);
}

#ifdef HAVE_PITCHCONTROL
int *speech_speed_setting(int kind)
{
    return kind == 1 ? &global_settings.podcast_speed
         : kind == 2 ? &global_settings.audiobook_speed : NULL;
}

int speech_speed_count(int kind)
{
    return kind == 1 ? PODCAST_SPEEDS : kind == 2 ? AUDIOBOOK_SPEEDS : 0;
}

int speech_speed_percent(int kind, int value)
{
    const int count = speech_speed_count(kind);
    if (!count)
        return 100;
    return (kind == 1 ? 100 : 75) + 25 * MAX(0, MIN(value, count - 1));
}

const char *speech_speed_name(int percent, bool as_number)
{
    static const short names[] = {
        LANG_SPEED_075, LANG_SPEED_100, LANG_SPEED_125, LANG_SPEED_150,
        LANG_SPEED_175, LANG_SPEED_200,
    };
    if (percent == 100 && !as_number)
        return str(LANG_AUDIOBOOK_NORMAL);
    return str(names[MAX(0, MIN((percent - 75) / 25, (int)ARRAYLEN(names) - 1))]);
}

int music_pitch_percent(void)
{
    return MAX(MUSIC_PITCH_MIN, MIN(global_settings.music_pitch, MUSIC_PITCH_MAX));
}

const char *music_pitch_name(int percent, char *buf, size_t size)
{
    if (percent == 100)
        return str(LANG_AUDIOBOOK_NORMAL);
    snprintf(buf, size, "%d%%", percent);
    return buf;
}
#endif

/* Update DSP's replaygain from global settings */
void replaygain_update(void)
{
    struct replaygain_settings settings = global_settings.replaygain_settings;
    settings.type = replaygain_setting_mode(settings.type);
    dsp_replaygain_set_settings(&settings);
}

/* Sound Check's value, as its rows show it: Off, On or Albums */
int sound_check_lang(int type)
{
    return type == REPLAYGAIN_OFF ? LANG_OFF
         : type == REPLAYGAIN_SHUFFLE ? LANG_SOUND_CHECK_ALBUMS : LANG_ON;
}

void format_sound_value_ex(char *buf, size_t buf_sz, int snd, int val, bool skin_token)
{
    int numdec = sound_numdecimals(snd);
    const char *unit = sound_unit(snd);
    int physval = sound_val2phys(snd, val);

    unsigned int factor = ipow(10, numdec);
    if (factor == 0)
    {
        DEBUGF("DIVISION BY ZERO: format_sound_value s:%d v:%d", snd, val);
        factor = 1;
    }
    unsigned int av = abs(physval);
    unsigned int i = av / factor;
    unsigned int d = av - i*factor;

    snprintf(buf, buf_sz, "%s%u%.*s%.*u%s%s", physval < 0 ? "-" : &" "[skin_token],
             i, numdec, ".", numdec, d, &" "[skin_token], skin_token ? "" : unit);
}

int volume_step_nearest(int vol)
{
    int nearest = 0;
    for (int i = 1; i < VOLUME_STEPS; i++)
    {
        if (abs(volume_steps[i] - vol) < abs(volume_steps[nearest] - vol))
            nearest = i;
    }
    return volume_steps[nearest];
}

/* the table's percentage nearest vol, 100 for its top */
static int volume_table_percent(int vol)
{
    const int step = volume_step_nearest(vol);
    int i = 0;
    while (volume_steps[i] != step)
        i++;
    return 100 - 5 * i;
}

const char *format_volume_step(char *buf, size_t buf_sz, int vol)
{
    const int percent = volume_table_percent(vol);
    if (percent == 100)
        return str(LANG_OFF);
    snprintf(buf, buf_sz, "%d%%", percent);
    return buf;
}

int volume_limit_volume(int step)
{
    if (step >= VOLUME_LIMIT_NONE)
        return sound_max(SOUND_VOLUME);
    step = MAX(step, 1);
#ifdef HAVE_PERCEPTUAL_VOLUME
    return volume_of_step(step, VOLUME_LIMIT_NONE);
#else
    return volume_steps[MIN((100 - step + 2) / 5, VOLUME_STEPS - 1)];
#endif
}

int volume_limit_step(void)
{
    const int limit = global_settings.volume_limit;
    const int step = global_settings.volume_limit_step;
    /* checked against its volume: one set without it, as Night Mode lowers
       the limit, is that volume's */
    if (step > 0 && step < VOLUME_LIMIT_NONE && volume_limit_volume(step) == limit)
        return step;
    return limit >= sound_max(SOUND_VOLUME) ? VOLUME_LIMIT_NONE
                                             : volume_table_percent(limit);
}

void volume_limit_set(int step)
{
    step = MAX(1, MIN(step, VOLUME_LIMIT_NONE));
    global_settings.volume_limit_step = step;
    global_settings.volume_limit = volume_limit_volume(step);
}

const char *format_volume_limit_step(char *buf, size_t buf_sz, int step)
{
    if (step >= VOLUME_LIMIT_NONE)
        return str(LANG_OFF);
    snprintf(buf, buf_sz, "%d%%", step);
    return buf;
}

const char *format_volume_limit(char *buf, size_t buf_sz)
{
    return format_volume_limit_step(buf, buf_sz, volume_limit_step());
}

bool volume_at_limit(void)
{
    if (volume_limit_step() >= VOLUME_LIMIT_NONE)
        return false;
#ifdef HAVE_PERCEPTUAL_VOLUME
    /* by the step: the steps under it with the same volume aren't at it */
    if (global_settings.volume_adjust_mode == VOLUME_ADJUST_PERCEPTUAL)
    {
        int count;
        return volume_get_step(&count) >= volume_top_step(count);
    }
#endif
    return global_status.volume >= global_settings.volume_limit;
}

/* format a sound value as "-1.05 dB", or "1.05 dB": no space in front, as the
   iPod's rows put a value at their right; the balance by its side */
void format_sound_value(char *buf, size_t buf_sz, int snd, int val)
{
    const char *unit = sound_unit(snd);
    const char *space = strcmp(unit, "%") ? " " : "";
    if (snd == SOUND_BALANCE && val != 0)
    {
        snprintf(buf, buf_sz, "%s %d%s%s", str(val < 0 ? LANG_LEFT : LANG_RIGHT),
                 abs(val), space, unit);
        return;
    }
    format_sound_value_ex(buf, buf_sz, snd, val, true);
    const size_t len = strlen(buf);
    snprintf(buf + len, buf_sz - len, "%s%s", space, unit);
}

/* LANG_PLURAL_FORMS says which forms a language has: "one-other" like
   English (1 song, 21 songs), or "one-few-many" like Russian (1, 21 песня;
   3, 23 песни; 5, 11 песен) */
const char *plural_str(long n, int one, int few, int many)
{
    long n10 = n % 10, n100 = n % 100;
    if (!strcmp((const char *)str(LANG_PLURAL_FORMS), "one-few-many"))
    {
        if (n10 == 1 && n100 != 11)
            return (const char *)str(one);
        if (n10 >= 2 && n10 <= 4 && (n100 < 12 || n100 > 14))
            return (const char *)str(few);
        return (const char *)str(many);
    }
    return (const char *)str(n == 1 ? one : many);
}

void format_count_grouped(char *buf, size_t size, unsigned long n)
{
    char digits[24];
    const int len = snprintf(digits, sizeof(digits), "%lu", n);
    /* the language's 1234 and 12345: four digits ungrouped if the first is
       written so; the mark between "12" and "345" of the second, none for
       one of another shape */
    const char *form = (const char *)str(LANG_DIGIT_GROUP);
    const char *large = strrchr(form, ' ');
    large = large ? large + 1 : form;
    const size_t large_len = strlen(large);
    const char *group = large + 2;
    size_t group_len = 0;
    if (large_len >= 5 && !strncmp(large, "12", 2)
        && !strcmp(large + large_len - 3, "345"))
        group_len = large_len - 5;
    const int least = strncmp(form, "1234 ", 5) ? 4 : 5;
    size_t at = 0;
    for (int i = 0; i < len && at + 1 < size; i++)
    {
        if (i && group_len && len >= least && (len - i) % 3 == 0)
        {
            if (at + group_len + 1 >= size)
                break;
            memcpy(buf + at, group, group_len);
            at += group_len;
        }
        buf[at++] = digits[i];
    }
    if (size)
        buf[at] = '\0';
}

#endif /* !defined(__PCTOOL__) */

/* Read (up to) a line of text from fd into buffer and return number of bytes
 * read (which may be larger than the number of bytes stored in buffer). If
 * an error occurs, -1 is returned (and buffer contains whatever could be
 * read). A line is terminated by a LF char. Neither LF nor CR chars are
 * stored in buffer.
 */
int read_line(int fd, char* buffer, int buffer_size)
{
    if (!buffer || buffer_size-- <= 0)
    {
        errno = EINVAL;
        return -1;
    }

    unsigned char rdbuf[32];
    off_t rdbufend = 0;
    int rdbufidx = 0;
    int count = 0;
    int num_read = 0;

    while (count < buffer_size)
    {
        if (rdbufidx >= rdbufend)
        {
            rdbufidx = 0;
            rdbufend = read(fd, rdbuf, sizeof (rdbuf));

            if (rdbufend <= 0)
                break;

            num_read += rdbufend;
        }

        int c = rdbuf[rdbufidx++];

        if (c == '\n')
            break;

        if (c == '\r')
            continue;

        buffer[count++] = c;
    }

    rdbufidx -= rdbufend;

    if (rdbufidx < 0)
    {
        /* "put back" what wasn't read from the buffer */
        num_read += rdbufidx;
        rdbufend = lseek(fd, rdbufidx, SEEK_CUR);
    }

    buffer[count] = '\0';

    return rdbufend >= 0 ? num_read : -1;
}

char* skip_whitespace(char* const str)
{
    char *s = str;

    while (isspace(*s))
        s++;

    return s;
}

#if !defined(CHECKWPS) && !defined(DBTOOL)

int confirm_delete_yesno(const char *name, const char *title)
{
    const char *lines[] = { ID2P(LANG_REALLY_DELETE), name };
    const char *yes_lines[] = { ID2P(LANG_DELETING), name };
    const struct text_message message = { lines, 2 };
    const struct text_message yes_message = { yes_lines, 2 };
    return gui_syncyesno_run_w_title(title, &message, &yes_message, NULL);
}

/*  time_split_units()
    split time values depending on base unit
    unit_idx: UNIT_HOUR, UNIT_MIN, UNIT_SEC, UNIT_MS
    abs_value: absolute time value
    units_in: array of unsigned ints with UNIT_IDX_TIME_COUNT fields
*/
unsigned int time_split_units(int unit_idx, unsigned long abs_val,
                              unsigned long (*units_in)[UNIT_IDX_TIME_COUNT])
{
    unsigned int base_idx = UNIT_IDX_HR;
    unsigned long hours;
    unsigned long minutes  = 0;
    unsigned long seconds  = 0;
    unsigned long millisec = 0;

    switch (unit_idx & UNIT_IDX_MASK) /*Mask off upper bits*/
    {
            case UNIT_MS:
                base_idx = UNIT_IDX_MS;
                millisec = abs_val;
                abs_val  = abs_val  /  1000U;
                millisec = millisec - (1000U * abs_val);
                /* fallthrough and calculate the rest of the units */
            case UNIT_SEC:
                if (base_idx == UNIT_IDX_HR)
                    base_idx = UNIT_IDX_SEC;
                seconds  = abs_val;
                abs_val  = abs_val  / 60U;
                seconds  = seconds - (60U * abs_val);
                /* fallthrough and calculate the rest of the units */
            case UNIT_MIN:
                if (base_idx == UNIT_IDX_HR)
                    base_idx = UNIT_IDX_MIN;
                minutes  = abs_val;
                abs_val  = abs_val / 60U;
                minutes  = minutes -(60U * abs_val);
                /* fallthrough and calculate the rest of the units */
            case UNIT_HOUR:
            default:
                hours    = abs_val;
                break;
    }

    (*units_in)[UNIT_IDX_HR]  = hours;
    (*units_in)[UNIT_IDX_MIN] = minutes;
    (*units_in)[UNIT_IDX_SEC] = seconds;
    (*units_in)[UNIT_IDX_MS]  = millisec;

    return base_idx;
}

/* format_time_auto - return an auto ranged time string;
   buffer:  needs to be at least 25 characters for full range

   unit_idx: specifies lowest or base index of the value
   add | UNIT_LOCK_ to keep place holder of units that would normally be
   discarded.. For instance, UNIT_LOCK_HR would keep the hours place, ex: string
   00:10:10 (0 HRS 10 MINS 10 SECONDS) normally it would return as 10:10
   add | UNIT_TRIM_ZERO to supress leading zero on the largest unit

   value: should be passed in the same form as unit_idx

   supress_unit: may be set to true and in this case the
   hr, min, sec, ms identifiers will be left off the resulting string
*/

const char *format_time_auto(char *buffer, int buf_len, long value,
                                  int unit_idx, bool supress_unit)
{
    const char * const sign        = &"-"[value < 0 ? 0 : 1];
    bool               is_rtl      = lang_is_rtl();
    char               timebuf[25]; /* -2147483648:00:00.00\0 */
    int                len;
    unsigned char      base_idx, max_idx;

    unsigned long  units_in[UNIT_IDX_TIME_COUNT];
    unsigned char  fwidth[UNIT_IDX_TIME_COUNT] =
                   {
                        [UNIT_IDX_HR]  = 0, /* hr is variable length */
                        [UNIT_IDX_MIN] = 2,
                        [UNIT_IDX_SEC] = 2,
                        [UNIT_IDX_MS]  = 3,
                   }; /* {0,2,2,3}; Field Widths */
    /* in hh:mm:ss.mss: [HR] the length after the hours, ":59:59.999", for
       their width; from their end, [MIN] where the ms start and [SEC] where
       the seconds do. The fields' offsets are worked out from these */
    unsigned char  offsets[UNIT_IDX_TIME_COUNT] =
                   {
                        [UNIT_IDX_HR]  = 10,
                        [UNIT_IDX_MIN] = 7,
                        [UNIT_IDX_SEC] = 4,
                        [UNIT_IDX_MS]  = 0,
                   }; /* {10,7,4,0}; Offsets */
    static const uint16_t unitlock[UNIT_IDX_TIME_COUNT] =
                   {
                        [UNIT_IDX_HR]  = UNIT_LOCK_HR,
                        [UNIT_IDX_MIN] = UNIT_LOCK_MIN,
                        [UNIT_IDX_SEC] = UNIT_LOCK_SEC,
                        [UNIT_IDX_MS]  = 0,
                   }; /* unitlock */
    static const uint16_t units[UNIT_IDX_TIME_COUNT] =
                   {
                        [UNIT_IDX_HR]  = UNIT_HOUR,
                        [UNIT_IDX_MIN] = UNIT_MIN,
                        [UNIT_IDX_SEC] = UNIT_SEC,
                        [UNIT_IDX_MS]  = UNIT_MS,
                   }; /* units */

    base_idx = time_split_units(unit_idx, labs(value), &units_in);

    if (units_in[UNIT_IDX_HR] || (unit_idx & unitlock[UNIT_IDX_HR]))
        max_idx = UNIT_IDX_HR;
    else if (units_in[UNIT_IDX_MIN] || (unit_idx & unitlock[UNIT_IDX_MIN]))
        max_idx = UNIT_IDX_MIN;
    else if (units_in[UNIT_IDX_SEC] || (unit_idx & unitlock[UNIT_IDX_SEC]))
        max_idx = UNIT_IDX_SEC;
    else if (units_in[UNIT_IDX_MS])
        max_idx = UNIT_IDX_MS;
    else /* value is 0 */
        max_idx = base_idx;

    len = snprintf(timebuf, sizeof(timebuf),
                   "%02lu:%02lu:%02lu.%03lu",
                   units_in[UNIT_IDX_HR],
                   units_in[UNIT_IDX_MIN],
                   units_in[UNIT_IDX_SEC],
                   units_in[UNIT_IDX_MS]);

    fwidth[UNIT_IDX_HR]   = len - offsets[UNIT_IDX_HR];

    /* calculate offsets of the other fields based on length of previous */
    offsets[UNIT_IDX_MS]  = fwidth[UNIT_IDX_HR] + offsets[UNIT_IDX_MIN];
    offsets[UNIT_IDX_SEC] = fwidth[UNIT_IDX_HR] + offsets[UNIT_IDX_SEC];
    offsets[UNIT_IDX_MIN] = fwidth[UNIT_IDX_HR] + 1;
    offsets[UNIT_IDX_HR]  = 0;

    timebuf[offsets[base_idx] + fwidth[base_idx]] = '\0';

    /* trim leading zero on the max_idx */
    if ((unit_idx & UNIT_TRIM_ZERO) == UNIT_TRIM_ZERO &&
        timebuf[offsets[max_idx]] == '0' && fwidth[max_idx] > 1)
    {
        offsets[max_idx]++;
    }
    const char *digits = &timebuf[offsets[max_idx]];

    if (!is_rtl)
    {
        strlcpy(buffer, sign, buf_len);
        strlcat(buffer, digits, buf_len);

        if (!supress_unit)
        {
            strlcat(buffer, " ", buf_len);
            strlcat(buffer, unit_string(units[max_idx]), buf_len);
        }
    }
    else /*RTL Languages*/
    {
        /* the unit first: the lines lay a string's runs out left to right
           (bidi_l2v()), so it is drawn left of the number, where a reading
           from the right ends; the digits in their own order, as a number
           is drawn (the fields written the other way round read 1:00 as
           00:1). The sign after them, where it was */
        if (!supress_unit)
        {
            strmemccpy(buffer, unit_string(units[max_idx]), buf_len);
            strlcat(buffer, " ", buf_len);
            strlcat(buffer, digits, buf_len);
        }
        else
            strmemccpy(buffer, digits, buf_len);

        strlcat(buffer, sign, buf_len);
    }

    return buffer;
}

/* Format time into buf.
 *
 * buf      - buffer to format to.
 * buf_size - size of buffer.
 * t        - time to format, in milliseconds.
 */
void format_time(char* buf, int buf_size, long t)
{
    unsigned long units_in[UNIT_IDX_TIME_COUNT] = {0};
    time_split_units(UNIT_MS, labs(t), &units_in);
    int hashours = units_in[UNIT_IDX_HR] > 0;
    snprintf(buf, buf_size, "%.*s%.0lu%.*s%.*lu:%.2lu",
             t < 0, "-", units_in[UNIT_IDX_HR], hashours, ":",
             hashours+1, units_in[UNIT_IDX_MIN], units_in[UNIT_IDX_SEC]);
}

/* a month's name is its January's id plus the month less one */
_Static_assert(LANG_DATE_DECEMBER == LANG_DATE_JANUARY + 11
               && LANG_DATE_STANDALONE_DECEMBER == LANG_DATE_STANDALONE_JANUARY + 11,
               "the months' phrases aren't in a row");

/* The form's phrase with its fields filled: {d} the day, {M} the month's
   name, {y} the year, {m} the month in digits, {dd} and {mm} the day and the
   month in two. Other text, a brace that is none of them too, as it is. {M}
   is the name beside a day (LANG_DATE_JANUARY...), and in a month and its
   year the one without a day (LANG_DATE_STANDALONE_JANUARY...): languages
   with cases need both, Russian's "20 мая 2023 г." and "май 2023 г." */
size_t format_date_text(char *buf, size_t size, enum date_form form,
                        int year, int month, int day)
{
    static const short formats[] =
    {
        [DATE_DAY_MONTH] = LANG_DATE_FORMAT_DAY_MONTH,
        [DATE_DAY_MONTH_YEAR] = LANG_DATE_FORMAT_DAY_MONTH_YEAR,
        [DATE_MONTH_YEAR] = LANG_DATE_FORMAT_MONTH_YEAR,
    };
    const int names = form == DATE_MONTH_YEAR ? LANG_DATE_STANDALONE_JANUARY
                                              : LANG_DATE_JANUARY;
    const char *p = str(formats[form]);
    size_t len = 0;
    if (!size)
        return 0;
    while (*p)
    {
        char num[12];
        const char *s = p;
        size_t n = 1;
        const char *end = *p == '{' ? strchr(p + 1, '}') : NULL;
        /* {x} or {xx} */
        if (end && (end - p == 2 || (end - p == 3 && p[2] == p[1])))
        {
            const bool two = end - p == 3;
            s = num;
            switch (p[1])
            {
                case 'd':
                    snprintf(num, sizeof(num), two ? "%02d" : "%d", day);
                    break;
                case 'm':
                    snprintf(num, sizeof(num), two ? "%02d" : "%d", month);
                    break;
                case 'y':
                    if (two)
                        s = NULL;
                    else
                        snprintf(num, sizeof(num), "%d", year);
                    break;
                case 'M':
                    if (two)
                        s = NULL;
                    else if (month >= 1 && month <= 12)
                        s = str(names + month - 1);
                    else
                        s = "";
                    break;
                default:
                    s = NULL;
                    break;
            }
        }
        size_t step;
        if (s && s != p)
        {
            n = strlen(s);
            step = end - p + 1;
        }
        else
        {
            /* a character of the phrase's own */
            s = p;
            while (((unsigned char)p[n] & 0xc0) == 0x80)
                n++;
            step = n;
        }
        if (len + n >= size)
        {
            /* what fits of it, not part of a character */
            n = size - 1 - len;
            while (n > 0 && ((unsigned char)s[n] & 0xc0) == 0x80)
                n--;
            memcpy(buf + len, s, n);
            len += n;
            break;
        }
        memcpy(buf + len, s, n);
        len += n;
        p += step;
    }
    buf[len] = '\0';
    return len;
}

const char* format_sleeptimer(char* buffer, size_t buffer_size,
                              int value, const char* unit)
{
    (void) unit;
    int minutes, hours;

    if (value) {
        hours = value / 60;
        minutes = value - (hours * 60);
        snprintf(buffer, buffer_size, "%d:%02d", hours, minutes);
        return buffer;
    } else {
        return str(LANG_OFF);
    }
}

static int seconds_to_min(int secs)
{
    return (secs + 10) / 60;  /* round up for 50+ seconds */
}

char* string_sleeptimer(char *buffer, size_t buffer_len)
{
    int sec = get_sleep_timer();
    char timer_buf[10];

    snprintf(buffer, buffer_len, "%s (%s)",
             str(sec ? LANG_SLEEP_TIMER_CANCEL_CURRENT
                 : LANG_SLEEP_TIMER_START_CURRENT),
             format_sleeptimer(timer_buf, sizeof(timer_buf),
                sec ? seconds_to_min(sec)
                    : global_settings.sleeptimer_duration, NULL));
    return buffer;
}

/* If a sleep timer is running, cancel it, otherwise start one */
int toggle_sleeptimer(void)
{
    set_sleeptimer_duration(get_sleep_timer() ? 0
                    : global_settings.sleeptimer_duration);
    return 0;
}

void talk_sleeptimer(int custom_duration)
{
    int seconds = custom_duration < 0 ? get_sleep_timer() : custom_duration*60;
    long talk_ids[] = {
        custom_duration >= 0 ? LANG_SLEEP_TIMER :
        (seconds ? LANG_SLEEP_TIMER_CANCEL_CURRENT : LANG_SLEEP_TIMER_START_CURRENT),
        VOICE_PAUSE,
        custom_duration == 0 ? LANG_OFF :
        (seconds ? seconds_to_min(seconds)
            : global_settings.sleeptimer_duration) | UNIT_MIN << UNIT_SHIFT,
        TALK_FINAL_ID
    };
    talk_idarray(talk_ids, true);
}

#if CONFIG_RTC
void talk_timedate(void)
{
    struct tm *tm = get_time();
    if (!global_settings.talk_menu)
        return;
    talk_id(LANG_CURRENT_TIME, false);
    if (valid_time(tm))
    {
        talk_time(tm, true);
        talk_date(get_time(), true);
    }
    else
    {
        talk_id(LANG_UNKNOWN, true);
    }
}
#endif /* CONFIG_RTC */
#endif /* !defined(CHECKWPS) && !defined(DBTOOL)*/

/**
 * Splits str at each occurence of split_char and puts the substrings into vector,
 * but at most vector_lenght items. Empty substrings are ignored.
 *
 * Modifies str by replacing each split_char following a substring with nul
 *
 * Returns the number of substrings found, i.e. the number of valid strings
 * in vector
 */
int split_string(char *str, const char split_char, char *vector[], const int vector_length)
{
    int i;
    char sep[2] = {split_char, '\0'};
    char *e, *p = strtok_r(str, sep, &e);

    /* strtok takes care of leading & trailing splitters */
    for(i = 0; i < vector_length; i++)
    {
        vector[i] = p;
        if (!p)
            break;
        p = strtok_r(NULL, sep, &e);
    }

    return i;
}

/* returns match index from option list
 * returns -1 if option was not found
 * option list is array of char pointers with the final item set to null
 * ex - const char * const option[] = { "op_a", "op_b", "op_c", NULL}
 */
int string_option(const char *option, const char *const oplist[], bool ignore_case)
{
    const char *op;
    int (*cmp_fn)(const char*, const char*) = &strcasecmp;
    if (!ignore_case)
        cmp_fn = strcmp;
    for (int i=0; (op=oplist[i]) != NULL; i++)
    {
        if (cmp_fn(op, option) == 0)
            return i;
    }
    return -1;
}

/* Make sure part of path only contain chars valid for a FAT32 long name.
 * Double quotes are replaced with single quotes, other unsupported chars
 * are replaced with an underscore.
 *
 * path   - path to modify.
 * offset - where in path to start checking.
 * count  - number of chars to check.
 */
void fix_path_part(char* path, int offset, int count)
{
    static const char invalid_chars[] = "*/:<>?\\|";
    int i;

    path += offset;

    for (i = 0; i <= count; i++, path++)
    {
        if (*path == 0)
            return;
        if (*path == '"')
            *path = '\'';
        else if (strchr(invalid_chars, *path))
            *path = '_';
    }
}

/* open but with a builtin printf for assembling the path */
int open_pathfmt(char *buf, size_t size, int oflag, const char *pathfmt, ...)
{
    va_list ap;
    va_start(ap, pathfmt);
    vsnprintf(buf, size, pathfmt, ap);
    va_end(ap);
    if ((oflag & O_PATH) == O_PATH)
        return -1;
    return open(buf, oflag, 0666);
}

/** Open a UTF-8 file and set file descriptor to first byte after BOM.
 *  If no BOM is present this behaves like open().
 *  If the file is opened for writing and O_TRUNC is set, write a BOM to
 *  the opened file and leave the file pointer set after the BOM.
 */

int open_utf8(const char* pathname, int flags)
{
    ssize_t ret;
    int fd;
    unsigned char bom[BOM_UTF_8_SIZE];

    fd = open(pathname, flags, 0666);
    if(fd < 0)
        return fd;

    if(flags & (O_TRUNC | O_WRONLY))
    {
        ret = write(fd, BOM_UTF_8, BOM_UTF_8_SIZE);
    }
    else
    {
        ret = read(fd, bom, BOM_UTF_8_SIZE);
        /* check for BOM */
        if (ret == BOM_UTF_8_SIZE)
        {
            if(memcmp(bom, BOM_UTF_8, BOM_UTF_8_SIZE))
                lseek(fd, 0, SEEK_SET);
        }
    }
    /* read or write failure, do not continue */
    if (ret < 0)
        close(fd);

    return ret >= 0 ? fd : -1;
}

bool disk_is_flash(void)
{
#if !defined(SIMULATOR) && defined(HAVE_DISK_STORAGE) \
    && (CONFIG_STORAGE & STORAGE_ATA)
    return ata_disk_isssd();
#else
    return true;
#endif
}

bool disk_free_for_ui(long margin)
{
#if !defined(SIMULATOR) && defined(HAVE_DISK_STORAGE) \
    && (CONFIG_STORAGE & STORAGE_ATA)
    if (disk_is_flash())
        return true;
    if (!storage_disk_is_active())
        return false;
    const long spindown = global_settings.disk_spindown * HZ;
    return margin < 0 || !spindown
           || TIME_BEFORE(current_tick + margin,
                          storage_last_disk_activity() + spindown);
#else
    (void)margin;
    return true;
#endif
}

static volatile bool library_room_short;

void library_write_failed(void)
{
    if (errno == ENOSPC)
        library_room_short = true;
}

void library_no_room(void)
{
    library_room_short = true;
}

bool library_take_no_room(void)
{
    const bool was = library_room_short;
    library_room_short = false;
    return was;
}

#ifdef HAVE_LCD_COLOR
/*
 * Helper function to convert a string of 6 hex digits to a native colour
 */

static int hex2dec(int c)
{
    return  (((c) >= '0' && ((c) <= '9')) ? (c) - '0' :
                                            (toupper(c)) - 'A' + 10);
}

int hex_to_rgb(const char* hex, int* color)
{
    int red, green, blue;
    int i = 0;

    while ((i < 6) && (isxdigit(hex[i])))
        i++;

    if (i < 6)
        return -1;

    red = (hex2dec(hex[0]) << 4) | hex2dec(hex[1]);
    green = (hex2dec(hex[2]) << 4) | hex2dec(hex[3]);
    blue = (hex2dec(hex[4]) << 4) | hex2dec(hex[5]);

    *color = LCD_RGBPACK(red,green,blue);

    return 0;
}
#endif /* HAVE_LCD_COLOR */

/* '0'-'3' are ASCII 0x30 to 0x33 */
#define is0123(x) (((x) & 0xfc) == 0x30)
#if !defined(__PCTOOL__) || defined(CHECKWPS)
bool parse_color(enum screen_type screen, char *text, int *value)
{
    (void)text; (void)value; /* silence warnings on mono bitmap */
    (void)screen;

#ifdef HAVE_LCD_COLOR
    if (screens[screen].depth > 2)
    {
        if (hex_to_rgb(text, value) < 0)
            return false;
        else
            return true;
    }
#endif

#if LCD_DEPTH == 2 || (defined(HAVE_REMOTE_LCD) && LCD_REMOTE_DEPTH == 2)
    if (screens[screen].depth == 2)
    {
        if (text[1] != '\0' || !is0123(*text))
            return false;
        *value = *text - '0';
        return true;
    }
#endif
    return false;
}
#endif /* !defined(__PCTOOL__) || defined(CHECKWPS) */

/* only used in USB HID and set_time screen */
#if defined(USB_ENABLE_HID) || (CONFIG_RTC != 0)
int clamp_value_wrap(int value, int max, int min)
{
    if (value > max)
        return min;
    if (value < min)
        return max;
    return value;
}
#endif


#ifndef __PCTOOL__

#define MAX_ACTIVITY_DEPTH 12
static enum current_activity
        current_activity[MAX_ACTIVITY_DEPTH] = {ACTIVITY_UNKNOWN};
static int current_activity_top = 0;

/* Search's letters, where ⏮/⏭ type */
static bool wake_screen_typing;

void wake_screen_set_typing(bool typing)
{
    wake_screen_typing = typing;
}

bool wake_screen_is_typing(void)
{
    return wake_screen_typing;
}

/* What a press does with the screen dark, by Wake Screen, for the screen
   waiting for a press in this context. Stock: anything acts and lights it,
   everywhere. Select & Menu: what works dark and leaves it dark, ⏮/⏭ where
   they are the tracks' (Now Playing, the lists and the menus), not a
   setting's values, the Quickscreen or a keyboard, where unseen they changed
   things; and the wheel on Now Playing alone, where it's the volume:
   elsewhere it would move a list unseen, and lights it */
void wake_screen_context(int context)
{
#ifdef HAVE_BACKLIGHT
    const bool dark = global_settings.wake_screen == WAKE_SELECT_MENU;
    context &= ~ALLOW_SOFTLOCK;
    const bool tracks = context == CONTEXT_WPS || context == CONTEXT_TREE
                        || context == CONTEXT_MAINMENU || context == CONTEXT_STD;
    button_set_dark_controls(global_settings.wake_screen == WAKE_STOCK,
                             dark && tracks && !wake_screen_typing,
                             dark && context == CONTEXT_WPS);
#else
    (void)context;
#endif
}

static void push_current_activity_refresh(enum current_activity screen, bool refresh)
{
    current_activity[current_activity_top++] = screen;
    FOR_NB_SCREENS(i)
    {
        skinlist_set_cfg(i, NULL);
        if (refresh)
            skin_update(CUSTOM_STATUSBAR, i, SKIN_REFRESH_ALL);
    }
    if (refresh)
        sb_skin_force_next_update();
}

static void pop_current_activity_refresh(bool refresh)
{
    current_activity_top--;
    FOR_NB_SCREENS(i)
    {
        skinlist_set_cfg(i, NULL);
        if (refresh)
            skin_update(CUSTOM_STATUSBAR, i, SKIN_REFRESH_ALL);
    }
    if (refresh)
        sb_skin_force_next_update();
}

void push_current_activity(enum current_activity screen)
{
    push_current_activity_refresh(screen, true);
}

void push_activity_without_refresh(enum current_activity screen)
{
    push_current_activity_refresh(screen, false);
}

void pop_current_activity(void)
{
    pop_current_activity_refresh(true);
#if 0
    current_activity_top--;
    FOR_NB_SCREENS(i)
    {
        skinlist_set_cfg(i, NULL);
        if (ACTIVITY_REFRESH_NOW == refresh)
            skin_update(CUSTOM_STATUSBAR, i, SKIN_REFRESH_ALL);
    }
#endif
}

void pop_current_activity_without_refresh(void)
{
    pop_current_activity_refresh(false);
}

enum current_activity get_current_activity(void)
{
    return current_activity[current_activity_top?current_activity_top-1:0];
}

/* core_load_bmp opens bitmp filename and allocates space for it
*  you must set bm->data with the result from core_get_data(handle)
*  you must also call core_free(handle) when finished with the bitmap
*  returns handle, ALOC_ERR(0) on failure
* ** Extended error info truth table **
*  [ Handle ][buf_reqd]
*  [  > 0   ][  > 0   ] buf_reqd indicates how many bytes were used
*  [ALOC_ERR][  > 0   ] buf_reqd indicates how many bytes are needed
*  [ALOC_ERR][READ_ERR] there was an error reading the file or it is empty
*/
int core_load_bmp(const char * filename, struct bitmap *bm, const int bmformat,
                  ssize_t *buf_reqd, struct buflib_callbacks *ops)
{
    ssize_t buf_size;
    ssize_t size_read = 0;
    int handle = CLB_ALOC_ERR;

    int fd = open(filename, O_RDONLY);
    *buf_reqd = CLB_READ_ERR;

    if (fd < 0) /* Exit if file opening failed */
    {
        DEBUGF("read_bmp_file: can't open '%s', rc: %d\n", filename, fd);
        return CLB_ALOC_ERR;
    }

    buf_size = read_bmp_fd(fd, bm, 0, bmformat|FORMAT_RETURN_SIZE, NULL);

    if (buf_size > 0)
    {
        handle = core_alloc_ex(buf_size, ops);
        if (handle > 0)
        {
            bm->data = core_get_data_pinned(handle);
            lseek(fd, 0, SEEK_SET); /* reset to beginning of file */
            size_read = read_bmp_fd(fd, bm, buf_size, bmformat, NULL);

            if (size_read > 0) /* free unused alpha channel, if any */
            {
                core_shrink(handle, bm->data, size_read);
                *buf_reqd = size_read;
            }

            core_put_data_pinned(bm->data);
            bm->data = NULL; /* do this to force a crash later if the
                                    caller doesnt call core_get_data() */
        }
        else
            *buf_reqd = buf_size; /* couldn't allocate pass bytes needed */

        if (size_read <= 0)
        {
            /* error reading file */
            core_free(handle); /* core_free() ignores free handles (<= 0) */
            handle = CLB_ALOC_ERR;
        }
    }

    close(fd);
    return handle;
}

/*
 * Normalized volume routines adapted from alsamixer volume_mapping.c
 */
/*
 * Copyright (c) 2010 Clemens Ladisch <clemens@ladisch.de>
 *
 * Permission to use, copy, modify, and/or distribute this software for any
 * purpose with or without fee is hereby granted, provided that the above
 * copyright notice and this permission notice appear in all copies.
 *
 * THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
 * WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
 * MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR
 * ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
 * WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
 * ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF
 * OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
 */
/*
 * "The mapping is designed so that the position in the interval is proportional
 * to the volume as a human ear would perceive it (i.e., the position is the
 * cubic root of the linear sample multiplication factor).  For controls with
 * a small range (24 dB or less), the mapping is linear in the dB values so
 * that each step has the same size visually.  Only for controls without dB
 * information, a linear mapping of the hardware volume register values is used
 * (this is the same algorithm as used in the old alsamixer)."
 */

#define NVOL_FRACBITS 16
#define NVOL_UNITY    (1L << NVOL_FRACBITS)

#define nvol_div(x,y) fp_div((x), (y), NVOL_FRACBITS)
#define nvol_mul(x,y) fp_mul((x), (y), NVOL_FRACBITS)
#define nvol_exp10(x) fp_exp10((x), NVOL_FRACBITS)
#define nvol_log10(x) fp_log10((x), NVOL_FRACBITS)

static long get_nvol_factor(void)
{
    long factor = 600L << NVOL_FRACBITS;
    long numdecimals = sound_numdecimals(SOUND_VOLUME);

    if (numdecimals == 0)
        factor /= 10;

    /* nothing *actually* needs this, but: */
    while (numdecimals-- > 1)
        factor *= 10;

    return factor;
}

long to_normalized_volume(long vol, long min_vol, long max_vol, long max_norm)
{
    long norm, min_norm;
    long factor = get_nvol_factor();

    vol <<= NVOL_FRACBITS;
    min_vol <<= NVOL_FRACBITS;
    max_vol <<= NVOL_FRACBITS;
    max_norm <<= NVOL_FRACBITS;

    min_norm = nvol_exp10(nvol_div(min_vol - max_vol, factor));
    norm = nvol_exp10(nvol_div(vol - max_vol, factor));
    norm = nvol_div(norm - min_norm, NVOL_UNITY - min_norm);

    return nvol_mul(norm, max_norm) >> NVOL_FRACBITS;
}

/* the same, in fixed point */
static long from_normalized_volume_fixed(long norm, long min_vol, long max_vol,
                                         long max_norm)
{
    long vol, min_norm;
    long factor = get_nvol_factor();

    norm <<= NVOL_FRACBITS;
    min_vol <<= NVOL_FRACBITS;
    max_vol <<= NVOL_FRACBITS;
    max_norm <<= NVOL_FRACBITS;

    vol = nvol_div(norm, max_norm);

    min_norm = nvol_exp10(nvol_div(min_vol - max_vol, factor));
    vol = nvol_mul(vol, NVOL_UNITY - min_norm) + min_norm;
    return nvol_mul(nvol_log10(vol), factor) + max_vol;
}

long from_normalized_volume(long norm, long min_vol, long max_vol, long max_norm)
{
    return from_normalized_volume_fixed(norm, min_vol, max_vol, max_norm)
           >> NVOL_FRACBITS;
}

#ifdef HAVE_PERCEPTUAL_VOLUME
/* The volume by even steps of the bar, as its percentages say it, the wheel's
   one a step: each step's volume the volume step nearest its place on the
   bar's curve, as the table's (volume_steps), the codec having none between,
   so that steps next to each other can have the same, at the top. The steps
   of a table of those rounded down, the same ones left out, went by 1, 3 and
   4% of the bar, and the bar by fits. A step stays as long as the volume is
   its own; set elsewhere, as by the night or an accessory, the step it is is
   the one of the volume nearest it, nearest its place on the curve. */
static int volume_of_step(int step, int count)
{
    const int min = sound_min(SOUND_VOLUME), max = sound_max(SOUND_VOLUME);
    const int unit = sound_steps(SOUND_VOLUME);
    if (step <= 0)
        return min;
    if (step >= count)
        return max;
    /* at a step of the table's (volume_steps, Night Mode's), the volume it
       has: on the Video the curve's fixed point is a dB under it at 10%,
       which the wheel didn't reach */
    if ((step * 100) % (count * 5) == 0)
    {
        const int i = (100 - step * 100 / count) / 5;
        if (i >= 0 && i < VOLUME_STEPS)
            return volume_steps[i];
    }
    long vol = from_normalized_volume_fixed(step, min, max, count);
    /* to the nearest unit of the codec's, a unit under the top at most: a
       step under the top is quieter than it. 99% was the top's 0 dB, and a
       limit there limited nothing */
    vol = ((vol + ((long)unit << (NVOL_FRACBITS - 1))) >> NVOL_FRACBITS) / unit * unit;
    return MAX(min, MIN(vol, max - unit));
}

/* the limit's step of the bar, its percentage's, as steps of the same volume
   as the limit's above it would go past it, 74% with a limit of 73; or the
   top */
static int volume_top_step(int count)
{
    return volume_limit_step() * count / VOLUME_LIMIT_NONE;
}

int volume_get_step(int *count)
{
    const int n = global_settings.volume_adjust_norm_steps;
    *count = n;
    const int top = volume_top_step(n);
    if (volume_step >= 0 && volume_step_count == n
        && volume_step_volume == global_status.volume)
    {
        /* not past a limit set since, of the same volume as it */
        if (volume_step > top)
            volume_step = top;
        return volume_step;
    }

    /* the limit's volume is at its step, as it was left at it: the steps
       under it with the same volume aren't at the limit (volume_at_limit()) */
    if (top < n && global_status.volume == global_settings.volume_limit)
    {
        volume_step = top;
        volume_step_count = n;
        volume_step_volume = global_status.volume;
        return top;
    }

    /* a volume of the table's is at its percentage, as it was left: by
       the curve alone, 80% came back as 79% after a start */
    for (int i = 0; i < VOLUME_STEPS; i++)
    {
        const int step = (100 - 5 * i) * n / 100;
        if (volume_steps[i] == global_status.volume
            && volume_of_step(step, n) == global_status.volume && step <= top)
        {
            volume_step = step;
            volume_step_count = n;
            volume_step_volume = global_status.volume;
            return step;
        }
    }

    const int min = sound_min(SOUND_VOLUME), max = sound_max(SOUND_VOLUME);
    const long place = to_normalized_volume(global_status.volume, min, max, n * 16);
    int best = 0;
    long best_off = 0;
    for (int i = 0; i <= n; i++)
    {
        const long off = (long)abs(volume_of_step(i, n) - global_status.volume) * 100000
                         + labs(i * 16L - place);
        if (i == 0 || off < best_off)
        {
            best = i;
            best_off = off;
        }
    }
    /* not past the limit's */
    if (best > top)
        best = top;
    volume_step = best;
    volume_step_count = n;
    volume_step_volume = global_status.volume;
    return best;
}
#endif

void clear_screen_buffer(bool update)
{
    struct viewport vp;
    struct viewport *last_vp;
    FOR_NB_SCREENS(i)
    {
        struct screen * screen = &screens[i];
        viewport_set_defaults(&vp, screen->screen_type);
        last_vp = screen->set_viewport(&vp);
        screen->clear_viewport();
        if (update) {
            screen->update_viewport();
        }
        screen->set_viewport(last_vp);
    }
}

void validate_start_directory_init(void) /* INIT_ATTR */
{
    char * const dirpath = global_settings.start_directory;
    char *slash = strrchr(dirpath, PATH_SEPCH);

    if (!slash)
    {
        path_append(dirpath, PATH_ROOTSTR, PA_SEP_HARD,
                    sizeof(global_settings.start_directory));
        return; /* if this doesn't exist we have bigger issues */
    }
    else if(slash[1] != '\0') /* ending slash required */
    {
        path_append(dirpath, dirpath, PA_SEP_HARD,
                    sizeof(global_settings.start_directory));
    }
    if (slash != dirpath && !dir_exists(dirpath))
    {
        path_append(dirpath, PATH_ROOTSTR,
            PA_SEP_HARD, sizeof(global_settings.start_directory));
    }

    if (!global_settings.keep_directory) /* reset to root / if !keep_directory */
    {
        path_append(global_status.browse_last_folder, PATH_ROOTSTR, PA_SEP_HARD,
                    sizeof(global_status.browse_last_folder));
    }
}

#endif /* ndef __PCTOOL__ */
