/***************************************************************************
 *             __________               __   ___.
 *   Open      \______   \ ____   ____ |  | _\_ |__   _______  ___
 *   Source     |       _//  _ \_/ ___\|  |/ /| __ \ /  _ \  \/  /
 *   Jukebox    |    |   (  <_> )  \___|    < | \_\ (  <_> > <  <
 *   Firmware   |____|_  /\____/ \___  >__|_ \|___  /\____/__/\_ \
 *                     \/            \/     \/    \/            \/
 *
 * Copyright (C) 2002 by Heikki Hannikainen, Uwe Freese
 * Revisions copyright (C) 2005 by Gerald Van Baren
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * This software is distributed on an "AS IS" basis, WITHOUT WARRANTY OF ANY
 * KIND, either express or implied.
 *
 ****************************************************************************/
#include <stdio.h>
#include <ctype.h>
#include "config.h"
#include "system.h"
#include "kernel.h"
#include "thread.h"
#include "debug.h"
#include "adc.h"
#include "string.h"
#include "storage.h"
#include "power.h"
#include "audio.h"
#include "usb.h"
#include "powermgmt.h"
#include "backlight.h"
#include "lcd.h"
#include "rtc.h"
#include "hang.h"
#if CONFIG_TUNER
#include "fmradio.h"
#endif
#include "sound.h"
#include "font.h"
#include "logf.h"
#include "dac_standby.h"
#ifdef HAVE_IDLE_SLEEP
#include "pcm.h"
#include "pcm-internal.h"
#include "button.h"
#endif
#ifdef HAVE_REMOTE_LCD
#include "lcd-remote.h"
#endif
#if (CONFIG_PLATFORM & PLATFORM_HOSTED)
#include <time.h>
#endif

#if (defined(IAUDIO_X5) || defined(IAUDIO_M5) || defined(COWON_D2)) \
    && !defined (SIMULATOR)
#include "pcf50606.h"
#endif

#if (BATTERY_CAPACITY_DEFAULT > 0)
extern unsigned short power_history[POWER_HISTORY_LEN];
extern unsigned short battery_level_disksafe;
extern unsigned short battery_level_shutoff;
extern unsigned short percent_to_volt_discharge[11];
#endif
#if CONFIG_CHARGING
extern unsigned short percent_to_volt_charge[11];
#endif

#ifndef BOOTLOADER
#include "misc.h"
#include "splash.h"

struct battery_tables_t device_battery_tables =
{
#if (BATTERY_CAPACITY_DEFAULT > 0)
    .history = power_history,
    .disksafe = &battery_level_disksafe,
    .shutoff = &battery_level_shutoff,
    .discharge = percent_to_volt_discharge,
#if CONFIG_CHARGING
    .charge = percent_to_volt_charge,
#endif
    .elems = ARRAYLEN(percent_to_volt_discharge),
#endif
    .isdefault = true,
};
#endif

static int last_sent_battery_level = 100;
static void set_sleep_timer(int seconds);

static bool sleeptimer_active = false;
static long sleeptimer_endtick;
/* Whether an active sleep timer should be restarted when a key is pressed */
static bool sleeptimer_key_restarts = false;
/* The number of seconds the sleep timer was last set to */
static unsigned int sleeptimer_duration = 0;

#if CONFIG_CHARGING
/* State of the charger input as seen by the power thread */
enum charger_input_state_type charger_input_state;
/* Power inputs as seen by the power thread */
unsigned int power_thread_inputs;
#if CONFIG_CHARGING >= CHARGING_MONITOR
/* Charging state (mode) as seen by the power thread */
enum charge_state_type charge_state = DISCHARGING;
#endif
#endif /* CONFIG_CHARGING */

static int shutdown_timeout = 0;

void handle_auto_poweroff(void);
static int poweroff_timeout = 0;
static long last_event_tick = 0;

#ifdef HAVE_IDLE_SLEEP
/* The sleep, after poweroff_timeout's minutes without a use, a held Play or
   the Sleep Timer: dark, with all in memory, as on Apple's firmware, at a
   lower power; any use wakes it on the screen it was. The power-off comes
   after Turn Off After Sleep's hours of it, or after 10 minutes of it on a
   low battery (idle_sleep_step()). */

/* Turn Off After Sleep at Auto: the sleep on battery may take this many
   percent of the battery's capacity (Battery Capacity), at the sleep's
   current, the target's SLEEP_CURRENT_UA; but no less than 2 hours, nor
   more than 12. Thus on an iPod Video (11.8 mA) 2.5 hours on a stock 600 mAh
   battery, 2 on a 400 mAh one, 12 on 3000 mAh; on an iPod photo (19.3 mA,
   provisional) 2 hours on 700 mAh, 3.1 on 1200 mAh. */
#ifndef SLEEP_CURRENT_UA
#error "HAVE_IDLE_SLEEP needs the target's SLEEP_CURRENT_UA"
#endif
#define SLEEP_AUTO_PERCENT     5
#define SLEEP_AUTO_MIN_HOURS   2
#define SLEEP_AUTO_MAX_HOURS   12
#define SLEEP_HOUR_TICKS       (60 * 60 * HZ)
/* a battery below this many percent... */
#define SLEEP_LOW_PERCENT    20
/* ...powers off after this much sleep, the 10 minutes it powered off after
   before the sleep came */
#define SLEEP_LOW_TICKS      (10 * 60 * HZ)
/* a power-off that was refused (the database busy), tried again after */
#define SLEEP_RETRY_TICKS    (60 * HZ)
/* a held Play's own press and touch don't wake the sleep it asked for: none
   counts until all has been let go this long, nor for the longest hold */
#define SLEEP_HELD_QUIET_TICKS (HZ / 2)
#define SLEEP_HELD_MAX_TICKS   (10 * HZ)

/* 24 MHz without the PLL while asleep, instead of 30 with it: 2.8 mA less,
   measured on an iPod Video. A DMA transfer meanwhile runs boosted
   (ata-pp5020.c); PIO may run at 24 MHz, as in the bootloader. */
#ifndef SLEEP_LOWER_CLOCK_DEFAULT
#define SLEEP_LOWER_CLOCK_DEFAULT true
#endif

static bool sleeping;
static long sleep_since;      /* the time on a power input doesn't count */
static long sleep_event_tick; /* last_event_tick as it went to sleep */
static long sleep_retry_tick;
static bool sleep_clock_low;
static bool sleep_lower_clock = SLEEP_LOWER_CLOCK_DEFAULT;
static bool sleep_auto = true; /* by idle, and the power-off after */
/* Turn Off After Sleep: hours, 0 for Auto, -1 for Never */
static int sleep_poweroff_hours;
/* from the button tick: a held Play asks for the sleep, and held on, for the
   power-off from it */
static volatile bool sleep_requested;
static volatile bool sleep_off_requested;
static volatile bool sleep_held;
static volatile long sleep_held_since, sleep_held_last;
#endif

#if BATTERY_CAPACITY_INC > 0
static int battery_capacity = BATTERY_CAPACITY_DEFAULT;
#else
# define battery_capacity BATTERY_CAPACITY_DEFAULT
#endif

/* Power history: power_history[0] is the newest sample */
unsigned short power_history[POWER_HISTORY_LEN] = {0};

#if (CONFIG_CPU == JZ4732) || (CONFIG_CPU == JZ4760B) || \
    (CONFIG_CPU == X1000) || (CONFIG_CPU == X1600) || \
    (CONFIG_PLATFORM & PLATFORM_HOSTED)
static long power_stack[DEFAULT_STACK_SIZE/sizeof(long)];
#else
static long power_stack[DEFAULT_STACK_SIZE/2/sizeof(long)];
#endif
static const char power_thread_name[] = "power";

/* Time estimation requires 64 bit math so don't use it in the bootloader.
 * Also we need to be able to measure current, and not have a better time
 * estimate source available. */
#if (!defined(BOOTLOADER) && !(CONFIG_BATTERY_MEASURE & TIME_MEASURE) && \
     (defined(CURRENT_NORMAL) || (CONFIG_BATTERY_MEASURE & CURRENT_MEASURE)))
#define HAVE_TIME_ESTIMATION
#endif

#if !(CONFIG_BATTERY_MEASURE & PERCENTAGE_MEASURE)
int _battery_level(void) { return -1; }
#endif
static int percent_now; /* Cached to avoid polling too often */
#ifdef HAVE_BATTERY_LEVEL_HOLD
/* the level shown is percent_now (level_hold()); this one, voltage_now's,
   the low-battery filter's at times, is what the low-battery sampling and
   the sleep's power-off read, as before (query_force_shutdown() and
   battery_level_safe() read voltage_now itself) */
static int percent_fast;
#else
#define percent_fast percent_now
#endif

#if !(CONFIG_BATTERY_MEASURE & TIME_MEASURE)
int _battery_time(void) { return -1; }
#else
static int time_now; /* Cached to avoid polling too often */
#endif

#ifdef HAVE_TIME_ESTIMATION
static int time_now;     /* reported time in minutes */
static int64_t time_cnt; /* reported time in seconds */
static int64_t time_err; /* error... it's complicated */
#endif

#if !(CONFIG_BATTERY_MEASURE & VOLTAGE_MEASURE)
int _battery_voltage(void) { return -1; }
#else
/* Data for the digital exponential filter */
static int voltage_avg, voltage_now;
static int voltage_read = -1; /* the last reading taken in, for health.log */
#endif

#if !(CONFIG_BATTERY_MEASURE & CURRENT_MEASURE)
int _battery_current(void) { return -1; }
#else
static int current_avg, current_now;
#endif

/* The battery level can be obtained in two ways. If the target reports
 * voltage, the battery level can be estminated using percent_to_volt_*
 * curves. If the target can report the percentage directly, then that
 * will be used instead of voltage-based estimation. */
int battery_level(void)
{
#ifdef HAVE_BATTERY_SWITCH
    if ((power_input_status() & POWER_INPUT_BATTERY) == 0)
        return -1;
#endif

    return percent_now;
}

/* The time remaining to full charge/discharge can be provided by the
 * target if it has an accurate way of doing this. Otherwise, if the
 * target defines a valid battery capacity and can report the charging
 * and discharging current, the time remaining will be estimated based
 * on the battery level and the actual current usage. */
int battery_time(void)
{
#if (CONFIG_BATTERY_MEASURE & TIME_MEASURE) || defined(HAVE_TIME_ESTIMATION)
    return time_now;
#else
    return -1;
#endif
}

/* Battery voltage should always be reported if available, but it is
 * optional if the the target reports battery percentage directly. */
int battery_voltage(void)
{
#if CONFIG_BATTERY_MEASURE & VOLTAGE_MEASURE
    return voltage_now;
#else
    return -1;
#endif
}

int battery_voltage_read(void)
{
#if CONFIG_BATTERY_MEASURE & VOLTAGE_MEASURE
    return voltage_read;
#else
    return -1;
#endif
}

/* Battery current can be estimated if the target defines CURRENT_NORMAL
 * as the number of milliamps usually consumed by the device in a normal
 * state. The target can also define other CURRENT_* values to estimate
 * the power consumed by the backlight, remote display, SPDIF, etc. */
int battery_current(void)
{
#if CONFIG_BATTERY_MEASURE & CURRENT_MEASURE
    return current_now;
#elif defined(CURRENT_NORMAL)
    int current = CURRENT_NORMAL;

#ifndef BOOTLOADER
#if defined(HAVE_BACKLIGHT) && defined(CURRENT_BACKLIGHT)
    if (backlight_get_current_timeout() == 0) /* LED always on */
        current += CURRENT_BACKLIGHT;
#endif

#if defined(HAVE_RECORDING) && defined(CURRENT_RECORD)
    if (audio_status() & AUDIO_STATUS_RECORD)
        current += CURRENT_RECORD;
#endif

#if defined(HAVE_SPDIF_POWER) && defined(CURRENT_SPDIF_OUT)
    if (spdif_powered())
        current += CURRENT_SPDIF_OUT;
#endif

#if defined(HAVE_REMOTE_LCD) && defined(CURRENT_REMOTE)
    if (remote_detect())
        current += CURRENT_REMOTE;
#endif

#if defined(HAVE_ATA_POWER_OFF) && defined(CURRENT_ATA)
    if (ide_powered())
        current += CURRENT_ATA;
#endif

#if CONFIG_CHARGING >= CHARGING_MONITOR
    /* While charging we must report the charging current. */
    if (charging_state()) {
        current = CURRENT_MAX_CHG - current;
        current = MAX(current, 1); /* at least 1 mA: a divisor */
    }
#endif

#endif /* BOOTLOADER */

    return current;
#else
    return -1;
#endif
}

/* Initialize the battery voltage/current filters. This is called
 * once by the power thread before entering the main polling loop. */
static void average_init(void)
{
#if CONFIG_BATTERY_MEASURE & VOLTAGE_MEASURE
    voltage_read = _battery_voltage();
    voltage_now = voltage_read + 15;

    /* The battery voltage is usually a little lower directly after
       turning on, because the disk was used heavily. Raise it by 5% */
#ifdef HAVE_DISK_STORAGE
#if CONFIG_CHARGING
    if(!charger_inserted())
#endif
    {
        voltage_now += (percent_to_volt_discharge[6] -
                        percent_to_volt_discharge[5]) / 2;
    }
#endif /* HAVE_DISK_STORAGE */

    voltage_avg = voltage_now * BATT_AVE_SAMPLES;
#endif /* CONFIG_BATTERY_MEASURE & VOLTAGE_MEASURE */

#if CONFIG_BATTERY_MEASURE & CURRENT_MEASURE
    current_now = _battery_current();
    current_avg = current_now * BATT_CURRENT_AVE_SAMPLES;
#endif
}

#ifdef HAVE_BATTERY_LEVEL_HOLD
/* the samples the filter has taken since the boot, or since an unplug
   before the charge had finished (level_hold()), up to LEVEL_SETTLE: two of
   its time constants, and a minute at least, by when the boot has restored
   the level kept (the simulator's filter takes one sample). It times the
   boot's settling, the check of the level restored and the follow down
   after such an unplug */
static unsigned int level_samples;
#define LEVEL_SETTLE (2 * BATT_AVE_SAMPLES > 120 ? 2 * BATT_AVE_SAMPLES : 120)
#endif

/* Sample the battery voltage/current and update the filters.
 * Updated once every POWER_THREAD_STEP_TICKS. */
static void average_step(bool low_battery)
{
#ifdef HAVE_BATTERY_LEVEL_HOLD
    if (level_samples < LEVEL_SETTLE)
        level_samples++;
#endif
#if CONFIG_BATTERY_MEASURE & VOLTAGE_MEASURE
    int millivolts = _battery_voltage();
    voltage_read = millivolts;
    if(low_battery) {
        voltage_now = (millivolts + voltage_now + 1) / 2;
        voltage_avg += voltage_now - voltage_avg / BATT_AVE_SAMPLES;
    } else {
        voltage_avg += millivolts - voltage_avg / BATT_AVE_SAMPLES;
        voltage_now = voltage_avg / BATT_AVE_SAMPLES;
    }
#else
    (void)low_battery;
#endif

#if CONFIG_BATTERY_MEASURE & CURRENT_MEASURE
    current_avg += _battery_current() - current_avg / BATT_CURRENT_AVE_SAMPLES;
    current_now = current_avg / BATT_CURRENT_AVE_SAMPLES;
#endif
}

/* Send system battery level update events on reaching certain significant
 * levels. This is called by battery_status_update() and does not have to
 * be called separately. */
static void send_battery_level_event(int percent)
{
    static const int levels[] = { 5, 15, 30, 50, 0 };
    const int *level = levels;

    while (*level)
    {
        if (percent <= *level && last_sent_battery_level > *level) {
            last_sent_battery_level = *level;
            queue_broadcast(SYS_BATTERY_UPDATE, last_sent_battery_level);
            break;
        }

        level++;
    }
}

#if CONFIG_BATTERY_MEASURE & VOLTAGE_MEASURE
/* Look into the percent_to_volt_* table and estimate the battery level. */
static int voltage_to_percent(int voltage, const short* table)
{
    if (voltage <= table[0]) {
        return 0;
    }
    else if (voltage >= table[10]) {
        return 100;
    }
    else {
        /* search nearest value */
        int i = 0;

        while (i < 10 && table[i+1] < voltage)
            i++;

        /* interpolate linear between the smaller and greater value */
        /* Tens digit, 10% per entry,  ones digit: interpolated */
        return i*10 + (voltage - table[i])*10 / (table[i+1] - table[i]);
    }
}

/* Convert voltage to a battery level percentage using the appropriate
 * percent_to_volt_* lookup table. */
static int voltage_to_battery_level(int millivolts)
{
    int level;

    if (millivolts < 0)
        return -1;

#if CONFIG_CHARGING >= CHARGING_MONITOR
    if (charging_state()) {
        /* battery level is defined to be < 100% until charging is finished */
        level = voltage_to_percent(millivolts, percent_to_volt_charge);
        if (level > 99)
            level = 99;
    }
    else
#endif /* CONFIG_CHARGING >= CHARGING_MONITOR */
    {
        /* DISCHARGING or error state */
        level = voltage_to_percent(millivolts, percent_to_volt_discharge);
    }

    return level;
}
#endif /* CONFIG_BATTERY_MEASURE & VOLTAGE_MEASURE */

#ifdef HAVE_BATTERY_LEVEL_HOLD
/* The level shown (battery_level()) is the slow filter's, never the
 * low-battery one's. On battery it never rises, and falls a percent each
 * time the measurement has stayed below it for level_step_ticks(): the time
 * the iPod's largest draw takes a percent of the battery, of no less than
 * LEVEL_STEP_MIN_MAH above LEVEL_STEP_MIN_ABOVE %. A load's dips shorter than
 * that are hidden so; a real fall catches up (LEVEL_CATCH_GAP). Below
 * LEVEL_HONEST % as measured it follows at once, honest before the
 * power-off.
 * On a power input it is the measurement, rising too. Unplugged after a
 * finished charge it holds full (LEVEL_FULL_TICKS), which defers the
 * relaxation after the charge to the hold's end; unplugged before, it
 * follows the measurement down, which the charge current no longer raises,
 * though not under the level shown as the input came, until the filter has
 * settled (LEVEL_SETTLE samples), then as above.
 * At boot it is at once the level a clean shutdown kept
 * (battery_level_restore()), checked against the measurement once the
 * filter, begun from one reading the boot's offset raised, has settled;
 * without one the measurement's until then, so that a reading the boot's
 * load pressed down isn't held for good. */
#define LEVEL_HONEST  10 /* % */
/* the settled measurement this many % above the level kept at boot: the
   battery was charged elsewhere (Apple's firmware); below it, used there.
   The measurement's then */
#define LEVEL_KEPT_OFF 20
/* Full after a charge: unplugged once the charge had finished (the
   measurement 100 % on the power input, as it is only when not charging), it
   shows 100 % and then falls by the use battery_current() estimates (the
   time left's figure; asleep, SLEEP_CURRENT_UA's), not by the voltage, whose
   relaxation and the table's top would take 5 % off in minutes; never under
   the measurement. For LEVEL_FULL_TICKS, or until the measurement stays more
   than LEVEL_FULL_DRAIN % below the estimate for level_step_ticks(), a real
   fast use, or is under LEVEL_HONEST %; then on as above. */
#define LEVEL_FULL_TICKS (60 * 60 * HZ)
#define LEVEL_FULL_DRAIN 10 /* % */

int battery_level_kept = -1;
static int level_kept = -1;   /* battery_level_restore()'s, for level_hold() */
static bool level_held;       /* the hold begun: restored, settled or powered */
static bool level_below;      /* the measurement below the level shown (or
                                 the full hold's bound)... */
static long level_below_tick; /* ...since */
static int level_check = -1;  /* the level restored, to check once settled */
static bool level_powered;    /* on a power input at the last step */
static bool level_charged;    /* the charge finished then */
static int level_at_plug;     /* shown as the input came; 0 before the hold
                                 began, at boot */
static int level_gap_first = -1; /* the gap as it passed LEVEL_CATCH_GAP */
static bool level_catch;      /* a real fall caught up with... */
static int level_catch_low;   /* ...its lowest measurement, */
static long level_catch_low_tick; /* ...when */
static bool level_follow;     /* down with the measurement after an unplug */
static bool level_full;       /* the full hold after a finished charge */
static long level_full_since; /* the unplug */
static long level_full_last;  /* the last step of it */
static long level_full_used;  /* mA x ticks used since the unplug */

/* The rate limit's capacity, this many mAh at least while the measurement
   is LEVEL_STEP_MIN_ABOVE % or more: most never set Battery Capacity, whose
   defaults (400 or 600, the photo's 700) understate the 2000 to 3000 mAh
   batteries fitted now, which would shrink the interval; a stock battery in
   ordinary playback falls slower than 1 % per LEVEL_STEP_MIN_MAH x 36 /
   CURRENT_MAX_DRAW s anyway (120 s on the Video, 108 on the photo). Under it
   the table's lower part, 60 mV for 10 to 30 % on the Video, has the
   measured percent fall fast at a cell's knee: the set capacity's interval
   then, under which a big battery still falls slowly. Only the interval: the
   full hold's estimate and the rest read Battery Capacity as it is. */
#define LEVEL_STEP_MIN_MAH   1500
#define LEVEL_STEP_MIN_ABOVE 30 /* % */
/* A real fall that outruns the interval, as a stock battery's under a heavy
   use or at the knee: the measurement more than LEVEL_CATCH_GAP % below the
   level shown (LEVEL_CATCH_GAP_KNEE % under LEVEL_STEP_MIN_ABOVE %, where the
   honest line is near) and the gap still growing, a fall rather than a dip
   held still. The level then falls a percent each interval / (2 x gap), no
   faster than the set capacity at CURRENT_MAX_DRAW, or under
   LEVEL_STEP_MIN_ABOVE % LEVEL_CATCH_KNEE times that, as the measured
   percent there falls faster than the charge does; until the gap is back to
   its size as it passed the threshold, or closed: two intervals without a
   new low of the measurement stop it, but a gap still wider starts it again
   (level_catching()). Where those drops can keep pace with the fall the gap
   shrinks to a percent or two; the replay's fastest knee fall still meets
   the LEVEL_HONEST line 3 % behind, where it was 13 %. A dip that widens the
   gap past the threshold costs a percent or two. (interval x 5 / gap would
   settle where the drops keep pace with the fall, about 10 % behind it.) */
#define LEVEL_CATCH_GAP      5 /* % */
#define LEVEL_CATCH_GAP_KNEE 2 /* %, under LEVEL_STEP_MIN_ABOVE % */
#define LEVEL_CATCH_KNEE     4

/* a percent of Battery Capacity at CURRENT_MAX_DRAW, in ticks */
static long level_fastest_ticks(void)
{
    return (long)battery_capacity * 36 * HZ / CURRENT_MAX_DRAW;
}

/* the interval at the measured level: a percent of Battery Capacity, of
   LEVEL_STEP_MIN_MAH at least above LEVEL_STEP_MIN_ABOVE %, at
   CURRENT_MAX_DRAW, in ticks; a change of the capacity counts at the next
   step */
static long level_step_ticks(int measured)
{
    if (measured < LEVEL_STEP_MIN_ABOVE)
        return level_fastest_ticks();
    return (long)MAX(battery_capacity, LEVEL_STEP_MIN_MAH) * 36 * HZ
           / CURRENT_MAX_DRAW;
}

/* the interval while catching up a real fall, gap % behind */
static long level_catch_ticks(int measured, int gap)
{
    long fastest = level_fastest_ticks();
    if (measured < LEVEL_STEP_MIN_ABOVE)
        fastest /= LEVEL_CATCH_KNEE;
    return MAX(fastest, level_step_ticks(measured) / (2 * gap));
}

/* whether the level shown, gap % above the measurement, catches up */
static bool level_catching(int measured, int gap)
{
    if (gap <= (measured < LEVEL_STEP_MIN_ABOVE ? LEVEL_CATCH_GAP_KNEE
                                                : LEVEL_CATCH_GAP))
        level_gap_first = -1;
    else if (level_gap_first < 0)
        level_gap_first = gap;
    else if (gap > level_gap_first && !level_catch)
    {
        /* wider than it came: a fall, not a dip held still */
        level_catch = true;
        level_catch_low = measured;
        level_catch_low_tick = current_tick;
    }
    if (level_catch)
    {
        if (measured < level_catch_low)
        {
            level_catch_low = measured;
            level_catch_low_tick = current_tick;
        }
        else if (gap <= 0 || current_tick - level_catch_low_tick
                             > 2 * level_step_ticks(measured))
            level_catch = false;
    }
    return level_catch;
}

/* the slow filter's level */
static int level_measured(void)
{
    return voltage_to_battery_level(voltage_avg / BATT_AVE_SAMPLES);
}

/* the full hold's level, its estimate; false once it ends */
static bool level_full_step(int measured, int *estimate)
{
    const long now = current_tick;
#ifdef HAVE_IDLE_SLEEP
    const long current = sleeping ? (SLEEP_CURRENT_UA + 500) / 1000
                                  : MAX(battery_current(), 0); /* mA */
#else
    const long current = MAX(battery_current(), 0); /* mA */
#endif
    level_full_used += current * (now - level_full_last);
    level_full_last = now;
    *estimate = 100 - level_full_used / ((long)battery_capacity * 36 * HZ);
    if (now - level_full_since >= LEVEL_FULL_TICKS || measured < LEVEL_HONEST)
        return false;
    if (measured >= *estimate - LEVEL_FULL_DRAIN)
        level_below = false;
    else if (!level_below)
    {
        level_below = true;
        level_below_tick = now;
    }
    else if (now - level_below_tick >= level_step_ticks(measured))
        return false;
    return true;
}

/* the level to show, from the measured one and the one shown */
static int level_hold(int measured)
{
    if (power_input_present())
    {
        if (!level_powered)
            level_at_plug = level_held ? percent_now : 0;
        level_held = level_powered = true;
        level_below = level_follow = level_full = false;
        level_catch = false;
        level_gap_first = -1;
        level_kept = level_check = -1;
        /* finished: 100 % only when it no longer charges, the charge table
           stopping at 99; still through a top-off after it, but a fall on
           the input takes it back */
        level_charged = measured >= 100
                        || (level_charged && charging_state()
                            && measured >= 98);
        return measured;
    }
    if (level_powered)
    {
        level_powered = false;
        level_below = false;
        if (level_charged)
        {
            /* from the level shown: after a top-off's 99 % it holds 99,
               never rising on battery */
            level_full = true;
            level_full_since = level_full_last = current_tick;
            level_full_used = 0;
        }
        else
        {
            level_follow = true;
            level_samples = 0;
        }
    }
    if (level_full)
    {
        int estimate;
        if (level_full_step(measured, &estimate))
            /* never up, a larger capacity set meanwhile too */
            return MIN(percent_now, MAX(estimate, measured));
        /* on from there, as after any unplug */
        level_full = false;
        level_below = false;
    }
    if (level_follow)
    {
        /* never under the level the input found, but under LEVEL_HONEST: a
           charge can't leave less, and a load's sag meanwhile isn't kept */
        if (level_samples < LEVEL_SETTLE)
            return MIN(percent_now, measured < LEVEL_HONEST ? measured
                                    : MAX(measured, level_at_plug));
        level_follow = false;
    }
    if (!level_held)
    {
        /* the level kept, once the filter has begun: at once, checked when
           it has settled */
        if (level_kept >= 0 && voltage_avg > 0)
        {
            level_check = level_kept;
            level_kept = -1;
            level_held = true;
            level_below = false;
            return level_check;
        }
        level_held = level_samples >= LEVEL_SETTLE;
        return measured;
    }
    if (level_check >= 0 && level_samples >= LEVEL_SETTLE)
    {
        const int kept = level_check;
        level_check = -1;
        if (measured > kept + LEVEL_KEPT_OFF
            || measured < kept - LEVEL_KEPT_OFF)
        {
            level_below = false;
            return measured;
        }
    }

    int shown = percent_now;
    const bool catching = level_catching(measured, shown - measured);
    if (measured >= shown)
        level_below = false;
    else if (measured < LEVEL_HONEST)
    {
        level_below = false;
        shown = measured;
    }
    else if (!level_below)
    {
        level_below = true;
        level_below_tick = current_tick;
    }
    else if (current_tick - level_below_tick
             >= (catching ? level_catch_ticks(measured, shown - measured)
                          : level_step_ticks(measured)))
    {
        shown--;
        level_below_tick = current_tick;
    }
    return shown;
}
#endif /* HAVE_BATTERY_LEVEL_HOLD */

/* Update battery percentage and time remaining information.
 *
 * This will be called by the power thread after polling new battery data.
 * It must also be called if the battery type or capacity changes.
 */
static void battery_status_update(void)
{
#if ((CONFIG_BATTERY_MEASURE & PERCENTAGE_MEASURE) && (CONFIG_BATTERY_MEASURE & VOLTAGE_MEASURE))
    int level = _battery_level();
    if (level == -1) {
        level = voltage_to_battery_level(voltage_now);
    }
#elif CONFIG_BATTERY_MEASURE & PERCENTAGE_MEASURE
    int level = _battery_level();
#elif CONFIG_BATTERY_MEASURE & VOLTAGE_MEASURE
    int level = voltage_to_battery_level(voltage_now);
#else
    /* This should be a compile time error? */
    int level = -1;
#endif
#ifdef HAVE_BATTERY_LEVEL_HOLD
    percent_fast = level;
    /* the time left too from the level shown, as the two are shown */
    level = level_hold(level_measured());
#endif

#if CONFIG_BATTERY_MEASURE & TIME_MEASURE
    time_now = _battery_time();
#elif defined(HAVE_TIME_ESTIMATION)
    /* TODO: This is essentially a bad version of coloumb counting,
     * so in theory using coloumb counters when they are available
     * should provide a more accurate result. Also note that this
     * is hard-coded with a HZ/2 update rate to simplify arithmetic. */

    int current = battery_current();
    int resolution = battery_capacity * 36;

    int time_est = 0;
    if(level >= 0 && current > 0) {
#if CONFIG_CHARGING >= CHARGING_MONITOR
        if (charging_state())
            time_est = (100 - level) * battery_capacity * 36 / current;
        else
#endif
            time_est = level * battery_capacity * 36 / current;

        /* The first term nudges the counter toward the estimate. */
        time_err += current * (time_est - time_cnt);
    }

    /* The second term decrements the counter due to elapsed time. */
    time_err -= resolution;

    /* Arbitrary cutoff to ensure we don't get too far out
     * of sync. Seems to work well on synthetic tests. */
    if(time_err >  resolution * 12 ||
       time_err < -resolution * 13) {
        time_cnt = time_est;
        time_err = 0;
    }

    if(resolution > 0) {
        /* Convert the error into a time and adjust the counter. */
        int64_t adjustment = time_err / (2 * resolution);
        time_cnt += adjustment;
        time_err -= adjustment * (2 * resolution);
    }

    /* Update the reported time based on the counter. */
    time_now = (time_cnt + 30) / 60;
    if(time_now < 0)
        time_now = 0;
#endif

    percent_now = level;
    send_battery_level_event(level);
}

#ifdef HAVE_BATTERY_LEVEL_HOLD
/* From the main thread: decided at once if the power thread has begun the
   filter, as the disk's use at boot may hold its updates back; else by
   level_hold() at its first */
void battery_level_restore(bool crashed)
{
    const int kept = battery_level_kept;
    battery_level_kept = -1;
    /* none, or a crash's; not after a power input or the filter settled */
    if (crashed || kept < 0 || kept > 100 || level_held)
        return;
    level_kept = kept;
    if (voltage_avg > 0)
        battery_status_update();
}
#endif

void battery_read_info(int *voltage, int *level)
{
    int millivolts = _battery_voltage();

    if (voltage)
        *voltage = millivolts;

    if (level)  {
#if ((CONFIG_BATTERY_MEASURE & PERCENTAGE_MEASURE) && (CONFIG_BATTERY_MEASURE & VOLTAGE_MEASURE))
        *level = _battery_level();
        if (*level == -1) {
            *level = voltage_to_battery_level(millivolts);
        }
#elif (CONFIG_BATTERY_MEASURE & PERCENTAGE_MEASURE)
        *level = _battery_level();
#elif (CONFIG_BATTERY_MEASURE & VOLTAGE_MEASURE)
        *level = voltage_to_battery_level(millivolts);
#else
        *level = -1;
#endif
    }
}

#if BATTERY_CAPACITY_INC > 0
void set_battery_capacity(int capacity)
{
    if (capacity > BATTERY_CAPACITY_MAX)
        capacity = BATTERY_CAPACITY_MAX;
    if (capacity < BATTERY_CAPACITY_MIN)
        capacity = BATTERY_CAPACITY_MIN;

    if (capacity != battery_capacity) {
        battery_capacity = capacity;
        battery_status_update(); /* recalculate the battery status */
    }
}
#endif

int get_battery_capacity(void)
{
    return battery_capacity;
}

/* Tells if the battery level is safe for disk writes */
bool battery_level_safe(void)
{
#if defined(NO_LOW_BATTERY_SHUTDOWN)
    return true;
#elif ((CONFIG_BATTERY_MEASURE & PERCENTAGE_MEASURE) && (CONFIG_BATTERY_MEASURE & VOLTAGE_MEASURE))
    return voltage_now > battery_level_disksafe;
#elif CONFIG_BATTERY_MEASURE & PERCENTAGE_MEASURE
    return percent_now > 0;
#elif defined(HAVE_BATTERY_SWITCH)
    /* Cannot rely upon the battery reading to be valid and the
     * device could be powered externally. */
    return input_millivolts() > battery_level_disksafe;
#else
    return voltage_now > battery_level_disksafe;
#endif
}

/* Check to see whether or not we've received an alarm in the last second */
#ifdef HAVE_RTC_ALARM
static void power_thread_rtc_process(void)
{
    if (rtc_check_alarm_flag())
        rtc_enable_alarm(false);
}
#endif

/* switch off unit if battery level is too low for reliable operation */
bool query_force_shutdown(void)
{
#if CONFIG_CHARGING
    /* It doesn't make sense to force shutdown when externally powered. */
    if (power_input_present())
        return false;
#endif

#if defined(NO_LOW_BATTERY_SHUTDOWN)
    return false;
#elif ((CONFIG_BATTERY_MEASURE & PERCENTAGE_MEASURE) && (CONFIG_BATTERY_MEASURE & VOLTAGE_MEASURE))
    /* If we have both, prefer voltage */
    return voltage_now < battery_level_shutoff;
#elif CONFIG_BATTERY_MEASURE & PERCENTAGE_MEASURE
    return percent_now == 0;
#elif defined(HAVE_BATTERY_SWITCH)
    /* Cannot rely upon the battery reading to be valid and the
     * device could be powered externally. */
    return input_millivolts() < battery_level_shutoff;
#else
    return voltage_now < battery_level_shutoff;
#endif
}

#if defined(HAVE_BATTERY_SWITCH) || defined(HAVE_RESET_BATTERY_FILTER)
/*
 * Reset the battery voltage filter to a new value and update the
 * status.
 */
void reset_battery_filter(int millivolts)
{
    voltage_avg = millivolts * BATT_AVE_SAMPLES;
    voltage_now = millivolts;
#if CONFIG_BATTERY_MEASURE & CURRENT_MEASURE
    /* current would probably be inaccurate too */
    current_now = _battery_current();
    current_avg = current_now * BATT_CURRENT_AVE_SAMPLES;
#endif
    battery_status_update();
}
#endif /* HAVE_BATTERY_SWITCH */

/** Generic charging algorithms for common charging types **/
#if CONFIG_CHARGING == 0 || CONFIG_CHARGING == CHARGING_SIMPLE
static inline void powermgmt_init_target(void)
{
    /* Nothing to do */
}

static inline void charging_algorithm_step(void)
{
    /* Nothing to do */
}

static inline void charging_algorithm_close(void)
{
    /* Nothing to do */
}
#elif CONFIG_CHARGING == CHARGING_MONITOR
/*
 * Monitor CHARGING/DISCHARGING state.
 */
static inline void powermgmt_init_target(void)
{
    /* Nothing to do */
}

static inline void charging_algorithm_step(void)
{
    switch (charger_input_state)
    {
    case CHARGER_PLUGGED:
    case CHARGER:
        if (charging_state()) {
            charge_state = CHARGING;
            break;
        }
    /* Fallthrough */
    case CHARGER_UNPLUGGED:
    case NO_CHARGER:
        charge_state = DISCHARGING;
        break;
    }
}

static inline void charging_algorithm_close(void)
{
    /* Nothing to do */
}
#endif /* CONFIG_CHARGING == * */

#if CONFIG_CHARGING
/* Shortcut function calls - compatibility, simplicity. */

/* Returns true if any power input is capable of charging. */
bool charger_inserted(void)
{
#ifndef BOOTLOADER
    unsigned int data = power_thread_inputs;
#else
    unsigned int data = power_input_status();
#endif
    return data & POWER_INPUT_CHARGER;
}

/* Returns true if any power input is connected - charging-capable
 * or not. */
bool power_input_present(void)
{
#ifndef BOOTLOADER
    unsigned int data = power_thread_inputs;
#else
    unsigned int data = power_input_status();
#endif
    return data & POWER_INPUT;
}

/*
 * Detect charger inserted. Return true if the state is transistional.
 */
static inline bool detect_charger(unsigned int pwr)
{
    /*
     * Detect charger plugged/unplugged transitions.  On a plugged or
     * unplugged event, we return immediately, run once through the main
     * loop (including the subroutines), and end up back here where we
     * transition to the appropriate steady state charger on/off state.
     */
    if (pwr & POWER_INPUT_CHARGER) {
        switch (charger_input_state)
        {
        case NO_CHARGER:
        case CHARGER_UNPLUGGED:
            charger_input_state = CHARGER_PLUGGED;
            break;

        case CHARGER_PLUGGED:
            queue_broadcast(SYS_CHARGER_CONNECTED, 0);
            last_sent_battery_level = 0;
            charger_input_state = CHARGER;
#ifdef HAVE_IDLE_SLEEP
            reset_poweroff_timer(); /* a hand did it: wakes the sleep */
#endif
            break;

        case CHARGER:
            /* Steady state */
            return false;
        }
    }
    else {    /* charger not inserted */
        switch (charger_input_state)
        {
        case NO_CHARGER:
            /* Steady state */
            return false;

        case CHARGER_UNPLUGGED:
            queue_broadcast(SYS_CHARGER_DISCONNECTED, 0);
            last_sent_battery_level = 100;
            charger_input_state = NO_CHARGER;
#ifdef HAVE_IDLE_SLEEP
            reset_poweroff_timer();
#endif
            break;

        case CHARGER_PLUGGED:
        case CHARGER:
            charger_input_state = CHARGER_UNPLUGGED;
            break;
        }
    }

    /* Transitional state */
    return true;
}
#endif /* CONFIG_CHARGING */

#if CONFIG_BATTERY_MEASURE & VOLTAGE_MEASURE
static int power_hist_item(void)
{
    return voltage_now;
}
#else
static int power_hist_item(void)
{
    return percent_now;
}
#endif

static void collect_power_history(void)
{
    /* rotate the power history */
    memmove(&power_history[1], &power_history[0],
            sizeof(power_history) - sizeof(power_history[0]));
    power_history[0] = power_hist_item();
}

/*
 * Monitor the presence of a charger and perform critical frequent steps
 * such as running the battery voltage filter.
 */
static inline void power_thread_step(void)
{
    /* If the power off timeout expires, the main thread has failed
       to shut down the system, and we need to force a power off */
    if (shutdown_timeout) {
        shutdown_timeout -= POWER_THREAD_STEP_TICKS;

        if (shutdown_timeout <= 0)
            power_off();
    }

#ifdef HAVE_RTC_ALARM
    power_thread_rtc_process();
#endif

    /*
     * Do a digital exponential filter.  We don't sample the battery if
     * the disk is spinning unless we are in USB mode (the disk will most
     * likely always be spinning in USB mode) or charging.
     */
    if (!storage_disk_is_active() || usb_inserted()
#if defined(HAVE_RW_ATA_FLASH_KEEPS_POWER) && !defined(SIMULATOR)
            /* flash keeps its power while the screen is lit, so it counts
               as active all that time: with the backlight always on the
               battery was never sampled, nor warned of or shut down on.
               It draws too little to drag the voltage down as a disk's
               spin-up does */
            || ata_disk_isssd()
#endif
#if CONFIG_CHARGING >= CHARGING_MONITOR
            || charger_input_state == CHARGER
#endif
    ) {
        average_step(false);
        battery_status_update();
    }
    else if (percent_fast < 8) {
        average_step(true);
        battery_status_update();

        /*
         * If battery is low, observe voltage during disk activity.
         * Shut down if voltage drops below shutoff level and we are not
         * using NiMH or Alkaline batteries.
         */
        if (!shutdown_timeout && query_force_shutdown()) {
            sys_poweroff();
        }
    }
} /* power_thread_step */

static void power_thread(void)
{
    long next_power_hist;

    /* Delay reading the first battery level */
#ifdef MROBE_100
    while (_battery_voltage() > 4200) /* gives false readings initially */
    {
#elif defined(DX50) || defined(DX90)
    while (_battery_voltage() < 1) /* can give false readings initially */
    {
#elif defined(EROS_QN) || defined(FIIO_M3K) || defined(SHANLING_Q1) || \
      defined(AGPTEK_ROCKER_NATIVE)

    /* wait until the first battery read is ready */
    while (_battery_voltage() <= 0)
    {
#else
    {
#endif
        sleep(HZ/100);
    }

#if CONFIG_CHARGING
    /* Initialize power input status before calling other routines. */
    power_thread_inputs = power_input_status();
#endif

    /* call target specific init now */
    powermgmt_init_target();
    /* initialize voltage averaging (if available) */
    average_init();
    /* get initial battery level value (in %) */
    battery_status_update();
    /* get some initial data for the power curve */
    collect_power_history();

    next_power_hist = current_tick + HZ*60;

    while (1)
    {
#if CONFIG_CHARGING
        unsigned int pwr = power_input_status();
#ifdef HAVE_BATTERY_SWITCH
        if ((pwr ^ power_thread_inputs) & POWER_INPUT_BATTERY) {
            sleep(HZ/10);
            reset_battery_filter(_battery_voltage());
        }
#endif
        power_thread_inputs = pwr;

        if (!detect_charger(pwr))
#endif /* CONFIG_CHARGING */
        {
            /* Steady state */
            sleep(POWER_THREAD_STEP_TICKS);

            /* Do common power tasks */
            power_thread_step();
        }

        /* Perform target tasks */
        charging_algorithm_step();

        /* check if some idle or sleep timer wears off */
        handle_auto_poweroff();
#ifdef HAVE_IDLE_SLEEP
        dac_idle_poll(sleeping);
#endif

        if (TIME_AFTER(current_tick, next_power_hist)) {
            /* increment to ensure there is a record for every minute
             * rather than go forward from the current tick */
            next_power_hist += HZ*60;
            collect_power_history();
        }
    }
} /* power_thread */

#if (BATTERY_CAPACITY_DEFAULT > 0) && !defined(BOOTLOADER)
static bool battery_table_readln(int fd, char * buf, size_t bufsz,
                        const char *name, char **value, int* linect) INIT_ATTR;
static bool battery_table_readln(int fd, char * buf, size_t bufsz,
                                    const char *name, char **value, int* linect)
{
    /* reads a line from user battery level file skips comments
    * if name is NULL and the line is a continuation (no setting:)
    * or name matches the found setting then remaining line contents are returned in value
    * name if supplied should contain the name of the setting you are searching for */
    int rd;
    char *setting;
    if (name)
    {
        /* DEBUGF("%s Searching for '%s'\n", __func__, name); */
        lseek(fd, 0, SEEK_SET);
        *linect = 0;
    }

    while(1)
    {
        rd = read_line(fd, buf, bufsz);
        if (rd > 0)
        {
            /*DEBUGF("\nREAD '%s'\n", buf);*/
            *linect = *linect + 1;
            if (buf[0] == '#' || buf[0] == '\0')
                continue; /* skip empty lines and comments to EOL */

            bool found = settings_parseline(buf, &setting, value);

            if (!name) /* if name is not supplied just return value */
            {
                *value = buf;
                if(found) /* expected more values but got a new setting instead */
                    return false; /* error */
            }
            else if (strcasecmp(name, setting) != 0)
                continue; /* not the correct setting */
        }
        break;
    }
    return rd > 0;
}
#endif

void init_battery_tables(void)
{
#if (BATTERY_CAPACITY_DEFAULT > 0) && !defined(BOOTLOADER)
    /* parse and load user battery levels file */
#define PWRELEMS (ARRAYLEN(percent_to_volt_discharge))


    unsigned short tmparr[PWRELEMS];
    char buf[MAX_PATH];
    unsigned int i, bl_op;

    enum { eSHUTOFF = 0, eDISKSAFE, eDISCHARGE, eCHARGE };
    static const char * const bl_options[4] = {
        [eSHUTOFF] = "shutoff",
        [eDISKSAFE] = "disksafe",
        [eDISCHARGE] = "discharge",
        [eCHARGE] = "charge"
    };

    int fd = open(BATTERY_LEVELS_USER, O_RDONLY);
    int line_num = 0;

    unsigned short val;
    unsigned short disksafe = *device_battery_tables.disksafe;
    unsigned short shutoff = *device_battery_tables.shutoff;
    char *value;

    if (fd < 0)
        return;

    DEBUGF("%s  %s\n", __func__, BATTERY_LEVELS_USER);
    /* force order of reads to do error checking of values */
    for(bl_op = 0; bl_op < ARRAYLEN(bl_options); bl_op++)
    {
        if(!battery_table_readln(fd, buf, sizeof(buf),
           bl_options[bl_op], &value, &line_num))
        {
            continue;
        }

        switch(bl_op)
        {
        default:
            goto error_loading;
        case eSHUTOFF:
            /*fall-through*/
        case eDISKSAFE:
            /* parse single short */
            DEBUGF("%s ", bl_options[bl_op]);

            while (*value != '\0' && !isdigit(*value))
                value++;
            if (*value)
            {
                val = atoi(value);
                DEBUGF("value = %u\n", val);
                if (bl_op == eDISKSAFE)
                {
                    if (val < shutoff)
                    {
                        goto error_loading;
                    }
                    disksafe = val;
                    break;
                }
                /* shutoff */
                shutoff = val;
                break;
            }
            goto error_loading;
        case eDISCHARGE:
            /*fall-through*/
        case eCHARGE:
            /* parse array of short */
            DEBUGF("%s = { ", bl_options[bl_op]);
            val = shutoff; /* don't allow a value lower than shutoff */
            i = 0;
            while(i < PWRELEMS)
            {
                while (*value != '\0' && !isdigit(*value))
                    {value++;}
                if (*value)
                {
                    tmparr[i] = atoi(value);
                    while (isdigit(*value)) /* skip digits just read */
                        {value++;}
                    if (tmparr[i] < val)
                    {
                        goto error_loading; /* value is not >= previous */
                    }
                    val = tmparr[i];
                    DEBUGF("%u, ", val);
                    i++;
                }
                else if (!battery_table_readln(fd, buf, sizeof(buf),
                                            NULL, &value, &line_num))
                {
                    goto error_loading; /* failed to get another line */
                }

            } /* while */
            DEBUGF("}\n");

            /* if we made it here, the values should be OK to use */
            if (bl_op == eCHARGE)
            {
#if CONFIG_CHARGING
                memcpy(device_battery_tables.charge, &tmparr, PWRELEMS);
#endif
                break;
            }
            memcpy(device_battery_tables.discharge, &tmparr, PWRELEMS);
            break;
        } /* switch */
    } /* for */
    close(fd);

    *device_battery_tables.disksafe = disksafe;
    *device_battery_tables.shutoff = shutoff;
    device_battery_tables.isdefault = false;
    battery_status_update();

    return;

error_loading:
    if (fd >= 0)
         close(fd);
    splashf(HZ * 2, "Error line:(%d) loading %s", line_num, BATTERY_LEVELS_USER);
    DEBUGF("Error line:(%d) loading %s\n", line_num, BATTERY_LEVELS_USER);
#undef PWRELEMS
#endif /* ndef BOOTLOADER*/
}

void powermgmt_init(void)
{
    create_thread(power_thread, power_stack, sizeof(power_stack), 0,
                  power_thread_name IF_PRIO(, PRIORITY_SYSTEM)
                  IF_COP(, CPU));
}

/* Various hardware housekeeping tasks relating to shutting down the player */
void shutdown_hw(enum shutdown_type sd_type)
{
    charging_algorithm_close();
    audio_stop();

    if (battery_level_safe()) { /* do not save on critical battery */
        font_unload_all();

/* Commit pending writes if needed. Even though we don't do write caching,
   things like flash translation layers may need this to commit scattered
   pages to their final locations. So far only used for iPod Nano 2G. */
#ifdef HAVE_STORAGE_FLUSH
        storage_flush();
#endif

        if (storage_disk_is_active())
            storage_spindown(1);
    }
#ifdef HAVE_RW_ATA_FLASH_KEEPS_POWER
    /* the flash keeps its power while the screen is lit, as it is now:
       below a safe level too it's told to sleep, or the wait below lasts
       until the forced power off and the card is cut without a standby */
    else if (storage_disk_is_active())
        storage_spindown(1);
#endif

    audiohw_close();

    /* If HD is still active we try to wait for spindown, otherwise the
       shutdown_timeout in power_thread_step will force a power off */
    while (storage_disk_is_active())
        sleep(HZ/10);

#ifndef HAVE_LCD_COLOR
    lcd_set_contrast(0);
#endif
#ifdef HAVE_REMOTE_LCD
    lcd_remote_set_contrast(0);
#endif
#ifdef HAVE_LCD_SHUTDOWN
    lcd_shutdown();
#endif

    /* Small delay to make sure all HW gets time to flush. Especially
       eeprom chips are quite slow and might be still writing the last
       byte. */
    sleep(HZ/4);

    switch (sd_type) {
    case SHUTDOWN_POWER_OFF:
    default:
        power_off();
        break;

    case SHUTDOWN_REBOOT:
        system_reboot();
        break;
    }
}

void set_poweroff_timeout(int timeout)
{
    poweroff_timeout = timeout;
}

void reset_poweroff_timer(void)
{
#ifdef HAVE_IDLE_SLEEP
    if (sleep_held)
    {
        /* the held Play's own, after it asked for the sleep */
        sleep_held_last = current_tick;
        return;
    }
#endif
    last_event_tick = current_tick;
    if (sleeptimer_active && sleeptimer_key_restarts)
        set_sleep_timer(sleeptimer_duration);
}

#ifndef BOOTLOADER
static void sys_shutdown_common(void)
{
    /* the UI stops reading buttons for the power-off, and its flush takes
       what it takes: the hang catcher off until it's refused, at each try */
    hang_hold(HANG_HOLD_SHUTDOWN, true);
#ifdef HAVE_BATTERY_LEVEL_HOLD
    /* the level to begin from at the next boot, which the shutdown's status
       save writes; none on a power input, where it is called off */
    battery_level_kept = power_input_present() ? -1 : percent_now;
#endif
    /* If the main thread fails to shut down the system, we will force a
       power off after an 20 second timeout - 28 seconds if recording */
    if (shutdown_timeout == 0) {
#if (defined(IAUDIO_X5) || defined(IAUDIO_M5) || defined(COWON_D2)) && !defined(SIMULATOR)
        pcf50606_reset_timeout(); /* Reset timer on first attempt only */
#endif
#ifdef HAVE_RECORDING
        if (audio_status() & AUDIO_STATUS_RECORD)
            shutdown_timeout += HZ*8;
#endif
#ifdef IPOD_NANO2G
        /* The FTL alone may take half a minute to shut down cleanly. */
        shutdown_timeout += HZ*60;
#else
        shutdown_timeout += HZ*20;
#endif
    }
}
#endif /* BOOTLOADER */

void sys_poweroff(void)
{
#ifndef BOOTLOADER
    logf("sys_poweroff()");
    sys_shutdown_common();
    queue_broadcast(SYS_POWEROFF, 0);
#endif
}

/* not to be confused with system_reboot... :( */
void sys_reboot(void)
{
#ifndef BOOTLOADER
    logf("sys_reboot()");
    sys_shutdown_common();
    queue_broadcast(SYS_REBOOT, 0);
#endif
}

void cancel_shutdown(void)
{
    logf("cancel_shutdown()");

#if (defined(IAUDIO_X5) || defined(IAUDIO_M5) || defined(COWON_D2)) && !defined(SIMULATOR)
    /* TODO: Move some things to target/ tree */
    if (shutdown_timeout)
        pcf50606_reset_timeout();
#endif

    shutdown_timeout = 0;
#ifdef HAVE_BATTERY_LEVEL_HOLD
    /* none from the next status save; a level the shutdown's save wrote
       already counts until then, at a reset other than a recorded crash */
    battery_level_kept = -1;
#endif
    /* the light, locked for the power-off, by its timeout again */
    backlight_shutdown_cancelled();
    hang_hold(HANG_HOLD_SHUTDOWN, false);
}

void set_sleeptimer_duration(int minutes)
{
    set_sleep_timer(minutes * 60);
}

static void set_sleep_timer(int seconds)
{
    if (seconds) {
        sleeptimer_active  = true;
        sleeptimer_endtick = current_tick + seconds * HZ;
    }
    else {
        sleeptimer_active  = false;
        sleeptimer_endtick = 0;
    }
    sleeptimer_duration = seconds;
}

bool get_sleep_timer_active(void)
{
    return sleeptimer_active;
}

int get_sleep_timer(void)
{
    if (sleeptimer_active && (sleeptimer_endtick >= current_tick))
        return (sleeptimer_endtick - current_tick) / HZ;
    else
        return 0;
}

void set_keypress_restarts_sleep_timer(bool enable)
{
    sleeptimer_key_restarts = enable;
}

#ifdef HAVE_IDLE_SLEEP
static void sleep_set_clock(bool low)
{
    if (low != sleep_clock_low)
    {
        sleep_clock_low = low;
        cpu_sleep_mode(low);
    }
}

/* in the power thread */
static void sleep_enter(bool pause, bool flush)
{
    /* the music the Sleep Timer or a held Play ends, as a pause would, with
       its fade: Play resumes it */
    if (pause && audio_status() == AUDIO_STATUS_PLAY)
        audio_pause();
    if (is_backlight_on(true))
        backlight_off();
    /* what's kept in memory to the disk, as a power-off would write it, so
       that a reset in the sleep loses none of it: by the UI thread, whose
       stack is big enough (misc.c), as it does a plugged headphone's */
    if (flush)
        button_queue_post(SYS_SLEEP_FLUSH, 0);
    sleeping = true;
    /* the UI only waits, and flushes: D2 off, its count begun again at the
       wake */
    hang_hold(HANG_HOLD_ASLEEP, true);
#ifdef LCD_SLEEP_ASLEEP_ONLY
    /* the panel off, once the light is: awake it stays on, dark */
    backlight_lcd_power(false);
#endif
    sleep_since = current_tick;
    sleep_event_tick = last_event_tick;
    sleep_retry_tick = current_tick;
    /* the clock at the next step */
}

static void sleep_wake(void)
{
    sleeping = false;
    hang_hold(HANG_HOLD_ASLEEP, false);
    sleep_off_requested = false;
    sleep_set_clock(false);
#ifdef LCD_SLEEP_ASLEEP_ONLY
    /* on again if the use didn't light it (Play, unseen) */
    backlight_lcd_power(true);
#endif
}

/* A held Play, from the button tick, or Settings > Turn Off on a charger: the
   screen goes dark at once, the music pauses and the sleep comes at the power
   thread's next step */
void sys_sleep(void)
{
    if (!sleep_held)
    {
        sleep_held_since = sleep_held_last = current_tick;
        sleep_held = true;
    }
    sleep_requested = true;
    backlight_off();
}

/* A Play held on past the sleep it asked for, from the button tick: the
   power-off from the sleep at the power thread's next step, as Turn Off After
   Sleep's (idle_sleep_step()) */
void sys_sleep_poweroff(void)
{
    sleep_off_requested = true;
}

bool powermgmt_asleep(void)
{
    return sleeping;
}

void set_sleep_poweroff(int hours)
{
    sleep_poweroff_hours = hours;
}

/* Turn Off After Sleep's sleep on battery, in ticks; -1 for none */
static long sleep_poweroff_ticks(void)
{
    if (sleep_poweroff_hours < 0)
        return -1;
    if (sleep_poweroff_hours > 0)
        return sleep_poweroff_hours * SLEEP_HOUR_TICKS;
    /* mAh * percent / 100 / mA, in thousandths of an hour */
    long mh = (long)battery_capacity * SLEEP_AUTO_PERCENT * 10000L
              / SLEEP_CURRENT_UA;
    mh = MAX(mh, SLEEP_AUTO_MIN_HOURS * 1000L);
    mh = MIN(mh, SLEEP_AUTO_MAX_HOURS * 1000L);
    return mh * (SLEEP_HOUR_TICKS / 1000);
}

void powermgmt_set_sleep_options(bool auto_sleep, bool lower_clock)
{
    sleep_auto = auto_sleep;
    sleep_lower_clock = lower_clock;
}

void powermgmt_sleep_now(bool on)
{
    if (on && !sleeping)
        sleep_enter(false, false);
    else if (!on && sleeping)
        sleep_wake();
}

/* Into the sleep, out of it, and to the power-off after it; in the power
   thread, after the music's and the charger's part of the use */
static void idle_sleep_step(long timeout, int audio_stat, long tick)
{
    if (sleep_held
        && (TIME_AFTER(tick, sleep_held_last + SLEEP_HELD_QUIET_TICKS)
            || TIME_AFTER(tick, sleep_held_since + SLEEP_HELD_MAX_TICKS)))
        sleep_held = false;

    if (shutdown_timeout)
    {
        /* a power-off on its way, whoever asked for it: at the clock it runs
           at awake */
        sleep_set_clock(false);
        return;
    }

    if (sleep_requested)
    {
        sleep_requested = false;
        if (!sleeping)
            sleep_enter(true, true);
        else if (audio_stat == AUDIO_STATUS_PLAY)
            audio_pause();
        sleep_event_tick = last_event_tick;
        return;
    }

    if (sleeping)
    {
        /* a use, or music started (a remote, the dock) */
        if (last_event_tick != sleep_event_tick
            || audio_stat == AUDIO_STATUS_PLAY)
        {
            sleep_wake();
            return;
        }
        /* not while PCM plays (the mixer's tail of silence after a pause, a
           plugin's sound), nor while the disk is in use: a transfer that began
           at 30 MHz isn't boosted (ata-pp5020.c); and again after a refused
           power-off */
        sleep_set_clock(sleep_lower_clock && !pcm_is_playing()
                        && !storage_disk_is_active());
#if CONFIG_CHARGING
        if (power_input_present())
        {
            /* it can't power off on one, and the hours begin as it's
               unplugged; a held Play's power-off is let go, asleep */
            sleep_off_requested = false;
            sleep_since = tick;
            return;
        }
#endif
        if (!sleep_auto && !sleep_off_requested)
            return;
        const long slept = tick - sleep_since;
        const long most = sleep_poweroff_ticks();
        /* voltage_now's, as the other power-off decisions, not the level
           shown */
        const int level = percent_fast;
        /* the low battery's 10 minutes whatever the setting, Never too; a
           held Play's at once */
        if ((sleep_off_requested
             || (sleep_auto
                 && ((most >= 0 && slept >= most)
                     || (level >= 0 && level < SLEEP_LOW_PERCENT
                         && slept >= SLEEP_LOW_TICKS))))
            && TIME_AFTER(tick, sleep_retry_tick))
        {
            /* today's shutdown, at the clock it runs at awake; asleep still
               if it's refused, and tried again a minute later */
            sleep_retry_tick = tick + SLEEP_RETRY_TICKS;
            sleep_set_clock(false);
            sys_poweroff();
        }
        return;
    }

    /* a held Play's power-off is the sleep's: one asked for awake, something
       having woken it in the hold, is let go */
    sleep_off_requested = false;

    if (sleep_auto && timeout &&
#if CONFIG_TUNER
        !(get_radio_status() & FMRADIO_PLAYING) &&
#endif
        !usb_inserted() &&
        (audio_stat == 0 ||
         audio_stat == (AUDIO_STATUS_PLAY | AUDIO_STATUS_PAUSE)) &&
        TIME_AFTER(tick, last_event_tick + timeout)
#if !(CONFIG_PLATFORM & PLATFORM_HOSTED)
        && TIME_AFTER(tick, storage_last_disk_activity() + timeout)
#endif
       )
    {
        sleep_enter(false, true);
    }
}

/* Sound the Sleep Timer's pause doesn't stop: the remote's radio, a plugin's
   player. A power-off stops it, as before the sleep came. */
static bool sleep_timer_foreign_sound(void)
{
#if CONFIG_TUNER
    if (get_radio_status() & FMRADIO_PLAYING)
        return true;
#endif
    return pcm_is_playing() && audio_status() != AUDIO_STATUS_PLAY;
}
#endif /* HAVE_IDLE_SLEEP */

#ifndef BOOTLOADER
static void handle_sleep_timer(void)
{
    if (TIME_AFTER(current_tick, sleeptimer_endtick)) {
#ifdef HAVE_IDLE_SLEEP
        /* the music paused and the iPod asleep, on a charger too */
        if (!sleep_timer_foreign_sound())
        {
            set_sleep_timer(0);
            if (!shutdown_timeout && !sleeping)
                sleep_enter(true, true);
            return;
        }
#endif
        if (usb_inserted()
#if CONFIG_CHARGING
            || charger_input_state != NO_CHARGER
#endif
        ) {
            DEBUGF("Sleep timer timeout. Stopping...\n");
            audio_pause();
            set_sleep_timer(0);
            backlight_off(); /* Nighty, nighty... */
        }
        else {
            DEBUGF("Sleep timer timeout. Shutting off...\n");
            sys_poweroff();
        }
    }
}
#endif /* BOOTLOADER */

/*
 * We shut off in the following cases:
 * 1) The unit is idle, not playing music
 * 2) The unit is playing music, but is paused
 * 3) The battery level has reached shutdown limit
 *
 * We do not shut off in the following cases:
 * 1) The USB is connected
 * 2) The charger is connected
 * 3) We are recording, or recording with pause
 * 4) The radio is playing
 *
 * With HAVE_IDLE_SLEEP, 1) and 2) put it to sleep instead, and the power-off
 * comes after Turn Off After Sleep's hours of sleep (idle_sleep_step()).
 */
void handle_auto_poweroff(void)
{
#ifndef BOOTLOADER
    long timeout = poweroff_timeout*60*HZ;
    int audio_stat = audio_status();
    long tick = current_tick;

    /*
     * Inhibit shutdown as long as the charger is plugged in.  If it is
     * unplugged, wait for a timeout period and then shut down.
     */
    if (audio_stat == AUDIO_STATUS_PLAY
#if CONFIG_CHARGING
        || (charger_input_state == CHARGER
#ifdef HAVE_IDLE_SLEEP
            /* no sleep while charging, but one a held Play asked for there
               lasts */
            && !sleeping
#endif
           )
#endif
    ) {
        last_event_tick = current_tick;
    }

    if (!shutdown_timeout && query_force_shutdown()) {
#ifdef HAVE_IDLE_SLEEP
        sleep_set_clock(false);
#endif
        backlight_on();
        sys_poweroff();
    }

#ifdef HAVE_IDLE_SLEEP
    idle_sleep_step(timeout, audio_stat, tick);
#else
    if (timeout &&
#if CONFIG_TUNER
        !(get_radio_status() & FMRADIO_PLAYING) &&
#endif
        !usb_inserted() &&
        (audio_stat == 0 ||
         audio_stat == (AUDIO_STATUS_PLAY | AUDIO_STATUS_PAUSE)))
    {
        if (TIME_AFTER(tick, last_event_tick + timeout)
#if !(CONFIG_PLATFORM & PLATFORM_HOSTED)
            && TIME_AFTER(tick, storage_last_disk_activity() + timeout)
#endif
        ) {
            sys_poweroff();
        }
    }
#endif /* HAVE_IDLE_SLEEP */

    if (sleeptimer_active)
        handle_sleep_timer();
#endif
}
