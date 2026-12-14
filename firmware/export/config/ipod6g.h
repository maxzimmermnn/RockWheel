/*
 * This config file is for iPod 6G / Classic
 */

#define IPOD_ARCH 1

/* For Rolo and boot loader */
#define MODEL_NUMBER 71

#define MODEL_NAME   "Apple iPod Classic/6G"

/* define this if you use an ATA controller */
#define CONFIG_STORAGE STORAGE_ATA

#define STORAGE_NEEDS_BOUNCE_BUFFER

#define HAVE_ATA_DMA
#define ATA_MAX_UDMA 4
#define ATA_MAX_MWDMA 2

/* define this if the ATA controller and method of USB access support LBA48 */
#define HAVE_LBA48

/* define this if you have recording possibility */
#define HAVE_RECORDING
//#define HAVE_AGC
//#define HAVE_HISTOGRAM

/* Define bitmask of input sources - recordable bitmask can be defined
   explicitly if different */
#define INPUT_SRC_CAPS (SRC_CAP_MIC | SRC_CAP_LINEIN)

/* define the bitmask of hardware sample rates */
#define HW_SAMPR_CAPS   (SAMPR_CAP_44 | SAMPR_CAP_22 | SAMPR_CAP_11 \
                       | SAMPR_CAP_48 | SAMPR_CAP_24 | SAMPR_CAP_12 \
                       | SAMPR_CAP_32 | SAMPR_CAP_16 | SAMPR_CAP_8)

/* define the bitmask of recording sample rates */
#define REC_SAMPR_CAPS  (SAMPR_CAP_44 | SAMPR_CAP_22 | SAMPR_CAP_11 \
                       | SAMPR_CAP_48 | SAMPR_CAP_24 | SAMPR_CAP_12 \
                       | SAMPR_CAP_32 | SAMPR_CAP_16 | SAMPR_CAP_8)




/* define this if you can flip your LCD */
//#define HAVE_LCD_FLIP

/* define this if you have a colour LCD */
#define HAVE_LCD_COLOR

/* define this if you want album art for this target */
#define HAVE_ALBUMART

/* define this to enable bitmap scaling */
#define HAVE_BMP_SCALING

/* define this to enable JPEG decoding */
#define HAVE_JPEG

/* S5L8702 VPU-B hardware H.264 decoder. */
#ifndef SIMULATOR
#define HAVE_HW_H264
#endif

/* define this if you can invert the colours on your LCD */
//#define HAVE_LCD_INVERT

/* define this if you have access to the quickscreen */
#define HAVE_QUICKSCREEN

/* define this if you would like tagcache to build on this target */
#define HAVE_TAGCACHE

/* define this if the unit uses a scrollwheel for navigation */
#define HAVE_SCROLLWHEEL
#define HAVE_WHEEL_ACCELERATION
/* RockWheel's tuning, as on the Video and the photo: acceleration starts
   later, so a slow turn moves row by row */
#define WHEEL_ACCEL_START 360
#define WHEEL_ACCELERATION 3

/* Define this if you can detect headphones */
#define HAVE_HEADPHONE_DETECTION

/* LCD dimensions */
#define LCD_WIDTH  320
#define LCD_HEIGHT 240
/* sqrt(320^2 + 240^2) / 2.5 = 160.0 */
#define LCD_DPI 160
#define LCD_DEPTH  16   /* pseudo 262.144 colors */
#define LCD_PIXELFORMAT RGB565 /* rgb565 */

/* Define this if the LCD can shut down */
#define HAVE_LCD_SHUTDOWN

/* Define this if your LCD can be enabled/disabled */
#define HAVE_LCD_ENABLE

/* Define this if the target supports composite video output. */
#ifndef SIMULATOR
#define HAVE_COMPOSITE_VIDEO_OUT
#endif

/* Define this if your LCD can be put to sleep. HAVE_LCD_ENABLE
   should be defined as well. */
#ifndef BOOTLOADER
#define HAVE_LCD_SLEEP
#define HAVE_LCD_SLEEP_SETTING
#endif

#define CONFIG_KEYPAD IPOD_4G_PAD

/* Define this to have CPU boosted while scrolling in the UI */
#define HAVE_GUI_BOOST

#define AB_REPEAT_ENABLE
#define ACTION_WPSAB_SINGLE ACTION_WPS_BROWSE

/* define this if you have a disk storage, i.e. something
   that needs spinups and can cause skips when shaked */
#define HAVE_DISK_STORAGE

/* Define this to enable morse code input */
#define HAVE_MORSE_INPUT




/* define this if you have a real-time clock */
#define CONFIG_RTC RTC_NANO2G

/* Define if the device can wake from an RTC alarm */
//#define HAVE_RTC_ALARM

#define CONFIG_LCD LCD_IPOD6GNANO3G4G

/* Define the type of audio codec */
#define HAVE_CS42L55

#define HAVE_PCM_DMA_ADDRESS

/* Define this for LCD backlight available */
#define HAVE_BACKLIGHT
#define HAVE_BACKLIGHT_BRIGHTNESS

/* Define this if you have a software controlled poweroff */
#define HAVE_SW_POWEROFF

/* Buffer for plugins and codecs. */
#define PLUGIN_BUFFER_SIZE  0x200000 /* 2 MiB */
#define CODEC_SIZE          0x80000 /* 512 KiB */

/* 6g has a standard battery of 550mAh, except for the thick 6g (2007 160gb)
 * which has a standard battery of 850mAh.
 *
 * It's possible to buy 3rd party batteries up to 3000mAh.
 */
#define BATTERY_CAPACITY_DEFAULT 550 /* default battery capacity */
#define BATTERY_CAPACITY_MIN     300 /* min. capacity selectable */
#define BATTERY_CAPACITY_MAX     3000 /* max. capacity selectable */
#define BATTERY_CAPACITY_INC      10 /* capacity increment */


#define CONFIG_BATTERY_MEASURE VOLTAGE_MEASURE

/* Hardware controlled charging with monitoring */
#define CONFIG_CHARGING CHARGING_MONITOR

/* define current usage levels */
#define CURRENT_NORMAL     18  /* playback @48MHz clock, backlight off */
#define CURRENT_BACKLIGHT  23  /* maximum brightness */
#define CURRENT_RECORD      2  /* FIXME: placeholder value */

/* define this if the unit can be powered or charged via USB */
#define HAVE_USB_POWER

/* Define this if your LCD can set contrast */
//#define HAVE_LCD_CONTRAST

/* Define Apple remote tuner */
//#define CONFIG_TUNER IPOD_REMOTE_TUNER
//#define HAVE_RDS_CAP
//#define CONFIG_RDS RDS_CFG_PUSH

/* The exact type of CPU */
#define CONFIG_CPU S5L8702

/* I2C interface */
#define CONFIG_I2C I2C_S5L8702

#define HAVE_USB_CHARGING_ENABLE

/* The size of the flash ROM */
#define FLASH_SIZE 0x100000

/* Define this to the CPU frequency */
#define CPU_FREQ        216000000

/* define this if the hardware can be powered off while charging */
#define HAVE_POWEROFF_WHILE_CHARGING

/* Define this if you can read an absolute wheel position */
#define HAVE_WHEEL_POSITION

#define HAVE_ATA_SMART

/* define this if the device has larger sectors when accessed via USB */
#define MAX_VIRT_SECTOR_SIZE 4096

/* If we have no valid paritions, advertise this as our sector size */
#define DEFAULT_VIRT_SECTOR_SIZE 4096

/* This is the minimum access size for the device, even if it's larger than the logical sector size */
#define MAX_PHYS_SECTOR_SIZE 4096

/* define this if we want to support 512n and 4Kn drives */
#define MAX_VARIABLE_LOG_SECTOR 4096

#define HAVE_HARDWARE_CLICK

/* Define this if you have adjustable CPU frequency */
#define HAVE_ADJUSTABLE_CPU_FREQ

#define BOOTFILE_EXT "ipod"
#define BOOTFILE "rockbox." BOOTFILE_EXT

/* Define this for FM radio input available */
#define HAVE_FMRADIO_IN

/** Port-specific settings **/

#if 0
/* Main LCD contrast range and defaults */
#define MIN_CONTRAST_SETTING        1
#define MAX_CONTRAST_SETTING        30
#define DEFAULT_CONTRAST_SETTING    19 /* Match boot contrast */
#endif

/* Main LCD backlight brightness range and defaults */
#define MIN_BRIGHTNESS_SETTING      1
#define MAX_BRIGHTNESS_SETTING      0x3f
#define DEFAULT_BRIGHTNESS_SETTING  0x20

/* USB defines */
#define CONFIG_USBOTG USBOTG_DESIGNWARE
#define USB_DW_CLOCK 0
#define USB_DW_TURNAROUND 5
/* logf() over USB serial (http://www.rockbox.org/wiki/PortalPlayerUsb) */
//#define USB_ENABLE_SERIAL
#define HAVE_USBSTACK
#define HAVE_USB_HID_MOUSE
#define USB_VENDOR_ID 0x05AC
#define USB_PRODUCT_ID 0x1261
#define USB_DEVBSS_ATTR __attribute__((aligned(32)))
#define HAVE_BOOTLOADER_USB_MODE
#ifdef BOOTLOADER
#define USBPOWER_BTN_IGNORE (~0)
#endif

#define USB_READ_BUFFER_SIZE (1024*24)

/* Serial */
#ifdef BOOTLOADER
#if 0 /* Enable/disable LOGF_SERIAL for bootloader */
#define HAVE_SERIAL
#define ROCKBOX_HAS_LOGF
#define LOGF_SERIAL
#endif
#else /* !BOOTLOADER */
#define HAVE_SERIAL
/* Disable iAP when LOGF_SERIAL is enabled to avoid conflicts */
#ifndef LOGF_SERIAL
#define IPOD_ACCESSORY_PROTOCOL
#endif
/* Inline earphone remote, decoded by the jack "Mikey" controller */
#define HAVE_MIKEY_REMOTE
#endif

/* Define this if you can switch on/off the accessory power supply */
#define HAVE_ACCESSORY_SUPPLY

/* Define this, if you can switch on/off the lineout */
#define HAVE_LINEOUT_POWEROFF

/* Define this if a programmable hotkey is mapped */
#define HAVE_HOTKEY

/** RockWheel **/

#ifndef BOOTLOADER
/* lcd_update_rect() runs RockWheel's update filter and holds (lcd-16bit.c),
   as lcd-video.c does: the list's shadow over the menu pane, and the menus'
   slides drawn whole before they show */
#define HAVE_RW_LCD_HOOKS
/* Night Shift, Display's and Night Mode's: the pixels warmed on their way to
   the display (lcd_set_tint(), lcd-s5l8702.c); not the video's YUV blits */
#define HAVE_LCD_TINT
/* No Finder or iTunes sync: music is copied onto the disk as files. No
   iTunesDB, Play Counts or ArtworkDB is read, even one left on the disk
   (apps/itunesdb.c); Sound Check takes the files' ReplayGain tags. With
   USB_IPOD_IDENTITY and USB_APPLE_DISK_MODE not defined, USB answers as
   Rockbox does and writes no SysInfoExtended */
#define HAVE_RW_NO_ITUNES

/* RockWheel's library rooms, as on the Video (tagcache.c LIBRARY_ROWS_MAX,
   settings_list.c): up to 65000 songs; the 6G always has 64 MB */
#define HAVE_RW_LARGE_LIBRARY

/* the main menu's Now Playing and Shuffle Songs by their short names beside
   the pane, where a language has them (root_menu.c) */
#define HAVE_RW_PANE_SHORT_NAMES

/* RockWheel's USB screen ("Connected", "Eject before disconnecting.", then
   "OK to Disconnect"), its charging and Connect to Power screens, without
   Apple's USB identity: the host's eject read from mass storage
   (usb_storage_ejected()) */
#define HAVE_RW_USB_SCREENS

/* a FLAC's LYRICS or UNSYNCEDLYRICS comment shown as embedded lyrics, as an
   MP3's USLT frame is (lib/rbcodec/metadata/vorbis.c): files copied from a
   computer carry them there */
#define HAVE_RW_VORBIS_LYRICS

/* a playlist with songs outside the library, as those in /Playlist-Tracks
   with its database.ignore, shows them among the library's, in the file's
   order, with their tags, rather than the library's songs alone; its row
   counts them all (apps/library_playlists.c) */
#define HAVE_RW_PLAYLIST_FILE_VIEW
/* ...with covers of their own embedded pictures, made on the iPod as they're
   shown and kept for all playlists: the core's JPEG decoder for them alone */
#define HAVE_RW_PLAYLIST_FILE_COVERS

/* messages on a dark, rounded plaque in the themes that draw them in a
   framed box, Classic and Modern, as Neo and Dieter have (apps/gui/ui_theme.c) */
#define HAVE_RW_SPLASH_PLAQUE

/* Cover Flow keeps the music playing as it opens, by default: the Video
   pauses it for the CPU, which the S5L8702 has to spare for both
   (Settings > Playback > Pause in Cover Flow sets it) */
#define HAVE_RW_COVER_FLOW_PLAYS_ON

/* Cover Flow's turned covers with their top edge smoothed, a pixel of each
   column blended into the background (apps/plugins/pictureflow) */
#define HAVE_RW_PF_EDGE_AA

/* Cover Flow's covers read with a half-width copy as well, which a turned
   cover's columns take where the screen squeezes the cover's together: its
   details no longer flicker at the sides as the covers slow down. Half as
   much room again for each cover (apps/plugins/pictureflow) */
#define HAVE_RW_PF_SIDE_MIP

/* Cover Flow's covers with their left and right edges smoothed too, mixed
   into the cover behind or the background (apps/plugins/pictureflow) */
#define HAVE_RW_PF_SIDE_EDGE_AA

/* start with a logo on black, the way the stock firmware starts, instead of
   the Rockbox logo and version; where the Video has it, on the same screen */
#define STOCK_BOOT_LOGO
#define STOCK_BOOT_LOGO_Y 81

/* a USB write's blocks go to the disk from a thread of their own, from a
   ring of 16 buffers of the 24 KB writes take here, and the command is
   answered once they are in (usbstack/usb_storage.c); 384 KB of RAM */
#define USB_WRITE_BEHIND

/* Four thread slots more than the 17, as on the Video: those in use reach
   17 in normal use, with the 6G's iAP and Mikey threads among them, more
   once a car or dock over USB was used (usbstack/usb_iap.c) or with a voice
   file; a thread that can't be made costs playback, Cover Flow or USB */
#define TARGET_EXTRA_THREADS 4

/* a line in health.log at each boot with the time each part of it took,
   from the kernel's start to the main menu (apps/health_log.c) */
#define HAVE_RW_BOOT_TIMES

/* flash (an iFlash) keeps its power while the screen is lit, and is
   powered up as the screen lights, as drivers/ata.c does on the Video
   (storage_ata-6g.c): a read after a pause waited for a full power-up */
#define HAVE_RW_ATA_FLASH_KEEPS_POWER

/* USB START STOP UNIT (eject) fails when the drive's cache flush gets no
   answer (storage_ata-6g.c: a timeout, not a drive refusing the command),
   so the host isn't told the iPod is safe to unplug (usb_storage.c) */
#define HAVE_RW_USB_EJECT_CHECKS_FLUSH

/* at Updating Library, a song of the album the last picture summed was of,
   with a picture of the same size and quick key, takes its sums unread
   (apps/plugins/pictureflow): each song's picture was read whole */
#define HAVE_RW_COVER_QUICK_SUMS

/* where a picture's decode spends its time, in health.log's covers lines:
   the clock, the markers, the rows, the scaler and the other threads in the
   decoder's yields (apps/recorder/resize.c, jpeg_load.c) */
#define HAVE_RW_COVER_DECODE_TIMES

/* the JPEG decoder and the scaler yield once 4 ms have passed since their
   last yield, not after every MCU and every row: about 660 yields for a
   300x300 cover (apps/recorder/resize.c) */
#define HAVE_RW_IMAGE_YIELD_GAP
#endif /* !BOOTLOADER */
