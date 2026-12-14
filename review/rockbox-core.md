# Review: Rockbox core on `ipod6g` (agent `rockbox-core`, prefix `CORE`)

Branch `ipod6g`, reviewed 2026-12-14 by reading code and following call chains, checked
against the `ipod6g` config: `MAX_VARIABLE_LOG_SECTOR 4096`, `MAX_VIRT_SECTOR_SIZE 4096`,
`MAX_PHYS_SECTOR_SIZE 4096`, `HAVE_LBA48`, `STORAGE_NEEDS_BOUNCE_BUFFER`, `sector_t` 64 bit,
`off_t` 32 bit signed, `file_size_t` uint32, `FILE_SIZE_MAX` 0x7fffffff, single storage
driver (`storage_write_sectors()` is the real function in `firmware/storage.c`, so every
writer goes through it).

The device logs (`../device-logs-2026-12-09/health-after-a1d5e22f8b.log`) fix one fact that
everything in FAT depends on: the recount reads **122210 FAT sectors** for **15642864
clusters**, which is 128 entries per sector. So the card reports **512-byte logical sectors**
and the 4096-byte BPB runs through the factor-8 path (`secmult` = 8, `bpb_secperclus` = 64,
`fatsize` and so on in 512-byte units). The checks below assume that path.

Areas covered: FAT/disk/file/dir/fileobj/pathfuncs/unicode/nfc, `disk_cache.c`, `storage.c`,
dircache, tagcache core (tag lengths, path limits, `database.ignore`, fingerprint walk),
buffering and pcmbuf diffs, codec thread diff, playlist (control file, m3u8 indexing,
resume), settings (config parsing and saving). There is one finding. The rest of the list
below was checked and looks right.

## Findings

### CORE-01: The new config.cfg range clamp cuts Night Mode's saved volume limit to +6 dB; after a reboot during the night, Volume Limit stays at +6 dB

- **Area:** core
- **File:** apps/settings.c:372-385 (`string_to_cfg()`, the clamp of `F_INT_SETTING`
  values, RockWheel `7d7445aca6`); apps/settings_list.c:1976-1979 (`night_old_limit`,
  `night_old_volume`, range `-90..6`); apps/night_mode.c:135-137, 164-171, 321-324;
  apps/misc.c:1706-1715 (`volume_limit_step()`); firmware/export/cs42l55.h:28
- **Severity:** medium
- **Scenario:**
  1. Settings are at their defaults: Volume Limit is Off, stored as
     `volume_limit = sound_max(SOUND_VOLUME)`. That is **+12 dB** on the CS42L55
     (`AUDIOHW_SETTING(VOLUME, "dB", 0, 1, -60, 12, -25)`). Night Mode's "limit" is on by
     default (`night_limit` true).
  2. Night Mode turns on, by schedule or by hand. `night_settings_on()` stores
     `night_old_limit = 12` and `night_old_volume = global_status.volume` (say +8 dB), then
     sets the limit to the night volume. `settings_save()` writes them to `config.cfg`
     (12 is not the default 0, so "night old limit: 12" is written).
  3. The iPod is switched off during the night and on again in the morning (or reboots for
     any other reason while Night Mode is on). `settings_load_config()` →
     `string_to_cfg("night old limit", "12")`: the setting is an `INT_SETTING` with range
     -90..6, so the clamp added by RockWheel stores **6**. "night old volume: 8" also
     becomes 6.
  4. At boot, `apps/main.c:799` calls `night_mode_boot()` shortly after `settings_load()` (`:789`).
     It sees that the schedule is over (`!night_mode && night_changed`) →
     `night_settings_off(true)` → `volume_limit = night_old_limit = 6`. The same happens
     when the schedule ends with the iPod running, or when Night Mode is switched off.
  5. `volume_limit_step()` now finds `limit (6) < sound_max (12)` → Volume Limit shows a
     percentage instead of "Off". The volume can no longer go above +6 dB, a 6 dB lower
     maximum that the user never set and that stays until Volume Limit is set to Off by
     hand. If the volume was at the night limit, it comes back as `MIN(6, 6)` instead of
     +8 dB.

  The ranges -90..6 match the WM8758 (iPod Video, -90..0 dB), where the clamp never
  triggers. On the Classic, the codec's top 6 dB fall outside them. The trigger (scheduled
  Night Mode, iPod off overnight) is the everyday use of a night schedule, and quiet,
  ReplayGain-lowered FLAC makes volumes above +6 dB plausible. (Settings code (the clamp)
  and RockWheel feature (the ranges) together. The port agent may report the same thing
  from the volume-range side.)
- **Evidence:** `apps/settings.c:375-384`:
  `if (flags & F_INT_SETTING) { ... v = MIN(MAX(v, MIN(info->min, info->max)), MAX(info->min, info->max)); }`.
  `apps/settings_list.c:1976-1979`: `INT_SETTING(F_BANFROMQS, night_old_limit, ..., UNIT_DB, -90, 6, 1, ...)`,
  and the same for `night_old_volume`. `apps/night_mode.c:166`:
  `s->volume_limit = s->night_old_limit;`; `:170`:
  `global_status.volume = MIN(s->night_old_volume, s->volume_limit);`; `:323-324`:
  `else if (!s->night_mode && s->night_changed) night_settings_off(true);`.
  A scan of all 61 `INT_SETTING`s in the preprocessed `ipod6g` `settings_list.c` (script
  `/private/tmp/claude-501/s/112905695196/scratchpad/rockbox-core/scripts/intsettings2.py`) found no default outside its range. The problem only shows with values
  stored at run time. The only other dB-valued RockWheel ranges are these two.
- **Proposal:** Give both settings the codec's range, for example -128..+24 or the
  `AUDIOHW_SETTING` limits of the target's codec. The alternative is to exempt them from
  the clamp, for example as `CUSTOM_SETTING`s that take any int. Risk: low. On
  `ipodvideo` the behaviour stays the same (its values never leave -90..0), but the
  objects change. As a one-off repair, a `night_old_limit` of exactly 6 with
  `night_old_limit_step == VOLUME_LIMIT_NONE` could be read as "Off".
- **Confidence:** high for the clamp and the restore. The end-to-end effect is traced
  through code only, not reproduced on the device.
- **Status:** open

## Answers to the brief's specific questions (no finding)

- **32-bit sector and cluster arithmetic at 512 GB, factor 8:** `totalsectors` is about
  1.0e9 512-byte sectors (fits in `unsigned long`). `bpb_totsec32 * secmult` is
  125M × 8. `cluster2sec()` is 15.6M × 64 + `firstdatasector` < 2^32. Drive addresses are
  `sector_t` (64 bit). `fat_get_offsets()` casts to 64 bit before multiplying. Fine until
  about 2 TB with 512-byte sectors.
- **Units of the new chain-limit path** (`fat_remove`/`fat_truncate` `maxsectors`):
  `fat_file_sector_size()` returns `LOG_SECTOR_SIZE(fat_bpb)` (512 here), the same unit as
  `bpb_secperclus`, `fat_query_sectornum()` and `filesize_sectors()`. So `chain_limit()` is
  not off by the factor 8. Fine.
- **Free-cluster recount (`fat_recount_free`, parts):** the part sector numbers are
  FAT-relative in the volume's units. `parts_moved()` gets the same `sector` that
  `update_fat_entry32()` uses. `fat_disk_written()` compares drive sectors in the same
  units (USB writes reach `storage_write_sectors()` in drive sectors, `lba /= mult` only
  for the log). `parts.end` = 122210 matches the log. The step holds the writer lock and
  commits the cache before reading. USB disconnect waits for the write-behind thread
  (`usb_storage_disconnect()` → `wait_for_writes()`) before the remount. The log shows
  consistent counts (`as kept`) at boot and after USB.
- **Directory entries past 65535:** `dircache_entry.direntry` is 16 bits and
  `direntries` is 5 bits (max 21 = 255/13 + 1). `add_dir_entry()` refuses at
  `MAX_DIRENTRIES` (65536, FAT spec), `cache_direntry()` refuses past it, and macOS has
  the same limit. With about 3-6 entries per file, 10,000 files per folder fit. Fine.
- **Long names, UTF-16, surrogates, short-name collisions:** the LFN parse decodes pairs
  (`UNICODE32`) and falls back to the 8.3 name when the UTF-8 name would exceed 255 bytes
  (upstream behaviour). `write_longname()` encodes pairs. `utf16len_utf8()` caps at 255
  units. A short-name collision restarts the scan with `~n` (upstream). The new
  `utf16decode()` lone-surrogate path emits U+FFFD and is otherwise unchanged in bounds
  (the look-ahead past `count` existed before). `nfc.c` composes in place, never longer
  (w ≤ r holds), and leaves invalid UTF-8 untouched.
- **Paths > MAX_PATH:** `add_tagcache()` refuses paths > `MAX_PATH` cleanly
  (`curpath` is 552 bytes, so nothing overflows). The fingerprint sums such files by name,
  size and time (`fp_long_entry()`). `check_ignore()` truncates its `snprintf` for very
  deep folders, but the `add_files` flag is inherited, so `/Playlist-Tracks/database.ignore`
  still covers deep subfolders. Known: such files stay out of the library (PORTING).
- **Files > 2 GiB (24/96 FLAC):** `__USE_FILE_OFFSET64` is not defined in the `ipod6g`
  build (no match in `make.log`), so `FILE_SIZE_MAX` is 0x7fffffff. `ffilesize()` returns
  -1 (`EOVERFLOW`). `bufopen()` then has `size = (size_t)-1`, `STORAGE_PAD()` wraps
  `padded_size` to about 30 bytes, and it stores `h->filesize = -1`. The audio handle is
  "complete" with nothing in it. This is harmless only because `filesize == -1` stops
  every read: the track ends at once and playback moves on. The
  scan still lists it (the dirent size is uint32). This is an upstream limit and nothing
  wraps into a crash on the path I traced. A single track would need about 90 minutes of
  24/96 stereo.
- **Dircache full / rebuild:** RockWheel's `namesgap` (no rescan for a gap known to be too
  short) is reset on every `free_name()` and `reset_cache()`, so it stays an upper bound.
  The transparent rebuild adds `min(size/4, 1 MB)` without a `DIRCACHE_LIMIT` cap. Growth
  is bounded by the real tree (name offsets have 24 bits = 16 MB, about 300k files), so
  this is not reachable on this card. The `compp->dircluster` fix in `sab_process_sub()`
  is right. The hint search (`dircache_search_next`), the walk and tree functions check
  serial numbers and serial hashes, `FRONTIER_SETTLED`, and a step budget. The
  `absent_above()` fix is correct for the `/iPod_Control/Music` case seen in the log.
- **Tag lengths / empty tags:** tags over `TAG_MAXLEN` (520) are cut in
  `check_if_empty()`, possibly mid-UTF-8 (upstream). Empty tags become `<Untagged>`.
  `tagtree` name-buffer accounting stops at buffer-full ("chunk mode") without
  overflowing.

- **NFD names (macOS):** tags are composed to NFC (`utf8_normalize()` in `metadata.c`),
  but path components are compared byte for byte (ASCII-only `strncasecmp`, also in the
  dircache). A `.m3u8` line in NFC does not open a file whose FAT name is NFD, and the
  other way round. RockWheel's `clean_playlist()` does not drop such a line (it drops only
  hashes in the gone set), so the song just doesn't play from that playlist. Whether this
  happens depends on how Crate writes the lines and how macOS writes the names. There is
  no device evidence, so it is not a finding.

## Not covered / handed off

- `apps/playback.c` (1571 RockWheel lines) is **not reviewed in depth**. I checked only
  that the new `pcmbuf_request_buffer()` early NULL while `audio_pcmbuf_skip_pending()`
  cannot deadlock: the codec's insert loop keeps waiting on its own queue (`HZ/20`), and
  `skip_offset` is cleared by the audio thread's skip handling (`playback.c:3599`,
  `3717`, `3833`, `3974`) without waiting on the codec. Gapless, seek and album-art
  handles in `playback.c` remain open for a later phase.
- To **hardware-drivers**: the 4 KB physical read-modify-write
  (`ata_set_phys_sector_mult(8)`, `MAX_PHYS_SECTOR_SIZE 4096`) under fat.c's per-512-byte
  commit ordering. Eight logical sectors share one physical sector, so a cut during a
  read-modify-write can tear a neighbour that the ordering assumed was already on the
  disk. fstest does not model this.
- `tagtree.c` and most of `tagcache.c` (24k lines) were read only along the chains listed
  above.

## Checked and found fine

- `fat.c` write ordering (`link_write_cluster` new EOF first, `fat_extend_dir` clears and
  writes the cluster before linking it under the writer lock, `ready_run`, `write_longname`
  in-order commits, `free_direntries` short-first for remove, `restore_direntries`
  ordinals, `fat_closewrite` empty-file release a commit later, `fat_truncate` new EOF
  committed before freeing). fstest covers these, and I found no unit mismatch at 512/4096.
- `disk_cache.c`: `commit_first()`/`evict_writeback()` (a FAT victim is written by
  `commit_first` and not twice), `DCIDX_FROM_BUF` by bytes, `dc_dirty_any`.
- Seek marks: invalidated on every free, truncate, mount and unmount. Marks are made only
  while `seek_marks_gen` is unchanged. `skip_clusters()` stops at out-of-volume numbers.
  `fat_seek()` refuses clusters outside the volume.
- `chain_limit()`/`fileobj_get/set_chain_sectors()`/`fat_drop_bad_start()`. A chain longer
  than its size (left by a cut) leaks its tail by design (fat.h comment). That is space,
  not data.
- `file.c` counters, `file_watch_reads`, `close_fildes(counted)`, O_HIDDEN; the
  `file_map`/`fat_map_sectors`/`fat_read_mapped` bounds (data area, gen before and after).
  Whether list covers see coherent data is left to the RockWheel agent.
- `storage.c` `register_storage_idle_func_soon()`/`storage_run_soon()`; ATA thread stack
  ×4 for settings saves in idle callbacks.
- `settings.c` save path: `.new` written whole (checked by trailing `\n`, ≤ 64 KB),
  promoted at boot by `fw_recover()`; `settings_save_new()` serialisation; the 276-byte
  line buffer covers "resume file" + MAX_PATH. All 61 `INT_SETTING` defaults lie within
  their ranges (scan of the preprocessed `ipod6g` source). `bl_selective_actions_mask`
  max 2048 covers every mask the menu builds (max 0x21F). Values stored at run time
  against the new clamp: `eq_preset` 0..999 gets 0, 101..122 (`EQ_ITUNES_ID` + preset),
  phone ids 1..8, 900/901; `sort_by_hints` gets `SORT_BY_HINTS` = 3 (range 0..3);
  `night_old_brightness` 0..255 and `night_changed` 0..15 hold their values. Only the two
  dB settings of CORE-01 fall outside.
- `playlist.c`: `PLAYLIST_SEEK_MASK` cut to 27 bits (128 MB of playlist or control file,
  not reachable: about 10 MB for 65000 inserted paths); BOM `shift` in
  `add_indices_to_playlist()` keeps file offsets right; resume of a cut last line
  (`ftruncate` to the line start); range checks for A/D/S/U lines against a playlist a sync
  made shorter; `get_track_filename()` bounds `resume_index`; `resume_track()` uses modulo.
- `buffering.c` hold logic (`fill_held`, `hold_audio_ms` in 64 bit), `wanted`,
  `fill_buffer()` returns false when no handle needs data (no spin); `bufopen()` without an
  fd for iPod art.
- `pcmbuf.c`/`codec_thread.c`: the COP paths are under `HAVE_CODEC_COP` (not on
  `ipod6g`). Priority bands and decode holds are performance topics, left to `perf`.
- `pathfuncs.c` `macos_dot_name()`, `file_change_note()`; `dir.c`
  `rbfs_dir_get_info(dirp, NULL)`.
- Tagcache `check_dir()`/`check_ignore()` for `database.ignore`/`unignore`; the fingerprint
  includes `database.ignore` files and the walk depth limit.
