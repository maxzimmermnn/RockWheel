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
#ifndef CLASSIC_POWER_H
#define CLASSIC_POWER_H

#include "config.h"
#include <stdbool.h>

#ifdef HAVE_RW_USB_SCREENS
/* Classic's charging, USB and low-battery screens in the iPod classic's
   form (classic_power.c). The draws and redraws below draw into the whole
   screen's viewport, which the caller has set; the draws leave the display
   to the caller, the redraws update their rectangles. Connect to Power
   sets its own viewport and updates the display. */

/* The charging screen: the bar with its title, the battery green to the
   level (0..100) with the bolt while charging, or whole with the plug; low,
   a battery below the disk's safe level, the red sliver and the warning
   triangle instead. words in words_font under it, or NULL */
void classic_charge_draw(const char *title, int title_font, bool charging, int level,
                         bool low, const char *words, int words_font);
/* the first column past the green a level draws: a change of it is what
   classic_charge_redraw() is for */
int classic_charge_fill(int level);
/* the battery again at another level, while charging and not low, and its
   reflection, the ground under them first; the display's rectangle updated */
void classic_charge_redraw(int level);

/* The USB screens: the bar with the name at name_x and a light battery at
   the level, the orange disc with the dock connector, or its arrow once
   ejected, the bold line head and the line sub under it, or none */
void classic_usb_draw(const char *name, int name_font, int name_x, int level, bool ejected,
                      const char *head, int head_font, const char *sub, int sub_font);
/* the bar's battery's left column */
int classic_usb_icon_left(void);
/* how much of the bar's battery a level fills, in columns */
int classic_usb_icon_fill(int level);
/* that battery again; the display's rectangle updated */
void classic_usb_icon_redraw(int level);

/* Connect to Power, Classic's in place of "Battery empty!" at a power-off
   on a battery too low for the disk: nothing is read from it, the words
   only if each of their glyphs is in memory, the art alone otherwise. The
   display updated. False, and nothing drawn, in another theme */
bool classic_power_empty_screen(void);
/* Connect to Power's glyphs read into the UI font's cache, while the disk
   may be read: as the language or the fonts are set */
void classic_power_prime(void);
#else
static inline void classic_power_prime(void) {}
#endif

#endif
