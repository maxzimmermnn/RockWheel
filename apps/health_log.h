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
#ifndef _HEALTH_LOG_H
#define _HEALTH_LOG_H

#include "gcc_extensions.h"

/* What went wrong, in ROCKBOX_DIR "/health.log", for someone whose iPod
   misbehaves to send: no song's name or path goes in a line, nor anything
   that tells the very iPod. */

/* A line, kept in memory with the seconds since boot. From threads of the
   CPU only, never from an interrupt or the COP; allocates nothing and
   touches no file. */
void health_note(const char *fmt, ...) ATTRIBUTE_PRINTF(1, 2);

/* One more of a kind of event, by its name, a string that lasts (a
   literal): the kinds counted since boot go on one line at the flush when
   one has grown. From threads of the CPU only; HEALTH_TALLIES kinds at most,
   any more dropped. Allocates nothing and touches no file. */
#define HEALTH_TALLIES 6
void health_tally(const char *name);

/* The FAT's sectors read from the disk one at a time since boot, and their
   time in microseconds, 0 where the target can't tell: a step's are those
   after it less those before (fat.c). Both 0 without fat.c, as in the
   simulator. */
void health_fat_reads(unsigned long *reads, unsigned long *us);
/* A line of each step's of those, as "<what>, FAT sectors read one at a time:
   <name> <reads> in <seconds> s, ...", for the n steps with any; none
   without. For Updating Library's steps: what Cover Flow's slides and the
   covers cost on an iPod whose card is slow at small reads. */
void health_note_fat_reads(const char *what, const char *const *names,
                           const unsigned long *reads,
                           const unsigned long *us, int n);

/* A line of the volume's free clusters: as USB connects, before the flush;
   the first flush since boot adds one itself if none came before */
void health_note_free(void);

/* The lines since the last time, written: from system_flush(), so as USB
   connects and at power off, and as the iPod falls asleep (SYS_SLEEP_FLUSH,
   misc.c); not during use */
void health_flush(void);

/* As the computer lets the disk go: the time it had it is left out of the
   next line of the CPU's clocks, the USB stack's boost being no use of the
   iPod's */
void health_usb_ended(void);

#ifdef HAVE_RW_BOOT_TIMES
/* The boot's parts, in their order: each mark is the tick its part ended
   at, from the kernel's start. Marked once each, the first time; a part
   not reached stays unmarked and is left out of the line. */
enum health_boot_part
{
    BOOT_MOUNTED,       /* storage up and the volume mounted */
    BOOT_SETTINGS,      /* settings loaded */
    BOOT_DIRCACHE_INIT, /* the dircache's build started (or loaded) */
    BOOT_TAGCACHE_INIT, /* the database's thread up */
    BOOT_AUDIO,         /* playlist and audio up */
    BOOT_INIT,          /* init() done, the theme loaded */
    BOOT_DIRCACHE,      /* the dircache's build waited for (root_menu()) */
    BOOT_DATABASE,      /* the database in memory waited for */
    BOOT_FREE_COUNT,    /* the free clusters counted again, if owed */
    BOOT_LIBRARY,       /* the library's check and Updating Library */
    BOOT_MENU,          /* the first screen about to show */
    BOOT_PARTS
};
void health_boot_mark(enum health_boot_part part);
/* the line of the marks so far, once: as the first screen shows */
void health_boot_note(void);
#else
#define health_boot_mark(part) do { } while (0)
#define health_boot_note() do { } while (0)
#endif

#endif
