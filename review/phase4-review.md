# Phase 4: independent review of `review-fixes` (ipod6g..review-fixes)

Scope: the 36 code commits after `1964188781`. The question was whether any fix
introduces a new problem. I did not re-review the original bugs. Method: I read every
code diff against `ipod6g` and the surrounding code at `review-fixes`. That includes the
DMAC driver (pl080.c), the semaphore implementation, fat.c's rename and remove, file.c's
rename, the tagcache commit and boot flow, usb_storage's write-behind and reset paths,
the DesignWare flush, and the powermgmt idle and shutdown paths. Nothing in the repo was
modified, and no build was run: the integration notes already report per-commit builds
at 0 warnings for both targets.

## Findings

### 1. MEDIUM: a FLUSH CACHE the drive refuses (ERR/DF) now keeps the drive powered for good and blocks idle power-off. Shutdown then cuts it without STANDBY.

- **Commit:** `bdd0f3c9b1` (ipod6g: don't cut drive power before the cache flush completes)
- **Where:**
  - `firmware/target/arm/s5l8702/ipod6g/storage_ata-6g.c:1136-1137`: `if (ata_read_cbr(&ATA_PIO_DAD) & (BIT(0)|BIT(5))) RET_ERR(5);`
  - `:1164-1169`: `ata_sleepnow()` treats any flush error as "keep power and `ata_set_active()`".
  - `:1376-1379`: the keep-power branch does the same.
- **Why it is new:** before this commit, the 6g driver ignored the flush result. It then
  issued STANDBY IMMEDIATE and cut power. The Video driver, which the commit cites as its
  model, does not treat a refusal as fatal. In `firmware/drivers/ata.c:924-927`,
  `ata_sleepnow()` accepts `rc == -3` (ERR/DF) and still puts the drive to sleep: "a flush
  the drive refused (-3) doesn't keep it awake". The port copied the ERR/DF check but
  without that exception.
- **Triggers, by drive type:**
  - **PATA** (the iFlash adapters): the ERR/DF check exists only here
    (`ata_flush_cache()`, non-CE-ATA branch). Either the drive refuses (ERR/DF after
    FLUSH), or it is not ready / has not finished within `ATA_FLUSH_TIMEOUT` (3 s per
    wait).
  - **CE-ATA:** ERR/DF is not checked (`ceata_wait_idle()` only tests `status & 0x88`).
    The new failure source there is a flush that runs past `CEATA_DAT_NONBUSY_TIMEOUT`
    (5 s, `storage_ata-6g.c:65`). Before, that was ignored and power was cut; now it
    keeps the drive powered. The commit message's "3 s" applies to PATA only.
  - Either trigger leads to the consequence chain below.
- **Failure scenario (PATA refusal):** take a CF/SD-to-PATA bridge (the iFlash class of adapter) that
  advertises FLUSH CACHE (EXT) in IDENTIFY word 83, but answers it with ABRT or DF set.
  `ata_identify()` sets `canflush` from those IDENTIFY bits, so the command is sent.
  1. Every `ata_sleepnow()` fails at `RET_ERR(5)` and calls `ata_set_active()`. The drive
     is never put in standby and never powered down. The Q_STORAGE_TICK →
     Q_STORAGE_SLEEPNOW cycle repeats every `ata_sleep_timeout`, with a FLUSH each time.
  2. `ata_set_active()` rewrites `ata_last_activity_value` each time, and
     `storage_last_disk_activity()` reads it. `powermgmt.c:1841` (idle sleep) and
     `:1954` (idle power-off) both require `TIME_AFTER(tick, storage_last_disk_activity()
     + timeout)`. So a paused or stopped iPod never sleeps or powers itself off. It runs
     until the battery is empty, with the drive powered.
  3. At shutdown, `shutdown_hw()` waits for `storage_disk_is_active()` to drop, which never
     happens. `power_thread_step()` forces `power_off()` after 20 s, with no STANDBY
     IMMEDIATE sent. For this drive that is less safe than before the fix, which always
     sent STANDBY. Every shutdown also takes 20 s.
  4. Over USB (`usb_storage.c:1449`, START STOP UNIT, also new in this commit), every
     eject or stop fails with MEDIUM ERROR / WRITE ERROR. The host is never told the
     unit is safe to remove.

  The integration notes name this exact risk ("if iFlash bridge reports ERR on FLUSH ->
  every SYNC/eject fails, card never powers down, shutdown 20 s") but leave it to a
  device test. Points 2 (no idle power-off) and 3 (power cut without STANDBY) are not in
  the notes. Points 1-3 apply to any persistent flush failure: the PATA timeout and the CE-ATA
  5 s timeout as well as ERR/DF.
- **Proposed fix:**
  - Have `ata_flush_cache()` report a refusal (ERR/DF after the command completed, i.e.
    `RET_ERR(5)`) separately from a timeout or not-ready. In `ata_sleepnow()` and in the
    keep-power branch, treat a refusal as the Video does: log it, add a one-time
    `health_note`, and go on to STANDBY IMMEDIATE and power-down.
  - Keep "keep power and retry" for timeouts only. Even there, don't use
    `ata_set_active()` to schedule the retry, because that resets the timestamp powermgmt
    uses. Use a separate retry tick, or `ata_last_activity_value = current_tick -
    ata_sleep_timeout + RETRY` without touching what `ata_last_disk_activity()` returns.
    Also cap the retries, for example proceed with STANDBY after 3 failed flushes.
  - For USB, a refusal could answer GOOD as before. That is debatable; at least make
    SYNC/STOP and sleepnow consistent.

### 2. MEDIUM: a retryable remove or rename failure during the commit swap now deletes an intact database

- **Commit:** `d39ec39bf3` (tagcache: commit swap that survives a cut, checked by the journal)
- **Where:** `apps/tagcache.c`, `commit_swap()`. On
  `(remove_db_file(to) < 0 && errno != ENOENT) || rename_db_file(from, to) < 0` it calls
  `commit_drop()`, which removes the `*_new` files, the live database (`remove_files()`),
  the scan files and the journal. The same function runs in boot recovery through
  `commit_recover()`.
- **Why it is new:** before, `commit_swap()` returned false and `commit()` went to
  `commit_error` with `journal_written == false`. Nothing was undone, the SWAPPING journal
  stayed on disk, and the next `commit()` (which calls `commit_recover()` first) or the
  next boot retried the swap. The commit message says the drop is deliberate ("A failed
  remove or rename drops it too, rather than leave the files mixed"). But it also fires
  when nothing is mixed yet.
- **Failure scenario:**
  1. During a library update, the first step of the swap (i = 0, the master) hits a
     transient error. Examples are an EIO from the card (an SD behind the iFlash timing
     out once), or ENOSPC when `rename` needs a new directory cluster in `.rockbox` on a
     full card.
  2. At that moment nothing has been swapped: the old database is complete and
     consistent, and the `*_new` files are complete too.
  3. `commit_drop()` deletes both. The user loses the library database, including play
     counts and ratings, which the rebuild cannot restore.
  4. A retry at the next boot would have completed the swap with no loss. The same
     applies to a failure halfway through the loop: the files are mixed, but the journal
     and the remaining `*_new` files are enough to finish the swap later.
  5. In boot recovery the drop is equally needless for a one-time I/O error.
- **Proposed fix:**
  - On a remove or rename failure, leave the journal in place and return false: no drop,
    and set `tc_stat.ready = false` so the mixed state is not browsed. The next
    `commit()` or boot retries through `commit_recover()`.
  - Reserve `commit_drop()` for `swap_whole()` failing after a complete pass, i.e. a file
    really lost.
  - If a retry limit is wanted, count the attempts in the journal and drop only after N
    failed retries.
  - At the very least, when the failure comes before the first rename succeeded, call
    `commit_undo(&journal)`: the old database is intact, so only the new files go.

### 3. LOW: on the Video, eject now fails on a drive that refuses FLUSH, while that drive's sleep path tolerates the refusal

- **Commit:** `bdd0f3c9b1` (usb_storage part; shared code, so it changes ipodvideo)
- **Where:** `firmware/usbstack/usb_storage.c:1449-1455` (START STOP UNIT). `flush_drive()`
  returns `ata_flush()`, which is -3 on ERR/DF in `drivers/ata.c:428-429`.
- **Failure scenario:** on an ipodvideo with an adapter that sets ERR on FLUSH CACHE,
  "Eject" on the Mac now gets a CHECK CONDITION on START STOP UNIT, where it previously
  got GOOD. Meanwhile `ata_sleepnow()` on the same firmware treats the same -3 as harmless
  and powers down. The integration notes list this as an intended Video behaviour change,
  but the two paths now disagree about what a refusal means.
- **Proposed fix:** decide once. Either the refusal is harmless (accept -3 in flush_drive()
  for STOP, as sleepnow does) or it is fatal (then sleepnow should not ignore it either).
  This ties in with finding 1.

### 4. LOW: the database master is briefly absent during the commit swap. A lookup that opens it then fails and clears `tc_stat.ready` until the commit finishes.

- **Commit:** `d39ec39bf3` (tagcache: commit swap that survives a cut)
- **Where:** `apps/tagcache.c` `commit_swap()` does `remove_db_file(to)`, then
  `rename_db_file(from, to)`. Between the two, `database_idx.tcd` does not exist.
  `open_master_fd()` (`:1207-1212`) sets `tc_stat.ready = false` on ENOENT.
- **Why it is new:** the old rename over an existing name went through
  `file.c:rbfs_rename()`. That writes the new entry first and removes the victim
  afterwards, so the name always resolved to one of the two files and never to ENOENT.
- **Failure scenario:** a library update commits while music plays. During the remove and
  rename (several sector writes; the tagcache thread blocks on ATA and other threads run),
  a thread reaches a master read that does not wait on `read_lock`. Examples are
  `get_index()` with `masterfd < 0` (`:2217-2221`) when the RAM cache is off, and
  `tagcache_find_index()` → `find_index()`. That lookup fails, so for example the track's
  database tags or stats are missing for that call, and `tc_stat.ready` reads false until
  `tagcache_commit_finalize()` resets it a moment later. Readers that go through
  `tagcache_search()` wait on `read_lock` and are not affected. No data is lost, so this is
  low; I found no path that drops the database because of it.
- **Proposed fix:** none needed for correctness. If wanted, have `open_master_fd()` skip
  the `ready = false` while `read_lock > 0` (a commit is under way), or keep the readers
  of `get_index()` / `find_index()` behind `read_lock` as `tagcache_search_init()` is.

## Side note (not a regression)

F-24 and F-06 (`f2ff813687`, `061bbedcdc`) leave values that the buggy firmware already
wrote to config.cfg as they are: `night volume: 11` (95 %), and `night old limit: 6` /
`night old volume: 6` after the old clamp. These load unchanged after the update, so the
user keeps the +6 dB cap or the 95 % night volume until setting them again. This is a fix
that does not clean up old data, not a problem the fix introduced. A one-time migration
could treat `night old limit == 6 && night old limit step == 100` as Off on CS42L55, or
PORTING.md could note it.

## Checked and found fine

For each commit, the specific risks named in the task were checked.

- **`c9b483aa92` (F-11, LCD powersave when already asleep):** `lcd_ispowered` is set in
  `lcd_init_device()` (`:834`). The early return happens under `lcd_mutex`. lcd_awake is
  unchanged.
- **`150189b743` (PERF-03, LCD DMA semaphore):**
  - In `pl080.c:149-158`, `tasks_done++` comes before `cb_fn`, so "channel idle" implies
    "already released".
  - The release comes from the IRQ, and `semaphore_release` is IRQ-safe.
  - `TIMEOUT_NOBLOCK` never reaches the `ASSERT_CPU_MODE` in `semaphore_wait`, so it is
    safe in the panic path and in IRQ context.
  - The sleeping wait is guarded by `irq_enabled() && is_thread_context()`. On the panic
    screen (IRQs off) it polls. `lcd_powersave` polls.
  - Max count is 1 with a stale-count drain before each queue. A completion between the
    check and the wait is kept, so there is no lost wakeup. A HZ/10 timeout falls back to
    polling.
  - There is one waiter at a time under `lcd_mutex`, and the recursive lock from
    `lcd_awake` → `lcd_update` is fine. The semaphore is initialised before the first
    transfer, and `lcd_update` is a no-op before init (`lcd_ispowered` false).
- **`bdd0f3c9b1` (F-01), apart from findings 1 and 3:**
  - The PASS_RC bit widths (3) are consistent.
  - `ata_flush()` now checks `ata_powered` under the mutex. Rockbox mutexes are recursive
    and no caller holds `ata_mutex`.
  - The early return in `ata_sleepnow()` when unpowered matches the old behaviour, where
    `ata_power_down` returned anyway.
  - STANDBY is skipped if the drive is never ready. The keep-power branch sets `ata_kept`
    only on success. The CE-ATA path now propagates errors, which is consistent.
  - START STOP UNIT is preceded by `wait_for_writes()` (`usb_storage.c:1215`), so
    write-behind data is on the disk before the flush.
- **`b0e70af465` (DW 100 µs NAK/disable waits):** only the timeout constants change.
- **`c6d1538c2a` + `359369e42b` (F-07):**
  - `usb_dw_flush_endpoint()` sets `busy = false` and does not complete the transfer, so
    no completion comes and the single `semaphore_release(&slots_free)` in
    RECEIVING_BLOCKS is correct. A late XFRC is ignored because `busy` is false.
  - The control request runs in the USB thread (`usb_signal_transfer_completion`), so
    disabling the target IRQ around the flush is legal.
  - S5L8702 has `USB_STATIC_ALLOC`, so `receiving_commands()` is always true.
  - ipodvideo (ARC) is unchanged: the guard `USB_HAS_RESET_ENDPOINT` covers ARC, and
    isp1583 keeps the old `#else` branch.
- **`8ff5eb53b8` (F-02, FAT bounce mutex):**
  - Lock order is always bounce mutex → ata_mutex. The ATA driver never calls into fat,
    and the USB writer bypasses fat.
  - `transfer()` does not recurse. The mutex is initialised once and before any mount.
  - Priority inheritance covers the UI-thread versus background-thread case.
  - The other use of `FAT_BOUNCE_BUFFER` (`fat.c:3925`, file map) refuses unaligned
    buffers and does not touch the bounce buffer.
- **`d39ec39bf3` (F-03), apart from findings 2 and 4:**
  - Old journals are told apart by length. `offsetof(commitid)` equals the old `sizeof`
    (all int32, no tail padding). An old BUILDING-state journal is undone with the old
    fields only. An old SWAPPING-state journal drops the database, as the commit says.
  - A new journal read by an older firmware: its `read(sizeof old)` succeeds, so a
    downgrade still works.
  - Size check: the sizes are taken from `*_new` right after they are written and before
    the swap. Nothing writes to these files between the journal write and `swap_whole()`.
    At recovery, `tagcache_init()` / the main thread do not write the master before the
    tagcache thread's `commit_recover()`: `update_master_header()` needs `tc_stat.ready`,
    which is false. Runtime writes are in place and do not change size or commitid. The
    order mark is excluded. So I found no path where a good database fails the size and commitid check. A failed remove or rename does drop it, though: see finding 2.
  - Cut analysis: `fat.c`'s `add_dir_entry(DIRENT_RENAME)` frees the old entries in their
    own commit before writing the new ones, so a cut cannot leave two names on one chain,
    which a later `remove(to)` would free under the other. A cut between remove and rename
    is finished by the next boot. A cut inside the rename loses both names, and
    `swap_whole` catches that.
  - The `swap_names()` index mapping (master, N sorted tags, Sort, Order) is correct with
    and without `TAGCACHE_SORT_FIELDS`. The static assert holds.
- **`36fd016486` / `606702473d` / `23b49156c3` (F-12, playback pins):**
  - Every path after `buf_pin_handle(true)` either unpins and returns (the frequency
    switch) or reaches `audio_finish_load_track_exit`, which unpins under
    `if (track_id3)`. The only earlier goto has `track_id3 == NULL`, so the pins balance.
  - `audio_finalise_track_change` now uses the saved hid. `bufgetid3()` of
    `ERR_HANDLE_NOT_FOUND` gives NULL, which wipes as before.
    `audio_auto_change_frequency(id3_get(PLAYING_ID3))` rejects a wiped entry through
    `valid_mp3entry`.
  - The `audio_on_skip` reorder is fine.
- **`0c314c5028` (F-26):**
  - `SONG_GIVEN_UP` 0x10 sits in flag bits 24-31 (bit 28). It does not collide with
    SEEN 0x80, STALE 0x40 or PROG_TRIED 0x20, and no code compares whole words.
  - Sums are always real when `itunesdb_song_picture()` is called: inbox sums, quick sums
    or `sum_picture()`. Zeroed songs also have `pic_size` 0, which `picture_given_up`
    rejects.
  - The forced save happens only on a by-path give-up, at most once per crashing picture,
    so there is no write on every boot.
  - The Finder-path limitation is the one the integration notes already state (ipodcolor
    only).
- **`3ad473a167` (F-28) and the conflict-resolved region in `cover_make()`:**
  - The `given_up:` label skips decode and timing. `decoded` stays true, so
    `covers_keep(album, NULL)` → COVER_BAD and `covers_making_end()` run.
  - The decode-times block sits inside the decode branch and only reads `img_times`.
  - The marker is on the keep list.
  - Each decode costs two small writes to `covers.mak`, but only for covers not yet kept.
    Kept covers are not decoded again, so card wear is negligible.
- **`ed20e67278` (PERF-01) and `a3504d9e90` (vorbis 260):**
  - Chunks stay within `packet_remaining`, which is one page in Ogg, so
    `lseek - after_eq` is the position after the `=`.
  - `after_eq ≤ value_read` always holds, because the chunk is bounded by the comment's
    remaining length and by `sizeof(path)`. The file position after each comment is
    unchanged.
  - A comment with no `=` and an empty comment are both handled.
  - The 260-byte exception only ignores a 0-byte skip at the packet end.
  - Clobbering `id3->path` during a failed parse is restored by `get_metadata_ex()` on
    success, and the entry is wiped on failure.
- **`a3a8b4f813` (PERF-05):** ARM_ARCH ≥ 5 in Rockbox means ARMv5TE, so the packed
  multiplies exist.
- **`9d15d46858` (PERF-06):** only section placement changes. The FLAC code goes to the
  codec's IRAM; the DSP filter and dither go to the core's IRAM, which plugins do not
  overlay.
- **`430eb9294b` + `cfec08af76` (F-10):**
  - The target is clamped to the last sample.
  - The back-off loop ends: `approx_bytes_per_frame` doubles, `pos` falls monotonically
    until it is clamped to `lower_bound`, and then `pos > lower_bound` is false and the
    old failure path runs.
  - The added `seek_buffer(orig_pos)` on the bounds failure is correct.
- **`d75a5f1940` / `c56d573b75` (F-04/F-05):**
  - Both are guarded by `HAVE_RW_ATA_FLASH_KEEPS_POWER`, and F-04 additionally by
    `!SIMULATOR`. A stock HDD (isssd false) is unchanged.
  - `spindown(1)` below the safe battery level only flushes the drive cache and sends
    STANDBY. Settings are not saved.
- **`061bbedcdc` (F-06):** `NIGHT_OLD_DB_MAX` is 12 only under CS42L55 and 6 otherwise, so
  ipodvideo and ipodcolor are unchanged.
- **`f2ff813687` (F-24):** `volume_steps[0]` is 0 on the WM8758 and WM8975 tables, so
  ipodvideo behaves identically.
- **`80fce8f822` (F-14):** `HAVE_RW_DECODE_LIGHT_FOR_UI` is set in `ipodvideo.h` and
  `ipodcolor.h`, so the PP targets are unchanged. On ipod6g, `pcmbuf_decode_light()` is
  false and the hold stays.
- **`51d5b914a6` (F-15):** this is an upstream cherry-pick. `fetched` equals
  `!pcm_remaining`, which is true exactly when the callback fetched a new buffer. The
  mixer already primes two frames in `mixer_start_pcm()` before `sink_dma_start()`.
- **`7016a28d52` (F-09):** the clamp makes `rand() % 1` give `newpos = end`.
- **`95ae1547d8` (F-16):** disabling screensync twice is harmless.
- **`37caef5adf` (F-17):** the recovery is compiled for CPU_PP only. On S5L, the
  `0x8000023A` branch is reached exactly as before, because `(status & 0xff) == 0x3a`
  failed the removed branch anyway.
- **`68116be4ce` (F-08, dircache):** the loop always ends. A failed fit after `memchr` goes
  to the wrap or exhaust branch, and `p` past `end` exits through `p < end`.
- **`b8f49fad5d` / `0c22e6bf5d` (F-25/F-27):**
  - `actbl` is NULL only in progressive mode. Its two uses are behind `goto block_end` for
    progressive mode (colour and non-colour).
  - Only SOF assigns `progressive` (`jpeg_load.c:1145`), so the `mode` comparison fires
    only on a second SOF. EXIF thumbnails are skipped as APP segments.
- **`12cf9d4bba` (PERF-04a):**
  - The plugin API grows only on ipod6g, and `PLUGIN_API_VERSION` hashes
    `sizeof(struct plugin_api)`, so a stale plugin is refused.
  - `img_times` is diagnostics only. Concurrent decodes just mix their numbers, as
    documented.
- **`b154739de4` (PERF-04b):**
  - The yield points are the same as before, only gated. The longest stretch without a
    yield is 4 ms plus one MCU or one scaler row, the same unit as before.
  - `USEC_TIMER` wraps safely through unsigned subtraction.
  - `img_yielded` is shared between threads, which only shortens gaps.
- **`3969e834da` (PERF-04c):** the `-O2` rule keys on `MODELNAME`, and the simulator build is harmless. `--type=d` is the database tool, not a debug build.
- **`0ee2d07120` (list.c):** `parent` is the persistent list viewport. Restoring it before
  the scoped copy goes out of scope is correct, and the final `set_viewport(last_vp)` is
  unchanged.
- **`5d21d75be7` (tests):** I did not review the test code beyond checking that it is
  outside the firmware.

## Commit claims vs code

- `bdd0f3c9b1` says the ERR/DF check is "as drivers/ata.c does on the Video". The check
  is, but the Video's `ata_sleepnow()` then ignores a refusal (-3) and the port's does
  not. See finding 1.
- All other commit messages I checked match the code: d39ec39bf3, 359369e42b,
  c6d1538c2a, 150189b743, 8ff5eb53b8, d75a5f1940, c56d573b75, 0c314c5028, 3ad473a167,
  b154739de4, cfec08af76, ed20e67278, a3504d9e90, 9d15d46858 and 51d5b914a6.

## Re-review of follow-ups

Three follow-up commits were re-reviewed under the same rules (read-only, no build):
`f7bd58d7d1` (F-01), `1476007151` (F-03) and `c1e3062986` (jpeg_load).

### `f7bd58d7d1`: F-01 follow-up (my findings 1 and 3)

**Findings 1 and 3 are resolved.**

- A refusal (ERR/DF) now notes once and returns 0. The sleep goes on to STANDBY and
  power-off, and SYNCHRONIZE CACHE and the eject answer GOOD. This matches the Video's
  `ata_sleepnow()`.
- A flush with no answer in time is tried 3 times, `HZ` apart, on its own retry tick.
  `ata_last_activity_value` is no longer touched, so idle sleep and idle power-off
  (`powermgmt.c:1841/1954`) work again.
- On ipodvideo, START STOP UNIT is back to the original code (`#elif
  HAVE_STORAGE_FLUSH`, result ignored).
- The eject check is now only under `HAVE_RW_USB_EJECT_CHECKS_FLUSH` (ipod6g).

**The specific points asked about:**

- **Counts:**
  - `ata_flush_fails` is reset on success, on give-up and by `ata_set_active()`. Real I/O,
    `ata_spin()` and power-up all go through `ata_set_active()`.
  - In the keep-power branch, a give-up sets `ata_kept` and resets the count, so the
    dark-screen `ata_sleepnow()` gets its own 3 tries. That is as the commit says.
  - `ata_spin()` calls `ata_set_active()` without the mutex, so it can reset the count in
    the middle of a flush. The only effect is one more try. That is harmless on a single
    core.
  - The storage idle callbacks that run before each SLEEPNOW are one-shot and throttled.
    They cannot keep resetting the count.
- **Tick wrap:** `TIME_BEFORE(current_tick, ata_flush_retry_tick)` is wrap-safe.
  `ata_flush_retrying` can only stay set with a stale tick if no SLEEPNOW follows. A wrong
  answer would need about 2^31 ticks (~248 days) without any disk activity, and any
  activity or power-up resets the flag. Not reachable in practice.
- **Mutex:** the counters are written under `ata_mutex` in `ata_sleepnow()` and in the
  keep-power branch. The unlocked readers (Q_STORAGE_TICK) only decide whether to keep the
  drive active. Fine.
- **BOOTLOADER guard:**
  - The `health_log.h` include, both `health_note()` calls and the `static bool noted` are
    all under `#ifndef BOOTLOADER`.
  - `status` is still used in the `if` condition, so there is no unused-variable warning in
    the bootloader.
  - Firmware already includes `health_log.h` elsewhere (`usbstack/iap2/library.c`), so the
    include path exists.
- **`health_note()` from this context:**
  - It takes no lock, touches no file, and runs in thread context only. Its callers are the
    storage thread, the USB thread, the tagcache thread and the shutdown path, all CPU
    threads.
  - The cost is a 256-byte line buffer plus vsnprintf. The ATA thread stack is
    `DEFAULT_STACK_SIZE*4`; the USB stack is larger. Safe.
  - A note added during USB mode is only written at the next flush, after USB.

**New issue, NIT: the shutdown bound in the commit message is optimistic.**
- The message says "about 14-17 s" for a drive that never answers. It leaves out two
  things:
  - `shutdown_hw()` first calls `storage_flush()`, which is up to 6 s on PATA and has no
    retry logic.
  - Each try can take 6 s when the drive takes the command and then hangs.
- PATA worst case: 6 (storage_flush) + ~1 (tick) + 3×6 + 2×1 (retries) + 3 (ready wait
  before STANDBY) ≈ 30 s.
- CE-ATA: each `ceata_wait_idle()` is up to 5 s and the STANDBY sequence adds `sleep(HZ)`.
- So the power thread's 20 s forced power-off is still what ends a shutdown with a drive
  that never answers. The commit acknowledges that 20 s cut as the outer bound.
- This is no worse than before. A drive that doesn't answer would not take STANDBY either.
- **Fix:** none needed; only correct the number in the message or in PORTING.md.

### `1476007151`: F-03 follow-up (my findings 2 and 4)

**Finding 2 is resolved.**

- A failed remove or rename no longer calls `commit_drop()`.
- If nothing had changed yet (`untouched`), the journal is rewritten as BUILDING and the
  commit is undone with `commit_undo()`, which truncates the unsorted tag files back.
- Otherwise the SWAPPING journal stays for the next `commit()` or the next boot.
- `untouched` is computed correctly:
  - a remove that failed but still took the entry away makes `to`'s existence differ
    from `had`, so it counts as touched;
  - a fresh build (`to` was ENOENT) whose rename fails is undone.
- `commit_drop()` is now used only after a complete pass that `swap_whole()` rejects, and
  for an old-format SWAPPING journal.

**Finding 4 is resolved.** `swap_pending` is set for the whole swap. `open_master_fd()`
and `open_tag_fd()` then refuse without touching `tc_stat.ready`.

**The specific points asked about:**

- **Can `swap_pending` stick after a successful recovery?** No.
  - It is cleared by a successful `commit_swap()`, by `commit_drop()` and by
    `commit_undo()`, and every exit of a recovery goes through one of them unless the swap
    fails again.
  - `tc_stat.ready` (set false on failure) is recomputed after a successful recovery:
    - at boot, by `tagcache_thread()`'s `if (!tc_stat.ready || !tc_stat.readyvalid)
      tagcache_commit_finalize()`;
    - in-session, `update_and_reload()` → `commit_waiting()` (TEMP still exists, because
      a failed swap never removes the scan files) → recovery, then
      `if (!tc_stat.ready) tagcache_commit_finalize()`;
    - a full commit ends with `tagcache_commit_finalize()`.
  - After an in-session failure, the database stays off until the next import, library
    update or boot. That is the documented design. A failure again leaves it off but
    deletes nothing.
  - With the master missing (removed, rename failed), ipod6g's `first_build_due()` starts
    an import. Its `commit_waiting()` retries the swap first, and nothing removes files.
- **Initialize Now:** `Q_REBUILD` now calls `commit_undo(NULL)` first. That removes the
  `*_new` files and the journal and clears `swap_pending` before `remove_files()`.
  `restore_set_aside()` already called `commit_undo(NULL)`. Correct.
- **Readers:**
  - `tagcache_search_init()` waits on `read_lock` and checks `ready`.
  - `get_index()` / `find_index()` through `open_master_fd()` are refused cleanly.
  - `load_tagcache()` is guarded.
  - Runtime statistics: `tagcache_increase_serial()` returns -2 while `ready` is false, so
    playback skips the stats updates. They are lost while the swap is pending, which is
    the cost of having the database off.
  - The queued commands are kept: `command_queue_write()` returns when the master can't be
    opened, and so does commit's recovery.
- **Old journals:** unchanged from `d39ec39bf3`. A short SWAPPING journal is dropped and
  an old BUILDING journal is undone.

**New issue, LOW: a stuck command queue can block its caller while a swap is pending.**
- `queue_command()` (`tagcache.c` ~8347) loops forever (`sleep(1)`) while the 32-entry
  queue is full. Nothing drains it while `open_master_fd()` refuses.
- The callers that do not go through `tagcache_increase_serial()`'s ready check would hang
  after 32 entries. These are `tagtree.c:1880` (an audiobook part starting with no place)
  and `tagtree.c:9543-9544` (marking an episode).
- This hazard existed before whenever the master could not be opened. With this commit, an
  in-session pending swap makes it reachable for a whole session.
- Reaching it needs 32 such events before the next import or boot, so it is unlikely.
- **Fix:** in `tagcache_update_numeric()`, return early when `!tc_stat.ready`, as
  `tagcache_increase_serial()` does. Alternatively, have `queue_command()` drop the entry
  when the queue is full and the master can't be opened.

### `c1e3062986`: jpeg_load DC table pointer

**Fine.**

- `dctbl` is NULL only for `PROG_COEFS`. That path reaches `goto block_end` before
  `decode_dc_diff()` (`jpeg_load.c:2129-2158`), so the NULL is never used.
- `PROG_STREAM` (and `PROG_PLANES`/baseline) still form `&dc_derived_tbls[DC_select]`.
  For the stream, that is the first scan's selector, which the header check bounds
  (`DC_select > 1` refused at ~1365).
- The regression file `prog_stream_dc.jpg` covers this case.
- No behaviour change for valid files.
