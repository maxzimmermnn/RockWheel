# Review agent `upstream-fixes`: Rockbox master since `f3ffe789ef`

Range: `f3ffe789ef..rockbox/master` (`39dfbc021c`, fetched 2026-12-14), limited to commits that
touch a file in `review/scope-all-files.txt`: **332 commits**.

- 83 of them are patch-id equal to a commit already on `ipod6g` (`git cherry ipod6g rockbox/master
  f3ffe789ef`): 7 are the `-x` cherry-picks of the port, 76 came in with RockWheel
  (`upstream/main`), many of them RockWheel's own changes that were later upstreamed.
- `a7b0b2624c` (progressive JPEG 1/8) is on `ipod6g` as `a7e71022fa`, with a conflict resolved by
  hand, so it is not patch-id equal.
- 248 remain. Each one was cherry-picked on its own (`--no-commit`) onto `ipod6g` in a throwaway
  worktree: 89 apply cleanly, 159 conflict. Appendix A classifies all 248, and Appendix B lists the
  84 already taken.
- Also taken by hand without being patch-id equal: `7b7a2dde98` and `a9319e71c4` (FLAC hardening and
  resync, in RockWheel `1905e2c176`), plus several fixes RockWheel made in its own form
  (`f3999061ff`, `11c4f68656`, `abb5a98c3a`, `a332000a74`, `13a0ac9a81`, `bfea54e083`, `2f748e655b`,
  `4a66a0ac85`, `4fb20b03d4`). These are marked "superseded" or "already fixed" in Appendix A.

**"Applies cleanly" does not mean "correct" here.** RockWheel rewrote large parts of
`tagcache.c`, `playback.c` and `usb_storage.c`, and git sometimes lands a hunk in the wrong
function. Three of the 89 clean picks must **not** be taken:

- `11c4f68656`: RockWheel already unlocks in the caller. The hunk lands in
  `command_queue_write()` and would unlock twice.
- `1c1bd84975`: it references `last_folder_aa_hid`, which RockWheel's playback does not have. It
  would not build.
- `1f9487aa15`: RockWheel already has the `SCSI_SYNCHRONIZE_CACHE_*` cases. The pick would
  duplicate the case labels.

For every pick proposed below, I checked where its hunk lands in the staged diff.

**Build check.** All proposed picks were stacked in the scratch worktree in one go:
UP-01 to UP-06 and UP-08 to UP-10 (UP-06 including the guard change, the DesignWare driver part
of `3cdb800efe` and `81703b36b2`), the four GPT commits from the Notes, and `cd0fa0a571`,
`d218fa335e`. UP-07 is not in the stack: its commits conflict and need a hand port.
- The `ipod6g` device build (`--type=n`) finished with 0 warnings and 0 errors.
- The same patch in a second throwaway worktree, built for `ipodvideo`, also finished without
  warnings. `usb_storage.o` is byte-identical to `build-review-ipodvideo`. `disk.o` differs, as
  expected from the GPT commits.

The combined patch is in
`/private/tmp/claude-501/s/112905695196/scratchpad/upstream-fixes/candidate-fixes.patch`. Nothing
was tested on hardware or in the simulator.

## Findings

### UP-01: ipod6g ATA sleep cuts power to the card when the cache flush has not finished

- **Area:** upstream
- **File:** firmware/target/arm/s5l8702/ipod6g/storage_ata-6g.c:1089-1167 (`ata_flush_cache`,
  `ata_flush`, `ata_sleepnow`), :1332-1344 (RockWheel's `Q_STORAGE_SLEEPNOW` branch).
  Upstream: `94313491ab`.
- **Severity:** high (confidence: medium)
- **Scenario:**
  1. Something leaves data in the drive's write cache: a large write (a database commit after a
     sync, cover files, `health.log`) or the end of a USB sync with write-behind.
  2. The idle timer fires `Q_STORAGE_SLEEPNOW`. When the screen is dark (the normal case after an
     idle period), this goes to `ata_sleepnow()`. Shutdown takes the same path through
     `storage_spindown(1)`.
  3. `ata_flush_cache()` waits at most 1 s (`ata_wait_for_rdy(1000000)`) and ignores the timeout.
  4. `STANDBY IMMEDIATE` is written to the command register while the drive may still be busy,
     again with a 1 s wait whose result is ignored.
  5. `ata_power_down()` cuts power.

  If the microSD behind the iFlash needs more than 1 s to write back, the cached data is lost.
  That can leave a torn FAT, a torn directory entry or a torn database file on the 512 GB card.
  A slow flush is plausible after many small writes (garbage collection on a nearly full card).
  The upstream commit was written for exactly this device.
- **Evidence:**
  - Current code: `ata_flush_cache()` is `static void`. `ata_flush()` always `return 0;`.
  - `ata_sleepnow()` calls `ata_flush_cache();` and then powers down unconditionally.
  - Collision with RockWheel: RockWheel's SYNCHRONIZE CACHE and deferred write error path
    (`af3c4ead01`, `flush_drive()` in `usb_storage.c:1083`) relies on `storage_flush()` returning
    a failure. On `ipod6g` it never sees one, because `ata_flush()` always returns 0. The pick
    makes that path work on the Classic too.
  - Who reads the new result: only `flush_drive()` (SYNCHRONIZE CACHE, `usb_storage.c:1477`).
    A flush that times out after 3 s per step then answers macOS with MEDIUM ERROR / WRITE
    ERROR, where it reported GOOD before. The database's `scan_sync()` (`tagcache.c:869`),
    `shutdown_hw()` and ROLO call `storage_flush()` and ignore its result, so no commit aborts or
    retries.
  - Evidence against frequent occurrence: after write-behind, 2022 files were verified by SHA-1
    on the device (PORTING.md, 2026-12-04), and no corruption has been reported since. The trigger
    is therefore a slow flush, not every sleep. "High" rates the effect, not the frequency.
  - `94313491ab` applies cleanly. The hunks land in `ata_flush_cache`/`ata_flush`/`ata_sleepnow`
    (checked), and the result builds.
  - Confidence depends on `canflush`: if the iFlash's IDENTIFY words 80/83 report no FLUSH
    CACHE, the flush is skipped and only the STANDBY timing part applies. Not verified on the
    device.
- **Proposal:**
  - Cherry-pick `94313491ab`. It returns an error per step, allows 3 s per step on PATA, and keeps
    the drive powered and retries later when the flush fails.
  - Also make RockWheel's `HAVE_RW_ATA_FLASH_KEEPS_POWER` branch in `ata_event()` check the
    result. It now ignores the new return value and sets `ata_kept = true` even when the flush
    failed. On failure it should call `ata_set_active()` (retry) instead of marking the drive
    kept.
  - Accepted trade-off: when a flush fails for good at shutdown, `shutdown_hw()` waits for the
    20 s forced power-off again, the delay PORTING.md just removed for the normal case. That is
    better than cutting power with dirty data.
  - `ipodvideo` is not affected (different driver).
- **Status:** open

### UP-02: dircache `alloc_name()` reads and writes past the name area

- **Area:** upstream
- **File:** firmware/common/dircache.c:783-800 (`alloc_name`). Upstream: `cb8d42cf9c`.
- **Severity:** medium (confidence: medium that the bug triggers in use, high that it is present)
- **Scenario:**
  1. After the dircache is built, files are deleted or renamed. RockWheel does this all the time:
     playlist index `.tag` files, cover caches, database temp files, `health.log`. Each one
     frees name bytes (0xff gaps).
  2. A file is then created or renamed while the gaps are too short. `alloc_name()` scans for a
     free run.
  3. When a candidate run near the end of the names is too short, `p += size` moves `p` past
     `end`. The next `memchr(p, 0xff, end - p)` gets a negative length cast to a huge `size_t`
     and reads on beyond the dircache buffer.
  4. The fit check also tests the old `p`, so a short run at the very end can be "allocated"
     across `bufend`.
  5. The new name is then written over whatever buflib block follows. Cover bitmaps and
     RGB565 white pixels (0xffff) are good 0xff runs. The result is silent memory corruption or
     a data abort when the scan runs off mapped RAM.

  The upstream reproduction faulted in 16 of 16 runs (playlist edits plus saves, 8 MB emulator).
  On this device the trigger needs a fragmented name area with a short gap near the scan end.
  That is rarer, but it grows with uptime between dircache rebuilds.
- **Evidence:**
  - Line 785: `if ((size_t)(bufend - p) >= size && (p = memchr(p, 0xff, end - p)))`, identical
    to the code the upstream fix replaces.
  - RockWheel's `namesgap` change (line 772) only skips repeat scans. It does not bound this
    one.
  - The pick applies cleanly into `alloc_name` (checked) and builds.
- **Proposal:**
  - Cherry-pick `cb8d42cf9c` (3 lines). Low risk.
  - `ipodvideo` uses the same file, so it gets the same fix; there is no other behaviour change.
- **Status:** open

### UP-03: "Shuffle Songs" near the end of a track can panic with a division by zero

- **Area:** upstream
- **File:** apps/playlist.c:1494-1497 (`add_track_to_playlist_unlocked`, case
  `PLAYLIST_INSERT_LAST_SHUFFLED`), apps/onplay.c:2786 and 265-280. Upstream: `e9d0a21605`.
- **Severity:** medium (confidence: medium-high)
- **Scenario:**
  1. Music plays. The user picks RockWheel's "Shuffle Songs" (`ONPLAY_CUSTOMACTION_SHUFFLE_SONGS`
     → `add_to_playlist(&addtopl_replace_shuffled)`).
  2. `playlist_remove_all_tracks()` keeps only the playing track, queued (`amount = 1`).
     `playlist_set_last_shuffled_start()` sets `last_shuffled_start = 1`.
  3. The database search for all songs runs before the first insert.
  4. If the playing track ends in that window, `playlist_next()` removes the queued track and
     `amount` becomes 0.
  5. The first insert computes `rand() % (0 - 1 + 1)`, a division by zero, and the player
     panics.

  The window is short, but it grows with the library (4000 songs now, more planned) and it is
  hit by a normal menu action.
- **Evidence:**
  - Line 1497: `rand() % (playlist_end - playlist->last_shuffled_start + 1)` with no clamp.
  - The upstream emulator run panicked in 4 of 80 runs.
  - The pick applies cleanly into the right function (checked) and builds.
- **Proposal:** Cherry-pick `e9d0a21605` (clamp `last_shuffled_start`). `ipodvideo` uses the same
  code.
- **Status:** open

### UP-04: Seeking a FLAC to its end jumps back into the middle of the track

- **Area:** upstream
- **File:** lib/rbcodec/codecs/flac.c:428-485 (`flac_seek`). Upstream: `3b1f381c75`.
- **Severity:** medium (confidence: high that the code path exists; the observed effect is from
  the upstream test)
- **Scenario:**
  1. The user holds fast-forward to the end of a FLAC track. The WPS caps the seek at the track
     length, so the codec is asked for the sample after the last one.
  2. `flac_seek()` narrows its bounds until `lower_bound_sample >= upper_bound_sample` and
     returns false, without seeking back to `orig_pos` as its other failure paths do.
  3. The codec reports the requested time and decodes on from wherever the search last read.
  4. Playback jumps back to somewhere in the middle of the track instead of ending it.

  Upstream measured jumps back of 0.3-13.6 s on a 16 s track. FLAC is almost the whole library.
- **Evidence:**
  - RockWheel's `flac_seek()` (`1905e2c176`) has neither the clamp nor the `seek_buffer(orig_pos)`
    on the bounds-meet return.
  - The pick applies cleanly into `flac_seek` (checked) and builds.
- **Proposal:** Cherry-pick `3b1f381c75` (6 lines). Codec only, same for `ipodvideo`.
- **Status:** open

### UP-05: Idle or battery shutdown after LCD sleep touches the gated LCD controller

- **Area:** upstream
- **File:** firmware/target/arm/s5l8702/lcd-s5l8702.c:651-674 (`lcd_powersave`, `lcd_shutdown`).
  Upstream: `bae8e18e1a`.
- **Severity:** medium (confidence: medium; the effect on the S5L8702 depends on what
  `LCD_STATUS` reads while its clock is gated)
- **Scenario:**
  1. With the default "LCD sleep after backlight off" of 30 s (`settings_list.c:2696`), the LCD
     sleeps through `lcd_sleep()`. That runs the sleep sequence and gates the LCD clock
     (`lcd_target_enable_clocks(false)`).
  2. Idle power-off or a low-battery shutdown then runs `shutdown_hw()` → `lcd_shutdown()` →
     `lcd_powersave()`.
  3. `lcd_powersave()` again calls `s5l_lcd_set_command_mode()` and `lcd_run_seq()`. These spin
     on `while (!(LCD_STATUS & 0x2));` and `while (LCD_STATUS & 0x10);` against a controller
     whose clock is off.
  4. If the status never becomes ready, the main thread spins without yielding.

  Upstream says shutdown then waits for the power-thread fallback. On a cooperative scheduler a
  spin without yield may also stall that thread. The display is dark, so to the user the iPod
  looks off while it drains the battery. Storage is already spun down at this point (`shutdown_hw`
  order), so no data is lost.
- **Evidence:**
  - `lcd_powersave()` has no `lcd_ispowered` check.
  - RockWheel's LCD hooks do not touch this function. The pick applies cleanly and builds.
- **Proposal:**
  - Cherry-pick `bae8e18e1a`: return early when `!lcd_ispowered`, under the mutex.
  - Only the s5l8702 LCD driver changes; `ipodvideo` is not affected.
  - Check on the device: idle power-off with a dark screen, and time it.
- **Status:** open

### UP-06: A USB Bulk-Only reset during a transfer leaves the Classic deaf until replug

- **Area:** upstream
- **File:** firmware/usbstack/usb_storage.c:1046-1072 (`USB_BULK_RESET_REQUEST`),
  firmware/drivers/usb-designware.c (no `usb_drv_reset_endpoint`). Upstream: `3cdb800efe`; the
  config part of `1924c821fc`.
- **Severity:** medium (confidence: medium on the effect, low on how often macOS resets)
- **Scenario:**
  1. During a Crate copy, macOS times out a command. Causes include a microSD stall during
     garbage collection, or an ATA retry with the 2 s timeouts.
  2. macOS sends a Bulk-Only Mass Storage Reset, then CLEAR_FEATURE(HALT) on both pipes and a
     new CBW.
  3. RockWheel's reset recovery (flush both bulk endpoints, re-arm the CBW receive, give back
     the write-behind slot) is compiled only under `#if CONFIG_USBOTG == USBOTG_ARC` (the Video).
     On the Classic's DesignWare controller only the `#else` branch runs, which re-arms the CBW
     only in `WAITING_FOR_STORAGE`.
  4. During a WRITE data stage, EP_OUT stays armed for the write slot. The next CBW lands in
     the write-behind slot as data, and the device takes no further command until replugged.
     During a READ, the stale IN chunk is taken as the CSW.

  The host reports I/O errors and the copy fails. The `slots_free` accounting of write-behind
  can also lose a slot.
- **Evidence:**
  - Line 1048: `#if CONFIG_USBOTG == USBOTG_ARC`.
  - `usb_drv_reset_endpoint()` exists only in `usb-drv-arc.c` and `isp1583.c` in this tree.
  - `3cdb800efe` adds it for DesignWare (flush without completion, toggle and halt kept). Its
    `config.h` hunk conflicts only because the `USB_HAS_RESET_ENDPOINT` block from `1924c821fc`
    is missing.
- **Proposal:**
  - Take the driver part of `3cdb800efe` (`usb_drv_reset_endpoint()` in `usb-designware.c`).
  - Add `USB_HAS_RESET_ENDPOINT` to `config.h` for ARC and DesignWare.
  - Change RockWheel's guard to `#ifdef USB_HAS_RESET_ENDPOINT`. That keeps the write-behind
    `slots_free` release inside the branch.
  - Does the Classic lose its current `#else` case (re-arming the CBW receive in
    `WAITING_FOR_STORAGE`)? No. The new branch is gated by `receiving_commands()`
    (`usb_storage.c:707`), which tests only that the connection has its buffer
    (`usb_handle > 0`), not the state. While configured it flushes both endpoints and re-arms
    the CBW receive in every state, `WAITING_FOR_STORAGE` included.
  - **`81703b36b2` is a required part of this fix.** The new `usb_drv_reset_endpoint()` calls
    `usb_dw_flush_endpoint()`, whose endpoint-disable wait panics after 50 µs. Before, that wait
    was only reached when aborting transfers. With this change it runs at every Bulk-Only reset,
    in the middle of a copy. `81703b36b2` raises the wait to 100 µs, as Linux dwc2 does. Without
    it, "deaf until replug" could become a panic.
  - Done in the scratch worktree: builds without warnings.
  - `ipodvideo` (ARC) compiles the same code as before: `usb_storage.o` is byte-identical.
  - Needs a hardware test: a copy, plus a forced reset (for example `usbreset`-style tools on
    Linux) during a write.
- **Status:** open

### UP-07: The track's id3 can move while playback still uses a pointer to it

- **Area:** upstream
- **File:** apps/playback.c:2684-2790 (`audio_finish_load_track`), :3171-3255
  (`audio_finalise_track_change`). Upstream: `effd6cedf6`, `ec31d1cf1a`.
- **Severity:** medium (confidence: plausible; the upstream repro was on 8 MB, and moves are
  rarer with this device's ~50 MB buffer)
- **Scenario:**
  - In `audio_finish_load_track()`, `track_id3 = bufgetid3(infop->id3_hid)` is taken unpinned.
    `itunesdb_set_track_gain()`, the album-art lookup (`audio_find_albumart`, file I/O and
    yields), cuesheet/chapter loading and `audio_load_albumart()` then follow.
    `shrink_handle()` on the buffering thread can move the id3 handle meanwhile. The art lookup
    and cuesheet then read a stale copy. Upstream saw a crash in `search_albumart_files()` and
    tracks without their cuesheet.
  - In `audio_finalise_track_change()`, `track_id3` is fetched before `id3_mutex_lock()`. If the
    lock waits and the handle moves, `id3_write(PLAYING_ID3, track_id3)` copies garbage into the
    playing id3. That leads to a data abort on its first use.
  - `audio_auto_change_frequency(track_id3, true)` also runs after the unlock, with the same
    stale pointer.

  Large 24/96 FLACs force rebuffering more often than 16/44 files, which makes handle moves more
  likely than on a CD-only library.
- **Evidence:** RockWheel's `playback.c` has neither the `buf_pin_handle(infop->id3_hid, …)`
  around the load nor the late `bufgetid3()`. Both upstream commits conflict
  (RockWheel's chapters, `ipod_art` and ReplayGain changes), so this needs a hand port.
- **Proposal:** Port both by hand:
  - pin the id3 handle from the `bufgetid3()` in `audio_finish_load_track()` to its exit labels;
  - in `audio_finalise_track_change()`, keep the hid and call `bufgetid3()` after
    `id3_mutex_lock()`;
  - pass `id3_get(PLAYING_ID3)` to `audio_auto_change_frequency()`.

  The same code is in `ipodvideo`, which gets the same fix.
- **Status:** open

### UP-08: The PCM driver reports "started" for the prequeued first buffer

- **Area:** upstream
- **File:** firmware/target/arm/s5l8702/pcm-s5l8702.c:120-155 (`dma_play_callback`). Upstream:
  `0137ea5889`.
- **Severity:** low (confidence: medium)
- **Scenario:**
  1. At every playback start, resume after pause and sample-rate change, `sink_dma_start()`
     queues the first buffer. The mixer (`pcm_mixer.c:327-335`) has already prepared the second.
  2. The driver's first callback still sends `PCM_DMAST_STARTED`, so the mixer refills the
     buffer that is queued but not yet played.
  3. A few milliseconds of audio are lost or repeated, an audible tick.

  On `ipod6g`, `HAVE_PLAY_FREQ` is 48 (`HW_SAMPR_CAPS` has 44.1 and 48 kHz), and the playback
  frequency defaults to "auto". 96 kHz tracks therefore play at 48 kHz and 44.1 kHz tracks at
  44.1 kHz. Every boundary between a 24/96 album and a 16/44.1 album is a rate change and a PCM
  restart, so the tick recurs there and at every resume.
- **Evidence:**
  - The driver file is unchanged from Rockbox, so the pick applies cleanly and builds.
  - `pcm-as3525.c` and `pcm-imx233.c` already report STARTED only for buffers they fetch.
- **Proposal:** Cherry-pick `0137ea5889`. s5l8702 only; `ipodvideo` is not affected. Listen at
  resume and at a 44.1↔96 kHz change.
- **Status:** open

### UP-09: Leaving Debug > View database info without Cancel hangs the next library scan

- **Area:** upstream
- **File:** apps/debug_menu.c:2040-2049 (`dbg_tagcache_info`), apps/tagcache.c:11473. Upstream:
  `cc41dd21c1`.
- **Severity:** low (rare trigger: a debug screen)
- **Scenario:**
  1. The user opens Debug > View database info and leaves it with SELECT or the WPS key, or
     plugs in USB to sync.
  2. `tc_stat.syncscreen` stays true.
  3. The next scan ("Updating Library" after the USB sync) waits in `check_dir()`
     (`while (tc_stat.syncscreen && tc_stat.curentry != NULL)`) for a screen that is gone.
  4. The library update hangs until reboot.
- **Evidence:** `screensync_enable(false)` is called only on `ACTION_STD_CANCEL`
  (`debug_menu.c:2033`). The pick applies cleanly and builds.
- **Proposal:** Cherry-pick `cc41dd21c1`. Same for `ipodvideo`.
- **Status:** open

### UP-10: The click-wheel driver writes PortalPlayer registers on the S5L8702

- **Area:** upstream
- **File:** firmware/target/arm/ipod/button-clickwheel.c:238-245. Upstream: `437737913f`.
- **Severity:** low (confidence: low on the effect)
- **Scenario:**
  1. Any wheel packet that is neither a wheel/button packet (`…1a`) nor `…3a`/`0xFFFFFFFF`
     reaches the "opto-I2C recovery".
  2. That code runs `udelay(2000)` inside the wheel interrupt, then read-modify-writes
     `0x7000c100`/`0x7000c104`.
  3. On the S5L8702 those are PP5022 addresses. In this MMU map (`system-s5l8702.c:294-305`),
     `0x7000c100` falls in the uncached RAM alias, which maps to physical `0x3000c100`.
  4. The write is either silent into an unknown location or a bus abort (data abort panic).
     Either way it costs 2 ms with interrupts blocked.

  No such packet has been seen on the device, so the trigger is noise or a wheel controller
  hiccup.
- **Evidence:** The `#ifdef CPU_PP` guard is missing. The pick applies cleanly and builds.
- **Proposal:** Cherry-pick `437737913f`. `ipodvideo` (CPU_PP) is unchanged.
- **Status:** open

## Not findings, but for other agents

- **GPT card with 4 KB virtual sectors (note; no finding):**
  - Upstream `1e24bb882e`, `4effa76914`, `936c75e2c7` and `e97a3689c1` fix GPT parsing in
    `disk_init()` for `DEFAULT_VIRT_SECTOR_SIZE` targets. On the current code, a GPT card
    whose header sits at 4 KB LBA 1 (`try_gpt[2]`) reads its partition entries at the wrong
    512-byte LBA, and no partition is found.
  - Read errors in the GPT loop are also ignored, and the writer lock is not balanced.
  - The current card mounts, so it is not affected.
  - The installed `ipod6g` bootloader runs the same `disk.c` (`disk_mount_all()`) before
    `rockbox.ipod` loads, and the bootloader stays untouched. Taking these commits in the
    firmware alone would therefore not make a GPT card boot.
  - Advice for the user: if the card is ever reformatted in Disk Utility, choose **Master Boot
    Record**, not the default GUID Partition Map.
  - The four commits apply in sequence and build. They are harmless to take, but useful only
    together with a future bootloader.

- **Performance:**
  - `013d71d396` (yield every 1024 samples in the 64-bit LPC filter): 24-bit FLAC (the user's
    24/96 files) decodes a whole channel of an 8192-sample block without yielding. On a single
    core that can cost Cover Flow frames, especially unboosted. It conflicts (RockWheel's decoder
    differs), so it needs a hand port. Measure first.
  - `10f45520db` + `b4fdf0c0b5` (FAT read-ahead through the disk cache): these conflict with
    RockWheel's `fat.c`, so they would be a hand port.
- **Port:** RockWheel's `usb_storage.c` does not report a caching mode page (no WCE). macOS
  therefore treats writes as write-through, and SYNCHRONIZE CACHE comes only if the host sends
  it anyway. With write-behind, GOOD is answered before the data is on the card. Eject
  (`START_STOP_UNIT`) still calls `storage_flush()`. I found no data-loss path while the battery
  holds. Upstream `1f9487aa15` cannot be picked (duplicate cases); its caching page part could be
  ported if the port agent sees a need.
- **Core:** `204c49b796`. RockWheel's `tagcache_search()`/`tagcache_increase_serial()` still
  sleep while `read_lock` is held, and both are called on the audio thread. Commits run before
  the menu and after USB, when nothing plays, so I found no playback scenario.
- **Clock/I2C (finding-only area):** `f17046eee1` (S5L8720 bring-up) also bounds the S5L8702
  I2C and PLL waits and requires the PLL lock indication on both CPUs. That changes
  clock/PMU-bus code on the Classic and is not proposed. It is only relevant if an unbounded I2C
  wait is ever seen as a hang.

## Bug tracker, Gerrit, forum (2026-12-14)

- **Rockbox tracker** (https://www.rockbox.org/tracker): every page now requires a login ("Due
  to incessent bot swarms … logins are now required for all uses"). Not searchable
  anonymously, so it was not checked. FS#14060 is referenced by `81703b36b2`/`01bf657b21`
  (DesignWare isochronous/USB audio on ipod6g); `01bf657b21` is USB audio only, not used here.
- **Gerrit** (https://gerrit.rockbox.org): the anonymous REST API returns `[]` even for an
  unfiltered `/r/changes/?n=3`, so queries are blocked. Open changes were not checked.
- **Forum** (reachable):
  - Topic 54853, "Formatting iPod 6G Classic with iFlash Quad drive in Mac" (May 2024,
    https://www.rockbox.org/forums/index.php?topic=54853.0): a 512 GB iFlash Quad, FAT32
    formatted on macOS and in Windows, gives "No partition found". No reply or diagnosis. It
    fits the GPT/4K-sector fixes in the Notes. Context only.
  - Topic 51556, "Stability issues iPod Classic 6G with iFlash adapter" (Nov 2016,
    https://www.rockbox.org/forums/index.php?topic=51556.0): freezes with an SD iFlash. The
    discussed causes (128/256 GB Apple USB limits, LBA28 fallback on the 160 GB model, flex
    cable) are undiagnosed, and the post predates the current driver. Not applicable.
  - Other 6G threads found (topic 55710, a 2026 bootloader install issue; 48590, 2014 builds)
    are about installation or old builds. Not applicable.
- **rockpod fork** (https://github.com/nuxcodes/rockpod, an iPod Classic fork whose fixes partly
  went upstream, e.g. `3dc105a54a`, `4a66a0ac85`): its README lists Classic-specific changes not
  in Rockbox master. They are features, not upstream fixes, so out of scope for findings. One
  could matter for battery life: "Auto-poweroff now works with non-charging USB connected. Stock
  blocks it indefinitely." I did not check whether RockWheel has the same block; that is for the
  `hardware-drivers` agent. Others are HDD/SSD detection, two-phase ATA idle (close to
  RockWheel's `HAVE_RW_ATA_FLASH_KEEPS_POWER`), I2S clock gating and CS42L55 idle power-down.

## Checked and found fine (or already handled)

- iAP (31 commits): `apps/iap/*` (serial dock iAP) and `firmware/usbstack/iap*` are compiled
  for `ipod6g`. The USB iAP interface is not enumerated with a Mac, because `ipod6g.h:302`
  leaves `USB_IPOD_IDENTITY` undefined. Dock or car accessories are not in the user's profile,
  so these bugfixes were classified by subject only, not analysed one by one.

- The 8 port cherry-picks: treated as taken. `7fc6775be5` (HAVE_STORAGE_FLUSH for all ATA
  targets) is in the tree and is active on `ipod6g`.
- Already fixed in RockWheel in its own form:
  - `f3999061ff`: seek mode is cleared in the `finish_load` path.
  - `11c4f68656`: the queue mutex is unlocked by the caller.
  - `abb5a98c3a`: BMP dimensions are checked against `BMP_MAX_DIM`.
  - `a332000a74`: `hidden_path()` and recycle-bin checks.
  - `13a0ac9a81`, `bfea54e083`, `2f748e655b`: LUN and range checks, 64-bit LBA arithmetic, BOT
    6.7 handling.
  - `4a66a0ac85`: column < 0 stops the slide.
  - `4fb20b03d4`: zoom is forced to `COVER_FLOW_ZOOM`.
  - `7b7a2dde98`/`a9319e71c4`: carried in `1905e2c176`.
  - `dd228a7b70`: large FLAC blocks via `50bc2a848d`; `MAX_BLOCKSIZE` is 8192 on `ipod6g`.
- Not applicable to RockWheel's code:
  - `1c1bd84975`: no folder-art cache.
  - `f3f2ed30ae` and its follow-ups, `ab8859915b`: different tagcache update and journal.
  - `18d21274e4`: needs a `%pX` theme, and the stock RockWheel theme has none.
- The four decided commits (`cb36cae2bc`, `f6e8606c6f`, `1ed9b7d145`, `9ff11fe357`): no new
  failure scenario found.
- S5L8720/Nano 4G commits touching shared s5l8702 files (`dec7062f88`, `d606c512c1`,
  `794d623489`, `49c114898f`): the `ipod6g` paths are guarded or unchanged.
- The USB-DesignWare robustness picks `cd0fa0a571` and `d218fa335e` apply cleanly and build. No
  device scenario was found, so they are optional. `81703b36b2` is required with UP-06.

## Appendix A: the 248 commits not on `ipod6g` (class, apply result onto `ipod6g`, note)

| Commit | Class | Apply | Subject | Note |
|---|---|---|---|---|
| d10c28ab2a | other target | conflict | RBVP: fit 2 MiB builds and check the core size |  |
| 511bd0a2bf | other target | clean | bootloader make USB priority REALTIME on thread creation | bootloader-only |
| e4258f4c34 | feature | clean | skin_engine:  Report max parse depth in skin ram usage screen | skin RAM screen shows depth |
| f805d964d8 | cleanup | conflict | bootloaders:  fix yellow introduced in 6e07ad2e55f | bootloader-only build fix |
| 10f45520db | feature | clean | disk:  Enable read-ahead disk cache by default | read-ahead on by default (needs b4fdf0c0); for agent performance |
| b4fdf0c0b5 | feature | conflict | fat: optional read-ahead through the disk cache pool | FAT read-ahead via disk cache; conflicts with RockWheel fat.c |
| 6e07ad2e55 | cleanup | clean | Bootloaders Remove root_realpath its not needed for booting | bootloader-only |
| 3cdb800efe | bugfix | conflict | usb-designware: implement usb_drv_reset_endpoint() | **UP-06**; DesignWare reset_endpoint (config.h hunk needs 1924c821 define) |
| a3a2aa84d9 | feature (iAP) | conflict | iap: report the chapters of the playing track | accessory/dock only, not verified per commit |
| f1b7739e38 | feature (iAP) | clean | iap: handle the chapter, play and pause PlayControl codes | accessory/dock only, not verified per commit |
| 0572ef8ed6 | feature (iAP) | conflict | iap: browse the database from the accessory | accessory/dock only, not verified per commit |
| ff8ee1d5b5 | feature | conflict | h264_player: play Opus audio in MP4 files | video plugin (tier C) |
| c11ac55663 | feature | conflict | h264_player: play FLAC audio in MP4 files | video plugin (tier C) |
| 51485f27ad | feature | conflict | h264_player: play uncompressed audio in MP4 files | video plugin (tier C) |
| 2083a77e1a | feature | conflict | h264_player: count AAC channels from a program config element | video plugin (tier C) |
| 9160acb5b2 | feature | conflict | h264_player: keep the start of MPEG audio after a lead trim | video plugin (tier C) |
| e0f83dbf45 | feature | conflict | h264_player: show anamorphic video at its display shape | video plugin (tier C) |
| 584cba1c54 | feature | conflict | h264_player: play AC-3 audio in MP4 files | video plugin (tier C) |
| 7aae95bc2a | feature | conflict | h264_player: play ALAC audio in MP4 files | video plugin (tier C) |
| 3f8ac40a45 | feature | conflict | h264_player: play MPEG audio in MP4 files | video plugin (tier C) |
| 6c3b05e337 | feature | conflict | h264_player: play AAC with SBR at its output rate | video plugin (tier C) |
| f211b6c2d9 | feature | conflict | h264_player: read MP4 audio through a packet table | video plugin (tier C) |
| 27b34d7106 | feature | conflict | h264_player: keep the first AAC frame of MP4 audio without priming | video plugin (tier C) |
| 442442a349 | feature | conflict | h264_player: place AAC audio exactly after a seek | video plugin (tier C) |
| 7782de8550 | feature | conflict | h264_player: follow MP4 edit lists and composition offsets | video plugin (tier C) |
| 3b7872cdc9 | feature | conflict | h264_player: choose MP4 tracks | video plugin (tier C) |
| ea5b6d5d76 | feature | conflict | h264_player: play MPEG audio in Matroska files | video plugin (tier C) |
| 0215d40678 | feature | conflict | h264_player: open .mp4 files in the video player | video plugin (tier C) |
| 06dbf9620f | feature | conflict | h264_player: play Matroska files | video plugin (tier C) |
| b71fe4ec09 | feature | conflict | h264_player: let the hardware video be shown on either side | video plugin (tier C) |
| 05ec1fcc33 | bugfix | clean | tagcache: skip deleted tags in a direct disk search | direct-disk search only (RAM cache off); low |
| 2f748e655b | bugfix | conflict | usb_storage: check every data stage against the CBW | superseded: RockWheel usb_storage has own BOT 6.7 handling (af3c4ead01, 0e1353a452) |
| 225bc43050 | feature | conflict | h264_player: return to the browser after a video it cannot decode | video plugin (tier C) |
| 2473aa2165 | feature | conflict | h264_player: return to the browser after a file it cannot play | video plugin (tier C) |
| 4bca9a3c86 | feature | conflict | h264_player: read ahead of the video packets while the player waits | video plugin (tier C) |
| 85e82b8f3f | bugfix | conflict | skin parser: limit nesting to 16 levels | skin nesting limit (hostile themes); RockWheel theme fixed; low |
| 3034c19d70 | bugfix | clean | skin parser: parse else-if chains without recursing | skin else-if recursion (stack) |
| 3cd3ed929d | bugfix | conflict | skin engine: draw else-if chains without recursing | skin else-if recursion (stack) |
| f92fce5e33 | bugfix | conflict | skin engine: skip drawing what would overflow the stack | skin stack guard |
| 162293e8c9 | bugfix | clean | skin parser: reject skins that would overflow the stack | skin stack guard |
| 49971bb53d | feature | conflict | kernel: add thread_stack_left() | thread_stack_left() for the skin series |
| 62590e45b6 | bugfix | clean | skin parser: stop at the first error in nested elements in PC builds | PC builds (checkwps) only |
| 14abb81c40 | cleanup | clean | cRSID: move nested helpers to file scope | cRSID plugin build |
| c144658df1 | feature | conflict | dsp: better noise shaping for dithered output | DSP noise shaping for dither |
| 099270c46e | feature (iAP) | conflict | iap: answer the extended artwork count and artwork times requests | accessory/dock only, not verified per commit |
| b260e00873 | bugfix (iAP) | conflict | iap: check the track index of SetCurrentPlayingTrack | accessory/dock only, not verified per commit |
| 18d21274e4 | bugfix | conflict | playback: don't hand out scratch memory after the audio buffer is freed | bug present, needs %pX theme; RockWheel theme has none; low, not a finding |
| abb5a98c3a | bugfix | conflict | bmp: reject corrupt image dimensions | superseded: RockWheel bmp.c checks dims (BMP_MAX_DIM) |
| d4961e5f89 | feature | conflict | h264_player: keep the backlight on while the movie loads | video plugin (tier C) |
| 2b5f9a334d | feature | clean | h264_player: wait for the LCD to wake before playback | video plugin (tier C) |
| e0c5933a07 | feature | conflict | h264_player: report where an MP4 file could not be parsed | video plugin (tier C) |
| b87ccb5e52 | bugfix (iAP) | conflict | iap: lock the PCM sink against the USB batch path | accessory/dock only, not verified per commit |
| d9a4405886 | feature | clean | h264_player: discard button events queued while the movie loads | video plugin (tier C) |
| a6c745d379 | feature | clean | h264_player: skip the rest of a sample entry from the right place | video plugin (tier C) |
| 9256f18ee0 | feature | clean | h264_player: check the average frame rate of variable rate files | video plugin (tier C) |
| 2cab96ec97 | feature | conflict | h264_player: read the time-to-sample table into the caller's buffer | video plugin (tier C) |
| 776a064133 | feature | clean | h264_player: accept 64-bit and to-end-of-file MP4 box sizes | video plugin (tier C) |
| 9a13428962 | feature | clean | h264_player: read QuickTime sound descriptions in MP4 audio | video plugin (tier C) |
| 8e48cd41e2 | feature | conflict | h264_player: keep the backlight on with the plugin helpers | video plugin (tier C) |
| 24ba74be2c | feature | conflict | h264_player: give the caller its text colour back after playback | video plugin (tier C) |
| 4d18f4128c | feature | conflict | h264_player: show the OSD over the hardware video | video plugin (tier C) |
| 233f7b8b80 | feature | conflict | h264_player: show video through the hardware display | video plugin (tier C) |
| 2635c840e2 | feature | conflict | h264_player: play MPEG-4 Part 2 video with a hardware decoder | video plugin (tier C) |
| 7dc62cba9d | feature | conflict | h264_player: play H.264 streams in time with the audio | video plugin (tier C) |
| 1d37737d62 | other target | conflict | ipodnano4g: show the charge state on the battery debug screen |  |
| b735fc93c5 | other target | conflict | ipodnano4g: detect charger data-line signature before connecting |  |
| 01bf657b21 | bugfix | clean | [FS#14060] 3/3 usb_audio: keep receiving after an empty or failed OUT packet | USB audio OUT only; not used |
| d927d992ac | cleanup | conflict | Remove source files that no build compiles | remove unbuilt sources |
| 9089cc4c1a | other target | conflict | Add RBVP targets (MIPS, ARM, ColdFire) for a QEMU virtual platform |  |
| 81703b36b2 | bugfix | clean | [FS#14060] 1/3 usb-designware: 100us NAK wait and endpoint disable | **UP-06** (required with it): NAK/disable wait 50->100 us, panics on timeout |
| 1924c821fc | bugfix | conflict | usb: control and mass storage fixes for hosts that cancel requests | **UP-06** (usb_storage part superseded by RockWheel; reset needs DesignWare) |
| 1959263c18 | feature | conflict | ipod:  Best current guess at ipod6g and nano2g macpod detection | bootloader-only macpod detection |
| 2afe15736d | cleanup | conflict | usb: remove the unused s3c6400x driver | remove s3c6400x driver |
| 4e9eabb14e | cleanup | clean | skin_parser:  Implement parse_listitemviewport() in checkwps builds | checkwps |
| 2aaab26aab | cleanup | clean | skin_parser:  implement touchregion_setup_setting() for checkwps | checkwps |
| 640f74aab9 | cleanup | conflict | skin_engine:  Always compare data->tree  against INVALID_OFFSET | skin INVALID_OFFSET compare |
| 8af13d76d5 | other target | conflict | [Bugfix] WPS Context Menu devices without HAVE_ALBUMART shows OFF | !HAVE_ALBUMART only |
| 0d612c575c | feature | conflict | ipod:  Atempt to detect macpods so we can handle them gracefully | bootloader-only macpod detection |
| cd0fa0a571 | bugfix | clean | usb-designware: reject invalid transfer requests | defensive (negative len); no caller found; clean |
| 37fb0d5ddf | bugfix | clean | libffmpegFLAC: fix the 6.1 downmix channel order | 6.1 downmix order; stereo library; clean |
| 04ec30afe6 | feature | conflict | cuesheet: always on, remove the Cuesheet Support setting | cuesheet always on |
| b9a245af69 | bugfix | clean | language:  Handle a short or failed read when loading a language file | truncated .lng only; clean; low |
| c13b530a19 | cleanup | clean | dbtool: fix red in f3f2ed30ae | dbtool build fix |
| 21422ef3de | cleanup | conflict | tagcache: use tagcache_unload_ramcache() | tagcache; n/a |
| 8a349d25f9 | cleanup | conflict | tagcache: rename load_tagcache() to do_load_ramcache() | tagcache rename; n/a |
| f3f2ed30ae | bugfix | conflict | tagcache: fix update (direct disk access or naive dircache search) | n/a: RockWheel tagcache update rewritten |
| cbbf3c0fc6 | feature | clean | Debug menu add shutdown menu item | debug menu shutdown item |
| 82361230bd | cleanup | clean | usb-designware: make register bit constants unsigned | UB in constants, same code from GCC 9 |
| 798bf566c3 | bugfix (iAP) | conflict | usb iap: Handle absent metadata and reduce USB stack use | accessory/dock only, not verified per commit |
| d218fa335e | bugfix | clean | usb-designware: update endpoint active state with the IRQ  masked | race window only; clean |
| 86cf337525 | bugfix (iAP) | clean | usb iap: allocate the audio endpoint with its advertised size | accessory/dock only, not verified per commit |
| 1ed9b7d145 | bugfix | conflict | buffering: keep album art handles to half the buffer | decided (PORTING.md); no new scenario |
| 9c5edf3f19 | feature | conflict | h264_player: show errors with the translated error format | video plugin (tier C) |
| be62e49637 | other target | conflict | ipodnano4g: add a driver for the 2-D scaler |  |
| f6e8606c6f | cleanup | clean | fat: use single bounce buffer for all drives | decided (PORTING.md); no new scenario |
| 47c4cab676 | bugfix (iAP) | conflict | usb iap: Copy current track metadata safely | accessory/dock only, not verified per commit |
| 3d0718b654 | bugfix (iAP) | clean | usb iap: Avoid spinning on empty PCM producer buffers | accessory/dock only, not verified per commit |
| a5bbc6b8b3 | bugfix (iAP) | conflict | usb iap: Deinitialize USB batch on audio setup failure | accessory/dock only, not verified per commit |
| ee41029f25 | bugfix (iAP) | clean | libiap: Initialize artwork span before testing its size | accessory/dock only, not verified per commit |
| 8d1b8b60d2 | bugfix (iAP) | conflict | usb iap: Advertise release dates only for valid years | accessory/dock only, not verified per commit |
| d682ec62c8 | bugfix (iAP) | conflict | usb iap: Notify accessories on automatic track changes | accessory/dock only, not verified per commit |
| 943bd99385 | other target | conflict | creativezvm: restore and bring up the Zen Vision:M port |  |
| 0ccdbd539b | other target | conflict | iriver E150: FM radio (Sanyo LV24230LP) |  |
| f5a668680b | other target | conflict | iriver E150: new target |  |
| a9f8caab08 | feature | conflict | h264_player: scale the decoder's native frames | video plugin (tier C) |
| bd3aa6088d | cleanup | conflict | storage: probe order encoded in CONFIG_STORAGE, storage_readonly() with several  | storage probe order refactor (multi-driver) |
| 8bfca3e7ff | bugfix | clean | libm4a: do not loop on atoms too small for their header | libm4a hang on malformed atoms (AAC/ALAC); clean; low for FLAC library |
| 1c1bd84975 | bugfix | clean | playback: drop unused folder art when rebuffering | n/a: RockWheel playback has no folder-art cache; textual apply would not build |
| a80beb9fa1 | feature | conflict | cuesheet: keep strings in a shared pool, 73 KB to 8 KB | cuesheet string pool (memory) |
| 013d71d396 | bugfix | conflict | libffmpegFLAC: yield every 1024 samples in wide LPC filters | perf on 24-bit FLAC; for agent performance (conflicts, RockWheel decoder differs) |
| 07174f64f6 | feature | conflict | libffmpegFLAC: decode 32-bit FLAC | 32-bit FLAC |
| 235ecc8821 | feature | clean | libffmpegFLAC: play 7.1 streams, downmixed to stereo | 7.1 FLAC |
| dd228a7b70 | feature | conflict | flac: size the sample buffers by the stream | FLAC buffers by stream (RockWheel 50bc2a848d did its own) |
| 748a5cfc1d | feature | clean | mikmod:  Sync with upstream 3.3.17 release | mikmod sync (plugin) |
| 15a7e9592b | other target | conflict | ipodnano4g: show hardware video through the CLCD |  |
| effd6cedf6 | bugfix | conflict | playback: pin the track's id3 while it finishes loading | **UP-07**; id3 moved during finish_load |
| ec31d1cf1a | bugfix | conflict | playback: find the new track's id3 after taking id3_mutex | **UP-07**; id3 moved before id3_mutex |
| a10b1fa058 | bugfix | clean | playback: keep a track's cuesheet when its load resumes | cuesheet resume; RockWheel cuesheet/chapters differ; low |
| 97ccff4abe | other target | conflict | zenmozaic:  Fix oscilloscope plugin build |  |
| 0b341c70c6 | bugfix | conflict | skin_engine: clear the whole album art box | skin %?C<%Cd|> stale art; RockWheel Now Playing custom; low |
| d205c93c9e | other target | conflict | Creative ZEN: keymap patch 1: improve/document all plugins/demos | ZEN keymaps |
| 224877c7f3 | cleanup | conflict | checkwps:  Fix a build warning with HAVE_HOTKEY devices | checkwps warning |
| 3f9d104b26 | cleanup | conflict | checkwps:  Enable '-Wall -Wundef' for checkwps builds and fix up the mess | checkwps warnings |
| fc967dd718 | bugfix | conflict | mp4: stop reading a chapter track once the cuesheet is full | follow-up to chapter cuesheet feature (f85b4339) |
| 0ac09b1a47 | feature | clean | h264_player: draw video in landscape on portrait screens | video plugin (tier C) |
| 3be66a172f | other target | conflict | ipodnano4g: add the S5L8720 hardware MPEG-4 Part 2 decoder |  |
| 70d0f34093 | other target | clean | ipodnano4g: add the S5L8720 hardware H.264 decoder |  |
| 9ff11fe357 | other target | conflict | s5l8702: double-buffer, rotate and share the LCD interface | decided (PORTING.md, Nano 4G); no new scenario |
| 4396ab00cf | cleanup | clean | hw_video_decoder: one decoder API for every codec | hw video decoder API (video plugin) |
| 5a4f73e898 | bugfix | conflict | cuesheet: read the last track's index and title | cuesheet last track; cue sheets not in user library; low |
| c9cdedfb93 | bugfix | clean | skin_engine: draw conditional branches on a full refresh | skin conditional on full refresh; low |
| 3b1f381c75 | bugfix | clean | flac: seek to the end of the track without jumping back | **UP-04**; FLAC seek to end jumps back |
| e9d0a21605 | bugfix | clean | playlist: keep last_shuffled_start inside the playlist | **UP-03**; div-by-zero panic, Shuffle Songs |
| 0fa78a6a33 | bugfix | clean | cuesheet: ignore a sheet with no tracks | empty cuesheet; low; clean |
| cb8d42cf9c | bugfix | clean | dircache: keep alloc_name's scan inside the names | **UP-02**; dircache alloc_name overrun |
| f3999061ff | bugfix | conflict | playback: end seek mode when a seek waits for the load | already fixed in RockWheel (ff_rw_mode cleared in finish_load path) |
| e97a3689c1 | bugfix | conflict | disk:  Initialize the sector multiplier variable before parsing partitions | GPT chain, note only; applies after 936c75e2 |
| 936c75e2c7 | bugfix | clean | disk:  Always clear partinfo before any mount attempt. | GPT chain, note only |
| 8cab900fbe | bugfix | conflict | skin_engine: initialise all fields of the progress bar image | skin %pb image fields uninitialised on reload; low; conflict |
| 9a16664ec2 | other target | clean | rtc:  Fix simulator builds on targets with HAVE_RTC_IRQ | sim build with HAVE_RTC_IRQ |
| cd32f77841 | cleanup | clean | chore:  Get rid of unused 'struct dirinfo_internal' and fat_fstat() |  |
| 6fc65b2d6a | cleanup | clean | config:  Pull HAVE_RTC_IRQ into target configs instead of toplevel | config move HAVE_RTC_IRQ |
| 92dddfa2b1 | other target | conflict | fat: fix red on !CONFIG_RTC | !CONFIG_RTC build fix |
| 0552824552 | other target | clean | fat:  Prevent NULL deref on devices without RTC and no dircache | !CONFIG_RTC only |
| c9535e5340 | other target | conflict | debug_menu: keep erosqnative hardware probes out of simulators | erosqnative debug |
| 0584374857 | bugfix | clean | multiboot: a boot volume on another drive without redirect file is root | multiboot on another drive; single-drive ipod6g n/a |
| 1f9487aa15 | bugfix | clean | usb_storage: report a write cache, handle SYNCHRONIZE CACHE | superseded: RockWheel has SYNCHRONIZE CACHE; textual apply would duplicate case labels. No WCE page, see notes |
| 0e5b928f54 | other target | conflict | psp: run Rockbox's scheduler and file stack natively. Patch 3 of 7. |  |
| 441a356d52 | cleanup | conflict | fix red in a09648f7b4 | build fix for a09648f7 |
| a09648f7b4 | feature | clean | Shortcuts: If "Name" field is populated, voice it rather than the file | shortcuts voice |
| 5ab1daaa1c | feature | clean | Shortcuts: Add non-directory files as type "file" rather than type "browse" | shortcuts type file |
| 3bd1bf52f5 | feature | clean | talk:  Turn on use of talk clips by default | talk clips default on |
| 5283b204fa | cleanup | clean | firmware: move MS_TO_TICKS macro to kernel tick.h | MS_TO_TICKS move |
| 6cc73ed194 | cleanup | clean | config:  Don't enable DIRCACHE and HAVE_TC_RAMCACHE for CHECKWPS builds | checkwps config |
| ec11d6ba77 | feature | conflict | eq menu: add an item to start the EQ Optimizer plugin | EQ optimizer menu item |
| 0e450f00b0 | feature | conflict | tagtree: %hide_special option for Database menu items | tagtree %hide_special |
| 01bcba89b7 | feature | conflict | tagtree: "Edit Menus" item that opens the menu editor | tagtree Edit Menus |
| 51cd988e61 | feature | conflict | tagtree: let plugins request a Database menu reload | tagtree reload request |
| d93afb29bf | feature | conflict | libfaad: stop clearing the 20 KB element every frame | libfaad speed-up (AAC); perf |
| 5c5a53d90f | bugfix | clean | ipod6g: accept H.264 POC type 2 in the VPU-B decoder | ipod6g VPU H.264 (video plugin, tier C) |
| cc3625eadc | other target | clean | psp: small driver fixes. Patch 2 of 7. |  |
| 7f33032be3 | other target | conflict | ipodnano4g: keep the click wheel ready through power-off |  |
| dec7062f88 | other target | conflict | ipodnano4g: correct the microsecond timer clock divider | Nano 4G timer; ipod6g prescaler unchanged (12 MHz/16/75) |
| 15adc15dad | cleanup | clean | janitorial:  Remove the remaining '$Id' tags that are irrelevant in the git era | $Id tags |
| a862eb3375 | other target | conflict | ipodnano4g: add FMSS NAND operations and Apple VSVFL support |  |
| e65630fdb1 | other target | conflict | ipodnano4g: add S5L8720 NAND identification and access foundation |  |
| 8f59462873 | other target | clean | Bugfix vuprintf add %n for devices that do not define FMT_RADIX | <8 MB RAM targets only |
| 3dc105a54a | bugfix | clean | list: restore the previous foreground after drawing the separator | separator colour in skinned lists; cosmetic; clean |
| cd9ba1ff77 | bugfix | clean | mikmod:  Fix potentially improper playback rate at startup | mikmod plugin rate (tier C) |
| a332000a74 | feature | conflict | database: ignore hidden and trash folders | superseded: RockWheel hidden_path()/recycle checks |
| 53f6669c63 | other target | conflict | erosqnative: display input GPIO state in devicedata menu |  |
| 62dc719762 | bugfix | conflict | file: preserve the original error when opening a file fails | errno after failed open; cosmetic |
| 15207b1fa4 | other target | clean | pcm_record: recording buffers for targets with up to 4 MiB | <=4 MiB RAM |
| a958507036 | other target | conflict | pcmbuf: 1 s PCM buffer for targets with up to 4 MiB | <=4 MiB RAM |
| f9fe698319 | other target | conflict | erosqnative: directly report DAC type in debug menu |  |
| 38e2ff86b9 | other target | conflict | erosqnative: auto-detect LCD using read ID command |  |
| c8e9ea1746 | other target | conflict | erosqnative: detect PMU type at runtime |  |
| d65530a075 | feature | conflict | alac: ARM assembly for the adaptive predictor, orders 4 to 8 | ALAC ARM asm (perf) |
| cb36cae2bc | feature | conflict | metadata: flac: prefer a JPEG front cover for album art | decided (PORTING.md); no new scenario |
| 43704e0670 | feature | conflict | alac: decode Rice codes from a bit cache in registers | ALAC rice speed-up (perf) |
| a9319e71c4 | bugfix | conflict | flac: resync after a bad frame instead of stopping the track | already carried by hand (RockWheel 1905e2c176) |
| 7b7a2dde98 | bugfix | conflict | libffmpegFLAC: harden the frame decoder against corruption | already carried by hand (RockWheel 1905e2c176) |
| 7053d01f8a | other target | clean | ipodnano4g: detect headphones on GPIO 5.0 |  |
| 33a9e98e78 | other target | clean | ipodnano4g: add CS42L58 playback support |  |
| 08c892267a | bugfix (iAP) | conflict | iap: don't send the previous track's info right after a skip | accessory/dock only, not verified per commit |
| 654e69f22d | feature (iAP) | conflict | iap: send the file name as the title of an untagged track | accessory/dock only, not verified per commit |
| 619144481a | bugfix | conflict | metadata: id3: find an unsynchronised picture where it starts | ID3v2.3 unsync APIC offset (PNG art); MP3 minority; RockWheel id3tags differs; low |
| f17046eee1 | other target | clean | s5l8720: make early boot and waits fail safely | S5L8720; also bounds S5L8702 PLL/I2C waits and requires PLL lock: clock code, finding-only area, not proposed |
| d4c0eeb956 | bugfix (iAP) | conflict | iap: notify playback stops and seek stops | accessory/dock only, not verified per commit |
| a587ee311c | bugfix (iAP) | conflict | iap: answer GetIndexedPlayingTrackInfo for the requested track | accessory/dock only, not verified per commit |
| d52bc0f2d7 | bugfix (iAP) | conflict | iap: honour Restore on Exit in SetShuffle and SetRepeat | accessory/dock only, not verified per commit |
| 04b4ca9275 | other target | clean | 3ds: use the native Rockbox scheduler. Patch 3 of 6. |  |
| cfc2af46e7 | other target | clean | 3ds: save VFP registers d8-d15 in the thread context. Patch 2 of 6. |  |
| 59c0bff61b | bugfix (iAP) | conflict | iap: don't list the current track without a name while stopped | accessory/dock only, not verified per commit |
| c6d3012d7b | feature (iAP) | conflict | iap: load the saved playlist when an accessory browses after cold start | accessory/dock only, not verified per commit |
| f25395e6e5 | cleanup | clean | manual:  Update to reflect new 'max files in playlist' caps | manual |
| 47379b4475 | feature | conflict | playlist: set absolute maximum playlist size based on RAM size | playlist max by RAM; RockWheel HAVE_RW_LARGE_LIBRARY |
| be2bfa7022 | feature (iAP) | conflict | iap: play the selected track in PlayCurrentSelection | accessory/dock only, not verified per commit |
| 9eca823739 | bugfix (iAP) | conflict | iap: don't mix Rockbox and accessory track indices | accessory/dock only, not verified per commit |
| 2ae4d6cb42 | other target | clean | playlist:  Devices with <=2 MB get an ultra-low playlist size limit | <=2 MB RAM |
| a13aaaf5f1 | bugfix (iAP) | clean | iap: end the iAP session when a 6G dock accessory is removed | accessory/dock only, not verified per commit |
| 4effa76914 | bugfix | conflict | disk:  Fix unblanced disk_writer_unlock() calls in GPT parse failure paths | GPT chain, note only; applies after 1e24bb88 |
| 1e24bb882e | bugfix | clean | disk:  Fix GPT parsing on devices with DEFAULT_VIRT_SECTOR_SIZE | GPT on 4K virt sectors; note only (bootloader has same disk.c), see Notes |
| 6256979302 | translation | conflict | FS#14044:  Improve i18n of pictureflow errors | pictureflow error strings |
| bfea54e083 | bugfix | conflict | usb_storage: stall the data stage of an out-of-range write | superseded (RockWheel reject_command for range) |
| 13a0ac9a81 | bugfix | conflict | usb_storage: validate host-supplied LUN and transfer range | superseded (RockWheel LUN check, 64-bit range) |
| 790d282746 | bugfix | conflict | tagtree, pictureflow: handle a refused database search | RockWheel tagtree/pictureflow differ; search still waits (no refusal); n/a |
| 5325cfad0e | bugfix (iAP) | conflict | iap: don't dereference missing metadata tags | accessory/dock only, not verified per commit |
| 863f15494e | bugfix (iAP) | conflict | iap: don't overrun buffers on long track tags | accessory/dock only, not verified per commit |
| f0d9e8c083 | other target | conflict | ipodnano4g: decode two-finger click wheel packets |  |
| 98b37ff36f | bugfix (iAP) | conflict | usb iap: let an accessory identify again, and NACK unknown IDPS commands | accessory/dock only, not verified per commit |
| e9ed290550 | feature (iAP) | conflict | usb iap: send a random authentication challenge | accessory/dock only, not verified per commit |
| b587cfb5e9 | feature (iAP) | conflict | usb iap: report PlayControl Play and Pause support for Extended Interface | accessory/dock only, not verified per commit |
| 8a675862ac | bugfix (iAP) | conflict | usb iap: NACK unknown commands with BadParameter before authentication | accessory/dock only, not verified per commit |
| 3716177b5d | bugfix | conflict | playlist: read track info under the playlist lock | viewer name race, lseek error; low |
| 204c49b796 | bugfix | conflict | tagcache: don't wait for a commit in search and serial increase | RockWheel still waits on read_lock; commits run before menu/after USB, no playback then; low, not a finding |
| 9836fc8c16 | bugfix | clean | bookmark: treat a bookmark with no track field as invalid | damaged bookmark line; low; clean |
| 86a3bb0678 | bugfix | conflict | settings: clamp int settings on load, don't call back on a bad bool | hand-edited .cfg only; low |
| ab8859915b | bugfix | conflict | tagcache: commit a waiting temp file instead of skipping an update | n/a: RockWheel journal/restore handles interrupted scans |
| cc41dd21c1 | bugfix | clean | debug_menu: turn off tagcache screensync however Database Info exits | **UP-09**; Database Info screensync left on |
| c9bc89e350 | bugfix (iAP) | conflict | usb iap: look only at the authentication bits of the identify options | accessory/dock only, not verified per commit |
| 91e1b24441 | bugfix | conflict | playlist: drop a torn last line from the control file on resume | torn control line after power cut; low |
| 4a66a0ac85 | bugfix | conflict | pictureflow: keep the slide texture column in range | superseded: RockWheel render checks column < 0 |
| 4fb20b03d4 | bugfix | clean | pictureflow: reject zoom 0 from the config file | superseded: RockWheel forces COVER_FLOW_ZOOM |
| 2203d38f38 | feature | conflict | pictureflow: let the album artist line scroll | pictureflow artist scroll |
| 4a821b37f3 | bugfix | conflict | pictureflow: fix album title flash when scrolling left | title flash; RockWheel text drawing differs; cosmetic |
| bae8e18e1a | bugfix | clean | s5l87xx: leave an already sleeping LCD alone during shutdown | **UP-05**; idle/battery shutdown with LCD asleep |
| 11c4f68656 | bugfix | clean | tagcache: unlock the command queue when the master won't open | already fixed in RockWheel (unlock in caller); DO NOT pick: textual apply double-unlocks |
| 794d623489 | other target | clean | s5l8720: route GPIO interrupts through the S5L8720 EIC layout |  |
| 726477467a | other target | clean | s5l8720: write the S5L8720 AES mode word in hwkeyaes() |  |
| 02ee36eb5e | feature | clean | wavpack: downmix multichannel files to stereo | WavPack multichannel downmix |
| bda08c8671 | bugfix | conflict | metadata: mp4: trim only an encoder-delay-sized first chapter | Nero chpl lead trim; RockWheel mp4.c differs; MP4 not user format; low |
| 0137ea5889 | bugfix | clean | s5l87xx: report PCM_DMAST_STARTED only for fetched buffers | **UP-08**; PCM STARTED for first buffer |
| 437737913f | bugfix | clean | ipod: limit clickwheel opto-I2C recovery to PortalPlayer | **UP-10**; PP registers written on S5L8702 |
| f85b43398e | feature | conflict | mp4: read Apple chapter tracks as an embedded cuesheet | MP4 chapter tracks as cuesheet |
| c2ade1451f | feature | conflict | id3: read ID3v2 chapters as an embedded cuesheet | ID3 chapters as cuesheet |
| bb370f9504 | feature | conflict | mp4: read Nero chapters as an embedded cuesheet | Nero chapters as cuesheet |
| 94313491ab | bugfix | clean | ipod6g: don't cut drive power before the cache flush completes | **UP-01**; ipod6g ATA flush/standby |
| 49c114898f | other target | clean | s5l8720: use the BootROM USB PHY sequence |  |
| af0205c478 | bugfix | clean | usb_core: do not re-arm the batch endpoint after a failed transfer | USB batch (ISO) only; not used with Mac MSC |
| d606c512c1 | other target | conflict | ipodnano4g: switch the S5L8720 CPU clock and core voltage | S5L8720 clocks; ipod6g paths guarded |
| a0338697fb | bugfix | conflict | FAT:  Handle FAT32 filesystems with a zeroed FsInfo block | zeroed FsInfo fails mount; card mounts fine; low |
| 2c427b055a | translation | clean | misc: replace LANG_WPS with LANG_WHILE_PLAYING | LANG_WPS rename |
| 8c06e42105 | cleanup | clean | rb-loader: fix weird indentation | indentation |
| ae83f59f23 | bugfix | conflict | FS#14030: Reset theme settings if they aren't set | theme switching; RockWheel UI themes differ; low |
| 2ed4d36c17 | cleanup | clean | Fix red in 0669b96d5 | build fix for 0669b96d |
| 0669b96d5c | cleanup | conflict | Gate the debug menu's "debug ports" behind HAVE_DBG_PORTS | debug ports gate |
| 3b226dd23e | other target | clean | hibyr1: complete the native R1 port |  |

## Appendix B: the 84 commits already on `ipod6g`

| Commit | Subject | How |
|---|---|---|
| c377aec248 | jpeg_load: size the progressive JPEG buffer by RAM | cherry-picked onto ipod6g (-x) |
| 948d3968a6 | jpeg_load: decode small progressive JPEGs at 1/2 scale | cherry-picked onto ipod6g (-x) |
| 279ac07a95 | jpeg_load: decode small progressive JPEGs at 1/4 scale | cherry-picked onto ipod6g (-x) |
| 8b82fa33fd | s5l87xx: protect clock-gate updates from the Hold-switch tick | cherry-picked onto ipod6g (-x) |
| 1292dae515 | libffmpegFLAC: ARM rice decoding for large parameters | cherry-picked onto ipod6g (-x) |
| b433cd0d5e | playback: don't buffer a track's codec twice | already in RockWheel upstream/main |
| be8d9fe1cd | pcm_mixer: restart PCM if a channel starts as it sleeps | already in RockWheel upstream/main |
| 58fc3a45f4 | ipod6g:  Increase end of transfer timeout from 0.1s to 2s | cherry-picked onto ipod6g (-x) |
| 7c05f36b9f | ipod6g:  Increase timeout for ATA transfer start to 2s (from 0.5s) | cherry-picked onto ipod6g (-x) |
| e56ef48f7c | iap: start playback and seek from SetiPodStateInfo | already in RockWheel upstream/main |
| d5df66a7ca | iap: read every held simple remote button, and stop on Stop | already in RockWheel upstream/main |
| eeedeca4bf | iap: check the IdentifyDeviceLingoes length before use | already in RockWheel upstream/main |
| 473b827ea1 | jpeg_load: refuse a sampling factor of zero | already in RockWheel upstream/main |
| 3be791bc1d | jpeg_load: refuse a marker segment shorter than its contents | already in RockWheel upstream/main |
| 162241602a | jpeg_load: stop a truncated Ogg picture spinning the decoder | already in RockWheel upstream/main |
| 6b6642fcbe | jpeg_load: refuse Huffman tables that claim more codes than exist | already in RockWheel upstream/main |
| f96282992b | iap: fix a lockup when the accessory selects a playlist | already in RockWheel upstream/main |
| 782dff7c87 | iap: report the colour image formats in GetColorDisplayImageLimits | already in RockWheel upstream/main |
| 68e0953167 | iap: don't pause or resume playback from the play status notification | already in RockWheel upstream/main |
| 5bc75fa315 | iap: restart the current track on PlayControl previous | already in RockWheel upstream/main |
| 35fe08dfb9 | iap: accept track index -1 in PlayCurrentSelection | already in RockWheel upstream/main |
| 943a5af196 | iap: check the length of GetNumberCategorizedDBRecords | already in RockWheel upstream/main |
| 4d89096045 | iap: share SelectDBRecord's handling with SelectSortDBRecord | already in RockWheel upstream/main |
| 127dff1016 | iap: let SetSoundCheckState turn sound check off | already in RockWheel upstream/main |
| f852fe5aee | iap: implement GetiPodOptionsForLingo | already in RockWheel upstream/main |
| 5d33e09f7c | action: don't eat scroll wheel events on a context change | already in RockWheel upstream/main |
| bdefe26f4d | libffmpegFLAC: number samples by the blocking strategy bit | already in RockWheel upstream/main |
| edb4f34f93 | iap: don't change the playing track when an accessory browses | already in RockWheel upstream/main |
| 9b078cdb3b | iap: apply the volume and mute a Display Remote sets | already in RockWheel upstream/main |
| 6a2f2c77ad | iap: pause with audio_pause() when the interface mode changes | already in RockWheel upstream/main |
| baa2b4564b | iap: fail SetCurrentPlayingTrack while stopped | already in RockWheel upstream/main |
| 55f21af1db | iap: drive playback directly for Extended Interface PlayControl | already in RockWheel upstream/main |
| 2b6bf3275c | iap: don't unmute on SetRemoteEventNotification | already in RockWheel upstream/main |
| 97eb61cc79 | iap: send Display Remote volume notifications only on a change | already in RockWheel upstream/main |
| d1febdc3cf | iap: scale volumes to the target's codec range | already in RockWheel upstream/main |
| 7163a9d373 | iap: send the track position notification only when it changes | already in RockWheel upstream/main |
| f209e70291 | iap: send the track change notification from the iAP thread | already in RockWheel upstream/main |
| 042b9419d6 | iap: honour the notification mask of SetPlayStatusChangeNotification | already in RockWheel upstream/main |
| 923be48eff | iap: reset the whole session when an accessory goes away | already in RockWheel upstream/main |
| 4c78914c8f | iap: don't report lingoes above 31 as supported | already in RockWheel upstream/main |
| 4b7bc2d32e | iap: don't echo Accessory Power lingo packets back | already in RockWheel upstream/main |
| 1bc3fe0434 | iap: don't overflow a signed int in get_u32() | already in RockWheel upstream/main |
| 51e9934dcb | iap: don't latch the shutdown notification | already in RockWheel upstream/main |
| d9dd1f8d9d | iap: fix the year and the change test of the date/time notification | already in RockWheel upstream/main |
| 0e390ff86b | iap: always send a repeat state byte to Display Remotes | already in RockWheel upstream/main |
| 4de8e07f96 | iap: initialise the track position notification's change flag | already in RockWheel upstream/main |
| 78b77c2943 | iap: refuse unknown categories in GetNumberCategorizedDBRecords | already in RockWheel upstream/main |
| 7cdc5ec7c2 | iap: reject ReturnIndexedPlayingTrackTitle and ArtistName | already in RockWheel upstream/main |
| 4ce5cea231 | iap: reject an Extended Interface PlayStatusChangeNotification | already in RockWheel upstream/main |
| b174c74001 | iap: delay the next packet after a remote button release | already in RockWheel upstream/main |
| b54e29c821 | iap: don't re-toggle shuffle and repeat while their button is held | already in RockWheel upstream/main |
| 0c12fb0abc | iap: copy only the received bytes of AudioButtonStatus | already in RockWheel upstream/main |
| 42c52f8f6a | iap: accept iPod preference classes we do not implement | already in RockWheel upstream/main |
| de3dab73b7 | iap: allow authenticated commands during background authentication | already in RockWheel upstream/main |
| 04094ee2dc | iap: grant access to accessories that do not authenticate | already in RockWheel upstream/main |
| 1dee7a7b36 | usb iap: clear send_busy when a HID report cannot be sent | already in RockWheel upstream/main |
| 11156e99a9 | iap: move only buffered bytes after handling a packet | already in RockWheel upstream/main |
| 4485c6960f | iap: don't let a nearly full RX buffer wrap the frame length check | already in RockWheel upstream/main |
| 4db426cca6 | iap: create the iAP thread at boot, not in the UART interrupt | already in RockWheel upstream/main |
| 3309747e5d | iap: set the volume a Display Remote sends with sound_set_volume() | already in RockWheel upstream/main |
| 66dbfd533c | iap: add missing break after ResetDBSelectionHierarchy | already in RockWheel upstream/main |
| 5d8d485e61 | iap: add missing break after Display Remote GetNumPlayingTracks | already in RockWheel upstream/main |
| 47dbd6a393 | iap: truncate playlist names in categorised record replies | already in RockWheel upstream/main |
| 0d4207b9de | iap: bound every category in RetrieveCategorizedDatabaseRecords | already in RockWheel upstream/main |
| 0c52484714 | iap: range-check track indices before audio_skip() | already in RockWheel upstream/main |
| 8d431b8d0d | usb iap: give the 13-byte output report ID 0x0F | already in RockWheel upstream/main |
| b486769b23 | tagcache: close the master when a search can't open its tag file | already in RockWheel upstream/main |
| 58583e3467 | pictureflow: fix slide loading at the last album | already in RockWheel upstream/main |
| 73f4f069b5 | pictureflow: fix right edge search in the slide cache | already in RockWheel upstream/main |
| 963444a591 | pictureflow: don't flush the slide cache after walking all of it | already in RockWheel upstream/main |
| 8a1aee5c76 | playlist: allocate before locking in playlist_create() | already in RockWheel upstream/main |
| 9b1f1e9e65 | playlist: give the lock back when an insert cannot start | already in RockWheel upstream/main |
| decc6181c3 | playback: preserve USB disconnect while stopping playback | already in RockWheel upstream/main |
| 9610042dc2 | libm4a: compute time-to-sample spans in 64 bits when seeking | already in RockWheel upstream/main |
| 1c0d1f5cff | alac: count leading zeros over 32 bits in the Rice decoder | already in RockWheel upstream/main |
| 5b67f8a57a | alac: reject a rice limit outside 1 to 25 | already in RockWheel upstream/main |
| 35f08f7eb7 | alac: clamp a zero run to the samples left in the frame | already in RockWheel upstream/main |
| 15d73677bc | alac: keep the uncompressed low bytes of 24-bit samples | already in RockWheel upstream/main |
| 0958cb732d | alac: reject oversized frames and stop on decode errors | already in RockWheel upstream/main |
| 1854a5b053 | metadata: dsd: use one sector buffer when parsing an SACD .iso | already in RockWheel upstream/main |
| 358d6a1f61 | metadata: dsd: reject a DFF chunk that runs past the end of the file | already in RockWheel upstream/main |
| 7fc6775be5 | ata: flush the drive's write cache on USB eject and ROLO | already in RockWheel upstream/main |
| 46c888e5c3 | ipod: add BUTTON_RC_MENU to the BUTTON_REMOTE mask | already in RockWheel upstream/main |
| a7b0b2624c | jpeg_load: decode progressive JPEGs at 1/8 scale | cherry-picked onto ipod6g as a7e71022fa (conflict resolved by hand, so not patch-id equal) |
