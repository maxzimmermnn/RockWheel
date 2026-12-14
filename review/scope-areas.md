# Scope by area (ipod6g build)

Generated from `make V=1` of `build-review-ipod6g` (1759 compiled sources). Flags: P = in the port diff `upstream/main..ipod6g`, R = changed by RockWheel against `f3ffe789ef`, M = changed in `rockbox/master` since `f3ffe789ef`.

Headers do not appear as compiled sources; the config headers `firmware/export/config/ipod6g.h`, `ipodvideo.h`, `firmware/export/config.h` and every header the diffs touch are in scope too.

## Tier A

### apps-other (51)

- `apps/abrepeat.c` 
- `apps/beep.c` 
- `apps/core_keymap.c` 
- `apps/enc_config.c` 
- `apps/fileop.c` 
- `apps/rbcodec_helpers.c` 
- `apps/screen_access.c` 
- `apps/status.c` 
- `apps/usb_keymaps.c` 
- `apps/cuesheet.c` M
- `apps/open_plugin.c` M
- `apps/album_years.c` R
- `apps/artist_rows.c` R
- `apps/chapters.c` R
- `apps/codecs.c` R
- `apps/crash_log.c` R
- `apps/disk_use.c` R
- `apps/eq_curve.c` R
- `apps/eq_editor.c` R
- `apps/eq_files.c` R
- `apps/file_write.c` R
- `apps/filetree.c` R
- `apps/free_space.c` R
- `apps/hang_text.c` R
- `apps/iap/iap-lingo1.c` R
- `apps/ipod_playlists.c` R
- `apps/keymaps/keymap-ipod.c` R
- `apps/line_reader.c` R
- `apps/menu.c` R
- `apps/music_search.c` R
- `apps/night_mode.c` R
- `apps/on_the_go.c` R
- `apps/photos_panel.c` R
- `apps/screens.c` R
- `apps/smart_playlists.c` R
- `apps/sortkey.c` R
- `apps/talk.c` R
- `apps/action.c` RM
- `apps/bookmark.c` RM
- `apps/debug_menu.c` RM
- `apps/iap/iap-core.c` RM
- `apps/iap/iap-lingo0.c` RM
- `apps/iap/iap-lingo2.c` RM
- `apps/iap/iap-lingo3.c` RM
- `apps/iap/iap-lingo4.c` RM
- `apps/language.c` RM
- `apps/onplay.c` RM
- `apps/plugin.c` RM
- `apps/shortcuts.c` RM
- `apps/main.c` PRM
- `apps/misc.c` PRM

### codecs (10)

- `lib/rbcodec/codecs/codec_crt0.c` 
- `lib/rbcodec/codecs/lib/codeclib.c` 
- `lib/rbcodec/codecs/lib/ffmpeg_bitstream.c` 
- `lib/rbcodec/codecs/lib/fft-ffmpeg.c` 
- `lib/rbcodec/codecs/lib/mdct.c` 
- `lib/rbcodec/codecs/lib/mdct_lookup.c` 
- `lib/rbcodec/codecs/libffmpegFLAC/shndec.c` 
- `lib/rbcodec/codecs/flac.c` RM
- `lib/rbcodec/codecs/libffmpegFLAC/arm.S` PM
- `lib/rbcodec/codecs/libffmpegFLAC/decoder.c` PRM

### core-fs-dircache (10)

- `firmware/common/dir.c` R
- `firmware/common/file_internal.c` R
- `firmware/common/fileobj_mgr.c` R
- `firmware/common/disk.c` RM
- `firmware/common/disk_cache.c` RM
- `firmware/common/fat.c` RM
- `firmware/common/file.c` RM
- `firmware/common/pathfuncs.c` RM
- `firmware/storage.c` RM
- `firmware/common/dircache.c` PRM

### core-kernel (16)

- `firmware/asm/arm/ffs.S` 
- `firmware/asm/arm/memcpy.S` 
- `firmware/asm/arm/memmove.S` 
- `firmware/asm/arm/memset.S` 
- `firmware/asm/arm/memset16.S` 
- `firmware/asm/strlen.c` 
- `firmware/kernel/mrsw_lock.c` 
- `firmware/kernel/mutex.c` 
- `firmware/kernel/semaphore.c` 
- `firmware/kernel/queue.c` R
- `firmware/kernel/thread.c` R
- `firmware/kernel/tick.c` R
- `firmware/kernel/timeout.c` R
- `firmware/timer.c` R
- `firmware/kernel/thread-common.c` RM
- `firmware/system.c` RM

### core-playback-playlist (11)

- `apps/audio_path.c` 
- `apps/voice_thread.c` 
- `apps/audio_thread.c` R
- `apps/codec_thread.c` R
- `apps/playlist_viewer.c` R
- `apps/scrobbler.c` R
- `apps/buffering.c` RM
- `apps/pcmbuf.c` RM
- `apps/playback.c` RM
- `apps/playlist.c` RM
- `apps/playlist_catalog.c` PR

### core-settings-ui (5)

- `apps/filetypes.c` RM
- `apps/settings.c` RM
- `apps/tree.c` PR
- `apps/root_menu.c` PRM
- `apps/settings_list.c` PRM

### dsp (17)

- `lib/rbcodec/dsp/channel_mode.c` 
- `lib/rbcodec/dsp/compressor.c` 
- `lib/rbcodec/dsp/crossfeed.c` 
- `lib/rbcodec/dsp/dsp_core.c` 
- `lib/rbcodec/dsp/dsp_sample_input.c` 
- `lib/rbcodec/dsp/dsp_sample_io.c` 
- `lib/rbcodec/dsp/pbe.c` 
- `lib/rbcodec/dsp/pga.c` 
- `lib/rbcodec/dsp/resample.c` 
- `lib/rbcodec/dsp/surround.c` 
- `lib/rbcodec/dsp/tdspeed.c` 
- `lib/rbcodec/dsp/afr.c` R
- `lib/rbcodec/dsp/dsp_arm.S` R
- `lib/rbcodec/dsp/dsp_filter.c` R
- `lib/rbcodec/dsp/dsp_misc.c` R
- `lib/rbcodec/dsp/eq.c` R
- `lib/rbcodec/dsp/dsp_sample_output.c` RM

### firmware-other (88)

- `firmware/arabjoin.c` 
- `firmware/ata_idle_notify.c` 
- `firmware/chunk_alloc.c` 
- `firmware/common/adler32.c` 
- `firmware/common/ap_int.c` 
- `firmware/common/config.c` 
- `firmware/common/crc32.c` 
- `firmware/common/diacritic.c` 
- `firmware/common/fdprintf.c` 
- `firmware/common/inflate.c` 
- `firmware/common/itoa_buf.c` 
- `firmware/common/linked_list.c` 
- `firmware/common/loader_strerror.c` 
- `firmware/common/rectangle.c` 
- `firmware/common/strcasecmp.c` 
- `firmware/common/strcasestr.c` 
- `firmware/common/strlcat.c` 
- `firmware/common/strlcpy.c` 
- `firmware/common/strmemccpy.c` 
- `firmware/common/strnatcmp.c` 
- `firmware/common/strptokspn.c` 
- `firmware/common/version.c` 
- `firmware/common/zip.c` 
- `firmware/debug.c` 
- `firmware/drivers/audio/audiohw-swcodec.c` 
- `firmware/drivers/audio/cs42l55.c` 
- `firmware/drivers/led.c` 
- `firmware/drivers/serial.c` 
- `firmware/enc_base.c` 
- `firmware/general.c` 
- `firmware/hangul.c` 
- `firmware/lc-rock.c` 
- `firmware/libc/atoi.c` 
- `firmware/libc/ctype.c` 
- `firmware/libc/errno.c` 
- `firmware/libc/gmtime.c` 
- `firmware/libc/memccpy.c` 
- `firmware/libc/memchr.c` 
- `firmware/libc/memcmp.c` 
- `firmware/libc/mktime.c` 
- `firmware/libc/qsort.c` 
- `firmware/libc/random.c` 
- `firmware/libc/sprintf.c` 
- `firmware/libc/sscanf.c` 
- `firmware/libc/strcat.c` 
- `firmware/libc/strchr.c` 
- `firmware/libc/strcmp.c` 
- `firmware/libc/strcpy.c` 
- `firmware/libc/strcspn.c` 
- `firmware/libc/strncmp.c` 
- `firmware/libc/strncpy.c` 
- `firmware/libc/strrchr.c` 
- `firmware/libc/strstr.c` 
- `firmware/libc/strtol.c` 
- `firmware/libc/strtoul.c` 
- `firmware/linuxboot.c` 
- `firmware/logf.c` 
- `firmware/lru.c` 
- `firmware/pcm_sampr.c` 
- `firmware/common/rb-loader.c` M
- `firmware/common/timefuncs.c` M
- `firmware/common/vuprintf.c` M
- `firmware/drivers/usb-designware.c` M
- `firmware/backlight.c` R
- `firmware/bidi.c` R
- `firmware/buflib_mempool.c` R
- `firmware/common/acclog.c` R
- `firmware/common/nfc.c` R
- `firmware/common/panic_record.c` R
- `firmware/common/unicode.c` R
- `firmware/core_alloc.c` R
- `firmware/drivers/button.c` R
- `firmware/drivers/button_queue.c` R
- `firmware/drivers/lcd-16bit.c` R
- `firmware/drivers/wheel_policy.c` R
- `firmware/events.c` R
- `firmware/font.c` R
- `firmware/font_cache.c` R
- `firmware/hang.c` R
- `firmware/pcm.c` R
- `firmware/screendump.c` R
- `firmware/scroll_engine.c` R
- `firmware/sound.c` R
- `firmware/common/rb_namespace.c` RM
- `firmware/panic.c` RM
- `firmware/pcm_mixer.c` RM
- `firmware/powermgmt.c` RM
- `firmware/rolo.c` RM

### lib-other (5)

- `lib/skin_parser/skin_buffer.c` 
- `lib/tlsf/src/tlsf.c` 
- `lib/skin_parser/skin_parser.c` M
- `lib/skin_parser/tag_table.c` R
- `lib/skin_parser/skin_scan.c` RM

### metadata (38)

- `lib/rbcodec/metadata/a52.c` 
- `lib/rbcodec/metadata/asap.c` 
- `lib/rbcodec/metadata/ay.c` 
- `lib/rbcodec/metadata/gbs.c` 
- `lib/rbcodec/metadata/hes.c` 
- `lib/rbcodec/metadata/kss.c` 
- `lib/rbcodec/metadata/mod.c` 
- `lib/rbcodec/metadata/mp3.c` 
- `lib/rbcodec/metadata/nsf.c` 
- `lib/rbcodec/metadata/replaygain.c` 
- `lib/rbcodec/metadata/sgc.c` 
- `lib/rbcodec/metadata/sid.c` 
- `lib/rbcodec/metadata/smaf.c` 
- `lib/rbcodec/metadata/spc.c` 
- `lib/rbcodec/metadata/vgm.c` 
- `lib/rbcodec/metadata/vox.c` 
- `lib/rbcodec/metadata/aac.c` R
- `lib/rbcodec/metadata/adx.c` R
- `lib/rbcodec/metadata/aiff.c` R
- `lib/rbcodec/metadata/ape.c` R
- `lib/rbcodec/metadata/asf.c` R
- `lib/rbcodec/metadata/au.c` R
- `lib/rbcodec/metadata/metadata.c` R
- `lib/rbcodec/metadata/metadata_common.c` R
- `lib/rbcodec/metadata/monkeys.c` R
- `lib/rbcodec/metadata/mp3data.c` R
- `lib/rbcodec/metadata/mpc.c` R
- `lib/rbcodec/metadata/ogg.c` R
- `lib/rbcodec/metadata/oma.c` R
- `lib/rbcodec/metadata/rm.c` R
- `lib/rbcodec/metadata/tta.c` R
- `lib/rbcodec/metadata/wave.c` R
- `lib/rbcodec/metadata/wavpack.c` R
- `lib/rbcodec/metadata/dsd.c` RM
- `lib/rbcodec/metadata/flac.c` RM
- `lib/rbcodec/metadata/id3tags.c` RM
- `lib/rbcodec/metadata/mp4.c` RM
- `lib/rbcodec/metadata/vorbis.c` PR

### pictureflow (1)

- `apps/plugins/pictureflow/pictureflow.c` PRM

### rockwheel-library-covers (10)

- `apps/cover_noise.c` R
- `apps/covers_table.c` R
- `apps/synced_covers.c` R
- `apps/tagtree.c` RM
- `apps/album_header.c` PR
- `apps/health_log.c` PR
- `apps/itunesdb.c` PR
- `apps/library_playlists.c` PR
- `apps/list_covers.c` PR
- `apps/tagcache.c` PRM

### s5l8702-drivers (34)

- `firmware/target/arm/s5l8702/debug-s5l8702.c` 
- `firmware/target/arm/s5l8702/dma-s5l8702.c` 
- `firmware/target/arm/s5l8702/ipod6g/audio-6g.c` 
- `firmware/target/arm/s5l8702/ipod6g/backlight-6g.c` 
- `firmware/target/arm/s5l8702/ipod6g/cscodec-6g.c` 
- `firmware/target/arm/s5l8702/ipod6g/lcd-6g.c` 
- `firmware/target/arm/s5l8702/ipod6g/mikey-6g.c` 
- `firmware/target/arm/s5l8702/ipod6g/piezo-6g.c` 
- `firmware/target/arm/s5l8702/ipod6g/pmu-6g.c` 
- `firmware/target/arm/s5l8702/ipod6g/power-6g.c` 
- `firmware/target/arm/s5l8702/ipod6g/powermgmt-6g.c` 
- `firmware/target/arm/s5l8702/ipod6g/rtc-6g.c` 
- `firmware/target/arm/s5l8702/ipod6g/videoout-6g.c` 
- `firmware/target/arm/s5l8702/ipod6g/vpu-6g.c` 
- `firmware/target/arm/s5l8702/lcd-asm-s5l8702.S` 
- `firmware/target/arm/s5l8702/pl080.c` 
- `firmware/target/arm/s5l8702/timer-s5l8702.c` 
- `firmware/target/arm/s5l8702/uart-s5l8702.c` 
- `firmware/target/arm/s5l8702/crt0.S` M
- `firmware/target/arm/s5l8702/crypto-s5l8702.c` M
- `firmware/target/arm/s5l8702/gpio-s5l8702.c` M
- `firmware/target/arm/s5l8702/i2c-s5l8702.c` M
- `firmware/target/arm/s5l8702/ipod6g/adc-6g.c` M
- `firmware/target/arm/s5l8702/ipod6g/serial-6g.c` M
- `firmware/target/arm/s5l8702/ipod6g/vpu-h264-6g.c` M
- `firmware/target/arm/s5l8702/kernel-s5l8702.c` M
- `firmware/target/arm/s5l8702/norboot-s5l8702.c` M
- `firmware/target/arm/s5l8702/pcm-s5l8702.c` M
- `firmware/target/arm/s5l8702/spi-s5l8702.c` M
- `firmware/target/arm/s5l8702/system-s5l8702.c` M
- `firmware/target/arm/s5l8702/usb-s5l8702.c` M
- `firmware/target/arm/s5l8702/clocking-s5l8702.c` PM
- `firmware/target/arm/s5l8702/ipod6g/storage_ata-6g.c` PM
- `firmware/target/arm/s5l8702/lcd-s5l8702.c` PM

### target-generic (5)

- `firmware/target/arm/bits-armv4.S` 
- `firmware/target/arm/uc87xx.c` 
- `firmware/target/arm/mmu-arm.S` M
- `firmware/target/arm/system-arm-classic.c` R
- `firmware/target/arm/ipod/button-clickwheel.c` RM

### ui-gui (60)

- `apps/gui/bitmap/list-skinned.c` 
- `apps/gui/color_picker.c` 
- `apps/gui/folder_select.c` 
- `apps/gui/icon.c` 
- `apps/gui/mask_select.c` 
- `apps/gui/pitchscreen.c` 
- `apps/gui/quickscreen.c` 
- `apps/menus/menu_common.c` 
- `apps/menus/plugin_menu.c` 
- `apps/menus/recording_menu.c` 
- `apps/menus/theme_menu.c` 
- `apps/recorder/albumart.c` 
- `apps/recorder/icons.c` 
- `apps/recorder/jpeg_idct_arm.S` 
- `apps/recorder/peakmeter.c` 
- `apps/recorder/pcm_record.c` M
- `apps/recorder/recording.c` M
- `apps/gui/about_screen.c` R
- `apps/gui/backdrop.c` R
- `apps/gui/bitmap/list.c` R
- `apps/gui/brightness_strip.c` R
- `apps/gui/cover_caution.c` R
- `apps/gui/lyrics.c` R
- `apps/gui/option_select.c` R
- `apps/gui/scrollbar.c` R
- `apps/gui/skin_engine/cover_palette.c` R
- `apps/gui/skin_engine/menu_cover.c` R
- `apps/gui/skin_engine/rating_lamp.c` R
- `apps/gui/skin_engine/skin_backdrops.c` R
- `apps/gui/splash.c` R
- `apps/gui/statusbar-skinned.c` R
- `apps/gui/statusbar.c` R
- `apps/gui/transition.c` R
- `apps/gui/viewport.c` R
- `apps/gui/volume_limit.c` R
- `apps/gui/wps.c` R
- `apps/gui/yesno.c` R
- `apps/menus/display_menu.c` R
- `apps/menus/extras_menu.c` R
- `apps/menus/main_menu.c` R
- `apps/menus/playlist_menu.c` R
- `apps/menus/sound_menu.c` R
- `apps/menus/time_menu.c` R
- `apps/recorder/keyboard.c` R
- `apps/gui/line.c` RM
- `apps/gui/skin_engine/skin_display.c` RM
- `apps/gui/skin_engine/skin_engine.c` RM
- `apps/gui/skin_engine/skin_parser.c` RM
- `apps/gui/skin_engine/skin_render.c` RM
- `apps/gui/skin_engine/skin_tokens.c` RM
- `apps/menus/eq_menu.c` RM
- `apps/menus/playback_menu.c` RM
- `apps/menus/settings_menu.c` RM
- `apps/recorder/bmp.c` RM
- `apps/gui/classic_power.c` PR
- `apps/gui/list.c` PR
- `apps/gui/ui_theme.c` PR
- `apps/recorder/resize.c` PR
- `apps/gui/usb_screen.c` PRM
- `apps/recorder/jpeg_load.c` PRM

### usb (25)

- `firmware/usbstack/usb_hid.c` 
- `firmware/usbstack/iap/buffer.c` R
- `firmware/usbstack/iap/debug.c` R
- `firmware/usbstack/iap/libiap/debug.c` R
- `firmware/usbstack/iap/libiap/notification.c` R
- `firmware/usbstack/iap/libiap/span.c` R
- `firmware/usbstack/iap/notification.c` R
- `firmware/usbstack/iap2/artwork.c` R
- `firmware/usbstack/iap2/control.c` R
- `firmware/usbstack/iap2/copy.c` R
- `firmware/usbstack/iap2/link.c` R
- `firmware/usbstack/usb_acclog.c` R
- `firmware/usbstack/usb_fallback.c` R
- `firmware/usb.c` RM
- `firmware/usbstack/iap/audio.c` RM
- `firmware/usbstack/iap/libiap/fid-token-values.c` RM
- `firmware/usbstack/iap/libiap/hid.c` RM
- `firmware/usbstack/iap/libiap/iap.c` RM
- `firmware/usbstack/iap/platform.c` RM
- `firmware/usbstack/usb_audio.c` RM
- `firmware/usbstack/usb_core.c` RM
- `firmware/usbstack/usb_iap.c` RM
- `firmware/usbstack/iap2/library.c` PR
- `firmware/usbstack/iap2/port.c` PR
- `firmware/usbstack/usb_storage.c` PRM

## Tier B

### codecs (321)

- `lib/rbcodec/codecs/a52.c/` 1 files
- `lib/rbcodec/codecs/a52_rm.c/` 1 files
- `lib/rbcodec/codecs/aac.c/` 1 files
- `lib/rbcodec/codecs/aac_bsf.c/` 1 files
- `lib/rbcodec/codecs/adx.c/` 1 files
- `lib/rbcodec/codecs/aiff.c/` 1 files
- `lib/rbcodec/codecs/aiff_enc.c/` 1 files
- `lib/rbcodec/codecs/alac.c/` 1 files
- `lib/rbcodec/codecs/ape.c/` 1 files
- `lib/rbcodec/codecs/asap.c/` 1 files
- `lib/rbcodec/codecs/atrac3_oma.c/` 1 files
- `lib/rbcodec/codecs/atrac3_rm.c/` 1 files
- `lib/rbcodec/codecs/au.c/` 1 files
- `lib/rbcodec/codecs/ay.c/` 1 files
- `lib/rbcodec/codecs/cRSID/` 1 files
- `lib/rbcodec/codecs/cook.c/` 1 files
- `lib/rbcodec/codecs/demac/` 11 files
- `lib/rbcodec/codecs/dsd.c/` 1 files
- `lib/rbcodec/codecs/gbs.c/` 1 files
- `lib/rbcodec/codecs/hes.c/` 1 files
- `lib/rbcodec/codecs/kss.c/` 1 files
- `lib/rbcodec/codecs/liba52/` 5 files
- `lib/rbcodec/codecs/libalac/` 2 files
- `lib/rbcodec/codecs/libasap/` 3 files
- `lib/rbcodec/codecs/libasf/` 1 files
- `lib/rbcodec/codecs/libatrac/` 3 files
- `lib/rbcodec/codecs/libcook/` 1 files
- `lib/rbcodec/codecs/libfaad/` 31 files
- `lib/rbcodec/codecs/libgme/` 45 files
- `lib/rbcodec/codecs/libm4a/` 2 files
- `lib/rbcodec/codecs/libmad/` 10 files
- `lib/rbcodec/codecs/libmusepack/` 9 files
- `lib/rbcodec/codecs/libopus/` 78 files
- `lib/rbcodec/codecs/libpcm/` 11 files
- `lib/rbcodec/codecs/librm/` 1 files
- `lib/rbcodec/codecs/libspc/` 4 files
- `lib/rbcodec/codecs/libspeex/` 28 files
- `lib/rbcodec/codecs/libtremor/` 16 files
- `lib/rbcodec/codecs/libtta/` 2 files
- `lib/rbcodec/codecs/libwavpack/` 9 files
- `lib/rbcodec/codecs/libwma/` 2 files
- `lib/rbcodec/codecs/libwmapro/` 3 files
- `lib/rbcodec/codecs/mod.c/` 1 files
- `lib/rbcodec/codecs/mp3_enc.c/` 1 files
- `lib/rbcodec/codecs/mpa.c/` 1 files
- `lib/rbcodec/codecs/mpc.c/` 1 files
- `lib/rbcodec/codecs/nsf.c/` 1 files
- `lib/rbcodec/codecs/opus.c/` 1 files
- `lib/rbcodec/codecs/raac.c/` 1 files
- `lib/rbcodec/codecs/sgc.c/` 1 files
- `lib/rbcodec/codecs/shorten.c/` 1 files
- `lib/rbcodec/codecs/sid.c/` 1 files
- `lib/rbcodec/codecs/smaf.c/` 1 files
- `lib/rbcodec/codecs/spc.c/` 1 files
- `lib/rbcodec/codecs/speex.c/` 1 files
- `lib/rbcodec/codecs/tta.c/` 1 files
- `lib/rbcodec/codecs/vgm.c/` 1 files
- `lib/rbcodec/codecs/vorbis.c/` 1 files
- `lib/rbcodec/codecs/vox.c/` 1 files
- `lib/rbcodec/codecs/wav.c/` 1 files
- `lib/rbcodec/codecs/wav64.c/` 1 files
- `lib/rbcodec/codecs/wav_enc.c/` 1 files
- `lib/rbcodec/codecs/wavpack.c/` 1 files
- `lib/rbcodec/codecs/wavpack_enc.c/` 1 files
- `lib/rbcodec/codecs/wma.c/` 1 files
- `lib/rbcodec/codecs/wmapro.c/` 1 files

### lib-other (11)

- `lib/arm_support/support-arm.S` 
- `lib/fixedpoint/fixedpoint.c` 
- `lib/libsetjmp/arm/setjmp.S` 
- `lib/unwarminder/unwarm.c` 
- `lib/unwarminder/unwarm_arm.c` 
- `lib/unwarminder/unwarm_thumb.c` 
- `lib/unwarminder/unwarminder.c` 
- `lib/unwarminder/unwarmmem.c` 
- `lib/unwarminder/backtrace-unwarminder.c` R
- `lib/unwarminder/get_sp.S` R
- `lib/unwarminder/safe_read.S` R

### plugins (57)

- `apps/plugins/battery_bench.c/` 1 files
- `apps/plugins/imageviewer/bmp/` 1 files
- `apps/plugins/imageviewer/gif/` 5 files
- `apps/plugins/imageviewer/image_decoder.c/` 1 files
- `apps/plugins/imageviewer/imageviewer.c/` 1 files
- `apps/plugins/imageviewer/jpeg/` 3 files
- `apps/plugins/imageviewer/jpegp/` 5 files
- `apps/plugins/imageviewer/png/` 5 files
- `apps/plugins/imageviewer/ppm/` 2 files
- `apps/plugins/lib/arg_helper.c/` 1 files
- `apps/plugins/lib/bmp_smooth_scale.c/` 1 files
- `apps/plugins/lib/checkbox.c/` 1 files
- `apps/plugins/lib/configfile.c/` 1 files
- `apps/plugins/lib/display_text.c/` 1 files
- `apps/plugins/lib/extras_lang.c/` 1 files
- `apps/plugins/lib/gcc-support.c/` 1 files
- `apps/plugins/lib/helper.c/` 1 files
- `apps/plugins/lib/highscore.c/` 1 files
- `apps/plugins/lib/icon_helper.c/` 1 files
- `apps/plugins/lib/jhash.c/` 1 files
- `apps/plugins/lib/kbd_helper.c/` 1 files
- `apps/plugins/lib/md5.c/` 1 files
- `apps/plugins/lib/mul_id3.c/` 1 files
- `apps/plugins/lib/osd.c/` 1 files
- `apps/plugins/lib/overlay.c/` 1 files
- `apps/plugins/lib/picture.c/` 1 files
- `apps/plugins/lib/playback_control.c/` 1 files
- `apps/plugins/lib/pluginlib_actions.c/` 1 files
- `apps/plugins/lib/pluginlib_bmp.c/` 1 files
- `apps/plugins/lib/pluginlib_jpeg_idct_arm.S/` 1 files
- `apps/plugins/lib/pluginlib_jpeg_mem.c/` 1 files
- `apps/plugins/lib/pluginlib_resize.c/` 1 files
- `apps/plugins/lib/printcell_helper.c/` 1 files
- `apps/plugins/lib/read_image.c/` 1 files
- `apps/plugins/lib/rgb_hsv.c/` 1 files
- `apps/plugins/lib/sha1.c/` 1 files
- `apps/plugins/lib/simple_viewer.c/` 1 files
- `apps/plugins/lib/stdio_compat.c/` 1 files
- `apps/plugins/lib/xlcd_core.c/` 1 files
- `apps/plugins/lib/xlcd_draw.c/` 1 files
- `apps/plugins/lib/xlcd_scroll.c/` 1 files
- `apps/plugins/lrcplayer.c/` 1 files

## Tier C

- generated: 78 files (not reviewed)
- plugins: 906 files (not reviewed)
