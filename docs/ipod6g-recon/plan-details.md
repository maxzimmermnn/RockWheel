# Implementation notes for the ipod6g port

Details behind the plan table in `PORTING.md`, from the recon and planning pass. Everything
here comes from reading code; line numbers are approximate. See also
`coverflow.md` (full Cover Flow recon).

## Verification

- ipodvideo: compare all `.o`, `.rock`, `.codec` against the baseline (ignore the version
  object). "Still builds" is not enough.
- ipod6g: native and `--type=s`. After shared-code changes: `make -C tests check`.
- A `HAVE_RW_*` that replaces `IPOD_VIDEO || IPOD_COLOR` must be set in `ipodvideo.h`,
  `ipodcolor.h` and `ipod6g.h`. New `ipod6g.h` entries go under `#ifndef BOOTLOADER`.
- Expect more errors than predicted: RockWheel only ships with `USB_IPOD_IDENTITY`,
  `HAVE_IDLE_SLEEP` and `HAVE_LCD_TINT` defined, so the "off" paths are likely untested.

## Step 1: link fix

`apps/list_covers.c:1071,1098` (`ata_spin_waits`) and `:1120-1191` (`ata_dma_yield_always`)
exist only in `firmware/drivers/ata.c`, excluded on IPOD_6G (`firmware/SOURCES:458`). Add
`HAVE_RW_ATA_WAIT_CONTROL` in `firmware/export/config.h` (STORAGE_ATA and not IPOD_6G) and
add it to the `READ_YIELDS` / `READS_SPIN` conditions (~line 234-245). Do not add stubs to
`storage_ata-6g.c`: the bootloader shares it.

## Step 2: LCD hooks

`firmware/target/arm/s5l8702/lcd-s5l8702.c` (`lcd_update_rect` ~409) never calls
`lcd_update_filter_rect`, `lcd_update_held`, `lcd_tint_take_whole`. Mirror
`arm/ipod/video/lcd-video.c:536-550`: filter, then held check, both before `mutex_lock`;
compute `p` and `pixels` after them, because a released hold widens the rectangle to the
full screen. Guard with `HAVE_RW_LCD_HOOKS` in `ipod6g.h` (nano3g/4g and bootloader
untouched). Second commit: `HAVE_LCD_TINT`, tinting in the copy into `lcd_dblbuf`.
Risk: async DMA may tear.

## Step 3: input

Add `BACKLIGHT_FILTER_EXEMPT`, `BACKLIGHT_DARK_EXEMPT`, `BUTTON_RC_DARK_*` to
`s5l8702/ipod6g/button-target.h` as in `arm/ipod/button-target.h`. `WHEEL_ACCEL_START 360`.
Leave the PP register writes in the clickwheel bad-packet branch (stock). Test:
`make -C tests check-wheel`.

## Step 4: iTunes off

`HAVE_RW_NO_ITUNES`: `apps/itunesdb.c:526 db_stamp()` returns false; check the ArtworkDB
open path too. New files are then found by `tagcache_check_sync` (boot and after USB)
(not verified). `USB_IPOD_IDENTITY`, `USB_APPLE_DISK_MODE`, synced covers stay undefined.
Sound Check: `itunesdb_set_track_gain` (~itunesdb.c:5308) already falls back to tag gain,
capped at 0 dB.

## Step 5: large library

- `apps/tagcache.c:8291`: `LIBRARY_ROWS_MAX 65000`, `LISTS_EXTRA_ROWS 64`,
  `LIBRARY_SHARE 8`, `LIBRARY_AUDIO_FLOOR 8 MB`.
- `apps/settings_list.c:1730-1750`: playlist default 32000, max 65000. Put the new branch
  first: the Video values sit inside an outer `CONFIG_CPU == PP50xx` guard.
- Per song: 104 B index entry (TAG_COUNT 25) + 20 B path hash + 12 B dircache ref + 1 B
  kind, plus about 170 B strings (estimate). Lists 45-85 B/row, playlist 16 B/song,
  dircache capped at 6 MB, plugin + codec buffers 2.5 MB.
- `SCAN_SONGS_MAX` 32768 only costs re-reading tags. About 39k cover jobs per pass is not a
  hard cap; later passes finish.
- Test with synthetic 40k and 70k libraries (64-bit sim entries are larger).

## Step 6: covers

- `list_covers.c:71 SLOT_SIZE` is 512-aligned; `file_map` needs multiples of the FAT sector
  size (`firmware/common/file.c:~1419`). `HAVE_RW_4K_SLOTS` (6g only): align to 4096, check
  `data_start()` and that an old file is rebuilt. Matters only if the sector size does not
  divide 3072.
- `pictureflow.c:~713 PF_USEC_TIMER`: add `!defined(SIMULATOR) && CONFIG_CPU == S5L8702`,
  address `0x3C7000B4` (TECNT, 1 MHz 32-bit up-counter, `clocking-s5l8702.c:396-408`).

## Step 7: UI parity

`STOCK_BOOT_LOGO`, `STOCK_BOOT_LOGO_Y 81`, `TARGET_EXTRA_THREADS 4`. Short pane names
(`root_menu.c:1295,1356`): only if the sim truncates; `LANG_NOW_PLAYING_SHORT` and
`LANG_SHUFFLE_SONGS_SHORT` are `*: none` on other targets, so add ipod6g in every `.lang`
file too, or the strings are empty. Leave `probed_ramsize` sites alone. About-screen
serial/model will be missing on 6g.

## Step 8: simulator

`RBSIM_SCRIPT` drives the sim (`button-sdl.c:~985`: key names, `wheel <steps> <stage>`,
`wait`, `waitidle`, `dump`, `quit`). Test library per spec plus embedded PNG, progressive
JPEG, PNG embed with baseline `cover.jpg`, and an ignored `/Playlist-Tracks/` with
`database.ignore` and an `.m3u` pointing into it (check what Now Playing shows).
`database.ignore` is honoured in `check_dir` / `count_dir`; the cover pass iterates only
database tracks.

## Steps 9-11: device

- Before the first write: FAT bytes/sector of the card. `tools/fstest` hardcodes 512
  (`host.c:16`, `fatimg.py:34`); parameterise it for 4096/2048 and pass it first.
- Bring-up order: boot, buttons/Hold, FLAC 16/24-bit and high rates with skips and seeks,
  library update, cover pass, Cover Flow, transitions, USB mount/eject, shutdown, battery.
- Write-behind (`USB_WRITE_BUFFER_SIZE (1024*32)`, `USB_WRITE_BEHIND`) as its own commit;
  copy several GB, eject, compare SHA-256; cable-pull tests on test files only.

## Plugin set

`tools/buildzip.pl:~773` trims plugins only for ipodvideo/ipodcolor (`apps/plugins/ROCKWHEEL`).
Trimming ipod6g would drop its hardware H.264 player unless listed.

## PNG / progressive covers

Options: (1) host tool writes a baseline `cover.jpg` per album folder (recommended);
(2) host tool writes `covers_inbox.dat` (`apps/covers_table.h`); (3) on-device PNG decode
(slow; progressive JPEG would need a new decoder).

## Other findings

- `CURRENT_MAX_DRAW` is not a compile problem (uses sit in `HAVE_BATTERY_LEVEL_HOLD`).
- `HAVE_STORAGE_FLUSH` now applies to 6g; `ata_flush` issues FLUSH CACHE
  (`storage_ata-6g.c:~1056-1097`).
- `USB_ENABLE_IAP` is true on 6g: RockWheel's new iAP2 stack gets compiled and has never run
  on the DesignWare controller.
- Empty FLAC large-IRAM macros on S5L8702 are stock Rockbox behaviour.
