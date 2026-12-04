/***************************************************************************
 *             __________               __   ___.
 *   Open      \______   \ ____   ____ |  | _\_ |__   _______  ___
 *   Source     |       _//  _ \_/ ___\|  |/ /| __ \ /  _ \  \/  /
 *   Jukebox    |    |   (  <_> )  \___|    < | \_\ (  <_> > <  <
 *   Firmware   |____|_  /\____/ \___  >__|_ \|___  /\____/__/\_ \
 *                     \/            \/     \/    \/            \/
 *
 * The shape of the library a car is sent (tracks by key, playlists as lists
 * of keys, the keys played back) follows PodBox's apps-ipod/iap/
 * iap-library.c (GPLv2+); this is written for RockWheel's database.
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

/* iAP2's memory, its library on the database, and the player as a car
 * drives it.
 *
 * The memory is two blocks, held while Settings > Car is iPhone Mode
 * (iAP 2) and given back when it is not, or as a car's session that holds
 * them ends; nothing is allocated as a car connects, which it may do while
 * music plays:
 * - one of a fixed size, the link's buffers, a car's cover's room and the
 *   playlists, taken as the mode is chosen and at boot while it is on;
 * - the table of songs, 12 bytes a database entry, taken as the mode is
 *   chosen and at Updating Library, music stopped, when the database has
 *   outgrown it.
 * The audio buffer gives way to either: a playing track starts again where
 * it was. With the mode off, both are taken at Updating Library for its
 * step alone, music stopped, to make the table's copy again.
 *
 * The table is ready from Updating Library (iap2_library_update()) and
 * from the moment the mode is chosen, never made as a car connects: read
 * from its copy on the disk when that is of the library as it is, else
 * made (below, "the table's copy"). Every song of music by its database
 * entry, with its key.
 * A key is what the car keeps a track by, across connections and boots:
 * - for a song Finder synced, iTunesDB's dbid, from the ids the import
 *   keeps (itunesdb_ids.dat): it stays the same when a sync writes the song
 *   again under another path, as Finder does a few hundred times a week;
 * - for any other song, the hash of its path that the database and iTunesDB
 *   match songs by (itunesdb_path_hash()): stable for as long as the file
 *   stays where it is, which outside Finder's folder is the user's doing.
 * A car holds the library under a revision, which changes with the
 * database's commits and the ids, so a key that does change comes with a
 * new revision, and the car takes the library again.
 *
 * The playlists are those of Music > Playlists' folder, its files and
 * those one folder down, flat, each with up to the pool's room of songs, as
 * their indexes (library_playlists.h) have them at Updating Library. */

#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <stdlib.h>
#include <errno.h>
#include "config.h"
#include "system.h"
#include "kernel.h"
#include "core_alloc.h"
#include "dir.h"
#include "file.h"
#include "audio.h"
#include "button.h"
#include "metadata.h"
#include "playback.h"
#include "playlist.h"
#include "powermgmt.h"
#include "settings.h"
#include "tagcache.h"
#include "itunesdb.h"
#include "library_playlists.h"
#include "playlist_catalog.h"
#include "plugin.h"
#include "misc.h"
#include "storage.h"
#include "string-extra.h"
#include "health_log.h"
#include "root_menu.h"
#include "logf.h"

#include "usb_iap2.h"
#include "iap2.h"

/* The report is written through the uncached view where the controller's
 * driver sends from memory as it stands (ARC, on the PortalPlayer iPods).
 * DesignWare's (iPod 6G) commits the cache over each transfer itself, so
 * there the report is written as any memory is. */
#if CONFIG_USBOTG == USBOTG_ARC
#define REPORT_VIEW(p) UNCACHED_ADDR(p)
#else
#define REPORT_VIEW(p) (p)
#endif

/* the keys of one PlayMediaLibraryItems: a message of 8 KB holds 1000 */
#define JOB_MAX    1024
/* the table's copy (below, "the table's copy") */
#define TABLE_FILE ROCKBOX_DIR "/iap2_table.dat"

/* the block of a fixed size, taken as Car's iPhone Mode is chosen */
struct block
{
    struct iap2_link_mem link;
    uint8_t report[IAP2_REPORT_MAX + 32];
    /* a car's cover's room, and the covers' reader's copy of the playing
     * track's tags (artwork.c) */
    struct iap2_cover_mem cover;
    struct mp3entry reader_id3;
    struct iap2_list lists[IAP2_LISTS_MAX];
    uint32_t list_first[IAP2_LISTS_MAX];   /* its first song in pool */
    uint32_t pool[IAP2_POOL_MAX];
    uint32_t job[JOB_MAX];
    /* the worker's: a track's names as the car is sent them, and the
     * search and the path a job plays the car's songs by */
    char names[6][128];
    struct tagcache_search tcs;
    char path[MAX_PATH];
};

static struct mutex lock;
static bool lock_ready;
static int handle, table_handle;
static struct block *blk;
/* the table, a block of its own sized by the database: a key by entry,
 * then the songs' entries sorted by key */
static uint64_t *keys;
static uint32_t *order;
static int capacity;            /* entries the table has room for */
static bool session;            /* a car's connection holds the memory */
static bool free_at_end;        /* switched off during it */
static bool wanted;             /* the setting is on */
/* An allocation was refused: not tried again at every settings_apply(),
 * as a theme or a colour calls it with music playing, but only at the
 * switch, or at Updating Library with the music stopped (as Last.fm's) */
static bool refused;

/* the table as made */
static volatile bool ready;
static int entries;             /* keys[] in use: the database's entries */
static int live;                /* of them, songs: order[] in use */
static uint32_t revision;
static uint32_t dbids_n;        /* of them, keyed by dbid */
static int lists_n = -1;
static uint32_t pool_used;
/* Files the build went on without for an error another build could see
   through: the ids or an index not opened or read, a folder of playlists
   not opened. Such a table is a car's until the next, but never its copy,
   which would keep the error for as long as the library stays the same. */
static unsigned int build_failures;

/* ---- the memory --------------------------------------------------------- */

static size_t table_size(int cap)
{
    return 8 + (size_t)cap * (sizeof(uint64_t) + sizeof(uint32_t));
}

static void take_lock(void)
{
    mutex_lock(&lock);
}

static void give_lock(void)
{
    mutex_unlock(&lock);
}

static void free_table(void)
{
    take_lock();
    ready = false;
    if (table_handle > 0)
        core_free(table_handle);
    table_handle = 0;
    keys = NULL;
    order = NULL;
    capacity = 0;
    give_lock();
}

static void free_blocks(void)
{
    free_table();
    /* the covers' reader out of its step (artwork.c), which may wait for
     * the disk and reads or writes the block's cover room and tags: it
     * takes the block again at each step, and finds none once it's gone */
    while (iap2_cover_reading())
        sleep(1);
    take_lock();
    if (handle > 0)
        core_free(handle);
    handle = 0;
    blk = NULL;
    lists_n = -1;
    give_lock();
}

/* Never moved, as the USB controller reads the report from the block and
 * the worker reads both without the allocator's lock. The audio buffer
 * gives way, which starts a playing track again where it was but leaves a
 * paused one stopped: that one is put back, paused. */
static int alloc_locked(size_t size)
{
    const bool paused = audio_status() & AUDIO_STATUS_PAUSE;
    unsigned long elapsed = 0, offset = 0;
    if (paused)
    {
        const struct mp3entry *id3 = audio_current_track();
        elapsed = id3 ? id3->elapsed : 0;
        offset = id3 ? id3->offset : 0;
    }
    const int h = core_alloc_ex(size, &buflib_ops_locked);
    if (paused && !(audio_status() & AUDIO_STATUS_PLAY))
    {
        audio_play(elapsed, offset);
        audio_pause();
    }
    return h > 0 ? h : 0;
}

static bool take_block(void)
{
    const int h = alloc_locked(sizeof(struct block));
    if (!h)
        return false;
    take_lock();
    handle = h;
    blk = core_get_data(h);
    memset(blk, 0, sizeof(*blk));
    lists_n = -1;
    give_lock();
    /* the report is written through the uncached view: nothing of it may
     * wait in the cache to be written over it */
    commit_discard_dcache();
    return true;
}

/* room for the database's n entries, and a few more */
static bool take_table(int n)
{
    const int cap = n + n / 16 + 64;
    if (keys && capacity >= n)
        return true;
    free_table();
    const int h = alloc_locked(table_size(cap));
    if (!h)
        return false;
    take_lock();
    table_handle = h;
    keys = (uint64_t *)ALIGN_UP((uintptr_t)core_get_data(h), 8);
    order = (uint32_t *)(keys + cap);
    capacity = cap;
    give_lock();
    return true;
}

static void init_lock(void)
{
    if (!lock_ready)
    {
        mutex_init(&lock);
        lock_ready = true;
    }
}

/* switched off during a car's session: given back now it is over, on the UI
 * thread (iap2_session_ended()) */
static void free_if_off(void)
{
    if (free_at_end && !session)
    {
        free_at_end = false;
        free_blocks();
    }
}

/* At boot and as a .cfg is loaded, the block; the table follows at
 * Updating Library */
void iap2_apply(bool on)
{
    init_lock();
    wanted = on;
    if (!on)
    {
        take_lock();
        free_at_end = true;
        give_lock();
        free_if_off();
        return;
    }
    free_at_end = false;
    if (!blk && !refused && !take_block())
    {
        refused = true;
        logf("iap2: no memory for its block");
    }
}

static void library_update(bool (*go_on)(void), bool at_switch_now);

/* Switched on in Settings: the block and the table at once, for a car
 * connected before the next Updating Library: read from its copy, or made
 * on Updating Library's screen (table_at_switch()), and its copy written
 * there. A refusal before is tried again here. */
void iap2_setting(bool on)
{
    refused = false;
    iap2_apply(on);
    if (on && blk)
        library_update(NULL, true);
    else if (on)
        health_note("newer cars: iPhone Mode chosen, no table (no memory for "
                    "its block)");
}

/* with iPhone Mode on, or its copy there to be kept up (copy_at_update()) */
bool iap2_library_due(void)
{
    return wanted || file_exists(TABLE_FILE);
}

void iap2_library_update(bool (*go_on)(void))
{
    library_update(go_on, false);
}

bool usb_iap2_enabled(void)
{
    return blk != NULL && wanted && !free_at_end;
}

struct iap2_link_mem *iap2_link_mem(void)
{
    return blk ? &blk->link : NULL;
}

uint8_t *iap2_report_buf(void)
{
    if (!blk)
        return NULL;
    uint8_t *p = (uint8_t *)ALIGN_UP((uintptr_t)blk->report, 32);
    return REPORT_VIEW(p);
}

struct mp3entry *iap2_reader_id3(void)
{
    return blk ? &blk->reader_id3 : NULL;
}

struct iap2_cover_mem *iap2_cover_mem(void)
{
    return blk ? &blk->cover : NULL;
}

/* A car's session holds the memory for its length: switched off meanwhile,
 * it is given back once the session ends, on the UI thread, which the
 * end asks with SYS_IAP2_FREE (iap2_session_ended()); a plugin that keeps
 * that event leaves it to the next settings_apply() */
bool iap2_session_begin(void)
{
    init_lock();
    take_lock();
    session = usb_iap2_enabled();
    give_lock();
    return session;
}

void iap2_session_end(void)
{
    take_lock();
    session = false;
    const bool owed = free_at_end;
    give_lock();
    /* kept in the UI's queue whatever else waits there, one of it */
    if (owed)
        button_queue_post_remove_head(SYS_IAP2_FREE, 0);
}

void iap2_session_ended(void)
{
    init_lock();
    free_if_off();
}

/* ---- the table, at Updating Library ------------------------------------- */

static uint64_t key_of_path(const char *path)
{
    const uint64_t h = itunesdb_path_hash(path);
    return h ? h : 1;
}

static void note_progress(int idx);

static void note_entry(int idx, const char *filename,
                       const struct tagcache_numbers *n, void *data)
{
    (void)data;
    note_progress(idx);
    if (idx < 0 || idx >= entries || !filename || n->kind != 0)
        return;
    keys[idx] = key_of_path(filename);
    order[live++] = idx;
}

static int cmp_order(const void *a, const void *b)
{
    const uint64_t x = keys[*(const uint32_t *)a];
    const uint64_t y = keys[*(const uint32_t *)b];
    return x < y ? -1 : x > y;
}

/* order[]'s place of the entry with this key, or -1 */
static int find_key(uint64_t key)
{
    int lo = 0, hi = live - 1;
    while (lo <= hi)
    {
        const int mid = (lo + hi) / 2;
        const uint64_t k = keys[order[mid]];
        if (k == key)
            return mid;
        if (k < key)
            lo = mid + 1;
        else
            hi = mid - 1;
    }
    return -1;
}

/* Finder's songs keyed by their dbids. The ids are sorted by dbid, the
 * table by path hash: each id's place is found first, into the plugin
 * buffer, and the keys changed after, then sorted again. Without the
 * buffer, the paths' hashes stay the keys. */
static uint32_t take_dbids(void)
{
    size_t size = 0;
    uint64_t *found = plugin_is_running() ? NULL : plugin_get_buffer(&size);
    if (!found || size < (size_t)live * sizeof(uint64_t) + 1024 + 8)
        return 0;
    found = (uint64_t *)ALIGN_UP((uintptr_t)found, 8);
    memset(found, 0, (size_t)live * sizeof(uint64_t));
    struct itunesdb_id_pair *pairs = (struct itunesdb_id_pair *)(found + live);
    const size_t room = 1024 / sizeof(*pairs);
    uint32_t head[2], n = 0;
    const int fd = open(ITUNESDB_IDS_FILE, O_RDONLY);
    if (fd < 0)
    {
        /* none is a library without Finder's songs; else an error */
        if (errno != ENOENT)
            build_failures++;
        return 0;
    }
    const ssize_t had = read(fd, head, sizeof(head));
    if (had < 0)
        build_failures++;
    if (had == sizeof(head) && head[0] == ITUNESDB_IDS_MAGIC)
    {
        ssize_t got;
        while ((got = read(fd, pairs, room * sizeof(*pairs))) > 0)
        {
            for (int i = 0; i < got / (ssize_t)sizeof(*pairs); i++)
            {
                const int at = find_key(pairs[i].hash ? pairs[i].hash : 1);
                if (at >= 0 && pairs[i].dbid)
                {
                    found[at] = pairs[i].dbid;
                    n++;
                }
            }
            yield();
        }
        if (got < 0)
            build_failures++;
    }
    close(fd);
    for (int i = 0; i < live; i++)
        if (found[i])
            keys[order[i]] = found[i];
    if (n)
        qsort(order, live, sizeof(*order), cmp_order);
    return n;
}

/* Two songs of one key, as a dbid equal to another song's path hash would
 * make, one in 2^64, or a path twice in a damaged database: the second is
 * left out, so a key names one, with the ids or without them */
static void one_song_a_key(void)
{
    int w = 0;
    for (int i = 0; i < live; i++)
    {
        if (w && keys[order[i]] == keys[order[w - 1]])
            keys[order[i]] = 0;
        else
            order[w++] = order[i];
    }
    live = w;
}

static void list_name(struct iap2_list *l, const char *file)
{
    strmemccpy(l->name, file, sizeof(l->name));
    char *dot = strrchr(l->name, '.');
    if (dot && dot != l->name)
        *dot = '\0';
    /* a character cut short */
    size_t n = strlen(l->name), i = n;
    while (i && ((unsigned char)l->name[i - 1] & 0xC0) == 0x80)
        i--;
    if (i && (unsigned char)l->name[i - 1] >= 0xC0)
    {
        const unsigned char lead = l->name[i - 1];
        const size_t need = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : 2;
        if (n - (i - 1) < need)
            l->name[i - 1] = '\0';
    }
}

static bool is_playlist(const char *name)
{
    const char *dot = strrchr(name, '.');
    return name[0] != '.' && dot
           && (!strcasecmp(dot, ".m3u") || !strcasecmp(dot, ".m3u8"));
}

/* One playlist's songs from its index into the pool, as many as there is
 * room for. The songs are read into the plugin buffer first. */
static void read_playlist(const char *path, const char *name, uint32_t *used)
{
    size_t size = 0;
    struct lp_song *songs = plugin_is_running() ? NULL
                                                : plugin_get_buffer(&size);
    if (!songs || lists_n >= IAP2_LISTS_MAX || *used >= IAP2_POOL_MAX)
        return;
    const int max = MIN(size / sizeof(*songs), IAP2_POOL_MAX - *used);
    struct lp_state state;
    /* none (ENOENT), or one not of the database or the playlist as they
       are (errno left 0), is no failure; an open or a read that failed is */
    errno = 0;
    const int n = lp_index_read(path, songs, max, &state);
    if (n < 0 && errno && errno != ENOENT)
        build_failures++;
    if (n <= 0)
        return;
    struct iap2_list *l = &blk->lists[lists_n];
    uint32_t count = 0;
    for (int i = 0; i < n; i++)
    {
        const uint32_t idx = songs[i].idx;
        if (idx < (uint32_t)entries && keys[idx])
            blk->pool[*used + count++] = idx;
    }
    if (!count)
        return;
    memset(l, 0, sizeof(*l));
    list_name(l, name);
    l->id = key_of_path(path) ^ 0x504C000000000000ull;
    l->count = count;
    blk->list_first[lists_n] = *used;
    *used += count;
    lists_n++;
}

/* false if go_on() cut it short */
static bool read_playlists(const char *dir, int depth, uint32_t *used,
                           bool (*go_on)(void))
{
    DIR *d = opendir(dir);
    if (!d)
    {
        /* the folder, there for catalog_directory_name() or readdir() */
        build_failures++;
        return true;
    }
    struct dirent *e;
    char path[MAX_PATH];
    bool whole = true;
    while (whole && (e = readdir(d)))
    {
        if (go_on && !go_on())
        {
            whole = false;
            break;
        }
        if (e->d_name[0] == '.')
            continue;
        snprintf(path, sizeof(path), "%s/%s", dir, e->d_name);
        const struct dirinfo info = dir_get_info(d, e);
        if (info.attribute & ATTR_DIRECTORY)
        {
            if (depth == 0)
                whole = read_playlists(path, 1, used, go_on);
        }
        else if (is_playlist(e->d_name))
            read_playlist(path, e->d_name, used);
    }
    closedir(d);
    return whole;
}

static void not_ready(void)
{
    take_lock();
    ready = false;
    give_lock();
}

/* On Updating Library's screen at the switch: its bar by the entries read,
   then by the steps after them */
static void (*build_progress)(int done, int total);

static void build_step(int done, int total)
{
    if (build_progress)
        build_progress(done, total);
}

static void note_progress(int idx)
{
    if (build_progress && !(idx & 255))
        build_progress(idx * 7 / 10, entries);
}

/* The table made of the library as it is now, in the memory taken: false
   without the database, or with its playlists cut short by go_on() (then
   ready, but not for its copy) */
static bool table_build(bool (*go_on)(void))
{
    not_ready();
    build_failures = 0;
    entries = MIN(tagcache_entry_count(), capacity);
    live = 0;
    memset(keys, 0, (size_t)entries * sizeof(uint64_t));
    if (!tagcache_read_entries(note_entry, NULL, true))
    {
        logf("iap2 table: no database");
        return false;   /* ready stays false */
    }
    qsort(order, live, sizeof(*order), cmp_order);
    build_step(8, 10);
    dbids_n = take_dbids();
    one_song_a_key();
    build_step(9, 10);

    /* the revision: the database's commit, its songs and how many have
     * dbids; 0 and 1 are the car's for a partial library and the playing
     * track alone */
    uint32_t rev = (uint32_t)tagcache_get_commitid() * 2654435761u
                   ^ (uint32_t)live << 8 ^ dbids_n * 40503u;
    revision = rev > 1 ? rev : 2;

    pool_used = 0;
    char dir[MAX_PATH];
    lists_n = 0;
    bool whole = true;
    if (catalog_directory_name(dir, sizeof(dir)))
        whole = read_playlists(dir, 0, &pool_used, go_on);
    build_step(10, 10);

    take_lock();
    ready = true;
    give_lock();
    logf("iap2 table: %d songs, %lu by dbid, %d playlists",
         live, (unsigned long)dbids_n, lists_n);
    return whole;
}

/* ---- the table's copy --------------------------------------------------- */

/* The table is made of the library as it is: a copy of it on the disk
 * stands for it, read in a fraction of a second, only while the stamp of
 * everything it is made of is the same as when it was written. The stamp
 * (table_stamp()), one 64-bit FNV-1a sum of all these, from memory and the
 * dircache alone (tagcache.h):
 * - this format: the stamp's version, the lists' and the pool's sizes, an
 *   index's song, and the plugin buffer's room, which says whether the
 *   dbids are read and how many of a playlist's songs;
 * - the database (tagcache_table_identity()): the library check's identity,
 *   its commit id, entries and data size, the size and FAT time of its files
 *   (the statistics' aside), Finder's Sort fields and iTunesDB; and each
 *   entry: deleted (the iPod's own Delete makes no commit), its kind (a
 *   sync that changes only that makes none), whether its path is in
 *   memory. The paths themselves, which the keys are hashes of, are those
 *   of the database's files as loaded;
 * - the dbids: itunesdb_ids.dat by its size and FAT time;
 * - the playlists: the catalogue's folder by its path, its playlists and
 *   folders as read_playlists() takes them, in its order, each file by its
 *   size and FAT time; and every index of playlist_index by the same.
 *   lp_index_read() reads an index only if it is of the database's commit
 *   and entries and of the playlist's size.
 * Any doubt has the table made: a plugin running, the database not wholly
 * in memory with its paths, being changed or with a commit put off, the
 * dircache not ready whole, a folder not cached whole. A copy short,
 * damaged or not as table_build() makes them is never taken (copy.c). A
 * table made while a file failed for an error another build could see
 * through (build_failures) is a car's, but never written as the copy.
 *
 * Written under Updating Library's screen, never in the background:
 * - at Updating Library, music stopped: with iPhone Mode on, when it was
 *   made there; with it off, if a copy is there (iPhone Mode was used) and
 *   of another library, made for it in memory taken for that step alone;
 * - as iPhone Mode is chosen, when the table was made on that screen, music
 *   maybe playing: the write takes no memory (iap2_copy_save()), and comes
 *   after the build, which read the playlists' indexes from the disk. The
 *   table's memory, when taken then from the audio buffer, has had a
 *   playing track read again from the disk just before; kept from a car's
 *   session, it hasn't. The track's reads share the disk with the file's
 *   writes, a few hundred KB, request by request, and wait for its open,
 *   close and renames.
 * Read as iPhone Mode is chosen, and at Updating Library with it on. A table
 * read or made gives a car the same: the same keys, order, playlists and
 * revision. */
#define STAMP_VERSION 1

static uint64_t stamp_add(uint64_t h, const void *data, size_t len)
{
    const unsigned char *p = data;
    for (size_t i = 0; i < len; i++)
        h = (h ^ p[i]) * 0x100000001b3ull;
    return h;
}

#ifdef HAVE_TC_RAMCACHE
/* the folders' entries the stamp sums: the ids' file and the playlists, as
   take_dbids() and read_playlists() take them, and every index there is */
static int take_ids(const char *name, bool folder, int depth)
{
    return !folder && depth == 0
           && !strcasecmp(name, strrchr(ITUNESDB_IDS_FILE, '/') + 1)
           ? TAGCACHE_SUM_TAKE : TAGCACHE_SUM_SKIP;
}

static int take_playlist(const char *name, bool folder, int depth)
{
    if (name[0] == '.')
        return TAGCACHE_SUM_SKIP;
    if (folder)
        return depth == 0 ? TAGCACHE_SUM_ENTER : TAGCACHE_SUM_SKIP;
    return is_playlist(name) ? TAGCACHE_SUM_TAKE : TAGCACHE_SUM_SKIP;
}

static int take_index(const char *name, bool folder, int depth)
{
    const char *dot = strrchr(name, '.');
    return !folder && depth == 0 && dot && !strcasecmp(dot, ".idx")
           ? TAGCACHE_SUM_TAKE : TAGCACHE_SUM_SKIP;
}
#endif

/* The stamp of the library as it is now: false, with why, for any doubt */
static bool table_stamp(uint64_t *stamp, const char **why)
{
#ifdef HAVE_TC_RAMCACHE
    if (plugin_is_running())
    {
        *why = "a plugin running";
        return false;
    }
    uint64_t h;
    if (!tagcache_table_identity(&h, why))
        return false;
    char dir[MAX_PATH];
    const bool lists = catalog_directory_name(dir, sizeof(dir));
    const uint32_t format[] = {
        STAMP_VERSION, sizeof(struct iap2_list), IAP2_LISTS_MAX,
        IAP2_POOL_MAX, sizeof(struct lp_song), plugin_buffer_room(), lists,
    };
    h = stamp_add(h, format, sizeof(format));
    if (!tagcache_folder_sum(&h, ROCKBOX_DIR, take_ids, why)
        || (lists && !tagcache_folder_sum(&h, dir, take_playlist, why))
        || !tagcache_folder_sum(&h, LP_INDEX_DIR, take_index, why))
        return false;
    *stamp = h;
    return true;
#else
    *why = "no database in memory";
    return false;
#endif
}

static void table_view(struct iap2_table *t)
{
    t->keys = keys;
    t->order = order;
    t->entries = entries;
    t->live = live;
    t->lists = blk->lists;
    t->list_first = blk->list_first;
    t->pool = blk->pool;
    t->lists_n = lists_n;
    t->used = pool_used;
    t->dbids = dbids_n;
    t->revision = revision;
}

/* The copy read into the table, ready if it was taken: with the library's
   stamp the same after the read as before it, as the stamp's walks yield
   and a commit could have come between its parts */
static enum iap2_copy_result table_load(uint64_t stamp)
{
    struct iap2_table t;
    not_ready();
    table_view(&t);
    const enum iap2_copy_result rc =
        iap2_copy_load(TABLE_FILE, &t, stamp, tagcache_entry_count(), capacity);
    if (rc != IAP2_COPY_LOADED)
        return rc;
    uint64_t again;
    const char *why;
    if (!table_stamp(&again, &why) || again != stamp)
        return IAP2_COPY_STALE;
    entries = t.entries;
    live = t.live;
    lists_n = t.lists_n;
    pool_used = t.used;
    dbids_n = t.dbids;
    revision = t.revision;
    take_lock();
    ready = true;
    give_lock();
    return rc;
}

/* The table just made written, if it was made whole of the library of
   stamp, which is still the library's: "" or why not */
static const char *table_save(bool whole, bool stamped, uint64_t stamp)
{
    if (!stamped)
        return "the library in doubt";
    if (!ready)
        return "the database not read";
    if (!whole)
        return "made in part";
    if (build_failures)
        return "a file failed";
    uint64_t now;
    const char *why;
    if (!table_stamp(&now, &why) || now != stamp)
        return "the library changed meanwhile";
    struct iap2_table t;
    table_view(&t);
    return iap2_copy_save(TABLE_FILE, &t, stamp) ? "" : "the write failed";
}

static const char *copy_said(const char *why, enum iap2_copy_result rc)
{
    if (why)
        return why;
    switch (rc)
    {
    case IAP2_COPY_NONE:  return "no copy";
    case IAP2_COPY_STALE: return "the copy of another library";
    default:              return "the copy damaged";
    }
}

static unsigned long now_us(void)
{
#ifdef USEC_TIMER
    return USEC_TIMER;
#else
    return (unsigned long)current_tick * (1000000 / HZ);
#endif
}

static long ms_since(unsigned long start)
{
    return (long)((now_us() - start) / 1000);
}

/* ---- the table, as iPhone Mode is chosen and at Updating Library -------- */

/* The block, and room in the table for the database's entries now, taken
   if may_alloc: false, the table not ready, without them or without the
   database in memory, and why for health.log */
static bool table_memory(bool may_alloc, const char **why)
{
    if (!blk && may_alloc)
    {
        refused = !take_block();
        if (refused)
            logf("iap2: no memory for its block");
    }
    if (!blk)
    {
        *why = may_alloc ? "no memory for its block"
                         : "no block, music playing";
        return false;
    }
    if (!tagcache_is_in_ram())
    {
        /* the last table may be of an older database: none, until the
         * database is in memory again */
        not_ready();
        *why = "the database not in memory";
        return false;
    }
    const int n = tagcache_entry_count();
    if ((!keys || capacity < n) && (!may_alloc || !take_table(n)))
    {
        logf("iap2 table refused: %d entries", n);
        not_ready();
        *why = may_alloc ? "no memory for the table"
                         : "the table to grow, music playing";
        return false;
    }
    return true;
}

/* the switch's, for its screen */
static struct
{
    bool stamped, load;
    uint64_t stamp;
    enum iap2_copy_result rc;
    const char *not_saved;      /* table_save()'s */
} at_switch;

static void switch_work(void (*progress)(int done, int total))
{
    if (at_switch.load)
    {
        at_switch.rc = table_load(at_switch.stamp);
        if (at_switch.rc == IAP2_COPY_LOADED)
            return;
    }
    build_progress = progress;
    const bool whole = table_build(NULL);
    build_progress = NULL;
    /* under the same screen, for the next switch to read */
    at_switch.not_saved = table_save(whole, at_switch.stamped,
                                     at_switch.stamp);
}

/* As iPhone Mode is chosen, music maybe playing: the copy read if it's of
   the library now; else, or for a hard disk asleep, whose spin-up the read
   would wait for, Updating Library's screen first, the table made under it
   and its copy written (or the copy read first if it can be) */
static void table_at_switch(void)
{
    const unsigned long start = now_us();
    const char *why = NULL;
    at_switch.stamped = table_stamp(&at_switch.stamp, &why);
    at_switch.rc = IAP2_COPY_NONE;
    at_switch.not_saved = "";
    const bool asleep = !disk_is_flash() && !storage_disk_is_active();
    at_switch.load = at_switch.stamped && asleep;
    if (at_switch.stamped && !asleep)
    {
        at_switch.rc = table_load(at_switch.stamp);
        if (at_switch.rc == IAP2_COPY_LOADED)
        {
            health_note("newer cars: iPhone Mode chosen, the table read, "
                        "%d songs, %ld ms", live, ms_since(start));
            return;
        }
    }
    library_work_shown(switch_work);
    if (at_switch.rc == IAP2_COPY_LOADED)
        health_note("newer cars: iPhone Mode chosen, the table read under "
                    "Updating Library (the disk asleep), %d songs, %ld ms",
                    live, ms_since(start));
    else
        health_note("newer cars: iPhone Mode chosen, the table made under "
                    "Updating Library (%s), %d songs, %ld ms, %s%s",
                    copy_said(why, at_switch.rc), ready ? live : 0,
                    ms_since(start),
                    *at_switch.not_saved ? "not written: " : "written",
                    at_switch.not_saved);
}

/* At Updating Library with iPhone Mode on: the copy read if it's of the
   library now, else the table made and written */
static void table_at_update(bool (*go_on)(void))
{
    const unsigned long start = now_us();
    uint64_t stamp = 0;
    const char *why = NULL;
    const bool stamped = table_stamp(&stamp, &why);
    enum iap2_copy_result rc = IAP2_COPY_NONE;
    if (stamped)
    {
        rc = table_load(stamp);
        if (rc == IAP2_COPY_LOADED)
        {
            health_note("newer cars: the table read, %d songs, %ld ms", live,
                        ms_since(start));
            return;
        }
    }
    const bool whole = table_build(go_on);
    const char *not_saved = table_save(whole, stamped, stamp);
    health_note("newer cars: the table made (%s), %d songs, %ld ms, %s%s",
                copy_said(why, rc), ready ? live : 0, ms_since(start),
                *not_saved ? "not written: " : "written", not_saved);
}

/* At Updating Library with iPhone Mode off, music stopped: a copy there, as
   iPhone Mode was used, made again if the library changed since, in memory
   taken for this step and given back after */
static void copy_at_update(bool (*go_on)(void))
{
    uint64_t was;
    if (blk || (audio_status() & AUDIO_STATUS_PLAY)
        || !file_exists(TABLE_FILE))
        return;
    const unsigned long start = now_us();
    uint64_t stamp = 0;
    const char *why = NULL;
    const bool stamped = table_stamp(&stamp, &why);
    if (!stamped)
    {
        /* made again at the next one, or at the switch */
        health_note("newer cars: the copy not looked at (%s), %ld ms", why,
                    ms_since(start));
        return;
    }
    if (iap2_copy_stamp(TABLE_FILE, &was) && was == stamp)
        return;
    if (!tagcache_is_in_ram() || !take_block())
    {
        health_note("newer cars: the copy not made again (%s)",
                    tagcache_is_in_ram() ? "no memory for its block"
                                         : "the database not in memory");
        return;
    }
    bool whole = false;
    const char *not_saved = "no memory";
    if (take_table(tagcache_entry_count()))
    {
        whole = table_build(go_on);
        not_saved = table_save(whole, stamped, stamp);
    }
    health_note("newer cars: the copy made again, %d songs, %ld ms, %s%s",
                ready ? live : 0, ms_since(start),
                *not_saved ? "not written: " : "written", not_saved);
    free_blocks();
}

static void library_update(bool (*go_on)(void), bool at_switch_now)
{
    free_if_off();
    if (!wanted)
    {
        if (!at_switch_now)
            copy_at_update(go_on);
        return;
    }
    /* memory is taken with music playing only at the switch; Updating
       Library's music is stopped, and a refused block is tried again there */
    const char *why;
    if (!table_memory(at_switch_now
                      || !(audio_status() & AUDIO_STATUS_PLAY), &why))
    {
        health_note("newer cars: %sno table (%s), %d entries",
                    at_switch_now ? "iPhone Mode chosen, " : "", why,
                    tagcache_entry_count());
        return;
    }
    if (at_switch_now)
        table_at_switch();
    else
        table_at_update(go_on);
}

/* ---- the library, for the control session ------------------------------- */

int iap2_lib_slots(void)
{
    return ready ? live : 0;
}

uint32_t iap2_lib_revision(void)
{
    return ready && live ? revision : 0;
}

static uint64_t name_id(int kind, const char *name, const char *also)
{
    uint64_t h = 0xcbf29ce484222325ull ^ (uint64_t)kind << 56;
    for (const char *s = name; *s; s++)
        h = (h ^ (uint8_t)*s) * 1099511628211ull;
    if (also)
        for (const char *s = also; *s; s++)
            h = (h ^ (uint8_t)*s) * 1099511628211ull;
    return h ? h : 1;
}

bool iap2_lib_track(int n, struct iap2_track *t)
{
    static const int tags[6] = {
        tag_title, tag_album, tag_artist, tag_albumartist, tag_genre,
        tag_composer,
    };
    const char **out[6] = {
        &t->title, &t->album, &t->artist, &t->albumartist, &t->genre,
        &t->composer,
    };
    memset(t, 0, sizeof(*t));
    take_lock();
    if (!ready || n < 0 || n >= live)
    {
        give_lock();
        return false;
    }
    const int idx = order[n];
    t->key = keys[idx];
    for (int i = 0; i < 6; i++)
        if (tagcache_get_string(idx, tags[i], blk->names[i],
                                sizeof(blk->names[i])))
            *out[i] = blk->names[i];
    struct tagcache_numbers num;
    if (tagcache_get_numbers(idx, &num) && num.length > 0)
        t->length = num.length;
    long v = tagcache_get_numeric_ram(idx, tag_tracknumber);
    t->tracknum = v > 0 ? v : 0;
    v = tagcache_get_numeric_ram(idx, tag_discnumber);
    t->discnum = v > 0 ? v : 0;
    give_lock();

    if (t->album)
        t->album_id = name_id(1, t->album,
                              t->albumartist ? t->albumartist : t->artist);
    if (t->artist)
        t->artist_id = name_id(2, t->artist, NULL);
    if (t->albumartist)
        t->albumartist_id = name_id(2, t->albumartist, NULL);
    if (t->genre)
        t->genre_id = name_id(3, t->genre, NULL);
    if (t->composer)
        t->composer_id = name_id(4, t->composer, NULL);
    return true;
}

int iap2_lib_playlists(const struct iap2_list **all)
{
    if (!ready || lists_n < 0)
        return -1;
    if (all)
        *all = blk->lists;
    return lists_n;
}

uint64_t iap2_lib_list_key(const struct iap2_list *l, uint32_t i)
{
    uint64_t key = 0;
    take_lock();
    if (ready && l >= blk->lists && l < blk->lists + lists_n && i < l->count)
    {
        const uint32_t idx = blk->pool[blk->list_first[l - blk->lists] + i];
        key = idx < (uint32_t)entries ? keys[idx] : 0;
    }
    give_lock();
    return key;
}

/* the key of the playing track: its entry's, else its path's */
static uint64_t key_of(const struct mp3entry *id3)
{
    uint64_t key = 0;
    take_lock();
    if (ready && id3->tagcache_idx > 0 && id3->tagcache_idx <= entries)
        key = keys[id3->tagcache_idx - 1];
    give_lock();
    return key ? key : key_of_path(id3->path);
}

/* ---- jobs --------------------------------------------------------------- */

/* The work that waits for playback and the disk, done on the worker after
 * the reports and the tick are answered, as usbiap's iAP1 jobs are: the
 * playlist's lock makes it wait for a list the iPod itself is building,
 * which it would run inside on the UI thread, nested in that build's
 * passing of events (action_userabort()). Meanwhile the car's reports wait
 * in usb_iap.c's ring; one it drops, if the job outlasts the ring, costs a
 * message, not the link (link.c takes a gap from a car that never sends a
 * packet again). Each does nothing for a car that has gone since it asked
 * (usbiap's session count). Set by the protocol and run by iap2_run_jobs()
 * on the same thread, nothing waits for an event that could be lost. */
enum { JOB_PLAY = 1, JOB_SHUFFLE = 2, JOB_REPEAT = 4 };
static unsigned jobs;
static unsigned int job_gen;        /* the session that asked */
static int job_count, job_first;

void iap2_jobs_reset(void)
{
    jobs = 0;
}

/* run at the next tick, which comes at once */
static void post_job(unsigned job)
{
    job_gen = iap2_port_session();
    jobs |= job;
    iap2_port_tick_soon(1);
}

bool iap2_lib_play_keys(const uint8_t *keys, size_t n, uint32_t start)
{
    if (!blk || (jobs & JOB_PLAY))
        return false;
    int count = 0, first = 0;
    take_lock();
    for (size_t i = 0; ready && i < n && count < JOB_MAX; i++)
    {
        uint64_t key = 0;
        for (int b = 0; b < 8; b++)
            key = key << 8 | keys[i * 8 + b];
        const int at = find_key(key);
        if (at < 0)
            continue;
        if (i <= start)
            first = count;
        blk->job[count++] = order[at];
    }
    give_lock();
    if (!count)
        return false;
    job_count = count;
    job_first = first;
    iap2_log("iap2 play %d of %u keys from %d", count, (unsigned)n, first);
    post_job(JOB_PLAY);
    return true;
}

/* The car's songs as the queue, from the one it chose, in two passes as
 * usbiap's queue_new(): the songs read through first, the user's queue left
 * as it is, so that a list none of whose songs can be had, or a car gone
 * meanwhile, changes nothing; then the queue replaced, the inserts stopped
 * if the car goes. There is no copy of the old queue to put back then. */
static void play_job(unsigned int gen)
{
    struct tagcache_search *tcs = &blk->tcs;
    char *path = blk->path;
    struct playlist_insert_context c;

    /* not to wait for a commit, as after a sync at Updating Library: the car's
       reports wait meanwhile */
    if (tagcache_search_would_wait() || !tagcache_search(tcs, tag_filename))
    {
        iap2_log("iap2 play refused: the database is busy");
        return;
    }
    int songs = 0, start = 0;
    for (int i = 0; i < job_count; i++)
    {
        if (tagcache_retrieve(tcs, blk->job[i], tag_filename, path,
                              sizeof(blk->path)) && path[0])
        {
            if (i < job_first)
                start++;
            songs++;
        }
        if (!(i & 63) && !iap2_port_live(gen))
            break;
    }
    if (!songs || !iap2_port_live(gen)
        || playlist_create(NULL, NULL) == -1)
    {
        tagcache_search_finish(tcs);
        return;
    }
    int inserted = 0;
    if (playlist_insert_context_create(NULL, &c, PLAYLIST_INSERT_LAST, false,
                                       false) >= 0)
    {
        for (int i = 0; i < job_count && iap2_port_live(gen); i++)
        {
            if (tagcache_retrieve(tcs, blk->job[i], tag_filename, path,
                                  sizeof(blk->path)) && path[0]
                && playlist_insert_context_add(&c, path) >= 0)
                inserted++;
        }
    }
    playlist_insert_context_release(&c);
    tagcache_search_finish(tcs);
    if (!inserted)
        return;
    playlist_sync(NULL);
    if (!iap2_port_live(gen))
        return;
    if (start >= inserted)
        start = 0;
    /* shuffled from the chosen song with Shuffle on, as a selection plays
     * from an iAP1 car and on the iPod */
    if (global_settings.playlist_shuffle)
        start = playlist_shuffle(current_tick, start);
    playlist_start(start, 0, 0);
}

/* on the worker, from usb_iap2_tick() */
void iap2_run_jobs(void)
{
    const unsigned now = jobs;
    const unsigned int gen = job_gen;
    if (!now)
        return;
    if (!blk || !iap2_port_live(gen))
    {
        jobs &= ~now;
        return;
    }
    if (now & JOB_PLAY)
        play_job(gen);
    if ((now & JOB_SHUFFLE) && iap2_port_live(gen))
    {
        global_settings.playlist_shuffle =
            global_settings.playlist_shuffle ? SHUFFLE_OFF : SHUFFLE_SONGS;
        settings_save();
        if (audio_status() & AUDIO_STATUS_PLAY)
            playlist_reorder(global_settings.playlist_shuffle);
    }
    if ((now & JOB_REPEAT) && iap2_port_live(gen))
    {
        /* off, all, one, off: as the car's button turns */
        global_settings.repeat_mode =
            global_settings.repeat_mode == REPEAT_OFF ? REPEAT_ALL :
            global_settings.repeat_mode == REPEAT_ALL ? REPEAT_ONE :
            REPEAT_OFF;
        settings_save();
        if (audio_status() & AUDIO_STATUS_PLAY)
            audio_flush_and_reload_tracks();
    }
    jobs &= ~now;
}

/* ---- the player --------------------------------------------------------- */

static uint32_t path_hash32(const char *s)
{
    uint32_t h = 2166136261u;
    while (*s)
        h = (h ^ (uint8_t)*s++) * 16777619u;
    return h;
}

bool iap2_player_now(struct iap2_now *np)
{
    memset(np, 0, sizeof(*np));
    if (!(audio_status() & AUDIO_STATUS_PLAY))
        return false;
    const struct mp3entry *id3 = audio_current_track();
    if (!id3 || !id3->path[0])
        return false;
    np->key = key_of(id3);
    np->hash = path_hash32(id3->path);
    np->title = id3->title;
    if (!np->title || !*np->title)
    {
        const char *slash = strrchr(id3->path, '/');
        np->title = slash ? slash + 1 : id3->path;
    }
    np->album = id3->album;
    np->artist = id3->artist;
    np->albumartist = id3->albumartist;
    np->length = id3->length;
    np->elapsed = id3->elapsed;
    np->tracknum = id3->tracknum;
    return true;
}

int iap2_player_state(void)
{
    const int status = audio_status();
    return status & AUDIO_STATUS_PAUSE ? 2 : status & AUDIO_STATUS_PLAY ? 1 : 0;
}

int iap2_player_queue_index(void)
{
    return MAX(0, playlist_get_display_index() - 1);
}

int iap2_player_queue_count(void)
{
    return MAX(0, playlist_amount());
}

bool iap2_player_shuffle(void)
{
    return global_settings.playlist_shuffle != SHUFFLE_OFF;
}

int iap2_player_repeat(void)
{
    return global_settings.repeat_mode == REPEAT_ONE ? 1 :
           global_settings.repeat_mode == REPEAT_ALL ? 2 : 0;
}

bool iap2_player_next_follows(void)
{
    const int amount = playlist_amount();
    switch (global_settings.repeat_mode)
    {
    case REPEAT_ALL:
    case REPEAT_SHUFFLE:    /* the playlist reshuffled at its end */
        return amount > 1;
    case REPEAT_OFF:
        return playlist_get_display_index() < amount
               || (global_settings.next_folder
                   && playlist_allow_dirplay(NULL));
    default:                /* one, A-B: the same track again */
        return false;
    }
}

uint32_t iap2_player_change_lead(void)
{
#ifdef HAVE_CROSSFADE
    /* as pcmbuf.c decides for a change by itself, and marks it its fade-out
     * before the end (crossfade_start()) */
    bool fades;
    switch (global_settings.crossfade)
    {
    case CROSSFADE_ENABLE_AUTOSKIP:
    case CROSSFADE_ENABLE_ALWAYS:
        fades = true;
        break;
    case CROSSFADE_ENABLE_SHUFFLE:
    case CROSSFADE_ENABLE_SHUFFLE_OR_MANSKIP:
        fades = global_settings.playlist_shuffle == SHUFFLE_SONGS;
        break;
    default:
        fades = false;
        break;
    }
    if (fades)
        return (global_settings.crossfade_fade_out_delay
                + global_settings.crossfade_fade_out_duration) * 1000u;
#endif
    return 0;
}

int iap2_player_wake_disk(void)
{
    if (disk_is_flash())
        return 0;
    const bool on = storage_disk_is_active();
    storage_wake_disk();
    return on ? 2 : 1;
}

void iap2_player_press(uint16_t usage)
{
    long button = BUTTON_NONE;
    const int state = iap2_player_state();
    switch (usage)
    {
    /* Play while stopped resumes in place, quietly, as an iAP1 car's */
    case 0xCD:
        if (state == 0)
            iap2_player_resume();
        else
            button = BUTTON_MULTIMEDIA_PLAYPAUSE;
        break;
    case 0xB0: if (state != 1) iap2_player_resume(); break;
    case 0xB1: if (state == 1) button = BUTTON_MULTIMEDIA_PLAYPAUSE; break;
    case 0xB5: button = BUTTON_MULTIMEDIA_NEXT; break;
    case 0xB6: button = BUTTON_MULTIMEDIA_PREV; break;
    case 0xB7: button = BUTTON_MULTIMEDIA_STOP; break;
    case 0xB3: button = BUTTON_MULTIMEDIA_FFWD; break;
    case 0xB4: button = BUTTON_MULTIMEDIA_REW; break;
    case 0xE9: button = BUTTON_MULTIMEDIA_VOLUME_UP; break;
    case 0xEA: button = BUTTON_MULTIMEDIA_VOLUME_DOWN; break;
    case 0xB9:              /* Random Play: saves the settings, reorders */
        post_job(JOB_SHUFFLE);
        break;
    case 0xBC:              /* Repeat */
        post_job(JOB_REPEAT);
        break;
    }
    if (button != BUTTON_NONE)
        button_queue_try_post(button, 0);
    iap2_log("iap2 button %04x", usage);
}

void iap2_player_seek(uint32_t ms)
{
    if (audio_status() & AUDIO_STATUS_PLAY)
        audio_ff_rewind(ms);
}

void iap2_player_name(char *buf, size_t size)
{
    strmemccpy(buf, itunesdb_device_name(), size);
}

int iap2_player_charging(void)
{
#if CONFIG_CHARGING >= CHARGING_MONITOR
    if (charge_state == CHARGING || charge_state == TOPOFF
        || charge_state == TRICKLE)
        return 1;
#endif
    return 2;
}

int iap2_player_battery(void)
{
    return battery_level();
}
