/***************************************************************************
 *             __________               __   ___.
 *   Open      \______   \ ____   ____ |  | _\_ |__   _______  ___
 *   Source     |       _//  _ \_/ ___\|  |/ /| __ \ /  _ \  \/  /
 *   Jukebox    |    |   (  <_> )  \___|    < | \_\ (  <_> > <  <
 *   Firmware   |____|_  /\____/ \___  >__|_ \|___  /\____/__/\_ \
 *                     \/            \/     \/    \/            \/
 *
 * Copyright (C) 2026 Max Zimmermann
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

/* What jpeg_load.c calls beyond itself, for test_jpeg.c: the file through
   the host's calls, the rest unused by the pictures it decodes (no Ogg or
   ID3 pictures, the resizer's output is test_jpeg.c's). No Rockbox headers,
   whose prototypes these needn't match. */

#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>

int sim_open(const char *p, int f, ...) { return open(p, f); }
ssize_t sim_read(int fd, void *b, size_t n) { return read(fd, b, n); }
int sim_close(int fd) { return close(fd); }
off_t sim_lseek(int fd, off_t o, int w) { return lseek(fd, o, w); }
off_t sim_ffilesize(int fd)
{
    struct stat st;
    return fstat(fd, &st) ? -1 : st.st_size;
}
void yield(void) { }
void debugf(const char *fmt, ...) { (void)fmt; }
int base64_decode(void) { return 0; }
int get_ogg_format_and_move_to_comments(void) { return 0; }
int id3_unsynchronize(void) { return 0; }
int ogg_file_init(void) { return 0; }
int ogg_file_read(void) { return -1; }
void output_row_8_native(void) { }
void recalc_dimension(void *dst, void *src) { (void)dst; (void)src; }
