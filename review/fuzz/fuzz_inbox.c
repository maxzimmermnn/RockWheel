/* libFuzzer harness: covers_inbox.dat (RWCI) as itunesdb.c's inbox_load()
   and inbox_take() check and use it, with apps/covers_table.c's own
   validators. Review only, not production code.
   Byte 0 of the input: bit 0 fixes the header's constant fields, file size
   and CRC (the count is kept), bit 1 fixes each block's CRC and picture
   field, so the fuzzer gets past the sums. The rest is the file. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "config.h"
#include "lcd.h"
#include "covers_table.h"

#define LARGE_SIDE LCD_HEIGHT      /* ITUNESDB_LARGE_SIDE */
#define FRAME_SIDE 200             /* itunesdb.c */
#define MX(a, b) ((a) > (b) ? (a) : (b))
#define MN(a, b) ((a) < (b) ? (a) : (b))
#define SLIDE_SIZE MN(MX(LCD_HEIGHT * 17 / 30, LCD_WIDTH * 2 / 5), LCD_HEIGHT)

static volatile uint32_t sink;

static void fix_blocks(unsigned char *run, uint32_t length, uint32_t picture)
{
    uint32_t at = 0;
    while (length - at >= sizeof(struct covers_inbox_block))
    {
        struct covers_inbox_block b;
        memcpy(&b, run + at, sizeof(b));
        b.magic = COVERS_BLOCK_MAGIC;
        const uint32_t bytes = (uint32_t)b.width * b.height * sizeof(fb_data);
        const uint32_t room = length - at - sizeof(b);
        const uint32_t padded = (bytes + 31) & ~31u;
        if (padded > room)
            return;
        b.picture = picture;
        b.crc = covers_crc32(COVERS_CRC32_INIT, run + at + sizeof(b), bytes);
        memcpy(run + at, &b, sizeof(b));
        at += sizeof(b) + padded;
    }
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    if (size < 1 + sizeof(struct covers_inbox_header))
        return 0;
    const uint8_t flags = data[0];
    data++, size--;
    unsigned char *file = malloc(size);
    memcpy(file, data, size);

    struct covers_inbox_header h;
    memcpy(&h, file, sizeof(h));
    if (flags & 1)
    {
        h.magic = COVERS_INBOX_MAGIC;
        h.version = COVERS_INBOX_VERSION;
        h.header_size = sizeof(h);
        h.side = LARGE_SIDE;
        h.format = COVERS_INBOX_RGB565;
        h.file_size = size;
        h.header_crc = covers_crc32(COVERS_CRC32_INIT, &h,
                                    offsetof(struct covers_inbox_header,
                                             header_crc));
    }
    if (!covers_inbox_header_ok(&h, size, LARGE_SIDE))
        goto out;
    const size_t bytes = h.count * sizeof(struct covers_inbox_entry);
    if (sizeof(h) + bytes > size)
        __builtin_trap(); /* header_ok promised it */
    struct covers_inbox_entry *e = malloc(bytes);
    memcpy(e, file + sizeof(h), bytes);
    if (!covers_inbox_entries_ok(e, h.count, size))
    {
        free(e);
        goto out;
    }
    for (uint32_t i = 0; i < h.count; i++)
    {
        /* both finders, as the making uses them */
        sink += covers_inbox_find(e, h.count, e[i].size, e[i].quick) != NULL;
        const struct covers_inbox_entry *f =
            covers_inbox_find_sums(e, h.count, e[i].size, e[i].crc, e[i].adler);
        if (!f || !f->offset)
            continue;
        /* inbox_take(): exactly length bytes read into the buffer */
        unsigned char *run = malloc(f->length);
        memcpy(run, file + f->offset, f->length);
        if (flags & 2)
            fix_blocks(run, f->length, f->crc);
        struct covers_inbox_parts parts;
        if (!covers_inbox_blocks(run, f->length, f->crc, LARGE_SIDE, &parts))
        {
            free(run);
            continue;
        }
        for (int k = 0; k < COVERS_BLOCK_KINDS; k++)
        {
            if (!parts.pixels[k])
                continue;
            const fb_data *p = parts.pixels[k];
            const size_t n = (size_t)parts.width[k] * parts.height[k];
            sink += p[0] + p[n - 1];
        }
        const int w = parts.width[COVERS_BLOCK_LARGE];
        const int hh = parts.height[COVERS_BLOCK_LARGE];
        int fw = FRAME_SIDE, fh = FRAME_SIDE;
        covers_fit(w, hh, &fw, &fh);
        int sw, sh;
        covers_slide_fit(fw, fh, SLIDE_SIZE, &sw, &sh);
        if (fw < 1 || fh < 1 || fw > FRAME_SIDE || fh > FRAME_SIDE
            || sw < 1 || sh < 1 || sw > fw || sh > fh)
            __builtin_trap();
        /* song_put(): the frame and the slide made of the large picture */
        fb_data *frame = malloc((size_t)fw * fh * sizeof(fb_data));
        uint32_t *acc = malloc(6 * sizeof(uint32_t) * (fw > sw ? fw : sw));
        if (fw <= w && fh <= hh)
            covers_area_scale(parts.pixels[COVERS_BLOCK_LARGE], w, hh, frame,
                              fw, fh, acc);
        fb_data *slide = malloc((size_t)sw * sh * sizeof(fb_data));
        if (sw <= fw && sh <= fh)
            covers_area_scale(frame, fw, fh, slide, sw, sh, acc);
        free(slide);
        free(acc);
        free(frame);
        free(run);
    }
    free(e);
out:
    free(file);
    return 0;
}
