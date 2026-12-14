# Review: RockWheel features on `ipod6g` (agent `rockwheel-features`, prefix `RW`)

Scope: RockWheel's own changes against Rockbox (`f3ffe789ef..upstream/main`) that the
`ipod6g` build compiles. Covered: the write-behind, the tagcache commit journal, the RAM
database's path tables, the atomic file writer (`file_write.c`), the cover and slot files,
`list_covers.dat`, the playlist tag and cover caches, the scrobbler, `health_log.c`,
`eq_files.c`, and some of `music_search.c`. I read the code and followed the call chains.
No harness was run, because none of the available tests exercises these paths.

Result: two findings, RW-01 (low) and RW-02 (medium). The RockWheel code in this area is unusually
defensive. Writes go through a temp name or an explicit journal. Every header read is
checked for magic, version, count and file size. Every slot computation was sized against
the 2 GB `off_t` limit. The parts I checked and found fine are listed at the end, so
later phases know what was covered.

---

### RW-01: USB write-behind leaks a ring slot on a Bulk-Only Mass Storage Reset during a write's data phase (DesignWare only)

- **Area:** rockwheel (write-behind, enabled on `ipod6g` by the port)
- **File:** firmware/usbstack/usb_storage.c:1046-1072 (`USB_BULK_RESET_REQUEST`),
  firmware/usbstack/usb_storage.c:526-531 (`write_slot()`),
  firmware/usbstack/usb_storage.c:637-643 (`usb_storage_init_connection()`),
  firmware/export/config/ipod6g.h:246 (`CONFIG_USBOTG USBOTG_DESIGNWARE`),
  firmware/export/config/ipod6g.h:355 (`USB_WRITE_BEHIND`)
- **Severity:** low. The mechanism is certain from the code. That a host actually reaches
  16 such resets without a new SET_CONFIGURATION is unlikely, so confidence in a real
  hang is low to medium.
- **Scenario:**
  1. The host sends WRITE(10). `handle_scsi()` calls `write_slot()`, which takes one
     `slots_free` count for the receive and arms the OUT endpoint into that slot. State
     is `RECEIVING_BLOCKS`.
  2. Before the data phase completes, the host gives up on the command and sends the
     class request Bulk-Only Mass Storage Reset (0xFF). A host does this, for example,
     after a command timeout when the disk stalls behind a full ring.
  3. RockWheel's handler releases that slot (`semaphore_release(&slots_free)`) only in
     the `CONFIG_USBOTG == USBOTG_ARC` branch. `ipod6g` is `USBOTG_DESIGNWARE`, so it
     takes the `#else` branch. That branch only re-arms the endpoint for
     `WAITING_FOR_STORAGE` and sets `state = WAITING_FOR_COMMAND`. The slot's count is
     never returned.
  4. `slots_free` is only re-initialised in `usb_storage_init_connection()`, that is, on
     SET_CONFIGURATION. Each such reset within one configuration lowers the ring by one
     slot: first less pipelining, which costs throughput.
  5. After 16 of them, the next WRITE's `write_slot()` blocks forever
     (`semaphore_wait(&slots_free, TIMEOUT_BLOCK)`) on the USB thread.
  6. The USB thread also handles `USB_EXTRACTED`. Unplugging then no longer hands the
     disk back to Rockbox, and the UI stays on the USB screen until a hard reset (hang).
  7. Context from the same branch, which is upstream Rockbox behaviour and not new: on
     DesignWare the OUT receive into the slot stays armed after the reset. The host's
     next CBW then lands in the slot, and `handle_scsi()` re-runs the stale CBW still in
     `cbw_buffer`. The protocol desync that follows makes repeated resets more likely,
     not less.
- **Evidence:**
  ```c
  case USB_BULK_RESET_REQUEST:
  #if CONFIG_USBOTG == USBOTG_ARC
      ...
  #ifdef WRITE_BEHIND
                if(state == RECEIVING_BLOCKS)
                    semaphore_release(&slots_free); /* its receive's slot */
  #endif
      ...
  #else
            if(state == WAITING_FOR_STORAGE) {
                usb_drv_recv_nonblocking(EP_OUT, cbw_buffer, MAX_CBW_SIZE);
            }
  #endif
            state = WAITING_FOR_COMMAND;
  ```
  - RockWheel wrote the ARC branch together with the write-behind. On the Video, the only
    target with `USB_WRITE_BEHIND` before the port, the `#else` branch with write-behind
    was never compiled. The port enabled `USB_WRITE_BEHIND` on a DesignWare target
    without the matching release.
  - On DesignWare, BOT's ClearFeature(HALT) after the reset does not abort the armed
    receive either. `usb_core_do_clear_feature()` (usb_core.c:1136) calls
    `usb_drv_stall(..., false)`, which reaches `usb_dw_set_stall()`
    (usb-designware.c:192). That only clears `STALL` and sets `SETD0PIDEF`. Only
    SET_CONFIGURATION (`usb_drv_cancel_all_transfers()`, usb_core.c:1155) and a bus reset
    cancel transfers. No other path frees the slot.
  - The `#else` branch is the Rockbox base's code unchanged (`git show
    f3ffe789ef:firmware/usbstack/usb_storage.c`, line 770 on): it re-arms only for
    `WAITING_FOR_STORAGE`, and its endpoint reset is `#if 0`.
  - Stale-CBW replay, checked for data corruption, with none found for normal hosts:
    - The host's next CBW completes the armed receive in slot s (a 31-byte short
      packet). `handle_scsi()` then re-runs the old WRITE CBW from `cbw_buffer`.
      `write_slot()` returns the same slot index, because `jobs_queued` did not move.
    - If the host retries the same WRITE, which both Linux and macOS do after a BOT
      reset, its data lands at the old WRITE's LBA. That is the same LBA with the same
      data, so the right blocks are written. The CSW carries the old tag, the host sees a
      phase error and resets again. This time the state is not `RECEIVING_BLOCKS` and the
      CBW receive is armed, so the protocol recovers.
    - If the host first sends TEST UNIT READY (Linux SCSI error handling), the device
      waits for data that never comes. The host times out, and the next reset leaks one
      more slot.
    - Only a host whose first command after the reset is a WRITE to another LBA would
      get its data written to the old LBA. I know of no host that does this, and it is
      upstream Rockbox behaviour, write-behind or not.
- **Proposal:**
  - In the `#else` branch, under `#ifdef WRITE_BEHIND`, release the slot when
    `state == RECEIVING_BLOCKS`, as the ARC branch does.
  - Better: also cancel the pending OUT transfer (`usb_drv_cancel_all_transfers()` or a
    per-endpoint abort) and re-arm `cbw_buffer`, so that the next CBW is read as a CBW.
    This fixes the stale-CBW replay too, and must be tested on the device with a forced
    reset (for example `sg_reset`/`usbreset` on Linux during a large copy).
  - Risk is low for the one-line release. The abort and re-arm touch the bulk-reset
    path, which RockWheel's comment says was hard to get right on the ARC.
  - `ipodvideo` is not affected: it is ARC, so the patch only touches the `#else` branch.
- **Status:** open

---

### RW-02: Tagcache commit recovery runs rename-over again after a cut inside one, which can leave the master file under its name twice (old master paired with new tag files)

- **Area:** rockwheel (commit journal)
- **File:** apps/tagcache.c:7122-7151 (`commit_swap()`), apps/tagcache.c:7199-7215
  (`commit_recover()`), apps/tagcache.c:1088 (`rename_db_file()`, "over the file named to"),
  firmware/common/file.c:1196-1215 (rename: new entry first, victim removed after)
- **Severity:** medium. The effect is wrong library contents that persist, and possibly
  more (see Evidence). The trigger is rare: power lost during the swap step of a commit.
  Confidence is low to medium: the dir-order outcome and the RAM loader's bounds on
  `tag_seek` were not verified.
- **Scenario:**
  1. After a sync, Updating Library commits. The journal is set to `SWAPPING`, and
     `commit_swap()` renames the `*_new` database files over the live ones: the master
     first, then each sorted index, the sort file and the order file.
  2. `rename()` onto an existing name works in two steps (file.c:1196-1215). First
     `fat_rename()` adds the new directory entry and frees the source's. Only then is the
     victim removed (`remove_stream_internal`).
  3. The battery dies or the user forces a reset (MENU+SELECT) between those steps. The
     master's name now has two directory entries: the victim (old master) and the new one.
     `PORTING.md`'s fstest records exactly this state at the FS level ("rename-over
     (zwischen neuem Eintrag und Löschen des alten)", dupname, also upstream).
  4. At boot, `commit_recover()` sees `SWAPPING` and calls `commit_swap()` again. The
     master's new file is gone, so its rename returns ENOENT, which is taken as "already
     done". The remaining sorted files are renamed to new ones, and the journal is
     removed. Nothing notices that the name is there twice.
  5. From then on, `open(database_idx.tcd)` returns whichever entry comes first in the
     directory. `add_dir_entry()` takes the first free run, and the database folder may
     have freed entries from earlier renames and removals, so the new entry can come
     before the victim.
  6. If the victim comes first, the old master is loaded with the new sorted tag files.
     Its `tag_seek` offsets point into other strings, so lists show wrong
     artists, albums and genres, or offsets go past `datasize` (I did not find a bounds
     check on `tag_seek` at load).
  7. The next commit's `load_master()` takes that old master as its base, so the wrong
     pairing is carried forward. Each later rename-over removes only the first entry it
     finds, so the duplicate is not reliably cleaned up.
- **Evidence:**
  - `commit_swap()`:
    `if (rename_db_file(TAGCACHE_FILE_MASTER_NEW, TAGCACHE_FILE_MASTER) < 0 && errno != ENOENT) return false;`,
    the same for each sorted index, sort and order file.
  - `commit_recover()`: `if (whole && j.state == JOURNAL_SWAPPING) commit_swap();`.
  - file.c:1196: "first, create the new entry so that there's never a time that the
    victim's data has no reference". file.c:1209: the victim removed afterwards
    (`remove_stream_internal(NULL, &newstr, ...)`).
  - `apps/file_write.h` documents the same hazard and avoids it for RockWheel's own
    files ("A rename over an existing name can leave that name twice after a cut ... a
    name is always freed before another file takes it"). The tagcache commit is the one
    journaled writer that still renames over.
  - No cross-file `commitid` check between the master and the tag files
    (`struct tagcache_header` has only magic, datasize and entry_count).
  - Possibly worse, unverified: if the old and new entries of the renamed file lie in
    different directory sectors and the cut falls inside `fat_rename()`, the source name
    and the master's new entry can share clusters. File bindings are keyed by
    directory entry (`fat_file_is_same()`), so the recovery's rename would remove the
    first "master" it finds as a separate victim. That may be the entry that shares
    clusters with the file being renamed, which would free clusters still in use
    (cross-link).
- **Proposal:**
  - Use the FW_CACHE order in `commit_swap()` for each pair: if `from` exists, remove
    `to` (ENOENT is fine), then rename `from` to `to`. A rename onto a free name never
    leaves the name twice.
  - The journal is still `SWAPPING`, so a cut between the remove and the rename is
    finished by the same function at the next boot: `from` exists and `to` doesn't.
  - Gating the remove on `from` existing keeps a repeated recovery from deleting an
    already-renamed file.
  - Risk is low: same files, same order, only the victim goes first. The code is shared,
    so `ipodvideo` changes the same way.
  - Test it with tools/fstest's rename-over interruption on the database files.
- **Status:** open

---

## Checked and found fine

**Write-behind (`usb_storage.c`, `WRITE_BEHIND`)**
- Ring discipline: `write_slot()` hands out slot `jobs_queued % 16` only after
  `slots_free` allows it. The writer releases slots only after `storage_write_sectors()`
  returns. A receive therefore never lands in a slot still queued or being written.
- Merging: it stops at slot wrap (data not contiguous), at a short last chunk, at a change
  of LUN or sector, and at 256 sectors. It consumes `jobs_ready` with a zero timeout,
  which keeps the counts in step.
- Every other command calls `wait_for_writes()` before it runs. That covers READ, TEST
  UNIT READY, SYNCHRONIZE CACHE, START STOP and PREVENT/ALLOW. Reads never see stale
  data, and an eject happens only after the ring is drained.
- FUA waits for the writes.
- A failed write is reported once as a deferred error on the next command. If the
  connection ends first, it is counted in `health.log`.
- Unplug or reconfigure: `usb_core_exit()` calls `usb_core_do_set_config(0)`, which calls
  the driver's `disconnect()`, which calls `wait_for_writes()`. All of this runs before
  `usb_release_exclusive_storage()`, so the FAT is never remounted with sectors still
  queued. A bus reset with a config takes the same path: `USB_NOTIFY_BUS_RESET` on the
  USB thread runs `usb_core_handle_notify()`, then `usb_core_do_set_config(0)`
  (usb_core.c:1497), then `disconnect()`.
- The paths for an unexpected length, a failed transfer and a filter failure each release
  their slot.
- No thread slot left: the fallback writes synchronously from `queue_write()`, so it
  cannot deadlock.
- All of this runs on the USB thread. Completions come through `usb_signal_transfer_completion`,
  not from the ISR, so the blocking `semaphore_wait` is legal.

**Tagcache commit journal (`tagcache.c` 7100-7215, 7757-7990)**
- The journal (`BUILDING`) is written and closed before any in-place append to the
  unsorted tag files and before any `.new` file.
- `SWAPPING` is written before the first rename. `commit_swap()` treats ENOENT as already
  renamed, so it is idempotent if cut again.
- A torn or short journal (`read != sizeof` or bad magic) is undone: the `.new` files are
  removed. The tag files are not truncated in that case, but by construction nothing was
  appended before a whole journal existed.
- A failed journal write leads to `commit_undo()`. No loop: a journal that cannot be
  removed is simply undone again at the next boot.
- Not fine: a cut inside the rename-over itself. See RW-02.

**`file_write.c` (FW_CACHE / FW_KEEP)**
- Name length is checked (`len + 5 > MAX_PATH`).
- `.tmp` → `.new` → `.old` ordering is correct. Recovery prefers a whole `.new`, then
  `.old`, and copies instead of renaming when only one copy exists.
- Static name buffers are used under `fw_mutex`.
- Large writes in `fw_put` bypass the buffer correctly.
- A short write or a failed close keeps the old file.
- `fw_mutex` is not taken while another lock is held, as far as the callers I traced go.

**Cover files and large-library arithmetic (`itunesdb.c` parts live with `HAVE_RW_NO_ITUNES`)**
- `COVER_SLOT` is 81920 B. Slots run from 1 to 26000, so the maximum offset is 25999 ×
  81920 + 80000, about 2.13e9, which is below 2^31. `art->offset` is `uint32_t`.
  `#error` guards 15-bit slots.
- `SLIDE_SLOT` is about 38 KB, so 26000 slots take about 1 GB.
- `COVER_LARGE_SLOT` is 116736 B, so `COVERS_LARGE_MAX` = 18396. That fits the `uint16_t`
  in `large`, and `large_used()` is sized for it.
- `write_slot()` (itunesdb.c:9885) pads from EOF instead of seeking past it, which
  respects Rockbox's `lseek` refusing positions past EOF.
- The large picture's header is written last, so a cut slot is never taken.
- `covers_table.h`: `uint16_t slot/large` hold up to 26000. The inbox header and entries
  are validated (`covers_inbox_header_ok`, `covers_inbox_entries_ok`).

**`list_covers.c`**
- The file is made whole beside its name and then put in place.
- Load checks magic, version, side, commit id, count and table hash. The slot is checked
  against `h.slots`, and a short read frees the handle.
- Remake: an old header with `count >= NO_SLOT` is ignored. The `remade` count is capped
  at 65536. Buffer need is computed before use.
- Slots are aligned to `MAX_VARIABLE_LOG_SECTOR` (4096). `list_covers.c` is the only
  `file_map()` user, so there is no other 512/2048-alignment assumption that breaks on
  4 KB sectors.
- `SLOT_SIZE` is 4096, and 65519 slots take at most about 268 MB.

**Playlist tag and cover caches (`library_playlists.c`, port code; also `HAVE_RW_*`)**
- `.tag` files go through `fw_*` FW_CACHE. The reader checks magic, version, playlist
  size and time. Title and artist lengths are bounded by `room`, and a short read closes
  the file.
- `covers.key` / `covers.pix`:
  - The pix slot is written and closed before its key entry.
  - `head.count` is clamped to the whole entries in the file, so a cut after the entry
    and before the head rewrite is overwritten next time.
  - A cut after the pix write leaves only an orphan slot.
  - A short or full-card pix write is followed by `at = size / BIG_BYTES`, which rewrites
    that slot.
  - `lp_cover.song` is `int16_t`, but `LP_MAX` is 32000, so it cannot overflow.
- `lp_covers_all()` runs modally on the UI thread under Updating Library, so it never
  runs at the same time as the playlist view's `covers_keep()`.

**RAM database tables (`tagcache.c` 1405-1990)**
- `find_path_hash()` and `ram_path()` pin their handles. `ram_path_add()` checks pool
  room and clears `ram_paths_whole` on overflow.
- `ram_kinds_refresh()` re-fetches `ram_kinds()` after each yield. All accessors bound
  `idx_id` against the counts.

**Scrobbler (`scrobbler.c`)**
- Append with header and newline repair, `ftruncate` back on failure, and the lines kept
  in memory.
- The buffer stays pinned across the yielding write. The flush takes `flush_mtx` then
  `log_mtx`, in that order everywhere.
- A cut leaves at most one torn line, which the next write terminates.

**`health_log.c`**
- `health_note` / `health_flush` are lock-free, which is correct on one core:
  - no caller is in IRQ context (all are threads: UI, USB, tagcache, plugin);
  - `health_flush` has only UI-thread callers (misc.c:400, 1013);
  - the snapshot-and-memmove keeps lines that arrive during the yielding write;
  - a line cut to 255 chars still gets its newline inside `line[256]`.

**`eq_files.c`**
- Table and folder bounds: `EQ_FILES_MAX` 256 with `uint8_t last[]`, so index ≤ 255;
  `EQ_TOP` 0xff with `next_id` checked; names truncated to `EQ_NAME_MAX`; path length
  checked against `EQ_PATH_MAX`; file size capped.

**`music_search.c` names file**
- Version, commit and count are checked, and each entry's lengths are bounded against the
  chunk end before use. One 1-byte read of `name[name_len]` may come before the bound
  check, but it stays inside the static chunk buffer and breaks right after, so there is
  no failure.

**CPU boost balance**
- Scanned every `cpu_boost(true)` in tagcache, tagtree, list_covers, itunesdb,
  library_playlists, music_search, album_header, menu_cover, artist_rows, eq_files and
  ipod_playlists for returns while boosted.
- The only hit, `itunesdb.c` `db_load()`, is undone by `db_unload()`, and the iTunesDB
  import is compiled out by `HAVE_RW_NO_ITUNES`.

**Pictureflow on single core**
- The COP paths are under `PF_COP_FROM` / `PF_SHOW_ON_COP`, which are not set with
  `NUM_CORES == 1`.
- `PF_USEC_TIMER` on S5L8702 is `TECNT`, the same counter as the kernel's `USEC_TIMER`
  (s5l87xx.h:865). It is a free-running 1 MHz counter, and the code uses unsigned
  differences.

**Cover reads against Updating Library's cover writes (`itunesdb.c`)**
- Every frame and slide reader takes `art_lock` through `lock_art()`: `load_art()`,
  `itunesdb_load_art_rows()`, and the slide and frame loaders that `list_covers.c`,
  pictureflow and `menu_cover.c` reach through the plugin API.
- The writers hold the same lock: `write_frame`, the large slot (itunesdb.c:10388), and
  the making around 11041-12154.
- The large slot is also written header-last, so a reader never sees a half slot.

## Not covered (time)

- `menu_cover.c`, `cover_palette.c`, `album_header.c` decoding bounds.
- `tagtree.c` beyond the `file_write` callers.
- Pictureflow's `buf_ctx`: it never runs during Updating Library, which is modal on
  the UI thread, and so is Cover Flow.
