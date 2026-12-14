/* libFuzzer harness: get_metadata_afmt() over a file in memory, as the
 * library update (tagcache.c) and playback read a track's tags, with the
 * ipod6g simulator configuration. FUZZ_EXT fixes the extension; without it
 * the first byte picks one. Also reads every string the parser set, so a
 * pointer outside id3buf shows. Not production code. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "config.h"
#include "metadata.h"
#include "file.h"
#include "memfs.h"

static const char *const exts[] = {
    "flac", "mp3", "m4a", "ogg", "opus", "wv", "mpc", "ape", "wma", "wav",
    "aiff", "mp4", "mp2", "spx", "m4b", "oga", "aif", "asf", "tta", "a52",
};

static struct mp3entry id3;
static volatile size_t sink;

static void touch(const char *s)
{
    if (s)
        sink += strlen(s);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    char path[64];
#ifdef FUZZ_EXT
    snprintf(path, sizeof(path), "/Music/a/track." FUZZ_EXT);
#else
    if (size < 1)
        return 0;
    snprintf(path, sizeof(path), "/Music/a/track.%s",
             exts[data[0] % (sizeof(exts) / sizeof(exts[0]))]);
    data++, size--;
#endif
    memfs_reset();
    memfs_put(path, data, size);
    int flags = METADATA_EXCLUDE_ID3_PATH | METADATA_SORT_FIELDS;
    int fd = open(path, O_RDONLY);
    bool ok = get_metadata_afmt(&id3, fd, path, probe_file_format(path),
                                flags);
    close(fd);
    if (ok)
    {
        touch(id3.title); touch(id3.artist); touch(id3.album);
        touch(id3.genre_string); touch(id3.disc_string);
        touch(id3.track_string); touch(id3.year_string);
        touch(id3.composer); touch(id3.comment); touch(id3.albumartist);
        touch(id3.grouping); touch(id3.artist_sort);
        touch(id3.albumartist_sort); touch(id3.album_sort);
        touch(id3.title_sort); touch(id3.composer_sort);
        touch(id3.mb_track_id);
    }
    return 0;
}
