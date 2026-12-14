#include "harness.c"
#define memchr(a,b,c) chk_memchr(a,b,c,"new")
/**
 * get a pointer to an allocated name given a cache index
 */
static inline unsigned char * get_name(int nameidx)
{
    return &dircache_runinfo.pname[nameidx];
}

/**
 * get the cache buffer index of the given name
 */
static inline int get_nameidx(const unsigned char *pname)
{
    return pname - dircache_runinfo.pname;
}

/**
/**
 * set the namesfree hint to a new position
 */
static void set_namesfree_hint(const unsigned char *hintp)
{
    int hintidx = get_nameidx(hintp);

    if (hintidx >= (int)(dircache.names + dircache.sizenames))
        hintidx = dircache.names;

    dircache.nextnamefree = hintidx;
}

/**
 * allocate a buffer to use for a new name
 */
static int alloc_name(size_t size)
{
    int nameidx = 0;

    /* A gap too short for a name was scanned for again by each name after it,
       through all the names: a font rewritten while the cache was built left
       one, and the 11000 names still to come took it 2.5 minutes, all of the
       CPU. Not scanned for again until a name is freed. */
    if (dircache.namesfree >= size
        && (!dircache_runinfo.namesgap || size < dircache_runinfo.namesgap))
    {
        /* scan for a free gap starting at the hint point - first fit */
        unsigned char * const start = get_name(dircache.nextnamefree);
        unsigned char * const bufend = get_name(dircache.names + dircache.sizenames);
        unsigned char *p = start;
        unsigned char *end = bufend;

        while (1)
        {
            /* p can pass end after a failed fit; the fit is checked against
               the buffer end since a gap may run on past the wrap point */
            if (p < end && (p = memchr(p, 0xff, end - p)) &&
                (size_t)(bufend - p) >= size)
            {
                /* found a sentinel; see if there are enough in a row */
                unsigned char *q = p + size - 1;

                /* check end byte and every MAX_TINYNAME+1 bytes from the end;
                   the minimum-length indirectly allocated string that could be
                   in between must have at least one character at one of those
                   locations */
                while (q > p && *q == 0xff)
                    q -= MAX_TINYNAME+1;

                if (q <= p)
                {
                    nameidx = get_nameidx(p);
                    break;
                }

                p += size;
            }
            else
            {
                if (end == start)
                    break; /* exhausted */

                /* wrap */
                end = start;
                p = get_name(dircache.names);

                if (p == end)
                    break; /* initial hint was at names start */
            }
        }

        if (nameidx)
        {
            unsigned char *q = p + size;
            if (q[0] == 0xff && q[MAX_TINYNAME] != 0xff)
            {
                /* if only a tiny block remains after buffer, claim it and
                   hide it from scans since it's too small for indirect
                   allocation */
                do
                {
                    *q = 0xfe;
                    size++;
                }
                while (*++q == 0xff);
            }

            dircache.namesfree -= size;
            dircache.sizeused += size;
            set_namesfree_hint(p + size);
        }
        else
            dircache_runinfo.namesgap = size;
    }

    if (!nameidx)
    {
        /* no sufficiently long free gaps; allocate anew */
        if (dircache_buf_remaining() <= size)
        {
            dircache.last_size = 0;
            return 0;
        }

        dircache.names     -= size;
        dircache.sizenames += size;
        nameidx             = dircache.names;
        dircache.size      += size;
        dircache.sizeused  += size;
        *get_name(dircache.names - 1) = 0;
    }

    return nameidx;
}

/**
 * mark a name as free and note that its bytes are available
 */
static void free_name(int nameidx, size_t size)
{
    unsigned char *beg = get_name(nameidx);
    unsigned char *end = beg + size;

    /* merge with any adjacent tiny blocks */
    while (beg[-1] == 0xfe)
        --beg;

    while (end[0] == 0xfe)
        ++end;

    size = end - beg;
    memset(beg, 0xff, size);
    dircache.namesfree += size;
    dircache.sizeused -= size;
    dircache_runinfo.namesgap = 0;
    set_namesfree_hint(beg);
}
#undef memchr
static void setup(size_t bufsize, int foreign_ff_at, int foreign_ff_len)
{
    free(arena);
    arena_len = bufsize + 1 + FOREIGN;
    arena = malloc(arena_len);
    memset(arena, 0, arena_len);
    for (int i = 0; i < foreign_ff_len; i++) arena[bufsize + 1 + foreign_ff_at + i] = 0xff;
    memset(&dircache, 0, sizeof dircache);
    dircache_runinfo.handle = 1; dircache_runinfo.bufsize = bufsize;
    dircache_runinfo.p = arena - ENTRYSIZE; dircache_runinfo.namesgap = 0;
    dircache.names = bufsize + ENTRYSIZE;
    dircache_runinfo.pname[dircache.names - 1] = 0;
    dircache_runinfo.pname[dircache.names] = 0;
}
static int A(size_t sz){ int i = alloc_name(sz); if (i) memset(get_name(i), 'n', sz); return i; }
static long rel(int idx){ return (long)(get_name(idx) - get_name(dircache.names + dircache.sizenames)); }

static void scen1(void)
{ oob_memchr = 0;
    printf("Scenario 1 (wrap pass): names N0..N9; N6 (20 B) and N4 (20 B) freed with N5 (5 B) between; then a 30 B name\n");
    setup(4096, 1000, 64);   /* a 64-byte 0xff run 1000 bytes past the dircache block */
    int n[10]; size_t len[10] = {20,20,20,20,20,5,20,20,20,20};
    for (int i = 0; i < 10; i++) n[i] = A(len[i]);
    free_name(n[6], len[6]); free_name(n[4], len[4]);
    int r = A(30);
    printf("  result idx=%d at bufend%+ld  (names area is bufend-%zu..bufend-1), oob memchr calls=%ld\n",
           r, rel(r), dircache.sizenames, oob_memchr);
}
static void scen2(int ffpad)
{ oob_memchr = 0;
    printf("Scenario 2 (hint pass, %s past the block): N0 (last 20 B of the area) and N2 (20 B) freed, N1 20 B between; then a 30 B name\n",
           ffpad ? "0xff bytes" : "zeros");
    setup(4096, 0, ffpad ? 16 : 0);
    int n[10]; size_t len[10] = {20,20,20,20,20,20,20,20,20,20};
    for (int i = 0; i < 10; i++) n[i] = A(len[i]);
    free_name(n[0], len[0]); free_name(n[2], len[2]);
    int r = A(30);
    printf("  result idx=%d at bufend%+ld..%+ld, oob memchr calls=%ld\n", r, rel(r), rel(r)+29, oob_memchr);
}
static void fuzz(unsigned seed, long iters)
{
    srand(seed); oob_memchr = escapes = 0;
    setup(1 << 16, 0, 0);
    enum { M = 4000 }; static int idx[M]; static size_t ln[M]; int cnt = 0;
    long outside = 0, total = 0;
    for (long it = 0; it < iters; it++) {
        if (cnt < M && (cnt == 0 || rand() % 100 < 55)) {
            size_t sz = 5 + (rand() % 4 ? rand() % 40 : rand() % 255);
            int i = alloc_name(sz);
            if (!i) { cnt = 0; setup(1 << 16, 0, 0); continue; }
            total++;
            unsigned char *b = get_name(dircache.names + dircache.sizenames);
            if (get_name(i) < get_name(dircache.names) || get_name(i) + sz > b) outside++;
            else memset(get_name(i), 'a' + rand() % 26, sz);
            idx[cnt] = i; ln[cnt] = sz; cnt++;
        } else {
            int k = rand() % cnt;
            unsigned char *b = get_name(dircache.names + dircache.sizenames);
            if (get_name(idx[k]) + ln[k] <= b) free_name(idx[k], ln[k]);
            idx[k] = idx[cnt-1]; ln[k] = ln[cnt-1]; cnt--;
        }
    }
    printf("Fuzz seed %u: %ld allocs, %ld negative-length memchr calls, %ld of them ran past the end of the names, %ld names placed outside the area\n", seed, total, oob_memchr, escapes, outside);
}
int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0); scen1(); scen2(0); scen2(1);
    quiet = 1; long o = 0; for (unsigned s = 1; s <= 5; s++) fuzz(s, 200000);
    (void)o; return 0;
}
