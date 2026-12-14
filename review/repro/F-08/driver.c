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
