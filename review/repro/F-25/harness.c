#include "plugin.h"
#include "jpeg_load.h"
#include "resize.h"
#undef open
#undef read
#undef close
#undef lseek
#include <stdio.h>
#include <stdlib.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <stdarg.h>


static unsigned long long hsh = 1469598103934665603ULL; static int rows;
int resize_on_load(struct bitmap *bm, bool dither, struct dim *src,
                   struct rowset *tmp_row, unsigned char *buf, unsigned int len,
                   const struct custom_format *cformat,
                   IF_PIX_FMT(int format_index,)
                   struct img_part* (*store_part)(void *args), void *args)
{
    (void)bm;(void)dither;(void)tmp_row;(void)buf;(void)len;(void)cformat;
    IF_PIX_FMT((void)format_index;)
    for (int y = 0; y < src->height; y++) {
        struct img_part *p = store_part(args);
        if (!p) break;
        const unsigned char *b = (const unsigned char *)p->buf;
        for (size_t i = 0; i < p->len * sizeof(*p->buf); i++) { hsh ^= b[i]; hsh *= 1099511628211ULL; }
        rows++;
    }
    return 1;
}
int main(int argc, char **argv)
{
    int maxsize = argc > 2 ? atoi(argv[2]) : 512*1024;
    unsigned char *buf = malloc(maxsize);
    struct bitmap bm;
    memset(&bm, 0, sizeof bm);
    bm.width = 140; bm.height = 140; bm.data = buf;
    int fd = open(argv[1], O_RDONLY);
    if (fd < 0) { perror("open"); return 2; }
    int rc = clip_jpeg_fd(fd, 0, 0, &bm, maxsize,
                          FORMAT_NATIVE | FORMAT_RESIZE | FORMAT_KEEP_ASPECT, NULL);
    printf("clip_jpeg_fd rc=%d rows=%d hash=%016llx\n", rc, rows, hsh);
    return 0;
}
