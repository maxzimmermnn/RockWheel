/***************************************************************************
 *             __________               __   ___.
 *   Open      \______   \ ____   ____ |  | _\_ |__   _______  ___
 *   Source     |       _//  _ \_/ ___\|  |/ /| __ \ /  _ \  \/  /
 *   Jukebox    |    |   (  <_> )  \___|    < | \_\ (  <_> > <  <
 *   Firmware   |____|_  /\____/ \___  >__|_ \|___  /\____/__/\_ \
 *                     \/            \/     \/    \/            \/
 *
 * Copyright (C) 2006 Sebastian Henriksen, Hardeep Sidhu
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

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include "string-extra.h"
#include "action.h"
#include "dir.h"
#include "file.h"
#include "filetree.h"
#include "kernel.h"
#include "keyboard.h"
#include "lang.h"
#include "list.h"
#include "misc.h"
#include "pathfuncs.h"
#include "onplay.h"
#include "playlist.h"
#include "settings.h"
#include "rbpaths.h"
#include "splash.h"
#include "tree.h"
#include "yesno.h"
#include "filetypes.h"
#include "debug.h"
#include "playlist_catalog.h"
#include "talk.h"
#include "playlist_viewer.h"
#include "bookmark.h"
#include "root_menu.h"
#include "general.h"
#include "on_the_go.h"
#include "transition.h"
#ifdef HAVE_TAGCACHE
#include "library_playlists.h"
#include "ipod_playlists.h"
#endif

/* Use for recursive directory search */
struct add_track_context {
    int fd;
    int count;
};

enum catbrowse_status_flags{
    CATBROWSE_NOTHING = 0,
    CATBROWSE_CATVIEW,
    CATBROWSE_PLAYLIST
};

/* keep track of most recently used playlist */
static char most_recent_playlist[MAX_PATH];
/* we need playlist_dir_length for easy removal of playlist dir prefix */
static size_t playlist_dir_length;
/* keep track of what browser(s) are current to prevent reentry */
static int browser_status = CATBROWSE_NOTHING;
/* the catalogue, viewed, was left by Menu held in it or in what it opened */
static bool left_for_root;

bool catalog_left_for_root(void)
{
    return left_for_root;
}

static size_t get_directory(char* dirbuf, size_t dirbuf_sz)
{
    const char *pl_dir = PLAYLIST_CATALOG_DEFAULT_DIR;

    /* directory config is of the format: "dir: /path/to/dir" */
    if (global_settings.playlist_catalog_dir[0] != '\0')
    {
        pl_dir = global_settings.playlist_catalog_dir;
    }

    return path_append(dirbuf, pl_dir, PA_SEP_SOFT, dirbuf_sz);
}

/* Retrieve playlist directory from config file and verify it exists
 * attempts to create directory
 * catalog dir is returned in dirbuf */
static int initialize_catalog_buf(char* dirbuf, size_t dirbuf_sz)
{
    playlist_dir_length = get_directory(dirbuf, dirbuf_sz);
    if (playlist_dir_length >= dirbuf_sz)
    {
        return -2;
    }

    if (!dir_exists(dirbuf))
    {
        if (mkdir(dirbuf) < 0) {
            if (global_settings.talk_menu) {
                talk_id(LANG_CATALOG_NO_DIRECTORY, true);
                talk_dir_or_spell(dirbuf, NULL, true);
                talk_force_enqueue_next();
            }
            /* (voiced above) */
            splashf(HZ*2, str(LANG_CATALOG_NO_DIRECTORY), dirbuf);
            return -1;
        }
        else {
            memset(most_recent_playlist, 0, sizeof(most_recent_playlist));
        }
    }

    return 0;
}

/* Retrieve playlist directory from config file and verify it exists
 * attempts to create directory
 * Don't inline as we want the stack to be freed ASAP */
static NO_INLINE int initialize_catalog(void)
{
    char playlist_dir[MAX_PATH];

    return initialize_catalog_buf(playlist_dir, sizeof(playlist_dir));
}

void catalog_set_directory(const char* directory)
{
    if (directory == NULL)
    {
        global_settings.playlist_catalog_dir[0] = '\0';
    }
    else
    {
        path_append(global_settings.playlist_catalog_dir, directory,
                    PA_SEP_SOFT, sizeof(global_settings.playlist_catalog_dir));
    }
    initialize_catalog();
}

void catalog_get_directory(char* dirbuf, size_t dirbuf_sz)
{
    if (initialize_catalog_buf(dirbuf, dirbuf_sz) < 0)
    {
        dirbuf[0] = '\0';
        return;
    }
}

bool catalog_directory_name(char *dirbuf, size_t dirbuf_sz)
{
    return get_directory(dirbuf, dirbuf_sz) < dirbuf_sz && dir_exists(dirbuf);
}

/* A path as the browser gives it, as the catalogue's folder is, which the
   playlist's place in it is counted from, and as the import names its
   playlists: without the drive it names first on an iPod, nor a separator
   doubled, as it gives one back in a folder ("/Playlists//Sub") */
static void tidy_path(char *path)
{
#ifdef HAVE_MULTIVOLUME
    const char *rest;
    path_strip_volume(path, &rest, false);
    if (rest != path && *rest == PATH_SEPCH)
        memmove(path, rest, strlen(rest) + 1);
#endif
    char *to = path;
    for (const char *from = path; *from; from++)
    {
        if (*from == PATH_SEPCH && to > path && to[-1] == PATH_SEPCH)
            continue;
        *to++ = *from;
    }
    *to = '\0';
}

void catalog_select_playlist(const char *path)
{
    strmemccpy(most_recent_playlist, path, sizeof(most_recent_playlist));
}

void catalog_playlist_moved(const char *from, const char *to)
{
    /* one buffer: on the main thread's stack, under a move's other work, from
       Updating Library and from Rename and Move to Folder */
    char buf[MAX_PATH];
    strmemccpy(buf, from, sizeof(buf));
    tidy_path(buf);
    const size_t len = strlen(buf);
    if (!len || strncasecmp(most_recent_playlist, buf, len)
        || (most_recent_playlist[len] && most_recent_playlist[len] != PATH_SEPCH))
        return;
    strmemccpy(buf, to, sizeof(buf));
    tidy_path(buf);
    if (strlcat(buf, most_recent_playlist + len, sizeof(buf)) < sizeof(buf))
        strmemccpy(most_recent_playlist, buf, sizeof(most_recent_playlist));
}

/* a playlist's screen: from the database, as Songs is, the import's and the
   iPod's own alike; as Rockbox has it without the database. Opened again as
   it was left, back at the song playing if the music is from it */
static int view_playlist_as(char *file, int *selection, bool back)
{
#ifdef HAVE_TAGCACHE
#ifdef HAVE_RW_PLAYLIST_FILE_VIEW
    if (lp_viewable(file))
    {
        const int ret = back ? lp_view_back(file, selection)
                             : lp_view(file, selection);
        if (ret != LP_VIEW_FILE)
            return ret;
    }
#else
    if (lp_viewable(file))
        return back ? lp_view_back(file, selection) : lp_view(file, selection);
#endif
#else
    (void)back;
#endif
    return playlist_viewer_ex(file, selection);
}

static int view_playlist(char *file, int *selection)
{
    return view_playlist_as(file, selection, false);
}

/* A playlist picked by Play, as Playlists shows the catalogue: its songs
   from the first, as Select on that one in its screen, which doesn't open,
   or with Shuffle on from any, as on a stock iPod. 1 if the music plays, 0
   if it doesn't, -1 for one picked by Select, or without the database in
   memory, to show */
static int play_picked(const char *file)
{
#ifdef HAVE_TAGCACHE
    if (tree_picked_to_play() && lp_viewable(file))
    {
        transition_begin(TRANSITION_FORWARD);
        if (lp_play_file(file))
            return 1;
        transition_cancel();
        return 0;
    }
#endif
    (void)file;
    return -1;
}

/* Display all playlists in catalog.  Selected "playlist" is returned.
 * If status is CATBROWSE_CATVIEW then we're not adding anything into playlist */
static int display_playlists(char* playlist, enum catbrowse_status_flags status)
{
    static bool reopen_last_playlist = false;
    /* where its screen was left, -1 for none: it opens at its first song
       then. lp_view()'s is the song's place among its songs, below its
       header's rows; playlist_viewer_ex()'s its row */
    static int most_recent_selection = -1;
    int result = -1;
    char selected_playlist[MAX_PATH];
    selected_playlist[0] = '\0';

    browser_status |= status;
    bool view = (status == CATBROWSE_CATVIEW);
    bool to_root = false;

    struct browse_context browse = {
        .dirfilter = SHOW_M3U,
        .flags = BROWSE_SELECTONLY | (view ? BROWSE_ON_THE_GO : BROWSE_NO_CONTEXT_MENU),
#ifdef HAVE_TAGCACHE
        .callback_show_item = view ? tree_catalog_show_item : NULL,
#endif
        .title = str(LANG_PLAYLISTS),
        .icon = Icon_Playlist,
        .root = selected_playlist,
        .selected = &most_recent_playlist[playlist_dir_length + 1],
        .buf = selected_playlist,
        .bufsize = sizeof(selected_playlist),
    };

restart:
    /* set / restore the root directory for the browser */
    catalog_get_directory(selected_playlist, sizeof(selected_playlist));
    browse.flags &= ~BROWSE_SELECTED;

    if (view && reopen_last_playlist)
    {
        switch (view_playlist_as(most_recent_playlist, &most_recent_selection,
                                 true))
        {
            case PLAYLIST_VIEWER_OK:
            {
                result = 0;
                break;
            }
            case PLAYLIST_VIEWER_CANCEL:
            {
                reopen_last_playlist = false;
                goto restart;
            }
            case PLAYLIST_VIEWER_MAINMENU:
                to_root = true;
                break;
            case PLAYLIST_VIEWER_USB:
            default:
                break;
        }
    }
    else /* browse playlist dir */
    {
        int browse_ret = rockbox_browse(&browse);
        if (browse_ret == GO_TO_WPS
            || (view && browse_ret == GO_TO_PREVIOUS_MUSIC))
            result = 0;
        /* by Menu held in the list or in a playlist's menu, not by USB in
           New Playlist's, New Folder's or a folder's own screens */
        to_root = browse_ret == GO_TO_ROOT
                  && action_last_action() == ACTION_STD_MENU;
    }

    if (browse.flags & BROWSE_SELECTED)
        tidy_path(selected_playlist);

    /* On-The-Go, viewed: none of the catalogue's playlists, which stays the one
       it opens at, and no bookmark */
    if (view && (browse.flags & BROWSE_SELECTED)
        && !strcmp(selected_playlist, OTG_FILE))
    {
        const int played = play_picked(selected_playlist);
        if (played > 0)
            result = 0;
        else if (played == 0)
            goto restart;
        /* a path of its own: the viewer cuts it apart for a while */
        else switch (view_playlist(selected_playlist, NULL))
        {
            case PLAYLIST_VIEWER_OK:
                result = 0;
                break;
            case PLAYLIST_VIEWER_CANCEL:
                goto restart;
            case PLAYLIST_VIEWER_MAINMENU:
                to_root = true;
                break;
            default:
                break;
        }
    }
    else if (browse.flags & BROWSE_SELECTED) /* User picked a playlist */
    {
        if (strcmp(most_recent_playlist, selected_playlist)) /* isn't most recent one */
        {
            path_append(most_recent_playlist, selected_playlist,
                        PA_SEP_SOFT, sizeof(most_recent_playlist));
            most_recent_selection = -1;
            reopen_last_playlist = false;
        }

        if (view) /* display playlist contents or resume bookmark */
        {
            const int played = play_picked(selected_playlist);
            int res = played < 0 ? bookmark_autoload(selected_playlist)
                                 : BOOKMARK_DONT_RESUME;
            if (played > 0 || res == BOOKMARK_DO_RESUME)
               result = 0;
            else if (played == 0 || res == BOOKMARK_CANCEL)
                goto restart;
            else
            {
                switch (view_playlist(selected_playlist, &most_recent_selection)) {
                    case PLAYLIST_VIEWER_OK:
                    {
                        reopen_last_playlist = true;
                        result = 0;
                        break;
                    }
                    case PLAYLIST_VIEWER_CANCEL:
                    {
                        goto restart;
                    }
                    case PLAYLIST_VIEWER_MAINMENU:
                        to_root = true;
                        reopen_last_playlist = true;
                        break;
                    case PLAYLIST_VIEWER_USB:
                    default:
                        reopen_last_playlist = true;
                        break;
                }
            }
        }
        else /* we're just adding something to a playlist */
        {
            result = 0;
            strmemccpy(playlist, selected_playlist, MAX_PATH);
        }
    }
    if (view)
        left_for_root = to_root;
    browser_status &= ~status;
    return result;
}

/* display number of tracks inserted into playlists.  Used for directory
   insert */
static void display_insert_count(int count)
{
    static long talked_tick = 0;
    if(global_settings.talk_menu && count &&
        (talked_tick == 0 || TIME_AFTER(current_tick, talked_tick+5*HZ)))
    {
        talked_tick = current_tick;
        talk_number(count, false);
        talk_id(LANG_PLAYLIST_INSERT_COUNT, true);
    }
    /* (voiced above) */
    splashf(0, str(LANG_PLAYLIST_INSERT_COUNT), count, str(LANG_OFF_ABORT));
}

/* Add specified track into playlist.  Callback from directory insert */
static int add_track_to_playlist(char* filename, void* context)
{
    struct add_track_context* c = (struct add_track_context*) context;

    if (fdprintf(c->fd, "%s\n", filename) <= 0)
        return -1;

    (c->count)++;

    if (((c->count)%PLAYLIST_DISPLAY_COUNT) == 0)
        display_insert_count(c->count);

    return 0;
}

/* Add "sel" file into specified "playlist".  How to insert depends on type
   of file */
int catalog_insert_into(const char* playlist, bool new_playlist,
                        const char* sel, int sel_attr)
{
    int fd;
    int result = -1;

    if (new_playlist)
        fd = open_utf8(playlist, O_CREAT|O_WRONLY|O_TRUNC);
    else
        fd = open(playlist, O_CREAT|O_WRONLY|O_APPEND, 0666);

    if(fd < 0)
    {
        splash(HZ*2, ID2P(LANG_FAILED));
        return result;
    }
    /* In case we're in the playlist directory */
    reload_directory();

    if ((sel_attr & FILE_ATTR_MASK) == FILE_ATTR_AUDIO)
    {
        /* append the selected file */
        if (fdprintf(fd, "%s\n", sel) > 0)
            result = 0;
    }
    else if ((sel_attr & FILE_ATTR_MASK) == FILE_ATTR_M3U)
    {
        /* append playlist */
        int f, fs, i;
        char buf[1024];

        /* not into itself, the drive named in one path or not */
        char same[MAX_PATH];
        strmemccpy(same, sel, sizeof(same));
        tidy_path(same);
        if(strcasecmp(playlist, same) == 0)
            goto exit;

#ifdef HAVE_TAGCACHE
        /* a smart one as its screen has it */
        lp_sync(sel);
#endif
        f = open_utf8(sel, O_RDONLY);
        if (f < 0)
            goto exit;

        i = lseek(f, 0, SEEK_CUR);
        fs = ffilesize(f);
        while (i < fs)
        {
            int n;

            n = read(f, buf, sizeof(buf));
            if (n < 0)
                break;

            if (write(fd, buf, n) < 0)
                break;

            i += n;
        }

        if (i >= fs)
            result = 0;

        close(f);
    }
    else if (sel_attr & ATTR_DIRECTORY)
    {
        /* search directory for tracks and append to playlist */
        bool recurse;
        const char *lines[] = {
            ID2P(LANG_RECURSE_DIRECTORY_QUESTION), sel};
        const struct text_message message={lines, 2};
        struct add_track_context context;


        if (sel[1] == '\0' && sel[0] == PATH_ROOTCHR)
            recurse = true;
        else if (global_settings.recursive_dir_insert != RECURSE_ASK)
            recurse = (bool)global_settings.recursive_dir_insert;
        else
        {
            /* Ask if user wants to recurse directory */
            recurse = (gui_syncyesno_run(&message, NULL, NULL)==YESNO_YES);
        }

        context.fd = fd;
        context.count = 0;

        display_insert_count(0);

        result = playlist_directory_tracksearch(sel, recurse,
            add_track_to_playlist, &context);

        display_insert_count(context.count);
    }

exit:
    close(fd);
    return result;
}

bool catalog_view_playlists(void)
{
    left_for_root = false;
    if ((browser_status & CATBROWSE_CATVIEW) == CATBROWSE_CATVIEW)
        return false;

    if (initialize_catalog() < 0)
        return false;

    return (display_playlists(NULL, CATBROWSE_CATVIEW) >= 0);
}

static void apply_playlist_extension(char* buf, size_t buf_size)
{
    size_t len = strlen(buf);
    if(len > 4 && !strcasecmp(&buf[len-4], ".m3u"))
        strlcat(buf, "8", buf_size);
    else if(len <= 5 || strcasecmp(&buf[len-5], ".m3u8"))
        strlcat(buf, ".m3u8", buf_size);
}

static int remove_extension(char* path)
{
    char *dot = strrchr(path, '.');
    if (dot)
       *dot = '\0';

    return 0;
}


bool catalog_pick_new_playlist_name(char *pl_name, size_t buf_size,
                                    const char* curr_pl_name)
{
    char bmark_file[MAX_PATH + 7], *p;
    bool do_save = false;
#ifdef HAVE_TAGCACHE
    /* offered where it will go: in Unsynced (ip_own_place()) */
    ip_own_place(pl_name, buf_size);
#endif
    while (!do_save && !remove_extension(pl_name) &&
           !kbd_input(pl_name, buf_size - 7, NULL))
    {
        if (*pl_name == PATH_SEPCH) /* Require absolute filenames */
        {
            p = strrchr(pl_name, PATH_SEPCH);
            do_save = *(p + 1);   /* Disallow empty filename */

            /* prevent illegal characters */
            fix_path_part(p, 1, strlen(p + 1));
        }
        apply_playlist_extension(pl_name, buf_size);
#ifdef HAVE_TAGCACHE
        /* and saved there, whatever folder was typed */
        if (do_save)
            ip_own_place(pl_name, buf_size);
#endif
        /* Create dir if necessary */
        p = strrchr(pl_name, PATH_SEPCH);
        if (do_save && p != (char *) pl_name)
        {
            *p = '\0';
            do_save = dir_exists(pl_name) || mkdir(pl_name) == 0;
            if (!do_save)
                splashf(HZ*2, ID2P(LANG_CATALOG_NO_DIRECTORY), pl_name);
            *p = PATH_SEPCH;
        }

        /* warn before overwriting existing (different) playlist */
        if (do_save && (!curr_pl_name || strcmp(curr_pl_name, pl_name)))
        {
            if (file_exists(pl_name))
                do_save = yesno_pop(ID2P(LANG_REALLY_OVERWRITE));

            if (do_save) /* delete bookmark file unrelated to new playlist */
            {
                snprintf(bmark_file, sizeof(bmark_file), "%s.bmark", pl_name);
                if (file_exists(bmark_file))
                    remove(bmark_file);
            }
        }
    }
    return do_save;
}

static int (*ctx_add_to_playlist)(const char* playlist, bool new_playlist);
bool catalog_add_to_a_playlist(const char* sel, int sel_attr,
                               bool new_playlist, char *m3u8name,
                               void (*add_to_pl_cb))
{
    int result;
    char playlist[MAX_PATH + 7]; /* room for /.m3u8\0*/
    size_t basename_start;
    if ((browser_status & CATBROWSE_PLAYLIST) == CATBROWSE_PLAYLIST)
        return false;

    if (initialize_catalog_buf(playlist, sizeof(playlist)) < 0)
        return false;

    if (new_playlist)
    {
        if (m3u8name == NULL)
        {
            const char *name;
            /* If sel is empty, root, or playlist directory  we use 'all' */
            if (!sel || !strcmp(sel, "/") || !strcmp(sel, playlist))
            {
                sel = "/";
                name = "/all";
            }
            else /*If sel is a folder, we prefill the text field with its name*/
                name = strrchr(sel, '/');

            if (name == NULL || ((sel_attr & ATTR_DIRECTORY) != ATTR_DIRECTORY))
                create_numbered_filename(playlist, playlist, PLAYLIST_UNTITLED_PREFIX,
                                         ".m3u8", 1 IF_CNFN_NUM_(, NULL));
            else
            {
                basename_start = strlen(playlist) + 1;
                strlcat(playlist, name, sizeof(playlist));
                fix_path_part(playlist, basename_start,
                              sizeof(playlist) - 1 - basename_start) ;
                apply_playlist_extension(playlist, sizeof(playlist));
            }
        }
        else
            strmemccpy(playlist, m3u8name, sizeof(playlist));

        if (!catalog_pick_new_playlist_name(playlist, sizeof(playlist), NULL))
            return false;
    }
    else
    {
        if (display_playlists(playlist, CATBROWSE_PLAYLIST) < 0)
            return false;
    }

    if (add_to_pl_cb != NULL)
    {
        ctx_add_to_playlist = add_to_pl_cb;
        result = ctx_add_to_playlist(playlist, new_playlist);
    }
    else
        result = catalog_insert_into(playlist, new_playlist, sel, sel_attr);

    return (result == 0);
}
