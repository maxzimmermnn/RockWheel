# Review agent `port`: the port diff `upstream/main..ipod6g`

Scope: every Tier-A change in `upstream/main..ipod6g` (40 files), the config headers
(`ipod6g.h`, `ipodvideo.h`, `ipodcolor.h`, `config.h`), and the eight cherry-picks (conflict
resolution and interaction with RockWheel only). Method: reading the code and following the call chains,
comparing `build-review-ipodvideo` objects with `build-ipodvideo-base` (both read-only), and using
`build-review-ipod6g/rockbox.map` and the device logs in `../device-logs-2026-12-0{4,9}/`.

Two findings. Both come from the same port change, `HAVE_RW_ATA_FLASH_KEEPS_POWER`
(`7ea3bce219`). All other questions are answered in the sections after the findings, with the numbers.

## Findings

### PORT-01: While the screen is lit, the battery is never measured (flash kept powered counts as "disk active"), so the low-battery shutdown cannot trigger

- **Area:** port
- **File:** firmware/target/arm/s5l8702/ipod6g/storage_ata-6g.c:582-586, 597-600, 1317-1359;
  firmware/powermgmt.c:1155-1174, 1918-1923
- **Severity:** medium. With the default 10 s backlight timer the screen goes dark soon after the
  last input, sampling resumes, and the reading catches up. The full failure needs the conditions
  below, starting at 8 % or more.
- **Scenario:** On battery, the screen stays lit for a long time. Ways this happens:
  Backlight "Always On"; a plugin that ignores the backlight timeout (`backlight_ignore_timeout()` /
  `backlight_force_on()`: photos, lrcplayer, the games, test_disk, about 30 plugins); or continuous
  browsing with a long backlight timer. Call chain:
  1. After `ata_sleep_timeout` of idle time, the storage tick posts `Q_STORAGE_SLEEPNOW`.
     `ata_event()` takes the new branch: `ata_keeps_power()` is true, so the cache is flushed,
     `ata_kept = true`, and the card stays powered (`ata_powered == true`).
  2. Every later `Q_STORAGE_TICK` asserts the disk active for as long as the backlight is on.
  3. On the 6G, `ata_disk_is_active()` is `return ata_powered;`, so `storage_disk_is_active()` is
     true for the whole lit period. Since `Q_STORAGE_WAKE_AHEAD` it is also true from the moment the
     backlight comes on, even without any disk access.
  4. `power_thread_step()` calls `average_step()` and `battery_status_update()` only if
     `!storage_disk_is_active() || usb_inserted() || charger`, or else if `percent_fast < 8`.
     `ipod6g` has no `CURRENT_MAX_DRAW`, so `HAVE_BATTERY_LEVEL_HOLD` is off and `percent_fast` is
     `percent_now`. The voltage filter and the percentage are therefore frozen at their value from
     when the screen lit.
  5. The frozen percentage never drops below 8, so the low-battery branch never runs either.
     `query_force_shutdown()` (from `power_thread_step` and `handle_auto_poweroff`) compares
     the frozen `voltage_now`.

  Result: the battery level shown does not move, there is no low-battery warning or clean
  shutdown, and the battery runs flat until the PMU cuts power. Settings, resume position,
  playback log and scrobbler lines held in RAM are lost, and any write in progress at that moment
  is cut. On the Video, the "kept" state of `drivers/ata.c` is `ATA_SLEEPING`, and
  `ata_disk_is_active()` is `ata_state >= ATA_SPINUP` there. So the Video samples normally, and this
  problem exists only on `ipod6g`. Before `7ea3bce219`, the 6G powered the card down after
  the idle timeout and sampled as well.
- **Evidence:** `storage_ata-6g.c` `ata_disk_is_active()` returns `ata_powered`; the kept branch
  at 1331-1343 never clears it; `powermgmt.c:1155` is the sampling condition; `powermgmt.h:156`
  gives `HAVE_BATTERY_LEVEL_HOLD` only with `CURRENT_MAX_DRAW`, which `ipod6g.h` does not define
  and `config.h`/`powermgmt.h` give no default for (grepped).

  The kept path is proven to engage on this card: the 20 s shutdown observed on the device on
  2026-12-09 (PORTING, "Ausschalten dauerte etwa 20 s") was this same state, the card held powered
  by the lit screen, so `ata_disk_isssd()` is true for the iFlash.

  Confidence: high for the mechanism. The frozen battery reading itself has not been observed yet,
  because with the default timer most of the time is dark and sampled.
- **Proposal:** sample the battery while the disk is flash. The skip exists for a spinning disk's
  current draw.
  - In `power_thread_step()`, under `#ifdef HAVE_RW_ATA_FLASH_KEEPS_POWER`, add
    `|| ata_disk_isssd()` (or a storage-layer "is flash"), so that only `ipod6g` changes.
  - Alternative: report "not active" while `ata_kept`. This would also change `list_covers`'
    read-ahead and `shutdown_hw()`, so the first option is safer.
  - Risk: low. `ipodvideo` is not affected if the change is guarded by the 6G-only macro.
  - Check on the device: Backlight Always On on battery, then watch the percentage and the
    `health.log` battery lines.

### PORT-02: A critical-battery shutdown wakes the flash and then waits for the backlight timer (up to the 20 s forced power-off)

- **Area:** port
- **File:** firmware/target/arm/s5l8702/ipod6g/storage_ata-6g.c:1081-1087, 1331-1359;
  firmware/powermgmt.c:1449-1468, 1918-1923
- **Severity:** low
- **Scenario:** The battery reaches the shutoff voltage.
  1. `handle_auto_poweroff()` calls `backlight_on()` and then `sys_poweroff()`.
  2. `backlight_on()` posts `storage_wake_ahead()`, so the sleeping card is powered up (about 330 ms
     of power-up at critical voltage).
  3. `clean_shutdown()` → `shutdown_hw()`: `battery_level_safe()` is false, so `storage_spindown(1)`
     is skipped and `ata_sleep_asked` stays false (the shutdown fix `40bb44ffc7` only covers the
     safe-battery path).
  4. `while (storage_disk_is_active()) sleep(HZ/10);` now waits for the idle timeout. After that,
     SLEEPNOW goes into the kept branch while the screen is lit, and the loop waits until the
     backlight timer runs out.
  5. Before the port, the 6G driver ignored `Q_STORAGE_WAKE_AHEAD`. A card that had already powered
     down stayed off, `storage_disk_is_active()` was false, and this wait took about 0 s. Now it
     takes about 10 s with the default timer. With a timer of 20 s or more, or Always On, the power
     thread's 20 s `shutdown_timeout` hard-cuts power with the card idle and powered and no STANDBY.
     The cache was flushed when the card was kept, and nothing is written on this path.

  So the effect is extra seconds at the worst battery level, which raises the brown-out risk, rather
  than data loss.
- **Evidence:** `powermgmt.c:1449` `if (battery_level_safe()) { … if (storage_disk_is_active())
  storage_spindown(1); }`; `powermgmt.c:1921` `backlight_on(); sys_poweroff();`;
  `backlight.c:627` `storage_wake_ahead()` when lighting up; `ata_keeps_power()` ignores the
  shutdown unless `ata_sleep_asked`.
- **Proposal:** have the 6G driver stop keeping power once a shutdown has started, whatever the
  battery level. For example, `shutdown_hw()` could call `storage_spindown(1)` outside the
  `battery_level_safe()` block under `HAVE_RW_ATA_FLASH_KEEPS_POWER`, or `ata_keeps_power()` could
  also test a shutdown flag. Optionally skip `Q_STORAGE_WAKE_AHEAD` when `!battery_level_safe()`.
  Risk: low; 6G-only.

## Question 1: guards complete and correct?

Every `HAVE_RW_*` macro, where it is defined and how it is used:

| Macro | Defined | Replaces / guards | Verdict |
|---|---|---|---|
| `HAVE_RW_ATA_WAIT_CONTROL` | `config.h` (ATA and not `IPOD_6G`) | `list_covers.c` `READ_YIELDS`/`READS_SPIN` (was `CONFIG_STORAGE & STORAGE_ATA`) | Video: identical. 6G: no `ata_spin_waits` (driver lacks it), correct |
| `HAVE_RW_USB_SCREENS` | `ipodvideo.h`, `ipodcolor.h` (both inside the `USB_IPOD_IDENTITY` block), `ipod6g.h` | `USB_IPOD_IDENTITY` in `usb_screen.c/.h`, `classic_power.c/.h`, `misc.c`, `usb.h`, `usb_storage.c` (`usb_storage_ejected`), `apps/SOURCES` | equivalent on Video/photo. On 6G, `HAVE_USB_ASK` stays off (`usb.h:110` needs `USB_IPOD_IDENTITY`), and every `HAVE_USB_ASK` block in `usb_screen.c` is guarded. `ejected[]` is maintained without the identity (`usb_storage.c:448/451/1177/1451`) |
| `HAVE_RW_LARGE_LIBRARY` | all three | `IPOD_VIDEO || IPOD_COLOR` in `tagcache.c` and `settings_list.c` | equivalent; 6G gets it |
| `HAVE_RW_PANE_SHORT_NAMES` | `ipodvideo.h`, `ipod6g.h` | `IPOD_VIDEO` in `root_menu.c` | equivalent |
| `HAVE_RW_LCD_HOOKS`, `HAVE_LCD_TINT` | 6G | `lcd-s5l8702.c` | see question 4 |
| `HAVE_RW_NO_ITUNES` | 6G | `itunesdb.c` (`db_stamp`, `read_device_name`, `itunesdb_synced_path`), `tagcache.c` (`finder_dir`, first build), `tree.c`, `library_playlists.c` | complete: every iTunesDB, Play Counts and ArtworkDB reader goes through `db_stamp()` |
| `HAVE_RW_VORBIS_LYRICS`, `_PLAYLIST_FILE_VIEW/_COVERS`, `_SPLASH_PLAQUE`, `_COVER_FLOW_PLAYS_ON`, `_PF_EDGE_AA`, `_BOOT_TIMES`, `_ATA_FLASH_KEEPS_POWER`, `_COVER_QUICK_SUMS` | 6G only | new code only | Video: compiled out |

Other guards that still exclude `ipod6g`. I grepped all of Tier A for `IPOD_VIDEO`, `IPOD_COLOR`,
`CPU_PP`, `PP502x`, `HAVE_CODEC_COP`, `NUM_CORES`, `USB_IPOD_IDENTITY`, `USB_APPLE_DISK_MODE`,
`HAVE_USB_ASK`, `probed_ramsize`, `UNCACHED_ADDR`, `IPOD_ARCH`, `MEMORYSIZE`; 416 hits. Each one
that touches 6G is either correct for 6G or a decision already recorded in `PORTING.md`:

- Correctly PP-only:
  - `core_alloc.c` (`probed_ramsize`, panic record via `UNCACHED_ADDR`)
  - `panic.c` / `hang.c` (`HAVE_PANIC_RECORD` is Video/photo only)
  - `usb.c` `try_reboot` (needs `USB_APPLE_DISK_MODE`)
  - `usb_storage.c` `fill_ipod_vpd` / SysInfo (identity)
  - `usb_core.c` identity strings
  - `codec_cop.c`, `codec_thread.c`, `misc.c`, `plugin.c` `HAVE_CODEC_COP`
  - `system.h` / `thread.c` / `rolo.c` `CPU_PP`
  - `dsp_arm.S`, `bitstream.h`
  - `debug_menu.c`, `health_log.c:442`, `settings_list.c:1784` (Video's thick/thin battery default)
  - `menu.c:423`, `main_menu.c:158`, `synced_covers.h`, `about_screen.c` (documented: no serial or model)
- `UNCACHED_ADDR` is not defined on S5L8702: `system-target.h` has only `S5L8702_UNCACHED_ADDR`.
  So `usb_storage.c:692`, `iap/buffer.c:45` and `panic.c:544` take their cached branch. The one
  unconditional use (`iap2/library.c`) is fixed by `REPORT_VIEW`. DesignWare commits and discards
  the cache itself.
- `hwcompat.h` defines `IPOD_HW_REVISION` (a PP ROM address) for every `IPOD_ARCH`, 6G included.
  Its only user (`usb_storage.c:2171`) is inside the `USB_IPOD_IDENTITY && IPOD_COLOR` code, so on
  6G nothing reads it.
- Features lost on 6G through a missing config macro (`ipodvideo.h` has them, `ipod6g.h` does not):
  - `HAVE_IDLE_SLEEP`/`SLEEP_CURRENT_UA`, `HAVE_DAC_STANDBY`, `HAVE_IAP_ACCESSORY_POLL`, `HAVE_USB_ASK`
  - `CURRENT_MAX_DRAW`, so no `HAVE_BATTERY_LEVEL_HOLD`
  - `CONFIG_BACKLIGHT_FADING`, `HAVE_ATA_POWER_OFF`, `TARGET_USB_CHARGING_DEFAULT`

  All of these are in PORTING's "zurückgestellt/deaktiviert" table. `HAVE_BATTERY_LEVEL_HOLD` being
  off matters for PORT-01 (`percent_fast` is `percent_now`).
- No silent PP path on 6G found:
  - `pictureflow.c:713` timer: 6G gets `TECNT` 0x3C7000B4.
  - `button-clickwheel.c`: S5L branches exist for every `CPU_PP` block.
  - `IPOD_6G`'s `HAVE_RW_ATA_WAIT_CONTROL` exclusion.

## Question 2: hidden dependence on dual core, COP, PP addresses, `probed_ramsize`, iTunesDB, USB identity

None found on the 6G path:

- `lcd_tint_take_whole()`'s `NUM_CORES > 1` test is compiled out.
- `lcd_tint SHAREDBSS_ATTR` is a plain bss on 6G.
- The rooms in `tagcache.c` use `MEMORYSIZE` and `core_available()`, never `probed_ramsize`.
- `health_log` prints 64 MB.
- `itunesdb_song_known()`, `itunesdb_album_key()`, `itunesdb_path_hash()` and the covers table are
  pure helpers and need no iTunesDB.
- `/iPod_Control/Music` is an ordinary folder (`itunesdb_synced_path()` and `finder_dir()` return
  false). The fingerprint's Finder walk then sees a missing folder, which `absent_above()` and the
  `rc == -1 && !dir_exists()` fallback now count as "none".
- The USB eject screens need only `ejected[]`.

## Question 3: library limits on 64 MB

Numbers from `build-review-ipod6g/rockbox.map` and the device logs:

| Quantity | Value | Source |
|---|---|---|
| Buffer arena | `audiobufend 0x0bd7c000 - _audiobuffer 0x0851b150` = 59,117,232 B = 57,732 KiB | map; log says "buffers 57,750 KB" |
| Taken before audio at 4,100 songs | about 6.4 MB (57,750 - 51,349 KB free at boot) | `health-after-063daeaacb.log` |
| Audio buffer | about 50 MB (49.9-50.4 MB) | log |
| Dircache per entry | 680 KB / 13,264 entries = 52.5 B | 12-09 boot line |
| Dircache limit | `DIRCACHE_LIMIT` 6 MB, which is about 120,000 entries at 52.5 B | `dircache.h:52` |
| Card capacity in songs | 121.6 GB in 6,152 audio files = 19.8 MB/file; 121.6 + 351 GB free ≈ 24,000 audio files when full | PORTING, 12-04 log |
| Library rows | `LIBRARY_ROWS_MAX` 65,000; playlist setting 32,000 (max 65,000), raised at boot to the library's rows, rounded up +1000 | `tagcache.c:8293`, `settings_list.c` |
| Cover slots | `COVERS_SLOTS_MAX` 26,000 distinct pictures | `itunesdb.c:5595` |
| Playlist view | `LP_MAX` 32,000 lines (plugin buffer 2 MB) | `library_playlists.h:39` |

Conclusion: a FLAC library that fills the 512 GB card has about 24k songs and about 50k dircache entries
(about 2.6 MB). That is below every limit, by a factor of 2.5 for the rows and the dircache and far
more for the cover slots. The memory rooms at 65,000 songs, per the `tagcache.c` table: playlist
+528 KB and lists +3.1 MB; the database in RAM is about 20 MB (PORTING's estimate). That still leaves
more than 8 MB (`LIBRARY_AUDIO_FLOOR`) of the 56 MB arena, so on 6G each room takes the
library's size rather than the setting's. The limits only matter for a lossy library of about 65k
songs. What the code does at each limit:

- **65,001 songs:** `library_rows()` caps at 65,000. The playlist and the lists hold 65,000 (+64) rows.
  A play of all songs is cut, and `say_songs_cut()` shows "playing X of Y" once per start. The
  database itself is not capped at 65,000 by any port change. I did not follow its own RAM
  allocation (`allocate_tagcache()`) further: that is RockWheel core, not port code. No crash path
  found in the port's guards.
- **More covers than 26,000 slots:** `free_slot()` returns 0, so `itunesdb_cover_put()` returns -1
  and the making ends, with the rest made "at a boot with room". This is a defined stop, not a loop.
  The covers of playlist songs outside the library (`covers.pix`) have no slot limit (int32 slots,
  7,200 B each; 2 GB is about 298k).
- **Dircache full** (only above about 120k files): `create_entry()` counts `full_count` and
  `full_since_build`, and the entry is simply not cached. Lookups fall back to the disk. The library
  fingerprint is refused ("files the dircache had no room for"), so the full library check runs after
  every boot and USB session (about 1.5 s at today's size), but there is no rescan loop. The sync build
  uses up to 6 MB; the transparent rebuild uses last size + max(128 KB, min(25 %, 1 MB)) and gives it
  back in `compact_cache()`.

  At today's 680 KB that is about 850 KB, so a single sync that adds roughly 3,000 songs (about
  6,000 entries with the `._` files) can still overflow one rebuild. The doubt then clears with the
  next rebuild:
  - `full_since_build` is reset in `build_volumes()` whenever no mounted volume is
    `DIRCACHE_READY`, which is the case for every rebuild.
  - `build_volumes()` skips READY volumes, so a rebuild always starts from non-READY volumes.

  The three "files the dircache had no room for" lines in `health-after-063daeaacb.log` (lines 48,
  66, 74) predate the fix. They sit among the "a path too long" lines of the older firmware, and the
  new firmware's first line is line 195.
- **Playlist longer than the playlist room:** Rockbox's playlist stops adding at `max_files`. In
  RockWheel's view, a file over `LP_MAX` lines with songs outside the library fails `lines <= max` in
  `lp_load()` and opens in Rockbox's file viewer (`LP_VIEW_FILE`). `lp_cover.song` is int16, which is
  safe because the songs index stays at most `LP_MAX` (32,000).
- **First build without Finder:** at most `FIRST_BUILD_TRIES` = 2 per boot. It is skipped while music
  plays and with `database_commit.ignore`, so a build that cannot finish (full card) does not rescan
  after every USB session.

## Question 4: port-specific code paths

Checked; no other finding with a scenario:

- **`library_playlists.c` (`.tag`, `covers.key`, `covers.pix`):**
  - Bounds:
    - `tags_take()`/`tags_read_file()` check `t + a + path_len + 3 + sizeof(info) <= room`, which is
      exactly the bytes written.
    - `spread()` is guarded by `lines <= max` and by the last line being below `lines`.
    - `load_covers()` keeps `COVERS_RESERVE` + `total*sizeof(lp_song)` free for the decoder,
      `lp_remove()` and `make_copy()`, and moves `pool_size` below the covers.
    - `file_song_cover()` and `file_collage()` check the 7,200 B read against `pool_size`.
  - File handles: every `open` in the new code is closed on every path, including the `tags.fd`
    error paths via `tags_close()`.
  - Torn writes: `covers_keep()` writes header first, pixels, entry, then the count. A cut entry is
    overwritten through `MIN(head.count, (size-head)/entry)`, and a cut pixel slot through
    `size / BIG_BYTES`.
  - Full card: the pixel write fails, so the cover stays `COVER_SHOWN` (in memory only), and it is
    remade at the next opening (about 200 ms each, in idle time). No loop in Updating Library,
    because `covers_complete()` counts `COVER_SHOWN` as done.
  - Threads: `lp_covers_all()` runs on the UI thread inside Updating Library and reuses the static `lp`.
    Reaching it from inside an open `lp_view()` was traced: `SYS_USB_AFTER` goes through
    `default_event_handler()`, which returns `SYS_USB_CONNECTED`, so `lp_view()` exits with
    `PLAYLIST_VIEWER_USB` right after. Nothing in the view uses the overwritten `lp` afterwards
    except the `selection` out-value. So `lp_remove()`/`lp_play()` cannot act on the wrong file.
  - `lp_write_file()` refuses non-import playlists, so merged views never rewrite a Crate playlist
    through it. `lp_remove()` edits by line number, and file songs keep their file line numbers.
- **`gui_synclist_song_playing()` returning a negative path id:** checked every caller
  (`tagtree.c` 8854, 9258, 10508, 10526; `music_search.c` 3053; `tree.c` 456, 2044; `list.c`). All
  of them test `playing <= 0` or compare `idx + 1`, so a negative id never indexes anything.
- **Fingerprint (`fp_long_entry`, `fp_not_whole`, `absent_above`):**
  - A long-path file in `FP_OUTSIDE`/`FP_FINDER` is summed by name, size and time; a long folder
    still raises a doubt.
  - The `static char text[]` in `fp_not_whole()` is only read immediately for `health.log`.
  - `absent_above()` walks the ancestors with a bounded copy.
- **`HAVE_RW_ATA_FLASH_KEEPS_POWER` and the shutdown fix:** the safe-battery path is correct.
  `ata_disk_is_active()` is `ata_powered`, so `shutdown_hw()` calls `storage_spindown(1)`,
  `ata_sleep_asked` is set, and the next tick sleeps the card. The disk-setting minimum is 3 s, so
  no user setting sets `ata_sleep_asked`. `Q_STORAGE_WAKE_AHEAD` is not delivered in USB mode
  (`bdcast = 0`). Problems: PORT-01 and PORT-02.
- **`HAVE_RW_COVER_QUICK_SUMS`:**
  - A match needs the same album key, the same picture size and the same quick key (first and last
    4 KB). The kept file path is length-checked before `strlcpy`, and the cache is cleared at each
    making.
  - A false match (same album, size and both 4 KB ends, different middle) would only show that
    album's other picture. Not plausible for JPEG data.
- **`SONG_PROG_TRIED` (0x20):**
  - No collision: the flags byte is bits 24-31, and only `SEEN` (0x80) and `STALE` (0x40) existed.
  - It survives `songs_out_put` (only `SEEN` is masked), and `song_record_put()` sets it in the same
    word.
  - Retry is once: `itunesdb_song_known()` returns 0 only without the flag, and the next `song_put()`
    with reason `PROGRESSIVE` sets it.
- **`lcd-s5l8702.c`:**
  - The clip happens before `pixels = width*height` and the copy loops; an empty rectangle returns
    early.
  - `copy_tinted()` matches `lcd_tint_pixel()` bit for bit: same green/blue scaling of the low
    11 bits, red unchanged.
  - The table is rebuilt under `lcd_mutex`, and `tint` is read once per rectangle.
  - The hold and filter hooks run before the clip, as in `lcd-video.c`.
  - Cosmetic only: with composite video out, the TV mirror gets the tinted image.
- **`storage_ata-6g.c` timeouts (backport):** identical to mainline `7c05f36b9f`/`58fc3a45f4`.
  2 s per wait in the PIO loop means a dead card can block up to `cnt × 2 s` per chunk before
  `ata_reset`. This is mainline behaviour and was taken as-is.
- **Volume table (`HAVE_CS42L55`):** monotonic, 12 to -46 dB inside the codec's -60..+12 range;
  20 entries = `VOLUME_STEPS`.
- **`USB_WRITE_BEHIND` on 6G:**
  - `WRITE_BUFFER_SIZE` defaults to 24 KB = 6 × 4096-byte sectors.
  - The ring is 16 × 24 KB, and the slots are 32-byte aligned for DesignWare.
  - The merge is capped by the ring (96 sectors) below `WRITE_MERGE_MAX`.
- **`vorbis.c` LYRICS:**
  - `file_read_string(..., -1, len)` returns the whole `len` (the remainder is skipped), so
    `pos = cur - read_len` is the value's start, as for `CUESHEET`. FLAC only.
  - An empty value is skipped. The first of `LYRICS`/`UNSYNCEDLYRICS` wins.
- **`health_log.c` boot line:** the `snprintf` accumulation is guarded by `len < sizeof(line)`
  before each call. The 8 KB notes buffer is static bss.
- **`list_covers.c` `SLOT_SIZE`:** 2,592 B rounded to 4,096; `data_start()` is aligned to `SLOT_SIZE`,
  so every slot is whole 4 KB sectors for `file_map()`.
- **Backports:** all eight are line-for-line identical to their mainline commits
  (`+`/`-` lines compared). The hand-resolved `jpeg_load.c` context keeps RockWheel's checks:
  - short data (`-17`), `past_end` grey fill, `huff_counts_ok`, the DC symbol range;
  - progressive images pass the same `jpeg_data_left*8 >= jpeg_coded_blocks` test.
  - `751c41c140`: `disable_irq_save()` around the `PWRCON` read-modify-write.

## Question 5: is `ipodvideo` unchanged?

`build-review-ipodvideo` compared with `build-ipodvideo-base` (`83a595078c`). In both directions,
every `.o`, `.rock`, `.codec`, `.ovl` and `.lng` was checked. Nothing is missing from the review
build, all 48 `.lng` files are byte-identical (the 47 edited `.lang` sources do not change the
Video's output), and 30 objects differ. After separating changes in code (`objdump -dr`) from
changes in `.rodata` (`-s`):

- **No code or rodata difference** (debug or comment sections only): `fat.o`, `file_internal.o`,
  `pathfuncs.o`, `rb_namespace.o`, `settings.o`, `misc.o`, `plugin.o`, `settings_menu.o`,
  `menu_cover.o`, `panic.o`, `health_log.o`.
- **Build stamps only:** `version.o`; `time_menu.o` (`__DATE__` default date); quake/duke3d
  (`__TIME__`).
- **Stack offsets only:** `playlist.o`, `tree.o`, `root_menu.o`, `debug_menu.o`. The cause is the
  new `full_since_build` field in `struct dircache_info` on their stacks. Layout only, no behaviour.
- **Documented behaviour changes:** `jpeg_load.o`, `pluginlib_jpeg_mem.o` (progressive decoder);
  `itunesdb.o` (`SONG_PROG_TRIED`, a one-time retry of progressive covers).
- **Undocumented behaviour changes on the Video** (PORTING says "everything else is ipod6g-only or
  behaviour-neutral"):
  1. `dircache.o`:
     - The transparent-rebuild reserve is +25 % (128 KB to 1 MB) instead of +128 KB.
     - The "no room" doubt is reset by a full build (`full_since_build`).
     - `absent_above()` / `folder_not_whole()` return codes.
  2. `tagcache.o`: the fingerprint sums long-path files instead of giving up; a missing top folder
     counts as empty (`dir_exists`); `fp_doubt()`/`table_doubt()` use `full_since_build`.
  3. `flac.codec` (`arm.o`, `decoder.o`): the mainline ARM rice backport now decodes k = 18..28 in
     assembly on the ARM7TDMI too. There is no `clz` in the Video's `arm.o`, and the code is
     identical to mainline `1292dae515`.

  For none of these did I find a Video failure scenario. The bigger rebuild buffer is returned by
  `compact_cache()` and is allocated from the shrinkable arena. They should be named in PORTING's
  "Folgen für ipodvideo" section so the claim of byte-identity is accurate.

## Checked and found fine

The details are under questions 1, 2, 4 and 5. In short:

- **Guards:** all `HAVE_RW_*` macros and the full grep of the old guard macros (question 1); the
  config headers.
- **Changed code with no scenario found:**
  - `apps/SOURCES` / `resize.c` (`jpeg_load.c` was already built on both targets via `HAVE_JPEG`)
  - `usb_screen.c`, `classic_power.c`, `misc.c`, `usb.h`
  - `iap2/library.c` `REPORT_VIEW`, `iap2/port.c`
  - `button-target.h` dark masks, `settings_list.c`
  - `tagcache.c` (rooms, first build, fingerprint), `itunesdb.c`, `dircache.c`
  - `library_playlists.c` (all new code), `album_header.c` (cover fill and collage cells within
    `COVER_SIZE²`), `ui_theme.c` plaque
  - `tree.c` / `playlist_catalog.c` no-Unsynced paths, `list.c`
  - `root_menu.c` (playlist covers step, boot marks), `main.c`, `health_log.c`, `list_covers.c`
  - `lcd-s5l8702.c`, `storage_ata-6g.c` (apart from PORT-01/02), `clocking-s5l8702.c`
  - `vorbis.c`, FLAC `decoder.c`/`arm.S`, `pictureflow.c` (TECNT timer, edge AA guarded by
    `plim`/`*up`, quick sums)
- **Memory limits:** for this user's FLAC library all are out of reach (question 3).
- **Backports:** identical to mainline.
- **Not re-reported (decided or no scenario):** the `HAVE_JPEG` wording in PORTING (`ipod6g.h`
  already defined `HAVE_JPEG` upstream, so no failure follows); `lcd_waking` outside the mutex; the
  CE-ATA `sleep(HZ)`.
