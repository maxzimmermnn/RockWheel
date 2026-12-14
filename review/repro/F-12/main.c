#include "core.c"
/* playback.c's bufgetid3 without the waits: pointer to the data of the handle */
static struct mp3entry *getid3(int hid)
{ struct memory_handle *h = find_handle(hid); return h ? ringbuf_ptr(h->data) : NULL; }
/* model of bufopen(TYPE_ID3) + its buffering (get_metadata) */
static int open_id3(const char *path, const char *title)
{
    size_t data; struct memory_handle *h = add_handle(H_ALLOCALL, sizeof(struct mp3entry), path, &data);
    if (!h) return ERR_BUFFER_FULL;
    h->type = TYPE_ID3; h->fd = -1; h->data = h->ridx = data;
    h->filesize = sizeof(struct mp3entry); h->start = h->pos = 0;
    link_handle(h);
    struct mp3entry *e = ringbuf_ptr(data); memset(e, 0, sizeof *e);
    strcpy(e->path, path); strcpy(e->id3v2buf, title); e->title = e->id3v2buf; e->codectype = 7;
    h->widx = ringbuf_add(h->data, h->filesize); h->end = h->filesize;
    return h->id;
}
/* model of bufopen(TYPE_PACKET_AUDIO) fully buffered */
static int open_audio(const char *path, size_t size)
{
    size_t data; struct memory_handle *h = add_handle(H_CANWRAP, size, path, &data);
    if (!h) return ERR_BUFFER_FULL;
    h->type = TYPE_PACKET_AUDIO; h->fd = -1; h->data = h->ridx = data;
    h->start = h->pos = 0; h->filesize = size; h->end = size;
    h->widx = ringbuf_add(data, size);
    link_handle(h);
    return h->id;
}
static size_t off(int hid) { return find_handle(hid)->data; }
static void reset(size_t len)
{
    static char *mem; free(mem); mem = calloc(1, len + 64*1024);
    buffer = mem; buffer_len = len; lld_init(&handle_list); lld_init(&mru_cache); num_handles = 0;
}

int main(void)
{
    printf("sizeof(struct memory_handle)=%zu MIN_MOVE_DELTA=%zu sizeof(mp3entry)=%zu\n",
           sizeof(struct memory_handle), (size_t)MIN_MOVE_DELTA, sizeof(struct mp3entry));
    const size_t BMP = 2*80*80 + sizeof(struct bitmap); /* a small cover */

    /* ---- Site B: id3 of the track now decoding, its audio being consumed ---- */
    reset(8u<<20);
    int self = bufalloc(NULL, 64, TYPE_RAW_ATOMIC);
    int id3 = open_id3("/Music/a.flac", "Track A");
    int bmp = bufalloc(NULL, BMP, TYPE_BITMAP);
    int aud = open_audio("/Music/a.flac", 3u<<20);
    struct mp3entry *p = getid3(id3);      /* raw pointer, as playback keeps */
    size_t before = off(id3);
    find_handle(aud)->ridx = ringbuf_add(find_handle(aud)->data, 400000); /* codec read 400 KB */
    shrink_buffer();
    struct mp3entry *q = getid3(id3);
    printf("[B] id3 data %zu -> %zu (moved %zd); old ptr title=\"%.16s\" path=\"%.16s\"\n",
           before, off(id3), (ssize_t)(off(id3) - before), p->title ? "(ptr)" : "", p->path);
    printf("[B] old pointer == new? %s; new title=\"%s\"\n", p == q ? "yes" : "no", q->title);
    (void)self; (void)bmp;

    /* ---- Site A: track being loaded, its cover's handle wrapped to index 0 ---- */
    int moves = 0, garbage = 0, n = 0, lost = 0, corrupt = 0; ssize_t dmin = 1<<30, dmax = 0;
    for (size_t gap = 0; gap < BMP; gap += 97)
    {
        reset(1u<<20);
        int a_self = 0;
        (void)a_self;
        /* previous track's audio up to so that the id3 ends 'gap' bytes
           short of a bitmap's room at the end, then the previous handles
           before it are consumed/closed so index 0 is free */
        int old = open_audio("/Music/old.flac", 300000);
        size_t hs = ALIGN_UP(sizeof(struct memory_handle) + strlen("/Music/b.flac") + 1, alignof(struct memory_handle));
        size_t end_prev = ringbuf_add(off(old), 300000);
        size_t fill = buffer_len - end_prev - (hs + sizeof(struct mp3entry)) - (hs + BMP) + gap;
        fill = ALIGN_DOWN(fill, 64);
        int pre = open_audio("/Music/prev.flac", fill);
        close_handle(old);                         /* played, freed: index 0 free */
        int lid3 = open_id3("/Music/b.flac", "Track B");
        struct mp3entry *lp = getid3(lid3);       /* audio_finish_load_track's track_id3 */
        size_t o0 = off(lid3);
        struct mp3entry snap; memcpy(&snap, lp, sizeof snap);
        int lbmp = bufalloc(NULL, BMP, TYPE_BITMAP); /* the cover, H_ALLOCALL */
        if (lbmp < 0) continue;
        size_t boff = off(lbmp);
        shrink_buffer();                          /* Q_START_FILL / low watermark meanwhile */
        n++;
        if (off(lid3) != o0) {
            moves++;
            struct mp3entry *lq = getid3(lid3);
            ssize_t d = (ssize_t)(off(lid3) - o0);
            int bad = memcmp(lp, &snap, sizeof snap) != 0; /* old place no longer holds the entry */
            lp->elapsed = 4242; lp->offset = 4243;          /* playback's fix-up writes */
            if (lq->elapsed != 4242) lost++;
            if (strcmp(lq->path, "/Music/b.flac") || lq->title != lq->id3v2buf || lq->codectype != 7) corrupt++;
            garbage += bad; if (d < dmin) dmin = d; if (d > dmax) dmax = d;
            if (moves <= 3 || (bad && garbage <= 3))
                printf("[A] gap step %zu: bitmap at %zu, id3 %zu -> %zu (delta %zd); old ptr path=\"%.20s\"%s; new ok=%d\n",
                       gap, boff, o0, off(lid3), d, lp->path, bad ? " GARBAGE" : "",
                       strcmp(lq->path, "/Music/b.flac") == 0 && strcmp(lq->title, "Track B") == 0);
        }
        (void)pre;
    }
    printf("[A] %d layouts with the cover wrapped: id3 moved in %d (delta %zd..%zd); old place no longer the entry in %d;\n"
           "    writes through old pointer lost in %d, moved entry corrupted by them in %d\n",
           n, moves, dmin, dmax, garbage, lost, corrupt);
    return 0;
}
