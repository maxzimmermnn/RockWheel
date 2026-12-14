## lcd (F-11, PERF-03) -> c9b483aa92, 150189b743
- F-11: cherry-pick bae8e18e1a clean, only lcd_powersave(). Unbounded LCD_STATUS spins remain (upstream too).
- PERF-03: LCD DMA callback releases semaphore; wait with semaphore_wait(HZ/10) only in thread context with IRQs on, fallback poll; lcd_powersave polls; bootloader unchanged. IRAM +110 B (_iramend 0x28ec).
- Builds: ipod6g 0 warn, ipodvideo 0 warn (driver not compiled there), sim ok.
- Device: Cover Flow Display FPS unchanged (~42/21); if callback never fires -> fps ~10 (go/no-go). Hold/wake, LCD sleep/wake, shutdown with LCD asleep, panic screen, USB screen, composite out, mpegplayer.
## storage-usb (F-01, F-07)
- F-01: hand port 94313491ab; ata_flush_cache returns rc, waits 3 s, checks ERR/DF after FLUSH (risk: if iFlash bridge reports ERR on FLUSH -> every SYNC/eject fails, card never powers down, shutdown 20 s); ata_flush returns result; ata_sleepnow keeps power on failed flush + ata_set_active; keep-power sets ata_kept only on success; START STOP UNIT uses flush_drive() result. Failing flush at shutdown: retried ~1/s until 20 s forced off. Other storage_flush callers ignore result (worst case wait 6 s instead of 2).
- F-07: 81703b36b2 (100us waits), DesignWare usb_drv_reset_endpoint from 3cdb800efe, new USB_HAS_RESET_ENDPOINT in config.h (ARC + DesignWare), guard changed; ipodvideo usb_storage.o byte-identical after F-07. ipodvideo behaviour change only: eject fails if flush fails (drivers/ata.c result no longer ignored).
- Device: normal eject/sync/power-down/shutdown (ERR/DF check!), 1-2 GB copy SHA-1, shutdown after big copy lit/dark; F-07 via Linux sg_reset during dd (optional).
## vorbis (PERF-01) -> integrated
- read() per FLAC mean 1309 -> 95 (4098 library FLACs), lseek 47.6 -> 1.3. Uses id3->path as scratch. Ogg/Opus via file_read_chunk stops at page end.
- Differential harness identical on 4098 library FLACs, 8 fixtures, 6401 generated; fuzz flac 600 s, ogg/opus 300 s each, diff fuzzer 900 s, 0 crashes. tests check: only the 4 known red.
- Harness copied to review/repro/F-13 (uncommitted yet).
- Open: pre-existing bug: last comment with value exactly 260 bytes -> zero-byte skip fails, read_vorbis_tags returns 0, later blocks (PICTURE) skipped. Small separate fix possible.
- Device: time Updating Library; embedded FLAC cover, LYRICS, CUESHEET still shown.
## playback (F-12) -> integrated, 3 commits
- effd6cedf6 + ec31d1cf1a hand merged; plus RockWheel audio_on_skip(): id3 lookup after playlist_peek.
- Host harness (buffering.c real): id3 moved in 132/133 layouts before, 0 after. Sim sessions clean, tests check: only 4 known red. Builds 0 warn.
- Device: fast skipping, seek, auto-advance with sample-rate changes.
## flac-iram (PERF-05, PERF-06) -> integrated
- PERF-05: FLAC_LPC32_NARROW_ASM for ARM_ARCH>=5 (FLAC_NO_LPC32_NARROW_ASM to disable). Unicorn ARM926 emulation: 9 files (ffmpeg high order, flac -8 -p, 24-bit, clipped) + 6 corrupted, base vs new bit-identical and = flac -d; kernel ran on 35-41% of wide subframes; 30096 random kernel calls vs int64 ref ok.
- PERF-06: FLAC rice + decorrelators + decode_subframe_fixed (new ICODE_ATTR_FLAC_LARGE_IRAM) + dsp filter_process/dither to IRAM on CPU_S5L87XX. Core IRAM free 4792 -> 3160 B; FLAC codec 8184 -> 6440; AAC unchanged 1952.
- ipodvideo: all lib/rbcodec objects byte-identical; elf disasm identical.
- Device: test_codec speed test (with/without narrow asm), speed test with DSP + EQ; revert PERF-06 if no gain. Other S5L87xx targets (nano2g/3g/4g) not built.
## cover-guards (F-26, F-28) -> integrated
- F-26: path give-up saved at once with SONG_GIVEN_UP flag (0x10); ring of 16 crc/adler/size given up; seeded from flagged records at songs_work_load; Finder path too. Sim: before 6/6 crash boots, after 2 crash boots then all 3 tracks given up; 4th track same picture 0 crashes; control clean.
- F-28: covers.mak marker {album,tries}, 2nd strike COVER_BAD + health note; keep list. Sim: before 3/3 crash, after 2 then ok. ipodvideo unchanged (string absent).
- Open: ipodcolor Finder: give-ups only at finder_work_end, A,A,B loop possible with two different crashing pictures (compile-checked only). >16 pictures -> 2 crashes again (bounded). Given-up stay "?" until file changes.
- Device: marker and covers_save on card before decode (real FAT).
- nano2g check (review-fixes tip): all codecs incl. flac/aac link (IRAM fits). Core fails for pre-existing RockWheel reasons: pictureflow "#error track panel must be square", button-clickwheel.c undefined button_dark_wheel. Not caused by review-fixes; nano targets not supported by RockWheel.
## g1 (13 commits) -> integrated
- F-08 harness: old ~170k neg memchr/seed, new 0. F-02 mutex only (no runtime repro). F-04/F-05 under HAVE_RW_ATA_FLASH_KEEPS_POWER && !SIMULATOR. F-06 NIGHT_OLD_DB_MAX 12 under CS42L55 (sim before/after shown). F-24 sim: before boot wrote night volume 11; after no config written. F-14 HAVE_RW_DECODE_LIGHT_FOR_UI in ipodvideo.h, ipodcolor.h. F-10 warble ASan: 3b1f381c75 alone 4 files fail; with back-off all end. F-17 hand-applied CPU_PP.
- ipodvideo byte-identical: settings_list.o, pcmbuf.o, button-clickwheel.o. Behaviour change on Video (real bugfixes): F-08, F-09, F-10, F-16.
- F-24 side effect: configs that already saved "night volume: 11" (from the bug) keep 95 % until set again.
- Device: F-02, F-04 low-batt warning backlight on, F-05 shutoff ~1 s, F-14 Cover Flow fps with heavy EQ, F-15 start/resume/rate change, F-16, F-17 wheel.
- PORTING: f6e8606c6f "Bewusst nicht umgesetzt" partly outdated (mutex in).
## journal (F-03) -> integrated
- remove-then-rename per file; journal stores new commitid + sizes (480 B, static assert <=512); check after swap and at boot recovery; mismatch -> commit_drop() (like Initialize Now) + health note "library commit: a file lost to a cut..."; ipod6g rebuilds same boot. Old journals by length: build-phase undone, swap-phase dropped.
- fstest scenarios db-swap, db-swap-boot, db-swap-old committed; 6g/512/4096-BPB + default 32/32 clean; control rename-over fails test.
- Costs: drop loses play counts/ratings. Not tested: old-format build-phase journal.
- Device: after update no database_journal.tcd / *.new in .rockbox; no "lost to a cut" in health.log.
- file_write.c: no change needed.
## jpeg (F-25, F-27, check-jpeg, PERF-04 a/b/c) -> integrated; conflict in library_playlists.c (F-28 marker vs. decode-times block) resolved keeping both
- F-25: fix B + table bound + no OOB pointer in store_row_jpeg. ac_select.jpg SEGV -> rc ok. 132 valid JPEGs identical.
- F-27: check before status<0 return; 3 repros (incl. new sof_bad_prec.jpg) NULL read -> rc -16.
- tests/jpeg check-jpeg: 52 checks; fails at commit before each fix.
- PERF-04a HAVE_RW_COVER_DECODE_TIMES: health.log lines with MHz, markers/rows/scaler/other threads/yields; rb->img_times (API size changes -> version changes automatically). Playlists first 4 per boot.
- PERF-04b HAVE_RW_IMAGE_YIELD_GAP: yield every 4 ms (was per MCU: 661 yields per cover).
- PERF-04c -O2 for core jpeg_load.o/resize.o on ipod6g: +3.2 KB; host -26% (gcc).
- Device: compare covers lines; Cover Flow responsiveness during Updating Library (4 ms gap).
## Final checks
- list.c fix 0ee2d07120 (ASan stack-use-after-scope, pre-existing RockWheel list_draw).
- Per-commit builds: all 36 commits ipod6g/ipodvideo rc=0 warn=0 (percommit-1/2.log + tip).
- tests check (tip): only 4 known red; covers 148383, jpeg 52, wheel 3163527, codecs 17, file_write 250556 ... all 0 failed.
- ASan sim (tip): s0/s1 first boot library update 10046 songs, 11 covers decoded; s3 Cover Flow; s4 album playback/skips (shuffle) + clock plugin; s5 Songs list + broken MP3 playback: only jpeg_load.c:2048 shift (known benign). s5 before list fix: ASan stack-use-after-scope list.c -> fixed, rerun clean.
- ipodvideo objects vs build-review-ipodvideo (4eb74aa285): 1771 identical, 18 differ: expected shared fixes debug_menu(F-16), gui/bitmap/list(list fix), itunesdb(F-26), night_mode(F-24, same behaviour), playback(F-12), playlist(F-09), jpeg_load + pluginlib_jpeg_mem(F-25/F-27), tagcache + plugins/tagcache(F-03), dircache(F-08), usb_storage(F-01 eject), flac.o(F-10), vorbis(PERF-01+260); version.o/panic.o (commit hash), quake host*.o (__DATE__/__TIME__).
- Fuzz re-run on tip (10 min each): fuzz_metadata_all 12.4 M runs clean, fuzz_lyrics 19.7 M clean; fuzz_jpeg found within seconds UBSan index 14 of dc_derived_tbls[2] in store_row_jpeg (pointer only, PROG_COEFS never reads it) — pre-existing (same on ipod6g base). Fixed d5b0b8fdc5 + tests/jpeg/files/prog_bad_dc_select.jpg. fuzz stubs.c: weak current_tick.
## F-01 follow-up d3ec61d567 (review findings 1, 3)
- ERR/DF refusal = done (health_note, STANDBY+poweroff, SYNC/eject GOOD on 6g); only timeout fails; flush retried HZ later, 3 tries, own tick (no ata_set_active, idle poweroff ok); shutdown worst ~14-17 s for no answer. Eject flush check under HAVE_RW_USB_EJECT_CHECKS_FLUSH (ipod6g); ipodvideo usb_storage.o byte-identical to pre-bdd0f3c9b1. Bootloader builds.
- Device: health.log "FLUSH CACHE refused"/"got no answer"; idle power-off paused.
## F-03 follow-up e91495a4b0 (review findings 2, 4)
- swap remove/rename failure keeps journal, ready=false, swap_pending blocks opens; failure before anything touched -> commit_undo (old db kept); drop only if verify fails after full pass. Initialize Now discards waiting swap. swap_pending also during swap -> no ready=false from lookups.
- fstest: db-fail 25 failures: old 1, new 24, dropped/mixed 0; db-fail-again same; db-swap-undo clean; control d39ec39bf3 BAD (24/25 dropped).
