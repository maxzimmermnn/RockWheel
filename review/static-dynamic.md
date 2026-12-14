# Static and dynamic analysis (agent `static-dynamic`, prefix SD)

Branch `ipod6g` at `4eb74aa285`. Only code that `ipod6g` compiles is counted
(`CONFIG_CPU == S5L8702`, `NUM_CORES == 1`, `HAVE_RW_NO_ITUNES`, `MEMORYSIZE == 64`).

Where the work lives:

- Harnesses: `review/fuzz/` (`Makefile`, `memfs.c`, `stubs.c`, `fuzz_metadata.c`,
  `fuzz_image.c`, `fuzz_lyrics.c`, `fuzz_inbox.c`, `simflags.txt`).
- Repros: `review/repro/sd-*/`.
- ASan/UBSan simulator: `build-review-sd-asan/`.
- Bulky data (test library, corpora, logs, crash files) stays in the scratchpad:
  `/private/tmp/claude-501/s/112905695196/scratchpad/static-dynamic/`.

Three findings came out of this:
- **SD-01 and SD-02** are in the progressive-JPEG decoder that RockWheel backported in
  2026 (`a7e71022fa`, `ac446fb903`, `2ad345d855`, `9b9ca2f44d`); `rockbox/master` has
  the same code.
- **SD-03** is in RockWheel's own crash guard for cover decoding. It was found by driving
  SD-01 and SD-02 through the real Updating Library path in the ASan simulator.

Everything else was clean or a false positive. The false positives are listed in the
appendix, one line each.

---

## Findings

### SD-01: A progressive JPEG with a second SOF after its first scan reads its DC planes through NULL

- **Area:** static
- **File:** apps/recorder/jpeg_load.c:2447-2475 (`decode_prog_scans`), 2932-2939
  (`clip_jpeg_fd`), 2501 (`store_row_planes`), 1145 (SOF sets `progressive`)
- **Severity:** low
- **Scenario:**
  1. A song carries a progressive cover that is cut after its DC scan, and another JPEG
     follows it in the same picture block. Two ways this happens:
     - a tag editor or a broken download glued two pictures together;
     - the 39-byte minimal case: SOF2, then SOS, then SOF0.
  2. Updating Library makes the covers: `make_song`/`song_picture` (pictureflow,
     `ITUNESDB_HAVE_ART`) → `read_image_file`/`clip_jpeg_fd` at 240x240
     `FORMAT_RESIZE|KEEP_ASPECT`.
  3. `decode_prog_scans()` calls `process_markers()` to find the next scan. That parses
     the second SOF, which sets `p_jpeg->progressive = PROG_NONE` (C0/C1) or
     `PROG_STREAM` (C2) at line 1145.
  4. The DC of every component is already in (`done & need == need`), so it returns 0.
  5. Back in `clip_jpeg_fd`, `progressive != PROG_COEFS`, so `store_row = store_row_planes`.
  6. But the DC went to `coef[]`. `dc_plane[c]` was never set and is NULL.
  7. `store_row_planes` reads `dc_plane[c][...]` at line 2501.

  Effect on the iPod: the read goes from address 0 up to the planes' size, which is set
  by the first SOF (`x_mbl`, `y_mbl` at 1701-1703; the second SOF rewrites `x_size`,
  `y_size` and the sampling, but `store_row_planes` reads `x_mbl * h` bytes per row for
  the first frame's rows). `map_section(0, 0, 0x380, ...)` maps address 0 flat, and the
  IRAM is there (256 KB).
  - Pictures up to about 4096x4096 (4:2:0) stay inside IRAM. The rows are made of
    whatever lies at IRAM 0x0 onwards (vectors and code). The cover saved to
    `covers.dat` and shown in Cover Flow and the lists is garbage stripes instead of the
    picture or the "?" tile. No crash, no data loss.
  - Larger pictures read past the IRAM, where it is not verified that anything answers.
    A bus error (data abort) is possible there; if so, see SD-03 for what follows.
- **Evidence:**
  - Repros: `review/repro/sd-jpeg-sof-after-scan/`:
    - `prog_sof_after_scan.jpg`, 39 B, minimal.
    - `prog_dc_then_jpeg.jpg`: the generated progressive 4:2:0 seed cut after its DC
      scan, followed by a baseline JPEG.
  - UBSan in the harness: `jpeg_load.c:2501:18: runtime error: load of null pointer of
    type 'const unsigned char'`. It reproduces in every caller configuration of the
    harness except 1x1. All 45 cut-point/type combinations (`pt_*`) reproduce.
  - Wave-1 JPEG fuzzing (old harness): 987 of 1185 crash reports were this one.
  - With a fuzz-only patch (below) the crash is gone (`fb4` build).
  - Real path in the ASan sim: as a FLAC's front cover it stops the boot's Updating
    Library with `SEGV jpeg_load.c:2501 in store_row_planes`, called from `song_picture`
    (pictureflow.c:9455); see SD-03, boot 3.
- **Proposal:** keep the decoder's mode fixed once the first scan is in. In
  `decode_prog_scans()`, remember `progressive` on entry and return an error if
  `process_markers()` changed it, which is what the fuzz-only patch does:
  ```c
  const unsigned char prog0 = p_jpeg->progressive;
  ...
  status = process_markers(p_jpeg);
  if (p_jpeg->progressive != prog0) return -8;
  ```
  It would be cleaner still to refuse a second SOF in `process_markers()` once
  `scan_ns` is set. Also, in `clip_jpeg_fd`, pick `store_row_planes` only when
  `dc_plane[0]` is set.
  - Risk: none for valid files, since a JPEG has one SOF.
  - `ipodvideo` is affected (same apps code).
- **Status:** open

### SD-02: Progressive SOS accepts AC table numbers up to 15; an interleaved AC scan reads a Huffman table and its `pub` pointer from past `ac_derived_tbls[2]`

- **Area:** static
- **File:**
  - apps/recorder/jpeg_load.c:1360-1368: SOS stores `AC_select = c & 0x0F` and checks
    it only when not progressive.
  - 2464-2466: `decode_prog_scans` checks `AC_select <= 1` for `scan_ci[0]` only.
  - 2397-2418: `decode_scan` loops over all `scan_ns` components and passes
    `&ac_derived_tbls[scanheader[c].AC_select]`.
  - 2325 / 1983-2012: `huff_decode_ac` reads `look_nbits`, `maxcode`, `mincode`,
    `valptr` and `pub`.
- **Severity:** medium
- **Scenario:**
  1. A song's embedded cover is a progressive JPEG whose AC scan names three
     components. T.81 G.1.1.1.1 allows only one; libjpeg rejects it. The second and
     third components name AC tables 2..15.
  2. Updating Library (or Cover Flow for a song without a made cover) decodes it at
     240x240 via `make_song`/`song_picture` → `clip_jpeg_fd` → `decode_prog_scans`.
  3. The guard at 2466 looks at `scan_ci[0]` only, so `decode_scan` runs
     `decode_ac_first()` for component 2 with `&ac_derived_tbls[3..15]`.
     - On the host that is 9000 to 30320 bytes from `struct jpeg`, whose size is 13232.
     - On the device the table is 1492 bytes, so the offset reaches about 22 KB.
     - Past the struct, `clip_jpeg_fd` places the coefficient planes (file-derived
       int16 values, lines 2905-2915), then `img_buf`.
  4. `huff_decode_ac` takes its lookup tables from that memory.
  5. In the slow path it reads `tbl->pub[16 + valptr[nb] + code - mincode[nb]]`. Here
     `pub` is a 32-bit word taken from the coefficient planes, so the read address is
     set by the file.
  - On the iPod the MMU maps 0..0x38000000 (RAM), 0x38000000..0x40000000 (I/O,
    uncached) and 0x40000000..0x78000000 (RAM uncached), per `system-s5l8702.c:294-305`.
    Everything from 0x78000000 up has no entry. So a `pub` from 0x78000000 upwards,
    for example a negative coefficient in the high half, gives a data abort, and the
    panic screen stays until a reset.
  - A `pub` into the I/O window reads peripheral registers.
  - Otherwise the result is a garbage cover.
  - The making notes the song in `covers_songs.dat` before each decode
    (`itunesdb_song_making`, pictureflow.c:9450/9664) and gives it up after the second
    try. With one such file the device crashes twice during Updating Library and then
    skips that cover. With two such files the guard never converges; see SD-03.
  - Real path confirmed in the ASan sim. The repro embedded as a FLAC's front cover
    (album "A30 JpegRepro") stops the boot's Updating Library after 2 s with
    `SEGV on unknown address 0x40` in `decode_scan` (jpeg_load.c:2416), called from
    `song_picture` (pictureflow.c:9455) ← `library_update_screen` (root_menu.c:2834)
    ← `show_library_update` (3076) ← `root_menu` (3217). UBSan first reports
    `jpeg_load.c:2417:57: index 3 out of bounds for type 'derived_tbl [2]'`.
- **Evidence:**
  - Repro: `review/repro/sd-jpeg-ac-select/ac_select.jpg`, 57 B. No DHT; the scan's
    components 2 and 3 name AC tables 3 and 2.
  - Unpatched decoder (`fb3`): `jpeg_load.c:2417:34: runtime error: index 3 out of
    bounds for type 'struct derived_tbl[2]'`.
  - With array-bounds off (`fb4`): `jpeg_load.c:2325:9: runtime error: applying non-zero
    offset 64 to null pointer`, i.e. `pub` read as 0 from the zeroed planes.
  - Other fuzzer crash files give `load of misaligned address 0x31f1a3fa33cc6f79`, i.e.
    `pub` read from decoded data.
  - In lldb on `crash-546bdd60…`: `tbl - p_jpeg = 22120`, `sizeof(struct jpeg) = 13232`,
    `AC_select = 10`, `scan_ns = 3`, `scan_ss = scan_se = 10`.
  - All 4 JPEG crashes of wave 2 have this root cause, with `AC_select` 2, 10 (twice)
    and 14.
  - `rockbox/master` has the same guard (its `jpeg_load.c:2410`).
- **Proposal:** two independent fixes, both one-liners:
  1. In the SOS parser, reject `AC_select > 1` for progressive files too: change
     `(!p_jpeg->progressive && AC_select > 1)` to `AC_select > 1`. A progressive file
     with AC tables 2/3 is not supported by this decoder anyway, since it keeps only 2.
  2. In `decode_prog_scans()`, decode an AC scan only when `scan_ns == 1`, as T.81
     requires.

  Either one closes the read. Risk is low: valid progressive JPEGs from libjpeg,
  mozjpeg and Photoshop use one component per AC scan and tables 0/1. `ipodvideo` is
  affected.
- **Status:** open

### SD-03: The crash guard of cover making remembers one song only: two pictures that crash the decoder crash every boot

- **Area:** static (found dynamically)
- **File:**
  - apps/itunesdb.c:9255-9259 (`songs_prev*`), 9341-9349 (read in
    `songs_work_load`), 10266-10272 (`itunesdb_song_picture` give-up),
    10285-10313 (`itunesdb_song_making`).
  - apps/plugins/pictureflow/pictureflow.c:9448-9450, whose comment says: "said first,
    so that a picture which crashes the decoder or hangs it is given up rather than
    tried at every boot".
- **Severity:** medium
- **Scenario:**
  1. The library holds two songs A and B whose embedded covers crash or hang the
     decoder on the device. For example two files with SD-02's interleaved AC scan
     whose `pub` falls outside the mapped 0..0x78000000, or any later decoder bug.
  2. Updating Library runs at boot while the making is unfinished (`root_menu` →
     `show_library_update`).
  3. Boot 1: `itunesdb_song_making(A)` writes `making = A, making_tries = 1` to
     `covers_songs.dat`; the decode of A crashes. The user resets.
  4. Boot 2: `making_tries = 2`, crash again.
  5. Boot 3: `songs_prev_given_up` is set, so `itunesdb_song_picture(A)` puts
     `ITUNESDB_COVER_UNREADABLE` into A's record (`song_record_put`). That record is
     only in RAM; the songs file is written every 256 pictures (`COVERS_SAVE_PICTURES`,
     9240) or at the end.
  6. The making goes on to B. `itunesdb_song_making(B)` overwrites the header with
     `making = B, tries = 1`, and B's decode crashes.
  7. Boot 4: `songs_prev = B`. A is neither marked nor remembered, so A is decoded
     again and crashes (A, tries 1). Boot 5: A, tries 2. Boot 6: B, and so on.

  The device crashes at every boot, and Updating Library never ends. To recover, the
  user has to delete the files or the `.rockbox` cover files in disk mode.

  When it happens: A's mark is lost if B's decode crashes before the next save.
  `covers_progress()` saves after 256 decoded pictures or 120 s (`COVERS_SAVE_TICKS`,
  9241), counted from the start of the making (9692). So the cycle is endless when
  B comes within about 256 pictures and 2 minutes after A. That is the normal case for
  an album whose tracks all embed the same broken cover, which is how most taggers
  embed art:
  - A given-up song places no picture, so track 2's identical picture is decoded again
    (`covers_picture_place` → `!p->size` → decode).
  - The tracks of one album are made one after another.

  If A and B are far apart in a large library, a save comes between them and the cycle
  ends. The album-level guard (`covers.dat` `making`, 9695-9717) does not help: the
  song path calls `mark_making(0, 0)` (10290), so no album key is ever given up there.
- **Evidence:** reproduced in the ASan sim with the two repros from SD-01 and SD-02 as
  the covers of three FLACs ("A30 JpegRepro"). On the host both crash: SD-01 reads
  through NULL, SD-02 through `pub = NULL`. Six boots in a row with the same script
  (`scratch/logs/sim-a30*`):

  | Boot | Crash |
  |---|---|
  | 1 | `decode_scan` 2416 (SD-02 file, 01) |
  | 2 | same file |
  | 3 | `store_row_planes` 2501 (SD-01 file, 02) |
  | 4 | `decode_scan` 2416 (01 again) |
  | 5 | 01 |
  | 6 | 02 |

  The cycle 01, 01, 02 repeats without end. On the device these two particular files
  read IRAM instead of crashing (see SD-01, SD-02), so the sim stands in for any two
  files that do crash the device's decoder.
- **Proposal:** make a given-up song stick before the next decode starts. Two ways:
  - When `itunesdb_song_picture()` gives a song up, write its record (or the whole
    songs file, via the existing `write_songs_beside` path) at once.
  - Or keep a small list of given-up `(path, mtime)` pairs, say 8, in the
    `covers_songs.dat` header instead of the single `making` field, and test against
    all of them.

  The Finder path at 12066 has the same logic but is compiled only with
  `ITUNESDB_FINDER_LARGE` (`IPOD_COLOR`), not on ipod6g. Risk: one extra small write
  per given-up song, which is rare. `ipodvideo` is affected too (same `itunesdb.c` making
  code).
- **Status:** open

---

## Tool runs

All on the Mac, clean PATH (`$HOME/rockbox-toolchain/bin:/opt/homebrew/bin:/usr/bin:...`).

### 1. Warnings (task 1)

| Run | Command | Files | Time | Result |
|---|---|---|---|---|
| libfaad `ps_dec.c:393` (Tier B, gcc-16 only) | read | 1 | – | False positive, see appendix |
| gcc-16 extra warnings | sim compile lines of `sa/cdb.json` + `-Wformat=2 -Wnull-dereference -Warray-bounds=2 -Wstringop-overflow=4 -Wno-format-nonliteral` | 252 Tier-A sim TUs | 35 s | 1 warning (`id3tags.c:1135`, by design) |
| same, so that `-Wnull-dereference` works | as above with `-fdelete-null-pointer-checks -O2` instead of `-fno-delete-null-pointer-checks -Os` | 252 | 47 s | 101 `-Wnull-dereference` (skin engine 38, buflib 8, ...), 3 `-Wformat-truncation`, 2 `-Wstringop-overflow`; all triaged, see appendix |
| gcc-16 `-fanalyzer` | sim lines for `tagcache.c`, `list_covers.c`, `library_playlists.c`, `itunesdb.c`, `pictureflow.c`; device lines with gcc-16 (`-U__APPLE__ -D__arm__ -S`, `-mcpu` dropped) for `fat.c`, `dircache.c` | 7 | 18 s, then 2nd pass with `--param=analyzer-bb-explosion-factor=20 --param=analyzer-max-enodes-per-program-point=24 -Wanalyzer-too-complex` | No warnings in the 5 app files; dircache 16, fat 1, all the same false-positive pattern (appendix) |

The `-fanalyzer` coverage was limited. `-Wanalyzer-too-complex` reports these "terminating
analysis" counts even with the raised limits: tagcache 2373, itunesdb 1738, pictureflow
1369, library_playlists 1219, fat 968, dircache 331, list_covers 266. The big app files
are therefore only partly explored, and "no warnings" there is weak evidence.

`-Wshadow` and `-Wconversion` were not run: thousands of hits in Rockbox's style, and not
cheap to triage.

### 2. cppcheck and clang static analyzer (task 2)

| Tool | Command | TUs | Time | Reports |
|---|---|---|---|---|
| cppcheck 2.23 | `cppcheck --project=sa/cdb.json -j3 --enable=warning,portability --inconclusive` | 252 (sim) | 7 s | 55 lines |
| cppcheck 2.23 | same on `sa/cdb-dev.json` (arm-elf-eabi-gcc lines from the device build) | 364 (device; covers `fat.c`, `dircache.c`, `file.c`, `dir.c`, libc, s5l8702) | 11 s | mostly `shiftTooManyBitsSigned` in `storage_ata-6g.c` |
| clang analyzer (LLVM `analyze-build`) | `analyze-build --cdb sa/cdb-cmd.json --use-analyzer clang --plist`; cdb rewritten to `command` form with `-U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0` (the macOS SDK's fortify macros break `strlcpy.h`) | 252 | 83 s | 69 unique: 29 dead stores, 17 NullDereference, 5 NullArg, 4 UndefinedBinaryOperatorResult, 4 NullPointerArithm, 3 uninitialized.Assign, 2 UninitializedRead, 2 CallAndMessage, 2 BitwiseShift, 1 DivideZero |

Every non-dead-store report was traced, with priority on the 20 in RockWheel's own code
(`git blame` author ssarkisy): `cover_caution.c`, `line.c`, `itunesdb.c`,
`music_search.c`, `tagcache.c`, `tagtree.c`, `id3tags.c` chapters, `aiff.c`,
`skin_display.c`. None has a reachable path; see the appendix. The only real ones are the
two JPEG bugs above, which came from fuzzing. The clang analyzer reported only
`jpeg_load.c:2048` (`HUFF_EXTEND` shift by -1, benign) in that file.

### 3. ASan+UBSan simulator (task 3)

Build `build-review-sd-asan`:
- `tools/configure --target=ipod6g --type=s`.
- In the Makefile, `-Os` was replaced by `-O1 -fsanitize=address,undefined
  -fsanitize-recover=address -fno-omit-frame-pointer`; the same flags went into the link
  flags.
- `make -j4 && make fullinstall`.

Each run goes through `scratch/run_sim.sh <script> <tag>` with:
- `SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy DYLD_LIBRARY_PATH=/opt/homebrew/lib`;
- `ASAN_OPTIONS=halt_on_error=0:detect_leaks=0:report_globals=0:log_path=...`;
- `UBSAN_OPTIONS=print_stacktrace=1:log_path=...`;
- `RBSIM_SCRIPT=<script>`, RockWheel's own sim script runner: keys, `wait`,
  `waitidle`, `wheel n stage`, `dump`, `quit`.

| Run | What | Time | Result |
|---|---|---|---|
| s1 | first boot on the broken library (10057 files, see 4.), Updating Library to the end | 23 s | Library 10046 songs; 3 unreadable files left out. 16 pictures, 11 decoded, the 22 MB 8000x8000 cover in 970 ms. UBSan: `jpeg_load.c:2048` (benign) and `tagcache.c:9831` `move_cb` (appendix). No ASan error. |
| s2 | Music menu, Artists, Songs (sort hint), list scrolling | 24 s | clean |
| s3 | Cover Flow: open, wheel 3/5/9 steps at stages 2 and 4, open album, play from Progressive | 50 s | Cover Flow draws all covers, incl. Huge/Progressive/CMYK "?" tiles. ASan aborted at plugin `dlopen`: ASan's own `GetGlobalsForAddress` crashed (sim artifact, see limits). Rerun with `report_globals=0` is clean. |
| s4, s5 | Songs list, 45 skips; Albums list order dump | 126 s / 11 s | clean |
| p_trunc, p_unknown2 | play "Truncated" and "Unknown Album" (18 broken MP3/FLAC: APIC size lie, unsync truncated, USLT huge, odd UTF-16, CHAP garbage, v2.2 PIC, bogus ext header, ...), skip through every track | 40 s / 107 s | All 18 play, show "Unknown Artist" or the cover/"Cover can't be read" tile. No hang, no sanitizer report. |
| p_lyrics2 | Lyrics album with 60 s tracks: embedded synced lyrics (1500 lines), 8000-line plain lyrics, `.lrc` broken timestamps, UTF-16, binary garbage, negative offset, Latin-1; Select cycles to the lyrics view | 67 s | Lyrics view follows the time (dump 5); no sanitizer report except the known `move_cb` |
| a30, a30-2..6 | album "A30 JpegRepro" (3 FLACs with the SD-01/SD-02 repros as front cover) added, 6 boots in a row | 2-3 s each | every boot's Updating Library crashes in the decoder: SD-02 confirmed on the real path, SD-03 found. Album removed and the database restored afterwards. |
| mut-* | 12 database/cover files × 3 mutations each (truncate, 12 header bytes, 64 random bytes), boot + Music + Albums to the end + Cover Flow, files restored from a backup before each run | ~28 s each | see section 6 |

Limits of the sim runs:
- **What the sim does not model.** The sim has no LCD driver, no `fat.c`, no dircache
  on real sectors, no ATA, no USB, no real `CODEC_SIZE` loading. Codecs and plugins are
  `dlopen`ed host libraries.
- **`report_globals=0`.** ASan on macOS keeps the shadow of the globals of a `dlclose`d
  codec or plugin. When the next codec is mapped at the same address, it reports a store
  to that codec's static `bufsize` (`codeclib.c:39` → `codecs.c:172`) and then crashes
  while describing it. `report_globals=0` was set for that reason, which means overflows
  of global arrays were not checked in the sim. The fuzzers keep global checks on.
- **Visual checks only.** Dumps (`dump` → PNG) are the only check of the picture. A
  garbage cover like SD-01's is not detected automatically.
- **Pointer size.** Host `long` and pointers are 64-bit. Layout-dependent effects (e.g.
  SD-02's offsets) differ from the device.

### 4. Broken-file test library (task 4)

Generated by `scratch/tools/genlib.py`; about 100 MB and 10057 files, kept in the
scratchpad and in `build-review-sd-asan/simdisk/Music`:

- **A01 Normal:** baseline.
- **A02 Truncated:** FLAC cut in the header, in STREAMINFO, mid-frame; 0-byte file;
  garbage.
- **A03 Huge Cover:** 8000x8000 JPEG of 16 MB and 22 MB, embedded and as `cover.jpg`.
- **A04 Progressive:** incl. grey and huge progressive.
- **A05 CMYK:** CMYK baseline and progressive.
- **A06 PNG Alpha:** PNG with alpha, embedded and as folder file.
- **A07 ID3 Broken:** 14 MP3s:
  - tag size past EOF, frame size past tag, huge frame size;
  - v2.4 not syncsafe, bogus extended header, truncated unsync;
  - APIC size lie, APIC without description end;
  - USLT huge, USLT UTF-16 odd length;
  - v2.2 PIC, TXXX cuesheet truncated, CHAP garbage.
- **A08 Long Tags:** titles, artists and albums of more than 1000 characters.
- **A09 Empty Tags:** no tags, empty values, empty ID3, spaces.
- **A10 Lyrics:** described in run p_lyrics2 above.
- **A11 Big Folder:** 10,000 files in one folder.

Result over s1 to p_lyrics2: no ASan error, and no UBSan error other than the two in
the appendix. Effects seen in the sim, all as intended:
- The empty and half-STREAMINFO FLACs are left out of the database.
- The huge cover decodes in about 1 s.
- CMYK and progressive files bigger than the decoder's limit show "?".

### 5. libFuzzer (task 5)

Harnesses in `review/fuzz/`, built with Homebrew clang 22 and
`-fsanitize=fuzzer,address,undefined -fno-sanitize-recover=all -funsigned-char -fwrapv`
(as ARM: unsigned `char`, wrapping overflow), with the sim's `-D`/`-I` flags and
`-DCONFIG_BUFLIB_BACKEND=1`.

The file API is an in-memory `memfs.c`; `stubs.c` provides `string_option`, `debugf`,
`yield` and `panicf`. Every run used `-fork=1 -ignore_crashes=1 -timeout=10
-rss_limit_mb=2048`, with at most 6 at a time.

| Target | Harness / what it drives | Build | Time | Execs | cov / ft | Crashes |
|---|---|---|---|---|---|---|
| metadata FLAC | `get_metadata_afmt` on `/Music/a/track.flac`, all strings `strlen`ed | fb2 | 1235 s | 25.0 M | 423 / 1703 | 0 |
| metadata MP4 (m4a) | same, `.m4a` | fb2 | 1236 s | 90.6 M | 446 / 1953 | 0 |
| metadata Vorbis (ogg) | same, `.ogg` | fb2 | 1235 s | 37.6 M | 416 / 1477 | 0 |
| metadata ID3v2 (mp3), wave 1 | same, `.mp3` | fb2 | 1203 s | 14.1 M | 745 / 2973 | 759, all `id3tags.c:455` array-bounds (by design, appendix) |
| metadata ID3v2 (mp3), wave 2 | as above, `-fno-sanitize=array-bounds` for `id3tags.c` only | fb3 | 1235 s | 29.6 M | 759 / 3394 | 0 |
| metadata all formats | extension from byte 0 (20 types) | fb3 | 1236 s | 32.6 M | 1258 / 4449 | 0 |
| JPEG, wave 1 | `clip_jpeg_fd`, old harness | fb2 | 1201 s | 0.32 M | 1103 / 4488 | 1185 reports; of the 1133 UBSan lines in the log: 987 + 1 (2501, 2498) SD-01, 75 + 69 at 2122/2124 (benign, appendix), 1 at 2417 SD-02 |
| JPEG, wave 2 | `clip_jpeg_fd` with the real callers' sizes/flags/rooms (pictureflow 240x240 RESIZE\|KEEP 0x40000, playlists 60x60 RESIZE\|DITHER 128K, ...); ID3-unsync and Vorbis base64 variants; decoder with the SD-01 patch and `-fno-sanitize=shift-exponent,array-bounds` for `jpeg_load.c` | fb4 | 1201 s | 1.06 M | 1170 / 5190 | 4, all SD-02 |
| BMP, wave 1 / 2 | `read_bmp_fd`, old and real-caller harness | fb2 / fb3 | 1233 s / 1230 s | 6.7 M / 11.3 M | 245 / 244 | 0 |
| LRC lyrics | `apps/gui/lyrics.c` included whole: `lyrics_load` (`.lrc` or embedded, 4 encodings), `lyrics_follow` over 0-600 s, `lyrics_draw`, `lyrics_scroll` | fb3 | 1232 s | 23.3 M | 399 / 1867 | 0 |
| `covers_inbox.dat` (RWCI) | `covers_inbox_header_ok/entries_ok/find/find_sums/blocks` as `inbox_load`/`inbox_take` use them, then `covers_fit`, `covers_slide_fit`, `covers_area_scale`; byte 0 fixes CRCs | fb3 / fb5 | 708 s (inbox_w2) + 908 s (inbox_w3) | 6.5 M + 8.0 M | 135 / 492 (w2), 135 / 479 (w3) | 0 |

Notes:
- **JPEG, patched build.** Wave-2 JPEG ran on a fuzz-only patched copy of `jpeg_load.c`
  (`scratch/patched/jpeg_load.c`, built by `scratch/build_fb4.sh`). It returns -8 when
  `process_markers()` changes `progressive`, so that SD-01 does not mask deeper bugs.
  The production file is unchanged. The unpatched `fb3` binary reproduces both
  findings.
- **Inbox fix-up.** `inbox_w2` had a fix-up that also rewrote the entry count, which
  broke the entry layout for most inputs. It is superseded by `inbox_w3` (`fb5`), which
  keeps the count. The seeds are three valid RWCI files with 1 to 3 entries and all 4
  block kinds, plus their raw variants.
- **Seeds.** Metadata seeds are the generated library files. JPEG seeds are 8 generated
  pictures: baseline 4:2:0, 4:4:4 and grey; progressive; restart markers; arithmetic;
  CMYK baseline and progressive.

Crashes minimised with `-minimize_crash=1` (`ac_select.jpg`: 1973 B → 57 B) or by hand
(`prog_sof_after_scan.jpg`, 39 B), stored in `review/repro/sd-*/` with a README.

Targets from the brief and how far each got:

| Target | Tested by |
|---|---|
| metadata FLAC, ID3v2, MP4, Vorbis | libFuzzer ≥ 20 min each |
| JPEG (incl. progressive), BMP | libFuzzer ≥ 20 min each, two waves |
| LRC parser | libFuzzer 20 min |
| `covers_inbox.dat` (RWCI) | libFuzzer (see table) |
| tagcache `.tcd` (`database_idx`, `_0`, `_4`, `_order`), `list_covers.dat`, `covers.dat`, `covers_songs.dat`, `album_keys.dat`, `search_names.bin`, `tagtree_songs.idx`, `songs_orders.dat`, `list_artists.dat` | ASan-sim mutation only (section 6). A libFuzzer harness for `tagcache.c` would need most of the database layer and the buflib/dircache state; not built in the time. |
| `database_journal.tcd` | none: no journal exists after a clean update. The a30 boots (SD-03) were cut short during the covers' making, not during a tagcache commit, and left no journal. |
| `playlist_index/*.tag`, `covers.key` | read only (no playlists in the test library). `tags_open` checks magic, version, size and mtime; `tags_take` bounds `title + artist` by `room`; `load_covers` reads `covers.key` in 32-entry blocks with `COVERS_HEAD_OK`. A bad slot only selects another slot's pixels or fails the `lseek`/`read`. |

### 6. Mutated database files in the ASan sim

Script `scratch/mut.script`, driven by `scratch/mutrun.sh`. Each run:
1. Restore the 35 database/cover files from `scratch/dbbak/`.
2. Mutate one file with `scratch/mutate.py` in one of three ways: `trunc` (random
   length), `head` (12 bytes of the first 64), or `any` (64 random bytes).
3. Boot and wait for idle (incl. any library check).
4. Open Music, scroll Albums to the end, open Cover Flow and spin it.

Results:

| What | Result |
|---|---|
| Runs | 36 (12 files × 3 mutations), 27 to 36 s each, all exit 0 |
| ASan | no report |
| UBSan | only `jpeg_load.c:2048` (benign, appendix): 5 runs where `covers.dat` or `covers_songs.dat` was damaged, so the covers were made again |

Files: `database_idx.tcd`, `database_0.tcd`, `database_4.tcd`, `database_order.tcd`,
`list_covers.dat`, `covers.dat`, `covers_songs.dat`, `album_keys.dat`,
`search_names.bin`, `tagtree_songs.idx`, `songs_orders.dat`, `list_artists.dat`.

Behaviour checked individually: a truncated `database_idx.tcd` brings up "Database is
not ready – Initialize Now" (first, aborted series), and damaged cover files make the
covers be made again. For the other files only the absence of sanitizer reports, hangs
and visible errors in the dumps was checked.

Limit: the scripted navigation depends on the menu state the previous boot left. In some
runs (e.g. after the "Initialize Now" prompt) the Albums list or Cover Flow was not
reached, so not every mutated file was browsed. A first series with a weaker script was
discarded for that reason (`scratch/logs/mut-summary-v1.txt`, also clean).

---

## Appendix: false positives and benign reports (one line each)

**Sanitizers and fuzzers**
- `jpeg_load.c:2048` UBSan shift exponent -1: `HUFF_EXTEND(r, 0)` for every DC
  difference 0; the result is masked to 0, and ARM's register shift gives the same.
  Upstream.
- `id3tags.c:455` and gcc `id3tags.c:1135` array-bounds: `read_frames()` uses `id3v2buf`
  and `id3v1buf` (adjacent in `struct mp3entry`) as one buffer by design; ASan sees no
  overflow of the struct.
- `jpeg_load.c:2122/2124` index out of bounds of `derived_tbl[2]` in `store_row_jpeg`:
  the table addresses are computed from an out-of-range `DC_select`/`AC_select`, which
  SOS stores before its `> 1` check returns -5. In `PROG_COEFS` mode these addresses are
  never used; address only, benign. Storing the selectors after the check would silence
  it.
- `jpeg_load.c:2869` heap overflow (old harness only): `maxsize < sizeof(struct jpeg)`
  ignores `bm_size`, so a room smaller than `bm_size + sizeof(struct jpeg)` overflows.
  Upstream (`be47d646f0`). Not reachable on ipod6g:
  - pictureflow needs about 128 KB of 256 KB;
  - playlists need about 20 KB with a 128 KB reserve;
  - the legacy pictureflow path without RESIZE is compiled out under
    `ITUNESDB_HAVE_ART`.
  Worth an upstream fix, but no ipod6g scenario.
- `tagcache.c:9831` `move_cb` "non-zero offset to null pointer":
  - `fix_ramcache()` adds the move delta to all `TAG_COUNT` pointers, and the numeric
    tags' pointers are always NULL. Nothing reads those.
  - Before the first load all string pointers are NULL too, but `load_tagcache()` sets
    every one before use.
  - The NULL tests on string tags (`unsynced_kind` 1799, `tagcache_get_string` 8534)
    run only under `tc_stat.ramcache` or during the load after the tag is set.
  - Fix if wanted: `if (tags[i]) tags[i] += offpos;`.
- `id3tags.c:210` `read_unsynched()` passes `remaining`, not the bytes read, to
  `unsynchronize`. At EOF, stale bytes of the same buffer become text. No out-of-bounds
  access; garbage text in a broken file only. Upstream.
- `lyrics.c:327-330,362` `[offset:]` digits overflow a `long`, and `ms - offset` can
  overflow. Wraps on the device (`-fno-strict-overflow`), so the effect is wrong timing
  for a nonsense offset only.
- Sim ASan aborts in s3 and p_unknown: stale global shadow of `dlclose`d plugins/codecs
  (`codeclib.c:39` static `bufsize`), an ASan-on-macOS limitation; clean with
  `report_globals=0`.

**gcc warnings**
- `ps_dec.c:393` `input_re1[0]`/`input_re2[0]` may be uninitialized: the `n == 0` branch
  of the loop at 418-427 sets index 0 and `n = 1..5` sets 5..1 on every `i`.
- `scrobbler.c:243` `-Wformat-truncation` `%lu` into 12 bytes: host `long` is 64-bit;
  on the device 10 digits fit.
- `vuprintf.c:332` `-Wstringop-overflow` writing 1 byte into size 0 (2nd pass, -O2
  only): the octal `'0'` prefix is written with `*--p` from the end of the digit buffer,
  which has room for a 64-bit value's digits plus the prefix. Upstream.
- `-Wnull-dereference` (101, only with `-fdelete-null-pointer-checks`):
  - skin engine 38, `buflib_mempool.c` 8, `dsp_core.c` 2: upstream code paths after
    checks gcc cannot connect.
  - `tagtree.c:6813` `tagtree_get_custom_action()` → `tagtree_get_entry()` NULL on a
    failed `retrieve_entries()`: identical upstream, and on the device a NULL read hits
    IRAM, giving a wrong custom action at worst.
  - `root_menu.c:761` `nav_top()` is guarded by `nav_count > 0`.
- gcc `-fanalyzer` `dircache.c` (16: 615, 650, 971, 989, 1074, 1117, 1150, 1198, 1322,
  1402, 2543, 2623, 2928, 3174, 3353, 3361): all assume `get_entry(idx)` returns NULL
  for an index the cache's own links gave.
  - 3174, 3353 and 3361 are behind `check_file_serialnum()`, which fails for NULL
    entries first.
  - 2928 uses `ce->up > 0` from a live entry.
  - The rest, incl. the second pass's 650, 971, 989, 1074, 1150, 1322 and 1402, are
    unchanged upstream lines (`git blame`: Sevakis 2013-2017).
- gcc `-fanalyzer` `fat.c:167` via `fat_readdir()` 3639: `FAT_BPB()` is NULL only for
  an unmounted volume. The file layer holds the volume mounted while a dir stream is
  open. Upstream (Peachy 2024).

**cppcheck**
- `storage_ata-6g.c`, `usb-designware.c`, `pl080.c` `shiftTooManyBitsSigned` (`1 << 31`
  in register masks): GCC defines it, and the result is the intended bit.
- `resize.c:328/357` `sizeofDivisionMemfunc`: the size is
  `width * 2 * sizeof(uint32_t) * CHANNEL_BYTES`, a multiplication; cppcheck misparses
  the macro.
- `resize.c:383` uninit `rgbval`/`rgbinc`: the intentional `x = x` idiom, set before use.
- `acclog.c:162` `!data` redundant: the FNV loop is reached only with `n > 0` from
  non-NULL callers.
- `timefuncs.c:160`, `mktime.c:34` ctuuninitvar: the `struct tm` is filled by the callee
  before being read.
- `vuprintf.c:746` uninit `exp`: set on every path that reads it, by the format switch.
- `thread-common.c:230` snprintf arg count: the format is chosen at run time and the
  extra argument is unused by `"%s"`.
- `thread.c`/`thread-internal.h` `nullPointerRedundantCheck`: an assertion-style check.
- `queue.c`/`semaphore.c` `constStatement`: `oldlevel` unused on a single core by design.
- `panic.c:820` `va_end` missing: `panicf` does not return.
- `gmtime.c:63` signed overflow `1601-1900`: a negative constant, no overflow.
- `fat.c:2636` nullPointer `fat_bpb`: as the `fat.c:167` analyzer entry above.
- `vgm.c` (Tier B) nullPointer `h`/`buf`/`header`: cppcheck ties them to the
  `gd3 ? ... : NULL` test in `get_vgm_metadata`; `get_vgm_length()` and `parse_gd3()` are
  called with the header read into a local buffer and with `gd3` non-NULL.
- `dircache.c`/`file.c`/`file_internal.c`/`vuprintf.c` `allocaCalled`: style.
- `audiohw_settings.h:77` `directiveAsMacroParameter`: cppcheck limitation.

**clang static analyzer** (non-dead-store reports)
- `cover_caution.c:408` UninitializedRead: `memcpy(best, starts, sizeof(starts))` copies
  the unused tail too; only `lines` entries are read.
- `cover_caution.c:423` garbage operand: `lines ≤ wd.n` because `lines` grows at most
  once per word, so `best[l + 1] - 1` stays inside the set part.
- `line.c:1507` garbage `text[n]`: `n ≤ strlen(text)`, and `text[strlen]` is the
  terminator.
- `music_search.c:467` UninitializedRead: `utf8[]` is set on every `folded[i] != 0`
  path; for 0 a 0 is written instead.
- `itunesdb.c:9373` garbage operand: `songs_old` is set from the header read checked
  just above.
- `itunesdb.c:11171` NULL `songs`: `write_songs_beside()` gets NULL only from
  `write_songs(NULL, 0, ...)` (9178), with `n = 0`. `covers_save()` (11254) runs only
  with `songs_handle > 0` (11274), and `write_songs` (11351) passes the records.
- `tagcache.c:5757` NULL deref: the analyzer assumes `&index[i].idlist == NULL`, the
  address of a struct member.
- `tagcache.c:1874` NULL + offset: `offsets` is NULL only when `base` is NULL, and
  `path` is then not taken from it.
- `tagtree.c:9314/9428/9431/10052` NULL `buf`: every caller passes a real buffer
  (`tagtree_entry_subline` gets it from the list code).
- `id3tags.c:871` NULL `id_end`: when `id_end` is NULL, `used = len + 1 > n`, so the
  block is skipped.
- `aiff.c:111/161` NULL `id3`: never NULL from `get_metadata`.
- `skin_display.c:3171` NULL strlcpy source: the `cut` path is taken only with a left
  text.
- Upstream reports (`beep.c`, `bookmark.c`, `skin_parser.c`, `skin_render.c`,
  `skin_tokens.c`, `menu.c`, `wps.c:347`, `pictureflow.c:2558`, `keyboard.c`,
  `peakmeter.c`, `pathfuncs.c`, `unicode.c`, `vuprintf.c`, `compressor.c`,
  `mp3data.c`, `id3tags.c:581`): paths that need states the callers exclude; unchanged
  from upstream Rockbox.

---

## Checked and found fine

- **Metadata parsers.** FLAC, MP4, Vorbis/Ogg, ID3v2 (incl. unsync, v2.2 PIC, CHAP,
  USLT, TXXX cuesheet) and all 20 other formats: about 230 M libFuzzer executions with
  ASan+UBSan, no crash besides the by-design `id3tags.c:455` bounds report.
- **BMP decoder** (`bmp.c`): 18 M execs, clean.
- **LRC/embedded lyrics** (`lyrics.c`): 23 M execs over all four encodings and line
  widths 8 to 263, clean. The sim run shows correct following with 1500 synced lines.
- **RWCI validators** (`covers_table.c`):
  - the header CRC and size checks;
  - `entries_ok`: order, alignment, `offset + length` in the file;
  - `covers_inbox_blocks`: the `padded > room` check keeps `at <= length`; the
    `width*height*2` wrap is harmless because width/height ≤ side is checked before
    the pixels are used.
  - `inbox_take` allocates `h.count * 32` only after `count <= COVERS_INBOX_MAX`.
- **Broken-file library in the sim.** Truncated/empty FLACs, the 20 MB 8000x8000 cover
  (decoded at reduced scale in about 1 s, no RAM problem), CMYK, PNG with alpha, bad
  ID3v2 lengths, titles over 1000 characters, empty tags, the 10,000-file folder: no
  ASan or UBSan report, no hang, correct fallbacks ("Unknown Artist", "?" tile, "Cover
  can't be read").
- **Cover Flow, lists, Now Playing, lyrics view in the sim:** no sanitizer report over
  about 10 minutes of scripted use.
- **libfaad `ps_dec.c:393`:** false positive (appendix).
- **cppcheck, clang analyzer, gcc `-fanalyzer`:** no true positive in Tier-A code (all
  reports triaged in the appendix above).
