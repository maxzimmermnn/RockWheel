/***************************************************************************
 *             __________               __   ___.
 *   Open      \______   \ ____   ____ |  | _\_ |__   _______  ___
 *   Source     |       _//  _ \_/ ___\|  |/ /| __ \ /  _ \  \/  /
 *   Jukebox    |    |   (  <_> )  \___|    < | \_\ (  <_> > <  <
 *   Firmware   |____|_  /\____/ \___  >__|_ \|___  /\____/__/\_ \
 *                     \/            \/     \/    \/            \/
 *
 * Copyright (C) 2005 by Miika Pekkarinen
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
 *                    TagCache API
 *
 *       ----------x---------x------------------x-----
 *                 |         |                  |              External
 * +---------------x-------+ |       TagCache   |              Libraries
 * | Modification routines | |         Core     |
 * +-x---------x-----------+ |                  |
 *   | (R/W)   |             |                  |           |
 *   |  +------x-------------x-+  +-------------x-----+     |
 *   |  |                      x==x Filters & clauses |     |
 *   |  | Search routines      |  +-------------------+     |
 *   |  |                      x============================x DirCache
 *   |  +-x--------------------+                            | (optional)
 *   |    | (R)                                             |
 *   |    | +-------------------------------+  +---------+  |
 *   |    | | DB Commit (sort,unique,index) |  |         |  |
 *   |    | +-x--------------------------x--+  | Control |  |
 *   |    |   | (R/W)                    | (R) | Thread  |  |
 *   |    |   | +----------------------+ |     |         |  |
 *   |    |   | | TagCache DB Builder  | |     +---------+  |
 *   |    |   | +-x-------------x------+ |                  |
 *   |    |   |   | (R)         | (W)    |                  |
 *   |    |   |   |          +--x--------x---------+        |
 *   |    |   |   |          | Temporary Commit DB |        |
 *   |    |   |   |          +---------------------+        |
 * +-x----x-------x--+                                      |
 * | TagCache RAM DB x==\(W) +-----------------+            |
 * +-----------------+   \===x                 |            |
 *   |    |   |   |      (R) |  Ram DB Loader  x============x DirCache
 * +-x----x---x---x---+   /==x                 |            | (optional)
 * | Tagcache Disk DB x==/   +-----------------+            |
 * +------------------+                                     |
 *
 */

#if !defined(PLUGIN)

/*#define LOGF_ENABLE*/
/*#define LOGF_CLAUSES define to enable logf clause matching (LOGF_ENABLE req'd) */

#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>
#ifdef APPLICATION
#include <unistd.h> /* readlink() */
#include <limits.h> /* PATH_MAX */
#endif
#include "config.h"
#include "ata_idle_notify.h"
#include "thread.h"
#include "kernel.h"
#include "system.h"
#include "logf.h"
#include "string-extra.h"
#include "usb.h"
#include "metadata.h"
#include "tagcache.h"
#include "applimits.h"
#include "yesno.h"
#include "core_alloc.h"
#include "crc32.h"
#include "misc.h"
#include "settings.h"
#include "dir.h"
#include "pathfuncs.h"
#ifndef __PCTOOL__
#include "disk_use.h"
#endif
#include "debug.h"
#include "dircache.h"
#include "errno.h"
#include "sortkey.h"
#include "radix_sort.h"
#ifdef __PCTOOL__
#define qsort_yielding qsort
#endif

#ifndef __PCTOOL__
#include "lang.h"
#include "eeprom_settings.h"
#include "itunesdb.h"
#include "root_menu.h"
#include "audio.h"
#ifndef PLUGIN
#include <stddef.h>
#include "music_search.h"
#include "smart_playlists.h"
#include "library_playlists.h"
#include "timefuncs.h"
#include "scrobbler.h"
#include "storage.h"
#include "panic.h"
#include "crash_log.h"
#include "version.h"
#endif
#endif
#define USR_CANCEL false
#else/*!defined(PLUGIN)*/
#define USR_CANCEL (tc_stat.commit_delayed == true)
#define qsort_yielding qsort /* the plugin's, rb->qsort */
#endif /*!defined(PLUGIN)*/
/* the library check's fingerprint, which has it skipped when nothing it
   reads changed (fp_check_skip()) */
#if defined(HAVE_TC_RAMCACHE) && !defined(__PCTOOL__) && !defined(PLUGIN)
#define TAGCACHE_FINGERPRINT
#endif
#if defined(PLUGIN) || defined(__PCTOOL__)
#define health_note(...) do { } while (0) /* the firmware's own log */
#define health_fat_reads(reads, us) (*(reads) = *(us) = 0)
#define health_note_fat_reads(...) do { } while (0)
#else
#include "health_log.h"
#endif
/*
 * Define this to support non-native endian tagcache files.
 * Databases are always written in native endian so this is
 * basically only necessary to support databases generated
 * by the PC database tool.
 *
 * Adds around 0.5-1.0k of code.
 */
#define TAGCACHE_SUPPORT_FOREIGN_ENDIAN

/* Allow a little drift to the filename ordering (should not be too high/low). */
#define POS_HISTORY_COUNT 4

/* RockWheel's own format, "RWD" and its number. Raise it for any layout
   change (the asserts below) or a change in what a tag means (they can't
   see it). */
#define TAGCACHE_FORMAT 3
#define TAGCACHE_MAGIC  (0x52574400 | TAGCACHE_FORMAT)
/* older layouts whose statistics are restored: RockWheel up to 1.3, Rockbox */
#define TAGCACHE_MAGIC_ROCKWHEEL 0x54434811
#define TAGCACHE_MAGIC_ROCKBOX   0x54434810

/* Dump store/restore header version 'TCSxx'. */
#define TAGCACHE_STATEFILE_MAGIC 0x54435301

/* How much to allocate extra space for ramcache. */
#define TAGCACHE_RESERVE 32768

/*
 * Define how long one entry must be at least (longer -> less memory at commit).
 * Must be at least 4 bytes in length for correct alignment.
 */
#define TAGFILE_ENTRY_CHUNK_LENGTH   8

/* Used to guess the necessary buffer size at commit. */
#define TAGFILE_ENTRY_AVG_LENGTH   16

/* Max events in the internal tagcache command queue. */
#define TAGCACHE_COMMAND_QUEUE_LENGTH 32

/* Idle time before committing events in the command queue. */
#define TAGCACHE_COMMAND_QUEUE_COMMIT_DELAY  HZ*2

/* Dont commit database_tmp data. */
#define TAGCACHE_FILE_NOCOMMIT  "database_commit.ignore"

/* Temporary database containing new tags to be committed to the main db. */
#define TAGCACHE_FILE_TEMP       "database_tmp.tcd"

/* The entries the scan's adds again, as their files or their tags in
   iTunesDB changed: the commit of its file deletes them as it takes their
   new ones, so that the database loses none before those are whole
   (commit_replaced()). Made and removed with the scan's file. */
#define TAGCACHE_FILE_REPLACED   "database_replaced.tcd"
/* There while a commit owes the pass that deletes the strings no entry uses
   any more, as one cut short or failed left them (commit_replaced()) */
#define TAGCACHE_FILE_SWEEP      "database_sweep.tcd"

/* The main database master index and numeric data. */
#define TAGCACHE_FILE_MASTER     "database_idx.tcd"

/* The main database string data. */
#define TAGCACHE_FILE_INDEX      "database_%d.tcd"

/* A commit writes the master index and the sorted tag files anew under
   these names, and puts them in place of the old ones once all are done. */
#define TAGCACHE_FILE_MASTER_NEW "database_idx.new"
#define TAGCACHE_FILE_INDEX_NEW  "database_%d.new"

/* How to undo a commit a reboot cut short, or to finish it. */
#define TAGCACHE_FILE_JOURNAL    "database_journal.tcd"

/* ASCII dumpfile of the DB contents. */
#define TAGCACHE_FILE_CHANGELOG  "database_changelog.txt"

/* Serialized DB. */
#define TAGCACHE_STATEFILE       "database_state.tcd"

/* There once a scan has read the compilation mark of every song outside
   Finder's folder, which the entries a firmware before had made lack
   (compilations_due) */
#define TAGCACHE_FILE_COMPILATIONS "database_compilations.tcd"

/* The Sort fields and the order's mark are the firmware's: the commit's
   plugin and the PC's database tool sort by the names alone, and leave the
   firmware to sort again once */
#if !defined(PLUGIN) && !defined(__PCTOOL__)
#define TAGCACHE_SORT_FIELDS

/* The rules and the Sort fields the tag files were sorted by at a commit: a
   database sorted otherwise, as by an older firmware, is sorted again once
   (order_stale()) */
#define TAGCACHE_FILE_ORDER      "database_order.tcd"
#define TAGCACHE_FILE_ORDER_NEW  "database_order.new"
#define ORDER_MAGIC              0x52424f52 /* "RBOR" */
/* The Sort fields of the songs outside Finder's folder, from their files'
   tags (tagcache.h): those the database has, its next ones from a commit
   until it's done, and those of the songs a scan found, until committed */
#define TAGCACHE_FILE_SORT       "database_sort.tcd"
#define TAGCACHE_FILE_SORT_NEW   "database_sort.new"
#define TAGCACHE_FILE_SORT_SCAN  "database_sort_tmp.tcd"
struct order_mark {
    uint32_t magic;
    uint32_t rules;     /* ORDER_RULES() */
    int32_t commitid;   /* of the database sorted */
    uint32_t finder;    /* the crc of Finder's Sort fields it had */
};
/* The rules: SORTKEY_RULES_VERSION, and above it the alphabets sorted before
   the Latin one, the menu language's (sortkey.h); none, as in the marks from
   before there were any, leaves it the version alone */
#define ORDER_RULES(first)   (SORTKEY_RULES_VERSION | (uint32_t)(first) << 16)
#define ORDER_VERSION(rules) ((rules) & 0xffff)
#define ORDER_FIRST(rules)   ((rules) >> 16)
/* After the mark, the letters Quick Scroll shows over lists of names
   (sortkey_initial()), as the tag files it marks have them: for each tag a
   list can be of, where each letter begins in its file, noted as the commit
   writes it, from what it sorted by, the Sort field if a name has one. A
   tag's ideographs, each a letter of its own, may run out of its room: from
   the last place kept on, the letter isn't known. */
#define INITIALS_PER_TAG 96
/* Han's letters at most, of a commit that has it first (tempbuf_sort()) */
#define INITIALS_HAN_FIRST 40
static const unsigned char initial_tags[] = {
    tag_artist, tag_album, tag_genre, tag_title, tag_composer, tag_albumartist,
    tag_virt_canonicalartist,
};
#define INITIAL_TAGS ARRAYLEN(initial_tags)
static struct initials {
    uint16_t count[INITIAL_TAGS];
    int32_t seek[INITIAL_TAGS][INITIALS_PER_TAG];
    uint16_t letter[INITIAL_TAGS][INITIALS_PER_TAG]; /* 0 for none */
} initials;
/* the commit id of the database they're of, -1 while they're of none */
static int32_t initials_commit = -1;

/* a database of another format, set aside for its statistics while this one
   is built; the mark goes last, after the import */
#define TAGCACHE_RESTORE
#define TAGCACHE_FILE_OLD_MASTER "database_old_idx.tcd"
#define TAGCACHE_FILE_OLD_NAMES  "database_old_4.tcd" /* tag_filename's */
#define TAGCACHE_FILE_OLD_MARK   "database_old.tcd"
#endif /* !PLUGIN && !__PCTOOL__ */

/* Flags */
#define FLAG_DELETED     0x0001  /* Entry has been removed from db */
#define FLAG_DIRCACHE    0x0002  /* Filename is a dircache pointer */
#define FLAG_DIRTYNUM    0x0004  /* Numeric data has been modified */
#define FLAG_TRKNUMGEN   0x0008  /* Track number has been generated  */
#define FLAG_RESURRECTED 0x0010  /* Statistics data has been resurrected */
/* temp file only: restored statistics; keep its commit id, even 0 */
#define FLAG_RESTORED    0x0020
/* The file's tags say it's part of a compilation (struct mp3entry's
   compilation): Music > Compilations lists it, if outside Finder's folder,
   whose songs have iTunesDB's mark (ITUNESDB_COMPILATION). In the flags,
   which every format keeps as they are, as an older firmware does */
#define FLAG_COMPILATION 0x0040

/* an entry of TAGCACHE_FILE_REPLACED, after its magic: the entry the scan
   added again, as it was then */
struct replaced_entry {
    int32_t idx_id;
    int32_t name_seek;  /* its tag_seek[tag_filename] */
    int32_t mtime;      /* its tag_seek[tag_mtime] */
    int32_t unused;
};

#ifdef __PCTOOL__
#define yield() do { } while(0)
#define sim_sleep(timeout) do { } while(0)
#define do_timed_yield() do { } while(0)
static void db_log(const char *prefix, const char *msg);
#endif

#ifdef __PCTOOL__
#define DB_LOG(__prefix, __file) db_log(__prefix, __file)
#else
#define DB_LOG(...)
#endif

#ifndef __PCTOOL__
/* Tag Cache thread. */
static struct event_queue tagcache_queue SHAREDBSS_ATTR;
static long tagcache_stack[(DEFAULT_STACK_SIZE + 0x4000)/sizeof(long)];
static const char tagcache_thread_name[] = "tagcache";
#endif

/* Previous path when scanning directory tree recursively. */
static char curpath[TAGCACHE_BUFSZ];
/* Shared buffer for several build_index fns to reduce stack usage */
static char build_idx_buf[TAGCACHE_BUFSZ];
static const long build_idx_bufsz = sizeof(build_idx_buf);
/* Used when removing duplicates. */
static char *tempbuf;     /* Allocated when needed. */
static long tempbufidx;   /* Current location in buffer. */
static size_t tempbuf_size; /* Buffer size (TEMPBUF_SIZE). */
static long tempbuf_left; /* Buffer space left. */
static long tempbuf_pos;
#ifndef __PCTOOL__
static int tempbuf_handle;
#endif

#define SORTED_TAGS_COUNT 9
#define TAGCACHE_IS_UNIQUE(tag) TAGCACHE_TAG_IN(TAGCACHE_UNIQUE_TAGS, tag)
#define TAGCACHE_IS_NUMERIC_OR_NONUNIQUE(tag) \
    TAGCACHE_TAG_IN(TAGCACHE_NUMERIC_TAGS | ~TAGCACHE_UNIQUE_TAGS, tag)

/* Uniqued tags (we can use these tags with filters and conditional clauses). */
#define TAGCACHE_UNIQUE_TAGS (TAG_BIT(tag_artist) | TAG_BIT(tag_album) | \
    TAG_BIT(tag_genre) | TAG_BIT(tag_composer) | TAG_BIT(tag_comment) | \
    TAG_BIT(tag_albumartist) | TAG_BIT(tag_grouping) | \
    TAG_BIT(tag_virt_canonicalartist))

/* String presentation of the tags defined in tagcache.h. Must be in correct order! */
static const char * const tags_str[] = { "artist", "album", "genre", "title",
    "filename", "composer", "comment", "albumartist", "grouping", "year",
    "discnumber", "tracknumber", "canonicalartist", "bitrate", "length",
    "playcount", "rating", "playtime", "lastplayed", "commitid", "mtime",
    "lastelapsed", "lastoffset", "date", "dateadded"
#if !defined(LOGF_ENABLE) || !defined(LOGF_CLAUSES)
};
#define logf_clauses(...) do { } while(0)
#else /* strings for logf debugging */
    "tag_virt_basename", "tag_virt_length_min", "tag_virt_length_sec",
    "tag_virt_playtime_min", "tag_virt_playtime_sec",
    "tag_virt_entryage", "tag_virt_autoscore", "tag_virt_kind",
    "tag_virt_compilation"
};
/* more debug strings */
static const char * const tag_type_str[] = {
    [clause_none] = "clause_none", [clause_is] = "clause_is",
    [clause_is_not] = "clause_is_not", [clause_gt] = "clause_gt",
    [clause_gteq] = "clause_gteq", [clause_lt] = "clause_lt",
    [clause_lteq] = "clause_lteq", [clause_contains] = "clause_contains",
    [clause_not_contains] = "clause_not_contains",
    [clause_begins_with] = "clause_begins_with",
    [clause_not_begins_with] = "clause_not_begins_with",
    [clause_ends_with] = "clause_ends_with",
    [clause_not_ends_with] = "clause_not_ends_with",
    [clause_oneof] = "clause_oneof",
    [clause_contains_oneof] = "clause_contains_oneof",
    [clause_begins_oneof] = "clause_begins_oneof",
    [clause_ends_oneof] = "clause_ends_oneof",
    [clause_not_oneof] = "clause_not_oneof",
    [clause_not_contains_oneof] = "clause_not_contains_oneof",
    [clause_not_begins_oneof] = "clause_not_begins_oneof",
    [clause_not_ends_oneof] = "clause_not_ends_oneof",
    [clause_logical_or] = "clause_logical_or"
 };
#define logf_clauses logf
#endif /* !defined(LOGF_ENABLE) || !defined(LOGF_CLAUSES) */

#if defined(PLUGIN)
char *itoa_buf(char *buf, size_t bufsz, long int i)
{
    snprintf(buf, bufsz, "%ld", i);
    return buf;
}
#endif

/* Status information of the tagcache. */
static struct tagcache_stat tc_stat;

/* Queue commands. */
enum tagcache_queue {
    Q_STOP_SCAN = 0,
    Q_START_SCAN,
    Q_IMPORT_CHANGELOG,
    Q_UPDATE,
    Q_REBUILD,
    Q_IMPORT_ITUNES,
    Q_SYNCED,
    Q_COVERS_CHANGED,
    Q_CHECK_OUTSIDE,
    Q_LOAD_RAM,
    Q_RESORT,

    /* Internal tagcache command queue. */
    CMD_UPDATE_MASTER_HEADER,
    CMD_UPDATE_NUMERIC,
};

struct tagcache_command_entry {
    int32_t command;
    int32_t idx_id;
    int32_t tag;
    int32_t data;
};

#ifndef __PCTOOL__
static struct tagcache_command_entry command_queue[TAGCACHE_COMMAND_QUEUE_LENGTH];
static volatile int command_queue_widx = 0;
static volatile int command_queue_ridx = 0;
static struct mutex command_queue_mutex SHAREDBSS_ATTR;
#endif

/* Tag database structures. */

/* Variable-length tag entry in tag files. */
struct tagfile_entry {
    int32_t tag_length;  /* Length of the data in bytes including '\0' */
    int32_t idx_id;      /* Corresponding entry location in index file of not unique tags */
    char tag_data[0];  /* Begin of the tag data */
};

/* Fixed-size tag entry in master db index. */
struct index_entry {
    int32_t tag_seek[TAG_COUNT]; /* Location of tag data or numeric tag data */
    int32_t flag;                /* Status flags */
};

/* Header is the same in every file. */
struct tagcache_header {
    int32_t magic;       /* Header version number */
    int32_t datasize;    /* Data size in bytes */
    int32_t entry_count; /* Number of entries in this file */
};

struct master_header {
    struct tagcache_header tch;
    int32_t serial; /* Increasing counting number */
    int32_t commitid; /* Number of commits so far */
    int32_t dirty;
    /* so other formats can read the statistics */
    int32_t header_size;
    int32_t entry_size;
};

static struct master_header current_tcmh;

/* a commit of no new entries goes through, to sort the database again */
static bool commit_resorting;
/* the alphabets the commit sorts before the Latin one (sortkey.h): the menu
   language's; none for the commit's plugin and the PC's database tool */
static unsigned commit_first;


#ifdef HAVE_TC_RAMCACHE

#define TC_ALIGN_PTR(p, type, gap_out_p) \
    ({ typeof (p) __p = (p);                                  \
       typeof (p) __palgn = ALIGN_UP(__p, __alignof__(type)); \
       *(gap_out_p) = (char *)__palgn - (char *)__p;          \
       __palgn; })

#define IF_TCRCDC(...) IF_DIRCACHE(__VA_ARGS__)

#ifdef HAVE_DIRCACHE
#define tcrc_dcfrefs \
    ((struct dircache_fileref *)(tcramcache.hdr->tags[tag_filename] + \
                                  sizeof (struct tagcache_header)))
#endif /* HAVE_DIRCACHE */

/* Header is created when loading database to ram. */
struct ramcache_header {
    char *tags[TAG_COUNT];       /* Tag file content (dcfrefs if tag_filename) */
    int entry_count[TAG_COUNT];  /* Number of entries in the indices. */
    struct index_entry indices[0]; /* Master index file content */
};

#ifdef HAVE_EEPROM_SETTINGS
struct statefile_header {
    int32_t magic;                /* Statefile version number */
    struct master_header mh;      /* Header from the master index */
    struct ramcache_header *hdr;  /* Old load address of hdr for relocation */
    struct tagcache_stat tc_stat;
};
#endif /* HAVE_EEPROM_SETTINGS */

/* In-RAM ramcache structure (not persisted) */
static struct tcramcache
{
    struct ramcache_header *hdr;      /* allocated ramcache_header */
    int handle;                       /* buffer handle */
} tcramcache;

static inline void tcrc_buffer_lock(void)
{
    core_pin(tcramcache.handle);
}

static inline void tcrc_buffer_unlock(void)
{
    core_unpin(tcramcache.handle);
}

#else /* ndef HAVE_TC_RAMCACHE */

#define IF_TCRCDC(...)

#endif /* HAVE_TC_RAMCACHE */

/**
 * Full tag entries stored in a temporary file waiting
 * for commit to the cache. */
struct temp_file_entry {
    int32_t tag_offset[TAG_COUNT];
    int16_t tag_length[TAG_COUNT];
    int32_t flag;
    int32_t data_length;
};

_Static_assert(TAGCACHE_FORMAT == 3 && TAG_COUNT == 25
               && sizeof(struct index_entry) == 104
               && sizeof(struct master_header) == 32
               && sizeof(struct temp_file_entry) == 160,
               "the database's layout changed: raise TAGCACHE_FORMAT");
/* Fixed for good, so formats restore each other: the statistics' tag
   positions, the flags as the last word, the header's start, the names
   file's entries; a rating 0..10, a last play below 0x40000000 a serial, else
   a time; the date added in local seconds, 0 unknown. */
_Static_assert(tag_filename == 4 && tag_playcount == 15 && tag_rating == 16
               && tag_playtime == 17 && tag_lastplayed == 18
               && tag_commitid == 19 && tag_lastelapsed == 21
               && tag_lastoffset == 22 && tag_dateadded == 24
               && offsetof(struct index_entry, flag)
                  == sizeof(struct index_entry) - sizeof(int32_t)
               && offsetof(struct master_header, tch.entry_count) == 8
               && offsetof(struct master_header, serial) == 12
               && offsetof(struct master_header, commitid) == 16
               && offsetof(struct master_header, header_size) == 24
               && offsetof(struct master_header, entry_size) == 28
               && sizeof(struct tagcache_header) == 12
               && sizeof(struct tagfile_entry) == 8,
               "the places of the statistics are kept for good");
_Static_assert(TAG_COUNT_ALL <= 64, "a tag past the masks: make them wider");

#ifndef TAGCACHE_RESTORE
static inline bool restoring(void) { return false; }
static inline bool restore_load(void) { return true; }
static inline void restore_free(void) {}
static inline void restore_apply(uint64_t hash, struct temp_file_entry *e)
{
    (void)hash; (void)e;
}
static inline void restore_numbers(struct master_header *mh) { (void)mh; }
#endif

struct tempbuf_id_list {
    long id;
    struct tempbuf_id_list *next;
};

struct tempbuf_searchidx {
    long idx_id;
    char *str;
    int seek;
    struct tempbuf_id_list idlist;
    /* what it sorts by, worked out as it's put in: from str + key, past its
       article, or from its Sort field after it; and its group, <Untagged>'s
       first (GROUP_UNTAGGED) and then sortkey_group()'s, each one higher */
    uint16_t key;
    uint8_t group;
};
#define GROUP_UNTAGGED 0

/* The strings of a unique tag in the commit by their crc: each was checked
   against every other one before, which went with the square of the
   library's size. Heads of chains by the crc's low bits, and each entry's
   next, -1 ending them. */
static int32_t *crc_heads, *crc_next;
static uint32_t crc_mask;

/* Lookup buffer for fixing messed up index while after sorting. */
static long commit_entry_count;
/* The master file while a commit works on it, in memory at the end of the
   commit's buffer: rewritten on the disk for every sorted tag, it took the
   commit longer than anything else. The entries already in the database
   come first, then the new ones. */
static struct master_header commit_mh;
static struct index_entry *commit_idx;
static size_t commit_full_size; /* of the buffer, with it */
static long lookup_buffer_depth;
static struct tempbuf_searchidx **lookup;

/* Used when building the temporary file. */
static int cachefd = -1, filenametag_fd;

/* the check without a sync, of the songs copied outside Finder's folder:
   what is in iPod_Control is iTunesDB's, not looked through */
static bool scan_outside;
#ifndef __PCTOOL__
static struct search_roots_ll *scan_roots; /* the scan's, for the count */
static bool outside_counted;
static int outside_known; /* the songs outside Finder's folder known, still there */
static uint32_t outside_images; /* their folders' images, as a sum */
static bool outside_images_valid;
static void count_outside(void);
#ifdef TAGCACHE_FINGERPRINT
/* the check's songs outside Finder's folder kept, whose folder its walk
   doesn't go through: the fingerprint, which sums that walk, can't stand
   for them */
static int outside_unwalked;
static bool scan_walks_folder_of(const char *path);
/* the check's look at the files of Finder's folder went through */
static bool synced_pass_done;
#endif
/* The scan reads the tags of the songs outside Finder's folder it already
   has, which an older firmware added without their compilation marks: once,
   until a whole scan has (TAGCACHE_FILE_COMPILATIONS); and those it found
   marked */
static bool compilations_due;
static int compilations_found;
static bool db_file_exists(const char* filename);
#endif

/* The tag files and the temporary file are written through this, a block
 * at a time: a write() for each part of each entry took the iPod as long
 * for a few bytes as for a few KB, most of a commit, and 2.8 ms a new file
 * in a scan */
static char tagfile_wbuf[8192];
static size_t tagfile_wbuf_used;

static bool tagfile_wbuf_flush(int fd)
{
    ssize_t used = tagfile_wbuf_used;
    tagfile_wbuf_used = 0;
    return used == 0 || write(fd, tagfile_wbuf, used) == used;
}

static bool tagfile_wbuf_put(int fd, const void *data, size_t len)
{
    if (tagfile_wbuf_used + len > sizeof(tagfile_wbuf)
        && !tagfile_wbuf_flush(fd))
        return false;
    if (len > sizeof(tagfile_wbuf))
        return write(fd, data, len) == (ssize_t)len;
    memcpy(tagfile_wbuf + tagfile_wbuf_used, data, len);
    tagfile_wbuf_used += len;
    return true;
}

/* an import, a check or a commit left for want of room on the disk, until
   tagcache_take_no_space() */
static volatile bool no_space;
/* the scan stopped for a failed write or no room: its files are removed */
static bool scan_failed;

static void scan_write_failed(void)
{
    if (!scan_failed)
        health_note("library scan stopped: write failed, errno %d", errno);
    if (errno == ENOSPC)
        no_space = true;
    scan_failed = true;
}

/* Files and folders a pass over the disk went on without, for an error a
   later pass could see through: a folder or a song not opened, a song's
   read that failed, an entry not read, a gone file's entry not removed, a
   file the dircache couldn't say is there. Counted from each library
   check's start: its fingerprint isn't saved after one, and the next boot
   or USB session checks again. A song read whole whose tags make no sense
   isn't one (read_song_tags()). */
static unsigned int check_failures;

static void check_failed(void)
{
    check_failures++;
}

#if defined(TAGCACHE_FINGERPRINT) \
    && ((CONFIG_PLATFORM & PLATFORM_NATIVE) || defined(SIMULATOR))
/* the file layer tells a song's reads failed from its tags not making
   sense (file_watch_reads()) */
#define TAGCACHE_READ_WATCH
#include "hang.h"
/* Songs whose reads all succeeded, one cut short only by the file's end
   aside, and whose tags still couldn't be made out: the same at the next
   check, while the file is as it is. The fingerprint holds each by its
   name, size and FAT time, and by a hash of its whole content made then,
   which the decision to skip the check reads again (fp_unreadable_same()):
   a good copy put in its place with the same name, size and time is seen.
   As many as UNREADABLE_MAX, of UNREADABLE_BYTES_MAX in all, don't keep
   the check from being skipped; more do, as one larger does, the full
   check then reading only its head as it parses it. Noted, the first by
   its path, for a user to find. Counted from each check's start, as
   check_failures. */
#define UNREADABLE_MAX 8
/* The bytes of the songs remembered so, each and in all: the decision to
   skip reads them again whole on the UI thread, at boot and after USB, the
   menu waiting meanwhile. 16 MB is a few seconds from the iPod's drive,
   well within the hang catcher's 20 s for a UI away from its buttons
   (hang.h), which a sideloaded video or a damaged album-long FLAC could
   otherwise pass. */
#define UNREADABLE_BYTES_MAX (16 * 1024 * 1024)
struct fp_unreadable
{
    uint64_t content;          /* content_hash() */
    char path[MAX_PATH];
};
static unsigned int check_unreadable;  /* all met, remembered or not */
static unsigned int unreadable_kept;   /* in unreadable[] */
static off_t unreadable_bytes;         /* theirs */
/* past the limits: one larger than all may be, or with the room in all
   taken, which keep the save from being made, as a ninth does */
static unsigned int unreadable_too_big, unreadable_over_total;
static struct fp_unreadable unreadable[UNREADABLE_MAX];
static char unreadable_first[MAX_PATH]; /* for the note */

/* The reads of a song's content: the database thread's for the check, in
   1 KB; the UI's for the decision to skip, in 8 KB, its read again then
   fewer reads of the disk. Any size that is a multiple of 4 gives the same
   sum (content_hash()). */
#define CHECK_CONTENT_BUF 1024
#define SKIP_CONTENT_BUF  8192
static unsigned char check_content_buf[CHECK_CONTENT_BUF];

/* A file's whole content from its start, a 64-bit FNV-1a sum of its 32-bit
   words, then of its length: false if a read failed. Read in reads of size
   bytes, a multiple of 4, each but the last whole, so the words are the
   same whatever the size. On the UI thread (ui), each read tells the hang
   catcher the UI goes on (hang_ui_alive()): the bytes are bounded
   (UNREADABLE_BYTES_MAX), and the loop ends at the file's end or a
   failed read. */
static bool content_hash(int fd, uint64_t *hash, unsigned char *buf,
                         size_t size, bool ui)
{
    uint64_t h = 0xcbf29ce484222325ull, len = 0;
    if (lseek(fd, 0, SEEK_SET) != 0)
        return false;
    file_watch_reads(fd);
    ssize_t n;
    unsigned int chunks = 0;
    while ((n = read(fd, buf, size)) > 0)
    {
        if (ui)
            hang_ui_alive();
        ssize_t i = 0;
        for (; i + 4 <= n; i += 4)
        {
            uint32_t w;
            memcpy(&w, buf + i, 4);
            h = (h ^ w) * 0x100000001b3ull;
        }
        for (; i < n; i++)
            h = (h ^ buf[i]) * 0x100000001b3ull;
        len += n;
        if (!(++chunks & 63))
            yield();
    }
    const bool failed = n < 0 || file_watched_reads_failed();
    file_watch_reads(-1);
    *hash = (h ^ len) * 0x100000001b3ull;
    return !failed;
}

/* A song's tags read through its own descriptor, its reads watched: false
   for none, with a failure (check_failed()) where the file couldn't be
   opened or a read of it failed, as a later check could get through; else
   the song is unreadable as it is, its content summed then. */
static bool read_song_tags(struct mp3entry *id3, const char *path, int afmt,
                           int flags)
{
    const int fd = open(path, O_RDONLY);
    if (fd < 0)
    {
        check_failed();
        return false;
    }
    file_watch_reads(fd);
    const bool got = get_metadata_afmt(id3, fd, path, afmt, flags);
    bool failed = file_watched_reads_failed();
    file_watch_reads(-1);
    if (!got && !failed)
    {
        /* Summed only while there's room for it among those remembered:
           past the limits the save is refused (check_incomplete()) and
           nothing more is read for it, as the full check, which then runs
           at every boot, parses only the song's head */
        const off_t size = ffilesize(fd);
        if (size < 0)
        {
            failed = true;
            health_note("library check: an unreadable song's size not"
                        " read: %s", path);
        }
        else if (unreadable_kept >= UNREADABLE_MAX)
            ;   /* a ninth: counted below, which refuses the save */
        else if (size > UNREADABLE_BYTES_MAX)
        {
            if (!unreadable_too_big++)
                health_note("library check: an unreadable song too big to"
                            " remember, %ld bytes: %s", (long)size, path);
        }
        else if (unreadable_bytes + size > UNREADABLE_BYTES_MAX)
        {
            if (!unreadable_over_total++)
                health_note("library check: unreadable songs over %d MB in"
                            " all, with %ld bytes more: %s",
                            UNREADABLE_BYTES_MAX >> 20, (long)size, path);
        }
        else
        {
            uint64_t content = 0;
            failed = !content_hash(fd, &content, check_content_buf,
                                   CHECK_CONTENT_BUF, false);
            if (!failed)
            {
                struct fp_unreadable *u = &unreadable[unreadable_kept++];
                u->content = content;
                memset(u->path, 0, sizeof(u->path));
                strmemccpy(u->path, path, sizeof(u->path));
                unreadable_bytes += size;
            }
        }
        if (!failed && !check_unreadable++)
            strmemccpy(unreadable_first, path, sizeof(unreadable_first));
    }
    close(fd);
    if (got)
        return true;
    if (failed)
        check_failed();
    return false;
}
#endif

static void scan_put(const void *data, size_t len)
{
    if (!scan_failed && !tagfile_wbuf_put(cachefd, data, len))
        scan_write_failed();
}

/* A scan's file's data synced before the header that counts it goes over
   the one at the start: the sync of a header written after the data reached
   the disk with the header's sector before the file's new size, and a reset
   between them left a header counting more than the file held. Flushed out
   of the drive's write cache too, which keeps no order of its own. */
static bool scan_sync(int fd)
{
#if !defined(__PCTOOL__) && !defined(PLUGIN)
    if (fsync(fd) < 0)
        return false;
#ifdef HAVE_STORAGE_FLUSH
    storage_flush();
#endif
    return true;
#else
    (void)fd;
    return true;
#endif
}

static int total_entry_count = 0;
static int data_size = 0;
static int processed_dir_count;

/* Thread safe locking */
static volatile int write_lock;
static volatile int read_lock;
#if !defined(PLUGIN) && !defined(__PCTOOL__)
static void command_queue_write(bool keep);
static void run_command_queue(bool force);
#endif

static bool delete_entry(long idx_id);
static bool delete_entry_in(long idx_id, int masterfd, long count, int *fds,
                            bool sweep_after);
static void sweep_unused_tags(int masterfd, long count, int *fds);
static const char *sweep_unused_tags_in(int masterfd, long count, int *fds,
                                        int32_t *room, long room_count);
/* the entries that aren't deleted, -1 until they have been counted */
static int song_count = -1;

static inline void str_setlen(char *buf, size_t len)
{
    buf[len] = '\0';
}

const char* tagcache_tag_to_str(int tag)
{
    return tags_str[tag];
}

#ifdef TAGCACHE_SUPPORT_FOREIGN_ENDIAN
static void swap_tagfile_entry(struct tagfile_entry *buf)
{
    if (tc_stat.econ)
    {
        buf->tag_length = swap32(buf->tag_length);
        buf->idx_id = swap32(buf->idx_id);
    }
}

static void swap_index_entry(struct index_entry *buf)
{
    if (tc_stat.econ)
    {
        for (int i = 0; i < TAG_COUNT; ++i)
            buf->tag_seek[i] = swap32(buf->tag_seek[i]);
        buf->flag = swap32(buf->flag);
    }
}

static void swap_tagcache_header(struct tagcache_header *buf)
{
    if (tc_stat.econ)
    {
        buf->magic = swap32(buf->magic);
        buf->datasize = swap32(buf->datasize);
        buf->entry_count = swap32(buf->entry_count);
    }
}

static void swap_master_header(struct master_header *buf)
{
    if (tc_stat.econ)
    {
        swap_tagcache_header(&buf->tch);
        buf->serial = swap32(buf->serial);
        buf->commitid = swap32(buf->commitid);
        buf->dirty = swap32(buf->dirty);
        buf->header_size = swap32(buf->header_size);
        buf->entry_size = swap32(buf->entry_size);
    }
}
#else
static void swap_tagfile_entry(struct tagfile_entry *buf) { (void)buf; }
static void swap_index_entry(struct index_entry *buf) { (void)buf; }
static void swap_tagcache_header(struct tagcache_header *buf) { (void)buf; }
static void swap_master_header(struct master_header *buf) { (void)buf; }
#endif

static ssize_t read_tagfile_entry(int fd, struct tagfile_entry *buf)
{
    ssize_t ret = read(fd, buf, sizeof(*buf));
    if (ret == sizeof(*buf) && tc_stat.econ)
        swap_tagfile_entry(buf);

    return ret;
}

enum e_read_errors {
    e_SUCCESS = 0,
    e_SUCCESS_LEN_ZERO = 1,
    e_ENTRY_SIZEMISMATCH,
    e_TAG_TOOLONG,
    e_TAG_SIZEMISMATCH
};

static enum e_read_errors
read_tagfile_entry_and_tag(int fd, struct tagfile_entry *tfe,
                           char* buf, int bufsz)
{
    if (read_tagfile_entry(fd, tfe) != sizeof(struct tagfile_entry))
        return e_ENTRY_SIZEMISMATCH;

    /* a damaged file's negative length too: it wrote before buf */
    long tag_length = tfe->tag_length;
    if ((unsigned long)tag_length >= (unsigned long)bufsz)
        return e_TAG_TOOLONG;

    if (tag_length > 0 && read(fd, buf, tag_length) != tag_length)
        return e_TAG_SIZEMISMATCH;

    str_setlen(buf, tag_length);
    return (tag_length > 0 && *buf) ? e_SUCCESS : e_SUCCESS_LEN_ZERO;
}

static ssize_t read_index_entries(int fd, struct index_entry *buf, size_t count)
{
    ssize_t ret = read(fd, buf, sizeof(*buf) * count);
    for (ssize_t i = 0; i < ret; i += sizeof(*buf))
        swap_index_entry(buf++);

    return ret;
}

static ssize_t write_index_entries(int fd, struct index_entry *buf, size_t count)
{
#ifdef TAGCACHE_SUPPORT_FOREIGN_ENDIAN
    /* one at a time only when they are to be swapped: a write() costs about
       as much for one as for all of them */
    if (tc_stat.econ)
    {
        ssize_t ret = 0;
        for (; count > 0; count--)
        {
            struct index_entry e = *buf++;
            swap_index_entry(&e);

            ssize_t rc = write(fd, &e, sizeof(e));
            if (rc < 0)
                return rc;
            ret += rc;
        }

        return ret;
    }
#endif
    return write(fd, buf, sizeof(*buf) * count);
}

static ssize_t read_tagcache_header(int fd, struct tagcache_header *buf)
{
    ssize_t ret = read(fd, buf, sizeof(*buf));
    if (ret == sizeof(*buf))
        swap_tagcache_header(buf);

    return ret;
}

static ssize_t write_tagcache_header(int fd, struct tagcache_header *buf)
{
    struct tagcache_header e = *buf;
    swap_tagcache_header(&e);
    return write(fd, &e, sizeof(e));
}

static ssize_t read_master_header(int fd, struct master_header *buf)
{
    ssize_t ret = read(fd, buf, sizeof(*buf));
    if (ret == sizeof(*buf))
        swap_master_header(buf);

    return ret;
}

static ssize_t write_master_header(int fd, struct master_header *buf)
{
    struct master_header e = *buf;
    swap_master_header(&e);
    return write(fd, &e, sizeof(e));
}

/*
 * open_db_fd and remove_db_file are noinline to minimize stack usage
 */
static int NO_INLINE open_db_fd(const char* filename, int mode)
{
    char buf[MAX_PATH];

    if(mode & O_CREAT)
    {
        if (mkdir(tc_stat.db_path) < 0 && errno != EEXIST)
            return -1;
    }

    return open_pathfmt(buf, sizeof(buf), mode, "%s/%s",
                        tc_stat.db_path, filename);
}

static int NO_INLINE remove_db_file(const char* filename)
{
    char buf[MAX_PATH];

    snprintf(buf, sizeof(buf), "%s/%s",
             tc_stat.db_path, filename);

    return remove(buf);
}

/* over the file named to, if there is one */
static int NO_INLINE rename_db_file(const char *from, const char *to)
{
    char frompath[MAX_PATH], topath[MAX_PATH];

    snprintf(frompath, sizeof(frompath), "%s/%s", tc_stat.db_path, from);
    snprintf(topath, sizeof(topath), "%s/%s", tc_stat.db_path, to);

    return rename(frompath, topath);
}

/* the scan's files for the commit: its new entries, and their Sort fields */
static void remove_scan_files(void)
{
    /* the list first: one left alone would be taken by the next commit's
       file, a sort's, for its own (commit_replaced()) */
    remove_db_file(TAGCACHE_FILE_REPLACED);
    remove_db_file(TAGCACHE_FILE_TEMP);
#ifdef TAGCACHE_SORT_FIELDS
    remove_db_file(TAGCACHE_FILE_SORT_SCAN);
#endif
}

#if !defined(__PCTOOL__) && !defined(PLUGIN)
static bool room_for(unsigned long need_kb)
{
    sector_t free_kb = 0;
    volume_size(IF_MV(0,) NULL, &free_kb);
    if (free_kb >= need_kb)
        return true;
    logf("no room: %lu KB free, %lu KB needed", (unsigned long)free_kb,
         need_kb);
    health_note("library update stopped: no room, %lu KB free, %lu KB needed",
                (unsigned long)free_kb, need_kb);
    no_space = true;
    return false;
}

static off_t db_file_size(const char *name)
{
    const int fd = open_db_fd(name, O_RDONLY);
    if (fd < 0)
        return 0;
    const off_t size = ffilesize(fd);
    close(fd);
    return size;
}

/* KB of the database's files: at least what a commit writes anew beside
   them */
static unsigned long db_files_kb(void)
{
    char name[32];
    off_t size = db_file_size(TAGCACHE_FILE_MASTER);
#ifdef TAGCACHE_SORT_FIELDS
    size += db_file_size(TAGCACHE_FILE_SORT);
#endif
    for (int i = 0; i < TAG_COUNT; i++)
    {
        if (TAGCACHE_IS_NUMERIC(i))
            continue;
        snprintf(name, sizeof(name), TAGCACHE_FILE_INDEX, i);
        size += db_file_size(name);
    }
    return size / 1024;
}

/* the larger of the commit's new files (at most the old ones and the new
   entries) and the files made after it, as Play Counts' stamp and Search's
   names (a quarter KB a song; a seventh measured with 13k) */
static bool commit_room(int tmpfd, long new_entries)
{
    const unsigned long songs = new_entries
        + db_file_size(TAGCACHE_FILE_MASTER) / sizeof(struct index_entry);
    /* the files opened once: MAX() over the call would open them twice */
    const unsigned long files_kb = db_files_kb() + ffilesize(tmpfd) / 1024;
    return room_for(MAX(files_kb, songs / 4) + 1024);
}
#else
#define room_for(need_kb) true
#define commit_room(tmpfd, new_entries) true
#endif

/* From the commit's swap of the files until they're all in place
   (commit_swap()), and until a retry finishes a swap that failed: the files
   may be old and new mixed, and one may be missing for a moment. They're
   not opened meanwhile. Such a refusal leaves tc_stat.ready alone, which the
   swap's end sets: a lookup that found the master missing during the swap
   switched the database off until the commit's end. */
static volatile bool swap_pending;

static int open_tag_fd(struct tagcache_header *hdr, int tag, bool write)
{
    int fd;
    char fname[MAX_PATH];

    if (TAGCACHE_IS_NUMERIC(tag) || tag < 0 || tag >= TAG_COUNT
        || swap_pending)
        return -1;

    fd = open_pathfmt(fname, sizeof(fname),
                      write ? O_RDWR : O_RDONLY, "%s/" TAGCACHE_FILE_INDEX,
                      tc_stat.db_path, tag);
    if (fd < 0)
    {
        logf("%s failed: tag=%d write=%d file= " TAGCACHE_FILE_INDEX,
             __func__, tag, write, tag);
        tc_stat.ready = false;
        return fd;
    }

    /* Check the header. */
    if (read_tagcache_header(fd, hdr) != sizeof(struct tagcache_header) ||
        hdr->magic != TAGCACHE_MAGIC)
    {
        logf("header error");
        tc_stat.ready = false;
        close(fd);
        return -2;
    }

    return fd;
}

static int open_master_fd(struct master_header *hdr, bool write)
{
    int fd;
    int rc;

    if (swap_pending)
        return -1;
    fd = open_db_fd(TAGCACHE_FILE_MASTER, write ? O_RDWR : O_RDONLY);
    if (fd < 0)
    {
        logf("master file open failed for R/W");
        tc_stat.ready = false;
        return fd;
    }

    rc = read(fd, hdr, sizeof(struct master_header));
    if (rc != sizeof(struct master_header))
    {
        logf("master file read failed");
        close(fd);
        return -1;
    }

    /* Tagcache files can have either endianness. A device will always
     * create files in its native endianness, but we accept non-native
     * endian files for compatibility reasons. */
    if (hdr->tch.magic == TAGCACHE_MAGIC)
        tc_stat.econ = false;
#ifdef TAGCACHE_SUPPORT_FOREIGN_ENDIAN
    else if (hdr->tch.magic == swap32(TAGCACHE_MAGIC))
    {
        tc_stat.econ = true;
        swap_master_header(hdr);
    }
#endif
    else
    {
        logf("master file bad magic: %08lx\n", (unsigned long)hdr->tch.magic);
        close(fd);
        return -2;
    }

    return fd;
}

static void remove_files(void)
{
    int i;
    char buf[MAX_PATH];
    const int bufsz = sizeof(buf);
    logf("%s", __func__);

    tc_stat.ready = false;
    tc_stat.ramcache = false;
    tc_stat.econ = false;
#if !defined(__PCTOOL__) && !defined(PLUGIN)
    itunesdb_forget_state();
    /* and what's made from it */
    music_search_forget();
#endif
    remove_db_file(TAGCACHE_FILE_MASTER);
    for (i = 0; i < TAG_COUNT; i++)
    {
        if (TAGCACHE_IS_NUMERIC(i))
            continue;

        snprintf(buf, bufsz, "%s/" TAGCACHE_FILE_INDEX,
                 tc_stat.db_path, i);
        remove(buf);
    }
    /* and the pass owed over its strings */
    remove_db_file(TAGCACHE_FILE_SWEEP);
}

static bool check_all_headers(void)
{
    struct master_header myhdr;
    struct tagcache_header tch;
    int tag;
    int fd;

    if ( (fd = open_master_fd(&myhdr, false)) < 0)
        return false;

    close(fd);
    if (myhdr.dirty)
    {
        logf("tagcache is dirty!");
        return false;
    }

    memcpy(&current_tcmh, &myhdr, sizeof(struct master_header));

    for (tag = 0; tag < TAG_COUNT; tag++)
    {
        if (TAGCACHE_IS_NUMERIC(tag))
            continue;

        if ( (fd = open_tag_fd(&tch, tag, false)) < 0)
            return false;

        close(fd);
    }

    return true;
}

static bool update_master_header(void)
{
    struct master_header myhdr;
    int fd;

    if (!tc_stat.ready)
        return false;

    if ( (fd = open_master_fd(&myhdr, true)) < 0)
        return false;

    myhdr.serial = current_tcmh.serial;
    myhdr.commitid = current_tcmh.commitid;
    myhdr.dirty = current_tcmh.dirty;

    /* Write it back */
    lseek(fd, 0, SEEK_SET);
    write_master_header(fd, &myhdr);
    close(fd);

    return true;
}

#if !defined(PLUGIN)
#ifndef __PCTOOL__
static bool do_timed_yield(void)
{
    /* Sorting can lock up for quite a while, so yield occasionally: each tick,
       as the UI waits for it meanwhile, a wheel's step 40 ms at HZ/25 */
    static long wakeup_tick = 0;
    if (TIME_AFTER(current_tick, wakeup_tick))
    {
        yield();
        wakeup_tick = current_tick; /* the next one */
        return true;
    }
    return false;
}
#endif /* __PCTOOL__ */

#ifndef __PCTOOL__
/* main() goes on to take memory once the database is initialized: the menus',
   the playlist's, the audio buffer and the theme. A commit's buffer, all that
   is left and locked, waits for that: with only a few songs a first boot's
   import had committed by the time of tagtree_init(), which got nothing and
   panicked. */
static volatile bool boot_done = false;

void tagcache_boot_done(void)
{
    boot_done = true;
}
#endif

static void allocate_tempbuf(void)
{
    /* Yeah, malloc would be really nice now :) */
    size_t size;
    tempbuf_size = 0;

#ifdef __PCTOOL__
    size = 32*1024*1024;
    tempbuf = malloc(size);
    if (tempbuf)
        tempbuf_size = size;
#else /* !__PCTOOL__ */
    /* before it, a commit is at init, which main() waits for */
    while (tc_stat.initialized && !boot_done)
        sleep(HZ/50);
    /* Need to pass dummy ops to prevent the buffer being moved
     * out from under us, since we yield during the tagcache commit. */
    tempbuf_handle = core_alloc_maximum(&size, &buflib_ops_locked);
    if (tempbuf_handle > 0)
    {
        tempbuf = core_get_data(tempbuf_handle);
        tempbuf_size = size;
    }
#endif /* __PCTOOL__ */

}

static void free_tempbuf(void)
{
    if (tempbuf_size == 0)
        return ;

#ifdef __PCTOOL__
    free(tempbuf);
#else
    tempbuf_handle = core_free(tempbuf_handle);
#endif
    tempbuf = NULL;
    tempbuf_size = 0;
}

#ifndef __PCTOOL__
/* Database entries by a hash of their file's path, sorted, for a binary
 * search: while the database is built, and while it is in memory. Without
 * them a file is looked up by walking every entry, and by reading the
 * filename file through when that fails, which is a second or more on the
 * iPod and holds up playback. */
struct path_name {
    uint64_t hash;
    long idx_id;
    uint32_t mtime;     /* of the entry, in the table of a scan */
};

static int cmp_path_name(const void *a, const void *b)
{
    uint64_t x = ((const struct path_name *)a)->hash;
    uint64_t y = ((const struct path_name *)b)->hash;
    return (x > y) - (x < y);
}

/* The tables sorted by their keys' bytes (radix_sort.h), a few passes over
   them whether the keys are hashes or numbers below the count: by hash, by
   entry, and by the place each had, kept in its mtime meanwhile, which puts
   a table back as it was for qsort() when two keys are equal, as for a path
   twice in a damaged database: qsort()'s order of the two is what the
   lookups find. As qsort_yielding(), the other threads let run. */
static void names_sort_yield(void)
{
    do_timed_yield();
}
#define KEY_NAME_HASH(e) ((e).hash)
#define KEY_NAME_IDX(e) ((uint64_t)(uint32_t)(e).idx_id)
#define KEY_NAME_PLACE(e) ((uint64_t)(e).mtime)
RADIX_SORT(sort_names_hash, struct path_name, KEY_NAME_HASH, names_sort_yield)
RADIX_SORT(sort_names_idx, struct path_name, KEY_NAME_IDX, names_sort_yield)
RADIX_SORT(sort_names_place, struct path_name, KEY_NAME_PLACE, names_sort_yield)


/* where the hash is among count names, or -1 */
static long find_hash(const struct path_name *names, long count, uint64_t hash)
{
    long lo = 0, hi = count - 1;
    while (lo <= hi)
    {
        long mid = (lo + hi) / 2;
        if (names[mid].hash == hash)
            return mid;
        else if (names[mid].hash < hash)
            lo = mid + 1;
        else
            hi = mid - 1;
    }
    return -1;
}

/* the entry of the file of this path hash, or -1 */
static long find_path_hash(int handle, long count, uint64_t hash,
                           uint32_t *mtime)
{
    if (handle <= 0)
        return -1;
    struct path_name *names = core_get_data_pinned(handle);
    long found = -1;
    const long at = find_hash(names, count, hash);
    if (at >= 0)
    {
        found = names[at].idx_id;
        if (mtime)
            *mtime = names[at].mtime;
    }
    core_put_data_pinned(names);
    return found;
}

/* the entry of the file at path, or -1 */
static long find_path_name(int handle, long count, const char *path,
                           uint32_t *mtime)
{
    if (handle <= 0)
        return -1;
    return find_path_hash(handle, count, itunesdb_path_hash(path), mtime);
}

/* the changes to places, plays and marks since boot */
static long states_generation;
#endif /* !__PCTOOL__ */

#if defined(HAVE_TC_RAMCACHE) && !defined(__PCTOOL__)
/* the files of the database in memory, filled as it is loaded */
static int ram_names_handle;
static long ram_names_count, ram_names_capacity;
static bool ram_names_overflow; /* then the slow ways are used */

/* And their paths, which are otherwise built from the dircache or read
 * from the disk for each file: Shuffle Songs, a list played and Play
 * Counts take them all. The offsets are by entry, then come the paths; an
 * offset is one past the path's, 0 for none. */
static int ram_paths_handle;
static long ram_paths_count;
static size_t ram_paths_size, ram_paths_used;
static bool ram_paths_whole; /* none left out for room */

/* the genre last asked about, and the kind it makes a track: most tracks have
   the genre of the one before */
static int32_t kind_genre_seek = -1;
static uint8_t kind_genre;

static void free_ram_names(void)
{
    ram_paths_whole = false;
    if (ram_names_handle > 0)
        core_free(ram_names_handle);
    ram_names_handle = 0;
    ram_names_count = ram_names_capacity = 0;
    ram_names_overflow = false;
    if (ram_paths_handle > 0)
        core_free(ram_paths_handle);
    ram_paths_handle = 0;
    ram_paths_count = 0;
    ram_paths_size = ram_paths_used = 0;
}

/* Room for the names and paths of count files, kept for the loads after, as
   an update's, while it's as big. Taken while music played, it made the music
   stop and start again as its buffer gave the room up: then there's none, and
   the dircache finds the files instead. */
static void ram_names_alloc(long count, size_t paths_size)
{
    kind_genre_seek = -1; /* of the database before */
    if (ram_names_handle > 0 && ram_paths_handle > 0
        && ram_names_capacity >= count && ram_paths_count >= count
        && ram_paths_size >= paths_size)
    {
        ram_names_count = 0;
        ram_names_overflow = false;
        ram_paths_used = 0;
        ram_paths_whole = true;
        memset(core_get_data(ram_paths_handle), 0,
               ram_paths_count * sizeof(uint32_t));
        return;
    }
    free_ram_names();
    if (count <= 0)
        return;
    const size_t need = count * sizeof(struct path_name)
                        + count * sizeof(uint32_t) + paths_size;
    if ((audio_status() & AUDIO_STATUS_PLAY) && core_allocatable() < need)
        return;

    ram_names_capacity = count;
    ram_names_handle = core_alloc(count * sizeof(struct path_name));
    if (ram_names_handle <= 0)
        ram_names_handle = ram_names_capacity = 0;

    /* the paths take at most what the filename file has */
    ram_paths_count = count;
    ram_paths_size = paths_size;
    ram_paths_handle = core_alloc(count * sizeof(uint32_t) + paths_size);
    if (ram_paths_handle > 0)
    {
        memset(core_get_data(ram_paths_handle), 0, count * sizeof(uint32_t));
        ram_paths_whole = true;
    }
    else
        ram_paths_handle = ram_paths_count = ram_paths_size = 0;
}

/* the filename file's size of its paths, for ram_names_alloc */
static size_t ram_paths_needed(void)
{
    struct tagcache_header tch;
    int fd = open_tag_fd(&tch, tag_filename, false);
    if (fd < 0)
        return 0;
    close(fd);
    return tch.datasize;
}

/* with the kind, for a file outside Finder's folder: the check of those after
   USB passes over the others without a look at their paths */
#define RAM_KIND_OUTSIDE 0x80
/* and a podcast's or a book's mark, not played, as the flags have it
   (ITUNESDB_UNPLAYED): changed here as it changes there */
#define RAM_KIND_UNPLAYED 0x40
/* the kind is iTunesDB's: only such a track has a mark there */
#define RAM_KIND_MARKED 0x20
/* part of a compilation: iTunesDB's mark for a song in Finder's folder, the
   file's tags' for another (FLAG_COMPILATION) */
#define RAM_KIND_COMPILATION 0x10
/* and of an album that is one, of its name and album artist, as a song of
   music of it is marked: what Music lists by (compilation_albums) */
#define RAM_KIND_ALBUM_COMPILATION 0x08
#define RAM_KIND_MASK 0x07

/* The kinds, a byte an entry, at the end of the database's own memory
   (allocate_tagcache()): there whenever the database is. In the room of its
   paths they were gone with it when music playing left it none, and Music's
   lists and the songs' count go by them. */
static long ram_kinds_count;

static uint8_t *ram_kinds(void)
{
    return (uint8_t *)tcramcache.hdr + tc_stat.ramcache_allocated
           - ram_kinds_count;
}

/* Before the kinds, a bit for each 8 bytes of the names' files of the tags
   Music lists by: set where a name starts that a song of music has (a name's
   entry is over 8 bytes). The tags' bits one after another, as far in as
   their last names; the room is for all the database's data, so it fits.
   Then the artists' tags again, the names a song of music has that isn't
   part of a compilation, for Artists while Music has Compilations: in the
   room the files of the names not marked leave, the paths' and the titles',
   or else not marked, and Artists searches for them. */
static const int music_tags[] = {
    tag_artist, tag_album, tag_genre, tag_composer, tag_albumartist,
    tag_virt_canonicalartist,
    /* off compilations, from MUSIC_TAGS_SOLO on */
    tag_albumartist, tag_virt_canonicalartist
};
#define MUSIC_TAGS_SOLO 6
static long music_names_room;                     /* bytes, 0 for none */
static int32_t music_names_at[ARRAYLEN(music_tags)]; /* -1 not marked */
/* the songs of music that are part of a compilation, -1 until counted, and
   a hash of which they are */
static long compilation_songs = -1;
static uint32_t compilations_hash;
/* The songs' albums' marks (RAM_KIND_ALBUM_COMPILATION) are of the kinds as
   they are, which Music then goes by, rather than by each song's; set by
   the table of albums (album_years.c), gone as the kinds are made again.
   And a hash of the songs they mark */
static bool compilation_albums;
static uint32_t compilation_albums_hash;

/* a song is part of a compilation, as Music has it: its album's mark */
static bool ram_compilation(long idx_id);
static uint8_t *ram_kinds_byte(long idx_id);

static uint8_t *music_names(void)
{
    return ram_kinds() - music_names_room;
}

static void music_names_make(void)
{
    int32_t last[ARRAYLEN(music_tags)];
    for (size_t t = 0; t < ARRAYLEN(music_tags); t++)
    {
        music_names_at[t] = -1;
        last[t] = -1;
    }
    compilation_songs = -1;
    if (!tc_stat.ramcache || !tcramcache.hdr || ram_kinds_count <= 0)
        return;
    const long count = MIN(current_tcmh.tch.entry_count, ram_kinds_count);
    long compilations = 0;
    uint32_t hash = 2166136261u;
    for (long i = 0; i < count; i++)
    {
        const struct index_entry *idx = &tcramcache.hdr->indices[i];
        if (idx->flag & FLAG_DELETED)
            continue;
        for (size_t t = 0; t < ARRAYLEN(music_tags); t++)
            last[t] = MAX(last[t], idx->tag_seek[music_tags[t]]);
        /* of music: a podcast or a book isn't one, as Compilations has it */
        if ((ram_kinds()[i] & (RAM_KIND_COMPILATION | RAM_KIND_MASK))
            == RAM_KIND_COMPILATION)
        {
            compilations++;
            hash = (hash ^ (uint32_t)i) * 16777619u;
        }
    }
    compilation_songs = compilations;
    compilations_hash = hash;
    if (music_names_room <= 0)
        return;
    long at = 0;
    for (size_t t = 0; t < ARRAYLEN(music_tags); t++)
    {
        const long bytes = (last[t] >> 6) + 2;
        if (at + bytes > music_names_room)
            break; /* the tags after it stay unmarked */
        music_names_at[t] = at;
        at += bytes;
    }
    uint8_t *bits = music_names();
    memset(bits, 0, at);
    for (long i = 0; i < count; i++)
    {
        const struct index_entry *idx = &tcramcache.hdr->indices[i];
        const uint8_t kind = ram_kinds()[i];
        if ((idx->flag & FLAG_DELETED) || (kind & RAM_KIND_MASK))
            continue;
        const bool compilation = ram_compilation(i);
        for (size_t t = 0; t < ARRAYLEN(music_tags); t++)
        {
            const int32_t seek = idx->tag_seek[music_tags[t]];
            if (seek >= 0 && music_names_at[t] >= 0
                && (t < MUSIC_TAGS_SOLO || !compilation))
                bits[music_names_at[t] + (seek >> 6)] |= 1 << ((seek >> 3) & 7);
        }
    }
}

/* the tag's marks, of all music or of that off compilations: -1 if not
   marked */
static int music_tag(int tag, bool solo)
{
    for (size_t t = solo ? MUSIC_TAGS_SOLO : 0;
         t < (solo ? ARRAYLEN(music_tags) : MUSIC_TAGS_SOLO); t++)
    {
        if (music_tags[t] == tag)
            return music_names_at[t] >= 0 ? (int)t : -1;
    }
    return -1;
}

bool tagcache_names_marked(int tag, bool solo)
{
    return tc_stat.ready && tc_stat.ramcache && tcramcache.hdr
           && music_tag(tag, solo) >= 0;
}

bool tagcache_name_has_music(int tag, int32_t seek, bool solo)
{
    if (!tagcache_names_marked(tag, solo) || seek < 0)
        return true;
    return music_names()[music_names_at[music_tag(tag, solo)] + (seek >> 6)]
           & (1 << ((seek >> 3) & 7));
}

long tagcache_compilation_songs(void)
{
    return tc_stat.ready && tc_stat.ramcache && tcramcache.hdr
           ? MAX(compilation_songs, 0) : 0;
}

uint32_t tagcache_compilation_songs_hash(void)
{
    return tagcache_compilation_songs() > 0 ? compilations_hash : 0;
}

uint32_t tagcache_compilations_hash(void)
{
    const uint32_t songs = tagcache_compilation_songs_hash();
    return songs && compilation_albums ? songs ^ compilation_albums_hash
                                       : songs;
}

/* the albums' marks, none until the table of albums sets them */
static void compilation_albums_forget(void)
{
    compilation_albums = false;
    for (long i = 0; tcramcache.hdr && i < ram_kinds_count; i++)
        ram_kinds()[i] &= ~RAM_KIND_ALBUM_COMPILATION;
}

void tagcache_compilation_albums_begin(void)
{
    if (tc_stat.ramcache && tcramcache.hdr)
        compilation_albums_forget();
    compilation_albums_hash = 2166136261u;
}

void tagcache_compilation_album_song(int idx_id)
{
    uint8_t *kind = ram_kinds_byte(idx_id);
    if (!kind)
        return;
    *kind |= RAM_KIND_ALBUM_COMPILATION;
    compilation_albums_hash = (compilation_albums_hash ^ (uint32_t)idx_id)
                              * 16777619u;
}

bool tagcache_compilation_albums_ready(void)
{
    return compilation_albums || !tagcache_compilation_songs_hash();
}

void tagcache_compilation_albums_done(void)
{
    if (!tc_stat.ramcache || !tcramcache.hdr)
        return;
    compilation_albums = true;
    /* Artists' marks, by the albums' */
    music_names_make();
    states_generation++;
}

/* The kind of a track iTunesDB doesn't call a podcast or a book, as Podcasts
   and Audiobooks of tagnavi.config list it: a book by .m4b or its genre, a
   podcast by its genre; and one outside Finder's folder by a folder named
   Audiobooks or Podcasts on its way. From memory: no file is read. */
static int unsynced_kind(long idx_id, const char *path, bool outside)
{
    const size_t len = strlen(path);
    if (len > 4 && !strcasecmp(path + len - 4, ".m4b"))
        return 2;
    const int32_t seek = tcramcache.hdr && tcramcache.hdr->tags[tag_genre]
                         ? tcramcache.hdr->indices[idx_id].tag_seek[tag_genre]
                         : -1;
    if (seek >= 0 && seek != kind_genre_seek)
    {
        const char *genre = ((const struct tagfile_entry *)
                             &tcramcache.hdr->tags[tag_genre][seek])->tag_data;
        kind_genre_seek = seek;
        kind_genre = !strcasecmp(genre, "Audiobook")
                     || !strcasecmp(genre, "Audiobooks") ? 2
                     : !strcasecmp(genre, "Podcast") ? 1 : 0;
    }
    if (seek >= 0 && kind_genre)
        return kind_genre;
    if (!outside)
        return 0;
    return strcasestr(path, "/Audiobooks/") ? 2
           : strcasestr(path, "/Podcasts/") ? 1 : 0;
}

/* an entry's kinds byte, by its path and the flags of its hash; a song in
   Finder's folder is part of a compilation as iTunes has it now, though the
   file's tags may say otherwise, another as its tags were scanned */
static uint8_t ram_kind_of(long idx_id, const char *path, uint64_t hash)
{
    const unsigned flags = itunesdb_hash_flags(hash);
    const bool outside = !itunesdb_synced_path(path);
    const int synced = (flags & ITUNESDB_AUDIOBOOK) ? 2
                       : (flags & ITUNESDB_PODCAST) ? 1 : 0;
    const bool compilation = outside
        ? (tcramcache.hdr->indices[idx_id].flag & FLAG_COMPILATION) != 0
        : (flags & ITUNESDB_COMPILATION) != 0;
    return (synced ? synced | RAM_KIND_MARKED
                   : unsynced_kind(idx_id, path, outside))
           | ((flags & ITUNESDB_UNPLAYED) ? RAM_KIND_UNPLAYED : 0)
           | (outside ? RAM_KIND_OUTSIDE : 0)
           | (compilation ? RAM_KIND_COMPILATION : 0);
}

static void ram_path_add(long idx_id, const char *path, uint64_t hash)
{
    if (tcramcache.hdr && idx_id >= 0 && idx_id < ram_kinds_count)
        ram_kinds()[idx_id] = ram_kind_of(idx_id, path, hash);
    if (ram_paths_handle <= 0 || idx_id < 0 || idx_id >= ram_paths_count)
        return;
    char *base = core_get_data(ram_paths_handle);
    uint32_t *offsets = (uint32_t *)base;
    char *pool = (char *)(offsets + ram_paths_count);
    size_t len = strlen(path) + 1;
    if (ram_paths_used + len <= ram_paths_size)
    {
        memcpy(pool + ram_paths_used, path, len);
        offsets[idx_id] = ram_paths_used + 1;
        ram_paths_used += len;
    }
    else
        ram_paths_whole = false;
}

/* The kinds again from the flags an import has just written, for a database
   that stays in memory: a sync that adds or removes no file makes no commit,
   and the marks on the screen were those before it */
static void ram_kinds_refresh(void)
{
#ifdef HAVE_DIRCACHE
    static char buf[MAX_PATH];
#endif
    if (!tc_stat.ramcache || ram_kinds_count <= 0)
        return;
    /* made again: the albums' marks with the table of albums after it */
    compilation_albums = false;
    /* each file's path from those in memory, or else from the dircache */
    const char *base = ram_paths_handle > 0
                       ? core_get_data_pinned(ram_paths_handle) : NULL;
    const uint32_t *offsets = (const uint32_t *)base;
    const char *pool = (const char *)(offsets + ram_paths_count);
    for (long i = 0; i < ram_kinds_count && i < current_tcmh.tch.entry_count; i++)
    {
        const struct index_entry *idx = &tcramcache.hdr->indices[i];
        const char *path = NULL;
        if (idx->flag & FLAG_DELETED)
            ;
        else if (base && i < ram_paths_count && offsets[i])
            path = pool + offsets[i] - 1;
#ifdef HAVE_DIRCACHE
        else if ((idx->flag & FLAG_DIRCACHE)
                 && dircache_get_fileref_path(&tcrc_dcfrefs[i], buf,
                                              sizeof(buf)) >= 0)
            path = buf;
#endif
        if (path)
            ram_kinds()[i] = ram_kind_of(i, path, itunesdb_path_hash(path));
        if ((i & 1023) == 1023)
            yield();
    }
    if (base)
        core_put_data_pinned((void *)base);
    music_names_make();
    states_generation++;
    song_count = -1;
}

/* the index of the entry in memory idx points at, or -1 */
static long ram_entry_id(const struct index_entry *idx)
{
    if (!tc_stat.ramcache || !tcramcache.hdr || idx < tcramcache.hdr->indices
        || idx >= tcramcache.hdr->indices + current_tcmh.tch.entry_count)
        return -1;
    return idx - tcramcache.hdr->indices;
}

/* the paths of all the entries in memory, as loaded */
static bool ram_paths_all(void)
{
    return tc_stat.ramcache && ram_paths_handle > 0 && ram_paths_whole
           && !ram_names_overflow /* nor their paths added */
           && ram_paths_count >= current_tcmh.tch.entry_count;
}

/* the path of the entry into buf, from memory */
static bool ram_path(long idx_id, char *buf, size_t size)
{
    if (!tc_stat.ramcache || ram_paths_handle <= 0
        || idx_id < 0 || idx_id >= ram_paths_count)
        return false;
    const char *base = core_get_data_pinned(ram_paths_handle);
    const uint32_t *offsets = (const uint32_t *)base;
    const char *pool = base + ram_paths_count * sizeof(uint32_t);
    uint32_t off = offsets[idx_id];
    bool ok = off > 0 && strmemccpy(buf, pool + off - 1, size) != NULL;
    core_put_data_pinned((void *)base);
    return ok;
}

static int ram_kind(long idx_id)
{
    if (!tc_stat.ramcache || !tcramcache.hdr
        || idx_id < 0 || idx_id >= ram_kinds_count)
        return 0;
    return ram_kinds()[idx_id] & RAM_KIND_MASK;
}

static bool ram_compilation(long idx_id)
{
    return tc_stat.ramcache && tcramcache.hdr && idx_id >= 0
           && idx_id < ram_kinds_count
           && (ram_kinds()[idx_id] & (compilation_albums
                                      ? RAM_KIND_ALBUM_COMPILATION
                                      : RAM_KIND_COMPILATION));
}

/* the entry's kinds byte in memory, to read or change; NULL without it */
static uint8_t *ram_kinds_byte(long idx_id)
{
    if (!tc_stat.ramcache || !tcramcache.hdr
        || idx_id < 0 || idx_id >= ram_kinds_count)
        return NULL;
    return ram_kinds() + idx_id;
}
#endif

#if defined(HAVE_TC_RAMCACHE) && defined(HAVE_DIRCACHE)
/* find the ramcache entry corresponding to the file indicated by
 * filename and dc (it's corresponding dircache id); hash, its path's
 * (itunesdb_path_hash()) if the caller has it, else NULL */
static long find_entry_ram_hash(const char *filename, const uint64_t *hash)
{
    static long last_pos = 0;
    struct dircache_fileref dcfref;

    /* Check if tagcache is loaded into ram. */
    if (!tc_stat.ramcache
        || global_settings.tagcache_ram != TAGCACHE_RAM_ON)
        return -1;

#ifndef __PCTOOL__
    if (ram_names_handle > 0)
    {
        long idx_id = find_path_hash(ram_names_handle, ram_names_count,
                                     hash ? *hash : itunesdb_path_hash(filename),
                                     NULL);
        if (idx_id >= 0 && idx_id < current_tcmh.tch.entry_count
            && !(tcramcache.hdr->indices[idx_id].flag & FLAG_DELETED))
            return idx_id;
        return -1;
    }
#endif

    if (dircache_search(DCS_CACHED_PATH | DCS_UPDATE_FILEREF, &dcfref,
                        filename) <= 0)
    {
        logf("tagcache: file not found.");
        return -1;
    }

    /* Search references */
    int end_pos = current_tcmh.tch.entry_count;
    while (1)
    {
        for (int i = last_pos; i < end_pos; i++)
        {
            do_timed_yield();

            if (!(tcramcache.hdr->indices[i].flag & FLAG_DIRCACHE))
                continue;

            int cmp = dircache_fileref_cmp(&tcrc_dcfrefs[i], &dcfref);
            if (cmp < 3)
                continue;

            last_pos = MAX(0, i - 3);
            return i;
        }

        if (last_pos == 0)
        {
            last_pos = MAX(0, end_pos - 3);
            break;
        }

        end_pos = last_pos;
        last_pos = 0;
    }

    return -1;
}

static long find_entry_ram(const char *filename)
{
    return find_entry_ram_hash(filename, NULL);
}
#endif /* defined (HAVE_TC_RAMCACHE) && defined (HAVE_DIRCACHE) */

static long find_entry_disk(const char *filename_raw, bool localfd)
{
    struct tagfile_entry tfe;
    struct tagcache_header tch;
    static long last_pos = -1;
    long pos_history[POS_HISTORY_COUNT];
    unsigned int pos_history_idx = 0;
    unsigned int i;

    char buf[TAGCACHE_BUFSZ];
    const long bufsz = sizeof(buf);

    int fd;
    int pos = -1;
    long idx = -1;

    bool found = false;

    const char *filename = filename_raw;

#ifdef APPLICATION
    char pathbuf[PATH_MAX]; /* Note: Don't use MAX_PATH here, it's too small */
    if (realpath(filename, pathbuf) == pathbuf)
        filename = pathbuf;
#endif /* APPLICATION */

    if (!tc_stat.ready)
        return -2;

    fd = filenametag_fd;
    if (fd < 0 || localfd)
    {
        last_pos = -1;
        if ( (fd = open_tag_fd(&tch, tag_filename, false)) < 0)
            return -1;
    }

    check_again:

    if (last_pos > 0) /* pos gets cached to prevent reading from beginning */
        pos = lseek(fd, last_pos, SEEK_SET);
    else /* start back at beginning */
        pos = lseek(fd, sizeof(struct tagcache_header), SEEK_SET);

    long tag_length = strlen(filename) + 1; /* include NULL */

    if (tag_length < bufsz)
    {
        while (true)
        {
            for (i = pos_history_idx-1; i < pos_history_idx; i--)
                pos_history[i+1] = pos_history[i];
            pos_history[0] = pos;

            if (read_tagfile_entry(fd, &tfe) != sizeof(struct tagfile_entry))
            {
                logf("size mismatch find entry");
                break;
            }
            /* the end, as a short read: a damaged file's length of -8
               read the same entry again for good */
            else if (tfe.tag_length <= 0)
            {
                logf("bad length find entry");
                break;
            }
            else
            {
                pos += sizeof(struct tagfile_entry) + tfe.tag_length;
                /* don't read the entry unless the length matches */
                if (tfe.tag_length == tag_length)
                {
                    if(read(fd, buf, tfe.tag_length) != tag_length)
                    {
                        logf("read error #2");
                        close(fd);
                        if (!localfd)
                            filenametag_fd = -1;
                        last_pos = -1;
                        return -3;
                    }
                    if (!strncmp(filename, buf, tag_length))
                    {
                        last_pos = pos_history[pos_history_idx];
                        found = true;
                        idx = tfe.idx_id;
                        break ;
                    }
                }
                else
                    lseek(fd, pos, SEEK_SET);

            }
        }
        if (pos_history_idx < POS_HISTORY_COUNT - 1)
            pos_history_idx++;
    }

    /* Not found? */
    if (!found)
    {
        if (last_pos > 0) /* start back at the beginning */
        {
            last_pos = -1;
            logf("seek again");
            goto check_again;
        }

        idx = -4;
    }

    if (fd != filenametag_fd || localfd)
        close(fd);

    return idx;
}

static int find_index(const char *filename)
{
    long idx_id = -1;

#if defined(HAVE_TC_RAMCACHE) && defined(HAVE_DIRCACHE)
    idx_id = find_entry_ram(filename);
#if !defined(__PCTOOL__)
    /* what the table of the files doesn't have isn't in the database */
    if (tc_stat.ramcache && ram_names_handle > 0)
        return idx_id;
#endif
#endif

    if (idx_id < 0)
        idx_id = find_entry_disk(filename, true);

    return idx_id;
}

bool tagcache_find_index(struct tagcache_search *tcs, const char *filename)
{
    /* NOTE: on ret==true you need to call tagcache_search_finish(tcs) yourself */
    int idx_id;

    if (!tc_stat.ready)
        return false;

    idx_id = find_index(filename);
    if (idx_id < 0)
        return false;

    if (!tagcache_search(tcs, tag_filename))
        return false;

    tcs->entry_count = 0;
    tcs->idx_id = idx_id;

    return true;
}

static bool get_index(int masterfd, int idxid,
                      struct index_entry *idx, bool use_ram)
{
    bool localfd = false;

    if (idxid < 0)
    {
        logf("Incorrect idxid: %d", idxid);
        return false;
    }

#ifdef HAVE_TC_RAMCACHE
    if (tc_stat.ramcache && use_ram)
    {
        /* as a read of a place past the end of the file fails */
        if (idxid >= current_tcmh.tch.entry_count)
            return false;

        if (tcramcache.hdr->indices[idxid].flag & FLAG_DELETED)
            return false;

        *idx = tcramcache.hdr->indices[idxid];
        return true;
    }
#endif /* HAVE_TC_RAMCACHE */

    if (masterfd < 0)
    {
        struct master_header tcmh;

        localfd = true;
        masterfd = open_master_fd(&tcmh, false);
        if (masterfd < 0)
            return false;
    }

    lseek(masterfd, idxid * sizeof(struct index_entry)
          + sizeof(struct master_header), SEEK_SET);
    if (read_index_entries(masterfd, idx, 1) != sizeof(struct index_entry))
    {
        logf("read error #3");
        if (localfd)
            close(masterfd);

        return false;
    }

    if (localfd)
        close(masterfd);

    if (idx->flag & FLAG_DELETED)
        return false;

    return true;

    (void)use_ram;
}

#ifndef __PCTOOL__

static bool write_index(int masterfd, int idxid, struct index_entry *idx)
{
    /* We need to exclude all memory only flags & tags when writing to disk. */
    if (idx->flag & FLAG_DIRCACHE)
    {
        logf("memory only flags!");
        return false;
    }

#ifdef HAVE_TC_RAMCACHE
    /* Only update numeric data. Writing the whole index to RAM by memcpy
     * destroys dircache pointers!
     */
    if (tc_stat.ramcache)
    {
        struct index_entry *idx_ram = &tcramcache.hdr->indices[idxid];

        for (int tag = 0; tag < TAG_COUNT; tag++)
        {
            if (TAGCACHE_IS_NUMERIC(tag))
            {
                idx_ram->tag_seek[tag] = idx->tag_seek[tag];
            }
        }

        /* Don't touch the dircache flag or attributes. */
        idx_ram->flag = (idx->flag & 0x0000ffff)
            | (idx_ram->flag & (0xffff0000 | FLAG_DIRCACHE));
    }
#endif /* HAVE_TC_RAMCACHE */

    lseek(masterfd, idxid * sizeof(struct index_entry)
          + sizeof(struct master_header), SEEK_SET);
    if (write_index_entries(masterfd, idx, 1) != sizeof(struct index_entry))
    {
        logf("write error #3");
        logf("idxid: %d", idxid);
        return false;
    }

    return true;
}

#endif /* !__PCTOOL__ */

static bool open_files(struct tagcache_search *tcs, int tag)
{
    if (tcs->idxfd[tag] < 0)
    {
        char fname[MAX_PATH];
        tcs->idxfd[tag] = open_pathfmt(fname, sizeof(fname),
                                       O_RDONLY, "%s/" TAGCACHE_FILE_INDEX,
                                       tc_stat.db_path, tag);
        if (tcs->idxfd[tag] < 0)
        {
            logf("File not open!");
            return false;
        }
    }

    return true;
}

static bool retrieve(struct tagcache_search *tcs, int idx_id,
                     struct index_entry *idx, int tag, char *buf, long bufsz)
{
    bool success = false;
    bool is_basename = false;
    struct tagfile_entry tfe;
    long seek;

    if (tag == tag_virt_basename)
    {
        tag = tag_filename;
        is_basename = true;
    }

    if (TAGCACHE_IS_NUMERIC(tag))
        goto failure;

    seek = idx->tag_seek[tag];
    if (seek < 0)
    {
        logf("Retrieve failed");
        goto failure;
    }

#ifdef HAVE_TC_RAMCACHE
    if (tcs->ramsearch)
    {
#ifndef __PCTOOL__
        /* A clause in a search passes the entry in memory with an idx_id
           from before; tagcache_retrieve() a copy with the right one */
        if (ram_entry_id(idx) >= 0)
            idx_id = ram_entry_id(idx);
        if (tag == tag_filename && ram_path(idx_id, buf, bufsz))
            success = true;
        else
#endif
#ifdef HAVE_DIRCACHE
        if (tag == tag_filename && (idx->flag & FLAG_DIRCACHE))
        {
            if (dircache_get_fileref_path(&tcrc_dcfrefs[idx_id], buf, bufsz) >= 0)
                success = true;
        }
        else
#endif /* HAVE_DIRCACHE */
        if (tag != tag_filename)
        {
            struct tagfile_entry *ep =
                (struct tagfile_entry *)&tcramcache.hdr->tags[tag][seek];
            strmemccpy(buf, ep->tag_data, bufsz);
            success = true;
        }
    }
#endif /* HAVE_TC_RAMCACHE */

    if (!success && open_files(tcs, tag))
    {
        lseek(tcs->idxfd[tag], seek, SEEK_SET);
        switch (read_tagfile_entry_and_tag(tcs->idxfd[tag], &tfe, buf, bufsz))
        {
            case e_ENTRY_SIZEMISMATCH:
                logf("read error #5");
                break;
            case e_TAG_TOOLONG:
                logf("too long tag #5");
                break;
            case e_TAG_SIZEMISMATCH:
                logf("read error #6");
                break;
            default:
                logf("unknown_error");
                break;
            case e_SUCCESS_LEN_ZERO:
            case e_SUCCESS:
                success = true;
                break;
        }
    }

    if (success)
    {
        if (is_basename)
        {
            char* basename = strrchr(buf, '/');
            if (basename != NULL)
                memmove(buf, basename + 1, strlen(basename)); /* includes NULL */
        }
        return true;
    }

failure:
    str_setlen(buf, 0);
    return false;
}

#define COMMAND_QUEUE_IS_EMPTY (command_queue_ridx == command_queue_widx)

static long tc_find_tag(int tag, int idx_id, const struct index_entry *idx)
{
#ifndef __PCTOOL__
    if (! COMMAND_QUEUE_IS_EMPTY && TAGCACHE_IS_NUMERIC(tag))
    {
        /* Attempt to find tag data through store-to-load forwarding in
           command queue */
        long result = -1;

        mutex_lock(&command_queue_mutex);

        int ridx = command_queue_widx;

        while (ridx != command_queue_ridx)
        {
            if (--ridx < 0)
                ridx = TAGCACHE_COMMAND_QUEUE_LENGTH - 1;

            if (command_queue[ridx].command == CMD_UPDATE_NUMERIC
                && command_queue[ridx].idx_id == idx_id
                && command_queue[ridx].tag == tag)
            {
                result = command_queue[ridx].data;
                break;
            }
        }

        mutex_unlock(&command_queue_mutex);

        if (result >= 0)
        {
            logf("tc_find_tag: Recovered tag %d value %lX from write queue",
                 tag, (unsigned long) result);
            return result;
        }
    }
#else
    (void)idx_id;
#endif

    return idx->tag_seek[tag];
}

static inline long sec_in_ms(long ms)
{
    return (ms/1000) % 60;
}

static inline long min_in_ms(long ms)
{
    return (ms/1000) / 60;
}

static long check_virtual_tags(int tag, int idx_id,
                               const struct index_entry *idx)
{
    long data = 0;

    switch (tag)
    {
        case tag_virt_length_sec:
            data = sec_in_ms(tc_find_tag(tag_length, idx_id, idx));
            break;

        case tag_virt_length_min:
            data = min_in_ms(tc_find_tag(tag_length, idx_id, idx));
            break;

        case tag_virt_playtime_sec:
            data = sec_in_ms(tc_find_tag(tag_playtime, idx_id, idx));
            break;

        case tag_virt_playtime_min:
            data = min_in_ms(tc_find_tag(tag_playtime, idx_id, idx));
            break;

        case tag_virt_kind:
        case tag_virt_compilation:
#if defined(HAVE_TC_RAMCACHE) && !defined(__PCTOOL__)
            /* a search in memory passes the entry, not its index */
            if (ram_entry_id(idx) >= 0)
                idx_id = ram_entry_id(idx);
            data = tag == tag_virt_kind ? ram_kind(idx_id)
                                        : ram_compilation(idx_id);
#endif
            break;

        case tag_virt_autoscore:
            if (tc_find_tag(tag_length, idx_id, idx) == 0
                || tc_find_tag(tag_playcount, idx_id, idx) == 0)
            {
                data = 0;
            }
            else
            {
                /* A straight calculus gives:
                     autoscore = 100 * playtime / length / playcout (1)
                   Now, consider the euclidian division of playtime by length:
                     playtime = alpha * length + beta
                   With:
                     0 <= beta < length
                   Now, (1) becomes:
                     autoscore = 100 * (alpha / playcout + beta / length / playcount)
                   Both terms should be small enough to avoid any overflow
                */
                long playtime = tc_find_tag(tag_playtime, idx_id, idx);
                long length = tc_find_tag(tag_length, idx_id, idx);
                long playcount = tc_find_tag(tag_playcount, idx_id, idx);
                data = 100 * (playtime / length) + (100 * (playtime % length)) / length;
                data /= playcount;
            }
            break;

        /* How many commits before the file has been added to the DB. */
        case tag_virt_entryage:
            data = current_tcmh.commitid
                   - tc_find_tag(tag_commitid, idx_id, idx) - 1;
            break;

        case tag_virt_basename:
            tag = tag_filename; /* return filename; caller handles basename */
            /* FALLTHRU */

        default:
            data = tc_find_tag(tag, idx_id, idx);
    }

    return data;
}

long tagcache_get_numeric(const struct tagcache_search *tcs, int tag)
{
    struct index_entry idx;

    if (!tc_stat.ready)
        return false;

    if (!TAGCACHE_IS_NUMERIC(tag))
        return -1;

    if (!get_index(tcs->masterfd, tcs->idx_id, &idx, true))
        return -2;

    return check_virtual_tags(tag, tcs->idx_id, &idx);
}

inline static bool str_ends_with(const char *str1, const char *str2)
{
    logf_clauses("%s %s %s", str1, __func__, str2);
    int str_len = strlen(str1);
    int clause_len = strlen(str2);

    if (clause_len > str_len)
        return false;

    return !strcasecmp(&str1[str_len - clause_len], str2);
}

inline static bool str_oneof(const char *str, const char *list)
{
    logf_clauses("%s %s %s", str, __func__, list);
    const char *sep;
    int l, len = strlen(str);

    while (*list)
    {
        sep = strchr(list, '|');
        l = sep ? (intptr_t)sep - (intptr_t)list : (int)strlen(list);
        if ((l==len) && !strncasecmp(str, list, len))
            return true;
        list += sep ? l + 1 : l;
    }

    return false;
}

inline static bool str_begins_ends_oneof(const char *str, const char *list, bool begins)
{
    logf_clauses("%s %s (%s) %s", str, __func__, begins ? "begins" : "ends", list);
    const char *sep;
    int l, p, len = strlen(str);

    while (*list)
    {
        sep = strchr(list, '|');
        l = sep ? (intptr_t)sep - (intptr_t)list : (int)strlen(list);
        p = begins ? 0 : len - l;
        if (l <= len && !strncasecmp(&str[p], list, l))
            return true;
        list += sep ? l + 1 : l;
    }

    return false;
}

inline static bool str_contains_oneof(const char *str, char *list)
{
    logf_clauses("%s %s %s", str, __func__, list);
	const char *sep;
	int l, len = strlen(str);
	
	while (*list)
	{
		sep = strchr(list, '|');
		l = sep ? (intptr_t)sep - (intptr_t)list : (int)strlen(list);
		list[l] = '\0';
		if (l <= len && strcasestr(str, list) != NULL) {
			if (sep) list[l] = '|';
			return true;
		}
		if (sep) list[l] = '|';
		list += sep ? l + 1 : l;
	}
	
	return false;
}

static bool check_against_clause(long numeric, const char *str,
                                 const struct tagcache_search_clause *clause)
{
    if (clause->numeric)
    {
        switch (clause->type)
        {
            case clause_is:
                return numeric == clause->numeric_data;
            case clause_is_not:
                return numeric != clause->numeric_data;
            case clause_gt:
                return numeric > clause->numeric_data;
            case clause_gteq:
                return numeric >= clause->numeric_data;
            case clause_lt:
                return numeric < clause->numeric_data;
            case clause_lteq:
                return numeric <= clause->numeric_data;
            default:
                logf("Incorrect numeric tag: %d", clause->type);
        }
    }
    else
    {
        switch (clause->type)
        {
            case clause_is:
                return !strcasecmp(clause->str, str);
            case clause_is_not:
                return strcasecmp(clause->str, str);
            case clause_gt:
                return 0>strcasecmp(clause->str, str);
            case clause_gteq:
                return 0>=strcasecmp(clause->str, str);
            case clause_lt:
                return 0<strcasecmp(clause->str, str);
            case clause_lteq:
                return 0<=strcasecmp(clause->str, str);
            case clause_contains:
                return (strcasestr(str, clause->str) != NULL);
            case clause_not_contains:
                return (strcasestr(str, clause->str) == NULL);
            case clause_begins_with:
                return (strcasestr(str, clause->str) == str);
            case clause_not_begins_with:
                return (strcasestr(str, clause->str) != str);
            case clause_ends_with:
                return str_ends_with(str, clause->str);
            case clause_not_ends_with:
                return !str_ends_with(str, clause->str);
            case clause_oneof:
                return str_oneof(str, clause->str);
            case clause_not_oneof:
                return !str_oneof(str, clause->str);
            case clause_ends_oneof:
                /* Fall-Through */
            case clause_begins_oneof:
                return str_begins_ends_oneof(str, clause->str,
                                             clause->type == clause_begins_oneof);
            case clause_not_ends_oneof:
                /* Fall-Through */
            case clause_not_begins_oneof:
                return !str_begins_ends_oneof(str, clause->str,
                                            clause->type == clause_not_begins_oneof);
			case clause_contains_oneof:
				return str_contains_oneof(str, clause->str);
			case clause_not_contains_oneof:
				return !str_contains_oneof(str, clause->str);
            default:
                logf("Incorrect tag: %d", clause->type);
        }
    }

    return false;
}

static bool check_clauses(struct tagcache_search *tcs,
                          struct index_entry *idx,
                          struct tagcache_search_clause **clauses, int count)
{
    int i;

    /* Go through all conditional clauses. */
    for (i = 0; i < count; i++)
    {
        int seek;
        char buf[256];
        const int bufsz = sizeof(buf);
        char *str = buf;
        struct tagcache_search_clause *clause = clauses[i];

        logf_clauses("%s clause %d %s %s [%ld] %s",
            "Checking",  i, tag_type_str[clause->type],
            tags_str[clause->tag],  clause->numeric_data,
            (clause->numeric || clause->str == NULL) ? "[NUMERIC?]" : clause->str);

        if (clause->type == clause_logical_or)
        {
            logf_clauses("Bailing");
            break; /* all conditions before logical-or satisfied --
                      stop processing clauses */
        }
        seek = check_virtual_tags(clause->tag, tcs->idx_id, idx);

#ifdef HAVE_TC_RAMCACHE
        if (tcs->ramsearch)
        {
            struct tagfile_entry *tfe;

            if (!TAGCACHE_IS_NUMERIC(clause->tag))
            {
                if (clause->tag == tag_filename
                    || clause->tag == tag_virt_basename)
                {
                    retrieve(tcs, tcs->idx_id, idx, clause->tag,
                             buf, bufsz);
                }
                else
                {
                    tfe = (struct tagfile_entry *)
                                        &tcramcache.hdr->tags[clause->tag][seek];
                    /* str points to movable data, but no locking required here,
                     * as no yield() is following */
                    str = tfe->tag_data;
                }
            }
        }
        else
#endif /* HAVE_TC_RAMCACHE */
        {
            struct tagfile_entry tfe;

            if (!TAGCACHE_IS_NUMERIC(clause->tag))
            {
                int tag = clause->tag;
                if (tag == tag_virt_basename)
                    tag = tag_filename;

                int fd = tcs->idxfd[tag];
                lseek(fd, seek, SEEK_SET);

                switch (read_tagfile_entry_and_tag(fd, &tfe, str, bufsz))
                {
                    case e_SUCCESS_LEN_ZERO: /* Check if entry has been deleted. */
                        return false;
                    case e_SUCCESS:
                        if (clause->tag == tag_virt_basename)
                        {
                            char *basename = strrchr(str, '/');
                            if (basename)
                                str = basename + 1;
                        }
                        break;
                    case e_ENTRY_SIZEMISMATCH:
                        logf("read error #15");
                        return false;
                    case e_TAG_TOOLONG:
                        logf("too long tag #6");
                        return false;
                    case e_TAG_SIZEMISMATCH:
                        logf("read error #16");
                        return false;
                    default:
                        logf("unknown_error");
                        break;;
                }
            }
        }

        if (!check_against_clause(seek, str, clause))
        {
            /* Clause failed -- try finding a logical-or clause */
            while (++i < count)
            {
                if (clauses[i]->type == clause_logical_or)
                    break;
            }

            if (i < count)        /* Found logical-or? */
                continue;         /* Check clauses after logical-or */

            return false;
        }

        logf_clauses("%s clause %d %s %s [%ld] %s",
            "Found",  i, tag_type_str[clause->type],
            tags_str[clause->tag],  clause->numeric_data,
            (clause->numeric || clause->str == NULL) ? "[NUMERIC?]" : clause->str);
    }

    return true;
}

bool tagcache_check_clauses(struct tagcache_search *tcs,
                            struct tagcache_search_clause **clause, int count)
{
    struct index_entry idx;

    if (count == 0)
        return true;

    if (!get_index(tcs->masterfd, tcs->idx_id, &idx, true))
        return false;

    return check_clauses(tcs, &idx, clause, count);
}

static bool add_uniqbuf(struct tagcache_search *tcs, uint32_t id)
{
    int i;

    /* If uniq buffer is not defined we must return true for search to work. */
    if (tcs->unique_list == NULL || (!TAGCACHE_IS_UNIQUE(tcs->type)
                                     && !TAGCACHE_IS_NUMERIC(tcs->type)))
    {
        return true;
    }

    for (i = 0; i < tcs->unique_list_count; i++)
    {
        /* Return false if entry is found. */
        if (tcs->unique_list[i] == id)
        {
            //logf("%d Exists @ %d", id, i);
            return false;
        }
    }

    if (tcs->unique_list_count < tcs->unique_list_capacity)
    {
        tcs->unique_list[i] = id;
        tcs->unique_list_count++;
    }

    return true;
}

static bool build_lookup_list(struct tagcache_search *tcs)
{
    struct index_entry entry;
    int i, j;

    tcs->seek_list_count = 0;

#ifdef HAVE_TC_RAMCACHE
    if (tcs->ramsearch)
    {
        tcrc_buffer_lock(); /* lock because below makes a pointer to movable data */

        for (i = tcs->seek_pos; i < current_tcmh.tch.entry_count; i++)
        {
            struct tagcache_seeklist_entry *seeklist;
            /* idx points to movable data, don't yield or reload */
            struct index_entry *idx = &tcramcache.hdr->indices[i];
            if (tcs->seek_list_count == SEEK_LIST_SIZE)
                break ;

            /* Skip deleted files. */
            if (idx->flag & FLAG_DELETED)
                continue;

            /* Go through all filters.. */
            for (j = 0; j < tcs->filter_count; j++)
            {
                if (idx->tag_seek[tcs->filter_tag[j]] != tcs->filter_seek[j])
                {
                    break ;
                }
            }

            if (j < tcs->filter_count)
                continue ;

            /* Check for conditions. */
            if (!check_clauses(tcs, idx, tcs->clause, tcs->clause_count))
                continue;
            if (tcs->match)
                tcs->match(idx->tag_seek, tcs->match_data);
            /* Add to the seek list if not already in uniq buffer (doesn't yield)*/
            if (!add_uniqbuf(tcs, idx->tag_seek[tcs->type]))
                continue;

            /* Lets add it. */
            seeklist = &tcs->seeklist[tcs->seek_list_count];
            seeklist->seek = idx->tag_seek[tcs->type];
            seeklist->flag = idx->flag;
            seeklist->idx_id = i;
            tcs->seek_list_count++;
        }

        tcrc_buffer_unlock();

        tcs->seek_pos = i;

        return tcs->seek_list_count > 0;
    }
#endif /* HAVE_TC_RAMCACHE */

    if (tcs->masterfd < 0)
    {
        struct master_header tcmh;
        tcs->masterfd = open_master_fd(&tcmh, false);
        if (tcs->masterfd < 0)
            return false;
    }

    lseek(tcs->masterfd, tcs->seek_pos * sizeof(struct index_entry) +
            sizeof(struct master_header), SEEK_SET);

    while (read_index_entries(tcs->masterfd, &entry, 1) == sizeof(struct index_entry))
    {
        struct tagcache_seeklist_entry *seeklist;

        if (tcs->seek_list_count == SEEK_LIST_SIZE)
            break ;

        i = tcs->seek_pos;
        tcs->seek_pos++;

        /* Check if entry has been deleted. */
        if (entry.flag & FLAG_DELETED)
            continue;

        /* Go through all filters.. */
        for (j = 0; j < tcs->filter_count; j++)
        {
            if (entry.tag_seek[tcs->filter_tag[j]] != tcs->filter_seek[j])
                break ;
        }

        if (j < tcs->filter_count)
            continue ;

        /* Check for conditions. */
        if (!check_clauses(tcs, &entry, tcs->clause, tcs->clause_count))
            continue;
        if (tcs->match)
            tcs->match(entry.tag_seek, tcs->match_data);

        /* Add to the seek list if not already in uniq buffer. */
        if (!add_uniqbuf(tcs, entry.tag_seek[tcs->type]))
            continue;

        /* Lets add it. */
        seeklist = &tcs->seeklist[tcs->seek_list_count];
        seeklist->seek = entry.tag_seek[tcs->type];
        seeklist->flag = entry.flag;
        seeklist->idx_id = i;
        tcs->seek_list_count++;

        yield();
    }

    return tcs->seek_list_count > 0;
}


bool tagcache_search(struct tagcache_search *tcs, int tag)
{
    /* NOTE: call tagcache_search_finish(&tcs) when finished or BAD things may happen (TM) */
    struct tagcache_header tag_hdr;
    struct master_header   master_hdr;
    int i;

    while (read_lock)
        sleep(1);

    memset(tcs, 0, sizeof(struct tagcache_search));
    if (tc_stat.commit_step > 0 || !tc_stat.ready)
        return false;

    tcs->position = sizeof(struct tagcache_header);
    tcs->type = tag;
    tcs->seek_pos = 0;
    tcs->list_position = 0;
    tcs->seek_list_count = 0;
    tcs->filter_count = 0;
    tcs->masterfd = -1;

    for (i = 0; i < TAG_COUNT; i++)
        tcs->idxfd[i] = -1;

#ifndef HAVE_TC_RAMCACHE
    tcs->ramsearch = false;
#else
    tcs->ramsearch = tc_stat.ramcache;
    if (tcs->ramsearch)
    {
        tcs->entry_count = tcramcache.hdr->entry_count[tcs->type];
    }
    else
#endif
    {
        /* Always open as R/W so we can pass tcs to functions that modify data also
         * without failing. */
        tcs->masterfd = open_master_fd(&master_hdr, true);
        if (tcs->masterfd < 0)
            return false;

        if (!TAGCACHE_IS_NUMERIC(tcs->type))
        {
            tcs->idxfd[tcs->type] = open_tag_fd(&tag_hdr, tcs->type, false);
            if (tcs->idxfd[tcs->type] < 0)
            {
                close(tcs->masterfd);
                tcs->masterfd = -1;
                return false;
            }

            tcs->entry_count = tag_hdr.entry_count;
        }
        else
        {
            tcs->entry_count = master_hdr.tch.entry_count;
        }
    }

    tcs->valid = true;
    tcs->initialized = true;
    write_lock++;

    return true;
}

void tagcache_search_set_match(struct tagcache_search *tcs,
                               void (*match)(const int32_t *tag_seek, void *data),
                               void *data)
{
    tcs->match = match;
    tcs->match_data = data;
}

void tagcache_search_set_uniqbuf(struct tagcache_search *tcs,
                                 void *buffer, long length)
{
    tcs->unique_list = (uint32_t *)buffer;
    tcs->unique_list_capacity = length / sizeof(*tcs->unique_list);
    tcs->unique_list_count = 0;
    memset(tcs->unique_list, 0, tcs->unique_list_capacity);
}

bool tagcache_search_add_filter(struct tagcache_search *tcs,
                                int tag, int seek)
{
    if (tcs->filter_count == TAGCACHE_MAX_FILTERS)
        return false;

    if (TAGCACHE_IS_NUMERIC_OR_NONUNIQUE(tag))
        return false;

    tcs->filter_tag[tcs->filter_count] = tag;
    tcs->filter_seek[tcs->filter_count] = seek;
    tcs->filter_count++;

    return true;
}

bool tagcache_search_add_clause(struct tagcache_search *tcs,
                                struct tagcache_search_clause *clause)
{
    int i;
    int clause_count = tcs->clause_count;

    if (clause_count >= TAGCACHE_MAX_CLAUSES)
    {
        logf("Too many clauses");
        return false;
    }

    if (clause->type != clause_logical_or)
    {
        /* BUGFIX OR'd clauses seem to be mishandled once made into a filter */
        if (clause_count <= 1 || tcs->clause[clause_count - 1]->type != clause_logical_or)
        {
            /* Check if there is already a similar filter in present (filters are
             * much faster than clauses).
             */
            for (i = 0; i < tcs->filter_count; i++)
            {
                if (tcs->filter_tag[i] == clause->tag)
                {
                    return true;
                }
            }
        }

        /* a basename's is the filenames' file, as check_clauses() reads it:
           its own index is past idxfd[] */
        const int tag = clause->tag == tag_virt_basename ? tag_filename
                                                         : clause->tag;
        if (!TAGCACHE_IS_NUMERIC(tag) && tcs->idxfd[tag] < 0)
        {
            char fname[MAX_PATH];
            tcs->idxfd[tag] = open_pathfmt(fname, sizeof(fname), O_RDONLY,
                                           "%s/" TAGCACHE_FILE_INDEX,
                                           tc_stat.db_path, tag);
        }
    }

    tcs->clause[tcs->clause_count] = clause;
    tcs->clause_count++;

    return true;
}

static bool get_next(struct tagcache_search *tcs, bool is_numeric, char *buf, long bufsz)
{
    struct tagfile_entry entry;
#if defined(HAVE_TC_RAMCACHE) && defined(HAVE_DIRCACHE)
    long flag = 0;
#endif

    if (tcs->idxfd[tcs->type] < 0 && !is_numeric
#ifdef HAVE_TC_RAMCACHE
        && !tcs->ramsearch
#endif
        )
        return false;

    /* Relative fetch. */
    if (tcs->filter_count > 0 || tcs->clause_count > 0 || is_numeric
#if defined(HAVE_TC_RAMCACHE) && defined(HAVE_DIRCACHE)
        /* We need to retrieve flag status for dircache. */
        || (tcs->ramsearch && tcs->type == tag_filename)
#endif
        )
    {
        struct tagcache_seeklist_entry *seeklist;

        /* Check for end of list. */
        if (tcs->list_position == tcs->seek_list_count)
        {
            tcs->list_position = 0;

            /* Try to fetch more. */
            if (!build_lookup_list(tcs))
            {
                tcs->valid = false;
                return false;
            }
        }

        seeklist = &tcs->seeklist[tcs->list_position];
#if defined(HAVE_TC_RAMCACHE) && defined(HAVE_DIRCACHE)
        flag = seeklist->flag;
#endif
        tcs->position = seeklist->seek;
        tcs->idx_id = seeklist->idx_id;
        tcs->list_position++;
    }
    else
    {
        if (tcs->entry_count == 0)
        {
            tcs->valid = false;
            return false;
        }

        tcs->entry_count--;
    }

    tcs->result_seek = tcs->position;

    if (is_numeric)
    {
        itoa_buf(buf, bufsz, tcs->position);
        tcs->result = buf;
        tcs->result_len = strlen(buf) + 1;
        return true;
    }

    /* Direct fetch. */
#ifdef HAVE_TC_RAMCACHE
    if (tcs->ramsearch)
    {
#ifdef HAVE_DIRCACHE
#ifndef __PCTOOL__
        if (tcs->type == tag_filename && ram_path(tcs->idx_id, buf, bufsz))
        {
            tcs->result_len = strlen(buf) + 1;
            tcs->result     = buf;
            tcs->ramresult  = false;
            return true;
        }
#endif
        if (tcs->type == tag_filename && (flag & FLAG_DIRCACHE))
        {
            ssize_t len = dircache_get_fileref_path(&tcrc_dcfrefs[tcs->idx_id],
                                                    buf, bufsz);
            if (len >= 0)
            {
                tcs->result_len = len + 1;
                tcs->result     = buf;
                tcs->ramresult  = false;
                return true;
            }
            /* else do it the hard way */
        }
#endif /* HAVE_DIRCACHE */

        if (tcs->type != tag_filename)
        {
            struct tagfile_entry *ep;

            ep = (struct tagfile_entry *)&tcramcache.hdr->tags[tcs->type][tcs->position];
            /* don't return ep->tag_data directly as it may move */
            tcs->result_len = strlcpy(buf, ep->tag_data, bufsz) + 1;
            tcs->result = buf;
            tcs->idx_id = ep->idx_id;
            tcs->ramresult = false; /* was true before we copied to buf too */

            /* Increase position for the next run. This may get overwritten. */
            tcs->position += sizeof(struct tagfile_entry) + ep->tag_length;

            return true;
        }
    }
#endif /* HAVE_TC_RAMCACHE */

    if (!open_files(tcs, tcs->type))
    {
        tcs->valid = false;
        return false;
    }

    /* Seek stream to the correct position and continue to direct fetch. */
    lseek(tcs->idxfd[tcs->type], tcs->position, SEEK_SET);

    switch (read_tagfile_entry_and_tag(tcs->idxfd[tcs->type], &entry, buf, bufsz))
    {
        case e_SUCCESS_LEN_ZERO:
        case e_SUCCESS:
             break;
        case e_ENTRY_SIZEMISMATCH:
            logf("read error #5");
            tcs->valid = false;
            return false;
        case e_TAG_TOOLONG:
            tcs->valid = false;
            logf("too long tag #2");
            logf("P:%lX/%" PRIX32, (unsigned long) tcs->position, entry.tag_length);
            return false;
        case e_TAG_SIZEMISMATCH:
            tcs->valid = false;
            logf("read error #4");
            return false;
    }

    /**
     Update the position for the next read (this may be overridden
     if filters or clauses are being used).
     */
    tcs->position += sizeof(struct tagfile_entry) + entry.tag_length;
    str_setlen(buf, entry.tag_length);

    tcs->result = buf;
    tcs->result_len = entry.tag_length + 1;
    tcs->idx_id = entry.idx_id;
    tcs->ramresult = false;

    return true;
}

bool tagcache_get_next(struct tagcache_search *tcs, char *buf, long size)
{
    if (tcs->valid && tagcache_is_usable())
    {
        bool is_numeric = TAGCACHE_IS_NUMERIC(tcs->type);
        while (get_next(tcs, is_numeric, buf, size))
        {
            if (tcs->result_len > 1)
                return true;
        }
    }
#ifdef LOGF_ENABLE
    if (tcs->unique_list_count > 0)
        logf(" uniqbuf: %d used / %d avail", tcs->unique_list_count, tcs->unique_list_capacity);
#endif

    return false;
}

bool tagcache_retrieve(struct tagcache_search *tcs, int idxid,
                       int tag, char *buf, long size)
{
    struct index_entry idx;

    *buf = '\0';
    if (!get_index(tcs->masterfd, idxid, &idx, true))
        return false;

    return retrieve(tcs, idxid, &idx, tag, buf, size);
}

void tagcache_search_finish(struct tagcache_search *tcs)
{
    int i;

    if (!tcs->initialized)
        return;

    if (tcs->masterfd >= 0)
    {
        close(tcs->masterfd);
        tcs->masterfd = -1;
    }

    for (i = 0; i < TAG_COUNT; i++)
    {
        if (tcs->idxfd[i] >= 0)
        {
            close(tcs->idxfd[i]);
            tcs->idxfd[i] = -1;
        }
    }

    tcs->ramsearch = false;
    tcs->valid = false;
    tcs->initialized = 0;
    if (write_lock > 0)
        write_lock--;
}

/* Commits held off as an open search holds them, for a thread that yields
   while it goes through the database in memory: commit() waits for the
   holds (write_lock) before it begins, and again before it takes the memory
   (its unload of the RAM cache), so that the entries stay where they are,
   and their names' places in the tags' files. One taken during a commit's
   first reads, before that unload, has the old database meanwhile, the
   new one after it's let go: what's made then is of a commit id that's past
   by its end; one taken after the unload finds no database in memory.
   Deletions, the counts and a reload of the cache (an update that found
   nothing) go on meanwhile. As tagcache_search() takes it: waited for while
   a commit reads (read_lock), which its steps are all within, and false,
   nothing held, without a database. */
bool tagcache_hold(void)
{
    while (read_lock)
        sleep(1);
    if (tc_stat.commit_step > 0 || !tc_stat.ready)
        return false;
    write_lock++;
    return true;
}

void tagcache_release(void)
{
    if (write_lock > 0)
        write_lock--;
}


#ifndef __PCTOOL__
/* a song's tag_date into the room left of id3v2buf, as Track Info shows a
   file's date */
static void fill_date(struct mp3entry *id3, char *buf, long remaining,
                      long date)
{
    if (date > 0 && remaining > 1)
    {
        tagcache_date_text(buf, remaining, date);
        id3->year_string = buf;
    }
}
#endif

#ifdef HAVE_TC_RAMCACHE
static struct tagfile_entry *get_tag(const struct index_entry *entry, int tag)
{
    return (struct tagfile_entry *)&tcramcache.hdr->tags[tag][entry->tag_seek[tag]];
}

static char* get_tag_string(const struct index_entry *entry, int tag)
{
    char* s = get_tag(entry, tag)->tag_data;
    return strcmp(s, UNTAGGED) ? s : NULL;
}
#endif

#ifdef HAVE_TC_RAMCACHE
/* with the database's memory held still */
static bool entry_album_key(const struct index_entry *idx, uint32_t *album,
                            unsigned int *order)
{
    const char *name = get_tag_string(idx, tag_album);
    if (!name)
        return false;
    /* FNV-1a over the name, its end, and the album artist's */
    uint32_t hash = 2166136261u;
    do
        hash = (hash ^ (unsigned char)*name) * 16777619u;
    while (*name++);
    for (name = get_tag(idx, tag_albumartist)->tag_data; *name; name++)
        hash = (hash ^ (unsigned char)*name) * 16777619u;
    *album = hash;
    *order = ((MAX(idx->tag_seek[tag_discnumber], 0) & 63) << 10)
             | (MAX(idx->tag_seek[tag_tracknumber], 0) & 1023);
    return true;
}
#endif

bool tagcache_album_key(const char *path, uint32_t *album, unsigned int *order)
{
#ifdef HAVE_TC_RAMCACHE
    const long idx_id = tagcache_find_entry(path);
    if (idx_id < 0)
        return false;
    tcrc_buffer_lock();
    const bool known = entry_album_key(&tcramcache.hdr->indices[idx_id], album,
                                       order);
    tcrc_buffer_unlock();
    return known;
#else
    (void)path; (void)album; (void)order;
    return false;
#endif
}

int tagcache_album_keys(int first, struct album_key *keys, int n)
{
#ifdef HAVE_TC_RAMCACHE
    if (!tagcache_finds_entries() || first < 0)
        return -1;
    n = MIN(n, current_tcmh.tch.entry_count - first);
    tcrc_buffer_lock();
    for (int i = 0; i < n; i++)
    {
        const struct index_entry *idx = &tcramcache.hdr->indices[first + i];
        uint32_t album = 0;
        unsigned int order = 0;
        const bool known = !(idx->flag & FLAG_DELETED)
                           && entry_album_key(idx, &album, &order);
        keys[i] = (struct album_key){ album, order, known };
    }
    tcrc_buffer_unlock();
    return MAX(n, 0);
#else
    (void)first; (void)keys; (void)n;
    return -1;
#endif
}

bool tagcache_album_keys_inputs(uint32_t *inputs)
{
#if defined(HAVE_TC_RAMCACHE) && !defined(__PCTOOL__)
    if (!tagcache_finds_entries())
        return false;
    /* a path of two entries is found as either */
    const struct path_name *names = core_get_data_pinned(ram_names_handle);
    bool distinct = true;
    for (long i = 1; i < ram_names_count && distinct; i++)
        distinct = names[i].hash != names[i - 1].hash;
    core_put_data_pinned((void *)names);
    if (!distinct)
        return false;
    /* the pass in pieces, the other threads let run between them, with
       commits held off: it goes over every entry, as long as the passes of
       tagcache_for_each_track_yielding() */
    const bool held = tagcache_hold();
    uint32_t hash = 2166136261u;
    tcrc_buffer_lock();
    for (int i = 0; i < current_tcmh.tch.entry_count; i++)
    {
        if (held && (i & 4095) == 0)
        {
            yield();
            /* let go meanwhile by a reload or a rebuild: none to hash */
            if (!tc_stat.ramcache)
                break;
        }
        const struct index_entry *idx = &tcramcache.hdr->indices[i];
        /* nor a podcast's episode, which a Delete on the iPod removes
           without a commit (tagcache_delete_track()): the file of the keys
           stays the library's, its music's keys as they were */
        if ((idx->flag & FLAG_DELETED) || ram_kind(i) == 1)
            continue;
        const int32_t of[] = {
            i, idx->tag_seek[tag_album], idx->tag_seek[tag_albumartist],
            idx->tag_seek[tag_discnumber], idx->tag_seek[tag_tracknumber]
        };
        for (size_t k = 0; k < ARRAYLEN(of); k++)
            hash = (hash ^ (uint32_t)of[k]) * 16777619u;
    }
    tcrc_buffer_unlock();
    if (held)
        tagcache_release();
    if (!tc_stat.ramcache)
        return false;
    *inputs = hash;
    return true;
#else
    (void)inputs;
    return false;
#endif
}

#if defined(HAVE_TC_RAMCACHE) && defined(HAVE_DIRCACHE)
static long get_tag_numeric(const struct index_entry *entry, int tag, int idx_id)
{
    return check_virtual_tags(tag, idx_id, entry);
}

/* The rating of a file, from the database in RAM, or 0: it's not in the file */
int tagcache_get_rating(const char *filename)
{
    if (!tc_stat.ready || !tc_stat.ramcache)
        return 0;

    int idx_id = find_entry_ram(filename);
    if (idx_id < 0)
        return 0;

    return get_tag_numeric(&tcramcache.hdr->indices[idx_id], tag_rating, idx_id);
}

bool tagcache_fill_tags(struct mp3entry *id3, const char *filename)
{
    struct index_entry *entry;
    int idx_id;

    if (!tc_stat.ready || !tc_stat.ramcache)
        return false;

    /* Find the corresponding entry in tagcache. */

    if (filename != NULL)
        memset(id3, 0, sizeof(struct mp3entry));
    else /* Note: caller clears id3 prior to call */
        filename = id3->path;

    idx_id = find_entry_ram(filename);
    if (idx_id < 0)
        return false;

    /* Not in id3->path, which being set says all of this is what the file said */
    id3->path_codectype = probe_file_format(filename);

    entry = &tcramcache.hdr->indices[idx_id];

    char* buf = id3->id3v2buf;
    ssize_t remaining = sizeof(id3->id3v2buf);

    /* this macro sets id3 strings by copying to the id3v2buf */
#define SET(x, y) do                                                           \
    {                                                                          \
        if (remaining > 0)                                                     \
        {                                                                      \
            x          = NULL; /* initialize with null if tag doesn't exist */ \
            char* src = get_tag_string(entry, y);                              \
            if (src)                                                           \
            {                                                                  \
                x = buf;                                                       \
                size_t len = strlcpy(buf, src, remaining) +1;                  \
                buf += len; remaining -= len;                                  \
            }                                                                  \
        }                                                                      \
    } while(0)


    SET(id3->title,         tag_title);
    SET(id3->artist,        tag_artist);
    SET(id3->album,         tag_album);
    SET(id3->genre_string,  tag_genre);
    SET(id3->composer,      tag_composer);
    SET(id3->comment,       tag_comment);
    SET(id3->albumartist,   tag_albumartist);
    SET(id3->grouping,      tag_grouping);

    id3->length     = get_tag_numeric(entry, tag_length, idx_id);
    id3->playcount  = get_tag_numeric(entry, tag_playcount, idx_id);
    id3->rating     = get_tag_numeric(entry, tag_rating, idx_id);
    id3->lastplayed = get_tag_numeric(entry, tag_lastplayed, idx_id);
    id3->score      = get_tag_numeric(entry, tag_virt_autoscore, idx_id) / 10;
    id3->year       = get_tag_numeric(entry, tag_year, idx_id);
    fill_date(id3, buf, remaining, get_tag_numeric(entry, tag_date, idx_id));

    id3->discnum = get_tag_numeric(entry, tag_discnumber, idx_id);
    id3->tracknum = get_tag_numeric(entry, tag_tracknumber, idx_id);
    id3->bitrate = get_tag_numeric(entry, tag_bitrate, idx_id);
    if (id3->bitrate == 0)
        id3->bitrate = 1;

    if (itunesdb_resumes(filename))
    {
        id3->elapsed = get_tag_numeric(entry, tag_lastelapsed, idx_id);
        logf("tagcache_fill_tags: Set elapsed for %s to %lX\n",
             id3->title, id3->elapsed);

        id3->offset = get_tag_numeric(entry, tag_lastoffset, idx_id);
        logf("tagcache_fill_tags: Set offset for %s to %lX\n",
             id3->title, id3->offset);
    }

    return true;
}
#endif /* defined(HAVE_TC_RAMCACHE) && defined(HAVE_DIRCACHE) */

#ifndef __PCTOOL__
/* The words of a file the file itself has none of, from the database: for
   one iTunesDB lists, what it says, as the stock firmware shows it. iOpenPod
   leaves the files it converts without tags. The rest of id3 stays the file's.
   The buffering thread calls it, which must never wait for a commit: one
   taking the audio buffer waits for that thread, through the audio thread */
bool tagcache_fill_text(struct mp3entry *id3, const char *filename)
{
    static const int tags[] = {
        tag_title, tag_artist, tag_album, tag_genre,
        tag_composer, tag_comment, tag_albumartist, tag_grouping
    };
    char **fields[] = {
        &id3->title, &id3->artist, &id3->album, &id3->genre_string,
        &id3->composer, &id3->comment, &id3->albumartist, &id3->grouping
    };
    long year, date, disc, track;
#if defined(HAVE_TC_RAMCACHE) && defined(HAVE_DIRCACHE)
    /* from memory alone, which a commit unloads before it starts */
    if (!tc_stat.ready || !tc_stat.ramcache)
        return false;
    int idx_id = find_entry_ram(filename);
    if (idx_id < 0)
        return false;
    const struct index_entry *entry = &tcramcache.hdr->indices[idx_id];
#else
    /* the simulator's, without the database in memory: from the disk,
       unless a commit has it */
    struct tagcache_search tcs;
    if (read_lock || !tagcache_find_index(&tcs, filename))
        return false;
#endif

    /* what else of the file's could be in id3v2buf, written over */
    id3->disc_string = id3->track_string = id3->year_string = NULL;
    id3->mb_track_id = NULL;
    char *buf = id3->id3v2buf;
    long remaining = sizeof(id3->id3v2buf);
    for (unsigned i = 0; i < ARRAYLEN(tags); i++)
    {
        *fields[i] = NULL;
        if (remaining <= 1)
            continue;
#if defined(HAVE_TC_RAMCACHE) && defined(HAVE_DIRCACHE)
        const char *src = get_tag_string(entry, tags[i]);
        if (!src)
            continue;
        strlcpy(buf, src, remaining);
#else
        if (!tagcache_retrieve(&tcs, tcs.idx_id, tags[i], buf, remaining)
            || !strcmp(buf, UNTAGGED))
            continue;
#endif
        if (!*buf)
            continue;
        *fields[i] = buf;
        long len = strlen(buf) + 1;
        buf += len;
        remaining -= len;
    }
#if defined(HAVE_TC_RAMCACHE) && defined(HAVE_DIRCACHE)
    year = get_tag_numeric(entry, tag_year, idx_id);
    date = get_tag_numeric(entry, tag_date, idx_id);
    disc = get_tag_numeric(entry, tag_discnumber, idx_id);
    track = get_tag_numeric(entry, tag_tracknumber, idx_id);
#else
    year = tagcache_get_numeric(&tcs, tag_year);
    date = tagcache_get_numeric(&tcs, tag_date);
    disc = tagcache_get_numeric(&tcs, tag_discnumber);
    track = tagcache_get_numeric(&tcs, tag_tracknumber);
    tagcache_search_finish(&tcs);
#endif
    if (!id3->year && year > 0)
    {
        id3->year = year;
        fill_date(id3, buf, remaining, date);
    }
    if (!id3->discnum && disc > 0)
        id3->discnum = disc;
    if (id3->tracknum <= 0 && track > 0)
        id3->tracknum = track;
    return true;
}
#endif

#ifndef __PCTOOL__
/* The cover of the album of a file outside Finder's folder, by its tags in
   the database as itunesdb_find_track_art() takes a playing song's: none
   for a song without an album. From memory alone on the iPod, nothing
   copied; the simulator's from the disk. */
bool tagcache_find_album_art(const char *filename, struct itunesdb_art *art)
{
#ifdef ITUNESDB_HAVE_ART
#if defined(HAVE_TC_RAMCACHE) && defined(HAVE_DIRCACHE)
    if (!tc_stat.ready || !tc_stat.ramcache)
        return false;
    const int idx_id = find_entry_ram(filename);
    /* its search may have yielded, and the database gone from memory */
    if (idx_id < 0 || !tc_stat.ready || !tc_stat.ramcache)
        return false;
    /* the names where they are, held still while they're read */
    tcrc_buffer_lock();
    const struct index_entry *entry = &tcramcache.hdr->indices[idx_id];
    const char *album = get_tag_string(entry, tag_album);
    const char *artist = get_tag_string(entry, tag_albumartist);
    if (!artist || !*artist)
        artist = get_tag_string(entry, tag_artist);
    const bool found = album && *album
        && itunesdb_find_album_art(album, artist, filename, art);
    tcrc_buffer_unlock();
    return found;
#else
    struct tagcache_search tcs;
    char album[MAX_PATH], artist[MAX_PATH];
    if (read_lock || !tagcache_find_index(&tcs, filename))
        return false;
    bool found = tagcache_retrieve(&tcs, tcs.idx_id, tag_album, album,
                                   sizeof(album))
                 && *album && strcmp(album, UNTAGGED);
    if (found
        && (!tagcache_retrieve(&tcs, tcs.idx_id, tag_albumartist, artist,
                               sizeof(artist))
            || !*artist || !strcmp(artist, UNTAGGED))
        && !tagcache_retrieve(&tcs, tcs.idx_id, tag_artist, artist,
                              sizeof(artist)))
        artist[0] = '\0';
    tagcache_search_finish(&tcs);
    return found && itunesdb_find_album_art(album, artist, filename, art);
#endif
#else
    (void)filename; (void)art;
    return false;
#endif
}
#endif /* !__PCTOOL__ */

#ifdef TAGCACHE_SORT_FIELDS
/* The Sort fields the scan finds in the tags of songs outside Finder's
   folder, for the commit (load_sort_pairs()): in a file of their own made
   with the first, through a buffer, its header written as the scan's is */
static int sort_scan_fd = -1;
static struct tagcache_sort_header sort_scan_header;
static unsigned char sort_scan_buf[1024];
static size_t sort_scan_used;

static bool sort_scan_flush(void)
{
    bool ok = !sort_scan_used
        || write(sort_scan_fd, sort_scan_buf, sort_scan_used)
           == (ssize_t)sort_scan_used;
    sort_scan_used = 0;
    return ok;
}

static void sort_scan_put(const void *data, size_t len)
{
    if (sort_scan_used + len > sizeof(sort_scan_buf) && !sort_scan_flush())
    {
        scan_write_failed();
        return;
    }
    memcpy(sort_scan_buf + sort_scan_used, data, len);
    sort_scan_used += len;
    sort_scan_header.crc = crc_32(data, len, sort_scan_header.crc);
}

/* the Sort field of a song's name for a tag, kept if it sorts otherwise */
static void sort_scan_add(int tag, const char *name, const char *value)
{
    if (!name || !value || !*name || !*value)
        return;
    const char *a = sortkey_start(name, true), *b = sortkey_start(value, false);
    if (sortkey_group(a) == sortkey_group(b) && !sortkey_compare_from(a, b))
        return;
    unsigned char head[TAGCACHE_SORT_PAIR_HEAD];
    const size_t name_size = strlen(name) + 1, value_size = strlen(value) + 1;
    if (!tagcache_sort_pair_head(head, tag, name_size, value_size))
        return;
    if (sort_scan_fd < 0)
    {
        sort_scan_fd = open_db_fd(TAGCACHE_FILE_SORT_SCAN,
                                  O_WRONLY | O_CREAT | O_TRUNC);
        if (sort_scan_fd < 0)
            return;
        sort_scan_header = (struct tagcache_sort_header){
            TAGCACHE_SORT_MAGIC, TAGCACHE_SORT_VERSION, 0, 0xffffffff, 0, 0
        };
        /* counted at a sync's checkpoints (scan_checkpoint()) and at the
           end: none before, if cut short */
        struct tagcache_sort_header none = sort_scan_header;
        none.magic = 0;
        write(sort_scan_fd, &none, sizeof(none));
        sort_scan_used = 0;
    }
    sort_scan_put(head, sizeof(head));
    sort_scan_put(name, name_size);
    sort_scan_put(value, value_size);
    sort_scan_header.count++;
}

/* at the end of the scan, with its file of new entries */
static void sort_scan_close(void)
{
    if (sort_scan_fd < 0)
        return;
    /* not after a failed write: the last checkpoint's header stays, and
       the files go (do_tagcache_build()) */
    if (!scan_failed
        && (!sort_scan_flush() || !scan_sync(sort_scan_fd)
            || lseek(sort_scan_fd, 0, SEEK_SET) != 0
            || write(sort_scan_fd, &sort_scan_header,
                     sizeof(sort_scan_header)) != sizeof(sort_scan_header)))
        scan_write_failed();
    close(sort_scan_fd);
    sort_scan_fd = -1;
}

/* A song's Sort fields for each tag the database has its names in, as
   add_tagcache() takes them: the album artist is the artist's where there's
   none, and so the canonical artist the album artist's */
static void sort_scan_song(const struct mp3entry *id3, bool has_artist,
                           bool albumartist_is_artist)
{
    sort_scan_add(tag_artist, id3->artist, id3->artist_sort);
    sort_scan_add(tag_albumartist, id3->albumartist, albumartist_is_artist
                  ? id3->artist_sort : id3->albumartist_sort);
    if (has_artist)
        sort_scan_add(tag_virt_canonicalartist, id3->artist, id3->artist_sort);
    else
        sort_scan_add(tag_virt_canonicalartist, id3->albumartist,
                      id3->albumartist_sort);
    sort_scan_add(tag_album, id3->album, id3->album_sort);
    sort_scan_add(tag_title, id3->title, id3->title_sort);
    sort_scan_add(tag_composer, id3->composer, id3->composer_sort);
}
#endif /* TAGCACHE_SORT_FIELDS */

#ifndef __PCTOOL__
/* The entries the scan adds again, for the commit to delete
   (TAGCACHE_FILE_REPLACED): noted a few at a time, all on the disk before
   the scan's file has its header, which makes it one to commit */
static struct replaced_entry replaced[32];
static int replaced_used;
static int replaced_made; /* 1 the file made, 0 not yet, -1 a write failed */

/* with the scan's file made anew: one of a scan before goes with its own */
static void replaced_start(void)
{
    replaced_used = 0;
    replaced_made = 0;
    remove_db_file(TAGCACHE_FILE_REPLACED);
}

/* those noted to the file, made with the first: false once a write failed */
static bool replaced_flush(void)
{
    if (replaced_used > 0 && replaced_made >= 0)
    {
        const int fd = open_db_fd(TAGCACHE_FILE_REPLACED, replaced_made ?
                                  O_WRONLY | O_APPEND :
                                  O_WRONLY | O_CREAT | O_TRUNC);
        const int32_t magic = TAGCACHE_MAGIC;
        const ssize_t size = replaced_used * sizeof(replaced[0]);
        bool ok = fd >= 0
            && (replaced_made
                || write(fd, &magic, sizeof(magic)) == sizeof(magic))
            && write(fd, replaced, size) == size;
        if (fd >= 0)
            ok = close(fd) == 0 && ok;
        replaced_made = ok ? 1 : -1;
        replaced_used = 0;
    }
    return replaced_made >= 0;
}

#if !defined(PLUGIN)
static bool scan_checkpoints_end(void);
#endif

/* the entry idx_id, as idx on the disk has it, to go when the commit takes
   the one the scan adds for its file now: false if it can't be noted, and
   the scan then fails, its file left uncommitted, rather than leave two
   entries for one file */
static bool replaced_note(int idx_id, const struct index_entry *idx)
{
    if ((replaced_used == ARRAYLEN(replaced) && !replaced_flush())
        || replaced_made < 0
#if !defined(PLUGIN)
        || (replaced_used == 0 && replaced_made == 0
            && !scan_checkpoints_end())
#endif
        )
    {
        scan_write_failed();
        return false;
    }
    replaced[replaced_used++] = (struct replaced_entry){
        idx_id, idx->tag_seek[tag_filename], idx->tag_seek[tag_mtime], 0
    };
    return true;
}
#endif /* !__PCTOOL__ */

/* The scan's file of new entries, its header counting them at a sync's
   checkpoints (scan_checkpoint()) and at the end, none before. The check
   outside Finder's folder makes it only for one it finds: made and
   removed again at every USB connection, it wrote to the disk for nothing. */
static bool open_scan_temp(void)
{
#ifdef TAGCACHE_SORT_FIELDS
    remove_db_file(TAGCACHE_FILE_SORT_SCAN); /* of another scan's, cut short */
#endif
    cachefd = open_db_fd(TAGCACHE_FILE_TEMP, O_RDWR | O_CREAT | O_TRUNC);
    if (cachefd < 0)
    {
        logf("master file open failed: %s", TAGCACHE_FILE_TEMP);
        scan_write_failed();
        return false;
    }
    struct tagcache_header header;
    memset(&header, 0, sizeof(struct tagcache_header));
    if (write(cachefd, &header, sizeof(struct tagcache_header))
        != sizeof(struct tagcache_header))
    {
        scan_write_failed();
        close(cachefd);
        cachefd = -1;
        remove_scan_files();
        return false;
    }
    tagfile_wbuf_used = 0;
#ifndef __PCTOOL__
    replaced_start();
#endif
    return true;
}

static inline void write_item(const char *item)
{
    int len = strlen(item) + 1;

    data_size += len;
    scan_put(item, len);
}

static int check_if_empty(char **tag)
{
    int length;

    if (*tag == NULL || **tag == '\0')
    {
        *tag = UNTAGGED;
        return sizeof(UNTAGGED); /* Tag length */
    }

    length = strlen(*tag);
    if (length > TAG_MAXLEN)
    {
        logf("over length tag: %s", *tag);
        length = TAG_MAXLEN;
        str_setlen((*tag), length);
    }

    return length + 1;
}

#ifdef __PCTOOL__
static void db_log(const char *prefix, const char *msg)
{
    /* Crude logging for the sim - to aid in debugging */
    int logfd = open(ROCKBOX_DIR "/database.log",
                     O_WRONLY | O_APPEND | O_CREAT, 0666);
    if (logfd >= 0)
    {
        write(logfd, prefix, strlen(prefix));
        write(logfd, ": ", 2);
        write(logfd, msg, strlen(msg));
        write(logfd, "\n", 1);
        close(logfd);
    }
}
#endif

#ifndef __PCTOOL__
/* While the database is built, the files it already has, by a hash of their
 * path, and its index open. Without them every file is looked up by reading
 * the filename file through, which takes about a second for a library of
 * 13k files on the iPod, and the index is opened for each of them. */
static int build_names_handle;
static long build_names_count;
static bool build_names_timed; /* the names have the times of their entries */
/* the database in memory has every name, which the scan looks up first */
static bool build_names_in_ram;
static int build_masterfd = -1;
#endif /* !__PCTOOL__ */

/* the import after a sync, for tagcache_get_import() */
static bool sync_found;
static volatile int import_phase;
static volatile int import_done, import_total;

/* Updating Library's phases for health.log: the time in each, and its done
   and total as it ended, the largest; noted on one line as it goes back to
   none, if it took a second or more, and set to begin again */
#define IMPORT_PHASES (TAGCACHE_IMPORT_PLAYLISTS + 1)
static struct
{
    long start; /* of the phase going on */
    long ticks[IMPORT_PHASES];
    int done[IMPORT_PHASES], total[IMPORT_PHASES];
    /* the FAT's sectors read one at a time, and their time: as of the
       phase's start, then each phase's */
    unsigned long fat_at, fat_us_at;
    unsigned long fat[IMPORT_PHASES], fat_us[IMPORT_PHASES];
    bool any;
} phase_times;

static void set_import_phase(int phase)
{
    static const char * const names[IMPORT_PHASES] = {
        [TAGCACHE_IMPORT_READING] = "reading",
        [TAGCACHE_IMPORT_SCANNING] = "scanning",
        [TAGCACHE_IMPORT_SAVING] = "saving",
        [TAGCACHE_IMPORT_LOADING] = "loading",
        [TAGCACHE_IMPORT_COUNTS] = "counts",
        [TAGCACHE_IMPORT_COVERS] = "covers",
        [TAGCACHE_IMPORT_SLIDES] = "slides",
        [TAGCACHE_IMPORT_CHECKING] = "checking",
        [TAGCACHE_IMPORT_PLAYLISTS] = "playlists",
    };
    const long now = current_tick;
    unsigned long fat, fat_us;
    health_fat_reads(&fat, &fat_us);
    const int was = import_phase;
    if (was > TAGCACHE_IMPORT_NONE && was < IMPORT_PHASES)
    {
        phase_times.ticks[was] += now - phase_times.start;
        phase_times.done[was] = MAX(phase_times.done[was], import_done);
        phase_times.total[was] = MAX(phase_times.total[was], import_total);
        phase_times.fat[was] += fat - phase_times.fat_at;
        phase_times.fat_us[was] += fat_us - phase_times.fat_us_at;
        phase_times.any = true;
    }
    import_phase = phase;
    phase_times.start = now;
    phase_times.fat_at = fat;
    phase_times.fat_us_at = fat_us;
    if (phase != TAGCACHE_IMPORT_NONE || !phase_times.any)
        return;
    long all = 0;
    for (int i = 0; i < IMPORT_PHASES; i++)
        all += phase_times.ticks[i];
    if (all < HZ) /* as the check at each boot that finds nothing */
    {
        memset(&phase_times, 0, sizeof(phase_times));
        return;
    }
    char line[200];
    int len = snprintf(line, sizeof(line), "library update:");
    const char *sep = " ";
    for (int i = TAGCACHE_IMPORT_NONE + 1; i < IMPORT_PHASES; i++)
    {
        const long t = phase_times.ticks[i];
        if (!t && !phase_times.total[i])
            continue;
        if (len < (int)sizeof(line))
            len += snprintf(line + len, sizeof(line) - len, "%s%s %ld.%ld s",
                            sep, names[i], t / HZ, t % HZ * 10 / HZ);
        if (phase_times.done[i] && len < (int)sizeof(line))
            len += snprintf(line + len, sizeof(line) - len, " (%d of %d)",
                            phase_times.done[i], phase_times.total[i]);
        else if (phase_times.total[i] && len < (int)sizeof(line))
            len += snprintf(line + len, sizeof(line) - len, " (%d)",
                            phase_times.total[i]);
        sep = ", ";
    }
    health_note("%s; %ld entries", line, (long)current_tcmh.tch.entry_count);
    health_note_fat_reads("library update", names, phase_times.fat,
                          phase_times.fat_us, IMPORT_PHASES);
    memset(&phase_times, 0, sizeof(phase_times));
}
#ifdef HAVE_TC_RAMCACHE
/* the database's thread is past its start: the database checked, imported if
   synced, and room taken for it in memory */
static volatile bool thread_started = false;
#endif

#ifndef __PCTOOL__

static int cmp_path_idx(const void *a, const void *b)
{
    long x = ((const struct path_name *)a)->idx_id;
    long y = ((const struct path_name *)b)->idx_id;
    return (x > y) - (x < y);
}

/* The times of the entries into their names, from the master file read in
   order through buf: the scan read the entry of each file it knew to tell
   whether the file had changed, 0.2 ms each when the database wasn't in
   memory. False unless every name got its time. *order: the names'
   order after, for the sort by hash, which puts them back in it if two
   hashes are equal: NAMES_PLACED as the file had them, their places in
   their mtimes, NAMES_BY_ENTRY by entry, none twice, else NAMES_SORTED. */
enum { NAMES_PLACED, NAMES_BY_ENTRY, NAMES_SORTED };
static bool load_build_times(struct path_name *names, long count, char *buf,
                             size_t size, int *order)
{
    struct master_header mh;
    for (long i = 0; i < count; i++)
        names[i].mtime = i;
    *order = NAMES_PLACED;
    int fd = open_master_fd(&mh, false);
    if (fd < 0)
        return false;
    sort_names_idx(names, count);
    *order = NAMES_BY_ENTRY;
    if (!sort_names_idx_distinct(names, count))
    {
        sort_names_place(names, count);
        qsort_yielding(names, count, sizeof(*names), cmp_path_idx);
        *order = NAMES_SORTED;
    }
    struct index_entry *e = (struct index_entry *)buf;
    long per = size / sizeof(struct index_entry), k = 0;
    bool ok = true;
    for (long i = 0; ok && i < mh.tch.entry_count && k < count; i += per)
    {
        long n = MIN(per, mh.tch.entry_count - i);
        if (read_index_entries(fd, e, n) != (ssize_t)(n * sizeof(*e)))
            ok = false;
        for (long j = 0; ok && j < n && k < count; j++)
        {
            if (names[k].idx_id != i + j)
                continue;
            /* the scan doesn't take a deleted one as known */
            if (e[j].flag & FLAG_DELETED)
                ok = false;
            names[k++].mtime = e[j].tag_seek[tag_mtime];
            if (k < count && names[k].idx_id <= i + j)
                ok = false; /* the same entry twice, or out of order */
        }
        yield();
    }
    close(fd);
    return ok && k == count;
}

/* reads the rest of the filename file, fd just past its header */
static void load_build_names(int fd, long entry_count)
{
    enum { CHUNK = 32768 };
    if (fd < 0 || entry_count <= 0 || tc_stat.econ)
        return;
#ifndef __PCTOOL__
    /* not while music plays and its buffer has the memory: taken, it stopped
       the music and started it again; the scan goes the slow way then */
    if ((audio_status() & AUDIO_STATUS_PLAY)
        && core_allocatable() < entry_count * sizeof(struct path_name) + CHUNK)
        return;
#endif
    int handle = core_alloc(entry_count * sizeof(struct path_name)
                            + CHUNK + TAG_MAXLEN + sizeof(struct tagfile_entry));
    if (handle <= 0)
        return;
    core_pin(handle);
    struct path_name *names = core_get_data(handle);
    char *buf = (char *)(names + entry_count);
    long count = 0;
    size_t have = 0;
    bool ok = true;
    for (;;)
    {
        ssize_t got = read(fd, buf + have, CHUNK);
        if (got < 0)
            ok = false;
        if (got <= 0)
            break;
        have += got;
        size_t pos = 0;
        while (have - pos >= sizeof(struct tagfile_entry))
        {
            /* copied: an entry needn't start on a word */
            struct tagfile_entry e;
            memcpy(&e, buf + pos, sizeof(e));
            size_t len = e.tag_length;
            const char *name = buf + pos + sizeof(e);
            if (len > TAG_MAXLEN || e.idx_id < 0 || count >= entry_count)
            {
                ok = false;
                break;
            }
            if (have - pos < sizeof(e) + len)
                break;
            /* a removed file's name is blanked */
            if (len > 0 && name[0] != '\0' && memchr(name, '\0', len))
            {
                names[count].hash = itunesdb_path_hash(name);
                names[count].idx_id = e.idx_id;
                count++;
            }
            pos += sizeof(e) + len;
        }
        if (!ok)
            break;
        memmove(buf, buf + pos, have - pos);
        have -= pos;
        yield();
    }
    lseek(fd, sizeof(struct tagcache_header), SEEK_SET);
    if (!ok || have != 0 || count == 0)
    {
        core_unpin(handle);
        core_free(handle);
        return;
    }
    int order;
    build_names_timed = load_build_times(names, count, buf,
                                         CHUNK + TAG_MAXLEN
                                         + sizeof(struct tagfile_entry),
                                         &order);
    /* in linear time but for a path twice, whose names go back in the
       order they had, for qsort() */
    if (order == NAMES_SORTED)
        qsort_yielding(names, count, sizeof(*names), cmp_path_name);
    else
    {
        sort_names_hash(names, count);
        if (!sort_names_hash_distinct(names, count))
        {
            if (order == NAMES_PLACED)
                sort_names_place(names, count);
            else
                sort_names_idx(names, count);
            qsort_yielding(names, count, sizeof(*names), cmp_path_name);
        }
    }
    core_unpin(handle);
    core_shrink(handle, names, count * sizeof(struct path_name));
    build_names_handle = handle;
    build_names_count = count;
}

static void free_build_names(void)
{
    build_names_timed = false;
    build_names_in_ram = false;
    if (build_names_handle > 0)
        core_free(build_names_handle);
    build_names_handle = 0;
    build_names_count = 0;
    if (build_masterfd >= 0)
        close(build_masterfd);
    build_masterfd = -1;
}

/* the index of the database's entry for the file at path, whose hash is
   this, or -1, and its time when *timed */
static long find_known_file(const char *path, uint64_t hash, uint32_t *mtime,
                            bool *timed)
{
    *timed = false;
    if (build_names_in_ram)
        return -1; /* not in memory, so new */
    if (build_names_handle <= 0)
        return filenametag_fd >= 0 ? find_entry_disk(path, false) : -1;
    *timed = build_names_timed;
    return find_path_hash(build_names_handle, build_names_count, hash, mtime);
}
#endif /* !__PCTOOL__ */


#ifdef TAGCACHE_RESTORE
#define RESTORE_MAGIC 0x4f445752 /* "RWDO" */
struct restore_mark {
    uint32_t magic;
    /* of the iTunesDB the old counts were imported from, 0 if none */
    uint32_t db_size, db_mtime;
    int32_t serial, commitid;
};
static struct restore_mark restore_from;
static bool restore_pending;

/* same set as resurrect_take() */
static const unsigned char restore_tags[] = {
    tag_playcount, tag_rating, tag_playtime, tag_lastplayed, tag_commitid,
    tag_lastelapsed, tag_lastoffset, tag_dateadded
};
#define RESTORE_TAGS ARRAYLEN(restore_tags)

/* every live entry, zeros too: a rating cleared on the iPod stays cleared */
struct restore_entry {
    uint64_t hash;
    int32_t value[RESTORE_TAGS];
};
#define RESTORE_CHUNK 32768
static int restore_handle;
static long restore_count;
/* the same iTunesDB as the old import, or none: the old counts are right */
static bool restore_finder;

/* a restorable master of another format, its header as this format's; the
   layout must match the file size; native byte order only */
static bool old_master(int fd, struct master_header *mh)
{
    const int32_t min_entry = (tag_lastoffset + 2) * sizeof(int32_t);
    const int32_t old_header = offsetof(struct master_header, header_size);
    memset(mh, 0, sizeof(*mh));
    const ssize_t got = read(fd, mh, sizeof(*mh));
    const uint32_t magic = mh->tch.magic;
    if ((magic == TAGCACHE_MAGIC_ROCKWHEEL || magic == TAGCACHE_MAGIC_ROCKBOX)
        && got >= old_header)
    {
        /* without the sizes, whose words are the first entry's */
        mh->header_size = old_header;
        mh->entry_size = min_entry;
    }
    else if ((magic & ~0xffu) != (TAGCACHE_MAGIC & ~0xffu)
             || magic == TAGCACHE_MAGIC || got != sizeof(*mh)
             || mh->header_size < (int32_t)sizeof(*mh))
        return false;
    const off_t size = ffilesize(fd);
    return mh->entry_size >= min_entry
        && mh->entry_size % sizeof(int32_t) == 0
        && mh->entry_size <= RESTORE_CHUNK && mh->tch.entry_count >= 0
        && size >= mh->header_size
        && mh->tch.entry_count <= (size - mh->header_size) / mh->entry_size
        && size == mh->header_size + (off_t)mh->tch.entry_count * mh->entry_size;
}

static void restore_read_mark(void)
{
    memset(&restore_from, 0, sizeof(restore_from));
    const int fd = open_db_fd(TAGCACHE_FILE_OLD_MARK, O_RDONLY);
    restore_pending = fd >= 0;
    if (fd < 0)
        return;
    /* unreadable: Finder counts from iTunesDB */
    if (read(fd, &restore_from, sizeof(restore_from)) != sizeof(restore_from)
        || restore_from.magic != RESTORE_MAGIC)
        memset(&restore_from, 0, sizeof(restore_from));
    close(fd);
}

bool tagcache_restore_finder(void)
{
    return restore_pending && restore_finder;
}

bool tagcache_restoring(void)
{
    return restore_pending;
}

static bool restoring(void)
{
    return restore_pending;
}

static int cmp_restore(const void *a, const void *b)
{
    const uint64_t x = ((const struct restore_entry *)a)->hash;
    const uint64_t y = ((const struct restore_entry *)b)->hash;
    return (x > y) - (x < y);
}

static void restore_hash_names(uint64_t *hashes, long entries, char *buf)
{
    memset(hashes, 0, entries * sizeof(*hashes));
    const int fd = open_db_fd(TAGCACHE_FILE_OLD_NAMES, O_RDONLY);
    if (fd < 0)
        return;
    size_t have = 0;
    bool ok = lseek(fd, sizeof(struct tagcache_header), SEEK_SET)
              == sizeof(struct tagcache_header);
    while (ok)
    {
        const ssize_t got = read(fd, buf + have, RESTORE_CHUNK);
        if (got <= 0)
            break;
        have += got;
        size_t pos = 0;
        while (have - pos >= sizeof(struct tagfile_entry))
        {
            /* copied: an entry needn't start on a word */
            struct tagfile_entry e;
            memcpy(&e, buf + pos, sizeof(e));
            const size_t len = e.tag_length;
            const char *name = buf + pos + sizeof(e);
            if (len > TAG_MAXLEN)
            {
                ok = false;
                break;
            }
            if (have - pos < sizeof(e) + len)
                break;
            /* a removed file's name is blanked; one past the entries is of a
               commit cut short */
            if (e.idx_id >= 0 && e.idx_id < entries && len > 0
                && name[0] != '\0' && memchr(name, '\0', len))
                hashes[e.idx_id] = itunesdb_path_hash(name);
            pos += sizeof(e) + len;
        }
        memmove(buf, buf + pos, have - pos);
        have -= pos;
        yield();
    }
    close(fd);
}

/* the old master's live entries with a name into table, only those with
   statistics if stats_only; how many, 0 on a read error; NULL counts only */
static long restore_read_entries(int fd, const struct master_header *mh,
                                 const uint64_t *hashes, char *buf,
                                 struct restore_entry *table, bool stats_only)
{
    const long per = RESTORE_CHUNK / mh->entry_size;
    const int flag = mh->entry_size / sizeof(int32_t) - 1;
    long n = 0;
    if (lseek(fd, mh->header_size, SEEK_SET) != mh->header_size)
        return 0;
    for (long i = 0; i < mh->tch.entry_count; i += per)
    {
        const long k = MIN(per, mh->tch.entry_count - i);
        if (read(fd, buf, k * mh->entry_size) != (ssize_t)(k * mh->entry_size))
            return 0;
        for (long j = 0; j < k; j++)
        {
            const int32_t *e = (const int32_t *)(buf + j * mh->entry_size);
            if ((e[flag] & FLAG_DELETED) || hashes[i + j] == 0)
                continue;
            struct restore_entry r = { .hash = hashes[i + j] };
            bool any = false;
            for (unsigned t = 0; t < RESTORE_TAGS; t++)
            {
                /* a tag past an older format's entry, as the date added of
                   format 1's, is none: not its flags or the next entry */
                if (restore_tags[t] < flag)
                    r.value[t] = e[restore_tags[t]];
                /* nearly every song has a date added: those with plays
                   or ratings are the ones kept */
                any |= r.value[t] != 0 && restore_tags[t] != tag_dateadded;
            }
            if (stats_only && !any)
                continue;
            if (table)
                table[n] = r;
            n++;
        }
        yield();
    }
    return n;
}

/* Songs a sync moved, by the import's list: their entries under the new
   path's hash, one move each. The list is sorted by the old hash
   (sort_moved_list()), as the table: one walk. */
static bool restore_moved(struct restore_entry *table, long count)
{
    const int fd = open(ITUNESDB_MOVED_LIST, O_RDONLY);
    if (fd < 0)
        return false;
    struct itunesdb_moved m[16];
    long at = 0;
    bool moved = false;
    ssize_t got;
    while ((got = read(fd, m, sizeof(m))) >= (ssize_t)sizeof(m[0]))
    {
        for (int k = 0; k < got / (ssize_t)sizeof(m[0]); k++)
        {
            while (at < count && table[at].hash < m[k].old_hash)
                at++;
            m[k].path[sizeof(m[k].path) - 1] = '\0';
            for (; at < count && table[at].hash == m[k].old_hash; at++)
            {
                table[at].hash = itunesdb_path_hash(m[k].path);
                moved = true;
            }
        }
    }
    close(fd);
    return moved;
}

/* only for the import's scan, never while music plays: false makes the scan
   wait. Short of memory, only the songs with statistics; then none. */
static bool restore_load(void)
{
    if (!restore_pending || import_phase != TAGCACHE_IMPORT_SCANNING)
        return true;
    if (audio_status() & AUDIO_STATUS_PLAY)
        return false;
    uint32_t size, mtime;
    restore_finder = !itunesdb_stamp(&size, &mtime)
                     || (size == restore_from.db_size
                         && mtime == restore_from.db_mtime);
    struct master_header mh;
    const int fd = open_db_fd(TAGCACHE_FILE_OLD_MASTER, O_RDONLY);
    if (fd < 0)
        return true;
    const long entries = old_master(fd, &mh) ? mh.tch.entry_count : 0;
    const int names = entries > 0 ?
        core_alloc(entries * sizeof(uint64_t) + RESTORE_CHUNK + TAG_MAXLEN
                   + sizeof(struct tagfile_entry)) : 0;
    bool stats_only = false, lost = entries > 0 && names <= 0;
    if (names > 0)
    {
        core_pin(names);
        uint64_t *hashes = core_get_data(names);
        char *buf = (char *)(hashes + entries);
        restore_hash_names(hashes, entries, buf);
        restore_handle = core_alloc(entries * sizeof(struct restore_entry));
        if (restore_handle <= 0)
        {
            stats_only = true;
            const long n = restore_read_entries(fd, &mh, hashes, buf, NULL,
                                                true);
            restore_handle = n > 0 ?
                core_alloc(n * sizeof(struct restore_entry)) : 0;
            lost = n > 0 && restore_handle <= 0;
        }
        if (restore_handle > 0)
        {
            core_pin(restore_handle);
            struct restore_entry *table = core_get_data(restore_handle);
            restore_count = restore_read_entries(fd, &mh, hashes, buf, table,
                                                 stats_only);
            qsort_yielding(table, restore_count, sizeof(*table), cmp_restore);
            /* with the same iTunesDB, the old database has every move */
            if (!restore_finder && restore_moved(table, restore_count))
                qsort_yielding(table, restore_count, sizeof(*table),
                               cmp_restore);
            core_shrink(restore_handle, table,
                        MAX(restore_count, 1) * sizeof(*table));
            core_unpin(restore_handle);
        }
        core_unpin(names);
        core_free(names);
    }
    close(fd);
    if (lost)
        logf("no memory for the old statistics: not restored");
    return true;
}

static void restore_free(void)
{
    if (restore_handle > 0)
        core_free(restore_handle);
    restore_handle = 0;
    restore_count = 0;
}

/* Finder songs' counts and ratings too: the import after sets them, from what
   Finder hasn't had of them */
static void restore_apply(uint64_t hash, struct temp_file_entry *entry)
{
    if (restore_handle <= 0)
        return;
    struct restore_entry *table = core_get_data_pinned(restore_handle);
    struct restore_entry old;
    long lo = 0, hi = restore_count - 1, found = -1;
    while (lo <= hi && found < 0)
    {
        const long mid = (lo + hi) / 2;
        if (table[mid].hash == hash)
            found = mid;
        else if (table[mid].hash < hash)
            lo = mid + 1;
        else
            hi = mid - 1;
    }
    if (found >= 0)
        old = table[found];
    core_put_data_pinned(table);
    if (found < 0)
        return;
    entry->flag |= FLAG_RESTORED;
    for (unsigned i = 0; i < RESTORE_TAGS; i++)
    {
        const int tag = restore_tags[i];
        /* a Finder song's is iTunesDB's */
        if (tag == tag_dateadded)
        {
            if (!entry->tag_offset[tag])
                entry->tag_offset[tag] = old.value[i];
            continue;
        }
        entry->tag_offset[tag] = old.value[i];
        if (old.value[i])
            entry->flag |= FLAG_DIRTYNUM;
    }
}

/* go on from the old numbers so caches of the old database go stale */
static void restore_numbers(struct master_header *mh)
{
    if (!restore_pending)
        return;
    mh->serial = restore_from.serial;
    mh->commitid = restore_from.commitid;
}



#endif /* TAGCACHE_RESTORE */

static int month_days(int year, int month)
{
    static const unsigned char days[12] = {
        31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    if (month == 2 && year % 4 == 0 && (year % 100 != 0 || year % 400 == 0))
        return 29;
    return days[month - 1];
}

/* the number n digits at s write, or -1 if they aren't all digits */
static int date_digits(const char *s, int n)
{
    int value = 0;
    for (int i = 0; i < n; i++)
    {
        if (s[i] < '0' || s[i] > '9')
            return -1;
        value = value * 10 + s[i] - '0';
    }
    return value;
}

/* true if only spaces follow, or with time an ISO time first, as
   "T07:00:00Z" or " 07:00" */
static bool date_ends(const char *s, bool time)
{
    if (time && (*s == 'T' || *s == ' ') && date_digits(s + 1, 2) >= 0
        && s[3] == ':' && date_digits(s + 4, 2) >= 0)
    {
        s += 6;
        while (*s && strchr("0123456789:.+-Z", *s))
            s++;
    }
    while (*s == ' ')
        s++;
    return !*s;
}

/* Text written as yyyy-mm-dd, yyyy/mm/dd or yyyymmdd, any with a time after
   it, or as yyyy-mm, of a year 1000-2999 that the parser took (all of it, as
   atoi() takes yyyymmdd, or none): the date and its year, or the year alone
   where no such date can be, as 2019-02-29. Other text keeps the parser's
   year, but a number past four digits, which is none. */
void tagcache_song_date(long *year, long *date, const char *text)
{
    int y = -1, m = 0, d = 0;
    bool written = false;    /* as a date */
    bool month_only = false; /* as yyyy-mm */
    bool ends = true;        /* with nothing after it but a time */
    *date = 0;
    if (text)
    {
        while (*text == ' ')
            text++;
        y = date_digits(text, 4);
        const char sep = y >= 0 ? text[4] : '\0';
        if ((sep == '-' || sep == '/') && (m = date_digits(text + 5, 2)) >= 0)
        {
            if (text[7] == sep && (d = date_digits(text + 8, 2)) >= 0)
            {
                written = true;
                ends = date_ends(text + 10, true);
            }
            else if (sep == '-')
            {
                d = 0;
                written = month_only = true;
                ends = date_ends(text + 7, false);
            }
        }
        else if (y >= 0 && (m = date_digits(text + 4, 2)) >= 0
                 && (d = date_digits(text + 6, 2)) >= 0)
        {
            written = true;
            ends = date_ends(text + 8, true);
        }
    }
    const long ymd = y * 10000L + m * 100 + d;
    if (written && y >= 1000 && y <= 2999
        && (*year == 0 || *year == y || *year == ymd))
    {
        *year = y;
        if (ends && m >= 1 && m <= 12
            && (month_only || (d >= 1 && d <= month_days(y, m))))
            *date = ymd;
    }
    else if (*year >= 10000)
        *year = 0;
}

void tagcache_date_text(char *buf, size_t size, long date)
{
    if (date % 100)
        snprintf(buf, size, "%04ld-%02ld-%02ld", date / 10000, date / 100 % 100,
                 date % 100);
    else
        snprintf(buf, size, "%04ld-%02ld", date / 10000, date / 100 % 100);
}

/* GCC 3.4.6 for Coldfire can choose to inline this function. Not a good
 * idea, as it uses lots of stack and is called from a recursive function
 * (check_dir).
 */
#ifndef __PCTOOL__
/* the tag files retag_differs() reads, for the database not in memory:
   open for the whole scan, as it may compare every song, closed after it
   (do_tagcache_build()); -2 for one not opened yet, -1 for one that can't
   be (fd 0 is a file on the iPod) */
static int retag_fds[TAG_COUNT];

static void retag_fds_close(void)
{
    for (int tag = 0; tag < TAG_COUNT; tag++)
    {
        if (retag_fds[tag] >= 0)
            close(retag_fds[tag]);
        retag_fds[tag] = -2;
    }
}

/* the string of tag the entry idx has, in memory if the database is there
   (idx then memory's, as get_index() gives it), else from its file; false if
   it can't be read */
static bool entry_string(const struct index_entry *idx, int tag, char *buf,
                         int size)
{
    const int32_t seek = idx->tag_seek[tag];
    if (seek < 0)
        return false;
#ifdef HAVE_TC_RAMCACHE
    if (tc_stat.ramcache)
    {
        /* copied without a yield, as retrieve() reads it */
        const struct tagfile_entry *ep =
            (const struct tagfile_entry *)&tcramcache.hdr->tags[tag][seek];
        strmemccpy(buf, ep->tag_data, size);
        return true;
    }
#endif
    struct tagcache_header tch;
    struct tagfile_entry tfe;
    if (retag_fds[tag] == -2)
    {
        /* opened once: MAX() would open it again and leak the first */
        const int opened = open_tag_fd(&tch, tag, false);
        retag_fds[tag] = opened >= 0 ? opened : -1;
    }
    const int fd = retag_fds[tag];
    return fd >= 0 && lseek(fd, seek, SEEK_SET) == seek
        && read_tagfile_entry_and_tag(fd, &tfe, buf, size) <= e_SUCCESS_LEN_ZERO;
}

/* Whether the tags iTunesDB has now for the Finder song at path, unchanged
   on the disk, differ from those its entry idx_id has: its record's
   (itunesdb_has_record()), as add_tagcache() would write them, against
   the entry's, in memory or on the disk. id3 is the scan's room for them. A
   string that can't be read differs: the song is added again with them, its
   statistics kept (carry_numbers()). */
static bool NO_INLINE retag_differs(int idx_id, int masterfd, uint64_t hash,
                                    struct mp3entry *id3)
{
    /* a string as long as there are, with its file's padding */
    static char buf[TAG_MAXLEN + TAGFILE_ENTRY_CHUNK_LENGTH + 1];
    struct index_entry idx;
    struct tagcache_runtime rt;
    long date, added;
    if (!get_index(masterfd, idx_id, &idx, true)
        || !itunesdb_get_metadata(hash, id3, &rt, &date, &added))
        return false;
    const bool has_artist = id3->artist && id3->artist[0];
    const char *albumartist = id3->albumartist;
    if (has_artist && (!albumartist || !albumartist[0]))
        albumartist = id3->artist;
    const char *const want[] = {
        id3->title, id3->artist, id3->album, id3->genre_string,
        id3->composer, id3->comment, albumartist, id3->grouping
    };
    static const unsigned char tags[] = {
        tag_title, tag_artist, tag_album, tag_genre, tag_composer,
        tag_comment, tag_albumartist, tag_grouping
    };
    for (unsigned k = 0; k < ARRAYLEN(tags); k++)
    {
        /* as check_if_empty() writes it */
        const char *w = want[k] && want[k][0] ? want[k] : UNTAGGED;
        const size_t len = MIN(strlen(w), (size_t)TAG_MAXLEN);
        /* Case too: a name of a tag the commit keeps once for all its cases
           (tempbuf_insert()) has the case of one of them, and a song of
           another is added again, once, to no change; but a name all its
           songs have in another case now is taken so. */
        if (!entry_string(&idx, tags[k], buf, sizeof(buf))
            || strlen(buf) != len || memcmp(buf, w, len))
            return true;
    }
    return idx.tag_seek[tag_tracknumber] != id3->tracknum
           || idx.tag_seek[tag_discnumber] != id3->discnum;
}

/* The statistics of a file's old entry, old, for the one the scan adds
   again for it: the same as if it hadn't been, so that the import after
   (itunesdb.c update_entry(), unsent_make()) finds no count or rating made
   on the iPod where none was, and loses no play it hasn't sent, nor a
   place. Kept by the commit as they are, its commit id too (FLAG_RESTORED);
   the date it was added is the new entry's only where the old one has
   none. */
static void carry_numbers(struct temp_file_entry *entry,
                          const struct index_entry *old)
{
    static const unsigned char tags[] = {
        tag_playcount, tag_rating, tag_playtime, tag_lastplayed, tag_commitid,
        tag_lastelapsed, tag_lastoffset
    };
    for (unsigned i = 0; i < ARRAYLEN(tags); i++)
        entry->tag_offset[tags[i]] = old->tag_seek[tags[i]];
    if (old->tag_seek[tag_dateadded])
        entry->tag_offset[tag_dateadded] = old->tag_seek[tag_dateadded];
    entry->flag = (entry->flag & ~FLAG_DIRTYNUM) | FLAG_RESTORED
                  | (old->flag & FLAG_DIRTYNUM);
}

/* A file whose tags a parser never returns from, crashing or looping, was
   met again by the scan at every boot after: a scan's checkpoint keeps only
   files that returned, so the library was never finished. The reading of
   each file is marked where a reset (Menu+Select, from a crash's screen or
   in a hang) leaves the memory as it was: the crash record's reserve
   (panic_record_spare()), in three copies voted bit by bit, as a reset
   flips a few of its bits; in the simulator, a file, which the host keeps
   when the process is killed. Nothing goes to the disk for each file.
   A boot that finds the mark set, of this firmware, lists that file in
   TAGCACHE_FILE_SKIPPED, by its path's hash, size and time, at once if the
   crash record it logged is the database thread's; else only at the second
   boot in a row that ended in its reading (strikes), as a user's reset can
   come while a sound file is read. The scans leave a listed file out until
   it changes, or the firmware does, whose parsers may read it by then. The
   marked file's reading returning, a boot ending outside a reading, or a
   power-off, which the memory doesn't keep, starts the count again. */
#define TAGCACHE_FILE_SKIPPED "database_skipped.tcd"
#define SCAN_MARK_MAGIC       0x4b4d5752 /* "RWMK" */
#define SCAN_SKIP_MAGIC       0x4b535752 /* "RWSK" */
#define SCAN_MARK_COPIES      3
#define SCAN_SKIP_MAX         32 /* the oldest goes for one more */

struct scan_file
{
    uint32_t hash[2];   /* itunesdb_path_hash() */
    uint32_t size;
    uint32_t mtime;
};

struct scan_mark
{
    uint32_t magic;
    struct scan_file file;
    uint32_t afmt;
    uint32_t firmware;  /* scan_firmware() */
    uint32_t strikes;   /* boots in a row that ended in its reading */
    uint32_t sum;       /* crc_32() of the fields before it */
};

struct scan_skip_header
{
    uint32_t magic;
    uint32_t firmware;  /* crc_32() of rbversion */
    uint32_t count;
};

static struct scan_file scan_skips[SCAN_SKIP_MAX];
static int scan_skip_count;
/* the file whose reading the last boot ended in, once: its next is the
   second strike */
static struct scan_file scan_suspect;
static bool scan_suspect_set, scan_reading_suspect;
#ifdef SIMULATOR
#define SCAN_MARK_SIM_FILE "database_mark.sim"
static int scan_mark_fd = -1;
#elif defined(HAVE_PANIC_RECORD)
static struct scan_mark *scan_mark_area; /* uncached, NULL for none */
#endif

static void scan_mark_put(const struct scan_mark *m)
{
#ifdef SIMULATOR
    if (scan_mark_fd >= 0 && lseek(scan_mark_fd, 0, SEEK_SET) == 0)
        write(scan_mark_fd, m, sizeof(*m));
#elif defined(HAVE_PANIC_RECORD)
    for (int i = 0; scan_mark_area && i < SCAN_MARK_COPIES; i++)
        scan_mark_area[i] = *m;
#else
    (void)m;
#endif
}

/* the mark the last boot left, if it is whole */
static bool scan_mark_get(struct scan_mark *m)
{
#ifdef SIMULATOR
    if (scan_mark_fd < 0 || lseek(scan_mark_fd, 0, SEEK_SET) != 0
        || read(scan_mark_fd, m, sizeof(*m)) != sizeof(*m))
        return false;
#elif defined(HAVE_PANIC_RECORD)
    if (!scan_mark_area)
        return false;
    const uint32_t *a = (const uint32_t *)&scan_mark_area[0];
    const uint32_t *b = (const uint32_t *)&scan_mark_area[1];
    const uint32_t *c = (const uint32_t *)&scan_mark_area[2];
    uint32_t *out = (uint32_t *)m;
    for (unsigned int i = 0; i < sizeof(*m) / sizeof(*out); i++)
        out[i] = (a[i] & b[i]) | (a[i] & c[i]) | (b[i] & c[i]);
#else
    (void)m;
    return false;
#endif
    return m->magic == SCAN_MARK_MAGIC
           && m->sum == crc_32(m, offsetof(struct scan_mark, sum), 0xffffffff);
}

static void scan_mark_clear(void)
{
    static const struct scan_mark none;
    scan_mark_put(&none);
}

static uint32_t scan_firmware(void)
{
    return crc_32(rbversion, strlen(rbversion), 0xffffffff);
}

static void scan_skips_write(void)
{
    if (scan_skip_count == 0)
    {
        remove_db_file(TAGCACHE_FILE_SKIPPED);
        return;
    }
    const struct scan_skip_header h = {
        SCAN_SKIP_MAGIC, scan_firmware(), scan_skip_count
    };
    const ssize_t size = scan_skip_count * sizeof(scan_skips[0]);
    const int fd = open_db_fd(TAGCACHE_FILE_SKIPPED,
                              O_WRONLY | O_CREAT | O_TRUNC);
    if (fd < 0)
        return;
    const bool written = write(fd, &h, sizeof(h)) == sizeof(h)
                         && write(fd, scan_skips, size) == size;
    if (close(fd) < 0 || !written)
        health_note("scan: list of the files left out not written");
}

/* At boot, before the database's thread: the files left out, and the mark
   the last boot left as it ended in the reading of a file's tags */
static void scan_guard_boot(void)
{
    struct scan_skip_header h;
    int fd = open_db_fd(TAGCACHE_FILE_SKIPPED, O_RDONLY);
    if (fd >= 0)
    {
        const bool whole = read(fd, &h, sizeof(h)) == sizeof(h)
            && h.magic == SCAN_SKIP_MAGIC && h.count <= SCAN_SKIP_MAX
            && read(fd, scan_skips, h.count * sizeof(scan_skips[0]))
               == (ssize_t)(h.count * sizeof(scan_skips[0]));
        close(fd);
        if (whole && h.firmware == scan_firmware())
            scan_skip_count = h.count;
        else
        {
            if (whole)
                health_note("scan: %lu files left out are read again, by"
                            " another firmware", (unsigned long)h.count);
            remove_db_file(TAGCACHE_FILE_SKIPPED);
        }
    }

#ifdef SIMULATOR
    scan_mark_fd = open_db_fd(SCAN_MARK_SIM_FILE, O_RDWR | O_CREAT);
#elif defined(HAVE_PANIC_RECORD)
    size_t room;
    void *spare = panic_record_spare(&room);
    if (room >= SCAN_MARK_COPIES * sizeof(struct scan_mark))
        scan_mark_area = spare;
#endif
    struct scan_mark m;
    if (!scan_mark_get(&m))
        return;
    scan_mark_clear();
    if (m.firmware != scan_firmware())
        return; /* another firmware's parsers */
    const char *what = m.afmt < AFMT_NUM_CODECS ? audio_formats[m.afmt].label
                                                : "?";
    const char *thread = crash_log_boot_thread();
    const bool crashed = thread && !strcmp(thread, tagcache_thread_name);
    if (!crashed && m.strikes < 2)
    {
        scan_suspect = m.file;
        scan_suspect_set = true;
        health_note("scan: %s file of %lu bytes: reading its tags didn't end"
                    " at the last boot (%s); left out if it happens again",
                    what, (unsigned long)m.file.size,
                    thread ? "another thread's crash" : "a reset");
        return;
    }
    int i = 0;
    while (i < scan_skip_count
           && memcmp(&scan_skips[i], &m.file, sizeof(m.file)))
        i++;
    if (i == scan_skip_count)
    {
        if (scan_skip_count == SCAN_SKIP_MAX)
            memmove(&scan_skips[0], &scan_skips[1],
                    --scan_skip_count * sizeof(scan_skips[0]));
        scan_skips[scan_skip_count++] = m.file;
    }
    scan_skips_write();
    health_note("scan: %s file of %lu bytes left out until it changes:"
                " reading its tags %s", what, (unsigned long)m.file.size,
                crashed ? "crashed the database's thread"
                        : "didn't end at the last two boots");
}

/* Before a file's tags are read in the scan: false if the file is left out;
   else its reading marked until scan_guard_end() */
static bool scan_guard_begin(uint64_t hash, int afmt, off_t size,
                             unsigned long mtime)
{
    struct scan_mark m = {
        .magic = SCAN_MARK_MAGIC,
        .file = { { hash, hash >> 32 }, size, mtime },
        .afmt = afmt,
    };
    for (int i = 0; i < scan_skip_count; i++)
    {
        if (scan_skips[i].hash[0] != m.file.hash[0]
            || scan_skips[i].hash[1] != m.file.hash[1])
            continue;
        if (scan_skips[i].size == m.file.size
            && scan_skips[i].mtime == m.file.mtime)
        {
            health_note("scan: %s file of %lu bytes left out, as reading its"
                        " tags didn't end at an earlier boot",
                        audio_formats[afmt].label, (unsigned long)size);
            return false;
        }
        /* changed since: read again, as any file; the rest in their order,
           the oldest first */
        memmove(&scan_skips[i], &scan_skips[i + 1],
                (--scan_skip_count - i) * sizeof(scan_skips[0]));
        scan_skips_write();
        break;
    }
    scan_reading_suspect = scan_suspect_set
        && !memcmp(&m.file, &scan_suspect, sizeof(m.file));
    m.firmware = scan_firmware();
    m.strikes = scan_reading_suspect ? 2 : 1;
    m.sum = crc_32(&m, offsetof(struct scan_mark, sum), 0xffffffff);
    scan_mark_put(&m);
    return true;
}

static void scan_guard_end(void)
{
    scan_mark_clear();
    /* it returned this time */
    if (scan_reading_suspect)
        scan_suspect_set = scan_reading_suspect = false;
}

/* The compilation mark of a song outside Finder's folder the database had
   before the marks were read, from its tags, once (compilations_due): in
   its entry where it is, on the disk and in memory, if it has one. id3 is
   the scan's room for the tags */
static void compilation_read(int idx_id, const char *path, int afmt,
                             struct mp3entry *id3, off_t size,
                             unsigned long mtime)
{
    if (!compilations_due || itunesdb_synced_path(path))
        return;
    /* the check's bar steps by the songs whose tags it reads */
    if (scan_outside)
    {
        if (!outside_counted)
            count_outside();
        import_done++;
    }
    if (!scan_guard_begin(itunesdb_path_hash(path), afmt, size, mtime))
        return;
    const bool got = get_metadata_afmt(id3, -1, path, afmt,
                                       METADATA_EXCLUDE_ID3_PATH);
    scan_guard_end();
    if (!got || !id3->compilation)
        return;
    struct master_header mh;
    struct index_entry idx;
    const int fd = open_master_fd(&mh, true);
    if (fd < 0)
        return;
    if (get_index(fd, idx_id, &idx, false) && !(idx.flag & FLAG_COMPILATION))
    {
        idx.flag |= FLAG_COMPILATION;
        if (write_index(fd, idx_id, &idx))
        {
#ifdef HAVE_TC_RAMCACHE
            uint8_t *kind = ram_kinds_byte(idx_id);
            if (kind)
                *kind |= RAM_KIND_COMPILATION;
            /* by the songs' marks until the table of albums is made again */
            compilation_albums = false;
#endif
            compilations_found++;
        }
    }
    close(fd);
}
#endif

static void NO_INLINE add_tagcache(char *path, unsigned long mtime,
                                   off_t size)
{
    #define ADD_TAG(entry, tag, data) \
        /* Adding tag */                              \
        entry.tag_length[tag] = check_if_empty(data); \
        entry.tag_offset[tag] = offset;               \
        offset += entry.tag_length[tag]

    struct mp3entry id3;
    struct temp_file_entry entry;
    bool ret;
    int idx_id = -1;
    char tracknumfix[3];
    int offset = 0;
    int path_length = strlen(path);
    bool has_artist;

    DB_LOG("file", path);

    if (cachefd < 0 && !scan_outside)
        return ;

    /* Check for overlength file path. */
    if (path_length > MAX_PATH || path_length > TAG_MAXLEN)
    {
        /* Path can't be shortened. */
        logf("Too long path: %s", path);
        DB_LOG("error", "path too long");
        return ;
    }

    /* Check if the file is supported. */
    int afmt = probe_file_format(path);
    if (afmt == AFMT_UNKNOWN)
        return;
    if (import_phase == TAGCACHE_IMPORT_SCANNING)
        import_done++;

#ifndef __PCTOOL__
    /* by which each table below finds it */
    const uint64_t hash = itunesdb_path_hash(path);
#endif

    /* Check if the file is already cached. */
#if defined(HAVE_TC_RAMCACHE) && defined(HAVE_DIRCACHE)
    idx_id = find_entry_ram_hash(path, &hash);
#endif

    /* Be sure the entry doesn't exist. */
    uint32_t known_mtime = 0;
    bool timed = false;
#ifndef __PCTOOL__
    if (idx_id < 0)
        idx_id = find_known_file(path, hash, &known_mtime, &timed);
    int masterfd = build_masterfd;
#else
    if (filenametag_fd >= 0 && idx_id < 0)
        idx_id = find_entry_disk(path, false);
    int masterfd = -1;
#endif

    /* Check if file has been modified. */
#ifndef __PCTOOL__
    /* the entry it had, on the disk and with its newest statistics, which
       the new one takes over (carry_numbers()) */
    struct index_entry known_disk, known_numbers;
#endif
    if (idx_id >= 0)
    {
        struct index_entry idx;

        /* TODO: Mark that the index exists (for fast reverse scan) */
        //found_idx[idx_id/8] |= idx_id%8;

        if (!timed)
        {
            if (!get_index(masterfd, idx_id, &idx, true))
            {
                logf("failed to retrieve index entry");
                DB_LOG("error", "failed to retrieve index entry");
                check_failed();
                return ;
            }
            known_mtime = idx.tag_seek[tag_mtime];
        }

        if ((unsigned long)known_mtime == mtime)
        {
            /* No changes to file. */
#ifndef __PCTOOL__
            /* but to its tags in iTunesDB, as another program than Finder
               makes, which a stock iPod shows: added again with them if
               the database's differ */
            if (!itunesdb_has_record(hash)
                || !retag_differs(idx_id, masterfd, hash, &id3))
#endif
            {
#ifndef __PCTOOL__
                compilation_read(idx_id, path, afmt, &id3, size, mtime);
#endif
                return ;
            }
            logf("Re-tagging: %s", path);
            DB_LOG("info", "re-tagging");
        }
        else
        {
            /* Metadata might have been changed. */
            logf("Re-adding: %s", path);
            DB_LOG("info", "re-adding");
        }
#ifndef __PCTOOL__
        /* the old entry goes as the commit takes the new one
           (replaced_note()), its statistics with the new one */
        if (!get_index(masterfd, idx_id, &known_disk, false)
            || !get_index(masterfd, idx_id, &known_numbers, true))
        {
            logf("failed to retrieve index entry");
            DB_LOG("error", "failed to retrieve index entry");
            check_failed();
            return ;
        }
#else
        /* Delete the entry. */
        if (!delete_entry(idx_id))
        {
            logf("delete_entry failed: %d", idx_id);
            DB_LOG("error", "delete entry failed");
            return ;
        }
#endif
    }

#ifndef __PCTOOL__
    /* the check outside Finder's folder steps its bar by the songs whose tags
       it reads: new, or changed */
    if (scan_outside)
    {
        if (!outside_counted)
            count_outside();
        import_done++;
    }
#endif

    /*memset(&id3, 0, sizeof(struct mp3entry)); -- get_metadata does this for us */
    memset(&entry, 0, sizeof(struct temp_file_entry));
    memset(&tracknumfix, 0, sizeof(tracknumfix));
    int metadata_flags = METADATA_EXCLUDE_ID3_PATH;
#ifdef TAGCACHE_SORT_FIELDS
    /* the Sort fields of Finder's songs are iTunesDB's: those of the others
       are their tags' */
    const bool sort_fields = !itunesdb_synced_path(path);
    if (sort_fields)
        metadata_flags |= METADATA_SORT_FIELDS;
#endif
    long date = 0, added = 0;
    bool finder = false;
#ifndef __PCTOOL__
    /* what iTunesDB says of a file Finder added, as a stock iPod has it */
    struct tagcache_runtime itdb_rt = { 0 };
    ret = itunesdb_get_metadata(hash, &id3, &itdb_rt, &date, &added);
    finder = ret;
    if (!ret)
    {
        if (!scan_guard_begin(hash, afmt, size, mtime))
            return;
#ifdef TAGCACHE_READ_WATCH
        ret = read_song_tags(&id3, path, afmt, metadata_flags);
#else
        ret = get_metadata_afmt(&id3, -1, path, afmt, metadata_flags);
        if (!ret)
            check_failed(); /* none can tell what failed */
#endif
        scan_guard_end();
    }
#else
    (void)size;
    ret = get_metadata_afmt(&id3, -1, path, afmt, metadata_flags);
#endif

    if (!ret)
    {
        logf("get_metadata failed: %s", path);
        DB_LOG("error", "get_metadata failed");
        return ;
    }

    logf("-> %s", path);
#if !defined(__PCTOOL__) && defined(ITUNESDB_HAVE_ART)
    /* where its picture is, for the covers made after the scan, which then
       needn't read its tags again: of the imports Updating Library shows,
       whose end lets them go */
    if (!finder && import_phase != TAGCACHE_IMPORT_NONE)
        itunesdb_scan_song(path, mtime, &id3);
#endif

    if (id3.tracknum < 0)              /* Track number missing? */
    {
        id3.tracknum = -1;
    }

    if (id3.compilation)
        entry.flag |= FLAG_COMPILATION;

    /* Numeric tags */
    long year = id3.year;
    if (!finder)
        tagcache_song_date(&year, &date, id3.year_string);
    entry.tag_offset[tag_year] = year;
    entry.tag_offset[tag_date] = date;
    entry.tag_offset[tag_dateadded] = added;
    entry.tag_offset[tag_discnumber] = id3.discnum;
    entry.tag_offset[tag_tracknumber] = id3.tracknum;
    entry.tag_offset[tag_length] = id3.length;
    entry.tag_offset[tag_bitrate] = id3.bitrate;
    entry.tag_offset[tag_mtime] = mtime;
#ifndef __PCTOOL__
    /* and its counts, which the import would otherwise write to each new
       entry on the disk after the commit */
    entry.tag_offset[tag_playcount] = itdb_rt.playcount;
    entry.tag_offset[tag_rating] = itdb_rt.rating;
    if (itdb_rt.playcount || itdb_rt.rating)
        entry.flag |= FLAG_DIRTYNUM;
    restore_apply(hash, &entry);
    /* never the record's counts for a song the database has: its own, with
       the plays and the rating the computer hasn't had yet. Only if it's the
       same song: by iTunesDB's dbid for a Finder song the last sync had
       there, else, as before, if it's as long (build_numeric_indices()'s
       rule for the same path); another song there starts as new */
    if (idx_id >= 0)
    {
        const int same = itunesdb_synced_path(path) ? itunesdb_same_song(hash)
                                                    : -1;
        if (same > 0
            || (same < 0 && known_numbers.tag_seek[tag_length]
                            == entry.tag_offset[tag_length]))
            carry_numbers(&entry, &known_numbers);
    }
#endif

    /* String tags. */
    has_artist = id3.artist != NULL
        && strlen(id3.artist) > 0;
    /* an album without an album artist is its track's artist's, as on a stock
       iPod: Cover Flow tells albums apart by name and album artist */
    const bool albumartist_is_artist = has_artist
        && (id3.albumartist == NULL || !strlen(id3.albumartist));
    if (albumartist_is_artist)
        id3.albumartist = id3.artist;

    ADD_TAG(entry, tag_filename, &path);
    ADD_TAG(entry, tag_title, &id3.title);
    ADD_TAG(entry, tag_artist, &id3.artist);
    ADD_TAG(entry, tag_album, &id3.album);
    ADD_TAG(entry, tag_genre, &id3.genre_string);
    ADD_TAG(entry, tag_composer, &id3.composer);
    ADD_TAG(entry, tag_comment, &id3.comment);
    ADD_TAG(entry, tag_albumartist, &id3.albumartist);
    if (has_artist)
    {
        ADD_TAG(entry, tag_virt_canonicalartist, &id3.artist);
    }
    else
    {
        ADD_TAG(entry, tag_virt_canonicalartist, &id3.albumartist);
    }
    ADD_TAG(entry, tag_grouping, &id3.grouping);
    entry.data_length = offset;

    /* the check outside Finder's folder makes the file with its first */
    if (cachefd < 0 && !open_scan_temp())
        return;
#ifndef __PCTOOL__
    if (idx_id >= 0 && !replaced_note(idx_id, &known_disk))
        return;
    /* a Finder song's tags are iTunesDB's, as on a stock iPod: those of its
       file, which changed, until an import compares them */
    if (idx_id >= 0 && !finder && itunesdb_synced_path(path))
        itunesdb_tags_forget(path);
#endif
#ifdef TAGCACHE_SORT_FIELDS
    if (sort_fields)
        sort_scan_song(&id3, has_artist, albumartist_is_artist);
#endif

    /* Write the header */
    scan_put(&entry, sizeof(struct temp_file_entry));

    /* And tags also... Correct order is critical */
    write_item(path);
    write_item(id3.title);
    write_item(id3.artist);
    write_item(id3.album);
    write_item(id3.genre_string);
    write_item(id3.composer);
    write_item(id3.comment);
    write_item(id3.albumartist);
    if (has_artist)
    {
        write_item(id3.artist);
    }
    else
    {
        write_item(id3.albumartist);
    }
    write_item(id3.grouping);

    total_entry_count++;

    #undef ADD_TAG
}
#endif /*!defined(PLUGIN)*/


/* the crc of a name in lower case, in one call rather than one for each
   character: by which the commit finds a name again, and its Sort field */
static unsigned name_crc(const char *str)
{
    static char lower[TAG_MAXLEN + 1];
    int i;
    for (i = 0; str[i] != '\0' && i < TAG_MAXLEN; i++)
        lower[i] = tolower(str[i]);
    return crc_32(lower, i, 0xffffffff);
}

#ifdef TAGCACHE_SORT_FIELDS
/* The Sort fields, the names that names sort by as Music has them, while a
   commit loads them: from the files of Finder's, of the files' tags kept and
   of those the scan just found, in this order of precedence. At the end of
   the commit's buffer, below the master file, sorted to be looked up by tag
   and crc. */
enum { SORT_FROM_FINDER, SORT_FROM_SCAN, SORT_FROM_FILES };
struct sort_pair {
    uint32_t crc;       /* of the name, name_crc()'s */
    const char *name;
    const char *value;
    uint8_t tag;
    uint8_t from;
    bool used;          /* its name is still one of its tag's */
};
static struct sort_pair *sort_pairs;
static long sort_pair_count;
static size_t sort_values_size;  /* of their Sort fields, for the buffer */
static uint32_t sort_finder_crc; /* of Finder's file, the commit's order mark's */
static bool sort_files_kept;     /* those of files' tags were read */
static int sort_build_tag = -1;  /* the tag build_index() puts in, or -1 */

/* the value of the name for the tag the commit builds, NULL for none */
static const char *sort_value(unsigned crc, const char *name)
{
    long lo = 0, hi = sort_pair_count;
    while (lo < hi)
    {
        const long mid = (lo + hi) / 2;
        const struct sort_pair *p = &sort_pairs[mid];
        if (p->tag < sort_build_tag || (p->tag == sort_build_tag && p->crc < crc))
            lo = mid + 1;
        else
            hi = mid;
    }
    const char *value = NULL;
    for (; lo < sort_pair_count && sort_pairs[lo].tag == sort_build_tag
           && sort_pairs[lo].crc == crc; lo++)
    {
        if (strcasecmp(sort_pairs[lo].name, name))
            continue;
        sort_pairs[lo].used = true;
        if (!value)
            value = sort_pairs[lo].value;
    }
    return value;
}

/* the place of a tag among those of Quick Scroll's letters, -1 for one of
   no list's */
static int initial_slot(int tag)
{
    for (size_t i = 0; i < INITIAL_TAGS; i++)
    {
        if (initial_tags[i] == tag)
            return i;
    }
    return -1;
}

/* The commit writes a name of the tag of that slot at seek, its letter that,
   0 for none: noted if it's another than the one before. In the last room
   left, that the letters from there on aren't known. */
static void initial_note(int slot, int32_t seek, ucschar_t letter)
{
    const int n = initials.count[slot];
    if (letter > 0xffff)
        letter = 0; /* beyond what's noted */
    if (n == INITIALS_PER_TAG || (n > 0 && initials.letter[slot][n - 1] == letter))
        return;
    initials.seek[slot][n] = seek;
    initials.letter[slot][n] = n == INITIALS_PER_TAG - 1 ? 0 : letter;
    initials.count[slot] = n + 1;
}
#endif /* TAGCACHE_SORT_FIELDS */

static bool tempbuf_insert(char *str, int id, int idx_id, bool unique)
{
    struct tempbuf_searchidx *index = (struct tempbuf_searchidx *)tempbuf;
    int len = strlen(str)+1;
    int i;
    unsigned *crcbuf = (unsigned *)&tempbuf[tempbuf_size-4];
    const unsigned crc32 = name_crc(str);

    if (unique)
    {
        /* Check if the crc does not exist -> entry does not exist for sure. */
        for (i = crc_heads[crc32 & crc_mask]; i >= 0; i = crc_next[i])
        {
            if (crcbuf[-i] != crc32)
                continue;

            if (!strcasecmp(str, index[i].str))
            {
                if (id < 0 || id >= lookup_buffer_depth)
                {
                    logf("lookup buf overf.: %d", id);
                    return false;
                }

                lookup[id] = &index[i];
                return true;
            }
        }
    }

    /* Insert to CRC buffer. */
    crcbuf[-tempbufidx] = crc32;
    tempbuf_left -= 4;

    /* Insert it to the buffer. */
    tempbuf_left -= len;
    if (tempbuf_left - 4 < 0 || tempbufidx >= commit_entry_count)
    {
        logf("temp buf error rem: %ld idx: %ld / %ld",
             tempbuf_left, tempbufidx, commit_entry_count-1);
        return false;
    }
    if (id >= lookup_buffer_depth)
    {
        logf("lookup buf overf. #2: %d", id);
        return false;
    }

    if (id >= 0)
    {
        lookup[id] = &index[tempbufidx];
        index[tempbufidx].idlist.id = id;
    }
    else
        index[tempbufidx].idlist.id = -1;

    index[tempbufidx].idlist.next = NULL;
    index[tempbufidx].idx_id = idx_id;
    index[tempbufidx].seek = -1;
    index[tempbufidx].str = &tempbuf[tempbuf_pos];
    memcpy(index[tempbufidx].str, str, len);
    tempbuf_pos += len;

    /* what it sorts by: its Sort field, copied after it, as Music takes
       one, with its article; or itself without its own */
    const char *key;
    if (!strcmp(str, UNTAGGED))
    {
        key = index[tempbufidx].str;
        index[tempbufidx].group = GROUP_UNTAGGED;
    }
    else
    {
        bool article = true;
        key = index[tempbufidx].str;
#ifdef TAGCACHE_SORT_FIELDS
        const char *value = sort_build_tag >= 0 ? sort_value(crc32, str) : NULL;
        const int value_len = value ? (int)strlen(value) + 1 : 0;
        if (value && tempbuf_left - value_len - 4 >= 0)
        {
            key = memcpy(&tempbuf[tempbuf_pos], value, value_len);
            tempbuf_pos += value_len;
            tempbuf_left -= value_len;
            article = false;
        }
#endif
        key = sortkey_start(key, article);
        index[tempbufidx].group = 1 + sortkey_group_with(key, commit_first);
    }
    index[tempbufidx].key = key - index[tempbufidx].str;
    crc_next[tempbufidx] = crc_heads[crc32 & crc_mask];
    crc_heads[crc32 & crc_mask] = tempbufidx;
    tempbufidx++;

    return true;
}

/* by the rules of sortkey.c, <Untagged> first */
static int compare(const void *p1, const void *p2)
{
    do_timed_yield();

    const struct tempbuf_searchidx *e1 = p1, *e2 = p2;
    if (e1->group != e2->group)
        return e1->group < e2->group ? -1 : 1;
    if (e1->group == GROUP_UNTAGGED)
        return 0;
    const int d = sortkey_compare_from_with(e1->str + e1->key,
                                            e2->str + e2->key, commit_first);
    return d ? d : strcmp(e1->str, e2->str);
}

/* The old entries, the first old_n, came in sorted from the old tag file:
   the new ones are sorted alone and merged in. Sorting all again was the
   largest part of a commit. False when the old ones aren't sorted. */
static bool merge_sorted(struct tempbuf_searchidx *index, long old_n)
{
    long new_n = tempbufidx - old_n;
    if (old_n == 0)
        return false;
    for (long i = 1; i < old_n; i++)
    {
        if (compare(&index[i - 1], &index[i]) > 0)
            return false;
    }
    if (new_n <= 0)
        return true;

    long pos = tempbuf_pos, left = tempbuf_left;
    ALIGN_BUFFER(pos, left, alignof(struct tempbuf_searchidx));
    if (left < (long)(new_n * sizeof(*index)))
        return false;
    struct tempbuf_searchidx *added = (struct tempbuf_searchidx *)&tempbuf[pos];

    qsort(&index[old_n], new_n, sizeof(*index), compare);
    memcpy(added, &index[old_n], new_n * sizeof(*index));
    /* from the end, an old one before a new one it equals */
    long i = old_n - 1, j = new_n - 1, k = tempbufidx - 1;
    while (j >= 0)
    {
        if (i >= 0 && compare(&index[i], &added[j]) > 0)
            index[k--] = index[i--];
        else
            index[k--] = added[j--];
    }
    return true;
}

static int tempbuf_sort(int fd, long old_n)
{
    struct tempbuf_searchidx *index = (struct tempbuf_searchidx *)tempbuf;
    struct tagfile_entry fe;
    int i;
    int length;

    /* Generate reverse lookup entries. */
    for (i = 0; i < lookup_buffer_depth; i++)
    {
        struct tempbuf_id_list *idlist;

        if (!lookup[i])
            continue;

        if (lookup[i]->idlist.id == i)
            continue;

        ALIGN_BUFFER(tempbuf_pos, tempbuf_left, alignof(struct tempbuf_id_list));
        tempbuf_left -= sizeof(struct tempbuf_id_list);
        if (tempbuf_left < 0)
            return -1;

        /* after the head: the order doesn't matter, and walking to the end
           was quadratic */
        struct tempbuf_id_list *head = &lookup[i]->idlist;
        idlist = (struct tempbuf_id_list *)&tempbuf[tempbuf_pos];
        tempbuf_pos += sizeof(struct tempbuf_id_list);
        idlist->id = i;
        idlist->next = head->next;
        head->next = idlist;

        do_timed_yield();
    }

    if (!merge_sorted(index, old_n))
        qsort(index, tempbufidx, sizeof(struct tempbuf_searchidx), compare);
    memset(lookup, 0, lookup_buffer_depth * sizeof(struct tempbuf_searchidx **));

#ifdef TAGCACHE_SORT_FIELDS
    const int initials_of = initial_slot(sort_build_tag);
    if (initials_of >= 0)
        initials.count[initials_of] = 0;
    /* Han first, as for Chinese and Japanese: each ideograph a letter of its
       own, which took all the room from the alphabets after them. 40 of them,
       about what an English menu left Han in a mixed library, then none for
       the rest, so the alphabets after them keep their letters */
    const bool han_first = commit_first & SORTKEY_FIRST(SORTKEY_ALPHABET_HAN);
    int han_letters = 0;
    ucschar_t han_last = 0;
#endif
    off_t pos = lseek(fd, 0, SEEK_CUR);
    tagfile_wbuf_used = 0;
    for (i = 0; i < tempbufidx; i++)
    {
        struct tempbuf_id_list *idlist = &index[i].idlist;

        /* Fix the lookup list. */
        while (idlist != NULL)
        {
            if (idlist->id >= 0)
                lookup[idlist->id] = &index[i];
            idlist = idlist->next;
        }

        index[i].seek = pos;
#ifdef TAGCACHE_SORT_FIELDS
        if (initials_of >= 0)
        {
            ucschar_t letter = index[i].group == GROUP_UNTAGGED ? 0
                               : sortkey_initial(index[i].str + index[i].key);
            if (han_first && sortkey_alphabet_of(letter) == SORTKEY_ALPHABET_HAN)
            {
                if (letter != han_last)
                    han_letters++;
                han_last = letter;
                if (han_letters > INITIALS_HAN_FIRST)
                    letter = 0;
            }
            initial_note(initials_of, pos, letter);
        }
#endif
        length = strlen(index[i].str) + 1;
        fe.tag_length = length;
        fe.idx_id = index[i].idx_id;

        /* Check the chunk alignment. */
        if ((fe.tag_length + sizeof(struct tagfile_entry))
            % TAGFILE_ENTRY_CHUNK_LENGTH)
        {
            fe.tag_length += TAGFILE_ENTRY_CHUNK_LENGTH -
                ((fe.tag_length + sizeof(struct tagfile_entry))
                 % TAGFILE_ENTRY_CHUNK_LENGTH);
        }
        pos += sizeof(struct tagfile_entry) + fe.tag_length;

        struct tagfile_entry e = fe;
        swap_tagfile_entry(&e);
        if (!tagfile_wbuf_put(fd, &e, sizeof(e)))
        {
            logf("tempbuf_sort: write error #1");
            return -1;
        }

        if (!tagfile_wbuf_put(fd, index[i].str, length))
        {
            logf("tempbuf_sort: write error #2");
            return -2;
        }

        /* Write some padding. */
        if (fe.tag_length - length > 0)
            tagfile_wbuf_put(fd, "XXXXXXXX", fe.tag_length - length);

        do_timed_yield();
    }

    if (!tagfile_wbuf_flush(fd))
    {
        logf("tempbuf_sort: write error #3");
        return -3;
    }

    return i;
}

inline static struct tempbuf_searchidx* tempbuf_locate(int id)
{
    if (id < 0 || id >= lookup_buffer_depth)
        return NULL;

    return lookup[id];
}


inline static int tempbuf_find_location(int id)
{
    struct tempbuf_searchidx *entry;

    entry = tempbuf_locate(id);
    if (entry == NULL)
        return -1;

    return entry->seek;
}

/* Files read in order go through this, a block at a time: a read() for
   each part of each entry cost the iPod about as much for a few bytes as
   for a few KB. The temporary file of a commit took 2 s for 1200 new songs,
   loading the database into memory 1.7 s for 5700 songs. */
struct bufread {
    int fd;
    off_t pos;  /* of buf[0] in the file */
    int len;    /* bytes in buf */
    off_t at;   /* where the next read starts */
    char *buf;
    int size;
};

static char tmpr_buf[16384] STORAGE_ALIGN_ATTR;
static char tagr_buf[16384] STORAGE_ALIGN_ATTR;
static struct bufread tmpr; /* the temporary file in a commit */
static struct bufread tagr; /* a tag file */

static void br_start(struct bufread *br, int fd, off_t at, char *buf,
                     int size)
{
    br->fd = fd;
    br->pos = br->len = 0;
    br->at = at;
    br->buf = buf;
    br->size = size;
}

static ssize_t br_read(struct bufread *br, void *data, size_t len)
{
    size_t done = 0;
    while (done < len)
    {
        if (br->at < br->pos || br->at >= br->pos + br->len)
        {
            br->pos = br->at & ~(off_t)2047;
            br->len = 0;
            if (lseek(br->fd, br->pos, SEEK_SET) != br->pos)
                break;
            ssize_t n = read(br->fd, br->buf, br->size);
            if (n <= br->at - br->pos)
                break;
            br->len = n;
        }
        size_t n = MIN(len - done, (size_t)(br->pos + br->len - br->at));
        memcpy((char *)data + done, br->buf + (br->at - br->pos), n);
        done += n;
        br->at += n;
    }
    return done;
}

static void tmpr_start(int fd, off_t at)
{
    br_start(&tmpr, fd, at, tmpr_buf, sizeof(tmpr_buf));
}

static ssize_t tmpr_read(void *data, size_t len)
{
    return br_read(&tmpr, data, len);
}

/* tag files from where open_tag_fd() left them */
static void tagr_start(int fd)
{
    br_start(&tagr, fd, sizeof(struct tagcache_header), tagr_buf,
             sizeof(tagr_buf));
}

static ssize_t tagr_read_entry(struct tagfile_entry *tfe)
{
    ssize_t ret = br_read(&tagr, tfe, sizeof(*tfe));
    if (ret == sizeof(*tfe) && tc_stat.econ)
        swap_tagfile_entry(tfe);
    return ret;
}

/* as read_tagfile_entry_and_tag() */
static enum e_read_errors tagr_read_entry_and_tag(struct tagfile_entry *tfe,
                                                  char *buf, int bufsz)
{
    if (tagr_read_entry(tfe) != sizeof(struct tagfile_entry))
        return e_ENTRY_SIZEMISMATCH;

    long tag_length = tfe->tag_length;
    if ((unsigned long)tag_length >= (unsigned long)bufsz)
        return e_TAG_TOOLONG;

    if (tag_length > 0 && br_read(&tagr, buf, tag_length) != tag_length)
        return e_TAG_SIZEMISMATCH;

    str_setlen(buf, tag_length);
    return (tag_length > 0 && *buf) ? e_SUCCESS : e_SUCCESS_LEN_ZERO;
}

/* the clock's time, in the scale of the times of plays, or 0 if it's before
   this firmware was built, as after the battery ran flat */
static long clock_time(void)
{
#if CONFIG_RTC && !defined(PLUGIN) && !defined(__PCTOOL__)
    struct tm *tm = get_time();
    if (valid_time(tm) && tm->tm_year + 1900 >= YEAR)
        return mktime(tm);
#endif
    return 0;
}

#define DATEADDED_MIN 978307200 /* 2001-01-01 */
/* The import goes on with the first build of the database, which a reset or
   USB cut short: the scan's file it left began the database
   (update_and_reload()). Its new songs are of that build, as without the
   cut, not new to a database there was: no commit id, the file's time. */
static bool commit_first_build;

/* The date added of a song the commit adds without one: the commit's time,
   now, if it's new to a database there was, so a copy's songs have one time;
   else its file's time, from 2001 to now; else 0 */
static long date_added(long mtime, bool new_song, long now)
{
    if (new_song && now)
        return now;
    if (mtime >= DATEADDED_MIN && (!now || mtime <= now))
        return mtime;
    return 0;
}

/* A deleted entry's statistics, for a new entry that matches it: the last of
   its matches in the database's order gives the counts */
static void resurrect_take(struct temp_file_entry *tfe,
                           const struct index_entry *idx)
{
    static const unsigned char tags[] = {
        tag_playcount, tag_rating, tag_playtime, tag_lastplayed, tag_commitid,
        tag_lastelapsed, tag_lastoffset
    };
    for (unsigned k = 0; k < ARRAYLEN(tags); k++)
        tfe->tag_offset[tags[k]] = idx->tag_seek[tags[k]];
    /* its tags changed, it keeps the date it was added */
    if (!tfe->tag_offset[tag_dateadded])
        tfe->tag_offset[tag_dateadded] = idx->tag_seek[tag_dateadded];
    logf("Entry resurrected");
}

/* Without room for the lists of resurrect_batch(): every deleted entry not
   resurrected yet against every new entry of the batch, yielding as it goes.
   Its time grows with the product of the two counts: thousands of each held
   the CPU past the hang catcher's 10 s without the yield. A safeguard only:
   commit()'s room check for the tags' indices leaves several times the
   lists' size. */
static void resurrect_compare_all(struct temp_file_entry *entrybuf, int count,
                                  long old_count)
{
    for (long i = 0; i < old_count && !USR_CANCEL; i++)
    {
        struct index_entry *idx = &commit_idx[i];

        /**
         * Skip unless the entry is marked as being deleted
         * or the data has already been resurrected.
         */
        if (!(idx->flag & FLAG_DELETED) || (idx->flag & FLAG_RESURRECTED))
            continue;

        /* Now try to match the entry. */
        /**
         * To succesfully match a song, the following conditions
         * must apply:
         *
         * For numeric fields: tag_length
         * - Full identical match is required
         *
         * If tag_filename matches, no further checking necessary.
         *
         * For string hashes: tag_artist, tag_album, tag_title
         * - All three of these must match
         */
        for (int j = 0; j < count; j++)
        {
            struct temp_file_entry *tfe = &entrybuf[j];

            if (!(j & 255))
                do_timed_yield();

            /* one with its own entry's statistics, or the old
               database's, keeps them */
            if (tfe->flag & FLAG_RESTORED)
                continue;

            /* Try to match numeric fields first. */
            if (tfe->tag_offset[tag_length] != idx->tag_seek[tag_length])
                continue;

            /* Now it's time to do the hash matching. */
            if (tfe->tag_offset[tag_filename] != idx->tag_seek[tag_filename])
            {
                int match_count = 0;

                /* No filename match, check if we can match two other tags. */
#define tmpdb_match(tag) \
    if (tfe->tag_offset[tag] == idx->tag_seek[tag]) \
        match_count++

                tmpdb_match(tag_artist);
                tmpdb_match(tag_album);
                tmpdb_match(tag_title);

                if (match_count < 3)
                {
                    /* Still no match found, give up. */
                    continue;
                }
            }

            resurrect_take(tfe, idx);

            /* Avoid processing this entry again. */
            idx->flag |= FLAG_RESURRECTED;
        }
    }
}

/* The deleted entries not resurrected yet, by their indices in commit_idx,
   in two lists of n each: by length, title and index, then by length, file
   name and index. A new entry looks up the deleted ones that match it, by
   the same length and file name or the same length, artist, album and title,
   instead of being compared with each. RESURRECT_MATCHED marks an index a
   new entry of the batch took from. */
#define RESURRECT_MATCHED 0x80000000u
static int resurrect_tag; /* the list's string, for the sort */

static int resurrect_cmp(const void *a, const void *b)
{
    const uint32_t ia = *(const uint32_t *)a, ib = *(const uint32_t *)b;
    const int32_t *sa = commit_idx[ia].tag_seek, *sb = commit_idx[ib].tag_seek;
    if (sa[tag_length] != sb[tag_length])
        return sa[tag_length] < sb[tag_length] ? -1 : 1;
    if (sa[resurrect_tag] != sb[resurrect_tag])
        return sa[resurrect_tag] < sb[resurrect_tag] ? -1 : 1;
    return ia < ib ? -1 : ia > ib;
}

/* where the run of that length and string begins in a list of n */
static long resurrect_find(const uint32_t *list, long n, int tag,
                           int32_t length, int32_t hash)
{
    long lo = 0, hi = n;
    while (lo < hi)
    {
        const long mid = lo + (hi - lo) / 2;
        const int32_t *s =
            commit_idx[list[mid] & ~RESURRECT_MATCHED].tag_seek;
        if (s[tag_length] < length
            || (s[tag_length] == length && s[tag] < hash))
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo;
}

/* the index at list[at] while the run goes on, else UINT32_MAX */
static uint32_t resurrect_at(const uint32_t *list, long n, long at, int tag,
                             int32_t length, int32_t hash)
{
    if (at >= n)
        return UINT32_MAX;
    const uint32_t i = list[at] & ~RESURRECT_MATCHED;
    const int32_t *s = commit_idx[i].tag_seek;
    return s[tag_length] == length && s[tag] == hash ? i : UINT32_MAX;
}

/* A batch's new entries, each taking from the deleted entries it matches in
   the database's order, as the comparison of every pair did. A deleted entry
   is resurrected after the batch, as that left the batch's other entries to
   take from it too, and none of the next batch's. */
static void resurrect_batch(struct temp_file_entry *entrybuf, int count,
                            uint32_t *lists, long n)
{
    uint32_t *by_title = lists, *by_name = lists + n;

    for (int j = 0; j < count && !USR_CANCEL; j++)
    {
        struct temp_file_entry *tfe = &entrybuf[j];

        if (!(j & 255))
            do_timed_yield();

        /* one with its own entry's statistics, or the old database's, keeps
           them */
        if (tfe->flag & FLAG_RESTORED)
            continue;

        const int32_t length = tfe->tag_offset[tag_length];
        const int32_t title = tfe->tag_offset[tag_title];
        const int32_t name = tfe->tag_offset[tag_filename];
        long t = resurrect_find(by_title, n, tag_title, length, title);
        long f = resurrect_find(by_name, n, tag_filename, length, name);
        /* the two runs merged by index, each index once */
        while (true)
        {
            const uint32_t at_title =
                resurrect_at(by_title, n, t, tag_title, length, title);
            const uint32_t at_name =
                resurrect_at(by_name, n, f, tag_filename, length, name);
            const uint32_t i = MIN(at_title, at_name);
            if (i == UINT32_MAX)
                break;

            const struct index_entry *idx = &commit_idx[i];
            const bool match = at_name == i
                || (idx->tag_seek[tag_artist] == tfe->tag_offset[tag_artist]
                    && idx->tag_seek[tag_album] == tfe->tag_offset[tag_album]);
            if (match && !(idx->flag & FLAG_RESURRECTED))
            {
                resurrect_take(tfe, idx);
                if (at_title == i)
                    by_title[t] |= RESURRECT_MATCHED;
                if (at_name == i)
                    by_name[f] |= RESURRECT_MATCHED;
            }
            if (at_title == i)
                t++;
            if (at_name == i)
                f++;
        }
    }

    for (long k = 0; k < 2 * n; k++)
    {
        if (lists[k] & RESURRECT_MATCHED)
        {
            lists[k] &= ~RESURRECT_MATCHED;
            commit_idx[lists[k]].flag |= FLAG_RESURRECTED;
        }
    }
}

static bool build_numeric_indices(struct tagcache_header *h, int tmpfd)
{
    const long old_count = commit_mh.tch.entry_count;
    const long now = clock_time();
    struct temp_file_entry *entrybuf = (struct temp_file_entry *)tempbuf;
    int max_entries;
    int entries_processed = 0;
    int i, j;

    /* the deleted entries whose statistics new ones may take, in their lists
       at the end of the buffer, if they leave at least half of it to the new
       entries */
    long resurrect_count = 0;
    for (i = 0; i < old_count; i++)
    {
        if ((commit_idx[i].flag & (FLAG_DELETED | FLAG_RESURRECTED))
            == FLAG_DELETED)
            resurrect_count++;
    }
    const size_t lists_size = resurrect_count * 2 * sizeof(uint32_t);
    uint32_t *lists = NULL;
    char *entries_end = tempbuf + tempbuf_size;
    if (resurrect_count > 0 && lists_size <= tempbuf_size / 2)
    {
        lists = (uint32_t *)ALIGN_DOWN(entries_end - lists_size, 4);
        entries_end = (char *)lists;
        long k = 0;
        for (i = 0; i < old_count; i++)
        {
            if ((commit_idx[i].flag & (FLAG_DELETED | FLAG_RESURRECTED))
                == FLAG_DELETED)
            {
                lists[k] = lists[resurrect_count + k] = i;
                k++;
            }
        }
        resurrect_tag = tag_title;
        qsort_yielding(lists, resurrect_count, sizeof(*lists), resurrect_cmp);
        resurrect_tag = tag_filename;
        qsort_yielding(lists + resurrect_count, resurrect_count,
                       sizeof(*lists), resurrect_cmp);
    }

    max_entries = (entries_end - tempbuf) / sizeof(struct temp_file_entry) - 1;

    logf("Building numeric indices...");
    tmpr_start(tmpfd, sizeof(struct tagcache_header));

    while (entries_processed < h->entry_count && !USR_CANCEL)
    {
        int count = MIN(h->entry_count - entries_processed, max_entries);

        /* Read in as many entries as possible. */
        for (i = 0; i < count; i++)
        {
            struct temp_file_entry *tfe = &entrybuf[i];
            int datastart;

            /* Read in numeric data. */
            if (tmpr_read(tfe, sizeof(struct temp_file_entry)) !=
                sizeof(struct temp_file_entry))
            {
                logf("read fail #1");
                return false;
            }

            datastart = tmpr.at;

            /**
             * Read string data from the following tags:
             * - tag_filename
             * - tag_artist
             * - tag_album
             * - tag_title
             *
             * A crc32 hash is calculated from the read data
             * and stored back to the data offset field kept in memory.
             */
#define tmpdb_read_string_tag(tag) \
    tmpr.at = datastart + tfe->tag_offset[tag]; \
    if ((unsigned long)tfe->tag_length[tag] >= (unsigned long)build_idx_bufsz) \
    { \
        logf("read fail: buffer overflow"); \
        return false; \
    } \
    \
    if (tmpr_read(build_idx_buf, tfe->tag_length[tag]) != \
        tfe->tag_length[tag]) \
    { \
        logf("read fail #2"); \
        return false; \
    } \
    str_setlen(build_idx_buf, tfe->tag_length[tag]); \
    \
    tfe->tag_offset[tag] = crc_32(build_idx_buf, strlen(build_idx_buf), 0xffffffff); \
    tmpr.at = datastart

            tmpdb_read_string_tag(tag_filename);
            tmpdb_read_string_tag(tag_artist);
            tmpdb_read_string_tag(tag_album);
            tmpdb_read_string_tag(tag_title);

            /* Seek to the end of the string data. */
            tmpr.at += tfe->data_length;
        }

        /* Check if we can resurrect some deleted runtime statistics data. */
        if (lists)
            resurrect_batch(entrybuf, count, lists, resurrect_count);
        else if (resurrect_count > 0)
            resurrect_compare_all(entrybuf, count, old_count);

        /* Commit the data to the index. */
        for (i = 0; i < count && !USR_CANCEL; i++)
        {
            struct index_entry *idx =
                &commit_idx[old_count + entries_processed + i];

            for (j = 0; j < TAG_COUNT; j++)
            {
                if (!TAGCACHE_IS_NUMERIC(j))
                    continue;

                idx->tag_seek[j] = entrybuf[i].tag_offset[j];
            }
            idx->flag = entrybuf[i].flag & ~FLAG_RESTORED;

            bool new_song = false;
            if (entrybuf[i].flag & FLAG_RESTORED)
                ; /* its commit id is the old database's, 0 too */
            else if (idx->tag_seek[tag_commitid])
            {
                /* Data has been resurrected. */
                idx->flag |= FLAG_DIRTYNUM;
            }
            else if (tc_stat.ready && current_tcmh.commitid > 0
                     && !commit_first_build)
            {
                idx->tag_seek[tag_commitid] = current_tcmh.commitid;
                idx->flag |= FLAG_DIRTYNUM;
                new_song = true;
            }
            if (!idx->tag_seek[tag_dateadded])
                idx->tag_seek[tag_dateadded] =
                    date_added(idx->tag_seek[tag_mtime], new_song, now);
        }

        entries_processed += count;
        logf("%d/%" PRId32 " entries processed", entries_processed, h->entry_count);
    }

    return true;
}

/**
 * Return values:
 *     > 0   success
 *    == 0   temporary failure
 *     < 0   fatal error
 */
static int build_index(int index_type, struct tagcache_header *h, int tmpfd)
{
    int i;
    struct tagcache_header tch;
    const long old_count = commit_mh.tch.entry_count;
    int fd = -1;
    bool error = false;
    long old_n = 0; /* entries from the old tag file, sorted */

    logf("Building index: %d", index_type);

    /* Check the number of entries we need to allocate ram for. */
    commit_entry_count = h->entry_count + 1 + old_count;

    /* Open the index file, which contains the tag names. A sorted one is
       only read: it is written anew. */
    fd = open_tag_fd(&tch, index_type, !TAGCACHE_IS_SORTED(index_type));
    if (fd >= 0)
    {
        logf("tch.datasize=%" PRId32, tch.datasize);
        lookup_buffer_depth = 1 +
        /* First part */ commit_entry_count +
        /* Second part */ (tch.datasize / TAGFILE_ENTRY_CHUNK_LENGTH);
    }
    else
    {
        lookup_buffer_depth = 1 +
        /* First part */ commit_entry_count +
        /* Second part */ 0;
    }

    logf("lookup_buffer_depth=%ld", lookup_buffer_depth);
    logf("commit_entry_count=%ld", commit_entry_count);

    /* Allocate buffer for all index entries from both old and new
     * tag files. */
    tempbufidx = 0;
    tempbuf_pos = commit_entry_count * sizeof(struct tempbuf_searchidx);

    /* Allocate lookup buffer. The first portion of commit_entry_count
     * contains the new tags in the temporary file and the second
     * part for locating entries already in the db.
     *
     *  New tags  Old tags
     * +---------+---------------------------+
     * |  index  | position/ENTRY_CHUNK_SIZE |  lookup buffer
     * +---------+---------------------------+
     *
     * Old tags are inserted to a temporary buffer with position:
     *     tempbuf_insert(position/ENTRY_CHUNK_SIZE, ...);
     * And new tags with index:
     *     tempbuf_insert(idx, ...);
     *
     * The buffer is sorted and written into tag file:
     *     tempbuf_sort(...);
     * leaving master index locations messed up.
     *
     * That is fixed using the lookup buffer for old tags:
     *     new_seek = tempbuf_find_location(old_seek, ...);
     * and for new tags:
     *     new_seek = tempbuf_find_location(idx);
     */
    lookup = (struct tempbuf_searchidx **)&tempbuf[tempbuf_pos];
    tempbuf_pos += lookup_buffer_depth * sizeof(void **);
    memset(lookup, 0, lookup_buffer_depth * sizeof(void **));

    /* and the chains by crc, a head for each entry or more */
    for (crc_mask = 1; crc_mask < (uint32_t)commit_entry_count; crc_mask <<= 1);
    crc_heads = (int32_t *)&tempbuf[tempbuf_pos];
    tempbuf_pos += crc_mask * sizeof(int32_t);
    crc_next = (int32_t *)&tempbuf[tempbuf_pos];
    tempbuf_pos += commit_entry_count * sizeof(int32_t);
    memset(crc_heads, 0xff, crc_mask * sizeof(int32_t));
    crc_mask--;

    /* And calculate the remaining data space used mainly for storing
     * tag data (strings). */
    tempbuf_left = tempbuf_size - tempbuf_pos - 8;
    if (tempbuf_left - TAGFILE_ENTRY_AVG_LENGTH * commit_entry_count < 0)
    {
        logf("Buffer way too small!");
        close(fd);
        return 0;
    }

    if (fd >= 0)
    {
        /**
         * If tag file contains unique tags (sorted index), we will load
         * it entirely into memory so we can resort it later for use with
         * chunked browsing.
         */
        if (TAGCACHE_IS_SORTED(index_type))
        {
            logf("loading tags...");
            tagr_start(fd);
            for (i = 0; i < tch.entry_count && !USR_CANCEL; i++)
            {
                struct tagfile_entry entry;
                int loc = tagr.at;
                bool ret;
                switch (tagr_read_entry_and_tag(&entry, build_idx_buf, build_idx_bufsz))
                {
                    case e_SUCCESS_LEN_ZERO: /* Skip deleted entries. */
                        continue;
                    case e_SUCCESS:
                         break;
                    case e_ENTRY_SIZEMISMATCH:
                        logf("read error #7");
                        close(fd);
                        return -2;
                    case e_TAG_TOOLONG:
                        logf("too long tag #3");
                        close(fd);
                        return -2;
                    case e_TAG_SIZEMISMATCH:
                        logf("read error #8");
                        close(fd);
                        return -2;
                }

                /**
                 * Save the tag and tag id in the memory buffer. Tag id
                 * is saved so we can later reindex the master lookup
                 * table when the index gets resorted.
                 */
                ret = tempbuf_insert(build_idx_buf, loc/TAGFILE_ENTRY_CHUNK_LENGTH
                                     + commit_entry_count, entry.idx_id,
                                     TAGCACHE_IS_UNIQUE(index_type));
                if (!ret)
                {
                    close(fd);
                    return -3;
                }
                do_timed_yield();
            }
            logf("done");
            old_n = tempbufidx;
        }
        else
            tempbufidx = tch.entry_count;
    }
    else if (!TAGCACHE_IS_SORTED(index_type))
    {
        logf("Create New Index: %d", index_type);
        /**
         * Creating new index file to store the tags. No need to preload
         * anything whether the index type is sorted or not.
         *
         * Note: although we are creating a file under the db path, it must
         * already exist by this point so no mkdir is required.
         */
        fd = open_pathfmt(build_idx_buf, build_idx_bufsz,
                          O_WRONLY | O_CREAT | O_TRUNC,
                          "%s/" TAGCACHE_FILE_INDEX,
                          tc_stat.db_path, index_type);
        if (fd < 0)
        {
            logf(TAGCACHE_FILE_INDEX " open fail", index_type);
            return -2;
        }

        tch.magic = TAGCACHE_MAGIC;
        tch.entry_count = 0;
        tch.datasize = 0;

        if (write_tagcache_header(fd, &tch) != sizeof(struct tagcache_header))
        {
            logf("header write failed");
            close(fd);
            return -2;
        }
    }

    if (TAGCACHE_IS_SORTED(index_type))
    {
        /* the old file, now in the buffer, stays until the commit is done */
        if (fd >= 0)
            close(fd);
        fd = open_pathfmt(build_idx_buf, build_idx_bufsz,
                          O_WRONLY | O_CREAT | O_TRUNC,
                          "%s/" TAGCACHE_FILE_INDEX_NEW,
                          tc_stat.db_path, index_type);
        if (fd < 0)
        {
            logf(TAGCACHE_FILE_INDEX_NEW " open fail", index_type);
            return -2;
        }

        tch.magic = TAGCACHE_MAGIC;
        tch.entry_count = 0;
        tch.datasize = 0;

        if (write_tagcache_header(fd, &tch) != sizeof(struct tagcache_header))
        {
            logf("header write failed");
            close(fd);
            return -2;
        }
    }

    /**
     * Load new unique tags in memory to be sorted later and added
     * to the master lookup file.
     */
    if (TAGCACHE_IS_SORTED(index_type))
    {
        tmpr_start(tmpfd, sizeof(struct tagcache_header));
        /* h is the header of the temporary file containing new tags. */
        logf("inserting new tags...");
        for (i = 0; i < h->entry_count && !USR_CANCEL; i++)
        {
            struct temp_file_entry entry;

            if (tmpr_read(&entry, sizeof(struct temp_file_entry)) !=
                sizeof(struct temp_file_entry))
            {
                logf("read fail #3");
                error = true;
                goto error_exit;
            }

            /* Read data: a negative length (int16_t) is refused too */
            if ((unsigned long)entry.tag_length[index_type]
                >= (unsigned long)build_idx_bufsz)
            {
                logf("too long entry!");
                error = true;
                goto error_exit;
            }

            tmpr.at += entry.tag_offset[index_type];
            if (tmpr_read(build_idx_buf, entry.tag_length[index_type]) !=
                entry.tag_length[index_type])
            {
                logf("read fail #4");
                error = true;
                goto error_exit;
            }
            str_setlen(build_idx_buf, entry.tag_length[index_type]);

#if defined(PLUGIN)
            if (user_check_tag(index_type, build_idx_buf))
#endif /*defined(PLUGIN)*/
            {
                if (TAGCACHE_IS_UNIQUE(index_type))
                    error = !tempbuf_insert(build_idx_buf, i, -1, true);
                else
                    error = !tempbuf_insert(build_idx_buf, i,
                                            old_count + i, false);

                if (error)
                {
                    logf("insert error");
                    goto error_exit;
                }
            }
            /* Skip to next. */
            tmpr.at += entry.data_length - entry.tag_offset[index_type] -
                       entry.tag_length[index_type];
            do_timed_yield();
        }
        logf("done");


        /* Sort the buffer data and write it to the index file. */
        i = tempbuf_sort(fd, old_n);
        if (i < 0)
            goto error_exit;
        logf("sorted %d tags", i);

        /**
         * Now update all indexes in the master lookup file.
         */
        logf("updating indices...");
        for (i = 0; i < old_count && !USR_CANCEL; i++)
        {
            struct index_entry *e = &commit_idx[i];

            /* We can just ignore deleted entries. */
            if (e->flag & FLAG_DELETED)
                continue;

            e->tag_seek[index_type] = tempbuf_find_location(
                e->tag_seek[index_type]/TAGFILE_ENTRY_CHUNK_LENGTH
                + commit_entry_count);

            if (e->tag_seek[index_type] < 0)
            {
                logf("update error: %" PRId32 "/%d/%ld",
                     e->flag, i, old_count);
                error = true;
                goto error_exit;
            }

            do_timed_yield();
        }
        logf("done");
    }

    /**
     * Walk through the temporary file containing the new tags.
     */
    // build_normal_index(h, tmpfd, masterfd, idx);
    logf("updating new indices...");
    tmpr_start(tmpfd, sizeof(struct tagcache_header));
    off_t fd_pos = lseek(fd, 0, SEEK_END);
    tagfile_wbuf_used = 0;
    for (i = 0; i < h->entry_count && !USR_CANCEL; i++)
    {
        struct index_entry *e = &commit_idx[old_count + i];

        if (!TAGCACHE_IS_SORTED(index_type))
        {
            struct temp_file_entry entry;
            struct tagfile_entry fe;

            if (tmpr_read(&entry, sizeof(struct temp_file_entry)) !=
                sizeof(struct temp_file_entry))
            {
                logf("read fail #7");
                error = true;
                break ;
            }

            /* Read data: a negative length (int16_t) is refused too */
            if ((unsigned long)entry.tag_length[index_type]
                >= (unsigned long)build_idx_bufsz)
            {
                logf("too long entry!");
                logf("length=%d", entry.tag_length[index_type]);
                logf("pos=0x%02lx", (unsigned long) tmpr.at);
                error = true;
                break ;
            }

            tmpr.at += entry.tag_offset[index_type];
            if (tmpr_read(build_idx_buf, entry.tag_length[index_type]) !=
                entry.tag_length[index_type])
            {
                logf("read fail #8");
                logf("offset=0x%02" PRIx32, entry.tag_offset[index_type]);
                logf("length=0x%02x", entry.tag_length[index_type]);
                error = true;
                break ;
            }

            /* Write to index file. */
            e->tag_seek[index_type] = fd_pos;
            fe.tag_length = entry.tag_length[index_type];
            fe.idx_id = old_count + i;
            struct tagfile_entry swapped = fe;
            swap_tagfile_entry(&swapped);
            if (!tagfile_wbuf_put(fd, &swapped, sizeof(swapped))
                || !tagfile_wbuf_put(fd, build_idx_buf, fe.tag_length))
            {
                logf("write fail #9");
                error = true;
                break ;
            }
            fd_pos += sizeof(fe) + fe.tag_length;
            tempbufidx++;

            /* Skip to next. */
            tmpr.at += entry.data_length - entry.tag_offset[index_type] -
                       entry.tag_length[index_type];
        }
        else
        {
            /* Locate the correct entry from the sorted array. */
            e->tag_seek[index_type] = tempbuf_find_location(i);
            if (e->tag_seek[index_type] < 0)
            {
                logf("entry not found (%d)", i);
                error = true;
                break ;
            }
        }

        do_timed_yield();
    }
    logf("done");

    if (!TAGCACHE_IS_SORTED(index_type) && !tagfile_wbuf_flush(fd))
        error = true;
    /* Finally write the header. */
    tch.magic = TAGCACHE_MAGIC;
    tch.entry_count = tempbufidx;
    tch.datasize = lseek(fd, 0, SEEK_END) - sizeof(struct tagcache_header);
    lseek(fd, 0, SEEK_SET);
    write_tagcache_header(fd, &tch);

    if (index_type != tag_filename)
        h->datasize += tch.datasize;
    logf("s:%d/%" PRId32 "/%" PRId32, index_type, tch.datasize, h->datasize);
    error_exit:

    close(fd);

    if (error)
        return -2;

    return 1;
}

/* the free memory a commit takes rather than the dircache's */
#define COMMIT_TEMPBUF_MIN (4*1024*1024)

/* What build_index() takes of the buffer for a tag, at most. A build that
 * found too little half way had rewritten the tags before it, and the commit
 * done again then put the new entries of those in twice. h is the temporary
 * file's header, count the entries in the database. */
static size_t commit_tempbuf_need(int tag, const struct tagcache_header *h,
                                  long count)
{
    struct tagcache_header tch;
    long datasize = 0;
    int fd = open_tag_fd(&tch, tag, false);
    if (fd >= 0)
    {
        datasize = tch.datasize;
        close(fd);
    }
    size_t entries = h->entry_count + 1 + count;
    size_t depth = 1 + entries + datasize / TAGFILE_ENTRY_CHUNK_LENGTH;
    size_t heads = 1;
    while (heads < entries)
        heads <<= 1;
    size_t need = entries * sizeof(struct tempbuf_searchidx)
                  + depth * sizeof(void **)
                  + (heads + entries) * sizeof(int32_t) + 8;
    /* the strings, old and new, with a crc, an id list and alignment for
       each, and their Sort fields, or what build_index() asks for anyway */
    size_t strings = TAGCACHE_IS_SORTED(tag) ?
        datasize + h->datasize + entries * (4 + 12 + 4) : 0;
#ifdef TAGCACHE_SORT_FIELDS
    if (strings)
        strings += sort_values_size;
#endif
    return need + MAX(strings, TAGFILE_ENTRY_AVG_LENGTH * entries);
}

#ifdef TAGCACHE_SORT_FIELDS
/* a file of Sort fields, at path or the database's file of that name, past
   its header: -1 for none */
static int open_sort_file(const char *path, bool in_db,
                          struct tagcache_sort_header *h)
{
    char buf[MAX_PATH];
    int fd = in_db ? open_pathfmt(buf, sizeof(buf), O_RDONLY, "%s/%s",
                                  tc_stat.db_path, path)
                   : open(path, O_RDONLY);
    if (fd < 0)
        return -1;
    if (read(fd, h, sizeof(*h)) != sizeof(*h) || h->magic != TAGCACHE_SORT_MAGIC
        || h->version != TAGCACHE_SORT_VERSION || h->count > 0x100000)
    {
        close(fd);
        return -1;
    }
    return fd;
}

/* the crc of Finder's Sort fields, 0 for none */
static uint32_t finder_sort_crc(void)
{
    struct tagcache_sort_header h;
    int fd = open_sort_file(TAGCACHE_SORT_FINDER, false, &h);
    if (fd < 0)
        return 0;
    close(fd);
    return h.crc;
}

static int cmp_sort_pair(const void *p1, const void *p2)
{
    const struct sort_pair *a = p1, *b = p2;
    if (a->tag != b->tag)
        return a->tag < b->tag ? -1 : 1;
    if (a->crc != b->crc)
        return a->crc < b->crc ? -1 : 1;
    return a->from < b->from ? -1 : a->from > b->from;
}

/* The pairs of the three files of Sort fields into the end of the commit's
   buffer, below the master file: false if they don't fit. Small: 24 pairs in
   a library of 13,000 songs, 1 KB, and some 12,000 in one with a reading of
   every name, 0.8 MB. */
static bool load_sort_pairs(void)
{
    static const struct {
        const char *path;
        bool in_db;
        uint8_t from;
    } files[] = {
        { TAGCACHE_SORT_FINDER, false, SORT_FROM_FINDER },
        { TAGCACHE_FILE_SORT_SCAN, true, SORT_FROM_SCAN },
        { TAGCACHE_FILE_SORT, true, SORT_FROM_FILES },
    };
    int fds[ARRAYLEN(files)];
    long sizes[ARRAYLEN(files)];
    /* each file's pairs, as its header counts them: a scan's checkpoint
       (scan_checkpoint()) leaves more after them, which aren't counted */
    uint32_t counts[ARRAYLEN(files)];
    size_t bytes = 0, count = 0;
    sort_pairs = NULL;
    sort_pair_count = 0;
    sort_values_size = 0;
    sort_finder_crc = 0;
    sort_files_kept = false;
    for (size_t k = 0; k < ARRAYLEN(files); k++)
    {
        struct tagcache_sort_header h;
        fds[k] = open_sort_file(files[k].path, files[k].in_db, &h);
        sizes[k] = 0;
        counts[k] = 0;
        if (fds[k] < 0)
            continue;
        sizes[k] = ffilesize(fds[k]) - sizeof(h);
        bytes += MAX(sizes[k], 0);
        counts[k] = h.count;
        count += h.count;
        if (files[k].from == SORT_FROM_FINDER)
            sort_finder_crc = h.crc;
        else
            sort_files_kept = true;
    }
    const size_t need = count * sizeof(struct sort_pair) + ALIGN_UP(bytes, 4);
    bool ok = need + 1024 <= (size_t)tempbuf_size;
    if (ok && count > 0)
    {
        char *room = (char *)ALIGN_DOWN(tempbuf + tempbuf_size - need, 4);
        tempbuf_size = (room - tempbuf) & ~0x03;
        sort_pairs = (struct sort_pair *)room;
        char *data = (char *)(sort_pairs + count);
        for (size_t k = 0; k < ARRAYLEN(files); k++)
        {
            if (fds[k] < 0 || sizes[k] <= 0
                || read(fds[k], data, sizes[k]) != sizes[k])
                continue;
            const char *p = data, *end = data + sizes[k];
            for (uint32_t n = 0; n < counts[k]
                 && end - p >= TAGCACHE_SORT_PAIR_HEAD; n++)
            {
                const unsigned char *head = (const unsigned char *)p;
                const int tag = head[0];
                const long name_size = head[1] | head[2] << 8;
                const long value_size = head[3] | head[4] << 8;
                const char *name = p + TAGCACHE_SORT_PAIR_HEAD;
                const char *value = name + name_size;
                if (name_size < 2 || value_size < 2 || value_size > end - value
                    || name[name_size - 1] || value[value_size - 1])
                    break;
                if (tag < TAG_COUNT && TAGCACHE_IS_SORTED(tag))
                {
                    sort_pairs[sort_pair_count++] = (struct sort_pair){
                        name_crc(name), name, value, tag, files[k].from, false
                    };
                    sort_values_size += value_size;
                }
                p = value + value_size;
            }
            data += sizes[k];
        }
        qsort(sort_pairs, sort_pair_count, sizeof(*sort_pairs), cmp_sort_pair);
    }
    for (size_t k = 0; k < ARRAYLEN(files); k++)
    {
        if (fds[k] >= 0)
            close(fds[k]);
    }
    return ok;
}

/* The Sort fields of files' tags that the commit found names for, those the
   scan found over those kept, as the database's next ones: a song gone with
   the last of its name takes its pair with it. Put in place with the tag
   files (commit_swap()). */
static bool write_sort_files(void)
{
    if (!sort_files_kept)
        return true;
    int fd = open_db_fd(TAGCACHE_FILE_SORT_NEW, O_WRONLY | O_CREAT | O_TRUNC);
    if (fd < 0)
        return false;
    struct tagcache_sort_header h = {
        TAGCACHE_SORT_MAGIC, TAGCACHE_SORT_VERSION, 0, 0xffffffff, 0, 0
    };
    bool ok = write(fd, &h, sizeof(h)) == sizeof(h);
    tagfile_wbuf_used = 0;
    for (long i = 0; ok && i < sort_pair_count; i++)
    {
        const struct sort_pair *p = &sort_pairs[i];
        if (p->from == SORT_FROM_FINDER || !p->used)
            continue;
        /* the first of a name, the scan's if it has one */
        bool first = true;
        for (long j = i - 1; first && j >= 0 && sort_pairs[j].tag == p->tag
                             && sort_pairs[j].crc == p->crc; j--)
        {
            first = sort_pairs[j].from == SORT_FROM_FINDER
                    || strcasecmp(sort_pairs[j].name, p->name);
        }
        unsigned char head[TAGCACHE_SORT_PAIR_HEAD];
        const size_t name_size = strlen(p->name) + 1;
        const size_t value_size = strlen(p->value) + 1;
        if (!first || !tagcache_sort_pair_head(head, p->tag, name_size,
                                               value_size))
            continue;
        h.crc = crc_32(head, sizeof(head), h.crc);
        h.crc = crc_32(p->name, name_size, h.crc);
        h.crc = crc_32(p->value, value_size, h.crc);
        ok = tagfile_wbuf_put(fd, head, sizeof(head))
             && tagfile_wbuf_put(fd, p->name, name_size)
             && tagfile_wbuf_put(fd, p->value, value_size);
        h.count++;
    }
    ok = ok && tagfile_wbuf_flush(fd) && lseek(fd, 0, SEEK_SET) == 0
         && write(fd, &h, sizeof(h)) == sizeof(h);
    if (close(fd) < 0)
        ok = false;
    return ok;
}

/* The commit's database is sorted by the rules and the Sort fields it had:
   put in place with its files (commit_swap()), so that a commit finished or
   undone after a reboot has the mark of its files. With the letters noted as
   they were written. */
static bool write_order_mark(int32_t commitid)
{
    const struct order_mark mark = {
        ORDER_MAGIC, ORDER_RULES(commit_first), commitid, sort_finder_crc
    };
    int fd = open_db_fd(TAGCACHE_FILE_ORDER_NEW, O_WRONLY | O_CREAT | O_TRUNC);
    if (fd < 0)
        return false;
    const bool ok = write(fd, &mark, sizeof(mark)) == sizeof(mark)
                    && write(fd, &initials, sizeof(initials)) == sizeof(initials);
    return close(fd) == 0 && ok;
}

/* Quick Scroll's letters from the order's mark, if it's of the database as it
   is: at boot, and after a commit that didn't go through, which may have
   noted some of its own */
static void initials_load(void)
{
    initials_commit = -1;
    struct master_header mh;
    int fd = open_master_fd(&mh, false);
    if (fd < 0)
        return;
    close(fd);
    struct order_mark mark;
    fd = open_db_fd(TAGCACHE_FILE_ORDER, O_RDONLY);
    if (fd < 0)
        return;
    bool ok = read(fd, &mark, sizeof(mark)) == sizeof(mark)
              && mark.magic == ORDER_MAGIC
              && ORDER_VERSION(mark.rules) == SORTKEY_RULES_VERSION
              && mark.commitid == mh.commitid
              && read(fd, &initials, sizeof(initials)) == sizeof(initials);
    close(fd);
    for (size_t i = 0; ok && i < INITIAL_TAGS; i++)
        ok = initials.count[i] <= INITIALS_PER_TAG;
    if (ok)
        initials_commit = mark.commitid;
}

/* The alphabets the tag files were sorted with first, as their mark says,
   which the lists go by: none without a mark of these rules and of this
   database, as the files of an older firmware, the commit's plugin or the
   PC's tool have, which sort with none. At boot, after a commit a reboot cut
   short is done or undone. */
static void order_first_load(void)
{
    struct master_header mh;
    struct order_mark mark;
    unsigned first = 0;
    int fd = open_master_fd(&mh, false);
    if (fd >= 0)
    {
        close(fd);
        fd = open_db_fd(TAGCACHE_FILE_ORDER, O_RDONLY);
    }
    if (fd >= 0)
    {
        if (read(fd, &mark, sizeof(mark)) == sizeof(mark)
            && mark.magic == ORDER_MAGIC
            && ORDER_VERSION(mark.rules) == SORTKEY_RULES_VERSION
            && mark.commitid == mh.commitid)
            first = ORDER_FIRST(mark.rules);
        close(fd);
    }
    sortkey_set_first(first);
}

/* the alphabets the menu language has first, which a commit sorts with */
static unsigned language_first(void)
{
    return sortkey_language_first((const char *)global_settings.lang_file);
}

/* Songs taken out of the database, and the counts of a changelog, leave the
   others in their order, but count as a commit for what's made from it (its
   commit id from from to current_tcmh's): the order's mark goes with them, or
   the next boot sorted it again for nothing */
static void order_mark_follow(int32_t from)
{
    struct order_mark mark;
    int fd = open_db_fd(TAGCACHE_FILE_ORDER, O_RDWR);
    if (fd < 0)
        return;
    if (read(fd, &mark, sizeof(mark)) == sizeof(mark)
        && mark.magic == ORDER_MAGIC && mark.commitid == from)
    {
        mark.commitid = current_tcmh.commitid;
        if (lseek(fd, 0, SEEK_SET) != 0
            || write(fd, &mark, sizeof(mark)) != sizeof(mark))
            mark.magic = 0;
    }
    if (close(fd) < 0 || mark.magic != ORDER_MAGIC)
    {
        remove_db_file(TAGCACHE_FILE_ORDER);
        initials_commit = -1;
    }
    /* and the letters, which are of the same places */
    else if (initials_commit == from)
        initials_commit = mark.commitid;
}
#endif /* TAGCACHE_SORT_FIELDS */

/* The letter a name for a tag is listed under, Quick Scroll's, by its place
   in the tag's file: 0 if it isn't known. From memory, without a read. */
ucschar_t tagcache_initial(int tag, long seek)
{
#ifdef TAGCACHE_SORT_FIELDS
    const int slot = initial_slot(tag);
    if (slot < 0 || initials_commit < 0
        || initials_commit != current_tcmh.commitid)
        return 0;
    const int32_t *seeks = initials.seek[slot];
    const int n = initials.count[slot];
    if (n == 0 || seek < seeks[0])
        return 0;
    /* the last letter that begins where it is or before */
    int lo = 0, hi = n - 1;
    while (lo < hi)
    {
        const int mid = (lo + hi + 1) / 2;
        if (seeks[mid] <= seek)
            lo = mid;
        else
            hi = mid - 1;
    }
    return initials.letter[slot][lo];
#else
    (void)tag;
    (void)seek;
    return 0;
#endif
}

/* A commit on disk until it is done. While it builds the new files, a
   reboot undoes it, and the temporary file is committed again; once it puts
   them in place, a reboot finishes that, or drops the database if a cut lost
   one of them (commit_swap()). */
enum { JOURNAL_BUILDING = 1, JOURNAL_SWAPPING };

/* Room for the files the swap puts in place, by place (swap_names()): the
   master, the sorted tags' files in the tags' order, the Sort file and the
   order's mark */
#define SWAP_FILES 16

struct commit_journal
{
    int32_t magic;
    int32_t state;
    int32_t fresh;  /* no database before, so undoing removes it */
    /* the tag files written to in place, as they were: their sizes, -1 for
       none, and their headers */
    int32_t size[TAG_COUNT];
    struct tagcache_header hdr[TAG_COUNT];
    /* An older firmware's journal ends here. What the swap puts in place:
       the new master's commit id, and each new file's size, -1 for none */
    int32_t commitid;
    int32_t new_size[SWAP_FILES];
};
#define JOURNAL_OLD_SIZE ((ssize_t)offsetof(struct commit_journal, commitid))

/* in one sector, as it is written over at the swap */
_Static_assert(sizeof(struct commit_journal) <= 512
               && __builtin_popcountll(TAGCACHE_SORTED_TAGS) + 3 <= SWAP_FILES,
               "the commit's journal outgrew its sector");

static bool write_journal(const struct commit_journal *j)
{
    int fd = open_db_fd(TAGCACHE_FILE_JOURNAL, O_WRONLY | O_CREAT);
    if (fd < 0)
        return false;
    bool ok = write(fd, j, sizeof(*j)) == sizeof(*j);
    close(fd);
    return ok;
}

/* the swap's file i under its new name and its own; false for none */
static bool swap_names(int i, char *from, char *to, size_t size)
{
    const char *new_name = TAGCACHE_FILE_MASTER_NEW;
    const char *name = TAGCACHE_FILE_MASTER;
    for (int tag = 0; i > 0 && tag < TAG_COUNT; tag++)
    {
        if (TAGCACHE_IS_SORTED(tag) && --i == 0)
        {
            snprintf(from, size, TAGCACHE_FILE_INDEX_NEW, tag);
            snprintf(to, size, TAGCACHE_FILE_INDEX, tag);
            return true;
        }
    }
#ifdef TAGCACHE_SORT_FIELDS
    if (i == 1)
    {
        new_name = TAGCACHE_FILE_SORT_NEW;
        name = TAGCACHE_FILE_SORT;
    }
    else if (i == 2)
    {
        new_name = TAGCACHE_FILE_ORDER_NEW;
        name = TAGCACHE_FILE_ORDER;
    }
    else
#endif
    if (i != 0)
        return false;
    snprintf(from, size, "%s", new_name);
    snprintf(to, size, "%s", name);
    return true;
}

/* -1 for none */
static off_t swap_file_size(const char *name)
{
    int fd = open_db_fd(name, O_RDONLY);
    if (fd < 0)
        return -1;
    const off_t size = ffilesize(fd);
    close(fd);
    return size;
}

/* Each file the swap put in place is the commit's: its size, and the
   master's commit id. The order's mark has its own (order_mark_follow()),
   and the database stands without it. */
static bool swap_whole(const struct commit_journal *j)
{
    char from[32], to[32];
    for (int i = 0; i < SWAP_FILES; i++)
    {
        if (j->new_size[i] < 0 || !swap_names(i, from, to, sizeof(to)))
            continue;
#ifdef TAGCACHE_SORT_FIELDS
        if (!strcmp(to, TAGCACHE_FILE_ORDER))
            continue;
#endif
        int fd = open_db_fd(to, O_RDONLY);
        if (fd < 0)
            return false;
        struct master_header mh;
        const bool ok = ffilesize(fd) == j->new_size[i]
            && (i != 0 || (read_master_header(fd, &mh) == sizeof(mh)
                           && mh.commitid == j->commitid));
        close(fd);
        if (!ok)
            return false;
    }
    return true;
}

static void remove_new_files(void)
{
    char from[32], to[32];
    for (int i = 0; i < SWAP_FILES; i++)
        if (swap_names(i, from, to, sizeof(to)))
            remove_db_file(from);
}

/* A commit a cut left neither undone nor whole, as with a file lost: the
   database goes as Initialize Now removes it, the scan's files too, which
   would make a library of their songs alone. The first build makes it
   again: first_build_due() at this boot, else the import of the next boot
   (tagcache_init()), or the database screen's question. */
static void commit_drop(void)
{
    logf("commit cut short, its files lost: the database goes");
    health_note("library commit: a file lost to a cut, the database removed"
                " to be built again");
    remove_new_files();
    remove_files();
    remove_scan_files();
    remove_db_file(TAGCACHE_FILE_JOURNAL);
    swap_pending = false;
}

/* Puts the new files in place of the old ones, and lets the temporary file
   go. Not by a rename over the old one: a cut inside that one left the name
   twice, or the old file alone with the new one lost (fat.c's
   add_dir_entry()), and the next boot took either for done, the old file
   then read with the new ones. The old one goes first; a new one already
   gone was put in place before a cut, or lost by one, which the check after
   tells: a file not the commit's drops the database rather than leave the
   files mixed.
   A remove or rename that fails, as for a read error or a folder that
   can't grow on a full disk, leaves the journal for the next commit or boot
   to try again, the database off meanwhile (swap_pending); *untouched then
   says whether every file was still as before the swap. */
static bool commit_swap(const struct commit_journal *j, bool *untouched)
{
    char from[32], to[32];
    *untouched = true;
    swap_pending = true;
    for (int i = 0; i < SWAP_FILES; i++)
    {
        if (!swap_names(i, from, to, sizeof(to)) || swap_file_size(from) < 0)
            continue;
        bool had = true; /* to, before this step */
        if (remove_db_file(to) == 0)
            *untouched = false;
        else if (errno == ENOENT)
            had = false;
        else
            goto failed;
        if (rename_db_file(from, to) < 0)
            goto failed;
        *untouched = false;
        continue;
    failed:
        *untouched = *untouched && swap_file_size(from) >= 0
                     && (swap_file_size(to) >= 0) == had;
        logf("commit swap failed at %s", to);
        return false;
    }
    if (!swap_whole(j))
    {
        commit_drop();
        return false;
    }
    remove_scan_files();
    remove_db_file(TAGCACHE_FILE_JOURNAL);
    swap_pending = false;
    return true;
}

/* j is NULL when the journal itself was cut short, before anything else
   was written */
static void commit_undo(const struct commit_journal *j)
{
    char name[32];

    remove_new_files();

    if (j && j->fresh)
        remove_files();
    else if (j)
    {
        for (int tag = 0; tag < TAG_COUNT; tag++)
        {
            if (TAGCACHE_IS_NUMERIC(tag) || TAGCACHE_IS_SORTED(tag))
                continue;
            snprintf(name, sizeof(name), TAGCACHE_FILE_INDEX, tag);
            if (j->size[tag] < 0)
            {
                remove_db_file(name);
                continue;
            }
            int fd = open_db_fd(name, O_RDWR);
            if (fd >= 0)
            {
                ftruncate(fd, j->size[tag]);
                write(fd, &j->hdr[tag], sizeof(j->hdr[tag]));
                close(fd);
            }
        }
    }
    remove_db_file(TAGCACHE_FILE_JOURNAL);
    swap_pending = false;
}

/* commit()'s swap. One that failed before anything was put in place is
   undone, the old database kept as a commit that fails before its swap; a
   journal of the build for that, in place of the swap's, before the new
   files go. After that, the swap's journal stays for the next commit or
   boot to finish it. */
static bool commit_swap_or_undo(struct commit_journal *j)
{
    bool untouched;
    if (commit_swap(j, &untouched))
        return true;
    if (untouched && swap_pending)
    {
        j->state = JOURNAL_BUILDING;
        if (write_journal(j))
        {
            commit_undo(j);
            return false;
        }
    }
    if (swap_pending)
        tc_stat.ready = false;
    return false;
}

/* Undoes or finishes a commit a reboot or a failure cut short. An older
   firmware's journal of a swap, which renamed over the old files, has no
   sizes to check what it left by: the database is dropped. False if a swap
   failed again: its journal stays, the database off until it's done. */
static bool commit_recover(void)
{
    struct commit_journal j;
    int fd = open_db_fd(TAGCACHE_FILE_JOURNAL, O_RDONLY);
    if (fd < 0)
        return true;
    const ssize_t got = read(fd, &j, sizeof(j));
    close(fd);
    const bool whole = got >= JOURNAL_OLD_SIZE && j.magic == TAGCACHE_MAGIC;

    logf("commit cut short, %s", whole && j.state == JOURNAL_SWAPPING ?
         "finishing it" : "undoing it");
    if (whole && j.state == JOURNAL_SWAPPING)
    {
        bool untouched;
        if (got != sizeof(j))
            commit_drop();
        else if (!commit_swap(&j, &untouched) && swap_pending)
        {
            tc_stat.ready = false;
            return false;
        }
    }
    else
        commit_undo(whole ? &j : NULL);
    return true;
}

/* the master file into commit_idx, which has room for capacity entries,
   and the new ones of the temporary file h after them */
static bool load_master(bool fresh, long capacity,
                        const struct tagcache_header *h)
{
    long count = 0;
    if (fresh)
    {
        /* Just to be sure we are clean. */
        remove_files();
        memset(&commit_mh, 0, sizeof(commit_mh));
        commit_mh.tch = *h;
        commit_mh.tch.entry_count = 0;
        commit_mh.tch.datasize = 0;
        commit_mh.dirty = true;
        restore_numbers(&commit_mh);
    }
    else
    {
        int fd = open_master_fd(&commit_mh, false);
        if (fd < 0)
            return false;
        count = commit_mh.tch.entry_count;
        bool ok = count + h->entry_count <= capacity
                  && read_index_entries(fd, commit_idx, count)
                     == (ssize_t)(count * sizeof(struct index_entry));
        close(fd);
        if (!ok)
            return false;
    }
    memset(&commit_idx[count], 0, h->entry_count * sizeof(struct index_entry));
    return true;
}

/* the master file from memory, under the new name */
static bool write_master(struct master_header *mh)
{
    int fd = open_db_fd(TAGCACHE_FILE_MASTER_NEW,
                        O_WRONLY | O_CREAT | O_TRUNC);
    if (fd < 0)
        return false;
    mh->header_size = sizeof(struct master_header);
    mh->entry_size = sizeof(struct index_entry);
    ssize_t size = mh->tch.entry_count * sizeof(struct index_entry);
    bool ok = write_master_header(fd, mh) == sizeof(*mh)
              && write_index_entries(fd, commit_idx, mh->tch.entry_count)
                 == size;
    close(fd);
    return ok;
}

#if !defined(PLUGIN)
/* The entries the scan's file replaces (TAGCACHE_FILE_REPLACED), deleted as
   the commit of a database there before begins: each if it's still the one
   the scan saw (a commit cut short and done again finds it deleted). Then
   the strings no entry uses any more, in one pass over each tag file, with
   the commit's buffer as room, as it holds all the memory there is by now:
   also when the list has entries but none is left to delete, as a cut may
   have come between the two, and when a pass before failed
   (TAGCACHE_FILE_SWEEP). A string left behind is listed (Songs reads the
   titles' file whole) and taken again by a name of another case
   (tempbuf_insert()). The commit goes on whatever comes of it: a pass that
   fails, as for a file that can't be read or written, is noted, owed to the
   next commit, and keeps the import's digests from going in
   (itunesdb_tags_hold()), so that the songs whose names it left are
   compared again. Without the room, which the commit's checks of its tags
   leave it (commit_tempbuf_need()), each entry's strings are looked at as it
   goes, as a scan did before. Not with the database in memory: the commit
   has taken its room. False only if the master, which the commit has just
   opened to read, can't be opened to write, as with no file descriptor
   left: the commit is then put off, its file and the list kept, as its
   entries' old ones are still there. */
static bool commit_replaced(void)
{
    int fd = open_db_fd(TAGCACHE_FILE_REPLACED, O_RDONLY);
    int32_t magic;
    if (fd >= 0 && (read(fd, &magic, sizeof(magic)) != sizeof(magic)
                    || magic != TAGCACHE_MAGIC))
    {
        /* none written whole, as the first flush writes it */
        close(fd);
        fd = -1;
    }
    const bool owed = db_file_exists(TAGCACHE_FILE_SWEEP);
    if (fd < 0 && !owed)
        return true;
    struct master_header mh;
    const int masterfd = open_master_fd(&mh, true);
    if (masterfd < 0)
    {
        if (fd >= 0)
            close(fd);
        health_note("library commit put off: the database not opened to "
                    "write, errno %d; the entries it replaces kept for the "
                    "next try", errno);
        return false;
    }
    const long count = mh.tch.entry_count;
    const long room = tempbuf_size / (long)sizeof(int32_t);
    const bool pass = room >= count;
    int fds[TAG_COUNT];
    for (int tag = 0; tag < TAG_COUNT; tag++)
        fds[tag] = -1;
    long listed = 0, deleted = 0;
    struct replaced_entry e;
    while (fd >= 0 && read(fd, &e, sizeof(e)) == sizeof(e))
    {
        struct index_entry idx;
        listed++;
        if (e.idx_id >= 0 && e.idx_id < count
            && get_index(masterfd, e.idx_id, &idx, false)
            && idx.tag_seek[tag_filename] == e.name_seek
            && idx.tag_seek[tag_mtime] == e.mtime
            && delete_entry_in(e.idx_id, masterfd, count, fds, pass))
            deleted++;
        do_timed_yield();
    }
    /* without the room, each deletion has looked at its own strings; one a
       pass before owed is left owed */
    const char *failed = NULL;
    if (pass && (listed > 0 || owed))
        failed = sweep_unused_tags_in(masterfd, count, fds, (int32_t *)tempbuf,
                                      room);
    else if (owed)
        failed = "no room";
    for (int tag = 0; tag < TAG_COUNT; tag++)
    {
        if (fds[tag] >= 0)
            close(fds[tag]);
    }
    close(masterfd);
    if (fd >= 0)
        close(fd);
    if (!failed)
        remove_db_file(TAGCACHE_FILE_SWEEP);
    else
    {
        const int marker = open_db_fd(TAGCACHE_FILE_SWEEP,
                                      O_WRONLY | O_CREAT | O_TRUNC);
        if (marker >= 0)
            close(marker);
#ifndef __PCTOOL__
        itunesdb_tags_hold();
#endif
        health_note("library commit: strings of the songs added again left "
                    "(%s; %ld listed, %ld deleted), owed to the next commit",
                    failed, listed, deleted);
    }
    logf("replaced: %ld of %ld", deleted, listed);
    return true;
}

/* and in commit_idx, those deleted so: their statistics went with their new
   entries (FLAG_RESTORED), and resurrect no other */
static void commit_replaced_mark(long count)
{
    const int fd = open_db_fd(TAGCACHE_FILE_REPLACED, O_RDONLY);
    if (fd < 0)
        return;
    int32_t magic;
    struct replaced_entry e;
    if (read(fd, &magic, sizeof(magic)) == sizeof(magic)
        && magic == TAGCACHE_MAGIC)
    {
        while (read(fd, &e, sizeof(e)) == sizeof(e))
        {
            if (e.idx_id >= 0 && e.idx_id < count
                && (commit_idx[e.idx_id].flag & FLAG_DELETED))
                commit_idx[e.idx_id].flag |= FLAG_RESURRECTED;
        }
    }
    close(fd);
}
#endif /* !PLUGIN */

/* The last commit put off for want of memory that a reboot doesn't give,
   which Music says what to do about (root_menu.c): one at the start of the
   database's thread, with the boot's memory before main() takes the rest;
   one after it whose file the next boot would try again after it too, as
   an import's (iTunesDB changed or its pass due, or a restore); or any for
   the rest of a boot whose start commit was put off so (boot_commit_short).
   A file of new songs otherwise waits for the next boot's start, which has
   more memory, as one of the check outside Finder's folder or of a library
   without iTunesDB: without a library Music says to reboot. One put off in
   the database's own memory, borrowed, keeps its file too: inside
   update_and_reload() it's tried again at once with a buffer of its own;
   from Q_UPDATE, Q_REBUILD or autoupdate it waits for the next import,
   check or boot. */
static bool commit_no_memory;
/* and the scan's files dropped for it at the commit's end
   (commit_put_off_for_memory()) */
static bool commit_memory_drop;
/* this boot's start commit was put off for want of memory: no reboot helps
   for the rest of the boot either, so that the start commit is tried at most
   every other boot */
static bool boot_commit_short;
/* songs of an update left out of the library there is, for want of memory:
   said once, at the end of Updating Library. For each sync's import; for a
   check after USB once a boot, as each connection finds the same songs
   outside Finder's folder again; never for the boot's own check, which finds
   them at each boot */
static bool memory_note;
static bool memory_note_due;
static bool usb_since_check; /* a USB connection since the last check */
static bool outside_noted;   /* a check has said it this boot */
/* this update left songs out of the library: its import goes on without
   them, and doesn't forget a restore (Q_IMPORT_ITUNES); the next boot does,
   once iTunesDB is imported (tagcache_init()) */
static bool update_left_out;

bool tagcache_commit_no_memory(void)
{
    return commit_no_memory;
}

bool tagcache_take_no_memory_note(void)
{
    const bool was = memory_note;
    memory_note = false;
    return was;
}

/* what didn't fit, the entries there were and those new, the memory taken,
   and whether that was the database's own, borrowed (commit()) */
static void commit_put_off_for_memory(const char *what, long count,
                                      long new_entries, size_t room,
                                      bool borrowed)
{
    tc_stat.commit_delayed = true;
#if !defined(PLUGIN) && !defined(__PCTOOL__)
    const bool reboot_helps = tc_stat.initialized && !boot_commit_short
        && !itunesdb_changed() && !itunesdb_pass_due() && !tagcache_restoring();
    /* the start commit has a buffer of its own (the boot's) */
    if (!tc_stat.initialized && !borrowed)
        boot_commit_short = true;
    /* In the database's memory, borrowed as a scan's commit finds no other
       without the dircache's, as in the simulator: the file stays for
       update_and_reload()'s try with a buffer of its own, which may be
       larger */
    commit_no_memory = !reboot_helps && !borrowed;
    /* The files go, as for want of room on the disk. Tried again as they
       are, they'd fail the same way, the scan skipped for them, and no
       import would go through: removals, counts and Play Counts would wait
       for good, as songs removed don't make a database's index smaller.
       Without a database, the next import or scan reads the disk as it is
       then; a restore keeps its old database set aside meanwhile. With one,
       the import goes on without the new songs, which the next sync's scan
       finds again; and as iTunesDB's tags of them, and of songs it would
       have added again, aren't the database's, the import's digests of them
       don't go in (itunesdb_tags_hold()), for the next import to make their
       records again. Said once, at the end of Updating Library; not for a
       resort's commit, which has no new songs.
       Known limit: a song moved in such a sync, as Finder writes a retagged
       song under a new name, loses its old entry: the import finds the old
       path gone, while its new entry was in the files dropped. It comes
       back at the sync that adds it with iTunesDB's plays, rating and date
       added, but without its last play, play time and resume place, unless
       resurrection matches it (build_numeric_indices()). Keeping the old
       entry would leave a row that doesn't play. */
    commit_memory_drop = commit_no_memory;
    if (commit_memory_drop && new_entries > 0
        && db_file_exists(TAGCACHE_FILE_MASTER))
    {
        itunesdb_tags_hold();
        update_left_out = true;
        if (memory_note_due)
        {
            memory_note = true;
            if (scan_outside)
                outside_noted = true;
        }
    }
    health_note("library commit put off for memory: %s, %ld entries and %ld"
                " new in %lu KB%s", what, count, new_entries,
                (unsigned long)(room / 1024), commit_memory_drop ?
                "; its files dropped" : borrowed ? "; kept, its buffer borrowed" :
                "; kept for the next boot's start");
#else
    (void)what; (void)count; (void)new_entries; (void)room; (void)borrowed;
#endif
}

/* Whether every entry of the scan's file is as the build reads it
   (build_index(), build_numeric_indices()): its data within the file, and
   each string within its data at a length the build takes. The scan writes
   each string after the one before, none past TAG_MAXLEN + 1
   (check_if_empty()), and the data as long as they are, so another entry is
   the file's damage: kept, its commit failed at every boot, and while it
   waited each scan was skipped, Finder's imports with it. Looked at before
   the commit changes anything: commit_replaced() deletes the old entries of
   the files the scan added again. */
static bool temp_file_whole(int tmpfd, const struct tagcache_header *h,
                            off_t size)
{
    tmpr_start(tmpfd, sizeof(struct tagcache_header));
    for (long i = 0; i < h->entry_count; i++)
    {
        struct temp_file_entry e;
        if (tmpr_read(&e, sizeof(e)) != sizeof(e) || e.data_length < 0
            || e.data_length > size - tmpr.at)
            return false;
        for (int tag = 0; tag < TAG_COUNT; tag++)
        {
            if (TAGCACHE_IS_NUMERIC(tag))
                continue;
            const long length = e.tag_length[tag];
            if ((unsigned long)length >= (unsigned long)build_idx_bufsz
                || e.tag_offset[tag] < 0
                || e.tag_offset[tag] > e.data_length - length)
                return false;
        }
        tmpr.at += e.data_length;
        do_timed_yield();
    }
    return true;
}

static bool commit(void)
{
    struct tagcache_header tch;
    struct master_header   tcmh;
    int i, len, rc;
    int tmpfd;
    int masterfd;
    bool no_room;
#ifdef HAVE_DIRCACHE
    bool dircache_buffer_stolen = false;
#endif
#ifdef HAVE_TC_RAMCACHE
    bool ramcache_buffer_stolen = false;
#endif
    struct commit_journal journal;
    bool journal_written = false;
    logf("committing tagcache");

    while (write_lock)
        sleep(1);

    /* one that failed to put its files in place would leave them mixed */
    if (!commit_recover())
        return false;

#if !defined(PLUGIN)
    int fd = open_db_fd(TAGCACHE_FILE_NOCOMMIT, O_RDONLY);
    if (fd >= 0)
    {
        logf("canceling commit");
        tc_stat.commit_delayed = true;
        close(fd);
        tmpfd = -1;
    }
    else
#endif /*!defined(PLUGIN)*/
    {
        tmpfd = open_db_fd(TAGCACHE_FILE_TEMP, O_RDONLY);
    }
    if (tmpfd < 0)
    {
        logf("nothing to commit");
        return true;
    }


    /* Load the header. */
    len = sizeof(struct tagcache_header);
    rc = read(tmpfd, &tch, len);
    /* A scan's checkpoint (scan_checkpoint()) leaves more after the entries
       its header counts, which are passed over; one that says it holds more
       than it does is thrown away */
    const off_t tmpsize = ffilesize(tmpfd);

    if (tch.magic != TAGCACHE_MAGIC || rc != len || tch.entry_count < 0
        || tch.datasize < 0 || tmpsize < 0
        || (uint64_t)tmpsize < sizeof(tch) + (uint64_t)tch.datasize
               + (uint64_t)tch.entry_count * sizeof(struct temp_file_entry))
    {
        logf("incorrect tmpheader");
        close(tmpfd);
        remove_scan_files();
        return false;
    }
    if (!temp_file_whole(tmpfd, &tch, tmpsize))
    {
        /* made again by the next scan; the entries it would replace and
           their statistics are as they were */
        logf("damaged tmpfile");
        health_note("library commit: the scan's file damaged, of %ld entries:"
                    " dropped, for the next scan to make again",
                    (long)tch.entry_count);
        close(tmpfd);
        remove_scan_files();
        return false;
    }
#if defined(PLUGIN)
    /* the old entries of those it adds again go by the firmware's commit
       alone (commit_replaced()): it is left for that, at the next boot */
    const int replaced_fd = open_db_fd(TAGCACHE_FILE_REPLACED, O_RDONLY);
    if (replaced_fd >= 0)
    {
        logf("left to the firmware: entries to replace");
        close(replaced_fd);
        close(tmpfd);
        return false;
    }
#endif

    if (tch.entry_count == 0 && !commit_resorting)
    {
        /* A scan that found nothing new. Writing every tag file again the
           same way took as long as a commit of new files. */
        masterfd = open_master_fd(&tcmh, false);
        if (masterfd >= 0)
        {
            logf("nothing to commit");
            close(masterfd);
            close(tmpfd);
            remove_scan_files();
            return true;
        }
    }

    if (!commit_room(tmpfd, tch.entry_count))
    {
        close(tmpfd);
        remove_scan_files();
        return false;
    }

    /* Fully initialize existing headers (if any) before going further. */
    tc_stat.ready = check_all_headers();

#ifdef HAVE_EEPROM_SETTINGS
    remove_db_file(TAGCACHE_STATEFILE);
#endif
#ifdef TAGCACHE_SORT_FIELDS
    /* by the menu language as it is now */
    commit_first = language_first();
#endif

    /* At first be sure to unload the ramcache! Not under a search or a hold
       (tagcache_hold()) taken since the wait above, as during the file
       reads after it: it's waited for again, with no yield between the wait
       and the unload, and one taken after sees the database off memory */
#ifdef HAVE_TC_RAMCACHE
    while (write_lock)
        sleep(1);
    tc_stat.ramcache = false;
#ifndef __PCTOOL__
    free_ram_names();
#endif
#endif

    rc = false;
    commit_no_memory = false;
    commit_memory_drop = false;

    /* Try to steal every buffer we can :) Before read_lock: taking the audio
       buffer's stops the music, whose track's end counts its play, which waits
       for read_lock to be let go, and the two waited on each other for good */
#if defined(HAVE_DIRCACHE) && !defined(PLUGIN) && !defined(__PCTOOL__)
    /* Free memory first: taking the dircache's means building it again
       afterwards, a walk over the whole disk. While music plays the audio
       buffer has the memory, and too little is left. */
    bool tempbuf_taken = false;
    if (tempbuf_size == 0)
    {
        allocate_tempbuf();
        if (tempbuf_size >= COMMIT_TEMPBUF_MIN)
            tempbuf_taken = true;
        else
            free_tempbuf();
    }
#endif
#ifdef HAVE_DIRCACHE
    if (tempbuf_size == 0)
    {
        /* Suspend dircache to free its allocation. */
        dircache_free_buffer();
        dircache_buffer_stolen = true;

        allocate_tempbuf();
    }
#endif /* HAVE_DIRCACHE */

#ifdef HAVE_TC_RAMCACHE
    if (tempbuf_size == 0 && tc_stat.ramcache_allocated > 0)
    {
        tcrc_buffer_lock();
        tempbuf = (char *)(tcramcache.hdr + 1);
        tempbuf_size = tc_stat.ramcache_allocated - sizeof(struct ramcache_header) - 128
                       - ram_kinds_count - music_names_room;
        tempbuf_size &= ~0x03;
        ramcache_buffer_stolen = true;
    }
#endif /* HAVE_TC_RAMCACHE */

#if defined(PLUGIN)
    if (tempbuf_size == 0)
    {
        tempbuf = rb->plugin_get_audio_buffer(&tempbuf_size);
        tempbuf_size &= ~0x03;
    }
#endif /*defined(PLUGIN)*/

    /* Beyond here, jump to commit_error to undo locks and restore dircache */
    read_lock++;
#if !defined(PLUGIN) && !defined(__PCTOOL__)
    /* What's queued goes into the master before anything of it changes, as
       the deletions of commit_replaced(), and before it is read: from here to
       the swap the storage thread's flush leaves the queue alone (read_lock),
       and one it began before then is waited for. Not if the headers were
       found wanting: refused, each was lost; queued, it waits for the swap. */
    if (tc_stat.ready)
    {
        mutex_lock(&command_queue_mutex);
        command_queue_write(false);
        mutex_unlock(&command_queue_mutex);
    }
#endif

    /* And finally fail if there are no buffers available. Not for want of
       memory: a scan's commit finds none to borrow without the dircache's,
       as in the simulator, its file kept. Inside update_and_reload() it's
       tried again at once with a buffer of its own; from Q_UPDATE, Q_REBUILD
       or autoupdate it waits for the next import, check or boot. */
    if (tempbuf_size == 0)
    {
        logf("delaying commit until next boot");
        tc_stat.commit_delayed = true;
        close(tmpfd);
        goto commit_error;
    }
#ifdef HAVE_TC_RAMCACHE
    const bool borrowed = ramcache_buffer_stolen;
#else
    const bool borrowed = false;
#endif

    logf("commit %" PRId32 " entries...", tch.entry_count);

    memset(&journal, 0, sizeof(journal));
    journal.magic = TAGCACHE_MAGIC;
    journal.state = JOURNAL_BUILDING;

    /* Every tag must fit before the first is rewritten, next to the master
       file in memory */
    long count = 0;
    {
        struct master_header mh;
        int fd = open_master_fd(&mh, false);
        if (fd >= 0)
        {
            count = mh.tch.entry_count;
            close(fd);
        }
        else
            journal.fresh = true;

        size_t master_size = (count + tch.entry_count)
                             * sizeof(struct index_entry);
        if (master_size + 1024 > tempbuf_size)
        {
            logf("buffer too small for the master file, delaying commit");
            commit_put_off_for_memory("the master", count, tch.entry_count,
                                      tempbuf_size, borrowed);
            close(tmpfd);
            goto commit_error;
        }
        commit_full_size = tempbuf_size;
        commit_idx = STORAGE_ALIGN_DOWN(
            (struct index_entry *)(tempbuf + tempbuf_size - master_size));
        tempbuf_size = ((char *)commit_idx - tempbuf) & ~0x03;
#ifdef TAGCACHE_SORT_FIELDS
        /* and the Sort fields below it, for every tag */
        if (!load_sort_pairs())
        {
            logf("buffer too small for the Sort fields, delaying commit");
            commit_put_off_for_memory("the Sort fields", count,
                                      tch.entry_count, commit_full_size,
                                      borrowed);
            close(tmpfd);
            goto commit_error;
        }
#endif

        for (i = 0; i < TAG_COUNT; i++)
        {
            if (TAGCACHE_IS_NUMERIC(i)
                || commit_tempbuf_need(i, &tch, count) <= (size_t)tempbuf_size)
                continue;
            logf("buffer too small for tag %d, delaying commit", i);
            commit_put_off_for_memory(tagcache_tag_to_str(i), count,
                                      tch.entry_count, commit_full_size,
                                      borrowed);
            close(tmpfd);
            goto commit_error;
        }
    }

    /* The entries the new ones replace go now, the scan's file whole: had
       the scan deleted them, a cut before its header would have lost them */
#if !defined(PLUGIN)
    /* a database made anew has none of the entries it lists */
    if (!journal.fresh && !commit_replaced())
    {
        tc_stat.commit_delayed = true;
        close(tmpfd);
        goto commit_error;
    }
#endif

    /* The old database stays as it is until the new one is done: the
       journal first, as it is what undoes the rest */
    for (i = 0; i < TAG_COUNT; i++)
    {
        if (TAGCACHE_IS_NUMERIC(i) || TAGCACHE_IS_SORTED(i))
            continue;
        journal.size[i] = -1;
        int fd = open_pathfmt(build_idx_buf, build_idx_bufsz, O_RDONLY,
                              "%s/" TAGCACHE_FILE_INDEX, tc_stat.db_path, i);
        if (fd >= 0)
        {
            journal.size[i] = ffilesize(fd);
            if (read(fd, &journal.hdr[i], sizeof(journal.hdr[i]))
                != sizeof(journal.hdr[i]))
                journal.size[i] = -1;
            close(fd);
        }
    }
    journal_written = true;
    if (!write_journal(&journal))
    {
        close(tmpfd);
        goto commit_error;
    }

    update_master_header();
    if (!load_master(journal.fresh, count + tch.entry_count, &tch))
    {
        logf("master load failed");
        close(tmpfd);
        goto commit_error;
    }
#if !defined(PLUGIN)
    commit_replaced_mark(count);
#endif

    /* Now create the index files. */
    tc_stat.commit_step = 0;
    tch.datasize = 0;
    tc_stat.commit_delayed = false;
#ifdef TAGCACHE_SORT_FIELDS
    /* Quick Scroll's letters are noted anew as they're written */
    initials_commit = -1;
#endif

    for (i = 0; i < TAG_COUNT && !USR_CANCEL; i++)
    {
        int ret;

        if (TAGCACHE_IS_NUMERIC(i))
            continue;

        tc_stat.commit_step++;
#ifdef TAGCACHE_SORT_FIELDS
        sort_build_tag = i;
#endif
        ret = build_index(i, &tch, tmpfd);
#ifdef TAGCACHE_SORT_FIELDS
        sort_build_tag = -1;
#endif
        if (ret <= 0)
        {
            close(tmpfd);
            logf("tagcache failed init");
            if (ret == 0)
                tc_stat.commit_delayed = true;

            tc_stat.commit_step = 0;
            goto commit_error;
        }
        do_timed_yield();
    }

    if (!build_numeric_indices(&tch, tmpfd))
    {
        logf("Failure to commit numeric indices");
        close(tmpfd);
        tc_stat.commit_step = 0;
        goto commit_error;
    }

    close(tmpfd);

    /* the steps stay counted until the files are swapped: the progress
       bar after a sync showed the master write and swap as 45% */
    if (!USR_CANCEL)
    {
        /* Update the master index headers. */
        tcmh = commit_mh;
        tcmh.tch.entry_count += tch.entry_count;
        tcmh.tch.datasize = sizeof(struct master_header)
            + sizeof(struct index_entry) * tcmh.tch.entry_count
            + tch.datasize;
        tcmh.dirty = false;
        tcmh.commitid++;

        bool master_written = write_master(&tcmh);
#ifdef TAGCACHE_SORT_FIELDS
        master_written = master_written && write_sort_files()
                         && write_order_mark(tcmh.commitid);
#endif
        tempbuf_size = commit_full_size;
        commit_idx = NULL;
        if (!master_written)
            goto commit_error;

        /* all written: from here on, a reboot finishes the commit, and
           checks it by what was written */
        journal.state = JOURNAL_SWAPPING;
        journal.commitid = tcmh.commitid;
        for (i = 0; i < SWAP_FILES; i++)
        {
            char from[32], to[32];
            journal.new_size[i] = swap_names(i, from, to, sizeof(to)) ?
                                  swap_file_size(from) : -1;
        }
        if (!write_journal(&journal))
            goto commit_error;
        journal_written = false;
        if (!commit_swap_or_undo(&journal))
            goto commit_error;
#ifdef TAGCACHE_SORT_FIELDS
        initials_commit = tcmh.commitid;
        /* the lists by the files as they're sorted now */
        sortkey_set_first(commit_first);
#endif

        logf("tagcache committed");
        song_count = -1;
        tagcache_commit_finalize();

#if defined(HAVE_TC_RAMCACHE)
        if (ramcache_buffer_stolen)
        {
            tempbuf = NULL;
            tempbuf_size = 0;
            ramcache_buffer_stolen = false;
            tcrc_buffer_unlock();
        }

        /* Reload tagcache only if we committed new entries */
        if (tc_stat.ramcache_allocated > 0 && tch.entry_count > 0)
            tagcache_start_scan();
#endif /* HAVE_TC_RAMCACHE */

        rc = true;
    } /*!USR_CANCEL*/

commit_error:
    /* by the free space, before the undo frees what was written: errno
       isn't the failed write's here */
    no_room = !rc && !room_for(1024);
    tc_stat.commit_step = 0;
#ifdef TAGCACHE_SORT_FIELDS
    sort_pairs = NULL; /* in the buffer */
    sort_pair_count = 0;
    sort_values_size = 0;
#endif
    if (commit_idx)
    {
        tempbuf_size = commit_full_size;
        commit_idx = NULL;
    }
    if (journal_written)
        commit_undo(&journal);
#ifdef TAGCACHE_SORT_FIELDS
    /* those of the database as it stayed */
    if (initials_commit < 0)
        initials_load();
#endif
#ifdef HAVE_TC_RAMCACHE
    if (ramcache_buffer_stolen)
    {
        tempbuf = NULL;
        tempbuf_size = 0;
        tcrc_buffer_unlock();
    }
#endif /* HAVE_TC_RAMCACHE */

    read_lock--;
#if !defined(PLUGIN) && !defined(__PCTOOL__)
    /* what waited through the commit, at the disk's next idle */
    run_command_queue(false);
#endif

#if defined(HAVE_DIRCACHE) && !defined(PLUGIN) && !defined(__PCTOOL__)
    if (tempbuf_taken)
        free_tempbuf();
#endif
#ifdef HAVE_DIRCACHE
    /* Resume the dircache, if we stole the buffer. */
    if (dircache_buffer_stolen)
    {
        free_tempbuf();
        dircache_resume();
    }
#endif /* HAVE_DIRCACHE */

    /* as a commit refused for room: not tried again at each boot without
       the message; and one without a database put off for memory */
    if (no_room || commit_memory_drop)
        remove_scan_files();
    return rc;
}

void tagcache_commit_finalize(void)
{
    tc_stat.ready = check_all_headers();
    tc_stat.readyvalid = true;
}

#if !defined(PLUGIN)
#ifndef __PCTOOL__

static bool modify_numeric_entry(int masterfd, int idx_id, int tag, long data)
{
    struct index_entry idx;

    if (!tc_stat.ready)
        return false;

    if (!TAGCACHE_IS_NUMERIC(tag))
        return false;

    if (!get_index(masterfd, idx_id, &idx, false))
        return false;

    idx.tag_seek[tag] = data;
    idx.flag |= FLAG_DIRTYNUM;

    return write_index(masterfd, idx_id, &idx);
}

#if 0
bool tagcache_modify_numeric_entry(struct tagcache_search *tcs,
                                   int tag, long data)
{
    struct master_header myhdr;

    if (tcs->masterfd < 0)
    {
        if ( (tcs->masterfd = open_master_fd(&myhdr, true)) < 0)
            return false;
    }

    return modify_numeric_entry(tcs->masterfd, tcs->idx_id, tag, data);
}
#endif

static bool command_queue_is_full(void)
{
    int next;

    next = command_queue_widx + 1;
    if (next >= TAGCACHE_COMMAND_QUEUE_LENGTH)
        next = 0;

    return (next == command_queue_ridx);
}

/* What's queued, into the master file (and the database in memory), with
   the queue's mutex held. keep: written and left queued as well, all of it
   values set, not added to, for a write again */
static void command_queue_write(bool keep)
{
    struct master_header myhdr;
    int masterfd;

    /* not to be had, as after a rebuild took the files: what's queued waits
       for the next try, and the queue stays free for playback to add to, which
       otherwise waited on it from then on */
    if ( (masterfd = open_master_fd(&myhdr, true)) < 0)
        return;

    for (int ridx = command_queue_ridx; ridx != command_queue_widx; )
    {
        struct tagcache_command_entry *ce = &command_queue[ridx];

        switch (ce->command)
        {
            case CMD_UPDATE_MASTER_HEADER:
            {
                close(masterfd);
                update_master_header();

                /* Re-open the masterfd. */
                if ( (masterfd = open_master_fd(&myhdr, true)) < 0)
                    return;

                break;
            }
            case CMD_UPDATE_NUMERIC:
            {
                modify_numeric_entry(masterfd, ce->idx_id, ce->tag, ce->data);
                break;
            }
        }

        if (++ridx >= TAGCACHE_COMMAND_QUEUE_LENGTH)
            ridx = 0;
        if (!keep)
            command_queue_ridx = ridx;
    }

    close(masterfd);

    if (!keep)
        tc_stat.queue_length = 0;
}

/* the storage thread's, at the disk's idle */
static void command_queue_sync_callback(void)
{
    mutex_lock(&command_queue_mutex);
    /* Not inside a commit (read_lock): written to the old master, which the
       commit's new one replaces, the plays and ratings were lost. They wait
       for the database's thread to register this again after it; what was
       queued before it is in the master it read (commit()). */
    if (!read_lock)
        command_queue_write(false);
    mutex_unlock(&command_queue_mutex);
}

static void run_command_queue(bool force)
{
    if (COMMAND_QUEUE_IS_EMPTY)
        return;

    /* At once: on the database's thread, as at USB and with the queue full,
       never inside a commit; and from tree_flush() as USB connects, which
       may be inside one (read_lock). Then into the old master too, which a
       reset or power loss before the swap leaves in place (commit_recover()
       undoes the commit), and kept queued, for the new one after the swap.
       Sleep's flush takes the storage thread's way, which leaves a commit's
       queue alone; a power-off is refused during a commit's steps and waits
       for the rest of it, or with an empty battery flushes nothing. */
    if (force || command_queue_is_full())
    {
        mutex_lock(&command_queue_mutex);
        command_queue_write(read_lock > 0);
        mutex_unlock(&command_queue_mutex);
    }
    else
        register_storage_idle_func(command_queue_sync_callback);
}

static void queue_command(int cmd, long idx_id, int tag, long data)
{
    while (1)
    {
        int next;

        mutex_lock(&command_queue_mutex);
        next = command_queue_widx + 1;
        if (next >= TAGCACHE_COMMAND_QUEUE_LENGTH)
            next = 0;

        /* Make sure queue is not full. */
        if (next != command_queue_ridx)
        {
            struct tagcache_command_entry *ce = &command_queue[command_queue_widx];

            ce->command = cmd;
            ce->idx_id = idx_id;
            ce->tag = tag;
            ce->data = data;

            command_queue_widx = next;

            tc_stat.queue_length++;

            mutex_unlock(&command_queue_mutex);
            break;
        }

        /* Queue is full, try again later... */
        mutex_unlock(&command_queue_mutex);
        /* ...unless a failed swap waits for its retry: nothing drains the
           queue while the master can't be opened, and a caller that didn't
           check tc_stat.ready would wait here until the next commit or
           boot. The change is lost, as when the database is off. */
        if (swap_pending)
        {
            logf("tagcache: command %d dropped, a swap waits", cmd);
            return;
        }
        sleep(1);
    }
}

long tagcache_increase_serial(void)
{
    long old;

    if (!tc_stat.ready)
        return -2;

    while (read_lock)
        sleep(1);

    old = current_tcmh.serial++;
    queue_command(CMD_UPDATE_MASTER_HEADER, 0, 0, 0);

    return old;
}

static long rating_generation, plays_generation;

void tagcache_update_numeric(int idx_id, int tag, long data)
{
    if (tag == tag_rating)
        rating_generation++;
    else if (tag == tag_playcount || tag == tag_lastplayed)
        plays_generation++;
    if (tag == tag_playcount || tag == tag_lastelapsed)
        states_generation++;
    queue_command(CMD_UPDATE_NUMERIC, idx_id, tag, data);
}

long tagcache_runtime_generation(bool ratings)
{
    return ratings ? rating_generation : plays_generation;
}

/* the entries, those removed too: as many as a pass over them can give */
int tagcache_entry_count(void)
{
    return current_tcmh.tch.entry_count;
}

/* The playlist's and the lists' room for the library, set once at boot from
   the database, with no music playing, by playlist_init() and
   tree_mem_init(): a library larger than their settings has all its songs
   in Shuffle Songs and in a playlist of Songs, and Songs whole, with its
   Sort By, years and covers, rather than in windows of the setting's size.
   The settings stay the least: a library within them costs nothing more,
   and memory isn't taken later, while music may play.

   The songs are the master header's entries, read already by the boot:
   those removed, the podcasts and the books are among them, so it's never
   short. Rounded up with 1000 more, for songs a sync adds before the next
   boot; at most LIBRARY_ROWS_MAX. The lists' names' room is as large as
   Songs needs: the title file's data, which its rows' names are copied from
   (no longer than that, its entries' headers aside), 12 B a row for its
   sort, and room for the albums' places and bars; at least the setting's
   40 B a row.

   Each room is either the setting's or the whole library's, nothing
   between: a part of the lists would still be windows. It's the library's
   if that takes at most an eighth of what is free, and leaves
   LIBRARY_AUDIO_FLOOR, once the database has all its memory (the paths'
   and names' room load_ramcache() takes after the boot) and this room's
   setting and the rooms set before it are counted. What is free, and that
   later memory, are as the database's thread found them at boot, before the
   menu's thread goes on and the database's thread loads more (as the paths'
   room, at a boot that makes Finder's playlists again): the same library
   and memory give the same rooms at every boot, which Songs' order file and
   the lists' playlists go by (two values each, changing only with the
   database or the memory). Where a room keeps the setting's, health.log
   says so. A library grown past what the boot set, or past the most, has
   its play cut, which is said once.

   What the library's takes from the audio buffer, on the iPod (the
   simulator's entries are larger, of 64-bit pointers):
     the playlist: 16 B a song (its index, 4, and its dircache reference,
                   12, which is also Shuffle Albums' room) over the setting,
                   32000 by default;
     the lists:    an entry of 20 B a row over the setting, 20000 by
                   default, and the names' room over the setting's 800 KB:
                   45 B a row in all with titles of 17 B, 85 with 60 B ones
                   (the simulator's 33174 songs: 1.58 MB, 2.97 MB).
     songs  rows   playlist  lists (17 B titles)
     13000  14000  0         0
     33174  35000  +48 KB    +1.1 MB (60 B titles: +2.5 MB)
     65000  65000  +528 KB   +3.1 MB
   With 32 MB the lists keep the setting's room at 65000 songs, and at 33174
   of 60 B titles; the playlist too at 65000 once the dircache has its 3 MB.
   The simulator's buffers of 32 MB, less a device's dircache, left the
   music 10 MB at 33174 songs with the library's rooms, and 2.7 MB at 65000
   with the settings', as before them. */
#if defined(HAVE_TC_RAMCACHE) && defined(HAVE_RW_LARGE_LIBRARY) \
    && !defined(__PCTOOL__) && !defined(PLUGIN)
#define LIBRARY_ROWS_MAX    65000
#define LISTS_EXTRA_ROWS    64  /* past the songs: the rows at the top of Songs */
#define LIBRARY_SHARE       8   /* of what is free, the most a room takes */
#define LIBRARY_AUDIO_FLOOR (8 * 1024 * 1024) /* left for the music and the
                                                 boot's skins, fonts, years */

/* free as the database's thread had its memory at boot, the database's
   memory still to come then, and what the rooms set since have taken */
static size_t boot_free, boot_later;
static size_t rooms_taken;

static int library_rows(void)
{
    const int entries = tagcache_entry_count();
    return entries > 0 ? MIN(ALIGN_UP(entries + 1000, 1000), LIBRARY_ROWS_MAX)
                       : 0;
}

/* a tag file's header, zero without it; the database's state as it was,
   unlike open_tag_fd() */
static void tag_header(int tag, struct tagcache_header *tch)
{
    char fname[MAX_PATH];
    const int fd = open_pathfmt(fname, sizeof(fname), O_RDONLY,
                                "%s/" TAGCACHE_FILE_INDEX, tc_stat.db_path, tag);
    const bool ok = fd >= 0
        && read_tagcache_header(fd, tch) == sizeof(struct tagcache_header)
        && tch->magic == TAGCACHE_MAGIC;
    if (fd >= 0)
        close(fd);
    if (!ok)
        memset(tch, 0, sizeof(*tch));
}

/* the database's memory still to come at boot: its paths' and names' room,
   as ram_names_alloc() takes it with ram_paths_needed()'s size. With the
   free memory, before the thread loads it: a boot that makes Finder's
   playlists again loads it before the rooms are set */
static size_t library_later(void)
{
    struct tagcache_header paths;
    tag_header(tag_filename, &paths);
    return (size_t)current_tcmh.tch.entry_count
           * (sizeof(struct path_name) + sizeof(uint32_t))
           + (size_t)MAX(paths.datasize, 0);
}

/* The library's room for a room of base bytes as set, extra more: the share
   at most, and the floor left, of what is free past the database's later
   memory and the rooms set; it's counted with them */
static bool library_room_fits(const char *what, size_t base, size_t extra)
{
    const size_t used = boot_later + rooms_taken + base;
    const size_t avail = boot_free > used ? boot_free - used : 0;
    const bool fits = extra <= avail / LIBRARY_SHARE
                      && avail - extra >= LIBRARY_AUDIO_FLOOR;
    rooms_taken += base + (fits ? extra : 0);
    if (!fits)
        health_note("library: %s kept to the setting, for want of %lu KB of"
                    " %lu KB free", what, (unsigned long)(extra / 1024),
                    (unsigned long)(avail / 1024));
    return fits;
}

/* Songs' names' room for rows: its titles, its sort (songs_sort_room():
   8 B a song of keys, the albums' 2 B each, then the rows' numbers twice,
   4 B a song, or the albums' places by date, 8 B each, whichever is more),
   and the bars over its albums, 16 B each (song_groups()), once they're
   made; the albums at most twice the album file's names, those of other
   album artists aside, and 64 KB to spare */
static size_t songs_names_room(int rows)
{
    struct tagcache_header titles, albums;
    tag_header(tag_title, &titles);
    tag_header(tag_album, &albums);
    const size_t n_albums = MIN((size_t)MAX(albums.entry_count, 0) * 2,
                                (size_t)rows);
    return (size_t)MAX(titles.datasize, 0) + 8 * (size_t)rows
           + 2 * n_albums + MAX(4 * (size_t)rows, 8 * n_albums)
           + 16 * n_albums + 64 * 1024;
}
#endif

/* tagcache_thread(), as its memory is set at boot */
static inline void library_boot_free(void)
{
#ifdef LIBRARY_ROWS_MAX
    boot_free = core_available();
    boot_later = library_later();
#endif
}

int tagcache_playlist_room(int setting, size_t entry_bytes)
{
#ifdef LIBRARY_ROWS_MAX
    const int rows = library_rows();
    const size_t base = (size_t)setting * entry_bytes;
    if (rows <= setting)
    {
        rooms_taken += base;
        return setting;
    }
    return library_room_fits("the playlist", base,
                             (size_t)(rows - setting) * entry_bytes)
           ? rows : setting;
#else
    (void)entry_bytes;
    return setting;
#endif
}

void tagcache_lists_room(int setting, size_t entry_bytes, int *rows,
                         int *names_size)
{
    *rows = setting;
    *names_size = setting * AVERAGE_FILENAME_LENGTH;
#ifdef LIBRARY_ROWS_MAX
    const size_t base = (size_t)setting * entry_bytes + *names_size;
    const int library = library_rows();
    if (library <= 0 || library + LISTS_EXTRA_ROWS <= setting)
    {
        rooms_taken += base;
        return;
    }
    const int r = library + LISTS_EXTRA_ROWS;
    const size_t room = songs_names_room(r); /* its headers read once */
    const size_t names = MAX(room, (size_t)*names_size);
    if (library_room_fits("the lists", base,
                          (size_t)(r - setting) * entry_bytes
                          + names - *names_size))
    {
        *rows = r;
        *names_size = names;
    }
#else
    (void)entry_bytes;
#endif
}

/* whether files are found in memory by their paths, all of them */
bool tagcache_finds_entries(void)
{
#ifdef HAVE_TC_RAMCACHE
    return tc_stat.ready && tc_stat.ramcache && ram_names_handle > 0;
#else
    return false;
#endif
}

/* the entry of a file, from memory, or -1 */
long tagcache_find_entry(const char *filename)
{
#ifdef HAVE_TC_RAMCACHE
    if (tagcache_finds_entries())
    {
        const long idx_id = find_path_name(ram_names_handle, ram_names_count,
                                           filename, NULL);
        if (idx_id >= 0 && idx_id < current_tcmh.tch.entry_count
            && !(tcramcache.hdr->indices[idx_id].flag & FLAG_DELETED))
            return idx_id;
    }
#endif
    (void)filename;
    return -1;
}

static void entry_numbers(int idx_id, const struct index_entry *idx,
                          struct tagcache_numbers *n)
{
    n->length = tc_find_tag(tag_length, idx_id, idx);
    n->playcount = tc_find_tag(tag_playcount, idx_id, idx);
    n->playtime = tc_find_tag(tag_playtime, idx_id, idx);
    n->rating = tc_find_tag(tag_rating, idx_id, idx);
    n->lastplayed = tc_find_tag(tag_lastplayed, idx_id, idx);
#if defined(HAVE_TC_RAMCACHE)
    n->kind = ram_kind(idx_id);
#else
    n->kind = 0;
#endif
}

/* a numeric tag's value queued for an entry, the newest, else its own */
static long queued_or(int tag, int idx_id, const struct index_entry *idx)
{
    for (int ridx = command_queue_widx; ridx != command_queue_ridx; )
    {
        if (--ridx < 0)
            ridx = TAGCACHE_COMMAND_QUEUE_LENGTH - 1;
        if (command_queue[ridx].command == CMD_UPDATE_NUMERIC
            && command_queue[ridx].idx_id == idx_id
            && command_queue[ridx].tag == tag)
            return command_queue[ridx].data;
    }
    return idx->tag_seek[tag];
}

/* One entry's numbers as they are now, the changes queued for it too: from
   memory only, as a skin asks each frame. Without the queue's lock, which the
   storage thread holds over the disk's writes as it empties the queue: Now
   Playing waited on it. Nothing here yields, and an entry written there has
   its memory changed before it leaves the queue, so it's one or the other. */
bool tagcache_get_numbers(int idx_id, struct tagcache_numbers *n)
{
#ifdef HAVE_TC_RAMCACHE
    if (!tc_stat.ready || !tc_stat.ramcache || !tcramcache.hdr || idx_id < 0
        || idx_id >= current_tcmh.tch.entry_count)
        return false;
    const struct index_entry *idx = &tcramcache.hdr->indices[idx_id];
    if (idx->flag & FLAG_DELETED)
        return false;
    n->length = queued_or(tag_length, idx_id, idx);
    n->playcount = queued_or(tag_playcount, idx_id, idx);
    n->playtime = queued_or(tag_playtime, idx_id, idx);
    n->rating = queued_or(tag_rating, idx_id, idx);
    n->lastplayed = queued_or(tag_lastplayed, idx_id, idx);
    n->kind = ram_kind(idx_id);
    return true;
#else
    (void)idx_id;
    (void)n;
    return false;
#endif
}

#ifdef HAVE_TC_RAMCACHE
/* the entry in memory, NULL without it */
static const struct index_entry *ram_entry(int idx_id)
{
    if (!tc_stat.ready || !tc_stat.ramcache || !tcramcache.hdr || idx_id < 0
        || idx_id >= current_tcmh.tch.entry_count)
        return NULL;
    const struct index_entry *idx = &tcramcache.hdr->indices[idx_id];
    return idx->flag & FLAG_DELETED ? NULL : idx;
}
#endif

bool tagcache_get_string(int idx_id, int tag, char *buf, size_t size)
{
#ifdef HAVE_TC_RAMCACHE
    const struct index_entry *idx = ram_entry(idx_id);
    if (!idx || !size || tag < 0 || tag >= TAG_COUNT
        || TAGCACHE_IS_NUMERIC(tag) || !tcramcache.hdr->tags[tag])
        return false;
    const char *s = get_tag_string(idx, tag);
    if (!s)
        return false;
    strmemccpy(buf, s, size);
    return true;
#else
    (void)idx_id; (void)tag; (void)buf; (void)size;
    return false;
#endif
}

long tagcache_get_numeric_ram(int idx_id, int tag)
{
#ifdef HAVE_TC_RAMCACHE
    const struct index_entry *idx = ram_entry(idx_id);
    if (!idx || tag < 0 || tag >= TAG_COUNT || !TAGCACHE_IS_NUMERIC(tag))
        return -1;
    return idx->tag_seek[tag];
#else
    (void)idx_id; (void)tag;
    return -1;
#endif
}

int tagcache_track_kind(int idx_id)
{
#ifdef HAVE_TC_RAMCACHE
    return tc_stat.ready ? ram_kind(idx_id) : 0;
#else
    (void)idx_id;
    return 0;
#endif
}

bool tagcache_track_compilation(int idx_id)
{
#ifdef HAVE_TC_RAMCACHE
    return tc_stat.ready && ram_compilation(idx_id);
#else
    (void)idx_id;
    return false;
#endif
}

bool tagcache_song_compilation(int idx_id)
{
#ifdef HAVE_TC_RAMCACHE
    const uint8_t *kind = tc_stat.ready ? ram_kinds_byte(idx_id) : NULL;
    return kind && (*kind & RAM_KIND_COMPILATION);
#else
    (void)idx_id;
    return false;
#endif
}

bool tagcache_kinds_known(void)
{
#ifdef HAVE_TC_RAMCACHE
    return tc_stat.ready && tc_stat.ramcache && ram_kinds_count > 0;
#else
    return false;
#endif
}

int tagcache_kind_if_known(int idx_id)
{
    return tagcache_kinds_known() ? tagcache_track_kind(idx_id) : -1;
}

int tagcache_path_kind(const char *path)
{
    return tagcache_track_kind(tagcache_find_entry(path));
}

int tagcache_id3_kind(const struct mp3entry *id3)
{
    return id3->tagcache_idx > 0 ? tagcache_track_kind(id3->tagcache_idx - 1)
                                 : tagcache_path_kind(id3->path);
}

bool tagcache_track_marked(int idx_id)
{
#ifdef HAVE_TC_RAMCACHE
    const uint8_t *kind = tc_stat.ready ? ram_kinds_byte(idx_id) : NULL;
    return kind && (*kind & RAM_KIND_MARKED);
#else
    (void)idx_id;
    return false;
#endif
}

void tagcache_book_one_place(int idx_id, int playing)
{
#ifdef HAVE_TC_RAMCACHE
    if (!tc_stat.ready || !tc_stat.ramcache || !tcramcache.hdr || idx_id < 0
        || idx_id >= current_tcmh.tch.entry_count)
        return;
    const int32_t album = tcramcache.hdr->indices[idx_id].tag_seek[tag_album];
    for (int i = 0; i < current_tcmh.tch.entry_count; i++)
    {
        /* the memory's place again at each: a queued change may wait */
        const struct index_entry *idx = &tcramcache.hdr->indices[i];
        if (i == idx_id || i == playing || idx->tag_seek[tag_album] != album
            || (idx->flag & FLAG_DELETED) || ram_kind(i) != 2)
            continue;
        const bool place = queued_or(tag_lastelapsed, i, idx) > 0;
        const bool offset = queued_or(tag_lastoffset, i, idx) > 0;
        if (place)
            tagcache_update_numeric(i, tag_lastelapsed, 0);
        if (offset)
            tagcache_update_numeric(i, tag_lastoffset, 0);
    }
#else
    (void)idx_id; (void)playing;
#endif
}

long tagcache_track_place(int idx_id)
{
#ifdef HAVE_TC_RAMCACHE
    if (!tc_stat.ready || !tc_stat.ramcache || !tcramcache.hdr || idx_id < 0
        || idx_id >= current_tcmh.tch.entry_count)
        return 0;
    const struct index_entry *idx = &tcramcache.hdr->indices[idx_id];
    return (idx->flag & FLAG_DELETED) ? 0 : queued_or(tag_lastelapsed, idx_id, idx);
#else
    (void)idx_id;
    return 0;
#endif
}

long tagcache_states_generation(void)
{
    return states_generation;
}

int tagcache_episode_state(int idx_id)
{
#ifdef HAVE_TC_RAMCACHE
    if (!tc_stat.ready || !tc_stat.ramcache || !tcramcache.hdr || idx_id < 0
        || idx_id >= current_tcmh.tch.entry_count)
        return EPISODE_PLAYED;
    const struct index_entry *idx = &tcramcache.hdr->indices[idx_id];
    const uint8_t *kind = ram_kinds_byte(idx_id);
    if ((idx->flag & FLAG_DELETED) || !kind)
        return EPISODE_PLAYED;
    if (queued_or(tag_lastelapsed, idx_id, idx) > 0)
        return EPISODE_STARTED;
    /* Finder's by its mark; another by its plays, as it has no mark */
    if (*kind & RAM_KIND_MARKED)
        return (*kind & RAM_KIND_UNPLAYED) ? EPISODE_NEW : EPISODE_PLAYED;
    return queued_or(tag_playcount, idx_id, idx) > 0 ? EPISODE_PLAYED : EPISODE_NEW;
#else
    (void)idx_id;
    return EPISODE_PLAYED;
#endif
}

int tagcache_match_entry(const int32_t *tag_seek)
{
#ifdef HAVE_TC_RAMCACHE
    return ram_entry_id((const struct index_entry *)tag_seek);
#else
    (void)tag_seek;
    return -1;
#endif
}

bool tagcache_set_unplayed(int idx_id, const char *path, bool unplayed)
{
#ifdef HAVE_TC_RAMCACHE
    uint8_t *kind = ram_kinds_byte(idx_id);
    if (!kind || !(*kind & RAM_KIND_MARKED) || !itunesdb_set_unplayed(path, unplayed))
        return false;
    if (unplayed)
        *kind |= RAM_KIND_UNPLAYED;
    else
        *kind &= ~RAM_KIND_UNPLAYED;
    states_generation++;
    return true;
#else
    (void)idx_id; (void)path; (void)unplayed;
    return false;
#endif
}

long tagcache_track_rating(const struct mp3entry *id3)
{
    struct tagcache_numbers n;
    return id3->tagcache_idx && tagcache_get_numbers(id3->tagcache_idx - 1, &n)
           ? n.rating : id3->rating;
}

long tagcache_track_playcount(const struct mp3entry *id3)
{
    struct tagcache_numbers n;
    return id3->tagcache_idx && tagcache_get_numbers(id3->tagcache_idx - 1, &n)
           ? n.playcount : id3->playcount;
}

/* An entry's tags in memory, each what tagcache_sort_key() gives for a
   number or a string of a sorted file, for a comparison of many of them:
   NULL where it would give them otherwise, as for an entry deleted, or
   without the database in memory */
const int32_t *tagcache_sort_keys(int idx_id)
{
#ifdef HAVE_TC_RAMCACHE
    if (tc_stat.ramcache && idx_id >= 0 && idx_id < current_tcmh.tch.entry_count
        && !(tcramcache.hdr->indices[idx_id].flag & FLAG_DELETED))
        return tcramcache.hdr->indices[idx_id].tag_seek;
#endif
    (void)idx_id;
    return NULL;
}

/* What an entry sorts by for a tag, from the database in memory: a number's
   value, or for a string of a sorted file its place there, which goes as the
   alphabet. 0 without the memory; -1 for a string of an entry deleted since,
   which names nothing (tagcache_tag_string() refuses it) and goes before
   every name. */
long tagcache_sort_key(int idx_id, int tag)
{
#ifdef HAVE_TC_RAMCACHE
    /* as it is in memory, without the queue, which has only what playing
       changes: nothing waited for in the middle of a sort */
    if (tc_stat.ramcache && idx_id >= 0 && idx_id < current_tcmh.tch.entry_count
        && (TAGCACHE_IS_NUMERIC(tag) || TAGCACHE_IS_SORTED(tag)))
    {
        const struct index_entry *idx = &tcramcache.hdr->indices[idx_id];
        /* a deleted entry's string places are sums of the strings now
           (delete_entry_in()), not places: one read there would leave the
           tag's file */
        if ((idx->flag & FLAG_DELETED) && !TAGCACHE_IS_NUMERIC(tag))
            return -1;
        return idx->tag_seek[tag];
    }
#endif
    (void)idx_id;
    (void)tag;
    return 0;
}

/* Each entry's file and what smart playlists go by, to read them only: from
   memory when the database is there, and its numbers as changed even if not
   yet written, as the queue has them */
bool tagcache_read_entries(void (*fn)(int idx_id, const char *filename,
                                      const struct tagcache_numbers *n,
                                      void *data),
                           void *data, bool names)
{
    struct tagcache_search tcs;
    struct master_header myhdr;
    struct index_entry idx;
    char buf[TAGCACHE_BUFSZ];

    if (!tagcache_search(&tcs, tag_filename))
        return false;
    const int masterfd = open_master_fd(&myhdr, false);
    if (masterfd < 0)
    {
        tagcache_search_finish(&tcs);
        return false;
    }
    for (int i = 0; i < myhdr.tch.entry_count; i++)
    {
        if (!get_index(masterfd, i, &idx, true) || (idx.flag & FLAG_DELETED)
            || (names && !tagcache_retrieve(&tcs, i, tag_filename, buf, sizeof(buf))))
            continue;
        struct tagcache_numbers n;
        entry_numbers(i, &idx, &n);
        fn(i, names ? buf : NULL, &n, data);
        /* now and then: music may play meanwhile */
        if (!(i & 63))
            yield();
    }
    close(masterfd);
    tagcache_search_finish(&tcs);
    return true;
}
#endif /* !__PCTOOL__ */

static bool write_tag(int fd, const char *tagstr, const char *datastr)
{
    char buf[512];
    const int bufsz = sizeof(buf);
    int i;

    snprintf(buf, bufsz, "%s=\"", tagstr);

    for (i = strlen(buf); i < (long)sizeof(buf)-4; i++)
    {
        if (*datastr == '\0')
            break;

        if (*datastr == '"' || *datastr == '\\')
            buf[i++] = '\\';

        else if (*datastr == '\n')
        {
            buf[i++] = '\\';
            buf[i] = 'n';
            continue;
        }

        buf[i] = *(datastr++);
    }

    str_setlen(buf, bufsz - 1);
    strmemccpy(&buf[i], "\" ", (bufsz - i - 1));

    write(fd, buf, i + 2);

    return true;
}

#ifndef __PCTOOL__

static bool read_tag(char *dest, long size,
                     const char *src, const char *tagstr)
{
    int pos;
    char current_tag[32];

    while (*src != '\0')
    {
        /* Skip all whitespace */
        while (*src == ' ')
            src++;

        if (*src == '\0')
            break;

        pos = 0;
        /* Read in tag name */
        while (*src != '=' && *src != ' ')
        {
            current_tag[pos] = *src;
            src++;
            pos++;

            if (*src == '\0' || pos >= (int) sizeof(current_tag))
                return false;
        }

        str_setlen(current_tag, pos);

        /* Read in tag data */

        /* Find the start. */
        while (*src != '"' && *src != '\0')
            src++;

        if (*src == '\0' || *(++src) == '\0')
            return false;

        /* Read the data: at most size - 1 bytes, for its NUL; a backslash
           at the line's end ends it too, as stepping over it read past the
           line */
        for (pos = 0; pos < size - 1; pos++)
        {
            if (*src == '\0')
                break;

            if (*src == '\\')
            {
                src++;
                if (*src == '\0')
                    break;
                if (*src == 'n')
                    dest[pos] = '\n';
                else
                    dest[pos] = *src;

                src++;
                continue;
            }

            if (*src == '\0')
                break;

            if (*src == '"')
            {
                src++;
                break;
            }

            dest[pos] = *(src++);
        }

        str_setlen(dest, pos);

        if (!strcasecmp(tagstr, current_tag))
            return true;
    }

    return false;
}

static int parse_changelog_line(int line_n, char *buf, void *parameters)
{
    struct index_entry idx;
    char tag_data[TAGCACHE_BUFSZ];
    int idx_id;
    long masterfd = (long)(intptr_t)parameters;
    const int import_tags[] = { tag_playcount, tag_rating, tag_playtime,
                                tag_lastplayed, tag_commitid, tag_lastelapsed,
                                tag_lastoffset, tag_dateadded };
    int i;
    (void)line_n;

    if (*buf == '#')
        return 0;

    /* logf("%d/%s", line_n, buf); */
    if (!read_tag(tag_data, sizeof tag_data, buf, "filename"))
    {
        logf("%d/filename missing", line_n);
        logf("-> %s", buf);
        return 0;
    }

    idx_id = find_index(tag_data);
    if (idx_id < 0)
    {
        logf("%d/entry not found", line_n);
        return 0;
    }

    if (!get_index(masterfd, idx_id, &idx, false))
    {
        logf("%d/failed to retrieve index entry", line_n);
        return 0;
    }

    /* Stop if tag has already been modified. */
    if (idx.flag & FLAG_DIRTYNUM)
        return 0;

    logf("%d/import: %s", line_n, tag_data);

    idx.flag |= FLAG_DIRTYNUM;
    for (i = 0; i < (long)(sizeof(import_tags)/sizeof(import_tags[0])); i++)
    {
        int data;

        if (!read_tag(tag_data, sizeof tag_data, buf,
                      tagcache_tag_to_str(import_tags[i])))
        {
            continue;
        }

        data = atoi(tag_data);
        if (data < 0)
            continue;

        idx.tag_seek[import_tags[i]] = data;

        if (import_tags[i] == tag_lastplayed && data >= current_tcmh.serial)
            current_tcmh.serial = data + 1;
        else if (import_tags[i] == tag_commitid && data >= current_tcmh.commitid)
            current_tcmh.commitid = data + 1;
    }

    return write_index(masterfd, idx_id, &idx) ? 0 : -5;
}

bool tagcache_import_changelog(void)
{
    struct master_header myhdr;
    struct tagcache_header tch;
    int clfd;
    long masterfd;
    char buf[2048];
    const int bufsz = sizeof(buf);

    if (!tc_stat.ready)
        return false;

    while (read_lock)
        sleep(1);

    clfd = open_db_fd(TAGCACHE_FILE_CHANGELOG, O_RDONLY);
    if (clfd < 0)
    {
        logf("failure to open changelog");
        return false;
    }

    if ( (masterfd = open_master_fd(&myhdr, true)) < 0)
    {
        close(clfd);
        return false;
    }

    write_lock++;
#ifdef TAGCACHE_SORT_FIELDS
    const int32_t commitid = current_tcmh.commitid;
#endif

    filenametag_fd = open_tag_fd(&tch, tag_filename, false);

    fast_readline(clfd, buf, bufsz, (void *)(intptr_t)masterfd,
                  parse_changelog_line);

    close(clfd);
    close(masterfd);

    if (filenametag_fd >= 0)
    {
        close(filenametag_fd);
        filenametag_fd = -1;
    }

    write_lock--;

#ifdef TAGCACHE_SORT_FIELDS
    if (update_master_header() && current_tcmh.commitid != commitid)
        order_mark_follow(commitid);
#else
    update_master_header();
#endif

    return true;
}

#endif /* !__PCTOOL__ */

#ifndef __PCTOOL__
/* the runtime values into an entry: false when it had them */
static bool runtime_set(struct index_entry *idx,
                        const struct tagcache_runtime *rt)
{
    const long values[] = {
        rt->playcount, rt->rating, rt->lastplayed, rt->playtime, rt->commitid,
        rt->lastelapsed, rt->lastoffset, rt->dateadded, rt->date, rt->year
    };
    static const unsigned char tags[] = {
        tag_playcount, tag_rating, tag_lastplayed, tag_playtime, tag_commitid,
        tag_lastelapsed, tag_lastoffset, tag_dateadded, tag_date, tag_year
    };
    bool changed = false;
    for (unsigned i = 0; i < ARRAYLEN(tags); i++)
    {
        changed |= idx->tag_seek[tags[i]] != values[i];
        idx->tag_seek[tags[i]] = values[i];
    }
    return changed;
}

/* Calls update() with the filename and runtime values of every entry, and
   writes them back if it returns more than 0 and they changed, or removes
   the entry if it returns less than 0. One pass, for
   imports too big to look each file up. False if an entry's counts couldn't
   be written, or it couldn't be removed: the import is then done again, rather
   than noted as done with the disk's old counts and ratings, or a song whose
   file is gone, back after a reboot. */
bool tagcache_update_runtime(int (*update)(const char *filename,
                                           struct tagcache_runtime *rt,
                                           void *data),
                             void *data)
{
    struct tagcache_search tcs;
    struct master_header myhdr;
    struct index_entry idx;
    char buf[TAGCACHE_BUFSZ];
    int masterfd;

    if (!tagcache_search(&tcs, tag_filename))
        return false;

    masterfd = open_master_fd(&myhdr, true);
    if (masterfd < 0)
    {
        tagcache_search_finish(&tcs);
        return false;
    }
    int fds[TAG_COUNT];
    for (int tag = 0; tag < TAG_COUNT; tag++)
        fds[tag] = -1;
    int deleted = 0;
    bool redated = false;
    bool failed = false;

    for (int i = 0; i < myhdr.tch.entry_count; i++)
    {
        if (import_phase == TAGCACHE_IMPORT_COUNTS)
        {
            import_done = i;
            import_total = myhdr.tch.entry_count;
        }
        /* From memory when the database is there, as it is for Play Counts
           on every connection to a computer. Only an entry that changes is
           read from the disk: the copy in memory has seeks of its own. */
        /* one that can't be read, or whose name can't, is left as it is, as
           one iTunesDB hasn't: failed for it, the import would be done at
           every boot, and Play Counts never written */
        if (!get_index(masterfd, i, &idx, true)
            || !tagcache_retrieve(&tcs, i, tag_filename, buf, sizeof(buf)))
            continue;

        struct tagcache_runtime rt = {
            idx.tag_seek[tag_playcount], idx.tag_seek[tag_rating],
            idx.tag_seek[tag_lastplayed], idx.tag_seek[tag_playtime],
            idx.tag_seek[tag_commitid], idx.tag_seek[tag_lastelapsed],
            idx.tag_seek[tag_lastoffset], idx.tag_seek[tag_dateadded],
            idx.tag_seek[tag_date], idx.tag_seek[tag_year]
        };
        const long dates[] = { rt.dateadded, rt.date, rt.year };
        int action = update(buf, &rt, data);
        if (action < 0)
        {
            /* a file that is gone, like the files a sync replaced */
            if (delete_entry_in(i, masterfd, myhdr.tch.entry_count, fds,
                                true))
            {
                deleted++;
#if !defined(__PCTOOL__) && !defined(PLUGIN)
                lp_gone_note(buf);
#endif
            }
            else
                failed = true;
        }
        else if (action > 0 && runtime_set(&idx, &rt))
        {
            /* the disk's copy, written back changed: one that can't be read
               leaves the counts unset, and the import to be done again */
            if (get_index(masterfd, i, &idx, false))
            {
                runtime_set(&idx, &rt);
                idx.flag |= FLAG_DIRTYNUM;
                failed |= !write_index(masterfd, i, &idx);
                redated |= rt.dateadded != dates[0] || rt.date != dates[1]
                           || rt.year != dates[2];
            }
            else
                failed = true;
        }
        do_timed_yield();
    }
    if (deleted > 0)
    {
#if !defined(__PCTOOL__) && !defined(PLUGIN)
        lp_gone_flush();
#endif
        sweep_unused_tags(masterfd, myhdr.tch.entry_count, fds);
    }
    /* what's made from the database goes by this, and is out of date: Cover Flow's
       albums and the prepared lists of songs; with a date changed, the albums'
       dates and the albums added last too */
    const bool changed = deleted > 0 || redated;
    if (changed)
        current_tcmh.commitid++;

    for (int tag = 0; tag < TAG_COUNT; tag++)
    {
        if (fds[tag] >= 0)
            close(fds[tag]);
    }
    failed |= close(masterfd) < 0;
    tagcache_search_finish(&tcs);
#ifdef TAGCACHE_SORT_FIELDS
    if (update_master_header() && changed)
        order_mark_follow(current_tcmh.commitid - 1);
#else
    update_master_header();
#endif
    return !failed;
}

bool tagcache_runtime_by_hash(void (*seen)(uint64_t hash,
                                           const struct tagcache_runtime *rt,
                                           void *data),
                              void *data)
{
#ifdef HAVE_TC_RAMCACHE
    /* every entry's path in memory, as tagcache_update_runtime() reads
       them, and the names whole and of the database as it is */
    if (!ram_paths_all() || ram_names_handle <= 0)
        return false;
    /* and the files that pass opens, which fail it as they would there */
    struct tagcache_search tcs;
    if (!tagcache_search(&tcs, tag_filename))
        return false;
    struct master_header myhdr;
    const int masterfd = open_master_fd(&myhdr, true);
    if (masterfd < 0)
    {
        tagcache_search_finish(&tcs);
        return false;
    }
    const struct path_name *names = core_get_data_pinned(ram_names_handle);
    bool distinct = true;
    for (long k = 1; k < ram_names_count && distinct; k++)
        distinct = names[k].hash != names[k - 1].hash;
    for (long k = 0; distinct && k < ram_names_count; k++)
    {
        const long i = names[k].idx_id;
        if (import_phase == TAGCACHE_IMPORT_COUNTS)
        {
            import_done = k;
            import_total = ram_names_count;
        }
        /* as get_index() takes it from memory */
        if (i < 0 || i >= myhdr.tch.entry_count
            || i >= current_tcmh.tch.entry_count
            || (tcramcache.hdr->indices[i].flag & FLAG_DELETED))
            continue;
        const struct index_entry *idx = &tcramcache.hdr->indices[i];
        const struct tagcache_runtime rt = {
            idx->tag_seek[tag_playcount], idx->tag_seek[tag_rating],
            idx->tag_seek[tag_lastplayed], idx->tag_seek[tag_playtime],
            idx->tag_seek[tag_commitid], idx->tag_seek[tag_lastelapsed],
            idx->tag_seek[tag_lastoffset], idx->tag_seek[tag_dateadded],
            idx->tag_seek[tag_date], idx->tag_seek[tag_year]
        };
        seen(names[k].hash, &rt, data);
        if ((k & 255) == 0)
            do_timed_yield();
    }
    core_put_data_pinned((void *)names);
    close(masterfd);
    tagcache_search_finish(&tcs);
    return distinct;
#else
    (void)seen;
    (void)data;
    return false;
#endif
}

void tagcache_raise_commitid(void)
{
    current_tcmh.commitid++;
#ifdef TAGCACHE_SORT_FIELDS
    if (update_master_header())
        order_mark_follow(current_tcmh.commitid - 1);
#else
    update_master_header();
#endif
}
#endif /* !__PCTOOL__ */

bool tagcache_create_changelog(struct tagcache_search *tcs)
{
    struct master_header myhdr;
    struct index_entry idx;
    char buf[TAGCACHE_BUFSZ];
    const int bufsz = sizeof(buf);
    char temp[32];
    int clfd;
    int i, j;

    if (!tc_stat.ready)
        return false;

    if (!tagcache_search(tcs, tag_filename))
        return false;

    /* Initialize the changelog */
    clfd = open_db_fd(TAGCACHE_FILE_CHANGELOG, O_WRONLY | O_CREAT | O_TRUNC);
    if (clfd < 0)
    {
        logf("failure to open changelog");
        tagcache_search_finish(tcs);
        return false;
    }

    if (tcs->masterfd < 0)
    {
        if ( (tcs->masterfd = open_master_fd(&myhdr, false)) < 0)
        {
            close(clfd);
            tagcache_search_finish(tcs);
            return false;
        }
    }
    else
    {
        lseek(tcs->masterfd, 0, SEEK_SET);
        read_master_header(tcs->masterfd, &myhdr);
    }

    write(clfd, "## Changelog version 1\n", 23);

    for (i = 0; i < myhdr.tch.entry_count; i++)
    {
        if (read_index_entries(tcs->masterfd, &idx, 1) != sizeof(struct index_entry))
        {
            logf("read error #9");
            tagcache_search_finish(tcs);
            close(clfd);
            return false;
        }

        /* Skip until the entry found has been modified. */
        if (! (idx.flag & FLAG_DIRTYNUM) )
            continue;

        /* Skip deleted entries too. */
        if (idx.flag & FLAG_DELETED)
            continue;

        /* Now retrieve all tags. */
        for (j = 0; j < TAG_COUNT; j++)
        {
            if (TAGCACHE_IS_NUMERIC(j))
            {
                itoa_buf(temp, sizeof temp, (int)idx.tag_seek[j]);
                write_tag(clfd, tagcache_tag_to_str(j), temp);
                continue;
            }

            tcs->type = j;
            tagcache_retrieve(tcs, i, tcs->type, buf, bufsz);
            write_tag(clfd, tagcache_tag_to_str(j), buf);
        }

        write(clfd, "\n", 1);
        do_timed_yield();
    }

    close(clfd);

    tagcache_search_finish(tcs);

    return true;
}

/* masterfd is the master file, open for writing, with count entries, and
   fds[] the tag files, opened as needed and left open for the next one:
   closing each after a write made a deletion take a tenth of a second.
   With sweep_after, the tags it leaves unused are deleted later by
   sweep_unused_tags(), for all the entries deleted at once. buf is the room
   its file's name is read into: build_idx_buf on the database's thread,
   whose scan and commit use it too; another thread's own room elsewhere. */
static bool delete_entry_with(long idx_id, int masterfd, long count, int *fds,
                              bool sweep_after, char *buf, long bufsz)
{
    int tag, i;
    struct index_entry idx, myidx;
    int in_use[TAG_COUNT];

    logf("delete_entry(): %ld", idx_id);

#ifdef HAVE_TC_RAMCACHE
    /* At first mark the entry removed from ram cache. */
    if (tc_stat.ramcache)
        tcramcache.hdr->indices[idx_id].flag |= FLAG_DELETED;
#endif

    lseek(masterfd, sizeof(struct master_header)
          + idx_id * sizeof(struct index_entry), SEEK_SET);
    if (read_index_entries(masterfd, &myidx, 1) != sizeof(struct index_entry))
    {
        logf("delete_entry(): read error");
        return false;
    }

    if (myidx.flag & FLAG_DELETED)
    {
        logf("delete_entry(): already deleted!");
        return false;
    }

    myidx.flag |= FLAG_DELETED;
    lseek(masterfd, -(off_t)sizeof(struct index_entry), SEEK_CUR);
    if (write_index_entries(masterfd, &myidx, 1) != sizeof(struct index_entry))
    {
        logf("delete_entry(): write_error #1");
        return false;
    }

    /* Now check which tags are no longer in use (if any): a look at every
       entry for each deleted one, which took a sync that replaced 9000 files
       many minutes; those are left to one sweep after */
    for (tag = 0; tag < TAG_COUNT; tag++)
        in_use[tag] = sweep_after;
#ifdef HAVE_TC_RAMCACHE
    /* its own, and the sweep from memory has no names to go by */
    if (sweep_after && tc_stat.ramcache)
        in_use[tag_filename] = 0;
#endif

    lseek(masterfd, sizeof(struct master_header), SEEK_SET);
    for (i = 0; i < count && !sweep_after; i++)
    {
        struct index_entry *idxp;

#ifdef HAVE_TC_RAMCACHE
        /* Use RAM DB if available for greater speed */
        if (tc_stat.ramcache)
            idxp = &tcramcache.hdr->indices[i];
        else
#endif
        {
            if (read_index_entries(masterfd, &idx, 1) != sizeof(struct index_entry))
            {
                logf("delete_entry(): read error #2");
                return false;
            }
            idxp = &idx;
        }

        if (idxp->flag & FLAG_DELETED)
            continue;

        for (tag = 0; tag < TAG_COUNT; tag++)
        {
            if (TAGCACHE_IS_NUMERIC(tag))
                continue;

            if (idxp->tag_seek[tag] == myidx.tag_seek[tag])
                in_use[tag]++;
        }
    }

    /* Now delete all tags no longer in use. */
    for (tag = 0; tag < TAG_COUNT; tag++)
    {
        struct tagcache_header tch;
        int oldseek = myidx.tag_seek[tag];

        if (TAGCACHE_IS_NUMERIC(tag))
            continue;

        /**
         * Replace tag seek with a hash value of the field string data.
         * That way runtime statistics of moved or altered files can be
         * resurrected.
         */
#ifdef HAVE_TC_RAMCACHE
        if (tc_stat.ramcache && tag != tag_filename)
        {
            struct tagfile_entry *tfe;
            int32_t *seek = &tcramcache.hdr->indices[idx_id].tag_seek[tag];

            /* crc_32 is assumed not to yield (why would it...?) */
            tfe = (struct tagfile_entry *)&tcramcache.hdr->tags[tag][*seek];
            *seek = crc_32(tfe->tag_data, strlen(tfe->tag_data), 0xffffffff);
            myidx.tag_seek[tag] = *seek;
        }
        else
#endif /* HAVE_TC_RAMCACHE */
        {
            struct tagfile_entry tfe;

            /* Open the index file, which contains the tag names. */
            if (fds[tag] < 0
                && (fds[tag] = open_tag_fd(&tch, tag, true)) < 0)
                return false;

            /* Skip the header block */
            lseek(fds[tag], myidx.tag_seek[tag], SEEK_SET);

            switch (read_tagfile_entry_and_tag(fds[tag], &tfe,
                                               buf, bufsz))
            {
                case e_SUCCESS_LEN_ZERO:
                    logf("deleted_entry(): SUCCESS");
                    /* FALL THROUGH */
                case e_SUCCESS:
                     break;
                case e_ENTRY_SIZEMISMATCH:
                    logf("delete_entry(): read error #3");
                    return false;
                case e_TAG_TOOLONG:
                    logf("too long tag #4");
                    return false;
                case e_TAG_SIZEMISMATCH:
                    logf("delete_entry(): read error #3");
                    return false;
            }

            myidx.tag_seek[tag] = crc_32(buf, strlen(buf), 0xffffffff);
        }

        if (in_use[tag])
        {
            logf("in use: %d/%d", tag, in_use[tag]);
            continue;
        }

#ifdef HAVE_TC_RAMCACHE
        /* Delete from ram. */
        if (tc_stat.ramcache && tag != tag_filename)
        {
            struct tagfile_entry *tagentry =
                    (struct tagfile_entry *)&tcramcache.hdr->tags[tag][oldseek];
            str_setlen(tagentry->tag_data, 0);
        }
#endif /* HAVE_TC_RAMCACHE */

        /* Open the index file, which contains the tag names. */
        if (fds[tag] < 0
            && (fds[tag] = open_tag_fd(&tch, tag, true)) < 0)
            return false;

        /* Skip the header block */
        lseek(fds[tag], oldseek + sizeof(struct tagfile_entry), SEEK_SET);

        /* Debug, print 10 first characters of the tag
        read(fd, buf, 10);
        buf[10]='\0';
        logf("TAG:%s", buf);
        lseek(fd, -10, SEEK_CUR);
        */

        /* Write first data byte in tag as \0 */
        write(fds[tag], "", 1);
    }

    /* Write index entry back into master index. */
    lseek(masterfd, sizeof(struct master_header) +
          (idx_id * sizeof(struct index_entry)), SEEK_SET);
    if (write_index_entries(masterfd, &myidx, 1) != sizeof(struct index_entry))
    {
        logf("delete_entry(): write_error #2");
        return false;
    }

    song_count = -1;

    return true;
}

static bool delete_entry_in(long idx_id, int masterfd, long count, int *fds,
                            bool sweep_after)
{
    return delete_entry_with(idx_id, masterfd, count, fds, sweep_after,
                             build_idx_buf, build_idx_bufsz);
}

static int cmp_seek(const void *a, const void *b)
{
    int32_t x = *(const int32_t *)a, y = *(const int32_t *)b;
    return (x > y) - (x < y);
}

static bool seek_in(const int32_t *sorted, int n, int32_t seek)
{
    int lo = 0, hi = n - 1;
    while (lo <= hi)
    {
        int mid = (lo + hi) / 2;
        if (sorted[mid] == seek)
            return true;
        if (sorted[mid] < seek)
            lo = mid + 1;
        else
            hi = mid - 1;
    }
    return false;
}

#ifdef HAVE_TC_RAMCACHE
/* The same from the strings in memory, which lie as they do in the files, so only a
   string to delete goes to the disk, with a bit for each place a string can start in
   place of a sorted list. Going over the files took much longer than the whole import
   around it. Filenames aren't in memory: delete_entry_in() has done those. */
static void sweep_unused_tags_ram(long count, int *fds)
{
    tcrc_buffer_lock(); /* the strings are movable, and writing lets others run */
    for (int tag = 0; tag < TAG_COUNT; tag++)
    {
        struct tagcache_header tch;
        if (TAGCACHE_IS_NUMERIC(tag) || tag == tag_filename)
            continue;

        char *const strings = tcramcache.hdr->tags[tag];
        const long entries = tcramcache.hdr->entry_count[tag];
        long size = sizeof(struct tagcache_header);
        for (long i = 0; i < entries; i++)
        {
            const struct tagfile_entry *tfe =
                (const struct tagfile_entry *)&strings[size];
            if (tfe->tag_length <= 0)
                break;
            size += sizeof(struct tagfile_entry) + tfe->tag_length;
        }

        const size_t words = size / (4 * 32) + 1;
        const int handle = core_alloc(words * sizeof(uint32_t));
        if (handle <= 0)
            continue; /* left in the files, shown in no list of a tag's own */
        core_pin(handle);
        uint32_t *used = core_get_data(handle);
        memset(used, 0, words * sizeof(uint32_t));
        for (long i = 0; i < count; i++)
        {
            const struct index_entry *e = &tcramcache.hdr->indices[i];
            const int32_t seek = e->tag_seek[tag];
            if (!(e->flag & FLAG_DELETED) && seek >= 0 && seek < size)
                used[seek / (4 * 32)] |= 1u << ((seek / 4) % 32);
        }

        for (long pos = sizeof(struct tagcache_header); pos < size; )
        {
            struct tagfile_entry *tfe = (struct tagfile_entry *)&strings[pos];
            if (tfe->tag_data[0] != '\0'
                && !(used[pos / (4 * 32)] & (1u << ((pos / 4) % 32))))
            {
                if (fds[tag] < 0 && (fds[tag] = open_tag_fd(&tch, tag, true)) < 0)
                    break;
                lseek(fds[tag], pos + sizeof(struct tagfile_entry), SEEK_SET);
                write(fds[tag], "", 1);
                str_setlen(tfe->tag_data, 0);
            }
            pos += sizeof(struct tagfile_entry) + tfe->tag_length;
        }
        core_unpin(handle);
        core_free(handle);
        do_timed_yield();
    }
    tcrc_buffer_unlock();
}
#endif /* HAVE_TC_RAMCACHE */

/* Every string of the tag files that no entry uses deletes, as
   delete_entry_in() does for one entry's, in one pass over each file */
static void sweep_unused_tags(int masterfd, long count, int *fds)
{
#ifdef HAVE_TC_RAMCACHE
    if (tc_stat.ramcache)
    {
        sweep_unused_tags_ram(count, fds);
        return;
    }
#endif
    int handle = core_alloc(count * sizeof(int32_t));
    if (handle <= 0)
        return; /* left in the files, shown in no list of a tag's own */
    core_pin(handle);
    sweep_unused_tags_in(masterfd, count, fds, core_get_data(handle), count);
    core_unpin(handle);
    core_free(handle);
}

/* the same from the disk, with room for count seeks given: NULL, or what
   failed first, as a file that couldn't be read or written, some strings
   then left (the other tags still gone over) */
static const char *sweep_unused_tags_in(int masterfd, long count, int *fds,
                                        int32_t *room, long room_count)
{
    static char failed[48];
    if (room_count < count)
        return "no room";
    int32_t *used = room;
    failed[0] = '\0';
#define SWEEP_FAILED(what, tag) \
    do { if (!failed[0]) snprintf(failed, sizeof(failed), what " %d", tag); } \
    while (0)

    for (int tag = 0; tag < TAG_COUNT; tag++)
    {
        struct tagcache_header tch;
        struct index_entry idx;
        if (TAGCACHE_IS_NUMERIC(tag))
            continue;

        /* the seeks still in use, sorted: all of them, or a string in use
           would seem not to be */
        int n = 0;
        long i = 0;
        lseek(masterfd, sizeof(struct master_header), SEEK_SET);
        for (; i < count; i++)
        {
            const struct index_entry *e = &idx;
#ifdef HAVE_TC_RAMCACHE
            if (tc_stat.ramcache)
                e = &tcramcache.hdr->indices[i];
            else
#endif
            if (read_index_entries(masterfd, &idx, 1) != sizeof(idx))
                break;
            if (!(e->flag & FLAG_DELETED))
                used[n++] = e->tag_seek[tag];
        }
        if (i < count)
        {
            SWEEP_FAILED("master read short at tag", tag);
            continue;
        }
        qsort(used, n, sizeof(int32_t), cmp_seek);

        if (fds[tag] < 0 && (fds[tag] = open_tag_fd(&tch, tag, true)) < 0)
        {
            SWEEP_FAILED("no file of tag", tag);
            continue;
        }
        off_t size = ffilesize(fds[tag]);
        off_t pos = sizeof(struct tagcache_header);
        while (pos + (off_t)sizeof(struct tagfile_entry) < size)
        {
            struct tagfile_entry tfe;
            char first;
            lseek(fds[tag], pos, SEEK_SET);
            if (read(fds[tag], &tfe, sizeof(tfe)) != sizeof(tfe))
            {
                SWEEP_FAILED("read short in tag", tag);
                break;
            }
            if (tfe.tag_length <= 0) /* the end, as before */
                break;
            if (read(fds[tag], &first, 1) != 1)
            {
                SWEEP_FAILED("read short in tag", tag);
                break;
            }
            int32_t seek = pos;
            if (first != '\0' && !seek_in(used, n, seek))
            {
                lseek(fds[tag], pos + sizeof(tfe), SEEK_SET);
                if (write(fds[tag], "", 1) != 1)
                    SWEEP_FAILED("write failed in tag", tag);
#ifdef HAVE_TC_RAMCACHE
                if (tc_stat.ramcache && tag != tag_filename)
                    str_setlen(((struct tagfile_entry *)
                                &tcramcache.hdr->tags[tag][pos])->tag_data, 0);
#endif
            }
            pos += sizeof(tfe) + tfe.tag_length;
        }
        do_timed_yield();
    }
#undef SWEEP_FAILED
    return failed[0] ? failed : NULL;
}

static bool delete_entry_buf(long idx_id, char *buf, long bufsz)
{
    struct master_header myhdr;
    int fds[TAG_COUNT];
    int masterfd = open_master_fd(&myhdr, true);
    if (masterfd < 0)
        return false;

    for (int tag = 0; tag < TAG_COUNT; tag++)
        fds[tag] = -1;
    bool ok = delete_entry_with(idx_id, masterfd, myhdr.tch.entry_count, fds,
                                false, buf, bufsz);
    for (int tag = 0; tag < TAG_COUNT; tag++)
    {
        if (fds[tag] >= 0)
            close(fds[tag]);
    }
    close(masterfd);
    return ok;
}

static bool delete_entry(long idx_id)
{
    return delete_entry_buf(idx_id, build_idx_buf, build_idx_bufsz);
}

/**
 * Returns true if there is an event waiting in the queue
 * that requires the current operation to be aborted.
 */
/* the pass at boot that finds each file in the dircache for its reference:
   13000 of them took 84 s on the iPod, in the background */
static bool refs_pass;

static bool check_event_queue(void)
{
#ifndef __PCTOOL__
    /* Anywhere in the queue, not its head alone: other broadcasts stand
       before SYS_USB_CONNECTED (SYS_USB_LUN_LOCKED always, the charger's
       often), and the thread takes none while it scans. */
    static const long stops[][2] = {
        { Q_STOP_SCAN, Q_STOP_SCAN },
        { SYS_POWEROFF, SYS_POWEROFF },
        { SYS_REBOOT, SYS_REBOOT },
        { SYS_USB_CONNECTED, SYS_USB_CONNECTED },
        /* the last three, in the refs pass only: it gives way to an import,
           a check or a sort, which a screen waits for. Files lists find by
           their paths in memory, so references left out cost little. */
        { Q_SYNCED, Q_SYNCED },
        { Q_CHECK_OUTSIDE, Q_CHECK_OUTSIDE },
        { Q_RESORT, Q_RESORT },
    };
    /* the count in the flags is of the filters after the first */
    return queue_peek_ex(&tagcache_queue, NULL,
                         ARRAYLEN(stops) - (refs_pass ? 1 : 4), stops);
#else
    return false;
#endif /* __PCTOOL__ */
}

#ifdef HAVE_TC_RAMCACHE

static void fix_ramcache(void* old_addr, void* new_addr)
{
    ptrdiff_t offpos = new_addr - old_addr;
    for (int i = 0; i < TAG_COUNT; i++)
        tcramcache.hdr->tags[i] += offpos;
}

static int move_cb(int handle, void* current, void* new)
{
    (void)handle;
    fix_ramcache(current, new);
    tcramcache.hdr = new;
    return BUFLIB_CB_OK;
}

static struct buflib_callbacks ops = {
    .move_callback = move_cb,
    .shrink_callback = NULL,
};

static bool allocate_tagcache(void)
{
    tc_stat.ramcache_allocated = 0;
    tcramcache.handle = 0;
    tcramcache.hdr = NULL;
    ram_kinds_count = 0;
    music_names_room = 0;

    /* Load the header. */
    struct master_header tcmh;
    int fd = open_master_fd(&tcmh, false);
    if (fd < 0)
        return false;

    close(fd);

    /**
     * Now calculate the required cache size plus
     * some extra space for alignment fixes.
     */
    size_t alloc_size = tcmh.tch.datasize + 256 + TAGCACHE_RESERVE +
        sizeof(struct ramcache_header) + TAG_COUNT*sizeof(void *);
#ifdef HAVE_DIRCACHE
    alloc_size += tcmh.tch.entry_count*sizeof(struct dircache_fileref);
#endif
    /* and the entries' kinds, at its end, the names' bits before them */
    const long names_room = tcmh.tch.datasize / 64 + 2 * ARRAYLEN(music_tags);
    alloc_size += tcmh.tch.entry_count + names_room;

    int handle = core_alloc_ex(alloc_size, &ops);
    if (handle <= 0)
        return false;

    tcramcache.handle = handle;
    tcramcache.hdr = core_get_data(handle);
    tc_stat.ramcache_allocated = alloc_size;
    ram_kinds_count = tcmh.tch.entry_count;
    music_names_room = names_room;

    memset(tcramcache.hdr, 0, sizeof(struct ramcache_header));
    memcpy(&current_tcmh, &tcmh, sizeof current_tcmh);
    logf("tagcache: %d bytes allocated.", tc_stat.ramcache_allocated);
    /* Not the room for the files' names too, here at the start: as much again
       took the audio buffer's room, whose shrinking waits for the audio
       thread, which didn't answer yet, and this thread stood still for good.
       load_ramcache takes it. */

    return true;
}

#ifdef HAVE_EEPROM_SETTINGS
static bool tagcache_dumpload(void)
{
    struct statefile_header shdr;
    int fd, rc, handle;

    tcramcache.handle = 0;
    tcramcache.hdr = NULL;

    fd = open_db_fd(TAGCACHE_STATEFILE, O_RDONLY);
    if (fd < 0)
    {
        logf("no tagcache statedump");
        return false;
    }

    /* Check the statefile memory placement */
    rc = read(fd, &shdr, sizeof(struct statefile_header));
    if (rc != sizeof(struct statefile_header)
        || shdr.magic != TAGCACHE_STATEFILE_MAGIC
        || shdr.mh.tch.magic != TAGCACHE_MAGIC)
    {
        logf("incorrect statefile");
        close(fd);
        return false;
    }

    /* Lets allocate real memory and load it */
    handle = core_alloc_ex(shdr.tc_stat.ramcache_allocated, &ops);
    if (handle <= 0)
    {
        logf("alloc failure");
        return false;
    }

    tcramcache.handle = handle;
    tcrc_buffer_lock();
    tcramcache.hdr = core_get_data(handle);
    rc = read(fd, tcramcache.hdr, shdr.tc_stat.ramcache_allocated);
    tcrc_buffer_unlock();

    close(fd);

    if (rc != shdr.tc_stat.ramcache_allocated)
    {
        logf("read failure!");
        core_free(handle);
        return false;
    }

    tc_stat = shdr.tc_stat;

    /* Now fix the pointers */
    fix_ramcache(shdr.hdr, tcramcache.hdr);

    /* Load the tagcache master header (should match the actual DB file header). */
    memcpy(&current_tcmh, &shdr.mh, sizeof current_tcmh);

    return true;
}

static bool tagcache_dumpsave(void)
{
    struct statefile_header shdr;
    int fd;

    if (!tc_stat.ramcache)
        return false;

    fd = open_db_fd(TAGCACHE_STATEFILE, O_WRONLY | O_CREAT | O_TRUNC);
    if (fd < 0)
    {
        logf("failed to create a statedump");
        return false;
    }

    /* Create the header */
    shdr.magic = TAGCACHE_STATEFILE_MAGIC;
    shdr.hdr = tcramcache.hdr;
    memcpy(&shdr.mh, &current_tcmh, sizeof current_tcmh);
    memcpy(&shdr.tc_stat, &tc_stat, sizeof tc_stat);
    write(fd, &shdr, sizeof shdr);

    /* And dump the data too */
    tcrc_buffer_lock();
    write(fd, tcramcache.hdr, tc_stat.ramcache_allocated);
    tcrc_buffer_unlock();
    close(fd);

    return true;
}
#endif /* HAVE_EEPROM_SETTINGS */

/* a load stopped for USB or switching off, not one that failed: the database
   is as good as before, and is loaded again after */
static bool load_cut_short;

static bool load_tagcache(void)
{
    /* DEBUG: After tagcache commit and dircache rebuild, hdr-sturcture
     * may become corrupt. */

    bool ok = false;
    ssize_t bytesleft = tc_stat.ramcache_allocated - sizeof(struct ramcache_header)
                        - ram_kinds_count - music_names_room;
    int fd;

    /* a commit borrowed the whole of it; each entry's is set as it loads */
    memset(ram_kinds(), 0, ram_kinds_count);

#ifdef HAVE_DIRCACHE
    /* Wait for any in-progress dircache build to complete */
    dircache_wait();
#endif /* HAVE_DIRCACHE */

    logf("loading tagcache to ram...");

    tcrc_buffer_lock(); /* lock for the rest of the scan, simpler to handle */

    fd = swap_pending ? -1 : open_db_fd(TAGCACHE_FILE_MASTER, O_RDONLY);
    if (fd < 0)
    {
        logf("tagcache open failed");
        goto failure;
    }

    struct master_header tcmh;
    if (read_master_header(fd, &tcmh) != sizeof(struct master_header) ||
        tcmh.tch.magic != TAGCACHE_MAGIC)
    {
        logf("incorrect header");
        goto failure;
    }

    /* Master header copy should already match, this can be redundant to do. */
    current_tcmh = tcmh;

    /* Load the master index table. */
    /* in reads of many, and not a call for each of them, letting the UI go
       between them: all at once, 1.2 MB of 13000 songs, it waited 200 ms, as
       the disk is waited on rather than given up below the UI's priority */
#define INDICES_A_READ 512
    if (tcmh.tch.entry_count < 0
        || tcmh.tch.entry_count > bytesleft / (ssize_t)sizeof(struct index_entry))
    {
        logf("too big tagcache.");
        goto failure;
    }
    const ssize_t indices_size =
        tcmh.tch.entry_count * (ssize_t)sizeof(struct index_entry);
    bytesleft -= indices_size;
    for (int done = 0; done < tcmh.tch.entry_count; done += INDICES_A_READ)
    {
        const int count = MIN(INDICES_A_READ, tcmh.tch.entry_count - done);
        if (read_index_entries(fd, &tcramcache.hdr->indices[done], count)
            != count * (ssize_t)sizeof(struct index_entry))
        {
            logf("read error #10");
            goto failure;
        }
        yield();
    }

    close(fd);
    fd = -1;

    /* Load the tags right after the index entries */
    char *p = (char *)&tcramcache.hdr->indices[tcmh.tch.entry_count];

    for (int tag = 0; tag < TAG_COUNT; tag++)
    {
        ssize_t rc;

        if (TAGCACHE_IS_NUMERIC(tag))
            continue;

        p = TC_ALIGN_PTR(p, struct tagcache_header, &rc);
        bytesleft -= rc;
        if (bytesleft < (ssize_t)sizeof(struct tagcache_header))
        {
            logf("Too big tagcache #10.5");
            goto failure;
        }

        tcramcache.hdr->tags[tag] = p;

        /* Load the header */
        struct tagcache_header *tch = (struct tagcache_header *)p;
        p += sizeof(struct tagcache_header);
        bytesleft -= sizeof (struct tagcache_header);

        fd = open_tag_fd(tch, tag, false);
        if (fd < 0)
            goto failure;
        tagr_start(fd);

        /* Load the entries for this tag */
        for (tcramcache.hdr->entry_count[tag] = 0;
             tcramcache.hdr->entry_count[tag] < tch->entry_count;
             tcramcache.hdr->entry_count[tag]++)
        {
            /* Abort if we got a critical event in queue */
            if (do_timed_yield() && check_event_queue())
            {
                load_cut_short = true;
                goto failure;
            }

            p = TC_ALIGN_PTR(p, struct tagfile_entry, &rc);
            bytesleft -= rc;
            if (bytesleft < (ssize_t)sizeof(struct tagfile_entry))
            {
                logf("Too big tagcache #10.75");
                goto failure;
            }

            struct tagfile_entry *fe = (struct tagfile_entry *)p;
            off_t pos = tagr.at;

            /* Load the header for the tag itself */
            if (tagr_read_entry(fe) != sizeof(struct tagfile_entry))
            {
                /* End of lookup table. */
                logf("read error #11");
                goto failure;
            }
            /* A damaged file's: read with it, the rest of the file went over
               the filename's room on the stack or past the cache's end */
            if (fe->tag_length < 0)
            {
                logf("corrupt tagfile entry:tag=%d:length", tag);
                goto failure;
            }

            int idx_id = fe->idx_id; /* dircache reference clobbers *fe */
            struct index_entry *idx = &tcramcache.hdr->indices[idx_id];

            if (idx_id != -1 || tag == tag_filename) /* filename NOT optional */
            {
                if (idx_id < 0 || idx_id >= tcmh.tch.entry_count)
                {
                    logf("corrupt tagfile entry:tag=%d:idxid=%d", tag, idx_id);
                    goto failure;
                }

                /* A deleted entry keeps hashes in place of its seeks, to
                   bring its statistics back if the file returns */
                if (idx->tag_seek[tag] != pos && !(idx->flag & FLAG_DELETED))
                {
                    logf("corrupt data structures!:");
                    logf("  tag_seek[%d]=%" PRId32 ":pos=%ld", tag,
                         idx->tag_seek[tag], (long) pos);
                    goto failure;
                }
            }

            /* We have a special handling for the filename tags; neither the
               paths nor the entry headers are stored; only the tagcache header
               and dircache references are. */
            if (tag == tag_filename)
            {
            #ifdef HAVE_DIRCACHE
                if (idx->flag & FLAG_DIRCACHE)
                {
                    /* This flag must not be used yet. */
                    logf("internal error!");
                    goto failure;
                }

                p += sizeof (struct dircache_fileref);
                bytesleft -= sizeof (struct dircache_fileref);
            #endif /* HAVE_DIRCACHE */

                char filename[TAGCACHE_BUFSZ];
                if (fe->tag_length >= (long)sizeof(filename)-1)
                {
                    br_read(&tagr, filename, 10);
                    str_setlen(filename, 10);
                    logf("TAG:%s", filename);
                    logf("too long filename");
                    goto failure;
                }

                /* Without the dircache the names are read only to check the
                   files, or for the tables of the files */
                if ((idx->flag & FLAG_DELETED)
#ifndef HAVE_DIRCACHE
                    || (!global_settings.tagcache_autoupdate
#ifndef __PCTOOL__
                        && ram_names_handle <= 0 && ram_kinds_count <= 0
#endif
                       )
#endif
                    )
                {
                    /* seek over tag data instead of reading */
                    tagr.at += fe->tag_length;
                    continue;
                }

                if (br_read(&tagr, filename, fe->tag_length) != fe->tag_length)
                {
                    logf("read error #12");
                    goto failure;
                }
#ifndef __PCTOOL__
                filename[fe->tag_length] = '\0';
                const uint64_t hash = filename[0] ? itunesdb_path_hash(filename) : 0;
                if (ram_names_count >= ram_names_capacity)
                    ram_names_overflow = true;
                else if (filename[0])
                {
                    struct path_name *names = core_get_data(ram_names_handle);
                    names[ram_names_count].hash = hash;
                    names[ram_names_count].idx_id = idx_id;
                    ram_names_count++;
                }
                /* its kind even if the names and paths have no room */
                if (filename[0])
                    ram_path_add(idx_id, filename, hash);
#endif
                continue;
            }

            bytesleft -= sizeof(struct tagfile_entry) + fe->tag_length;
            if (bytesleft < 0)
            {
                logf("too big tagcache #2");
                logf("tl: %" PRId32, fe->tag_length);
                logf("bl: %ld", (long) bytesleft);
                goto failure;
            }

            p = fe->tag_data;
            rc = br_read(&tagr, p, fe->tag_length);
            p += rc;

            if (rc != fe->tag_length)
            {
                logf("read error #13");
                logf("rc=0x%04x", (unsigned int)rc); // 0x431
                logf("len=0x%04" PRIx32, fe->tag_length); // 0x4000
                logf("pos=0x%04lx", (unsigned long) tagr.at); // 0x433
                logf("tag=0x%02x", tag); // 0x00
                goto failure;
            }
        }

    #ifdef HAVE_DIRCACHE
        if (tag == tag_filename)
            p = (char *)&tcrc_dcfrefs[tcmh.tch.entry_count];
    #endif /* HAVE_DIRCACHE */

        /* not closed again below: the slot may be another thread's by then,
           as close() lets a thread waiting on the file system's lock run */
        close(fd);
        fd = -1;
    }

    tc_stat.ramcache_used = tc_stat.ramcache_allocated - bytesleft;
    logf("tagcache loaded into ram!");
    logf("utilization: %d%%", 100*tc_stat.ramcache_used / tc_stat.ramcache_allocated);

    ok = true;

failure:
    if (fd >= 0)
        close(fd);

    tcrc_buffer_unlock();
    return ok;
}
#endif /* HAVE_TC_RAMCACHE */

/* What the stock firmware keeps in iPod_Control besides the songs, as the
   games iTunes puts on an iPod with their sounds (Games_RO): no music of the
   library, though the scan after a sync took their .wav files for songs, an
   album in Cover Flow each. Of iPod_Control only Music, Finder's folder, is
   looked through, and the entries of the rest are removed. */
static bool ipod_control_private(const char *path)
{
    static const char dir[] = "/iPod_Control/";
#ifdef HAVE_MULTIVOLUME
    path_strip_volume(path, &path, false);
#endif
    if (strncasecmp(path, dir, sizeof(dir) - 1))
        return false;
    const char *rest = path + sizeof(dir) - 1;
    const char *slash = strchr(rest, '/');
    const size_t len = slash ? (size_t)(slash - rest) : strlen(rest);
    return len != 5 || strncasecmp(rest, "Music", 5);
}

/* Windows's Recycle Bin, which keeps the files deleted in Explorer:
   $RECYCLE.BIN from Vista on, RECYCLED before it on a FAT disk (RECYCLER is
   NTFS's). Only at the top of a volume, where Windows makes it: an album may
   be called Recycled. RECYCLED only in capitals, the short name Windows
   gives it: a folder of one's own called Recycled, there too, stays. */
static bool windows_bin(const char *path)
{
#ifdef HAVE_MULTIVOLUME
    path_strip_volume(path, &path, false);
#endif
    path = GOBBLE_PATH_SEPCH(path);
    return (!strncasecmp(path, "$RECYCLE.BIN", 12)
            && IS_COMP_TERMINATOR(path[12]))
           || (!strncmp(path, "RECYCLED", 8) && IS_COMP_TERMINATOR(path[8]));
}

/* a path with a name of macOS's own in it (is_macos_name()): the "._" file
   beside each song copied with its attributes, which every scan opened and
   turned down, and the Trash, whose songs went into the library; or in
   Windows's Recycle Bin, whose songs did too */
static bool hidden_path(const char *path)
{
    if (windows_bin(path))
        return true;
    for (const char *s = path; (s = strchr(s, '/')); s++)
    {
        if (is_macos_name(s + 1))
            return true;
    }
    return false;
}

#ifndef __PCTOOL__
/* during an import, which checks the files in Finder's folder against
   iTunesDB: looking for each of them took 10 ms after a sync */
static bool check_skips_synced;
/* the files of Finder's folder alone, in the dircache (check_synced_files()) */
static bool check_synced_only;
#endif

#ifdef HAVE_DIRCACHE
/* whether the volume of the path is mounted: the files of one that isn't are
   said to be gone too */
static bool path_volume_mounted(const char *path)
{
#ifdef HAVE_MULTIVOLUME
    const char *rest;
    const int volume = path_strip_volume(path, &rest, false);
    if (volume != ROOT_VOLUME && volume >= 0)
        return volume_ismounted(volume);
#else
    (void)path;
#endif
    return true;
}
#endif

/* The entries the check of the files removes, through the files opened once
   and their strings swept at the end in one pass, as the import's: each by
   itself opened the files, went over all the entries for its strings and
   closed them again, 0.17 s on the iPod */
static int gone_masterfd = -1;
static long gone_count;
static int gone_fds[TAG_COUNT];

static bool remove_gone(long idx_id)
{
    /* by itself while music plays: the sweep takes memory, which the music's
       buffer would give up, stopping it */
    if (audio_status() & AUDIO_STATUS_PLAY)
        return delete_entry(idx_id);
    if (gone_masterfd < 0)
    {
        struct master_header hdr;
        gone_masterfd = open_master_fd(&hdr, true);
        if (gone_masterfd < 0)
            return false;
        gone_count = hdr.tch.entry_count;
        for (int tag = 0; tag < TAG_COUNT; tag++)
            gone_fds[tag] = -1;
    }
    return delete_entry_in(idx_id, gone_masterfd, gone_count, gone_fds, true);
}

static void remove_gone_done(void)
{
    if (gone_masterfd < 0)
        return;
    /* not for music started meanwhile, whose buffer would give the sweep its
       memory: the strings stay in the files, as when there's none */
    if (!(audio_status() & AUDIO_STATUS_PLAY))
        sweep_unused_tags(gone_masterfd, gone_count, gone_fds);
    for (int tag = 0; tag < TAG_COUNT; tag++)
    {
        if (gone_fds[tag] >= 0)
            close(gone_fds[tag]);
    }
    close(gone_masterfd);
    gone_masterfd = -1;
}

#if !defined(__PCTOOL__) && !defined(PLUGIN)
bool tagcache_track_deletable(int idx_id)
{
#ifdef HAVE_TC_RAMCACHE
    const uint8_t *kind = tc_stat.ready ? ram_kinds_byte(idx_id) : NULL;
    if (!kind || idx_id >= current_tcmh.tch.entry_count
        || (tcramcache.hdr->indices[idx_id].flag & FLAG_DELETED)
        || (*kind & RAM_KIND_MASK) != 1 || (*kind & RAM_KIND_MARKED)
        || !(*kind & RAM_KIND_OUTSIDE))
        return false;
    const struct mp3entry *id3 = audio_current_track();
    return !((audio_status() & AUDIO_STATUS_PLAY) && id3
             && id3->tagcache_idx == idx_id + 1);
#else
    (void)idx_id;
    return false;
#endif
}

bool tagcache_entry_deleted(int idx_id)
{
#ifdef HAVE_TC_RAMCACHE
    return tc_stat.ready && tc_stat.ramcache && tcramcache.hdr && idx_id >= 0
           && idx_id < current_tcmh.tch.entry_count
           && (tcramcache.hdr->indices[idx_id].flag & FLAG_DELETED);
#else
    (void)idx_id;
    return false;
#endif
}

/* a file the FAT marks read-only, as a Mac's Locked does: by its folder's
   entry. remove() doesn't look at the mark */
static bool read_only_file(char *path)
{
    char *slash = strrchr(path, '/');
    if (!slash)
        return false;
    *slash = '\0';
    DIR *dir = opendir(slash == path ? "/" : path);
    *slash = '/';
    bool read_only = false;
    struct dirent *entry;
    while (dir && (entry = readdir(dir)))
    {
        if (!strcasecmp(entry->d_name, slash + 1))
        {
            read_only = dir_get_info(dir, entry).attribute & ATTR_READ_ONLY;
            break;
        }
    }
    if (dir)
        closedir(dir);
    return read_only;
}

/* the entry's path into path, through a search held open: false if it has
   none */
static bool entry_path(struct tagcache_search *tcs, int idx_id, char *path,
                       size_t size)
{
    return tagcache_retrieve(tcs, idx_id, tcs->type, path, size)
           && path[0] == '/';
}

bool tagcache_track_read_only(int idx_id)
{
    struct tagcache_search tcs;
    char path[MAX_PATH];
    if (!tagcache_search(&tcs, tag_filename))
        return false;
    const bool read_only = entry_path(&tcs, idx_id, path, sizeof(path))
                           && read_only_file(path);
    tagcache_search_finish(&tcs);
    return read_only;
}

/* the file at path isn't there, as the volume it's on says for sure: not
   one that couldn't be read */
static bool file_gone(const char *path)
{
#ifdef HAVE_DIRCACHE
    if (!path_volume_mounted(path))
        return false;
#endif
    const int fd = open(path, O_RDONLY);
    if (fd >= 0)
    {
        close(fd);
        return false;
    }
    return errno == ENOENT && !dir_exists(path);
}

/* The file goes first: an entry deleted before a file that stays would be
   added again by a scan, as new. One already gone, as by a cut between the
   two or over USB with music playing, which the check after USB passes over:
   its entry alone, as that check would. The entry as remove_gone() deletes
   one gone while music plays, by itself, the strings no other entry has
   cleared there and then: no sweep, which takes memory. Under the queue's
   lock, which the storage thread holds as it writes the plays and places
   queued (an entry it read before the delete would go back as not deleted),
   with a search held open, which keeps a commit from starting meanwhile, and
   fails during one. */
bool tagcache_delete_track(int idx_id, char *path, size_t size)
{
    struct tagcache_search tcs;
    if (!tagcache_track_deletable(idx_id) || !tagcache_search(&tcs, tag_filename))
        return false;
    bool ok = entry_path(&tcs, idx_id, path, size);
    const char *bare = path;
#ifdef HAVE_MULTIVOLUME
    if (ok)
        path_strip_volume(path, &bare, false);
#endif
    /* its own file alone: never a folder, nor in iPod_Control, whose
       folders other than Finder's are the iPod's own */
    static const char ipod_control[] = "/iPod_Control/";
    const struct mp3entry *id3 = audio_current_track();
    ok = ok && strncasecmp(bare, ipod_control, sizeof(ipod_control) - 1)
         && !itunesdb_synced_path(path) && !hidden_path(path)
         && !dir_exists(path)
         /* nor the track playing, by its path too */
         && !((audio_status() & AUDIO_STATUS_PLAY) && id3
              && itunesdb_path_hash(id3->path) == itunesdb_path_hash(path));
    /* its size, for About's count of the audio (disk_use.c) */
    if (ok)
        disk_use_removing(path);
    /* removed now or gone already; a remove() that failed after its
       directory entry went has it gone too */
    ok = ok && (file_gone(path)
                || (!read_only_file(path)
                    && (remove(path) == 0 || file_gone(path))));
    if (ok)
    {
        disk_use_removed();
        /* and the Mac's "._" file beside it, as a playlist's Delete takes
           it: nothing lists it */
        const char *base = strrchr(path, '/');
        char mac[MAX_PATH + 2];
        if (base && (size_t)snprintf(mac, sizeof(mac), "%.*s/._%s",
                                     (int)(base - path), path, base + 1)
                    < sizeof(mac)
            && !dir_exists(mac))
            remove(mac);
        /* the UI's own room for the read of its name */
        static char name_buf[TAGCACHE_BUFSZ];
        mutex_lock(&command_queue_mutex);
        const bool written = delete_entry_buf(idx_id, name_buf,
                                              sizeof(name_buf));
        /* gone from the lists all the same, as delete_entry_with() marks it
           first; after a boot its row comes back without a file, and a
           Delete of it, or the check after USB, removes its entry */
#ifdef HAVE_TC_RAMCACHE
        if (tc_stat.ramcache && tcramcache.hdr)
            tcramcache.hdr->indices[idx_id].flag |= FLAG_DELETED;
#endif
        mutex_unlock(&command_queue_mutex);
        if (!written)
            health_note("delete: entry %d not written, its file gone: %s",
                        idx_id, path);
        /* for the next pass over the playlists made on the iPod
           (lp_index_all()), which drops its line from those whose index
           has it */
        lp_gone_note(path);
        lp_gone_flush();
        /* the lists of its show made again, from memory */
        states_generation++;
    }
    tagcache_search_finish(&tcs);
    return ok;
}
#endif

#ifdef HAVE_DIRCACHE
/* where the last entry's file was found, for the next: the entries are in
   their folders' order */
static struct dircache_hint check_hint;
#endif

#if !defined(__PCTOOL__) && !defined(PLUGIN)
/* A song of Finder's folder whose file is gone though iTunesDB lists it, as
   deleted there by hand, or by a program that leaves iTunesDB as it was: it
   stayed listed and didn't play. Looked for in the dircache alone, which no
   disk is read for, and removed only when the cache knows its folder whole
   and says so for sure. One whose reference, as the walk of Finder's folder
   gave it (synced_walk()), names its path as a search would find it is
   there, with nothing looked for. 0 kept, 2 removed. */
static int check_synced_file(long idx_id, const char *path)
{
#ifdef HAVE_DIRCACHE
    struct index_entry *idx = &tcramcache.hdr->indices[idx_id];
    if (dircache_fileref_names(&tcrc_dcfrefs[idx_id], path))
    {
        idx->flag |= FLAG_DIRCACHE;
        return 0;
    }
    const int rc = dircache_search_next(DCS_CACHED_PATH | DCS_UPDATE_FILEREF,
                                        &tcrc_dcfrefs[idx_id], path,
                                        &check_hint);
    if (rc > 0)
        idx->flag |= FLAG_DIRCACHE;
    /* 0: a folder of the path not in the cache whole, or not there at all,
       which the cache alone can't tell, as the fingerprint's walk can't */
    if (rc >= 0)
        return 0;
    if (errno != ENOENT || !path_volume_mounted(path))
    {
        check_failed();
        return 0;
    }
#else
    /* the simulator's, from the host at once */
    if (file_exists(path))
        return 0;
#endif
    if (!remove_gone(idx_id))
    {
        check_failed();
        return 0;
    }
    lp_gone_note(path);
    return 2;
}
#endif

/* An entry's file, looked for: 0 for one of Finder's, which the import goes
   by or check_synced_file() keeps, 1 for one that's there, 2 for one gone,
   whose entry is removed */
static int check_file_ref(long idx_id, const char *path, bool auto_update)
{
#ifndef __PCTOOL__
    if (check_skips_synced && itunesdb_synced_path(path))
        return 0;
#ifndef PLUGIN
    if (check_synced_only)
        return itunesdb_synced_path(path) ? check_synced_file(idx_id, path)
                                          : 0;
#endif
#endif
    /* one of macOS's, or of iPod_Control's other folders, from a scan before
       they were passed over */
    if (auto_update && (hidden_path(path) || ipod_control_private(path)))
    {
        if (remove_gone(idx_id))
            return 2;
        check_failed();
        return 1;
    }
#ifdef HAVE_DIRCACHE
    struct index_entry *idx = &tcramcache.hdr->indices[idx_id];
    unsigned int searchflag;
    if (!auto_update)
    {
        if (idx->flag & FLAG_DIRCACHE) /* already found */
            return 1;
        searchflag = DCS_CACHED_PATH; /* attempt to load cache references */
    }
    else /* If auto updating, check storage too */
    {
        searchflag = DCS_STORAGE_PATH;
    }

    /* from where the last was found: from the start of the path, 13000 songs
       outside Finder's folder, in 1000 artists' folders, took 54 s, at every
       boot and connection. One not found so is looked for from the start, which
       says if it's gone. */
    int rc_cache = dircache_search_next(searchflag | DCS_UPDATE_FILEREF,
                                        &tcrc_dcfrefs[idx_id], path, &check_hint);

    if (rc_cache > 0)           /* in cache and we have fileref */
        idx->flag |= FLAG_DIRCACHE;
    /* 0: not in cache but okay. A file that isn't there fails with ENOENT
       in errno: compared with the result itself, none was ever removed */
    if (rc_cache >= 0 || !auto_update)
        return 1;
    if (errno != ENOENT || !path_volume_mounted(path))
    {
        check_failed();
        return 1;
    }
#else
    if (file_exists(path))
        return 1;
#endif /* HAVE_DIRCACHE */
    logf("Entry no longer valid.");
    logf("-> %s", path);
    if (!remove_gone(idx_id))
    {
        check_failed();
        return 1;
    }
#if !defined(__PCTOOL__) && !defined(PLUGIN)
    /* out of the playlists made on the iPod too, at Updating Library */
    lp_gone_note(path);
#endif
    return 2;
}

#if defined(HAVE_TC_RAMCACHE) && !defined(__PCTOOL__)
/* The files of the entries looked for, by their paths in memory. The paths
   stay where they are for it, and Finder's are passed over without a copy:
   a copy, a lookup of the paths and a look at the queue for every one took
   0.31 s for 13000, a look at Finder's paths still 0.17 s. */
static void ram_check_file_refs(char *buf, size_t bufsz, bool auto_update,
                                int *outside, int *deleted)
{
    const char *base = core_get_data_pinned(ram_paths_handle);
    const uint32_t *offsets = (const uint32_t *)base;
    const char *pool = (const char *)(offsets + ram_paths_count);
    for (long i = 0; i < current_tcmh.tch.entry_count; i++)
    {
        if (!(i & 63) && check_event_queue())
            break;
        do_timed_yield();
        processed_dir_count++;
        /* the bar's first half: each file gone took 0.17 s to remove, and a
           hundred left it empty */
        if (scan_outside)
        {
            import_done = i;
            import_total = 2 * current_tcmh.tch.entry_count;
        }
        if (check_skips_synced && i < ram_kinds_count
            && !(ram_kinds()[i] & RAM_KIND_OUTSIDE))
            continue;
        if (check_synced_only && i < ram_kinds_count
            && (ram_kinds()[i] & RAM_KIND_OUTSIDE))
            continue;
        uint32_t off = offsets[i];
        /* none for a name empty */
        if (!off || (tcramcache.hdr->indices[i].flag & FLAG_DELETED))
            continue;
        strmemccpy(buf, pool + off - 1, bufsz);
        int res = check_file_ref(i, buf, auto_update);
        *outside += res > 0;
        *deleted += res == 2;
#ifdef TAGCACHE_FINGERPRINT
        if (res == 1 && scan_outside && !scan_walks_folder_of(buf))
            outside_unwalked++;
#endif
    }
    core_put_data_pinned((void *)base);
}
#endif

static bool check_deleted_file_refs(bool auto_update)
{
    int fd;
    bool ret = true;
    char buf[TAGCACHE_BUFSZ];
    const int bufsz = sizeof(buf);
    struct tagfile_entry tfe;
    struct tagcache_header hdr;

    logf("reverse scan...");

#ifdef HAVE_DIRCACHE
    /* not while a commit has it unloaded: its entries are written below, and
       the database can be bigger than its room by then */
    if (tcramcache.handle > 0 && tc_stat.ramcache)
        tcrc_buffer_lock();
    else
        return false;
    /* Wait for any in-progress dircache build to complete */
    dircache_wait();
#else
    if (!auto_update)
        return false;
#endif

    processed_dir_count = 0;
    int deleted = 0, outside = 0;
    refs_pass = !auto_update;
#ifdef HAVE_DIRCACHE
    dircache_hint_init(&check_hint);
#endif

#if defined(HAVE_TC_RAMCACHE) && !defined(__PCTOOL__)
    /* From the paths in memory when they're all there: read from the filename
       file, 13000 of them took 0.44 s at every USB connection */
    if (ram_paths_all())
    {
        fd = -1;
        ram_check_file_refs(buf, bufsz, auto_update, &outside, &deleted);
        goto wend_finished;
    }
#endif

    fd = open_tag_fd(&hdr, tag_filename, false); /* open read only*/

    if (fd < 0)
    {
        logf(TAGCACHE_FILE_INDEX " open fail", tag_filename);
#ifdef HAVE_DIRCACHE
        /* the cache locked above, which kept it from moving from then on */
        tcrc_buffer_unlock();
#endif
        refs_pass = false;
        return false;
    }

    tagr_start(fd);

    while (!check_event_queue())
    {
        /* first, as most go on to the next at once: at the end, the 13000 found
           already in the dircache read their names for 200 ms without it */
        do_timed_yield();
        int res = tagr_read_entry_and_tag(&tfe, buf, bufsz);
        processed_dir_count++;

        switch (res)
        {
            case e_ENTRY_SIZEMISMATCH:
                logf("size mismatch entry EOF?"); /* likely EOF */
                ret = false;
                goto wend_finished;
            case e_TAG_TOOLONG:
                logf("too long tag");
                ret = false;
                goto wend_finished;
            case e_TAG_SIZEMISMATCH:
                logf("size mismatch tag - read error #14");
                ret = false;
                goto wend_finished;
            case e_SUCCESS:
                break;
            case e_SUCCESS_LEN_ZERO:
                continue;
        }

        res = check_file_ref(tfe.idx_id, buf, auto_update);
        outside += res > 0;
        deleted += res == 2;
#ifdef TAGCACHE_FINGERPRINT
        if (res == 1 && scan_outside && !scan_walks_folder_of(buf))
            outside_unwalked++;
#endif
    }

wend_finished:

#ifdef HAVE_DIRCACHE
    if (tcramcache.handle > 0)
        tcrc_buffer_unlock();
#endif
    if (fd >= 0)
        close(fd);
    refs_pass = false;
    /* after the unlock: the sweep locks the strings in memory itself */
    remove_gone_done();
    logf("done");

#ifndef __PCTOOL__
    /* the bar's second half, the scan after, by the songs new: half way
       while those known are passed over, quickly */
    if (scan_outside)
    {
        outside_known = MAX(outside - deleted, 0);
        import_total = 2;
        import_done = 1;
    }
#endif
    if (deleted > 0)
    {
        /* what's made from the database goes by this, as after an import that
           removed songs: the lists kept, the prepared one of all songs, Cover
           Flow's albums. A commit counts one too, but with no song new, none
           comes */
        current_tcmh.commitid++;
#ifdef TAGCACHE_SORT_FIELDS
        if (update_master_header())
            order_mark_follow(current_tcmh.commitid - 1);
#else
        update_master_header();
#endif
#if !defined(__PCTOOL__) && !defined(PLUGIN)
        /* the songs gone, kept for the playlists made on the iPod */
        lp_gone_flush();
#endif
    }

    return ret;
}

#if !defined(__PCTOOL__) && !defined(PLUGIN)
#if defined(HAVE_DIRCACHE) && defined(HAVE_TC_RAMCACHE)
/* Finder's files given to their entries by one walk of its folder in the
   dircache, before each entry is looked at (check_synced_file()): 22,835
   songs each looked for by its path took 2.55 s on the iPod, a search going
   over its folder's entries for each. A file whose path hashes as an entry's
   path (itunesdb_path_hash()) has its reference put in the entry, if it's
   one the check looks at; the look takes it as found only if the reference
   names the entry's path as a search would, and looks for any other as
   before. With the paths in memory and their table whole, as for the look
   itself, else none is given. */
static void synced_walk(void)
{
    if (!ram_paths_all() || ram_names_handle <= 0 || ram_names_overflow
        || tcramcache.handle <= 0 || !tc_stat.ramcache)
        return;
    /* on the first volume, by its name, as the entries' paths have it */
#ifdef HAVE_MULTIVOLUME
    char top[VOL_MAX_LEN + sizeof(ITUNESDB_MUSIC_DIR) + 1];
    strcpy(top + make_volume_root(0, top), ITUNESDB_MUSIC_DIR);
#else
    const char *top = ITUNESDB_MUSIC_DIR;
#endif
    struct dircache_walk walk;
    if (dircache_walk_start(&walk, top) <= 0)
        return;

    tcrc_buffer_lock();
    const char *base = core_get_data_pinned(ram_paths_handle);
    const uint32_t *offsets = (const uint32_t *)base;
    const char *pool = (const char *)(offsets + ram_paths_count);
    const struct path_name *names = core_get_data_pinned(ram_names_handle);
    const long count = MIN(current_tcmh.tch.entry_count, ram_paths_count);
    char dirname[MAX_PATH], name[MAX_PATH], dirpath[MAX_PATH];
    int dir = 0;
    uint64_t dir_hash = 0;
    /* to the walk's end, a change of the cache, or the walk's own bound,
       which lists that go round meet: the songs not given a file are looked
       for one by one after it, as before */
    for (long n = 0; ; n++)
    {
        if (!(n & 63) && check_event_queue())
            break;
        do_timed_yield();
        struct dircache_fileref ref;
        if (dircache_walk_next(&walk, dirname, name, sizeof(name), &ref) <= 0)
            break;
        if (walk.dir.idx != dir)
        {
            dir = walk.dir.idx;
            snprintf(dirpath, sizeof(dirpath), ITUNESDB_MUSIC_DIR "/%s",
                     dirname);
            dir_hash = itunesdb_path_hash_in(dirpath, "");
        }
        const long at = find_hash(names, ram_names_count,
                                  itunesdb_path_hash_name(dir_hash, name));
        if (at < 0)
            continue;
        /* as ram_check_file_refs() and check_file_ref() pick them */
        const long i = names[at].idx_id;
        if (i < 0 || i >= count || !offsets[i]
            || (tcramcache.hdr->indices[i].flag & FLAG_DELETED)
            || (i < ram_kinds_count && (ram_kinds()[i] & RAM_KIND_OUTSIDE))
            || !itunesdb_synced_path(pool + offsets[i] - 1))
            continue;
        tcrc_dcfrefs[i] = ref;
    }
    core_put_data_pinned((void *)names);
    core_put_data_pinned((void *)base);
    tcrc_buffer_unlock();
}
#endif

/* Updating Library's look for the files of Finder's folder, which iTunesDB
   lists whether they're there or not (check_synced_file()). Only with no
   import due: an import, after a sync, gives a song Finder moved the numbers
   of its old entry, whose file is gone, as it removes it (itunesdb.c
   update_entry()). Only with the dircache built whole: else none are looked
   for, as before, which health.log says once. */
static void check_synced_files(void)
{
    if (itunesdb_changed() || itunesdb_pass_due())
        return;
#ifdef HAVE_DIRCACHE
    /* none without the database in memory (check_deleted_file_refs()), nor
       a wait for the dircache then */
    if (tcramcache.handle <= 0 || !tc_stat.ramcache)
        return;
    static bool said;
    struct dircache_info info;
    dircache_wait();
    dircache_get_info(&info);
    if (info.status != DIRCACHE_READY)
    {
        if (!said)
            health_note("library check: files in Finder's folder not looked"
                        " for, the dircache not ready");
        said = true;
        return;
    }
#endif
    const bool skips = check_skips_synced, outside = scan_outside;
    check_skips_synced = scan_outside = false;
    check_synced_only = true;
#if defined(HAVE_DIRCACHE) && defined(HAVE_TC_RAMCACHE)
    synced_walk();
#endif
    const bool looked = check_deleted_file_refs(true);
#ifdef TAGCACHE_FINGERPRINT
    synced_pass_done = looked;
#else
    (void)looked;
#endif
    check_synced_only = false;
    check_skips_synced = skips;
    scan_outside = outside;
}
#endif

/* Note that this function must not be inlined, otherwise the whole point
 * of having the code in a separate function is lost.
 */
static void NO_INLINE check_ignore(const char *dirname,
    int *ignore, int *unignore)
{
    char newpath[MAX_PATH];
    const int bufsz = sizeof(newpath);

    /* check for a database.ignore file */
    snprintf(newpath, bufsz, "%s/database.ignore", dirname);
    *ignore = file_exists(newpath);
    /* check for a database.unignore file */
    snprintf(newpath, bufsz, "%s/database.unignore", dirname);
    *unignore = file_exists(newpath);
}

/* max roots on native. on application more can be added via malloc() */
#define MAX_STATIC_ROOTS 12

static struct search_roots_ll {
    const char *path;
    struct search_roots_ll * next;
} roots_ll[MAX_STATIC_ROOTS];

/* check if the path is already included in the search roots, by the
 * means that the path itself or one of its parents folders is in the list */
static bool search_root_exists(const char *path)
{
    struct search_roots_ll *this;
    for(this = &roots_ll[0]; this; this = this->next)
    {
        size_t root_len = strlen(this->path);
        /* check if the link target is inside of an existing search root
         * don't add if target is inside, we'll scan it later */
        if (!strncmp(this->path, path, root_len))
            return true;
    }
    return false;
}

#ifdef APPLICATION
/*
 * This adds a path to the search roots, possibly during traveling through
 * the filesystem. It only adds if the path is not inside an already existing
 * search root.
 *
 * Returns true if it added the path to the search roots
 *
 * Windows 2000 and greater supports symlinks, but they don't provide
 * realpath() or readlink(), and symlinks are rarely used on them so
 * ignore this for windows for now
 **/
static bool add_search_root(const char *name)
{
    (void)name;
#ifndef WIN32
    struct search_roots_ll *this, *prev = NULL;
    char target[MAX_PATH];
    const int target_bufsz = sizeof(target);
    /* Okay, realpath() is almost completely broken on android
     *
     * It doesn't accept NULL for resolved_name to dynamically allocate
     * the resulting path; and it assumes resolved_name to be PATH_MAX
     * (actually MAXPATHLEN, but it's the same [as of 2.3]) long
     * and blindly writes to the end if it
     *
     * therefore use sufficiently large static storage here
     * Note that PATH_MAX != MAX_PATH
     **/
    static char abs_target[PATH_MAX];
    ssize_t len;

    len = readlink(name, target, target_bufsz-1);
    if (len < 0)
        return false;

    str_setlen(target, len);
    if (realpath(target, abs_target) == NULL)
        return false;

    if (search_root_exists(abs_target))
        return false;

    /* get the end of the list */
    for(this = &roots_ll[0]; this; prev = this, this = this->next);

    if (prev)
    {
        size_t len = strlen(abs_target) + 1; /* count \0 */
        this = malloc(sizeof(struct search_roots_ll) + len );
        if (!this || len > MIN(PATH_MAX, MAX_PATH))
        {
            logf("Error at adding a search root: %s", this ? "path too long":"OOM");
            free(this);
            prev->next = NULL;
            return false;
        }
        this->path = ((char*)this) + sizeof(struct search_roots_ll);
        strcpy((char*)this->path, abs_target); /* ok to cast const away here */
        this->next = NULL;
        prev->next = this;
        logf("Added %s to the search roots\n", abs_target);
        return true;
    }
#endif
    return false;
}

static int free_search_root_single(struct search_roots_ll * start)
{
    if (start < &roots_ll[0] && start >= &roots_ll[MAX_STATIC_ROOTS])
    {
        free(start->next);
        return sizeof(struct search_roots_ll);
    }
    return 0;
}

static int free_search_roots(struct search_roots_ll * start)
{
    int ret = 0;
    if (start->next)
    {
        ret += free_search_root_single(start->next);
    }
    return ret;
}
#else /* native, simulator */
#define add_search_root(a) do {} while(0)
#define free_search_roots(a) do {} while(0)
#endif

/* Rockbox's own folder: it has no music, as its database.ignore says, but
   the scan went through all of it, 500 files on the iPod, for a
   database.unignore that isn't there */
static bool rockbox_dir(const char *path)
{
#ifdef HAVE_MULTIVOLUME
    path_strip_volume(path, &path, false);
#endif
    return !strcasecmp(path, ROCKBOX_DIR);
}

/* Finder's, with iTunesDB's songs */
static bool finder_dir(const char *path)
{
#ifdef HAVE_RW_NO_ITUNES
    /* none syncs: its music is walked as any other folder's
       (itunesdb_synced_path()) */
    (void)path;
    return false;
#endif
#ifdef HAVE_MULTIVOLUME
    path_strip_volume(path, &path, false);
#endif
    return !strcasecmp(path, "/iPod_Control");
}

/* Whether the scan goes into the folder at path, by where it is (its name's
   own filters are is_dotdir_name() and is_macos_name()): outside, as the
   check of the songs outside Finder's folder does, passing over Finder's */
static bool scan_enters(const char *path, bool outside)
{
    return !rockbox_dir(path) && !(outside && finder_dir(path))
           && !ipod_control_private(path) && !windows_bin(path);
}

#ifndef __PCTOOL__
/* An image of a folder outside Finder's, as a cover may be. Finder's photos
   aren't covers. */
static bool outside_image(const char *path)
{
    const char *dot = strrchr(path, '.');
    if (!dot || (strcasecmp(dot, ".jpg") && strcasecmp(dot, ".jpeg")
                 && strcasecmp(dot, ".png") && strcasecmp(dot, ".bmp")))
        return false;
    const char *p = path;
#ifdef HAVE_MULTIVOLUME
    path_strip_volume(path, &p, false);
#endif
    return strncasecmp(p, "/Photos/", 8) != 0;
}

/* Such an image, in a sum of their names, sizes and times, in any order,
   which tells that a cover was saved again, added or taken away */
static void add_outside_image(const char *path, const struct dirinfo *info)
{
    if (!outside_image(path))
        return;
    const char *p = path;
#ifdef HAVE_MULTIVOLUME
    path_strip_volume(path, &p, false);
#endif
    uint32_t h = 2166136261u;
    for (const unsigned char *c = (const unsigned char *)p; *c; c++)
        h = (h ^ *c) * 16777619u;
    h ^= (uint32_t)info->size * 2654435761u;
    h ^= (uint32_t)info->mtime * 40503u;
    outside_images += h;
}

bool tagcache_outside_images(uint32_t *sum)
{
    *sum = outside_images;
    return outside_images_valid;
}
#endif

/* The folders a walk is in, from where it started, by their first clusters.
   A folder is passed over at this depth, each one down holding one of the
   32 open folders, and as one of those it is in again: a damaged FAT can
   link a folder back to one above it, and the walk went round that loop
   until the path or the open folders ran out, adding the songs each time.
   The count can run inside the scan with its own 24: a folder it can't open
   then counts no songs, for the bar only. */
#define WALK_DEPTH_MAX 24
struct walk_trail {
    long cluster[WALK_DEPTH_MAX];
    int depth;
};
/* the scan's, and the count's, which can run in the middle of it */
static struct walk_trail scan_trail;
#ifndef __PCTOOL__
static struct walk_trail count_trail;
#endif
/* the folders the scan passed over, for its line in the log */
static int walk_too_deep, walk_loops;

/* at the folder the walk starts from, opened */
static void walk_start(struct walk_trail *t, DIR *dir)
{
    t->cluster[0] = dir_get_info(dir, NULL).firstcluster;
    t->depth = 1;
}

/* whether the walk goes into a folder of the one it is in, whose first
   cluster that is; if it does, it comes out with walk_leave() */
static bool walk_enter(struct walk_trail *t, long cluster)
{
    if (t->depth >= WALK_DEPTH_MAX)
    {
        if (t == &scan_trail)
            walk_too_deep++;
        return false;
    }
    /* 0 is a folder of no data, which reads as empty, or one not known */
    for (int i = 0; cluster && i < t->depth; i++)
    {
        if (t->cluster[i] == cluster)
        {
            if (t == &scan_trail)
                walk_loops++;
            return false;
        }
    }
    t->cluster[t->depth++] = cluster;
    return true;
}

static inline void walk_leave(struct walk_trail *t)
{
    t->depth--;
}

#ifdef TAGCACHE_FINGERPRINT
/* Whether the check's walk (check_dir() from the scan's roots, "/" being the
   volumes' roots) reads the file at path: each folder on the way down one it
   goes into, as deep as it goes, and the file's name one it reads */
static bool scan_walks_folder_of(const char *path)
{
    const char *rest = path;
#ifdef HAVE_MULTIVOLUME
    const int volume = path_strip_volume(path, &rest, false);
#if !defined(SIMULATOR)
    /* on a volume the scan's roots have, as do_tagcache_build() makes
       them of "/" */
    extern bool ns_volume_is_visible(int volume); /*rb_namespace.c*/
    if (volume < 0 || volume >= NUM_VOLUMES || !ns_volume_is_visible(volume))
        return false;
#else
    (void)volume;
#endif
#endif
    char prefix[MAX_PATH];
    int level = 0;
    for (const char *s = rest; *s == PATH_SEPCH; )
    {
        const char *name = s + 1;
        const char *end = strchr(name, PATH_SEPCH);
        const size_t len = end ? (size_t)(end - name) : strlen(name);
        if (!len || (name[0] == '.' && (len == 1 || (len == 2 && name[1] == '.')))
            || is_macos_name(name))
            return false;
        if (!end)
            return true;
        /* a folder, at level below the root: walk_enter()'s limit */
        if (++level >= WALK_DEPTH_MAX || (size_t)(end - path) >= sizeof(prefix))
            return false;
        memcpy(prefix, path, end - path);
        prefix[end - path] = '\0';
        if (!scan_enters(prefix, true))
            return false;
        s = end;
    }
    return false;
}
#endif

/* A sync's scan kept through a reset, as through USB: every so many new
   entries or seconds, its files on the disk with headers that count what
   they hold so far. The next boot's import commits them, as those of a scan
   USB cut short, and its scan passes over their songs. The Sort fields'
   first: a reset between the two leaves it covering more songs than the
   scan's file, never fewer, whose songs would keep no Sort fields. */
#if !defined(__PCTOOL__) && !defined(PLUGIN)
#define CHECKPOINT_ENTRIES 500
#define CHECKPOINT_TICKS (30 * HZ)
static int checkpoint_entries; /* at the last one */
static long checkpoint_tick;

/* A scan's file, its data written, on the disk with a header that counts
   it: the data first (scan_sync()), then the header. A reset between them
   leaves the header before, which counts less than the file holds, as
   readers take it. */
static bool checkpoint_file(int fd, const void *header, size_t size)
{
    return scan_sync(fd) && lseek(fd, 0, SEEK_SET) == 0
           && write(fd, header, size) == (ssize_t)size
           && fsync(fd) >= 0 && lseek(fd, 0, SEEK_END) > 0;
}

#ifdef TAGCACHE_SORT_FIELDS
/* the pairs so far on the disk, counted in the header (scan_checkpoint()) */
static bool sort_scan_checkpoint(void)
{
    return sort_scan_fd < 0
           || (sort_scan_flush()
               && checkpoint_file(sort_scan_fd, &sort_scan_header,
                                  sizeof(sort_scan_header)));
}
#endif

/* The scan adds again an entry the database has (replaced_note()): the
   commit deletes the old ones by their list, TAGCACHE_FILE_REPLACED, which
   counts none and is taken whole with any header. A list longer than a
   checkpoint's header counts would delete entries whose new ones it doesn't
   take, their statistics with them. So from the first one the scan makes no
   checkpoint, and the last one's header goes, on the disk before the list
   is: a reset then leaves a file the next boot drops, as before them. */
static bool scan_checkpoints_end(void)
{
    static const struct tagcache_header none;
    if (checkpoint_entries == 0)
        return true;
    checkpoint_entries = 0;
    return lseek(cachefd, 0, SEEK_SET) == 0
           && write(cachefd, &none, sizeof(none)) == sizeof(none)
           && scan_sync(cachefd) && lseek(cachefd, 0, SEEK_END) > 0;
}

static void scan_checkpoint(void)
{
    if (cachefd < 0 || import_phase != TAGCACHE_IMPORT_SCANNING || scan_failed
        || replaced_used || replaced_made
        || total_entry_count == checkpoint_entries
        || (total_entry_count - checkpoint_entries < CHECKPOINT_ENTRIES
            && TIME_BEFORE(current_tick, checkpoint_tick + CHECKPOINT_TICKS)))
        return;
    const struct tagcache_header header = {
        TAGCACHE_MAGIC, data_size, total_entry_count
    };
    if (
#ifdef TAGCACHE_SORT_FIELDS
        !sort_scan_checkpoint() ||
#endif
        !tagfile_wbuf_flush(cachefd)
        || !checkpoint_file(cachefd, &header, sizeof(header)))
    {
        scan_write_failed();
        return;
    }
    checkpoint_entries = total_entry_count;
    checkpoint_tick = current_tick;
}
#else
#define scan_checkpoint() do { } while (0)
#endif

static bool check_dir(const char *dirname, int add_files)
{
    int success = false;

    DIR *dir = opendir(dirname);
    if (!dir)
    {
        logf("tagcache: opendir(%s) failed", dirname);
        check_failed();
        return false;
    }
    if (scan_trail.depth == 0)
        walk_start(&scan_trail, dir);

    /* check for a database.ignore and database.unignore; Finder's folders
       have none, and after a sync over USB, without the dircache yet,
       looking cost 11 ms a folder */
    int ignore = 0, unignore = 0;
#ifndef __PCTOOL__
    if (!itunesdb_synced_path(dirname))
#endif
        check_ignore(dirname, &ignore, &unignore);

    /* don't do anything if both ignore and unignore are there */
    if (ignore != unignore)
        add_files = unignore;

    /* Recursively scan the dir. */
    while (!scan_failed && !check_event_queue())
    {
        struct dirent *entry = readdir(dir);
        if (entry == NULL)
        {
            success = true;
            break;
        }

        if (is_dotdir_name(entry->d_name) || is_macos_name(entry->d_name))
            continue;

        struct dirinfo info = dir_get_info(dir, entry);
        size_t len = strlen(curpath);
        path_append(&curpath[len-1], PA_SEP_HARD, entry->d_name,
                    sizeof (curpath) - len);

        processed_dir_count++;
        if (info.attribute & ATTR_DIRECTORY)
        {
#ifndef SIMULATOR
            /* don't follow symlinks to dirs, but try to add it as a search root
             * this makes able to avoid looping in recursive symlinks */
            if (info.attribute & ATTR_LINK)
                add_search_root(curpath);
            else
#endif /* SIMULATOR */
            if (scan_enters(curpath, scan_outside)
                && walk_enter(&scan_trail, info.firstcluster))
            {
                check_dir(curpath, add_files);
                walk_leave(&scan_trail);
            }
        }
        else if (!add_files)
        {
#ifndef __PCTOOL__
            if (scan_outside)
                add_outside_image(curpath, &info);
#endif
        }
        /* nor a file of iPod_Control's own, beside its folders: it would be
           added at each import and removed by the check after it */
        else if (!ipod_control_private(curpath))
        {
#ifndef __PCTOOL__
            if (scan_outside)
                add_outside_image(curpath, &info);
#endif
            tc_stat.curentry = curpath;

            /* Add a new entry to the temporary db file. */
            add_tagcache(curpath, info.mtime, info.size);
            scan_checkpoint();
            /* the UI between them, as a tick goes by: the tags of hundreds
               read one after another, the bar under Checking Songs was drawn
               again only at the end */
            do_timed_yield();

            /* Wait until current path for debug screen is read and unset. */
            while (tc_stat.syncscreen && tc_stat.curentry != NULL)
                yield();

            tc_stat.curentry = NULL;
        }

        str_setlen(curpath, len);
    }

    closedir(dir);

    return success;
}

#ifndef __PCTOOL__
/* The songs in the folder at countpath and those in it, outside Finder's and
   as database.ignore leaves them, without their tags: in the dircache, in
   memory */
static char countpath[TAGCACHE_BUFSZ];
static int count_dir(bool add_files)
{
    int count = 0;
    DIR *dir = opendir(countpath);
    if (!dir)
        return 0;
    if (count_trail.depth == 0)
        walk_start(&count_trail, dir);
    int ignore, unignore;
    check_ignore(countpath, &ignore, &unignore);
    if (ignore != unignore)
        add_files = unignore;
    struct dirent *entry;
    while (!check_event_queue() && (entry = readdir(dir)) != NULL)
    {
        if (is_dotdir_name(entry->d_name) || is_macos_name(entry->d_name))
            continue;
        struct dirinfo info = dir_get_info(dir, entry);
        size_t len = strlen(countpath);
        path_append(&countpath[len-1], PA_SEP_HARD, entry->d_name,
                    sizeof (countpath) - len);
        if (info.attribute & ATTR_DIRECTORY)
        {
#ifndef SIMULATOR
            if (!(info.attribute & ATTR_LINK))
#endif
            if (!rockbox_dir(countpath) && !finder_dir(countpath)
                && !windows_bin(countpath)
                && walk_enter(&count_trail, info.firstcluster))
            {
                count += count_dir(add_files);
                walk_leave(&count_trail);
            }
        }
        else if (add_files && probe_file_format(countpath) != AFMT_UNKNOWN)
            count++;
        str_setlen(countpath, len);
        do_timed_yield();
    }
    closedir(dir);
    return count;
}

/* The songs outside Finder's folder: a sync's bar goes by them and iTunesDB's;
   the check's second half by those new, counted at the first new one, whose
   tags are read. A check with nothing new walks the folders once. */
static void count_outside(void)
{
    outside_counted = true;
    int songs = 0;
    for (struct search_roots_ll *r = scan_roots; r; r = r->next)
    {
        strmemccpy(countpath, r->path, sizeof(countpath));
        count_trail.depth = 0;
        if (dir_exists(countpath))
            songs += count_dir(true);
    }
    if (!scan_outside)
    {
        import_total += songs;
        return;
    }
    /* none new, the tags of some changed: by all those known, rather than
       full at the first; all of them when each is read once for its
       compilation mark */
    const int fresh = compilations_due ? MAX(songs, 1)
                      : songs > outside_known ? songs - outside_known
                                              : MAX(outside_known, 1);
    import_total = 2 * fresh;
    import_done = fresh;
}
#endif /* !__PCTOOL__ */

void tagcache_screensync_event(void)
{
    tc_stat.curentry = NULL;
}

void tagcache_screensync_enable(bool state)
{
    tc_stat.syncscreen = state;
}

/* a scan stopped before it got through the files, as by USB: what it found
   waits in the temp file, and an import after it would take the files it
   didn't reach for ones Finder knows nothing of */
static bool scan_cut_short;

#if !defined(__PCTOOL__) && !defined(PLUGIN)
/* An import of songs: half a KB a song for the scan's file, the database's
   files or a quarter KB a song for the commit's, and the reserve */
static unsigned long import_need_kb(unsigned long songs)
{
    const unsigned long files_kb = db_files_kb(); /* opened once, not by MAX() */
    return songs / 2 + MAX(files_kb, songs / 4) + LIBRARY_RESERVE_KB;
}

static bool scan_room(void)
{
    return room_for(import_need_kb(MAX(import_total, 0)));
}

/* the next import's room, and that of the caches made after the covers, as
   Search's names (a quarter KB a song and 1 MB): else those took the import's */
unsigned long tagcache_caches_floor_kb(void)
{
    const unsigned long songs = db_file_size(TAGCACHE_FILE_MASTER)
                                / sizeof(struct index_entry);
    return import_need_kb(songs) + songs / 4 + 1024;
}
#endif

#ifndef __PCTOOL__
/* this is called by the database tool to not pull in global_settings */
static
#endif
void do_tagcache_build(const char *path[])
{
    struct tagcache_header header;
    bool ret;

    scan_cut_short = false;
    scan_failed = false;
#ifndef __PCTOOL__
    for (int tag = 0; tag < TAG_COUNT; tag++)
        retag_fds[tag] = -2;
#endif
#if !defined(__PCTOOL__) && defined(ITUNESDB_HAVE_ART)
    /* the songs of a scan before, which the covers were made of */
    itunesdb_scan_forget();
#endif
    str_setlen(curpath, 0);
    data_size = 0;
    total_entry_count = 0;
    processed_dir_count = 0;
    walk_too_deep = walk_loops = 0;
#if !defined(__PCTOOL__) && !defined(PLUGIN)
    checkpoint_entries = 0;
    checkpoint_tick = current_tick;
#endif

#ifdef HAVE_DIRCACHE
    dircache_wait();
#endif

    logf("updating tagcache");

    cachefd = open_db_fd(TAGCACHE_FILE_TEMP, O_RDONLY);
    if (cachefd >= 0)
    {
        logf("skipping, cache already waiting for commit");
        close(cachefd);
        cachefd = -1;
        /* scan skipped: keep the import, and the forget, from running */
        scan_cut_short = restoring();
        return ;
    }

    if (!restore_load())
    {
        scan_cut_short = true;
        return ;
    }
    if (!scan_outside && !open_scan_temp())
    {
        scan_cut_short = true;
        restore_free();
        return ;
    }

    filenametag_fd = open_tag_fd(&header, tag_filename, false);
#ifndef __PCTOOL__
    /* the songs it has read once for their compilation marks, unless a
       whole scan has; a database made anew has them all from their tags */
    compilations_due = filenametag_fd >= 0
                       && !db_file_exists(TAGCACHE_FILE_COMPILATIONS);
    compilations_found = 0;
#if defined(HAVE_TC_RAMCACHE) && defined(HAVE_DIRCACHE)
    /* as after a sync over USB: a table of the filename file took a second
       to make for 6800 songs, for nothing */
    build_names_in_ram = tc_stat.ramcache && ram_names_handle > 0
                         && global_settings.tagcache_ram == TAGCACHE_RAM_ON;
#endif
    if (filenametag_fd >= 0 && !build_names_in_ram)
    {
        struct master_header mh;
        load_build_names(filenametag_fd, header.entry_count);
        build_masterfd = open_master_fd(&mh, false);
    }
#endif

    cpu_boost(true);

    logf("Scanning files...");
    /* Scan for new files. */
    ret = true;

    if (path[0] == NULL)
    {
        logf("tagcache path empty, skipping...");
        goto commit;
    }

    roots_ll[0].path = path[0];
    roots_ll[0].next = NULL;

#if defined(HAVE_MULTIVOLUME) && !defined(SIMULATOR) && !defined(__PCTOOL__) && !defined(APPLICATION)
    extern bool ns_volume_is_visible(int volume); /*rb_namespace.c*/
    /* i is for the path vector, j for the roots_ll array */
    int i = 1, j = 1;
    bool added = false;
    char volnamebuf[NUM_VOLUMES][VOL_MAX_LEN + 1];
    /* we can just parse the root directory ('/') and get to any mounted
    * volume but we can also enumerate a volume in the root directory
    * when this occurs it leads to multiple entries since the files can
    * be reached through multiple paths ex, /Foo could also be /SD1/Foo
    * we used to hide the volume that was mapped but then when you switch
    * from the sd to the internal the paths don't map to the right volume
    * instead we will attempt to rewrite the root with any non-hidden volumes
    * failing that just leave the paths alone */
    if (!strcmp(PATH_ROOTSTR, path[0]))
    {
        i = 0;
        j = 0;
    }
    /* path can be skipped , but root_ll entries can't */
    for(; path[i] && j < MAX_STATIC_ROOTS; i++)
    {
        /* check if the link target is inside of an existing search root
         * don't add if target is inside, we'll scan it later */
        if (!added && !strcmp(PATH_ROOTSTR, path[i]))
        {
            for (int v = 0; v < NUM_VOLUMES; v++)
            {
                if (ns_volume_is_visible(v))
                {
                    make_volume_root(v, volnamebuf[v]);
                    roots_ll[j].path = volnamebuf[v];
                    if (j > 0)
                        roots_ll[j-1].next = &roots_ll[j];
                    j++;
                    added = true;
                }
            }
            if(!added)
                j = 1;
            added = true;
            continue;
        }
#else
    /* i is for the path vector, j for the roots_ll array
     * path can be skipped , but root_ll entries can't */
    for(int i = 1, j = 1; path[i] && j < MAX_STATIC_ROOTS; i++)
    {
#endif /*def HAVE_MULTIVOLUME*/
        if (search_root_exists(path[i])) /* skip this path */
            continue;

        roots_ll[j].path = path[i];
        roots_ll[j-1].next = &roots_ll[j];
        j++;
    }

    struct search_roots_ll * this;
#ifndef __PCTOOL__
    /* for count_outside() */
    scan_roots = &roots_ll[0];
    outside_counted = false;
    /* before the walk, which can take Finder's folder first */
    if (import_phase == TAGCACHE_IMPORT_SCANNING)
    {
        count_outside();
#ifndef PLUGIN
        if (!scan_room())
        {
            scan_failed = true;
            ret = false;
        }
#endif
    }
#endif
    /* check_dir might add new roots */
    for(this = &roots_ll[0]; this; this = this->next)
    {
        logf("Search root %s", this->path);
        strmemccpy(curpath, this->path, sizeof(curpath));
        scan_trail.depth = 0;

        if (ret)
        {
            if (dir_exists(this->path))
                ret = check_dir(this->path, true);
            else
                logf("Dir not found %s", this->path);
        }
    }
    free_search_roots(&roots_ll[0]);
    if (walk_too_deep || walk_loops)
    {
        logf("scan passed over %d folders too deep, %d in a loop",
             walk_too_deep, walk_loops);
        health_note("library scan: folders passed over: %d at depth %d, %d"
                    " looping back", walk_too_deep, WALK_DEPTH_MAX,
                    walk_loops);
    }
#ifndef __PCTOOL__
    scan_roots = NULL;
    /* the images' sum of the whole walk only */
    if (scan_outside && ret)
        outside_images_valid = true;
    /* Every song read once for its mark: noted for good, by a walk that went
       through. Those marked count in the lists now, also without a commit */
    if (ret && !db_file_exists(TAGCACHE_FILE_COMPILATIONS))
    {
        const int fd = open_db_fd(TAGCACHE_FILE_COMPILATIONS,
                                  O_WRONLY | O_CREAT | O_TRUNC);
        if (fd >= 0)
            close(fd);
    }
    compilations_due = false;
#ifdef HAVE_TC_RAMCACHE
    if (compilations_found > 0)
    {
        music_names_make();
        states_generation++;
    }
#endif
    /* the commit can have the memory */
    itunesdb_forget_metadata();
#endif

commit:
    restore_free();
#ifdef TAGCACHE_SORT_FIELDS
    sort_scan_close();
#endif
    if (cachefd >= 0)
    {
        /* Write the header, after its data and the list of the entries it
           replaces, each on the disk before it is one to commit; the close
           syncs it. Not after a failed write, as of the Sort fields' file,
           whose songs it would count: the last checkpoint's stays until the
           files are removed. */
        if (!scan_failed
            && (!tagfile_wbuf_flush(cachefd)
#ifndef __PCTOOL__
                || !replaced_flush()
#endif
                || !scan_sync(cachefd)))
            scan_write_failed();
        if (!scan_failed)
        {
            header.magic = TAGCACHE_MAGIC;
            header.datasize = data_size;
            header.entry_count = total_entry_count;
            lseek(cachefd, 0, SEEK_SET);
            if (write(cachefd, &header, sizeof(struct tagcache_header))
                != sizeof(struct tagcache_header))
                scan_write_failed();
        }
        close(cachefd);
        cachefd = -1;
        /* The check's, cut short as by USB or switching off, isn't left: the
           next boot asked whether to commit it. The next check finds them
           again. */
        if (!ret && scan_outside)
            remove_scan_files();
    }
    if (scan_failed)
    {
        remove_scan_files();
        ret = false;
    }

    if (filenametag_fd >= 0)
    {
        close(filenametag_fd);
        filenametag_fd = -1;
    }
#ifndef __PCTOOL__
    free_build_names();
    /* before the commit writes the files anew */
    retag_fds_close();
#endif

    if (!ret)
    {
        logf("Aborted.");
        scan_cut_short = true;
        cpu_boost(false);
        return ;
    }

    /* Commit changes to the database. */
#ifdef __PCTOOL__
    allocate_tempbuf();
#endif
    /* the check outside Finder's folder shows a screen only for a change */
    if (import_phase == TAGCACHE_IMPORT_SCANNING
        || (import_phase == TAGCACHE_IMPORT_CHECKING && total_entry_count > 0))
        set_import_phase(TAGCACHE_IMPORT_SAVING);
    if (scan_outside && total_entry_count == 0)
        ; /* none new, and no file made for them */
    else if (commit())
    {
        logf("tagcache built!");
    }
#ifdef __PCTOOL__
    free_tempbuf();
#endif

#ifdef HAVE_TC_RAMCACHE
    if (tcramcache.hdr)
    {
        /* Import runtime statistics if we just initialized the db. */
        if (current_tcmh.serial == 0)
            queue_post(&tagcache_queue, Q_IMPORT_CHANGELOG, 0);
    }
#endif

    cpu_boost(false);
}

#ifndef __PCTOOL__
void tagcache_build(void)
{
    char *vect[MAX_STATIC_ROOTS + 1]; /* +1 to ensure NULL sentinel */
    char str[sizeof(global_settings.tagcache_scan_paths)];
    strmemccpy(str, global_settings.tagcache_scan_paths, sizeof(str));

    int res = split_string(str, ':', vect, MAX_STATIC_ROOTS);
    vect[res] = NULL;

    do_tagcache_build((const char**)vect);
}
#endif /* __PCTOOL__ */

#ifdef HAVE_TC_RAMCACHE
static void load_ramcache(void)
{
    if (!tcramcache.hdr)
        return ;

    cpu_boost(true);
    /* not searched while it loads again, as after an update that found
       nothing new, which left it as it was: its names were gone meanwhile */
    tc_stat.ramcache = false;
    /* the kinds made anew, without the albums' marks */
    compilation_albums = false;

#ifndef __PCTOOL__
    /* taken before the load, which keeps the cache from moving */
    ram_names_alloc(current_tcmh.tch.entry_count, ram_paths_needed());
#endif

    /* At first we should load the cache (if exists). It's searched once its
       paths are in order: their sort lets other threads go, and a track
       looked up meanwhile was found in none of them, its play not counted */
    load_cut_short = false;
    const bool loaded = load_tagcache();

#ifndef __PCTOOL__
    if (loaded && ram_names_handle > 0 && !ram_names_overflow)
    {
        struct path_name *names = core_get_data_pinned(ram_names_handle);
        /* their places, in the mtime they don't use */
        for (long i = 0; i < ram_names_count; i++)
            names[i].mtime = i;
        sort_names_hash(names, ram_names_count);
        if (!sort_names_hash_distinct(names, ram_names_count))
        {
            sort_names_place(names, ram_names_count);
            qsort_yielding(names, ram_names_count, sizeof(*names),
                           cmp_path_name);
        }
        core_put_data_pinned(names);
    }
    else
        free_ram_names();
#endif
    tc_stat.ramcache = loaded;
    music_names_make();
    song_count = -1; /* counted again, by the kinds now in memory or without */

    /* Stopped by USB, as on connecting the iPod just after it started, it is
       loaded again once idle: taken for a failure, the database was off until
       the next boot, and the songs copied over USB went unchecked */
    if (!tc_stat.ramcache && !load_cut_short)
    {
        /* If loading failed, it must indicate some problem with the db
         * so disable it entirely to prevent further issues. */
        tc_stat.ready = false;
        tcramcache.hdr = NULL;
        int handle = tcramcache.handle;
        tcramcache.handle = 0;
        /* or the next commit borrows the freed buffer and panics */
        tc_stat.ramcache_allocated = 0;
        ram_kinds_count = 0;
    music_names_room = 0;
        core_free(handle);
    }

    cpu_boost(false);
}

/* The cache is allocated at boot for the database as it was. When a commit
   has made the database larger than that, loading it fails and switches
   the database off until the next boot, so allocate it anew first. */
static void reallocate_ramcache(void)
{
    if (!global_settings.tagcache_ram)
        return;
    tc_stat.ramcache = false;
    if (tcramcache.handle > 0)
    {
        int handle = tcramcache.handle;
        tcramcache.hdr = NULL;
        tcramcache.handle = 0;
        tc_stat.ramcache_allocated = 0;
        core_free(handle);
    }
    allocate_tagcache();
}

void tagcache_unload_ramcache(void)
{
    tc_stat.ramcache = false;
    song_count = -1;
#ifndef __PCTOOL__
    free_ram_names();
#endif
    /* Just to make sure there is no statefile present. */
    // remove_db_file(TAGCACHE_STATEFILE);
}
#endif /* HAVE_TC_RAMCACHE */

#ifndef __PCTOOL__

/*
 * db_file_exists is noinline to minimize stack usage
 */
static bool NO_INLINE db_file_exists(const char* filename)
{
    char buf[MAX_PATH];

    snprintf(buf, sizeof(buf), "%s/%s", tc_stat.db_path, filename);

    return file_exists(buf);
}

/* Updates the database from the files, also when the commit had to wait
   for a buffer, and loads it into the cache again at its new size. False
   when the scan was cut short: its part waits for the next try. */
/* the database in memory again after a commit, which unloads it */
static void reload_after_commit(void)
{
#ifdef HAVE_TC_RAMCACHE
    if (!tc_stat.ramcache)
    {
        reallocate_ramcache();
        load_ramcache();
    }
#endif
}

/* Whether the tag files are sorted otherwise than by these rules and the Sort
   fields Finder's songs have now: by an older firmware, by the commit's
   plugin, before a sync changed the Sort fields, or for a menu language with
   other alphabets first. At boot, from the order's mark and two headers. */
static bool order_stale(void)
{
    struct master_header mh;
    int fd = open_master_fd(&mh, false);
    if (fd < 0)
        return false; /* none: the first commit sorts it */
    close(fd);
    struct order_mark mark;
    fd = open_db_fd(TAGCACHE_FILE_ORDER, O_RDONLY);
    if (fd < 0)
        return true;
    /* with Quick Scroll's letters after it */
    const bool read_whole = read(fd, &mark, sizeof(mark)) == sizeof(mark)
        && ffilesize(fd) == (off_t)(sizeof(mark) + sizeof(initials));
    close(fd);
    return !read_whole || mark.magic != ORDER_MAGIC
           || mark.rules != ORDER_RULES(language_first())
           || mark.commitid != mh.commitid
           || mark.finder != finder_sort_crc();
}

/* The database sorted again if it's stale, by a commit of no new entries but
   of every tag file, under the import's screen: once at the first boot after
   an update, after a sync that changed Sort fields, and once the menu language
   has other alphabets first. Its new commit id has the caches made from it
   made again, as after a sync. True once sorted. */
static bool resort_if_stale(void)
{
    if (!order_stale())
        return false;
    /* an empty file of new entries, unless one waits with some */
    const bool made = !db_file_exists(TAGCACHE_FILE_TEMP);
    if (made)
    {
        const struct tagcache_header none = { TAGCACHE_MAGIC, 0, 0 };
        int fd = open_db_fd(TAGCACHE_FILE_TEMP, O_WRONLY | O_CREAT | O_TRUNC);
        if (fd < 0)
            return false;
        const bool ok = write(fd, &none, sizeof(none)) == sizeof(none);
        if (close(fd) < 0 || !ok)
        {
            remove_db_file(TAGCACHE_FILE_TEMP);
            return false;
        }
    }
    logf("sorting the database again");
    const int phase = import_phase;
    set_import_phase(TAGCACHE_IMPORT_SAVING);
    commit_resorting = true;
    allocate_tempbuf();
    commit();
    free_tempbuf();
    commit_resorting = false;
    /* A commit that didn't go through, as for want of memory, leaves the
       file: waiting, it would have every scan skipped, and the boot ask
       whether to commit it. The mark stays stale, for the next try. */
    if (made)
        remove_db_file(TAGCACHE_FILE_TEMP);
    set_import_phase(phase);
    return !order_stale();
}

/* the entries of the scan's file waiting for a commit, -1 for none: 0 for
   an empty one, or one cut short before its header was written */
static long temp_entries(void)
{
    struct tagcache_header h;
    int fd = open_db_fd(TAGCACHE_FILE_TEMP, O_RDONLY);
    if (fd < 0)
        return -1;
    const bool whole = read(fd, &h, sizeof(h)) == sizeof(h)
                       && h.magic == TAGCACHE_MAGIC;
    close(fd);
    return whole ? h.entry_count : 0;
}

#ifdef TAGCACHE_FINGERPRINT
/* The library check's fingerprint. The check after a boot or USB
   (Q_CHECK_OUTSIDE) is skipped when a fingerprint of exactly what it reads is
   the one saved after the last check that went through, the database then as
   the files were; any doubt has it run. Three FNV-1a sums, each in the order
   its walk meets things, so a folder listed in another order costs a check:
   - outside: the check's walk (check_dir()) from the scan's roots, going
     into the folders it goes into (scan_enters(), not the names of "." and
     ".." nor macOS's) and no deeper than it goes; each of them by its depth
     and name, and each file it reads by its depth, name, size and FAT write
     date and time: the songs (probe_file_format()), the images it sums as
     covers (outside_image()), database.ignore and database.unignore; in
     ignored folders too, whose images it sums.
   - finder: all of Finder's folder (ITUNESDB_MUSIC_DIR), whose files
     check_synced_files() looks for, by the same.
   - identity: this firmware (its parsers, the scan's list of files left
     out), the menu language's first alphabets (order_stale()), the
     database's commit id, entries and data size, and the size and FAT
     time of each of its files but those of the statistics and the dumps,
     of Finder's Sort fields and of iTunesDB, whose records the scan compares
     the songs outside Finder's folder with (retag_differs()).
   Read from the dircache in memory alone, nothing allocated; the simulator,
   which has none, reads its host's folders. The check runs if the scan's or
   the database's folder was set by hand, the dircache isn't ready whole, a
   folder isn't cached whole or the cache changes under the walk, a folder is
   as deep as the check passes over, work is pending (a restore, a scan's file
   or a commit waiting, no room, the database or all its paths not in memory,
   an import due again), or none was saved. Saved, with the images' sum the
   check found (outside_images), only by a check that went through
   (fp_check_end()); kept in FP_FILE, read once at boot, with the unreadable
   songs that check left out after it, each read again and summed at the
   decision to skip (fp_unreadable_same()). */
#define FP_FILE    ROCKBOX_DIR "/library_check.dat"
#define FP_MAGIC   0x50465752 /* "RWFP" */
#define FP_VERSION 2 /* 2: the unreadable songs */
struct fp_record
{
    uint32_t magic;
    uint32_t version;
    uint64_t outside, finder, identity;
    uint32_t images;   /* the images' sum the check found */
    uint32_t files;    /* the files summed, for the log */
    /* the unreadable songs listed after it in FP_FILE, and crc_32() of
       that list */
    uint32_t unreadable, unreadable_crc;
    uint32_t crc;      /* crc_32() of the fields before it */
};
static struct fp_record fp_saved;
static bool fp_saved_valid;
/* the files' sums the check running began with, saved with the identity at
   its end if it goes through */
static struct fp_record fp_pending;
static bool fp_pending_valid;

enum { FP_OUTSIDE, FP_FINDER, FP_DATABASE, FP_ITUNES, FP_TAKE };

struct fp_sum
{
    uint64_t h;
    uint32_t files;
    const char *doubt;  /* why it can't stand for the check, NULL if it can */
    /* FP_TAKE's: what of each entry is summed (tagcache_folder_sum()) */
    int (*take)(const char *name, bool folder, int depth);
};

struct fp_info
{
    unsigned int attr;
    uint32_t size;
    uint32_t time;     /* the FAT date over its time; the simulator's mtime */
};

static void fp_sum_init(struct fp_sum *s)
{
    s->h = 0xcbf29ce484222325ull;
    s->files = 0;
    s->doubt = NULL;
    s->take = NULL;
}

static void fp_add(struct fp_sum *s, const void *data, size_t len)
{
    const unsigned char *p = data;
    for (size_t i = 0; i < len; i++)
        s->h = (s->h ^ p[i]) * 0x100000001b3ull;
}

static void fp_add_u32(struct fp_sum *s, uint32_t v)
{
    fp_add(s, &v, sizeof(v));
}

static void fp_add_name(struct fp_sum *s, const char *name)
{
    fp_add(s, name, strlen(name) + 1);
}

/* An entry the walk met: summed if the check reads it; true for a folder to
   go into, as the check goes into it */
static bool fp_entry(struct fp_sum *s, int mode, int depth, const char *path,
                     const char *name, const struct fp_info *info)
{
    const bool folder = info->attr & ATTR_DIRECTORY;
    int took = TAGCACHE_SUM_ENTER;
    if (is_dotdir_name(name))
        return false;
    switch (mode)
    {
        case FP_OUTSIDE:
            if (is_macos_name(name))
                return false;
            if (folder)
            {
                if (!scan_enters(path, true))
                    return false;
                /* where walk_enter() stops it, as a damaged FAT's loop
                   meets that too */
                if (depth + 1 >= WALK_DEPTH_MAX)
                {
                    s->doubt = "a folder deeper than the check goes";
                    return false;
                }
                break;
            }
            if (probe_file_format(name) == AFMT_UNKNOWN && !outside_image(path)
                && strcasecmp(name, "database.ignore")
                && strcasecmp(name, "database.unignore"))
                return false;
            break;
        case FP_FINDER:
            break;
        case FP_DATABASE:
            /* its files, those of the statistics and the dumps aside, which
               change without a commit; a scan's file waiting is work the
               check does first */
            if (folder)
                return false;
            if (!strcasecmp(name, TAGCACHE_FILE_TEMP))
                s->doubt = "a scan's file waits for its commit";
            if (!strcasecmp(name, "itunesdb_sort.dat"))
                break;
            if (strncasecmp(name, "database_", 9)
                || !strcasecmp(name, TAGCACHE_FILE_MASTER)
                || !strcasecmp(name, TAGCACHE_FILE_CHANGELOG)
                || !strcasecmp(name, TAGCACHE_STATEFILE)
#ifdef SIMULATOR
                || !strcasecmp(name, SCAN_MARK_SIM_FILE)
#endif
                )
                return false;
            break;
        case FP_ITUNES:
            if (folder || strcasecmp(name, "iTunesDB"))
                return false;
            break;
        case FP_TAKE:
            took = s->take(name, folder, depth);
            if (took == TAGCACHE_SUM_SKIP)
                return false;
            break;
    }
    fp_add_u32(s, depth);
    fp_add_name(s, name);
    fp_add_u32(s, folder);
    if (!folder)
    {
        /* a folder's time isn't read, and changes as the Mac goes into it */
        fp_add_u32(s, info->size);
        fp_add_u32(s, info->time);
        if (mode == FP_OUTSIDE || mode == FP_FINDER)
            s->files++;
    }
    return folder && mode != FP_DATABASE && took == TAGCACHE_SUM_ENTER;
}

/* A file whose path is longer than MAX_PATH, met by a walk of the songs'
   folders: the scan can't add it (add_tagcache()) nor the core open it, so
   its name, size and time are summed as they are, and a change of it still
   has the check run, which then leaves it out again as before. True if
   summed, or passed over as the scan passes over it; false for a folder, or
   in a walk of another kind, which stay a doubt. Two such files kept every
   check from being skipped, at each boot and after each USB session. */
static bool fp_long_entry(struct fp_sum *s, int mode, int depth,
                          const char *name, const struct fp_info *info)
{
    if (info->attr & ATTR_DIRECTORY
        || (mode != FP_OUTSIDE && mode != FP_FINDER))
        return false;
    if (mode == FP_OUTSIDE && is_macos_name(name))
        return true;
    fp_add_u32(s, 0xfffffff0u); /* unlike any depth an entry is summed at */
    fp_add_u32(s, depth);
    fp_add_name(s, name);
    fp_add_u32(s, info->size);
    fp_add_u32(s, info->time);
    s->files++;
    return true;
}

#ifndef HAVE_DIRCACHE
/* the simulator's: its host's folders, as its scan reads them */
static bool fp_walk_dir(struct fp_sum *s, int mode, char *path, size_t len,
                        int depth)
{
    DIR *dir = opendir(len ? path : PATH_ROOTSTR);
    if (!dir)
    {
        if (depth > 0)
            s->doubt = "a folder not read";
        return depth == 0;
    }
    struct dirent *entry;
    while (!s->doubt && (entry = readdir(dir)) != NULL)
    {
        const struct dirinfo dinfo = dir_get_info(dir, entry);
        const size_t nlen = strlen(entry->d_name);
        const struct fp_info info = {
            dinfo.attribute, dinfo.size, (uint32_t)dinfo.mtime
        };
        if (len + 1 + nlen >= MAX_PATH)
        {
            if (is_dotdir_name(entry->d_name)
                || fp_long_entry(s, mode, depth, entry->d_name, &info))
                continue;
            s->doubt = "a path too long";
            break;
        }
        path[len] = PATH_SEPCH;
        memcpy(path + len + 1, entry->d_name, nlen + 1);
        if (fp_entry(s, mode, depth, path, entry->d_name, &info))
            fp_walk_dir(s, mode, path, len + 1 + nlen, depth + 1);
    }
    closedir(dir);
    return !s->doubt;
}
#endif

#ifdef HAVE_DIRCACHE
/* the doubt of a folder the dircache hasn't whole, with the folder and why
   (dircache_tree_start()), for health.log */
static const char *fp_not_whole(const char *path, int rc)
{
    static char text[MAX_PATH + 64];
    snprintf(text, sizeof(text), "a folder not cached whole (%s: %s)", path,
             rc == -3 ? "an entry left out"
             : rc == -4 ? "not scanned yet"
             : rc == -2 ? "too deep" : "not found");
    return text;
}
#endif

/* The walk of the folder top and those in it the entries say to go into;
   none there is summed as none. False for a doubt, which s says */
static bool fp_walk(struct fp_sum *s, int mode, const char *top)
{
    char path[MAX_PATH];
    size_t len = strlen(top);
    if (len && top[len - 1] == PATH_SEPCH)
        len--;
    if (len >= sizeof(path))
    {
        s->doubt = "a path too long";
        return false;
    }
    memcpy(path, top, len);
    path[len] = '\0';
    /* where each walk begins, as a folder at its start would be one deeper */
    fp_add_u32(s, 0xffffffffu - mode);
#ifdef HAVE_DIRCACHE
    struct dircache_tree tree;
    char name[MAX_PATH];
    size_t lens[DIRCACHE_TREE_DEPTH];
    int rc = dircache_tree_start(&tree, top);
    /* not found in the cache, which may not know: the disk says, as of
       Finder's folder on an iPod that Finder never synced */
    if (rc == -1 && !dir_exists(top))
        rc = 0;
    if (rc <= 0)
    {
        if (rc < 0)
            s->doubt = fp_not_whole(path, rc);
        return rc == 0;
    }
    lens[0] = len;
    struct dircache_tree_info dinfo;
    unsigned int n = 0;
    while ((rc = dircache_tree_next(&tree, name, sizeof(name), &dinfo)) > 0)
    {
        const int depth = tree.depth;
        const size_t dlen = lens[depth], nlen = strlen(name);
        const struct fp_info info = { dinfo.attr, dinfo.size, dinfo.time };
        if (dlen + 1 + nlen >= sizeof(path))
        {
            if (is_dotdir_name(name)
                || fp_long_entry(s, mode, depth, name, &info))
                continue;
            s->doubt = "a path too long";
            return false;
        }
        path[dlen] = PATH_SEPCH;
        memcpy(path + dlen + 1, name, nlen + 1);
        if (fp_entry(s, mode, depth, path, name, &info))
        {
            const int erc = dircache_tree_enter(&tree);
            if (erc < 0)
            {
                s->doubt = fp_not_whole(path, erc);
                return false;
            }
            lens[tree.depth] = dlen + 1 + nlen;
        }
        if (s->doubt)
            return false;
        if (!(++n & 255))
            yield();
    }
    if (rc < 0)
        s->doubt = "the dircache changed under the walk";
    return rc == 0;
#else
    return fp_walk_dir(s, mode, path, len, 0);
#endif
}

/* The walks of the files the check reads: the outside one from the scan's
   roots as do_tagcache_build() makes them of "/", every volume shown */
static bool fp_files(struct fp_sum *outside, struct fp_sum *finder)
{
#if defined(HAVE_MULTIVOLUME) && !defined(SIMULATOR)
    extern bool ns_volume_is_visible(int volume); /*rb_namespace.c*/
    char root[VOL_MAX_LEN + 1];
    bool any = false;
    for (int v = 0; v < NUM_VOLUMES && !outside->doubt; v++)
    {
        if (!ns_volume_is_visible(v))
            continue;
        make_volume_root(v, root);
        any = true;
        fp_walk(outside, FP_OUTSIDE, root);
    }
    if (!any)
        fp_walk(outside, FP_OUTSIDE, PATH_ROOTSTR);
    /* on the first volume, by its name, as the entries' paths have it */
    char top[VOL_MAX_LEN + sizeof(ITUNESDB_MUSIC_DIR) + 1];
    strcpy(top + make_volume_root(0, top), ITUNESDB_MUSIC_DIR);
#else
    fp_walk(outside, FP_OUTSIDE, PATH_ROOTSTR);
    const char *top = ITUNESDB_MUSIC_DIR;
#endif
    if (!outside->doubt)
        fp_walk(finder, FP_FINDER, top);
    return !outside->doubt && !finder->doubt;
}

/* the database as it is, and what the check goes by besides the files */
static bool fp_identity(struct fp_sum *s)
{
    fp_add_name(s, rbversion);
    fp_add_u32(s, FP_VERSION);
    fp_add_u32(s, language_first());
    fp_add_u32(s, current_tcmh.commitid);
    fp_add_u32(s, current_tcmh.tch.entry_count);
    fp_add_u32(s, current_tcmh.tch.datasize);
    fp_walk(s, FP_DATABASE, tc_stat.db_path);
    if (!s->doubt)
        fp_walk(s, FP_ITUNES, "/iPod_Control/iTunes");
    return !s->doubt;
}

/* why the check can't be skipped, whatever the files: NULL if it can */
static const char *fp_doubt(void)
{
    if (strcmp(global_settings.tagcache_scan_paths, PATH_ROOTSTR))
        return "the scan's folders set by hand";
    if (strcasecmp(tc_stat.db_path, ROCKBOX_DIR))
        return "the database's folder set by hand";
    if (restore_pending)
        return "a restore of the statistics pending";
    if (no_space || tc_stat.commit_delayed || commit_no_memory
        || update_left_out)
        return "a commit put off";
    if (!tc_stat.ready || !tc_stat.ramcache || tagcache_ram_pending())
        return "the database not in memory";
    if (!ram_paths_all())
        return "the songs' paths not all in memory";
    if (itunesdb_pass_due())
        return "Finder's import due again";
#ifdef HAVE_DIRCACHE
    struct dircache_info info;
    dircache_get_info(&info);
    if (info.status != DIRCACHE_READY)
        return "the dircache not ready";
    if (info.full_since_build)
        return "files the dircache had no room for";
#endif
    return NULL;
}

/* a clock in microseconds, for the notes' times: their differences are
   right across its wrap */
static unsigned long fp_us(void)
{
#ifdef USEC_TIMER
    return USEC_TIMER;
#else
    return (unsigned long)current_tick * (1000000 / HZ);
#endif
}

static long fp_ms_since(unsigned long start)
{
    return (long)((fp_us() - start) / 1000);
}

/* The files' sums now, for the check about to run, kept for its save:
   true, or false with a note of the doubt */
static bool fp_files_now(const char *what, struct fp_record *now)
{
    const unsigned long start = fp_us();
    struct fp_sum outside, finder;
    fp_sum_init(&outside);
    fp_sum_init(&finder);
    const char *doubt = fp_doubt();
    if (!doubt && !fp_files(&outside, &finder))
        doubt = outside.doubt ? outside.doubt : finder.doubt;
    const long ms = fp_ms_since(start);
    fp_pending_valid = false;
    if (doubt)
    {
        health_note("%s: no fingerprint (%s), %ld ms", what, doubt, ms);
        return false;
    }
    memset(now, 0, sizeof(*now));
    now->outside = outside.h;
    now->finder = finder.h;
    now->files = outside.files + finder.files;
    fp_pending = *now;
    fp_pending_valid = true;
    return true;
}

#ifdef TAGCACHE_READ_WATCH
static unsigned char skip_content_buf[SKIP_CONTENT_BUF]; /* the UI's */

/* The unreadable songs the last check that went through listed, after its
   record in FP_FILE: each read again whole and summed as then. NULL if
   all are as they were, else why the check runs: one changed, one not read
   again, or the list not whole. */
static const char *fp_unreadable_same(void)
{
    const int fd = open(FP_FILE, O_RDONLY);
    if (fd < 0)
        return "the unreadable songs' list not read";
    const char *why = NULL;
    struct fp_record r;
    /* the record loaded at boot, which the list goes with */
    if (read(fd, &r, sizeof(r)) != sizeof(r) || r.crc != fp_saved.crc
        || r.unreadable != fp_saved.unreadable
        || r.unreadable_crc != fp_saved.unreadable_crc)
        why = "the unreadable songs' list not read";
    uint32_t crc = 0xffffffff;
    for (uint32_t i = 0; !why && i < fp_saved.unreadable; i++)
    {
        static struct fp_unreadable u;
        if (read(fd, &u, sizeof(u)) != sizeof(u))
        {
            why = "the unreadable songs' list not read";
            break;
        }
        crc = crc_32(&u, sizeof(u), crc);
        u.path[sizeof(u.path) - 1] = '\0';
        const int song = open(u.path, O_RDONLY);
        uint64_t content;
        if (song < 0 || !content_hash(song, &content, skip_content_buf,
                                      SKIP_CONTENT_BUF, true))
            why = "an unreadable song not read again";
        else if (content != u.content)
            why = "an unreadable song's content";
        if (song >= 0)
            close(song);
    }
    if (!why && crc != fp_saved.unreadable_crc)
        why = "the unreadable songs' list damaged";
    close(fd);
    return why;
}
#endif

/* At tagcache_check_sync(), with the dircache built: true if nothing the
   check reads changed since the last check that went through */
static bool fp_check_skip(void)
{
    const unsigned long start = fp_us();
    struct fp_record now;
    if (!fp_files_now("library check", &now))
        return false;
    struct fp_sum identity;
    fp_sum_init(&identity);
    if (!fp_identity(&identity))
    {
        fp_pending_valid = false;
        health_note("library check: no fingerprint (%s), %ld ms",
                    identity.doubt, fp_ms_since(start));
        return false;
    }
    const long ms = fp_ms_since(start);
    if (!fp_saved_valid)
    {
        health_note("library check: no fingerprint (none saved), %lu files,"
                    " %ld ms", (unsigned long)now.files, ms);
        return false;
    }
    const bool outside = now.outside != fp_saved.outside;
    const bool finder = now.finder != fp_saved.finder;
    const bool database = identity.h != fp_saved.identity;
    const char *song = NULL;
#ifdef TAGCACHE_READ_WATCH
    /* the unreadable songs' content too: a good copy with the same name,
       size and time, as Finder keeps a file's time as it copies */
    unsigned long read_again = 0;
    if (!outside && !finder && !database && fp_saved.unreadable)
    {
        const unsigned long reading = fp_us();
        song = fp_unreadable_same();
        read_again = fp_ms_since(reading);
    }
#endif
    if (!outside && !finder && !database && !song)
    {
        fp_pending_valid = false;
#ifdef TAGCACHE_READ_WATCH
        if (fp_saved.unreadable)
            health_note("library check skipped: unchanged, %lu files, %ld ms;"
                        " %lu unreadable songs read again in %lu ms",
                        (unsigned long)now.files, ms,
                        (unsigned long)fp_saved.unreadable, read_again);
        else
#endif
        health_note("library check skipped: unchanged, %lu files, %ld ms",
                    (unsigned long)now.files, ms);
        return true;
    }
#ifdef TAGCACHE_READ_WATCH
    if (song)
    {
        health_note("library check: changed (%s), %lu files, %ld ms;"
                    " read again in %lu ms", song, (unsigned long)now.files,
                    ms, read_again);
        return false;
    }
#endif
    health_note("library check: changed (%s%s%s%s%s), %lu files, %ld ms",
                outside ? "songs outside Finder's folder" : "",
                outside && (finder || database) ? ", " : "",
                finder ? "Finder's folder" : "",
                finder && database ? ", " : "",
                database ? "the database" : "",
                (unsigned long)now.files, ms);
    return false;
}

static uint32_t fp_crc(const struct fp_record *r)
{
    return crc_32(r, offsetof(struct fp_record, crc), 0xffffffff);
}

/* at boot: the one saved, if it's whole and of this format */
static void fp_load(void)
{
    struct fp_record r;
    const int fd = open(FP_FILE, O_RDONLY);
    if (fd < 0)
        return;
    const bool whole = read(fd, &r, sizeof(r)) == sizeof(r);
    close(fd);
    fp_saved_valid = whole && r.magic == FP_MAGIC && r.version == FP_VERSION
                     && r.crc == fp_crc(&r);
    if (fp_saved_valid)
        fp_saved = r;
}

/* At the end of the check the files' sums were taken for: saved with the
   database's identity now, if it went through with the database as the
   files are (incomplete NULL); else a note why not. The one saved before
   stays: it is of a database as its files were, which the identity tells
   apart from any other. */
static void fp_check_end(const char *incomplete)
{
    if (!fp_pending_valid)
        return;
    fp_pending_valid = false;
    struct fp_record r = fp_pending;
    struct fp_sum identity;
    fp_sum_init(&identity);
    if (!incomplete && !fp_identity(&identity))
        incomplete = identity.doubt;
    if (incomplete)
    {
        health_note("library check: fingerprint not saved (%s)", incomplete);
        return;
    }
    r.magic = FP_MAGIC;
    r.version = FP_VERSION;
    r.identity = identity.h;
    r.images = outside_images;
    /* the unreadable songs after it, as many as check_incomplete() let by */
    const void *list = NULL;
    size_t list_size = 0;
    r.unreadable = r.unreadable_crc = 0;
#ifdef TAGCACHE_READ_WATCH
    list = unreadable;
    list_size = unreadable_kept * sizeof(unreadable[0]);
    r.unreadable = unreadable_kept;
    r.unreadable_crc = crc_32(unreadable, list_size, 0xffffffff);
#endif
    r.crc = fp_crc(&r);
    const int fd = whole_file_open(FP_FILE);
    if (fd < 0
        || !whole_file_close(fd, FP_FILE,
                             write(fd, &r, sizeof(r)) == sizeof(r)
                             && (!list_size
                                 || write(fd, list, list_size)
                                    == (ssize_t)list_size)))
    {
        health_note("library check: fingerprint not written");
        return;
    }
    fp_saved = r;
    fp_saved_valid = true;
    health_note("library check: fingerprint saved, %lu files",
                (unsigned long)r.files);
}

/* why the database in memory can't be told by its identity now, as for the
   car's table: NULL if it can */
static const char *table_doubt(void)
{
    if (!tc_stat.ready || !tc_stat.ramcache || !tcramcache.hdr
        || tagcache_ram_pending())
        return "the database not in memory";
    if (tc_stat.commit_step > 0 || import_phase != TAGCACHE_IMPORT_NONE)
        return "the database being changed";
    if (no_space || tc_stat.commit_delayed || commit_no_memory
        || update_left_out)
        return "a commit put off";
    if (!ram_paths_all())
        return "the songs' paths not all in memory";
#ifdef HAVE_DIRCACHE
    struct dircache_info info;
    dircache_get_info(&info);
    if (info.status != DIRCACHE_READY)
        return "the dircache not ready";
    if (info.full_since_build)
        return "files the dircache had no room for";
#endif
    return NULL;
}

/* Each entry, a byte: deleted (the iPod's own Delete makes no commit), or
   else its kind (ram_kinds_refresh() changes it without one) and whether
   its path is in memory; a deleted one's are never read, and a load leaves
   them out. The paths themselves are those of the database's files as they
   were loaded (ram_path_add()), which the identity tells. Without a yield,
   as a load after a commit would free what it reads: a few ms. */
static void fp_entries(struct fp_sum *s)
{
    const long n = current_tcmh.tch.entry_count;
    const uint32_t *offsets = core_get_data_pinned(ram_paths_handle);
    unsigned char run[256];
    size_t k = 0;
    fp_add_u32(s, n);
    for (long i = 0; i < n; i++)
    {
        const struct index_entry *idx = &tcramcache.hdr->indices[i];
        run[k++] = (idx->flag & FLAG_DELETED)
                   ? 0x01 : ram_kind(i) << 1 | (offsets[i] ? 0x10 : 0);
        if (k == sizeof(run))
        {
            fp_add(s, run, k);
            k = 0;
        }
    }
    fp_add(s, run, k);
    core_put_data_pinned((void *)offsets);
}

bool tagcache_table_identity(uint64_t *sum, const char **doubt)
{
    const char *why = table_doubt();
    struct fp_sum s;
    fp_sum_init(&s);
    if (!why && !fp_identity(&s))
        why = s.doubt;
    /* again after the walk's yields, a commit's load maybe begun meanwhile;
       then none until the pass is over. ram_paths_all() says the offsets
       are there for every entry. */
    if (!why)
        why = table_doubt();
    if (!why)
        fp_entries(&s);
    *sum = s.h;
    *doubt = why;
    return !why;
}

bool tagcache_folder_sum(uint64_t *sum, const char *top,
                         int (*take)(const char *name, bool folder, int depth),
                         const char **doubt)
{
    struct fp_sum s;
    fp_sum_init(&s);
    s.h = *sum;
    s.take = take;
    fp_add_name(&s, top);
    fp_walk(&s, FP_TAKE, top);
    *sum = s.h;
    *doubt = s.doubt;
    return !s.doubt;
}
#endif /* TAGCACHE_FINGERPRINT */

/* the new files of a scan before, as of one whose commit found no buffer */
static void commit_waiting(void)
{
    if (db_file_exists(TAGCACHE_FILE_TEMP))
    {
        allocate_tempbuf();
        commit();
        free_tempbuf();
    }
}

static bool update_and_reload(void)
{
    /* one waits from before: it goes in first, or the scan would be skipped
       for it and miss the new files */
    const bool no_database = !db_file_exists(TAGCACHE_FILE_MASTER);
    commit_waiting();
    /* one that began the database: this import goes on with its first
       build. Cut short again, the next boot finds a database, and the songs
       after the cut are new to it, as after any import. */
    commit_first_build = no_database && db_file_exists(TAGCACHE_FILE_MASTER);
    /* one whose commit was put off, as for want of memory: the scan is
       skipped for it, and the songs after its cut wait for the next import */
    const bool waited = db_file_exists(TAGCACHE_FILE_TEMP);
    tagcache_build();
    itunesdb_forget_metadata(); /* if the scan was skipped */
    bool scanned = !scan_cut_short;
    if (import_phase != TAGCACHE_IMPORT_NONE
        && import_phase != TAGCACHE_IMPORT_CHECKING)
        set_import_phase(TAGCACHE_IMPORT_LOADING);
    if (scanned && db_file_exists(TAGCACHE_FILE_TEMP))
    {
        /* The commit found no buffer to borrow and waits for the next
           boot; take one just for it, as at boot */
        allocate_tempbuf();
        commit();
        free_tempbuf();
    }
    /* The import isn't done: its scan was skipped for that file, and
       iTunesDB's songs were let go. Tried again by the next import, the next
       boot's, or USB's when iTunesDB differs from its stamp, which commits
       the file first if it still waits, then scans; only then is it
       stamped. */
    if (waited)
    {
        health_note("import not completed: scan skipped for a waiting scan"
                    " file, %s", db_file_exists(TAGCACHE_FILE_TEMP) ?
                    "its commit put off again" : "committed at the second try");
        scanned = false;
    }
    /* a sync can change the Sort fields alone, which no commit has taken */
    if (scanned)
        resort_if_stale();
#ifdef HAVE_TC_RAMCACHE
    reload_after_commit();
    /* without enough memory for it, the database still works from disk */
    if (!tc_stat.ready)
        tagcache_commit_finalize();
#endif
    commit_first_build = false;
    /* a commit left for room has the import tried again, as a scan cut short;
       so does one without a database, its files dropped for want of memory */
    return scanned && !no_space && db_file_exists(TAGCACHE_FILE_MASTER);
}

#ifdef TAGCACHE_FINGERPRINT
/* Why the check just done may not stand for the files as they are, NULL if
   it can: it went through, nothing stopped it, and nothing is left for the
   next one */
static const char *check_incomplete(bool passes)
{
    if (!passes)
        return "the database not in memory, or a pass failed";
    if (check_event_queue())
        return "stopped by USB or a switch off";
    if (!outside_images_valid || scan_cut_short || scan_failed)
        return "its walk cut short";
    if (check_failures)
        return "a file or folder failed";
#ifdef TAGCACHE_READ_WATCH
    if (unreadable_too_big)
        return "an unreadable song too big to remember";
    if (unreadable_over_total)
        return "unreadable songs over the limit in all";
    if (check_unreadable > UNREADABLE_MAX)
        return "more unreadable songs than are remembered";
#endif
    if (walk_too_deep || walk_loops)
        return "folders passed over";
    if (!synced_pass_done)
        return "Finder's folder not looked at";
    if (outside_unwalked)
        return "songs in folders the walk doesn't go through";
    if (db_file_exists(TAGCACHE_FILE_TEMP) || tc_stat.commit_delayed
        || commit_no_memory || update_left_out || no_space)
        return "a commit put off";
    if (restore_pending)
        return "a restore of the statistics pending";
    if (!tc_stat.ready || !tc_stat.ramcache || !ram_paths_all())
        return "the database not in memory";
    if (order_stale())
        return "the order to sort again";
    return NULL;
}
#endif

/* The songs outside Finder's folder: those gone first, so that a file moved
   or renamed has its counts and rating back when the scan adds it again,
   then the new ones; and Finder's songs gone, iTunesDB as synced */
static void check_outside(void)
{
    cpu_boost(true);
    check_skips_synced = scan_outside = true;
    outside_images = 0;
    outside_images_valid = false;
#ifdef TAGCACHE_FINGERPRINT
    outside_unwalked = 0;
    synced_pass_done = false;
#endif
    check_failures = 0;
#ifdef TAGCACHE_READ_WATCH
    check_unreadable = unreadable_kept = 0;
    unreadable_too_big = unreadable_over_total = 0;
    unreadable_bytes = 0;
#endif
    /* new files one waits with, from before: their entries are looked for
       too, in memory */
    commit_waiting();
    /* and after a load USB stopped */
    reload_after_commit();
    bool passes = false;
#ifdef HAVE_TC_RAMCACHE
    /* not from the disk, for seconds, as without the memory */
    if (tc_stat.ramcache)
#endif
    {
        const bool refs = check_deleted_file_refs(true);
        const bool updated = update_and_reload();
        check_synced_files();
        passes = refs && updated;
    }
    check_skips_synced = scan_outside = false;
#ifdef TAGCACHE_READ_WATCH
    if (check_unreadable)
        health_note("library check: %u files unreadable, left out: %s",
                    check_unreadable, unreadable_first);
#endif
#ifdef TAGCACHE_FINGERPRINT
    fp_check_end(check_incomplete(passes));
#else
    (void)passes;
#endif
    cpu_boost(false);
}

#ifdef TAGCACHE_FINGERPRINT
/* After an import that went through, on its screen: the check run on as
   tagcache_check_sync() would run it, its phase set and its files summed
   first; false where it wouldn't, or its fingerprint can't be saved, the
   check then left to the next boot or USB */
static bool fp_chain_due(void)
{
    if (check_event_queue() || itunesdb_changed() || restore_pending
        || !global_settings.tagcache_ram || global_settings.tagcache_autoupdate
        || (audio_status() & AUDIO_STATUS_PLAY))
        return false;
    import_done = import_total = 0;
    outside_known = 0;
    set_import_phase(TAGCACHE_IMPORT_CHECKING);
#ifdef HAVE_DIRCACHE
    dircache_wait();
#endif
    struct fp_record now;
    if (!fp_files_now("library check after the import", &now))
        return false;
    health_note("library check after the import, %lu files",
                (unsigned long)now.files);
    return true;
}
#endif

/* How many different values a tag has, as artists or albums */
int tagcache_get_tag_count(int tag)
{
    struct tagcache_header header;
    const int fd = open_tag_fd(&header, tag, false);
    if (fd < 0)
        return -1;
    close(fd);
    return header.entry_count;
}

int tagcache_get_song_count(void)
{
    return song_count;
}

bool tagcache_take_no_space(void)
{
    const bool was = no_space;
    no_space = false;
    return was;
}

int tagcache_get_import(int *done, int *total)
{
    int phase = import_phase;
    *done = import_done;
    *total = import_total;
    if (phase == TAGCACHE_IMPORT_SAVING)
    {
        *done = tc_stat.commit_step;
        *total = tagcache_get_max_commit_step();
    }
    return phase;
}

/* The artwork was renamed by a menu and the covers' index isn't made for it
   yet: owed from tagcache_covers_changed() until the pass has run, which
   USB, come between, must not hand the disk over without. Claimed from
   before the rename. */
static volatile bool covers_pass_owed, covers_claimed;

/* as a boot does for what an older firmware didn't note; on the thread */
static void covers_pass(void)
{
    cpu_boost(true);
    set_import_phase(TAGCACHE_IMPORT_READING);
    itunesdb_import_tracks(false, &import_done, &import_total);
#ifdef HAVE_TC_RAMCACHE
    ram_kinds_refresh();
#endif
#ifdef ITUNESDB_HAVE_ART
    if (itunesdb_slides_todo())
    {
        import_done = import_total = 0;
        set_import_phase(TAGCACHE_IMPORT_SLIDES);
        itunesdb_make_slides(&import_done, &import_total, check_event_queue);
    }
#endif
    covers_pass_owed = covers_claimed = false;
    set_import_phase(TAGCACHE_IMPORT_NONE);
    cpu_boost(false);
}

/* The computer's artwork is set aside or put back by a menu, not under
   music. No import runs and none can start: asked before the question. */
bool tagcache_covers_can_change(void)
{
    return tc_stat.initialized && import_phase == TAGCACHE_IMPORT_NONE;
}

/* The import is taken before the folder is renamed, so that none other
   starts between: false if one runs. Followed by tagcache_covers_changed(). */
bool tagcache_covers_changing(void)
{
    if (!tagcache_covers_can_change())
        return false;
    covers_claimed = true;
    set_import_phase(TAGCACHE_IMPORT_READING);
    return true;
}

/* changed: the covers' index is made for what is there, on the update's
   screen; else the import taken is let go */
void tagcache_covers_changed(bool changed)
{
    if (!changed)
    {
        covers_claimed = false;
        set_import_phase(TAGCACHE_IMPORT_NONE);
        return;
    }
    /* the marks first, as before any import; then owed, with no yield
       before the post. USB's event, come meanwhile, waits for this while
       the claim is held, and its wait for the disconnection drops the post */
    itunesdb_flush_flags();
    covers_pass_owed = true;
    queue_post(&tagcache_queue, Q_COVERS_CHANGED, 0);
}

/* What a boot does after a sync, for one over Rockbox's own USB mode, which
   doesn't reboot: true when there is an import, which tagcache_get_import()
   then follows. Without a sync, the songs outside Finder's folder are looked
   for, as copied there by hand: FLAC, which Finder doesn't take. Called once
   the computer has let go of the disk. */
/* Q_SYNCED or Q_CHECK_OUTSIDE posted by tagcache_check_sync() and not taken
   yet: USB's wait for the disconnection drops it, and the phase it set
   would stay, no check nor import of a sync running again until a reboot.
   The fingerprint's walk before the post yields, so USB can come between. */
static volatile bool check_owed;

#ifdef HAVE_RW_NO_ITUNES
/* No Finder sync makes the first library on this iPod: without a database
   yet, the songs copied onto the disk are taken in as after a sync, under
   Updating Library with their covers, rather than left to Initialize Now;
   at boot and after USB alike. Tried twice a boot at most: once, and again
   after a USB session cut it short. One that can't end (no room, a commit
   put off for memory or held by database_commit.ignore) doesn't scan the
   whole disk again at each USB; Initialize Now still can */
#define FIRST_BUILD_TRIES 2
static int first_build_tries;

static bool first_build_due(void)
{
    return first_build_tries < FIRST_BUILD_TRIES
           && !db_file_exists(TAGCACHE_FILE_MASTER)
           && !db_file_exists(TAGCACHE_FILE_NOCOMMIT)
           && !(audio_status() & AUDIO_STATUS_PLAY);
}
#endif

bool tagcache_check_sync(void)
{
    if (!tc_stat.initialized || import_phase != TAGCACHE_IMPORT_NONE)
        return false;
#ifdef HAVE_RW_NO_ITUNES
    if (first_build_due())
    {
        first_build_tries++;
        no_space = false;
        check_owed = true;
        set_import_phase(TAGCACHE_IMPORT_READING);
        queue_post(&tagcache_queue, Q_SYNCED, 0);
        return true;
    }
#endif
    /* a build restoring statistics goes on, also without iTunesDB */
    if (itunesdb_changed()
        || (restore_pending && !(audio_status() & AUDIO_STATUS_PLAY)))
    {
        no_space = false;
        check_owed = true;
        set_import_phase(TAGCACHE_IMPORT_READING);
        queue_post(&tagcache_queue, Q_SYNCED, 0);
        return true;
    }
    if (!tc_stat.ready
#ifdef HAVE_TC_RAMCACHE
        /* from the disk, every name was read and every file looked up, for
           seconds at every connection; in memory, it's loaded first if a
           connection stopped its load */
        || !global_settings.tagcache_ram
#endif
        /* its own pass in the background finds them: the screen waited for
           a scan of the whole disk */
        || global_settings.tagcache_autoupdate
        /* after a plugin, music started meanwhile: a commit would take its
           buffer and stop it. The songs come with the next connection. */
        || (audio_status() & AUDIO_STATUS_PLAY))
        return false;
#ifdef TAGCACHE_FINGERPRINT
    /* Nothing it reads changed since the last check that went through: none
       runs, and no screen comes. Its images' sum is that check's, for the
       covers made after it (itunesdb_covers_images_changed()); and what
       follows a check, on Updating Library's screen should a cache of its
       own be stale, follows as after one (show_library_update()) */
    if (fp_check_skip())
    {
        outside_images = fp_saved.images;
        outside_images_valid = true;
        return true;
    }
#endif
    import_done = import_total = 0;
    outside_known = 0; /* until the pass over those gone says */
    no_space = false;
    check_owed = true;
    set_import_phase(TAGCACHE_IMPORT_CHECKING);
    queue_post(&tagcache_queue, Q_CHECK_OUTSIDE, 0);
    return true;
}


#ifdef TAGCACHE_SORT_FIELDS
/* Q_RESORT posted and not taken yet: USB's wait for the disconnection drops
   it, and the phase it set would stay */
static volatile bool resort_owed;

/* The menu language has other alphabets first than the database was sorted
   with, and it can be sorted again now: not with another import. Else the
   next boot or Updating Library sorts it. */
bool tagcache_language_resort_due(void)
{
    return tc_stat.initialized && tc_stat.ready
           && import_phase == TAGCACHE_IMPORT_NONE
           && language_first() != sortkey_get_first();
}

/* and begun, on Updating Library's screen, which tagcache_get_import() then
   follows as after a sync: not under music, whose buffer the commit would
   take */
bool tagcache_resort_for_language(void)
{
    if (!tagcache_language_resort_due() || (audio_status() & AUDIO_STATUS_PLAY))
        return false;
    import_done = import_total = 0;
    no_space = false;
    resort_owed = true;
    set_import_phase(TAGCACHE_IMPORT_SAVING);
    queue_post(&tagcache_queue, Q_RESORT, 0);
    return true;
}
#endif /* TAGCACHE_SORT_FIELDS */

static void count_songs(void)
{
    int count = 0;
#ifdef HAVE_TC_RAMCACHE
    if (tc_stat.ramcache)
    {
        tcrc_buffer_lock();
        /* music alone, as Music's lists: every kind reads 0 without the
           kinds in memory, and the lists then have every track too */
        for (int i = 0; i < current_tcmh.tch.entry_count; i++)
            if (!(tcramcache.hdr->indices[i].flag & FLAG_DELETED)
                && ram_kind(i) == 0)
                count++;
        tcrc_buffer_unlock();
        song_count = count;
        return;
    }
#endif
    /* from the disk until the database is in memory, through a buffer
       free between scans and commits */
    struct master_header hdr;
    struct index_entry *entries = (struct index_entry *)tagr_buf;
    const int per = sizeof(tagr_buf) / sizeof(struct index_entry);
    int fd = open_master_fd(&hdr, false);
    if (fd < 0)
        return;
    int left = hdr.tch.entry_count;
    while (left > 0)
    {
        int n = MIN(left, per);
        if (read_index_entries(fd, entries, n) != (ssize_t)(n * sizeof(struct index_entry)))
            break;
        for (int i = 0; i < n; i++)
            if (!(entries[i].flag & FLAG_DELETED))
                count++;
        left -= n;
        /* the UI goes between them: all of 13000 songs kept it waiting
           200 ms, as a read below its priority waits on the disk */
        yield();
    }
    close(fd);
    if (left == 0)
        song_count = count;
}

#ifdef HAVE_TC_RAMCACHE
/* The files' references from the dircache, at boot, or with an update their
   check. The references are wanted only for files whose paths didn't fit in
   memory, which finds them otherwise: 13000 took 84 s on the iPod, in the
   background at every boot. */
static void check_file_refs(bool auto_update)
{
    if (!auto_update && ram_paths_all())
        return;
    check_deleted_file_refs(auto_update);
}
#endif

/* the names file left in its place by a cut after the master's rename */
static bool names_left(const char *names)
{
    struct tagcache_header h;
    if (db_file_exists(TAGCACHE_FILE_OLD_NAMES))
        return false;
    const int fd = open_db_fd(names, O_RDONLY);
    if (fd < 0)
        return false;
    const bool left = read(fd, &h, sizeof(h)) == sizeof(h)
                      && h.magic != TAGCACHE_MAGIC;
    close(fd);
    return left;
}

/* Boot: set aside a database of another format, its mark, master and names
   in that order. A cut before the master's rename starts again; one after it
   finishes here. */
static bool restore_set_aside(void)
{
    char names[32];
    struct master_header mh;
    snprintf(names, sizeof(names), TAGCACHE_FILE_INDEX, tag_filename);
    int fd = open_db_fd(TAGCACHE_FILE_MASTER, O_RDONLY);
    const bool found = fd >= 0 && old_master(fd, &mh);
    if (fd >= 0)
        close(fd);
    if (found)
    {
        /* while the master is here, none of them is this one's */
        remove_db_file(TAGCACHE_FILE_OLD_MASTER);
        remove_db_file(TAGCACHE_FILE_OLD_NAMES);
        struct restore_mark mark = {
            RESTORE_MAGIC, 0, 0, mh.serial, mh.commitid
        };
        itunesdb_imported_stamp(&mark.db_size, &mark.db_mtime);
        fd = open_db_fd(TAGCACHE_FILE_OLD_MARK, O_WRONLY | O_CREAT | O_TRUNC);
        if (fd < 0)
            return false;
        const bool written = write(fd, &mark, sizeof(mark)) == sizeof(mark);
        if (close(fd) < 0 || !written
            || rename_db_file(TAGCACHE_FILE_MASTER, TAGCACHE_FILE_OLD_MASTER) < 0)
            return false;
        restore_pending = true;
        restore_from = mark;
    }
    else if (!restore_pending || !names_left(names))
        return false;
    itunesdb_state_aside();
    /* without them nothing is restored, but the build goes on */
    rename_db_file(names, TAGCACHE_FILE_OLD_NAMES);
    /* an old-format journal can't be read: drop it */
    commit_undo(NULL);
    remove_scan_files();
    remove_files();
    return true;
}

static void restore_forget(void)
{
    if (!restore_pending)
        return;
    remove_db_file(TAGCACHE_FILE_OLD_MASTER);
    remove_db_file(TAGCACHE_FILE_OLD_NAMES);
    remove_db_file(TAGCACHE_FILE_OLD_MARK);
    remove(ITUNESDB_OLD_STATE);
    restore_pending = false;
}

static void tagcache_thread(void)
{
    struct queue_event ev;
    bool check_done = false;
    cpu_boost(true);
    commit_recover();
#ifdef TAGCACHE_SORT_FIELDS
    order_first_load();
#endif
    /* If the previous cache build/update was interrupted, commit
     * the changes first in foreground. After a sync the import does,
     * behind its progress screen. One of no new entries, as a sort cut
     * short leaves, has nothing to ask about. */
    bool scan_waits = false; /* still, declined or its commit failed */
    const long waiting = sync_found ? -1 : temp_entries();
    if (waiting == 0)
        remove_scan_files();
    else if (waiting > 0)
    {
        bool now = true;
#if !(defined(__APPLE__) && (CONFIG_PLATFORM & PLATFORM_SDL))
        static const char *lines[] = {ID2P(LANG_TAGCACHE_BUSY),
                                      ID2P(LANG_TAGCACHE_UPDATE)};
        static const struct text_message message = {lines, 2};

        now = gui_syncyesno_run_w_tmo(HZ * 5, YESNO_YES, str(LANG_TAGCACHE),
                                      &message, NULL, NULL) == YESNO_YES;
#endif
        if (now)
        {
            allocate_tempbuf();
            commit();
            free_tempbuf();
        }
        scan_waits = db_file_exists(TAGCACHE_FILE_TEMP);
    }

#ifdef HAVE_TC_RAMCACHE
#ifdef HAVE_EEPROM_SETTINGS
    if (firmware_settings.initialized && firmware_settings.disk_clean
        && global_settings.tagcache_ram)
    {
        check_done = tagcache_dumpload();
    }

    remove_db_file(TAGCACHE_STATEFILE);
#endif /* HAVE_EEPROM_SETTINGS */

    /* Allocate space for the tagcache if found on disk. */
    if (global_settings.tagcache_ram && !tc_stat.ramcache)
        allocate_tagcache();
#endif /* HAVE_TC_RAMCACHE */

    cpu_boost(false);
    library_boot_free();
    tc_stat.initialized = true;

    if (sync_found)
    {
        /* what playback needs first: it is quick, and the old covers point
           into ithmb files that Finder has rewritten */
        cpu_boost(true);
        import_total = itunesdb_import_tracks(true, &import_done,
                                              &import_total);
        cpu_boost(false);
        import_done = 0;
        set_import_phase(TAGCACHE_IMPORT_SCANNING);
        queue_post(&tagcache_queue, Q_IMPORT_ITUNES, 0);
    }
    else if (!itunesdb_load_tracks())
    {
        /* what an older firmware didn't note, once: tagcache_init() has put up
           the import's screen for it */
        set_import_phase(TAGCACHE_IMPORT_READING);
        itunesdb_import_tracks(false, &import_done, &import_total);
#ifndef ITUNESDB_HAVE_ART
        set_import_phase(TAGCACHE_IMPORT_NONE);
#endif
    }
    /* and Finder's playlists, of a list an older firmware wrote, which lacks
       what the lists go by now, as the smart ones' marks: made again from the
       iTunesDB the last import took in, under the screen tagcache_init() put
       up for them or for a step before or after, which it goes back to. Until
       a list of this version is written, at each boot without a sync, but
       not over an iTunesDB whose playlists couldn't be read. Not while a
       scan's file waits, which the boot asks about first: at a boot without
       one */
    bool playlists_made = false;
    if (!sync_found && waiting <= 0 && itunesdb_playlists_due())
    {
        const int phase = import_phase;
        import_done = import_total = 0;
        set_import_phase(TAGCACHE_IMPORT_PLAYLISTS);
        itunesdb_import_playlists(&import_done, &import_total);
        set_import_phase(phase);
        playlists_made = true;
    }

    /* Sorted by older rules, before Sort fields an import took in, as after
       an update, or for another menu language's first alphabets: sorted
       again once, before the menu. After a sync, the import's commit does;
       and not with the scan's file still waiting, which the sort would
       commit too, behind the menu: there was no screen for it. */
#ifdef HAVE_TC_RAMCACHE
    bool refs_due = false; /* the check of the files after the load, below */
#endif
    if (!sync_found && !scan_waits && resort_if_stale())
    {
#ifdef HAVE_TC_RAMCACHE
        /* In memory before the screen goes, as after a sync: the boot's menu
           didn't wait for it, and what Updating Library makes then goes
           through all of it, as Cover Flow's albums. The check of the files
           is left to the pass behind the menu, as after the boot's own load:
           without every path in memory, it took more than a minute. */
        const int phase = import_phase;
        set_import_phase(TAGCACHE_IMPORT_LOADING);
        reload_after_commit();
        refs_due = tc_stat.ramcache;
        set_import_phase(phase);
#endif
    }
    /* the screen tagcache_init() put up for it */
    if (import_phase == TAGCACHE_IMPORT_SAVING)
        set_import_phase(TAGCACHE_IMPORT_NONE);
    /* Quick Scroll's letters, unless a commit just noted them */
    if (initials_commit < 0)
        initials_load();

    /* The header check, on the background but at once: the song count and
       an import after a sync wait for it. Also after a commit of the boot's
       that set ready and then failed: playback's first track waits for
       readyvalid (tagtree_buffer_event()), which only a commit that
       succeeds sets, and the audio thread waited for the rest of the boot */
    if (!tc_stat.ready || !tc_stat.readyvalid)
        tagcache_commit_finalize();
#ifdef HAVE_TC_RAMCACHE
    /* After Finder's playlists alone, in memory before the screen goes, as
       after the sort: the boot's menu didn't wait for it under that screen,
       and Updating Library's smart playlists and lists of songs go by it.
       The check of the files is left to the pass behind the menu. */
    if (playlists_made && global_settings.tagcache_ram && !tc_stat.ramcache
        && tc_stat.ready)
    {
        const int phase = import_phase;
        /* shown as the playlists' step, the same words: as LOADING,
           Updating Library would make Cover Flow's albums and the songs
           again */
        set_import_phase(TAGCACHE_IMPORT_PLAYLISTS);
        load_ramcache();
        refs_due = tc_stat.ramcache;
        set_import_phase(phase);
    }
#else
    (void)playlists_made;
#endif
    /* the screen tagcache_init() put up for them */
    if (import_phase == TAGCACHE_IMPORT_PLAYLISTS)
        set_import_phase(TAGCACHE_IMPORT_NONE);

#ifdef ITUNESDB_HAVE_ART
    /* Cover Flow's slides that an import without a sync left to make, or
       one cut short: before the menu, as after a sync */
    if (!sync_found)
    {
        if (itunesdb_slides_todo())
        {
            import_done = import_total = 0;
            set_import_phase(TAGCACHE_IMPORT_SLIDES);
            itunesdb_make_slides(&import_done, &import_total,
                                 check_event_queue);
        }
        /* also when the import found none to make after all */
        set_import_phase(TAGCACHE_IMPORT_NONE);
    }
#endif
#ifdef HAVE_TC_RAMCACHE
    thread_started = true;
#endif

    while (1)
    {
        run_command_queue(false);
        /* counted as soon as the database is there, from the disk before it
           is in memory: at boot that took loading it and checking every
           file against the dircache first, seconds of "Calculating" */
        if (song_count < 0 && tc_stat.ready && tc_stat.commit_step == 0)
            count_songs();

        queue_wait_w_tmo(&tagcache_queue, &ev, HZ);
        memory_note_due = ev.id == Q_SYNCED || ev.id == Q_IMPORT_ITUNES
                          || (ev.id == Q_CHECK_OUTSIDE && usb_since_check
                              && !outside_noted);
        if (ev.id == Q_CHECK_OUTSIDE)
            usb_since_check = false;
        if (ev.id == Q_SYNCED || ev.id == Q_CHECK_OUTSIDE)
            check_owed = false;
        update_left_out = false;

        switch (ev.id)
        {
            case Q_IMPORT_CHANGELOG:
                tagcache_import_changelog();
                break;

            case Q_REBUILD:
                /* and a commit whose swap waits to be tried again */
                commit_undo(NULL);
                remove_files();
                remove_scan_files();
                tagcache_build();
                break;

            case Q_UPDATE:
                tagcache_build();
#ifdef HAVE_TC_RAMCACHE
                load_ramcache();
#endif
                check_deleted_file_refs(true);
                break ;

            case Q_SYNCED:
                /* as at boot after a sync */
                cpu_boost(true);
                import_total = itunesdb_import_tracks(true, &import_done,
                                              &import_total);
#ifdef HAVE_TC_RAMCACHE
                ram_kinds_refresh();
#endif
                cpu_boost(false);
                import_done = 0;
                set_import_phase(TAGCACHE_IMPORT_SCANNING);
                /* fallthrough */
            case Q_IMPORT_ITUNES:
                /* Finder has synced: the new files first, then what
                   iTunesDB says about them. Cut short, as by USB, all of
                   it is tried again: iTunesDB still differs from its stamp,
                   so after USB or at the next boot; the pass made again
                   over the same iTunesDB (itunesdb_pass_due()), at the next
                   boot alone */
                cpu_boost(true);
                if (!update_and_reload())
                {
                    set_import_phase(TAGCACHE_IMPORT_NONE);
                    cpu_boost(false);
                    break;
                }
                check_skips_synced = true;
                check_deleted_file_refs(true);
                check_skips_synced = false;
                import_done = import_total = 0;
                set_import_phase(TAGCACHE_IMPORT_COUNTS);
                bool imported = false;
                /* the import is tried again on the next boot otherwise */
                if (!db_file_exists(TAGCACHE_FILE_TEMP))
                {
                    imported = true;
                    itunesdb_import();
                    /* and those of Finder's songs iTunesDB still lists */
                    check_synced_files();
                    /* a place the pass took from the Mac, for the lists */
                    states_generation++;
                    /* itunesdb.dat now matches, or there's no iTunesDB:
                       the statistics are all back; but not those of songs
                       left out for want of memory, which a restore keeps
                       for an import that adds them before the next boot:
                       tagcache_init() forgets it then */
                    if (!itunesdb_changed() && !update_left_out)
                        restore_forget();
                    /* the live smart playlists, by the counts just in */
                    smart_update_after_import();
                }
                else
                    health_note("import not completed: scan file waiting %s",
                                tc_stat.commit_delayed ?
                                "for its commit, put off for memory or cancelled"
                                : "though its commit was not put off");
#ifdef ITUNESDB_HAVE_ART
                /* the slides of the new covers, ready for Cover Flow */
                import_done = import_total = 0;
                set_import_phase(TAGCACHE_IMPORT_COVERS);
                itunesdb_make_slides(&import_done, &import_total,
                                     check_event_queue);
#endif
#ifdef TAGCACHE_FINGERPRINT
                /* and the check of the songs outside Finder's folder, on
                   this screen, as the next boot or USB would run it: its
                   fingerprint saved, they find nothing changed */
                if (imported && fp_chain_due())
                    check_outside();
#else
                (void)imported;
#endif
                set_import_phase(TAGCACHE_IMPORT_NONE);
                cpu_boost(false);
                break ;

            case Q_COVERS_CHANGED:
                /* unless USB, come first, has had it made */
                if (covers_pass_owed)
                    covers_pass();
                break ;

            case Q_CHECK_OUTSIDE:
                check_outside();
                set_import_phase(TAGCACHE_IMPORT_NONE);
                break ;

#ifdef TAGCACHE_SORT_FIELDS
            case Q_RESORT:
                /* for the menu language, as after a sync: in memory again
                   before the screen goes, for the caches made then. Not
                   when USB has taken it back meanwhile (resort_owed cleared
                   after the wait): the post-USB check sorts then, under its
                   screen */
                if (!resort_owed)
                    break;
                resort_owed = false;
                cpu_boost(true);
                if (resort_if_stale())
                {
                    set_import_phase(TAGCACHE_IMPORT_LOADING);
#ifdef HAVE_TC_RAMCACHE
                    reload_after_commit();
                    if (!tc_stat.ready)
                        tagcache_commit_finalize();
#endif
                }
                set_import_phase(TAGCACHE_IMPORT_NONE);
                cpu_boost(false);
                break ;
#endif

            case Q_START_SCAN:
                check_done = false;
                /* fallthrough */
            case Q_LOAD_RAM: /* the idle second's pass at once */
            case SYS_TIMEOUT:
#ifdef HAVE_TC_RAMCACHE
                /* lists wait for it, so it loads even after the check: as
                   when a commit unloaded it after that */
                if (check_done && tagcache_ram_pending())
                {
                    load_ramcache();
                    if (global_settings.tagcache_ram == TAGCACHE_RAM_ON)
                        check_file_refs(false);
                    break;
                }
#endif
                if (check_done || !tc_stat.ready)
                    break ;

#ifdef HAVE_TC_RAMCACHE
                /* loaded now, or by the boot's sort, which left this to do
                   after it, in the same order */
                if ((!tc_stat.ramcache || refs_due)
                    && global_settings.tagcache_ram)
                {
                    if (!tc_stat.ramcache)
                        load_ramcache();
                    refs_due = false;
                    if (global_settings.tagcache_ram == TAGCACHE_RAM_ON)
                        check_file_refs(global_settings.tagcache_autoupdate);
                    if (tc_stat.ramcache && global_settings.tagcache_autoupdate)
                        tagcache_build();
                }
                else
#endif /* HAVE_RC_RAMCACHE */
                if (global_settings.tagcache_autoupdate)
                {
                    tagcache_build();

                    /* This will be very slow unless dircache is enabled
                       or target is flash based, but do it anyway for
                       consistency. */
                    check_deleted_file_refs(true);
                }

                logf("tagcache check done");

                check_done = true;
                break ;

            case Q_STOP_SCAN:
                break ;

            case SYS_POWEROFF:
            case SYS_REBOOT:
                break ;

            case SYS_USB_CONNECTED:
                logf("USB: TagCache");
                /* what was played and rated since the last sync, for Finder
                   to take in before the disk is handed over; the computer
                   waits for it, so at full speed. The song playing counts too:
                   playback stops as USB connects, and its play is noted once
                   its fade-out is over, which was after Play Counts was
                   written, so that it came a sync late or not at all */
                cpu_boost(true);
                /* The artwork a menu is renaming, or has: its covers' index
                   first, so that the computer doesn't get the disk with an
                   index of the folder that moved. The menu's thread doesn't
                   read its queue from the claim to the screen, and says
                   within moments whether the folder moved. */
                for (int wait = 0; wait < 5 * HZ && covers_claimed
                     && !covers_pass_owed; wait++)
                    sleep(1);
                if (covers_pass_owed)
                    covers_pass();
                /* the stop notes the play before the status drops; 3 s was
                   short of a disk spinning up for the track the audio thread
                   was opening. Still bounded, for a stop that waited on this
                   thread would hold USB up for good. */
                for (int wait = 0; wait < 10 * HZ
                     && (audio_status() & AUDIO_STATUS_PLAY); wait += HZ / 20)
                    sleep(HZ / 20);
                run_command_queue(true);
                /* the marks made on the iPod, for the import after the sync */
                itunesdb_flush_flags();
                itunesdb_write_playcounts();
                /* and for Last.fm, the song that stopped as well */
                scrobbler_flush();
                cpu_boost(false);
                usb_acknowledge(SYS_USB_CONNECTED_ACK, ev.data);
                usb_wait_for_disconnect(&tagcache_queue);
                usb_since_check = true;
                /* No library, its making put off for want of memory and its
                   files dropped: the songs may be fewer now, and Music asks
                   to make it again, as after a boot (root_menu.c). Here, not
                   in tagcache_check_sync(), which the boot calls too: it'd
                   ask at once again after the boot's own commit. */
                if (!tc_stat.ready && commit_no_memory
                    && !db_file_exists(TAGCACHE_FILE_MASTER))
                {
                    tc_stat.commit_delayed = false;
                    commit_no_memory = false;
                    processed_dir_count = 0;
                }
                /* owed after all, the menu's word come late: its post was
                   dropped by the wait. A sync of that connection is taken
                   in as the menu shows next. */
                if (covers_pass_owed)
                {
                    covers_pass();
                    if (itunesdb_changed())
                        library_update_after_usb();
                }
                /* and a check or an import of a sync, its post dropped too:
                   its phase let go, and the check after USB, owed to the
                   main menu should this session's own work have found the
                   phase still set, runs it */
                if (check_owed)
                {
                    check_owed = false;
                    set_import_phase(TAGCACHE_IMPORT_NONE);
                    library_update_after_usb();
                    health_note("library check: its post dropped by USB,"
                                " owed to the menu");
                }
#ifdef TAGCACHE_SORT_FIELDS
                /* and the sort for the menu language, its post dropped too:
                   its phase let go, the check after USB sorts it, as the
                   menu shows next */
                if (resort_owed)
                {
                    resort_owed = false;
                    set_import_phase(TAGCACHE_IMPORT_NONE);
                    library_update_after_usb();
                }
#endif
                break ;
        }
    }
}

bool tagcache_prepare_shutdown(void)
{
    if (tagcache_get_commit_step() > 0)
        return false;

    tagcache_stop_scan();
    while (read_lock || write_lock)
        sleep(1);

    return true;
}

void tagcache_shutdown(void)
{
    /* Flush the command queue. */
    run_command_queue(true);
    itunesdb_flush_flags();

#if defined(HAVE_EEPROM_SETTINGS) && defined(HAVE_TC_RAMCACHE)
    if (tc_stat.ramcache)
        tagcache_dumpsave();
#endif
}

void tagcache_remove_statefile(void)
{
    remove_db_file(TAGCACHE_STATEFILE);
}

static int get_progress(void)
{
    int total_count = -1;

#ifdef HAVE_DIRCACHE
    struct dircache_info dcinfo;
    dircache_get_info(&dcinfo);
    if (dcinfo.status != DIRCACHE_IDLE &&
        ((!tc_stat.ramcache) || current_tcmh.tch.entry_count == 0))
    {
        total_count = dcinfo.entry_count;
    }
    else
#endif /* HAVE_DIRCACHE */
#ifdef HAVE_TC_RAMCACHE
    {
        if (tcramcache.hdr && tc_stat.ramcache)
            total_count = current_tcmh.tch.entry_count;
    }
#endif /* HAVE_TC_RAMCACHE */

    if (total_count < 0)
        return -1;
    else if (total_count == 0)
        return 0;
    else if (processed_dir_count > total_count)
        return 100;
    else
        return processed_dir_count * 100 / total_count;
}

struct tagcache_stat* tagcache_get_stat(void)
{
    tc_stat.total_entries = current_tcmh.tch.entry_count;
    tc_stat.progress = get_progress();
    tc_stat.processed_entries = processed_dir_count;

    return &tc_stat;
}

void tagcache_start_scan(void)
{
    queue_post(&tagcache_queue, Q_START_SCAN, 0);
}

bool tagcache_update(void)
{
    if (!tc_stat.ready)
        return false;

    queue_post(&tagcache_queue, Q_UPDATE, 0);
    return false;
}

bool tagcache_rebuild(void)
{
    queue_post(&tagcache_queue, Q_REBUILD, 0);
    return false;
}

void tagcache_stop_scan(void)
{
    queue_post(&tagcache_queue, Q_STOP_SCAN, 0);
}

#endif /* !__PCTOOL__ */


void tagcache_init(void)
{
    memset(&tc_stat, 0, sizeof(struct tagcache_stat));
    memset(&current_tcmh, 0, sizeof(struct master_header));
    filenametag_fd = -1;
    write_lock = read_lock = 0;

#ifndef __PCTOOL__
    strmemccpy(tc_stat.db_path, global_settings.tagcache_db_path,
               sizeof(tc_stat.db_path));
    /* known before the thread starts, for the progress screen */
    /* or as after one, for the pass that sets every song's dates */
    sync_found = itunesdb_changed() || itunesdb_pass_due();
    restore_read_mark();
    if (restore_set_aside())
        sync_found = true;
    else if (restore_pending)
    {
        struct master_header master;
        const int fd = open_master_fd(&master, false);
        if (fd >= 0)
            close(fd);
        /* only with this format's master is itunesdb.dat the import's: the
           build goes on until then, also without iTunesDB */
        if (fd >= 0 && !sync_found && itunesdb_exists())
            restore_forget();
        else
        {
            /* the old firmware's, left by a cut in the set-aside */
            if (fd < 0)
                itunesdb_state_aside();
            sync_found = true;
        }
    }
    /* a database that can't be read, or none, is made again from iTunesDB
       as after a sync; but for one in a commit that was cut short, which the
       thread is yet to put right */
    if (!sync_found && itunesdb_exists()
        && !db_file_exists(TAGCACHE_FILE_JOURNAL))
    {
        struct master_header master;
        int fd = open_master_fd(&master, false);
        if (fd >= 0)
            close(fd);
        else
        {
            remove_files();
            sync_found = true;
        }
    }
    if (sync_found || !itunesdb_gains_ready() || !itunesdb_sort_ready()
        || !itunesdb_flags_ready() || !itunesdb_notes_ready()
#ifdef ITUNESDB_HAVE_ART
        || !itunesdb_large_art_ready() || itunesdb_art_orphaned()
#endif
        )
        set_import_phase(TAGCACHE_IMPORT_READING);
#ifdef ITUNESDB_HAVE_ART
    else if (itunesdb_slides_todo())
        set_import_phase(TAGCACHE_IMPORT_SLIDES);
#endif
    /* the database to sort again, under the screen, but for a scan's file
       waiting, which the boot asks about first and whose commit sorts it */
    else if (temp_entries() <= 0 && order_stale())
        set_import_phase(TAGCACHE_IMPORT_SAVING);
    /* Finder's playlists made again, of a list an older firmware wrote; but
       for a scan's file waiting, as above */
    else if (temp_entries() <= 0 && itunesdb_playlists_due())
        set_import_phase(TAGCACHE_IMPORT_PLAYLISTS);
    /* before the thread's first scan */
    scan_guard_boot();
#ifdef TAGCACHE_FINGERPRINT
    /* the library check's, read now, not as each check is decided */
    fp_load();
#endif
    mutex_init(&command_queue_mutex);
    queue_init(&tagcache_queue, true);
    create_thread(tagcache_thread, tagcache_stack,
                  sizeof(tagcache_stack), 0, tagcache_thread_name
                  IF_PRIO(, PRIORITY_BACKGROUND)
                  IF_COP(, CPU));
#else
    /* use default DB path */
    strcpy(tc_stat.db_path, ROCKBOX_DIR);
    tc_stat.initialized = true;
    allocate_tempbuf();
    commit();
    free_tempbuf();
    tc_stat.ready = check_all_headers();
#endif
}

#ifdef __PCTOOL__
void tagcache_reverse_scan(void)
{
    logf("Checking for deleted files");
    check_deleted_file_refs(true);
}
#endif

bool tagcache_search_would_wait(void)
{
    return read_lock > 0 || tc_stat.commit_step > 0;
}

bool tagcache_is_initialized(void)
{
    return tc_stat.initialized;
}
bool tagcache_is_fully_initialized(void)
{
    return tc_stat.readyvalid;
}
bool tagcache_is_usable(void)
{
    return tc_stat.initialized && tc_stat.ready;
}
#ifdef HAVE_TC_RAMCACHE
bool tagcache_is_in_ram(void)
{
    return tc_stat.ramcache;
}

/* to be in memory in a moment: room made for it at the start, and its loading
   left only for the database's thread to be idle a second, as after Updating
   Library. Not during an import, which holds it back for its whole length.
   Before that start, which finds whether there's one to load, as good as. */
bool tagcache_ram_pending(void)
{
    if (!thread_started) /* but for an import, which loads it itself */
        return global_settings.tagcache_ram
               && import_phase == TAGCACHE_IMPORT_NONE;
    return global_settings.tagcache_ram && tcramcache.hdr && !tc_stat.ramcache
           && tc_stat.ready && import_phase == TAGCACHE_IMPORT_NONE;
}

#ifndef __PCTOOL__
/* loaded now rather than once its thread has been idle a second, as the
   boot logo waits for it; once loaded, or its first look done, nothing */
void tagcache_ram_load_now(void)
{
    queue_post(&tagcache_queue, Q_LOAD_RAM, 0);
}
#endif
#endif
int tagcache_get_commit_step(void)
{
    return tc_stat.commit_step;
}
int tagcache_get_commitid(void)
{
    return current_tcmh.commitid;
}

#ifdef HAVE_TC_RAMCACHE
bool tagcache_for_each_track(void (*f)(int idx_id, const int32_t *tag_seek,
                                       void *data),
                             void *data)
{
    if (!tc_stat.ramcache)
        return false;
    tcrc_buffer_lock(); /* the entries are movable */
    for (int i = 0; i < current_tcmh.tch.entry_count; i++)
    {
        const struct index_entry *idx = &tcramcache.hdr->indices[i];
        if (!(idx->flag & FLAG_DELETED))
            f(i, idx->tag_seek, data);
    }
    tcrc_buffer_unlock();
    return true;
}

/* The same, the other threads let run every 2048 entries: on an iPod of
   13,000 songs, 18,000 entries, two such passes and the albums' artists held
   the CPU 95 ms (music_search.c). Commits held off for it (tagcache_hold()),
   which would take the memory it reads; the memory held still. f still
   mustn't yield, and what it writes no other thread may read until the
   pass is over. */
bool tagcache_for_each_track_yielding(void (*f)(int idx_id,
                                                const int32_t *tag_seek,
                                                void *data),
                                      void *data)
{
    if (!tc_stat.ramcache || !tagcache_hold())
        return false;
    bool whole = true;
    tcrc_buffer_lock();
    for (int i = 0; i < current_tcmh.tch.entry_count; i++)
    {
        if ((i & 2047) == 2047)
        {
            yield();
            /* let go meanwhile, as by a reload of the cache or a rebuild,
               which the hold doesn't keep off: the pass isn't whole */
            if (!tc_stat.ramcache)
            {
                whole = false;
                break;
            }
        }
        const struct index_entry *idx = &tcramcache.hdr->indices[i];
        if (!(idx->flag & FLAG_DELETED))
            f(i, idx->tag_seek, data);
    }
    tcrc_buffer_unlock();
    tagcache_release();
    return whole;
}

bool tagcache_tag_string(int tag, int32_t seek, char *buf, size_t size)
{
    /* copied without a yield, as retrieve() reads it: the memory moves
       only as some is taken */
    if (!tc_stat.ramcache || seek < 0 || tag < 0 || tag >= TAG_COUNT
        || TAGCACHE_IS_NUMERIC(tag) || tag == tag_filename)
        return false;
    const struct tagfile_entry *ep =
        (const struct tagfile_entry *)&tcramcache.hdr->tags[tag][seek];
    if (!strcmp(ep->tag_data, UNTAGGED))
        return false;
    strmemccpy(buf, ep->tag_data, size);
    return true;
}
#endif

int tagcache_get_max_commit_step(void)
{
    return (int)(SORTED_TAGS_COUNT)+1;
}
#endif /*!defined(PLUGIN)*/
