/* libFuzzer harness: apps/gui/lyrics.c as it is (included), loading an .lrc
 * beside the track or the track's own embedded lyrics (USLT, FLAC LYRICS),
 * then following and scrolling them. The font is a stand-in: each character
 * 1 to 13 pixels wide by its code. Not production code.
 *
 * Input: byte 0: bit 0 embedded (else .lrc), bits 1-2 its encoding, bit 3
 * an .lrc as well; byte 1: the view's width; the rest is the text. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "memfs.h"

/* the screen calls of lyrics_draw(), which the harness doesn't make */
#include "../../apps/gui/lyrics.c"

int font_text_form(const unsigned char *t, size_t n) { (void)t; (void)n; return -1; }
void font_set_text_form(int form) { (void)form; }
static struct font stub_font = { .height = 18 };
struct font *font_get(int f) { (void)f; return &stub_font; }
int font_measurestring(const unsigned char *str, size_t maxbytes,
                       size_t maxwidth, int *w, int *h, int fontnum)
{
    (void)fontnum;
    const unsigned char *start = str;
    size_t width = 0;
    while (1)
    {
        size_t at = str - start;
        ucschar_t ch;
        const unsigned char *next = utf8decode(str, &ch);
        if (ch == 0 || at >= maxbytes)
            break;
        size_t cw = 1 + ch % 13;
        if (width + cw > maxwidth)
            break;
        width += cw;
        str = next;
    }
    if (w) *w = width;
    if (h) *h = 18;
    return str - start;
}
void fix_path_part(char *path, int offset, int count)
{
    static const char invalid_chars[] = "*/:<>?\\|";
    path += offset;
    while (count-- > 0 && *path)
    {
        if (*path == '"') *path = '\'';
        else if (strchr(invalid_chars, *path)) *path = '_';
        path++;
    }
}
unsigned itunesdb_track_flags(const char *p) { (void)p; return 0; }
int itunesdb_read_notes(const char *p, char *b, size_t n) { (void)p; (void)b; (void)n; return 0; }
const char *tagtree_track_date(int32_t i, bool l, char *b, size_t n) { (void)i; (void)l; (void)b; (void)n; return NULL; }
struct user_settings global_settings;
const struct cover_palette *cover_palette_get(void) { return NULL; }
unsigned cover_palette_dimmed(unsigned i, unsigned d, unsigned g) { (void)i; (void)g; return d; }
bool cover_palette_clear(struct screen *d, const struct viewport *v) { (void)d; (void)v; return false; }
unsigned ui_colour(enum ui_colour r) { (void)r; return 0; }
int ui_metric(enum ui_metric m) { (void)m; return 0; }
static struct viewport *s_vp(struct viewport *v, int f) { (void)f; return v; }
static void s_mode(int m) { (void)m; }
static unsigned s_getfg(void) { return 0x1234; }
static void s_setfg(unsigned c) { (void)c; }
static void s_fill(int x, int y, int w, int h) { (void)x; (void)y; (void)w; (void)h; }
static volatile size_t s_sink;
static void s_puts(int x, int y, const unsigned char *t) { (void)x; (void)y; s_sink += strlen((const char *)t); }
static void s_upd(void) { }
static struct screen stub_screen = { .set_viewport_ex = s_vp, .set_drawmode = s_mode,
    .get_foreground = s_getfg, .set_foreground = s_setfg, .fillrect = s_fill,
    .putsxy = s_puts, .update_viewport = s_upd, .screen_type = SCREEN_MAIN };
volatile long current_tick;

static struct mp3entry id3;

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    if (size < 2)
        return 0;
    int sel = data[0];
    int width = 8 + data[1];
    data += 2, size -= 2;
    memfs_reset();
    lyrics_forget();
    memset(&id3, 0, sizeof(id3));
    strcpy(id3.path, "/Music/a/t.flac");
    id3.title = "t";
    id3.artist = "a";
    global_settings.default_codepage = (sel & 0x10) ? 0 : UTF_8;
    if (sel & 1)
    {
        static const enum character_encoding enc[] = { CHAR_ENC_ISO_8859_1,
            CHAR_ENC_UTF_8, CHAR_ENC_UTF_16_LE, CHAR_ENC_UTF_16_BE };
        id3.has_embedded_lyrics = true;
        id3.embedded_lyrics.pos = 0;
        id3.embedded_lyrics.size = size;
        id3.embedded_lyrics.encoding = enc[(sel >> 1) & 3];
        memfs_put("/Music/a/t.flac", data, size);
        if (sel & 8)
            memfs_put("/Music/a/t.lrc", data, size);
    }
    else
    {
        memfs_put("/Music/a/t.flac", "", 0);
        memfs_put("/Music/a/t.lrc", data, size);
    }
    struct viewport vp = { .width = width, .height = 200, .font = 0 };
    if (lyrics_load(&id3, &vp))
    {
        for (unsigned long t = 0; t < 600000; t += 7919)
        {
            lyrics_follow(t);
            if (t % 3 == 0)
                lyrics_draw(&stub_screen, &vp);
        }
        lyrics_follow(0);
        for (int i = 0; i < 40; i++)
            lyrics_scroll(i & 1 ? -7 : 13);
    }
    return 0;
}
