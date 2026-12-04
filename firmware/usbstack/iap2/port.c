/***************************************************************************
 *             __________               __   ___.
 *   Open      \______   \ ____   ____ |  | _\_ |__   _______  ___
 *   Source     |       _//  _ \_/ ___\|  |/ /| __ \ /  _ \  \/  /
 *   Jukebox    |    |   (  <_> )  \___|    < | \_\ (  <_> > <  <
 *   Firmware   |____|_  /\____/ \___  >__|_ \|___  /\____/__/\_ \
 *                     \/            \/     \/    \/            \/
 *
 * The identity an iAP2 car looks for (vendor request 0x53, the iAP
 * configuration's name, no disk for a car) follows PodBox's
 * firmware/usbstack/usb_core.c and usb.c (GPLv2+); its iap2-sources.md has
 * them observed from an iPhone in a car.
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

/* iAP2's hooks into the USB stack and the iAP driver (usb_iap2.h), and the
 * port the link layer and the control session send and log through. */

#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include "config.h"
#include "system.h"
#include "kernel.h"
#include "usb.h"
#include "usb_ch9.h"
#include "usb_core.h"
#include "usb_drv.h"
#include "pcm_mixer.h"
#include "pcm_sink.h"
#include "audio.h"
#include "button.h"
#include "acclog.h"

#include "../usb_iap.h"
#include "../iap/platform.h"
#include "usb_iap2.h"
#include "usb_fallback.h"
#include "iap2.h"

/* Sent by a car looking for an iPhone before it selects the iAP
 * configuration, a 4-byte read: an iPhone answers four zero bytes, an iPod
 * refuses it. Nothing public says what it asks. */
#define USB_REQ_APPLE_0x53 0x53

static const struct usb_string_descriptor config_name =
USB_STRING_INITIALIZER(u"iPod USB Interface");

static int car_mode;        /* Car's value: CAR_MODE_* */
static volatile bool car;   /* this host has sent 0x53 or the probe */
static bool active;         /* this session holds iAP2's memory */
static volatile bool engaged;   /* and has answered the probe */
static volatile unsigned long sink_rate; /* the iAP sink's, 0 not known */
static struct timeout soon_tmo;

/* ---- Car ---------------------------------------------------------------- */

void car_mode_apply(int mode)
{
    car_mode = (unsigned)mode < CAR_MODES ? mode : CAR_MODE_IAP;
    iap2_apply(car_mode == CAR_MODE_IAP2);
}

/* What a host gets changes into or out of USB Drive, where iAP doesn't
 * answer and the plain drive goes, or with iPhone Mode's answers had or
 * not (its memory refused, it is Standard's offer): a host the iPod has is
 * shown it at once (usb.c), as a car on configuration 2 that is to have the
 * plain drive, else it applies at the next connection */
void car_mode_setting(int mode)
{
#ifdef HAVE_USB_ASK
    const bool usb_drive = usb_car_usb_drive();
    const bool iphone = usb_iap2_enabled();
#endif
    car_mode = (unsigned)mode < CAR_MODES ? mode : CAR_MODE_IAP;
    iap2_setting(car_mode == CAR_MODE_IAP2);
#ifdef HAVE_USB_ASK
    if (usb_car_usb_drive() != usb_drive || usb_iap2_enabled() != iphone)
        usb_car_changed();
#endif
}

bool usb_car_usb_drive(void)
{
    return car_mode == CAR_MODE_USB_DRIVE;
}

/* As USB connects (usb.c): configuration 2, iAP's, for a car to charge
 * from and play, in charge-only too; in USB Drive as well, as Finder
 * checks the iPod's configurations, though iAP doesn't answer there */
bool usb_iap_offered(void)
{
    return usb_fallback_iap_offered(usb_car_usb_drive());
}

/* by the connection's own record of Car, which its plain drive's reconnect
   goes by too (usb_fallback_usb_drive()) */
bool usb_iap_answers(void)
{
#ifdef HAVE_USB_FALLBACK
    return !usb_fallback_usb_drive();
#else
    return !usb_car_usb_drive();
#endif
}

/* ---- the USB stack ------------------------------------------------------ */

bool usb_iap2_host_is_car(void)
{
    return car;
}

void usb_iap2_host_new(void)
{
    car = false;
}

bool usb_iap2_vendor_request(struct usb_ctrlrequest *req, uint8_t *reqdata)
{
    if (req->bRequest != USB_REQ_APPLE_0x53 || !usb_iap2_enabled()
        || (req->bRequestType & USB_TYPE_MASK) != USB_TYPE_VENDOR
        || !(req->bRequestType & USB_DIR_IN) || req->wLength > 4)
        return false;
    if (!car)
        acclog_note("iap2 vendor request 0x53: a car");
    car = true;
    memset(reqdata, 0, req->wLength);
    usb_core_control_response(USB_CONTROL_ACK, reqdata, req->wLength);
    return true;
}

const struct usb_string_descriptor *usb_iap2_config_string(void)
{
    return usb_iap2_enabled() ? &config_name : NULL;
}

/* ---- the iAP driver ----------------------------------------------------- */

void usb_iap2_connect(void)
{
    if (active)
        usb_iap2_disconnect();
    engaged = false;
    active = iap2_session_begin();
    if (active)
        iap2_link_connect();
}

void usb_iap2_disconnect(void)
{
    if (!active)
        return;
    timeout_cancel(&soon_tmo);
    /* the link and the control session reset: the sink given back */
    iap2_link_connect();
    engaged = false;
    active = false;
    iap2_session_end();
}

bool usb_iap2_report(const uint8_t *report, size_t len)
{
    if (!active || !iap2_link_report(report, len))
        return false;
    if (!car)
        acclog_note("iap2 probe on the iAP configuration: a car");
    car = true;
    engaged = true;
    return true;
}

bool usb_iap2_engaged(void)
{
    return engaged;
}

bool usb_iap2_sent(void)
{
    return active && iap2_link_sent();
}

bool usb_iap2_tick(void)
{
    if (!active || !iap2_link_tick())
        return false;
    iap2_run_jobs();
    return true;
}

/* the control session sends it at its next tick, which comes at once */
void usb_iap2_sink_rate(unsigned long r)
{
    sink_rate = r;
    if (engaged)
        iap_worker_tick();
}

/* ---- the port ----------------------------------------------------------- */

int iap2_port_send(const uint8_t *report, size_t len)
{
    return usb_drv_send_nonblocking(usb_iap_ep_allocs[1].ep, (void *)report,
                                    len);
}

bool iap2_port_highspeed(void)
{
    return usb_drv_port_speed();
}

static int soon_callback(struct timeout *tmo)
{
    (void)tmo;
    iap_worker_tick();
    return 0;
}

void iap2_port_tick_soon(long ticks)
{
    timeout_register(&soon_tmo, soon_callback, MAX(ticks, 1), 0);
}

void iap2_port_wake(void)
{
    iap_worker_tick();
}

void iap2_port_audio(bool on)
{
    if (on)
    {
        /* The three rates, of which playback chooses one. The list set
         * again, the rate is known again only as the sink is set to one:
         * meanwhile the mixer's is the one it will set. */
        sink_rate = 0;
        iap_audio_configure_samprs(0);
        mixer_switch_sink(PCM_SINK_IAP);
    }
    else
        mixer_switch_sink(PCM_SINK_BUILTIN);
    acclog_note("iap2 usb audio %s", on ? "on" : "off");
}

/* the sink's as last set, else the mixer's while the sink is current, the
 * one it is about to set */
unsigned long iap2_port_rate(void)
{
    if (sink_rate)
        return sink_rate;
    return pcm_current_sink() == PCM_SINK_IAP ? mixer_get_frequency() : 0;
}

unsigned int iap2_port_session(void)
{
    return iap_worker_session();
}

bool iap2_port_live(unsigned int gen)
{
    return iap_session_live(gen);
}

void iap2_player_resume(void)
{
    const int st = audio_status();
    if (!(st & AUDIO_STATUS_PLAY))
        iap_usb_resume_request();
    else if (st & AUDIO_STATUS_PAUSE)
        button_queue_try_post(BUTTON_MULTIMEDIA_PLAYPAUSE, 0);
}

void iap2_player_autoplay(void)
{
    if (!iap_worker_autoplay_due())
        return;
    const int st = audio_status();
    if (!(st & AUDIO_STATUS_PLAY) || (st & AUDIO_STATUS_PAUSE))
    {
        iap2_log("iap2 resumed as the car took the audio");
        iap2_player_resume();
    }
}

/* the "car connected" state the UI reads (iap_usb_state()), as libiap's
 * identification sets it */
void iap2_player_identified(void)
{
    iap_worker_identified();
}

unsigned long iap2_device_id(void)
{
    return usb_core_serial_hash();
}

void iap2_log_packet(bool out, const uint8_t *p, size_t len)
{
    acclog_packet(out ? ACCLOG_OUT : ACCLOG_IN, ACCLOG_USB, p, len);
}

void iap2_log(const char *fmt, ...)
{
    char line[96];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    acclog_note("%s", line);
}
