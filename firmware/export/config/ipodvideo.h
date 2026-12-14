/*
 * This config file is for the Apple iPod Video
 */

#define IPOD_ARCH 1

#define MODEL_NAME   "Apple iPod Video"

/* For Rolo and boot loader */
#define MODEL_NUMBER 5

/* define this if you use an ATA controller */
#define CONFIG_STORAGE STORAGE_ATA

/* define this if the ATA controller and method of USB access support LBA48 */
#define HAVE_LBA48

/* define this if you have recording possibility */
#define HAVE_RECORDING

/* Define bitmask of input sources - recordable bitmask can be defined
   explicitly if different */
#define INPUT_SRC_CAPS (SRC_CAP_LINEIN | SRC_CAP_FMRADIO)

/* define the bitmask of hardware sample rates */
#define HW_SAMPR_CAPS   (SAMPR_CAP_48 | SAMPR_CAP_44 | SAMPR_CAP_32 | \
                         SAMPR_CAP_24 | SAMPR_CAP_22 | SAMPR_CAP_16 | \
                         SAMPR_CAP_12 | SAMPR_CAP_11 | SAMPR_CAP_8)

/* define the bitmask of recording sample rates */
#define REC_SAMPR_CAPS  HW_SAMPR_CAPS




/* define this if you have a colour LCD */
#define HAVE_LCD_COLOR

/* define this if you want album art for this target */
#define HAVE_ALBUMART

/* define this to enable bitmap scaling */
#define HAVE_BMP_SCALING

/* define this to enable JPEG decoding */
#define HAVE_JPEG

/* define this if you have access to the quickscreen */
#define HAVE_QUICKSCREEN

/* define this if you would like tagcache to build on this target */
#define HAVE_TAGCACHE

/* LCD dimensions */
#define LCD_WIDTH  320
#define LCD_HEIGHT 240
/* sqrt(320^2 + 240^2) / 2.5 = 160.0 */
#define LCD_DPI 160
#define LCD_DEPTH  16   /* 65536 colours */
#define LCD_PIXELFORMAT RGB565 /* rgb565 */

#ifndef BOOTLOADER
/* Night Shift, Display's and Night Mode's: the pixels warmed on their way to
   the display (lcd_set_tint()) */
#define HAVE_LCD_TINT
#endif

/* LCD stays visible without backlight - simulator hint */
#define HAVE_TRANSFLECTIVE_LCD

#define CONFIG_KEYPAD IPOD_4G_PAD

/* Define this to have CPU boosted while scrolling in the UI */
#define HAVE_GUI_BOOST

/* Define this to enable morse code input */
#define HAVE_MORSE_INPUT




/* define this if you have a real-time clock */
#define CONFIG_RTC RTC_PCF50605

/* No HAVE_RTC_ALARM, though the PMU can wake the iPod: an alarm's wake can't
   be told from the clock on every iPod, and Hold at that time starts Apple's
   firmware. rtc_init() disarms an alarm an earlier version left in the PMU */

/* Define this if you can switch on/off the accessory power supply */
#define HAVE_ACCESSORY_SUPPLY

/* Define this, if you can switch on/off the lineout */
#define HAVE_LINEOUT_POWEROFF

/* Define this if you have a software controlled poweroff */
#define HAVE_SW_POWEROFF

#ifndef BOOTLOADER
/* Idle, a held Play and the Sleep Timer put the iPod to sleep, dark with all
   kept in memory, as Apple's firmware does; it powers off after the hours
   Turn Off After Sleep sets, or sooner on a low battery (powermgmt.c) */
#define HAVE_IDLE_SLEEP
/* The sleep's current for Turn Off After Sleep's Auto, in microamps:
   measured asleep, the codec in standby at 24 MHz */
#define SLEEP_CURRENT_UA 11800
#ifndef SIMULATOR
/* The WM8758's PLL, DAC, mixers and outputs can be off while no PCM plays
   (wm8758.c, dac_standby.h) */
#define HAVE_DAC_STANDBY
#endif
#endif

/* The number of bytes reserved for loadable codecs */
#define CODEC_SIZE 0x80000

/* The number of bytes reserved for loadable plugins: Cover Flow keeps its
   covers in them while music plays, and 512K held 7, fewer than it shows */
#define PLUGIN_BUFFER_SIZE 0x200000

/* Define this if you have the WM8758 audio codec */
#define HAVE_WM8758

#define AB_REPEAT_ENABLE
#define ACTION_WPSAB_SINGLE ACTION_WPS_BROWSE

/* define this if you have a disk storage, i.e. something
   that needs spinups and can cause skips when shaked */
#define HAVE_DISK_STORAGE

/* Define this for LCD backlight available */
#define HAVE_BACKLIGHT
#define HAVE_BACKLIGHT_BRIGHTNESS

#ifndef BOOTLOADER
/* Support for LCD sleep/BCM shutdown */
#define HAVE_LCD_SLEEP
#define HAVE_LCD_SLEEP_SETTING
/* The same code may also be used when shutting down the iPod */
#define HAVE_LCD_SHUTDOWN
#endif

/* We can fade the backlight by using PWM */
#define CONFIG_BACKLIGHT_FADING BACKLIGHT_FADING_PWM

/* Main LCD backlight brightness range and defaults */
#define MIN_BRIGHTNESS_SETTING      1
#define MAX_BRIGHTNESS_SETTING      32
#define DEFAULT_BRIGHTNESS_SETTING  16


/* define this if the unit uses a scrollwheel for navigation */
#define HAVE_SCROLLWHEEL
/* define to activate advanced wheel acceleration code */
#define HAVE_WHEEL_ACCELERATION
/* define from which rotation speed [degree/sec] on the acceleration starts */
#define WHEEL_ACCEL_START 360
/* define type of acceleration (1 = ^2, 2 = ^3, 3 = ^4) */
#define WHEEL_ACCELERATION 3

/* Define this if you can detect headphones */
#define HAVE_HEADPHONE_DETECTION

/* Type of mobile power */
#define BATTERY_CAPACITY_DEFAULT  400  /* only for variable initialisation */
#define BATTERY_CAPACITY_DEFAULT_THIN  400 /* default battery capacity for the
                                              30GB model */
#define BATTERY_CAPACITY_DEFAULT_THICK 600 /* default battery capacity for the
                                              60/80GB model */
#define BATTERY_CAPACITY_MIN      300 /* min. capacity selectable */
#define BATTERY_CAPACITY_MAX     3000 /* max. capacity selectable --
                                         3rd party batteries go this high */
#define BATTERY_CAPACITY_INC       50 /* capacity increment */


#define CONFIG_BATTERY_MEASURE VOLTAGE_MEASURE

/* Hardware controlled charging with monitoring */
#define CONFIG_CHARGING CHARGING_MONITOR

/* define this if the unit can be powered or charged via USB */
#define HAVE_USB_POWER

/* define this if the unit can have USB charging disabled by user -
 * if USB/MAIN power is discernable and hardware doesn't compel charging */
#define HAVE_USB_CHARGING_ENABLE
#define TARGET_USB_CHARGING_DEFAULT USB_CHARGING_FORCE

/* define current usage levels */
#define CURRENT_NORMAL     24  /* 30MHz clock, LCD off, accessory supply on */
#define CURRENT_BACKLIGHT  20  /* FIXME: this needs adjusting */
#if defined(HAVE_RECORDING)
#define CURRENT_RECORD     35  /* FIXME: this needs adjusting */
#endif
/* The most the iPod draws from its battery, lit, playing at 80 MHz with the
   hard disk seeking: the disk 350 (Toshiba's sheets of the 5G's drives, 1.1
   to 1.15 W at 3.3 V), the rest about 90 (the dark idle's 22 mA and 80 MHz's
   10, measured; playback and the light). The level shown on battery falls no
   faster than this would take a percent (powermgmt.c). */
#define CURRENT_MAX_DRAW  450

/* Define Apple remote tuner */
#define CONFIG_TUNER IPOD_REMOTE_TUNER
#define HAVE_RDS_CAP
#define CONFIG_RDS RDS_CFG_PUSH

/* Define this if you have a PortalPlayer PP5022 */
#define CONFIG_CPU PP5022

/* Define this if you want to use the PP5020 i2c interface */
#define CONFIG_I2C I2C_PP5020

/* We're able to shut off power to the HDD */
#define HAVE_ATA_POWER_OFF

/* Turn on SMART support */
#define HAVE_ATA_SMART

/* define this if the hardware can be powered off while charging */
//#define HAVE_POWEROFF_WHILE_CHARGING

/* The start address index for ROM builds */
#define ROM_START 0x00000000

/* The size of the flash ROM */
#define FLASH_SIZE 0x100000

/* Define this to the CPU frequency */
#define CPU_FREQ      11289600

#define CONFIG_LCD LCD_IPODVIDEO

/* USB On-the-go */
#define CONFIG_USBOTG USBOTG_ARC

/* enable these for the experimental usb stack */
#define HAVE_USBSTACK
#define USB_VENDOR_ID 0x05ac
#define USB_PRODUCT_ID 0x1209
#define HAVE_USB_HID_MOUSE

/* Rockbox's own USB mode answers as Apple's firmware does, with its names and
   the description in iPod_Control/Device/SysInfoExtended, so that Finder sees
   an iPod and syncs it */
#define USB_IPOD_IDENTITY

/* RockWheel's USB, charging and Connect to Power screens, and the eject
   they show (apps/gui/usb_screen.c, classic_power.c) */
#define HAVE_RW_USB_SCREENS

/* without that file, hand a computer over to Apple's disk mode instead */
#define USB_APPLE_DISK_MODE

/* the part of a USB write taken at a time, instead of the 24 KB ATA targets
   get by default: a copy onto the iPod ran at 8.6 MB/s with 32 KB, 8.5 with
   16 KB and 7.9 with 64 KB */
#define USB_WRITE_BUFFER_SIZE (1024*32)
/* write the blocks of one command while the next comes in */
#define USB_WRITE_BEHIND

/* start with a logo on black, the way the stock firmware starts, instead of
   the Rockbox logo and version; its top where the stock boot screen has one */
#define STOCK_BOOT_LOGO
#define STOCK_BOOT_LOGO_Y 81

/* Define this if you have adjustable CPU frequency */
#define HAVE_ADJUSTABLE_CPU_FREQ

/* Define this if you can read an absolute wheel position */
#define HAVE_WHEEL_POSITION

#define HAVE_HARDWARE_CLICK

#ifndef BOOTLOADER
/* Four thread slots more than the 17: those in use reach 17 in normal use,
   the serial iAP thread made at boot among them, 18 once a car or dock over
   USB was used (its iAP worker, usbstack/usb_iap.c) and 19 with a voice file
   as well; a thread that can't be made costs MP3 playback, Cover Flow or USB's
   write-behind */
#define TARGET_EXTRA_THREADS 4
#endif

/* RockWheel's library rooms: up to 65000 songs in the lists and playlists,
   their memory shared out at boot (tagcache.c LIBRARY_ROWS_MAX), and Max
   Playlist Size up to as many (settings_list.c) */
#define HAVE_RW_LARGE_LIBRARY

/* the main menu's Now Playing and Shuffle Songs by their short names beside
   the pane, where a language has them (root_menu.c) */
#define HAVE_RW_PANE_SHORT_NAMES

/* while the UI animates (Cover Flow), the codec decodes what it must
   without the EQ and dither (pcmbuf_decode_light(), dsp_set_light()):
   the CPU has no time for them then */
#define HAVE_RW_DECODE_LIGHT_FOR_UI

/* define this if the device has larger sectors when accessed via USB */
#define MAX_VIRT_SECTOR_SIZE 2048

/* If we have no valid paritions, advertise this as our sector size */
#define DEFAULT_VIRT_SECTOR_SIZE 2048

/* define this if the hard drive uses large physical sectors (ATA-7 feature) */
/* and doesn't handle them in the drive firmware */
#define MAX_PHYS_SECTOR_SIZE 1024

/* define this if we want to support 512n and 4Kn drives */
//#define MAX_VARIABLE_LOG_SECTOR 4096

#define BOOTFILE_EXT "ipod"
#define BOOTFILE "rockbox." BOOTFILE_EXT

#define ICODE_ATTR_TREMOR_NOT_MDCT

#define IPOD_ACCESSORY_PROTOCOL
#define HAVE_SERIAL
#if !defined(SIMULATOR) && !defined(BOOTLOADER)
/* The dock's accessory detect, read through the PCF's I2C, is polled from
   the iAP thread to end a session when the accessory goes (iap-core.c) */
#define HAVE_IAP_ACCESSORY_POLL
#endif

/* DMA is used only for reading on PP502x because although reads are ~8x faster
 * writes appear to be ~25% slower.
 */
#ifndef BOOTLOADER
#define HAVE_ATA_DMA
#endif

/* Define this if a programmable hotkey is mapped */
#define HAVE_HOTKEY
