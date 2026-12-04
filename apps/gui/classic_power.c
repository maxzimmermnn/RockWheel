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

/* Classic's charging, USB and low-battery screens in the iPod classic's
   form, our own art (the mockups of charge-classic, round 3): a slate
   ground under a dark bar of the status bar's height, a glass battery
   between chrome caps with its reflection, an amber warning triangle, an
   orange disc with a dock connector. The same in light and dark Classic, as
   stock's are dark.

   All of it is drawn here into the frame buffer from classic_charge_art.h
   (themes/tools/make_classic_charge.py) but the bolt and the plug, its only
   masks: nothing is allocated, as these screens show while music plays,
   and the art reads nothing from the disk. Their text may read a glyph
   missing from a font's cache, but for the USB session, whose callers read
   each one in before the computer takes the disk, and Connect to Power,
   which reads none. A reflection reads back the rows just drawn. The
   triangle's, the "!"'s and the disc's edges are anti-aliased by their
   distance from a pixel's middle, the caps' and the terminal's corners by
   sampled tables. */

#include "config.h"

#ifdef HAVE_RW_USB_SCREENS
#include <stdbool.h>
#include <limits.h>
#include "system.h"
#include "lcd.h"
#include "font.h"
#include "lang.h"
#include "language.h"
#include "settings.h"
#include "viewport.h"
#include "ui_theme.h"
#include "usb_screen.h"
#include "classic_power.h"
#include "classic_charge_art.h"

extern void lcd_alpha_bitmap_part(const unsigned char *src, int src_x,
                                  int src_y, int stride, int x, int y,
                                  int width, int height);

/* a colour in sixteenths of its 8-bit levels, 0..4080 */
struct col { int r, g, b; };

static const struct col WHITE = { 4080, 4080, 4080 };
static const struct col BLACK = { 0, 0, 0 };

static struct col rgb(unsigned long v)
{
    return (struct col){ (int)((v >> 16) & 0xff) * 16, (int)((v >> 8) & 0xff) * 16,
                         (int)(v & 0xff) * 16 };
}

static inline int clamp(int v, int lo, int hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

static inline int iabs(int v)
{
    return v < 0 ? -v : v;
}

/* t of 4096 of the way from a to b */
static struct col mix(struct col a, struct col b, int t)
{
    t = clamp(t, 0, 4096);
    return (struct col){ (a.r * (4096 - t) + b.r * t + 2048) >> 12,
                         (a.g * (4096 - t) + b.g * t + 2048) >> 12,
                         (a.b * (4096 - t) + b.b * t + 2048) >> 12 };
}

/* c darkened to k of 256 */
static struct col darker(struct col c, int k)
{
    return (struct col){ (c.r * k + 128) >> 8, (c.g * k + 128) >> 8, (c.b * k + 128) >> 8 };
}

/* the colour at p of 4096 down a table of stops, linear between them */
static struct col stop_at(const struct cc_stop *s, int n, int p)
{
    const int x = clamp(p, 0, 4096) * 255; /* of 255 * 4096 */
    if (x <= s[0].p * 4096)
        return (struct col){ s[0].r * 16, s[0].g * 16, s[0].b * 16 };
    for (int i = 1; i < n; i++)
    {
        if (x <= s[i].p * 4096)
        {
            const struct col a = { s[i - 1].r * 16, s[i - 1].g * 16, s[i - 1].b * 16 };
            const struct col b = { s[i].r * 16, s[i].g * 16, s[i].b * 16 };
            return mix(a, b, (x - s[i - 1].p * 4096) / (s[i].p - s[i - 1].p));
        }
    }
    return (struct col){ s[n - 1].r * 16, s[n - 1].g * 16, s[n - 1].b * 16 };
}
#define STOP(table, p) stop_at(table, ARRAYLEN(table), p)

/* x of 4096 to one of cc_pow's powers, of 4096 */
static int power(int which, int x)
{
    const unsigned short *t = cc_pow[which];
    x = clamp(x, 0, 4096);
    const int i = x >> 8;
    if (i >= 16)
        return t[16];
    return t[i] + (((t[i + 1] - t[i]) * (x & 255) + 128) >> 8);
}

static unsigned int isqrt(unsigned int v)
{
    unsigned int r = 0, bit = 1u << 30;
    while (bit > v)
        bit >>= 2;
    while (bit)
    {
        if (v >= r + bit)
        {
            v -= r + bit;
            r = (r >> 1) + bit;
        }
        else
            r >>= 1;
        bit >>= 2;
    }
    return r;
}

/* the screen's colour nearest */
static fb_data near565(struct col c)
{
    return FB_RGBPACK_LCD(clamp((c.r * 31 + 2040) / 4080, 0, 31),
                          clamp((c.g * 63 + 2040) / 4080, 0, 63),
                          clamp((c.b * 31 + 2040) / 4080, 0, 31));
}

/* or by a 4x4 ordered dither, a slow gradient without bands */
static const unsigned char bayer[16] = { 0, 8, 2, 10, 12, 4, 14, 6,
                                         3, 11, 1, 9, 15, 7, 13, 5 };

static fb_data dither565(struct col c, int x, int y)
{
    const int d = (2 * bayer[((y & 3) << 2) | (x & 3)] + 1) * 4080;
    return FB_RGBPACK_LCD(clamp((c.r * 992 + d) / 130560, 0, 31),
                          clamp((c.g * 2016 + d) / 130560, 0, 63),
                          clamp((c.b * 992 + d) / 130560, 0, 31));
}

static struct col pixel(int x, int y)
{
    const fb_data p = *FBADDR(x, y);
    return (struct col){ FB_UNPACK_RED(p) * 16, FB_UNPACK_GREEN(p) * 16,
                         FB_UNPACK_BLUE(p) * 16 };
}

/* c over the pixel, a of 4096 of it */
static void blend(int x, int y, struct col c, int a)
{
    if (a <= 0 || x < 0 || y < 0 || x >= LCD_WIDTH || y >= LCD_HEIGHT)
        return;
    *FBADDR(x, y) = near565(a >= 4096 ? c : mix(pixel(x, y), c, a));
}

static void fill(int x, int y, int w, int h, struct col c)
{
    const fb_data v = near565(c);
    for (int r = y; r < y + h; r++)
    {
        fb_data *p = FBADDR(x, r);
        for (int i = 0; i < w; i++)
            p[i] = v;
    }
}

/* ---------------------------------------------------------------- frame */

/* The slate ground of the rectangle, under a bar of top rows or none: the
   middle column's colour, the sides darker toward the top, by up to 25
   levels there and 3 at the foot, the more the nearer the edge; dithered */
static void ground(int top, int x0, int y0, int w, int h)
{
    /* 1 - (1 - d^2)^1.5 of 4096, d a column's distance from the middle */
    short side[LCD_WIDTH / 2];
    const int half = LCD_WIDTH - 1; /* the distance's unit, in half columns */
    for (int i = 0; i < LCD_WIDTH / 2; i++)
    {
        const int a = 2 * i + 1;
        side[i] = 4096 - power(CC_POW_1_5, 4096 - a * a * 4096 / (half * half));
    }
    for (int y = y0; y < y0 + h; y++)
    {
        const int v = (y - top) * 4096 / (LCD_HEIGHT - 1 - top);
        const struct col mid = STOP(cc_ground, v);
        const int levels = 16 * CC_GROUND_SIDE_FOOT
            + ((16 * (CC_GROUND_SIDE_TOP - CC_GROUND_SIDE_FOOT)
                * power(CC_POW_1_6, 4096 - v) + 2048) >> 12);
        fb_data *p = FBADDR(x0, y);
        for (int x = x0; x < x0 + w; x++)
        {
            const int k = (levels * side[(iabs(2 * x - half) - 1) >> 1] + 2048) >> 12;
            const struct col c = { mid.r - ((k * 243 + 128) >> 8), mid.g - k,
                                   mid.b - ((k * 269 + 128) >> 8) };
            *p++ = dither565(c, x, y);
        }
    }
}

/* the bar's rows across the columns given: a light top row, a gradient
   down to a dark foot row */
static void bar(int x0, int w)
{
    for (int y = 0; y < CC_BAR_H; y++)
    {
        const struct col c = y == 0 ? rgb(CC_BAR_TOP)
            : y == CC_BAR_H - 1 ? rgb(CC_BAR_FOOT)
            : mix(rgb(CC_BAR_FROM), rgb(CC_BAR_TO), (y - 1) * 4096 / MAX(1, CC_BAR_H - 3));
        fill(x0, y, w, 1, c);
    }
}

/* at x, y as given in every language: the whole screen's viewport is
   aligned right in Arabic and Hebrew, which would mirror x, and the art
   isn't mirrored */
static void text(const char *s, int font, int x, int y, unsigned long ink)
{
    struct viewport *vp = lcd_current_viewport;
    const unsigned int flags = vp->flags;
    vp->flags &= ~VP_FLAG_ALIGNMENT_MASK;
    lcd_setfont(font);
    lcd_set_drawmode(DRMODE_FG);
    lcd_set_foreground(LCD_RGBPACK((ink >> 16) & 0xff, (ink >> 8) & 0xff, ink & 0xff));
    lcd_putsxy(x, y, (const unsigned char *)s);
    lcd_set_drawmode(DRMODE_SOLID);
    vp->flags = flags;
}

/* about the screen's middle, as the mockups placed it */
static void text_centred(const char *s, int font, int y, unsigned long ink)
{
    int width;
    font_getstringsize(s, &width, NULL, font);
    text(s, font, LCD_WIDTH / 2 - width / 2, y, ink);
}

/* a reflection's row: the source row's pixels from x0 to x1 over the
   destination row's, a of 4096 of them */
static void mirror_row(int src, int dst, int x0, int x1, int a)
{
    if (dst >= LCD_HEIGHT)
        return;
    for (int x = MAX(0, x0); x <= MIN(LCD_WIDTH - 1, x1); x++)
        *FBADDR(x, dst) = dither565(mix(pixel(x, dst), pixel(x, src), a), x, dst);
}

/* the strength of a reflection's row k of rows: from a0 of 4096 to none */
static int fade(int a0, int k, int rows)
{
    return (a0 * power(CC_POW_1_25, 4096 - (2 * k + 1) * 2048 / rows) + 2048) >> 12;
}

/* -------------------------------------------------------------- battery */

enum sign { SIGN_NONE, SIGN_BOLT, SIGN_PLUG };

#define GLASS_X0 (CC_BX + CC_CAP)            /* the glass seen between the caps */
#define GLASS_X1 (CC_BX + CC_BW - CC_CAP - 1)
#define TERM_Y   (CC_BY + (CC_BH - CC_TH) / 2)
#define REFL_END (CC_BY + CC_BH + CC_REFL_GAP + CC_REFL_ROWS) /* the row under it */

/* the first column past the fill, of 3 columns at least; a full one green
   under the caps too, an empty one grey */
static int fill_end(int level, bool low)
{
    const int room = GLASS_X1 - GLASS_X0 + 1;
    int end = GLASS_X0 + (low ? CC_SLIVER
                          : level > 0 ? MAX(3, (MIN(level, 100) * room + 50) / 100) : 0);
    end = MIN(end, GLASS_X1 + 1);
    if (end == GLASS_X1 + 1)
        return CC_BX + CC_BW;
    if (end == GLASS_X0)
        return CC_BX;
    return end;
}

int classic_charge_fill(int level)
{
    return fill_end(level, false);
}

/* coverage, of 64, of pixel lx, ly of a w x h box, its corners rounded by
   the table's radius r; its left ones square where left is false */
static int rounded(int lx, int ly, int w, int h, int r, const unsigned char *corner, bool left)
{
    int cx, cy;
    if (lx < r && left)
        cx = lx;
    else if (lx >= w - r)
        cx = w - 1 - lx;
    else
        return 64;
    if (ly < r)
        cy = ly;
    else if (ly >= h - r)
        cy = h - 1 - ly;
    else
        return 64;
    return corner[cy * r + cx];
}

/* The battery: the glass a row at a time, green or the red sliver to end
   with a lit edge and its shadow, then grey; chrome caps, their columns
   shaded and corners rounded, and the terminal; its reflection, then the
   sign, which isn't reflected */
static void battery(int end, bool red, enum sign sign)
{
    const int X = CC_BX, Y = CC_BY, BW = CC_BW, BH = CC_BH;
    const bool edge = GLASS_X0 < end && end <= GLASS_X1;
    for (int i = 0; i < BH; i++)
    {
        const int p = i * 4096 / (BH - 1);
        const struct col g = red ? STOP(cc_red_glass, p) : STOP(cc_green, p);
        const struct col e = STOP(cc_grey, p);
        fb_data *row = FBADDR(0, Y + i);
        for (int x = X + 2; x < X + BW - 2; x++)
        {
            struct col c = x < end ? g : e;
            if (edge && x == end - 1)
                c = mix(c, WHITE, 901);    /* 0.22 toward white */
            else if (edge && x == end)
                c = darker(c, 189);        /* 0.74 */
            row[x] = near565(c);
        }
    }
    const int cy0 = Y + 1, ch = BH - 2;
    for (int i = 0; i < ch; i++)
    {
        const struct col c = STOP(cc_chrome, i * 4096 / (ch - 1));
        for (int k = 0; k < CC_CAP; k++)
        {
            /* the left cap's column k and the right's mirrored */
            const int a = rounded(k, i, CC_CAP, ch, CC_CAP_R, cc_cap_corner, true) << 6;
            const struct col s = darker(c, cc_cap_shade[k]);
            blend(X + k, cy0 + i, s, a);
            blend(X + BW - 1 - k, cy0 + i, s, a);
        }
    }
    for (int i = 0; i < CC_TH; i++)
    {
        const struct col c = STOP(cc_chrome, i * 4096 / (CC_TH - 1));
        for (int k = 0; k < CC_TW; k++)
            blend(X + BW + k, TERM_Y + i, darker(c, cc_term_shade[k]),
                  rounded(k, i, CC_TW, CC_TH, CC_TERM_R, cc_term_corner, false) << 6);
    }
    const int foot = Y + BH - 1;
    for (int k = 0; k < CC_REFL_ROWS; k++)
    {
        const int src = foot - k;
        const bool term = src >= TERM_Y && src < TERM_Y + CC_TH;
        mirror_row(src, foot + 1 + CC_REFL_GAP + k, X, X + BW - 1 + (term ? CC_TW : 0),
                   fade(CC_REFL_A, k, CC_REFL_ROWS));
    }
    if (sign == SIGN_NONE)
        return;
    lcd_set_drawmode(DRMODE_FG);
    lcd_set_foreground(LCD_BLACK);
    if (sign == SIGN_BOLT)
        lcd_alpha_bitmap_part(cc_bolt_alpha, 0, 0, CC_BOLT_W, CC_BOLT_X, CC_BOLT_Y,
                              CC_BOLT_W, CC_BOLT_H);
    else
        lcd_alpha_bitmap_part(cc_plug_alpha, 0, 0, CC_PLUG_W, CC_PLUG_X, CC_PLUG_Y,
                              CC_PLUG_W, CC_PLUG_H);
    lcd_set_drawmode(DRMODE_SOLID);
}

/* -------------------------------------------------------------- warning */

/* The distance, in 64ths of a pixel, from a point's to a triangle grown
   by r, negative inside: t its corners (Q6) each with its edge's outward
   normal (of 16384) to the next */
static int tri_distance(const int *t, int r, int px, int py)
{
    int d[3];
    bool out = false;
    for (int i = 0; i < 3; i++)
    {
        const int *e = t + 4 * i;
        d[i] = (e[2] * (px - e[0]) + e[3] * (py - e[1])) / 16384;
        out |= d[i] > 0;
    }
    if (!out)
        return MAX(MAX(d[0], d[1]), d[2]) - r;
    int best = INT_MAX;
    for (int i = 0; i < 3; i++)
    {
        const int *e = t + 4 * i, *f = t + 4 * ((i + 1) % 3);
        const int ex = f[0] - e[0], ey = f[1] - e[1], wx = px - e[0], wy = py - e[1];
        const int along = ex * wx + ey * wy;
        int dist;
        if (along <= 0)
            dist = isqrt(wx * wx + wy * wy);
        else if (along >= ex * ex + ey * ey)
            dist = isqrt((px - f[0]) * (px - f[0]) + (py - f[1]) * (py - f[1]));
        else
            dist = iabs(d[i]);
        best = MIN(best, dist);
    }
    return best - r;
}

/* the "!": a bar narrowing down with round ends, and a dot */
static int mark_distance(int px, int py)
{
    const int dx = iabs(px - CC_TRI_CX), bar_top = CC_MARK_TOP - CC_MARK_WT / 2;
    int s;
    if (py < CC_MARK_TOP)
        s = (int)isqrt(dx * dx + (py - CC_MARK_TOP) * (py - CC_MARK_TOP)) - CC_MARK_WT / 2;
    else if (py > CC_MARK_FOOT)
        s = (int)isqrt(dx * dx + (py - CC_MARK_FOOT) * (py - CC_MARK_FOOT)) - CC_MARK_WB / 2;
    else
    {
        const int f = (py - bar_top) * 4096 / (CC_MARK_FOOT - bar_top);
        s = dx - (CC_MARK_WT * 4096 + (CC_MARK_WB - CC_MARK_WT) * f) / 8192;
    }
    const int dy = py - CC_MARK_DOT_Y;
    return MIN(s, (int)isqrt(dx * dx + dy * dy) - CC_MARK_DOT_R);
}

/* a pixel's coverage, of 64, by what is d (Q6) from its middle */
static inline int covered(int d)
{
    return clamp(32 - d, 0, 64);
}

/* The amber warning triangle in front of the battery's left end: a dark
   outline round it, a pale gloss over its upper left, golden yellow under
   it to a dark gold base, a light bevel down its left side, a white "!"
   over a golden-brown halo; then its reflection, ending before the row
   limit */
static void warning(int limit)
{
    const int x0 = (CC_TRI_CX - CC_TRI_W / 2) / 64 - 3, x1 = (CC_TRI_CX + CC_TRI_W / 2) / 64 + 3;
    const int y0 = CC_TRI_APEX / 64 - 2, y1 = CC_TRI_BASE + 2;
    const int foot = CC_TRI_BASE + 1; /* the reflection's first source row */
    const int rows = MAX(0, MIN(CC_TRI_REFL_ROWS, limit - (foot + 1)));
    short left[CC_TRI_REFL_ROWS], right[CC_TRI_REFL_ROWS];
    const struct col outline = rgb(CC_TRI_OUTLINE), bevel = rgb(CC_TRI_BEVEL);
    for (int i = 0; i < CC_TRI_REFL_ROWS; i++)
        left[i] = right[i] = -1;
    for (int y = y0; y <= y1; y++)
    {
        const int py = y * 64 + 32;
        const int p = (py - CC_TRI_TOP) * 4096 / CC_TRI_HEIGHT;
        const struct col gloss = STOP(cc_tri_gloss, p), body = STOP(cc_tri_body, p);
        const int k = foot - y; /* this row's in the reflection */
        for (int x = x0; x <= x1; x++)
        {
            const int px = x * 64 + 32;
            const int ao = covered(tri_distance(cc_tri_outer, CC_TRI_OUTER_R, px, py));
            if (!ao)
                continue;
            if (k >= 0 && k < CC_TRI_REFL_ROWS)
            {
                if (left[k] < 0)
                    left[k] = x;
                right[k] = x;
            }
            blend(x, y, outline, ao * 48); /* 0.75 */
            const int a = covered(tri_distance(cc_tri_inner, CC_TRI_INNER_R, px, py));
            if (!a)
                continue;
            /* the gloss over the line from the left side at 0.66 of the
               height to the right side at 0.33 */
            struct col c = (py - CC_GLOSS_Y0) * (CC_GLOSS_X1 - CC_GLOSS_X0)
                           < (CC_GLOSS_Y1 - CC_GLOSS_Y0) * (px - CC_GLOSS_X0) ? gloss : body;
            /* within 1.6 px of the sharp outline's left side, under its
               top 0.15 */
            if (p > 614 && ((px - CC_TRI_CX) * 2 * CC_TRI_H + (py - CC_TRI_APEX) * CC_TRI_W) * 10
                           < 1024 * 2 * CC_TRI_H)
                c = mix(c, bevel, 2253); /* 0.55 */
            blend(x, y, c, a << 6);
        }
    }
    const struct col halo = rgb(CC_MARK_HALO);
    const int mx0 = (CC_TRI_CX - CC_MARK_WT) / 64 - 3, mx1 = (CC_TRI_CX + CC_MARK_WT) / 64 + 3;
    for (int y = (CC_MARK_TOP - CC_MARK_WT) / 64 - 3;
         y <= (CC_MARK_DOT_Y + CC_MARK_DOT_R) / 64 + 3; y++)
    {
        for (int x = mx0; x <= mx1; x++)
        {
            const int s = mark_distance(x * 64 + 32, y * 64 + 32);
            blend(x, y, halo, covered(s - 64) * 24); /* grown by 1 px, 0.38 */
            blend(x, y, WHITE, covered(s) << 6);
        }
    }
    /* shortened, it fades out over its own rows */
    for (int k = 0; k < rows; k++)
    {
        if (left[k] >= 0)
            mirror_row(foot - k, foot + 1 + k, left[k], right[k],
                       fade(CC_TRI_REFL_A, k, rows));
    }
}

/* ------------------------------------------------------------ USB parts */

/* the disc's colour at p of 4096 down it: the gloss, eased into the
   orange over 0.21..0.27 */
static struct col disc_colour(int p)
{
    const int lo = 860, hi = 1106;
    if (p < lo)
        return STOP(cc_disc_gloss, p);
    if (p > hi)
        return STOP(cc_orange, p);
    return mix(STOP(cc_disc_gloss, p), STOP(cc_orange, p), (p - lo) * 4096 / (hi - lo));
}

static struct col disc_at(int y)
{
    return disc_colour((y * 64 + 32 - (CC_DISC_CY - CC_DISC_R) * 64) * 4096
                       / (2 * CC_DISC_R * 64));
}

/* The orange disc: a soft shadow a little low, a thin dark line round it, a
   colour a row, a light ring at its edge and a rim light round its lower
   half */
static void disc(void)
{
    const int cx = CC_DISC_CX * 64, cy = CC_DISC_CY * 64, r = CC_DISC_R * 64;
    const int x0 = CC_DISC_CX - CC_DISC_R - 9, x1 = CC_DISC_CX + CC_DISC_R + 9;
    const int y0 = CC_DISC_CY - CC_DISC_R - 4, y1 = CC_DISC_CY + CC_DISC_R + 10;
    const struct col edge = rgb(CC_DISC_EDGE), ring = rgb(CC_RING_LIGHT), rim = rgb(CC_RIM_LIGHT);
    for (int y = y0; y <= y1; y++)
    {
        for (int x = x0; x <= x1; x++)
        {
            const int dx = x * 64 + 32 - cx, dy = y * 64 + 32 - cy - CC_DISC_DROP;
            const int d = isqrt(dx * dx + dy * dy);
            if (d <= r - 128 || d >= r + CC_DISC_SPREAD)
                continue;
            const int f = 4096 - (d - r + 64) * 4096 / (CC_DISC_SPREAD + 64);
            blend(x, y, BLACK, (1393 * power(CC_POW_1_6, f) + 2048) >> 12); /* 0.34 */
        }
    }
    for (int y = y0; y <= y1; y++)
    {
        const int dy = y * 64 + 32 - cy;
        const struct col row = disc_at(y);
        const int low = dy * 4096 / r; /* 0 at the middle, 4096 at the foot */
        for (int x = x0; x <= x1; x++)
        {
            const int dx = x * 64 + 32 - cx;
            const int d = isqrt(dx * dx + dy * dy);
            /* the line: 1 px outside the edge */
            blend(x, y, edge, (covered(MAX(r - d, d - r - 64)) * 1843) >> 6); /* 0.45 */
            const int a = covered(d - r);
            if (!a)
                continue;
            struct col c = mix(row, ring, (2458 * power(CC_POW_1_2,
                                   4096 - (r - d) * 4096 / CC_DISC_RING) + 2048) >> 12);
            if (low > 0)
                c = mix(c, rim, (int)((2540LL * power(CC_POW_1_5, 4096 - (r - d) * 4096 / CC_DISC_RIM)
                                       * MIN(4096, low * 13 / 10)) >> 24));
            blend(x, y, c, a << 6);
        }
    }
}

static void conn_fill(int x, int y, int w, int h)
{
    fill(x, y, w, h, rgb(CC_CONN_INK));
}

/* The 30-pin dock connector seen from above, in black on the disc: its tip
   with a lit top edge and its sides drawn in, the head with its slot, the
   collar, and the cable or, once it may be unplugged, an arrow down */
static void connector(bool arrow)
{
    const struct col ink = rgb(CC_CONN_INK);
    conn_fill(CC_TIP_X, CC_TIP_Y, CC_TIP_W, CC_TIP_H);
    for (int x = CC_TIP_X + 1; x < CC_TIP_X + CC_TIP_W - 1; x++)
        blend(x, CC_TIP_Y - 1, mix(disc_at(CC_TIP_Y - 1), WHITE, 2253), 3277); /* .55, .8 */
    for (int y = CC_TIP_Y + 1; y < CC_TIP_Y + CC_TIP_H; y++)
    {
        const fb_data side = near565(mix(ink, disc_at(y), 1638)); /* 0.40 */
        *FBADDR(CC_TIP_X + CC_TIP_SIDE, y) = side;
        *FBADDR(CC_TIP_X + CC_TIP_W - 1 - CC_TIP_SIDE, y) = side;
    }
    conn_fill(CC_HEAD_X, CC_HEAD_Y, CC_HEAD_W, CC_HEAD_H);
    /* the slot: an outline without corners in the disc's colour half
       through, a line in its middle */
    const struct col line = mix(disc_at(CC_SLOT_Y + CC_SLOT_H / 2), ink, 1434); /* 0.35 */
    fill(CC_SLOT_X + 1, CC_SLOT_Y, CC_SLOT_W - 2, 1, line);
    fill(CC_SLOT_X + 1, CC_SLOT_Y + CC_SLOT_H - 1, CC_SLOT_W - 2, 1, line);
    fill(CC_SLOT_X, CC_SLOT_Y + 1, 1, CC_SLOT_H - 2, line);
    fill(CC_SLOT_X + CC_SLOT_W - 1, CC_SLOT_Y + 1, 1, CC_SLOT_H - 2, line);
    fill(CC_DISC_CX - CC_SLOT_MID_W / 2, CC_SLOT_Y + CC_SLOT_H / 2, CC_SLOT_MID_W, 1,
         mix(line, ink, 1229)); /* 0.3 */
    conn_fill(CC_COLLAR_X, CC_COLLAR_Y, CC_COLLAR_W, CC_COLLAR_H);
    if (!arrow)
    {
        conn_fill(CC_CABLE_X, CC_CABLE_Y, CC_CABLE_W, CC_CABLE_H);
        return;
    }
    conn_fill(CC_SHAFT_X, CC_SHAFT_Y, CC_SHAFT_W, CC_SHAFT_H);
    /* the arrow's head, 4x4 samples a pixel: its axis the middle of the
       connector's column */
    const int axis = CC_DISC_CX * 64 + 32, h6 = CC_ARROW_H * 64;
    for (int y = CC_ARROW_Y; y < CC_ARROW_Y + CC_ARROW_H; y++)
    {
        for (int x = (axis - CC_ARROW_W / 2) / 64 - 1; x <= (axis + CC_ARROW_W / 2) / 64 + 1; x++)
        {
            int n = 0;
            for (int sy = 0; sy < 4; sy++)
            {
                const int t = y * 64 + sy * 16 + 8 - CC_ARROW_Y * 64;
                for (int sx = 0; sx < 4; sx++)
                    n += iabs(x * 64 + sx * 16 + 8 - axis) * 2 * h6 <= CC_ARROW_W * (h6 - t);
            }
            blend(x, y, ink, n << 8);
        }
    }
}

/* the bar's light battery: its outline, its terminal, the level */
int classic_usb_icon_left(void)
{
    return CC_ICON_X;
}

int classic_usb_icon_fill(int level)
{
    return MAX(1, ((CC_ICON_W - 4) * clamp(level, 0, 100) + 50) / 100);
}

static void icon(int level)
{
    const struct col line = rgb(CC_ICON_LINE);
    fill(CC_ICON_X, CC_ICON_Y, CC_ICON_W, 1, line);
    fill(CC_ICON_X, CC_ICON_Y + CC_ICON_H - 1, CC_ICON_W, 1, line);
    fill(CC_ICON_X, CC_ICON_Y, 1, CC_ICON_H, line);
    fill(CC_ICON_X + CC_ICON_W - 1, CC_ICON_Y, 1, CC_ICON_H, line);
    fill(CC_ICON_X + CC_ICON_W, CC_ICON_Y + (CC_ICON_H - CC_ICON_TH) / 2, CC_ICON_TW,
         CC_ICON_TH, line);
    fill(CC_ICON_X + 2, CC_ICON_Y + 2, classic_usb_icon_fill(level), CC_ICON_H - 4,
         rgb(CC_ICON_FILL));
}

/* ------------------------------------------------------------- screens */

void classic_charge_draw(const char *title, int title_font, bool charging, int level,
                         bool low, const char *words, int words_font)
{
    cpu_boost(true);
    ground(CC_BAR_H, 0, CC_BAR_H, LCD_WIDTH, LCD_HEIGHT - CC_BAR_H);
    bar(0, LCD_WIDTH);
    text_centred(title, title_font, CC_TITLE_Y, CC_TITLE_INK);
    const int words_top = words ? CC_WORDS_MID - font_get(words_font)->height / 2 : LCD_HEIGHT;
    if (low)
    {
        battery(fill_end(0, true), true, SIGN_NONE);
        warning(words_top);
    }
    else if (charging)
        battery(fill_end(level, false), false, SIGN_BOLT);
    else
        battery(fill_end(100, false), false, SIGN_PLUG);
    if (words)
        text_centred(words, words_font, words_top, CC_WORDS_INK);
    cpu_boost(false);
}

void classic_charge_redraw(int level)
{
    ground(CC_BAR_H, CC_BX, CC_BY, CC_BW + CC_TW, REFL_END - CC_BY);
    battery(fill_end(level, false), false, SIGN_BOLT);
    lcd_update_rect(CC_BX, CC_BY, CC_BW + CC_TW, REFL_END - CC_BY);
}

void classic_usb_draw(const char *name, int name_font, int name_x, int level, bool ejected,
                      const char *head, int head_font, const char *sub, int sub_font)
{
    cpu_boost(true);
    ground(CC_BAR_H, 0, CC_BAR_H, LCD_WIDTH, LCD_HEIGHT - CC_BAR_H);
    bar(0, LCD_WIDTH);
    text(name, name_font, name_x, CC_TITLE_Y, CC_TITLE_INK);
    icon(level);
    disc();
    connector(ejected);
    text_centred(head, head_font, CC_HEAD_TOP, CC_WORDS_INK);
    if (sub)
        text_centred(sub, sub_font, CC_SUB_TOP, CC_SUB_INK);
    cpu_boost(false);
}

void classic_usb_icon_redraw(int level)
{
    bar(CC_ICON_X, CC_ICON_W + CC_ICON_TW);
    icon(level);
    lcd_update_rect(CC_ICON_X, 0, CC_ICON_W + CC_ICON_TW, CC_BAR_H);
}

void classic_power_prime(void)
{
    if (global_settings.ui_theme == UI_THEME_CLASSIC)
        ipod_usb_cache_letters(str(LANG_CONNECT_TO_POWER), FONT_UI);
}

bool classic_power_empty_screen(void)
{
    if (global_settings.ui_theme != UI_THEME_CLASSIC)
        return false;
    /* the theme off, the whole screen this one's: nothing of the theme's,
       nor the shadow over the main menu's pane (menu_cover.c), comes over
       it. The power goes off next, the theme with it */
    struct viewport vp;
    viewportmanager_theme_enable(SCREEN_MAIN, false, &vp);
    struct viewport *last = lcd_set_viewport(&vp);
    /* no font's file read from here: each glyph looked up in memory, the
       words drawn only if every one is there */
    font_set_cache_only(true);
    const char *words = str(LANG_CONNECT_TO_POWER);
    const unsigned int missed = font_cache_misses();
    ipod_usb_cache_letters(words, FONT_UI);
    const bool all = font_cache_misses() == missed;
    const int top = CC_POWER_MID - font_get(FONT_UI)->height / 2;
    ground(0, 0, 0, LCD_WIDTH, LCD_HEIGHT);
    battery(fill_end(0, false), false, SIGN_NONE);
    warning(all ? top : LCD_HEIGHT);
    if (all)
        text_centred(words, FONT_UI, top, CC_WORDS_INK);
    font_set_cache_only(false);
    lcd_update();
    lcd_set_viewport(last);
    return true;
}

#endif /* HAVE_RW_USB_SCREENS */
