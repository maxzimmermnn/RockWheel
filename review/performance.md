# Review: performance (`ipod6g`)

Agent `performance`, 2026-12-14, branch `ipod6g` at `4eb74aa285`. I read the code and the
fresh build `build-review-ipod6g`: `rockbox.map`, `rockbox.elf`, the codec and plugin `.elf`
files, and `make.log`. I disassembled with `~/rockbox-toolchain/bin/arm-elf-eabi-*`. I also
read the device logs in `../device-logs-2026-12-04/` and `../device-logs-2026-12-09/`. No
code was changed and nothing was built.

The tag and cover statistics below come from a read-only scan of the user's FLAC library
on the Mac (`~/Music/FLAC`, 4085 files, the same library Crate syncs). The scripts are in
`/private/tmp/claude-501/s/112905695196/scratchpad/performance/`.

## Summary

| ID | What | Severity | Area of gain |
|---|---|---|---|
| PERF-01 | FLAC tags are read one byte per `read()` call | medium | library update, playlist tags |
| PERF-02 | Cover Flow turns the EQ and dither off after about 5 s of scrolling, and the codec waits while the UI thread spins | medium | playback (audible), Cover Flow, battery |
| PERF-03 | The LCD DMA wait is a busy `yield()` loop at 216 MHz | low | battery while animating |
| PERF-04 | Cover decode takes about 200 ms per 300x300 JPEG, 3-5x the expected cost | low (measure first) | library update, playlist covers |
| PERF-05 | The ARMv5E narrow LPC kernel is built but switched off | low | FLAC CPU/battery |
| PERF-06 | IRAM: about 8 KB free in the codec window and 4.7 KB in the core; FLAC and DSP hot code runs from SDRAM | low (measure first) | FLAC/DSP CPU |
| PERF-07 | Flash wake-ahead powers the iFlash up every time the backlight comes on, even during playback | low (battery, measure) | battery |
| PERF-08 | Clock-policy ideas: findings only, not to be implemented without measurement and approval | low | battery |

No permanent boost was found. Every `cpu_boost(true)` I followed reaches its
`cpu_boost(false)`, including on the error paths (see "Checked and fine").

## Hardware facts as the build uses them

- **CPU and clocks** (`s5l8702/system-s5l8702.c:108` `clk_modes`): boosted CClk/HClk/PClk
  is 216/108/54 MHz, normal is 54/54/27 MHz. 108/108/54 exists only as a transition
  step. `CPUFREQ_DEFAULT == CPUFREQ_NORMAL == 54 MHz` (`system-target.h`), so idle has no
  lower step. Boosting also raises the core voltage (`pmu_set_cpu_voltage(true)`).
- **LCD throughput.** The `clk_modes` comment gives 42 full-screen frames/s at HClk 108
  and 21 at HClk 54. That is 23.8 ms per 320x240 frame boosted and 47.6 ms unboosted:
  153.6 KB per frame, about 6.5 MB/s, roughly 33 HClk cycles per pixel. The setup is
  `LCD_PHTIME = 0x11`, PL080 with 16-bit single beats, `BSIZE_1`.
- **Caches.** ARM926EJ-S, 32-byte lines (`CACHEALIGN_BITS 5`). The datasheet value of
  16 KB I + 16 KB D cannot be confirmed from the code: `mmu-arm.S` uses test-and-clean
  for S5L8702 and defines no `CACHE_SIZE`. To check it, read the CP15 Cache Type register
  (`mrc p15,0,r0,c0,c0,1`). No debug screen shows it today.
  `set_page_tables()` maps 0..0x38000000 `CACHE_ALL`, so **IRAM is cached too**. IRAM
  only helps on cache misses (faster refill than SDRAM).
- **IRAM** (`s5l87xx.h`): IRAM0 is 128 KB, mapped at 0. IRAM1 is 128 KB at 0x22020000
  and is clock-gated off in `system_init()` ("slower than DRAM").
  - Core: `app.lds` gives it 48 KB (0x0000-0xC000).
  - Codecs and plugins share 0xC000-0x20000, 80 KB (`plugin.lds:94`).
- **IRAM use (from `nm`/`size`):**
  - Core: `.iram` 10,244 B, `.ibss` 23,752 B, stacks 10,240 B (main 8 KB, IRQ 1 KB, FIQ
    1 KB). The end is at 0xAD48, which is **44,360 of 49,152 B; 4,792 B free**.
    Contents:
    - `sample_output_mono/stereo`, `memcpy/memmove/memset/memset16`, `strlen`
    - the LCD bitmap blitters, `lcd_update_rect` with `copy_tinted`, `lcd_blit_yuv`
    - the timer, EINT, DMA and PCM ISRs, `dmac_*`
    - `codec_stack` (9 KB), `voice_stack`, the DSP sample/resample buffers, `eq_data`,
      thread entries
  - Codec window (80 KB):

    | Codec | Used of 80 KB | Free |
    |---|---|---|
    | FLAC | 73,736 B | **8,184 B** |
    | AAC | 79,944 B | 1,976 B |
    | Vorbis | 62,524 B | |
    | MP3 | 47,200 B | |
    | ALAC | 46,944 B | |
    | Opus | 41,056 B | |

    FLAC's share is `decoded0/1` (64 KB), `flac_decode_frame`, `decode_residuals`, the
    LPC kernels and the tables.
  - Pictureflow uses **no** IRAM (`.ibss` 0, `.iram` 0). That is correct: a plugin with
    IRAM would stop playback, and `HAVE_RW_COVER_FLOW_PLAYS_ON` keeps playing.
- **Memory split** (`rockbox.map`):
  - Core `.text` 1.31 MB, `.rodata` 258 KB, `.bss` 3.76 MB.
  - Audio buffer from `_audiobuffer` 0x0851B150 to `audiobufend` 0x0BD7C000 = 56.4 MB.
  - Codec 512 KB, plugin 2 MB, TTB 16 KB.
  - `health.log`: "buffers 57,731 KB, the audio buffer 49,910 KB".
  - At about 0.9-1 Mbit/s (16/44.1 FLAC) 49.9 MB lasts about 7 minutes; at about 3 Mbit/s
    (24/96) about 2 minutes.
  - The largest `.bss` items: disk cache 1 MB (256 × 4 KB sectors), USB write-behind ring
    384 KB, LCD framebuffer + `lcd_dblbuf` 2 × 150 KB, transition pictures 2 × 150 KB,
    `kept_art` 160 KB, FAT bounce 160 KB, `menu_art` 113 KB, composite-out framebuffer
    113 KB, `serbuf` 64 KB, `uniqbuf` 64 KB, `codepage_table` 64 KB.
  - None of these is worth trading for audio buffer: 1 MB more is 2 % fewer refills.
- **Compiler flags** (`make.log`):
  - core `-Os -mcpu=arm926ej-s`
  - codecs and `librbcodec` (DSP) `-O2`; libmad/ALAC/WavPack `-O3`
  - pictureflow `-O2` (`pictureflow.make`)
  - `apps/recorder/jpeg_load.c` and `resize.c` are core code, so `-Os`; pictureflow and
    `library_playlists.c` both decode through them (`rb->clip_jpeg_fd`).
- **ARMv5E code is really emitted** (`objdump` mnemonic counts):

  | Binary | ARMv5E instructions |
  |---|---|
  | `rockbox.elf` | 529 `clz`, 561 `ldrd`, 325 `strd`, 119 `smulbb`, 87 `smlabb` |
  | `mpa.codec` | 97 `smlawb`, 99 `smlawt` |
  | `flac.codec` | `clz`, `smla*` (only in the dead narrow kernel, PERF-05) |
  | `pictureflow.rock` | `clz`, `ldrd`/`strd` |

---

### PERF-01: FLAC tags are read one byte per `read()` call (library update and playlist tags)

- **Area:** perf
- **File:**
  - `lib/rbcodec/metadata/vorbis.c:183-230` (`file_read_string()` → `ogg_file_read(file, &c, 1)`), `:103-135`, `:362-490` (`read_vorbis_tags()`)
  - `firmware/common/file.c:1031` (`rbfs_read`), `:686` (`readwrite`)
- **Severity:** medium
- **Scenario:**
  - Updating Library scans the library: `tagcache.c:5310` `read_song_tags()` (ipod6g defines
    `TAGCACHE_READ_WATCH`, `tagcache.c:699`), which calls `get_metadata_afmt()` (`:795`) →
    `get_flac_metadata()` (`metadata/flac.c:173`) → `read_vorbis_tags()`.
  - Playlist tags go through the same function for every song outside the library
    (`library_playlists.c`).
  - For each comment, the name up to `=` and up to 259 bytes of the value are read with
    one `read(fd, &c, 1)` per byte.
  - The user's library has a median of 43 comments per file. That is **1,167 one-byte
    `read()` calls per file** (p90 1,685, max 4,367), plus 2 × 43 four-byte reads for the
    lengths.
  - Each call costs the following, which I estimate at 300-500 cycles (1.4-2.3 µs at
    216 MHz):
    - `mrsw_read_acquire` plus the stream lock
    - `get_filestr`
    - `readwrite()`, with two `__aeabi_uidiv` calls (`file->offset / sector_size` and
      `% sector_size`; the ARM926 has no divide instruction)
    - `readwrite_partial` and its `memcpy` of 1 byte
    - two unlocks
  - That is **about 2-3 ms per song** spent on bookkeeping for 1 KB of text.
  - It matches the device numbers:
    - "tags … read" is 6 ms/song boosted and 19 ms/song unboosted (PORTING,
      `3459d56da7`), so CPU-bound, not I/O-bound.
    - The full scan is 34.3 s / 4075 songs = 8.4 ms per song.
    - Every sync rewrites all 17 playlists, which costs 28.6 s of tag reading
      (`health-after-063daeaacb.log`).
- **Evidence:**
  - `vorbis.c:192` `if (ogg_file_read(file, &c, 1) != 1)` inside `while (size > 0)`.
  - `objdump` of `readwrite` (0x0810018C) shows `bl fat_file_sector_size` and two
    `bl __aeabi_uidiv` before the partial copy.
  - Library statistics: `scratchpad/performance/vc.py` over 399 random files.
- **Proposal:** in `read_vorbis_tags()`, read each comment, or the whole
  `VORBIS_COMMENT` block up to a bound (for example 4 KB), into a local buffer and parse
  from memory. Values longer than the buffer are skipped with `lseek` as today.
  - Album art (`METADATA_BLOCK_PICTURE`), lyrics (`HAVE_RW_VORBIS_LYRICS`) and cuesheet
    positions are computed today as `lseek(fd,0,SEEK_CUR) - read_len`. They must instead
    be computed from the block's start offset plus the position in the buffer.
  - The Ogg path (`packet_remaining`, page headers) needs the same care, or should be
    left as it is with only the FLAC path buffered.
  - Expected gain:
    - about 2-3 ms per FLAC song at 216 MHz, about 8-12 ms unboosted
    - first scan of 4075 songs: roughly 8-12 s of 34 s
    - playlist tags after a sync: roughly 10-14 s of 28.6 s
    - every new song in an incremental update; Now Playing/buffering of each track
      (`buffering.c:778` `get_metadata_ex`)
  - Risk: low to medium. Metadata parsing is shared, so `ipodvideo` is affected and
    gains too (more, on its slower CPU). A wrong offset would break embedded art or
    lyrics.
  - Battery: less boosted time during updates.
- **Gain:** about 25-40 % of the library scan time and about 40 % of playlist tag
  reading.
- **Risk:** offsets of art, lyrics and cuesheet, and Ogg page crossings; shared code.
  Verify with `make -C tests check` (`check-codecs` metadata fixtures) and by comparing
  a database dump and the art/lyrics positions before and after on the simulator
  library.
- **How to measure:** on the device, after the change, look at the same `health.log`
  lines for the same input:
  - "library update: … scanning X s (n of m)": trigger it with the database setting
    "Initialize Now", or a sync that touches many files.
  - "playlists: tags of N songs outside the library read in X ms": touch a playlist file
    from the Mac.

  The scan is already boosted, so the clock does not change between runs. On the Mac,
  count calls in the simulator with a counter in `rbfs_read` (the time there means
  nothing).
- **Confidence:** high on the mechanism (code and disassembly); medium on the size of the gain (the per-call cycle count is estimated, not measured).
- **Status:** open

### PERF-02: Cover Flow turns the EQ and dither off after about 5 s of scrolling; the codec waits while the UI spins

- **Area:** perf
- **File:**
  - `apps/pcmbuf.c:79-92` (`pcmbuf_hold_for_ui`), `:500-518` (`hold_floor`,
    `pcmbuf_decode_light`), `:570-575`
  - `apps/codec_thread.c:264` (`dsp_set_light(pcmbuf_decode_light())`)
  - `lib/rbcodec/dsp/eq.c:230-345`
  - `lib/rbcodec/dsp/dsp_sample_output.c:237`
  - `apps/plugins/pictureflow/pictureflow.c:7968-7970`
- **Severity:** medium
- **Scenario:**
  - Music plays with an EQ preset on (or dithering on). The user keeps the covers moving
    in Cover Flow: kinetic scrolling through about 330 albums, or turning the wheel for
    a few seconds.
  - Every frame calls `pcmbuf_hold_for_ui(HZ/4)`. The codec then gets no buffer while
    more than `HOLD_DATA` = `data_level(12)` = 3 s is buffered. The pcmbuf is 8 s
    (`MIN_BUFFER_SIZE`, more with crossfade).
  - After about 5 s of animation the level reaches 3 s. From then on the codec decodes
    with `pcmbuf_decode_light()` true.
  - `eq_process()` cross-fades to the dry signal over `EQ_FADE` = 2048 samples (46 ms),
    and dithering is switched off. Both stay off until 0.75 s (`LIGHT_AFTER`) after the
    covers stop.
  - **The EQ is audibly gone** (a bass preset thins out) for as long as the user scrolls.
- **Why this is a 7G problem:**
  - This is RockWheel's trade-off for the 80 MHz ARM7TDMI Video ("Decoding and the EQ
    took a third of each of the frames").
  - On the 7G, Cover Flow is boosted to 216 MHz and bound by LCD DMA: a full frame takes
    23.8 ms on the bus (see PERF-03), and rendering overlaps it.
  - While held, the codec does not run in the remaining part of each frame. Instead the
    UI thread spins in `displaylcd_wait_dma()`'s `yield()` loop (PERF-03), because
    nothing else is runnable.
  - A 16/44.1 FLAC frame with a 10-band EQ costs a few ms per 23 ms of audio at 216 MHz,
    which fits into that idle time.
  - `ipod6g.h:339` already says Cover Flow keeps playing because "the S5L8702 has
    [the CPU] to spare for both". The hold and light logic is not guarded per
    target.
- **Evidence:**
  - `pcmbuf.c:86` `#define HOLD_DATA data_level(12)` (bytes = freq × 12 = 3 s).
  - `pcmbuf.c:514-518`: light while `TIME_BEFORE(current_tick, light_until)`, playing,
    and `unplayed <= hold_floor()`.
  - `eq.c:240-243`: `eq_dry_asked()` returns `eq_light || eq_bypass`.
  - `pictureflow.c:7969-7970`: `if (animating) rb->pcmbuf_hold_for_ui(HZ / 4);`.
  - The only caller of `pcmbuf_hold_for_ui` is pictureflow.
- **Proposal:** add a `HAVE_RW_` macro, set in `ipodvideo.h` and the other PP configs but
  not in `ipod6g.h`, that keeps the hold and light behaviour. On `ipod6g`, either:
  - (a) never request light mode: `pcmbuf_decode_light()` returns false; or
  - (b) skip the hold too (pictureflow does not call `pcmbuf_hold_for_ui`), so the codec
    fills the time the UI spends waiting for the LCD.

  Option (a) is the minimal fix for the audible effect. Option (b) also removes the
  catch-up burst after scrolling, and needs PERF-03 so the codec actually gets the
  waiting time.
  - Risk for (b): a codec slice that runs longer than the remaining DMA time delays the
    next frame by a few ms, more likely with 24/96. Measure the frame time.
  - `ipodvideo` stays unchanged.
- **Gain:** the EQ and dither stay on while browsing. With (b) the CPU spends less time
  spinning, so the decode is spread out instead of done in a burst.
- **Risk:** Cover Flow frame pacing with hi-res files (b only).
  - Battery: about neutral for (a); for (b) slightly better together with PERF-03.
- **How to measure:**
  - Play a track with a strong EQ preset and scroll Cover Flow continuously for 10 s:
    listen for the bass dropping after about 5 s, today and after the change.
  - Frame rate: Cover Flow menu → "Display FPS" (`LANG_DISPLAY_FPS`, `pf_cfg.show_fps`), plus "longest
    frame" in the `health.log` "cover flow:" line. Compare 16/44.1 and 24/96 with the EQ
    on.
- **Confidence:** high that the code path triggers (pure arithmetic on 8 s buffer, 3 s floor, HZ/4 hold per animating frame); medium on audibility (depends on the preset); medium on (b) being safe for frame pacing. Not covered by PORTING (no entry on hold/light mode).
- **Status:** open

### PERF-03: The LCD DMA wait is a busy `yield()` loop; Cover Flow is bound by the LCD bus

- **Area:** perf
- **File:**
  - `firmware/target/arm/s5l8702/lcd-s5l8702.c:400-406` (`displaylcd_wait_dma`),
    `:391-398` (`dmac_ch_queue(..., NULL)`), `:515`, `:587`, `:655`
- **Severity:** low
- **Scenario:**
  - `lcd_update_rect()` first waits for the previous transfer with
    `while (dmac_ch_running(&lcd_dma_ch)) yield();`.
  - In Cover Flow the next frame is ready before the 23.8 ms transfer of the last one
    ends. While the covers move, the codec is held (PERF-02), so no other thread is
    runnable.
  - `yield()` then returns at once and the CPU spins at 216 MHz with high core voltage
    for the rest of each frame, instead of `wfi` (`core_sleep()` does execute `wfi` on
    S5L8702, `system-arm-classic.h:244`). The same happens with any UI that updates
    faster than the LCD, such as boosted list scrolling.
  - This costs battery only while animating; it is not a hang.
- **Evidence:**
  - Frame-time arithmetic: 42 fps boosted and 21 fps unboosted (`clk_modes` comment).
    Measured longest Cover Flow frame: 25 ms (`health.log`). So Cover Flow is at the
    LCD limit; rendering already overlaps the DMA.
  - The serial part of each frame is the wait, then `memcpy` (or `copy_tinted`) of up
    to 153.6 KB into `lcd_dblbuf`, then `commit_dcache()`. I estimate 2-4 ms with Night
    Shift on.
- **Proposal:** queue the DMA with a completion callback that releases a semaphore, and
  wait with `semaphore_wait(..., HZ/10)` plus the existing polling as the fallback. The
  "ISR → panicf → `lcd_update()`" path needs care: keep the polling loop when called
  from an IRQ or with IRQs off (`FIXME` at `:505`).
  - Changes only the S5L8702 driver; `ipodvideo` is not affected.
- **Gain:** the CPU idles in `wfi` for about 40-60 % of each animation frame instead of
  spinning (estimate; render time unknown).
  - Battery: only during Cover Flow and list animations.
  - No change in frame rate.
- **Risk:** a lost completion IRQ would turn every update into a 100 ms timeout. Keep
  the timeout and the poll; test hold/wake, sleep and composite out.
- **How to measure:**
  - Log the summed `USEC_TIMER` time spent in `displaylcd_wait_dma()` and the number of
    calls; read them from the debug menu or `health.log`.
  - `battery_bench` (built today) with a scripted Cover Flow session, or compare current
    draw on USB-free battery runs.
  - `test_fps` (advanced build, see "Measurement tools") reports update fps and CPU
    load.
- **Confidence:** high on the busy loop; medium on the battery gain (render time per frame unmeasured).
- **Status:** open

### PERF-04: Cover decode takes about 200 ms per 300x300 JPEG, 3-5x the expected cost (measure first)

- **Area:** perf
- **File:**
  - `apps/recorder/jpeg_load.c` (`clip_jpeg_fd`, yield per MCU row at `:2276` and
    `:2440`)
  - `apps/recorder/resize.c:150-200` (`scale_h_area`, yield per row), `:819-896`
  - `apps/plugins/pictureflow/pictureflow.c:9440-9470`
  - `apps/library_playlists.c:3550-3561`
- **Severity:** low
- **Scenario:**
  - Every cover made at Updating Library or for playlist songs is decoded with the core
    JPEG decoder to 240x240 or 60x60. Both paths are boosted (`pf_boost(true)` in
    `prepare_album_list()`, `cpu_boost(true)` around `clip_jpeg_fd` in
    `library_playlists.c`).
  - The user's embedded covers are almost all **300x300 baseline 4:2:0**: 352 of 490
    sampled are exactly 300x300, 3 progressive, 3 PNG. The scan script is
    `scratchpad/performance/pic.py`.
  - The device logs show 170-220 ms per picture almost regardless of file size:
    - 9 KB: 170 ms; 69 KB: 190 ms; 5 KB file: 180 ms
    - 332 decodes took 66.7 s; 230 playlist covers took 37.4 s
  - 200 ms at 216 MHz is about 480 cycles per source pixel. That is 3-5x what Huffman
    decode, 8x8 IDCT (ARMv5 assembly, `jpeg_idct_arm.S`), YUV→RGB and the area scaler
    should cost together.
  - It also matches the cost one would expect at **54 MHz** almost exactly. So either
    the clock is not 216 MHz during the decode, or the time goes to other threads
    through the `yield()` per MCU row and per scaler row, or the `-Os` code is that slow.
  - I could not tell which from the code. The 71 s of the covers step that no
    measurement explains (PORTING) may have the same cause.
- **Evidence:** the `health.log` lines "covers: a picture of N KB, embedded, decoded in
  X ms"; the dimension survey; the compile flags in `make.log` (`jpeg_load.c`/`resize.c`
  `-Os`).
- **Proposal:** measure first; then, depending on the result:
  - **If** the clock is low: find the stray `cpu_boost(false)` or the counter reset.
  - **If** yields: yield every N MCU rows or only when another thread is waiting.
  - **If** it is code speed: build `jpeg_load.c`, `resize.c` (and `bmp.c`) with `-O2`
    through a per-file flag. The core size does not matter with 64 MB. A further option
    for the scaler is an ARMv5E path (`smlabb` on 16-bit channel sums).
  - `ipodvideo` is affected only by the flag change (shared code); keep it per target if
    wanted.
- **Gain:** potentially 100-150 ms per cover. That is 30-50 s on a first build of the
  user's library, and 20-30 s for 230 playlist covers. Incremental syncs gain little.
- **Risk:** low for the measurement; low for `-O2`.
- **How to measure:**
  - Add `cpu_frequency` and a `USEC_TIMER` split (open+markers / decode / scale) to the
    existing "covers: a picture …" line. Then compare with `test_core_jpeg` and
    `test_resize` on the same 300x300 file (advanced build): if `test_core_jpeg` decodes
    it in about 30-50 ms standalone, the time is lost to yields or the clock, not to the
    decoder.
- **Confidence:** high that it is slower than expected; low on the cause.
- **Status:** open

### PERF-05: The ARMv5E narrow LPC kernel is built but switched off

- **Area:** perf
- **File:** `lib/rbcodec/codecs/libffmpegFLAC/decoder.c:397-410`, `arm.S:753-957`
- **Severity:** low
- **Scenario:**
  - 16-bit FLACs whose LPC sum can exceed 32 bits take the 64-bit `smlal` kernel
    (`flac_lpc_32_arm`). This needs `bps + coeff_prec + log2(order) > 32`, which is
    typical for encoders that use 15-bit coefficient precision, such as ffmpeg.
  - The ARMv5E kernel `flac_lpc_32_arm_narrow` (`smlabb`, 1 cycle against 3) is
    assembled and even placed in codec IRAM (0xDC14, 668 B). It is only called under
    `#if (ARM_ARCH >= 5) && defined(FLAC_LPC32_NARROW_ASM)`, and nothing defines that
    macro.
  - In the user's library, 668 of 4085 files are 16-bit with block size 4608 (ffmpeg's
    default), and 166 carry a `Lavf` vendor string. Most of these decode their non-side
    channels on the slow kernel.
- **Evidence:** `grep FLAC_LPC32_NARROW_ASM` finds only the `#if`. The commit message of
  `374f7c0334` says "off by default … only about half the subframes … can use it"; the
  kernel bails out to the 32-bit one by itself.
- **Proposal:** define `FLAC_LPC32_NARROW_ASM` when `ARM_ARCH >= 5`. Only ARMv5+ is
  affected; `ipodvideo` (ARMv4) is not.
- **Gain:** I estimate 10-20 % less FLAC decode time for those 16-bit files (LPC is the
  larger part of decode at high orders). That is battery only; the decode is far from
  real-time limits.
- **Risk:** low. The commit says the kernel was checked bit-exact against an int64
  reference for all orders. Re-run `make -C tests check` (`check-codecs`) and the
  checksum mode of `test_codec`.
- **How to measure:** `test_codec` "Speed test" (MHz needed) and "Checksum" on one
  ffmpeg-encoded 16/44.1 file, with and without the define (advanced build).
- **Confidence:** high that the kernel is dead code; medium on the gain (estimated from the commit's Clip+ figures).
- **Status:** open

### PERF-06: IRAM has room left; FLAC and DSP hot code runs from SDRAM (measure first)

- **Area:** perf
- **File:**
  - `lib/rbcodec/codecs/libffmpegFLAC/arm.S:1086-1091` (`FLAC_RICE_IRAM`),
    `decoder.c:230` (`decode_subframe_fixed` without `ICODE_ATTR_FLAC`)
  - `lib/rbcodec/dsp/dsp_arm.S:587` (`#if defined(CPU_PP) .section .icode`)
- **Severity:** low
- **Scenario:** these run from SDRAM through `.text`, with veneers from IRAM code:
  - FLAC: `flac_rice_decode_arm` (832 B, the residual decoder: the hottest loop of any
    FLAC), the four `flac_decorrelate_*_arm` (468 B), `decode_subframe_fixed` (1,184 B).
    The FLAC codec window has 8,184 B free. `arm.S` already says "Define FLAC_RICE_IRAM
    to move it, once there is room", and on S5L8702 there is room.
  - Core DSP: `filter_process` (1,484 B, every EQ band of every sample),
    `sample_output_dither_channel` (156 B), `crossfeed_process` (152 B), `pga_process`,
    `resample_hermite` (576 B). They go to `.icode` only on `CPU_PP`. Core IRAM has
    4,792 B free.

  Because IRAM is mapped cacheable, this gains only on I-cache misses. The gain should
  show up when Cover Flow or the UI evicts the codec from the 16 KB I-cache (unverified
  size). A standalone `test_codec` run understates it.
- **Proposal:**
  - Define `FLAC_RICE_IRAM` for S5L8702, and give `decode_subframe_fixed` and the
    decorrelators `ICODE_ATTR_FLAC`.
  - Extend the `dsp_arm.S` `.icode` condition to `CPU_S5L87XX` for `filter_process`
    and the dither channel (about 1.7 KB of the 4.7 KB).
  - Leave at least 1-2 KB of core IRAM spare for future ISR code.
  - `ipodvideo` is not affected if guarded by `CPU_S5L87XX`.
- **Gain:** uncertain, probably 0-5 % of codec+DSP time. Only worth it if the
  measurement shows it.
- **Risk:** low. Watch the link-time IRAM overflow of the codec window (AAC has only
  1,976 B free, so do not touch shared code that AAC also links).
- **How to measure:** `test_codec` "Speed test with DSP" with the EQ on (MHz figure),
  once alone and once while Cover Flow animates in another run. Also check
  `arm-elf-eabi-size -A flac.elf` for `.iram + .ibss <= 0x14000`.
- **Confidence:** medium on the room (from `size`/`nm`); low on any gain (IRAM is cached).
- **Status:** open

### PERF-07: Flash wake-ahead powers the iFlash up every time the backlight comes on, even during playback

- **Area:** perf
- **File:**
  - `firmware/backlight.c:624-627` (`storage_wake_ahead()` on every off→on)
  - `firmware/target/arm/s5l8702/ipod6g/storage_ata-6g.c` (`HAVE_RW_ATA_FLASH_KEEPS_POWER`:
    `ata_keeps_power()`, `Q_STORAGE_WAKE_AHEAD`, `Q_STORAGE_SLEEPNOW` with `ata_kept`)
- **Severity:** low
- **Scenario:**
  - Playback with the screen dark. The card sleeps after each refill (`buffering.c:985`
    `storage_sleep()`), which is about every 7 min for 16/44.1 FLAC.
  - Every time the user lights the screen (a click, Hold off, checking the title),
    `storage_wake_ahead()` runs `ata_power_up()`: about 330 ms of fixed waits and two
    IDENTIFYs.
  - The card then stays powered and idle for the **whole lit period**, because
    `ata_keeps_power()` turns the idle sleep into "flush and keep". It only sleeps after
    the backlight goes off.
  - If the user only glanced at Now Playing, the disk was never read: the cost is a full
    power cycle plus the backlight timeout of card idle power (unknown for an iFlash
    with an SD card behind a PATA bridge; likely mA to tens of mA). On top of that the
    backlight draws 23 mA (`CURRENT_BACKLIGHT`).
  - PORTING (`PORTING.md:503-506`, `:621`) records the feature; its reason (paraphrased) is
    that it saves about 330 ms on every access after a pause, and it notes "Akkulaufzeit
    beobachten". That reason
    covers wakes that are followed by an access. The new scenario here is the wake-ahead
    with **no** access following, which the recorded reason does not cover. During playback the RAM database, dircache
    and list covers (`file_map`) usually serve the UI without the card.
- **Evidence:**
  - `backlight.c:625-627`: `if (!is_backlight_on(true)) storage_wake_ahead();`
  - `storage_ata-6g.c` `Q_STORAGE_WAKE_AHEAD`: `if (!ata_powered && ata_disk_isssd()) … ata_power_up()`
  - `ata_keeps_power()`: `ata_powered && ata_disk_isssd() && is_backlight_on(true) && !ata_sleep_asked`
- **Proposal:**
  - Measure before changing anything.
  - Count wake-aheads and how many were followed by a read before the backlight went
    off, and log the count in `health.log` (one counter in the driver).
  - If most are unused, skip the wake-ahead while audio is playing from a full buffer
    (keep "keep power while lit" for reads that do happen).
  - `ipod6g`-only code; `ipodvideo` is not affected.
- **Gain:** saves one card power cycle per screen wake plus card idle current while lit.
- **Risk:** the first read after a wake waits about 330 ms again (the reason for the
  feature).
- **How to measure:**
  - The proposed counter in `health.log`.
  - `battery_bench` runs of a few hours with the same playlist and a timer that lights
    the screen once a minute, with `HAVE_RW_ATA_FLASH_KEEPS_POWER` on and off.
  - Debug menu → Disk info / ATA state to see power state.
- **Confidence:** high on the mechanism; low on the battery cost (iFlash idle current unknown).
- **Status:** open

### PERF-08: Clock-policy ideas (findings only, not to be implemented without measurement and approval)

- **Area:** perf
- **File:** `firmware/target/arm/s5l8702/system-s5l8702.c:108-124`, `:271-288`;
  `system-target.h` (`CPUFREQ_*`)
- **Severity:** low
- **Scenario and ideas:**
  1. **24/96 FLAC with EQ may not fit 54 MHz.** The figure in `374f7c0334` is about
     27 MHz decode for 24/96 on an ARM926 (Clip+). Add `resample_hermite` (96k→48k with the
     playback frequency on auto, since `HW_SAMPR_CAPS` stops at 48 kHz; 88.2k→44.1k likewise), 10 EQ bands at the output rate, ReplayGain
     and dither, and the total may exceed 54 MHz. The codec would then keep triggering
     `trigger_cpu_boost()` through `pcmbuf.c:578` and run at 216 MHz with high core
     voltage for much of the track. This is a hypothesis; I could not measure it. The
     library has about 160 24/96 files and about 400 24/44.1.
  2. **Use 108 MHz as a "medium" level** instead of only as a transition step. It is
     not above the maximum, and HClk 108 is what boost already uses, so the SDRAM and
     LCD timing is proven. But it implies running 108 MHz CClk at the low core voltage,
     or a third voltage: **a PMU/voltage change, so a finding only.** The risk is
     instability at low voltage. It needs the voltage table from Apple's firmware or
     measurement.
  3. **An idle level below 54 MHz:** HClk drives the SDRAM refresh, LCD, ATA and timer
     clocks. Lowering it changes SDRAM timing (hard rule), halves the LCD rate again
     (10 fps), and risks ATA/USB timing. **Not recommended.**
- **Gain:** possibly noticeable battery for hi-res playback (1); none proven.
- **Risk:** see each item; (2) and (3) touch PMU/SDRAM territory.
- **How to measure (for 1):** Debug menu → CPU frequency (current frequency and boost
  counter) while playing a 24/96 file with the EQ on, then off, screen dark for a minute
  and then lit. `test_codec` "Speed test with DSP" gives the MHz needed. `battery_bench`
  on 24/96 versus 16/44.1.
- **Confidence:** low (1 is a hypothesis; 2 and 3 are ideas outside the hard rules).
- **Status:** open

---

## Measurement tools

- Built today: `battery_bench.rock`; the debug menu (CPU frequency and boost counter,
  buffering, disk info); `health.log`; pictureflow's "Display FPS" setting (`pictureflow.c:5842`).
- **Not built:** `test_codec`, `test_fps`, `test_core_jpeg`, `test_resize`, `test_cyc`,
  `test_boost`, `test_mem`. They need `HAVE_TEST_PLUGINS` (`apps/plugins/SOURCES:215`),
  which is an "advanced" build: `../tools/configure --target=ipod6g --type=a`, then
  enable test plugins. That would be a separate folder such as
  `build-review-performance-adv`. I did not build it.
  - Installing these plugins on the iPod is the user's decision. Copying only the
    `.rock` files into `.rockbox/rocks/apps/` of the matching build is enough.
- **Per-thread boost accounting** (`HAVE_CPU_TIME`, `firmware/export/cpu_time.h:28`):
  it only exists on PP502x, and `cpu_time_clock()` is called only from
  `system-pp502x.c:373`. PORTING (`PORTING.md:162`) deferred "CPU-Zeit" as "PortalPlayer-spezifisch". The code is
  generic, though; on S5L8702 it would only need a clock mapping (216/108/54) and the
  call in `set_cpu_frequency()`. It would make a stuck boost visible in `health.log`.
  This is a measurement aid, not a failure.

## Checked and fine

- **Boost pairing:** I followed every `cpu_boost(true)` in `apps/`, `apps/gui/` and
  `firmware/`, and the early `return`/`goto` paths my scan flagged:
  - `playlist.c` `out:`, `out_nolock:` and `error:` labels
  - `tagcache.c` scan abort and `commit`
  - `cover_palette.c` `found:`
  - `itunesdb.c` `db_load()` (undone in `db_unload()`)

  They all reach `cpu_boost(false)`. Others:
  - Pictureflow holds at most one boost (`pf_boost()`), releases it in `cleanup()`, and
    is unboosted with the screen dark (log: "975 s, 80 MHz its own 5.7 s").
  - `resize_on_load()` is paired.
  - `button_queue.c` GUI boost runs in thread context with a 1 s timeout.
  - `buffering.c` / `codec_thread.c` / `pcmbuf.c` triggers are cancelled when idle or
    full.
  - The composite-out bus boost (`videoout-6g.c:152`) is only taken while a TV layer is
    shown.
  - No permanent boost found.
- **Idle:** `core_sleep()` is `mcr p15,0,r0,c7,c0,4` (wfi) for S5L8702.
- **No dual-core leftovers:** these are all under `NUM_CORES > 1`, so not compiled on
  `ipod6g`:
  - `PF_COP_FROM`/`PF_SHOW_ON_COP` in pictureflow
  - `PAN_ON_COP` in `menu_cover.c`
  - the `commit_dcache()` in `thread.c:1313`
  - `codec_cop.c`

  The remaining whole-cache maintenance on `ipod6g` is `commit_dcache()` per LCD update
  (test-and-clean, cost proportional to dirty lines, at most 16 KB) and USB
  (`usb_storage.c:699`). `usb-designware.c` uses range operations on S5L8702. Uncached
  aliases are used only for USB CBW/iAP buffers.
- **ARMv5 paths:**
  - FLAC uses the classic-ARM assembly (Rice, LPC 32/64, decorrelation; `CPU_ARM_CLASSIC`).
  - DSP uses `dsp_arm.S` (`filter_process` with RockWheel's two-sample/peak form,
    `sample_output_dither_channel` for `ARM_ARCH < 6`, `resample_hermite`,
    `crossfeed_process`, `pga_process`).
  - The JPEG IDCT uses the `ARM_ARCH > 4` (ARMv5) branches of `jpeg_idct_arm.S`.
  - Pictureflow uses `__builtin_clz` for `ARM_ARCH > 4`.
  - The RockWheel ARM7TDMI-written libmad/libfaad paths (`FPM_ARM`, `CPU_ARM_CLASSIC`)
    are valid on ARMv5. The compiler emits `smlawb/t` for libmad.
  - Nothing falls back to generic C for lack of an ARMv5 branch, except PERF-05.
- **Cache alignment:** `lcd_dblbuf`, `tint_low`, `turn_tile`, the strips and the
  DMA/USB buffers are `CACHEALIGN_ATTR`. Buffering storage-aligns file data
  (`buffering.c:1186`, `:1359`), so the FAT bounce buffer (`fat.c:3141`) is not used
  for audio refills.
- **LCD:** Cover Flow is at the LCD bus limit (about 24 ms per full frame boosted; the
  log shows a 25 ms longest frame). The pipeline overlaps rendering with DMA. Night
  Shift's table (`tint_low`, 4 KB) fits the D-cache.
  - A second DMA buffer (Mainline `9ff11fe357`, deferred in PORTING until measured)
    would only take the copy off the critical path. I estimate about 2-4 ms of a 24-27 ms
    frame (+10-15 % fps at most, more with Night Shift on).
  - Measure it with pictureflow's "Display FPS" while spinning, Night Shift on and off,
    or with `test_fps` (advanced build).
  - Cover Flow redraws the whole screen each frame; I found no static band large enough
    to make partial updates worthwhile.
- **Buffering and storage:**
  - Refills read in 32 KB chunks (`BUFFERING_DEFAULT_FILECHUNK`) and are boosted (`buffering.c:775`).
  - After a full refill `storage_sleep()` puts the card to sleep about 0.2 s later when
    the screen is dark.
  - With about 50 MB of audio buffer the card wakes about every 7 min (16/44.1 FLAC) or
    about every 2 min (24/96).
  - Larger chunks would save perhaps 0.1-0.3 s of card-on time per refill (estimate),
    which is not worth the latency.
  - The spindown setting (default 5 s) only matters with the screen lit (PERF-07).
- **Memory split** for 64 MB is sensible (see the hardware facts above). The audio
  buffer gets 56.4 MB of address space and 49.9 MB in use. The dircache is 680 KB for
  13k entries.
- **Pictureflow at rest with the screen dark** wakes 16 times a second (`HZ/16` action
  timeout) at 54 MHz. I estimate well under 1 % CPU, which is negligible.
- **IRAM1** is gated off; there is no IRAM overflow in any built codec (largest: AAC,
  1,976 B free).
