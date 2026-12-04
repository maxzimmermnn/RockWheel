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
#ifndef _USB_SCREEN_H_
#define _USB_SCREEN_H_

#include <stdint.h>

#ifdef USB_NONE
#define gui_usb_screen_run(early_usb, seqnum) do {(void)seqnum;} while(0)
#else
extern void gui_usb_screen_run(bool early_usb, intptr_t seqnum);
#endif

#include "usb.h"
#ifdef HAVE_RW_USB_SCREENS
/* Each glyph of the text as drawn (Arabic's joined forms, a fallback
   font's) read into the fonts' caches, while their files may be read; in
   cache-only mode (font_set_cache_only()) only looked up, each one not in
   a cache counted as a miss (classic_power.c's Connect to Power) */
void ipod_usb_cache_letters(const char *text, int font);
#endif
#ifdef HAVE_USB_ASK
/* SYS_USB_CHARGE_HOST, and the main menu's loop: a computer that has the
   iPod in charge-only (usb_charge_host()) gets its screen once a connection,
   where that's safe: Ask Every Time's question, then the disk or the
   charging screen; or that screen at once. SYS_USB_CONNECTED once shown, so
   that the screens go back to the main menu; 0 if none */
long usb_charge_screen(void);
/* whether usb_charge_screen() would show one now */
bool usb_charge_screen_due(void);
/* After a USB session (misc.c): if it ended by the disk given back after an
   eject, the cable still in, the charging screen at once, as a stock 5G's,
   without words: true if it shows, and the caller then does the work after
   USB under it, for the screen below (usb_work_activity()). was_up is for
   usb_charge_after_session(), which follows: until a button or the cable
   out if wait, else closed at once, as when another session came
   meanwhile or the cable is out already. Each session's screen keeps its
   own was_up, so one within another's leaves the charging screen's state
   as the outer found it. */
bool usb_charge_after_session_open(bool *was_up);
void usb_charge_after_session(bool wait, bool was_up);
#endif

#endif

