#!/usr/bin/env python3
"""Generate FLAC/Ogg Vorbis/Opus files with odd Vorbis comment blocks for the
read_vorbis_tags() differential test. Usage: gen.py <fixtures dir> <out dir>"""
import base64, os, random, struct, sys

FIX, OUT = sys.argv[1], sys.argv[2]
os.makedirs(OUT, exist_ok=True)
rnd = random.Random(1234)

def le32(n):
    return struct.pack('<I', n & 0xffffffff)

def comments_bytes(vendor, items, count=None):
    """items: list of bytes (whole comment) or (declared_len, bytes)"""
    out = le32(len(vendor)) + vendor
    out += le32(len(items) if count is None else count)
    for it in items:
        if isinstance(it, tuple):
            out += le32(it[0]) + it[1]
        else:
            out += le32(len(it)) + it
    return out

def picture(mime=b'image/jpeg', size=200, ptype=3, desc=b''):
    data = b'\xff\xd8\xff\xe0\x00\x10JFIF\x00' + bytes(rnd.randrange(256) for _ in range(max(0, size - 11)))
    return (struct.pack('>I', ptype) + struct.pack('>I', len(mime)) + mime
            + struct.pack('>I', len(desc)) + desc + struct.pack('>IIII', 300, 300, 24, 0)
            + struct.pack('>I', len(data)) + data)

def mbp(**kw):
    return b'METADATA_BLOCK_PICTURE=' + base64.b64encode(picture(**kw))

def val(n, c=b'x'):
    return (c * n)[:n]

TYPICAL = [b'TITLE=Song title', b'ARTIST=Some Artist', b'ALBUM=An Album',
           b'ALBUMARTIST=Various Artists', b'DATE=1999', b'TRACKNUMBER=3',
           b'TRACKTOTAL=12', b'DISCNUMBER=1', b'GENRE=Rock', b'COMPOSER=Someone',
           b'COMMENT=hello', b'GROUPING=grp', b'COMPILATION=1',
           b'REPLAYGAIN_TRACK_GAIN=-7.32 dB', b'REPLAYGAIN_TRACK_PEAK=0.998',
           b'REPLAYGAIN_ALBUM_GAIN=-6.10 dB', b'REPLAYGAIN_ALBUM_PEAK=1.000',
           b'MUSICBRAINZ_TRACKID=0123456789abcdef', b'ARTISTSORT=Artist, Some',
           b'ALBUMARTISTSORT=VA', b'ALBUMSORT=Album, An', b'TITLESORT=Song',
           b'COMPOSERSORT=One, Some']

def cases():
    c = {}
    c['typical'] = comments_bytes(b'reference libFLAC 1.4.3', TYPICAL)
    for n in range(250, 266):
        c[f'title{n}'] = comments_bytes(b'v', [b'TITLE=' + val(n)] + TYPICAL[1:4])
        c[f'title{n}_last'] = comments_bytes(b'v', TYPICAL[1:4] + [b'TITLE=' + val(n)])
        c[f'artist{n}_mid'] = comments_bytes(b'v', [b'TITLE=a', b'ARTIST=' + val(n, b'y'), b'ALBUM=b'])
        c[f'comment_tot{n}_last'] = comments_bytes(b'v', [b'TITLE=a', b'COMMENT=' + val(n - 8)])
    for n in list(range(28, 36)) + list(range(256, 265)) + [300, 519, 520, 521, 780, 1000]:
        c[f'name{n}'] = comments_bytes(b'v', [b'TITLE=t', val(n, b'N') + b'=value', b'ARTIST=a'])
        c[f'name{n}_long_value'] = comments_bytes(b'v', [val(n, b'N') + b'=' + val(400), b'ARTIST=a'])
        c[f'name{n}_last'] = comments_bytes(b'v', [b'TITLE=t', val(n, b'N') + b'=v'])
        c[f'noeq{n}'] = comments_bytes(b'v', [b'TITLE=t', val(n, b'N'), b'ARTIST=a'])
        c[f'noeq{n}_last'] = comments_bytes(b'v', [b'TITLE=t', val(n, b'N')])
        c[f'eq_at_end{n}'] = comments_bytes(b'v', [b'TITLE=t', val(n, b'N') + b'=', b'ARTIST=a'])
    c['title_ext'] = comments_bytes(b'v', [b'TITLE' + b'\x00' * 3 + b'=abc', b'ARTIST=a\x00b', b'=novalue', b'==', b'A==B', b'ALBUM=x=y=z'])
    c['noeq_cuesheet'] = comments_bytes(b'v', [b'CUESHEET', b'TITLE=t'])
    c['noeq_picture'] = comments_bytes(b'v', [b'METADATA_BLOCK_PICTURE', mbp()])
    c['len0'] = comments_bytes(b'v', [b'TITLE=a', b'', b'ARTIST=b'])
    c['lenneg'] = comments_bytes(b'v', [b'TITLE=a', (0xfffffff0, b''), b'ARTIST=b'])
    c['lenneg2'] = comments_bytes(b'v', [b'TITLE=a', (0x80000000, b'ARTIST=b')])
    c['lenbig_last'] = comments_bytes(b'v', [b'TITLE=a', (5000, b'ARTIST=b')])
    c['lenbig_name'] = comments_bytes(b'v', [b'TITLE=a', (5000, b'ARTISTARTISTARTIST')])
    c['count_big'] = comments_bytes(b'v', [b'TITLE=a', b'ARTIST=b'], count=1000)
    c['count_0'] = comments_bytes(b'v', [b'TITLE=a', b'ARTIST=b'], count=0)
    c['vendor_lie'] = le32(100000) + b'v' + le32(1) + le32(7) + b'TITLE=a'
    c['empty'] = b''
    c['cuesheet'] = comments_bytes(b'v', [b'TITLE=a', b'CUESHEET=' + b'TRACK 01 AUDIO\n' * 150, b'ARTIST=b'])
    for n in (0, 1, 258, 259, 260, 261, 5000):
        c[f'lyrics{n}'] = comments_bytes(b'v', [b'TITLE=a', b'LYRICS=' + val(n, b'l'), b'ARTIST=b'])
        c[f'lyrics{n}_last'] = comments_bytes(b'v', [b'TITLE=a', b'UNSYNCEDLYRICS=' + val(n, b'l')])
        c[f'cue{n}_last'] = comments_bytes(b'v', [b'TITLE=a', b'cuesheet=' + val(n, b'c')])
    c['lyrics2'] = comments_bytes(b'v', [b'LYRICS=[00:01.00]one', b'UNSYNCEDLYRICS=two', b'TITLE=x'])
    for size in (0, 1, 50, 150, 160, 170, 180, 190, 200, 300, 2000, 60000):
        c[f'pic{size}'] = comments_bytes(b'v', [b'TITLE=a', mbp(size=size), b'ARTIST=b'])
        c[f'pic{size}_last'] = comments_bytes(b'v', [b'TITLE=a', mbp(size=size)])
    c['pic_png'] = comments_bytes(b'v', [mbp(mime=b'image/png', size=500), mbp(size=500)])
    c['pic_two'] = comments_bytes(b'v', [mbp(size=500, desc=b'a' * 40), mbp(size=700)])
    c['pic_longdesc'] = comments_bytes(b'v', [mbp(size=500, desc=b'd' * 300)])
    c['pic_bad'] = comments_bytes(b'v', [b'METADATA_BLOCK_PICTURE=!!!notbase64' + val(400, b'A'), mbp()])
    c['pic_lower'] = comments_bytes(b'v', [b'metadata_block_picture=' + base64.b64encode(picture(size=1000))])
    return c

def random_case():
    names = [b'TITLE', b'ARTIST', b'ALBUM', b'GENRE', b'DATE', b'TRACKNUMBER', b'DISCNUMBER',
             b'COMMENT', b'LYRICS', b'UNSYNCEDLYRICS', b'CUESHEET', b'COMPILATION',
             b'METADATA_BLOCK_PICTURE', b'REPLAYGAIN_TRACK_GAIN', b'ALBUMARTIST', b'X' * 40,
             b'MUSICBRAINZ_TRACKID', b'ARTISTSORT', b'', b'Title']
    items = []
    for _ in range(rnd.randrange(0, 40)):
        nm = rnd.choice(names)
        r = rnd.random()
        if r < 0.15:
            vl = rnd.choice([255, 256, 257, 258, 259, 260, 261, 262])
        elif r < 0.25:
            vl = rnd.randrange(262, 3000)
        else:
            vl = rnd.randrange(0, 120)
        if nm == b'METADATA_BLOCK_PICTURE' and rnd.random() < 0.7:
            v = base64.b64encode(picture(size=rnd.randrange(0, 3000)))
        else:
            v = bytes(rnd.choice(b'abcdefgh=\x00 0123456789-.') for _ in range(vl))
        body = nm + (b'' if rnd.random() < 0.05 else b'=') + v
        if rnd.random() < 0.03:
            items.append((rnd.choice([0xffffffff, 0x80000001, len(body) + rnd.randrange(1, 300),
                                      max(0, len(body) - rnd.randrange(1, 30))]), body))
        else:
            items.append(body)
    cnt = None if rnd.random() < 0.9 else rnd.randrange(0, 60)
    return comments_bytes(bytes(rnd.randrange(32, 127) for _ in range(rnd.randrange(0, 60))), items, cnt)

# ---- FLAC ----
def flac_blocks(data):
    assert data[:4] == b'fLaC'
    pos, blocks = 4, []
    while True:
        h = data[pos]; ln = int.from_bytes(data[pos + 1:pos + 4], 'big')
        blocks.append([h & 0x7f, data[pos + 4:pos + 4 + ln]])
        pos += 4 + ln
        if h & 0x80:
            return blocks, data[pos:]

def write_flac(name, vc, declared=None, extra_after=True):
    base = open(os.path.join(FIX, 'flac-16.flac'), 'rb').read()
    blocks, audio = flac_blocks(base)
    blocks = [b for b in blocks if b[0] != 4]
    out_blocks = [blocks[0], [4, vc]] + blocks[1:]
    if extra_after:
        out_blocks.append([1, b'\x00' * 32])  # padding after, so the next header matters
    out = b'fLaC'
    for i, (t, d) in enumerate(out_blocks):
        last = 0x80 if i == len(out_blocks) - 1 else 0
        ln = len(d) if (t != 4 or declared is None) else declared
        out += bytes([t | last]) + ln.to_bytes(3, 'big') + d
    open(os.path.join(OUT, name + '.flac'), 'wb').write(out + audio)

# ---- Ogg ----
CRC = []
for i in range(256):
    r = i << 24
    for _ in range(8):
        r = ((r << 1) ^ 0x04c11db7) if r & 0x80000000 else (r << 1)
    CRC.append(r & 0xffffffff)

def ogg_crc(b):
    c = 0
    for x in b:
        c = ((c << 8) & 0xffffffff) ^ CRC[((c >> 24) & 0xff) ^ x]
    return c

def page(serial, seq, segs, body, granule=0, flags=0):
    h = b'OggS\x00' + bytes([flags]) + struct.pack('<qII', granule, serial, seq) + b'\x00\x00\x00\x00'
    h += bytes([len(segs)]) + bytes(segs)
    p = bytearray(h + body)
    p[22:26] = struct.pack('<I', ogg_crc(bytes(p)))
    return bytes(p)

def parse_pages(data):
    pages, pos = [], 0
    while pos < len(data):
        assert data[pos:pos + 4] == b'OggS'
        n = data[pos + 26]
        segs = list(data[pos + 27:pos + 27 + n])
        ln = 27 + n + sum(segs)
        pages.append((data[pos:pos + ln], segs, data[pos + 27 + n:pos + ln]))
        pos += ln
    return pages

def packets_from(pages):
    pk, cur = [], b''
    for raw, segs, body in pages:
        off = 0
        for s in segs:
            cur += body[off:off + s]; off += s
            if s < 255:
                pk.append(cur); cur = b''
    return pk

def paginate(serial, seq, packet, segs_per_page):
    lac = [255] * (len(packet) // 255) + [len(packet) % 255]
    out, off = [], 0
    while lac:
        segs, lac = lac[:segs_per_page], lac[segs_per_page:]
        ln = sum(segs)
        out.append(page(serial, seq, segs, packet[off:off + ln], flags=1 if off else 0))
        off += ln; seq += 1
    return out, seq

def write_ogg(name, fixture, vc, segs_per_page):
    data = open(os.path.join(FIX, fixture), 'rb').read()
    pages = parse_pages(data)
    serial = struct.unpack('<I', pages[0][0][14:18])[0]
    opus = fixture.endswith('.opus')
    # header packets: vorbis 3 (id, comment, setup), opus 2 (head, tags)
    nhead = 2 if opus else 3
    hp, cur, i = [], b'', 1
    while len(hp) < nhead - 1:
        raw, segs, body = pages[i]; off = 0
        for s in segs:
            cur += body[off:off + s]; off += s
            if s < 255:
                hp.append(cur); cur = b''
        i += 1
    rest = pages[i:]
    comment = (b'OpusTags' + vc) if opus else (b'\x03vorbis' + vc + b'\x01')
    out = [pages[0][0]]
    pg, seq = paginate(serial, 1, comment, segs_per_page)
    out += pg
    if not opus:
        pg, seq = paginate(serial, seq, hp[1], 255)
        out += pg
    out += [r[0] for r in rest]
    open(os.path.join(OUT, name + ('.opus' if opus else '.ogg')), 'wb').write(b''.join(out))

if __name__ == '__main__':
    c = cases()
    for k, vc in c.items():
        write_flac('f_' + k, vc)
    # block length lies: shorter than its comments (truncated mid-way)
    t = c['typical']
    for cut in list(range(0, 60)) + list(range(60, len(t), 7)):
        write_flac(f'f_cut{cut}', t[:cut] + b'\x00' * 0, declared=None)
        write_flac(f'f_declshort{cut}', t, declared=cut)
    for k in ('title260_last', 'pic300_last', 'lyrics260_last', 'name520_long_value'):
        for d in range(-3, 4):
            write_flac(f'f_decl_{k}_{d}', c[k], declared=len(c[k]) + d)
    for n in range(3000):
        write_flac(f'f_rand{n}', random_case())
    # Ogg: shift the comments across page boundaries with the vendor string
    sets = {
        'typ': TYPICAL[:8],
        'odd': [b'TITLE=' + val(260), b'N' * 40 + b'=v', b'NOEQ' * 70, b'CUESHEET=' + val(300, b'c'),
                b'LYRICS=' + val(100, b'l'), b'ALBUM=' + val(259), b'GENRE=' + val(261), b'ARTIST=a'],
        'pic': [b'TITLE=t', mbp(size=600), b'ARTIST=a', mbp(size=100)],
    }
    for fx in ('vorbis-q4.ogg', 'opus-96.opus'):
        for sk, items in sets.items():
            for spp in (1, 2):
                for v in range(0, 255, 1 if sk != 'pic' else 5):
                    write_ogg(f'o_{fx[:4]}_{sk}_{spp}_{v}', fx, comments_bytes(b'V' * v, items), spp)
        for n in range(300):
            write_ogg(f'o_{fx[:4]}_rand{n}', fx, random_case(), rnd.choice([1, 2, 3, 255]))
