# Recon B: Cover Flow and covers pipeline, RockWheel -> ipod6g

Repo: . (read only; nothing changed).
Verified by reading code only. Nothing was built or run.

## 0. Architecture in one paragraph

Cover Flow is NOT in the firmware. It is a plugin: apps/plugins/pictureflow/pictureflow.c (9981 lines),
built as pictureflow.rock into PLUGIN_DEMOS_DIR (apps/plugins/pictureflow/pictureflow.make:9-24).
Its covers are produced by a "covers pass" that runs from the tagcache thread after an import or a tagcache
commit change, and stored in files under /.rockbox. Firmware side (apps/itunesdb.c, the "itunesdb_*" API,
header apps/itunesdb.h) is the storage and lookup layer; it is named itunesdb but its cover code does not need
iTunesDB. Lists (apps/list_covers.c), album header (apps/album_header.c), Now Playing and main menu pane
(apps/gui/skin_engine/menu_cover.c), palette (apps/gui/skin_engine/cover_palette.c) and noise filter
(apps/cover_noise.c) all read those files via itunesdb_find_track_art() / itunesdb_find_album_art().

Files that the task named but that are NOT present as named:
- apps/gui/skin_engine/menu_cover.c, cover_palette.c, list_covers.c, covers_table.c, cover_noise.c,
  album_header.c, synced_covers.c: present (paths as given).
- Cover Flow itself: apps/plugins/pictureflow/pictureflow.c (+ apps/plugins/pictureflow.c, a 32-line stub).
- apps/recorder/albumart.c: present. apps/plugins/lib/pluginlib_albumart.c, apps/plugins/lib/picture.c: present.
- firmware/usbstack/iap2/artwork.c (1125 lines): iAP2 artwork for accessories (car/dock); not needed on ipod6g.
- The "Make Covers for Sideloaded Songs" desktop app is NOT in this repo. Only its output format is
  documented (covers_inbox.dat, apps/covers_table.h:~150-215) and the device reader (itunesdb.c, tagcache.c).

## 1. CORE QUESTION: where do covers come from without ArtworkDB?

Lookup order for a playing or listed track (apps/itunesdb.c:9018 itunesdb_find_track_art):
1. Finder's cover from ArtworkDB/ithmb (itunesdb_find_art, itunesdb.c:7033). Needs ArtworkDB; absent on ipod6g.
2. The song's own picture, made by Cover Flow's pass from its embedded tags (song_cover, itunesdb.c:8968-9014,
   frames in /.rockbox/covers_frames.dat, slot = (slot-1)*COVER_SLOT, itunesdb.c:9009).
3. The album's cover (itunesdb_find_album_art, itunesdb.c:8919-8933, keyed by album name+artist, covers.dat).
4. album_header_album_art (album_header.c:~340-365), the first song of the album that has one.

The covers themselves are made by pictureflow.c:
- collect_cover_jobs (pictureflow.c ~ "static int collect_cover_jobs", after line 2164 region) walks all
  tagcache songs (rb->tagcache_for_each_track), groups by album key.
- prepare_covers (pictureflow.c:9620) calls rb->itunesdb_covers_begin(albums, tracks, images_changed)
  (itunesdb.c:9568). Returns skip if the job buffer is too small.
- Per song (pictureflow.c ~9380-9480):
  a. tags from rb->itunesdb_scan_tags() or rb->get_metadata(); embedded picture position/size/type read there.
  b. Embedded picture of JPEG type: decoded and stored (song_picture). PNG type or unreadable: reason set,
     no picture shown (9423-9437).
  c. If no embedded result: folder image via folder_image() (pictureflow.c ~8805-8830), which calls
     search_albumart_files(tags, ":") from apps/recorder/albumart.c (rules in section 4).
  d. If folder has cover.png or folder.png (folder_png, pictureflow.c:8655-8667, 8833): reason = PNG, not shown.
- Result written via rb->itunesdb_song_put (pictureflow.c:9475) and rb->itunesdb_covers_end (9737).

Trigger without iTunesDB (root_menu.c:2762-2830): Updating Library runs the plugin with --album-list
(ITUNESDB_ALBUM_LIST, itunesdb.h:278) when `imported` is true. `imported` is true when
tagcache_get_commitid() changes (root_menu.c ~2762-2770), so a commit of the tagcache (for example a
boot scan that found new files) is enough. covers_stale (root_menu.c ~2790-2800) also requires
tc->ramcache. Also covers_pass() in tagcache.c:13027 runs on Q_COVERS_CHANGED, and itunesdb_slides_todo
runs at boot (tagcache.c:13468-13480).

Answer:
- The covers path from embedded tags (FLAC/ID3/MP4/ASF) and folder files does NOT need ArtworkDB or
  iTunesDB. The making reads tagcache songs and file tags. ITUNESDB_HAVE_ART is defined on ipod6g
  (apps/itunesdb.h:273-274 needs HAVE_ALBUMART and 16-bit RGB565; both true, ipod6g.h:53 and ipod6g.h LCD).
  So the whole pipeline is compiled on ipod6g.
- Not verified by running: the pass has never been run on ipod6g. Code reading says it works without an
  iTunesDB file (itunesdb_exists() at itunesdb.c:692 gates only the import, tagcache.c:13870-13935).
- What IS missing without iTunes: Finder's ArtworkDB covers (step 1 above), synced covers
  (HAVE_SYNCED_MENU_COVERS is IPOD_VIDEO/IPOD_COLOR only, synced_covers.h:35), and the desktop-computed inbox
  (covers_inbox.dat, only for PNG/progressive pictures). Nothing else from iTunesDB is needed for covers.
- Consequence for PNG/progressive: without the inbox they are never shown (see section 3).

## 2. End-to-end data flow (file:line)

1. Boot / Updating Library: tagcache.c:13440-13600 (Q_IMPORT_ITUNES, Q_SYNCED), 13013-13085 (covers_pass).
2. root_menu.c:2762-2830: decides to start pictureflow --album-list (plugin_load of PLUGIN_DEMOS_DIR/pictureflow.rock).
3. pictureflow.c:9890-9900: plugin entry; ITUNESDB_ALBUM_LIST branch builds the album index and covers.
4. pictureflow.c:9620 prepare_covers: collect jobs -> itunesdb_covers_begin (itunesdb.c:9568).
5. Per song: pictureflow.c:9380-9480 (described above) -> itunesdb_song_put (itunesdb.c:10449).
6. Files written: covers.dat (COVERS_FILE, itunesdb.c:5564), covers_frames.dat (5565), covers_slides.dat (5566),
   itunesdb_slides.dat (SLIDES_FILE, 5395-5400), itunesdb_colours.dat (COLOURS_FILE 5452),
   itunesdb_art.dat (ART_FILE 5353), covers_remade.dat (itunesdb.h:610), covers_inbox.dat (in covers_table.h).
7. Slides for Cover Flow: itunesdb_make_slides (itunesdb.c:8426), colours by cover_palette_colour
   (cover_palette.c:47), noise check (cover_noise.c, itunesdb.c:8696).
8. Cover Flow display: pictureflow.c reads slides via rb->itunesdb_load_art / load_cover_slide
   (itunesdb.c:9007-9030 region; load_cover_slide ~9040-9075), draws with wheel and animation.
9. Lists: list_covers.c reads list_covers.dat (COVERS_FILE, list_covers.c:83), 36 px thumbnails
   (LINE_COVER_SIZE 36 at apps/gui/line.h:274, 32 on photo).
10. Album header: album_header.c:430-432 (COVER_TABLE_FILE /.rockbox/album_cover_songs.dat, album_header.c:505).
11. Now Playing / main menu: menu_cover.c:383,433,1195 call itunesdb_find_track_art.

## 3. Formats

Embedded (lib/rbcodec/metadata/):
- FLAC PICTURE block (type 6): flac.c:55-66 accepts MIME "image/jpeg", "image/jpg" (JPEG) and "image/png" (PNG).
  Only the first picture is kept, or a later JPEG replaces an earlier PNG (flac.c:180-186, 206-207).
  Picture size must fit the metadata block (flac.c:226-230). Code is gated by HAVE_ALBUMART (flac.c:~180),
  true on ipod6g (ipod6g.h:53).
- ID3 APIC: lib/rbcodec/metadata/id3tags.c:411-510 (type from MIME/format byte, JPG/PNG), 1484-1508
  (first APIC or JPEG replacing a non-JPEG). Frame table entry id3tags.c:671.
- MP4 covr: lib/rbcodec/metadata/mp4.c:556-612 (JPEG preferred; PNG only if no other).
- ASF/WMA: lib/rbcodec/metadata/asf.c:573-592.
- Only one embedded picture per file is used (the first, or the first JPEG).

Decoding:
- Core JPEG decoder (HAVE_JPEG, true on ipod6g, ipod6g.h:59). Baseline JPEG is decoded.
- PNG is NOT decoded by the cover pass. Only recognised. pictureflow.c:8921-8926 comment: decoding a 1000x1000
  PNG took 13 s on the iPod Video, a 600x600 JPEG 1.5 s, so PNG/progressive are not made. Reason codes
  ITUNESDB_COVER_PNG and ITUNESDB_COVER_PROGRESSIVE (apps/itunesdb.h:300-306).
- Progressive JPEG is detected by the SOF2 marker 0xC2 in the first 64 markers (pictureflow.c:8929-8960).
- Other pictures (BMP in tags, damaged, decoder crash): reason ITUNESDB_COVER_UNREADABLE.
- Decode room: decode_size = 0x40000 (256 KB) in the plugin buffer (pictureflow.c:9626). Max picture size
  that decodes is not verified (not checked in the JPEG decoder; the frame is then 200x200 max, FRAME_SIDE 200,
  itunesdb.c:5372).

apps/recorder/albumart.c: USE_JPEG_COVER defined when HAVE_JPEG (albumart.c:37-39). Used only by the older
Rockbox album-art path (playback.c:2248, skin %C); with ITUNESDB_HAVE_ART the pictureflow path
(pictureflow.c:2997-3020 is #ifndef ITUNESDB_HAVE_ART) does not use it for covers.

Storage sizes (itunesdb.c):
- FRAME_SIDE 200, FRAME_MAX 40000 px, RGB565 = 80 KB per frame.
- COVER_SLOT = 80 KB aligned to 2048 = 80896 B (itunesdb.c:5570).
- Slide: ITUNESDB_SLIDE_SIZE = MIN(MAX(240*17/30, 320*2/5), 240*2/3) = 136 px (itunesdb.h:315-316),
  slide slot ~37 KB + header.
- Large picture: LARGE_PIXELS = 240*240 (itunesdb.c:5369), COVER_LARGE_SLOT (itunesdb.c:5634).
- Max distinct covers: COVERS_SLOTS_MAX 26000 (itunesdb.c:5575, covers_table.h:COVERS_INBOX_MAX 26000).
  26000 * 80896 B = 2.10e9 B, just under the 2 GiB offset limit noted at itunesdb.c:5573-5575.
  Above that, no more slots (itunesdb.c:8907 check).
  Song picture slot is 15 bits (PICTURE_MARK, itunesdb.c:11036; #error if >= 0x8000).

## 4. Folder art: filename search rules

apps/recorder/albumart.c:120-252, search_albumart_files(id3, size_string, ...). Cover Flow calls it with ":"
(pictureflow.c:8807, 3014), so track_first=0 and size_string is "" (no size). Extensions tried in order:
jpeg, jpg, bmp (try_exts, albumart.c:60-75; the `EXT` define is "bmp" only without JPEG).
Order in the folder of the track (pass 0):
  1. <album name>.{jpeg,jpg,bmp} in the track's folder (albumart.c:~174)
  2. cover.{jpeg,jpg,bmp} in the folder (albumart.c:~182)
  3. folder.jpg, exact name, only when size_string is empty (albumart.c:188-192)
  4. /.rockbox/albumart/<artist>-<album>.{jpeg,jpg,bmp} (albumart.c:~197-206), artist = albumartist or artist
  5. parent folder: <album>.{...} then cover.{...} (albumart.c:~209-234)
Pass 1 (only when track_first or pass): <track basename>.{jpeg,jpg,bmp} first, then as above.
- Not searched by the core: cover.png, folder.png, front.jpg, albumart.jpg, folder.jpeg. cover.png and
  folder.png are checked separately only to mark them as PNG-not-shown (pictureflow.c:8655, 8833).
- File names are matched with file_exists (case rules of FAT, i.e. case-insensitive).
- The track's own album name is used as file name (fix_path_part sanitises it).

Embedded before folder: the ordering is set by global_settings.album_art (apps/settings.h:151, 757;
settings_list.c:1576 "off, prefer embedded, prefer image file"). In the ITUNESDB_HAVE_ART path, the cover pass
uses the embedded picture first when present (pictureflow.c:9423-9428), then the folder image (9440+).
Not verified: whether the album_art setting is consulted in the new path (only the setting's existence is
verified).

## 5. Cache files under /.rockbox (ROCKBOX_DIR)

| file | defined at | content |
|---|---|---|
| covers.dat | itunesdb.c:5564 | album cover table (COVERS_MAGIC "RBCV"? see 5563-5570), per album key, slot, colour |
| covers_frames.dat | itunesdb.c:5565 | 200x200 RGB565 frames, COVER_SLOT each (2048-aligned) |
| covers_slides.dat | itunesdb.c:5566 | Cover Flow slides (136 px), slot per slide, SLIDE_MAGIC header |
| itunesdb_slides.dat | itunesdb.c:5395-5400 | slides of the earlier scheme (Finder) |
| itunesdb_slides.todo | itunesdb.c:5396 (SLIDES_TODO) | marker; boot makes slides |
| itunesdb_art.dat | itunesdb.c:5353 (ART_FILE, version 5) | art index |
| itunesdb_colours.dat | itunesdb.c:5452 (COLOURS_FILE, version 3) | colours per slide |
| covers_remade.dat | itunesdb.h:610 | slides to remake (noise) |
| covers_inbox.dat | covers_table.h (layout doc) | desktop-written covers (format RWCI, see below) |
| list_covers.dat | list_covers.c:83 | 36 px list covers, file header + entries |
| album_cover_songs.dat | album_header.c:505 | album header cover songs |
| list_artists.dat | artist_rows.c:50 | artist rows |
| pictureflow_album.idx | itunesdb.h:254 (ITUNESDB_ALBUM_INDEX) | album list, magic "PFIW" |
| pfraw files | pictureflow.c:309-340 (CACHE_PREFIX, CACHE_VERSION 5) | per-album pre-rendered Cover Flow slides |
| health log | health_note | health_log.h |

Desktop input format (covers_table.h, big comment): header struct covers_inbox_header (magic 0x49435752 "RWCI",
version 1, side = ITUNESDB_LARGE_SIDE, RGB565=1, file_size, index_crc, header_crc), entries struct
covers_inbox_entry (size, quick key, crc, adler, offset, length, colour), blocks struct covers_inbox_block
(magic "RWCP" 0x50435752, kind LARGE/FRAME/SLIDE/ROW, width, height, crc). All little-endian, blocks 512-aligned.
The file's time must be earlier than the tags. Written by the desktop app, not present in this repo.

Song entries (in memory and on disk): covers_table.h struct covers_song_ram (path hash, word = slot|reason<<20|flags<<24,
check = covers_file_check(size, pic_pos, pic_size)). A song is shown only if its file size and picture
position still match (itunesdb.c:9000-9004).

## 6. Memory use

- Plugin buffer: PLUGIN_BUFFER_SIZE 0x200000 = 2 MiB on ipod6g (ipod6g.h:149). Cover Flow runs entirely in it.
  Split (pictureflow.c:7161-7210): aa_cache 256 KB max (aa_bufsz = min(buf/4, 0x40000)); slides; frames;
  card area.
- Cover pass job buffer: cover_job struct = 40 B (pictureflow.c:8465-8476) + 2 x int32 starts per album.
  With the 2 MiB buffer, after the 256 KB decode room: about (2 MiB - 256 KB) / 48 B = roughly 39,000 songs
  per pass (estimate from code; collect_cover_jobs at pictureflow.c "most = room*sizeof/(sizeof+8) - 1").
  If the library is bigger, *all = false (pictureflow.c collect_cover_jobs), i.e. the pass covers only part
  and it is redone later. Not verified by running.
- Album list index entries and slides are in the same buffer.
- list_covers.c: KEPT 256 covers in RAM (list_covers.c:128): 256 x 36x36x2 B = 648 KB; READ_COVERS 4,
  READ_NOW_COVERS 8, MAP_RUNS 128 (list_covers.c:135-153).
- album_header.c: COVER_MAX 60 (album_header.c:70).
- itunesdb.c: SCAN_SONGS_MAX 32768 kept scan records (itunesdb.c:10819).
- tagcache: TAGCACHE_BUFSZ-sized buffers per thread; the ramcache is enabled on ipod6g because
  MEMORYSIZE = 64 (tools/configure:2165-2171) and HAVE_TC_RAMCACHE needs MEMORYSIZE >= 8 (config.h:1005-1013).
- Static buffers in menu_cover.c: CACHEALIGN_ATTR buffer at menu_cover.c:712.
- Number of albums/covers at 512 GB: the frames file grows per album (~80 KB + slide ~37 KB + large ~115 KB
  per distinct picture). 1000 albums ~ 230 MB; disk space is checked (COVERS_FREE_MIN =
  tagcache_caches_floor_kb(), itunesdb.c:5581). 26000 distinct pictures is the hard cap (COVERS_SLOTS_MAX).
- Album index (ITUNESDB_ALBUM_INDEX) is read into the plugin buffer; the cap is the buffer.

## 7. PortalPlayer / hardware dependencies (pictureflow + cover modules)

- Second core: NUM_CORES 2 on PP (config.h:1297); ipod6g single core (config.h:1320, FORCE_SINGLE_CORE?).
  Pictureflow's COP thread (cop_thread, pictureflow.c:4948-4990) is under PF_COP_FROM / PF_SHOW_ON_COP
  (pictureflow.c:4350-4377: needs NUM_CORES > 1 and HAVE_LCD_UPDATE_FROM). On ipod6g these are OFF:
  PF_CORES 1 (pictureflow.c:4343-4348). menu_cover.c PAN_ON_COP (685-686) also OFF.
  -> Cover Flow draws on the single core, no COP. Performance on 216 MHz ARM926 is unknown (not measured).
- IRAM: pictureflow comment at 4321 "Nothing is in IRAM". Not an issue for ipod6g (no IRAM use found in the
  cover code; grep for IRAM/ICODE/IDATA in the cover files returned nothing).
- BCM LCD: not used in cover code. Screen code is generic (lcd.h, LCD_PIXELFORMAT RGB565 ipod6g.h:90).
  Cover code needs LCD_PIXELFORMAT==RGB565 and LCD_DEPTH 16 (itunesdb.h:273, menu_cover.c:883, 1302).
  ipod6g uses LCD_IPOD6GNANO3G4G (config.h:250, ipod6g.h:134). Stride: HORIZONTAL_STRIDE default (config.h:839).
- Cache ops: commit_dcache / commit_discard_dcache in pictureflow.c:4958, 4968, 5090 (under PF_COP_FROM/
  PF_SHOW_ON_COP) and menu_cover.c:731, 1104. Generic API; ARM926 cache code is in firmware/target/arm/cpucache-arm.h
  (present). Not verified on ipod6g cache maintenance.
- Timers: pictureflow uses a hard-coded USEC timer address PF_USEC_TIMER 0x60005010 (pictureflow.c:714-715),
  defined ONLY for CPU PP5020/PP5022/PP5024. On ipod6g it is undefined, so the fallback (pictureflow.c:7646-7649)
  uses current_tick * 10000 (HZ=100). Timing resolution of the animation clock: 10 ms instead of 1 us.
  Not a crash, but a lower-precision animation clock. USEC_TIMER on S5L8702 is TECNT with prescaler 1 MHz
  (firmware/export/s5l87xx.h:865, firmware/target/arm/s5l8702/clocking-s5l8702.c:404), so USEC_TIMER itself is fine.
  list_covers.c:249-255 uses the real USEC_TIMER macro (fine on ipod6g).
- Wheel timer: timer_register(1, NULL, TIMER_FREQ / WHEEL_READS, wheel_read) (pictureflow.c:7480). TIMER_FREQ on
  S5L8702 is the generic timer (s5l87xx.h:837 ECLK 12 MHz). Generic timer.c used; timer-s5l8702.c implements it
  (firmware/target/arm/s5l8702/timer-s5l8702.c:28-80). Not run.
- Unaligned access: covers_table.c:29-31 uses a may_alias word access only when little-endian (ARM926 little-endian
  is fine). Otherwise byte-wise sums.
- Endianness: covers_inbox format is little-endian (covers_table.h). Frames are RGB565 native.
- Sector size: ipod6g MAX_VIRT/DEFAULT/PHYS_SECTOR_SIZE = 4096 (ipod6g.h:207-213).
  * Cover readers: itunesdb.c:182 READ_ALIGN 2048 ("the largest sector there is") and COVER_SLOT 2048-aligned.
    Those are fine for 512 B sectors but not for 4 KB sectors (reads that straddle a 4 KB sector are slower, not wrong).
  * list_covers.c:71 SLOT_SIZE is a multiple of 512 only. file_map() requires offset and length to be multiples of
    the FAT sector size (firmware/common/file.c:1419-1420: EINVAL when not). On a 4096-B-sector volume the list
    cover map is never built; read_now() then falls back to read_by_name() (list_covers.c:1026-1034).
    So lists fall back to by-name reads. Slower; not a crash. Verify on device.
  * file.c:1406-1468 uses fat_file_sector_size() so it is generic.
- HAVE_ATA_POWER_OFF is NOT defined on ipod6g (ipodvideo.h:213 has it; ipod6g.h does not) so FLASH_WAKES = 0
  (list_covers.c:227-233). HAVE_ATA_DMA yes (ipod6g.h:17): READ_YIELDS=1 (list_covers.c:236).
- Storage: CONFIG_STORAGE STORAGE_ATA (ipod6g.h:13); HAVE_FILE_MAP via file_map.h:39 on native builds.

## 8. Every IPOD_VIDEO / IPOD_COLOR / HAVE_* guard that gates covers

Search results (apps/ and firmware/):
- ITUNESDB_HAVE_ART: itunesdb.h:273-274 = HAVE_ALBUMART && LCD_DEPTH==16 && RGB565. TRUE on ipod6g.
  Gates the whole cover pipeline in itunesdb.c, album_header.c (100,308,1138-1377), list_covers.c:63,
  synced_covers.c:30, pictureflow.c (2999-3020 uses the old path if NOT set), tagcache.c:13467-13600, root_menu.c:2785-2830.
- HAVE_MENU_ART: menu_cover.h:35 = ITUNESDB_HAVE_ART && (UI_MENU_PANE || UI_MAIN_MENU_PANE). Depends on theme.
- HAVE_MENU_COVER: menu_cover.h:62 = HAVE_MENU_ART && !HAVE_REMOTE_LCD && LCD_STRIDEFORMAT != VERTICAL && !BOOTLOADER.
- HAVE_MOVING_COVER: menu_cover.h:66 only with UI_MENU_PANE (not ipod6g's theme question; ui_theme.h:39 UI_MAIN_MENU_PANE).
- MENU_COVER_SHARP: menu_cover.c:79-80 (HAVE_MENU_COVER && HAVE_JPEG && HAVE_TAGCACHE). TRUE on ipod6g.
- HAVE_SYNCED_MENU_COVERS: synced_covers.h:35 = ITUNESDB_HAVE_ART && (IPOD_VIDEO || IPOD_COLOR). FALSE on ipod6g.
  Also menu.c:224,257, main_menu.c:146,971 are guarded by it. Off = fine.
- SYNCED_COVERS_DESCRIPTION: synced_covers.h:44 (IPOD_VIDEO). FALSE on ipod6g.
- ITUNESDB_FINDER_LARGE: itunesdb.h:536 under IPOD_COLOR. FALSE.
- LIBRARY_ROWS_MAX / LIBRARY_SHARE (65000 song rows): tagcache.c:8291 = HAVE_TC_RAMCACHE && (IPOD_VIDEO || IPOD_COLOR).
  FALSE on ipod6g. The lists' row limit that the iPod Video uses is therefore NOT present on ipod6g; the
  behaviour there (defaults) must be checked for thousands of albums. Important for the 512 GB library.
- itunesdb.c:5373 IPOD_COLOR (LARGE_TURNED_FORMAT): not used on ipod6g.
- USB_IPOD_IDENTITY: not in cover modules; in usbstack. HAVE_USB_IAP2 (usb_iap2.h:55, USB_ENABLE_IAP) used by album_header.c:756
  (iAP2 artwork for accessories; not needed).
- HAVE_PICTUREFLOW_INTEGRATION: config.h:1013 = HAVE_TAGCACHE. TRUE.
- HAVE_TC_RAMCACHE: config.h:1008 (MEMORYSIZE>=8, not simulator). TRUE on ipod6g (MEMORYSIZE 64, tools/configure:2168).
- HAVE_DIRCACHE: config.h:1005. TRUE.
- HAVE_JPEG: ipod6g.h:59. TRUE.
- HAVE_FILE_MAP: file_map.h:39. TRUE (native).
- USE_JPEG_COVER: albumart.c:37-39. TRUE.
- IPOD_VIDEO in pictureflow.c: NOT used. CONFIG_KEYPAD IPOD_4G_PAD: pictureflow.c:75-102, 167-169. ipod6g uses IPOD_4G_PAD (ipod6g.h:110). OK.
- CONFIG_CPU PP5020/22/24 in pictureflow.c:713-715 (PF_USEC_TIMER only). See section 7.
- NUM_CORES > 1 / PF_COP_FROM / PF_SHOW_ON_COP: off on ipod6g (section 7).
- HAVE_WHEEL_POSITION: ipod6g.h:202 TRUE. Used by pictureflow.c (wheel, 7337-7611) and list.c:816, 1142, 1352.

Result: on ipod6g the cover pipeline is compiled; the synced/iPod-Video-only parts and the 65000-row list limit
are off. No IPOD_VIDEO guard is needed to make Cover Flow itself work. Things to check: NUM_CORES==1 paths
(performance), the 4 KB sector fallback for lists (section 7), and the library row limit (tagcache.c:8291).

## 9. Wheel input and kinetic scrolling

- Driver: firmware/target/arm/ipod/button-clickwheel.c. firmware/SOURCES:822 compiles it for CONFIG_CPU
  S5L8702 (also PP path via #ifdef CPU_PP). So ipod6g uses the SAME clickwheel driver as the PP ipod video,
  with the S5L8702 branches (CONFIG_CPU==S5L8702, lines 120, 246, 402-460, 506).
- HAVE_WHEEL_POSITION hook: button-clickwheel.c:115-117 (static wheel_position), 199 (in the read),
  267-269 (wheel_position = whl for ALL CPUs; not under CPU_PP), 279-282 (wheel_status()).
  So ipod6g gets the absolute wheel position. No missing hook. The RockWheel addition is not PP-only.
- wheel_status() is exported to plugins: apps/plugin.c:874-876, apps/plugin.h:1055-1057.
- Pictureflow reads it in wheel_read() (pictureflow.c:7367-7412), via a 100 Hz timer (WHEEL_READS 100, 7339-7480).
  Kinetic scrolling: wheel.energy / roll_start / roll_speed (pictureflow.c:7358-7600). Flick energy from
  readings over WHEEL_RECENT 12 readings (7428-7433). Stops after WHEEL_HELD 8 readings (7340-7346).
- Button hold: HAS_BUTTON_HOLD (button-target.h, s5l8702 ipod6g) so pictureflow uses rb->button_hold() (7369-7371).
- Lists (list.c) kinetic: list.c:816, 1142-1144 (QUICK_SCROLL_LIFT with button_wheel_untouched_ticks()).
- HAVE_WHEEL_ACCELERATION defined on ipod6g (ipod6g.h:77); button_wheel_fine etc. in button.h:105.
- Button codes: ipod6g uses the same button-target.h as for the 4G pad: BUTTON_SELECT, LEFT, RIGHT,
  SCROLL_FWD/BACK, PLAY, MENU (firmware/target/arm/s5l8702/ipod6g/button-target.h). Matches IPOD_4G_PAD.
- Verdict: no missing hook found for wheel position on ipod6g. Not verified on hardware: the whl value on
  S5L8702 (wheel_packet_position, clickwheel driver) reads the same packet as PP (status & 0x800000ff == 0x8000001a).

## 10. Desktop app and what the device cannot do

Documented (README.md:30, 259-260; docs/advanced.md:43-50; README "Covers" text):
- The desktop app ("Make Covers for Sideloaded Songs") writes .rockbox/covers_inbox.dat for songs whose
  picture is PNG or progressive JPEG. The device cannot decode these (pictureflow.c:8921-8926).
- Desktop app uses Finder/iTunes-produced covers for synced songs; the inbox is for sideloaded songs only.
- The app also sets the inbox file's time earlier than the tags so the device trusts it (covers_table.h text).
- On the device: itunesdb_inbox_find/take (itunesdb.c:10619-10721); pictureflow.c:9255-9330 uses it
  (itunesdb_inbox_find / take) before decoding.
- What the desktop can do that the device cannot: decode PNG and progressive JPEG, and scale covers in
  advance; compute colours; write the file before sync. On ipod6g without any desktop app, PNG and
  progressive-JPEG covers are NOT shown in Cover Flow, lists or Now Playing.
- Not in this repo: the desktop app source. Not verified what Crate (the user's sync tool) writes.

## 11. Formats that work vs not (summary)

- FLAC with embedded JPEG PICTURE block: works (flac.c, pictureflow.c JPEG path).
- FLAC with embedded PNG: parsed, NOT shown (reason PNG).
- MP3/AAC/ALAC with ID3 APIC JPEG: works (id3tags.c, mp4.c).
- Baseline JPEG in folder (cover.jpg, <album>.jpg, folder.jpg, albumart/, parent): works.
- Folder cover.png / folder.png: NOT shown (reason PNG).
- Progressive JPEG (SOF2): NOT shown (reason PROGRESSIVE).
- BMP in folder (cover.bmp, <album>.bmp): searched by the core, decoder support not verified; the cover pass
  decodes only JPEG (pictureflow.c:9426) so BMP embedded is UNREADABLE; folder BMP decode path not checked.
- Size limits: no hard limit found in the code except the 256 KB decode room (pictureflow.c:9626), the
  FRAME_SIDE box 200 px (itunesdb.c:5372) for the frame and 136 px for the slide, and 240 px large side.
  A very large JPEG may fail. Not verified.

## 12. Things that do not appear / not found

- No separate "covers without iTunes" mode: the pass is the same code. Not tested on ipod6g.
- ArtworkDB and ithmb code (itunesdb.c:5346-7100) remains compiled on ipod6g; it simply finds no file.
- Synced covers, Finder covers, Play Counts: off or unused on ipod6g (HAVE_SYNCED_MENU_COVERS false).
- The album-art "Moving cover" (HAVE_MOVING_COVER) depends on UI_MENU_PANE (theme), not on the target.
- The `tests/covers` and `tests/noise` directories exist and test covers_table.c and cover_noise.c on the host.
- Not read in full: album_header.c (1389 lines), list_covers.c (1862), cover_palette.c (1723), menu_cover.c (1786),
  tagcache.c (14102 lines, only the covers-related regions). Line references for those are partial.

## 13. Open questions / verify on device

1. Does the covers pass actually finish on ipod6g with thousands of albums (buffer ~39,000 song jobs; part passes)?
2. List covers on a 4 KB sector FAT volume: map disabled (file.c:1419), by-name fallback. Speed?
3. The LIBRARY_ROWS_MAX path (tagcache.c:8291) is off on ipod6g. Lists of thousands of songs may behave differently.
4. Animation clock on ipod6g uses 10 ms ticks (pictureflow.c:7646-7649). Check smoothness.
5. Single core: Cover Flow draws without the COP. Measure frame rate (no measurements in repo for ipod6g).
6. Does the album_art setting (embedded vs folder) affect the new path? Not verified.
7. Desktop inbox (covers_inbox.dat) is needed for PNG/progressive covers; Crate would need to write it, or the user accepts no cover.
