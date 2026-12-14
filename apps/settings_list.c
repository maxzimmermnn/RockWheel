/***************************************************************************
 *             __________               __   ___.
 *   Open      \______   \ ____   ____ |  | _\_ |__   _______  ___
 *   Source     |       _//  _ \_/ ___\|  |/ /| __ \ /  _ \  \/  /
 *   Jukebox    |    |   (  <_> )  \___|    < | \_\ (  <_> > <  <
 *   Firmware   |____|_  /\____/ \___  >__|_ \|___  /\____/__/\_ \
 *                     \/            \/     \/    \/            \/
 *
 * Copyright (C) 2007 Jonathan Gordon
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
#include <stdbool.h>
#include "string-extra.h"
#include "wheel_policy.h" /* button_wheel_sensitivity() */
#include "system.h"
#include "storage.h"
#include "lang.h"
#include "talk.h"
#include "lcd.h"
#include "scroll_engine.h"
#include "button.h"
#include "backlight.h"
#include "sound.h"
#include "pcm_sink.h"
#include "settings.h"
#ifdef HAVE_COMPOSITE_VIDEO_OUT
#include "videoout.h"
#endif
#include "rbpaths.h"
#include "settings_list.h"
#include "usb.h"
#include "audio.h"
#include "power.h"
#include "powermgmt.h"
#include "kernel.h"
#include "open_plugin.h"
#include "misc.h"
#include "playback.h"
#ifndef __PCTOOL__
#include "fixedpoint.h"
#endif
#ifdef HAVE_REMOTE_LCD
#include "lcd-remote.h"
#endif
#include "list.h"
#include "rbunicode.h"
#include "peakmeter.h"
#include "menus/eq_menu.h"
#if CONFIG_TUNER
#include "radio.h"
#endif
#ifdef IPOD_ACCESSORY_PROTOCOL
#include "iap.h"
#endif
#include "statusbar.h"
#ifdef HAVE_TOUCHSCREEN
#include "touchscreen.h"
#include "ctype.h" /* For isspace() */
#endif

#include "onplay.h"
#include "misc.h" /* current activity */

#include "playlist.h"
#include "tree.h"
#ifdef HAVE_TAGCACHE
#include "tagtree.h"
#include "root_menu.h"
#include "list_covers.h"
#endif
#include "iap-usb.h"

#include "voice_thread.h"

#if defined(DX50) || defined(DX90)
#include "governor-ibasso.h"
#endif
#if defined(HAVE_ALBUMART) && (LCD_DEPTH >= 16)
#include "skin_engine/cover_palette.h"
#endif
#include "skin_engine/menu_cover.h"
#include "night_mode.h"
#include "scrobbler.h"
#include "brightness_strip.h"

#define UNUSED {.RESERVED=NULL}
#define INT(a) {.int_ = a}
#define UINT(a) {.uint_ = a}
#define BOOL(a) {.bool_ = a}
#define CHARPTR(a) {.charptr = a}
#define UCHARPTR(a) {.ucharptr = a}
#ifdef __PCTOOL__
#define FUNCTYPE(a)  { }
#define lcd_set_contrast NULL
#define set_battery_capacity NULL
#else
#define FUNCTYPE(a) {.func = a}
#endif
#define NODEFAULT INT(0)

#ifdef HAVE_TOUCHSCREEN
#if defined(APPLICATION) \
 || defined(ONDA_VX747)  \
 || defined(ONDA_VX767)  \
 || defined(ONDA_VX747P) \
 || defined(ONDA_VX777) \
 || defined(HIBY_R1_NATIVE)
#define DEFAULT_TOUCHSCREEN_MODE TOUCHSCREEN_POINT
#else
#define DEFAULT_TOUCHSCREEN_MODE TOUCHSCREEN_BUTTON
#endif
#endif /* HAVE_TOUCHSCREEN */

/* in all the following macros the args are:
    - flags: bitwise | or the F_ bits in settings_list.h
    - var: pointer to the variable being changed (usually in global_settings)
    - lang_id: LANG_* id to display in menus and setting screens for the setting
    - default: the default value for the variable, set if settings are reset
    - name: the name of the setting in config files
    - cfg_vals: comma separated list of legal values to write to cfg files.
                The values correspond to the values 0,1,2,etc. of the setting.
                NULL if just the number itself should be written to the file.
                No spaces between the values and the commas!
    - cb: the callback used by the setting screen.
*/

/* Use for int settings which use the set_sound() function to set them */
#define SOUND_SETTING(flags,var,lang_id,name,setting)                      \
            {flags|F_T_INT|F_T_SOUND|F_SOUNDSETTING|F_ALLOW_ARBITRARY_VALS, &global_settings.var, \
                lang_id, NODEFAULT,name,                              \
                {.sound_setting=(struct sound_setting[]){{setting}}} }

/* Use for bool variables which don't use LANG_SET_BOOL_YES and LANG_SET_BOOL_NO
      or dont save as "off" or "on" in the cfg.
   cfgvals are comma separated values (without spaces after the comma!) to write
      for 'false' and 'true' (in this order)
   yes_id is the lang_id for the 'yes' (or 'on') option in the menu
   no_id is the lang_id for the 'no' (or 'off') option in the menu
 */
#ifdef __PCTOOL__
#define BOOL_SETTING(flags,var,lang_id,default,name,cfgvals,yes_id,no_id,cb)\
            {flags|F_BOOL_SETTING, &global_settings.var,                    \
                lang_id, BOOL(default),name,                                \
                {.bool_setting=(struct bool_setting[]){{NULL,yes_id,no_id,cfgvals}}} }
#else
#define BOOL_SETTING(flags,var,lang_id,default,name,cfgvals,yes_id,no_id,cb)\
            {flags|F_BOOL_SETTING, &global_settings.var,                    \
                lang_id, BOOL(default),name,                                \
                {.bool_setting=(struct bool_setting[]){{cb,yes_id,no_id,cfgvals}}} }
#endif

/* bool setting which does use LANG_YES and _NO and save as "off,on" */
#define OFFON_SETTING(flags,var,lang_id,default,name,cb)                    \
            BOOL_SETTING(flags,var,lang_id,default,name,off_on,             \
                LANG_SET_BOOL_YES,LANG_SET_BOOL_NO,cb)

/*system_status int variable which is saved to resume.cfg */
#define SYSTEM_STATUS(flags,var,default,name)                \
            {flags|F_RESUMESETTING|F_T_INT, &global_status.var,-1, \
             INT(default), name, UNUSED}

#define SYSTEM_STATUS_TEXT_SETTING(flags,var,name,default,prefix,suffix) \
            {flags|F_RESUMESETTING|F_T_UCHARPTR, &global_status.var,-1,  \
                CHARPTR(default),name,                                   \
                {.filename_setting=                                      \
                    (struct filename_setting[]){                         \
                        {prefix,suffix,sizeof(global_status.var)}}} }
/* system_status settings items will be saved to resume.cfg
   Use for int which use the set_sound() function to set them
   These items WILL be included in the users exported settings files
 */
#define SYSTEM_STATUS_SOUND(flags,var,lang_id,name,setting)                 \
            {flags|F_T_INT|F_T_SOUND|F_SOUNDSETTING|F_ALLOW_ARBITRARY_VALS| \
             F_RESUMESETTING, &global_status.var, lang_id, NODEFAULT,name,  \
                {.sound_setting=(struct sound_setting[]){{setting}}} }

/* setting which stores as a filename (or another string) in the .cfgvals
    The string must be a char array (which all of our string settings are),
    not just a char pointer.
    prefix: The absolute path to not save in the variable, ex /.rockbox/wps_file
    suffix: The file extention (usually...) e.g .wps_file
    If the prefix is set (not NULL), then the suffix must be set as well.
 */
#define TEXT_SETTING(flags,var,name,default,prefix,suffix)      \
            {flags|F_T_UCHARPTR, &global_settings.var,-1,           \
                CHARPTR(default),name,                              \
                {.filename_setting=                                 \
                    (struct filename_setting[]){                    \
                        {prefix,suffix,sizeof(global_settings.var)}}} }

#define DIRECTORY_SETTING(flags,var,lang_id,name,default) \
    {flags|F_DIRNAME|F_T_UCHARPTR, &global_settings.var, lang_id, \
     CHARPTR(default), name, \
     {.filename_setting=(struct filename_setting[]){ \
         {NULL, NULL, sizeof(global_settings.var)}}}}

/*  Used for settings which use the set_option() setting screen.
    The ... arg is a list of pointers to strings to display in the setting
    screen. These can either be literal strings, or ID2P(LANG_*) */
#ifdef __PCTOOL__
#define CHOICE_SETTING(flags,var,lang_id,default,name,cfg_vals,cb,count,...)   \
            {flags|F_CHOICE_SETTING|F_T_INT,  &global_settings.var, lang_id,   \
                INT(default), name,                                  \
                {.choice_setting = (struct choice_setting[]){                  \
                    {NULL, count, cfg_vals, {.desc = (const unsigned char*[])    \
                        {__VA_ARGS__}}}}}}
#else
#define CHOICE_SETTING(flags,var,lang_id,default,name,cfg_vals,cb,count,...)   \
            {flags|F_CHOICE_SETTING|F_T_INT,  &global_settings.var, lang_id,   \
                INT(default), name,                                  \
                {.choice_setting = (struct choice_setting[]){                  \
                    {cb, count, cfg_vals, {.desc = (const unsigned char*[])    \
                        {__VA_ARGS__}}}}}}
#endif

/* Similar to above, except the strings to display are taken from cfg_vals,
   the ... arg is a list of ID's to talk for the strings, can use TALK_ID()'s */
#ifdef __PCTOOL__
#define STRINGCHOICE_SETTING(flags,var,lang_id,default,name,cfg_vals,          \
                                                                cb,count,...)  \
            {flags|F_CHOICE_SETTING|F_T_INT|F_CHOICETALKS,                     \
                &global_settings.var, lang_id,                                 \
                INT(default), name,                                            \
                {.choice_setting = (struct choice_setting[]){                  \
                    {NULL, count, cfg_vals, {.talks = (const int[]){__VA_ARGS__}}}}}}
#else
#define STRINGCHOICE_SETTING(flags,var,lang_id,default,name,cfg_vals,          \
                                                                cb,count,...)  \
            {flags|F_CHOICE_SETTING|F_T_INT|F_CHOICETALKS,                     \
                &global_settings.var, lang_id,                                 \
                INT(default), name,                                            \
                {.choice_setting = (struct choice_setting[]){                  \
                    {cb, count, cfg_vals, {.talks = (const int[]){__VA_ARGS__}}}}}}
#endif

/*  for settings which use the set_int() setting screen.
    unit is the UNIT_ define to display/talk.
    the first one saves a string to the config file,
    the second one saves the variable value to the config file */
#ifdef __PCTOOL__
#define INT_SETTING(flags, var, lang_id, default, name,                 \
                    unit, min, max, step, formatter, get_talk_id, cb)   \
            {flags|F_INT_SETTING|F_T_INT, &global_settings.var,         \
                lang_id, INT(default), name,                            \
                 {.int_setting = (struct int_setting[]){                \
                                 {NULL, 0, step, min, max, NULL, NULL}}}}
#define INT_SETTING_NOWRAP(flags, var, lang_id, default, name,             \
                    unit, min, max, step, formatter, get_talk_id, cb)      \
            {flags|F_INT_SETTING|F_T_INT|F_NO_WRAP, &global_settings.var,  \
                lang_id, INT(default), name,                               \
                 {.int_setting = (struct int_setting[]){                   \
                                 {NULL, 0, step, min, max, NULL, NULL}}}}
#else
#define INT_SETTING(flags, var, lang_id, default, name,                 \
                    unit, min, max, step, formatter, get_talk_id, cb)   \
            {flags|F_INT_SETTING|F_T_INT, &global_settings.var,         \
                lang_id, INT(default), name,                            \
                 {.int_setting = (struct int_setting[]){                \
                    {cb, unit, step, min, max, formatter, get_talk_id}}}}
#define INT_SETTING_NOWRAP(flags, var, lang_id, default, name,             \
                    unit, min, max, step, formatter, get_talk_id, cb)      \
            {flags|F_INT_SETTING|F_T_INT|F_NO_WRAP, &global_settings.var,  \
                lang_id, INT(default), name,                               \
                 {.int_setting = (struct int_setting[]){                   \
                    {cb, unit, step, min, max, formatter, get_talk_id}}}}
#endif
#ifdef __PCTOOL__
#define TABLE_SETTING(flags, var, lang_id, default, name, cfg_vals, \
                      unit, formatter, get_talk_id, cb, count, ...) \
            {flags|F_TABLE_SETTING|F_T_INT, &global_settings.var,   \
                lang_id, INT(default), name,                        \
                {.table_setting = (struct table_setting[]) {        \
                    {NULL, NULL, NULL, 0, count,       \
                    cfg_vals, (const int[]){__VA_ARGS__}}}}}
#else
#define TABLE_SETTING(flags, var, lang_id, default, name, cfg_vals, \
                      unit, formatter, get_talk_id, cb, count, ...) \
            {flags|F_TABLE_SETTING|F_T_INT, &global_settings.var,   \
                lang_id, INT(default), name,                        \
                {.table_setting = (struct table_setting[]) {        \
                    {cb, formatter, get_talk_id, unit, count,       \
                    cfg_vals, (const int[]){__VA_ARGS__}}}}}
#endif /* __PCTOOL__ */
#ifdef __PCTOOL__
#define TABLE_SETTING_LIST(flags, var, lang_id, default, name, cfg_vals, \
                      unit, formatter, get_talk_id, cb, count, list) \
            {flags|F_TABLE_SETTING|F_T_INT, &global_settings.var,   \
                lang_id, INT(default), name,                        \
                {.table_setting = (struct table_setting[]) {        \
                    {NULL, NULL, NULL, 0, count, cfg_vals, list}}}}
#else
#define TABLE_SETTING_LIST(flags, var, lang_id, default, name, cfg_vals, \
                      unit, formatter, get_talk_id, cb, count, list) \
            {flags|F_TABLE_SETTING|F_T_INT, &global_settings.var,   \
                lang_id, INT(default), name,                        \
                {.table_setting = (struct table_setting[]) {        \
                    {cb, formatter, get_talk_id, unit, count, cfg_vals, list}}}}
#endif
#ifdef __PCTOOL__
#define CUSTOM_SETTING(flags, var, lang_id, default, name,              \
                       load_from_cfg, write_to_cfg,                     \
                       is_change, set_default)                          \
            {flags|F_CUSTOM_SETTING|F_T_CUSTOM|F_BANFROMQS,             \
                &global_settings.var, lang_id,                          \
                {.custom = NULL}, name,                                 \
            {.custom_setting = (struct custom_setting[]){               \
             {NULL, NULL, NULL, NULL}}}}
#else
#define CUSTOM_SETTING(flags, var, lang_id, default, name,              \
                       load_from_cfg, write_to_cfg,                     \
                       is_change, set_default)                          \
            {flags|F_CUSTOM_SETTING|F_T_CUSTOM|F_BANFROMQS,             \
                &global_settings.var, lang_id,                          \
                {.custom = (void*)default}, name,                       \
            {.custom_setting = (struct custom_setting[]){               \
        {load_from_cfg, write_to_cfg, is_change, set_default}}}}
#endif

#define VIEWPORT_SETTING(var,name)      \
        TEXT_SETTING(F_THEMESETTING|F_NEEDAPPLY,var,name,"-", NULL, NULL)

/* some sets of values which are used more than once, to save memory */
static const char off[] = "off";
static const char off_on[] = "off,on";
static const char off_on_ask[] = "off,on,ask";
static const char off_number_spell[] = "off,number,spell";
static const int timeout_sec_common[] = {-1,0,1,2,3,4,5,6,7,8,9,10,15,20,25,30,
                                        45,60,90,120,180,240,300,600,900,1200,
                                        1500,1800,2700,3600,4500,5400,6300,7200};
#if defined(HAVE_RECORDING)
static const int time_recording_trigger[] = {0,1,2,5,10,15,20,25,30,60,120,300,600};
#endif
#if defined(HAVE_BACKLIGHT_FADING_INT_SETTING)
static const int backlight_fade[] = {0,100,200,300,500,1000,2000,3000,5000,10000};
#endif

static const char graphic_numeric[] = "graphic,numeric";

/* Default theme settings */
#if (((LCD_WIDTH == 320) && (LCD_HEIGHT == 240)) \
     || ((LCD_WIDTH == 220) && (LCD_HEIGHT == 176))) && defined(HAVE_LCD_COLOR)
/* The stock iPod look: iClassic Square from themes/, which buildzip.pl
   installs for this screen size, on the iPod photo's that of
   themes/iClassic-Square/220x176 */
#define DEFAULT_THEME_ICLASSIC
#define DEFAULT_WPSNAME  UI_CLASSIC_SKIN
#define DEFAULT_SBSNAME  UI_CLASSIC_SKIN
#define DEFAULT_FMS_NAME UI_CLASSIC_SKIN
#define DEFAULT_FONTNAME UI_CLASSIC_FONT
#else
#define DEFAULT_WPSNAME  "cabbiev2"
#define DEFAULT_SBSNAME  "-"
#define DEFAULT_FMS_NAME "cabbiev2"
#endif
#define DEFAULT_WRS_NAME "cabbiev2"

#if LCD_HEIGHT <= 64
  #define DEFAULT_FONT_HEIGHT 8
  #define DEFAULT_FONTNAME "08-Rockfont"
#elif LCD_HEIGHT <= 80
  #define DEFAULT_FONT_HEIGHT 11
  #define DEFAULT_FONTNAME "11-Sazanami-Mincho"
/* sandisk sansa clip zip and samsung yh-820 */
#elif (LCD_HEIGHT == 96) && ((LCD_WIDTH == 96) || (LCD_WIDTH == 128))
  #define DEFAULT_FONT_HEIGHT 8
  #define DEFAULT_FONTNAME "08-Rockfont"
#elif LCD_HEIGHT <= 220
  #define DEFAULT_FONT_HEIGHT 12
#elif LCD_HEIGHT <= 240
  #define DEFAULT_FONT_HEIGHT 15
#elif LCD_HEIGHT <= 320
  #define DEFAULT_FONT_HEIGHT 18
#elif defined(SHANLING_Q1) || defined(SONY_PSP)
  /* 16pt font looks pretty aliased & ugly */
  #define DEFAULT_FONT_HEIGHT 18
#elif LCD_HEIGHT <= 400
  #define DEFAULT_FONT_HEIGHT 16
#elif LCD_HEIGHT <= 480 && LCD_WIDTH < 800
  #define DEFAULT_FONT_HEIGHT 27
#else
  #define DEFAULT_FONT_HEIGHT 35
#endif
#define DEFAULT_GLYPHS 250
#define MIN_GLYPHS 50
#define MAX_GLYPHS 65540

#ifndef DEFAULT_FONTNAME
/* ugly expansion needed */
#define _EXPAND2(x) #x
#define _EXPAND(x) _EXPAND2(x)
#define DEFAULT_FONTNAME _EXPAND(DEFAULT_FONT_HEIGHT) "-Adobe-Helvetica"
#endif

#ifdef HAVE_LCD_COLOR
  #if DEFAULT_FONT_HEIGHT >= 31 || defined(SHANLING_Q1)
    #define DEFAULT_ICONSET "tango_icons.32x32"
    #define DEFAULT_VIEWERS_ICONSET "tango_icons_viewers.32x32"
  #elif DEFAULT_FONT_HEIGHT >= 23
    #define DEFAULT_ICONSET "tango_icons.24x24"
    #define DEFAULT_VIEWERS_ICONSET "tango_icons_viewers.24x24"
  #elif defined(SONY_PSP)
    /* 16pt icons looks too small on the PSP screen */
    #define DEFAULT_ICONSET "tango_icons.18x18"
    #define DEFAULT_VIEWERS_ICONSET "tango_icons_viewers.18x18"
  #elif DEFAULT_FONT_HEIGHT >= 15
    #define DEFAULT_ICONSET "tango_icons.16x16"
    #define DEFAULT_VIEWERS_ICONSET "tango_icons_viewers.16x16"
  #elif DEFAULT_FONT_HEIGHT >= 11
    #define DEFAULT_ICONSET "tango_icons.12x12"
    #define DEFAULT_VIEWERS_ICONSET "tango_icons_viewers.12x12"
  #elif DEFAULT_FONT_HEIGHT >= 7
    #define DEFAULT_ICONSET "tango_icons.8x8"
    #define DEFAULT_VIEWERS_ICONSET "tango_icons_viewers.8x8"
  #endif
#elif LCD_DEPTH > 1 /* greyscale */
  #define DEFAULT_ICONSET "tango_small_mono"
  #define DEFAULT_VIEWERS_ICONSET "tango_small_viewers_mono"
#else /* monochrome */
  #define DEFAULT_ICONSET ""
  #define DEFAULT_VIEWERS_ICONSET ""
#endif

#ifdef HAVE_REMOTE_LCD
#if LCD_REMOTE_HEIGHT <= 64
  #define DEFAULT_REMOTE_FONTNAME "08-Rockfont"
#else
  #define DEFAULT_REMOTE_FONTNAME "-"
#endif
#endif /* HAVE_REMOTE_LCD */

#ifdef DEFAULT_THEME_ICLASSIC
#define DEFAULT_THEME_FOREGROUND UI_CLASSIC_TEXT
#define DEFAULT_THEME_BACKGROUND UI_CLASSIC_GROUND
#define DEFAULT_THEME_SELECTOR_START UI_CLASSIC_SELECTOR_START
#define DEFAULT_THEME_SELECTOR_END UI_CLASSIC_SELECTOR_END
#define DEFAULT_THEME_SELECTOR_TEXT UI_CLASSIC_SELECTOR_TEXT
#define DEFAULT_BACKDROP    UI_CLASSIC_BACKDROP
#define DEFAULT_STATUSBAR   STATUSBAR_OFF
#define DEFAULT_SHOW_ICONS  false
#define DEFAULT_LIST_TEXT_PADDING UI_CLASSIC_TEXT_INSET
#define DEFAULT_LIST_SELECTOR_STYLE true /* bevel and chevron */
#else
#define DEFAULT_THEME_FOREGROUND LCD_RGBPACK(0xce, 0xcf, 0xce)
#define DEFAULT_THEME_BACKGROUND LCD_RGBPACK(0x00, 0x00, 0x00)
#define DEFAULT_THEME_SELECTOR_START LCD_RGBPACK(0xff, 0xeb, 0x9c)
#define DEFAULT_THEME_SELECTOR_END LCD_RGBPACK(0xb5, 0x8e, 0x00)
#define DEFAULT_THEME_SELECTOR_TEXT LCD_RGBPACK(0x00, 0x00, 0x00)
#define DEFAULT_BACKDROP    BACKDROP_DIR "/cabbiev2.bmp"
#define DEFAULT_STATUSBAR   STATUSBAR_TOP
#define DEFAULT_SHOW_ICONS  true
#define DEFAULT_LIST_TEXT_PADDING 0
#define DEFAULT_LIST_SELECTOR_STYLE false
#endif
#define DEFAULT_THEME_SEPARATOR  LCD_RGBPACK(0x80, 0x80, 0x80)

#ifdef HAVE_RECORDING
/* these should be in the config.h files */
# ifdef HAVE_UDA1380
#  define DEFAULT_REC_MIC_GAIN 16
#  define DEFAULT_REC_LEFT_GAIN 0
#  define DEFAULT_REC_RIGHT_GAIN 0
# elif defined(HAVE_TLV320)
#  define DEFAULT_REC_MIC_GAIN 0
#  define DEFAULT_REC_LEFT_GAIN 0
#  define DEFAULT_REC_RIGHT_GAIN 0
# elif defined(HAVE_WM8975) || defined(HAVE_WM1870)
#  define DEFAULT_REC_MIC_GAIN 16
#  define DEFAULT_REC_LEFT_GAIN 0
#  define DEFAULT_REC_RIGHT_GAIN 0
# elif defined(HAVE_WM8758)
#  define DEFAULT_REC_MIC_GAIN 16
#  define DEFAULT_REC_LEFT_GAIN 0
#  define DEFAULT_REC_RIGHT_GAIN 0
# elif defined(HAVE_WM8731)
#  define DEFAULT_REC_MIC_GAIN 16
#  define DEFAULT_REC_LEFT_GAIN 0
#  define DEFAULT_REC_RIGHT_GAIN 0
# endif

#endif /* HAVE_RECORDING */

#if (CONFIG_PLATFORM & PLATFORM_ANDROID)
#define DEFAULT_TAGCACHE_SCAN_PATHS "/sdcard"
#else
#define DEFAULT_TAGCACHE_SCAN_PATHS "/"
#endif

#ifdef HAVE_BACKLIGHT
#ifdef SIMULATOR
#define DEFAULT_BACKLIGHT_TIMEOUT 0
#else
/* the stock iPod's Backlight Timer, on battery and on power too unless
   Always On When Charging is on (backlight_timeout_plugged) */
#define DEFAULT_BACKLIGHT_TIMEOUT 10
#endif
#endif /* HAVE_BACKLIGHT */

#if defined(HAVE_USB_CHARGING_ENABLE)
# if !defined(TARGET_USB_CHARGING_DEFAULT)
#  define TARGET_USB_CHARGING_DEFAULT USB_CHARGING_ENABLE
# endif
#endif

#ifdef AUDIOHW_HAVE_POWER_MODE
# ifndef TARGET_DEFAULT_DAC_POWER_MODE
#   define TARGET_DEFAULT_DAC_POWER_MODE SOUND_HIGH_POWER
# endif
#endif

/*
 * Total buffer size due to this setting = max files in dir * 52 bytes
 * Keep this in mind when selecting the maximum - if the maximum is too
 * high it's possible rockbox could hit OOM and become unusable until
 * the config file is deleted manually.
 *
 * Note the FAT32 limit is 65534 files per directory, but this limit
 * also applies to the database browser so it makes sense to support
 * larger maximums.
 */
#if MEMORYSIZE >= 16
/* more than a whole library's songs: over a list's window, scrolling stops for
   half a second as the database is searched again from the start */
# define MAX_FILES_IN_DIR_DEFAULT   20000
# define MAX_FILES_IN_DIR_MAX       100000
# define MAX_FILES_IN_DIR_STEP      1000
#elif MEMORYSIZE >= 8
# define MAX_FILES_IN_DIR_DEFAULT   5000
# define MAX_FILES_IN_DIR_MAX       40000
# define MAX_FILES_IN_DIR_STEP      500
#else
/* historical defaults, only for 2 MiB targets these days */
# define MAX_FILES_IN_DIR_DEFAULT   1000
# define MAX_FILES_IN_DIR_MAX       10000
# define MAX_FILES_IN_DIR_STEP      50
#endif

#ifdef DEFAULT_THEME_ICLASSIC
/* right, 11 px, as a stock 5G's */
# define SCROLLBAR_DEFAULT SCROLLBAR_RIGHT
# define SCROLLBAR_WIDTH_DEFAULT 11
#elif defined(HAVE_TOUCHSCREEN)
/* on touchscreen, it makes more sense to put the scrollbar on the right */
# define SCROLLBAR_DEFAULT SCROLLBAR_RIGHT
#else
# define SCROLLBAR_DEFAULT SCROLLBAR_LEFT
#endif
#ifndef SCROLLBAR_WIDTH_DEFAULT
# define SCROLLBAR_WIDTH_DEFAULT 6
#endif

#ifndef __PCTOOL__

#if LCD_DEPTH > 1
static const char* list_pad_formatter(char *buffer, size_t buffer_size,
                                    int val, const char *unit)
{
    switch (val)
    {
        case -1: return str(LANG_AUTO);
        case  0: return str(LANG_OFF);
        default: break;
    }
    snprintf(buffer, buffer_size, "%d %s", val, unit);
    return buffer;
}

static int32_t list_pad_getlang(int value, int unit)
{
    switch (value)
    {
        case -1: return LANG_AUTO;
        case  0: return LANG_OFF;
        default: return TALK_ID(value, unit);
    }
}
#endif

static const char* formatter_time_unit_0_is_off(char *buffer, size_t buffer_size,
                                    int val, const char *unit)
{
    (void) buffer_size;
    (void) unit;
    if (val == 0)
        return str(LANG_OFF);
    return buffer;
}

static int32_t getlang_time_unit_0_is_off(int value, int unit)
{
    if (value == 0)
        return LANG_OFF;
    else
        return talk_time_intervals(value, unit, false);
}

#if defined(HAVE_BACKLIGHT) || defined(HAVE_LCD_SLEEP_SETTING)
/* the Backlight Timer and Keep Picture have their own (formatter_backlight(),
   formatter_keep_picture()) */
#if defined(HAVE_REMOTE_LCD) || defined(HAVE_BUTTON_LIGHT)
static const char* formatter_time_unit_0_is_always(char *buffer, size_t buffer_size,
                                    int val, const char *unit)
{
    (void) buffer_size;
    (void) unit;
    if (val == -1)
        return str(LANG_NEVER);
    else if (val == 0)
        return str(LANG_ALWAYS);
    return buffer;
}
#endif

static int32_t getlang_time_unit_0_is_always(int value, int unit)
{
    if (value == -1)
        return LANG_NEVER;
    else if (value == 0)
        return LANG_ALWAYS;
    else
        return talk_time_intervals(value, unit, false);
}
#endif /* HAVE_BACKLIGHT || HAVE_LCD_SLEEP_SETTING */

static const char* formatter_volume_step(char *buffer, size_t buffer_size,
                                         int val, const char *unit)
{
    (void)unit;
    return format_volume_step(buffer, buffer_size, val);
}

#ifdef HAVE_BACKLIGHT_BRIGHTNESS
/* a brightness level as a percent (brightness_percent()), written as Volume
   Limit's; config.cfg keeps the level */
static const char* formatter_brightness(char *buffer, size_t buffer_size,
                                        int val, const char *unit)
{
    (void)unit;
    snprintf(buffer, buffer_size, "%d%%", brightness_percent(val));
    return buffer;
}

static int32_t getlang_brightness(int value, int unit)
{
    (void)unit;
    return TALK_ID(brightness_percent(value), UNIT_PERCENT);
}
#endif

#ifdef HAVE_LCD_TINT
/* Night Shift's strength: Off, or a percent written as Brightness's */
static const char* formatter_night_shift(char *buffer, size_t buffer_size,
                                         int val, const char *unit)
{
    (void)unit;
    if (val == NIGHT_SHIFT_OFF)
        return str(LANG_OFF);
    snprintf(buffer, buffer_size, "%d%%", val);
    return buffer;
}

static int32_t getlang_night_shift(int value, int unit)
{
    (void)unit;
    if (value == NIGHT_SHIFT_OFF)
        return LANG_OFF;
    return TALK_ID(value, UNIT_PERCENT);
}
#endif

#ifdef HAVE_BACKLIGHT
/* The stock iPod's Backlight Timer: Off, a few seconds, and Always last. Only "off"
   is a word in the config, so that an "on" saved by Rockbox, which was always on,
   is found as 0 */
static const int backlight_timeouts[] = { -1, 2, 5, 10, 15, 20, 30, 0 };

static const char* formatter_backlight(char *buffer, size_t buffer_size,
                                       int val, const char *unit)
{
    (void) buffer_size;
    (void) unit;
    if (val == -1)
        return str(LANG_OFF);
    else if (val == 0)
        return str(LANG_ALWAYS);
    return buffer;
}

/* Backlight's row: on power too, unless Always On When Charging is on */
static void backlight_timeout_changed(int value)
{
    backlight_set_timeout(value);
#if CONFIG_CHARGING
    settings_backlight_plugged(value,
                               global_settings.backlight_always_on_charging);
#endif
}

#if CONFIG_CHARGING
static void backlight_always_on_charging_changed(bool on)
{
    settings_backlight_plugged(global_settings.backlight_timeout, on);
}
#endif

static int32_t getlang_backlight(int value, int unit)
{
    if (value == -1)
        return LANG_OFF;
    return getlang_time_unit_0_is_always(value, unit);
}
#endif

#ifdef HAVE_LCD_SLEEP_SETTING
/* Keep Picture: how long the panel keeps the picture after the light goes
   out. Off, it sleeps with the light; Always, as on a stock iPod, until the
   iPod sleeps, whose sleep is dark whatever this says (backlight.c). The
   values are lcd_set_sleep_after_backlight_off()'s seconds, 0 for at once and
   -1 for no countdown, which Rockbox's list named Always and Never.
   config.cfg has them in its key's sense, as Rockbox writes them: "on", the
   LCD sleeps right after the light; "off", it doesn't. Another number, of
   Rockbox's longer list or a hand-made .cfg, loads as the default
   (settings.c) */
static const int keep_picture_times[] = { 0, 10, 30, 60, 300, -1 };

static const char* formatter_keep_picture(char *buffer, size_t buffer_size,
                                          int val, const char *unit)
{
    (void) unit;
    if (val == 0)
        return str(LANG_OFF);
    else if (val < 0)
        return str(LANG_ALWAYS);
    else if (val % 60 == 0)
        /* "1 min", in the seconds' style ("10 s"), not "1:00 min" */
        return format_time_auto(buffer, buffer_size, val / 60,
                                UNIT_MIN | UNIT_TRIM_ZERO, false);
    return buffer;
}

static int32_t getlang_keep_picture(int value, int unit)
{
    if (value == 0)
        return LANG_OFF;
    else if (value < 0)
        return LANG_ALWAYS;
    return talk_time_intervals(value, unit, false);
}
#endif

static const char* formatter_time_unit_0_is_skip_track(char *buffer,
                                size_t buffer_size, int val, const char *unit)
{
    (void)unit;
    (void)buffer_size;
    if (val == -1)
        return str(LANG_SKIP_OUTRO);
    else if (val == 0)
        return str(LANG_SKIP_TRACK);
    return buffer;
}

static int32_t getlang_time_unit_0_is_skip_track(int value, int unit)
{
    (void)unit;
    if (value == -1)
        return LANG_SKIP_OUTRO;
    else if (value == 0)
        return LANG_SKIP_TRACK;
    else
        return talk_time_intervals(value, unit, false);
}

static const char* formatter_time_unit_0_is_eternal(char *buffer,
                                size_t buffer_size, int val, const char *unit)
{
    (void) buffer_size;
    (void) unit;
    if (val == 0)
        return str(LANG_PM_ETERNAL);
    return buffer;
}
static int32_t getlang_time_unit_0_is_eternal(int value, int unit)
{
    if (value == 0)
        return LANG_PM_ETERNAL;
    else
        return talk_time_intervals(value, unit, false);
}

#ifndef HAVE_WHEEL_ACCELERATION
static const char* scanaccel_formatter(char *buffer, size_t buffer_size,
        int val, const char *unit)
{
    (void)unit;
    if (val == 0)
        return str(LANG_OFF);
    else
        snprintf(buffer, buffer_size, "Speed up every %d s", val);
    return buffer;
}
#endif

static const char* formatter_unit_0_is_off(char *buffer, size_t buffer_size,
                                    int val, const char *unit)
{
    if (val == 0)
        return str(LANG_OFF);
    else
        snprintf(buffer, buffer_size, "%d %s", val, unit);
    return buffer;
}

static int32_t getlang_unit_0_is_off(int value, int unit)
{
    if (value == 0)
        return LANG_OFF;
    else
        return TALK_ID(value,unit);
}

static void crossfeed_cross_set(int val)
{
   (void)val;
   dsp_set_crossfeed_cross_params(global_settings.crossfeed_cross_gain,
                                  global_settings.crossfeed_hf_attenuation,
                                  global_settings.crossfeed_hf_cutoff);
}

static void surround_set_factor(int val)
{
    (void)val;
    dsp_surround_set_cutoff(global_settings.surround_fx1, global_settings.surround_fx2);
}

static void compressor_set(int val)
{
    (void)val;
    dsp_set_compressor(&global_settings.compressor_settings);
}

static const char* db_format(char* buffer, size_t buffer_size, int value,
                      const char* unit)
{
    int v = abs(value);

    snprintf(buffer, buffer_size, "%s%d.%d %s", value < 0 ? "-" : "",
             v / 10, v % 10, unit);
    return buffer;
}

static int32_t get_dec_talkid(int value, int unit)
{
    return TALK_ID_DECIMAL(value, 1, unit);
}

static int32_t get_precut_talkid(int value, int unit)
{
    return TALK_ID_DECIMAL(-value, 1, unit);
}
#endif /* __PCTOOL__ */

struct eq_band_setting eq_defaults[EQ_NUM_BANDS] = {
    { EQ_FILTER_LOW_SHELF, 32, 7, 0 },
    { EQ_FILTER_PEAK, 64, 10, 0 },
    { EQ_FILTER_PEAK, 125, 10, 0 },
    { EQ_FILTER_PEAK, 250, 10, 0 },
    { EQ_FILTER_PEAK, 500, 10, 0 },
    { EQ_FILTER_PEAK, 1000, 10, 0 },
    { EQ_FILTER_PEAK, 2000, 10, 0 },
    { EQ_FILTER_PEAK, 4000, 10, 0 },
    { EQ_FILTER_PEAK, 8000, 10, 0 },
    { EQ_FILTER_HIGH_SHELF, 16000, 7, 0 },
};

/* only the hotkey: Select with Play opens Cover Flow at the album playing, as
   the row of Now Playing's menu does; off without the database, which Cover
   Flow is of, and without a hotkey, where the first item is a row of that
   menu, which has Cover Flow already. The other items are off, as a stock
   iPod has no such rows */
static const int wps_context_menu_default =
#if defined(HAVE_TAGCACHE) && defined(HAVE_HOTKEY)
    HK_CTX_SET(0, HOTKEY_COVER_FLOW); /* hotkey*/
#else
    HK_CTX_SET(0, HOTKEY_OFF); /* hotkey*/
#endif

#ifdef HAVE_HOTKEY
static const int tree_hotkey_default = HOTKEY_OFF;
#endif

#ifndef __PCTOOL__
static void eq_load_from_cfg(void *setting, char *value, bool new)
{
    struct eq_band_setting *eq = setting;
    char *val_end, *end;

    val_end = value + strlen(value);

    /* cutoff/center */
    end = strchr(value, ',');
    if (!end) return;
    *end = '\0';
    eq->cutoff = atoi(value);

    /* q */
    value = end + 1;
    if (value > val_end) return;
    end = strchr(value, ',');
    if (!end) return;
    *end = '\0';
    eq->q = atoi(value);

    /* gain */
    value = end + 1;
    if (value > val_end) return;
    if (new)
    {
        end = strchr(value, ',');
        if (!end) return;
    }
    eq->gain = atoi(value);

    if (!new) return;

    /* type */
    value = end + 1;
    if (value > val_end) return;
    value = skip_whitespace(value);
    if (strcasecmp(value, "LOW_SHELF") == 0)
        eq->type = EQ_FILTER_LOW_SHELF;
    else if (strcasecmp(value, "PEAK") == 0)
        eq->type = EQ_FILTER_PEAK;
    else if (strcasecmp(value, "HIGH_SHELF") == 0)
        eq->type = EQ_FILTER_HIGH_SHELF;
}

static void eq_load_from_cfg_old_low_shelf(void *setting, char *value)
{
    eq_load_from_cfg(setting, value, false);
    ((struct eq_band_setting *)setting)->type = EQ_FILTER_LOW_SHELF;
}

static void eq_load_from_cfg_old_peak(void *setting, char *value)
{
    eq_load_from_cfg(setting, value, false);
    ((struct eq_band_setting *)setting)->type = EQ_FILTER_PEAK;
}

static void eq_load_from_cfg_old_high_shelf(void *setting, char *value)
{
    eq_load_from_cfg(setting, value, false);
    ((struct eq_band_setting *)setting)->type = EQ_FILTER_HIGH_SHELF;
}

static void eq_load_from_cfg_new(void *setting, char *value)
{
    eq_load_from_cfg(setting, value, true);
}

static char* eq_write_to_cfg(void *setting, char *buf, int buf_len)
{
    struct eq_band_setting *eq = setting;

    const char *type = "PEAK";
    switch (eq->type)
    {
    case EQ_FILTER_LOW_SHELF:
        type = "LOW_SHELF";
        break;
    case EQ_FILTER_PEAK:
        type = "PEAK";
        break;
    case EQ_FILTER_HIGH_SHELF:
        type = "HIGH_SHELF";
        break;
    }
    snprintf(buf, buf_len, "%d, %d, %d, %s", eq->cutoff, eq->q, eq->gain, type);
    return buf;
}

static bool eq_is_changed(void *setting, void *defaultval)
{
    struct eq_band_setting *eq = setting;

    return memcmp(eq, defaultval, sizeof(struct eq_band_setting));
}

static void eq_set_default(void* setting, void* defaultval)
{
    memcpy(setting, defaultval, sizeof(struct eq_band_setting));
}

#ifdef HAVE_PLAY_FREQ
static const char* formatter_freq_unit_0_is_auto(char *buffer, size_t buffer_size,
                                    int value, const char *unit)
{
    if (value == 0)
        return str(LANG_AUTO);
    else
        return db_format(buffer, buffer_size, value / 100, unit);
}

static int32_t getlang_freq_unit_0_is_auto(int value, int unit)
{
    if (value == 0) {
        return LANG_AUTO;
    } else {
        talk_value_decimal(value, unit, 3, false);
        return -1;
    }
}

static void playback_frequency_callback(int sample_rate_hz)
{
    if (pcm_current_sink() == PCM_SINK_BUILTIN)
        audio_set_playback_frequency(sample_rate_hz);
}
#endif /* HAVE_PLAY_FREQ */

#ifdef HAVE_ALBUMART
/* Now Playing and the pane drawn again with it, or without */
static void cover_caution_changed(bool on)
{
    (void)on;
    skin_request_full_update(WPS);
    skin_request_full_update(CUSTOM_STATUSBAR);
}

static void albumart_callback(int mode)
{
    set_albumart_mode(mode);
#ifdef HAVE_TAGCACHE
    /* none in lists either with it off, nor their memory */
    list_covers_apply();
#endif
    /* nor the menus' sharp one's */
    menu_cover_memory();
}
#endif

/* the music at once, as its value is chosen */
static void sound_check_changed(int value)
{
    (void)value;
    replaygain_update();
    dsp_change_heard_now(NULL);
}

static const char* formatter_sound_check(char *buffer, size_t buffer_size,
                                         int val, const char *unit)
{
    (void) buffer;
    (void) buffer_size;
    (void) unit;
    return str(sound_check_lang(val));
}

static int32_t getlang_sound_check(int value, int unit)
{
    (void) unit;
    return sound_check_lang(value);
}

#ifdef HAVE_PITCHCONTROL
static void podcast_speed_changed(int value)
{
    (void)value;
    audio_rate_changed(1);
}

static void audiobook_speed_changed(int value)
{
    (void)value;
    audio_rate_changed(2);
}

static void music_pitch_changed(int value)
{
    (void)value;
    audio_rate_changed(0);
}

/* "Normal", "85%" */
static const char *formatter_music_pitch(char *buffer, size_t buffer_size,
                                         int val, const char *unit)
{
    (void)unit;
    return music_pitch_name(val, buffer, buffer_size);
}

static int32_t getlang_music_pitch(int value, int unit)
{
    return value == 100 ? LANG_AUDIOBOOK_NORMAL : TALK_ID(value, unit);
}
#endif

static void shuffle_playlist_callback(int mode)
{
    struct playlist_info *playlist = playlist_get_current();
    /* Sound Check's Albums takes the new shuffle as the next song not yet
       begun starts (codec_thread.c), not in the middle of this one but for a
       seek that decodes it again; a queued next song the codec has begun,
       which the reorder keeps next (playback.c), plays in the old mode */
    if (playlist->started
        && (audio_status() & AUDIO_STATUS_PLAY) == AUDIO_STATUS_PLAY)
    {
        /* a show's episodes and a book's parts stay in order; a list in
           the mode already, as one just started by it, stays as it is */
        if (mode != playlist->shuffled
            && (mode == SHUFFLE_OFF || !tagtree_queue_in_order()))
            playlist_reorder(mode);
    }
    iap_on_shuffle_state(mode);
}

static void repeat_mode_callback(int repeat)
{
    (void)repeat;
    if ((audio_status() & AUDIO_STATUS_PLAY) == AUDIO_STATUS_PLAY)
    {
        audio_flush_and_reload_tracks();
    }
    iap_on_repeat_state(repeat);
}

static void treesort_callback(int value)
{
    (void) value;
    reload_directory();
}

#ifdef HAVE_QUICKSCREEN
static void qs_load_from_cfg(void *var, char *value)
{
    const struct settings_list **item = var;

    if (*value == '-')
        *item = NULL;
    else
        *item = find_setting_by_cfgname(value);
}

static char* qs_write_to_cfg(void *var, char *buf, int buf_len)
{
    const struct settings_list *setting = *(const struct settings_list **)var;

    strmemccpy(buf, setting ? setting->cfg_name : "-", buf_len);
    return buf;
}

static bool qs_is_changed(void* var, void* defaultval)
{
    const struct settings_list *defaultsetting = find_setting(defaultval);

    return var != defaultsetting;
}

static void qs_set_default(void* var, void* defaultval)
{
    *(const struct settings_list **)var = find_setting(defaultval);
}
#endif

#ifdef HAVE_TOUCHSCREEN
static void tsc_load_from_cfg(void* setting, char*value)
{
    struct touchscreen_parameter *var = (struct touchscreen_parameter*) setting;

    /* Replacement for sscanf(value, "%d ..., &var->A, ...); */
    int vals[7], count = 0;
    while(*value != 0 && count < 7)
    {
        if(isspace(*value))
            value++;
        else
        {
            vals[count++] = atoi(value);
            while(!isspace(*value))
                value++;
        }
    }
    var->A = vals[0];
    var->B = vals[1];
    var->C = vals[2];
    var->D = vals[3];
    var->E = vals[4];
    var->F = vals[5];
    var->divider = vals[6];
}

static char* tsc_write_to_cfg(void* setting, char*buf, int buf_len)
{
    const struct touchscreen_parameter *var = (const struct touchscreen_parameter*) setting;
    snprintf(buf, buf_len, "%d %d %d %d %d %d %d", var->A, var->B, var->C, var->D, var->E, var->F, var->divider);
    return buf;
}
static bool tsc_is_changed(void* setting, void* defaultval)
{
    return memcmp(setting, defaultval, sizeof(struct touchscreen_parameter)) != 0;
}
static void tsc_set_default(void* setting, void* defaultval)
{
    memcpy(setting, defaultval, sizeof(struct touchscreen_parameter));
}

static void list_kinetic_load_from_cfg(void *setting, char *value)
{
    struct list_kinetic_scroll_settings *param = setting;
    long vals[4] = { 0, 0, 0 };
    int count = 0;

    while (*value && count < 3)
    {
        while (isspace (*value))
            value++;

        int num = atoi(value);
        while (!isspace(*value))
            value++;

        if (count == 2)
            /* delay in milliseconds */
            vals[count] = HZ * num / 1000;
        else
        {
            /* polynomial coefficients in 1/100th scale */
            int sign = 1;
            if (num < 0)
            {
                num = -num;
                sign = -1;
            }

            int frac = num % 100;
            num /= 100;

            num <<= LIST_KINETIC_FRACBITS;
            frac <<= LIST_KINETIC_FRACBITS;
            vals[count] = num + fp_div(frac, 100, LIST_KINETIC_FRACBITS);
            vals[count] *= sign;
        }

        count++;
    }

    param->a1 = vals[0];
    param->a0 = vals[1];
    param->delay = vals[2];
}

static char *list_kinetic_write_to_cfg(void *setting, char *buf, int buf_len)
{
    struct list_kinetic_scroll_settings *param = setting;
    long vals[2] = { param->a1, param->a0 };

    for (int i = 0; i < 2; ++i)
    {
        long num = vals[i] >> LIST_KINETIC_FRACBITS;
        long frac = vals[i] - (num << LIST_KINETIC_FRACBITS);
        vals[i] = (num * 100) + (frac * 100) / (1 << LIST_KINETIC_FRACBITS);
    }

    snprintf(buf, buf_len, "%ld %ld %ld",
             vals[0], vals[1], 1000 * param->delay / HZ);
    return buf;
}

static bool list_kinetic_is_default(void *setting, void *defaultval)
{
    return memcmp(setting, defaultval, sizeof(struct list_kinetic_scroll_settings)) != 0;
}
static void list_kinetic_set_default(void *setting, void *defaultval)
{
    memcpy(setting, defaultval, sizeof(struct list_kinetic_scroll_settings));
}
#endif

static void start_in_callback(int var)
{
    if (var - 2 == GO_TO_PLUGIN)
        open_plugin_browse(ID2P(LANG_START_SCREEN));
}

/* The volume by the share of the volume bar it fills rather than in dB, Night Mode's
   as Volume Limit's was before its steps of 1%: Off at the top, then 95% down to 5%
   in steps of 5, each a whole dB of the bar's curve on the codec's scale. The bar's
   own steps between these are the curve's (volume_of_step() in misc.c): a value off
   the curve made a step up quieter. NIGHT_VOLUME_DEFAULT is the 60% one */
#ifdef HAVE_WM8975
/* the WM8975's scale of -74 to 0 dB (iPod Photo/Color), the curve as the target's
   fixed point has it */
const int volume_steps[VOLUME_STEPS] = {
    0, -1, -3, -4, -6, -7, -9, -10, -12, -14, -17, -19, -22, -25, -28, -32, -37, -42,
    -49, -59
};
#define NIGHT_VOLUME_DEFAULT -12
#elif defined(HAVE_CS42L55)
/* the CS42L55's scale of -60 to +12 dB (iPod Classic), the whole dB nearest the
   exact curve on it: with the Video's table, its fixed points every 5% were
   off this curve by up to 14 dB, the volume dropping there and rising again as
   the wheel went up */
const int volume_steps[VOLUME_STEPS] = {
    12, 11, 9, 8, 7, 5, 3, 2, 0, -2, -4, -7, -10, -12, -16, -20, -24, -29, -36,
    -46
};
#define NIGHT_VOLUME_DEFAULT 0
/* the top of Night Mode's saved limit and volume (night old limit, night old
   volume), which a config's load clamps to: +12 dB is Volume Limit Off */
#define NIGHT_OLD_DB_MAX 12
#else
/* the WM8758's scale of -90 to 0 dB (iPod Video), the whole dB nearest the exact
   curve: the fixed point's but at 10%, -53 against -54, and still rising there */
const int volume_steps[VOLUME_STEPS] = {
    0, -1, -3, -4, -6, -7, -9, -11, -13, -15, -17, -20, -23, -26, -30, -34, -39, -45,
    -53, -66
};
#define NIGHT_VOLUME_DEFAULT -13
#endif
#ifndef NIGHT_OLD_DB_MAX
#define NIGHT_OLD_DB_MAX 6
#endif

/* Volume limiter: "volume limit: -8,73", its volume in dB and its step of the
   volume bar (volume_limit_step), as several steps near the top share one dB.
   A firmware before them reads the dB */
static void volume_limit_load_from_cfg(void* var, char*value)
{
    const int volume = atoi(value);
    const char *comma = strchr(value, ',');
    const int step = comma ? atoi(comma + 1) : 0;
    if (step > 0 && step < VOLUME_LIMIT_NONE && volume_limit_volume(step) == volume)
    {
        *(int*)var = volume;
        global_settings.volume_limit_step = step;
        return;
    }
    /* a dB alone, as written before, of its own or over the top: the table's
       step nearest it, whose percentage is the step then */
    *(int*)var = volume_step_nearest(volume);
    global_settings.volume_limit_step = VOLUME_LIMIT_NONE; /* none of its own */
    global_settings.volume_limit_step = volume_limit_step();
}
static char* volume_limit_write_to_cfg(void* setting, char*buf, int buf_len)
{
    snprintf(buf, buf_len, "%d,%d", *(int*)setting, volume_limit_step());
    return buf;
}
static bool volume_limit_is_changed(void* setting, void* defaultval)
{
    (void)setting;
    (void)defaultval;
    return volume_limit_step() != VOLUME_LIMIT_NONE;
}
static void volume_limit_set_default(void* setting, void* defaultval)
{
    (void)defaultval;
    *(int*)setting = sound_max(SOUND_VOLUME);
    global_settings.volume_limit_step = VOLUME_LIMIT_NONE;
}

#if defined(HAVE_EROS_QN_CODEC)
static void hp_lo_select_apply(int arg)
{
    (void)arg;

    sound_settings_apply();
}
#endif

#endif /* __PCTOOL__ */

#if (CONFIG_BATTERY_MEASURE != 0)
/* the status lines drawn again whole, as the skins choose their viewports by
   it and those of the other choice would stay */
static void battery_percentage_changed(bool on)
{
    (void)on;
    skin_request_full_update(CUSTOM_STATUSBAR);
    skin_request_full_update(WPS);
}
#endif

#if CONFIG_KEYPAD == IPOD_4G_PAD && !defined(IPOD_MINI)
/* Wheel Sensitivity, at once */
static void wheel_sensitivity_changed(int sensitivity)
{
#ifndef SIMULATOR
    button_wheel_sensitivity(sensitivity);
#else
    (void)sensitivity;
#endif
}
#endif

const struct settings_list settings[] = {
/* system_status settings .resume.cfg */
    SYSTEM_STATUS_SOUND(F_NO_WRAP, volume, LANG_VOLUME, "volume", SOUND_VOLUME),
#ifdef HAVE_PITCHCONTROL
    SYSTEM_STATUS(F_SOUNDSETTING, resume_pitch, PITCH_SPEED_100, "pitch"),
    SYSTEM_STATUS(F_SOUNDSETTING, resume_speed, PITCH_SPEED_100, "speed"),
#endif
    SYSTEM_STATUS(0, resume_index,   -1,     "IDX"),
    SYSTEM_STATUS(0, resume_crc32,   -1,     "CRC"),
    SYSTEM_STATUS_TEXT_SETTING(0, resume_file, "resume file", "", NULL, NULL),
    SYSTEM_STATUS(0, resume_elapsed, -1,     "ELA"),
    SYSTEM_STATUS(0, resume_offset,  -1,     "OFF"),
    SYSTEM_STATUS(0, resume_modified, 0,     "PLM"),
    SYSTEM_STATUS(0, runtime,         0,     "CRT"),
    SYSTEM_STATUS(0, topruntime,      0,     "TRT"),
    SYSTEM_STATUS(0, last_screen,    -1,     "PVS"),
    SYSTEM_STATUS(0, last_browser,    0,     "BRS"),
/* sound settings */
    CUSTOM_SETTING(F_NO_WRAP, volume_limit, LANG_VOLUME_LIMIT,
                  NULL, "volume limit",
                  volume_limit_load_from_cfg, volume_limit_write_to_cfg,
                  volume_limit_is_changed, volume_limit_set_default),
    SOUND_SETTING(0, balance, LANG_BALANCE, "balance", SOUND_BALANCE),
/* Tone controls */
#ifdef AUDIOHW_HAVE_BASS
    SOUND_SETTING(F_NO_WRAP,bass, LANG_BASS, "bass", SOUND_BASS),
#endif
#ifdef AUDIOHW_HAVE_TREBLE
    SOUND_SETTING(F_NO_WRAP,treble, LANG_TREBLE, "treble", SOUND_TREBLE),
#endif
/* Hardware EQ tone controls */
#ifdef AUDIOHW_HAVE_EQ
/* Band gain is generic */
    SOUND_SETTING(F_NO_WRAP, hw_eq_bands[AUDIOHW_EQ_BAND1].gain,
                  LANG_HW_EQ_GAIN, "tone band1 gain", SOUND_EQ_BAND1_GAIN),
#ifdef AUDIOHW_HAVE_EQ_BAND2
    SOUND_SETTING(F_NO_WRAP, hw_eq_bands[AUDIOHW_EQ_BAND2].gain,
                  LANG_HW_EQ_GAIN, "tone band2 gain", SOUND_EQ_BAND2_GAIN),
#endif /* AUDIOHW_HAVE_EQ_BAND2 */
#ifdef AUDIOHW_HAVE_EQ_BAND3
    SOUND_SETTING(F_NO_WRAP, hw_eq_bands[AUDIOHW_EQ_BAND3].gain,
                  LANG_HW_EQ_GAIN, "tone band3 gain", SOUND_EQ_BAND3_GAIN),
#endif /* AUDIOHW_HAVE_EQ_BAND3 */
#ifdef AUDIOHW_HAVE_EQ_BAND4
    SOUND_SETTING(F_NO_WRAP, hw_eq_bands[AUDIOHW_EQ_BAND4].gain,
                  LANG_HW_EQ_GAIN, "tone band4 gain", SOUND_EQ_BAND4_GAIN),
#endif /* AUDIOHW_HAVE_EQ_BAND4 */
#ifdef AUDIOHW_HAVE_EQ_BAND5
    SOUND_SETTING(F_NO_WRAP, hw_eq_bands[AUDIOHW_EQ_BAND5].gain,
                  LANG_HW_EQ_GAIN, "tone band5 gain", SOUND_EQ_BAND5_GAIN),
#endif /* AUDIOHW_HAVE_EQ_BAND5 */
#ifdef HAVE_WM8978
    /* Frequencies vary with samplerate but at least the user has an idea
     * about the bands and it will be correct with normal playback rates. */
/* Band 1 */
    STRINGCHOICE_SETTING(F_SOUNDSETTING,
                         hw_eq_bands[AUDIOHW_EQ_BAND1].frequency,
                         LANG_HW_EQ_FREQUENCY, 0,"tone band1 frequency",
                         "80 Hz,105 Hz,135 Hz,175 Hz",
                         sound_set_hw_eq_band1_frequency, 4,
                         TALK_ID(80, UNIT_HERTZ), TALK_ID(105, UNIT_HERTZ),
                         TALK_ID(135, UNIT_HERTZ), TALK_ID(175, UNIT_HERTZ)),
/* Band 2 */
    STRINGCHOICE_SETTING(F_SOUNDSETTING,
                         hw_eq_bands[AUDIOHW_EQ_BAND2].frequency,
                         LANG_HW_EQ_FREQUENCY, 0,"tone band2 frequency",
                         "230 Hz,300 Hz,385 Hz,500 Hz",
                         sound_set_hw_eq_band2_frequency, 4,
                         TALK_ID(230, UNIT_HERTZ), TALK_ID(300, UNIT_HERTZ),
                         TALK_ID(385, UNIT_HERTZ), TALK_ID(500, UNIT_HERTZ)),
    CHOICE_SETTING(F_SOUNDSETTING, hw_eq_bands[AUDIOHW_EQ_BAND2].width,
                   LANG_HW_EQ_WIDTH, 0, "tone band2 width", "narrow,wide",
                   sound_set_hw_eq_band2_width, 2,
                   ID2P(LANG_HW_EQ_WIDTH_NARROW), ID2P(LANG_HW_EQ_WIDTH_WIDE)),
/* Band 3 */
    STRINGCHOICE_SETTING(F_SOUNDSETTING,
                         hw_eq_bands[AUDIOHW_EQ_BAND3].frequency,
                         LANG_HW_EQ_FREQUENCY, 0, "tone band3 frequency",
                         "650 Hz,850 Hz,1.1 kHz,1.4 kHz",
                         sound_set_hw_eq_band3_frequency, 4,
                         TALK_ID(650, UNIT_HERTZ), TALK_ID(850, UNIT_HERTZ),
                         TALK_ID_DECIMAL(11, 1, UNIT_KHZ),
                         TALK_ID_DECIMAL(14, 1, UNIT_KHZ)),
    CHOICE_SETTING(F_SOUNDSETTING,hw_eq_bands[AUDIOHW_EQ_BAND3].width,
                   LANG_HW_EQ_WIDTH, 0, "tone band3 width", "narrow,wide",
                   sound_set_hw_eq_band3_width, 2,
                   ID2P(LANG_HW_EQ_WIDTH_NARROW), ID2P(LANG_HW_EQ_WIDTH_WIDE)),
/* Band 4 */
    STRINGCHOICE_SETTING(F_SOUNDSETTING,
                         hw_eq_bands[AUDIOHW_EQ_BAND4].frequency,
                         LANG_HW_EQ_FREQUENCY, 0, "tone band4 frequency",
                         "1.8 kHz,2.4 kHz,3.2 kHz,4.1 kHz",
                         sound_set_hw_eq_band4_frequency, 4,
                         TALK_ID_DECIMAL(18, 1, UNIT_KHZ),
                         TALK_ID_DECIMAL(24, 1, UNIT_KHZ),
                         TALK_ID_DECIMAL(32, 1, UNIT_KHZ),
                         TALK_ID_DECIMAL(41, 1, UNIT_KHZ)),
    CHOICE_SETTING(F_SOUNDSETTING, hw_eq_bands[AUDIOHW_EQ_BAND4].width,
                   LANG_HW_EQ_WIDTH, 0, "tone band4 width", "narrow,wide",
                   sound_set_hw_eq_band4_width, 2,
                   ID2P(LANG_HW_EQ_WIDTH_NARROW), ID2P(LANG_HW_EQ_WIDTH_WIDE)),
/* Band 5 */
    STRINGCHOICE_SETTING(F_SOUNDSETTING,
                         hw_eq_bands[AUDIOHW_EQ_BAND5].frequency,
                         LANG_HW_EQ_FREQUENCY, 0, "tone band5 frequency",
                         "5.3 kHz,6.9 kHz,9.0 kHz,11.7 kHz",
                         sound_set_hw_eq_band5_frequency, 4,
                         TALK_ID_DECIMAL(53, 1, UNIT_KHZ),
                         TALK_ID_DECIMAL(69, 1, UNIT_KHZ),
                         TALK_ID_DECIMAL(90, 1, UNIT_KHZ),
                         TALK_ID_DECIMAL(117, 1, UNIT_KHZ)),
#endif /* HAVE_WM8978 */
#endif /* AUDIOHW_HAVE_EQ */
/* 3-d enhancement effect */
    CHOICE_SETTING(0, channel_config, LANG_CHANNEL_CONFIGURATION,
                   0,"channels",
                   "stereo,mono,custom,mono left,mono right,karaoke,swap",
                   sound_set_channels, 7,
                   ID2P(LANG_CHANNEL_STEREO), ID2P(LANG_CHANNEL_MONO),
                   ID2P(LANG_CHANNEL_CUSTOM), ID2P(LANG_CHANNEL_LEFT),
                   ID2P(LANG_CHANNEL_RIGHT), ID2P(LANG_CHANNEL_KARAOKE),
                   ID2P(LANG_CHANNEL_SWAP)),
    SOUND_SETTING(0, stereo_width, LANG_STEREO_WIDTH,
                  "stereo_width", SOUND_STEREO_WIDTH),
#ifdef AUDIOHW_HAVE_DEPTH_3D
    SOUND_SETTING(0,depth_3d, LANG_DEPTH_3D, "3-d enhancement",
                  SOUND_DEPTH_3D),
#endif

#ifdef AUDIOHW_HAVE_FILTER_ROLL_OFF
    CHOICE_SETTING(F_SOUNDSETTING, roll_off, LANG_FILTER_ROLL_OFF, 0,
#if defined(AUDIOHW_HAVE_ES9218_ROLL_OFF)
                   "roll_off", "linear fast,linear slow,minimum fast,minimum slow,apodizing 1,apodizing 2,hybrid fast,brick wall", sound_set_filter_roll_off,
                   8, ID2P(LANG_FILTER_LINEAR_FAST), ID2P(LANG_FILTER_LINEAR_SLOW), ID2P(LANG_FILTER_MINIMUM_FAST), ID2P(LANG_FILTER_MINIMUM_SLOW),
                   ID2P(LANG_FILTER_APODIZING_1), ID2P(LANG_FILTER_APODIZING_2), ID2P(LANG_FILTER_HYBRID_FAST), ID2P(LANG_FILTER_BRICK_WALL)),
#elif defined(AUDIOHW_HAVE_SHORT2_ROLL_OFF)
                   "roll_off", "sharp,slow,short sharp,short slow", sound_set_filter_roll_off,
                   4, ID2P(LANG_FILTER_SHARP), ID2P(LANG_FILTER_SLOW), ID2P(LANG_FILTER_SHORT_SHARP), ID2P(LANG_FILTER_SHORT_SLOW)),
#elif defined(AUDIOHW_HAVE_SS_ROLL_OFF)
                   "roll_off", "sharp,slow,short sharp,short slow,super slow", sound_set_filter_roll_off,
                   5, ID2P(LANG_FILTER_SHARP), ID2P(LANG_FILTER_SLOW), ID2P(LANG_FILTER_SHORT_SHARP), ID2P(LANG_FILTER_SHORT_SLOW), ID2P(LANG_FILTER_SUPER_SLOW)),
#elif defined(AUDIOHW_HAVE_SHORT_ROLL_OFF)
                   "roll_off", "sharp,slow,short,bypass", sound_set_filter_roll_off,
                   4, ID2P(LANG_FILTER_SHARP), ID2P(LANG_FILTER_SLOW), ID2P(LANG_FILTER_SHORT), ID2P(LANG_FILTER_BYPASS)),
#else
                   "roll_off", "sharp,slow", sound_set_filter_roll_off,
                   2, ID2P(LANG_FILTER_SHARP), ID2P(LANG_FILTER_SLOW)),
#endif
#endif

#ifdef AUDIOHW_HAVE_POWER_MODE
    CHOICE_SETTING(F_SOUNDSETTING, power_mode, LANG_DAC_POWER_MODE,
                   TARGET_DEFAULT_DAC_POWER_MODE,
                   "dac_power_mode", "high,low", sound_set_power_mode,
                   2, ID2P(LANG_DAC_POWER_HIGH), ID2P(LANG_DAC_POWER_LOW)),
#endif

    /* playback */
    /* "on" is Songs, as a config.cfg of before Albums has it */
    CHOICE_SETTING(F_CB_ON_SELECT_ONLY|F_CB_ONLY_IF_CHANGED, playlist_shuffle,
                   LANG_SHUFFLE, SHUFFLE_OFF, "shuffle", "off,on,albums",
                   shuffle_playlist_callback, 3,
                   ID2P(LANG_OFF), ID2P(LANG_SONGS), ID2P(LANG_ALBUMS)),

    /* as on a stock iPod */
    CHOICE_SETTING(F_CB_ON_SELECT_ONLY|F_CB_ONLY_IF_CHANGED, repeat_mode,
                   LANG_REPEAT, REPEAT_OFF, "repeat", "off,all,one",
                   repeat_mode_callback, 3,
                   ID2P(LANG_OFF), ID2P(LANG_ALL), ID2P(LANG_REPEAT_ONE)),
#ifdef HAVE_PLAY_FREQ
     TABLE_SETTING(F_SOUNDSETTING|F_CB_ON_SELECT_ONLY|F_CB_ONLY_IF_CHANGED,
                  play_frequency, LANG_FREQUENCY, 0, "playback frequency", "auto",
                  UNIT_KHZ, formatter_freq_unit_0_is_auto,
                  getlang_freq_unit_0_is_auto,
                  playback_frequency_callback,
#if HAVE_PLAY_FREQ >= 192
                  7,0,SAMPR_44,SAMPR_48,SAMPR_88,SAMPR_96,SAMPR_176,SAMPR_192),
#elif HAVE_PLAY_FREQ >= 96
                  5,0,SAMPR_44,SAMPR_48,SAMPR_88,SAMPR_96),
#elif HAVE_PLAY_FREQ >= 48
                  3,0,SAMPR_44,SAMPR_48),
#else
      #error "HAVE_PLAY_FREQ < 48???"
#endif
#endif /* HAVE_PLAY_FREQ */

#ifdef HAVE_ALBUMART
    CHOICE_SETTING(F_CB_ON_SELECT_ONLY|F_CB_ONLY_IF_CHANGED, album_art,
                   LANG_ALBUM_ART, 1, "album art",
                   "off,prefer embedded,prefer image file",
                   albumart_callback, 3,
                   ID2P(LANG_OFF), ID2P(LANG_PREFER_EMBEDDED),
                   ID2P(LANG_PREFER_IMAGE_FILE)),
    /* Settings > Appearance: a song whose picture isn't shown says why in
       the cover's place (cover_caution.h) */
    OFFON_SETTING(0, cover_caution, LANG_MISSING_COVERS_CAUTION, true,
                  "missing covers caution", cover_caution_changed),
#endif

    /* LCD */
#ifdef HAVE_LCD_CONTRAST
    /* its easier to leave this one un-macro()ed for the time being */
    { F_T_INT|F_DEF_ISFUNC|F_INT_SETTING, &global_settings.contrast,
        LANG_CONTRAST, FUNCTYPE(lcd_default_contrast), "contrast", {
            .int_setting = (struct int_setting[]) {
                { .option_callback = lcd_set_contrast,
                  .unit = UNIT_INT, .step = 1,
                  .min = MIN_CONTRAST_SETTING, .max = MAX_CONTRAST_SETTING,
                  .formatter = NULL, .get_talk_id = NULL }}}},
#endif
#ifdef HAVE_BACKLIGHT
    TABLE_SETTING_LIST(F_TIME_SETTING,
                    backlight_timeout, LANG_BACKLIGHT,
                    DEFAULT_BACKLIGHT_TIMEOUT, "backlight timeout",
                    "off", UNIT_SEC, formatter_backlight,
                    getlang_backlight, backlight_timeout_changed,
                    ARRAYLEN(backlight_timeouts), backlight_timeouts),
#if CONFIG_CHARGING
    OFFON_SETTING(0, backlight_always_on_charging,
                  LANG_BACKLIGHT_ALWAYS_ON_CHARGING, false,
                  "backlight always on when charging",
                  backlight_always_on_charging_changed),
#endif
    /* Stock by default, as Apple's firmware: with the screen dark a press
       acts at once and lights it. Wheel & Buttons ("any" in config.cfg, as
       before): the wheel and the buttons light it, a first press only that
       (bl_filter_first_keypress, on by default), Play working unseen
       (BACKLIGHT_FILTER_EXEMPT). Select & Menu: on Now Playing the wheel's
       volume, Play and the track buttons work with the screen dark and leave
       it dark */
    CHOICE_SETTING(0, wake_screen, LANG_WAKE_SCREEN, WAKE_STOCK,
                   "wake screen", "stock,any,select and menu", NULL, 3,
                   ID2P(LANG_WAKE_STOCK), ID2P(LANG_WAKE_ANY),
                   ID2P(LANG_WAKE_SELECT_MENU)),
    /* the menus and the lists go to Now Playing as the screen goes dark while
       music plays, or once it has been dark a while: the wheel is the volume
       there */
    CHOICE_SETTING(0, return_to_wps, LANG_RETURN_TO_WPS, RETURN_WPS_AT_OFF,
                   "return to now playing",
                   "no,screen off,10s,30s", NULL, 4,
                   ID2P(LANG_RETURN_WPS_NO), ID2P(LANG_RETURN_SCREEN_OFF),
                   ID2P(LANG_RETURN_10S), ID2P(LANG_RETURN_30S)),
#if CONFIG_CHARGING
    /* no row: settings_apply() sets it from the two above */
    TABLE_SETTING_LIST(F_TIME_SETTING,
                    backlight_timeout_plugged, LANG_BACKLIGHT_ON_WHEN_CHARGING,
                    DEFAULT_BACKLIGHT_TIMEOUT, "backlight timeout plugged",
                    "off", UNIT_SEC, formatter_backlight,
                    getlang_backlight, backlight_set_timeout_plugged,
                    ARRAYLEN(backlight_timeouts), backlight_timeouts),
#endif
#endif /* HAVE_BACKLIGHT */
#ifdef HAVE_LCD_INVERT
    BOOL_SETTING(0, invert, LANG_INVERT, false ,"invert", off_on,
                 LANG_INVERT_LCD_INVERSE, LANG_NORMAL, lcd_set_invert_display),
#endif
#ifdef HAVE_LCD_FLIP
    OFFON_SETTING(0, flip_display, LANG_FLIP_DISPLAY, false, "flip display",
                  NULL),
#endif
#ifdef HAVE_COMPOSITE_VIDEO_OUT
    CHOICE_SETTING(0, composite_video_output, LANG_COMPOSITE_VIDEO_OUTPUT,
                   VIDEOOUT_OFF, "composite video output", "off,auto,on",
                   settings_apply_videoout, 3,
                   ID2P(LANG_OFF), ID2P(LANG_AUTO), ID2P(LANG_ON)),
#endif
    /* display */
     CHOICE_SETTING(F_TEMPVAR|F_THEMESETTING, cursor_style, LANG_INVERT_CURSOR,
 #ifdef HAVE_LCD_COLOR
                    3, "selector type",
                    "pointer,bar (inverse),bar (color),bar (gradient)", NULL, 4,
                    ID2P(LANG_INVERT_CURSOR_POINTER),
                    ID2P(LANG_INVERT_CURSOR_BAR),
                    ID2P(LANG_INVERT_CURSOR_COLOR),
                    ID2P(LANG_INVERT_CURSOR_GRADIENT)),
 #else
                    1, "selector type", "pointer,bar (inverse)", NULL, 2,
                    ID2P(LANG_INVERT_CURSOR_POINTER),
                    ID2P(LANG_INVERT_CURSOR_BAR)),
 #endif
    CHOICE_SETTING(F_THEMESETTING|F_TEMPVAR|F_NEEDAPPLY, statusbar,
                  LANG_STATUS_BAR, DEFAULT_STATUSBAR, "statusbar","off,top,bottom",
                  NULL, 3, ID2P(LANG_OFF), ID2P(LANG_STATUSBAR_TOP),
                  ID2P(LANG_STATUSBAR_BOTTOM)),
#ifdef HAVE_REMOTE_LCD
    CHOICE_SETTING(F_THEMESETTING|F_TEMPVAR|F_NEEDAPPLY, remote_statusbar,
                  LANG_REMOTE_STATUSBAR, STATUSBAR_TOP, "remote statusbar","off,top,bottom",
                  NULL, 3, ID2P(LANG_OFF), ID2P(LANG_STATUSBAR_TOP),
                  ID2P(LANG_STATUSBAR_BOTTOM)),
#endif
    CHOICE_SETTING(F_THEMESETTING|F_TEMPVAR, scrollbar,
                  LANG_SCROLL_BAR, SCROLLBAR_DEFAULT, "scrollbar","off,left,right",
                  NULL, 3, ID2P(LANG_OFF), ID2P(LANG_LEFT), ID2P(LANG_RIGHT)),
    INT_SETTING(F_THEMESETTING, scrollbar_width, LANG_SCROLLBAR_WIDTH,
                SCROLLBAR_WIDTH_DEFAULT,
                "scrollbar width",UNIT_INT, 3, MAX(LCD_WIDTH/10,25), 1,
                NULL, NULL, NULL),
    /* only set by themes, there is no menu entry */
    INT_SETTING(F_THEMESETTING, list_text_padding, -1, DEFAULT_LIST_TEXT_PADDING,
                "list text padding", UNIT_PIXEL, 0, 32, 1,
                NULL, NULL, NULL),
#ifdef HAVE_TOUCHSCREEN
    TABLE_SETTING(F_THEMESETTING|F_ALLOW_ARBITRARY_VALS, list_line_padding, LANG_LIST_LINE_PADDING,
                  -1, "list padding", "auto,off", UNIT_PIXEL, list_pad_formatter,
                  list_pad_getlang, NULL, 16,
                  -1,0,2,4,6,8,10,12,16,20,24,28,32,38,44,50),
#endif
#if LCD_DEPTH > 1
    TABLE_SETTING(F_THEMESETTING|F_ALLOW_ARBITRARY_VALS, list_separator_height, LANG_LIST_SEPARATOR,
                  0, "list separator height", "auto,off", UNIT_PIXEL,
                  list_pad_formatter, list_pad_getlang, NULL, 15,
                  -1,0,1,2,3,4,5,7,9,11,13,16,20,25,30),
#ifdef HAVE_LCD_COLOR
    {F_T_INT|F_RGB|F_THEMESETTING ,&global_settings.list_separator_color,-1,
        INT(DEFAULT_THEME_SEPARATOR),"list separator color",UNUSED},
#endif
#endif
    CHOICE_SETTING(F_THEMESETTING, volume_type, LANG_VOLUME_DISPLAY, 0,
                   "volume display", graphic_numeric, NULL, 2,
                   ID2P(LANG_DISPLAY_GRAPHIC),
                   ID2P(LANG_DISPLAY_NUMERIC)),
    CHOICE_SETTING(F_THEMESETTING, battery_display, LANG_BATTERY_DISPLAY, 0,
                   "battery display", graphic_numeric, NULL, 2,
                   ID2P(LANG_DISPLAY_GRAPHIC), ID2P(LANG_DISPLAY_NUMERIC)),
    CHOICE_SETTING(0, timeformat, LANG_TIMEFORMAT, 0,
        "time format", "24hour,12hour", NULL, 2,
        ID2P(LANG_24_HOUR_CLOCK), ID2P(LANG_12_HOUR_CLOCK)),
    OFFON_SETTING(F_THEMESETTING,show_icons, LANG_SHOW_ICONS ,DEFAULT_SHOW_ICONS,"show icons", NULL),
    /* system */
#ifdef HAVE_IDLE_SLEEP
    /* the minutes until the sleep, which powers off after hours of it
       (powermgmt.c); 2 as on Apple's firmware */
    INT_SETTING(F_TIME_SETTING, poweroff, LANG_POWEROFF_IDLE, 2,
#else
    INT_SETTING(F_TIME_SETTING, poweroff, LANG_POWEROFF_IDLE, 10,
#endif
                "idle poweroff", UNIT_MIN, 0,60,1,
                formatter_time_unit_0_is_off, getlang_time_unit_0_is_off,
                set_poweroff_timeout),
    INT_SETTING(F_BANFROMQS, max_files_in_playlist,
                LANG_MAX_FILES_IN_PLAYLIST,
#ifdef HAVE_RW_LARGE_LIBRARY
                  /* The iPod Video, Photo and Classic play a whole library
                  like the stock iPod; the database writes its playlists to a
                  file and loads that, which is quick (tagtree.c) */
                  32000,
#elif CONFIG_CPU == PP5002 || CONFIG_CPU == PP5020 || CONFIG_CPU == PP5022
                  /** Slow CPU benefits greatly from building smaller playlists
                  On the iPod Mini 2nd gen, creating a playlist of 2000 entries takes around 10 seconds. */
                  2000,
#elif MEMORYSIZE > 1
                  10000,
#else
                  400,
#endif
                  "max files in playlist", UNIT_INT, 1000,
#ifdef HAVE_RW_LARGE_LIBRARY
                  /* by hand as far as a library raises it at boot, where
                     the setting is the least (tagcache_playlist_room()) */
                  65000,
#else
                  32000,
#endif
                  1000, NULL, NULL, NULL),
    INT_SETTING(F_BANFROMQS, max_files_in_dir, LANG_MAX_FILES_IN_DIR,
                MAX_FILES_IN_DIR_DEFAULT, "max files in dir", UNIT_INT,
                MAX_FILES_IN_DIR_STEP /* min */, MAX_FILES_IN_DIR_MAX,
                MAX_FILES_IN_DIR_STEP,
                NULL, NULL, NULL),
#ifdef HAVE_PERCEPTUAL_VOLUME
    /* by even shares of the volume bar, as its percentages show it, rather than by a dB
       a click, which took 24 clicks from 5% to nothing and 4% at the top: a hundred,
       each a step of the wheel half as far (button_wheel_fine), in two turns */
    CHOICE_SETTING(0, volume_adjust_mode, LANG_VOLUME_ADJUST_MODE,
                   VOLUME_ADJUST_PERCEPTUAL, "volume adjustment mode",
                   "direct,perceptual", NULL, 2,
                   ID2P(LANG_DIRECT), ID2P(LANG_PERCEPTUAL)),
    INT_SETTING_NOWRAP(0, volume_adjust_norm_steps, LANG_VOLUME_ADJUST_NORM_STEPS,
                       100, "perceptual volume step count", UNIT_INT,
                       MIN_NORM_VOLUME_STEPS, MAX_NORM_VOLUME_STEPS, 5,
                       NULL, NULL, NULL),
#endif
/* use this setting for user code even if there's no exchangable battery
 * support enabled */
#if BATTERY_CAPACITY_INC > 0
#if defined(IPOD_VIDEO) && !defined(SIMULATOR)
    /* its easier to leave this one un-macro()ed for the time being */
    { F_T_INT|F_DEF_ISFUNC|F_INT_SETTING, &global_settings.battery_capacity,
        LANG_BATTERY_CAPACITY, FUNCTYPE(battery_default_capacity),
        "battery capacity" , {
            .int_setting = (struct int_setting[]) {
                { .option_callback = set_battery_capacity,
                  .unit = UNIT_MAH, .step = BATTERY_CAPACITY_INC,
                  .min = BATTERY_CAPACITY_MIN, .max = BATTERY_CAPACITY_MAX,
                  .formatter = NULL, .get_talk_id = NULL }}}},
#else /* IPOD_VIDEO */
    INT_SETTING(0, battery_capacity, LANG_BATTERY_CAPACITY,
                BATTERY_CAPACITY_DEFAULT, "battery capacity", UNIT_MAH,
                BATTERY_CAPACITY_MIN, BATTERY_CAPACITY_MAX,
                BATTERY_CAPACITY_INC, NULL, NULL, set_battery_capacity),
#endif /* IPOD_VIDEO */
#endif
#ifdef HAVE_IDLE_SLEEP
    /* the hours of sleep on battery before it turns off, Auto by Battery
       Capacity (powermgmt.c); in Settings > General */
    CHOICE_SETTING(0, sleep_poweroff, LANG_SLEEP_POWEROFF, 0,
                   "power off after sleep", "auto,2h,6h,12h,24h,2d,never",
                   sleep_poweroff_apply, 7,
                   ID2P(LANG_AUTO), ID2P(LANG_SLEEP_POWEROFF_2H),
                   ID2P(LANG_SLEEP_POWEROFF_6H), ID2P(LANG_SLEEP_POWEROFF_12H),
                   ID2P(LANG_SLEEP_POWEROFF_24H), ID2P(LANG_SLEEP_POWEROFF_2D),
                   ID2P(LANG_NEVER)),
#endif
#if CONFIG_CHARGING
    OFFON_SETTING(0, car_adapter_mode,
                  LANG_CAR_ADAPTER_MODE, false, "car adapter mode", NULL),
    INT_SETTING_NOWRAP(0, car_adapter_mode_delay, LANG_CAR_ADAPTER_MODE_DELAY,
                5, "delay before resume", UNIT_SEC, 5, 30, 5,
                NULL, NULL, NULL),
#endif
#ifdef IPOD_ACCESSORY_PROTOCOL
    CHOICE_SETTING(0, serial_bitrate, LANG_SERIAL_BITRATE, 0, "serial bitrate",
                   "auto,9600,19200,38400,57600", iap_bitrate_set, 5, ID2P(LANG_SERIAL_BITRATE_AUTO),
           ID2P(LANG_SERIAL_BITRATE_9600),ID2P(LANG_SERIAL_BITRATE_19200),
           ID2P(LANG_SERIAL_BITRATE_38400),ID2P(LANG_SERIAL_BITRATE_57600)),
#endif
#ifdef HAVE_ACCESSORY_SUPPLY
    OFFON_SETTING(0, accessory_supply, LANG_ACCESSORY_SUPPLY,
                  true, "accessory power supply", accessory_supply_set),
#endif
#ifdef HAVE_LINEOUT_POWEROFF
    OFFON_SETTING(0, lineout_active, LANG_LINEOUT,
                  true, "lineout", lineout_set),
#endif
    /* tuner */
#if CONFIG_TUNER
    OFFON_SETTING(0, fm_force_mono, LANG_FM_MONO_MODE,
                  false, "force fm mono", toggle_mono_mode),
    SYSTEM_STATUS(0, last_frequency, 0, "PFQ"),
#endif
#if defined(HAVE_RDS_CAP) && defined(CONFIG_RTC)
    OFFON_SETTING(0, sync_rds_time, LANG_FM_SYNC_RDS_TIME, false, "sync_rds_time", NULL),
#endif

#ifdef HAVE_REMOTE_LCD
    /* remote lcd */
    INT_SETTING(0, remote_contrast, LANG_CONTRAST,
                DEFAULT_REMOTE_CONTRAST_SETTING, "remote contrast", UNIT_INT,
                MIN_REMOTE_CONTRAST_SETTING, MAX_REMOTE_CONTRAST_SETTING, 1,
                NULL, NULL, lcd_remote_set_contrast),
    BOOL_SETTING(0, remote_invert, LANG_INVERT, false ,"remote invert", off_on,
                 LANG_INVERT_LCD_INVERSE, LANG_NORMAL,
                 lcd_remote_set_invert_display),
    OFFON_SETTING(0,remote_flip_display, LANG_FLIP_DISPLAY,
                  false,"remote flip display", NULL),
    TABLE_SETTING_LIST(F_ALLOW_ARBITRARY_VALS, remote_backlight_timeout,
                  LANG_BACKLIGHT, 5,
                  "remote backlight timeout", off_on, UNIT_SEC,
                  formatter_time_unit_0_is_always, getlang_time_unit_0_is_always,
                  remote_backlight_set_timeout, 23, timeout_sec_common),
#if CONFIG_CHARGING
    TABLE_SETTING_LIST(F_ALLOW_ARBITRARY_VALS, remote_backlight_timeout_plugged,
                  LANG_BACKLIGHT_ON_WHEN_CHARGING, 10,
                  "remote backlight timeout plugged", off_on, UNIT_SEC,
                  formatter_time_unit_0_is_always, getlang_time_unit_0_is_always,
                  remote_backlight_set_timeout_plugged, 23, timeout_sec_common),
#endif
#ifdef HAVE_REMOTE_LCD_TICKING
    OFFON_SETTING(0, remote_reduce_ticking, LANG_REDUCE_TICKING,
                  false,"remote reduce ticking", NULL),
#endif
#endif

#ifdef HAVE_BACKLIGHT
    /* on: with the screen dark, the first press only lights it, as
       otherwise the centre button acted on a screen not yet seen */
    OFFON_SETTING(0, bl_filter_first_keypress,
                  LANG_BACKLIGHT_FILTER_FIRST_KEYPRESS, true,
                  "backlight filters first keypress", NULL),
#ifdef HAVE_REMOTE_LCD
    OFFON_SETTING(0, remote_bl_filter_first_keypress,
                  LANG_BACKLIGHT_FILTER_FIRST_KEYPRESS, false,
                  "backlight filters first remote keypress", NULL),
#endif
#endif /* HAVE_BACKLIGHT */

/** End of old RTC config block **/

#ifndef HAS_BUTTON_HOLD
    OFFON_SETTING(F_BANFROMQS, bt_selective_softlock_actions,
                  LANG_ACTION_ENABLED, false,
                  "No Screen Lock For Selected Actions", NULL),
    INT_SETTING(F_BANFROMQS, bt_selective_softlock_actions_mask,
                LANG_SOFTLOCK_SELECTIVE,
                0, "Selective Screen Lock Actions", UNIT_INT,
                0, 2048,2, NULL, NULL, NULL),
#endif /* !HAS_BUTTON_HOLD */

#ifdef HAVE_BACKLIGHT
    OFFON_SETTING(0, caption_backlight, LANG_CAPTION_BACKLIGHT,
                  false, "caption backlight", NULL),

    OFFON_SETTING(F_BANFROMQS, bl_selective_actions,
                  LANG_ACTION_ENABLED, false,
                  "No Backlight On Selected Actions", NULL),

    INT_SETTING(F_BANFROMQS, bl_selective_actions_mask,
                LANG_BACKLIGHT_SELECTIVE,
                0, "Selective Backlight Actions", UNIT_INT,
                0, 2048,2, NULL, NULL, NULL),
#ifdef HAVE_REMOTE_LCD
    OFFON_SETTING(0, remote_caption_backlight, LANG_CAPTION_BACKLIGHT,
                  false, "remote caption backlight", NULL),
#endif
#ifdef HAVE_BACKLIGHT_BRIGHTNESS
    INT_SETTING(F_NO_WRAP, brightness, LANG_BRIGHTNESS,
                DEFAULT_BRIGHTNESS_SETTING, "brightness",UNIT_INT,
                MIN_BRIGHTNESS_SETTING, MAX_BRIGHTNESS_SETTING, 1,
                formatter_brightness, getlang_brightness,
                backlight_set_brightness),
    /* Select and Menu together: the brightness strip (brightness_strip.h) */
    OFFON_SETTING(0, brightness_shortcut, LANG_BRIGHTNESS_SHORTCUT, false,
                  "brightness shortcut", NULL),
#endif
#ifdef HAVE_LCD_TINT
    /* Settings > Display's, all the time, from its list of Off and 10 to
       100 %; Night Mode's own below is in effect over it while the mode is
       on and it isn't Off. A value not in the list reads as Off */
    TABLE_SETTING(F_BANFROMQS, night_shift, LANG_NIGHT_SHIFT, NIGHT_SHIFT_OFF,
                  "night shift", "off", UNIT_PERCENT, formatter_night_shift,
                  getlang_night_shift, night_shift_changed, 11,
                  0, 10, 20, 30, 40, 50, 60, 70, 80, 90, 100),
#endif
    OFFON_SETTING(0, dark_theme, LANG_DARK_THEME, false, "dark theme", dark_theme_changed),
    OFFON_SETTING(0, night_mode, LANG_NIGHT_MODE, false, "night mode", night_mode_changed),
    OFFON_SETTING(0, night_dark, LANG_DARK_THEME, true, "night dark theme",
                  night_action_changed),
    OFFON_SETTING(0, night_silent, LANG_NIGHT_SILENT, true, "night silent wheel",
                  night_action_changed),
#ifdef HAVE_BACKLIGHT_BRIGHTNESS
    OFFON_SETTING(0, night_dim, LANG_NIGHT_DIM, true, "night dim", night_action_changed),
    INT_SETTING(F_NO_WRAP, night_brightness, LANG_BRIGHTNESS, 8, "night brightness", UNIT_INT,
                MIN_BRIGHTNESS_SETTING, MAX_BRIGHTNESS_SETTING, 1,
                formatter_brightness, getlang_brightness,
                night_brightness_changed),
#endif
#ifdef HAVE_LCD_TINT
    /* from its list in Night Mode's menu, the row that alone shows it */
    TABLE_SETTING(F_BANFROMQS, night_night_shift, LANG_NIGHT_SHIFT, NIGHT_SHIFT_OFF,
                  "night night shift", "off", UNIT_PERCENT, formatter_night_shift,
                  getlang_night_shift, night_night_shift_changed, 11,
                  0, 10, 20, 30, 40, 50, 60, 70, 80, 90, 100),
#endif
    OFFON_SETTING(0, night_limit, LANG_NIGHT_LIMIT, true, "night limit", night_action_changed),
    /* by the volume bar's table of 5% (volume_steps), without its Off */
    TABLE_SETTING_LIST(F_NO_WRAP, night_volume, LANG_NIGHT_VOLUME, NIGHT_VOLUME_DEFAULT,
                       "night volume",
                       NULL, UNIT_INT, formatter_volume_step, NULL, NULL,
                       VOLUME_STEPS - 1, volume_steps + 1),
    /* Automatic, as Night Mode's first row shows it (night_mode_choice()) */
    OFFON_SETTING(F_BANFROMQS, night_schedule, LANG_NIGHT_MODE, false, "night schedule",
                  night_schedule_changed),
    INT_SETTING(0, night_start, LANG_NIGHT_STARTS, 22 * 60, "night start", UNIT_INT,
                0, 24 * 60 - 5, 5, night_time_format, NULL, NULL),
    INT_SETTING(0, night_end, LANG_NIGHT_ENDS, 7 * 60, "night end", UNIT_INT,
                0, 24 * 60 - 5, 5, night_time_format, NULL, NULL),
    OFFON_SETTING(F_BANFROMQS, night_was_in, LANG_NIGHT_MODE, false, "night was in", NULL),
    INT_SETTING(F_BANFROMQS, night_seen, LANG_NIGHT_MODE, 0, "night seen", UNIT_INT,
                0, 0x7fffffff, 1, NULL, NULL, NULL),
    INT_SETTING(F_BANFROMQS, night_changed, LANG_NIGHT_MODE, 0, "night changed", UNIT_INT,
                0, 15, 1, NULL, NULL, NULL),
    INT_SETTING(F_BANFROMQS, night_old_keyclick, LANG_NIGHT_MODE, 0, "night old keyclick",
                UNIT_INT, 0, 3, 1, NULL, NULL, NULL),
    OFFON_SETTING(F_BANFROMQS, night_old_keyclick_hw, LANG_NIGHT_MODE, false,
                  "night old hardware keyclick", NULL),
    INT_SETTING(F_BANFROMQS, night_old_brightness, LANG_NIGHT_MODE, 0, "night old brightness",
                UNIT_INT, 0, 255, 1, NULL, NULL, NULL),
    INT_SETTING(F_BANFROMQS, night_old_limit, LANG_NIGHT_MODE, 0, "night old limit", UNIT_DB,
                -90, NIGHT_OLD_DB_MAX, 1, NULL, NULL, NULL),
    INT_SETTING(F_BANFROMQS, night_old_volume, LANG_NIGHT_MODE, 0, "night old volume", UNIT_DB,
                -90, NIGHT_OLD_DB_MAX, 1, NULL, NULL, NULL),
    INT_SETTING(F_BANFROMQS, night_old_limit_step, LANG_NIGHT_MODE, VOLUME_LIMIT_NONE,
                "night old limit step", UNIT_INT, 1, VOLUME_LIMIT_NONE, 1, NULL, NULL, NULL),
#if defined(HAVE_ALBUMART) && (LCD_DEPTH >= 16)
    CHOICE_SETTING(0, cover_colours, LANG_COVER_COLOURS, 0, "cover colours",
                   "off,on,screen,fill", cover_palette_set_mode, 4, ID2P(LANG_OFF),
                   ID2P(LANG_COVER_TEXT), ID2P(LANG_COVER_SCREEN),
                   ID2P(LANG_COVER_FILL)),
    /* the battery's charge keeps its green, or red when low, by default: it
       says how full it is, and a user took the cover's for a fault */
    CHOICE_SETTING(0, status_icons, LANG_STATUS_ICONS, STATUS_ICONS_BATTERY, "status icons",
                   "cover,battery,own", NULL, 3, ID2P(LANG_COVER_COLOURS),
                   ID2P(LANG_STATUS_ICONS_BATTERY), ID2P(LANG_STATUS_ICONS_OWN)),
    OFFON_SETTING(0, angled_cover, LANG_ANGLED_COVER, false, "angled cover", NULL),
#endif
    /* a song's stars and its format on Now Playing: the themes' skins ask
       for these by name, so every build has them. Stars only once the song
       is rated, as on a stock iPod */
    CHOICE_SETTING(0, np_rating, LANG_NP_RATING, 1, "now playing rating",
                   "always,rated,never", NULL, 3, ID2P(LANG_ALWAYS),
                   ID2P(LANG_NP_RATING_RATED), ID2P(LANG_NEVER)),
    /* the wheel in Now Playing's rating view: by half stars, or by whole
       ones as on a stock iPod */
    OFFON_SETTING(0, half_stars, LANG_HALF_STARS, false, "half stars", NULL),
    OFFON_SETTING(0, np_format, LANG_NP_FORMAT, false, "now playing format", NULL),
    /* and the level under the volume bar as the volume changes (%nv); off,
       the bar alone, as on a stock iPod */
    OFFON_SETTING(0, volume_number, LANG_VOLUME_NUMBER, false,
                  "now playing volume number", NULL),
    /* backlight fading: none on the Video, the light on and off at once as
       on a stock iPod. No row; settings_apply() puts a config's value back
       to 0 (reset_hidden_settings()) */
#if defined(HAVE_BACKLIGHT_FADING_INT_SETTING)
    TABLE_SETTING_LIST(F_TIME_SETTING | F_ALLOW_ARBITRARY_VALS, backlight_fade_in,
                  LANG_BACKLIGHT_FADE_IN, 0, "backlight fade in", "off",
                  UNIT_MS, formatter_time_unit_0_is_off, getlang_time_unit_0_is_off,
                  backlight_set_fade_in, 7, backlight_fade),
    TABLE_SETTING_LIST(F_TIME_SETTING | F_ALLOW_ARBITRARY_VALS, backlight_fade_out,
                  LANG_BACKLIGHT_FADE_OUT, 0, "backlight fade out", "off",
                  UNIT_MS, formatter_time_unit_0_is_off,
                  getlang_time_unit_0_is_off,
                  backlight_set_fade_out, 10, backlight_fade),
#elif defined(HAVE_BACKLIGHT_FADING_BOOL_SETTING)
    OFFON_SETTING(0, backlight_fade_in, LANG_BACKLIGHT_FADE_IN,
                    true, "backlight fade in", backlight_set_fade_in),
    OFFON_SETTING(0, backlight_fade_out, LANG_BACKLIGHT_FADE_OUT,
                    true, "backlight fade out", backlight_set_fade_out),
#endif
#endif /* HAVE_BACKLIGHT */
    INT_SETTING(F_PADTITLE, scroll_speed, LANG_SCROLL_SPEED, 9,"scroll speed",
                UNIT_INT, 0, 17, 1, NULL, NULL, lcd_scroll_speed),
    INT_SETTING(F_TIME_SETTING | F_PADTITLE, scroll_delay, LANG_SCROLL_DELAY,
                1000, "scroll delay", UNIT_MS, 0, 3000, 100,
                formatter_time_unit_0_is_off,
                getlang_time_unit_0_is_off, lcd_scroll_delay),
    INT_SETTING(0, bidir_limit, LANG_BIDIR_SCROLL, 50, "bidir limit",
                UNIT_PERCENT, 0, 200, 25, NULL, NULL, lcd_bidir_scroll),
#ifdef HAVE_REMOTE_LCD
    INT_SETTING(0, remote_scroll_speed, LANG_SCROLL_SPEED, 9,
                "remote scroll speed", UNIT_INT, 0,17, 1,
                NULL, NULL, lcd_remote_scroll_speed),
    INT_SETTING(0, remote_scroll_step, LANG_SCROLL_STEP, 6,
                "remote scroll step", UNIT_PIXEL, 1, LCD_REMOTE_WIDTH, 1, NULL,
                NULL, lcd_remote_scroll_step),
    INT_SETTING(F_TIME_SETTING, remote_scroll_delay, LANG_SCROLL_DELAY, 1000,
                "remote scroll delay", UNIT_MS, 0, 3000, 100,
                formatter_time_unit_0_is_off, getlang_time_unit_0_is_off,
                lcd_remote_scroll_delay),
    INT_SETTING(0, remote_bidir_limit, LANG_BIDIR_SCROLL, 50,
                "remote bidir limit", UNIT_PERCENT, 0, 200, 25, NULL, NULL,
                lcd_remote_bidir_scroll),
#endif
    OFFON_SETTING(0, offset_out_of_view, LANG_SCREEN_SCROLL_VIEW,
                  false, "Screen Scrolls Out Of View", NULL),
    OFFON_SETTING(0, disable_mainmenu_scrolling, LANG_DISABLE_MAINMENU_SCROLLING,
                  false, "Disable main menu scrolling", NULL),
    INT_SETTING(F_PADTITLE, scroll_step, LANG_SCROLL_STEP, 6, "scroll step",
                UNIT_PIXEL, 1, LCD_WIDTH, 1, NULL, NULL, lcd_scroll_step),
    INT_SETTING(F_PADTITLE, screen_scroll_step, LANG_SCREEN_SCROLL_STEP, 16,
                "screen scroll step", UNIT_PIXEL, 1, LCD_WIDTH, 1, NULL, NULL, NULL),
    OFFON_SETTING(0,scroll_paginated,LANG_SCROLL_PAGINATED,
                  false,"scroll paginated",NULL),
    /* off: lists stop at their ends, as on a stock iPod */
    OFFON_SETTING(0,list_wraparound,LANG_LIST_WRAPAROUND,
                  false,"list wraparound",NULL),
    CHOICE_SETTING(0, list_order, LANG_LIST_ORDER,
#if defined(HAVE_SCROLLWHEEL) && !defined(FIIO_M3K)
                   1,
#else
                   0,
#endif
                   /* values are defined by the enum in option_select.h */
                   "list order", "descending,ascending",
                   NULL, 2, ID2P(LANG_DESCENDING), ID2P(LANG_ASCENDING)),
#ifdef HAVE_LCD_COLOR

    {F_T_INT|F_RGB|F_THEMESETTING ,&global_settings.fg_color,-1,
        INT(DEFAULT_THEME_FOREGROUND),"foreground color",UNUSED},
    {F_T_INT|F_RGB|F_THEMESETTING ,&global_settings.bg_color,-1,
        INT(DEFAULT_THEME_BACKGROUND),"background color",UNUSED},
    {F_T_INT|F_RGB|F_THEMESETTING ,&global_settings.lss_color,-1,
        INT(DEFAULT_THEME_SELECTOR_START),"line selector start color",UNUSED},
    {F_T_INT|F_RGB|F_THEMESETTING ,&global_settings.lse_color,-1,
        INT(DEFAULT_THEME_SELECTOR_END),"line selector end color",UNUSED},
    {F_T_INT|F_RGB|F_THEMESETTING ,&global_settings.lst_color,-1,
        INT(DEFAULT_THEME_SELECTOR_TEXT),"line selector text color",UNUSED},
    /* only set by themes, there is no menu entry */
    OFFON_SETTING(F_THEMESETTING, list_selector_bevel, -1,
                  DEFAULT_LIST_SELECTOR_STYLE, "line selector bevel", NULL),
    /* only set by themes, there is no menu entry */
    OFFON_SETTING(F_THEMESETTING, list_selector_chevron, -1,
                  DEFAULT_LIST_SELECTOR_STYLE,
                  "line selector chevron", NULL),

#endif
    /* more playback */
    OFFON_SETTING(0,play_selected,LANG_PLAY_SELECTED,true,"play selected",NULL),
    CHOICE_SETTING(0, single_mode, LANG_SINGLE_MODE, 0,
                  "single mode",
                  "off,track,album,album artist,artist,composer,work,genre,playlist",
                  NULL, 9,
                  ID2P(LANG_OFF),
                  ID2P(LANG_TRACK),
                  ID2P(LANG_ID3_ALBUM),
                  ID2P(LANG_ID3_ALBUMARTIST),
                  ID2P(LANG_ID3_ARTIST),
                  ID2P(LANG_ID3_COMPOSER),
                  ID2P(LANG_ID3_GROUPING),
                  ID2P(LANG_ID3_GENRE),
                  ID2P(LANG_PLAYLIST)
                  ),
    OFFON_SETTING(0,party_mode,LANG_PARTY_MODE,false,"party mode",NULL),
    OFFON_SETTING(0,fade_on_stop,LANG_FADE_ON_STOP,true,"volume fade",NULL),
    INT_SETTING(F_TIME_SETTING, ff_rewind_min_step, LANG_FFRW_STEP, 1,
                "scan min step", UNIT_SEC, 1, 60, 1, NULL, NULL, NULL),
    CHOICE_SETTING(0, ff_rewind_accel, LANG_FFRW_ACCEL, 2,
                   "seek acceleration", "very fast,fast,normal,slow,very slow", NULL, 5,
                   ID2P(LANG_VERY_FAST), ID2P(LANG_FAST), ID2P(LANG_NORMAL),
                   ID2P(LANG_SLOW) , ID2P(LANG_VERY_SLOW)),
#if defined(HAVE_DISK_STORAGE)
    TABLE_SETTING(F_TIME_SETTING | F_ALLOW_ARBITRARY_VALS, buffer_margin,
                  LANG_MP3BUFFER_MARGIN, 5, "antiskip", NULL, UNIT_SEC,
                  NULL, NULL,
                  NULL,8, 5,15,30,60,120,180,300,600),
#endif
    /* disk */
#ifdef HAVE_DISK_STORAGE
    INT_SETTING(F_TIME_SETTING, disk_spindown, LANG_SPINDOWN, 5, "disk spindown",
                    UNIT_SEC, 3, 254, 1, NULL, NULL, STORAGE_FUNCTION(spindown)),
#endif /* HAVE_DISK_STORAGE */
    /* browser */
    TEXT_SETTING(0, start_directory, "start directory", "/", NULL, NULL),
    SYSTEM_STATUS_TEXT_SETTING(0, browse_last_folder, "last folder", "/", NULL, NULL),
    OFFON_SETTING(0, keep_directory, LANG_KEEP_DIRECTORY, false, "keep directory", NULL),

    CHOICE_SETTING(0, dirfilter, LANG_FILTER, SHOW_SUPPORTED, "show files",
                   "all,supported,music,playlists", NULL, 4, ID2P(LANG_ALL),
                   ID2P(LANG_FILTER_SUPPORTED), ID2P(LANG_FILTER_MUSIC),
                   ID2P(LANG_PLAYLISTS)),
    /* file sorting */
    OFFON_SETTING(0, sort_case, LANG_SORT_CASE, false, "sort case", NULL),
    CHOICE_SETTING(0, sort_dir, LANG_SORT_DIR, 0 ,
                   "sort dirs", "alpha,oldest,newest", treesort_callback, 3,
                   ID2P(LANG_SORT_ALPHA), ID2P(LANG_SORT_DATE),
                   ID2P(LANG_SORT_DATE_REVERSE)),
    CHOICE_SETTING(0, sort_file, LANG_SORT_FILE, 0 ,
                   "sort files", "alpha,oldest,newest,type", treesort_callback, 4,
                   ID2P(LANG_SORT_ALPHA), ID2P(LANG_SORT_DATE),
                   ID2P(LANG_SORT_DATE_REVERSE) , ID2P(LANG_SORT_TYPE)),
    CHOICE_SETTING(0, sort_playlists, LANG_SORT_PLAYLISTS, 0 ,
                   "sort playlists", "alpha,oldest,newest", treesort_callback, 3,
                   ID2P(LANG_SORT_ALPHA), ID2P(LANG_SORT_DATE),
                   ID2P(LANG_SORT_DATE_REVERSE)),
    CHOICE_SETTING(0, interpret_numbers, LANG_SORT_INTERPRET_NUMBERS, 1,
                    "sort interpret number", "digits,numbers",treesort_callback, 2,
                    ID2P(LANG_SORT_INTERPRET_AS_DIGIT),
                    ID2P(LANG_SORT_INTERPRET_AS_NUMBERS)),
    CHOICE_SETTING(0, show_filename_ext, LANG_SHOW_FILENAME_EXT, 3,
                   "show filename exts", "off,on,unknown,view_all", NULL , 4 ,
                   ID2P(LANG_OFF), ID2P(LANG_ON), ID2P(LANG_UNKNOWN_TYPES),
                   ID2P(LANG_EXT_ONLY_VIEW_ALL)),
    OFFON_SETTING(0,browse_current,LANG_FOLLOW,false,"follow playlist",NULL),
    OFFON_SETTING(0,playlist_viewer_icons,LANG_SHOW_ICONS,true,
                  "playlist viewer icons",NULL),
    /* songs by title, as Finder's file names are four random letters, and with
       no numbers, as the iPod's lists have none */
    OFFON_SETTING(0,playlist_viewer_indices,LANG_SHOW_INDICES,false,
                  "playlist viewer indices",NULL),
    CHOICE_SETTING(0, playlist_viewer_track_display, LANG_TRACK_DISPLAY,
                   PLAYLIST_VIEWER_ENTRY_SHOW_ID3_TITLE,
                   "playlist viewer track display",
                   "track name,full path,title and album from tags,title from tags",
                   NULL, 4, ID2P(LANG_DISPLAY_TRACK_NAME_ONLY),
                   ID2P(LANG_DISPLAY_FULL_PATH),ID2P(LANG_DISPLAY_TITLEALBUM_FROMTAGS),
                   ID2P(LANG_DISPLAY_TITLE_FROMTAGS)),
    CHOICE_SETTING(0, recursive_dir_insert, LANG_RECURSE_DIRECTORY , RECURSE_ON,
                   "recursive directory insert", off_on_ask, NULL , 3 ,
                   ID2P(LANG_OFF), ID2P(LANG_ON), ID2P(LANG_ASK)),
    /* bookmarks */
    CHOICE_SETTING(0, autocreatebookmark, LANG_BOOKMARK_SETTINGS_AUTOCREATE,
                   BOOKMARK_NO, "autocreate bookmarks",
                   "off,on,ask,recent only - on,recent only - ask", NULL, 5,
                   ID2P(LANG_SET_BOOL_NO), ID2P(LANG_SET_BOOL_YES),
                   ID2P(LANG_ASK), ID2P(LANG_BOOKMARK_SETTINGS_RECENT_ONLY_YES),
                   ID2P(LANG_BOOKMARK_SETTINGS_RECENT_ONLY_ASK)),
    OFFON_SETTING(0, autoupdatebookmark, LANG_BOOKMARK_SETTINGS_AUTOUPDATE,
                   false, "autoupdate bookmarks", NULL),
    CHOICE_SETTING(0, autoloadbookmark, LANG_BOOKMARK_SETTINGS_AUTOLOAD,
                   BOOKMARK_NO, "autoload bookmarks", off_on_ask, NULL, 3,
                   ID2P(LANG_SET_BOOL_NO), ID2P(LANG_SET_BOOL_YES),
                   ID2P(LANG_ASK)),
    CHOICE_SETTING(0, usemrb, LANG_BOOKMARK_SETTINGS_MAINTAIN_RECENT_BOOKMARKS,
                   BOOKMARK_NO, "use most-recent-bookmarks",
                   "off,on,unique only,one per track", NULL, 4, ID2P(LANG_SET_BOOL_NO),
                   ID2P(LANG_SET_BOOL_YES),
                   ID2P(LANG_BOOKMARK_SETTINGS_ONE_PER_PLAYLIST),
                   ID2P(LANG_BOOKMARK_SETTINGS_ONE_PER_TRACK)),
    /* peak meter */
    TABLE_SETTING_LIST(F_TIME_SETTING | F_ALLOW_ARBITRARY_VALS, peak_meter_clip_hold,
                  LANG_PM_CLIP_HOLD, 60, "peak meter clip hold", "eternal",
                  UNIT_SEC, formatter_time_unit_0_is_eternal,
                  getlang_time_unit_0_is_eternal, peak_meter_set_clip_hold,
                  31, &timeout_sec_common[1]), /* skip -1 entry */
    TABLE_SETTING(F_TIME_SETTING | F_ALLOW_ARBITRARY_VALS, peak_meter_hold,
                  LANG_PM_PEAK_HOLD, 500, "peak meter hold", off, UNIT_MS,
                  formatter_time_unit_0_is_off, getlang_time_unit_0_is_off,NULL,
                  18, 0,200,300,500,1000,2000,3000,4000,5000,6000,7000,8000,
                  9000,10000,15000,20000,30000,60000),
    INT_SETTING(0, peak_meter_release, LANG_PM_RELEASE, 8, "peak meter release",
                UNIT_PM_TICK, 1, 0x7e, 1, NULL, NULL,NULL),
    OFFON_SETTING(0,peak_meter_dbfs,LANG_PM_DBFS,true,"peak meter dbfs",NULL),
    {F_T_INT, &global_settings.peak_meter_min, LANG_PM_MIN,INT(60),
        "peak meter min", UNUSED},
    {F_T_INT, &global_settings.peak_meter_max, LANG_PM_MAX,INT(0),
        "peak meter max", UNUSED},
#ifdef HAVE_RECORDING
    OFFON_SETTING(0, peak_meter_clipcounter, LANG_PM_CLIPCOUNTER, false,
                  "peak meter clipcounter", NULL),
#endif /* HAVE_RECORDING */
    /* voice */
    OFFON_SETTING(F_TEMPVAR, talk_menu, LANG_VOICE_MENU, true, "talk menu", NULL),
    CHOICE_SETTING(0, talk_dir, LANG_VOICE_DIR, 0,
                   "talk dir", off_number_spell, NULL, 3,
                   ID2P(LANG_OFF), ID2P(LANG_VOICE_NUMBER),
                   ID2P(LANG_VOICE_SPELL)),
    OFFON_SETTING(F_TEMPVAR, talk_dir_clip, LANG_VOICE_DIR_TALK, false,
                  "talk dir clip", NULL),
    CHOICE_SETTING(0, talk_file, LANG_VOICE_FILE, 0,
                   "talk file", off_number_spell, NULL, 3,
                   ID2P(LANG_OFF), ID2P(LANG_VOICE_NUMBER),
                   ID2P(LANG_VOICE_SPELL)),
    OFFON_SETTING(F_TEMPVAR, talk_file_clip, LANG_VOICE_FILE_TALK, false,
                  "talk file clip", NULL),
    OFFON_SETTING(F_TEMPVAR, talk_filetype, LANG_VOICE_FILETYPE, false,
                  "talk filetype", NULL),
    OFFON_SETTING(F_TEMPVAR, talk_battery_level, LANG_TALK_BATTERY_LEVEL, false,
                  "Announce Battery Level", NULL),
    INT_SETTING(0, talk_mixer_amp, LANG_TALK_MIXER_LEVEL, 100,
        "talk mixer level", UNIT_PERCENT, 0, 100, 5, NULL, NULL, voice_set_mixer_level),

#ifdef HAVE_RECORDING
     /* recording */
    TABLE_SETTING(F_TIME_SETTING | F_ALLOW_ARBITRARY_VALS | F_RECSETTING,
                  rec_timesplit,
                  LANG_SPLIT_TIME, 0, "rec timesplit", off, UNIT_MIN,
                  formatter_time_unit_0_is_off, getlang_time_unit_0_is_off,NULL,
                  16, 0,5,10,15,30,60,74,80,120,240,360,480,600,720,1080,1440),
    STRINGCHOICE_SETTING(F_RECSETTING, rec_sizesplit, LANG_SPLIT_SIZE, 0,
                         "rec sizesplit",
                         "off,5MB,10MB,15MB,32MB,64MB,75MB,100MB,128MB,"
                         "256MB,512MB,650MB,700MB,1GB,1.5GB,1.75GB",
                         NULL, 16, LANG_OFF,
                         TALK_ID(5, UNIT_MB), TALK_ID(10, UNIT_MB),
                         TALK_ID(15, UNIT_MB), TALK_ID(32, UNIT_MB),
                         TALK_ID(64, UNIT_MB), TALK_ID(75, UNIT_MB),
                         TALK_ID(100, UNIT_MB), TALK_ID(128, UNIT_MB),
                         TALK_ID(256, UNIT_MB), TALK_ID(512, UNIT_MB),
                         TALK_ID(650, UNIT_MB), TALK_ID(700, UNIT_MB),
                         TALK_ID(1024, UNIT_MB), TALK_ID(1536, UNIT_MB),
                         TALK_ID(1792, UNIT_MB)),
    {F_T_INT|F_RECSETTING|F_HAS_CFGVALS, &global_settings.rec_channels, LANG_CHANNELS, INT(0),
     "rec channels",{.cfg_vals="stereo,mono"}},
    {F_T_INT|F_RECSETTING|F_HAS_CFGVALS, &global_settings.rec_mono_mode,
     LANG_RECORDING_MONO_MODE, INT(0), "rec mono mode",{.cfg_vals="L+R,L,R"}},
    CHOICE_SETTING(F_RECSETTING, rec_split_type, LANG_SPLIT_TYPE, 0,
                   "rec split type", "Split,Stop,Shutdown", NULL, 3,
                   ID2P(LANG_START_NEW_FILE), ID2P(LANG_STOP_RECORDING),ID2P(LANG_STOP_RECORDING_AND_SHUTDOWN)),
    CHOICE_SETTING(F_RECSETTING, rec_split_method, LANG_SPLIT_MEASURE, 0,
                   "rec split method", "Time,Filesize", NULL, 2,
                   ID2P(LANG_TIME), ID2P(LANG_FILESIZE)),
    {F_T_INT|F_RECSETTING|F_HAS_CFGVALS, &global_settings.rec_source, LANG_RECORDING_SOURCE,
        INT(0), "rec source",
        {.cfg_vals=&HAVE_MIC_REC_(",mic")
        HAVE_LINE_REC_(",line")
        HAVE_SPDIF_REC_(",spdif")
        HAVE_FMRADIO_REC_(",fmradio")[1]}},
    INT_SETTING(F_TIME_SETTING | F_RECSETTING, rec_prerecord_time,
                LANG_RECORD_PRERECORD_TIME, 0,
                "prerecording time", UNIT_SEC, 0, 30, 1,
                formatter_time_unit_0_is_off, getlang_time_unit_0_is_off, NULL),

    TEXT_SETTING(F_RECSETTING, rec_directory, "rec path",
                     REC_BASE_DIR, NULL, NULL),
#ifdef HAVE_BACKLIGHT
    CHOICE_SETTING(F_RECSETTING, cliplight, LANG_CLIP_LIGHT, 0,
                   "cliplight", "off,main,both,remote", NULL,
#ifdef HAVE_REMOTE_LCD
                   4, ID2P(LANG_OFF), ID2P(LANG_MAIN_UNIT),
                   ID2P(LANG_REMOTE_MAIN), ID2P(LANG_REMOTE_UNIT)
#else
                   2, ID2P(LANG_OFF), ID2P(LANG_ON)
#endif
                  ),
#endif
#ifdef DEFAULT_REC_MIC_GAIN
    {F_T_INT|F_RECSETTING,&global_settings.rec_mic_gain,
        LANG_GAIN,INT(DEFAULT_REC_MIC_GAIN),
        "rec mic gain",UNUSED},
#endif /* DEFAULT_REC_MIC_GAIN */
#ifdef DEFAULT_REC_LEFT_GAIN
    {F_T_INT|F_RECSETTING,&global_settings.rec_left_gain,
        LANG_GAIN_LEFT,INT(DEFAULT_REC_LEFT_GAIN),
        "rec left gain",UNUSED},
#endif /* DEFAULT_REC_LEFT_GAIN */
#ifdef DEFAULT_REC_RIGHT_GAIN
    {F_T_INT|F_RECSETTING,&global_settings.rec_right_gain,LANG_GAIN_RIGHT,
        INT(DEFAULT_REC_RIGHT_GAIN),
        "rec right gain",UNUSED},
#endif /* DEFAULT_REC_RIGHT_GAIN */
    {F_T_INT|F_RECSETTING|F_HAS_CFGVALS,&global_settings.rec_frequency,
        LANG_FREQUENCY,INT(REC_FREQ_DEFAULT),
        "rec frequency",{.cfg_vals=REC_FREQ_CFG_VAL_LIST}},
    {F_T_INT|F_RECSETTING|F_HAS_CFGVALS,&global_settings.rec_format,
        LANG_FORMAT,INT(REC_FORMAT_DEFAULT),
        "rec format",{.cfg_vals=REC_FORMAT_CFG_VAL_LIST}},
    /** Encoder settings start - keep these together **/
    /* aiff_enc */
    /* (no settings yet) */
    /* mp3_enc */
    {F_T_INT|F_RECSETTING|F_HAS_CFGVALS, &global_settings.mp3_enc_config.bitrate,-1,
        INT(MP3_ENC_BITRATE_CFG_DEFAULT),
        "mp3_enc bitrate",{.cfg_vals=MP3_ENC_BITRATE_CFG_VALUE_LIST}},
    /* wav_enc */
    /* (no settings yet) */
    /* wavpack_enc */
    /* (no settings yet) */
    /** Encoder settings end **/
    /* values for the trigger */
    INT_SETTING(F_RECSETTING, rec_start_thres_db, LANG_RECORD_START_THRESHOLD, -35,
        "trigger start threshold dB", UNIT_DB, -89, 0, 1, NULL, NULL, NULL),
    INT_SETTING(F_RECSETTING, rec_start_thres_linear, LANG_RECORD_START_THRESHOLD, 5,
        "trigger start threshold linear", UNIT_PERCENT, 0, 100, 1, NULL, NULL, NULL),
    INT_SETTING(F_RECSETTING, rec_stop_thres_db, LANG_RECORD_STOP_THRESHOLD, -45,
        "trigger stop threshold dB", UNIT_DB, -89, 0, 1, NULL, NULL, NULL),
    INT_SETTING(F_RECSETTING, rec_stop_thres_linear, LANG_RECORD_STOP_THRESHOLD, 10,
        "trigger stop threshold linear", UNIT_PERCENT, 0, 100, 1, NULL, NULL, NULL),
    TABLE_SETTING_LIST(F_TIME_SETTING | F_RECSETTING, rec_start_duration,
        LANG_MIN_DURATION, 0, "trigger start duration",
        off, UNIT_SEC, NULL, NULL, NULL, 13, time_recording_trigger),
    TABLE_SETTING_LIST(F_TIME_SETTING | F_RECSETTING, rec_stop_postrec,
        LANG_MIN_DURATION, 0, "trigger stop duration",
        off, UNIT_SEC, NULL, NULL, NULL, 13, time_recording_trigger),
    TABLE_SETTING_LIST(F_TIME_SETTING | F_RECSETTING, rec_stop_gap,
        LANG_RECORD_STOP_GAP, 1, "trigger min gap",
        off, UNIT_SEC, NULL, NULL, NULL, 13, time_recording_trigger),
    CHOICE_SETTING(F_RECSETTING, rec_trigger_mode, LANG_RECORD_TRIGGER, TRIG_MODE_OFF,
       "trigger mode","off,once,repeat", NULL ,3,
       ID2P(LANG_OFF), ID2P(LANG_RECORD_TRIG_NOREARM), ID2P(LANG_REPEAT)),
    CHOICE_SETTING(F_RECSETTING, rec_trigger_type, LANG_RECORD_TRIGGER_TYPE, TRIG_TYPE_STOP,
        "trigger type","stop,pause,nf stp", NULL ,3,
       ID2P(LANG_RECORD_TRIGGER_STOP), ID2P(LANG_PAUSE), ID2P(LANG_RECORD_TRIGGER_NEWFILESTP)),
#endif /* HAVE_RECORDING */

#ifdef HAVE_HISTOGRAM
     /* TO DO: additional restictions of following REP items? */
    INT_SETTING(F_TIME_SETTING | F_RECSETTING, histogram_interval,
        LANG_HISTOGRAM_INTERVAL, 0,
        "histogram interval", UNIT_SEC, 0,4,1,
        NULL, NULL, NULL),
#endif /* HAVE_HISTOGRAM */

#ifdef HAVE_SPDIF_POWER
    OFFON_SETTING(F_SOUNDSETTING, spdif_enable, LANG_SPDIF_ENABLE, false,
                  "spdif enable", spdif_power_enable),
#endif
    CHOICE_SETTING(0, next_folder, LANG_NEXT_FOLDER, FOLDER_ADVANCE_OFF,
                   "folder navigation", "off,on,random",NULL ,3,
                   ID2P(LANG_SET_BOOL_NO), ID2P(LANG_SET_BOOL_YES),
                   ID2P(LANG_RANDOM)),
    BOOL_SETTING(0, constrain_next_folder, LANG_CONSTRAIN_NEXT_FOLDER, false,
                 "constrain next folder", off_on,
                 LANG_SET_BOOL_YES, LANG_SET_BOOL_NO, NULL),

#ifdef HAVE_TAGCACHE
    /* off: for every track it is more than the stock iPod does, which
       remembers the place only in podcasts and audiobooks, and so does
       this without it (itunesdb_resumes()) */
    BOOL_SETTING(0, autoresume_enable, LANG_AUTORESUME, false,
                 "autoresume enable", off_on,
                 LANG_SET_BOOL_YES, LANG_SET_BOOL_NO, NULL),
    CHOICE_SETTING(0, autoresume_automatic, LANG_AUTORESUME_AUTOMATIC,
                   AUTORESUME_NEXTTRACK_NEVER,
                   "autoresume next track", "never,all,custom",
                   NULL, 3,
                   ID2P(LANG_SET_BOOL_NO),
                   ID2P(LANG_ALWAYS),
                   ID2P(LANG_AUTORESUME_CUSTOM)),
    TEXT_SETTING(0, autoresume_paths, "autoresume next track paths",
                 "/podcast:/podcasts", NULL, NULL),

    /* on by default: ratings and play counts are kept here */
    OFFON_SETTING(0, runtimedb, LANG_RUNTIMEDB_ACTIVE, true,
                  "gather runtime data", NULL),
    TEXT_SETTING(0, tagcache_scan_paths, "database scan paths",
                 DEFAULT_TAGCACHE_SCAN_PATHS, NULL, NULL),
    TEXT_SETTING(0, tagcache_db_path, "database path",
                 ROCKBOX_DIR, NULL, NULL),
#endif

    /* replay gain */
    /* Sound Check: Off; On, as on a stock iPod, each song's gain, Finder's or
       where it has none the file's ReplayGain track gain; Albums, the file's
       album gain, an album keeping its own loudness, but the song's while
       songs are shuffled one by one (REPLAYGAIN_SHUFFLE). config.cfg's "on"
       and "off" are On/Off's as before */
    TABLE_SETTING(F_SOUNDSETTING, replaygain_settings.type,
                  LANG_REPLAYGAIN_MODE, REPLAYGAIN_OFF, "replaygain type",
                  "off,on,albums", UNIT_INT, formatter_sound_check,
                  getlang_sound_check, sound_check_changed, 3,
                  REPLAYGAIN_OFF, REPLAYGAIN_TRACK, REPLAYGAIN_SHUFFLE),
    OFFON_SETTING(F_SOUNDSETTING, replaygain_settings.noclip,
                  LANG_REPLAYGAIN_NOCLIP, false, "replaygain noclip", NULL),
    INT_SETTING_NOWRAP(F_SOUNDSETTING, replaygain_settings.preamp,
                       LANG_REPLAYGAIN_PREAMP, 0, "replaygain preamp",
                       UNIT_DB, -120, 120, 5, db_format, get_dec_talkid, NULL),

    CHOICE_SETTING(0, beep, LANG_BEEP, 0, "beep", "off,weak,moderate,strong",
                   NULL, 4, ID2P(LANG_OFF), ID2P(LANG_WEAK),
                   ID2P(LANG_MODERATE), ID2P(LANG_STRONG)),

#ifdef HAVE_CROSSFADE
    /* crossfade */
    /* Off or On, which fades from one song into the next as one ends; the other
       ways also fade songs skipped to, which only cut what was asked for short */
    CHOICE_SETTING(F_SOUNDSETTING, crossfade, LANG_CROSSFADE_ENABLE, 0,
                   "crossfade", "off,auto track change",
                   audio_set_crossfade, 2, ID2P(LANG_OFF), ID2P(LANG_ON)),
    INT_SETTING(F_TIME_SETTING | F_SOUNDSETTING, crossfade_fade_in_delay,
                LANG_CROSSFADE_FADE_IN_DELAY, 0,
                "crossfade fade in delay", UNIT_SEC, 0, 7, 1, NULL, NULL, NULL),
    INT_SETTING(F_TIME_SETTING | F_SOUNDSETTING, crossfade_fade_out_delay,
                LANG_CROSSFADE_FADE_OUT_DELAY, 0,
                "crossfade fade out delay", UNIT_SEC, 0, 7, 1, NULL, NULL,NULL),
    INT_SETTING(F_TIME_SETTING | F_SOUNDSETTING, crossfade_fade_in_duration,
                LANG_CROSSFADE_FADE_IN_DURATION, 2,
                "crossfade fade in duration", UNIT_SEC, 0, 15, 1, NULL, NULL, NULL),
    INT_SETTING(F_TIME_SETTING | F_SOUNDSETTING, crossfade_fade_out_duration,
                LANG_CROSSFADE_FADE_OUT_DURATION, 2,
                "crossfade fade out duration", UNIT_SEC, 0, 15, 1, NULL, NULL, NULL),
    CHOICE_SETTING(F_SOUNDSETTING, crossfade_fade_out_mixmode,
                   LANG_CROSSFADE_FADE_OUT_MODE, 0,
                   "crossfade fade out mode", "crossfade,mix", NULL, 2,
                   ID2P(LANG_CROSSFADE), ID2P(LANG_MIX)),
#endif

    /* crossfeed */
    /* without "custom", whose delay colours what's in the middle */
    CHOICE_SETTING(F_SOUNDSETTING, crossfeed, LANG_CROSSFEED, 0,"crossfeed",
                   "off,meier", dsp_set_crossfeed_type, 2,
                   ID2P(LANG_OFF), ID2P(LANG_ON)),
    INT_SETTING_NOWRAP(F_SOUNDSETTING, crossfeed_direct_gain,
                       LANG_CROSSFEED_DIRECT_GAIN, -15,
                       "crossfeed direct gain", UNIT_DB, -60, 0, 5,
                       db_format, get_dec_talkid,dsp_set_crossfeed_direct_gain),
    INT_SETTING_NOWRAP(F_SOUNDSETTING, crossfeed_cross_gain,
                       LANG_CROSSFEED_CROSS_GAIN, -60,
                       "crossfeed cross gain", UNIT_DB, -120, -30, 5,
                       db_format, get_dec_talkid, crossfeed_cross_set),
    INT_SETTING_NOWRAP(F_SOUNDSETTING, crossfeed_hf_attenuation,
                       LANG_CROSSFEED_HF_ATTENUATION, -160,
                       "crossfeed hf attenuation", UNIT_DB, -240, -60, 5,
                       db_format, get_dec_talkid, crossfeed_cross_set),
    INT_SETTING_NOWRAP(F_SOUNDSETTING, crossfeed_hf_cutoff,
                       LANG_CROSSFEED_HF_CUTOFF, 700,
                       "crossfeed hf cutoff", UNIT_HERTZ, 500, 2000, 100,
                       NULL, NULL, crossfeed_cross_set),

    /* equalizer */
    OFFON_SETTING(F_EQSETTING, eq_enabled, LANG_EQUALIZER_ENABLED, false,
                  "eq enabled", eq_enabled_option_callback),

    INT_SETTING_NOWRAP(F_EQSETTING, eq_precut, LANG_EQUALIZER_PRECUT, 0,
                       "eq precut", UNIT_DB, 0, 240, 1, eq_precut_format,
                       get_precut_talkid, dsp_set_eq_precut),
    /* which of the iPod settings' presets the bands are, Custom or the user's
       preset named by eq_preset_file among them (eq_menu.c): a firmware that
       retunes it then sets them to its own */
    INT_SETTING_NOWRAP(0, eq_preset, LANG_EQUALIZER, 0, "eq preset", UNIT_INT,
                       0, 999, 1, NULL, NULL, NULL),


#define EQ_BAND_OLD(id, string, type) \
        CUSTOM_SETTING(F_EQSETTING|F_DEPRECATED, eq_band_settings[id], -1,   \
                  &eq_defaults[id], string,                     \
                  eq_load_from_cfg_old_##type, eq_write_to_cfg,            \
                  eq_is_changed, eq_set_default)
    EQ_BAND_OLD(0, "eq low shelf filter", low_shelf),
    EQ_BAND_OLD(1, "eq peak filter 1", peak),
    EQ_BAND_OLD(2, "eq peak filter 2", peak),
    EQ_BAND_OLD(3, "eq peak filter 3", peak),
    EQ_BAND_OLD(4, "eq peak filter 4", peak),
    EQ_BAND_OLD(5, "eq peak filter 5", peak),
    EQ_BAND_OLD(6, "eq peak filter 6", peak),
    EQ_BAND_OLD(7, "eq peak filter 7", peak),
    EQ_BAND_OLD(8, "eq peak filter 8", peak),
    EQ_BAND_OLD(9, "eq high shelf filter", high_shelf),
#undef EQ_BAND_OLD

#define EQ_BAND(id, string) \
        CUSTOM_SETTING(F_EQSETTING, eq_band_settings[id], -1,   \
                  &eq_defaults[id], string,                     \
                  eq_load_from_cfg_new, eq_write_to_cfg,            \
                  eq_is_changed, eq_set_default)
    EQ_BAND(0, "eq filter 0"),
    EQ_BAND(1, "eq filter 1"),
    EQ_BAND(2, "eq filter 2"),
    EQ_BAND(3, "eq filter 3"),
    EQ_BAND(4, "eq filter 4"),
    EQ_BAND(5, "eq filter 5"),
    EQ_BAND(6, "eq filter 6"),
    EQ_BAND(7, "eq filter 7"),
    EQ_BAND(8, "eq filter 8"),
    EQ_BAND(9, "eq filter 9"),
#undef EQ_BAND
    /* Custom's own, in the same format, not written into a preset file */
#define EQ_CUSTOM(id, string) \
        CUSTOM_SETTING(0, eq_custom[id], -1,                    \
                  &eq_defaults[id], string,                     \
                  eq_load_from_cfg_new, eq_write_to_cfg,        \
                  eq_is_changed, eq_set_default)
    EQ_CUSTOM(0, "eq custom 0"),
    EQ_CUSTOM(1, "eq custom 1"),
    EQ_CUSTOM(2, "eq custom 2"),
    EQ_CUSTOM(3, "eq custom 3"),
    EQ_CUSTOM(4, "eq custom 4"),
    EQ_CUSTOM(5, "eq custom 5"),
    EQ_CUSTOM(6, "eq custom 6"),
    EQ_CUSTOM(7, "eq custom 7"),
    EQ_CUSTOM(8, "eq custom 8"),
    EQ_CUSTOM(9, "eq custom 9"),
#undef EQ_CUSTOM
    INT_SETTING_NOWRAP(0, eq_custom_precut, LANG_EQUALIZER_PRECUT, 0,
                       "eq custom precut", UNIT_INT, 0, 240, 10, NULL, NULL, NULL),
    TEXT_SETTING(0, eq_preset_file, "eq preset file", "", NULL, NULL),

    /* dithering */
    OFFON_SETTING(F_SOUNDSETTING, dithering_enabled, LANG_DITHERING, true,
                  "dithering enabled", dsp_dither_enable),
    /* surround */
     TABLE_SETTING(F_TIME_SETTING | F_SOUNDSETTING, surround_enabled,
                  LANG_SURROUND, 0, "surround enabled", off,
                  UNIT_MS, formatter_time_unit_0_is_off,
                  getlang_time_unit_0_is_off,
                  dsp_surround_enable, 6,
                  0,5,8,10,15,30),
    INT_SETTING_NOWRAP(F_SOUNDSETTING, surround_balance,
                       LANG_BALANCE, 35,
                       "surround balance", UNIT_PERCENT, 0, 99,
                       1, NULL, NULL, dsp_surround_set_balance),
    INT_SETTING_NOWRAP(F_SOUNDSETTING, surround_fx1,
                       LANG_SURROUND_FX1, 3400,
                       "surround_fx1", UNIT_HERTZ, 600, 8000,
                       200, NULL, NULL, surround_set_factor),
    INT_SETTING_NOWRAP(F_SOUNDSETTING, surround_fx2,
                       LANG_SURROUND_FX2, 320,
                       "surround_fx2", UNIT_HERTZ, 40, 400,
                       40, NULL, NULL, surround_set_factor),
    OFFON_SETTING(F_SOUNDSETTING, surround_method2, LANG_SURROUND_METHOD2, false,
                  "side only", dsp_surround_side_only),
    INT_SETTING_NOWRAP(F_SOUNDSETTING, surround_mix,
                       LANG_SURROUND_MIX, 50,
                       "surround mix", UNIT_PERCENT, 0, 100,
                       5, NULL, NULL, dsp_surround_mix),
    /* auditory fatigue reduction, kept off by settings_apply() */
    CHOICE_SETTING(F_SOUNDSETTING|F_NO_WRAP, afr_enabled,
                       LANG_AFR, 0,"afr enabled",
                       "off,weak,moderate,strong", NULL, 4,
                       ID2P(LANG_OFF), ID2P(LANG_WEAK),ID2P(LANG_MODERATE),ID2P(LANG_STRONG)),
    /* PBE */
    INT_SETTING_NOWRAP(F_SOUNDSETTING, pbe,
                       LANG_PBE, 0,
                       "pbe", UNIT_PERCENT, 0, 100,
                       25, NULL, NULL, dsp_pbe_enable),
    INT_SETTING_NOWRAP(F_SOUNDSETTING, pbe_precut,
                       LANG_EQUALIZER_PRECUT, -25,
                       "pbe precut", UNIT_DB, -45, 0,
                       1, db_format, NULL, dsp_pbe_precut),
#ifdef HAVE_PITCHCONTROL
    /* timestretch; on for the audiobook speed, it costs nothing while
       music plays at the normal speed. Its buffers are taken at boot. */
    OFFON_SETTING(F_SOUNDSETTING, timestretch_enabled, LANG_TIMESTRETCH, true,
                  "timestretch enabled", dsp_timestretch_enable),
#endif

    /* compressor */
    INT_SETTING_NOWRAP(F_SOUNDSETTING, compressor_settings.threshold,
                       LANG_COMPRESSOR_THRESHOLD, 0,
                       "compressor threshold", UNIT_DB, 0, -24,
                       -3, formatter_unit_0_is_off, getlang_unit_0_is_off,
                       compressor_set),
    CHOICE_SETTING(F_SOUNDSETTING|F_NO_WRAP, compressor_settings.makeup_gain,
                   LANG_COMPRESSOR_GAIN, 1, "compressor makeup gain",
                   "off,auto", compressor_set, 2,
                   ID2P(LANG_OFF), ID2P(LANG_AUTO)),
    CHOICE_SETTING(F_SOUNDSETTING|F_NO_WRAP, compressor_settings.ratio,
                   LANG_COMPRESSOR_RATIO, 1, "compressor ratio",
                   "2:1,4:1,6:1,10:1,limit", compressor_set, 5,
                   ID2P(LANG_COMPRESSOR_RATIO_2), ID2P(LANG_COMPRESSOR_RATIO_4),
                   ID2P(LANG_COMPRESSOR_RATIO_6), ID2P(LANG_COMPRESSOR_RATIO_10),
                   ID2P(LANG_COMPRESSOR_RATIO_LIMIT)),
    CHOICE_SETTING(F_SOUNDSETTING|F_NO_WRAP, compressor_settings.knee,
                   LANG_COMPRESSOR_KNEE, 1, "compressor knee",
                   "hard knee,soft knee", compressor_set, 2,
                   ID2P(LANG_COMPRESSOR_HARD_KNEE), ID2P(LANG_COMPRESSOR_SOFT_KNEE)),
    INT_SETTING_NOWRAP(F_TIME_SETTING | F_SOUNDSETTING,
                       compressor_settings.attack_time,
                       LANG_COMPRESSOR_ATTACK, 5,
                       "compressor attack time", UNIT_MS, 0, 30,
                       5, NULL, NULL, compressor_set),
    INT_SETTING_NOWRAP(F_TIME_SETTING | F_SOUNDSETTING,
                       compressor_settings.release_time,
                       LANG_COMPRESSOR_RELEASE, 500,
                       "compressor release time", UNIT_MS, 100, 1000,
                       100, NULL, NULL, compressor_set),

#ifdef AUDIOHW_HAVE_BASS_CUTOFF
    SOUND_SETTING(F_NO_WRAP, bass_cutoff, LANG_BASS_CUTOFF,
                  "bass cutoff", SOUND_BASS_CUTOFF),
#endif
#ifdef AUDIOHW_HAVE_TREBLE_CUTOFF
    SOUND_SETTING(F_NO_WRAP, treble_cutoff, LANG_TREBLE_CUTOFF,
                  "treble cutoff", SOUND_TREBLE_CUTOFF),
#endif
#ifdef HAVE_DIRCACHE
    /*enable dircache for all targets > 2MB of RAM by default*/
    OFFON_SETTING(F_BANFROMQS,dircache,LANG_DIRCACHE_ENABLE,true,"dircache",NULL),
    SYSTEM_STATUS(0, dircache_size, 0, "DSZ"),
#endif

#ifdef HAVE_TAGCACHE
#ifdef HAVE_TC_RAMCACHE
    /* on by default: lists of a whole library come up quickly, and the
       database can drop the files a sync removed */
    CHOICE_SETTING(F_BANFROMQS, tagcache_ram, LANG_TAGCACHE_RAM,
                   TAGCACHE_RAM_ON, "tagcache_ram", "off,on,quick",
                   NULL, 3,
                   ID2P(LANG_OFF), ID2P(LANG_ON), ID2P(LANG_QUICK_IGNORE_DIRACHE)),
#endif
    OFFON_SETTING(F_BANFROMQS, tagcache_autoupdate, LANG_TAGCACHE_AUTOUPDATE, false,
                  "tagcache_autoupdate", NULL),
#endif
    CHOICE_SETTING(F_TEMPVAR, default_codepage, LANG_DEFAULT_CODEPAGE, 14,
                   "default codepage",
                   /* The order must match with that in unicode.c */
                   "iso8859-1,iso8859-7,iso8859-8,cp1251,iso8859-11,cp1256,"
                   "iso8859-9,iso8859-2,cp1250,cp1252,sjis,gb2312,ksx1001,big5,utf-8",
                   NULL, 15,
                   ID2P(LANG_CODEPAGE_LATIN1),
                   ID2P(LANG_CODEPAGE_GREEK),
                   ID2P(LANG_CODEPAGE_HEBREW), ID2P(LANG_CODEPAGE_CYRILLIC),
                   ID2P(LANG_CODEPAGE_THAI), ID2P(LANG_CODEPAGE_ARABIC),
                   ID2P(LANG_CODEPAGE_TURKISH),
                   ID2P(LANG_CODEPAGE_LATIN_EXTENDED),
                   ID2P(LANG_CODEPAGE_CENTRAL_EUROPEAN),
                   ID2P(LANG_CODEPAGE_WESTERN_EUROPEAN),
                   ID2P(LANG_CODEPAGE_JAPANESE),
                   ID2P(LANG_CODEPAGE_SIMPLIFIED), ID2P(LANG_CODEPAGE_KOREAN),
                   ID2P(LANG_CODEPAGE_TRADITIONAL), ID2P(LANG_CODEPAGE_UTF8)),

    /* off: a stock iPod just replaces what is playing */
    OFFON_SETTING(0, warnon_erase_dynplaylist, LANG_WARN_ERASEDYNPLAYLIST_MENU,
                  false, "warn when erasing dynamic playlist",NULL),
    OFFON_SETTING(0, keep_current_track_on_replace_playlist, LANG_KEEP_CURRENT_TRACK_ON_REPLACE,
                  true, "keep current track when replacing playlist",NULL),
    OFFON_SETTING(0, show_shuffled_adding_options, LANG_SHOW_SHUFFLED_ADDING_OPTIONS, true,
                      "show shuffled adding options", NULL),
    CHOICE_SETTING(0, show_queue_options, LANG_SHOW_QUEUE_OPTIONS, 0,
                      "show queue options", "off,on,in submenu",
                      NULL, 3,
                      ID2P(LANG_SET_BOOL_NO),
                      ID2P(LANG_SET_BOOL_YES),
                      ID2P(LANG_IN_SUBMENU)),

#ifdef HAVE_BACKLIGHT
#ifdef HAS_BUTTON_HOLD
    /* Settings > Dark on Hold, under Display: Off ("normal"), as on a stock
       iPod, the light goes by its timer under Hold too; On ("off"), Hold
       puts it out at once. config.cfg's words are as before; the third,
       "on" (lit all the time under Hold), is still read, and
       settings_apply() makes it Off */
    CHOICE_SETTING(0, backlight_on_button_hold, LANG_DARK_ON_HOLD, 0,
                   "backlight on button hold", "normal,off,on",
                   backlight_set_on_button_hold, 2,
                   ID2P(LANG_OFF), ID2P(LANG_ON)),
#else
    CHOICE_SETTING(0, backlight_on_button_hold,
                   LANG_BACKLIGHT_ON_BUTTON_HOLD, 0,
                   "backlight on button hold", "normal,off,on",
                   backlight_set_on_button_hold, 3,
                   ID2P(LANG_NORMAL), ID2P(LANG_OFF), ID2P(LANG_ON)),
#endif

#ifdef HAVE_LCD_SLEEP_SETTING
    /* Keep Picture, 30 s by default: the panel still sleeps in the dark, but
       later than the 5 s before (its current then isn't measured yet).
       config.cfg's words, one for each of keep_picture_times in its order */
    TABLE_SETTING_LIST(F_TIME_SETTING,
                    lcd_sleep_after_backlight_off, LANG_KEEP_PICTURE,
                    30, "lcd sleep after backlight off",
                    "on,10,30,60,300,off", UNIT_SEC, formatter_keep_picture,
                    getlang_keep_picture, lcd_set_sleep_after_backlight_off,
                    ARRAYLEN(keep_picture_times), keep_picture_times),
#endif /* HAVE_LCD_SLEEP_SETTING */
#endif /* HAVE_BACKLIGHT */

    OFFON_SETTING(0, hold_lr_for_scroll_in_list, -1, true,
                  "hold_lr_for_scroll_in_list",NULL),
    CHOICE_SETTING(0, show_path_in_browser, LANG_SHOW_PATH, SHOW_PATH_CURRENT,
                   "show path in browser", "off,current directory,full path",
                   NULL, 3, ID2P(LANG_OFF), ID2P(LANG_SHOW_PATH_CURRENT),
                   ID2P(LANG_DISPLAY_FULL_PATH)),

#ifdef HAVE_AGC
    {F_T_INT,&global_settings.rec_agc_preset_mic,LANG_RECORDING_AGC_PRESET,
        INT(1),"agc mic preset",UNUSED},
    {F_T_INT,&global_settings.rec_agc_preset_line,LANG_RECORDING_AGC_PRESET,
        INT(1),"agc line preset",UNUSED},
    {F_T_INT,&global_settings.rec_agc_maxgain_mic,-1,INT(104),
        "agc maximum mic gain",UNUSED},
    {F_T_INT,&global_settings.rec_agc_maxgain_line,-1,INT(96),
        "agc maximum line gain",UNUSED},
    {F_T_INT|F_HAS_CFGVALS,&global_settings.rec_agc_cliptime,LANG_RECORDING_AGC_CLIPTIME,
        INT(1),"agc cliptime", {.cfg_vals = "0.2 s,0.4 s,0.6 s,0.8 s,1 s"}},
#endif

#ifdef HAVE_REMOTE_LCD
#ifdef HAS_REMOTE_BUTTON_HOLD
    CHOICE_SETTING(0, remote_backlight_on_button_hold,
                   LANG_BACKLIGHT_ON_BUTTON_HOLD, 0,
                   "remote backlight on button hold",
                   "normal,off,on", remote_backlight_set_on_button_hold, 3,
                   ID2P(LANG_NORMAL), ID2P(LANG_OFF), ID2P(LANG_ON)),
#endif
#endif
#ifdef HAVE_HEADPHONE_DETECTION
    /* pause, as a stock iPod does */
    CHOICE_SETTING(0, unplug_mode, LANG_HEADPHONE_UNPLUG, 1,
                   "pause on headphone unplug", "off,pause,pause and resume",
                   NULL, 3, ID2P(LANG_OFF), ID2P(LANG_ON),
                   ID2P(LANG_HEADPHONE_UNPLUG_RESUME)),
    OFFON_SETTING(0, unplug_autoresume,
                  LANG_HEADPHONE_UNPLUG_DISABLE_AUTORESUME, false,
                  "disable autoresume if phones not present",NULL),
#endif
    INT_SETTING(F_TIME_SETTING, pause_rewind, LANG_PAUSE_REWIND, 0,
                "rewind duration on pause", UNIT_SEC, 0, 15, 1,
                formatter_time_unit_0_is_off, getlang_time_unit_0_is_off, NULL),
#if CONFIG_TUNER
    CHOICE_SETTING(0, fm_region, LANG_FM_REGION, 0,
                   "fm_region", "eu,us,jp,kr,it,wo", set_radio_region, 6,
                   ID2P(LANG_FM_EUROPE), ID2P(LANG_FM_US),
                   ID2P(LANG_FM_JAPAN), ID2P(LANG_FM_KOREA),
                   ID2P(LANG_FM_ITALY), ID2P(LANG_FM_OTHER)),
#endif

#if CONFIG_TUNER
    TEXT_SETTING(0, fmr_file, "fmr", "-",
                     FMPRESET_PATH "/", ".fmr"),
    TEXT_SETTING(F_THEMESETTING|F_NEEDAPPLY,fms_file, "fms",
                     DEFAULT_FMS_NAME, SBS_DIR "/", ".fms"),
#ifdef HAVE_REMOTE_LCD
    TEXT_SETTING(F_THEMESETTING|F_NEEDAPPLY,rfms_file, "rfms",
                     DEFAULT_FMS_NAME, SBS_DIR "/", ".rfms"),
#endif
#endif /* CONFIG_TUNER */
#ifdef HAVE_RECORDING
    TEXT_SETTING(F_THEMESETTING|F_NEEDAPPLY, wrs_file, "wrs",
                     DEFAULT_WRS_NAME, WPS_DIR "/", ".wrs"),
#ifdef HAVE_REMOTE_LCD
    TEXT_SETTING(F_THEMESETTING|F_NEEDAPPLY, rwrs_file, "rwrs",
                     DEFAULT_WRS_NAME, WPS_DIR "/", ".rwrs"),
#endif
#endif
    TEXT_SETTING(F_THEMESETTING|F_NEEDAPPLY, font_file, "font",
                     DEFAULT_FONTNAME, FONT_DIR "/", ".fnt"),
    INT_SETTING(0, glyphs_to_cache, LANG_GLYPHS, DEFAULT_GLYPHS,
                "glyphs", UNIT_INT, MIN_GLYPHS, MAX_GLYPHS, 10,
                NULL, NULL, NULL),
#ifdef HAVE_REMOTE_LCD
    TEXT_SETTING(F_THEMESETTING|F_NEEDAPPLY, remote_font_file, "remote font",
                     DEFAULT_REMOTE_FONTNAME, FONT_DIR "/", ".fnt"),
#endif
    TEXT_SETTING(F_THEMESETTING|F_NEEDAPPLY,wps_file, "wps",
                     DEFAULT_WPSNAME, WPS_DIR "/", ".wps"),
    TEXT_SETTING(F_THEMESETTING|F_NEEDAPPLY,sbs_file, "sbs",
                     DEFAULT_SBSNAME, SBS_DIR "/", ".sbs"),
#ifdef HAVE_REMOTE_LCD
    TEXT_SETTING(F_THEMESETTING|F_NEEDAPPLY,rwps_file,"rwps",
                     DEFAULT_WPSNAME, WPS_DIR "/", ".rwps"),
    TEXT_SETTING(F_THEMESETTING|F_NEEDAPPLY,rsbs_file, "rsbs",
                     DEFAULT_SBSNAME, SBS_DIR "/", ".rsbs"),
#endif
    TEXT_SETTING(0,lang_file,"lang","",LANG_DIR "/",".lng"),
#if LCD_DEPTH > 1
    TEXT_SETTING(F_THEMESETTING|F_NEEDAPPLY,backdrop_file,"backdrop",
                     DEFAULT_BACKDROP, NULL, NULL),
#endif
    TEXT_SETTING(0,kbd_file,"kbd","-",ROCKBOX_DIR "/",".kbd"),
#ifdef HAVE_USB_CHARGING_ENABLE
    CHOICE_SETTING(0, usb_charging, LANG_USB_CHARGING, TARGET_USB_CHARGING_DEFAULT, "usb charging",
                   "off,on,force", NULL, 3, ID2P(LANG_SET_BOOL_NO),
                   ID2P(LANG_SET_BOOL_YES), ID2P(LANG_FORCE)),
#endif
    OFFON_SETTING(F_BANFROMQS,cuesheet,LANG_CUESHEET_ENABLE,false,"cuesheet support",
                  NULL),
    TABLE_SETTING_LIST(F_TIME_SETTING | F_ALLOW_ARBITRARY_VALS, skip_length,
                  LANG_SKIP_LENGTH, 0, "skip length",
                  "outro,track",
                  UNIT_SEC, formatter_time_unit_0_is_skip_track,
                  getlang_time_unit_0_is_skip_track, NULL,
                  25, timeout_sec_common),
    CHOICE_SETTING(F_CB_ON_SELECT_ONLY, start_in_screen, LANG_START_SCREEN, 1,
                   "start in screen", "previous,root,files,"
#ifdef HAVE_TAGCACHE
#define START_DB_COUNT 1
                   "db,"
#else
#define START_DB_COUNT 0
#endif
                   "wps,menu,"
#ifdef HAVE_RECORDING
#define START_REC_COUNT 1
                   "recording,"
#else
#define START_REC_COUNT 0
#endif
#if CONFIG_TUNER
#define START_TUNER_COUNT 1
                   "radio,"
#else
#define START_TUNER_COUNT 0
#endif
                   "bookmarks,"
                   "plugin"
                   , start_in_callback,
    (7 + START_DB_COUNT + START_REC_COUNT + START_TUNER_COUNT),
                   ID2P(LANG_PREVIOUS_SCREEN), ID2P(LANG_MAIN_MENU),
                   ID2P(LANG_DIR_BROWSER),
#ifdef HAVE_TAGCACHE
                   ID2P(LANG_TAGCACHE),
#endif
                   ID2P(LANG_RESUME_PLAYBACK), ID2P(LANG_SETTINGS),
#ifdef HAVE_RECORDING
                   ID2P(LANG_RECORDING),
#endif
#if CONFIG_TUNER
                   ID2P(LANG_FM_RADIO),
#endif
                   ID2P(LANG_BOOKMARK_MENU_RECENT_BOOKMARKS),
                   ID2P(LANG_OPEN_PLUGIN)
                  ),
#if defined(HAVE_RTC_ALARM) && \
    (defined(HAVE_RECORDING) || CONFIG_TUNER)
    {F_T_INT|F_HAS_CFGVALS, &global_settings.alarm_wake_up_screen, LANG_ALARM_WAKEUP_SCREEN,
        INT(ALARM_START_WPS), "alarm wakeup screen", {.cfg_vals=ALARM_SETTING_TEXT}},
#endif /* HAVE_RTC_ALARM */

    /* Customizable icons */
    TEXT_SETTING(F_THEMESETTING|F_NEEDAPPLY, icon_file, "iconset", DEFAULT_ICONSET,
                     ICON_DIR "/", ".bmp"),
    TEXT_SETTING(F_THEMESETTING|F_NEEDAPPLY, viewers_icon_file, "viewers iconset",
                     DEFAULT_VIEWERS_ICONSET,
                     ICON_DIR "/", ".bmp"),
#ifdef HAVE_REMOTE_LCD
    TEXT_SETTING(F_THEMESETTING|F_NEEDAPPLY, remote_icon_file, "remote iconset", "-",
                     ICON_DIR "/", ".bmp"),
    TEXT_SETTING(F_THEMESETTING|F_NEEDAPPLY, remote_viewers_icon_file,
                     "remote viewers iconset", "-",
                     ICON_DIR "/", ".bmp"),
#endif /* HAVE_REMOTE_LCD */
#ifdef HAVE_LCD_COLOR
    TEXT_SETTING(F_THEMESETTING|F_NEEDAPPLY, colors_file, "filetype colours", "-",
                     THEME_DIR "/", ".colours"),
#endif
#ifdef HAVE_BUTTON_LIGHT
    TABLE_SETTING_LIST(F_TIME_SETTING | F_ALLOW_ARBITRARY_VALS,
                    buttonlight_timeout, LANG_BUTTONLIGHT_TIMEOUT,
                    DEFAULT_BACKLIGHT_TIMEOUT, "button light timeout",
                    off_on, UNIT_SEC, formatter_time_unit_0_is_always,
                    getlang_time_unit_0_is_always, buttonlight_set_timeout,
                    23, timeout_sec_common),
#endif
#ifdef HAVE_BUTTONLIGHT_BRIGHTNESS
    INT_SETTING(F_NO_WRAP, buttonlight_brightness, LANG_BUTTONLIGHT_BRIGHTNESS,
                DEFAULT_BRIGHTNESS_SETTING,
                "button light brightness",UNIT_INT, MIN_BRIGHTNESS_SETTING,
                MAX_BRIGHTNESS_SETTING, 1, NULL, NULL,
                buttonlight_set_brightness),
#endif
#ifndef HAVE_WHEEL_ACCELERATION
    INT_SETTING(F_TIME_SETTING, list_accel_start_delay, LANG_LISTACCEL_START_DELAY,
                2, "list_accel_start_delay", UNIT_SEC, 0, 10, 1,
                formatter_time_unit_0_is_off, getlang_time_unit_0_is_off, NULL),
    INT_SETTING(0, list_accel_wait, LANG_LISTACCEL_ACCEL_SPEED,
                3, "list_accel_wait", UNIT_SEC, 1, 10, 1,
                scanaccel_formatter, NULL, NULL),
#endif /* HAVE_WHEEL_ACCELERATION */
    /* keyclick */
#ifdef HAVE_HARDWARE_CLICK
    CHOICE_SETTING(0, keyclick, LANG_KEYCLICK_SOFTWARE, 0,
                   "keyclick", "off,weak,moderate,strong", NULL, 4,
                   ID2P(LANG_OFF), ID2P(LANG_WEAK), ID2P(LANG_MODERATE),
                   ID2P(LANG_STRONG)),
    OFFON_SETTING(0, keyclick_repeats, LANG_KEYCLICK_REPEATS, false,
                  "keyclick repeats", NULL),
    /* on: the clicker of a stock iPod */
    OFFON_SETTING(0, keyclick_hardware, LANG_KEYCLICK_HARDWARE, true,
        "hardware keyclick", NULL),
#else
    CHOICE_SETTING(0, keyclick, LANG_KEYCLICK, 0,
                   "keyclick", "off,weak,moderate,strong", NULL, 4,
                   ID2P(LANG_OFF), ID2P(LANG_WEAK), ID2P(LANG_MODERATE),
                   ID2P(LANG_STRONG)),
    OFFON_SETTING(0, keyclick_repeats, LANG_KEYCLICK_REPEATS, false,
                  "keyclick repeats", NULL),
#endif
    TEXT_SETTING(0, playlist_catalog_dir, "playlist catalog directory",
                     PLAYLIST_CATALOG_DEFAULT_DIR, NULL, NULL),
    INT_SETTING(F_TIME_SETTING, sleeptimer_duration, LANG_SLEEP_TIMER_DURATION,
                30, "sleeptimer duration", UNIT_MIN, 5, 300, 5,
                NULL, NULL, NULL),
    OFFON_SETTING(0, sleeptimer_on_startup, LANG_SLEEP_TIMER_ON_POWER_UP, false,
                  "sleeptimer on startup", NULL),
    OFFON_SETTING(0, keypress_restarts_sleeptimer, LANG_KEYPRESS_RESTARTS_SLEEP_TIMER, false,
                  "keypress restarts sleeptimer", set_keypress_restarts_sleep_timer),

    OFFON_SETTING(0, show_shutdown_message, LANG_SHOW_SHUTDOWN_MESSAGE, true,
                  "show shutdown message", NULL),

#ifdef HAVE_TOUCHPAD_SENSITIVITY_SETTING
/* If specific values are set for touchpad sensitivity setting we use those */
#if (defined(MAX_TOUCHPAD_SENSITIVITY_SETTING) \
  && defined(MIN_TOUCHPAD_SENSITIVITY_SETTING) \
  && defined(DEFAULT_TOUCHPAD_SENSITIVITY_SETTING))
    INT_SETTING(F_NO_WRAP, touchpad_sensitivity, LANG_TOUCHPAD_SENSITIVITY,
                DEFAULT_TOUCHPAD_SENSITIVITY_SETTING, "touchpad sensitivity",UNIT_INT,
                MIN_TOUCHPAD_SENSITIVITY_SETTING, MAX_TOUCHPAD_SENSITIVITY_SETTING, 1,
                NULL, NULL, touchpad_set_sensitivity),
#else /* we failback to boolean normal/high values */
    CHOICE_SETTING(0, touchpad_sensitivity, LANG_TOUCHPAD_SENSITIVITY, 0,
                   "touchpad sensitivity", "normal,high", touchpad_set_sensitivity, 2,
                   ID2P(LANG_NORMAL), ID2P(LANG_HIGH)),
#endif /* boolean or analogig values */
#endif /* HAVE_TOUCHPAD_SENSITIVITY_SETTING */

#ifdef HAVE_TOUCHPAD_DEADZONE
    INT_SETTING(F_NO_WRAP, touchpad_deadzone, LANG_DEADZONE,
                DEFAULT_TOUCHPAD_DEADZONE_SETTING, "touchpad deadzone", UNIT_INT,
                MIN_TOUCHPAD_DEADSPACE_SETTING, MAX_TOUCHPAD_DEADSPACE_SETTING, 1,
                NULL, NULL, touchpad_set_deadzone),
#endif

#ifdef HAVE_QUICKSCREEN
   CUSTOM_SETTING(0, qs_items[QUICKSCREEN_TOP], LANG_TOP_QS_ITEM,
                  NULL, "qs top",
                  qs_load_from_cfg, qs_write_to_cfg,
                  qs_is_changed, qs_set_default),
   CUSTOM_SETTING(0, qs_items[QUICKSCREEN_LEFT], LANG_LEFT_QS_ITEM,
                  &global_settings.playlist_shuffle, "qs left",
                  qs_load_from_cfg, qs_write_to_cfg,
                  qs_is_changed, qs_set_default),
   CUSTOM_SETTING(0, qs_items[QUICKSCREEN_RIGHT], LANG_RIGHT_QS_ITEM,
                  &global_settings.repeat_mode, "qs right",
                  qs_load_from_cfg, qs_write_to_cfg,
                  qs_is_changed, qs_set_default),
   CUSTOM_SETTING(0, qs_items[QUICKSCREEN_BOTTOM], LANG_BOTTOM_QS_ITEM,
                  NULL, "qs bottom",
                  qs_load_from_cfg, qs_write_to_cfg,
                  qs_is_changed, qs_set_default),
   OFFON_SETTING(0, shortcuts_replaces_qs, LANG_USE_SHORTCUTS_INSTEAD_OF_QS,
                  false, "shortcuts instead of quickscreen", NULL),
#endif
#ifdef HAVE_SPEAKER
    CHOICE_SETTING(0, speaker_mode, LANG_ENABLE_SPEAKER, 0, "speaker mode",
# ifdef HAVE_HEADPHONE_DETECTION
                   "on,off,auto", audio_enable_speaker, 3, ID2P(LANG_OFF), ID2P(LANG_ON), ID2P(LANG_AUTO)),
#else /* HAVE_HEADPHONE_DETECTION */
                   "on,off", audio_enable_speaker, 2, ID2P(LANG_OFF), ID2P(LANG_ON)),
#endif /* HAVE_HEADPHONE_DETECTION */
#endif /* HAVE_SPEAKER */
#ifdef HAVE_TOUCHSCREEN
    CHOICE_SETTING(0, touch_mode, LANG_TOUCHSCREEN_MODE, DEFAULT_TOUCHSCREEN_MODE,
                   "touchscreen mode", "point,grid", NULL, 2,
                   ID2P(LANG_TOUCHSCREEN_POINT), ID2P(LANG_TOUCHSCREEN_GRID)),
    CHOICE_SETTING(0, touch_enable_flick_shortcuts, LANG_TOUCHSCREEN_FLICK_SHORTCUTS, true,
                   "touchscreen flick shortcuts", "off,on", NULL,
                   2, ID2P(LANG_OFF), ID2P(LANG_ON)),
    CUSTOM_SETTING(0, ts_calibration_data, -1,
                    &default_calibration_parameters, "touchscreen calibration",
                    tsc_load_from_cfg, tsc_write_to_cfg,
                    tsc_is_changed, tsc_set_default),
    CUSTOM_SETTING(0, kinetic_scroll_accel, -1,
                   &list_kinetic_scroll_accel_default, "kinetic scroll accel",
                   list_kinetic_load_from_cfg, list_kinetic_write_to_cfg,
                   list_kinetic_is_default, list_kinetic_set_default),
    CUSTOM_SETTING(0, kinetic_scroll_brake, -1,
                   &list_kinetic_scroll_brake_default, "kinetic scroll brake",
                   list_kinetic_load_from_cfg, list_kinetic_write_to_cfg,
                   list_kinetic_is_default, list_kinetic_set_default),
    CUSTOM_SETTING(0, kinetic_scroll_decel, -1,
                   &list_kinetic_scroll_decel_default, "kinetic scroll decel",
                   list_kinetic_load_from_cfg, list_kinetic_write_to_cfg,
                   list_kinetic_is_default, list_kinetic_set_default),
    CUSTOM_SETTING(0, kinetic_scroll_press, -1,
                   &list_kinetic_scroll_press_default, "kinetic scroll press",
                   list_kinetic_load_from_cfg, list_kinetic_write_to_cfg,
                   list_kinetic_is_default, list_kinetic_set_default),
#endif /* TOUCHSCREEN */
    OFFON_SETTING(0, prevent_skip, LANG_PREVENT_SKIPPING, false, "prevent track skip", NULL),
    OFFON_SETTING(0, rewind_across_tracks, LANG_REWIND_ACROSS_TRACKS, false, "rewind across tracks", NULL),
#ifdef HAVE_PITCHCONTROL
    OFFON_SETTING(0, pitch_mode_semitone, LANG_SEMITONE, false,
                  "Semitone pitch change", NULL),
    OFFON_SETTING(0, pitch_mode_timestretch, LANG_TIMESTRETCH, false,
                  "Timestretch mode", NULL),
#endif

#ifdef USB_ENABLE_HID
    OFFON_SETTING(0, usb_hid, LANG_USB_HID, USB_HID_DEFAULT, "usb hid",
                  usb_set_hid),
    CHOICE_SETTING(0, usb_keypad_mode, LANG_USB_KEYPAD_MODE, 0,
            "usb keypad mode", "multimedia,presentation,browser"
#ifdef HAVE_USB_HID_MOUSE
            ",mouse"
#endif
            , NULL,
#ifdef HAVE_USB_HID_MOUSE
            4,
#else
            3,
#endif
            ID2P(LANG_MULTIMEDIA_MODE), ID2P(LANG_PRESENTATION_MODE),
            ID2P(LANG_BROWSER_MODE)
#ifdef HAVE_USB_HID_MOUSE
            , ID2P(LANG_MOUSE_MODE)
#endif
    ), /* CHOICE_SETTING( usb_keypad_mode ) */
#endif

#if defined(USB_ENABLE_AUDIO) || defined(HAVE_HOST_USB_AUDIO)
    CHOICE_SETTING(0, usb_audio, LANG_USB_DAC, 0, "usb-dac", "never,always,while_charge_only,while_mass_storage", usb_set_audio, 4,
        ID2P(LANG_NEVER), ID2P(LANG_ALWAYS), ID2P(LANG_WHILE_USB_CHARGE_ONLY), ID2P(LANG_WHILE_MASS_STORAGE_USB_ONLY)),
#endif

#if defined(USB_ENABLE_STORAGE) && defined(HAVE_MULTIDRIVE)
    OFFON_SETTING(0, usb_skip_first_drive, LANG_USB_SKIP_FIRST_DRIVE, false, "usb skip first drive", usb_set_skip_first_drive),
#endif

    /* Customizable list */
    VIEWPORT_SETTING(ui_vp_config, "ui viewport"),
#ifdef HAVE_REMOTE_LCD
    VIEWPORT_SETTING(remote_ui_vp_config, "remote ui viewport"),
#endif

#ifdef HAVE_MORSE_INPUT
    OFFON_SETTING(0, morse_input, LANG_MORSE_INPUT, false, "morse input", NULL),
#endif
   CUSTOM_SETTING(0, context_wps,
                  LANG_ONPLAY_MENU_TITLE, /* lang string here is never actually used */
                  &wps_context_menu_default, "context_wps",
                  wps_context_menu_load_from_cfg, wps_context_menu_write_to_cfg,
                  wps_context_menu_is_changed, wps_context_menu_set_default),

#ifdef HAVE_HOTKEY
   CUSTOM_SETTING(0, hotkey_tree,
                  LANG_HOTKEY_FILE_BROWSER, /* lang string here is never actually used */
                  &tree_hotkey_default, "hotkey tree",
                  wps_context_menu_load_from_cfg, wps_context_menu_write_to_cfg,
                  wps_context_menu_is_changed, wps_context_menu_set_default),

#endif /* HAVE_HOTKEY */

    INT_SETTING(F_TIME_SETTING, resume_rewind, LANG_RESUME_REWIND, 0,
                "resume rewind", UNIT_SEC, 0, 60, 5,
                formatter_time_unit_0_is_off, getlang_time_unit_0_is_off, NULL),
    /* on: the covers go by at their full speed, as the codec takes the
       CPU from them while it plays */
    OFFON_SETTING(0, coverflow_pause, LANG_COVER_FLOW_PAUSE,
#ifdef HAVE_RW_COVER_FLOW_PLAYS_ON
                  false,
#else
                  true,
#endif
                  "cover flow pause", NULL),
    /* on: Search greys the letters no name goes on with, and the wheel goes
       past them; off, a plain row of letters */
    OFFON_SETTING(0, smart_search, LANG_SMART_SEARCH, true, "smart search", NULL),
#ifdef HAVE_TAGCACHE
    /* Settings > Music Menu, in the order of tagtree_section_lang */
    OFFON_SETTING(0, music_menu_show[0], LANG_COVER_FLOW, true,
                  "music menu cover flow", tagtree_music_menu_changed),
    OFFON_SETTING(0, music_menu_show[1], LANG_SEARCH, true,
                  "music menu search", tagtree_music_menu_changed),
    OFFON_SETTING(0, music_menu_show[2], LANG_PLAYLISTS, true,
                  "music menu playlists", tagtree_music_menu_changed),
    OFFON_SETTING(0, music_menu_show[3], LANG_ARTISTS, true,
                  "music menu artists", tagtree_music_menu_changed),
    OFFON_SETTING(0, music_menu_show[4], LANG_ALBUMS, true,
                  "music menu albums", tagtree_music_menu_changed),
    OFFON_SETTING(0, music_menu_show[5], LANG_SONGS, true,
                  "music menu songs", tagtree_music_menu_changed),
    OFFON_SETTING(0, music_menu_show[6], LANG_PODCASTS, true,
                  "music menu podcasts", tagtree_music_menu_changed),
    OFFON_SETTING(0, music_menu_show[7], LANG_GENRES, true,
                  "music menu genres", tagtree_music_menu_changed),
    OFFON_SETTING(0, music_menu_show[8], LANG_COMPOSERS, true,
                  "music menu composers", tagtree_music_menu_changed),
    OFFON_SETTING(0, music_menu_show[9], LANG_AUDIOBOOKS, true,
                  "music menu audiobooks", tagtree_music_menu_changed),
    /* on at first, though a stock iPod classic has it off: Artists without
       the compilations then (root_menu_compilations_changed()) */
    OFFON_SETTING(0, music_menu_show[MUSIC_SECTION_COMPILATIONS],
                  LANG_COMPILATIONS, true, "music menu compilations",
                  root_menu_compilations_changed),
    OFFON_SETTING(0, music_menu_recently_added, LANG_RECENTLY_ADDED, true,
                  "music menu recently added", tagtree_music_menu_changed),
    /* by name, so the row's order is free; only on Select, as it stops the
       music and loads the theme. Its list turns a copy, as every list is
       drawn in the theme the setting names */
    CHOICE_SETTING(F_TEMPVAR|F_CB_ON_SELECT_ONLY|F_CB_ONLY_IF_CHANGED, ui_theme, LANG_THEME,
                   UI_THEME_CLASSIC, "ui theme", "classic,modern,neo,dieter", ui_theme_changed,
                   UI_THEME_COUNT, ID2P(LANG_THEME_CLASSIC), ID2P(LANG_THEME_MODERN),
                   ID2P(LANG_THEME_NEO), ID2P(LANG_THEME_DIETER)),
#if CONFIG_KEYPAD == IPOD_4G_PAD && !defined(IPOD_MINI)
    /* Settings > General: Low, the default, a step 6 of the click wheel's 96
       places, 16 a turn, and the first 4 places of a touch dropped; Medium,
       4, 24 a turn, and the 4 dropped; High, 4 and none dropped, the wheel as
       it was (wheel_policy.h's order) */
    CHOICE_SETTING(0, wheel_sensitivity, LANG_WHEEL_SENSITIVITY,
                   WHEEL_SENSITIVITY_LOW, "wheel sensitivity", "low,medium,high",
                   wheel_sensitivity_changed, 3, ID2P(LANG_WHEEL_SENSITIVITY_LOW),
                   ID2P(LANG_WHEEL_SENSITIVITY_MEDIUM), ID2P(LANG_WHEEL_SENSITIVITY_HIGH)),
#endif
    /* Music > Albums' Sort By, in the menu of a held Select in the list
       (onplay.c), and nowhere in Settings */
    CHOICE_SETTING(0, albums_sort, LANG_SORT_BY, 0, "albums sort",
                   "year,name,artist", NULL, 3, ID2P(LANG_SORT_YEAR),
                   ID2P(LANG_SORT_NAME), ID2P(LANG_SORT_ARTIST)),
    /* and an artist's All Songs', one for all of them */
    CHOICE_SETTING(0, all_songs_sort, LANG_SORT_BY, 0, "all songs sort",
                   "album,name", NULL, 2, ID2P(LANG_SORT_ALBUM),
                   ID2P(LANG_SORT_NAME)),
    /* and Music > Songs' */
    CHOICE_SETTING(0, songs_sort, LANG_SORT_BY, 0, "songs sort",
                   "name,artist,album,year", NULL, 4, ID2P(LANG_SORT_NAME),
                   ID2P(LANG_SORT_ARTIST), ID2P(LANG_SORT_ALBUM),
                   ID2P(LANG_SORT_YEAR)),
    /* and Playlists', one for its top and all its folders */
    CHOICE_SETTING(0, playlists_sort, LANG_SORT_BY, 0, "playlists sort",
                   "a-z,z-a", NULL, 2, ID2P(LANG_SORT_A_Z), ID2P(LANG_SORT_Z_A)),
    /* and an artist's albums', one for all the artists', album artists' and
       composers' lists of albums */
    CHOICE_SETTING(0, artist_albums_sort, LANG_SORT_BY, 0, "artist albums sort",
                   "year,name", NULL, 2, ID2P(LANG_SORT_YEAR),
                   ID2P(LANG_SORT_NAME)),
    /* and Music > Podcasts' shows' */
    CHOICE_SETTING(0, podcasts_sort, LANG_SORT_BY, 0, "podcasts sort",
                   "a-z,newest", NULL, 2, ID2P(LANG_SORT_A_Z),
                   ID2P(LANG_SORT_NEWEST_EPISODE)),
    /* Settings > Appearance: Albums' rows with each album's year and album
       artist under its name, and the albums' covers beside them in their
       lists */
    OFFON_SETTING(0, album_artists, LANG_ARTISTS_IN_ALBUMS, true,
                  "album artists", tagtree_album_rows_changed),
    OFFON_SETTING(0, list_covers, LANG_COVERS_IN_LISTS, true,
                  "list covers", list_covers_changed),
    /* and with it the covers beside Artists' rows and Playlists', their
       tables' memory taken or let go as they're switched */
    OFFON_SETTING(0, artist_covers, LANG_ARTIST_COVERS, true,
                  "artist covers", list_covers_changed),
    OFFON_SETTING(0, playlist_covers, LANG_PLAYLIST_COVERS, true,
                  "playlist covers", list_covers_changed),
    /* the hint of where Sort By is, how many times it showed: no row */
    INT_SETTING(0, sort_by_hints, -1, 0, "sort by hints", UNIT_INT, 0,
                SORT_BY_HINTS, 1, NULL, NULL, NULL),
    OFFON_SETTING(0, list_scrollbar, LANG_LIST_SCROLLBAR, true,
                  "list scrollbar", NULL),
#if (CONFIG_BATTERY_MEASURE != 0)
    /* Settings > Appearance, after the theme's rows: the battery's level
       beside its glyph in every status line, as iOS's Battery Percentage;
       off, as on a stock iPod. The skins read it (%St) */
    OFFON_SETTING(0, battery_percentage, LANG_BATTERY_PERCENTAGE, false,
                  "battery percentage", battery_percentage_changed),
#endif
    OFFON_SETTING(0, jump_by_letter, LANG_JUMP_BY_LETTER, true,
                  "jump by letter", NULL),
    OFFON_SETTING(0, moving_cover, LANG_MOVING_COVER, false,
                  "moving cover", menu_cover_changed),
#ifdef UI_MAIN_MENU_PANE
    /* Settings > Appearance: the iPod photo's main menu with the cover
       beside it, or the screen's width */
    OFFON_SETTING(0, menu_pane, LANG_COVER_BESIDE_MENU, true,
                  "cover beside menu", menu_cover_pane_changed),
#endif
    /* Settings > Music Menu, after the sections: Artists and a genre's
       artists by the albums' artists */
    OFFON_SETTING(0, artists_by_album_artist, LANG_GROUP_BY_ALBUM_ARTIST, true,
                  "group by album artist", root_menu_artists_grouping_changed),
    /* Settings > Main Menu: Music's sections are off, as on a stock iPod */
    OFFON_SETTING(0, main_menu_show[MAIN_MENU_MUSIC], LANG_MUSIC, true,
                  "main menu music", NULL),
    OFFON_SETTING(0, main_menu_show[MAIN_MENU_SECTION + 0], LANG_COVER_FLOW, false,
                  "main menu cover flow", NULL),
    OFFON_SETTING(0, main_menu_show[MAIN_MENU_SECTION + 1], LANG_SEARCH, false,
                  "main menu search", NULL),
    OFFON_SETTING(0, main_menu_show[MAIN_MENU_SECTION + 2], LANG_PLAYLISTS, false,
                  "main menu playlists", NULL),
    OFFON_SETTING(0, main_menu_show[MAIN_MENU_SECTION + 3], LANG_ARTISTS, false,
                  "main menu artists", NULL),
    OFFON_SETTING(0, main_menu_show[MAIN_MENU_SECTION + 4], LANG_ALBUMS, false,
                  "main menu albums", NULL),
    OFFON_SETTING(0, main_menu_show[MAIN_MENU_SECTION + 5], LANG_SONGS, false,
                  "main menu songs", NULL),
    OFFON_SETTING(0, main_menu_show[MAIN_MENU_SECTION + 6], LANG_PODCASTS, false,
                  "main menu podcasts", NULL),
    OFFON_SETTING(0, main_menu_show[MAIN_MENU_SECTION + 7], LANG_GENRES, false,
                  "main menu genres", NULL),
    OFFON_SETTING(0, main_menu_show[MAIN_MENU_SECTION + 8], LANG_COMPOSERS, false,
                  "main menu composers", NULL),
    OFFON_SETTING(0, main_menu_show[MAIN_MENU_SECTION + 9], LANG_AUDIOBOOKS, false,
                  "main menu audiobooks", NULL),
    OFFON_SETTING(0, main_menu_show[MAIN_MENU_SECTION + MUSIC_SECTION_COMPILATIONS],
                  LANG_COMPILATIONS, false, "main menu compilations", NULL),
    OFFON_SETTING(0, main_menu_show[MAIN_MENU_PHOTOS], LANG_PHOTOS, true,
                  "main menu photos", NULL),
    OFFON_SETTING(0, main_menu_show[MAIN_MENU_EXTRAS], LANG_EXTRAS, true,
                  "main menu extras", NULL),
    OFFON_SETTING(0, main_menu_show[MAIN_MENU_SHUFFLE_SONGS], LANG_SHUFFLE_SONGS, true,
                  "main menu shuffle songs", NULL),
    OFFON_SETTING(0, main_menu_shuffle_albums, LANG_SHUFFLE_ALBUMS, false,
                  "main menu shuffle albums", NULL),
#endif
    /* Settings > Now Playing Menu: all of it, as it was */
    OFFON_SETTING(0, wps_menu_show[WPS_MENU_COVER_FLOW], LANG_COVER_FLOW, true,
                  "now playing menu cover flow", NULL),
    OFFON_SETTING(0, wps_menu_show[WPS_MENU_GO_TO_ARTIST], LANG_GO_TO_ARTIST, true,
                  "now playing menu go to artist", NULL),
    OFFON_SETTING(0, wps_menu_show[WPS_MENU_GO_TO_ALBUM], LANG_GO_TO_ALBUM, true,
                  "now playing menu go to album", NULL),
    OFFON_SETTING(0, wps_menu_show[WPS_MENU_SHUFFLE], LANG_SHUFFLE, true,
                  "now playing menu shuffle", NULL),
    OFFON_SETTING(0, wps_menu_show[WPS_MENU_REPEAT], LANG_REPEAT, true,
                  "now playing menu repeat", NULL),
    OFFON_SETTING(0, wps_menu_show[WPS_MENU_CURRENT_PLAYLIST], LANG_UP_NEXT,
                  true, "now playing menu current playlist", NULL),
    OFFON_SETTING(0, wps_menu_show[WPS_MENU_ON_THE_GO], LANG_ADD_TO_ON_THE_GO, true,
                  "now playing menu on-the-go", NULL),
    OFFON_SETTING(0, wps_menu_show[WPS_MENU_VOLUME_LIMIT], LANG_VOLUME_LIMIT, true,
                  "now playing menu volume limit", NULL),
    OFFON_SETTING(0, wps_menu_show[WPS_MENU_EQ], LANG_EQUALIZER, true,
                  "now playing menu eq", NULL),
    OFFON_SETTING(0, wps_menu_show[WPS_MENU_SOUND_CHECK], LANG_REPLAYGAIN_MODE, true,
                  "now playing menu sound check", NULL),
    OFFON_SETTING(0, wps_menu_show[WPS_MENU_BRIGHTNESS], LANG_BRIGHTNESS, true,
                  "now playing menu brightness", NULL),
    OFFON_SETTING(0, wps_menu_show[WPS_MENU_COVER_COLOURS], LANG_COVER_COLOURS, true,
                  "now playing menu cover colours", NULL),
    OFFON_SETTING(0, wps_menu_show[WPS_MENU_DARK_THEME], LANG_DARK_THEME, true,
                  "now playing menu dark theme", NULL),
    OFFON_SETTING(0, wps_menu_show[WPS_MENU_NIGHT_MODE], LANG_NIGHT_MODE, true,
                  "now playing menu night mode", NULL),
#ifdef HAVE_PITCHCONTROL
    /* How fast podcasts and audiobooks play, set with Select. config.cfg keeps the
       stock iPod's slower, normal, faster; then the speeds' names up to the top. */
#if SPEECH_SPEED_TOP >= 200
#define SPEEDS_OVER_CFG ",1.5x,1.75x,2x"
#elif SPEECH_SPEED_TOP >= 175
#define SPEEDS_OVER_CFG ",1.5x,1.75x"
#elif SPEECH_SPEED_TOP >= 150
#define SPEEDS_OVER_CFG ",1.5x"
#else
#define SPEEDS_OVER_CFG ""
#endif
#define SPEECH_SPEED_FLAGS (F_TEMPVAR|F_CB_ON_SELECT_ONLY|F_CB_ONLY_IF_CHANGED)
    CHOICE_SETTING(SPEECH_SPEED_FLAGS, podcast_speed, LANG_PODCAST_SPEED, 0,
                   "podcast speed", "normal,1.25x" SPEEDS_OVER_CFG,
                   podcast_speed_changed, PODCAST_SPEEDS,
                   ID2P(LANG_AUDIOBOOK_NORMAL), ID2P(LANG_SPEED_125),
                   ID2P(LANG_SPEED_150), ID2P(LANG_SPEED_175),
                   ID2P(LANG_SPEED_200)),
    CHOICE_SETTING(SPEECH_SPEED_FLAGS, audiobook_speed, LANG_AUDIOBOOK_SPEED, 1,
                   "audiobook speed", "slower,normal,faster" SPEEDS_OVER_CFG,
                   audiobook_speed_changed, AUDIOBOOK_SPEEDS,
                   ID2P(LANG_SPEED_075), ID2P(LANG_AUDIOBOOK_NORMAL),
                   ID2P(LANG_SPEED_125), ID2P(LANG_SPEED_150),
                   ID2P(LANG_SPEED_175), ID2P(LANG_SPEED_200)),
    /* Settings > Playback > Pitch: music's speed and pitch together, in per
       cent, chosen in its list with Select (or in Now Playing's view of it,
       wps.c) and heard at once */
    INT_SETTING(F_TEMPVAR|F_CB_ON_SELECT_ONLY|F_CB_ONLY_IF_CHANGED, music_pitch,
                LANG_MUSIC_PITCH, 100, "music pitch", UNIT_PERCENT,
                MUSIC_PITCH_MIN, MUSIC_PITCH_MAX, 1, formatter_music_pitch,
                getlang_music_pitch, music_pitch_changed),
    /* Settings > Playback > Pitch in Now Playing: Pitch's view in Now
       Playing's Select cycle, after the scrubber (wps.c) */
    OFFON_SETTING(0, music_pitch_view, LANG_MUSIC_PITCH_VIEW, false,
                  "pitch in now playing", NULL),
#endif
   CUSTOM_SETTING(0, root_menu_customized,
                  LANG_ROCKBOX_TITLE, /* lang string here is never actually used */
                  NULL, "root menu order",
                  root_menu_load_from_cfg, root_menu_write_to_cfg,
                  root_menu_is_changed, root_menu_set_default),

#if defined(DX50) || defined(DX90)
    CHOICE_SETTING(0,
                   governor,
                   LANG_IBASSO_FREQ_SCALING_GOVERNOR,
                   GOVERNOR_POWERSAVE,
                   "freq scaling governor",
                   "conservative,ondemand,interactive,powersave,performance",
                   ibasso_set_governor,
                   5,
                   "Conservative",
                   "Ondemand",
                   "Interactive",
                   "Powersave",
                   "Performance"),
#endif
#ifdef HAVE_USB_ASK
    /* Settings > USB, under General: Sync, the default, as a stock iPod;
       Charge Only; or Ask Every Time, charge-only until the question at a
       computer's connection is answered (usb_screen.c). Its list has a hint
       for each value (option_select.c); applied as a value is chosen */
    CHOICE_SETTING(F_TEMPVAR|F_CB_ON_SELECT_ONLY|F_CB_ONLY_IF_CHANGED,
                   usb_mode, LANG_USB_ROW, USB_MODE_MASS_STORAGE, "usb mode",
                   "mass storage,charge,ask", usb_set_mode, 3,
                   ID2P(LANG_USB_SYNC), ID2P(LANG_USB_CHARGE_ONLY),
                   ID2P(LANG_USB_ASK)),
#elif !defined(SIMULATOR) && !defined(USB_NONE) && (defined(HAVE_USB_ADB) || defined(HAVE_USB_POWER))
    CHOICE_SETTING(0,
                   usb_mode,
                   LANG_USB_MODE,
                   USBMODE_DEFAULT,
                   "usb mode",
                   "mass storage,charge"
#if defined(HAVE_USB_ADB)
                   ",adb"
#endif
                   ,
                   usb_set_mode,
#if defined(HAVE_USB_ADB)
                   3,
#else
                   2,
#endif
                   ID2P(LANG_USB_MODE_MASS_STORAGE),
                   ID2P(LANG_USB_MODE_CHARGE)
#if defined(HAVE_USB_ADB)
                   ,ID2P(LANG_USB_MODE_ADB)
#endif
        ),
#endif
#if defined(BUTTON_REC) || \
    (CONFIG_KEYPAD == GIGABEAT_PAD) || \
    (CONFIG_KEYPAD == IPOD_4G_PAD) || \
    (CONFIG_KEYPAD == IRIVER_H10_PAD)
    OFFON_SETTING(0, clear_settings_on_hold, LANG_CLEAR_SETTINGS_ON_HOLD,
                  true, "clear settings on hold", NULL),
#endif
#if defined(HAVE_EROS_QN_CODEC)
    CHOICE_SETTING(0, hp_lo_select, LANG_HP_LO_SELECT, 0, "headphone lineout select",
    "auto,headphone,lineout", hp_lo_select_apply, 3,
    ID2P(LANG_AUTO), ID2P(LANG_HEADPHONE), ID2P(LANG_LINEOUT)),
#endif
    OFFON_SETTING(0, playback_log, LANG_LOGGING, false, "play log", NULL),
#if defined(HAVE_GENERAL_PURPOSE_LED)
    OFFON_SETTING(0, use_led_indicators, LANG_USE_LED_INDICATORS, false, "LED indicators", NULL),
#endif
    /* Settings > Appearance > Colour: the tone of a theme that has one, in
       the order of enum ui_tone_colour; taken on Select, as it draws the
       screen again. Read by name: Multicolor came first in 1.4.1, the
       default for a config.cfg that names none, as 1.4.0's default Desert
       wasn't written */
    CHOICE_SETTING(F_CB_ON_SELECT_ONLY|F_CB_ONLY_IF_CHANGED, theme_colour,
                   LANG_THEME_COLOUR, UI_TONE_DEFAULT, "theme colour",
                   "multicolor,red,yellow,green,teal,blue,purple,pink,orange,"
                   "desert,olive,glacier,deep blue,burgundy", theme_colour_changed,
                   UI_TONE_COUNT, ID2P(LANG_COLOUR_MULTICOLOR),
                   ID2P(LANG_COLOUR_RED), ID2P(LANG_COLOUR_YELLOW),
                   ID2P(LANG_COLOUR_GREEN), ID2P(LANG_COLOUR_TEAL),
                   ID2P(LANG_COLOUR_BLUE), ID2P(LANG_COLOUR_PURPLE),
                   ID2P(LANG_COLOUR_PINK), ID2P(LANG_COLOUR_ORANGE),
                   ID2P(LANG_COLOUR_DESERT), ID2P(LANG_COLOUR_OLIVE),
                   ID2P(LANG_COLOUR_GLACIER), ID2P(LANG_COLOUR_DEEP_BLUE),
                   ID2P(LANG_COLOUR_BURGUNDY)),
    /* Settings > Appearance > Tinted Background: off, the surfaces are
       neutral greys and the colour is the selection's and the marks' */
    OFFON_SETTING(0, tinted_background, LANG_TINTED_BACKGROUND, false,
                  "tinted background", tinted_background_changed),
    /* Settings > Appearance > Colour in Classic, in the order of enum
       ui_accent_colour; taken on Select, as it draws the screen again. Read
       by name; Blue, Classic's own, the default */
    CHOICE_SETTING(F_CB_ON_SELECT_ONLY|F_CB_ONLY_IF_CHANGED, classic_colour,
                   LANG_THEME_COLOUR, UI_ACCENT_DEFAULT, "classic colour",
                   "multicolor,blue,purple,pink,hot pink,red,orange,yellow,green,"
                   "graphite",
                   classic_colour_changed, UI_ACCENT_COUNT,
                   ID2P(LANG_COLOUR_MULTICOLOR), ID2P(LANG_COLOUR_BLUE),
                   ID2P(LANG_COLOUR_PURPLE), ID2P(LANG_COLOUR_PINK),
                   ID2P(LANG_COLOUR_HOT_PINK), ID2P(LANG_COLOUR_RED),
                   ID2P(LANG_COLOUR_ORANGE), ID2P(LANG_COLOUR_YELLOW),
                   ID2P(LANG_COLOUR_GREEN), ID2P(LANG_COLOUR_GRAPHITE)),
    /* Settings > Appearance > Colour in Dieter: its signal colour, in the
       order of enum ui_signal_colour; taken on Select, as it draws the
       screen again. Read by name; Orange the default */
    CHOICE_SETTING(F_CB_ON_SELECT_ONLY|F_CB_ONLY_IF_CHANGED, dieter_colour,
                   LANG_THEME_COLOUR, UI_SIGNAL_DEFAULT, "dieter colour",
                   "orange,red,yellow,green", dieter_colour_changed, UI_SIGNAL_COUNT,
                   ID2P(LANG_COLOUR_ORANGE), ID2P(LANG_COLOUR_RED),
                   ID2P(LANG_COLOUR_YELLOW), ID2P(LANG_COLOUR_GREEN)),
#ifdef HAVE_SCROBBLER
    /* Settings > Playback > Last.fm: the plays in /.scrobbler.log, for an
       uploader to send to Last.fm. On unless switched off, so that the plays
       are there when the uploader is first used */
    OFFON_SETTING(0, scrobbler, LANG_LASTFM, true, "last.fm",
                  scrobbler_setting),
#endif
#ifdef HAVE_CAR_SETTING
    /* Settings > Car, the row after USB: Standard (iAP), iPhone Mode
       (iAP 2) for cars that take only an iPhone, its memory taken when it
       is chosen and given back when another value is, or as a car's
       session that holds it ends, or USB Drive, the iPod a USB drive to a
       car (usb_iap2.h). Applied only when a value is chosen, not as the
       cursor passes over it: iPhone Mode takes memory and builds a
       table. */
    CHOICE_SETTING(F_TEMPVAR|F_CB_ON_SELECT_ONLY|F_CB_ONLY_IF_CHANGED,
                   car_mode, LANG_CAR, CAR_MODE_IAP, "car",
                   "iap,iap2,usb drive", car_mode_setting, CAR_MODES,
                   ID2P(LANG_CAR_STANDARD), ID2P(LANG_CAR_IPHONE),
                   ID2P(LANG_CAR_USB_DRIVE)),
#endif
#ifdef HAVE_BATTERY_LEVEL_HOLD
    /* .resume.cfg's: the battery level shown at a power-off on battery, to
       show again at the boot (powermgmt.c); -1 at every other save. Not in
       system_status, which plugins see */
    {F_RESUMESETTING|F_T_INT, &battery_level_kept, -1, INT(-1),
     "battery shown", UNUSED},
#endif
};

const int nb_settings = sizeof(settings)/sizeof(*settings);

const struct settings_list* get_settings_list(int*count)
{
    *count = nb_settings;
    return settings;
}
