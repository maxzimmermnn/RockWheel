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

/* The core JPEG decoder (apps/recorder/jpeg_load.c) as Cover Flow and the
   playlists' covers call it, clip_jpeg_fd() into a 240 or 60 pixel square,
   on damaged pictures that read outside the decoder's tables or buffers
   before, and on valid ones, whose rows must stay as they were:
   - ac_select.jpg: a progressive AC scan of three components naming AC
     tables 3 and 2 (review/verify/F-25.md); its DC alone is shown.
   - prog_sof_after_scan.jpg, prog_dc_then_jpeg.jpg: a second SOF after the
     first progressive scan, which switched the decoder to the DC planes it
     never filled (review/static-dynamic.md SD-01); sof_bad_prec.jpg the
     same with a SOF that fails (12-bit samples) after it set the mode.
   - prog_bad_dc_select.jpg: a progressive scan header naming DC table 14,
     refused, after which the rows of the scans before were stored with the
     DC table pointer formed from it (found by fuzzing; never read).
   - prog_stream_dc.jpg: a damaged progressive picture decoded from its DC
     scan as it streams in, which needs the DC table (found by fuzzing).
   - valid baseline and progressive pictures (4:2:0, 4:4:4, greyscale, made
     with libjpeg): the rows the resizer is given, by their count and hash,
     as the decoder gave them before these fixes.
   The resizer is replaced: it takes every row and hashes it. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include "config.h"
#include "lcd.h"
#include "jpeg_load.h"
#include "resize.h"
#include "check.h"

#undef open
#undef close

static unsigned long long row_hash;
static int rows;

int resize_on_load(struct bitmap *bm, bool dither, struct dim *src,
                   struct rowset *tmp_row, unsigned char *buf, unsigned int len,
                   const struct custom_format *cformat,
                   IF_PIX_FMT(int format_index,)
                   struct img_part* (*store_part)(void *args), void *args)
{
    (void)bm; (void)dither; (void)tmp_row; (void)buf; (void)len;
    (void)cformat;
    IF_PIX_FMT((void)format_index;)
    for (int y = 0; y < src->height; y++)
    {
        struct img_part *p = store_part(args);
        if (!p)
            break;
        const unsigned char *b = (const unsigned char *)p->buf;
        for (size_t i = 0; i < p->len * sizeof(*p->buf); i++)
        {
            row_hash ^= b[i];
            row_hash *= 1099511628211ULL;
        }
        rows++;
    }
    return 1;
}

/* the callers' requests: pictureflow's make_song(), library_playlists.c's
   cover_make() */
static const struct { int side, format, room; } calls[] = {
    { 240, FORMAT_NATIVE | FORMAT_RESIZE | FORMAT_KEEP_ASPECT, 0x40000 },
    { 60, FORMAT_NATIVE | FORMAT_RESIZE | FORMAT_DITHER, 128 * 1024 },
};
#define CALLS (int)(sizeof(calls) / sizeof(calls[0]))

static const char *dir;
static bool print_only;

static int decode(const char *name, int call)
{
    char path[1024];
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    const int fd = open(path, O_RDONLY);
    if (fd < 0)
    {
        perror(path);
        CHECK(fd >= 0);
        return -100;
    }
    unsigned char *buf = malloc(calls[call].room);
    struct bitmap bm = { .width = calls[call].side,
                         .height = calls[call].side, .data = buf };
    row_hash = 1469598103934665603ULL;
    rows = 0;
    const int rc = clip_jpeg_fd(fd, 0, 0, &bm, calls[call].room,
                                calls[call].format, NULL);
    close(fd);
    free(buf);
    return rc;
}

/* pictures that must decode as before */
static const struct
{
    const char *name;
    int rows[CALLS];
    unsigned long long hash[CALLS];
} valid[] = {
#include "valid.h"
};

int main(int argc, char **argv)
{
    dir = argc > 1 ? argv[1] : "jpeg/files";
    print_only = argc > 2 && !strcmp(argv[2], "--print");
    check_time_limit(60);

    for (size_t v = 0; v < sizeof(valid) / sizeof(valid[0]); v++)
    {
        check_case = valid[v].name;
        int r[CALLS];
        unsigned long long h[CALLS];
        for (int c = 0; c < CALLS; c++)
        {
            CHECK(decode(valid[v].name, c) > 0);
            r[c] = rows;
            h[c] = row_hash;
            if (!print_only)
            {
                CHECK_EQ(rows, valid[v].rows[c]);
                CHECK(row_hash == valid[v].hash[c]);
            }
        }
        if (print_only)
            printf("    { \"%s\", { %d, %d }, { 0x%016llxULL, 0x%016llxULL } },\n",
                   valid[v].name, r[0], r[1], h[0], h[1]);
    }
    if (print_only)
        return 0;

    for (int c = 0; c < CALLS; c++)
    {
        /* the DC scan is shown, the AC scan of three components skipped */
        check_case = "ac_select.jpg";
        CHECK(decode("ac_select.jpg", c) > 0);
        CHECK(rows > 0);
        /* a second frame header: refused, nothing stored */
        static const char *const second_sof[] = {
            "prog_sof_after_scan.jpg", "prog_dc_then_jpeg.jpg",
            "sof_bad_prec.jpg",
        };
        for (int i = 0; i < 3; i++)
        {
            check_case = second_sof[i];
            CHECK_EQ(decode(second_sof[i], c), -16);
            CHECK_EQ(rows, 0);
        }
        /* a refused scan header's DC table: decoded or refused, no UB */
        check_case = "prog_bad_dc_select.jpg";
        decode("prog_bad_dc_select.jpg", c);
        check_case = "prog_stream_dc.jpg";
        decode("prog_stream_dc.jpg", c);
    }
    check_case = NULL;
    return check_done("jpeg");
}
