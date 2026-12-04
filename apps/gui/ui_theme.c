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
#include <stdbool.h>
#include "lcd.h"
#include "font.h"
#include <string.h>
#include <stdlib.h>
#include "string-extra.h"
#include "settings.h"
#include "ui_theme.h"
#include "screen_access.h"
#include "viewport.h"
#include "appevents.h"
#include "statusbar-skinned.h"
#include "night_mode.h"
#include "skin_engine/skin_engine.h"
#include "skin_engine/cover_palette.h"

#ifdef HAVE_LCD_COLOR
#define RGB(r, g, b) LCD_RGBPACK(r, g, b)
#else
#define RGB(r, g, b) 0
#endif

static const struct ui_theme ui_themes[] = {
    { /* Classic */
        .look = {
            {
                .skin = UI_CLASSIC_SKIN,
                .backdrop = UI_CLASSIC_BACKDROP,
                .colour = {
                    [UI_COLOUR_TEXT]            = RGB(0x00, 0x00, 0x00),
                    [UI_COLOUR_GROUND]          = RGB(0xff, 0xff, 0xff),
                    [UI_COLOUR_GROUP_TEXT]      = RGB(0x60, 0x66, 0x70),
                    [UI_COLOUR_GROUP_BAR]       = RGB(0xe6, 0xe8, 0xec),
                    [UI_COLOUR_VALUE]           = RGB(0x66, 0x66, 0x66),
                    [UI_COLOUR_VALUE_SELECTED]  = RGB(0xff, 0xff, 0xff),
                    [UI_COLOUR_INITIAL_BOX]     = RGB(0x00, 0x00, 0x00),
                    /* the scrollbar's, measured on a stock 5G */
                    [UI_COLOUR_SCROLLBAR_EDGE]  = RGB(0x5a, 0x61, 0x63),
                    [UI_COLOUR_SEARCH_SECOND]   = RGB(0x66, 0x66, 0x66),
                    [UI_COLOUR_SEARCH_FIELD]    = RGB(0xe6, 0xe8, 0xec),
                    [UI_COLOUR_SEARCH_RULE]     = RGB(0xd4, 0xd6, 0xda),
                    [UI_COLOUR_SEARCH_DIM]      = RGB(0xc8, 0xca, 0xce),
                    [UI_COLOUR_SELECTOR_START]  = UI_CLASSIC_SELECTOR_START,
                    [UI_COLOUR_SELECTOR_END]    = UI_CLASSIC_SELECTOR_END,
                    [UI_COLOUR_SELECTOR_TEXT]   = UI_CLASSIC_SELECTOR_TEXT,
                    [UI_COLOUR_QUIET]           = RGB(0x66, 0x66, 0x66),
                    [UI_COLOUR_LEAD]            = RGB(0x66, 0x66, 0x66),
                    [UI_COLOUR_BITRATE]         = RGB(0x8a, 0x8d, 0x8a),
                    [UI_COLOUR_HINT_TEXT]       = RGB(0x60, 0x66, 0x70),
                    [UI_COLOUR_HINT_BAND]       = RGB(0xe6, 0xe8, 0xec),
                    [UI_COLOUR_SCROLLBAR_THUMB] = RGB(0x5a, 0x61, 0x63),
                    [UI_COLOUR_INITIAL_TEXT]    = RGB(0xff, 0xff, 0xff),
                    [UI_COLOUR_COVER_TILE]      = RGB(0xe6, 0xe8, 0xec),
                    [UI_COLOUR_NOTE_TOP]        = RGB(0x60, 0x66, 0x70),
                    [UI_COLOUR_NOTE_FOOT]       = RGB(0x60, 0x66, 0x70),
                },
                .scrollbar_track = { { 0xc6, 0xcf, 0xd6 }, { 0xef, 0xf7, 0xff } },
                .initial_opacity = 11,
            },
            {
                .skin = UI_CLASSIC_SKIN_DARK,
                .backdrop = UI_CLASSIC_BACKDROP_DARK,
                .colour = {
                    [UI_COLOUR_TEXT]            = RGB(0xf2, 0xf2, 0xf6),
                    [UI_COLOUR_GROUND]          = RGB(UI_CLASSIC_DARK_GROUND_R,
                                                      UI_CLASSIC_DARK_GROUND_G,
                                                      UI_CLASSIC_DARK_GROUND_B),
                    [UI_COLOUR_GROUP_TEXT]      = RGB(0xa0, 0xa6, 0xb0),
                    [UI_COLOUR_GROUP_BAR]       = RGB(0x2c, 0x2e, 0x33),
                    [UI_COLOUR_VALUE]           = RGB(0xa0, 0xa2, 0xa8),
                    [UI_COLOUR_VALUE_SELECTED]  = RGB(0xff, 0xff, 0xff),
                    /* lighter than the dark list, over whose black a dark
                       box didn't show */
                    [UI_COLOUR_INITIAL_BOX]     = RGB(0x5a, 0x5c, 0x64),
                    [UI_COLOUR_SCROLLBAR_EDGE]  = RGB(0x5a, 0x61, 0x63),
                    [UI_COLOUR_SEARCH_SECOND]   = RGB(0xa0, 0xa2, 0xa8),
                    [UI_COLOUR_SEARCH_FIELD]    = RGB(0x2c, 0x2e, 0x33),
                    [UI_COLOUR_SEARCH_RULE]     = RGB(0x3a, 0x3c, 0x42),
                    [UI_COLOUR_SEARCH_DIM]      = RGB(0x4a, 0x4c, 0x52),
                    [UI_COLOUR_SELECTOR_START]  = UI_CLASSIC_SELECTOR_START,
                    [UI_COLOUR_SELECTOR_END]    = UI_CLASSIC_SELECTOR_END,
                    [UI_COLOUR_SELECTOR_TEXT]   = UI_CLASSIC_SELECTOR_TEXT,
                    [UI_COLOUR_QUIET]           = RGB(0xa0, 0xa2, 0xa8),
                    [UI_COLOUR_LEAD]            = RGB(0xa0, 0xa2, 0xa8),
                    [UI_COLOUR_BITRATE]         = RGB(0x8e, 0x90, 0x94),
                    [UI_COLOUR_HINT_TEXT]       = RGB(0xa0, 0xa6, 0xb0),
                    [UI_COLOUR_HINT_BAND]       = RGB(0x2c, 0x2e, 0x33),
                    [UI_COLOUR_SCROLLBAR_THUMB] = RGB(0x5a, 0x61, 0x63),
                    [UI_COLOUR_INITIAL_TEXT]    = RGB(0xff, 0xff, 0xff),
                    [UI_COLOUR_COVER_TILE]      = RGB(0x2c, 0x2e, 0x33),
                    [UI_COLOUR_NOTE_TOP]        = RGB(0xa0, 0xa6, 0xb0),
                    [UI_COLOUR_NOTE_FOOT]       = RGB(0xa0, 0xa6, 0xb0),
                },
                .scrollbar_track = { { 0x2a, 0x2d, 0x33 }, { 0x3c, 0x40, 0x48 } },
                .initial_opacity = 13,
            },
        },
        .list_font = UI_CLASSIC_FONT,
        .selector_bevel = true,
#ifdef UI_220X176
        /* The iPod photo's: the Video's by its own rules, as the others'
           are: the list in 17 px Bold in rows of 20, eight of them under
           the status bar of 16; a row of two lines 32, the name's whole
           cell over the second line's 14, five of them, with a cover of
           32 px (LINE_COVER_SIZE) as high as the row: whole rows of either
           kind in the list's 160 */
        .cover_colours = true,
        .font = {
            [UI_FONT_LIST]          = FONT_DIR "/" UI_CLASSIC_FONT ".fnt",
            [UI_FONT_HINT]          = FONT_DIR "/14-Inter-SemiBold.fnt",
            [UI_FONT_LEAD]          = FONT_DIR "/14-Inter-SemiBold.fnt",
            [UI_FONT_VALUE]         = FONT_DIR "/14-Inter-Medium.fnt",
            [UI_FONT_SUBLINE]       = FONT_DIR "/14-Inter-SemiBold.fnt",
            /* Now Playing's, which its skin loads */
            [UI_FONT_HEADER_ARTIST] = FONT_DIR "/14-Inter-Bold.fnt",
            [UI_FONT_HEADER_COUNTS] = FONT_DIR "/14-Inter-Bold.fnt",
            [UI_FONT_MENU_VALUE]    = FONT_DIR "/" UI_CLASSIC_FONT ".fnt",
            [UI_FONT_GROUP]         = FONT_DIR "/" UI_CLASSIC_FONT ".fnt",
            [UI_FONT_INITIAL]       = FONT_DIR "/53-Inter-Letters.fnt",
        },
        .metric = {
            [UI_METRIC_ROW_HEIGHT]           = 20,
            [UI_METRIC_TEXT_INSET]           = 4,
            [UI_METRIC_INITIAL_HEIGHT]       = 64,
            [UI_METRIC_INITIAL_MARGIN]       = 12,
            [UI_METRIC_CHEVRON_MARGIN]       = 5,
            [UI_METRIC_LEAD_GAP]             = 6,
            [UI_METRIC_VALUE_MARGIN]         = 5,
            [UI_METRIC_VALUE_MARGIN_CHEVRON] = 16,
            [UI_METRIC_VALUE_GAP]            = 6,
            [UI_METRIC_HINT_X]               = 5,
            [UI_METRIC_HINT_TOP]             = 4,
            [UI_METRIC_HINT_PITCH]           = 16,
            /* 32 px: the name's cell of 17 whole, its capitals 4 rows under
               the row's top, a row under it the second line's 14, its
               baseline 4 rows over the foot; no letter of either, of any
               alphabet, reaches into the other's cell */
            [UI_METRIC_NAME_PART_CUT]        = 0,
            [UI_METRIC_SUBLINE_GAP]          = 1,
            [UI_METRIC_NAME_TEXT_DY]         = 0,
            [UI_METRIC_SUBLINE_TOP_DY]       = 0,
            /* the cover on columns 0 to 31, the text's cell from 39 */
            [UI_METRIC_ROW_COVER_GAP]        = 7,
            /* the pane from the list's end, the list's shadow over it as
               stock's: in its backdrops, and over all drawn on them */
            [UI_METRIC_PANE_LEFT]            = 110,
            [UI_METRIC_PANE_SHADOW]          = 100,
            /* three rows, 51 px: the cover 44 px, 4 under their top; the
               texts' three lines 49 px from 2 down */
            [UI_METRIC_HEADER_COVER_TOP]     = 4,
            [UI_METRIC_HEADER_COVER_GAP]     = 7,
            [UI_METRIC_HEADER_TEXT_MARGIN]   = 5,
            [UI_METRIC_HEADER_NAME_TOP]      = 2,
            [UI_METRIC_HEADER_NAME_LEADING]  = 1,
            [UI_METRIC_HEADER_ARTIST_GAP]    = 1,
            [UI_METRIC_HEADER_COUNTS_GAP]    = 1,
            [UI_METRIC_HEADER_FOOT]          = 2,
            [UI_METRIC_HEADER_COVER_SIZE]    = 44,
            [UI_METRIC_CHEVRON_ALL]          = 0,
            [UI_METRIC_CHEVRON_ON_PLAY]      = 1,
            [UI_METRIC_GROUP_BAR]            = 1,
            [UI_METRIC_SETTINGS_TWO_LINES]   = 0, /* one line, as the Video's */
        },
#else
        .cover_colours = true,
        .font = {
            [UI_FONT_LIST]          = FONT_DIR "/" UI_CLASSIC_FONT ".fnt",
            [UI_FONT_HINT]          = FONT_DIR "/18-Inter-SemiBold.fnt",
            [UI_FONT_LEAD]          = FONT_DIR "/17-Inter-SemiBold.fnt",
            [UI_FONT_VALUE]         = FONT_DIR "/17-Inter-Medium.fnt",
            [UI_FONT_SUBLINE]       = FONT_DIR "/14-Inter-SemiBold.fnt",
            [UI_FONT_HEADER_ARTIST] = FONT_DIR "/17-Inter-Bold.fnt",
            [UI_FONT_HEADER_COUNTS] = FONT_DIR "/14-Inter-Bold.fnt",
            [UI_FONT_MENU_VALUE]    = FONT_DIR "/" UI_CLASSIC_FONT ".fnt",
            [UI_FONT_GROUP]         = FONT_DIR "/" UI_CLASSIC_FONT ".fnt",
            [UI_FONT_INITIAL]       = FONT_DIR "/53-Inter-Letters.fnt",
        },
        .metric = {
            [UI_METRIC_ROW_HEIGHT]           = 0,
            [UI_METRIC_TEXT_INSET]           = UI_CLASSIC_TEXT_INSET,
            [UI_METRIC_INITIAL_HEIGHT]       = 72,
            [UI_METRIC_INITIAL_MARGIN]       = 16,
            [UI_METRIC_CHEVRON_MARGIN]       = 6,
            [UI_METRIC_LEAD_GAP]             = 8,
            [UI_METRIC_VALUE_MARGIN]         = 6,
            [UI_METRIC_VALUE_MARGIN_CHEVRON] = 21,
            [UI_METRIC_VALUE_GAP]            = 8,
            [UI_METRIC_HINT_X]               = 6,
            [UI_METRIC_HINT_TOP]             = 6,
            [UI_METRIC_HINT_PITCH]           = 21,
            [UI_METRIC_NAME_PART_CUT]        = 5,
            [UI_METRIC_SUBLINE_GAP]          = 3,
            [UI_METRIC_NAME_TEXT_DY]         = 2,
            [UI_METRIC_SUBLINE_TOP_DY]       = 0,
            /* the cover on columns 0 to 35, the text's cell from 45 */
            [UI_METRIC_ROW_COVER_GAP]        = 9,
            /* the pane from the list's end, the list's shadow over it as
               stock's: in its backdrops, and over all drawn on them */
            [UI_METRIC_PANE_LEFT]            = 160,
            [UI_METRIC_PANE_SHADOW]          = 100,
            [UI_METRIC_HEADER_COVER_TOP]     = 6,
            [UI_METRIC_HEADER_COVER_GAP]     = 10,
            [UI_METRIC_HEADER_TEXT_MARGIN]   = 6,
            [UI_METRIC_HEADER_NAME_TOP]      = 5,
            [UI_METRIC_HEADER_NAME_LEADING]  = 2,
            [UI_METRIC_HEADER_ARTIST_GAP]    = 1,
            [UI_METRIC_HEADER_COUNTS_GAP]    = 2,
            [UI_METRIC_HEADER_FOOT]          = 6,
            [UI_METRIC_CHEVRON_ALL]          = 0,
            [UI_METRIC_CHEVRON_ON_PLAY]      = 1,
            [UI_METRIC_GROUP_BAR]            = 1,
        },
#endif /* UI_220X176 */
        .scrollbar_thumb = {
            RGB(0x29, 0x51, 0xad), RGB(0x4a, 0x8e, 0xd6),
            RGB(0xa5, 0xc7, 0xef), RGB(0x94, 0xbe, 0xef),
            RGB(0x63, 0xa2, 0xe7), RGB(0x6e, 0xac, 0xf7),
            RGB(0x84, 0xc3, 0xff), RGB(0x9a, 0xdb, 0xff),
            RGB(0xad, 0xf4, 0xff), RGB(0x5a, 0x71, 0x7b),
        },
    },
    { /* Modern: its mockup's colours (work/mockups/ipod-ios13.html) as the
         screen has them, in Neo's rows of 30 px and its fonts, without
         hairlines between the rows (roadmap 1.4.1, A16): the selected one
         under a flat band of the accent, in Settings a grey one. Small grey
         text is Medium in #525152 (dark #B4B6BD): Regular in the mockup's
         greys read as disabled on the LCD */
        .look = {
            {
                .skin = "Modern",
                .backdrop = "-",
                .colour = {
                    [UI_COLOUR_TEXT]            = RGB(0x00, 0x00, 0x00),
                    [UI_COLOUR_GROUND]          = RGB(0xff, 0xff, 0xff),
                    [UI_COLOUR_GROUP_TEXT]      = RGB(0x52, 0x51, 0x52),
                    [UI_COLOUR_GROUP_BAR]       = RGB(0xef, 0xf3, 0xf7),
                    [UI_COLOUR_VALUE]           = RGB(0x52, 0x51, 0x52),
                    [UI_COLOUR_VALUE_SELECTED]  = RGB(0xff, 0xff, 0xff),
                    [UI_COLOUR_INITIAL_BOX]     = RGB(0xe5, 0xe5, 0xea),
                    [UI_COLOUR_SCROLLBAR_EDGE]  = RGB(0xff, 0xff, 0xff),
                    [UI_COLOUR_SEARCH_SECOND]   = RGB(0x52, 0x51, 0x52),
                    [UI_COLOUR_SEARCH_FIELD]    = RGB(0xef, 0xef, 0xf4),
                    [UI_COLOUR_SEARCH_RULE]     = RGB(0xef, 0xef, 0xef),
                    [UI_COLOUR_SEARCH_DIM]      = RGB(0xb4, 0xb6, 0xbd),
                    /* the selected row: the accent, white on it 4.7 to 1 */
                    [UI_COLOUR_SELECTOR_START]  = RGB(0xde, 0x24, 0x4a),
                    [UI_COLOUR_SELECTOR_END]    = RGB(0xde, 0x24, 0x4a),
                    [UI_COLOUR_SELECTOR_TEXT]   = RGB(0xff, 0xff, 0xff),
                    [UI_COLOUR_QUIET]           = RGB(0x75, 0x75, 0x7a),
                    [UI_COLOUR_LEAD]            = RGB(0x52, 0x51, 0x52),
                    [UI_COLOUR_BITRATE]         = RGB(0x52, 0x51, 0x52),
                    [UI_COLOUR_HINT_TEXT]       = RGB(0x52, 0x51, 0x52),
                    [UI_COLOUR_HINT_BAND]       = RGB(0xff, 0xff, 0xff),
                    [UI_COLOUR_SCROLLBAR_THUMB] = RGB(0x75, 0x75, 0x7a),
                    [UI_COLOUR_INITIAL_TEXT]    = RGB(0x00, 0x00, 0x00),
                    [UI_COLOUR_COVER_TILE]      = RGB(0xef, 0xf3, 0xf7),
                    [UI_COLOUR_NOTE_TOP]        = RGB(0x75, 0x75, 0x7a),
                    [UI_COLOUR_NOTE_FOOT]       = RGB(0x75, 0x75, 0x7a),
                    /* the pink a tone darker than the skins': 4.7 to 1 on
                       the ground, for the marks and whatever is read */
                    [UI_COLOUR_ACCENT]          = RGB(0xde, 0x24, 0x4a),
                    [UI_COLOUR_ROW_RULE]        = RGB(0xef, 0xef, 0xef),
                    [UI_COLOUR_SWITCH_ON]       = RGB(0x34, 0xc7, 0x59),
                    [UI_COLOUR_SWITCH_OFF]      = RGB(0xd5, 0xd6, 0xd5),
                    [UI_COLOUR_SCROLLBAR_LINE]  = RGB(0xd6, 0xda, 0xde),
                    /* 4.6 to 1 on the ground as the screen has it */
                    [UI_COLOUR_LYRICS_DIM]      = RGB(0x73, 0x75, 0x7b),
                    /* 1.36 to 1 on the pane, where the ground's white was lost */
                    [UI_COLOUR_RING_TRACK]      = RGB(0xce, 0xd2, 0xd6),
                    [UI_COLOUR_GROUP_RULE]      = RGB(0xd6, 0xda, 0xde),
                    /* as Music's on the Mac */
                    [UI_COLOUR_SETTINGS_SELECTOR] = RGB(0xef, 0xef, 0xf0),
                },
                .scrollbar_track = { { 0xff, 0xff, 0xff }, { 0xff, 0xff, 0xff } },
                .initial_opacity = 16,
            },
            {
                .skin = "Modern-Dark",
                .backdrop = "-",
                .colour = {
                    [UI_COLOUR_TEXT]            = RGB(0xff, 0xff, 0xff),
                    [UI_COLOUR_GROUND]          = RGB(0x00, 0x00, 0x00),
                    [UI_COLOUR_GROUP_TEXT]      = RGB(0xb4, 0xb6, 0xbd),
                    [UI_COLOUR_GROUP_BAR]       = RGB(0x18, 0x1c, 0x20),
                    [UI_COLOUR_VALUE]           = RGB(0xb4, 0xb6, 0xbd),
                    [UI_COLOUR_VALUE_SELECTED]  = RGB(0xff, 0xff, 0xff),
                    [UI_COLOUR_INITIAL_BOX]     = RGB(0x29, 0x2c, 0x31),
                    [UI_COLOUR_SCROLLBAR_EDGE]  = RGB(0x00, 0x00, 0x00),
                    [UI_COLOUR_SEARCH_SECOND]   = RGB(0xb4, 0xb6, 0xbd),
                    [UI_COLOUR_SEARCH_FIELD]    = RGB(0x18, 0x1c, 0x20),
                    [UI_COLOUR_SEARCH_RULE]     = RGB(0x18, 0x18, 0x18),
                    [UI_COLOUR_SEARCH_DIM]      = RGB(0x4a, 0x48, 0x4a),
                    /* the light look's accent, not this one's, on which
                       white is 3.6 to 1 */
                    [UI_COLOUR_SELECTOR_START]  = RGB(0xde, 0x24, 0x4a),
                    [UI_COLOUR_SELECTOR_END]    = RGB(0xde, 0x24, 0x4a),
                    [UI_COLOUR_SELECTOR_TEXT]   = RGB(0xff, 0xff, 0xff),
                    [UI_COLOUR_QUIET]           = RGB(0x8e, 0x8e, 0x93),
                    [UI_COLOUR_LEAD]            = RGB(0xb4, 0xb6, 0xbd),
                    [UI_COLOUR_BITRATE]         = RGB(0xb4, 0xb6, 0xbd),
                    [UI_COLOUR_HINT_TEXT]       = RGB(0xb4, 0xb6, 0xbd),
                    [UI_COLOUR_HINT_BAND]       = RGB(0x00, 0x00, 0x00),
                    [UI_COLOUR_SCROLLBAR_THUMB] = RGB(0x8e, 0x8e, 0x93),
                    [UI_COLOUR_INITIAL_TEXT]    = RGB(0xff, 0xff, 0xff),
                    [UI_COLOUR_COVER_TILE]      = RGB(0x18, 0x1c, 0x20),
                    [UI_COLOUR_NOTE_TOP]        = RGB(0x8e, 0x8e, 0x93),
                    [UI_COLOUR_NOTE_FOOT]       = RGB(0x8e, 0x8e, 0x93),
                    [UI_COLOUR_ACCENT]          = RGB(0xff, 0x37, 0x5f),
                    [UI_COLOUR_ROW_RULE]        = RGB(0x18, 0x18, 0x18),
                    [UI_COLOUR_SWITCH_ON]       = RGB(0x34, 0xc7, 0x59),
                    /* seen on Settings' grey selection too, as iOS's */
                    [UI_COLOUR_SWITCH_OFF]      = RGB(0x48, 0x48, 0x4a),
                    [UI_COLOUR_SCROLLBAR_LINE]  = RGB(0x39, 0x38, 0x39),
                    [UI_COLOUR_LYRICS_DIM]      = RGB(0x7f, 0x7f, 0x7f),
                    /* 1.5 to 1 on the pane, which is the ground's black */
                    [UI_COLOUR_RING_TRACK]      = RGB(0x29, 0x2c, 0x31),
                    [UI_COLOUR_GROUP_RULE]      = RGB(0x29, 0x2c, 0x31),
                    [UI_COLOUR_SETTINGS_SELECTOR] = RGB(0x2c, 0x2c, 0x2e),
                },
                .scrollbar_track = { { 0x00, 0x00, 0x00 }, { 0x00, 0x00, 0x00 } },
                .initial_opacity = 16,
            },
        },
#ifdef UI_220X176
        /* The iPod photo's, the Video's by its own rules as Neo's are: 15 px
           type in rows of 20, eight of them under the status bar; a row of
           two lines 32, five of them: whole rows of either kind in the
           list's 160; the Video's glyphs at their own sizes */
        .list_font = "15-Inter-SemiBold",
        .selector_bevel = false,
        .cover_colours = false,
        .font = {
            [UI_FONT_LIST]          = FONT_DIR "/15-Inter-SemiBold.fnt",
            /* every alphabet in them, as each of these can be translated */
            [UI_FONT_HINT]          = FONT_DIR "/14-Inter-Medium.fnt",
            [UI_FONT_LEAD]          = FONT_DIR "/14-Inter-Medium.fnt",
            [UI_FONT_VALUE]         = FONT_DIR "/14-Inter-Medium.fnt",
            [UI_FONT_SUBLINE]       = FONT_DIR "/14-Inter-Medium.fnt",
            /* Now Playing's artist's, which its skin loads */
            [UI_FONT_HEADER_ARTIST] = FONT_DIR "/15-Inter-Medium.fnt",
            [UI_FONT_HEADER_COUNTS] = FONT_DIR "/14-Inter-Medium.fnt",
            /* the status bar's, which the skins load */
            [UI_FONT_MENU_VALUE]    = FONT_DIR "/14-Inter-SemiBold.fnt",
            [UI_FONT_GROUP]         = FONT_DIR "/14-Inter-SemiBold.fnt",
            [UI_FONT_INITIAL]       = FONT_DIR "/53-Inter-Letters.fnt",
            [UI_FONT_HEADER_NAME]   = FONT_DIR "/15-Inter-SemiBold.fnt",
        },
        .metric = {
            [UI_METRIC_ROW_HEIGHT]           = 20,
            /* the rows' text 7 px from the list's edge, a row's cover at the
               edge and its text 5 px after it: the bar runs from edge to
               edge */
            [UI_METRIC_TEXT_INSET]           = 7,
            [UI_METRIC_INITIAL_HEIGHT]       = 64,
            [UI_METRIC_INITIAL_MARGIN]       = 12,
            /* Now Playing's status bar with its hairline: a cover's room
               round it stops under them (skin_display.c cover_area()) */
            [UI_METRIC_STATUS_ROWS]          = 16,
            [UI_METRIC_PANEL_HEAD_PLAIN]     = 1,
            /* the chevron on columns 210 to 213 (UI_METRIC_CHEVRON_INSET) */
            [UI_METRIC_CHEVRON_MARGIN]       = 9,
            [UI_METRIC_LEAD_GAP]             = 6,
            /* the Video's 12 and 24 as the margins are */
            [UI_METRIC_VALUE_MARGIN]         = 9,
            [UI_METRIC_VALUE_MARGIN_CHEVRON] = 18,
            [UI_METRIC_VALUE_GAP]            = 9,
            [UI_METRIC_HINT_X]               = 7,
            [UI_METRIC_HINT_TOP]             = 7,
            [UI_METRIC_HINT_PITCH]           = 15,
            /* 32 px, as Neo's: the name's part 16, its cell of 15 at its
               top, the second line's 14 two rows under it */
            [UI_METRIC_NAME_PART_CUT]        = -1,
            [UI_METRIC_SUBLINE_GAP]          = 2,
            [UI_METRIC_NAME_TEXT_DY]         = -1,
            [UI_METRIC_SUBLINE_TOP_DY]       = 0,
            [UI_METRIC_ROW_COVER_GAP]        = 5,
            /* the cover 44 px in the middle of the three rows of one line it
               takes, as the Video's 60 in its 90 */
            [UI_METRIC_HEADER_COVER_TOP]     = 4,
            [UI_METRIC_HEADER_COVER_GAP]     = 9,
            [UI_METRIC_HEADER_TEXT_MARGIN]   = 9,
            [UI_METRIC_HEADER_NAME_TOP]      = 4,
            [UI_METRIC_HEADER_NAME_LEADING]  = 1,
            [UI_METRIC_HEADER_ARTIST_GAP]    = 1,
            [UI_METRIC_HEADER_COUNTS_GAP]    = 1,
            [UI_METRIC_HEADER_FOOT]          = 4,
            [UI_METRIC_HEADER_COVER_RADIUS]  = 2,
            [UI_METRIC_HEADER_COVER_SIZE]    = 44,
            [UI_METRIC_SELECTION_RADIUS]     = 0,
            [UI_METRIC_CHEVRON_ALL]          = 1,
            [UI_METRIC_CHEVRON_ON_PLAY]      = 0,
            /* the main menu's pane, right of the list and its hairline */
            [UI_METRIC_PANE_LEFT]            = 110,
            [UI_METRIC_ROW_RIGHT]            = 9,
            [UI_METRIC_ROW_RIGHT_GAP]        = 12,
            [UI_METRIC_GROUP_BAR]            = 3,
            [UI_METRIC_LEAD_COLUMN]          = 18,
            [UI_METRIC_SUBLINE_INK]          = 1,
            [UI_METRIC_HINT_RULE]            = 1,
            [UI_METRIC_ROW_TEXT_DY]          = -1,
            /* Now Playing's covers square, as on a stock iPod */
            [UI_METRIC_COVER_RADIUS]         = 0,
            /* a row's cover square, the next one's touching it */
            [UI_METRIC_ROW_COVER_RADIUS]     = 0,
            [UI_METRIC_ROW_RULE]             = 0,
            /* the line on column 217 */
            [UI_METRIC_SCROLLBAR_LINE]       = 2,
            /* iOS 13's, 22 x 13 here (menu.c) */
            [UI_METRIC_SWITCHES]             = 1,
            [UI_METRIC_SETTINGS_TWO_LINES]   = 0, /* one line, as the Video's */
            [UI_METRIC_ACCENT_MARKS]         = 1,
            [UI_METRIC_MENU_MARKS]           = 1,
            [UI_METRIC_SEARCH_RADIUS]        = 6,
            [UI_METRIC_LYRICS_DIM]           = 1,
            [UI_METRIC_SELECTION_INK]        = 1,
            [UI_METRIC_SETTINGS_SELECTION]   = 1,
            [UI_METRIC_PLAYING_SUBLINE]      = 1,
            [UI_METRIC_ROW_COVER_INSET]      = 3,
            [UI_METRIC_RING_TRACK]           = 1,
            [UI_METRIC_HEADER_CENTRED]       = 1,
            [UI_METRIC_CHEVRON_INSET]        = 6,
        },
#else
        .list_font = "19-Inter-SemiBold",
        .selector_bevel = false,
        .cover_colours = false,
        .font = {
            [UI_FONT_LIST]          = FONT_DIR "/19-Inter-SemiBold.fnt",
            /* a hint 13 px and a setting's value 14 px SemiBold beside its
               name's 15, as Neo's: at 11 px both were hard to read on the
               LCD */
            [UI_FONT_HINT]          = FONT_DIR "/17-Inter-Medium-13.fnt",
            [UI_FONT_LEAD]          = FONT_DIR "/15-Inter-Medium.fnt",
            [UI_FONT_VALUE]         = FONT_DIR "/15-Inter-Medium.fnt",
            [UI_FONT_SUBLINE]       = FONT_DIR "/15-Inter-Medium.fnt",
            [UI_FONT_HEADER_ARTIST] = FONT_DIR "/17-Inter-Medium.fnt",
            [UI_FONT_HEADER_COUNTS] = FONT_DIR "/14-Inter-Medium.fnt",
            [UI_FONT_MENU_VALUE]    = FONT_DIR "/18-Inter-SemiBold.fnt",
            /* Neo's title, which the skins load too */
            [UI_FONT_GROUP]         = FONT_DIR "/18-Inter-SemiBold.fnt",
            [UI_FONT_INITIAL]       = FONT_DIR "/53-Inter-Letters.fnt",
            [UI_FONT_HEADER_NAME]   = FONT_DIR "/18-Inter-SemiBold.fnt",
        },
        .metric = {
            [UI_METRIC_ROW_HEIGHT]           = 30,
            /* the rows' text 8 px from the list's edge (owner, 2026-11-13),
               a row's cover at the edge and its text 6 px after it: the bar
               runs from edge to edge */
            [UI_METRIC_TEXT_INSET]           = 8,
            [UI_METRIC_INITIAL_HEIGHT]       = 72,
            [UI_METRIC_INITIAL_MARGIN]       = 16,
            /* Now Playing's status bar with its hairline: a cover's room
               round it stops under them (skin_display.c cover_area()) */
            [UI_METRIC_STATUS_ROWS]          = 30,
            [UI_METRIC_PANEL_HEAD_PLAIN]     = 1,
            /* the chevron on columns 308 to 311 (UI_METRIC_CHEVRON_INSET) */
            [UI_METRIC_CHEVRON_MARGIN]       = 12,
            [UI_METRIC_LEAD_GAP]             = 8,
            /* a value ends at 308, or at 296 before a chevron's place */
            [UI_METRIC_VALUE_MARGIN]         = 12,
            [UI_METRIC_VALUE_MARGIN_CHEVRON] = 24,
            [UI_METRIC_VALUE_GAP]            = 12,
            [UI_METRIC_HINT_X]               = 8,
            [UI_METRIC_HINT_TOP]             = 10,
            [UI_METRIC_HINT_PITCH]           = 18,
            /* 35 px, as Neo's: the name's part its whole cell of 19, the
               second line's of 15 a row under it; a row's cover its top 35
               rows. Six of them in the list's 210, as seven rows of 30 */
            [UI_METRIC_NAME_PART_CUT]        = 0,
            [UI_METRIC_SUBLINE_GAP]          = 1,
            [UI_METRIC_NAME_TEXT_DY]         = 0,
            [UI_METRIC_SUBLINE_TOP_DY]       = 0,
            [UI_METRIC_ROW_COVER_GAP]        = 6,
            /* the cover 60 px and 5 over and under it: two rows of two
               lines, or with UI_METRIC_HEADER_CENTRED the middle of the
               rows of one line it takes: three for a name of one line or
               of two, the cover 15 px from their ends, or with a name of
               two lines 10 from their top. The texts at 80 */
            [UI_METRIC_HEADER_COVER_TOP]     = 5,
            [UI_METRIC_HEADER_COVER_GAP]     = 12,
            [UI_METRIC_HEADER_TEXT_MARGIN]   = 12,
            [UI_METRIC_HEADER_NAME_TOP]      = 6,
            [UI_METRIC_HEADER_NAME_LEADING]  = 2,
            [UI_METRIC_HEADER_ARTIST_GAP]    = 2,
            [UI_METRIC_HEADER_COUNTS_GAP]    = 2,
            [UI_METRIC_HEADER_FOOT]          = 5,
            [UI_METRIC_HEADER_COVER_RADIUS]  = 3,
            [UI_METRIC_SELECTION_RADIUS]     = 0,
            [UI_METRIC_CHEVRON_ALL]          = 1,
            [UI_METRIC_CHEVRON_ON_PLAY]      = 0,
            [UI_METRIC_PANE_LEFT]            = 160,
            [UI_METRIC_ROW_RIGHT]            = 12,
            [UI_METRIC_ROW_RIGHT_GAP]        = 16,
            [UI_METRIC_GROUP_BAR]            = 3,
            [UI_METRIC_LEAD_COLUMN]          = 24,
            [UI_METRIC_SUBLINE_INK]          = 1,
            [UI_METRIC_HINT_RULE]            = 1,
            [UI_METRIC_ROW_TEXT_DY]          = -1,
            /* Now Playing's covers square, as on a stock iPod */
            [UI_METRIC_COVER_RADIUS]         = 0,
            /* a row's cover square, the next one's touching it */
            [UI_METRIC_ROW_COVER_RADIUS]     = 0,
            [UI_METRIC_ROW_RULE]             = 0,
            /* the line on column 317 */
            [UI_METRIC_SCROLLBAR_LINE]       = 2,
            [UI_METRIC_SWITCHES]             = 1,
            [UI_METRIC_ACCENT_MARKS]         = 1,
            [UI_METRIC_MENU_MARKS]           = 1,
            [UI_METRIC_SEARCH_RADIUS]        = 8,
            [UI_METRIC_LYRICS_DIM]           = 1,
            [UI_METRIC_SELECTION_INK]        = 1,
            [UI_METRIC_SETTINGS_SELECTION]   = 1,
            [UI_METRIC_PLAYING_SUBLINE]      = 1,
            [UI_METRIC_ROW_COVER_INSET]      = 4,
            [UI_METRIC_RING_TRACK]           = 1,
            [UI_METRIC_HEADER_CENTRED]       = 1,
            [UI_METRIC_CHEVRON_INSET]        = 8,
        },
#endif /* UI_220X176 */
        .scrollbar_thumb = {
            RGB(0x75, 0x75, 0x7a), RGB(0x75, 0x75, 0x7a), RGB(0x75, 0x75, 0x7a),
            RGB(0x75, 0x75, 0x7a), RGB(0x75, 0x75, 0x7a), RGB(0x75, 0x75, 0x7a),
            RGB(0x75, 0x75, 0x7a), RGB(0x75, 0x75, 0x7a), RGB(0x75, 0x75, 0x7a),
            RGB(0x75, 0x75, 0x7a),
        },
    },
    { /* Neo: the colours its mockup's specification gives as the screen has
         them; rows of 30 px with a flat selection. Its geometry is still
         Classic's where the table has no metric for it */
        /* Its surfaces' colours here are not shown: each is the name of a
           surface, which the user's tone colours (tone_surfaces). Texts,
           glyphs and a message's plaque are as given */
        .look = {
            {
                .skin = "Neo",
                .backdrop = "-",
                .colour = {
                    [UI_COLOUR_TEXT]            = RGB(0x29, 0x24, 0x21),
                    [UI_COLOUR_GROUND]          = RGB(0xef, 0xeb, 0xe7),
                    [UI_COLOUR_GROUP_TEXT]      = RGB(0x52, 0x51, 0x4a),
                    [UI_COLOUR_GROUP_BAR]       = RGB(0xde, 0xdb, 0xd6),
                    /* the band's own tone: no line shows on it */
                    [UI_COLOUR_GROUP_RULE]      = RGB(0xde, 0xdb, 0xd6),
                    /* the ink where there is no tone to take: in one the
                       name is a deep tint of the user's colour, or without
                       Tinted Background a neutral grey (tone_make()) */
                    [UI_COLOUR_GROUP_NAME]      = RGB(0x29, 0x24, 0x21),
                    [UI_COLOUR_VALUE]           = RGB(0x52, 0x51, 0x4a),
                    /* small text is a denser grey than the second, which
                       was pale on the LCD: #56524D and #B8B1A8 as the screen
                       has them. On the selected row it is the row's ink, as
                       Classic's is: the row can then be as deep as its tone
                       asks, where the grey would hold it near the ground */
                    [UI_COLOUR_VALUE_SELECTED]  = RGB(0x29, 0x24, 0x21),
                    [UI_COLOUR_INITIAL_BOX]     = RGB(0xc6, 0xcf, 0xde),
                    [UI_COLOUR_SCROLLBAR_EDGE]  = RGB(0xef, 0xeb, 0xe7),
                    [UI_COLOUR_SEARCH_SECOND]   = RGB(0x52, 0x51, 0x4a),
                    [UI_COLOUR_SEARCH_FIELD]    = RGB(0xde, 0xdb, 0xd6),
                    [UI_COLOUR_SEARCH_RULE]     = RGB(0xe7, 0xdf, 0xd6),
                    [UI_COLOUR_SEARCH_DIM]      = RGB(0xa5, 0x9e, 0x94),
                    /* the selected row, Search's chosen letter and
                       Quick Scroll's box */
                    [UI_COLOUR_SELECTOR_START]  = RGB(0xc6, 0xcf, 0xde),
                    [UI_COLOUR_SELECTOR_END]    = RGB(0xc6, 0xcf, 0xde),
                    [UI_COLOUR_SELECTOR_TEXT]   = RGB(0x29, 0x24, 0x21),
                    [UI_COLOUR_QUIET]           = RGB(0xa5, 0x9e, 0x94),
                    [UI_COLOUR_LEAD]            = RGB(0x52, 0x51, 0x4a),
                    [UI_COLOUR_BITRATE]         = RGB(0x52, 0x51, 0x4a),
                    /* a star not set is an outline in the user's colour at
                       this grey's lightness, 55 % (48 % in the dark look):
                       the stars' picture has it in this grey, by which the
                       outline is known in it */
                    [UI_COLOUR_RATING_UNSET]    = RGB(0x8c, 0x8e, 0x8c),
                    /* dark in both looks: the ground's light tone on it
                       is 12.9 to 1 here, 9.1 to 1 in the dark look */
                    [UI_COLOUR_SPLASH_FILL]     = RGB(0x29, 0x24, 0x21),
                    [UI_COLOUR_SPLASH_TEXT]     = RGB(0xef, 0xeb, 0xe7),
                    [UI_COLOUR_HINT_TEXT]       = RGB(0x52, 0x51, 0x4a),
                    [UI_COLOUR_HINT_BAND]       = RGB(0xef, 0xeb, 0xe7),
                    [UI_COLOUR_SCROLLBAR_THUMB] = RGB(0xa5, 0x9e, 0x94),
                    [UI_COLOUR_INITIAL_TEXT]    = RGB(0x29, 0x24, 0x21),
                    [UI_COLOUR_COVER_TILE]      = RGB(0xe7, 0xdf, 0xd6),
                    [UI_COLOUR_NOTE_TOP]        = RGB(0x6b, 0x69, 0x63),
                    [UI_COLOUR_NOTE_FOOT]       = RGB(0xa5, 0x9e, 0x94),
                    /* Now Playing's artist: a name for the accent, a step
                       of the screen's from the dense grey, which Cover
                       Colours' text roles take as they take that grey
                       (make_neo_theme.py's ACCENT) */
                    [UI_COLOUR_ACCENT]          = RGB(0x52, 0x55, 0x4a),
                },
                .scrollbar_track = { { 0xef, 0xeb, 0xe7 }, { 0xef, 0xeb, 0xe7 } },
                .initial_opacity = 16,
            },
            {
                .skin = "Neo-Dark",
                .backdrop = "-",
                .colour = {
                    [UI_COLOUR_TEXT]            = RGB(0xef, 0xeb, 0xe7),
                    [UI_COLOUR_GROUND]          = RGB(0x21, 0x1c, 0x18),
                    [UI_COLOUR_GROUP_TEXT]      = RGB(0xb5, 0xb2, 0xa5),
                    [UI_COLOUR_GROUP_BAR]       = RGB(0x31, 0x2c, 0x29),
                    [UI_COLOUR_GROUP_RULE]      = RGB(0x31, 0x2c, 0x29),
                    [UI_COLOUR_GROUP_NAME]      = RGB(0xef, 0xeb, 0xe7),
                    [UI_COLOUR_VALUE]           = RGB(0xb5, 0xb2, 0xa5),
                    [UI_COLOUR_VALUE_SELECTED]  = RGB(0xef, 0xeb, 0xe7),
                    [UI_COLOUR_INITIAL_BOX]     = RGB(0x31, 0x34, 0x39),
                    [UI_COLOUR_SCROLLBAR_EDGE]  = RGB(0x21, 0x1c, 0x18),
                    [UI_COLOUR_SEARCH_SECOND]   = RGB(0xb5, 0xb2, 0xa5),
                    [UI_COLOUR_SEARCH_FIELD]    = RGB(0x31, 0x2c, 0x29),
                    [UI_COLOUR_SEARCH_RULE]     = RGB(0x31, 0x30, 0x29),
                    [UI_COLOUR_SEARCH_DIM]      = RGB(0x6b, 0x69, 0x63),
                    [UI_COLOUR_SELECTOR_START]  = RGB(0x31, 0x34, 0x39),
                    [UI_COLOUR_SELECTOR_END]    = RGB(0x31, 0x34, 0x39),
                    [UI_COLOUR_SELECTOR_TEXT]   = RGB(0xef, 0xeb, 0xe7),
                    [UI_COLOUR_QUIET]           = RGB(0x6b, 0x69, 0x63),
                    [UI_COLOUR_LEAD]            = RGB(0xb5, 0xb2, 0xa5),
                    [UI_COLOUR_BITRATE]         = RGB(0xb5, 0xb2, 0xa5),
                    [UI_COLOUR_RATING_UNSET]    = RGB(0x7b, 0x79, 0x7b),
                    [UI_COLOUR_SPLASH_FILL]     = RGB(0x42, 0x3c, 0x39),
                    [UI_COLOUR_SPLASH_TEXT]     = RGB(0xef, 0xeb, 0xe7),
                    [UI_COLOUR_HINT_TEXT]       = RGB(0xb5, 0xb2, 0xa5),
                    [UI_COLOUR_HINT_BAND]       = RGB(0x21, 0x1c, 0x18),
                    [UI_COLOUR_SCROLLBAR_THUMB] = RGB(0x6b, 0x69, 0x63),
                    [UI_COLOUR_INITIAL_TEXT]    = RGB(0xef, 0xeb, 0xe7),
                    [UI_COLOUR_COVER_TILE]      = RGB(0x31, 0x30, 0x29),
                    [UI_COLOUR_NOTE_TOP]        = RGB(0xa5, 0x9e, 0x94),
                    [UI_COLOUR_NOTE_FOOT]       = RGB(0x6b, 0x69, 0x63),
                    [UI_COLOUR_ACCENT]          = RGB(0xb5, 0xb6, 0xa5),
                },
                .scrollbar_track = { { 0x21, 0x1c, 0x18 }, { 0x21, 0x1c, 0x18 } },
                .initial_opacity = 16,
            },
        },
#ifdef UI_220X176
        /* The iPod photo's: the Video's by its own rules on a screen three
           quarters as high, its pixels a little larger: 15 px type in rows
           of 20, eight under the status line; a row of two lines 32, five of
           them, with a cover of 32 px (LINE_COVER_SIZE) as high as the row:
           whole rows of either kind in the list's 160; the Video's glyphs at
           their own sizes */
        .list_font = "15-Inter-SemiBold",
        .selector_bevel = false,
        .cover_colours = false,
        .cover_tone = true,
        .font = {
            [UI_FONT_LIST]          = FONT_DIR "/15-Inter-SemiBold.fnt",
            /* every alphabet in them, as each of these can be translated */
            [UI_FONT_HINT]          = FONT_DIR "/14-Inter-Medium.fnt",
            [UI_FONT_LEAD]          = FONT_DIR "/14-Inter-Medium.fnt",
            [UI_FONT_VALUE]         = FONT_DIR "/14-Inter-Medium.fnt",
            [UI_FONT_SUBLINE]       = FONT_DIR "/14-Inter-Medium.fnt",
            [UI_FONT_HEADER_ARTIST] = FONT_DIR "/14-Inter-Medium.fnt",
            [UI_FONT_HEADER_COUNTS] = FONT_DIR "/14-Inter-Medium.fnt",
            /* the status line's, which the skins load */
            [UI_FONT_MENU_VALUE]    = FONT_DIR "/14-Inter-SemiBold.fnt",
            [UI_FONT_GROUP]         = FONT_DIR "/14-Inter-SemiBold.fnt",
            [UI_FONT_INITIAL]       = FONT_DIR "/53-Inter-Letters.fnt",
        },
        .metric = {
            [UI_METRIC_ROW_HEIGHT]           = 20,
            [UI_METRIC_TEXT_INSET]           = 6,
            [UI_METRIC_INITIAL_HEIGHT]       = 64,
            [UI_METRIC_INITIAL_MARGIN]       = 6,
            [UI_METRIC_SPLASH_RADIUS]        = 7,
            [UI_METRIC_SPLASH_PAD_X]         = 10,
            [UI_METRIC_SPLASH_PAD_Y]         = 5,
            [UI_METRIC_STATUS_ROWS]          = 16,
            [UI_METRIC_PANEL_HEAD_PLAIN]     = 1,
            [UI_METRIC_CHEVRON_MARGIN]       = 6,
            [UI_METRIC_LEAD_GAP]             = 6,
            /* a value ends at 209, or at 202 before a chevron */
            [UI_METRIC_VALUE_MARGIN]         = 11,
            [UI_METRIC_VALUE_MARGIN_CHEVRON] = 18,
            [UI_METRIC_VALUE_GAP]            = 7,
            [UI_METRIC_HINT_X]               = 6,
            [UI_METRIC_HINT_TOP]             = 4,
            [UI_METRIC_HINT_PITCH]           = 15,
            /* 32 px: the name's part 16, its cell of 15 at its top, a row
               over its middle, so that a letter Unifont draws for it, 16 px,
               stays whole there; the second line's 14 two rows under the
               part. Their capitals 3 rows under the row's top, the second
               line's baseline 3 over its foot; no letter of either, of any
               of the fonts' alphabets, reaches into the other's cell */
            [UI_METRIC_NAME_PART_CUT]        = -1,
            [UI_METRIC_SUBLINE_GAP]          = 2,
            [UI_METRIC_NAME_TEXT_DY]         = -1,
            [UI_METRIC_SUBLINE_TOP_DY]       = 0,
            [UI_METRIC_ROW_COVER_GAP]        = 7,
            /* two rows of one line, so that five songs show under it: the
               cover 38 px and 3 over and under it */
            [UI_METRIC_HEADER_COVER_TOP]     = 3,
            [UI_METRIC_HEADER_COVER_GAP]     = 8,
            [UI_METRIC_HEADER_TEXT_MARGIN]   = 6,
            [UI_METRIC_HEADER_NAME_TOP]      = 1,
            [UI_METRIC_HEADER_NAME_LEADING]  = 0,
            [UI_METRIC_HEADER_ARTIST_GAP]    = 0,
            [UI_METRIC_HEADER_COUNTS_GAP]    = 0,
            [UI_METRIC_HEADER_FOOT]          = 3,
            [UI_METRIC_HEADER_COVER_RADIUS]  = 4,
            [UI_METRIC_HEADER_COVER_SIZE]    = 38,
            [UI_METRIC_HEADER_CENTRED]       = 1,
            [UI_METRIC_SELECTION_RADIUS]     = 5,
            /* narrow sides on a narrow screen (owner, 2026-11-16): the
               selection 2 px from the screen's edges, the names and the
               chevrons 4 px inside it; the scrollbar's capsule of 2 px at
               the edge, the rows a pixel narrower while it shows, so that a
               column stays between them (UI_METRIC_SCROLLBAR_GAP, list.c) */
            [UI_METRIC_SELECTION_INSET_X]    = 2,
            [UI_METRIC_SELECTION_INSET_Y]    = 1,
            /* in a list of covers, a row without one: its text 2 px inside
               the selection's side */
            [UI_METRIC_ROW_COVER_INSET]      = 4,
            [UI_METRIC_CHEVRON_ALL]          = 1,
            [UI_METRIC_CHEVRON_ON_PLAY]      = 0,
            /* the main menu's pane, right of the list and its hairline */
            [UI_METRIC_PANE_LEFT]            = 110,
            [UI_METRIC_ROW_RIGHT]            = 12,
            [UI_METRIC_ROW_RIGHT_GAP]        = 7,
            [UI_METRIC_SCROLLBAR_CAPSULE]    = 2,
            [UI_METRIC_SCROLLBAR_GAP]        = 1,
            [UI_METRIC_SELECTION_INK]        = 1,
            [UI_METRIC_GROUP_BAR]            = 2,
            [UI_METRIC_LEAD_COLUMN]          = 18,
            [UI_METRIC_SUBLINE_INK]          = 1,
            [UI_METRIC_HINT_RULE]            = 1,
            [UI_METRIC_ROW_TEXT_DY]          = -1,
            /* Now Playing's covers square, as on a stock iPod */
            [UI_METRIC_COVER_RADIUS]         = 0,
            /* a row's cover square, the next one's touching it */
            [UI_METRIC_ROW_COVER_RADIUS]     = 0,
            /* On and Off in words, as the Video's Neo */
            [UI_METRIC_SWITCHES]             = 0,
            [UI_METRIC_SETTINGS_TWO_LINES]   = 0, /* one line, as the Video's */
        },
#else
        .list_font = "19-Inter-SemiBold",
        .selector_bevel = false,
        .cover_colours = false,
        .cover_tone = true,
        .font = {
            [UI_FONT_LIST]          = FONT_DIR "/19-Inter-SemiBold.fnt",
            /* a hint 13 px, a setting's value 14 px SemiBold beside its
               name's 15: at 12 and 13 px they were small on the LCD */
            [UI_FONT_HINT]          = FONT_DIR "/17-Inter-Medium-13.fnt",
            [UI_FONT_LEAD]          = FONT_DIR "/15-Inter-Medium.fnt",
            [UI_FONT_VALUE]         = FONT_DIR "/15-Inter-Medium.fnt",
            [UI_FONT_SUBLINE]       = FONT_DIR "/15-Inter-Medium.fnt",
            [UI_FONT_HEADER_ARTIST] = FONT_DIR "/17-Inter-Medium-13.fnt",
            [UI_FONT_HEADER_COUNTS] = FONT_DIR "/15-Inter-Medium.fnt",
            [UI_FONT_MENU_VALUE]    = FONT_DIR "/18-Inter-SemiBold.fnt",
            /* a section's name 14 px SemiBold on its band (the skins'
               font, loaded already): at 11 px low in its row it did not
               read as a section on the LCD */
            [UI_FONT_GROUP]         = FONT_DIR "/18-Inter-SemiBold.fnt",
            [UI_FONT_INITIAL]       = FONT_DIR "/53-Inter-Letters.fnt",
        },
        .metric = {
            [UI_METRIC_ROW_HEIGHT]           = 30,
            /* sides 4 px narrower than they were (owner, 2026-11-16), as the
               iPod photo's were: the selection 4 px from the screen's edges,
               the chevrons 4 px inside its end; the scrollbar's capsule at
               the edge, the rows a pixel narrower while it shows, so that two
               columns stay between them (UI_METRIC_SCROLLBAR_GAP, list.c) */
            [UI_METRIC_TEXT_INSET]           = 10,
            [UI_METRIC_INITIAL_HEIGHT]       = 72,
            [UI_METRIC_INITIAL_MARGIN]       = 12,
            [UI_METRIC_SPLASH_RADIUS]        = 9,
            [UI_METRIC_SPLASH_PAD_X]         = 14,
            [UI_METRIC_SPLASH_PAD_Y]         = 7,
            [UI_METRIC_STATUS_ROWS]          = 29,
            [UI_METRIC_PANEL_HEAD_PLAIN]     = 1,
            [UI_METRIC_CHEVRON_MARGIN]       = 8,
            [UI_METRIC_LEAD_GAP]             = 8,
            /* a value ends at 306, or at 296 before a chevron */
            [UI_METRIC_VALUE_MARGIN]         = 14,
            [UI_METRIC_VALUE_MARGIN_CHEVRON] = 24,
            [UI_METRIC_VALUE_GAP]            = 10,
            [UI_METRIC_HINT_X]               = 10,
            [UI_METRIC_HINT_TOP]             = 6,
            [UI_METRIC_HINT_PITCH]           = 18,
            /* 35 px: the name's part its whole cell of 19, so that nothing of
               a g or a y is cut, its baseline 15 down; the second line's 15
               a row under it, its baseline 30 down. Six of them in the list's
               210, as seven rows of 30 */
            [UI_METRIC_NAME_PART_CUT]        = 0,
            [UI_METRIC_SUBLINE_GAP]          = 1,
            [UI_METRIC_NAME_TEXT_DY]         = 0,
            [UI_METRIC_SUBLINE_TOP_DY]       = 0,
            /* the cover on columns 0 to 35, the text's cell from 46 */
            [UI_METRIC_ROW_COVER_GAP]        = 10,
            /* two rows of one line, so that five songs show under it: the
               cover 52 px and 4 over and under it, the texts at 78, their
               three lines 53 px from 3 down. With a name of two lines it
               is three rows, in their middle */
            [UI_METRIC_HEADER_COVER_TOP]     = 4,
            [UI_METRIC_HEADER_COVER_GAP]     = 12,
            [UI_METRIC_HEADER_TEXT_MARGIN]   = 10,
            [UI_METRIC_HEADER_NAME_TOP]      = 3,
            [UI_METRIC_HEADER_NAME_LEADING]  = 0,
            [UI_METRIC_HEADER_ARTIST_GAP]    = 2,
            [UI_METRIC_HEADER_COUNTS_GAP]    = 0,
            [UI_METRIC_HEADER_FOOT]          = 4,
            [UI_METRIC_HEADER_COVER_RADIUS]  = 5,
            [UI_METRIC_HEADER_COVER_SIZE]    = 52,
            [UI_METRIC_HEADER_CENTRED]       = 1,
            [UI_METRIC_SELECTION_RADIUS]     = 7,
            [UI_METRIC_SELECTION_INSET_X]    = 4,
            [UI_METRIC_SELECTION_INSET_Y]    = 2,
            /* in a list of covers, a row without one: its text 2 px inside
               the selection's side, as over and under it */
            [UI_METRIC_ROW_COVER_INSET]      = 6,
            [UI_METRIC_CHEVRON_ALL]          = 1,
            [UI_METRIC_CHEVRON_ON_PLAY]      = 0,
            [UI_METRIC_PANE_LEFT]            = 160,
            [UI_METRIC_ROW_RIGHT]            = 14,
            [UI_METRIC_ROW_RIGHT_GAP]        = 10,
            [UI_METRIC_SCROLLBAR_CAPSULE]    = 3,
            [UI_METRIC_SCROLLBAR_GAP]        = 2,
            [UI_METRIC_SELECTION_INK]        = 1,
            [UI_METRIC_GROUP_BAR]            = 2,
            [UI_METRIC_LEAD_COLUMN]          = 24,
            [UI_METRIC_SUBLINE_INK]          = 1,
            [UI_METRIC_HINT_RULE]            = 1,
            [UI_METRIC_ROW_TEXT_DY]          = -1,
            /* Now Playing's covers square, as on a stock iPod */
            [UI_METRIC_COVER_RADIUS]         = 0,
            /* a row's cover square, the next one's touching it */
            [UI_METRIC_ROW_COVER_RADIUS]     = 0,
            /* On and Off in words, as Classic's: on the selected row a
               switch in the row's own colour read the same either way */
            [UI_METRIC_SWITCHES]             = 0,
        },
#endif /* UI_220X176 */
        /* one quiet tone across it */
        .scrollbar_thumb = {
            RGB(0xa5, 0x9e, 0x94), RGB(0xa5, 0x9e, 0x94), RGB(0xa5, 0x9e, 0x94),
            RGB(0xa5, 0x9e, 0x94), RGB(0xa5, 0x9e, 0x94), RGB(0xa5, 0x9e, 0x94),
            RGB(0xa5, 0x9e, 0x94), RGB(0xa5, 0x9e, 0x94), RGB(0xa5, 0x9e, 0x94),
            RGB(0xa5, 0x9e, 0x94),
        },
    },
    { /* Dieter: its approved mockups (rounds 3 to 5) as the screen has them:
         warm greys lit from the top, on the backdrop the skins share
         (themes/tools/make_dieter_theme.py, whose LOOKS these colours are);
         a selected row a flat band with a lit top row and a shaded foot, a
         dot in the user's signal colour in the left margin; small grey text
         and covers square; nothing else in colour */
        .look = {
            {
                .skin = "Dieter",
                .backdrop = BACKDROP_DIR "/Dieter.bmp",
                .colour = {
                    [UI_COLOUR_TEXT]            = RGB(0x21, 0x1c, 0x18),
                    [UI_COLOUR_GROUND]          = RGB(0xf7, 0xf3, 0xef),
                    [UI_COLOUR_GROUP_TEXT]      = RGB(0x6b, 0x69, 0x63),
                    [UI_COLOUR_GROUP_BAR]       = RGB(0xe7, 0xe3, 0xde),
                    [UI_COLOUR_GROUP_RULE]      = RGB(0xce, 0xcb, 0xc6),
                    [UI_COLOUR_VALUE]           = RGB(0x6b, 0x69, 0x63),
                    /* grey on the band too: only the name is coloured */
                    [UI_COLOUR_VALUE_SELECTED]  = RGB(0x6b, 0x69, 0x63),
                    [UI_COLOUR_INITIAL_BOX]     = RGB(0xde, 0xdf, 0xde),
                    [UI_COLOUR_SCROLLBAR_EDGE]  = RGB(0xf7, 0xf3, 0xef),
                    [UI_COLOUR_SEARCH_SECOND]   = RGB(0x6b, 0x69, 0x63),
                    /* Search's field a recessed slot, as the scale's window:
                       its floor, its top wall and its lit lip */
                    [UI_COLOUR_SEARCH_FIELD]    = RGB(0xef, 0xeb, 0xe7),
                    [UI_COLOUR_SEARCH_RULE]     = RGB(0xce, 0xc7, 0xc6),
                    [UI_COLOUR_SEARCH_DIM]      = RGB(0xad, 0xa6, 0x9c),
                    [UI_COLOUR_SEARCH_LIP]      = RGB(0xff, 0xff, 0xff),
                    [UI_COLOUR_SELECTOR_START]  = RGB(0xd6, 0xd3, 0xce),
                    [UI_COLOUR_SELECTOR_END]    = RGB(0xd6, 0xd3, 0xce),
                    [UI_COLOUR_SELECTOR_TEXT]   = RGB(0x21, 0x1c, 0x18),
                    [UI_COLOUR_QUIET]           = RGB(0x6b, 0x69, 0x63),
                    [UI_COLOUR_LEAD]            = RGB(0x6b, 0x69, 0x63),
                    [UI_COLOUR_BITRATE]         = RGB(0x6b, 0x69, 0x63),
                    /* a dark plaque, its text the ground's light */
                    [UI_COLOUR_SPLASH_FILL]     = RGB(0x21, 0x1c, 0x18),
                    [UI_COLOUR_SPLASH_TEXT]     = RGB(0xf7, 0xf3, 0xef),
                    [UI_COLOUR_HINT_TEXT]       = RGB(0x6b, 0x69, 0x63),
                    /* the ground's: the band is the backdrop's ground */
                    [UI_COLOUR_HINT_BAND]       = RGB(0xf7, 0xf3, 0xef),
                    [UI_COLOUR_SCROLLBAR_THUMB] = RGB(0x6b, 0x69, 0x63),
                    /* Quick Scroll's letter cut into its light key: the
                       floor, the shade of its top and left walls, the lit
                       lip of its lower right */
                    /* Quick Scroll's letter engraved in its flat key: its
                       floor a little darker than the face (E2DFDA), its top
                       and left walls' shade, its lower right's lit lip */
                    [UI_COLOUR_INITIAL_TEXT]    = RGB(0x9e, 0x9c, 0x99),
                    [UI_COLOUR_INITIAL_SHADE]   = RGB(0x66, 0x64, 0x62),
                    [UI_COLOUR_INITIAL_LIP]     = RGB(0xff, 0xff, 0xff),
                    /* a missing cover's tile: the pane's floor with its
                       grille's holes */
                    [UI_COLOUR_COVER_TILE]      = RGB(0xe7, 0xe3, 0xde),
                    [UI_COLOUR_NOTE_TOP]        = RGB(0xa5, 0x9e, 0x94),
                    [UI_COLOUR_NOTE_FOOT]       = RGB(0xa5, 0x9e, 0x94),
                    /* the speaker, the marks and an episode's ring: ink */
                    [UI_COLOUR_ACCENT]          = RGB(0x21, 0x1c, 0x18),
                    [UI_COLOUR_SCROLLBAR_LINE]  = RGB(0xce, 0xcb, 0xc6),
                    [UI_COLOUR_LYRICS_DIM]      = RGB(0x6b, 0x69, 0x63),
                    /* the disk's ring's track, a groove in the pane */
                    [UI_COLOUR_RING_TRACK]      = RGB(0xd6, 0xcf, 0xce),
                    /* the dial's printed ticks */
                    [UI_COLOUR_RING_TICK]       = RGB(0x6b, 0x69, 0x63),
                    [UI_COLOUR_RING_TICK_MINOR] = RGB(0xa5, 0xa2, 0x9c),
                },
#ifdef UI_220X176
                /* no lit top row: the band's colour from the top, the
                   bevel's darker last row; a row's cover over its first 32
                   columns, the whole row high */
                .bevel = { 0, 0, 14 },
#else
                .bevel = { 35, 0, 14 },
#endif
                .scrollbar_track = { { 0xf7, 0xf3, 0xef }, { 0xf7, 0xf3, 0xef } },
                .initial_opacity = 16,
            },
            {
                .skin = "Dieter-Dark",
                .backdrop = BACKDROP_DIR "/Dieter-Dark.bmp",
                .colour = {
                    [UI_COLOUR_TEXT]            = RGB(0xef, 0xef, 0xef),
                    [UI_COLOUR_GROUND]          = RGB(0x18, 0x18, 0x18),
                    [UI_COLOUR_GROUP_TEXT]      = RGB(0x9c, 0x9a, 0x9c),
                    [UI_COLOUR_GROUP_BAR]       = RGB(0x26, 0x26, 0x26),
                    [UI_COLOUR_GROUP_RULE]      = RGB(0x39, 0x38, 0x39),
                    [UI_COLOUR_VALUE]           = RGB(0x9c, 0x9a, 0x9c),
                    [UI_COLOUR_VALUE_SELECTED]  = RGB(0x9c, 0x9a, 0x9c),
                    [UI_COLOUR_INITIAL_BOX]     = RGB(0x6b, 0x69, 0x6b),
                    [UI_COLOUR_SCROLLBAR_EDGE]  = RGB(0x18, 0x18, 0x18),
                    [UI_COLOUR_SEARCH_SECOND]   = RGB(0x9c, 0x9a, 0x9c),
                    [UI_COLOUR_SEARCH_FIELD]    = RGB(0x10, 0x10, 0x10),
                    [UI_COLOUR_SEARCH_RULE]     = RGB(0x00, 0x00, 0x00),
                    [UI_COLOUR_SEARCH_DIM]      = RGB(0x6b, 0x69, 0x6b),
                    [UI_COLOUR_SEARCH_LIP]      = RGB(0x31, 0x30, 0x31),
                    [UI_COLOUR_SELECTOR_START]  = RGB(0x31, 0x30, 0x31),
                    [UI_COLOUR_SELECTOR_END]    = RGB(0x31, 0x30, 0x31),
                    [UI_COLOUR_SELECTOR_TEXT]   = RGB(0xef, 0xef, 0xef),
                    [UI_COLOUR_QUIET]           = RGB(0x9c, 0x9a, 0x9c),
                    [UI_COLOUR_LEAD]            = RGB(0x9c, 0x9a, 0x9c),
                    [UI_COLOUR_BITRATE]         = RGB(0x9c, 0x9a, 0x9c),
                    [UI_COLOUR_SPLASH_FILL]     = RGB(0x39, 0x38, 0x39),
                    [UI_COLOUR_SPLASH_TEXT]     = RGB(0xef, 0xef, 0xef),
                    [UI_COLOUR_HINT_TEXT]       = RGB(0x9c, 0x9a, 0x9c),
                    [UI_COLOUR_HINT_BAND]       = RGB(0x18, 0x18, 0x18),
                    [UI_COLOUR_SCROLLBAR_THUMB] = RGB(0x9c, 0x9a, 0x9c),
                    /* the same in the dark key's face (6A6A6A) */
                    [UI_COLOUR_INITIAL_TEXT]    = RGB(0x42, 0x42, 0x42),
                    [UI_COLOUR_INITIAL_SHADE]   = RGB(0x20, 0x20, 0x20),
                    [UI_COLOUR_INITIAL_LIP]     = RGB(0x97, 0x97, 0x97),
                    [UI_COLOUR_COVER_TILE]      = RGB(0x29, 0x28, 0x29),
                    [UI_COLOUR_NOTE_TOP]        = RGB(0x08, 0x08, 0x08),
                    [UI_COLOUR_NOTE_FOOT]       = RGB(0x08, 0x08, 0x08),
                    [UI_COLOUR_ACCENT]          = RGB(0xef, 0xef, 0xef),
                    [UI_COLOUR_SCROLLBAR_LINE]  = RGB(0x39, 0x38, 0x39),
                    [UI_COLOUR_LYRICS_DIM]      = RGB(0x9c, 0x9a, 0x9c),
                    [UI_COLOUR_RING_TRACK]      = RGB(0x39, 0x38, 0x39),
                    [UI_COLOUR_RING_TICK]       = RGB(0x9c, 0x9a, 0x9c),
                    [UI_COLOUR_RING_TICK_MINOR] = RGB(0x5a, 0x59, 0x5a),
                },
#ifdef UI_220X176
                .bevel = { 0, 0, 30 },
#else
                .bevel = { 12, 0, 30 },
#endif
                .scrollbar_track = { { 0x18, 0x18, 0x18 }, { 0x18, 0x18, 0x18 } },
                .initial_opacity = 16,
            },
        },
#ifdef UI_220X176
        /* The iPod photo's, the Video's by the same rules: rows of 20 in
           15 px type, of two lines 32 with covers of 32 (LINE_COVER_SIZE) at
           the edge, their text 4 px from it otherwise; no dot, the selected
           name in the signal colour (UI_METRIC_SELECTION_SIGNAL) */
        .list_font = "15-Inter-SemiBold",
        .selector_bevel = true,
        .cover_colours = false,
        .flat_cover = true,
        .font = {
            [UI_FONT_LIST]          = FONT_DIR "/15-Inter-SemiBold.fnt",
            [UI_FONT_HINT]          = FONT_DIR "/14-Inter-Medium.fnt",
            [UI_FONT_LEAD]          = FONT_DIR "/14-Inter-Medium.fnt",
            [UI_FONT_VALUE]         = FONT_DIR "/14-Inter-Medium.fnt",
            [UI_FONT_SUBLINE]       = FONT_DIR "/14-Inter-Medium.fnt",
            [UI_FONT_HEADER_ARTIST] = FONT_DIR "/14-Inter-Medium.fnt",
            [UI_FONT_HEADER_COUNTS] = FONT_DIR "/14-Inter-Medium.fnt",
            /* the status line's, which the skins load */
            [UI_FONT_MENU_VALUE]    = FONT_DIR "/14-Inter-SemiBold.fnt",
            [UI_FONT_GROUP]         = FONT_DIR "/14-Inter-SemiBold.fnt",
            [UI_FONT_INITIAL]       = FONT_DIR "/53-Inter-Letters.fnt",
        },
        .metric = {
            /* rows of 20 and, of two lines, 32, from y 16: 8 or 5 of them
               fill the list (the owner's rule: equal rows, a whole number) */
            [UI_METRIC_ROW_HEIGHT]           = 20,
            [UI_METRIC_TEXT_INSET]           = 4,
            [UI_METRIC_INITIAL_HEIGHT]       = 56,
            [UI_METRIC_INITIAL_MARGIN]       = 12,
            [UI_METRIC_SPLASH_RADIUS]        = 4,
            [UI_METRIC_SPLASH_PAD_X]         = 10,
            [UI_METRIC_SPLASH_PAD_Y]         = 5,
            [UI_METRIC_STATUS_ROWS]          = 17,
            [UI_METRIC_PANEL_HEAD_PLAIN]     = 1,
            [UI_METRIC_CHEVRON_MARGIN]       = 8,
            [UI_METRIC_LEAD_GAP]             = 6,
            [UI_METRIC_VALUE_MARGIN]         = 14,
            [UI_METRIC_VALUE_MARGIN_CHEVRON] = 18,
            [UI_METRIC_VALUE_GAP]            = 7,
            [UI_METRIC_HINT_X]               = 4, /* the rows' text's: one edge */
            [UI_METRIC_HINT_TOP]             = 5,
            [UI_METRIC_HINT_PITCH]           = 15,
            /* 32 px: the name's part 16, the second line's 14 two rows
               under it */
            [UI_METRIC_NAME_PART_CUT]        = -1,
            [UI_METRIC_SUBLINE_GAP]          = 2,
            [UI_METRIC_NAME_TEXT_DY]         = -1,
            [UI_METRIC_SUBLINE_TOP_DY]       = 0,
            [UI_METRIC_ROW_COVER_GAP]        = 9,
            /* two rows of one line, the cover 38 px and 3 over and under it */
            [UI_METRIC_HEADER_COVER_TOP]     = 3,
            [UI_METRIC_HEADER_COVER_GAP]     = 8,
            [UI_METRIC_HEADER_TEXT_MARGIN]   = 14,
            [UI_METRIC_HEADER_NAME_TOP]      = 1,
            [UI_METRIC_HEADER_NAME_LEADING]  = 0,
            [UI_METRIC_HEADER_ARTIST_GAP]    = 0,
            [UI_METRIC_HEADER_COUNTS_GAP]    = 0,
            [UI_METRIC_HEADER_FOOT]          = 3,
            [UI_METRIC_HEADER_COVER_SIZE]    = 38,
            [UI_METRIC_HEADER_CENTRED]       = 1,
            [UI_METRIC_SELECTION_RADIUS]     = 0,
            [UI_METRIC_ROW_COVER_INSET]      = 4,
            [UI_METRIC_CHEVRON_ALL]          = 0,
            [UI_METRIC_CHEVRON_ON_PLAY]      = 1,
            [UI_METRIC_PANE_LEFT]            = 110,
            [UI_METRIC_GROUP_BAR]            = 0,
            [UI_METRIC_GROUP_HAIRLINE]       = 2,
            [UI_METRIC_LEAD_COLUMN]          = 20,
            [UI_METRIC_HINT_RULE]            = 1,
            [UI_METRIC_ROW_TEXT_DY]          = 0,
            [UI_METRIC_SCROLLBAR_LINE]       = 2,
            [UI_METRIC_SCROLLBAR_THUMB_W]    = 3,
            [UI_METRIC_ACCENT_MARKS]         = 1,
            [UI_METRIC_LYRICS_DIM]           = 1,
            [UI_METRIC_RING_TRACK]           = 1,
            /* no dot: the selected name in its signal colour */
            [UI_METRIC_SELECTION_SIGNAL]     = 1,
            [UI_METRIC_SETTINGS_TWO_LINES]   = 0, /* one line, as the Video's */
            [UI_METRIC_PANE_SHADE]           = 35,
            [UI_METRIC_RING_TICKS]           = 1,
            [UI_METRIC_SEARCH_KEYS]          = 1,
            [UI_METRIC_COVER_GLASS]          = 1,
            /* the On/Off key with its lamp (line_draw_switch()) */
            [UI_METRIC_SWITCHES]             = 2,
            [UI_METRIC_SPLASH_HIGHLIGHT]     = 25,
        },
#else
        .list_font = "19-Inter-SemiBold",
        .selector_bevel = true,
        .cover_colours = false,
        .flat_cover = true,
        .font = {
            [UI_FONT_LIST]          = FONT_DIR "/19-Inter-SemiBold.fnt",
            [UI_FONT_HINT]          = FONT_DIR "/17-Inter-Medium-13.fnt",
            [UI_FONT_LEAD]          = FONT_DIR "/15-Inter-Medium.fnt",
            [UI_FONT_VALUE]         = FONT_DIR "/15-Inter-Medium.fnt",
            [UI_FONT_SUBLINE]       = FONT_DIR "/15-Inter-Medium.fnt",
            [UI_FONT_HEADER_ARTIST] = FONT_DIR "/17-Inter-Medium-13.fnt",
            [UI_FONT_HEADER_COUNTS] = FONT_DIR "/15-Inter-Medium.fnt",
            [UI_FONT_MENU_VALUE]    = FONT_DIR "/18-Inter-SemiBold.fnt",
            /* a group's name small and grey, the status line's (the skins
               load it) */
            [UI_FONT_GROUP]         = FONT_DIR "/15-Inter-SemiBold.fnt",
            [UI_FONT_INITIAL]       = FONT_DIR "/53-Inter-Letters.fnt",
        },
        .metric = {
            /* rows of 27 and, of two lines, 36, from y 24: 8 or 6 of them
               fill the list (the owner's rule: equal rows, a whole number) */
            [UI_METRIC_ROW_HEIGHT]           = 27,
            /* the names 4 px from the edge and the rows' covers at it, as on
               the iPod photo; the clock's margin of 16 is the status bar's */
            [UI_METRIC_TEXT_INSET]           = 4,
            [UI_METRIC_INITIAL_HEIGHT]       = 72,
            [UI_METRIC_INITIAL_MARGIN]       = 16,
            [UI_METRIC_SPLASH_RADIUS]        = 4,
            [UI_METRIC_SPLASH_PAD_X]         = 14,
            [UI_METRIC_SPLASH_PAD_Y]         = 7,
            [UI_METRIC_STATUS_ROWS]          = 24,
            [UI_METRIC_PANEL_HEAD_PLAIN]     = 1,
            /* the chevron's right edge 14 px from the list's */
            [UI_METRIC_CHEVRON_MARGIN]       = 14,
            [UI_METRIC_LEAD_GAP]             = 8,
            /* a value ends at the margin, or 8 px before the chevron */
            [UI_METRIC_VALUE_MARGIN]         = 16,
            [UI_METRIC_VALUE_MARGIN_CHEVRON] = 27,
            [UI_METRIC_VALUE_GAP]            = 10,
            [UI_METRIC_HINT_X]               = 4, /* the rows' text's: one edge */
            [UI_METRIC_HINT_TOP]             = 6,
            [UI_METRIC_HINT_PITCH]           = 18,
            /* 36 px: the name's cell of 19, the second line's 15 two rows
               under it */
            [UI_METRIC_NAME_PART_CUT]        = 0,
            [UI_METRIC_SUBLINE_GAP]          = 2,
            [UI_METRIC_NAME_TEXT_DY]         = 0,
            [UI_METRIC_SUBLINE_TOP_DY]       = 0,
            [UI_METRIC_ROW_COVER_GAP]        = 10,
            /* two rows of one line: the cover 52 px and 4 over and under it,
               the texts 12 px after it */
            [UI_METRIC_HEADER_COVER_TOP]     = 4,
            [UI_METRIC_HEADER_COVER_GAP]     = 12,
            [UI_METRIC_HEADER_TEXT_MARGIN]   = 16,
            [UI_METRIC_HEADER_NAME_TOP]      = 3,
            [UI_METRIC_HEADER_NAME_LEADING]  = 0,
            [UI_METRIC_HEADER_ARTIST_GAP]    = 0,
            [UI_METRIC_HEADER_COUNTS_GAP]    = 0,
            [UI_METRIC_HEADER_FOOT]          = 4,
            [UI_METRIC_HEADER_COVER_SIZE]    = 52,
            [UI_METRIC_HEADER_CENTRED]       = 1,
            /* a band of the row's width */
            [UI_METRIC_SELECTION_RADIUS]     = 0,
            [UI_METRIC_ROW_COVER_INSET]      = 4,
            /* as Classic: on the selected row, and on the main menu's row
               that plays */
            [UI_METRIC_CHEVRON_ALL]          = 0,
            [UI_METRIC_CHEVRON_ON_PLAY]      = 1,
            [UI_METRIC_PANE_LEFT]            = 160,
            /* a group's name small, grey and low in its row, a hairline
               under it */
            [UI_METRIC_GROUP_BAR]            = 0,
            [UI_METRIC_GROUP_HAIRLINE]       = 4,
            [UI_METRIC_LEAD_COLUMN]          = 26,
            [UI_METRIC_HINT_RULE]            = 1,
            [UI_METRIC_ROW_TEXT_DY]          = 0,
            /* the scrollbar a line of a pixel on column 317, its thumb 3 px */
            [UI_METRIC_SCROLLBAR_LINE]       = 2,
            [UI_METRIC_SCROLLBAR_THUMB_W]    = 3,
            [UI_METRIC_ACCENT_MARKS]         = 1,
            [UI_METRIC_LYRICS_DIM]           = 1,
            [UI_METRIC_RING_TRACK]           = 1,
            /* no dot: the selected name in its signal colour */
            [UI_METRIC_SELECTION_SIGNAL]     = 1,
            /* the pane's wall's shadow over its cover, as the backdrop
               has it over the pane's floor */
            [UI_METRIC_PANE_SHADE]           = 35,
            [UI_METRIC_RING_TICKS]           = 1,
            [UI_METRIC_SEARCH_KEYS]          = 1,
            [UI_METRIC_COVER_GLASS]          = 1,
            /* the On/Off key with its lamp (line_draw_switch()) */
            [UI_METRIC_SWITCHES]             = 2,
            [UI_METRIC_SPLASH_HIGHLIGHT]     = 25,
        },
#endif /* UI_220X176 */
        .scrollbar_thumb = {
            RGB(0x6b, 0x69, 0x63), RGB(0x6b, 0x69, 0x63), RGB(0x6b, 0x69, 0x63),
            RGB(0x6b, 0x69, 0x63), RGB(0x6b, 0x69, 0x63), RGB(0x6b, 0x69, 0x63),
            RGB(0x6b, 0x69, 0x63), RGB(0x6b, 0x69, 0x63), RGB(0x6b, 0x69, 0x63),
            RGB(0x6b, 0x69, 0x63),
        },
    },
};

const struct ui_theme *ui_theme_current(void)
{
    const int theme = global_settings.ui_theme;
    return &ui_themes[theme >= 0 && theme < UI_THEME_COUNT ? theme : UI_THEME_CLASSIC];
}

const struct ui_theme_look *ui_theme_look(bool dark)
{
    return &ui_theme_current()->look[dark];
}

/* the section of the screen shown, whose colours Multicolor's are */
static int tone_section = UI_SECTION_SYSTEM;

#if defined(HAVE_LCD_COLOR) && LCD_DEPTH >= 16
#define HAVE_ACCENT
/* Classic's colour: a macOS accent colour in place of its blue wherever that
   is, by the approved mockup's rule (roadmap 1.4.1 A2, accent_mock.py). The
   selection, and what takes its colours from the settings'
   (the speaker and the marks, Search's key, Cover Flow's selection); the
   scrollbar; the skins' pictures that take it (%xA): Now Playing's bar and
   the status line's play glyph. The status line, the panes and the missing
   covers' tiles stay as they are.
   A colour of the blue family, a hue of 185 to 235 degrees and over 6 %
   saturation, takes the accent's hue, and its saturation is scaled by the
   accent's; its value is scaled by the accent's from 50 % saturation on,
   less so down to 12 % and not at all below, so that a pale tint keeps its
   lightness. The selection's ends are made from Classic's earlier ones,
   #6BA6DE and #186DBD (accent_base), so that each colour keeps its own as
   Classic's blue became a stock 5G's, #5A9AEF to #2969D6; Blue is Classic's
   own. That darker end #186DBD is macOS's Blue at 87 % of its saturation
   and 74 % of its value, so each colour's end is it at the same. A colour's
   value is lowered until white on the middle of the selection reads 2.7 to
   1 (accent_mock.py's 2.65, the owner's Yellow); Yellow is a warm gold (42
   degrees, 80 % saturation), as macOS's selection under white */
struct ui_accent {
    short hue;     /* in tenths of a degree */
    short s, v;    /* saturation and value, out of ACCENT_ONE */
};
#define ACCENT_ONE 10000
static const struct ui_accent accent_set[UI_ACCENT_COUNT] = {
    [UI_ACCENT_PURPLE]   = { 2928, 7857,  8784 }, /* #CB30E0 */
    [UI_ACCENT_PINK]     = { 3318, 6802,  9686 }, /* #F74F9E */
    /* not a macOS colour, nor at the rule's 87 % and 74 %: a vivid pink of
       its own, for a pink case, its saturation past ACCENT_ONE so that the
       blue's is raised, up to the full. The selection's middle #CE317B
       (0xC98F), white on it 4.8 to 1, on its light end 3.4 */
    [UI_ACCENT_HOT_PINK] = { 3298, 11140, 9900 },
    [UI_ACCENT_RED]      = { 3588, 7804, 10000 }, /* #FF383C */
    [UI_ACCENT_ORANGE]   = {  282, 8431, 10000 }, /* #FF8D28 */
    [UI_ACCENT_YELLOW]   = {  420, 8000,  9000 }, /* #FFCC00 */
    [UI_ACCENT_GREEN]    = { 1351, 7387,  7804 }, /* #34C759 */
    [UI_ACCENT_GRAPHITE] = { 2400,  340,  5765 }, /* #8E8E93 */
};
/* Multicolor's, a section's each as Neo's: Music's red-pink #FA2D48,
   Podcasts' purple #732DDE, Books' orange #FF9500; the system's is Classic's
   blue */
static const struct ui_accent accent_sections[UI_SECTION_SYSTEM] = {
    [UI_SECTION_MUSIC]      = { 3521,  8200,  9804 },
    [UI_SECTION_PODCASTS]   = { 2637,  7973,  8706 },
    [UI_SECTION_AUDIOBOOKS] = {  351, 10000, 10000 },
};
/* the blue the selection's ends are made from in a colour */
static const unsigned accent_base[2] = {
    RGB(0x6b, 0xa6, 0xde), RGB(0x18, 0x6d, 0xbd),
};
static int accent_choice = UI_ACCENT_DEFAULT;
/* the theme's colours taken (ui_theme_to_settings()): at boot the setting's
   value comes first and is only kept */
static bool accent_taken;
/* Classic's colour now, NULL for its own blue and in another theme; and
   made of it, the selection's ends, the scrollbar's thumb and its track by
   look */
static const struct ui_accent *accent;
static unsigned accent_selector[2];
static unsigned accent_thumb[UI_SCROLLBAR_THUMB_STEPS];
static unsigned char accent_track[2][2][3];
/* the pictures' colours seen last and what they came to, by a hash of the
   colour, half for the status line's: a colour no other comes to marks one
   unused, black's to white */
#define ACCENT_SEEN 64
static struct { unsigned from, to; } accent_seen[2 * ACCENT_SEEN];

static const struct ui_accent *accent_of(int colour, int section)
{
    if (colour == UI_ACCENT_MULTICOLOR)
        return section >= 0 && section < UI_SECTION_SYSTEM ? &accent_sections[section]
                                                           : NULL;
    return colour > UI_ACCENT_BLUE && colour < UI_ACCENT_COUNT ? &accent_set[colour] : NULL;
}

/* a colour in an accent, 8 bits a part; any_hue, of the blue family
   whatever its hue (the scrollbar's thumb, which goes to cyan); keep_pale,
   one of 12 % saturation or less as it is */
static void accent_rgb(const struct ui_accent *a, int rgb[3], bool any_hue,
                       bool keep_pale)
{
    const int r = rgb[0], g = rgb[1], b = rgb[2];
    const int hi = MAX(r, MAX(g, b)), lo = MIN(r, MIN(g, b)), d = hi - lo;
    /* over 6 % saturation; blue the most, and 240 + 60 (r - g) / d degrees
       from 185 to 235 */
    if (d * 50 <= hi * 3)
        return;
    if (!any_hue && (b != hi || 12 * (g - r) < d || 12 * (g - r) > 11 * d))
        return;
    const int s = d * ACCENT_ONE / hi;
    if (keep_pale && s <= 1200)
        return;
    const int f = MIN(MAX((s - 1200) * ACCENT_ONE / 3800, 0), ACCENT_ONE);
    const int s2 = MIN(s * a->s / ACCENT_ONE, ACCENT_ONE);
    /* in hundredths of a level */
    const int v2 = MIN(hi * (ACCENT_ONE + (a->v - ACCENT_ONE) * f / ACCENT_ONE) / 100,
                       25500);
    const int part = a->hue % 600;
    const int p = v2 * (ACCENT_ONE - s2) / ACCENT_ONE;
    const int q = v2 * (ACCENT_ONE - s2 * part / 600) / ACCENT_ONE;
    const int t = v2 * (ACCENT_ONE - s2 * (600 - part) / 600) / ACCENT_ONE;
    int out[3];
    switch (a->hue / 600)
    {
        case 0:  out[0] = v2; out[1] = t;  out[2] = p;  break;
        case 1:  out[0] = q;  out[1] = v2; out[2] = p;  break;
        case 2:  out[0] = p;  out[1] = v2; out[2] = t;  break;
        case 3:  out[0] = p;  out[1] = q;  out[2] = v2; break;
        case 4:  out[0] = t;  out[1] = p;  out[2] = v2; break;
        default: out[0] = v2; out[1] = p;  out[2] = q;  break;
    }
    for (int i = 0; i < 3; i++)
        rgb[i] = (out[i] + 50) / 100;
}

static unsigned accent_colour(const struct ui_accent *a, unsigned colour,
                              bool any_hue, bool keep_pale)
{
    int rgb[3] = { RGB_UNPACK_RED(colour), RGB_UNPACK_GREEN(colour),
                   RGB_UNPACK_BLUE(colour) };
    accent_rgb(a, rgb, any_hue, keep_pale);
    return LCD_RGBPACK(rgb[0], rgb[1], rgb[2]);
}

/* Classic's colour as the theme, the setting and the section have it, and
   what is made of it: true if it changed */
static bool accent_update(void)
{
    const struct ui_accent *const was = accent;
    accent = global_settings.ui_theme == UI_THEME_CLASSIC
             ? accent_of(accent_choice, tone_section) : NULL;
    if (accent == was)
        return false;
    const struct ui_theme *const classic = &ui_themes[UI_THEME_CLASSIC];
    for (int i = 0; i < 2; i++)
        accent_selector[i] = accent
            ? accent_colour(accent, accent_base[i], false, false)
            : classic->look[0].colour[UI_COLOUR_SELECTOR_START + i];
    for (int i = 0; i < UI_SCROLLBAR_THUMB_STEPS; i++)
        accent_thumb[i] = accent ? accent_colour(accent, classic->scrollbar_thumb[i],
                                                 true, false)
                                 : classic->scrollbar_thumb[i];
    for (int dark = 0; dark < 2; dark++)
        for (int i = 0; i < 2; i++)
        {
            int rgb[3];
            for (int k = 0; k < 3; k++)
                rgb[k] = classic->look[dark].scrollbar_track[i][k];
            if (accent)
                accent_rgb(accent, rgb, false, false);
            for (int k = 0; k < 3; k++)
                accent_track[dark][i][k] = rgb[k];
        }
    for (unsigned i = 0; i < ARRAYLEN(accent_seen); i++)
    {
        accent_seen[i].from = LCD_BLACK;
        accent_seen[i].to = LCD_WHITE;
    }
    return true;
}

/* the selection's colours in the settings, which the lists and the rest
   read, and the status line drawn whole for its play glyph */
static void accent_to_settings(void)
{
    global_settings.lss_color = accent_selector[0];
    global_settings.lse_color = accent_selector[1];
    skin_request_full_update(CUSTOM_STATUSBAR);
}
#endif /* HAVE_ACCENT */

#if defined(HAVE_ALBUMART) && defined(HAVE_LCD_COLOR) && LCD_DEPTH >= 16
#define HAVE_COVER_TONE
/* A tone: a hue in degrees, and by look (light, dark) the surfaces'
   saturation and what is added to their lightness, out of 1000. The
   saturation is the colour's where a bright one's is TONE_BRIGHT; the
   depth scales them all (tone_saturation()) */
struct ui_tone {
    short hue;
    short saturation[2];
    short shift[2];
};

#define TONE_BRIGHT_LIGHT 500
#define TONE_BRIGHT_DARK  450
/* The depth: a bright colour's saturation by look. The grounds stay light
   (dark in the dark look) and pale on the LCD; the colour is carried by
   the selected row, the small text and the marks (tone_make()). Deeper
   grounds, to 62 % lightness, were tried on the device and not taken */
static const short tone_depth[2] = { 500, 450 };

/* the colours a user chooses from, in the order of enum ui_tone_colour;
   Multicolor's are its sections' */
static const struct ui_tone tone_set[UI_TONE_COUNT] = {
    [UI_TONE_RED]       = {   0, { 500, 450 }, {   0,   0 } },
    [UI_TONE_YELLOW]    = {  55, { 500, 450 }, {   0,   0 } },
    [UI_TONE_GREEN]     = { 140, { 500, 450 }, {   0,   0 } },
    [UI_TONE_TEAL]      = { 178, { 500, 450 }, {   0,   0 } },
    [UI_TONE_BLUE]      = { 212, { 500, 450 }, {   0,   0 } },
    [UI_TONE_PURPLE]    = { 275, { 500, 450 }, {   0,   0 } },
    [UI_TONE_PINK]      = { 325, { 500, 450 }, {   0,   0 } },
    [UI_TONE_ORANGE]    = {  22, { 600, 620 }, { -10,   5 } },
    [UI_TONE_DESERT]    = {  34, { 240, 300 }, { -30, -25 } },
    [UI_TONE_OLIVE]     = {  80, { 240, 260 }, { -30, -25 } },
    [UI_TONE_GLACIER]   = { 205, { 200, 200 }, { -10,  20 } },
    [UI_TONE_DEEP_BLUE] = { 232, { 300, 550 }, { -30,  10 } },
    [UI_TONE_BURGUNDY]  = { 345, { 260, 520 }, { -30, -10 } },
};
/* Multicolor's, a section's each, as apps' own on a Mac: Music's red-pink,
   Podcasts' purple (the selected row #732DDE as the screen has it, as in
   the owner's Apple Podcasts), Books' orange; the system's blue */
static const struct ui_tone tone_sections[UI_SECTION_COUNT] = {
    [UI_SECTION_MUSIC]      = { 352, { 500, 450 }, { 0, 0 } },
    [UI_SECTION_PODCASTS]   = { 263, { 500, 450 }, { 0, 0 } },
    [UI_SECTION_AUDIOBOOKS] = {  35, { 500, 450 }, { 0, 0 } },
    [UI_SECTION_SYSTEM]     = { 211, { 500, 450 }, { 0, 0 } },
};

/* A surface's lightness in a tone, out of 1000, by look. A surface is known
   by the colour the look's table or a skin gives it, which is all that
   colour is for in a theme with a tone: the ground; the main menu's pane;
   hairlines and a list's tile; Now Playing's tile, a field, a group's bar;
   the selected row; a bar's track */
static const struct {
    unsigned plain[2];
    short lightness[2];
} tone_surfaces[] = {
    { { RGB(0xef, 0xeb, 0xe7), RGB(0x21, 0x1c, 0x18) }, { 900, 135 } },
    { { RGB(0xe7, 0xe3, 0xde), RGB(0x31, 0x2c, 0x29) }, { 860, 190 } },
    { { RGB(0xe7, 0xdf, 0xd6), RGB(0x31, 0x30, 0x29) }, { 845, 195 } },
    { { RGB(0xde, 0xdb, 0xd6), RGB(0x31, 0x2c, 0x29) }, { 830, 190 } },
    { { RGB(0xc6, 0xcf, 0xde), RGB(0x31, 0x34, 0x39) }, { 760, 235 } },
    { { RGB(0xd6, 0xd3, 0xce), RGB(0x42, 0x3c, 0x39) }, { 780, 260 } },
};
/* entries of it */
#define TONE_GROUND    0
#define TONE_PANE      1
#define TONE_SELECTION 4
#define TONE_TRACK     5
#define TONE_SURFACES  ARRAYLEN(tone_surfaces)
/* Without Tinted Background the user's tone leaves the surfaces in a Mac's
   greys, by the entries above: a white ground, light grey panes, bars and
   fields; in the dark look neutral dark greys, a step apart. The selected
   row keeps the colour. Small text and a section's name are a neutral grey,
   the owner's #5A5C62 and #A5A2A5, at least 4.5 to 1 on a group's band; the
   marks and the accent stay in the colour. The mockup's greys (roadmap
   1.4.1 A19) and those as the screen's 16 bits have them nearest without a
   cast: its #F2F2F7 came to #F7F3F7, the pink of its pane, #1C1C1E to a
   green, #A5A2A5 to a hint of pink */
static const unsigned tone_neutral[2][TONE_SURFACES] = {
    { RGB(0xff, 0xff, 0xff), RGB(0xef, 0xef, 0xf7), RGB(0xe6, 0xe7, 0xef),
      RGB(0xe6, 0xe7, 0xef), 0, RGB(0xce, 0xce, 0xd6) },
    { RGB(0x19, 0x18, 0x19), RGB(0x29, 0x28, 0x29), RGB(0x3a, 0x39, 0x3a),
      RGB(0x3a, 0x39, 0x3a), 0, RGB(0x4a, 0x49, 0x4a) },
};
static const unsigned tone_neutral_small[2] = {
    RGB(0x5a, 0x5d, 0x63), RGB(0xa5, 0xa6, 0xa5),
};
/* A section's name on its band: the tone's hue at twice the colour's own
   saturation, whatever the depth, from this lightness on (light, dark)
   until it reads on the band; a grey or the ink did not say whose colour
   the screen is in */
static const short tone_name_lightness[2] = { 300, 750 };
/* The selected row carries white text: the user's colour at twice its own
   saturation, no more than this, from this lightness (light, dark) down
   until white reads on it */
#define TONE_ROW_SATURATION 700
static const short tone_row_lightness[2] = { 520, 460 };
/* Small text is not a grey but a tint of the user's colour, from this
   lightness on until it reads on the deepest surface it stands on */
static const short tone_small_lightness[2] = { 360, 720 };

/* A tone made for a look: its table of the colours' roles, and each
   surface's colour (tone_surfaces) */
struct tone_made {
    const struct ui_tone *in;
    unsigned colour[UI_COLOUR_COUNT];
    unsigned surface[TONE_SURFACES];
};
/* The user's, made as the theme, the look or the settings are taken: the
   colour chosen in the first, or Multicolor's one a section, so that going
   to another section makes nothing; and Now Playing's, a cover's tone or
   its Fill */
static struct tone_made tone_user[UI_SECTION_COUNT];
static struct tone_made tone_np;
/* The tone the theme is in, or NULL in a theme without one, and its table
   for the look it was made for */
static const struct ui_tone *tone;
static const struct tone_made *tone_now;
/* the user's colour and Tinted Background, as the settings had them when
   they were last taken */
static int tone_choice = UI_TONE_DEFAULT;
static bool tone_tinted;
/* each colour as a mark beside its name, light and dark; Multicolor's are
   its sections' selected rows */
static const unsigned tone_swatch[UI_TONE_COUNT][2] = {
    [UI_TONE_RED]       = { RGB(0xd6, 0x38, 0x39), RGB(0xd6, 0x51, 0x52) },
    [UI_TONE_YELLOW]    = { RGB(0xe7, 0xd3, 0x29), RGB(0xe7, 0xd7, 0x42) },
    [UI_TONE_GREEN]     = { RGB(0x39, 0xae, 0x63), RGB(0x42, 0xc3, 0x6b) },
    [UI_TONE_TEAL]      = { RGB(0x31, 0xa6, 0xa5), RGB(0x31, 0xbe, 0xbd) },
    [UI_TONE_BLUE]      = { RGB(0x42, 0x8a, 0xd6), RGB(0x5a, 0x96, 0xde) },
    [UI_TONE_PURPLE]    = { RGB(0x9c, 0x59, 0xce), RGB(0xad, 0x71, 0xd6) },
    [UI_TONE_PINK]      = { RGB(0xde, 0x61, 0xad), RGB(0xe7, 0x79, 0xb5) },
    [UI_TONE_ORANGE]    = { RGB(0xef, 0x69, 0x18), RGB(0xef, 0x7d, 0x39) },
    [UI_TONE_DESERT]    = { RGB(0xb5, 0x9a, 0x73), RGB(0xc6, 0xa6, 0x84) },
    [UI_TONE_OLIVE]     = { RGB(0x6b, 0x82, 0x42), RGB(0x7b, 0x96, 0x4a) },
    [UI_TONE_GLACIER]   = { RGB(0x9c, 0xb6, 0xce), RGB(0xad, 0xc7, 0xd6) },
    [UI_TONE_DEEP_BLUE] = { RGB(0x21, 0x2c, 0x84), RGB(0x21, 0x34, 0x9c) },
    [UI_TONE_BURGUNDY]  = { RGB(0x73, 0x20, 0x31), RGB(0x8c, 0x28, 0x42) },
};
/* Now Playing's, by Cover Colours' Whole Screen: the hue of the playing
   track's cover at the bright colours' saturation and lightness, its
   surfaces tinted whatever Tinted Background says */
static struct ui_tone tone_cover = { 0, { 500, 450 }, { 0, 0 } };
/* and by its Fill: no tone of a hue but these colours (its numbers are not
   read) */
static const struct ui_tone tone_filled;
static struct ui_theme_fill tone_fill;

static const unsigned char tone_roles[] = {
    UI_COLOUR_GROUND, UI_COLOUR_GROUP_BAR, UI_COLOUR_GROUP_RULE,
    UI_COLOUR_INITIAL_BOX,
    UI_COLOUR_SCROLLBAR_EDGE, UI_COLOUR_SEARCH_FIELD, UI_COLOUR_SEARCH_RULE,
    UI_COLOUR_SELECTOR_START, UI_COLOUR_SELECTOR_END, UI_COLOUR_HINT_BAND,
    UI_COLOUR_COVER_TILE,
};
/* and the marks that take the hue with them, at their own lightness */
static const unsigned char tone_marks[] = {
    UI_COLOUR_NOTE_TOP, UI_COLOUR_NOTE_FOOT,
};

/* which surface a colour is: one no row has is the surface nearest it */
static int tone_surface_of(unsigned colour, bool dark)
{
    int best = 0, least = 3 * 256;
    for (unsigned i = 0; i < ARRAYLEN(tone_surfaces); i++)
    {
        const unsigned plain = tone_surfaces[i].plain[dark];
        const int red = RGB_UNPACK_RED(colour) - RGB_UNPACK_RED(plain),
                  green = RGB_UNPACK_GREEN(colour) - RGB_UNPACK_GREEN(plain),
                  blue = RGB_UNPACK_BLUE(colour) - RGB_UNPACK_BLUE(plain);
        const int away = abs(red) + abs(green) + abs(blue);
        if (away < least)
        {
            least = away;
            best = i;
        }
    }
    return best;
}

static int tone_saturation(const struct ui_tone *in, bool dark)
{
    const int s = in->saturation[dark] * tone_depth[dark]
                  / (dark ? TONE_BRIGHT_DARK : TONE_BRIGHT_LIGHT);
    return MIN(s, 1000);
}

/* a surface's colour in a tone, an entry of tone_surfaces; neutral, in the
   greys but for the selected row */
static unsigned tone_of(const struct ui_tone *in, int surface, bool neutral,
                        bool dark)
{
    if (in == &tone_filled)
        return surface == TONE_GROUND || surface == TONE_PANE ? tone_fill.ground
                                                              : tone_fill.track;
    if (surface == TONE_SELECTION)
        return cover_palette_under_white(in->hue,
                                         MIN(in->saturation[dark] * 2, TONE_ROW_SATURATION),
                                         tone_row_lightness[dark]);
    if (neutral)
        return tone_neutral[dark][surface];
    const int saturation = tone_saturation(in, dark);
    const unsigned *const plain = ui_theme_look(dark)->colour;
    int lightness = tone_surfaces[surface].lightness[dark] + in->shift[dark];

    if (surface == TONE_GROUND)
    {
        /* at least half its step from the pane, which the grey may have
           held nearer than the table has it */
        const int step = (tone_surfaces[TONE_GROUND].lightness[dark]
                          - tone_surfaces[TONE_PANE].lightness[dark]) / 2;
        int pane;
        cover_palette_surface(in->hue, saturation,
                              tone_surfaces[TONE_PANE].lightness[dark]
                              + in->shift[dark], dark, plain[UI_COLOUR_VALUE],
                              &pane);
        lightness = dark ? MIN(lightness, pane + step) : MAX(lightness, pane + step);
    }
    /* the palest thing read on it: the small text's grey, which its tint
       is no paler than */
    return cover_palette_surface(in->hue, saturation, lightness, dark,
                                 plain[UI_COLOUR_VALUE], NULL);
}

static void tone_make(struct tone_made *made, const struct ui_tone *in,
                      bool neutral, bool dark)
{
    const struct ui_theme_look *const look = ui_theme_look(dark);
    unsigned *const colour = made->colour;
    made->in = in;
    for (unsigned i = 0; i < TONE_SURFACES; i++)
        made->surface[i] = tone_of(in, i, neutral, dark);
    memcpy(colour, look->colour, sizeof(made->colour));
    for (unsigned i = 0; i < ARRAYLEN(tone_roles); i++)
        colour[tone_roles[i]] =
            made->surface[tone_surface_of(look->colour[tone_roles[i]], dark)];
    if (in == &tone_filled)
    {
        colour[UI_COLOUR_NOTE_TOP] = tone_fill.note_top;
        colour[UI_COLOUR_NOTE_FOOT] = tone_fill.note_foot;
        colour[UI_COLOUR_RATING_UNSET] = tone_fill.outline;
        return;
    }
    for (unsigned i = 0; i < ARRAYLEN(tone_marks); i++)
        colour[tone_marks[i]] = cover_palette_toned(look->colour[tone_marks[i]],
                                                    in->hue, tone_saturation(in, dark));
    /* a star not set: an outline of a pixel, which has to show on the ground */
    colour[UI_COLOUR_RATING_UNSET] =
        cover_palette_outline(look->colour[UI_COLOUR_RATING_UNSET], in->hue,
                              tone_saturation(in, dark), dark,
                              colour[UI_COLOUR_GROUND]);
    colour[UI_COLOUR_GROUP_NAME] = neutral ? tone_neutral_small[dark]
        : cover_palette_text_tint(in->hue, MIN(in->saturation[dark] * 2, 1000),
                                  tone_name_lightness[dark], dark,
                                  colour[UI_COLOUR_GROUP_BAR]);
    {
        /* white on the selected row and on Quick Scroll's box, which is
           in the row's colour */
        static const unsigned char on_row[] = {
            UI_COLOUR_VALUE_SELECTED, UI_COLOUR_SELECTOR_TEXT, UI_COLOUR_INITIAL_TEXT,
        };
        static const unsigned char small[] = {
            UI_COLOUR_GROUP_TEXT, UI_COLOUR_VALUE, UI_COLOUR_SEARCH_SECOND,
            UI_COLOUR_LEAD, UI_COLOUR_BITRATE, UI_COLOUR_HINT_TEXT,
            /* and the marks before a name: a show's "2 new", the speaker;
               Now Playing's artist. The accent, in the colour when the
               rest is a neutral grey */
            UI_COLOUR_ACCENT,
        };
        static const unsigned char quiet[] = {
            UI_COLOUR_QUIET, UI_COLOUR_SEARCH_DIM, UI_COLOUR_SCROLLBAR_THUMB,
        };
        const unsigned tint =
            cover_palette_text_tint(in->hue, MIN(in->saturation[dark] * 2, 1000),
                                    tone_small_lightness[dark], dark,
                                    made->surface[TONE_TRACK]);
        for (unsigned i = 0; i < ARRAYLEN(on_row); i++)
            colour[on_row[i]] = LCD_WHITE;
        for (unsigned i = 0; i < ARRAYLEN(small); i++)
            colour[small[i]] = neutral && small[i] != UI_COLOUR_ACCENT
                               ? tone_neutral_small[dark] : tint;
        /* a chevron on a row not selected, a song's number, the
           scrollbar's thumb: the selected row's colour, which shows on the
           ground whatever the hue; a letter no name goes on with is
           nearly a grey, 2 to 1 on the ground: in the colour it read as a
           letter to choose. A grey with the rest */
        for (unsigned i = 0; i < ARRAYLEN(quiet); i++)
            colour[quiet[i]] = quiet[i] == UI_COLOUR_SEARCH_DIM
                ? cover_palette_outline(look->colour[quiet[i]], in->hue,
                                        neutral ? 0 : 120, dark,
                                        colour[UI_COLOUR_GROUND])
                : colour[UI_COLOUR_SELECTOR_START];
    }
}

/* the user's tones made for a look: the colour chosen, or Multicolor's
   one a section */
static void tone_make_user(bool dark)
{
    if (tone_choice == UI_TONE_MULTICOLOR)
        for (int i = 0; i < UI_SECTION_COUNT; i++)
            tone_make(&tone_user[i], &tone_sections[i], !tone_tinted, dark);
    else
        tone_make(&tone_user[0], &tone_set[tone_choice], !tone_tinted, dark);
}

/* and the one of the screen's section */
static const struct tone_made *tone_user_now(void)
{
    return &tone_user[tone_choice == UI_TONE_MULTICOLOR ? tone_section : 0];
}
#endif

/* Dieter's signal colours, light and dark, as its mockups have them: orange,
   red, yellow (a mustard on the light ground, where a brighter one read at
   2.2 to 1) and green */
static const unsigned signal_set[UI_SIGNAL_COUNT][2] = {
    [UI_SIGNAL_ORANGE] = { RGB(0xe7, 0x59, 0x21), RGB(0xef, 0x69, 0x29) },
    [UI_SIGNAL_RED]    = { RGB(0xd6, 0x28, 0x21), RGB(0xef, 0x45, 0x39) },
    [UI_SIGNAL_YELLOW] = { RGB(0xad, 0x82, 0x08), RGB(0xf7, 0xc3, 0x31) },
    [UI_SIGNAL_GREEN]  = { RGB(0x29, 0x9a, 0x42), RGB(0x4a, 0xc3, 0x63) },
};

static unsigned signal_of(int colour, bool dark)
{
    if (colour < 0 || colour >= UI_SIGNAL_COUNT)
        colour = UI_SIGNAL_DEFAULT;
    return signal_set[colour][dark ? 1 : 0];
}

unsigned ui_theme_signal(void)
{
    return signal_of(global_settings.dieter_colour, global_settings.dark_theme);
}

unsigned ui_theme_signal_swatch(int colour, int quarter)
{
    (void)quarter;
    return signal_of(colour, global_settings.dark_theme);
}

void ui_theme_signal_changed(void)
{
    if (global_settings.ui_theme != UI_THEME_DIETER)
        return;
    /* the status line whole and the lists' viewports anew, as a change of
       Classic's colour does: the skins choose their needles by it */
    skin_request_full_update(CUSTOM_STATUSBAR);
    skin_request_full_update(WPS);
    sb_skin_force_next_update();
    viewportmanager_theme_changed(THEME_STATUSBAR);
}

#ifdef HAVE_RW_SPLASH_PLAQUE
/* A message's plaque (splash.c) where the theme has none of its own, as
   Classic and Modern: rounded, dark in both looks, its text light, in
   place of the framed box in the list's colours */
static bool plaque_lent(void)
{
    return ui_theme_current()->metric[UI_METRIC_SPLASH_RADIUS] <= 0;
}
#endif

unsigned ui_colour(enum ui_colour role)
{
    if (role == UI_COLOUR_SIGNAL)
        return ui_theme_signal();
#ifdef HAVE_RW_SPLASH_PLAQUE
    if ((role == UI_COLOUR_SPLASH_FILL || role == UI_COLOUR_SPLASH_TEXT)
        && plaque_lent())
    {
        if (role == UI_COLOUR_SPLASH_TEXT)
            return RGB(0xf2, 0xf2, 0xf7);
        return global_settings.dark_theme ? RGB(0x3a, 0x3a, 0x3c)
                                          : RGB(0x2c, 0x2c, 0x2e);
    }
#endif
#ifdef HAVE_COVER_TONE
    if (tone)
        return tone_now->colour[role];
#endif
#ifdef HAVE_ACCENT
    if (accent && (role == UI_COLOUR_SELECTOR_START || role == UI_COLOUR_SELECTOR_END))
        return accent_selector[role - UI_COLOUR_SELECTOR_START];
#endif
    return ui_theme_look(global_settings.dark_theme)->colour[role];
}

const unsigned *ui_theme_scrollbar_thumb(void)
{
#ifdef HAVE_ACCENT
    if (accent)
        return accent_thumb;
#endif
    return ui_theme_current()->scrollbar_thumb;
}

const unsigned char (*ui_theme_scrollbar_track(void))[3]
{
#ifdef HAVE_ACCENT
    if (accent)
        return accent_track[global_settings.dark_theme ? 1 : 0];
#endif
    return ui_theme_look(global_settings.dark_theme)->scrollbar_track;
}

void ui_theme_set_accent(int colour)
{
#ifdef HAVE_ACCENT
    if (colour < 0 || colour >= UI_ACCENT_COUNT)
        colour = UI_ACCENT_DEFAULT;
    accent_choice = colour;
    if (!accent_taken || global_settings.ui_theme != UI_THEME_CLASSIC || !accent_update())
        return;
    accent_to_settings();
    /* the status line whole, and the lists' viewports anew, as a change of
       Neo's colour does */
    sb_skin_force_next_update();
    viewportmanager_theme_changed(THEME_STATUSBAR);
    night_mode_colours_changed();
#else
    (void)colour;
#endif
}

unsigned ui_theme_accent_swatch(int colour, int quarter)
{
#ifdef HAVE_ACCENT
    /* Multicolor's sections round it as Neo's: Music, Books, the system,
       Podcasts */
    static const signed char round[4] = {
        UI_SECTION_MUSIC, UI_SECTION_AUDIOBOOKS, UI_SECTION_SYSTEM,
        UI_SECTION_PODCASTS,
    };
    const struct ui_accent *const a = accent_of(colour, round[quarter & 3]);
    const unsigned *const plain = a ? accent_base
        : &ui_themes[UI_THEME_CLASSIC].look[0].colour[UI_COLOUR_SELECTOR_START];
    int mid[3];
    for (int k = 0; k < 3; k++)
        mid[k] = 0;
    for (int i = 0; i < 2; i++)
    {
        int rgb[3] = { RGB_UNPACK_RED(plain[i]), RGB_UNPACK_GREEN(plain[i]),
                       RGB_UNPACK_BLUE(plain[i]) };
        if (a)
            accent_rgb(a, rgb, false, false);
        for (int k = 0; k < 3; k++)
            mid[k] += rgb[k];
    }
    return LCD_RGBPACK(mid[0] / 2, mid[1] / 2, mid[2] / 2);
#else
    (void)colour;
    (void)quarter;
    return 0;
#endif
}

bool ui_theme_accent_shown(void)
{
#ifdef HAVE_ACCENT
    return accent != NULL;
#else
    return false;
#endif
}

unsigned ui_theme_settings_value(void)
{
#ifdef HAVE_LCD_COLOR
    if (global_settings.ui_theme == UI_THEME_CLASSIC)
        return ui_colour(global_settings.dark_theme ? UI_COLOUR_SELECTOR_START
                                                    : UI_COLOUR_SELECTOR_END);
    if (ui_metric(UI_METRIC_SELECTION_SIGNAL))
        return ui_colour(UI_COLOUR_SIGNAL);
    return ui_colour(UI_COLOUR_ACCENT);
#else
    return ui_colour(UI_COLOUR_VALUE);
#endif
}

unsigned ui_theme_accent(unsigned colour, bool status)
{
#ifdef HAVE_ACCENT
    if (!accent)
        return colour;
    const unsigned hash = (colour ^ (colour >> 6) ^ (colour >> 11)) % ACCENT_SEEN
                          + (status ? ACCENT_SEEN : 0);
    if (accent_seen[hash].from != colour
        || (colour == LCD_BLACK && accent_seen[hash].to != LCD_BLACK))
    {
        accent_seen[hash].from = colour;
        accent_seen[hash].to = accent_colour(accent, colour, false, status);
    }
    return accent_seen[hash].to;
#else
    (void)status;
    return colour;
#endif
}

unsigned ui_theme_surface(unsigned colour)
{
#ifdef HAVE_COVER_TONE
    if (tone)
        return tone_now->surface[tone_surface_of(colour, global_settings.dark_theme)];
#endif
    return colour;
}

unsigned ui_theme_status_surface(unsigned colour)
{
#ifdef HAVE_COVER_TONE
    /* under Fill a shade of the ground, its hairline the track's colour */
    if (tone == &tone_filled)
        return ui_theme_surface(colour) == tone_fill.ground ? tone_fill.status
                                                            : tone_fill.track;
#endif
    return ui_theme_surface(colour);
}

unsigned ui_theme_plain_ground(void)
{
    return ui_theme_current()->cover_tone
           ? ui_theme_look(global_settings.dark_theme)->colour[UI_COLOUR_GROUND]
           : (unsigned)global_settings.bg_color;
}

/* the ground and the selected row, which the lists read from the settings */
static void tone_to_settings(void)
{
    struct user_settings *const s = &global_settings;
    s->bg_color = ui_colour(UI_COLOUR_GROUND);
    s->lss_color = ui_colour(UI_COLOUR_SELECTOR_START);
    s->lse_color = ui_colour(UI_COLOUR_SELECTOR_END);
    /* white in a tone, on a row in the user's colour */
    s->lst_color = ui_colour(UI_COLOUR_SELECTOR_TEXT);
}

#ifdef HAVE_COVER_TONE
/* a tone's table in use, and the main screen's and the skins' grounds */
static void tone_use(const struct tone_made *made)
{
    tone = made->in;
    tone_now = made;
    tone_to_settings();
    screens[SCREEN_MAIN].set_background(global_settings.bg_color);
    skin_surfaces_changed();
}
#endif

unsigned ui_theme_skin_text(unsigned colour)
{
    /* the theme's colour where a skin's text is in it, as Pitch's mark in
       Now Playing: Classic's blue in Classic's colour, Dieter's orange in
       its signal colour */
#ifdef HAVE_ACCENT
    if (accent)
        colour = ui_theme_accent(colour, false);
#endif
    if (global_settings.ui_theme == UI_THEME_DIETER
        && colour == signal_of(UI_SIGNAL_DEFAULT, global_settings.dark_theme))
        return ui_theme_signal();
#ifdef HAVE_COVER_TONE
    if (tone && tone != &tone_filled)
    {
        const unsigned *const plain =
            ui_theme_look(global_settings.dark_theme)->colour;
        /* the ring of the disk's use and a bar's fill (draw_progressbar()),
           in the skins' second grey: the selected row's colour */
        if (colour == plain[UI_COLOUR_NOTE_TOP])
            return tone_now->colour[UI_COLOUR_SELECTOR_START];
        /* small text, in the skins' dense grey: the tint the lists' is */
        if (colour == plain[UI_COLOUR_VALUE])
            return tone_now->colour[UI_COLOUR_VALUE];
        /* Now Playing's artist: the accent, the colour's on a neutral
           ground too */
        if (colour == plain[UI_COLOUR_ACCENT])
            return tone_now->colour[UI_COLOUR_ACCENT];
    }
#endif
    return colour;
}

unsigned ui_theme_colour_swatch(int colour, int quarter)
{
#ifdef HAVE_COVER_TONE
    const bool dark = global_settings.dark_theme;
    if (colour < 0 || colour >= UI_TONE_COUNT)
        colour = UI_TONE_DEFAULT;
    if (colour == UI_TONE_MULTICOLOR)
    {
        /* its sections round it as on a colour wheel: Music's red, Books'
           orange, the system's blue, Podcasts' purple */
        static const unsigned char round[4] = {
            UI_SECTION_MUSIC, UI_SECTION_AUDIOBOOKS, UI_SECTION_SYSTEM,
            UI_SECTION_PODCASTS,
        };
        const struct ui_tone *const in = &tone_sections[round[quarter & 3]];
        return cover_palette_under_white(in->hue,
                                         MIN(in->saturation[dark] * 2, TONE_ROW_SATURATION),
                                         tone_row_lightness[dark]);
    }
    return tone_swatch[colour][dark];
#else
    (void)colour;
    (void)quarter;
    return 0;
#endif
}

void ui_theme_set_colour(int colour, bool tinted)
{
#ifdef HAVE_COVER_TONE
    if (colour < 0 || colour >= UI_TONE_COUNT)
        colour = UI_TONE_DEFAULT;
    const bool same = colour == tone_choice && tinted == tone_tinted;
    tone_choice = colour;
    tone_tinted = tinted;
    if (!tone || same)
        return;
    tone_make_user(global_settings.dark_theme);
    /* (a cover's tone goes as Now Playing is left, to the user's made here) */
    if (tone == &tone_cover || tone == &tone_filled)
        return;
    tone_use(tone_user_now());
    /* the status line and the pane whole, and the lists' viewports anew.
       The status-bar skin is asked for all of itself: at the first level of
       screens the theme's toggle clears round the list and asks only for
       what has changed */
    skin_request_full_update(CUSTOM_STATUSBAR);
    sb_skin_force_next_update();
    viewportmanager_theme_changed(THEME_STATUSBAR);
    night_mode_colours_changed();
#else
    (void)colour;
    (void)tinted;
#endif
}

bool ui_theme_set_section(int section, bool status_line)
{
    if (section < 0 || section >= UI_SECTION_COUNT)
        return false;
    tone_section = section;
#ifdef HAVE_ACCENT
    if (global_settings.ui_theme == UI_THEME_CLASSIC)
    {
        if (accent_choice != UI_ACCENT_MULTICOLOR || !accent_update())
            return false;
        accent_to_settings();
        send_event(GUI_EVENT_THEME_CHANGED, NULL);
        return true;
    }
#endif
#ifdef HAVE_COVER_TONE
    if (!ui_theme_multicolor() || tone == &tone_cover || tone == &tone_filled
        || tone_now == &tone_user[section])
        return false;
    const struct tone_made *const was = tone_now;
    tone_use(&tone_user[section]);
    skin_request_full_update(CUSTOM_STATUSBAR);
    /* Tinted grounds: the status line's own too, round the lists, which a
       list drawn anew doesn't clear. Neutral ones are the same in every
       section, the selected row's colour drawn with the rows */
    bool grounds = false;
    for (unsigned i = 0; i < TONE_SURFACES; i++)
        grounds |= i != TONE_SELECTION && was->surface[i] != tone_now->surface[i];
    if (status_line && grounds)
        viewportmanager_theme_changed(THEME_STATUSBAR);
    else
        send_event(GUI_EVENT_THEME_CHANGED, NULL);
    return true;
#else
    (void)status_line;
    return false;
#endif
}

bool ui_theme_multicolor(void)
{
#ifdef HAVE_ACCENT
    if (global_settings.ui_theme == UI_THEME_CLASSIC)
        return accent_choice == UI_ACCENT_MULTICOLOR;
#endif
#ifdef HAVE_COVER_TONE
    return tone && tone_choice == UI_TONE_MULTICOLOR;
#else
    return false;
#endif
}

bool ui_theme_cover_tone(int hue)
{
#ifdef HAVE_COVER_TONE
    if (!tone)
        return false;
    if (hue < 0)
    {
        if (tone != &tone_cover && tone != &tone_filled)
            return false;
        tone_use(tone_user_now());
        /* the lists' status line has the same glyphs in the same places
           and wouldn't draw them again on the new ground */
        skin_request_full_update(CUSTOM_STATUSBAR);
        return true;
    }
    if (tone == &tone_cover && tone_cover.hue == hue)
        return false;
    unsigned old[UI_COLOUR_COUNT];
    const bool was_cover = tone == &tone_cover;
    memcpy(old, tone_now->colour, sizeof(old));
    tone_cover.hue = hue;
    tone_make(&tone_np, &tone_cover, false, global_settings.dark_theme);
    tone_use(&tone_np);
    /* two hues may come to the same colours of the screen's 16 bits */
    return !was_cover || memcmp(old, tone_np.colour, sizeof(old));
#else
    (void)hue;
    return false;
#endif
}

bool ui_theme_cover_fill(const struct ui_theme_fill *fill)
{
#ifdef HAVE_COVER_TONE
    if (!tone)
        return false;
    if (tone == &tone_filled && !memcmp(fill, &tone_fill, sizeof(tone_fill)))
        return false;
    tone_fill = *fill;
    tone_make(&tone_np, &tone_filled, false, global_settings.dark_theme);
    tone_use(&tone_np);
    return true;
#else
    (void)fill;
    return false;
#endif
}

int ui_metric(enum ui_metric metric)
{
    if (metric == UI_METRIC_INITIAL_OPACITY)
        return ui_theme_look(global_settings.dark_theme)->initial_opacity;
#ifdef HAVE_RW_SPLASH_PLAQUE
    if (plaque_lent())
    {
        switch (metric)
        {
            case UI_METRIC_SPLASH_RADIUS: return 8;
            case UI_METRIC_SPLASH_PAD_X:  return 12;
            case UI_METRIC_SPLASH_PAD_Y:  return 6;
            default: break;
        }
    }
#endif
    return ui_theme_current()->metric[metric];
}

const char *ui_font_file(enum ui_font role)
{
    return ui_theme_current()->font[role];
}

int ui_theme_cover_colours(int mode)
{
    const struct ui_theme *const theme = ui_theme_current();
    return theme->cover_colours || theme->cover_tone ? mode : 0;
}

bool ui_theme_owns(const void *variable)
{
    const struct user_settings *const s = &global_settings;
    return variable == s->wps_file || variable == s->sbs_file
#if CONFIG_TUNER
        || variable == s->fms_file
#endif
        || variable == s->font_file || variable == s->backdrop_file
        || variable == &s->fg_color || variable == &s->bg_color
        || variable == &s->lss_color || variable == &s->lse_color
        || variable == &s->lst_color || variable == &s->list_selector_bevel
        || variable == &s->list_text_padding;
}

void ui_theme_to_settings(bool dark)
{
    struct user_settings *const s = &global_settings;
    const struct ui_theme *const theme = ui_theme_current();
    const struct ui_theme_look *const look = &theme->look[dark];

    strmemccpy(s->wps_file, look->skin, sizeof(s->wps_file));
    strmemccpy(s->sbs_file, look->skin, sizeof(s->sbs_file));
#if CONFIG_TUNER
    /* the radio with Apple's Radio Remote, on either screen */
    strmemccpy(s->fms_file, look->skin, sizeof(s->fms_file));
#endif
    strmemccpy(s->backdrop_file, look->backdrop, sizeof(s->backdrop_file));
    strmemccpy(s->font_file, theme->list_font, sizeof(s->font_file));
    s->fg_color = look->colour[UI_COLOUR_TEXT];
    s->bg_color = look->colour[UI_COLOUR_GROUND];
    s->lss_color = look->colour[UI_COLOUR_SELECTOR_START];
    s->lse_color = look->colour[UI_COLOUR_SELECTOR_END];
    s->lst_color = look->colour[UI_COLOUR_SELECTOR_TEXT];
    s->list_selector_bevel = theme->selector_bevel;
    s->list_text_padding = theme->metric[UI_METRIC_TEXT_INSET];
#ifdef HAVE_ACCENT
    /* Classic in its user's colour, if not its own */
    accent_taken = true;
    accent_update();
    if (accent)
    {
        s->lss_color = accent_selector[0];
        s->lse_color = accent_selector[1];
    }
#endif
#ifdef HAVE_COVER_TONE
    /* a theme with a tone is never without it: made here for this look,
       before the skins are read, so that they come up in it */
    tone = NULL;
    tone_now = NULL;
    if (theme->cover_tone)
    {
        tone_make_user(dark);
        tone_now = tone_user_now();
        tone = tone_now->in;
        s->bg_color = tone_now->colour[UI_COLOUR_GROUND];
        s->lss_color = tone_now->colour[UI_COLOUR_SELECTOR_START];
        s->lse_color = tone_now->colour[UI_COLOUR_SELECTOR_END];
        s->lst_color = tone_now->colour[UI_COLOUR_SELECTOR_TEXT];
    }
#endif
}

bool ui_theme_status_own(void)
{
    const struct user_settings *const s = &global_settings;
    const struct ui_theme *const theme = ui_theme_current();
    for (int dark = 0; dark < 2; dark++)
    {
        const struct ui_theme_look *const look = &theme->look[dark];
        if (!strcmp(s->sbs_file, look->skin)
            && !strcmp(s->backdrop_file, look->backdrop))
            return true;
    }
    return false;
}

bool ui_theme_in_settings(void)
{
    const struct user_settings *const s = &global_settings;
    const struct ui_theme *const theme = ui_theme_current();
    for (int dark = 0; dark < 2; dark++)
    {
        const char *const skin = theme->look[dark].skin;
        if (!strcmp(s->wps_file, skin) && !strcmp(s->sbs_file, skin))
            return !strcmp(s->font_file, theme->list_font);
    }
    return false;
}
