# The three diffs

All counts are limited to the Tier-A files (`scope-tierA-files.txt`: Tier-A sources plus
every header and linker script the `ipod6g` build includes, without game/codec-only
headers). The raw totals over the whole tree are much larger (Rockbox master: 8.6 M added
lines, mostly manual, fonts, other targets) and say nothing about this device.

Restrict any diff to the scope like this:

```sh
git diff <range> -- $(cat review/scope-tierA-files.txt)
git log --oneline <range> -- $(cat review/scope-all-files.txt)
```

`f3ffe789ef` (Rockbox, 2026-10-29) is an ancestor of both `upstream/main` and
`rockbox/master` (checked with `git merge-base --is-ancestor`), so both base diffs are
meaningful.

## 1. Port: `upstream/main..ipod6g`

- 91 commits, 40 Tier-A files, +3210/-147 lines (135 files over the whole tree, most of
  the rest are docs, `tools/fstest`, 47 `.lang` files).
- `upstream/main` = `bad01aec93` (RockWheel v2.2.1 + nothing newer).

Commit groups:

| Group | Commits | Review as |
|---|---|---|
| Docs (`CLAUDE.md`, `PORTING.md`, `README.md`, `docs/`) | about 35 | context only |
| Port logic (guards, `HAVE_RW_*` macros, `ipod6g.h`, LCD hooks, Night Shift, buttons, no-iTunes, large library, list cover alignment, pictureflow timer and edge AA, write-behind, USB screens, volume table, splash plaque, playlist views/covers, boot times, fingerprint, dircache reserve, flash keeps power, cover quick sums, shutdown) | about 45 | **port logic** |
| Backports from Rockbox master (`cherry-pick -x`) | 8: `751c41c140` clock-gate race, `b617799319` + `6467e578c3` ATA timeouts, `adc0bcf1af` FLAC ARM rice, `a7e71022fa` `ac446fb903` `2ad345d855` `9b9ca2f44d` progressive JPEG | **backports**: check the conflict resolutions and the interaction with RockWheel, not the mainline logic itself; the upstream-fixes agent treats them as already taken |
| Build tooling (`6863b2c086` overlay `nm`), `tools/fstest` (`144b0d0a3f`) | 2 | not firmware |

Largest port changes in scope: `apps/library_playlists.c` (+1479), `apps/recorder/jpeg_load.c`
(+644, mostly the backports), `apps/plugins/pictureflow/pictureflow.c` (+164),
`apps/tagcache.c` (+106), `firmware/target/arm/s5l8702/lcd-s5l8702.c` (+101),
`lib/rbcodec/codecs/libffmpegFLAC/arm.S` (+100, backport), `firmware/export/config/ipod6g.h`
(+93), `firmware/target/arm/s5l8702/ipod6g/storage_ata-6g.c` (+74),
`firmware/common/dircache.c` (+67), `apps/album_header.c`, `apps/health_log.c`,
`apps/root_menu.c`, `apps/settings_list.c`, `apps/itunesdb.c`, `apps/gui/ui_theme.c`,
`apps/tree.c`, `apps/list_covers.c`, `apps/gui/usb_screen.c`, `lib/rbcodec/metadata/vorbis.c`,
`firmware/usbstack/iap2/library.c`, `firmware/export/config/ipodvideo.h`,
`firmware/target/arm/s5l8702/ipod6g/button-target.h`.

## 2. RockWheel against Rockbox: `f3ffe789ef..upstream/main`

- 1045 commits; 371 Tier-A files, +141478/-7812 lines.
- Largest: `apps/tagcache.c` (+13.5 k), `apps/itunesdb.c` (new, 12.9 k; mostly disabled on
  `ipod6g` by `HAVE_RW_NO_ITUNES`, but helper functions like `itunesdb_album_key()`,
  `itunesdb_song_known()`, the cover table and the fingerprint stay in use),
  `apps/tagtree.c` (+9.7 k), `pictureflow.c` (+6.1 k), `apps/library_playlists.c`,
  `apps/music_search.c`, `skin_display.c`, `root_menu.c`, `firmware/usbstack/iap/platform.c`,
  `apps/gui/ui_theme.c`, `firmware/usbstack/iap2/*`, `apps/list_covers.c`, `apps/gui/line.c`,
  `menu_cover.c`, `cover_palette.c`, `apps/playlist.c`, `apps/onplay.c`, `apps/playback.c`,
  `apps/tree.c`, `apps/album_header.c`, `firmware/common/fat.c` (+1.4 k), `apps/menu.c`,
  `eq_menu.c`, `apps/eq_files.c`, `apps/misc.c`, `firmware/font.c`,
  `firmware/usbstack/usb_storage.c` (write-behind), `apps/health_log.c`,
  `firmware/common/dircache.c`, kernel and `pcmbuf`.
- RockWheel was written for the PP5022 (two ARM7TDMI cores, `HAVE_CODEC_COP`); any
  assumption about dual core, uncached aliases, PP addresses or IRAM size that ended up
  in common code is a port risk.

## 3. Rockbox progress: `f3ffe789ef..rockbox/master`

- 490 commits in total, 332 of them touch a file in the `ipod6g` scope; 155 Tier-A files,
  +8546/-2278 lines. `rockbox/master` fetched 2026-12-14 (`39dfbc021c`).
- 8 of these commits are already on `ipod6g` (see the backport row above; `git cherry`
  or `git log --grep 'cherry picked from' upstream/main..ipod6g` lists them).
- Largest in scope: `apps/iap/iap-lingo4.c`, `apps/iap/iap-core.c`,
  `apps/recorder/jpeg_load.c` (progressive, partly taken), `libffmpegFLAC/decoder.c`,
  `firmware/usbstack/usb_storage.c`, `apps/tagcache.c`, `firmware/storage.c`,
  `firmware/common/fat.c`, `lib/rbcodec/metadata/mp4.c`, `firmware/export/s5l87xx.h`,
  `s5l8702/system-s5l8702.c`, `s5l8702/lcd-s5l8702.c`, `apps/debug_menu.c`,
  `apps/cuesheet.c`, `lib/rbcodec/codecs/flac.c`, `firmware/export/config.h`,
  `usb-designware.h`, `i2c-s5l8702.c`, `clocking-s5l8702.c`, `usb_core.c`, `playback.c`.
- Already decided against (see `PORTING.md`, "Bewusst nicht umgesetzt"): `cb36cae2bc`
  (FLAC front cover preference), `f6e8606c6f` (FAT bounce buffer), `1ed9b7d145`
  (album art handles at most half the buffer), `9ff11fe357` (LCD double buffer, Nano 4G
  only). They come back only with a new failure scenario.
