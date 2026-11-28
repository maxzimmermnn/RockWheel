/***************************************************************************
 *             __________               __   ___.
 *   Open      \______   \ ____   ____ |  | _\_ |__   _______  ___
 *   Source     |       _//  _ \_/ ___\|  |/ /| __ \ /  _ \  \/  /
 *   Jukebox    |    |   (  <_> )  \___|    < | \_\ (  <_> > <  <
 *   Firmware   |____|_  /\____/ \___  >__|_ \|___  /\____/__/\_ \
 *                     \/            \/     \/    \/            \/
 *
 * Copyright (C) 2002 by wavey@wavey.org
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

/*
    Dynamic playlist design (based on design originally proposed by ricII)

    There are two files associated with a dynamic playlist:
    1. Playlist file : This file contains the initial songs in the playlist.
                       The file is created by the user and stored on the hard
                       drive.  NOTE: If we are playing the contents of a
                       directory, there will be no playlist file.
    2. Control file :  This file is automatically created when a playlist is
                       started and contains all the commands done to it.

    The first non-comment line in a control file must begin with
    "P:VERSION:DIR:FILE" where VERSION is the playlist control file version
    DIR is the directory where the playlist is located and FILE is the
    playlist filename (without the directory part).

    When there is an on-disk playlist file, both DIR and FILE are nonempty.
    Dynamically generated playlists (whether by the file browser, database,
    or another means) have an empty FILE. For dirplay, DIR will be nonempty.

    Control file commands:
        a. Add track (A:<position>:<last position>:<path to track>)
            - Insert a track at the specified position in the current
              playlist.  Last position is used to specify where last insertion
              occurred.
        b. Queue track (Q:<position>:<last position>:<path to track>)
            - Queue a track at the specified position in the current
              playlist.  Queued tracks differ from added tracks in that they
              are deleted from the playlist as soon as they are played and
              they are not saved to disk as part of the playlist.
        c. Delete track (D:<position>)
            - Delete track from specified position in the current playlist.
        d. Shuffle playlist (S:<seed>:<index>)
            - Shuffle entire playlist with specified seed.  The index
              identifies the first index in the newly shuffled playlist
              (needed for repeat mode).
        e. Unshuffle playlist (U:<index>)
            - Unshuffle entire playlist.  The index identifies the first index
              in the newly unshuffled playlist.
        f. Reset last insert position (R)
            - Needed so that insertions work properly after resume

  Resume:
      The only resume info that needs to be saved is the current index in the
      playlist and the position in the track.  When resuming, all the commands
      in the control file will be reapplied so that the playlist indices are
      exactly the same as before shutdown.  To avoid unnecessary disk
      accesses, the shuffle mode settings are also saved in settings and only
      flushed to disk when required.
 */

// #define LOGF_ENABLE
#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>
#include "string-extra.h"
#include "playlist.h"
#include "ata_idle_notify.h"
#include "file.h"
#include "action.h"
#include "mv.h"
#include "debug.h"
#include "audio.h"
#include "lcd.h"
#include "kernel.h"
#include "settings.h"
#include "status.h"
#include "applimits.h"
#include "screens.h"
#include "core_alloc.h"
#include "misc.h"
#include "pathfuncs.h"
#include "button.h"
#include "filetree.h"
#include "abrepeat.h"
#include "thread.h"
#include "usb.h"
#include "filetypes.h"
#include "icons.h"
#include "system.h"
#include "misc.h"

#include "lang.h"
#include "talk.h"
#include "splash.h"
#include "rbunicode.h"
#include "root_menu.h"
#include "plugin.h" /* To borrow a temp buffer to rewrite a .m3u8 file */
#include "iap-usb.h"
#include "logdiskf.h"
#include "tagcache.h"
#include "tagtree.h"
#ifdef HAVE_DIRCACHE
#include "dircache.h"
#endif
#include "logf.h"
#include "panic.h"
#include "hang.h"

#if 0//def ROCKBOX_HAS_LOGDISKF
#undef DEBUGF
#undef ERRORF
#undef WARNF
#undef NOTEF
#define DEBUGF logf
#define ERRORF DEBUGF
#define WARNF DEBUGF
#define NOTEF DEBUGF
#endif

/* default load buffer size (should be at least 1 KiB) */
#define PLAYLIST_LOAD_BUFLEN    (32*1024)

/*
 * Minimum supported version and current version of the control file.
 * Any versions outside of this range will be rejected by the loader.
 *
 * v1 was the initial version when dynamic playlists were first implemented.
 * v2 was added shortly thereafter and has been used since 2003.
 * v3 added the (C)lear command and is otherwise identical to v2.
 * v4 added the (F)lags command.
 * v5 added index to the (C)lear command. Added PLAYLIST_INSERT_LAST_ROTATED (-8) as
 *    a supported position for (A)dd or (Q)eue commands.
 * v6 removed the (C)lear command.
 */
#define PLAYLIST_CONTROL_FILE_LTS_VERSION   2 /*  v2 still supported  */
#define PLAYLIST_CONTROL_FILE_MIN_VERSION   6
#define PLAYLIST_CONTROL_FILE_VERSION       6

#define PLAYLIST_COMMAND_SIZE (MAX_PATH+12)

/*
    Each playlist index has a flag associated with it which identifies what
    type of track it is.  These flags are stored in the 4 high order bits of
    the index.

    NOTE: This limits the playlist file size to a max of 256M.

    Bits 31-30:
        00 = Playlist track
        01 = Track was prepended into playlist
        10 = Track was inserted into playlist
        11 = Track was appended into playlist
    Bit 29:
        0 = Added track
        1 = Queued track
    Bit 28:
        0 = Track entry is valid
        1 = Track does not exist on disk and should be skipped
 */
/* 27 bits, 128 MB of a playlist's file: the 28th is PLAYLIST_PASSED */
#define PLAYLIST_SEEK_MASK              0x07FFFFFF
#define PLAYLIST_INSERT_TYPE_MASK       0xC0000000

#define PLAYLIST_INSERT_TYPE_PREPEND    0x40000000
#define PLAYLIST_INSERT_TYPE_INSERT     0x80000000
#define PLAYLIST_INSERT_TYPE_APPEND     0xC0000000

#define PLAYLIST_QUEUED                 0x20000000
#define PLAYLIST_SKIPPED                0x10000000
/* passed over as it was loaded, as an episode already played: stepped over
   as one skipped is, but no failed file, and played when it's chosen */
#define PLAYLIST_PASSED                 0x08000000
#define PLAYLIST_STEPPED_OVER           (PLAYLIST_SKIPPED | PLAYLIST_PASSED)

static struct playlist_info current_playlist;
static struct playlist_info on_disk_playlist;

/* playlist elapsed percent function from skin_tokens.c */
extern void wps_playlist_percent_prepare(void);

/* REPEAT_ONE support function from playback.c */
extern bool audio_pending_track_skip_is_manual(void);
static inline bool is_manual_skip(void)
{
    return audio_pending_track_skip_is_manual();
}

/* Directory Cache*/
static void dc_init_filerefs(struct playlist_info *playlist,
                             int start, int count)
{
#ifdef HAVE_DIRCACHE
    if (!playlist->dcfrefs_handle)
        return;

    struct dircache_fileref *dcfrefs = core_get_data(playlist->dcfrefs_handle);
    int end = start + count;

    for (int i = start; i < end; i++)
        dircache_fileref_init(&dcfrefs[i]);
#else
    (void)playlist;
    (void)start;
    (void)count;
#endif
}

#ifdef HAVE_DIRCACHE
#define PLAYLIST_DC_SCAN_START  1
#define PLAYLIST_DC_SCAN_STOP   2

static struct event_queue playlist_queue;
static struct queue_sender_list playlist_queue_sender_list;
static long playlist_stack[(DEFAULT_STACK_SIZE + 0x800)/sizeof(long)];
static const char dc_thread_playlist_name[] = "playlist cachectrl";
#endif

/* The current playlist is as playlist_resume() read it, all of its control
   file, and nothing here has changed it since: dropped by whatever stops the
   dircache's scan to change it, writes or shuts its control file, or starts
   it playing. What others change is resume_inputs' to tell: see
   playlist_resumed(). */
static bool resumed;
/* What a load is made of besides this file's own doing, as it was when the
   load began: unequal later, the list in memory may not be what a load would
   make now. Compared, never waited for: nothing is read from the disk. */
struct resume_inputs
{
    unsigned int files; /* file_change_count(): any file outside ROCKBOX_DIR,
                           any playlist or control file in it */
    uint32_t settings;  /* settings_crc(): every setting, changed however */
    int commitid;       /* the database a shuffle by albums takes its keys */
    int entries;        /* from, and whether it finds songs by their paths */
    bool finds;
};
static struct resume_inputs resume_inputs;

static struct resume_inputs resume_inputs_now(void)
{
    return (struct resume_inputs){
        file_change_count(), settings_crc(),
#ifdef HAVE_TAGCACHE
        tagcache_get_commitid(), tagcache_entry_count(),
        tagcache_finds_entries(),
#else
        0, 0, false,
#endif
    };
}
/* playlist_preload()'s load: nothing shown, no keys read, given up after
   resume_deadline */
static bool resume_quiet;
static long resume_deadline;
#define PRELOAD_TICKS (5 * HZ)

#define playlist_read_lock(p)       mutex_lock(&(p)->mutex)
#define playlist_read_unlock(p)     mutex_unlock(&(p)->mutex)
#define playlist_write_lock(p)      mutex_lock(&(p)->mutex)
#define playlist_write_unlock(p)    mutex_unlock(&(p)->mutex)

/* the queue's move reading its songs' paths, on the audio thread at
   Previous: a read failing leaves the queue where it is, unsaid */
static bool reads_quiet;

#if defined(PLAYLIST_DEBUG_ACCESS_ERRORS)
#define notify_access_error() (splashf(HZ*2, "%s %s", \
                                    __func__, ID2P(LANG_PLAYLIST_ACCESS_ERROR)))
#define notify_control_access_error() (splashf(HZ*2, "%s %s", \
                            __func__, ID2P(LANG_PLAYLIST_CONTROL_ACCESS_ERROR)))
#else
static void notify_access_error(void) {
    if (resume_quiet || reads_quiet)
        return;
    splash(HZ*2, ID2P(LANG_PLAYLIST_ACCESS_ERROR));
}
static void notify_control_access_error(void) {
    if (resume_quiet || reads_quiet)
        return;
    splash(HZ*2, ID2P(LANG_PLAYLIST_CONTROL_ACCESS_ERROR));
}
#endif

/*
 * Display buffer full message
 */
static void notify_buffer_full(void)
{
    if (resume_quiet)
        return;
    splash(HZ*2, ID2P(LANG_PLAYLIST_BUFFER_FULL));
}

static void dc_thread_start(struct playlist_info *playlist, bool is_dirty)
{
#ifdef HAVE_DIRCACHE
    if (playlist == &current_playlist)
        queue_post(&playlist_queue, PLAYLIST_DC_SCAN_START, is_dirty);
#else
    (void)playlist;
    (void)is_dirty;
#endif
}

static void dc_thread_stop(struct playlist_info *playlist)
{
    /* before each change of the current playlist */
    if (playlist == &current_playlist)
        resumed = false;
#ifdef HAVE_DIRCACHE
    if (playlist == &current_playlist)
        queue_send(&playlist_queue, PLAYLIST_DC_SCAN_STOP, 0);
#endif
}

/*
 * Open playlist file and return file descriptor or -1 on error.
 * The fd should not be closed manually. Not thread-safe.
 */
static int pl_open_playlist(struct playlist_info *playlist)
{
    if (playlist->fd >= 0)
        return playlist->fd;

    int fd = open_utf8(playlist->filename, O_RDONLY);
    if (fd < 0)
        return fd;

    /* Presence of UTF-8 BOM forces UTF-8 encoding. */
    if (lseek(fd, 0, SEEK_CUR) > 0)
        playlist->utf8 = true;

    playlist->fd = fd;
    return fd;
}

static void pl_close_fd(int *fdptr)
{
    int fd = *fdptr;
    if (fd >= 0)
    {
        close(fd);
        *fdptr = -1;
    }
}

/*
 * Close any open file descriptor for the playlist file.
 * Not thread-safe.
 */
static void pl_close_playlist(struct playlist_info *playlist)
{
    pl_close_fd(&playlist->fd);
}

/*
 * Close any open playlist control file descriptor.
 * Not thread-safe.
 */
static void pl_close_control(struct playlist_info *playlist)
{
    if (playlist == &current_playlist)
        resumed = false;
    pl_close_fd(&playlist->control_fd);
}

/* Check if the filename suggests M3U or M3U8 format. */
static bool is_m3u8_name(const char* filename)
{
    const char *dot = strrchr(filename, '.');

    /* Default to M3U8 unless explicitly told otherwise. */
    return (!dot || strcasecmp(dot, ".m3u") != 0);
}

/* Convert a filename in an M3U playlist to UTF-8.
 *
 * buf     - the filename to convert; can contain more than one line from the
 *           playlist.
 * buf_len - amount of buf that is used.
 * buf_max - total size of buf.
 * temp    - temporary conversion buffer, at least buf_max bytes.
 *
 * Returns the length of the converted filename.
 */
static int convert_m3u_name(char* buf, int buf_len, int buf_max, char* temp)
{
    int i = 0;
    char* dest;

    /* Locate EOL. */
    while ((i < buf_len) && (buf[i] != '\n') && (buf[i] != '\r'))
    {
        i++;
    }

    /* Work back killing white space. */
    while ((i > 0) && isspace(buf[i - 1]))
    {
        i--;
    }

    buf_len = i;
    dest = temp;

    dest = iso_decode_ex(buf, dest, -1, buf_len, buf_max - 1);

    *dest = 0;
    strcpy(buf, temp);
    return dest - temp;
}

/*
 * create control file for playlist
 */
static void create_control_unlocked(struct playlist_info* playlist)
{
    if (playlist == &current_playlist && file_exists(PLAYLIST_CONTROL_FILE))
        rename(PLAYLIST_CONTROL_FILE, PLAYLIST_CONTROL_FILE".old");

    playlist->control_fd = open(playlist->control_filename,
                                O_CREAT|O_RDWR|O_TRUNC, 0666);

    playlist->control_created = (playlist->control_fd >= 0);

    if (!playlist->control_created)
    {
        if (!check_rockboxdir())
            return; /* No RB directory exists! */

        cond_talk_ids_fq(LANG_PLAYLIST_CONTROL_ACCESS_ERROR);
        int fd = playlist->control_fd;
        splashf(HZ*2, "%s (%d)", str(LANG_PLAYLIST_CONTROL_ACCESS_ERROR), fd);
    }
}

/*
 * Rotate indices such that first_index is index 0
 */
static int rotate_index(const struct playlist_info* playlist, int index)
{
    index -= playlist->first_index;
    if (index < 0)
        index += playlist->amount;

    return index;
}

/* the playlist whose lines are held unsynced, for one sync after them all:
   the queue's move or keep (queue_follow_unlocked(), playlist_reorder()),
   which a reset then finds whole or not at all */
static const struct playlist_info *sync_held;

/* What is written is kept once synced: the iPod's FAT records a file's new
   size only at fsync or close, and a reset (Menu+Select, a crash, a power
   cut) loses the lines after the last sync */
static void sync_control_unlocked(struct playlist_info* playlist)
{
    if (playlist->control_fd >= 0 && playlist != sync_held)
        fsync(playlist->control_fd);
}

/* An order's line, a shuffle or unshuffle: synced at once in a list started;
   one about to start is synced by start_playing(). Unsynced, a reset resumed
   the list in its old order, the Shuffle setting already changed. */
static void sync_order_unlocked(struct playlist_info* playlist)
{
    if (playlist->started)
        sync_control_unlocked(playlist);
}

static int update_control_unlocked(struct playlist_info* playlist,
                                   enum playlist_command command, int i1, int i2,
                                   const char* s1, const char* s2, int *seekpos)
{
    int fd = playlist->control_fd;
    int result;

    if (playlist == &current_playlist)
        resumed = false;
    lseek(fd, 0, SEEK_END);

    switch (command)
    {
    case PLAYLIST_COMMAND_PLAYLIST:
        result = fdprintf(fd, "P:%d:%s:%s\n", i1, s1, s2);
        break;
    case PLAYLIST_COMMAND_ADD:
    case PLAYLIST_COMMAND_QUEUE:
        result = fdprintf(fd, "%c:%d:%d:",
                          command == PLAYLIST_COMMAND_ADD ? 'A' : 'Q', i1, i2);
        if (result > 0)
        {
            *seekpos = lseek(fd, 0, SEEK_CUR);
            result = fdprintf(fd, "%s\n", s1);
        }
        break;
    case PLAYLIST_COMMAND_DELETE:
        result = fdprintf(fd, "D:%d\n", i1);
        break;
    case PLAYLIST_COMMAND_SHUFFLE:
        /* s1 "A": by albums. A firmware of before reads it as by songs */
        result = fdprintf(fd, s1 ? "S:%d:%d:%s\n" : "S:%d:%d\n", i1, i2, s1);
        break;
    case PLAYLIST_COMMAND_UNSHUFFLE:
        result = fdprintf(fd, "U:%d\n", i1);
        break;
    case PLAYLIST_COMMAND_RESET:
        result = write(fd, "R\n", 2);
        break;
    case PLAYLIST_COMMAND_FLAGS:
        result = fdprintf(fd, "F:%u:%u\n", i1, i2);
        break;
    default:
        return -1;
    }

    return result;
}

/*
 * store directory and name of playlist file
 */
static void update_playlist_filename_unlocked(struct playlist_info* playlist,
                                     const char *dir, const char *file)
{
    char *sep="";
    int dirlen = strlen(dir);

    playlist->utf8 = is_m3u8_name(file);

    /* If the dir does not end in trailing slash, we use a separator.
       Otherwise we don't. */
    if(!dirlen || '/' != dir[dirlen-1])
    {
        sep="/";
        dirlen++;
    }

    playlist->dirlen = dirlen;

    snprintf(playlist->filename, sizeof(playlist->filename),
        "%s%s%s", dir, sep, file);
}

/*
 * remove any files and indices associated with the playlist
 */
static void empty_playlist_unlocked(struct playlist_info* playlist, bool resume)
{
    pl_close_playlist(playlist);
    pl_close_control(playlist);

    playlist->filename[0] = '\0';

    playlist->seed = 0;
    playlist->shuffled = SHUFFLE_OFF;

    playlist->utf8 = true;
    playlist->control_created = false;
    playlist->flags = 0;

    playlist->index = 0;
    playlist->first_index = 0;
    playlist->amount = 0;
    playlist->last_insert_pos = -1;
    playlist->created_tick = current_tick;
    playlist->started = false;

    if (!resume && playlist == &current_playlist)
    {
        /* start with fresh playlist control file when starting new
           playlist */
        create_control_unlocked(playlist);
    }
}

int update_playlist_flags_unlocked(struct playlist_info *playlist,
                                   unsigned int setf, unsigned int clearf)
{
    unsigned int newflags = (playlist->flags & ~clearf) | setf;
    if (newflags == playlist->flags)
        return 0;

    playlist->flags = newflags;

    if (playlist->control_fd >= 0)
    {
        int res = update_control_unlocked(playlist, PLAYLIST_COMMAND_FLAGS,
                                          setf, clearf, NULL, NULL, NULL);
        if (res < 0)
            return res;

        sync_control_unlocked(playlist);
    }

    return 0;
}

/*
 * Returns absolute path of track
 *
 * dest: output buffer
 * src: the file name from the playlist
 * dir: the absolute path to the directory where the playlist resides
 * dlen used to truncate dir -- supply -1u to ignore
 *
 * The type of path in "src" determines what will be written to "dest":
 *
 * 1. UNIX-style absolute paths (/foo/bar) remain unaltered
 * 2. Windows-style absolute paths (C:/foo/bar) will be converted into an
 *    absolute path by replacing the drive letter with the volume that the
 *    *playlist* resides on, ie. the volume in "dir"
 * 3. Relative paths are converted to absolute paths by prepending "dir".
 *    This also applies to Windows-style relative paths "C:foo/bar" where
 *    the drive letter is accepted but ignored.
 */
static ssize_t format_track_path(char *dest, char *src, int buf_length,
                                 const char *dir, size_t dlen);

ssize_t playlist_resolve_path(char *dest, size_t size, const char *line,
                              const char *dir)
{
    char src[MAX_PATH];
    strmemccpy(src, line, sizeof(src));
    return format_track_path(dest, src, size, dir, -1u);
}

static ssize_t format_track_path(char *dest, char *src, int buf_length,
                                 const char *dir, size_t dlen)
{
    /* Look for the end of the string (includes NULL) */

    if (!src || !dest || !dir)
    {
        DEBUGF("%s() bad pointer", __func__);
        return -2; /* bad pointers */
    }
    size_t len = strcspn(src, "\r\n");;
    /* Now work back killing white space */
    while (len > 0)
    {
        int c = src[len - 1];
        if (c != '\t' && c != ' ')
            break;
        len--;
    }

    src[len] = '\0';

    /* Replace backslashes with forward slashes */
    path_correct_separators(src, src);

    /* Handle Windows-style absolute paths */
    if (path_strip_drive(src, (const char **)&src, true) >= 0 &&
        src[-1] == PATH_SEPCH)
    {
    #ifdef HAVE_MULTIVOLUME
        const char *p;
        path_strip_last_volume(dir, &p, false);
        //dir = strmemdupa(dir, p - dir);
        dlen = (p-dir);  /* empty if no volspec on dir */
    #else
        dir = "";                       /* only volume is root */
    #endif
    }

    if (*dir == '\0')
    {
        dir = PATH_ROOTSTR;
        dlen = -1u;
    }

    logf("dir: %s", dir);

    len = path_append_ex(dest, dir, dlen, src, buf_length);
    if (len >= (size_t)buf_length)
        return -1; /* buffer too small */

    path_remove_dot_segments (dest, dest);
    logf("%s %s", __func__, dest);
    return strlen (dest);
}

/*
 * Initialize a new playlist for viewing/editing/playing.  dir is the
 * directory where the playlist is located and file is the filename.
 */
static void new_playlist_unlocked(struct playlist_info* playlist,
                                  const char *dir, const char *file)
{
    empty_playlist_unlocked(playlist, false);

    /* enable dirplay for the current playlist if there's a DIR but no FILE */
    if (!file && dir && playlist == &current_playlist)
        playlist->flags |= PLAYLIST_FLAG_DIRPLAY;

    dir = dir ?: "";
    file = file ?: "";

    update_playlist_filename_unlocked(playlist, dir, file);

    if (playlist->control_fd >= 0)
    {
        update_control_unlocked(playlist, PLAYLIST_COMMAND_PLAYLIST,
                        PLAYLIST_CONTROL_FILE_VERSION, -1, dir, file, NULL);
        sync_control_unlocked(playlist);
    }
}

/*
 * validate the control file.  This may include creating/initializing it if
 * necessary;
 */
static int check_control(struct playlist_info* playlist)
{
    int ret = 0;
    playlist_write_lock(playlist);

    if (!playlist->control_created)
    {
        create_control_unlocked(playlist);

        if (playlist->control_fd >= 0)
        {
            char* dir = playlist->filename;
            char* file = playlist->filename+playlist->dirlen;
            char c = playlist->filename[playlist->dirlen-1];

            playlist->filename[playlist->dirlen-1] = '\0';

            update_control_unlocked(playlist, PLAYLIST_COMMAND_PLAYLIST,
                PLAYLIST_CONTROL_FILE_VERSION, -1, dir, file, NULL);
            sync_control_unlocked(playlist);
            playlist->filename[playlist->dirlen-1] = c;
        }
    }

    if (playlist->control_fd < 0)
        ret = -1;

    playlist_write_unlock(playlist);
    return ret;
}


/*
 * Display splash message showing progress of playlist/directory insertion or
 * save.
 */
static void display_playlist_count(int count, const unsigned char *fmt,
                                   bool final)
{
    static long talked_tick = 0;
    long id = P2ID(fmt);

    /* every PLAYLIST_DISPLAY_COUNT songs of an insertion or a save: the UI
       going on, for the hang catcher. A save reads no button at all (its
       abort is off), and a whole library's 32,000 songs, each a name read
       and a line written, can take longer than D2's limit. */
    hang_ui_alive();

    if(id >= 0 && global_settings.talk_menu)
    {
        long next_tick = talked_tick + (HZ * 5);

        if (final || talked_tick == 0)
            next_tick = current_tick - 1;

        if(count && TIME_AFTER(current_tick, next_tick))
        {
            talked_tick = current_tick;
            if (final)
            {
                talk_id(LANG_ALL, false);
                talk_number(count, true);
                talk_id(id, true);
                talk_force_enqueue_next(); /* Don't interrupt final announcement */
            }
            else
            {
                talk_number(count, false);
                talk_id(id, true);
            }
        }
    }

    splashf(0, P2STR(fmt), count, str(LANG_OFF_ABORT)); /* (voiced above) */
}

/*
 * calculate track offsets within a playlist file
 */
static int add_indices_to_playlist(struct playlist_info* playlist,
                                   char* buffer, size_t buflen)
{
    unsigned long loading_tick = current_tick + HZ/6;
    ssize_t nread;
    unsigned int i, count = 0;
    bool store_index;
    unsigned char *p;
    int result = 0;
    /* get emergency buffer so we don't fail horribly */
    if (!buflen)
        buffer = alloca((buflen = 64));

    playlist_write_lock(playlist);

    /* Close and re-open the playlist to ensure we are properly
     * positioned at the start of the file after any UTF-8 BOM. */
    pl_close_playlist(playlist);
    if (pl_open_playlist(playlist) < 0)
    {
        result = -1;
        goto exit;
    }

    i = lseek(playlist->fd, 0, SEEK_CUR);

    /* A BOM puts the file three bytes on from a buffer aligned for DMA, and all of it
       would go without. As far on in the buffer it lines up, and the first read then
       ends where a sector does, so the rest can start at the buffer's start. */
    size_t shift = i & 15;
    if (shift >= buflen)
        shift = 0;

    store_index = true;

    while(1)
    {
        /* a quiet load that takes too long is given up */
        if (resume_quiet && TIME_AFTER(current_tick, resume_deadline))
        {
            result = -1;
            goto exit;
        }
        nread = read(playlist->fd, (char *)buffer + shift, buflen - shift);
        /* Terminate on EOF */
        if(nread <= 0)
            break;

        p = (unsigned char *)buffer + shift;
        shift = 0;

        for(count=0; count < (unsigned int)nread; count++,p++) {

            /* Are we on a new line? */
            if((*p == '\n') || (*p == '\r'))
            {
                store_index = true;
            }
            else if(store_index)
            {
                store_index = false;

                if(*p != '#')
                {
                    if ( playlist->amount >= playlist->max_playlist_size ) {
                        notify_buffer_full();
                        result = -1;
                        goto exit;
                    }

                    /* Store a new entry */
                    playlist->indices[ playlist->amount ] = i+count;
                    dc_init_filerefs(playlist, playlist->amount, 1);
                    playlist->amount++;

                    if (!resume_quiet && TIME_AFTER(current_tick, loading_tick))
                    {
                        loading_tick += HZ*10;
                        splash(0, ID2P(LANG_WAIT));
                    }
                }
            }
        }

        i+= count;
    }

exit:
    playlist_write_unlock(playlist);
    return result;
}

/*
 * Checks if there are any music files in the dir or any of its
 * subdirectories.  May be called recursively.
 */
static int check_subdir_for_music(char *dir, const char *subdir, bool recurse)
{
    int result = -1;
    size_t dirlen = strlen(dir);
    int num_files = 0;
    int i;
    struct entry *files;
    bool has_music = false;
    bool has_subdir = false;
    struct tree_context* tc = tree_get_context();

    if (path_append(dir + dirlen, PA_SEP_HARD, subdir, MAX_PATH - dirlen) >=
            MAX_PATH - dirlen)
    {
        return 0;
    }

    if (ft_load(tc, dir) < 0)
    {
        return -2;
    }

    tree_lock_cache(tc);
    files = tree_get_entries(tc);
    num_files = tc->filesindir;

    for (i=0; i<num_files; i++)
    {
        if (files[i].attr & ATTR_DIRECTORY)
            has_subdir = true;
        else if ((files[i].attr & FILE_ATTR_MASK) == FILE_ATTR_AUDIO)
        {
            has_music = true;
            break;
        }
    }

    if (has_music)
    {
        tree_unlock_cache(tc);
        return 0;
    }

    if (has_subdir && recurse)
    {
        for (i=0; i<num_files; i++)
        {
            if (action_userabort(TIMEOUT_NOBLOCK))
            {
                result = -2;
                break;
            }

            if (files[i].attr & ATTR_DIRECTORY)
            {
                result = check_subdir_for_music(dir, files[i].name, true);
                if (!result)
                    break;
            }
        }
    }
    tree_unlock_cache(tc);

    if (result < 0)
    {
        if (dirlen)
        {
            dir[dirlen] = '\0';
        }
        else
        {
            strcpy(dir, PATH_ROOTSTR);
        }

        /* we now need to reload our current directory */
        if(ft_load(tc, dir) < 0)
            splash(HZ*2, ID2P(LANG_PLAYLIST_DIRECTORY_ACCESS_ERROR));
    }
    return result;
}

/*
 * search through all the directories (starting with the current) to find
 * one that has tracks to play
 */
static int get_next_dir(char *dir, int direction)
{
    struct playlist_info* playlist = &current_playlist;
    int result = -1;
    char *start_dir = NULL;
    bool exit = false;
    struct tree_context* tc = tree_get_context();
    int saved_dirfilter = *(tc->dirfilter);
    unsigned int base_len;

    if (global_settings.constrain_next_folder)
    {
        /* constrain results to directories below user's start directory */
        strcpy(dir, global_settings.start_directory);
        base_len = strlen(dir);

        /* strip any trailing slash from base directory */
        if (base_len > 0 && dir[base_len - 1] == '/')
        {
            base_len--;
            dir[base_len] = '\0';
        }
    }
    else
    {
        /* start from root directory */
        dir[0] = '\0';
        base_len = 0;
    }

    /* process random folder advance */
    if (global_settings.next_folder == FOLDER_ADVANCE_RANDOM)
    {
        int fd = open(ROCKBOX_DIR "/folder_advance_list.dat", O_RDONLY);
        if (fd >= 0)
        {
            int folder_count = 0;
            ssize_t nread = read(fd,&folder_count,sizeof(int));
            if ((nread == sizeof(int)) && folder_count)
            {
                char buffer[MAX_PATH];
                /* give up looking for a directory after we've had four
                   times as many tries as there are directories. */
                unsigned long allowed_tries = folder_count * 4;
                int i;

                *(tc->dirfilter) = SHOW_MUSIC;
                tc->sort_dir = global_settings.sort_dir;
                while (!exit && allowed_tries--)
                {
                    i = rand() % folder_count;
                    lseek(fd, sizeof(int) + (MAX_PATH * i), SEEK_SET);
                    read(fd, buffer, MAX_PATH);
                    /* is the current dir within our base dir and has music? */
                    if ((base_len == 0 || !strncmp(buffer, dir, base_len))
                        && check_subdir_for_music(buffer, "", false) == 0)
                            exit = true;
                }
                close(fd);
                *(tc->dirfilter) = saved_dirfilter;
                tc->sort_dir = global_settings.sort_dir;
                reload_directory();
                if (exit)
                {
                    strcpy(dir,buffer);
                    return 0;
                }
            }
            else
                close(fd);
        }
    }

    /* if the current file is within our base dir, use its dir instead */
    if (base_len == 0 || !strncmp(playlist->filename, dir, base_len))
        strmemccpy(dir, playlist->filename, playlist->dirlen);

    /* use the tree browser dircache to load files */
    *(tc->dirfilter) = SHOW_ALL;

    /* set up sorting/direction */
    tc->sort_dir = global_settings.sort_dir;
    if (direction < 0)
    {
        static const char sortpairs[] =
        {
            [SORT_ALPHA] = SORT_ALPHA_REVERSED,
            [SORT_DATE] = SORT_DATE_REVERSED,
            [SORT_TYPE] = SORT_TYPE_REVERSED,
            [SORT_ALPHA_REVERSED] = SORT_ALPHA,
            [SORT_DATE_REVERSED] = SORT_DATE,
            [SORT_TYPE_REVERSED] = SORT_TYPE,
        };

        if ((unsigned)tc->sort_dir < sizeof(sortpairs))
            tc->sort_dir = sortpairs[tc->sort_dir];
    }

    while (!exit)
    {
        struct entry *files;
        int num_files = 0;
        int i;

        if (ft_load(tc, (dir[0]=='\0')?"/":dir) < 0)
        {
            exit = true;
            result = -1;
            break;
        }

        tree_lock_cache(tc);
        files = tree_get_entries(tc);
        num_files = tc->filesindir;

        for (i=0; i<num_files; i++)
        {
            /* user abort */
            if (action_userabort(TIMEOUT_NOBLOCK))
            {
                result = -1;
                exit = true;
                break;
            }

            if (files[i].attr & ATTR_DIRECTORY)
            {
                if (!start_dir)
                {
                    result = check_subdir_for_music(dir, files[i].name, true);
                    if (result != -1)
                    {
                        exit = true;
                        break;
                    }
                }
                else if (!strcmp(start_dir, files[i].name))
                    start_dir = NULL;
            }
        }
        tree_unlock_cache(tc);

        if (!exit)
        {
            /* we've already descended to the base dir with nothing found,
               check whether that contains music */
            if (strlen(dir) <= base_len)
            {
                result = check_subdir_for_music(dir, "", true);
                if (result == -1)
                    /* there's no music files in the base directory,
                       treat as a fatal error */
                    result = -2;
                break;
            }
            else
            {
                /* move down to parent directory.  current directory name is
                   stored as the starting point for the search in parent */
                start_dir = strrchr(dir, '/');
                if (start_dir)
                {
                    *start_dir = '\0';
                    start_dir++;
                }
                else
                    break;
            }
        }
    }

    /* restore dirfilter */
    *(tc->dirfilter) = saved_dirfilter;
    tc->sort_dir = global_settings.sort_dir;

    return result;
}

/*
 * gets pathname for track at seek index
 */
static int get_track_filename(struct playlist_info* playlist, int index,
                              char *buf, int buf_length)
{
    int fd;
    int max = -1;
    char tmp_buf[MAX_PATH+1];
    char dir_buf[MAX_PATH+1];
    bool utf8 = playlist->utf8;
    if (buf_length > 0)
        buf[0] = '\0';

    if (index < 0 || index >= playlist->amount)
        return -1;

    playlist_write_lock(playlist);

    bool control_file = playlist->indices[index] & PLAYLIST_INSERT_TYPE_MASK;
    unsigned long seek = playlist->indices[index] & PLAYLIST_SEEK_MASK;

#ifdef HAVE_DIRCACHE
    if (playlist->dcfrefs_handle)
    {
        struct dircache_fileref *dcfrefs = core_get_data_pinned(playlist->dcfrefs_handle);
        max = dircache_get_fileref_path(&dcfrefs[index],
                                        tmp_buf, sizeof(tmp_buf));

        NOTEF("%s [in DCache]: 0x%x %s", __func__, dcfrefs[index], tmp_buf);
        core_put_data_pinned(dcfrefs);
    }
#endif /* HAVE_DIRCACHE */

    if (max < 0)
    {
        if (control_file)
        {
            fd = playlist->control_fd;
            utf8 = true;
        }
        else
        {
            fd = pl_open_playlist(playlist);
        }

        if(-1 != fd)
        {
            if (lseek(fd, seek, SEEK_SET) != (off_t)seek)
                max = -1;
            else
            {
                max = read(fd, tmp_buf, MIN((size_t) buf_length, sizeof(tmp_buf)));

                if (max > 0)
                {
                    /* playlist file may end without a new line - terminate buffer */
                    tmp_buf[MIN(max, (int)sizeof(tmp_buf) - 1)] = '\0';

                    /* Use dir_buf as a temporary buffer. Note that dir_buf must
                     * be as large as tmp_buf.
                     */
                    if (!utf8)
                        max = convert_m3u_name(tmp_buf, max,
                                               sizeof(tmp_buf), dir_buf);

                    NOTEF("%s [in File]: 0x%x %s", __func__, seek, tmp_buf);
                }
            }
        }

        if (max < 0)
        {
            playlist_write_unlock(playlist);

            if (usb_detect() == USB_INSERTED)
                ; /* ignore error on usb plug */
            else if (control_file)
                notify_control_access_error();
            else
                notify_access_error();

            return max;
        }
    }

    playlist_write_unlock(playlist);

    if (format_track_path(buf, tmp_buf, buf_length,
                          playlist->filename, playlist->dirlen) < 0)
        return -1;

    return 0;
}

/*
 * Utility function to create a new playlist, fill it with the next or
 * previous directory, shuffle it if needed, and start playback.
 * If play_last is true and direction zero or negative, start playing
 * the last file in the directory, otherwise start playing the first.
 */
static int create_and_play_dir(int direction, bool play_last)
{
    char dir[MAX_PATH + 1];
    int res = get_next_dir(dir, direction);
    int index = -1;

    if (res < 0) /* return the error encountered */
        return res;

    if (playlist_create(dir, NULL) != -1)
    {
        ft_build_playlist(tree_get_context(), 0);

        /* before its shuffle: it plays on with no start_playing() to sync
           the order's line */
        current_playlist.started = true;

        if (global_settings.playlist_shuffle)
             playlist_shuffle(0, -1);

        if (play_last && direction <= 0)
            index = current_playlist.amount - 1;
        else
            index = 0;
    }

    /* we've overwritten the dircache when getting the next/previous dir,
       so the tree browser context will need to be reloaded */
    reload_directory();

    return index;
}

/*
 * remove all tracks, leaving the current track queued
 */
static int remove_all_tracks_unlocked(struct playlist_info *playlist)
{
    char filename[MAX_PATH];
    int seek_pos = -1;

    if (playlist->amount <= 0)
        return 0;

    if (playlist->control_fd < 0)
        return -1;

    if (get_track_filename(playlist, playlist->index,
                           filename, sizeof(filename)) != 0)
        return -1;

    /* Start over with fresh control file for emptied dynamic playlist */
    pl_close_control(playlist);
    create_control_unlocked(playlist);
    update_control_unlocked(playlist, PLAYLIST_COMMAND_PLAYLIST,
                            PLAYLIST_CONTROL_FILE_VERSION, -1,
                            "", "", NULL);
    update_control_unlocked(playlist, PLAYLIST_COMMAND_QUEUE,
                            0, 0, filename, NULL, &seek_pos);
    sync_control_unlocked(playlist);

    /* Move current track down to position 0 */
    playlist->indices[0] = playlist->indices[playlist->index];
#ifdef HAVE_DIRCACHE
    if (playlist->dcfrefs_handle)
    {
        struct dircache_fileref *dcfrefs =
            core_get_data(playlist->dcfrefs_handle);
        dcfrefs[0] = dcfrefs[playlist->index];
    }
#endif

    /* Update playlist state as if by remove_track_unlocked() */
    playlist->first_index = 0;
    playlist->index = 0;
    playlist->amount = 1;
    playlist->indices[0] |= PLAYLIST_QUEUED;
    playlist->flags = 0; /* Reset dirplay and modified flags */
    if (playlist == &current_playlist)
        iap_on_tracks_count(playlist->amount);

    if (playlist->last_insert_pos == 0)
        playlist->last_insert_pos = -1;
    else
        playlist->last_insert_pos = 0;

    if (seek_pos == -1)
        return 0;

    /* Update seek offset so it points into the new control file. */
    playlist->indices[0] &= ~PLAYLIST_INSERT_TYPE_MASK & ~PLAYLIST_SEEK_MASK;
    playlist->indices[0] |= PLAYLIST_INSERT_TYPE_INSERT | seek_pos;

    /* Cut connection to playlist file */
    update_playlist_filename_unlocked(playlist, "", "");

    return 0;
}

/* The queue: the songs queued right after the one playing, where they
   always are (queue_follow_unlocked()). In the list's order from first_index,
   the place after its last song, or after the one playing without one:
   amount at the list's end. */
static int queue_end_rotated(const struct playlist_info *playlist)
{
    int r = rotate_index(playlist, playlist->index) + 1;
    while (r < playlist->amount
           && (playlist->indices[(r + playlist->first_index) % playlist->amount]
               & PLAYLIST_QUEUED))
        r++;
    return r;
}

/*
 * Add track to playlist at specified position. There are nine special
 * positions that can be specified:
 *  PLAYLIST_PREPEND              - Add track at beginning of playlist
 *  PLAYLIST_INSERT               - Add track after current song.  NOTE: If
 *                                  there are already inserted tracks then track
 *                                  is added to the end of the insertion list
 *  PLAYLIST_INSERT_FIRST         - Add track immediately after current song, no
 *                                  matter what other tracks have been inserted
 *  PLAYLIST_INSERT_LAST          - Add track to end of playlist
 *  PLAYLIST_INSERT_LAST_ROTATED  - Add track to end of playlist, by inserting at
 *                                  first_index, then increasing first_index by 1
 *  PLAYLIST_INSERT_SHUFFLED      - Add track at some random point between the
 *                                  current playing track and end of playlist
 *  PLAYLIST_INSERT_LAST_SHUFFLED - Add tracks in random order to the end of
 *                                  the playlist.
 *  PLAYLIST_REPLACE              - Erase current playlist, Cue the current track
 *                                  and inster this track at the end.
 *  PLAYLIST_INSERT_QUEUE_END     - After the songs queued right after the
 *                                  current one, or right after it; at the
 *                                  list's end as PLAYLIST_INSERT_LAST
 */
static int add_track_to_playlist_unlocked(struct playlist_info* playlist,
                                          const char *filename, int position,
                                          bool queue, int seek_pos)
{
    int insert_position, orig_position;
    unsigned long flags = PLAYLIST_INSERT_TYPE_INSERT;
    int i;

    insert_position = orig_position = position;

    if (playlist->amount >= playlist->max_playlist_size)
    {
        notify_buffer_full();
        return -1;
    }

    switch (position)
    {
        case PLAYLIST_PREPEND:
            position = insert_position = playlist->first_index;
            break;
        case PLAYLIST_INSERT:
            /* if there are already inserted tracks then add track to end of
               insertion list else add after current playing track */
            if (playlist->last_insert_pos >= 0 &&
                playlist->last_insert_pos < playlist->amount &&
                (playlist->indices[playlist->last_insert_pos]&
                    PLAYLIST_INSERT_TYPE_MASK) == PLAYLIST_INSERT_TYPE_INSERT)
                position = insert_position = playlist->last_insert_pos+1;
            else if (playlist->amount > 0)
                position = insert_position = playlist->index + 1;
            else
                position = insert_position = 0;

            playlist->last_insert_pos = position;
            break;
        case PLAYLIST_INSERT_FIRST:
            if (playlist->amount > 0)
                position = insert_position = playlist->index + 1;
            else
                position = insert_position = 0;

            playlist->last_insert_pos = position;
            break;
        case PLAYLIST_INSERT_QUEUE_END:
            if (playlist->amount > 0)
            {
                const int end = queue_end_rotated(playlist);
                if (end < playlist->amount)
                {
                    position = insert_position =
                        (end + playlist->first_index) % playlist->amount;
                    playlist->last_insert_pos = position;
                    break;
                }
            }
            /* fallthrough */
        case PLAYLIST_INSERT_LAST:
            if (playlist->first_index <= 0)
            {
                position = insert_position = playlist->amount;
                playlist->last_insert_pos = position;
                break;
            }
            /* fallthrough */
        case PLAYLIST_INSERT_LAST_ROTATED:
            position = insert_position = playlist->first_index;
            playlist->last_insert_pos = position;
            break;
        case PLAYLIST_INSERT_SHUFFLED:
        {
            if (playlist->started)
            {
                int offset;
                int n = playlist->amount -
                    rotate_index(playlist, playlist->index);

                if (n > 0)
                    offset = rand() % n;
                else
                    offset = 0;

                position = playlist->index + offset + 1;
                if (position >= playlist->amount)
                    position -= playlist->amount;

                insert_position = position;
            }
            else
                position = insert_position = (rand() % (playlist->amount+1));
            break;
        }
        case PLAYLIST_INSERT_LAST_SHUFFLED:
        {
            int playlist_end = playlist->first_index > 0 ?
                               playlist->first_index : playlist->amount;

            /* Tracks may have gone since last_shuffled_start was set, such
               as a queued track removed when it finished playing */
            if (playlist->last_shuffled_start > playlist_end)
                playlist->last_shuffled_start = playlist_end;

            int newpos = playlist->last_shuffled_start +
                rand() % (playlist_end - playlist->last_shuffled_start + 1);

            position = insert_position = newpos;
            break;
        }
        case PLAYLIST_REPLACE:
            if (remove_all_tracks_unlocked(playlist) < 0)
                return -1;
            int newpos = playlist->index + 1;
            playlist->last_insert_pos = position = insert_position = newpos;
            break;
    }

    if (queue)
        flags |= PLAYLIST_QUEUED;

#ifdef HAVE_DIRCACHE
    struct dircache_fileref *dcfrefs = NULL;
    if (playlist->dcfrefs_handle)
        dcfrefs = core_get_data(playlist->dcfrefs_handle);
#else
    int *dcfrefs = NULL;
#endif

    /* shift indices so that track can be added */
    for (i=playlist->amount; i>insert_position; i--)
    {
        playlist->indices[i] = playlist->indices[i-1];
        if (dcfrefs)
            dcfrefs[i] = dcfrefs[i-1];
    }

    /* update stored indices if needed */

    if (orig_position < 0)
    {
        if (playlist->amount > 0 && insert_position <= playlist->index &&
            playlist->started && orig_position != PLAYLIST_INSERT_LAST_ROTATED)
            playlist->index++;

        /*
         * When inserting into a playlist at positions before or equal to first_index
         * (unless PLAYLIST_PREPEND is specified explicitly), adjust first_index, so
         * that track insertion near the end does not affect the start of the playlist
         */
        if (playlist->amount > 0 && insert_position <= playlist->first_index &&
            orig_position != PLAYLIST_PREPEND && playlist->started)
        {
            /*
             * To ensure proper resuming from control file for a track that is supposed
             * to be appended, but is inserted at first_index, store position as special
             * value.
             * If we were to store the position unchanged, i.e. use first_index,
             * track would be prepended, instead, after resuming.
             */
            if (insert_position == playlist->first_index)
                position = PLAYLIST_INSERT_LAST_ROTATED;

            playlist->first_index++;
        }
    }
    else if (playlist->amount > 0 && insert_position < playlist->first_index &&
             playlist->started)
         playlist->first_index++;

    if (insert_position < playlist->last_insert_pos ||
        (insert_position == playlist->last_insert_pos && position < 0 &&
         position != PLAYLIST_INSERT_LAST_ROTATED))
        playlist->last_insert_pos++;

    if (seek_pos < 0 && playlist->control_fd >= 0)
    {
        int result = update_control_unlocked(playlist,
            (queue?PLAYLIST_COMMAND_QUEUE:PLAYLIST_COMMAND_ADD), position,
            playlist->last_insert_pos, filename, NULL, &seek_pos);

        if (result < 0)
            return result;
    }

    playlist->indices[insert_position] = flags | seek_pos;
    dc_init_filerefs(playlist, insert_position, 1);

    playlist->amount++;
    if (playlist == &current_playlist)
        iap_on_tracks_count(playlist->amount);

    return insert_position;
}

/*
 * Callback for playlist_directory_tracksearch to insert track into
 * playlist.
 */
static int directory_search_callback(char* filename, void* context)
{
    return playlist_insert_context_add(context, filename);
}

/*
 * remove track at specified position
 */
static int remove_track_unlocked(struct playlist_info* playlist,
                                 int position, bool write)
{
    int i;
    int result = 0;

    if (playlist->amount <= 0)
        return -1;

#ifdef HAVE_DIRCACHE
    struct dircache_fileref *dcfrefs = NULL;
    if (playlist->dcfrefs_handle)
        dcfrefs = core_get_data(playlist->dcfrefs_handle);
#else
    int *dcfrefs = NULL;
#endif

    /* shift indices now that track has been removed */
    for (i=position; i<playlist->amount; i++)
    {
        playlist->indices[i] = playlist->indices[i+1];
        if (dcfrefs)
            dcfrefs[i] = dcfrefs[i+1];
    }

    playlist->amount--;

    /* update stored indices if needed */
    if (position < playlist->index)
        playlist->index--;

    if (position < playlist->first_index)
    {
        playlist->first_index--;
    }

    if (position <= playlist->last_insert_pos)
        playlist->last_insert_pos--;

    if (write && playlist->control_fd >= 0)
    {
        result = update_control_unlocked(playlist, PLAYLIST_COMMAND_DELETE,
            position, -1, NULL, NULL, NULL);
        if (result >= 0)
            sync_control_unlocked(playlist);
    }

    return result;
}

/* the playlist's position of a place in its order from first_index */
static int unrotate_index(const struct playlist_info *playlist, int rotated)
{
    return (rotated + playlist->first_index) % playlist->amount;
}

/* A queued song's path by its entry's value, for playlist_reorder()'s
   entries kept past the index's end: read from its line of the control
   file, as they have no dircache reference (get_track_filename() takes the
   index's own entries) */
static int queued_track_filename(struct playlist_info *playlist,
                                 unsigned long entry, char *buf, int buf_length)
{
    char tmp_buf[MAX_PATH + 1];
    const unsigned long seek = entry & PLAYLIST_SEEK_MASK;
    if (playlist->control_fd < 0
        || lseek(playlist->control_fd, seek, SEEK_SET) != (off_t)seek)
        return -1;
    const int max = read(playlist->control_fd, tmp_buf,
                         MIN((size_t)buf_length, sizeof(tmp_buf) - 1));
    if (max <= 0)
        return -1;
    tmp_buf[max] = '\0';
    return format_track_path(buf, tmp_buf, buf_length, playlist->filename,
                             playlist->dirlen) < 0 ? -1 : 0;
}

/* What the queue did that playback's tracks buffered don't know of
   (playlist_queue_changes()) */
static int queue_changes;

int playlist_queue_changes(void)
{
    const int was = queue_changes;
    queue_changes &= ~PLAYLIST_QUEUE_MOVED;
    return was;
}

void playlist_queue_buffer_cleared(void)
{
    queue_changes = 0;
}

/* The queue goes with the song playing, as iOS's and Spotify's: it is
   always the run of queued songs right after it. Called once the index has
   moved from old by Previous or a song chosen to play:
   - the queue was the queued songs after old; with Previous, old too if it's
     queued, which hasn't left as it does when it's played past;
   - chosen in the queue, the songs above it in it leave, as if skipped;
   - chosen anywhere else, or Previous, the queue moves to right after the
     song playing now, in its order, if the index has a free slot for a copy
     of each song (else it stays where it is), and if every song's path can
     be read (else too, unsaid: this runs on the audio thread at Previous);
   - a queued old song chosen away from has played, and leaves.
   A song moved is a copy after the one playing, a Q: line, and its old
   entry gone, a D: line. They are synced once, after all of them: a reset
   before that finds the list as it was. */
static void queue_follow_unlocked(struct playlist_info *playlist, int old,
                                  bool chosen)
{
    const int now = playlist->index;
    if (old < 0 || old >= playlist->amount || now < 0
        || now >= playlist->amount || old == now)
        return;
    const bool old_queued = playlist->indices[old] & PLAYLIST_QUEUED;
    const int old_r = rotate_index(playlist, old);
    const int start = old_r + (old_queued && !chosen ? 0 : 1);
    int count = 0;
    while (start + count < playlist->amount
           && (playlist->indices[unrotate_index(playlist, start + count)]
               & PLAYLIST_QUEUED))
        count++;
    const bool drop_old = chosen && old_queued;
    const int now_r = rotate_index(playlist, now);
    bool changed = false;

    sync_held = playlist;
    if (now_r >= start && now_r < start + count)
    {
        /* the songs above the one chosen, then the old one, from the
           furthest: each leaves the places before it as they were */
        for (int r = now_r - 1; r >= start; r--)
            remove_track_unlocked(playlist, unrotate_index(playlist, r), true);
        if (drop_old)
            remove_track_unlocked(playlist, unrotate_index(playlist, old_r), true);
        changed = now_r > start || drop_old;
    }
    else if (count > 0 && now_r + 1 != start
             && playlist->max_playlist_size - playlist->amount >= count)
    {
        /* a copy of each after the one playing, in order; the queue's own
           songs then leave from where they are, past the copies if they
           came before them */
        const bool before = now_r < start;
        int made = 0;
        reads_quiet = true;
        for (; made < count; made++)
        {
            char filename[MAX_PATH];
            const int r = start + made + (before ? made : 0);
            if (get_track_filename(playlist, unrotate_index(playlist, r),
                                   filename, sizeof(filename)) != 0
                || add_track_to_playlist_unlocked(playlist, filename,
                    made ? PLAYLIST_INSERT : PLAYLIST_INSERT_FIRST, true, -1) < 0)
                break;
        }
        reads_quiet = false;
        if (made < count)
        {
            /* a song not read: the copies made leave again, D: lines after
               their Q: lines, and the queue stays where it was */
            for (int i = 0; i < made; i++)
                remove_track_unlocked(playlist, unrotate_index(playlist, now_r + 1),
                                      true);
            changed = made > 0;
            count = 0;
        }
        else
        {
            const int from = before ? start + count : start;
            for (int i = 0; i < count; i++)
                remove_track_unlocked(playlist, unrotate_index(playlist, from),
                                      true);
            changed = true;
        }
        if (drop_old)
        {
            remove_track_unlocked(playlist,
                unrotate_index(playlist, before ? old_r + count : old_r), true);
            changed = true;
        }
    }
    else if (drop_old)
    {
        remove_track_unlocked(playlist, unrotate_index(playlist, old_r), true);
        changed = true;
    }
    sync_held = NULL;
    if (changed)
    {
        sync_control_unlocked(playlist);
        /* a song chosen starts playback afresh, Previous doesn't */
        if (!chosen)
            queue_changes |= PLAYLIST_QUEUE_LEFT | PLAYLIST_QUEUE_MOVED;
    }
}

/*
 * Search for the seek track and set appropriate indices.  Used after shuffle
 * to make sure the current index is still pointing to correct track.
 */
static void find_and_set_playlist_index_unlocked(struct playlist_info* playlist,
                                                 unsigned long seek)
{
    int i;

    /* Set the index to the current song */
    for (i=0; i<playlist->amount; i++)
    {
        if (playlist->indices[i] == seek)
        {
            playlist->index = playlist->first_index = i;

            if (playlist == &current_playlist)
                iap_on_track_playback_index(rotate_index(playlist, playlist->index), true);

            break;
        }
    }
}

static int sort_playlist_unlocked(struct playlist_info* playlist,
                                  bool start_current, bool write);

/*
 * randomly rearrange the array of indices for the playlist.  If start_current
 * is true then update the index to the new index of the current playing track
 */
static int randomise_playlist_unlocked(struct playlist_info* playlist,
                                       unsigned int seed, bool start_current,
                                       bool write)
{
    int count;
    int candidate;
    unsigned long current = playlist->indices[playlist->index];
    int need_reseed = 0;

    /* from the list's own order, as Resume shuffles it: a shuffled one
       shuffled again gave another order than its control file's */
    if (playlist->shuffled != SHUFFLE_OFF)
        sort_playlist_unlocked(playlist, false, false);

    /* If seed is supplied, use it to ensure repeatability */
    if (seed)
        need_reseed = 1;
    else
        seed = prng_newseed();

    srand(seed);

    /* randomise entire indices list */
    for(count = playlist->amount - 1; count >= 0; count--)
    {
        /* the rand is from 0 to RAND_MAX, so adjust to our value range */
        candidate = rand() % (count + 1);

        /* now swap the values at the 'count' and 'candidate' positions */
        unsigned long indextmp = playlist->indices[candidate];
        playlist->indices[candidate] = playlist->indices[count];
        playlist->indices[count] = indextmp;
#ifdef HAVE_DIRCACHE
        if (playlist->dcfrefs_handle)
        {
            struct dircache_fileref *dcfrefs = core_get_data(playlist->dcfrefs_handle);
            struct dircache_fileref dcftmp = dcfrefs[candidate];
            dcfrefs[candidate] = dcfrefs[count];
            dcfrefs[count] = dcftmp;
        }
#endif
    }

    if (start_current)
        find_and_set_playlist_index_unlocked(playlist, current);

    /* indices have been moved so last insert position is no longer valid */
    playlist->last_insert_pos = -1;

    playlist->seed = seed;
    playlist->shuffled = SHUFFLE_SONGS;

    if (write)
    {
        update_control_unlocked(playlist, PLAYLIST_COMMAND_SHUFFLE, seed,
            playlist->first_index, NULL, NULL, NULL);
        sync_order_unlocked(playlist);
    }

    /* Reseed the PRNG if we used a fixed seed */
    if (need_reseed)
        srand(prng_newseed());

    return 0;
}

/*
 * used to sort track indices.  Sort order is as follows:
 * 1. Prepended tracks (in prepend order)
 * 2. Playlist/directory tracks (in playlist order)
 * 3. Inserted/Appended tracks (in insert order)
 */
static int sort_compare_fn(const void* p1, const void* p2)
{
    unsigned long* e1 = (unsigned long*) p1;
    unsigned long* e2 = (unsigned long*) p2;
    unsigned long flags1 = *e1 & PLAYLIST_INSERT_TYPE_MASK;
    unsigned long flags2 = *e2 & PLAYLIST_INSERT_TYPE_MASK;

    if (flags1 == flags2)
        return (*e1 & PLAYLIST_SEEK_MASK) - (*e2 & PLAYLIST_SEEK_MASK);
    else if (flags1 == PLAYLIST_INSERT_TYPE_PREPEND ||
        flags2 == PLAYLIST_INSERT_TYPE_APPEND)
        return -1;
    else if (flags1 == PLAYLIST_INSERT_TYPE_APPEND ||
        flags2 == PLAYLIST_INSERT_TYPE_PREPEND)
        return 1;
    else if (flags1 && flags2)
        return (*e1 & PLAYLIST_SEEK_MASK) - (*e2 & PLAYLIST_SEEK_MASK);
    else
        return *e1 - *e2;
}

/*
 * Sort the array of indices for the playlist. If start_current is true then
 * set the index to the new index of the current song.
 * Also while going to unshuffled mode set the first_index to 0.
 */
static int sort_playlist_unlocked(struct playlist_info* playlist,
                                  bool start_current, bool write)
{
    unsigned long current = playlist->indices[playlist->index];

    if (playlist->amount > 0)
        qsort((void*)playlist->indices, playlist->amount,
            sizeof(playlist->indices[0]), sort_compare_fn);

#ifdef HAVE_DIRCACHE
    /** We need to re-check the song names from disk because qsort can't
     * sort two arrays at once :/
     * FIXME: Please implement a better way to do this. */
    dc_init_filerefs(playlist, 0, playlist->max_playlist_size);
#endif

    if (start_current)
        find_and_set_playlist_index_unlocked(playlist, current);

    /* indices have been moved so last insert position is no longer valid */
    playlist->last_insert_pos = -1;
    playlist->shuffled = SHUFFLE_OFF;

    if (write && playlist->control_fd >= 0)
    {
        playlist->first_index = 0;
        update_control_unlocked(playlist, PLAYLIST_COMMAND_UNSHUFFLE,
            playlist->first_index, -1, NULL, NULL, NULL);
        sync_order_unlocked(playlist);
    }

    return 0;
}

/* An album shuffle's room: 8 bytes a track for its key, then the paths'
   buffers and a window on the playlist's file. On the iPod the current
   playlist's dircache references, reset after: music may be playing, so
   nothing is allocated. */
#ifdef HAVE_DIRCACHE
#define ALBUMS_ROOM_ENTRY sizeof(struct dircache_fileref)
#else
#define ALBUMS_ROOM_ENTRY 12
static int albums_room_handle;
#endif
static int indices_handle;

static int albums_room(const struct playlist_info *playlist)
{
#ifdef HAVE_DIRCACHE
    return playlist->dcfrefs_handle;
#else
    return playlist == &current_playlist ? albums_room_handle : 0;
#endif
}

/* a part of a playlist's file, the control file or a list's index, read once
   for the tracks whose lines or words are in it: sorted, they come in their
   file's order */
struct lines_window
{
    char *buf;
    size_t size;
    int fd;
    off_t start;
    ssize_t len;
    bool to_end; /* the file ends in it */
};

/* The file's bytes from seek, *at, max of them or fewer at its end: how
   many, or < 0 */
static ssize_t window_at(struct lines_window *w, int fd, off_t seek,
                         size_t max, const char **at)
{
    if (fd != w->fd || seek < w->start || seek >= w->start + w->len
        || (!w->to_end && seek + (off_t)max > w->start + w->len))
    {
        const off_t start = seek - seek % 512;
        w->fd = -1;
        if (lseek(fd, start, SEEK_SET) != start)
            return -1;
        w->len = read(fd, w->buf, w->size);
        if (w->len <= seek - start)
            return -1;
        w->fd = fd;
        w->start = start;
        w->to_end = (size_t)w->len < w->size;
    }
    *at = w->buf + (seek - w->start);
    return MIN((size_t)(w->start + w->len - seek), max);
}

/* The line of the track at seek, up to max bytes of it, into line: its
   length, or < 0 */
static ssize_t window_line(struct lines_window *w, int fd, off_t seek,
                           char *line, size_t max)
{
    const char *at;
    const ssize_t have = window_at(w, fd, seek, max, &at);
    ssize_t len = 0;
    if (have < 0)
        return -1;
    while (len < have && at[len] != '\n' && at[len] != '\r')
        len++;
    memcpy(line, at, len);
    return len;
}

/* The keys Updating Library made, for the tracks of a list's playlist: the
   database's entries' (tagtree_album_keys_read()), and the list's index
   (tagtree_list_index_open()), which has each song's place in the playlist's
   file and its entry. Read, a key is the one made of the track's path. */
struct prepared_keys
{
    int fd;                         /* the index, -1 without the keys */
    int count, next;                /* its songs; the first the place may be of */
    off_t places;                   /* where they are in it, the entries after */
    struct lines_window place, entry;
    const struct album_key *keys;
    int entries;
};
#define PREPARED_WINDOW 4096

/* Out of the room at *buf, which it leaves the rest of, at least floor */
static void prepared_keys_open(struct prepared_keys *k, const char *file,
                               char **buf, size_t *size, size_t floor)
{
    char *at = *buf;
    size_t left = *size;
    struct album_key *keys;
    k->fd = -1;
    if (left < 2 * PREPARED_WINDOW + floor + 128)
        return;
    /* on the disk's own boundary, as the lines' window, and the keys' */
    ALIGN_BUFFER(at, left, sizeof(uint64_t));
    STORAGE_ALIGN_BUFFER(at, left);
    const int fd = tagtree_list_index_open(file, &k->count);
    if (fd < 0)
        return;
    k->places = lseek(fd, 0, SEEK_CUR);
    k->next = 0;
    k->place = (struct lines_window){ .buf = at, .size = PREPARED_WINDOW, .fd = -1 };
    k->entry = k->place;
    k->entry.buf += PREPARED_WINDOW;
    at += 2 * PREPARED_WINDOW;
    left -= 2 * PREPARED_WINDOW + floor;
    k->entries = tagtree_album_keys_read(at, left, &keys);
    if (k->places < 0 || k->entries <= 0)
    {
        close(fd);
        return;
    }
    k->keys = keys;
    k->fd = fd;
    left += floor - ((char *)(keys + k->entries) - at);
    *buf = (char *)(keys + k->entries);
    *size = left;
}

/* the key of the track at seek in the playlist's file: false without one */
static bool prepared_key(struct prepared_keys *k, uint32_t seek,
                         uint32_t *album, unsigned int *order)
{
    const char *at;
    uint32_t place = 0;
    int32_t id;
    for (; k->next < k->count; k->next++)
    {
        if (window_at(&k->place, k->fd, k->places + k->next * sizeof(place),
                      sizeof(place), &at) != sizeof(place))
            break;
        memcpy(&place, at, sizeof(place));
        if (place >= seek)
            break;
    }
    if (k->next >= k->count || place != seek)
        return false;
    if (window_at(&k->entry, k->fd,
                  k->places + ((off_t)k->count + k->next) * sizeof(id),
                  sizeof(id), &at) != sizeof(id))
    {
        /* not read: the tracks after it aren't looked for */
        k->count = 0;
        return false;
    }
    memcpy(&id, at, sizeof(id));
    k->next++;
    if (id < 0 || id >= k->entries || !k->keys[id].known)
        return false;
    *album = k->keys[id].album;
    *order = k->keys[id].order;
    return true;
}

static uint32_t mix32(uint32_t h)
{
    h ^= h >> 16;
    h *= 0x85ebca6bu;
    h ^= h >> 13;
    h *= 0xc2b2ae35u;
    return h ^ (h >> 16);
}

static int compare_album_keys(const void *a, const void *b)
{
    const uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return (x > y) - (x < y);
}

/*
 * The playlist by albums: each album's tracks together, by disc and track,
 * the albums in the order the seed and their names give. A track without an
 * album, or outside the database, is of its folder's. With start_current the
 * track playing stays, its album the first.
 */
static int randomise_albums_unlocked(struct playlist_info* playlist,
                                     unsigned int seed, bool start_current,
                                     bool write)
{
    const int amount = playlist->amount;
    const int handle = albums_room(playlist);
    const size_t paths = 3 * (MAX_PATH + 1);
    const size_t room = playlist->max_playlist_size * ALBUMS_ROOM_ENTRY;
    const size_t keys_size = amount * sizeof(uint64_t) + paths;
    /* a track's place is 16 bits of its key; the window, two sectors once
       it is aligned */
    if (handle <= 0 || amount > 0xffff
        || room < keys_size + 2 * 512 + 32)
        return randomise_playlist_unlocked(playlist, seed, start_current, write);
    if (amount <= 0)
        return 0;

    const unsigned long current = playlist->indices[playlist->index];
    /* always from the list's own order, as Resume makes it */
    sort_playlist_unlocked(playlist, false, false);
    while (!seed)
        seed = prng_newseed();
    const uint32_t salt = mix32(seed);

    cpu_boost(true);
    if (playlist == &current_playlist)
        core_pin(indices_handle);
    uint64_t *keys = core_get_data_pinned(handle);
    char *path = (char *)(keys + amount);
    char *line = path + MAX_PATH + 1, *temp = line + MAX_PATH + 1;
    struct lines_window w = {
        .buf = (char *)keys + keys_size, .size = room - keys_size, .fd = -1,
    };
    struct prepared_keys prepared = { .fd = -1 };
    /* where reading them is less than making the tracks' */
    if (amount >= tagcache_entry_count() / 16)
        prepared_keys_open(&prepared, playlist->filename, &w.buf, &w.size,
                           2 * 512 + 32);
    /* on the disk's own boundary, or the iPod reads into it without DMA */
    STORAGE_ALIGN_BUFFER(w.buf, w.size);
    w.size = MIN(w.size & ~511u, 16u * 1024);
    const off_t control_at = playlist->control_fd >= 0
                             ? lseek(playlist->control_fd, 0, SEEK_CUR) : -1;
    int current_at = -1;
    for (int p = 0; p < amount; p++)
    {
        const unsigned long index = playlist->indices[p];
        const bool control = index & PLAYLIST_INSERT_TYPE_MASK;
        uint32_t album = 0;
        unsigned int order = 0;
        if (index == current)
            current_at = p;
        /* as made below, of its path */
        const bool made = !control && prepared.fd >= 0
                          && prepared_key(&prepared, index & PLAYLIST_SEEK_MASK,
                                          &album, &order);
        const int fd = made ? -1 : control ? playlist->control_fd
                                           : pl_open_playlist(playlist);
        ssize_t len = fd < 0 ? -1 : window_line(&w, fd, index & PLAYLIST_SEEK_MASK,
                                                line, MAX_PATH);
        if (len > 0)
        {
            line[len] = '\0';
            if (!control && !playlist->utf8)
                convert_m3u_name(line, len, MAX_PATH + 1, temp);
            len = format_track_path(path, line, MAX_PATH, playlist->filename,
                                    playlist->dirlen);
        }
        if (len > 0 && !tagcache_album_key(path, &album, &order))
        {
            /* its folder */
            const char *end = strrchr(path, '/');
            album = 2166136261u;
            for (const char *c = path; end && c < end; c++)
                album = (album ^ (unsigned char)*c) * 16777619u;
        }
        keys[p] = (uint64_t)mix32(album ^ salt) << 32 | order << 16 | p;
        if ((p & 63) == 63)
            yield();
    }
    if (control_at >= 0)
        lseek(playlist->control_fd, control_at, SEEK_SET);
    if (prepared.fd >= 0)
        close(prepared.fd);

    qsort(keys, amount, sizeof(*keys), compare_album_keys);
    int first = 0;
    uint32_t rank = keys[0] >> 32;
    for (int i = 0; i < amount; i++)
    {
        const int p = keys[i] & 0xffff;
        if ((uint32_t)(keys[i] >> 32) != rank)
        {
            rank = keys[i] >> 32;
            first = i;
        }
        if (start_current && p == current_at)
        {
            playlist->index = i;
            playlist->first_index = first;
        }
        keys[i] = playlist->indices[p];
    }
    for (int i = 0; i < amount; i++)
        playlist->indices[i] = keys[i];
    core_put_data_pinned(keys);
    if (playlist == &current_playlist)
        core_unpin(indices_handle);
    /* the room is the references' again */
    dc_init_filerefs(playlist, 0, playlist->max_playlist_size);
    cpu_boost(false);

    if (start_current && playlist == &current_playlist)
        iap_on_track_playback_index(rotate_index(playlist, playlist->index), true);

    playlist->last_insert_pos = -1;
    playlist->seed = seed;
    playlist->shuffled = SHUFFLE_ALBUMS;

    if (write)
    {
        update_control_unlocked(playlist, PLAYLIST_COMMAND_SHUFFLE, seed,
            playlist->first_index, "A", NULL, NULL);
        sync_order_unlocked(playlist);
    }

    return 0;
}

/* Calculate how many steps we have to really step when skipping entries
 * marked as bad.
 */
static int calculate_step_count(const struct playlist_info *playlist, int steps)
{
    int i, count, direction;
    int index;
    int stepped_count = 0;

    if (steps < 0)
    {
        direction = -1;
        count = -steps;
    }
    else
    {
        direction = 1;
        count = steps;
    }

    index = playlist->index;
    i = 0;
    do {
        /* Boundary check */
        if (index < 0)
            index += playlist->amount;
        if (index >= playlist->amount)
            index -= playlist->amount;

        /* Check if we found a bad entry. */
        if (playlist->indices[index] & PLAYLIST_STEPPED_OVER)
        {
            steps += direction;
            /* Are all entries bad? */
            if (stepped_count++ > playlist->amount)
                break ;
        }
        else
            i++;

        index += direction;
    } while (i <= count);

    return steps;
}

/*
 * returns the index of the track that is "steps" away from current playing
 * track.
 */
static int get_next_index(const struct playlist_info* playlist, int steps,
                          int repeat_mode)
{
    int current_index = playlist->index;
    int next_index    = -1;

    if (playlist->amount <= 0)
        return -1;

    if (repeat_mode == -1)
        repeat_mode = global_settings.repeat_mode;

    if (repeat_mode == REPEAT_SHUFFLE && playlist->amount <= 1)
    {
        repeat_mode = REPEAT_ALL;
    }

    steps = calculate_step_count(playlist, steps);
    switch (repeat_mode)
    {
        case REPEAT_SHUFFLE:
            /* Treat repeat shuffle just like repeat off.  At end of playlist,
               play will be resumed in playlist_next() */
        case REPEAT_OFF:
        {
            current_index = rotate_index(playlist, current_index);
            next_index = current_index+steps;
            if ((next_index < 0) || (next_index >= playlist->amount))
                next_index = -1;
            else
                next_index = (next_index+playlist->first_index) %
                    playlist->amount;

            break;
        }

        case REPEAT_ONE:
#ifdef AB_REPEAT_ENABLE
        case REPEAT_AB:
#endif
            next_index = current_index;
            break;

        case REPEAT_ALL:
        default:
        {
            next_index = (current_index+steps) % playlist->amount;
            while (next_index < 0)
                next_index += playlist->amount;

            if (steps >= playlist->amount)
            {
                int i, index;

                index = next_index;
                next_index = -1;

                /* second time around so skip the queued files */
                for (i=0; i<playlist->amount; i++)
                {
                    if (playlist->indices[index] & PLAYLIST_QUEUED)
                        index = (index+1) % playlist->amount;
                    else
                    {
                        next_index = index;
                        break;
                    }
                }
            }
            break;
        }
    }

    /* No luck if the whole playlist was bad. */
    if (next_index < 0 || next_index >= playlist->amount ||
        playlist->indices[next_index] & PLAYLIST_STEPPED_OVER)
        return -1;

    return next_index;
}

#ifdef HAVE_DIRCACHE
/**
 * Thread to update filename pointers to dircache on background
 * without affecting playlist load up performance.
 */
#define DC_SCAN_MAX 500 /* tracks */

static void dc_thread_playlist(void)
{
    struct queue_event ev;
    static char tmp[MAX_PATH+1];

    struct playlist_info *playlist = &current_playlist;
    struct dircache_fileref *dcfrefs;
    int index;

    /* Thread starts out stopped */
    long sleep_time = TIMEOUT_BLOCK;
    int stop_count = 1;
    bool is_dirty = false;

    while (1)
    {
        queue_wait_w_tmo(&playlist_queue, &ev, sleep_time);

        switch (ev.id)
        {
            case PLAYLIST_DC_SCAN_START:
                if (ev.data)
                    is_dirty = true;

                stop_count--;
                if (is_dirty && stop_count == 0)
                {
                    /* Start the background scanning after either the disk
                     * spindown timeout or 5s, whichever is less */
                    sleep_time = 5 * HZ;
#ifdef HAVE_DISK_STORAGE
                    if (global_settings.disk_spindown > 1 &&
                        global_settings.disk_spindown <= 5)
                        sleep_time = (global_settings.disk_spindown - 1) * HZ;
#endif
                }
                break;

            case PLAYLIST_DC_SCAN_STOP:
                stop_count++;
                sleep_time = TIMEOUT_BLOCK;
                queue_reply(&playlist_queue, 0);
                break;

            case SYS_TIMEOUT:
            {
                /* Nothing to do if there are no dcfrefs or tracks. Nor for a
                   long playlist: a track's name is read from the file when
                   it comes up, which is quick, while the scan reads every
                   name and holds the file system for seconds, which slowed
                   loading tracks on the iPod. */
                if (!playlist->dcfrefs_handle || playlist->amount <= 0
                    || playlist->amount > DC_SCAN_MAX)
                {
                    is_dirty = false;
                    sleep_time = TIMEOUT_BLOCK;
                    logf("%s: nothing to scan", __func__);
                    break;
                }

                /* Retry at a later time if the dircache is not ready */
                struct dircache_info info;
                dircache_get_info(&info);
                if (info.status != DIRCACHE_READY)
                {
                    logf("%s: dircache not ready", __func__);
                    break;
                }

                logf("%s: scan start", __func__);
#ifdef LOGF_ENABLE
                long scan_start_tick = current_tick;
#endif

                trigger_cpu_boost();
                dcfrefs = core_get_data_pinned(playlist->dcfrefs_handle);

                for (index = 0; index < playlist->amount; index++)
                {
                    /* Process only pointers that are superficially stale. */
                    if (dircache_search(DCS_FILEREF, &dcfrefs[index], NULL) > 0)
                        continue;

                    /* Bail out if a command needs servicing. */
                    if (!queue_empty(&playlist_queue))
                    {
                        logf("%s: scan interrupted", __func__);
                        break;
                    }

                    /* Load the filename from playlist file. */
                    if (get_track_filename(playlist, index, tmp, sizeof(tmp)) != 0)
                        break;

                    /* Obtain the dircache file entry cookie. */
                    dircache_search(DCS_CACHED_PATH | DCS_UPDATE_FILEREF,
                                    &dcfrefs[index], tmp);

                    /* And be on background so user doesn't notice any delays. */
                    yield();
                }

                /* If we indexed the whole playlist without being interrupted
                 * then there are no dirty references; go to sleep. */
                if (index == playlist->amount)
                {
                    is_dirty = false;
                    sleep_time = TIMEOUT_BLOCK;
                    logf("%s: scan complete", __func__);
                }

                core_put_data_pinned(dcfrefs);
                cancel_cpu_boost();

                logf("%s: %ld ticks", __func__, current_tick - scan_start_tick);
                break;
            }

            case SYS_USB_CONNECTED:
                usb_acknowledge(SYS_USB_CONNECTED_ACK, ev.data);
                usb_wait_for_disconnect(&playlist_queue);
                break;
        }
    }
}
#endif

/*
 * Allocate a temporary buffer for loading playlists
 */
static int alloc_tempbuf(size_t* buflen)
{
    /* request a reasonable size first */
    int handle = core_alloc_ex(PLAYLIST_LOAD_BUFLEN, &buflib_ops_locked);
    if (handle > 0)
    {
        *buflen = PLAYLIST_LOAD_BUFLEN;
        return handle;
    }

    /* otherwise, try being unreasonable */
    return core_alloc_maximum(buflen, &buflib_ops_locked);
}

/*
 * Need no movement protection since all 3 allocations are not passed to
 * other functions which can yield().
 */
static int move_callback(int handle, void* current, void* new)
{
    (void)handle;
    struct playlist_info* playlist = &current_playlist;
    if (current == playlist->indices)
        playlist->indices = new;
    return BUFLIB_CB_OK;
}


static struct buflib_callbacks ops = {
    .move_callback = move_callback,
    .shrink_callback = NULL,
};

/******************************************************************************/
/******************************************************************************/
/* ************************************************************************** */
/* * PUBLIC INTERFACE FUNCTIONS * *********************************************/
/* ************************************************************************** */
/******************************************************************************/
/******************************************************************************/
/*
 * Initialize playlist entries at startup
 */
void playlist_init(void)
{
    int handle;
    struct playlist_info* playlist = &current_playlist;
    mutex_init(&current_playlist.mutex);
    mutex_init(&on_disk_playlist.mutex);

    strmemccpy(current_playlist.control_filename, PLAYLIST_CONTROL_FILE,
               sizeof(current_playlist.control_filename));

    strmemccpy(on_disk_playlist.control_filename, PLAYLIST_CONTROL_FILE ".tmp",
               sizeof(on_disk_playlist.control_filename));

    current_playlist.fd = -1;
    on_disk_playlist.fd = -1;
    current_playlist.control_fd = -1;
    on_disk_playlist.control_fd = -1;
#ifdef HAVE_TAGCACHE
    /* the library's songs, if more: sized here, before music can play */
    playlist->max_playlist_size =
        tagcache_playlist_room(global_settings.max_files_in_playlist,
                               sizeof(*playlist->indices) + ALBUMS_ROOM_ENTRY);
#else
    playlist->max_playlist_size = global_settings.max_files_in_playlist;
#endif

    handle = core_alloc_ex(playlist->max_playlist_size * sizeof(*playlist->indices), &ops);
    indices_handle = handle;
    playlist->indices = core_get_data(handle);

    empty_playlist_unlocked(playlist, true);

#ifdef HAVE_DIRCACHE
    playlist->dcfrefs_handle = core_alloc(
        playlist->max_playlist_size * sizeof(struct dircache_fileref));
    dc_init_filerefs(playlist, 0, playlist->max_playlist_size);

    unsigned int playlist_thread_id =
        create_thread(dc_thread_playlist, playlist_stack, sizeof(playlist_stack),
                      0, dc_thread_playlist_name IF_PRIO(, PRIORITY_BACKGROUND)
                      IF_COP(, CPU));

    queue_init(&playlist_queue, true);
    queue_enable_queue_send(&playlist_queue,
                            &playlist_queue_sender_list, playlist_thread_id);

    dc_thread_start(&current_playlist, false);
#else
    albums_room_handle = core_alloc(playlist->max_playlist_size * ALBUMS_ROOM_ENTRY);
#endif /* HAVE_DIRCACHE */
}

/*
 * Clean playlist at shutdown
 */
/* The track to resume as USB came, while its name could be read: after USB the
   control file is shut, and a track put in a list from it can't be */
static char resume_path[MAX_PATH];

void playlist_shutdown(void)

{
    /*BugFix we need to save resume info first */
    /*if (usb_detect() == USB_INSERTED)*/
    audio_stop();
    struct playlist_info* playlist = &current_playlist;
    /* its name while it can be read, for playlist_resume_gone(); after USB
       without a resume since, the control file is shut, and the name is the
       one before. With no list loaded since the boot, the one the status
       keeps: the track gone over USB is then seen without Resume Playback */
    char name[MAX_PATH];
    const char *kept;
    if (playlist->control_fd >= 0 && global_status.resume_index >= 0
        && get_track_filename(playlist, global_status.resume_index,
                              name, sizeof(name)) == 0)
        strmemccpy(resume_path, name, sizeof(resume_path));
    else if (playlist->control_fd < 0 && (kept = playlist_resume_file()))
        strmemccpy(resume_path, kept, sizeof(resume_path));
    playlist_write_lock(playlist);
    logf("Closing Control %s", __func__);
    pl_close_playlist(playlist);
    if (playlist->control_fd >= 0)
        pl_close_control(playlist);

    playlist_write_unlock(playlist);
}

/* returns number of tracks in playlist (includes queued/inserted tracks) */
int playlist_amount_ex(const struct playlist_info* playlist)
{
    if (!playlist)
        playlist = &current_playlist;

    return playlist->amount;
}

/* returns number of tracks in current playlist */
int playlist_amount(void)
{
    return playlist_amount_ex(NULL);
}

/* Return desired index buffer size for loading a playlist from disk,
 * as determined by the user's 'max files in playlist' setting.
 *
 * Buffer size is constrained by given max_sz.
 */
size_t playlist_get_index_bufsz(size_t max_sz)
{
    size_t index_buffer_size = (current_playlist.max_playlist_size *
                                sizeof(*on_disk_playlist.indices));

    return index_buffer_size > max_sz ? max_sz : index_buffer_size;
}

/*
 * Load a playlist off disk for viewing/editing.
 * This will close a previously loaded playlist and its control file,
 * if one has been left open.
 *
 * The index_buffer is used to store playlist indices. If no index buffer is
 * provided, the current playlist's index buffer is shared.
 * FIXME: When using the shared buffer, you must ensure that playback is
 *        stopped and that no other playlist will be started while this
 *        one is loaded. The current playlist's indices will be trashed!
 *
 * The temp_buffer (if not NULL) is used as a scratchpad when loading indices.
 */
struct playlist_info* playlist_load(const char* dir, const char* file,
                                    void* index_buffer, int index_buffer_size,
                                    void* temp_buffer, int temp_buffer_size)
{
    struct playlist_info* playlist = &on_disk_playlist;
    if (index_buffer)
    {
        int num_indices = index_buffer_size / sizeof(*playlist->indices);

        if (num_indices > current_playlist.max_playlist_size)
            num_indices = current_playlist.max_playlist_size;

        playlist->max_playlist_size = num_indices;
        playlist->indices = index_buffer;
    }
    else
    {
        playlist->max_playlist_size = current_playlist.max_playlist_size;
        playlist->indices = current_playlist.indices;
        current_playlist.started = false;
        resumed = false; /* its indices are this one's from here */
    }

    new_playlist_unlocked(playlist, dir, file);

    /* load the playlist file */
    if (file)
        add_indices_to_playlist(playlist, temp_buffer, temp_buffer_size);

    return playlist;
}

/*
 * Create new (current) playlist
 */
int playlist_create(const char *dir, const char *file)
{
    struct playlist_info* playlist = &current_playlist;
    int status = 0;
    size_t buflen = 0;
    int handle = 0;

    dc_thread_stop(playlist);

    /* Allocate before taking the lock, as playlist_resume() does: making
     * room can stop playback, which takes the lock to save the resume
     * point. */
    if (file)
        handle = alloc_tempbuf(&buflen);

    playlist_write_lock(playlist);

    new_playlist_unlocked(playlist, dir, file);

    if (file)
    {
        if (handle > 0)
        {
            /* align for faster load times */
            void* buf = core_get_data(handle);
            STORAGE_ALIGN_BUFFER(buf, buflen);
            buflen = ALIGN_DOWN(buflen, 512); /* to avoid partial sector I/O */
            /* load the playlist file */
            add_indices_to_playlist(playlist, buf, buflen);
            core_free(handle);
        }
        else
        {
            /* should not happen -- happens if plugin takes audio buffer */
            splashf(HZ * 2, "%s(): OOM", __func__);
            status = -1;
        }
    }

    playlist_write_unlock(playlist);
    dc_thread_start(playlist, true);

    return status;
}

/* As playlist_create() for a file whose tracks' places are already known, which
   spares reading it: 13000 songs took over a second */
int playlist_create_indexed(const char *dir, const char *file,
                            const uint32_t *offsets, int count)
{
    struct playlist_info* playlist = &current_playlist;
    int status = 0;

    if (count > playlist->max_playlist_size)
        return -1;

    dc_thread_stop(playlist);
    playlist_write_lock(playlist);

    new_playlist_unlocked(playlist, dir, file);
    pl_close_playlist(playlist);
    if (pl_open_playlist(playlist) < 0)
        status = -1;
    else
    {
        for (int i = 0; i < count; i++)
            playlist->indices[i] = offsets[i];
        dc_init_filerefs(playlist, 0, count);
        playlist->amount = count;
    }

    playlist_write_unlock(playlist);
    dc_thread_start(playlist, true);

    return status;
}

/* The same with the places in an open file, for when no buffer can be spared */
int playlist_create_from_index(const char *dir, const char *file, int fd,
                               int count)
{
    struct playlist_info* playlist = &current_playlist;
    int status = 0;

    if (count > playlist->max_playlist_size)
        return -1;

    dc_thread_stop(playlist);
    playlist_write_lock(playlist);

    new_playlist_unlocked(playlist, dir, file);
    pl_close_playlist(playlist);
    if (pl_open_playlist(playlist) < 0)
        status = -1;
    else
    {
        uint32_t offsets[256];
        int have = 0;
        /* in one read where the places are of that size, not the simulator's */
        if (sizeof(*playlist->indices) == sizeof(uint32_t))
        {
            const ssize_t bytes = count * sizeof(uint32_t);
            core_pin(indices_handle);
            if (read(fd, playlist->indices, bytes) != bytes)
                status = -1;
            core_unpin(indices_handle);
            have = count;
        }
        while (have < count && status == 0)
        {
            int n = MIN(count - have, (int)ARRAYLEN(offsets));
            ssize_t bytes = n * sizeof(uint32_t);
            if (read(fd, offsets, bytes) != bytes)
                status = -1;
            else
            {
                for (int i = 0; i < n; i++)
                    playlist->indices[have + i] = offsets[i];
                have += n;
            }
        }
        if (status == 0)
        {
            dc_init_filerefs(playlist, 0, count);
            playlist->amount = count;
        }
    }

    playlist_write_unlock(playlist);
    dc_thread_start(playlist, true);

    return status;
}

/* The place in the current playlist of the track at seek in its file, if it
   is that file of count tracks as it was loaded: none added or queued, none
   moved or removed by hand, none skipped for failing to load, and in the
   file's order. -1 if not. Then playing another of them needn't load the file
   again, which writes the control file anew. Shuffled, it would be shuffled
   again, and resume, which shuffles the file's order, would give another. */
int playlist_place_of(const char *dir, const char *file, int count,
                      unsigned long seek)
{
    struct playlist_info* playlist = &current_playlist;
    const size_t dirlen = strlen(dir);
    char name[MAX_PATH];
    snprintf(name, sizeof(name), "%s%s%s", dir,
             dirlen && dir[dirlen - 1] == '/' ? "" : "/", file);
    int place = -1;

    playlist_write_lock(playlist);
    if (playlist->amount == count && playlist->control_created
        && playlist->shuffled == SHUFFLE_OFF
        && !(playlist->flags & PLAYLIST_FLAG_MODIFIED)
        && !strcmp(playlist->filename, name))
    {
        unsigned long last = 0;
        for (int i = 0; i < count; i++)
        {
            const unsigned long index = playlist->indices[i];
            const unsigned long at = index & PLAYLIST_SEEK_MASK;
            if ((index & (PLAYLIST_INSERT_TYPE_MASK | PLAYLIST_QUEUED
                          | PLAYLIST_STEPPED_OVER))
                || at < last)
            {
                place = -1;
                break;
            }
            if (at == seek)
                place = i;
            last = at;
        }
    }
    playlist_write_unlock(playlist);
    return place;
}

/* Returns false if 'steps' is out of bounds, else true */
bool playlist_check(int steps)
{
    struct playlist_info* playlist = &current_playlist;

    /* always allow folder navigation */
    if (global_settings.next_folder && playlist_allow_dirplay(playlist))
        return true;

    int index = get_next_index(playlist, steps, -1);

    if (index < 0 && steps >= 0 && global_settings.repeat_mode == REPEAT_SHUFFLE)
        index = get_next_index(playlist, steps, REPEAT_ALL);

    return (index >= 0);
}

/*
 * Close files and delete control file for non-current playlist.
 */
void playlist_close(struct playlist_info* playlist)
{
    if (!playlist)
        return;

    playlist_write_lock(playlist);

    pl_close_playlist(playlist);
    pl_close_control(playlist);

    if (playlist->control_created)
    {
        remove(playlist->control_filename);
        playlist->control_created = false;
    }

    playlist_write_unlock(playlist);
}

/*
 * Delete track at specified index.
 */
int playlist_delete(struct playlist_info* playlist, int index)
{
    int result = 0;

    if (!playlist)
        playlist = &current_playlist;

    dc_thread_stop(playlist);
    playlist_write_lock(playlist);

    if (check_control(playlist) < 0)
    {
        notify_control_access_error();
        result = -1;
        goto out;
    }

    result = remove_track_unlocked(playlist, index, true);

out:
    playlist_write_unlock(playlist);
    dc_thread_start(playlist, false);

    if (result != -1 && (audio_status() & AUDIO_STATUS_PLAY) &&
        playlist->started)
        audio_flush_and_reload_tracks();

    return result;
}

/*
 * Search specified directory for tracks and notify via callback.  May be
 * called recursively.
 */
int playlist_directory_tracksearch(const char* dirname, bool recurse,
                                   int (*callback)(char*, void*),
                                   void* context)
{
    char buf[MAX_PATH+1];
    int result = 0;
    int num_files = 0;
    int i;;
    struct tree_context* tc = tree_get_context();
    struct tree_cache* cache = &tc->cache;
    int old_dirfilter = *(tc->dirfilter);

    if (!callback)
        return -1;

    /* use the tree browser dircache to load files */
    *(tc->dirfilter) = SHOW_ALL;

    if (ft_load(tc, dirname) < 0)
    {
        splash(HZ*2, ID2P(LANG_PLAYLIST_DIRECTORY_ACCESS_ERROR));
        *(tc->dirfilter) = old_dirfilter;
        return -1;
    }

    num_files = tc->filesindir;

    /* we've overwritten the dircache so tree browser will need to be
       reloaded */
    reload_directory();

    for (i=0; i<num_files; i++)
    {
        /* user abort */
        if (action_userabort(TIMEOUT_NOBLOCK))
        {
            result = -2;
            break;
        }

        struct entry *files = core_get_data(cache->entries_handle);
        if (files[i].attr & ATTR_DIRECTORY)
        {
            if (recurse)
            {
                /* recursively add directories */
                if (path_append(buf, dirname, files[i].name, sizeof(buf))
                        >= sizeof(buf))
                {
                    continue;
                }

                result = playlist_directory_tracksearch(buf, recurse,
                    callback, context);
                if (result < 0)
                    break;

                /* we now need to reload our current directory */
                if(ft_load(tc, dirname) < 0)
                {
                    result = -1;
                    break;
                }

                num_files = tc->filesindir;
                if (!num_files)
                {
                    result = -1;
                    break;
                }
            }
            else
                continue;
        }
        else if ((files[i].attr & FILE_ATTR_MASK) == FILE_ATTR_AUDIO)
        {
            if (path_append(buf, dirname, files[i].name, sizeof(buf))
                    >= sizeof(buf))
            {
                continue;
            }

            if (callback(buf, context) != 0)
            {
                result = -1;
                break;
            }

            /* let the other threads work */
            yield();
        }
    }

    /* restore dirfilter */
    *(tc->dirfilter) = old_dirfilter;

    return result;
}


struct playlist_info *playlist_get_current(void)
{
    return &current_playlist;
}

/* Returns index of current playing track for display purposes.  This value
   should not be used for resume purposes as it doesn't represent the actual
   index into the playlist */
int playlist_get_display_index(void)
{
    struct playlist_info* playlist = &current_playlist;

    /* first_index should always be index 0 for display purposes */
    int index = rotate_index(playlist, playlist->index);

    return (index+1);
}

/* the crc32 of a track's filename, as the resume point has it */
static unsigned int filename_crc32(const char *filename)
{
    const char *basename;
#ifdef HAVE_MULTIVOLUME
    /* remove the volume identifier it might change just use the relative part*/
    path_strip_volume(filename, &basename, false);
    if (basename == NULL)
#endif
        basename = filename;
    NOTEF("%s: %s", __func__, basename);
    return crc_32(basename, strlen(basename), -1);
}

/* returns the crc32 of the filename of the track at the specified index */
unsigned int playlist_get_filename_crc32(struct playlist_info *playlist,
                                         int index)
{
    char filename[MAX_PATH]; /* path name of mp3 file */
    if (!playlist)
        playlist = &current_playlist;

    if (get_track_filename(playlist, index, filename, sizeof(filename)) != 0)
        return -1;

    return filename_crc32(filename);
}

/* The resume point's crc32, for the track at index of the current playlist,
   and its filename kept with it in the status: after a boot the playlist
   isn't loaded until it's resumed, and the menus show that track's cover.
   Both of one read of the name; neither if it can't be read. */
static unsigned int resume_point_crc32(int index)
{
    char filename[MAX_PATH];
    unsigned int crc = -1;
    if (get_track_filename(&current_playlist, index, filename,
                           sizeof(filename)) != 0)
        filename[0] = '\0';
    else
        crc = filename_crc32(filename);
    strmemccpy(global_status.resume_file, filename,
               sizeof(global_status.resume_file));
    return crc;
}

const char *playlist_resume_file(void)
{
    const char *file = global_status.resume_file;
    if (global_status.resume_index < 0 || !file[0]
        || filename_crc32(file) != global_status.resume_crc32)
        return NULL;
    return file;
}

/* returns index of first track in playlist */
int playlist_get_first_index(const struct playlist_info* playlist)
{
    if (!playlist)
        playlist = &current_playlist;

    return playlist->first_index;
}

/* returns the playlist filename */
char *playlist_get_name(const struct playlist_info* playlist, char *buf,
                        int buf_size)
{
    if (!playlist)
        playlist = &current_playlist;

    strmemccpy(buf, playlist->filename, buf_size);

    if (!buf[0])
        return NULL;

    return buf;
}

/* Get resume info for current playing song.  If return value is -1 then
   settings shouldn't be saved. */
int playlist_get_resume_info(int *resume_index)
{
    struct playlist_info* playlist = &current_playlist;

    return (*resume_index = playlist->index);
}

/* returns shuffle seed of playlist */
int playlist_get_seed(const struct playlist_info* playlist)
{
    if (!playlist)
        playlist = &current_playlist;

    return playlist->seed;
}

bool playlist_resume_gone(void)
{
    if (!resume_path[0] || file_exists(resume_path))
        return false;
    resume_path[0] = '\0';
    return true;
}

/* The first track of the current playlist from index on, going round, whose
   file is still on the disk; *known false when a name couldn't be read or
   looking took too long, nothing to be made of it then */
static int first_present(int index, bool *known)
{
    struct playlist_info *playlist = &current_playlist;
    char filename[MAX_PATH];
    const long until = current_tick + 2 * HZ;
    *known = false;
    for (int i = 0; i < playlist->amount; i++)
    {
        if (TIME_AFTER(current_tick, until))
            return -1; /* as it is then: the audio skips those gone */
        const int at = (index + i) % playlist->amount;
        if (get_track_filename(playlist, at, filename, sizeof(filename)) != 0)
            return -1; /* not taken for gone */
        if (file_exists(filename))
        {
            *known = true;
            return at;
        }
        if ((i & 31) == 31)
            yield();
    }
    *known = true;
    return -1;
}

void playlist_check_resume(void)
{
    struct playlist_info *playlist = &current_playlist;
    /* not with the control file shut, as by USB during the load: the list
       may be part of it */
    if (audio_status() || playlist->control_fd < 0)
        return;
    bool known = true;
    /* none at all, as when its playlist file is gone */
    int index = -1;
    if (playlist->amount > 0)
        index = first_present(MAX(global_status.resume_index, 0), &known);
    if (!known)
        return;
    if (index < 0)
    {
        /* nothing to resume: let go of, its control file too, as Resume
           Playback otherwise stayed in the main menu, playing nothing */
        dc_thread_stop(playlist);
        playlist_write_lock(playlist);
        empty_playlist_unlocked(playlist, true);
        remove(playlist->control_filename);
        playlist_write_unlock(playlist);
        dc_thread_start(playlist, false);
        global_status.resume_index = -1;
        global_status.resume_file[0] = '\0';
        global_status.resume_elapsed = 0;
        global_status.resume_offset = 0;
        status_save(false);
    }
    else if (global_status.resume_index >= 0
             && index != global_status.resume_index)
    {
        /* the track played gone: the next one there, from its start */
        global_status.resume_index = index;
        global_status.resume_crc32 = resume_point_crc32(index);
        global_status.resume_elapsed = 0;
        global_status.resume_offset = 0;
        status_save(false);
    }
}

/* Fills info structure with information about track at specified index.
   Returns 0 on success and -1 on failure */
int playlist_get_track_info(struct playlist_info* playlist, int index,
                            struct playlist_track_info* info)
{
    if (!playlist)
        playlist = &current_playlist;

    if (get_track_filename(playlist, index,
                           info->filename, sizeof(info->filename)) != 0)
        return -1;

    info->attr = 0;

    if (playlist->indices[index] & PLAYLIST_INSERT_TYPE_MASK)
    {
        if (playlist->indices[index] & PLAYLIST_QUEUED)
            info->attr |= PLAYLIST_ATTR_QUEUED;
        else
            info->attr |= PLAYLIST_ATTR_INSERTED;
    }

    if (playlist->indices[index] & PLAYLIST_SKIPPED)
        info->attr |= PLAYLIST_ATTR_SKIPPED;

    info->index = index;
    info->display_index = rotate_index(playlist, index) + 1;

    return 0;
}

/*
 * initialize an insert context to add tracks to a playlist
 * don't forget to release it when finished adding files
 */
int playlist_insert_context_create(struct playlist_info* playlist,
                                   struct playlist_insert_context *context,
                                   int position, bool queue, bool progress)
{

    if (!playlist)
        playlist = &current_playlist;

    /* Everything release() reads is set before the first way out below,
     * because both of those ways out keep the lock and the caller's only
     * means of giving it back is release(). `initialized` stays false, so
     * release() skips the sync and unlocks. */
    context->playlist = playlist;
    context->initialized = false;
    context->count = 0;
    context->progress = progress;
    context->count_langid = queue ? LANG_PLAYLIST_QUEUE_COUNT
                                  : LANG_PLAYLIST_INSERT_COUNT;

    dc_thread_stop(playlist);
    playlist_write_lock(playlist);

    if (check_control(playlist) < 0)
    {
        notify_control_access_error();
        return -1;
    }

    if (position == PLAYLIST_REPLACE)
    {
        if (remove_all_tracks_unlocked(playlist) == 0)
            position = PLAYLIST_INSERT_LAST;
        else
        {
            return -1;
        }
    }

    context->position = position;
    context->queue = queue;
    context->initialized = true;

    return 0;
}

/*
 * add tracks to playlist using opened insert context
 */
int playlist_insert_context_add(struct playlist_insert_context *context,
                                const char *filename)
{
    struct playlist_insert_context* c = context;
    int insert_pos;

    insert_pos = add_track_to_playlist_unlocked(c->playlist, filename,
                                                c->position, c->queue, -1);

    if (insert_pos < 0)
        return -1;

    (c->count)++;

    /* After first INSERT_FIRST switch to INSERT so that all the
    rest of the tracks get inserted one after the other; after the queue's
    end too, not looked for again for each */
    if (c->position == PLAYLIST_INSERT_FIRST
        || c->position == PLAYLIST_INSERT_QUEUE_END)
        c->position = PLAYLIST_INSERT;

    if (((c->count)%PLAYLIST_DISPLAY_COUNT) == 0)
    {
        if (c->progress)
            display_playlist_count(c->count, ID2P(c->count_langid), false);

        if ((c->count) == PLAYLIST_DISPLAY_COUNT &&
            (audio_status() & AUDIO_STATUS_PLAY) &&
            c->playlist->started)
            audio_flush_and_reload_tracks();
    }

    return 0;
}

/*
 * release opened insert context, sync playlist
 */
void playlist_insert_context_release(struct playlist_insert_context *context)
{

    struct playlist_info* playlist = context->playlist;
    if (context->initialized)
        sync_control_unlocked(playlist);
    if (context->progress)
        display_playlist_count(context->count, ID2P(context->count_langid), true);

    playlist_write_unlock(playlist);
    dc_thread_start(playlist, true);

    if ((audio_status() & AUDIO_STATUS_PLAY) && playlist->started)
        audio_flush_and_reload_tracks();
}

/*
 * Insert all tracks from specified directory into playlist.
 */
int playlist_insert_directory(struct playlist_info* playlist,
                              const char *dirname, int position, bool queue,
                              bool recurse, struct playlist_insert_context* context)
{
    bool context_provided = context;
    int result = 0;
    struct playlist_insert_context c;

    if (!context_provided)
    {
        context = &c;
        result = playlist_insert_context_create(playlist, &c,
                                                position, queue, true);
    }
    if (result >= 0)
    {
        cpu_boost(true);

        result = playlist_directory_tracksearch(dirname, recurse,
            directory_search_callback, context);

        cpu_boost(false);
    }
    if (!context_provided)
        playlist_insert_context_release(&c);
    return result;
}

/*
 * If action_cb is *not* NULL, it will be called for every track contained
 * in the playlist specified by filename. If action_cb is NULL, you must
 * instead provide a playlist insert context to use for adding each track
 * into a dynamic playlist.
 */
bool playlist_entries_iterate(const char *filename,
                              struct playlist_insert_context *pl_context,
                              bool (*action_cb)(const char *file_name))
{
    int fd = -1, i = 0;
    bool ret = false;
    int max;
    char *dir;
    off_t filesize;

    char temp_buf[MAX_PATH+1];
    char trackname[MAX_PATH+1];

    bool utf8 = is_m3u8_name(filename);

    cpu_boost(true);

    fd = open_utf8(filename, O_RDONLY);
    if (fd < 0)
    {
        notify_access_error();
        goto out;
    }
    off_t start = lseek(fd, 0, SEEK_CUR);
    filesize = lseek(fd, 0, SEEK_END);
    lseek(fd, start, SEEK_SET);
    /* we need the directory name for formatting purposes */
    size_t dirlen = path_dirname(filename, (const char **)&dir);
    //dir = strmemdupa(dir, dirlen);


    if (action_cb)
        show_search_progress(true, 0, 0, 0);

    while ((max = read_line(fd, temp_buf, sizeof(temp_buf))) > 0)
    {
        /* user abort */
        if (!action_cb && action_userabort(TIMEOUT_NOBLOCK))
            break;

        if (temp_buf[0] != '#' && temp_buf[0] != '\0')
        {
            i++;
            if (!utf8)
            {
                /* Use trackname as a temporay buffer. Note that trackname must
                 * be as large as temp_buf.
                 */
                max = convert_m3u_name(temp_buf, max, sizeof(temp_buf), trackname);
            }

            /* we need to format so that relative paths are correctly
               handled */
            if ((max = format_track_path(trackname, temp_buf,
                                  sizeof(trackname), dir, dirlen)) < 0)
            {
                goto out;
            }
            start += max;
            if (action_cb)
            {
                if (!action_cb(trackname))
                    goto out;
                else if (!show_search_progress(false, i, start, filesize))
                    break;
            }
            else if (playlist_insert_context_add(pl_context, trackname) < 0)
                goto out;
        }

        /* let the other threads work */
        yield();
    }
    ret = true;

out:
    close(fd);
    cpu_boost(false);
    return ret;
}

/*
 * Insert all tracks from specified playlist into dynamic playlist.
 */
int playlist_insert_playlist(struct playlist_info* playlist, const char *filename,
                             int position, bool queue)
{

    int result = -1;

    struct playlist_insert_context pl_context;
    cpu_boost(true);

    if (playlist_insert_context_create(playlist, &pl_context, position, queue, true) >= 0
         && playlist_entries_iterate(filename, &pl_context, NULL))
        result = 0;

    cpu_boost(false);
    playlist_insert_context_release(&pl_context);
    return result;
}

/*
 * Insert track into playlist at specified position (or one of the special
 * positions).  Returns position where track was inserted or -1 if error.
 */
int playlist_insert_track(struct playlist_info* playlist, const char *filename,
                          int position, bool queue, bool sync)
{
    int result;

    if (!playlist)
        playlist = &current_playlist;

    dc_thread_stop(playlist);
    playlist_write_lock(playlist);

    if (check_control(playlist) < 0)
    {
        notify_control_access_error();
        playlist_write_unlock(playlist);
        dc_thread_start(playlist, false);
        return -1;
    }

    result = add_track_to_playlist_unlocked(playlist, filename,
                                            position, queue, -1);

    /* Check if we want manually sync later. For example when adding
     * bunch of files from tagcache, syncing after every file wouldn't be
     * a good thing to do. */
    if (sync && result >= 0)
        playlist_sync(playlist);

    playlist_write_unlock(playlist);
    dc_thread_start(playlist, true);

    return result;
}

/* returns true if playlist has been modified by the user */
bool playlist_modified(const struct playlist_info* playlist)
{
    if (!playlist)
    {
        playlist = &current_playlist;
        if (!current_playlist.control_created)
            return global_status.resume_modified;
    }

    return !!(playlist->flags & PLAYLIST_FLAG_MODIFIED);
}

/*
 * Set the playlist modified status. Should be called to set the flag after
 * an explicit user action that modifies the playlist. You should not clear
 * the modified flag without properly warning the user.
 */
void playlist_set_modified(struct playlist_info* playlist, bool modified)
{
    if (!playlist)
        playlist = &current_playlist;

    playlist_write_lock(playlist);

    if (modified)
        update_playlist_flags_unlocked(playlist, PLAYLIST_FLAG_MODIFIED, 0);
    else
        update_playlist_flags_unlocked(playlist, 0, PLAYLIST_FLAG_MODIFIED);

    playlist_write_unlock(playlist);
}

/* returns true if directory playback features should be enabled */
bool playlist_allow_dirplay(const struct playlist_info *playlist)
{
    if (!playlist)
        playlist = &current_playlist;

    if (playlist_modified(playlist))
        return false;

    return !!(playlist->flags & PLAYLIST_FLAG_DIRPLAY);
}

/*
 * Returns true if the current playlist is neither
 * associated  with a folder nor with an on-disk playlist.
 */
bool playlist_dynamic_only(void)
{
    /* NOTE: New dynamic playlists currently use root dir ("/")
     *       as their placeholder filename – this could change.
     */
    if (!strcmp(current_playlist.filename, "/") &&
        !(current_playlist.flags & PLAYLIST_FLAG_DIRPLAY))
        return true;

    return false;
}

/*
 * Move track at index to new_index.  Tracks between the two are shifted
 * appropriately.  Returns 0 on success and -1 on failure.
 */
int playlist_move(struct playlist_info* playlist, int index, int new_index)
{
    int result = -1;
    bool queue;
    bool current = false;
    int r;
    struct playlist_track_info info;
    int idx_cur; /* display index of the currently playing track */
    int idx_from; /* display index of the track we're moving */
    int idx_to; /* display index of the position we're moving to */
    bool displace_current = false;
    char filename[MAX_PATH];

    if (!playlist)
        playlist = &current_playlist;

    dc_thread_stop(playlist);
    playlist_write_lock(playlist);

    if (check_control(playlist) < 0)
    {
        notify_control_access_error();
        goto out;
    }

    if (index == new_index)
        goto out;

    if (index == playlist->index)
    {
        /* Moving the current track */
        current = true;
    }
    else
    {
        /* Get display index of the currently playing track */
        if (playlist_get_track_info(playlist, playlist->index, &info) != -1)
        {
            idx_cur = info.display_index;
            /* Get display index of the position we're moving to */
            if (playlist_get_track_info(playlist, new_index, &info) != -1)
            {
                idx_to = info.display_index;
                /* Get display index of the track we're trying to move */
                if (playlist_get_track_info(playlist, index, &info) != -1)
                {
                    idx_from = info.display_index;
                    /* Check if moving will displace the current track.
                       Displace happens when moving from after current to
                       before, but also when moving from before to before
                       due to the removal from the original position */
                    if ( ((idx_from > idx_cur) && (idx_to <= idx_cur)) ||
                         ((idx_from < idx_cur) && (idx_to < idx_cur)) )
                        displace_current = true;
                }
            }
        }
    }

    queue = playlist->indices[index] & PLAYLIST_QUEUED;

    if (get_track_filename(playlist, index, filename, sizeof(filename)) != 0)
        goto out;

    /* We want to insert the track at the position that was specified by
       new_index.  This may be different then new_index because of the
       shifting that will occur after the delete.
       We calculate this before we do the remove as it depends on the
       size of the playlist before the track removal */
    r = rotate_index(playlist, new_index);

    /* Delete track from original position */
    result = remove_track_unlocked(playlist, index, true);
    if (result == -1)
        goto out;

    if (r == 0)/* First index */
    {
        new_index = PLAYLIST_PREPEND;
    }
    else if (r == playlist->amount)
    {
        /* Append */
        new_index = PLAYLIST_INSERT_LAST;
    }
    else /* Calculate index of desired position */
    {
        new_index = (r+playlist->first_index)%playlist->amount;

        if ((new_index < playlist->first_index) && (new_index <= playlist->index))
            displace_current = true;
        else if ((new_index >= playlist->first_index) && (playlist->index < playlist->first_index))
            displace_current = false;
    }

    result = add_track_to_playlist_unlocked(playlist, filename,
                                            new_index, queue, -1);
    if (result == -1)
        goto out;
    /* synced, as remove_track_unlocked() syncs the delete's line: unsynced,
       a reset resumed the list without the track, or from its top if it
       was the one playing */
    sync_control_unlocked(playlist);

    if (current)
    {
        /* Moved the current track */
        switch (new_index)
        {
        case PLAYLIST_PREPEND:
            playlist->index = playlist->first_index;
            break;
        case PLAYLIST_INSERT_LAST:
            playlist->index = playlist->first_index - 1;
            if (playlist->index < 0)
                playlist->index += playlist->amount;
            break;
        default:
            playlist->index = new_index;
            break;
        }
    }
    else if ((displace_current) && (new_index != PLAYLIST_PREPEND))
    {
        /* make the index point to the currently playing track */
        playlist->index++;
    }

out:
    playlist_write_unlock(playlist);
    dc_thread_start(playlist, true);

    if (result != -1 && playlist->started && (audio_status() & AUDIO_STATUS_PLAY))
        audio_flush_and_reload_tracks();

    return result;
}

/* returns full path of playlist (minus extension) */
char *playlist_name(const struct playlist_info* playlist, char *buf,
                    int buf_size)
{
    char *sep;

    if (!playlist)
        playlist = &current_playlist;

    strmemccpy(buf, playlist->filename+playlist->dirlen, buf_size);

    if (!buf[0])
        return NULL;

    /* Remove extension */
    sep = strrchr(buf, '.');
    if (sep)
        *sep = 0;

    return buf;
}

/*
 * Update indices as track has changed
 */
int playlist_next(int steps)
{
    struct playlist_info* playlist = &current_playlist;

    dc_thread_stop(playlist);
    playlist_write_lock(playlist);

    const int old_index = playlist->index;
    int index;
    int repeat_mode = global_settings.repeat_mode;
    if (repeat_mode == REPEAT_ONE)
    {
        if (is_manual_skip())
            repeat_mode = REPEAT_ALL;
    }
    if (steps > 0)
    {
#ifdef AB_REPEAT_ENABLE
        if (repeat_mode != REPEAT_AB && repeat_mode != REPEAT_ONE)
#else
        if (repeat_mode != REPEAT_ONE)
#endif
        {
            int i, j;
            /* We need to delete all the queued songs */
            for (i=0, j=steps; i<j; i++)
            {
                index = get_next_index(playlist, i, -1);

                if (index >= 0 && playlist->indices[index] & PLAYLIST_QUEUED)
                {
                    remove_track_unlocked(playlist, index, true);
                    steps--; /* one less track */
                    queue_changes |= PLAYLIST_QUEUE_LEFT;
                }
            }
        }
    } /*steps > 0*/
    index = get_next_index(playlist, steps, repeat_mode);

    if (index < 0)
    {
        /* end of playlist... or is it */
        if (repeat_mode == REPEAT_SHUFFLE && playlist->amount > 1)
        {
            /* Repeat shuffle mode.  Re-shuffle playlist and resume play */
            playlist->first_index = 0;
            sort_playlist_unlocked(playlist, false, false);
            randomise_playlist_unlocked(playlist, 0, false, true);
            global_settings.playlist_shuffle = SHUFFLE_SONGS;
            iap_on_shuffle_state(global_settings.playlist_shuffle);

            playlist->started = true;
            playlist->index = 0;
            index = 0;
        }
        else if (global_settings.next_folder && playlist_allow_dirplay(playlist))
        {
            /* we switch playlists here */
            index = create_and_play_dir(steps, true);
            if (index >= 0)
            {
                playlist->index = index;
            }
        }
        goto out;
    }

    /* back from a song: past songs queued, which are to come, not played
       (Repeat All's wrap from the list's first song), or to the same song
       if there's no other; the queue still next */
    if (steps < 0)
    {
        for (int k = 0; k < playlist->amount && index != old_index
             && (playlist->indices[index] & PLAYLIST_QUEUED); k++)
            index = index > 0 ? index - 1 : playlist->amount - 1;
    }
    playlist->index = index;
    if (steps < 0)
    {
        queue_follow_unlocked(playlist, old_index, false);
        index = playlist->index;
    }

    if (playlist->last_insert_pos >= 0 && steps > 0)
    {
        /* check to see if we've gone beyond the last inserted track */
        int cur = rotate_index(playlist, index);
        int last_pos = rotate_index(playlist, playlist->last_insert_pos);

        if (cur > last_pos)
        {
            /* reset last inserted track */
            playlist->last_insert_pos = -1;
            if (playlist->control_fd >= 0)
            {
                int result = update_control_unlocked(playlist,
                                                     PLAYLIST_COMMAND_RESET,
                                                     -1, -1, NULL, NULL, NULL);
                if (result < 0)
                {
                    index = result;
                    goto out;
                }

                sync_control_unlocked(playlist);
            }
        }
    }

out:
    playlist_write_unlock(playlist);
    dc_thread_start(playlist, true);

    return index;
}

/* try playing next or previous folder */
bool playlist_next_dir(int direction)
{
    /* not to mess up real playlists */
    if (!playlist_allow_dirplay(&current_playlist))
        return false;

    return create_and_play_dir(direction, false) >= 0;
}

/* The song the list goes on from to the one steps away, for a played
   episode the show's queue passes over (playback.c played_episode_next()):
   the one before it, past songs queued (Play Next, Play Last), which the list
   doesn't go on from, and past those passed over or skipped, which it went
   on past. NULL if no queued song is crossed on the way: the track buffered
   last then says as much as this */
const char *playlist_peek_past_queue(int steps, char *buf, size_t buf_size)
{
    struct playlist_info *playlist = &current_playlist;
    const int index = get_next_index(playlist, steps, -1);
    if (index < 0 || playlist->amount <= 1)
        return NULL;
    int prev = index > 0 ? index - 1 : playlist->amount - 1;
    bool crossed = false;
    for (int k = 0; k < playlist->amount && prev != index
         && (playlist->indices[prev] & (PLAYLIST_QUEUED | PLAYLIST_STEPPED_OVER));
         k++)
    {
        if (playlist->indices[prev] & PLAYLIST_QUEUED)
            crossed = true;
        prev = prev > 0 ? prev - 1 : playlist->amount - 1;
    }
    if (!crossed || prev == index
        || (playlist->indices[prev] & (PLAYLIST_QUEUED | PLAYLIST_STEPPED_OVER)))
        return NULL;
    return get_track_filename(playlist, prev, buf, buf_size) == 0 ? buf : NULL;
}

/* get trackname of track that is "steps" away from current playing track.
   NULL is used to identify end of playlist */
const char* playlist_peek(int steps, char* buf, size_t buf_size)
{
    struct playlist_info* playlist = &current_playlist;
    char *temp_ptr;
    int index = get_next_index(playlist, steps, -1);

    if (index < 0)
        return NULL;

    /* Just testing - don't care about the file name */
    if (!buf || !buf_size)
        return "";

    if (get_track_filename(playlist, index, buf, buf_size) != 0)
        return NULL;

    temp_ptr = buf;

    /* remove bogus dirs from beginning of path
       (workaround for buggy playlist creation tools) */
    while (temp_ptr)
    {
        if (file_exists(temp_ptr))
            break;

        temp_ptr = strchr(temp_ptr+1, '/');
    }

    if (!temp_ptr)
    {
        /* Even though this is an invalid file, we still need to pass a
           file name to the caller because NULL is used to indicate end
           of playlist */
        return buf;
    }

    return temp_ptr;
}

/*
 * shuffle currently playing playlist
 *
 * TODO: Merge this with playlist_shuffle()?
 */
int playlist_randomise(struct playlist_info* playlist, unsigned int seed,
                       bool start_current)
{
    int result;

    if (!playlist)
        playlist = &current_playlist;

    dc_thread_stop(playlist);
    playlist_write_lock(playlist);

    check_control(playlist);

    result = randomise_playlist_unlocked(playlist, seed, start_current, true);
    if (result != -1 && (audio_status() & AUDIO_STATUS_PLAY) &&
        playlist->started)
    {
        audio_flush_and_reload_tracks();
    }

    playlist_write_unlock(playlist);
    dc_thread_start(playlist, true);

    return result;
}

int playlist_randomise_albums(struct playlist_info* playlist, unsigned int seed,
                              bool start_current)
{
    int result;

    if (!playlist)
        playlist = &current_playlist;

    dc_thread_stop(playlist);
    playlist_write_lock(playlist);

    check_control(playlist);

    result = randomise_albums_unlocked(playlist, seed, start_current, true);
    if (result != -1 && (audio_status() & AUDIO_STATUS_PLAY) &&
        playlist->started)
    {
        audio_flush_and_reload_tracks();
    }

    playlist_write_unlock(playlist);
    dc_thread_start(playlist, true);

    return result;
}

/*
 * Removes all tracks, from the playlist, leaving the presently playing
 * track queued.
 */
int playlist_remove_all_tracks(struct playlist_info *playlist)
{
    int result;

    if (playlist == NULL)
        playlist = &current_playlist;

    dc_thread_stop(playlist);
    playlist_write_lock(playlist);

    result = remove_all_tracks_unlocked(playlist);

    playlist_write_unlock(playlist);
    dc_thread_start(playlist, false);
    return result;
}

/* playlist_resume helper function
 * only allows comments (#) and PLAYLIST_COMMAND_PLAYLIST (P)
 */
static enum playlist_command pl_cmds_start(char cmd)
{
    if (cmd == 'P')
        return PLAYLIST_COMMAND_PLAYLIST;
    if (cmd == '#')
        return PLAYLIST_COMMAND_COMMENT;

    return PLAYLIST_COMMAND_ERROR;
}

/* playlist resume helper function excludes PLAYLIST_COMMAND_PLAYLIST (P) */
static enum playlist_command pl_cmds_run(char cmd)
{
    switch (cmd)
    {
        case 'A':
            return PLAYLIST_COMMAND_ADD;
        case 'Q':
            return PLAYLIST_COMMAND_QUEUE;
        case 'D':
            return PLAYLIST_COMMAND_DELETE;
        case 'S':
            return PLAYLIST_COMMAND_SHUFFLE;
        case 'U':
            return PLAYLIST_COMMAND_UNSHUFFLE;
        case 'R':
            return PLAYLIST_COMMAND_RESET;
        case 'F':
            return PLAYLIST_COMMAND_FLAGS;
        case '#':
            return PLAYLIST_COMMAND_COMMENT;
        default: /* ERROR */
            break;
    }
    return PLAYLIST_COMMAND_ERROR;
}

/* An order's line of the control file, kept until the line after it: of
   several with nothing between, each made from the sorted list, the last
   alone tells, and an order by albums is a pass over every track */
struct resume_order
{
    enum playlist_command command; /* shuffle, unshuffle, or comment for none */
    int seed, first_index;
    bool albums;
};

static void resume_order_unlocked(struct playlist_info *playlist,
                                  struct resume_order *order, bool *sorted)
{
    if (order->command == PLAYLIST_COMMAND_COMMENT)
        return;
    playlist->first_index = order->first_index;
    if (order->command == PLAYLIST_COMMAND_SHUFFLE)
    {
        /* Always sort list before shuffling */
        if (!*sorted)
            sort_playlist_unlocked(playlist, false, false);
        if (order->albums)
            randomise_albums_unlocked(playlist, order->seed, false, false);
        else
            randomise_playlist_unlocked(playlist, order->seed, false, false);
    }
    else
        sort_playlist_unlocked(playlist, false, false);
    *sorted = order->command != PLAYLIST_COMMAND_SHUFFLE;
    order->command = PLAYLIST_COMMAND_COMMENT;
}

/* An order's first index, read from the control file, against the list as
   it stands, which is as it will be when the order is applied (before the
   next line that isn't an order's): up to its end, where a delete of the
   first track at the end leaves it. Past it, as a library playlist shorter
   since a sync leaves, the list starts at its top; taken as it was, it
   became the list's first_index, an insert's place, unchecked. -1 for a
   negative one, which no writer makes. */
static int resume_first_index(const struct playlist_info *playlist,
                              int first_index)
{
    if (first_index < 0)
        return -1;
    return first_index <= playlist->amount ? first_index : 0;
}

/* the line read after it is an order's too */
static void resume_order_drop(struct playlist_info *playlist,
                              struct resume_order *order, bool *sorted)
{
    if (order->command == PLAYLIST_COMMAND_COMMENT)
        return;
    /* its seed stays, as it left it */
    if (order->command == PLAYLIST_COMMAND_SHUFFLE && order->seed)
        playlist->seed = order->seed;
    /* an order's line was here: sorted before the next shuffle */
    *sorted = false;
    order->command = PLAYLIST_COMMAND_COMMENT;
}

/*
 * Restore the playlist state based on control file commands.  Called to
 * resume playback after shutdown.
 */
int playlist_resume(void)
{
    char *buffer;
    size_t buflen;
    size_t readsize;
    int handle;
    int nread;
    int total_read = 0;
    int control_file_size = 0;
    bool sorted = true;
    bool complete = false; /* the control file read to its end */
    struct resume_order order = { .command = PLAYLIST_COMMAND_COMMENT };
    int result = -1;
    enum playlist_command (*pl_cmd)(char) = &pl_cmds_start;

    if (!resume_quiet)
        splash(0, ID2P(LANG_WAIT));
    cpu_boost(true);

    struct playlist_info* playlist = &current_playlist;
    dc_thread_stop(playlist);
    /* before any of them is read: a change while it loads tells too */
    resume_inputs = resume_inputs_now();

    if (core_allocatable() < (1 << 10))
        talk_buffer_set_policy(TALK_BUFFER_LOOSE); /* back off voice buffer */

#ifdef HAVE_DIRCACHE
    dircache_wait(); /* we need the dircache to use the files in the playlist */
#endif

    handle = alloc_tempbuf(&buflen);
    if (handle < 0)
    {
        if (!resume_quiet)
            splashf(HZ * 2, "%s(): OOM", __func__);
        goto out_nolock;
    }

    playlist_write_lock(playlist);

    /* align buffer for faster load times */
    buffer = core_get_data(handle);
    STORAGE_ALIGN_BUFFER(buffer, buflen);
    buflen = ALIGN_DOWN(buflen, 512); /* to avoid partial sector I/O */

    empty_playlist_unlocked(playlist, true);

    if (!file_exists(playlist->control_filename))
        goto out;

    playlist->control_fd = open(playlist->control_filename, O_RDWR);
    /* the load's own one change, the control file opened to be written
       to later: any other since it began leaves the counts unequal */
    resume_inputs.files++;
    if (playlist->control_fd < 0)
    {
        notify_control_access_error();
        goto out;
    }
    playlist->control_created = true;

    control_file_size = ffilesize(playlist->control_fd);
    if (control_file_size <= 0)
    {
        notify_control_access_error();
        goto out;
    }

    /* read a small amount first to get the header */
    readsize = (PLAYLIST_COMMAND_SIZE<buflen?PLAYLIST_COMMAND_SIZE:buflen);
    nread = read(playlist->control_fd, buffer, readsize);
    if(nread <= 0)
    {
        notify_control_access_error();
        goto out;
    }

    playlist->started = true;

    while (1)
    {
        result = 0;
        int count;
        enum playlist_command current_command = PLAYLIST_COMMAND_COMMENT;
        int last_newline = 0;
        int line_start = 0; /* where the line being read began */
        int str_count = -1;
        bool newline = true;
        bool exit_loop = false;
        char *p = buffer;
        char *strp[3] = {NULL};

        unsigned long last_tick = current_tick;
        splash_progress_set_delay(HZ / 2); /* wait 1/2 sec before progress */
        bool useraborted = false;
        bool queue = false;

        for(count=0; count<nread && !exit_loop; count++,p++)
        {
            /* Show a splash while we are loading. */
            if (!resume_quiet)
                splash_progress((total_read + count), control_file_size,
                             "%s (%s)", str(LANG_WAIT), str(LANG_OFF_ABORT));
            if (TIME_AFTER(current_tick, last_tick + HZ/4))
            {
                /* a quiet load reads no keys: given up by its time */
                if (resume_quiet ? TIME_AFTER(current_tick, resume_deadline)
                                 : action_userabort(TIMEOUT_NOBLOCK))
                {
                    useraborted = true;
                    exit_loop = true;
                    break;
                }
                last_tick = current_tick;
            }
            /* Are we on a new line? */
            if((*p == '\n') || (*p == '\r'))
            {
                *p = '\0';

                if (current_command != PLAYLIST_COMMAND_SHUFFLE
                    && current_command != PLAYLIST_COMMAND_UNSHUFFLE
                    && current_command != PLAYLIST_COMMAND_COMMENT)
                    resume_order_unlocked(playlist, &order, &sorted);

                switch (current_command)
                {
                    case PLAYLIST_COMMAND_ERROR:
                    {
                        /* first non-comment line does not specify playlist */
                        /* ( below handled by pl_cmds_run() ) */
                        /* OR playlist is specified more than once */
                        /* OR unknown command -- pl corrupted?? */
                        result = -12;
                        exit_loop = true;
                        break;
                    }
                    case PLAYLIST_COMMAND_PLAYLIST:
                    {
                        /* strp[0]=version strp[1]=dir strp[2]=file */
                        int version;

                        if (!strp[0])
                        {
                            result = -2;
                            exit_loop = true;
                            break;
                        }

                        if (!strp[1])
                            strp[1] = "";

                        if (!strp[2])
                            strp[2] = "";

                        version = atoi(strp[0]);

                        /*
                         * TODO: Playlist control file version upgrades
                         *
                         * If an older version control file is loaded then
                         * the header should be updated to the latest version
                         * in case any incompatible commands are written out.
                         * (It's not a big deal since the error message will
                         * be practically the same either way...)
                         */
                        if ((version < PLAYLIST_CONTROL_FILE_MIN_VERSION ||
                             version > PLAYLIST_CONTROL_FILE_VERSION)
                            && version != PLAYLIST_CONTROL_FILE_LTS_VERSION)
                        {
                            result = -3;
                            goto out;
                        }

                        update_playlist_filename_unlocked(playlist, strp[1], strp[2]);

                        if (strp[2][0] != '\0')
                        {
                            /* NOTE: add_indices_to_playlist() overwrites the
                               audiobuf so we need to reload control file
                               data */
                            if (add_indices_to_playlist(playlist, buffer,
                                                        buflen) < 0
                                && resume_quiet)
                            {
                                /* not a part of it, quietly */
                                result = -1;
                                goto out;
                            }
                        }
                        else if (strp[1][0] != '\0')
                        {
                            playlist->flags |= PLAYLIST_FLAG_DIRPLAY;
                        }

                        /* load the rest of the data */
                        exit_loop = true;
                        readsize = buflen;
                        pl_cmd = &pl_cmds_run;
                        break;
                    }
                    case PLAYLIST_COMMAND_QUEUE:
                        queue = true;
                        /*Fall-through*/
                    case PLAYLIST_COMMAND_ADD:
                    {
                        /* strp[0]=position strp[1]=last_position strp[2]=file */
                        if (!strp[0] || !strp[1] || !strp[2])
                        {
                            result = -4;
                            exit_loop = true;
                            break;
                        }

                        int position = atoi(strp[0]);
                        int last_position = atoi(strp[1]);

                        /* A place in the list, or the one special value
                           written for one (add_track_to_playlist_unlocked()).
                           A negative other, which no writer makes, ends the
                           resume as a damaged line. A place past its end,
                           as a library playlist shorter since a sync leaves,
                           appends: taken as it was it indexed outside the
                           list. The last insert's place is checked where it's
                           used, against the list then; one at or past the
                           list's room can be no place, and is none. */
                        if ((position < 0
                             && position != PLAYLIST_INSERT_LAST_ROTATED)
                            || last_position < -1)
                        {
                            result = -19;
                            exit_loop = true;
                            break;
                        }
                        if (position > playlist->amount)
                            position = playlist->amount;
                        if (last_position >= playlist->max_playlist_size)
                            last_position = -1;

                        /* seek position is based on strp[2]'s position in
                           buffer */
                        if (add_track_to_playlist_unlocked(playlist, strp[2],
                                position, queue, total_read+(strp[2]-buffer)) < 0)
                        {
                            result = -5;
                            goto out;
                        }

                        playlist->last_insert_pos = last_position;
                        queue = false;
                        break;
                    }
                    case PLAYLIST_COMMAND_DELETE:
                    {
                        /* strp[0]=position */
                        int position;

                        if (!strp[0])
                        {
                            result = -6;
                            exit_loop = true;
                            break;
                        }

                        position = atoi(strp[0]);

                        /* a track of the list as it stands: a negative
                           one, which no writer makes, ends the resume; one
                           past its end, as a library playlist shorter since
                           a sync leaves, can't be matched: skipped */
                        if (position < 0)
                        {
                            result = -20;
                            exit_loop = true;
                            break;
                        }
                        if (position >= playlist->amount)
                            break;

                        if (remove_track_unlocked(playlist, position, false) < 0)
                        {
                            result = -7;
                            goto out;
                        }

                        break;
                    }
                    case PLAYLIST_COMMAND_SHUFFLE:
                    {
                        /* strp[0]=seed strp[1]=first_index strp[2]="A": albums */
                        if (!strp[0] || !strp[1])
                        {
                            result = -8;
                            exit_loop = true;
                            break;
                        }

                        const int first = resume_first_index(playlist,
                                                             atoi(strp[1]));
                        if (first < 0)
                        {
                            result = -21;
                            exit_loop = true;
                            break;
                        }

                        resume_order_drop(playlist, &order, &sorted);
                        order = (struct resume_order){
                            PLAYLIST_COMMAND_SHUFFLE, atoi(strp[0]),
                            first, strp[2] && strp[2][0] == 'A'
                        };
                        break;
                    }
                    case PLAYLIST_COMMAND_UNSHUFFLE:
                    {
                        /* strp[0]=first_index */
                        if (!strp[0])
                        {
                            result = -10;
                            exit_loop = true;
                            break;
                        }

                        const int first = resume_first_index(playlist,
                                                             atoi(strp[0]));
                        if (first < 0)
                        {
                            result = -21;
                            exit_loop = true;
                            break;
                        }

                        resume_order_drop(playlist, &order, &sorted);
                        order = (struct resume_order){
                            PLAYLIST_COMMAND_UNSHUFFLE, 0, first, false
                        };
                        break;
                    }
                    case PLAYLIST_COMMAND_RESET:
                    {
                        playlist->last_insert_pos = -1;
                        break;
                    }
                    case PLAYLIST_COMMAND_FLAGS:
                    {
                        if (!strp[0] || !strp[1])
                        {
                            result = -18;
                            exit_loop = true;
                            break;
                        }
                        unsigned int setf = atoi(strp[0]);
                        unsigned int clearf = atoi(strp[1]);

                        playlist->flags = (playlist->flags & ~clearf) | setf;
                        break;
                    }
                    case PLAYLIST_COMMAND_COMMENT:
                    default:
                        break;
                }

                /* save last_newline in case we need to load more data */
                last_newline = count;
                newline = true;

                /* to ignore any extra newlines */
                current_command = PLAYLIST_COMMAND_COMMENT;
            }
            else if(newline)
            {
                newline = false;
                line_start = count;
                current_command = (*pl_cmd)(*p);
                str_count = -1;
                strp[0] = NULL;
                strp[1] = NULL;
                strp[2] = NULL;
            }
            else if(current_command < PLAYLIST_COMMAND_COMMENT)
            {
                /* all control file strings are separated with a colon.
                   Replace the colon with 0 to get proper strings that can be
                   used by commands above */
                if (*p == ':')
                {
                    *p = '\0';
                    str_count++;

                    if ((count+1) < nread)
                    {
                        switch (str_count)
                        {
                        case 0:
                        case 1:
                        case 2:
                            strp[str_count] = p+1;
                            break;
                        default:
                            /* allow last string to contain colons */
                            *p = ':';
                            break;
                        }
                    }
                }
            }
        }

        /* A last line with no newline was cut as it was written, by a power
           cut or a full disk (fsync() drops a last sector it has no room
           for); the lines before it are whole. Read up to it, and cut it off
           so that the next line written begins a line: kept, it failed
           every resume until another list was played. Not a cut header. */
        if (!newline && !exit_loop && pl_cmd == &pl_cmds_run
            && total_read + count >= control_file_size
            && ftruncate(playlist->control_fd, total_read + line_start) == 0)
        {
            sync_control_unlocked(playlist);
            break;
        }

        if (result < 0 || current_command == PLAYLIST_COMMAND_ERROR)
        {
            if (!resume_quiet)
                splashf(HZ*2, "Err: %d, %s", result, str(LANG_PLAYLIST_CONTROL_INVALID));
            goto out;
        }

        if (useraborted)
        {
            if (!resume_quiet)
                splash(HZ*2, ID2P(LANG_CANCEL));
            result = -1;
            goto out;
        }

        if (!newline || (exit_loop && count<nread))
        {
            if ((total_read + count) >= control_file_size)
            {
                /* no newline at end of control file */
                if (!resume_quiet)
                    splashf(HZ*2, "Err: EOF, %s", str(LANG_PLAYLIST_CONTROL_INVALID));
                result = -15;
                goto out;
            }

            /* We didn't end on a newline or we exited loop prematurely.
               Either way, re-read the remainder. */
            count = last_newline;
            lseek(playlist->control_fd, total_read+count, SEEK_SET);
        }

        total_read += count;

        nread = read(playlist->control_fd, buffer, readsize);

        /* Terminate on EOF */
        if(nread <= 0)
        {
            break;
        }
    }

    /* An order, a sort or a shuffle, by albums one pass over every track,
       can't be given up part way: those of the lines read above ran to
       their end, and so does the last one here, which a quiet load out of
       time doesn't begin */
    if (resume_quiet && TIME_AFTER(current_tick, resume_deadline))
    {
        result = -1;
        goto out;
    }
    complete = true;

    /* before the index is the resumed one: an order reads the track at it */
    resume_order_unlocked(playlist, &order, &sorted);

    if (global_status.resume_index != -1) {
        playlist->index = global_status.resume_index;
    }

out:
    if (resume_quiet && !complete)
    {
        /* a quiet load that didn't read it all leaves none, as before it:
           Resume Playback loads it then, and says what's wrong */
        order.command = PLAYLIST_COMMAND_COMMENT;
        empty_playlist_unlocked(playlist, true);
    }
    resume_order_unlocked(playlist, &order, &sorted);
    playlist_write_unlock(playlist);

out_nolock:
    dc_thread_start(playlist, true);
    talk_buffer_set_policy(TALK_BUFFER_DEFAULT);
    core_free(handle);
    cpu_boost(false);
    /* all of it read, and nothing has changed it yet */
    resumed = complete && playlist->control_fd >= 0;
    DEBUGF("playlist resume: %s, %d tracks, %s\n",
           resume_quiet ? "quiet" : "shown", playlist->amount,
           complete ? "all read" : "not all read");
    return result;
}

bool playlist_preload(void)
{
    if (audio_status())
        return false;
    resume_quiet = true;
    resume_deadline = current_tick + PRELOAD_TICKS;
    playlist_resume();
    resume_quiet = false;
    return playlist_resumed();
}

bool playlist_resumed(void)
{
    if (!resumed)
        return false;
    const struct resume_inputs now = resume_inputs_now();
    const bool same = now.files == resume_inputs.files
                      && now.settings == resume_inputs.settings
                      && now.commitid == resume_inputs.commitid
                      && now.entries == resume_inputs.entries
                      && now.finds == resume_inputs.finds;
    if (!same)
    {
        DEBUGF("playlist resume: stale, files %u/%u, settings %d, database %d\n",
               now.files, resume_inputs.files,
               now.settings != resume_inputs.settings,
               now.commitid != resume_inputs.commitid
               || now.entries != resume_inputs.entries
               || now.finds != resume_inputs.finds);
        resumed = false; /* for good: told once */
    }
    return resumed;
}

/* Up Next's: how many songs are queued right after the one playing */
int playlist_queue_count(void)
{
    const struct playlist_info *playlist = &current_playlist;
    if (playlist->amount <= 0 || playlist->index < 0
        || playlist->index >= playlist->amount)
        return 0;
    return queue_end_rotated(playlist)
           - rotate_index(playlist, playlist->index) - 1;
}

/* Up Next's Clear Queue: the songs queued right after the one playing
   leave the list, as Remove does each, a D: line apiece synced once after
   all of them; the tracks buffered after the one playing are read again
   once, as after a Remove. The number gone from memory, or -1 if the
   control file couldn't be opened; a line not written midway stops it,
   that song gone from memory only, as Remove leaves one. */
int playlist_queue_clear(void)
{
    struct playlist_info *playlist = &current_playlist;
    int removed = 0;

    dc_thread_stop(playlist);
    playlist_write_lock(playlist);

    if (check_control(playlist) < 0)
    {
        notify_control_access_error();
        removed = -1;
        goto out;
    }

    sync_held = playlist;
    for (int count = playlist_queue_count(); count > 0; count--)
    {
        /* the first of the queue each time, as each leaves */
        const int next = unrotate_index(playlist,
                                        rotate_index(playlist, playlist->index) + 1);
        /* gone from memory even if its line wasn't written */
        const int result = remove_track_unlocked(playlist, next, true);
        removed++;
        if (result < 0)
            break;
    }
    sync_held = NULL;
    if (removed > 0)
        sync_control_unlocked(playlist);

out:
    playlist_write_unlock(playlist);
    dc_thread_start(playlist, false);

    if (removed > 0 && (audio_status() & AUDIO_STATUS_PLAY) && playlist->started)
        audio_flush_and_reload_tracks();

    return removed;
}

/* Play Next and Play Last with the music stopped queue into the list Now
   Playing resumes, after the song it resumes at, which still plays first:
   nothing starts, as on iOS. Possible while music plays or is paused, or
   with a song to resume at; nothing is read to tell. */
bool playlist_queue_possible(void)
{
    return (audio_status() & AUDIO_STATUS_PLAY)
           || global_status.resume_index != -1;
}

/* Before songs are queued: with the music stopped, the list in memory as Now
   Playing loads it (root_menu.c resume_list()), at the song it resumes at.
   False if there's none to queue into. */
/* the list in memory was what playlist_resume() reads at prepare */
static bool queue_resumed;

bool playlist_queue_prepare(void)
{
    queue_resumed = false;
    if (audio_status() & AUDIO_STATUS_PLAY)
        return true;
    if (global_status.resume_index == -1)
        return false;
    if (!playlist_resumed() && playlist_resume() == -1)
        return false;
    struct playlist_info *playlist = &current_playlist;
    if (global_status.resume_index == -1
        || global_status.resume_index >= playlist->amount)
        return false;
    playlist->index = global_status.resume_index;
    queue_resumed = playlist_resumed();
    return true;
}

/* and after, once the queue's own lines are written, its modified flag's
   (playlist_set_modified()) too: where the song resumed at is now, past
   songs queued before it at the list's end in its order from first_index.
   The list is still what playlist_resume() would read: its lines are only
   those written to the control file as the same changes were made in
   memory, which aren't changes of a file (file_change_note()); so neither a
   later Play Next nor Now Playing reads it again, as for a list of
   thousands each Play Next did, if it was what playlist_resume() reads at
   prepare */
void playlist_queue_done(void)
{
    if (audio_status() & AUDIO_STATUS_PLAY)
        return;
    if (queue_resumed)
        resumed = true;
    queue_resumed = false;
    if (global_status.resume_index == -1
        || current_playlist.index == global_status.resume_index)
        return;
    global_status.resume_index = current_playlist.index;
    status_save(false);
}

void playlist_resume_forget(void)
{
    resumed = false;
}

static void start_playing(int start_index, unsigned long elapsed,
                          unsigned long offset, bool paused, bool chosen);

static void resume_track(int start_index, unsigned int crc,
                         unsigned long elapsed, unsigned long offset,
                         bool paused)
{
    int i;
    unsigned int tmp_crc;
    struct playlist_info* playlist = &current_playlist;

    for (i = 0 ; i < playlist->amount; i++)
    {
        int index = (i + start_index) % playlist->amount;

        tmp_crc = playlist_get_filename_crc32(playlist, index);
        if (tmp_crc == crc)
        {
            start_playing(index, elapsed, offset, paused, false);
            return;
        }
    }

    /* If we got here the file wasnt found, so start from the beginning */
    start_playing(0, 0, 0, paused, false);
}

/* resume a playlist track with the given crc_32 of the track name. */
void playlist_resume_track(int start_index, unsigned int crc,
                           unsigned long elapsed, unsigned long offset)
{
    resume_track(start_index, crc, elapsed, offset, false);
}

void playlist_resume_track_paused(int start_index, unsigned int crc,
                                  unsigned long elapsed, unsigned long offset)
{
    resume_track(start_index, crc, elapsed, offset, true);
}

/*
 * Set the specified playlist as the current.
 * NOTE: You will get undefined behaviour if something is already playing so
 *       remember to stop before calling this.  Also, this call will
 *       effectively close your playlist, making it unusable.
 */
int playlist_set_current(struct playlist_info* playlist)
{
    int result = -1;

    if (!playlist || (check_control(playlist) < 0))
    {
        playlist_close(playlist);
        return result;
    }

    dc_thread_stop(&current_playlist);
    playlist_write_lock(&current_playlist);

    empty_playlist_unlocked(&current_playlist, false);

    strmemccpy(current_playlist.filename, playlist->filename,
        sizeof(current_playlist.filename));

    current_playlist.utf8 = playlist->utf8;

    /* Transfer ownership of fd to current playlist */
    current_playlist.fd = playlist->fd;
    playlist->fd = -1;

    pl_close_control(playlist);
    pl_close_control(&current_playlist);

    remove(current_playlist.control_filename);
    current_playlist.control_created = false;

    if (rename(playlist->control_filename, current_playlist.control_filename) < 0)
        goto out;

    current_playlist.control_fd = open(current_playlist.control_filename,
        O_RDWR);

    if (current_playlist.control_fd < 0)
        goto out;

    current_playlist.control_created = true;
    current_playlist.dirlen = playlist->dirlen;

    if (playlist->indices && playlist->indices != current_playlist.indices)
        memcpy((void*)current_playlist.indices, (void*)playlist->indices,
               playlist->max_playlist_size*sizeof(*playlist->indices));
    dc_init_filerefs(&current_playlist, 0, current_playlist.max_playlist_size);

    current_playlist.first_index = playlist->first_index;
    current_playlist.amount = playlist->amount;
    current_playlist.last_insert_pos = playlist->last_insert_pos;
    current_playlist.seed = playlist->seed;
    current_playlist.flags = playlist->flags;

    result = 0;

out:
    playlist_write_unlock(&current_playlist);
    dc_thread_start(&current_playlist, true);

    return result;
}

/* set playlist->last_shuffle_start to playlist end for
   PLAYLIST_INSERT_LAST_SHUFFLED command purposes*/
void playlist_set_last_shuffled_start(void)
{
    struct playlist_info* playlist = &current_playlist;
    playlist_write_lock(playlist);
    playlist->last_shuffled_start = playlist->first_index > 0 ?
                                    playlist->first_index : playlist->amount;
    playlist_write_unlock(playlist);
}

/* shuffle newly created playlist using specified random seed */
static int shuffle_new_playlist(int random_seed, int start_index, bool albums)
{
    struct playlist_info* playlist = &current_playlist;
    bool start_current = false;

    dc_thread_stop(playlist);
    playlist_write_lock(playlist);

    if (start_index >= 0 && global_settings.play_selected)
    {
        /* store the seek position before the shuffle */
        playlist->index = playlist->first_index = start_index;
        start_current = true;
    }

    if (albums)
        randomise_albums_unlocked(playlist, random_seed, start_current, true);
    else
        randomise_playlist_unlocked(playlist, random_seed, start_current, true);

    playlist_write_unlock(playlist);
    dc_thread_start(playlist, true);

    return playlist->index;
}

int playlist_shuffle(int random_seed, int start_index)
{
    return shuffle_new_playlist(random_seed, start_index,
                                global_settings.playlist_shuffle == SHUFFLE_ALBUMS);
}

int playlist_shuffle_shown(void)
{
    return global_settings.playlist_shuffle;
}

/* Shuffle turned on or off as music plays: the rest of the list in its new
   order, the queue as it was right after the song playing (iOS's). Its songs
   leave first, D: lines, their entries kept in the index past its end; then
   the order's line; then they come back after the song playing, Q: lines,
   as Resume reads them too. Without that room, the list full, they're
   ordered with the rest. */
void playlist_reorder(int mode)
{
    struct playlist_info *playlist = &current_playlist;

    dc_thread_stop(playlist);
    playlist_write_lock(playlist);

    check_control(playlist);

    /* its lines, the order's too, synced once after them all */
    sync_held = playlist;
    int kept = 0, kept_at = 0;
    if (playlist->amount > 0 && playlist->index >= 0
        && playlist->index < playlist->amount && playlist->control_fd >= 0)
    {
        const int count = queue_end_rotated(playlist)
                          - rotate_index(playlist, playlist->index) - 1;
        if (count > 0
            && playlist->max_playlist_size - playlist->amount >= count)
        {
            const int start = rotate_index(playlist, playlist->index) + 1;
            kept_at = playlist->amount;
            for (int i = 0; i < count; i++)
                playlist->indices[kept_at + i] =
                    playlist->indices[unrotate_index(playlist, start + i)];
            for (int i = 0; i < count; i++)
                remove_track_unlocked(playlist,
                                      unrotate_index(playlist, start), true);
            kept = count;
        }
    }

    int result;
    if (mode == SHUFFLE_OFF)
        result = sort_playlist_unlocked(playlist, true, true);
    else if (mode == SHUFFLE_ALBUMS)
        result = randomise_albums_unlocked(playlist, current_tick, true, true);
    else
        result = randomise_playlist_unlocked(playlist, current_tick, true, true);

    /* the adds write the index up to where the queue's entries were, the
       one read just before */
    for (int i = 0; i < kept; i++)
    {
        char filename[MAX_PATH];
        if (queued_track_filename(playlist, playlist->indices[kept_at + i],
                                  filename, sizeof(filename)) < 0
            || add_track_to_playlist_unlocked(playlist, filename,
                   i ? PLAYLIST_INSERT : PLAYLIST_INSERT_FIRST, true, -1) < 0)
            break;
    }
    sync_held = NULL;
    sync_control_unlocked(playlist);

    if (result != -1 && (audio_status() & AUDIO_STATUS_PLAY) &&
        playlist->started)
        audio_flush_and_reload_tracks();

    playlist_write_unlock(playlist);
    dc_thread_start(playlist, true);
}

/* Marks the index of the track to be skipped that is "steps" away from
 * current playing track.
 */
void playlist_skip_entry(struct playlist_info *playlist, int steps)
{
    int index;

    if (playlist == NULL)
        playlist = &current_playlist;

    playlist_write_lock(playlist);

    /* need to account for already skipped tracks */
    steps = calculate_step_count(playlist, steps);

    index = playlist->index + steps;
    if (index < 0)
        index += playlist->amount;
    else if (index >= playlist->amount)
        index -= playlist->amount;

    playlist->indices[index] |= PLAYLIST_SKIPPED;
    playlist_write_unlock(playlist);
}

bool playlist_pass_entry(int steps, bool mark)
{
    struct playlist_info *playlist = &current_playlist;
    playlist_write_lock(playlist);
    int index = playlist->index + calculate_step_count(playlist, steps);
    if (index < 0)
        index += playlist->amount;
    else if (index >= playlist->amount)
        index -= playlist->amount;
    const bool by_hand = playlist->indices[index]
                         & (PLAYLIST_INSERT_TYPE_MASK | PLAYLIST_QUEUED);
    if (mark && !by_hand)
        playlist->indices[index] |= PLAYLIST_PASSED;
    playlist_write_unlock(playlist);
    return !by_hand;
}

/* sort currently playing playlist */
int playlist_sort(struct playlist_info* playlist, bool start_current)
{
    int result;

    if (!playlist)
        playlist = &current_playlist;

    dc_thread_stop(playlist);
    playlist_write_lock(playlist);

    check_control(playlist);
    result = sort_playlist_unlocked(playlist, start_current, true);

    if (result != -1 && (audio_status() & AUDIO_STATUS_PLAY) && playlist->started)
        audio_flush_and_reload_tracks();

    playlist_write_unlock(playlist);
    dc_thread_start(playlist, true);
    return result;
}

/* start playing current playlist at specified index/offset */
static unsigned int start_count;
/* Goes up each time music is started from the beginning of something */
unsigned int playlist_start_count(void)
{
    return start_count;
}

/* chosen: a song of the list chosen to play (playlist_start()), which the
   queue goes with; not one resumed */
static void start_playing(int start_index, unsigned long elapsed,
                          unsigned long offset, bool paused, bool chosen)
{
    start_count++;
    struct playlist_info* playlist = &current_playlist;
    resume_path[0] = '\0'; /* another list, or this one going on */
    resumed = false;       /* it plays from here: passed, stepped over */

    playlist_write_lock(playlist);

    const int old_index = playlist->index;
    playlist->index = start_index;
    playlist->started = true;
    if (chosen)
        queue_follow_unlocked(playlist, old_index, true);
    /* playback starts afresh: nothing buffered from before to doubt */
    queue_changes = 0;
    /* the one chosen plays, passed over before or not */
    if (playlist->index >= 0 && playlist->index < playlist->amount)
        playlist->indices[playlist->index] &= ~PLAYLIST_PASSED;

    sync_control_unlocked(playlist);

    playlist_write_unlock(playlist);

    wps_playlist_percent_prepare();

    if (paused)
        audio_play_paused(elapsed, offset);
    else
    {
        audio_play(elapsed, offset);
        audio_resume();
    }
}

void playlist_start(int start_index, unsigned long elapsed,
                    unsigned long offset)
{
    start_playing(start_index, elapsed, offset, false, true);
}

void playlist_start_paused(int start_index, unsigned long elapsed,
                           unsigned long offset)
{
    start_playing(start_index, elapsed, offset, true, true);
}

void playlist_sync(struct playlist_info* playlist)
{
    if (!playlist)
        playlist = &current_playlist;

    playlist_write_lock(playlist);

    sync_control_unlocked(playlist);

    playlist_write_unlock(playlist);

    if ((audio_status() & AUDIO_STATUS_PLAY) && playlist->started)
        audio_flush_and_reload_tracks();
}

/* Update resume info for current playing song.  Returns -1 on error. */
int playlist_update_resume_info(const struct mp3entry* id3)
{
    struct playlist_info* playlist = &current_playlist;

    bool pl_modified = (PLAYLIST_FLAG_MODIFIED ==
                        (playlist->flags & PLAYLIST_FLAG_MODIFIED));
    if (id3)
    {
        /* or the name kept is another's: the index and its crc32 are set
           without it as a file is played from its folder */
        if (global_status.resume_index  != playlist->index ||
            global_status.resume_elapsed != id3->elapsed ||
            global_status.resume_offset != id3->offset ||
            global_status.resume_modified != pl_modified ||
            strcmp(global_status.resume_file, id3->path))
        {
            unsigned int crc = resume_point_crc32(playlist->index);
            global_status.resume_index  = playlist->index;
            global_status.resume_crc32 = crc;
            global_status.resume_elapsed = id3->elapsed;
            global_status.resume_offset = id3->offset;
            global_status.resume_modified = pl_modified;
            status_save(false);
        }
    }
    else
    {
        global_status.resume_index  = -1;
        global_status.resume_crc32 = -1;
        global_status.resume_file[0] = '\0';
        global_status.resume_elapsed = -1;
        global_status.resume_offset = -1;
        global_status.resume_modified = 0;
        status_save(true);
        return -1;
    }

    return 0;
}

static int pl_get_tempname(const char *filename, char *buf, size_t bufsz)
{
    if (strlcpy(buf, filename, bufsz) >= bufsz)
        return -1;

    if (strlcat(buf, "_temp", bufsz) >= bufsz)
        return -1;

    return 0;
}

/*
 * Save all non-queued tracks to an M3U playlist with the given filename.
 * On success, the playlist is updated to point to the new playlist file.
 * On failure, the playlist filename is unchanged, but playlist indices
 * may be trashed; the current playlist should be reloaded.
 *
 * Returns 0 on success, < 0 on error, and > 0 if user canceled.
 */
static int pl_save_playlist(struct playlist_info* playlist,
                            const char *filename,
                            char *tmpbuf, size_t tmpsize)
{
    int fd, index, num_saved;
    off_t offset;
    int ret, err;

    if (pl_get_tempname(filename, tmpbuf, tmpsize))
        return -1;

    /*
     * We always save playlists as UTF-8. Add a BOM only when
     * saving to the .m3u file extension.
     */
    if (is_m3u8_name(filename))
        fd = open(tmpbuf, O_CREAT|O_WRONLY|O_TRUNC, 0666);
    else
        fd = open_utf8(tmpbuf, O_CREAT|O_WRONLY|O_TRUNC);

    if (fd < 0)
        return -1;

    offset = lseek(fd, 0, SEEK_CUR);
    index = playlist->first_index;
    num_saved = 0;

    display_playlist_count(num_saved, ID2P(LANG_PLAYLIST_SAVE_COUNT), true);

    for (int i = 0; i < playlist->amount; ++i, ++index)
    {
        if (index == playlist->amount)
            index = 0;

        /* TODO: Disabled for now, as we can't restore the playlist state yet */
        if (false && action_userabort(TIMEOUT_NOBLOCK))
        {
            err = 1;
            goto error;
        }

        /* Do not save queued files to playlist. */
        if (playlist->indices[index] & PLAYLIST_QUEUED)
            continue;

        if (get_track_filename(playlist, index, tmpbuf, tmpsize) != 0)
        {
            err = -2;
            goto error;
        }

        /* Update seek offset so it points into the new file. */
        playlist->indices[index] &= ~PLAYLIST_INSERT_TYPE_MASK;
        playlist->indices[index] &= ~PLAYLIST_SEEK_MASK;
        playlist->indices[index] |= offset;

        ret = fdprintf(fd, "%s\n", tmpbuf);
        if (ret < 0)
        {
            err = -3;
            goto error;
        }

        offset += ret;
        num_saved++;

        if ((num_saved % PLAYLIST_DISPLAY_COUNT) == 0)
            display_playlist_count(num_saved, ID2P(LANG_PLAYLIST_SAVE_COUNT), false);
    }

    display_playlist_count(num_saved, ID2P(LANG_PLAYLIST_SAVE_COUNT), true);
    close(fd);
    pl_close_playlist(playlist);

    pl_get_tempname(filename, tmpbuf, tmpsize);
    if (rename(tmpbuf, filename))
        return -4;

    strcpy(tmpbuf, filename);
    char *dir = tmpbuf;
    char *file = strrchr(tmpbuf, '/') + 1;
    file[-1] = '\0';

    update_playlist_filename_unlocked(playlist, dir, file);
    return 0;

error:
    close(fd);
    pl_get_tempname(filename, tmpbuf, tmpsize);
    remove(tmpbuf);
    return err;
}

static void pl_reverse(struct playlist_info *playlist, int start, int end)
{
    for (; start < end; start++, end--)
    {
        unsigned long index_swap = playlist->indices[start];
        playlist->indices[start] = playlist->indices[end];
        playlist->indices[end]   = index_swap;

#ifdef HAVE_DIRCACHE
        if (playlist->dcfrefs_handle)
        {
            struct dircache_fileref *dcfrefs = core_get_data(playlist->dcfrefs_handle);
            struct dircache_fileref dcf_swap = dcfrefs[start];
            dcfrefs[start] = dcfrefs[end];
            dcfrefs[end] = dcf_swap;
        }
#endif
    }
}

/*
 * Update the control file after saving the playlist under a new name.
 * A new control file is generated, containing the new playlist filename.
 * Queued tracks are copied to the new control file.
 *
 * On success, the new control file replaces the old control file.
 * On failure, indices may be trashed and the playlist should be
 * reloaded. This may not be possible if the playlist was overwritten.
 */
static int pl_save_update_control(struct playlist_info* playlist,
                                  char *tmpbuf, size_t tmpsize)
{
    int old_fd;
    int err = 0;
    char c;
    bool any_queued = false;

    /* Nothing to update if we don't have any control file */
    if (!playlist->control_created)
        return 0;

    if (pl_get_tempname(playlist->control_filename, tmpbuf, tmpsize))
        return -1;

    /* Close the existing control file, reopen it as read-only */
    pl_close_control(playlist);
    old_fd = open(playlist->control_filename, O_RDONLY);
    if (old_fd < 0)
        return -2;

    /* Create new control file, pointing it at a tempfile */
    playlist->control_fd = open(tmpbuf, O_CREAT|O_RDWR|O_TRUNC, 0666);
    if (playlist->control_fd < 0)
    {
        err = -3;
        goto error;
    }

    /* Write out playlist filename */
    c = playlist->filename[playlist->dirlen-1];
    playlist->filename[playlist->dirlen-1] = '\0';

    err = update_control_unlocked(playlist, PLAYLIST_COMMAND_PLAYLIST,
                                  PLAYLIST_CONTROL_FILE_VERSION, -1,
                                  playlist->filename,
                                  &playlist->filename[playlist->dirlen], NULL);

    playlist->filename[playlist->dirlen-1] = c;

    if (err <= 0)
    {
        err = -4;
        goto error;
    }

    if (playlist->first_index > 0)
    {
        /* rotate indices so they'll be in sync with new control file */
        pl_reverse(playlist, 0, playlist->amount - 1);
        pl_reverse(playlist, 0, playlist->amount - playlist->first_index - 1);
        pl_reverse(playlist, playlist->amount - playlist->first_index, playlist->amount - 1);

        playlist->index = rotate_index(playlist, playlist->index);
        playlist->last_insert_pos = rotate_index(playlist, playlist->last_insert_pos);
        playlist->first_index = 0;
    }

    for (int index = 0; index < playlist->amount; ++index)
    {
        /* We only need to update queued files */
        if (!(playlist->indices[index] & PLAYLIST_INSERT_TYPE_MASK &&
              playlist->indices[index] & PLAYLIST_QUEUED))
            continue;

        /* Read filename from old control file */
        lseek(old_fd, playlist->indices[index] & PLAYLIST_SEEK_MASK, SEEK_SET);
        read_line(old_fd, tmpbuf, tmpsize);

        /* Write it out to the new control file */
        int seekpos;
        err = update_control_unlocked(playlist, PLAYLIST_COMMAND_QUEUE,
                                      index, playlist->last_insert_pos,
                                      tmpbuf, NULL, &seekpos);
        if (err <= 0)
        {
            err = -5;
            goto error;
        }
        /* Update seek offset for the new control file. */
        playlist->indices[index] &= ~PLAYLIST_SEEK_MASK;
        playlist->indices[index] |= seekpos;
        any_queued = true;
    }

    /* Preserve modified state */
    if (playlist_modified(playlist))
    {
        if (any_queued)
        {
            err = update_control_unlocked(playlist, PLAYLIST_COMMAND_FLAGS,
                                          PLAYLIST_FLAG_MODIFIED, 0, NULL, NULL, NULL);
            if (err <= 0)
            {
                err = -6;
                goto error;
            }
        }
        else
        {
            playlist->flags &= ~PLAYLIST_FLAG_MODIFIED;
        }
    }

    /* Clear dirplay flag, since we now point at a playlist */
    playlist->flags &= ~PLAYLIST_FLAG_DIRPLAY;

    /* Reset shuffle seed */
    playlist->seed = 0;
    playlist->shuffled = SHUFFLE_OFF;
    if (playlist == &current_playlist) {
        global_settings.playlist_shuffle = SHUFFLE_OFF;
        iap_on_shuffle_state(global_settings.playlist_shuffle);
    }

    pl_close_control(playlist);
    close(old_fd);
    remove(playlist->control_filename);

    /* TODO: Check for errors? The old control file is gone by this point... */
    pl_get_tempname(playlist->control_filename, tmpbuf, tmpsize);
    rename(tmpbuf, playlist->control_filename);

    playlist->control_fd = open(playlist->control_filename, O_RDWR);
    playlist->control_created = (playlist->control_fd >= 0);

    return 0;

error:
    close(old_fd);
    return err;
}

int playlist_save(struct playlist_info* playlist, char *filename)
{
    char save_path[MAX_PATH+1];
    char tmpbuf[MAX_PATH+1];
    ssize_t pathlen;
    int rc = 0;
    bool reload_tracks = false;

    if (!playlist)
        playlist = &current_playlist;

    pathlen = format_track_path(save_path, filename,
                                sizeof(save_path), PATH_ROOTSTR, -1u);
    if (pathlen < 0)
        return -1;

    cpu_boost(true);
    dc_thread_stop(playlist);
    playlist_write_lock(playlist);

    if (playlist->amount <= 0)
    {
        rc = -1;
        goto error;
    }

    /* Ask if queued tracks should be removed, so that
    playlist can be bookmarked after it's been saved */
    for (int i = playlist->amount - 1; i >= 0; i--)
        if (playlist->indices[i] & PLAYLIST_QUEUED)
        {
            if (reload_tracks || (reload_tracks =
                (yesno_pop(ID2P(LANG_REMOVE_QUEUED_TRACKS)))))
                remove_track_unlocked(playlist, i, false);
            else
                break;
        }

    rc = pl_save_playlist(playlist, save_path, tmpbuf, sizeof(tmpbuf));
    if (rc < 0)
    {
        // TODO: If we fail here, we just need to reparse the old playlist file
        panicf("Failed to save playlist: %d", rc);
        goto error;
    }

    /* User cancelled? */
    if (rc > 0)
        goto error;

    rc = pl_save_update_control(playlist, tmpbuf, sizeof(tmpbuf));
    if (rc)
    {
        // TODO: If we fail here, then there are two possibilities depending on
        // whether we overwrote the old playlist file:
        //
        // - if it still exists, we could reparse it + old control file
        // - otherwise, we need to selectively reload the old control file
        //   and somehow make use of the new playlist file
        //
        // The latter case poses other issues though, like what happens after we
        // resume, because replaying the old control file over the new playlist
        // won't work properly. We could simply choose to reset the control file,
        // seeing as by this point it only contains transient data (queued tracks).
        panicf("Failed to update control file: %d", rc);
        goto error;
    }

error:
    playlist_write_unlock(playlist);
    dc_thread_start(playlist, true);
    cpu_boost(false);
    if (reload_tracks && playlist->started &&
        (audio_status() & AUDIO_STATUS_PLAY))
        audio_flush_and_reload_tracks();
    return rc;
}
