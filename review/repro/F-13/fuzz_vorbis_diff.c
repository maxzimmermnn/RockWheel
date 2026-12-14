/* Differential libFuzzer target: the old (HEAD) and the new read_vorbis_tags()
 * over the same bytes must agree on return value, file position, every tag
 * field and offset, and (on success) the value left in id3->path.
 * First byte: mode (0 FLAC, 1 Ogg Vorbis, 2 Opus); for FLAC the second byte
 * shortens the declared block length. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "config.h"
#include "metadata.h"
#include "file.h"
#include "memfs.h"

long read_vorbis_tags(int fd, struct mp3entry *id3, long tag_remaining);
long old_read_vorbis_tags(int fd, struct mp3entry *id3, long tag_remaining);

static struct mp3entry a, b;

static void norm(struct mp3entry *e)
{
    char **f[] = { &e->title, &e->artist, &e->album, &e->genre_string,
        &e->disc_string, &e->track_string, &e->year_string, &e->composer,
        &e->comment, &e->albumartist, &e->grouping, &e->mb_track_id,
        &e->artist_sort, &e->albumartist_sort, &e->album_sort,
        &e->title_sort, &e->composer_sort };
    for (size_t i = 0; i < sizeof(f) / sizeof(f[0]); i++)
        if (*f[i])
        {
            if (*f[i] < (char *)e || *f[i] >= (char *)(e + 1))
                abort(); /* outside the struct */
            *f[i] = (char *)(uintptr_t)(*f[i] - (char *)e + 1);
        }
    memset(e->path, 0, sizeof(e->path));
}

static long run(long (*fn)(int, struct mp3entry *, long), struct mp3entry *e,
                int type, long rem, off_t *pos)
{
    memset(e, 0, sizeof(*e));
    e->codectype = type;
    int fd = open("/v", O_RDONLY);
    long r = fn(fd, e, rem);
    *pos = lseek(fd, 0, SEEK_CUR);
    close(fd);
    return r;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    if (size < 2)
        return 0;
    int mode = data[0] % 3;
    int type = mode == 0 ? AFMT_FLAC : mode == 1 ? AFMT_OGG_VORBIS : AFMT_OPUS;
    long rem = 0;
    data++, size--;
    if (mode == 0)
    {
        long cut = data[0];
        data++, size--;
        rem = (long)size - cut;
        if (rem < 0)
            rem = (long)size;
    }
    memfs_reset();
    memfs_put("/v", data, size);
    off_t pa, pb;
    long ra = run(old_read_vorbis_tags, &a, type, rem, &pa);
    long rb = run(read_vorbis_tags, &b, type, rem, &pb);
    if (ra != rb || pa != pb)
    {
        fprintf(stderr, "ret %ld/%ld pos %lld/%lld\n", ra, rb,
                (long long)pa, (long long)pb);
        abort();
    }
    if (ra != 0)
    {
        /* the value as a string; a decoded picture may hold NULs, so
           compare its bytes up to the first NUL either way */
        if (strcmp(a.path, b.path))
        {
            fprintf(stderr, "path differs\n");
            abort();
        }
    }
    norm(&a);
    norm(&b);
    if (memcmp(&a, &b, sizeof(a)))
    {
        fprintf(stderr, "struct differs\n");
        abort();
    }
    return 0;
}
