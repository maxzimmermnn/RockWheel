/* libFuzzer harness: the core image decoders as Cover Flow (pictureflow),
 * the playlists' covers (library_playlists.c) and playback's album art
 * (buffering.c) call them: clip_jpeg_fd() with the embedded picture's type
 * flags (plain, ID3 unsynchronised, Vorbis base64) and read_bmp_fd(), each
 * into a buffer of exactly maxsize bytes on the heap, so a write past the
 * caller's room shows. FUZZ_BMP builds the BMP one. Not production code.
 *
 * Input: byte 0 picks the flags, byte 1 the caller (calls[]), byte 2 unused;
 * the rest is the file, read from offset 0. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "config.h"
#include "lcd.h"
#include "file.h"
#include "metadata.h"
#include "bmp.h"
#include "jpeg_load.h"
#include "memfs.h"

/* the callers' requests on ipod6g: size, format, room. The room always has
   the bitmap and struct jpeg (13 KB) on top, as each caller's has; a room
   below that is clip_jpeg_fd()'s own latent overflow (see SD report), not
   what is fuzzed here. FUZZ_SMALL_ROOMS brings the small rooms back. */
static const struct { int w, h, format, room; } calls[] = {
    /* pictureflow make_song(): ITUNESDB_LARGE_SIDE, 256 KB */
    { 240, 240, FORMAT_RESIZE | FORMAT_KEEP_ASPECT, 0x40000 },
    /* library_playlists.c cover_make(): COVER_BIG, 128 KB reserve at least */
    { 60, 60, FORMAT_RESIZE | FORMAT_DITHER, 128 * 1024 },
    { 60, 60, FORMAT_RESIZE | FORMAT_DITHER, 1024 * 1024 },
    /* buffering.c load_image(): a skin's album art */
    { 200, 200, FORMAT_RESIZE | FORMAT_DITHER | FORMAT_KEEP_ASPECT, 512 * 1024 },
    { 320, 240, FORMAT_RESIZE | FORMAT_KEEP_ASPECT, 0x40000 },
    { 1, 1, FORMAT_RESIZE, 64 * 1024 },
    { 100, 100, FORMAT_RESIZE | FORMAT_DITHER, 0x40000 },
    { 240, 240, FORMAT_RESIZE | FORMAT_KEEP_ASPECT, 160 * 1024 },
};

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    if (size < 3)
        return 0;
    int sel = data[0], call = data[1] & 7;
    int room = calls[call].room;
#ifdef FUZZ_SMALL_ROOMS
    static const int small[] = { 4096, 16384, 32768, 65536 };
    if (data[2] & 0x80)
        room = small[data[2] & 3];
#endif
    data += 3, size -= 3;
    memfs_reset();
    memfs_put("/cover", data, size);
    int fd = open("/cover", O_RDONLY);
    unsigned char *buf = malloc(room);
    struct bitmap bm = { .width = calls[call].w, .height = calls[call].h,
                         .data = buf };
    int format = FORMAT_NATIVE | calls[call].format;
#ifdef FUZZ_BMP
    int rc = read_bmp_fd(fd, &bm, room, format, NULL);
#else
    static const int flags[] = { 0, AA_FLAG_ID3_UNSYNC,
                                 AA_FLAG_VORBIS_BASE64, 0 };
    /* the picture's size as the tag gives it: all of it, or none (0) */
    unsigned long len = (sel & 0x40) ? 0 : size;
    int rc = clip_jpeg_fd(fd, flags[sel & 3] | (sel & 4 ? 0 : AA_TYPE_JPG),
                          len, &bm, room, format, NULL);
#endif
    if (getenv("FUZZ_VERBOSE"))
        fprintf(stderr, "rc %d bitmap %dx%d\n", rc, bm.width, bm.height);
    if (rc > 0)
    {
        /* what the callers then read: width * height pixels */
        volatile unsigned sum = 0;
        size_t n = (size_t)bm.width * bm.height * sizeof(fb_data);
        if (n > (size_t)room || (unsigned char *)bm.data < buf
            || (unsigned char *)bm.data + n > buf + room)
        {
            fprintf(stderr, "decoder said %d, bitmap %dx%d at %+ld, room %d\n",
                    rc, bm.width, bm.height,
                    (long)((unsigned char *)bm.data - buf), room);
            abort();
        }
        for (size_t i = 0; i < n; i += 64)
            sum += ((unsigned char *)bm.data)[i];
    }
    close(fd);
    free(buf);
    return 0;
}
