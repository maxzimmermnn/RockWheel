/* Differential driver for read_vorbis_tags(): get_metadata_afmt() over files
 * loaded into memfs, as the library update reads them. flac.c and ogg.c are
 * compiled with -Dread_vorbis_tags=wrapped_read_vorbis_tags so each call's
 * return value, end position, path string and I/O counts are printed. Lines
 * starting with "CNT" carry counts (expected to differ); all else must match. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "config.h"
#include "metadata.h"
#include "file.h"
#include "memfs.h"

long read_vorbis_tags(int fd, struct mp3entry *id3, long tag_remaining);
off_t memfs_sim_lseek(int fd, off_t off, int whence);

static unsigned long lseek_calls;
off_t sim_lseek(int fd, off_t off, int whence)
{
    lseek_calls++;
    return memfs_sim_lseek(fd, off, whence);
}

static struct mp3entry id3;
static unsigned long tot_reads, tot_lseeks, vt_reads, vt_lseeks;

static void pstr(const char *label, const char *s, size_t max)
{
    printf("%s=\"", label);
    for (size_t i = 0; i < max && s[i]; i++)
    {
        unsigned char c = s[i];
        if (c >= 32 && c < 127 && c != '"' && c != '\\')
            putchar(c);
        else
            printf("\\x%02x", c);
    }
    printf("\"\n");
}

long wrapped_read_vorbis_tags(int fd, struct mp3entry *e, long rem)
{
    unsigned long r0 = memfs_read_calls, l0 = lseek_calls;
    long ret = read_vorbis_tags(fd, e, rem);
    unsigned long r1 = memfs_read_calls, l1 = lseek_calls;
    off_t pos = memfs_sim_lseek(fd, 0, SEEK_CUR);
    vt_reads += r1 - r0;
    vt_lseeks += l1 - l0;
    printf("VT ret=%ld pos=%lld\n", ret, (long long)pos);
    pstr("VT path", e->path, sizeof(e->path));
    return ret;
}

static void pptr(const char *label, const char *p)
{
    if (!p)
        printf("%s=NULL\n", label);
    else if (p >= (const char *)&id3 && p < (const char *)(&id3 + 1))
    {
        printf("%s@%ld ", label, (long)(p - (const char *)&id3));
        pstr("", p, (const char *)(&id3 + 1) - p);
    }
    else
        pstr(label, p, 4096);
}

static unsigned long fnv(const void *d, size_t n)
{
    const unsigned char *p = d;
    unsigned long h = 1469598103934665603UL;
    while (n--)
        h = (h ^ *p++) * 1099511628211UL;
    return h;
}

static void dump(void)
{
#define S(f) pptr(#f, id3.f)
    S(title); S(artist); S(album); S(genre_string); S(disc_string);
    S(track_string); S(year_string); S(composer); S(comment);
    S(albumartist); S(grouping); S(mb_track_id); S(artist_sort);
    S(albumartist_sort); S(album_sort); S(title_sort); S(composer_sort);
#define N(f) printf(#f "=%lld\n", (long long)(id3.f))
    N(discnum); N(tracknum); N(layer); N(year); N(id3version);
    N(bits_per_sample); N(codectype); N(bitrate); N(frequency); N(id3v2len);
    N(id3v1len); N(first_frame_offset); N(filesize); N(length); N(elapsed);
    N(lead_trim); N(tail_trim); N(samples); N(frame_count); N(bytesperframe);
    N(vbr); N(has_toc); N(needs_upsampling_correction);
    N(track_level); N(album_level); N(track_gain); N(album_gain);
    N(track_peak); N(album_peak);
    N(has_embedded_albumart); N(albumart.type); N(albumart.size);
    N(albumart.pos);
    N(has_embedded_cuesheet); N(embedded_cuesheet.size);
    N(embedded_cuesheet.pos); N(embedded_cuesheet.encoding);
    N(has_embedded_lyrics); N(embedded_lyrics.size); N(embedded_lyrics.pos);
    N(embedded_lyrics.encoding);
    N(embedded_chapters.size); N(embedded_chapters.pos);
    N(embedded_chapters.source);
    N(is_asf_stream); N(path_codectype); N(read_sort_fields); N(compilation);
    printf("cuesheet=%s chapters=%s\n", id3.cuesheet ? "set" : "NULL",
           id3.chapters ? "set" : "NULL");
    printf("toc=%016lx bufs=%016lx\n", fnv(id3.toc, sizeof(id3.toc)),
           fnv(id3.id3v2buf, sizeof(id3.id3v2buf) + sizeof(id3.id3v1buf)));
    pstr("path", id3.path, sizeof(id3.path));
}

/* the bytes the parser can reach: a FLAC's metadata blocks and a little
   after; other files whole (up to 64 MB) */
static unsigned char *load(const char *fn, size_t *len)
{
    FILE *f = fopen(fn, "rb");
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    long want = size < (64L << 20) ? size : (64L << 20);
    const char *ext = strrchr(fn, '.');
    if (ext && !strcasecmp(ext, ".flac"))
    {
        unsigned char h[10];
        long pos = 0;
        if (fread(h, 1, 10, f) == 10 && !memcmp(h, "ID3", 3))
            pos = 10 + ((h[6] & 0x7f) << 21 | (h[7] & 0x7f) << 14
                        | (h[8] & 0x7f) << 7 | (h[9] & 0x7f));
        pos += 4;
        for (int k = 0; k < 1000; k++)
        {
            fseek(f, pos, SEEK_SET);
            if (fread(h, 1, 4, f) != 4)
                break;
            pos += 4 + (h[1] << 16 | h[2] << 8 | h[3]);
            if (h[0] & 0x80)
                break;
        }
        if (pos + 65536 < want)
            want = pos + 65536;
        fseek(f, 0, SEEK_SET);
    }
    unsigned char *d = malloc(want ? want : 1);
    *len = fread(d, 1, want, f);
    fclose(f);
    return d;
}

static void one(const char *fn)
{
    size_t len;
    unsigned char *d = load(fn, &len);
    if (!d)
        return;
    const char *ext = strrchr(fn, '.');
    char path[64];
    snprintf(path, sizeof(path), "/Music/a/track%s", ext ? ext : "");
    memfs_reset();
    memfs_put(path, d, len);
    free(d);
    lseek_calls = 0;
    vt_reads = vt_lseeks = 0;
    printf("FILE %s\n", fn);
    int fd = open(path, O_RDONLY);
    int flags = METADATA_EXCLUDE_ID3_PATH | METADATA_SORT_FIELDS;
    bool ok = get_metadata_afmt(&id3, fd, path, probe_file_format(path),
                                flags);
    printf("ok=%d\n", ok);
    tot_reads = memfs_read_calls;
    tot_lseeks = lseek_calls;
    close(fd);
    dump();
    printf("CNT vt_reads=%lu vt_lseeks=%lu reads=%lu lseeks=%lu %s\n",
           vt_reads, vt_lseeks, tot_reads, tot_lseeks, fn);
}

int main(int argc, char **argv)
{
    if (argc > 1)
        for (int i = 1; i < argc; i++)
            one(argv[i]);
    else
    {
        char line[4096];
        while (fgets(line, sizeof(line), stdin))
        {
            line[strcspn(line, "\n")] = 0;
            if (line[0])
                one(line);
        }
    }
    return 0;
}
