/***************************************************************************
 *             __________               __   ___.
 *   Open      \______   \ ____   ____ |  | _\_ |__   _______  ___
 *   Source     |       _//  _ \_/ ___\|  |/ /| __ \ /  _ \  \/  /
 *   Jukebox    |    |   (  <_> )  \___|    < | \_\ (  <_> > <  <
 *   Firmware   |____|_  /\____/ \___  >__|_ \|___  /\____/__/\_ \
 *                     \/            \/     \/    \/            \/
 *
 * Copyright (C) 2008 by Akio Idehara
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
#ifndef _RESIZE_H_
#define _RESIZE_H_
#include "config.h"
#include "lcd.h"
#include "inttypes.h"

/****************************************************************
 * resize_on_load()
 *
 * resize bitmap on load with scaling
 *
 * If HAVE_LCD_COLOR then this func use smooth scaling algorithm
 * - downscaling both way use "Area Sampling"
 *   if IMG_RESIZE_BILINER or IMG_RESIZE_NEAREST is NOT set
 * - otherwise "Bilinear" or "Nearest Neighbour"
 *
 * If !(HAVE_LCD_COLOR) then use simple scaling algorithm "Nearest Neighbour"
 * 
 * return -1 for error
 ****************************************************************/

/* nothing needs the on-stack buffer right now */
#define MAX_SC_STACK_ALLOC 0
#define HAVE_UPSCALER 1

#define SC_OUT(n, c) (((n) + (1 << 23)) >> 24)
#ifndef SC_OUT
#define SC_OUT(n, c) (sc_mul_u32_rnd(n, (c)->recip))
#endif

struct img_part {
    int len;
#if !defined(HAVE_LCD_COLOR)    
    uint8_t *buf;
#else
    struct uint8_rgb* buf;
#endif
};

#ifdef HAVE_LCD_COLOR
/* intermediate type used by the scaler for color output. greyscale version
   uses uint32_t
*/
struct uint32_argb {
    uint32_t r;
    uint32_t g;
    uint32_t b;
    uint32_t a;
};
#endif

/* struct which contains various parameters shared between vertical scaler,
   horizontal scaler, and row output
*/
struct scaler_context {
    uint32_t h_i_val;
    uint32_t h_o_val;
    uint32_t v_i_val;
    uint32_t v_o_val;
    struct bitmap *bm;
    struct dim *src;
    unsigned char *buf;
    bool dither;
    int len;
    void *args;
    struct img_part* (*store_part)(void *);
    void (*output_row)(uint32_t,void*,struct scaler_context*);
    bool (*h_scaler)(void*,struct scaler_context*, bool);
};

#if defined(HAVE_LCD_COLOR)
#define IF_PIX_FMT(...) __VA_ARGS__
#else
#define IF_PIX_FMT(...)
#endif

struct custom_format {
    void (*output_row_8)(uint32_t,void*, struct scaler_context*);
#if defined(HAVE_LCD_COLOR)
    void (*output_row_32[2])(uint32_t,void*, struct scaler_context*);
#else
    void (*output_row_32)(uint32_t,void*, struct scaler_context*);
#endif
    unsigned int (*get_size)(struct bitmap *bm);
};

struct rowset;

extern const struct custom_format format_native;

#if defined(HAVE_RW_COVER_DECODE_TIMES) || defined(HAVE_RW_IMAGE_YIELD_GAP)
/* microseconds, wrapping; the simulator's in ticks */
#if (CONFIG_PLATFORM & PLATFORM_NATIVE) && defined(USEC_TIMER)
#define IMG_USEC() ((unsigned long)USEC_TIMER)
#elif defined(PLUGIN)
#define IMG_USEC() ((unsigned long)*rb->current_tick * (1000000 / HZ))
#else
#define IMG_USEC() ((unsigned long)current_tick * (1000000 / HZ))
#endif

/* the decoders' and the scaler's yield(): timed, and only once
   IMG_YIELD_GAP us have passed since the last */
void img_yield(void);
#else
#define img_yield() yield()
#endif

#ifdef HAVE_RW_COVER_DECODE_TIMES
/* Where the time of the last clip_jpeg_fd() went, set by it and by
   resize_on_load(), for the covers' lines in health.log. Cover Flow, whose
   decoder is the core's (rb->clip_jpeg_fd), reads the core's through
   rb->img_times; a plugin that links pluginlib's copy has its own. A decode
   by another thread in the meantime (album art for playback) adds to it. */
struct img_times
{
    long cpu_hz;          /* the clock as it started */
    long cpu_hz_low;      /* the lowest as the rows were decoded */
    unsigned long start;  /* IMG_USEC() as it started */
    unsigned long head;   /* us: markers, tables, progressive scans */
    unsigned long rows;   /* us: rows decoded, yields left out */
    unsigned long scale;  /* us: the scaler, yields left out */
    unsigned long others; /* us: other threads, in the decoder's yields */
    unsigned int yields;
};
extern struct img_times img_times;

#if !(CONFIG_PLATFORM & PLATFORM_NATIVE)
#define IMG_CPU_HZ() 0L
#elif defined(PLUGIN)
#define IMG_CPU_HZ() (*rb->cpu_frequency)
#else
#define IMG_CPU_HZ() cpu_frequency
#endif
#endif /* HAVE_RW_COVER_DECODE_TIMES */

int recalc_dimension(struct dim *dst, struct dim *src);

int resize_on_load(struct bitmap *bm, bool dither,
                   struct dim *src, struct rowset *tmp_row,
                   unsigned char *buf, unsigned int len,
                   const struct custom_format *cformat,
                   IF_PIX_FMT(int format_index,)
                   struct img_part* (*store_part)(void *args),
                   void *args);

#endif /* _RESIZE_H_ */
