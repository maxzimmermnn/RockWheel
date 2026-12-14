#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#define MAX_TINYNAME sizeof(uint32_t)
#define ENTRYSIZE 32
#define FOREIGN 8192

static struct { size_t size, sizeused; int names; size_t sizenames, namesfree; int nextnamefree; size_t last_size; } dircache;
static struct { int handle; size_t bufsize; union { void *p; unsigned char *pname; }; size_t namesgap; } dircache_runinfo;
static unsigned char *arena; static size_t arena_len;
static long oob_memchr, oob_reads, escapes; static int quiet;

static size_t dircache_buf_remaining(void){ return dircache_runinfo.bufsize - dircache.size; }

static void *chk_memchr(const void *s, int c, size_t n, const char *variant)
{
    const unsigned char *p = s;
    const unsigned char *bufend = dircache_runinfo.pname + dircache.names + dircache.sizenames;
    if ((uintptr_t)p > (uintptr_t)bufend || (uintptr_t)n > (uintptr_t)bufend - (uintptr_t)p) {
        oob_memchr++;
        if (oob_memchr < 4 && !quiet)
            printf("  [%s] memchr OOB: p=bufend%+ld len=%zu (signed %ld)\n", variant,
                   (long)(p - bufend), n, (long)n);
        /* emulate a real memchr, bounded to our arena so the host survives */
        size_t lim = (uintptr_t)p < (uintptr_t)(arena + arena_len) ? (size_t)(arena + arena_len - p) : 0;
        void *r = memchr(s, c, n < lim ? n : lim);
        if (!r || (const unsigned char *)r >= bufend) escapes++;
        return r;
    }
    return memchr(s, c, n);
}
