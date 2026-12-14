/***************************************************************************
 *             __________               __   ___.
 *   Open      \______   \ ____   ____ |  | _\_ |__   _______  ___
 *   Source     |       _//  _ \_/ ___\|  |/ /| __ \ /  _ \  \/  /
 *   Jukebox    |    |   (  <_> )  \___|    < | \_\ (  <_> > <  <
 *   Firmware   |____|_  /\____/ \___  >__|_ \|___  /\____/__/\_ \
 *                     \/            \/     \/    \/            \/
 *
 * Copyright (C) 2007 by Björn Stenberg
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
#include "string.h"
#include "system.h"
#include "usb_core.h"
#include "usb_drv.h"
#include "usb_class_driver.h"
/*#define LOGF_ENABLE*/
#include "logf.h"
#include "storage.h"
#include "disk.h"
#include "fs_defines.h"
/* Needed to get at the audio buffer */
#include "audio.h"
#include "usb_storage.h"
#include "usb_fallback.h"
#if CONFIG_RTC
#include "timefuncs.h"
#endif
#include "core_alloc.h"
#if defined(USB_IPOD_IDENTITY) && !defined(BOOTLOADER)
#include "file.h"
#endif
#include "panic.h"

#ifdef USB_USE_RAMDISK
#define RAMDISK_SIZE 2048
#endif

/* These defaults allow the operation */
#ifndef USBSTOR_READ_SECTORS_FILTER
#define USBSTOR_READ_SECTORS_FILTER() ({ 0; })
#endif

#ifndef USBSTOR_WRITE_SECTORS_FILTER
#define USBSTOR_WRITE_SECTORS_FILTER() ({ 0; })
#endif

/* the ARC driver currently supports up to 64k USB transfers. This is
 * enough for efficient mass storage support, as commonly host OSes
 * don't do larger SCSI transfers anyway, so larger USB transfers
 * wouldn't buy us anything.
 * Due to being the double-buffering system used, using a smaller write buffer
 * ends up being more efficient. Measurements have shown that 24k to 28k is
 * optimal, except for sd devices that apparently don't gain anything from
 * double-buffering
 */
#ifdef USB_READ_BUFFER_SIZE
#define READ_BUFFER_SIZE USB_READ_BUFFER_SIZE
#else
#if CONFIG_USBOTG == USBOTG_AS3525
/* We'd need to implement multidescriptor dma for sizes >65535 */
#define READ_BUFFER_SIZE (1024*63)
#else
#define READ_BUFFER_SIZE (1024*64)
#endif /* CONFIG_CPU == AS3525 */
#endif /* USB_READ_BUFFER_SIZE */

/* We don't use sizeof() here, because we *need* a multiple of 32 */
#define MAX_CBW_SIZE 512

#ifdef USB_WRITE_BUFFER_SIZE
#define WRITE_BUFFER_SIZE USB_WRITE_BUFFER_SIZE
#else
#if (CONFIG_STORAGE & STORAGE_SD)
#if CONFIG_USBOTG == USBOTG_AS3525
/* We'd need to implement multidescriptor dma for sizes >65535 */
#define WRITE_BUFFER_SIZE (1024*63)
#else
#define WRITE_BUFFER_SIZE (1024*64)
#endif /* CONFIG_CPU == AS3525 */
#else
#define WRITE_BUFFER_SIZE (1024*24)
#endif /* (CONFIG_STORAGE & STORAGE_SD) */
#endif /* USB_WRITE_BUFFER_SIZE */

/* The answer to a command has a buffer of its own, as with USB_WRITE_BEHIND
   that to a write goes out while its blocks are still in the other one */
#define CSW_BUFFER_SIZE 32

#if defined(USB_WRITE_BEHIND) && !defined(BOOTLOADER) \
    && !defined(USB_USE_RAMDISK)
/* The blocks a computer writes go to the disk from a thread of their own,
 * and a write command is answered once its blocks are in, not once they are
 * on the disk: the disk then goes on writing while the next command comes
 * in, where it stood still before. Any other command waits for the writes
 * to be done, as does the end of the connection, and a write that failed
 * fails the next command. */
#define WRITE_BEHIND
#define WRITE_SLOTS 16
/* sectors of one merged write: what an ATA command takes on a disk under
   128 GiB (LBA28), whose driver doesn't split a longer one */
#define WRITE_MERGE_MAX 256
#define ALLOCATE_BUFFER_SIZE MAX(2*MAX(READ_BUFFER_SIZE,WRITE_BUFFER_SIZE), \
                                 WRITE_SLOTS*WRITE_BUFFER_SIZE)
#else
#define ALLOCATE_BUFFER_SIZE (2*MAX(READ_BUFFER_SIZE,WRITE_BUFFER_SIZE))
#endif

/* bulk-only class specific requests */
#define USB_BULK_RESET_REQUEST   0xff
#define USB_BULK_GET_MAX_LUN     0xfe

#define DIRECT_ACCESS_DEVICE     0x00    /* disks */
#define DEVICE_REMOVABLE         0x80

#define CBW_SIGNATURE            0x43425355
#define CSW_SIGNATURE            0x53425355

#define SCSI_TEST_UNIT_READY      0x00
#define SCSI_INQUIRY              0x12
#define SCSI_MODE_SENSE_6         0x1a
#define SCSI_MODE_SENSE_10        0x5a
#define SCSI_REQUEST_SENSE        0x03
#define SCSI_ALLOW_MEDIUM_REMOVAL 0x1e
#define SCSI_READ_CAPACITY_10     0x25
#define SCSI_READ_CAPACITY_16     0x9e
#define USB_UFI_READ_FORMAT_CAPACITY 0x23
#define SCSI_READ_10              0x28
#define SCSI_WRITE_10             0x2a
#define SCSI_START_STOP_UNIT      0x1b
#define SCSI_REPORT_LUNS          0xa0
#define SCSI_WRITE_BUFFER         0x3b
#define SCSI_SYNCHRONIZE_CACHE_10 0x35
#define SCSI_SYNCHRONIZE_CACHE_16 0x91

#define SAT_ATA_PASSTHROUGH_12    0xa1
#define SAT_ATA_PASSTHROUGH_16    0x85

#define SCSI_READ_16              0x88
#define SCSI_WRITE_16             0x8a

/* fixed-format sense: of this command, or deferred: of one answered before */
#define SENSE_CURRENT_ERRORS        0x70
#define SENSE_DEFERRED_ERRORS       0x71
#define SENSE_INFORMATION_VALID     0x80

#define UMS_STATUS_GOOD            0x00
#define UMS_STATUS_FAIL            0x01

#define SENSE_NOT_READY             0x02
#define SENSE_MEDIUM_ERROR          0x03
#define SENSE_ILLEGAL_REQUEST       0x05
#define SENSE_UNIT_ATTENTION        0x06
#define SENSE_DATA_PROTECT          0x07

#define ASC_MEDIUM_NOT_PRESENT      0x3a
#define ASC_INVALID_FIELD_IN_CBD    0x24
#define ASC_LBA_OUT_OF_RANGE        0x21
#define ASC_WRITE_ERROR             0x0C
#define ASC_READ_ERROR              0x11
#define ASC_NOT_READY               0x04
#define ASC_INVALID_COMMAND         0x20
#define ASC_WRITE_PROTECTED         0x27

/* A drive whose driver can only read it is reported write protected */
#ifdef HAVE_STORAGE_READONLY
#define LUN_READONLY(lun)   storage_readonly(lun)
#else
#define LUN_READONLY(lun)   false
#endif

#define ASCQ_BECOMING_READY         0x01

#define SCSI_FORMAT_CAPACITY_FORMATTED_MEDIA 0x02000000

/* storage interface */

#define USB_SC_SCSI      0x06            /* Transparent */
#define USB_PROT_BULK    0x50            /* bulk only */

static struct usb_interface_descriptor __attribute__((aligned(2)))
                                       interface_descriptor =
{
    .bLength            = sizeof(struct usb_interface_descriptor),
    .bDescriptorType    = USB_DT_INTERFACE,
    .bInterfaceNumber   = 0,
    .bAlternateSetting  = 0,
    .bNumEndpoints      = 2,
    .bInterfaceClass    = USB_CLASS_MASS_STORAGE,
    .bInterfaceSubClass = USB_SC_SCSI,
    .bInterfaceProtocol = USB_PROT_BULK,
    .iInterface         = 0
};

static struct usb_endpoint_descriptor __attribute__((aligned(2)))
                                      endpoint_descriptor =
{
    .bLength          = sizeof(struct usb_endpoint_descriptor),
    .bDescriptorType  = USB_DT_ENDPOINT,
    .bEndpointAddress = 0,
    .bmAttributes     = USB_ENDPOINT_XFER_BULK,
    .wMaxPacketSize   = 0,
    .bInterval        = 0
};

struct inquiry_data {
    unsigned char DeviceType;
    unsigned char DeviceTypeModifier;
    unsigned char Versions;
    unsigned char Format;
    unsigned char AdditionalLength;
    unsigned char Reserved[2];
    unsigned char Capability;
    unsigned char VendorId[8];
    unsigned char ProductId[16];
    unsigned char ProductRevisionLevel[4];
} __attribute__ ((packed));

struct report_lun_data {
    unsigned int lun_list_length;
    unsigned int reserved1;
    unsigned char luns[NUM_DRIVES][8];
} __attribute__ ((packed));

struct sense_data {
    unsigned char ResponseCode;
    unsigned char Obsolete;
    unsigned char fei_sensekey;
    unsigned int Information;
    unsigned char AdditionalSenseLength;
    unsigned int  CommandSpecificInformation;
    unsigned char AdditionalSenseCode;
    unsigned char AdditionalSenseCodeQualifier;
    unsigned char FieldReplaceableUnitCode;
    unsigned char SKSV;
    unsigned short SenseKeySpecific;
} __attribute__ ((packed));

struct mode_sense_bdesc_longlba {
    unsigned char num_blocks[8];
    unsigned char reserved[4];
    unsigned char block_size[4];
} __attribute__ ((packed));

struct mode_sense_bdesc_shortlba {
    unsigned char density_code;
    unsigned char num_blocks[3];
    unsigned char reserved;
    unsigned char block_size[3];
} __attribute__ ((packed));

struct mode_sense_data_10 {
    unsigned short mode_data_length;
    unsigned char medium_type;
    unsigned char device_specific;
    unsigned char longlba;
    unsigned char reserved;
    unsigned short block_descriptor_length;
    struct mode_sense_bdesc_longlba block_descriptor;
} __attribute__ ((packed));

struct mode_sense_data_6 {
    unsigned char mode_data_length;
    unsigned char medium_type;
    unsigned char device_specific;
    unsigned char block_descriptor_length;
    struct mode_sense_bdesc_shortlba block_descriptor;
} __attribute__ ((packed));

struct command_block_wrapper {
    unsigned int signature;
    unsigned int tag;
    unsigned int data_transfer_length;
    unsigned char flags;
    unsigned char lun;
    unsigned char command_length;
    unsigned char command_block[16];
} __attribute__ ((packed));

struct command_status_wrapper {
    unsigned int signature;
    unsigned int tag;
    unsigned int data_residue;
    unsigned char status;
} __attribute__ ((packed));

struct capacity_10 {
    unsigned char block_count[4];
    unsigned char block_size[4];
} __attribute__ ((packed));

struct capacity_16 {
    unsigned char block_count[8];
    unsigned char block_size[4];
    unsigned char flags[2];
    unsigned char lowest_aligned_lba[2];
} __attribute__ ((packed));

struct format_capacity {
    unsigned int following_length;
    unsigned int block_count;
    unsigned int block_size;
} __attribute__ ((packed));


static union {
    unsigned char* transfer_buffer;
    struct inquiry_data* inquiry;
    struct capacity_10* capacity_data_10;
    struct capacity_16* capacity_data_16;
    struct format_capacity* format_capacity_data;
    struct sense_data *sense_data;
    struct mode_sense_data_6 *ms_data_6;
    struct mode_sense_data_10 *ms_data_10;
    struct report_lun_data *lun_data;
    char *max_lun;
} tb;

static char *cbw_buffer;
static struct command_status_wrapper *csw_buffer;

static struct {
    sector_t sector;
    unsigned int count;
    unsigned int cur_cmd;
    unsigned int block_size;
    unsigned int tag;
    unsigned int lun;
    unsigned char *data[2];
    unsigned char data_select;
    unsigned int last_result;
    unsigned int data_residue;
    bool force_unit_access; /* of a write: answered once on the disk */
} cur_cmd;

static struct {
    unsigned char sense_key;
    uint32_t information; /* the sense's INFORMATION field, given if valid */
    bool info_valid;
    bool deferred; /* of an earlier command (a write done after its answer) */
    unsigned char asc;
    unsigned char ascq;
} cur_sense_data;

static void handle_scsi(struct command_block_wrapper* cbw);
static void send_csw(int status);
static void reject_command(const struct command_block_wrapper *cbw);
static void answer_no_blocks(const struct command_block_wrapper *cbw);
static void account_data_transfer(int dir, int status, int length);
static void send_command_result(void *data,int size);
static void send_command_failed_result(void);
static void send_block_data(void *data,int size);
static void receive_block_data(void *data,int size);
#if CONFIG_RTC
static void receive_time(void);
#endif
static void fill_inquiry(IF_MD_NONVOID(int lun));
#if defined(USB_IPOD_IDENTITY) && !defined(BOOTLOADER)
static int fill_ipod_vpd(int page);
#endif
static void send_and_read_next(void);
static bool ejected[NUM_DRIVES];
static bool locked[NUM_DRIVES];

#ifdef HAVE_RW_USB_SCREENS
/* The host has ejected all it was shown, so it's OK to disconnect */
bool usb_storage_ejected(void)
{
    for(int i = 0; i < NUM_DRIVES; i++)
        if(!ejected[i])
            return false;
    return true;
}
#endif

static int usb_interface;

static struct usb_class_driver_ep_allocation ep_allocs[2] = {
    {.type = USB_ENDPOINT_XFER_BULK, .dir = DIR_IN, .optional = false, .mps = -1},
    {.type = USB_ENDPOINT_XFER_BULK, .dir = DIR_OUT, .optional = false, .mps = -1},
};

#define EP_IN (ep_allocs[0].ep)
#define EP_OUT (ep_allocs[1].ep)

#if defined(HAVE_MULTIDRIVE)
static bool skip_first = 0;
#endif

#ifdef USB_USE_RAMDISK
static unsigned char* ramdisk_buffer;
#endif

static enum {
    WAITING_FOR_COMMAND,
    WAITING_FOR_STORAGE,
    SENDING_BLOCKS,
    SENDING_RESULT,
    SENDING_FAILED_RESULT,
    RECEIVING_BLOCKS,
#if CONFIG_RTC
    RECEIVING_TIME,
#endif
    WAITING_FOR_CSW_COMPLETION_OR_COMMAND,
    WAITING_FOR_CSW_COMPLETION
} state = WAITING_FOR_COMMAND;

#if CONFIG_RTC
static void yearday_to_daymonth(int yd, int y, int *d, int *m)
{
    static char t[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };

    bool leap = (y%4 == 0 && y%100 != 0) || y%400 == 0;
    t[1] = leap ? 29 : 28;

    int i;
    for (i = 0; i < 12 && yd >= t[i]; i++)
        yd -= t[i];

    *d = yd+1;
    *m = i;
}
#endif /* CONFIG_RTC */

static bool check_disk_present(IF_MD_NONVOID(int volume))
{
#ifdef USB_USE_RAMDISK
    return true;
#else
    return disk_present(IF_MD(volume));
#endif
}

#ifdef HAVE_HOTSWAP
static void usb_storage_notify_hotswap(int volume,bool inserted)
{
    logf("notify %d",inserted);
    if(inserted && check_disk_present(IF_MD(volume))) {
        ejected[volume] = false;
    }
    else {
        ejected[volume] = true;
        /* If this happens while the device is locked, weird things may happen.
           At least try to keep our state consistent */
        locked[volume]=false;
    }
}
#endif

#ifdef HAVE_MULTIDRIVE
void usb_set_skip_first_drive(bool skip)
{
    skip_first = skip;
}
#endif

#ifdef WRITE_BEHIND
static struct write_job {
    unsigned char *data;
    sector_t sector;
    unsigned int count;
    unsigned int bytes;
    int lun;
    unsigned int cmd; /* the command its blocks came with */
} write_jobs[WRITE_SLOTS];

/* jobs[queued % WRITE_SLOTS] is the next to come in, jobs[done % ...] the
   next to go to the disk */
static volatile unsigned int jobs_queued, jobs_done;
static struct semaphore slots_free, jobs_ready, writes_done;
static volatile int write_error;
/* of the first write that failed since the last report: its first block, in
   the host's blocks, and the command it came with */
static uint32_t write_error_lba;
static bool write_error_lba_fits;
static unsigned int write_error_cmd;
static unsigned int cmd_seq; /* the command being handled, counted from 1 */
/* connections that ended or were reset with a write failure not yet told,
   since boot: one however many failed, as only the first is kept */
static unsigned int ends_untold;
static long writer_stack[DEFAULT_STACK_SIZE/sizeof(long)];
/* its thread made: without one, as with every thread slot taken, the blocks
   go to the disk from queue_write() itself, else write_slot() and
   wait_for_writes() would wait for good. Tried again at each connection. */
static bool writer_running;

static void note_write_error(int rc, const struct write_job *j)
{
    if (!write_error)
    {
        sector_t lba = j->sector;
#ifdef MAX_VIRT_SECTOR_SIZE
        int mult = disk_get_sector_multiplier(IF_MD(j->lun));
        if (mult > 1)
            lba /= mult;
#endif
        write_error_lba = lba;
        write_error_lba_fits = lba <= 0xffffffff;
        write_error_cmd = j->cmd;
    }
    write_error = rc;
}

static void writer_thread(void)
{
    while (1)
    {
        semaphore_wait(&jobs_ready, TIMEOUT_BLOCK);
        struct write_job *j = &write_jobs[jobs_done % WRITE_SLOTS];
        unsigned int count = j->count, bytes = j->bytes, jobs = 1;
        /* the blocks queued after these go with them where they follow
           both on the disk and in memory */
        while (jobs_queued - jobs_done > jobs)
        {
            struct write_job *n = &write_jobs[(jobs_done + jobs) % WRITE_SLOTS];
            if (n->lun != j->lun || n->sector != j->sector + count
                || n->data != j->data + bytes
                || count + n->count > WRITE_MERGE_MAX
                || semaphore_wait(&jobs_ready, 0) != OBJ_WAIT_SUCCEEDED)
                break;
            count += n->count;
            bytes += n->bytes;
            jobs++;
        }
        int rc = storage_write_sectors(IF_MD(j->lun,) j->sector, count,
                                       j->data);
        if (rc != 0)
            note_write_error(rc, j);
        jobs_done += jobs;
        while (jobs--)
            semaphore_release(&slots_free);
        semaphore_release(&writes_done);
    }
}

/* the buffer the next blocks come into, once the writer has one free */
static unsigned char *write_slot(void)
{
    semaphore_wait(&slots_free, TIMEOUT_BLOCK);
    return tb.transfer_buffer
           + (jobs_queued % WRITE_SLOTS) * WRITE_BUFFER_SIZE;
}

/* the blocks that came into write_slot() to the writer */
static void queue_write(int lun, sector_t sector, unsigned int count)
{
    struct write_job *j = &write_jobs[jobs_queued % WRITE_SLOTS];
    j->data = tb.transfer_buffer
              + (jobs_queued % WRITE_SLOTS) * WRITE_BUFFER_SIZE;
    j->sector = sector;
    j->count = count;
    j->bytes = count * cur_cmd.block_size;
    j->lun = lun;
    j->cmd = cmd_seq;
    jobs_queued++;
    if (!writer_running)
    {
        /* answered then once they are on the disk, as without write-behind */
        int rc = storage_write_sectors(IF_MD(lun,) sector, count, j->data);
        if (rc != 0)
            note_write_error(rc, j);
        jobs_done++;
        semaphore_release(&slots_free);
        return;
    }
    semaphore_release(&jobs_ready);
}

static void wait_for_writes(void)
{
    /* asleep: yielding at the USB thread's realtime priority let the
       writer run only after some 200 turns of it */
    while (jobs_done != jobs_queued)
        semaphore_wait(&writes_done, TIMEOUT_BLOCK);
}

/* true, once, when a write failed. Where its command had its answer already
   it is a deferred error, as SPC has it for a write cache: the command that
   reports it is not the one that failed, and INFORMATION gives the first
   block of the write that was lost */
static bool write_failed(void)
{
    if (!write_error)
        return false;
    write_error = 0;
    cur_sense_data.sense_key = SENSE_MEDIUM_ERROR;
    cur_sense_data.asc = ASC_WRITE_ERROR;
    cur_sense_data.ascq = 0;
    cur_sense_data.deferred = write_error_cmd != cmd_seq;
    cur_sense_data.information = write_error_lba;
    cur_sense_data.info_valid = write_error_lba_fits;
    return true;
}
#endif /* WRITE_BEHIND */

/* called by usb_core_init() */
static void usb_storage_init(void)
{
#ifdef WRITE_BEHIND
    if (!writer_running)
    {
        semaphore_init(&slots_free, WRITE_SLOTS, WRITE_SLOTS);
        semaphore_init(&jobs_ready, WRITE_SLOTS, 0);
        semaphore_init(&writes_done, 1, 0);
        writer_running = create_thread(writer_thread, writer_stack,
                                       sizeof(writer_stack), 0, "usb storage"
                                       IF_PRIO(, PRIORITY_SYSTEM)
                                       IF_COP(, CPU)) != 0;
    }
#endif
    logf("usb_storage_init done");
}

static int usb_storage_set_first_interface(int interface)
{
    usb_interface = interface;
    return interface + 1;
}

static int usb_storage_get_config_descriptor(unsigned char *dest,int max_packet_size)
{
    unsigned char *orig_dest = dest;

    interface_descriptor.bInterfaceNumber = usb_interface;
    PACK_DATA(&dest, interface_descriptor);

    endpoint_descriptor.wMaxPacketSize = max_packet_size;

    endpoint_descriptor.bEndpointAddress = EP_IN;
    PACK_DATA(&dest, endpoint_descriptor);

    endpoint_descriptor.bEndpointAddress = EP_OUT;
    PACK_DATA(&dest, endpoint_descriptor);

    return (dest - orig_dest);
}
#if (CONFIG_CPU == IMX31L || defined(CPU_TCC780X) || \
     CONFIG_CPU == S5L8702 || CONFIG_CPU == S5L8701 || CONFIG_CPU == AS3525v2 || \
     defined(BOOTLOADER) || CONFIG_CPU == DM320) && !defined(CPU_PP502x)
#define USB_STATIC_ALLOC
#else
static int usb_handle = 0;
#endif

/* Sets up the buffers and primes the rx endpoint for the first command.
 * The buffers are allocated only once Rockbox has handed the storage over:
 * the host configures the device before every thread has acknowledged the
 * connect, while for example the recording buffer still holds all free
 * memory. Until then the host's first command waits at the endpoint. */
static void start_receiving_commands(void)
{
    /* prime rx endpoint. We only need room for commands */
    state = WAITING_FOR_COMMAND;

#ifdef USB_STATIC_ALLOC
    static unsigned char _cbw_buffer[MAX_CBW_SIZE]
        USB_DEVBSS_ATTR __attribute__((aligned(32)));
    cbw_buffer = (void *)_cbw_buffer;
    static unsigned char _csw_buffer[CSW_BUFFER_SIZE]
        USB_DEVBSS_ATTR __attribute__((aligned(32)));
    csw_buffer = (void *)_csw_buffer;

    static unsigned char _transfer_buffer[ALLOCATE_BUFFER_SIZE]
        USB_DEVBSS_ATTR __attribute__((aligned(32)));
    tb.transfer_buffer = (void *)_transfer_buffer;
#ifdef USB_USE_RAMDISK
    static unsigned char _ramdisk_buffer[RAMDISK_SIZE*SECTOR_SIZE];
    ramdisk_buffer = _ramdisk_buffer;
#endif
#else
    unsigned char * buffer;

    if (usb_handle > 0)
        return; /* already receiving */

    // Add 31 to handle worst-case misalignment
    usb_handle = core_alloc_ex(ALLOCATE_BUFFER_SIZE + MAX_CBW_SIZE
                               + CSW_BUFFER_SIZE + 31, &buflib_ops_locked);
    if (usb_handle < 0)
        panicf("%s(): OOM", __func__);

    buffer = core_get_data(usb_handle);
#if defined(UNCACHED_ADDR) && CONFIG_CPU != AS3525
    cbw_buffer = (void *)UNCACHED_ADDR((unsigned int)(buffer+31) & 0xffffffe0);
#else
    cbw_buffer = (void *)((unsigned int)(buffer+31) & 0xffffffe0);
#endif
    csw_buffer = (void *)(cbw_buffer + MAX_CBW_SIZE);
    tb.transfer_buffer = cbw_buffer + MAX_CBW_SIZE + CSW_BUFFER_SIZE;
    commit_discard_dcache();
#ifdef USB_USE_RAMDISK
    ramdisk_buffer = tb.transfer_buffer + ALLOCATE_BUFFER_SIZE;
#endif
#endif
    usb_drv_recv_nonblocking(EP_OUT, cbw_buffer, MAX_CBW_SIZE);
}

static bool receiving_commands(void)
{
#ifdef USB_STATIC_ALLOC
    return true;
#else
    return usb_handle > 0;
#endif
}

static int usb_storage_init_connection(void)
{
    logf("ums: set config");
    state = WAITING_FOR_COMMAND;
#ifdef WRITE_BEHIND
    /* slots taken for blocks a connection that ended didn't send */
    wait_for_writes();
    jobs_queued = jobs_done = 0;
    semaphore_init(&slots_free, WRITE_SLOTS, WRITE_SLOTS);
    write_error = 0;
#endif
#ifndef USB_STATIC_ALLOC
    if(usb_exclusive_storage())
#endif
        start_receiving_commands();

    int i;
    for(i=0;i<storage_num_drives();i++) {
        locked[i] = false;
        ejected[i] = !check_disk_present(IF_MD(i));
        queue_broadcast(SYS_USB_LUN_LOCKED, (i<<16)+0);
    }
    return 0;
}

void usb_storage_disconnect(void)
{
#ifdef WRITE_BEHIND
    /* before the buffer goes, and the disk is mounted again */
    wait_for_writes();
    /* a failure not yet told goes with the connection (a bus reset, a new
       configuration, the cable out): the connection counted for health.log */
    if (write_error) {
        ends_untold++;
        write_error = 0;
    }
#endif
#ifndef USB_STATIC_ALLOC
    usb_handle = core_free(usb_handle);
#endif
}

unsigned int usb_storage_ends_untold(void)
{
#ifdef WRITE_BEHIND
    return ends_untold;
#else
    return 0;
#endif
}

/* called by usb_core_transfer_complete() */
static void usb_storage_transfer_complete(int ep,int dir,int status,int length)
{
    (void)ep;
    struct command_block_wrapper* cbw = (void*)cbw_buffer;
#if CONFIG_RTC
    struct tm tm;
#endif


    logf("transfer result for ep %d/%d %X %d", ep,dir,status, length);

    account_data_transfer(dir, status, length);

    switch(state) {
        case WAITING_FOR_STORAGE:
            /* The CBW is retained until usb_storage_notify_event(). */
            break;
        case RECEIVING_BLOCKS:
            if(dir==USB_DIR_IN) {
                logf("IN received in RECEIVING");
            }
            logf("scsi write %llu %d", cur_cmd.sector, cur_cmd.count);
            if(status==0) {
                unsigned int expected = MIN(WRITE_BUFFER_SIZE,
                                    cur_cmd.block_size * cur_cmd.count);
                if((unsigned int)length != expected) {
                    logf("unexpected length: %d != %u", length, expected);
#ifdef WRITE_BEHIND
                    semaphore_release(&slots_free);
#endif
                    cur_sense_data.sense_key = SENSE_MEDIUM_ERROR;
                    cur_sense_data.asc = ASC_WRITE_ERROR;
                    cur_sense_data.ascq = 0;
                    send_csw(UMS_STATUS_FAIL);
                    break;
                }

                sector_t next_sector = cur_cmd.sector +
                             (WRITE_BUFFER_SIZE/cur_cmd.block_size);
                unsigned int next_count = cur_cmd.count -
                             MIN(cur_cmd.count,WRITE_BUFFER_SIZE/cur_cmd.block_size);
#ifdef WRITE_BEHIND
                int result = USBSTOR_WRITE_SECTORS_FILTER();
                if(result != 0) {
                    semaphore_release(&slots_free);
                    send_csw(UMS_STATUS_FAIL);
                    cur_sense_data.sense_key=SENSE_MEDIUM_ERROR;
                    cur_sense_data.asc=ASC_WRITE_ERROR;
                    cur_sense_data.ascq=0;
                    break;
                }
                queue_write(cur_cmd.lun, cur_cmd.sector,
                    MIN(WRITE_BUFFER_SIZE/cur_cmd.block_size, cur_cmd.count));

                if(next_count!=0) {
                    /* the host sends more as soon as there is room */
                    receive_block_data(write_slot(),
                                       MIN(WRITE_BUFFER_SIZE,next_count*cur_cmd.block_size));
                }
                else {
                    /* answered with the blocks still on their way to the
                       disk, unless the host asked for them on it */
                    if(cur_cmd.force_unit_access)
                        wait_for_writes();
                    send_csw(write_failed() ? UMS_STATUS_FAIL
                                            : UMS_STATUS_GOOD);
                }

                cur_cmd.sector = next_sector;
                cur_cmd.count = next_count;
            }
#else
                int next_select = !cur_cmd.data_select;

                if(next_count!=0) {
                    /* Ask the host to send more, to the other buffer */
                    receive_block_data(cur_cmd.data[next_select],
                                       MIN(WRITE_BUFFER_SIZE,next_count*cur_cmd.block_size));
                }

                /* Now write the data that just came in, while the host is
                   sending the next bit */
#ifdef USB_USE_RAMDISK
                memcpy(ramdisk_buffer + cur_cmd.sector*cur_cmd.block_size,
                        cur_cmd.data[cur_cmd.data_select],
                        MIN(WRITE_BUFFER_SIZE/cur_cmd.block_size, cur_cmd.count)*cur_cmd.block_size);
#else
                int result = USBSTOR_WRITE_SECTORS_FILTER();

                if (result == 0) {
                    result = storage_write_sectors(IF_MD(cur_cmd.lun,)
                        cur_cmd.sector,
                        MIN(WRITE_BUFFER_SIZE/cur_cmd.block_size, cur_cmd.count),
                        cur_cmd.data[cur_cmd.data_select]);
                }

                if(result != 0) {
                    send_csw(UMS_STATUS_FAIL);
                    cur_sense_data.sense_key=SENSE_MEDIUM_ERROR;
                    cur_sense_data.asc=ASC_WRITE_ERROR;
                    cur_sense_data.ascq=0;
                    break;
                }
#endif
                if(next_count==0) {
                    send_csw(UMS_STATUS_GOOD);
                }

                /* Switch buffers for the next one */
                cur_cmd.data_select=!cur_cmd.data_select;

                cur_cmd.sector = next_sector;
                cur_cmd.count = next_count;
            }
#endif
            else {
                logf("Transfer failed %X",status);
#ifdef WRITE_BEHIND
                semaphore_release(&slots_free);
#endif
                send_csw(UMS_STATUS_FAIL);
                /* TODO fill in cur_sense_data */
                cur_sense_data.sense_key=0;
                cur_sense_data.information=0;
                cur_sense_data.info_valid=false;
                cur_sense_data.deferred=false;
                cur_sense_data.asc=0;
                cur_sense_data.ascq=0;
            }
            break;
        case WAITING_FOR_CSW_COMPLETION_OR_COMMAND:
            if(dir==USB_DIR_IN) {
                /* This was the CSW */
                state = WAITING_FOR_COMMAND;
            }
            else {
                /* This was the command */
                state = WAITING_FOR_CSW_COMPLETION;
                /* We now have the CBW, but we won't execute it yet to avoid
                 * issues with the still-pending CSW */
            }
            break;
        case WAITING_FOR_COMMAND:
            if(dir==USB_DIR_IN) {
                logf("IN received in WAITING_FOR_COMMAND");
            }
            handle_scsi(cbw);
            break;
        case WAITING_FOR_CSW_COMPLETION:
            if(dir==USB_DIR_OUT) {
                logf("OUT received in WAITING_FOR_CSW_COMPLETION");
            }
            handle_scsi(cbw);
            break;
        case SENDING_RESULT:
            if(dir==USB_DIR_OUT) {
                logf("OUT received in SENDING");
            }
            if(status==0) {
                //logf("data sent, now send csw");
                send_csw(UMS_STATUS_GOOD);
            }
            else {
                logf("Transfer failed %X",status);
                send_csw(UMS_STATUS_FAIL);
                /* TODO fill in cur_sense_data */
                cur_sense_data.sense_key=0;
                cur_sense_data.information=0;
                cur_sense_data.info_valid=false;
                cur_sense_data.deferred=false;
                cur_sense_data.asc=0;
                cur_sense_data.ascq=0;
            }
            break;
        case SENDING_FAILED_RESULT:
            if(dir==USB_DIR_OUT) {
                logf("OUT received in SENDING");
            }
            send_csw(UMS_STATUS_FAIL);
            break;
        case SENDING_BLOCKS:
            if(dir==USB_DIR_OUT) {
                logf("OUT received in SENDING");
            }
            if(status==0) {
                if(cur_cmd.count==0) {
                    //logf("data sent, now send csw");
                    if(cur_cmd.last_result!=0) {
                        /* The last read failed. */
                        send_csw(UMS_STATUS_FAIL);
                        cur_sense_data.sense_key=SENSE_MEDIUM_ERROR;
                        cur_sense_data.asc=ASC_READ_ERROR;
                        cur_sense_data.ascq=0;
                        return;
                    }
                    else
                        send_csw(UMS_STATUS_GOOD);
                }
                else {
                    send_and_read_next();
                }
            }
            else {
                logf("Transfer failed %X",status);
                send_csw(UMS_STATUS_FAIL);
                /* TODO fill in cur_sense_data */
                cur_sense_data.sense_key=0;
                cur_sense_data.information=0;
                cur_sense_data.info_valid=false;
                cur_sense_data.deferred=false;
                cur_sense_data.asc=0;
                cur_sense_data.ascq=0;
            }
            break;
#if CONFIG_RTC
        case RECEIVING_TIME:
            tm.tm_year=(tb.transfer_buffer[0]<<8)+tb.transfer_buffer[1] - 1900;
            tm.tm_yday=(tb.transfer_buffer[2]<<8)+tb.transfer_buffer[3];
            tm.tm_hour=tb.transfer_buffer[5];
            tm.tm_min=tb.transfer_buffer[6];
            tm.tm_sec=tb.transfer_buffer[7];
            yearday_to_daymonth(tm.tm_yday,tm.tm_year + 1900,&tm.tm_mday,&tm.tm_mon);
            set_day_of_week(&tm);
            set_time(&tm);
            send_csw(UMS_STATUS_GOOD);
            break;
#endif /* CONFIG_RTC */
    }
}

#if (CONFIG_STORAGE & STORAGE_ATA)
static void usb_storage_send_ata_identify(void)
{
    unsigned short* identify_info = ata_get_identify();

    for (int i = 0 ; i < ATA_IDENTIFY_WORDS ; i++) {
        tb.transfer_buffer[i*2] = identify_info[i] & 0xff;
        tb.transfer_buffer[i*2+1] = identify_info[i] >> 8;
    }
    cur_cmd.count = 0;
    cur_cmd.last_result = 0;
    /* IDENTIFY can be the first data command after SET_CONFIGURATION.
     * cur_cmd.data[] belongs to previous READ/WRITE commands and may be
     * unset, or refer to a buffer freed by a USB reset. */
    send_block_data(tb.transfer_buffer, ATA_IDENTIFY_WORDS * 2);
}
#ifdef HAVE_ATA_SMART
static void usb_storage_send_smart(uint8_t cmd)
{
    ata_read_smart((struct ata_smart_values*) tb.transfer_buffer, cmd);
    cur_cmd.count = 0;
    cur_cmd.last_result = 0;
    cur_cmd.data[0] = tb.transfer_buffer;
    send_block_data(cur_cmd.data[0], 512);
}
#endif /* HAVE_ATA_SMART */
#endif /* STORAGE_ATA */

/* called by usb_core_control_request() */
static bool usb_storage_control_request(struct usb_ctrlrequest* req, uint8_t* reqdata, size_t reqdata_size)
{
    (void)reqdata_size;

    bool handled = false;

    switch (req->bRequest) {
        case USB_BULK_GET_MAX_LUN: {
            /* comes before the handover, without the transfer buffer */
            reqdata[0] = storage_num_drives() - 1;
#if defined(HAVE_MULTIDRIVE)
            if(skip_first) reqdata[0]--;
#endif
            logf("ums: getmaxlun");
            usb_core_control_response(USB_CONTROL_ACK, reqdata, 1);
            handled = true;
            break;
        }

        case USB_BULK_RESET_REQUEST:
            logf("ums: bulk reset");
#ifdef USB_HAS_RESET_ENDPOINT
            /* BOT 3.1: ready for the next CBW. The host gave up on the
             * command: the blocks it was sending or being sent and a CSW it
             * hasn't taken are dropped, else the next CBW comes into a write
             * slot, and a CSW or blocks go out as the next command's answer,
             * and only a bus reset would help. Those of the blocks that came
             * in still go to the disk. The driver's reset (ARC, DesignWare)
             * keeps the data toggles and halts, as BOT 3.1 wants, and gives
             * no completion for the dropped transfer, so its write slot is
             * given back here. */
            if(receiving_commands()) {
                usb_drv_reset_endpoint(EP_IN, true);
                usb_drv_reset_endpoint(EP_OUT, false);
#ifdef WRITE_BEHIND
                if(state == RECEIVING_BLOCKS)
                    semaphore_release(&slots_free); /* its receive's slot */
#endif
                usb_drv_recv_nonblocking(EP_OUT, cbw_buffer, MAX_CBW_SIZE);
            }
#else
            if(state == WAITING_FOR_STORAGE) {
                /* Discard the retained CBW on host reset and accept a new
                 * one; do not replay the cancelled command when ready. */
                usb_drv_recv_nonblocking(EP_OUT, cbw_buffer, MAX_CBW_SIZE);
            }
#endif
            state = WAITING_FOR_COMMAND;
            usb_core_control_response(USB_CONTROL_ACK, NULL, 0);
            handled = true;
            break;
    }

    return handled;
}

/* the drive's own write cache to the medium: 0, or the drive's failure
   where the driver tells it (ATA's FLUSH CACHE) */
static int flush_drive(void)
{
#if defined(HAVE_STORAGE_FLUSH) && (CONFIG_STORAGE & STORAGE_ATA) \
    && !defined(CONFIG_STORAGE_MULTI)
    return storage_flush();
#else
#ifdef HAVE_STORAGE_FLUSH
    storage_flush();
#endif
    return 0;
#endif
}

static void send_and_read_next(void)
{
    int result = USBSTOR_READ_SECTORS_FILTER();

    if(result != 0 && cur_cmd.last_result == 0)
        cur_cmd.last_result = result;

    send_block_data(cur_cmd.data[cur_cmd.data_select],
                    MIN(READ_BUFFER_SIZE,cur_cmd.count*cur_cmd.block_size));

    /* Switch buffers for the next one */
    cur_cmd.data_select=!cur_cmd.data_select;

    cur_cmd.sector+=(READ_BUFFER_SIZE/cur_cmd.block_size);
    cur_cmd.count-=MIN(cur_cmd.count,READ_BUFFER_SIZE/cur_cmd.block_size);

    if(cur_cmd.count!=0) {
        /* already read the next bit, so we can send it out immediately when the
         * current transfer completes.  */
#ifdef USB_USE_RAMDISK
        memcpy(cur_cmd.data[cur_cmd.data_select],
                ramdisk_buffer + cur_cmd.sector*cur_cmd.block_size,
                MIN(READ_BUFFER_SIZE/cur_cmd.block_size, cur_cmd.count)*cur_cmd.block_size);
#else
        result = storage_read_sectors(IF_MD(cur_cmd.lun,)
                cur_cmd.sector,
                MIN(READ_BUFFER_SIZE/cur_cmd.block_size, cur_cmd.count),
                cur_cmd.data[cur_cmd.data_select]);
        if(cur_cmd.last_result == 0)
            cur_cmd.last_result = result;

#endif
    }
}
/****************************************************************************/

static void handle_scsi_ready(struct command_block_wrapper* cbw)
{
    struct storage_info info;
    unsigned int length = cbw->data_transfer_length;
    sector_t block_count;
    unsigned int block_size;
    bool lun_present=true;
    unsigned char lun = cbw->lun;

    if(letoh32(cbw->signature) != CBW_SIGNATURE) {
        logf("ums: bad cbw signature (%x)", cbw->signature);
        usb_drv_stall(EP_IN, true,true);
        usb_drv_stall(EP_OUT, true,false);
        return;
    }
    /* Clear the signature to prevent possible bugs elsewhere
     * to trigger a second execution of the same command with
     * bogus data */
    cbw->signature=0;

#if defined(HAVE_MULTIDRIVE)
    if(skip_first) lun++;
#endif

    /* a LUN past those GET MAX LUN gives, from a buggy or hostile host,
       would index ejected[] and locked[] past their ends */
    if(lun >= storage_num_drives()) {
        logf("ums: no lun %d", lun);
        cur_cmd.data_residue = letoh32(cbw->data_transfer_length);
        cur_cmd.tag = cbw->tag;
        cur_cmd.cur_cmd = cbw->command_block[0];
        reject_command(cbw);
        return;
    }

    storage_get_info(lun,&info);
#ifdef USB_USE_RAMDISK
    block_size = SECTOR_SIZE;
    block_count = RAMDISK_SIZE;
#else
    block_size=info.sector_size;
    block_count=info.num_sectors;
#endif

    if(storage_removable(lun) && !storage_present(lun))
        ejected[lun] = true;

    if(ejected[lun])
        lun_present = false;

    unsigned int block_size_mult = 1; /* Number of LOGICAL storage device blocks in each USB block */
#ifdef MAX_VIRT_SECTOR_SIZE
    block_size_mult = disk_get_sector_multiplier(IF_MD(lun));
#endif

    uint32_t bsize = block_size*block_size_mult;
    sector_t bcount = block_count/block_size_mult;

    cur_cmd.data_residue = letoh32(cbw->data_transfer_length);
    cur_cmd.tag = cbw->tag;
    cur_cmd.lun = lun;
    cur_cmd.cur_cmd = cbw->command_block[0];

    /* the sense of the last command is REQUEST SENSE's to give: any other
       command begins without the deferred mark and INFORMATION */
    if(cbw->command_block[0] != SCSI_REQUEST_SENSE) {
        cur_sense_data.deferred = false;
        cur_sense_data.info_valid = false;
        cur_sense_data.information = 0;
    }
#ifdef WRITE_BEHIND
    cmd_seq++;

    /* a write that failed fails the next command but a write, as this one's
       answer, its tag and residue set: the blocks of a write would come in
       where the next command is awaited */
    if(cbw->command_block[0] != SCSI_WRITE_10
#ifdef STORAGE_64BIT_SECTOR
       && cbw->command_block[0] != SCSI_WRITE_16
#endif
      ) {
        wait_for_writes();
        /* REQUEST SENSE gives such a failure as its sense data instead, if
           no other is waiting to be told */
        if(cbw->command_block[0] == SCSI_REQUEST_SENSE) {
            if(!cur_sense_data.sense_key)
                write_failed();
        }
        else if(write_failed()) {
            /* a data phase is halted first, as in reject_command() */
            if(cur_cmd.data_residue) {
                bool in = (cbw->flags & USB_DIR_IN) != 0;
                usb_drv_stall(in ? EP_IN : EP_OUT, true, in);
            }
            send_csw(UMS_STATUS_FAIL);
            return;
        }
    }
#endif

    switch (cbw->command_block[0]) {
        case SCSI_TEST_UNIT_READY:
            logf("scsi test_unit_ready %d",lun);
            if(lun_present) {
                send_csw(UMS_STATUS_GOOD);
            }
            else {
                send_csw(UMS_STATUS_FAIL);
                cur_sense_data.sense_key=SENSE_NOT_READY;
                cur_sense_data.asc=ASC_MEDIUM_NOT_PRESENT;
                cur_sense_data.ascq=0;
            }
            break;

        case SCSI_REPORT_LUNS: {
            logf("scsi report luns %d",lun);
            unsigned int allocation_length=0;
            int i;
            unsigned int response_length = 8+8*storage_num_drives();
            allocation_length|=(cbw->command_block[6]<<24);
            allocation_length|=(cbw->command_block[7]<<16);
            allocation_length|=(cbw->command_block[8]<<8);
            allocation_length|=(cbw->command_block[9]);
            memset(tb.lun_data,0,sizeof(struct report_lun_data));
            tb.lun_data->lun_list_length=htobe32(8*storage_num_drives());
            for(i=0;i<storage_num_drives();i++)
            {
                if(storage_removable(i))
                    tb.lun_data->luns[i][1]=1;
                else
                    tb.lun_data->luns[i][1]=0;
            }
            length = MIN(length, allocation_length);
            send_command_result(tb.lun_data,
                                MIN(response_length, length));
            break;
        }

        case SCSI_INQUIRY:
            logf("scsi inquiry %d",lun);
#if defined(USB_IPOD_IDENTITY) && !defined(BOOTLOADER)
            if(cbw->command_block[1] & 1) { /* EVPD */
                int size = fill_ipod_vpd(cbw->command_block[2]);
                if(size < 0) {
                    send_command_failed_result();
                    cur_sense_data.sense_key=SENSE_ILLEGAL_REQUEST;
                    cur_sense_data.asc=ASC_INVALID_FIELD_IN_CBD;
                    cur_sense_data.ascq=0;
                    break;
                }
                length = MIN(length, (unsigned int)(cbw->command_block[3] << 8
                                                    | cbw->command_block[4]));
                send_command_result(tb.transfer_buffer,
                                    MIN((unsigned int)size, length));
                break;
            }
#endif
            fill_inquiry(IF_MD(lun));
            length = MIN(length, cbw->command_block[4]);
            send_command_result(tb.inquiry,
                                MIN(sizeof(struct inquiry_data), length));
            break;

        case SCSI_REQUEST_SENSE: {
            tb.sense_data->ResponseCode =
                (cur_sense_data.deferred ? SENSE_DEFERRED_ERRORS
                                         : SENSE_CURRENT_ERRORS)
                | (cur_sense_data.info_valid ? SENSE_INFORMATION_VALID : 0);
            tb.sense_data->Obsolete=0;
            tb.sense_data->fei_sensekey=cur_sense_data.sense_key&0x0f;
            tb.sense_data->Information=htobe32(cur_sense_data.information);
            tb.sense_data->AdditionalSenseLength=10;
            tb.sense_data->CommandSpecificInformation=0;
            tb.sense_data->AdditionalSenseCode=cur_sense_data.asc;
            tb.sense_data->AdditionalSenseCodeQualifier=cur_sense_data.ascq;
            tb.sense_data->FieldReplaceableUnitCode=0;
            tb.sense_data->SKSV=0;
            tb.sense_data->SenseKeySpecific=0;
            logf("scsi request_sense %d",lun);
            send_command_result(tb.sense_data,
                                MIN(sizeof(struct sense_data), length));
            break;
        }

        case SCSI_MODE_SENSE_10: {
            if(!lun_present) {
                send_command_failed_result();
                cur_sense_data.sense_key=SENSE_NOT_READY;
                cur_sense_data.asc=ASC_MEDIUM_NOT_PRESENT;
                cur_sense_data.ascq=0;
                break;
            }
            /*unsigned char pc = (cbw->command_block[2] & 0xc0) >>6;*/
            unsigned char page_code = cbw->command_block[2] & 0x3f;
            logf("scsi mode_sense_10 %d %X",lun,page_code);
            switch(page_code) {
                case 0x3f:
                    tb.ms_data_10->mode_data_length =
                        htobe16(sizeof(struct mode_sense_data_10)-2);
                    tb.ms_data_10->medium_type = 0;
                    tb.ms_data_10->device_specific =
                        LUN_READONLY(lun) ? 0x80 : 0;
                    tb.ms_data_10->reserved = 0;
                    tb.ms_data_10->longlba = 1;
                    tb.ms_data_10->block_descriptor_length =
                        htobe16(sizeof(struct mode_sense_bdesc_longlba));

                    memset(tb.ms_data_10->block_descriptor.reserved,0,4);

#ifdef STORAGE_64BIT_SECTOR
                    tb.ms_data_10->block_descriptor.num_blocks[2] =
                        (bcount & 0xff00000000ULL)>>40;
                    tb.ms_data_10->block_descriptor.num_blocks[3] =
                        (bcount & 0x00ff000000ULL)>>32;
#else
                    tb.ms_data_10->block_descriptor.num_blocks[2] = 0;
                    tb.ms_data_10->block_descriptor.num_blocks[3] = 0;
#endif
                    tb.ms_data_10->block_descriptor.num_blocks[4] =
                        (bcount & 0xff000000)>>24;
                    tb.ms_data_10->block_descriptor.num_blocks[5] =
                        (bcount & 0x00ff0000)>>16;
                    tb.ms_data_10->block_descriptor.num_blocks[6] =
                        (bcount & 0x0000ff00)>>8;
                    tb.ms_data_10->block_descriptor.num_blocks[7] =
                        (bcount & 0x000000ff);

                    tb.ms_data_10->block_descriptor.block_size[0] =
                        (bsize & 0xff000000)>>24;
                    tb.ms_data_10->block_descriptor.block_size[1] =
                        (bsize & 0x00ff0000)>>16;
                    tb.ms_data_10->block_descriptor.block_size[2] =
                        (bsize & 0x0000ff00)>>8;
                    tb.ms_data_10->block_descriptor.block_size[3] =
                        (bsize & 0x000000ff);
                    send_command_result(tb.ms_data_10,
                            MIN(sizeof(struct mode_sense_data_10), length));
                    break;
                default:
                    send_command_failed_result();
                    cur_sense_data.sense_key=SENSE_ILLEGAL_REQUEST;
                    cur_sense_data.asc=ASC_INVALID_FIELD_IN_CBD;
                    cur_sense_data.ascq=0;
                    break;
            }
            break;
        }

        case SCSI_MODE_SENSE_6: {
            if(!lun_present) {
                send_command_failed_result();
                cur_sense_data.sense_key=SENSE_NOT_READY;
                cur_sense_data.asc=ASC_MEDIUM_NOT_PRESENT;
                cur_sense_data.ascq=0;
                break;
            }
            /*unsigned char pc = (cbw->command_block[2] & 0xc0) >>6;*/
            unsigned char page_code = cbw->command_block[2] & 0x3f;
            logf("scsi mode_sense_6 %d %X",lun,page_code);
            switch(page_code) {
                case 0x3f:
                    /* All supported pages. */
                    tb.ms_data_6->mode_data_length =
                        sizeof(struct mode_sense_data_6)-1;
                    tb.ms_data_6->medium_type = 0;
                    tb.ms_data_6->device_specific =
                        LUN_READONLY(lun) ? 0x80 : 0;
                    tb.ms_data_6->block_descriptor_length =
                        sizeof(struct mode_sense_bdesc_shortlba);
                    tb.ms_data_6->block_descriptor.density_code = 0;
                    tb.ms_data_6->block_descriptor.reserved = 0;
                    if(bcount > 0xffffff) {
                        tb.ms_data_6->block_descriptor.num_blocks[0] = 0xff;
                        tb.ms_data_6->block_descriptor.num_blocks[1] = 0xff;
                        tb.ms_data_6->block_descriptor.num_blocks[2] = 0xff;
                    } else {
                        tb.ms_data_6->block_descriptor.num_blocks[0] =
                            (bcount & 0xff0000)>>16;
                        tb.ms_data_6->block_descriptor.num_blocks[1] =
                            (bcount & 0x00ff00)>>8;
                        tb.ms_data_6->block_descriptor.num_blocks[2] =
                            (bcount & 0x0000ff);
                    }
                    tb.ms_data_6->block_descriptor.block_size[0] =
                        (bsize & 0xff0000)>>16;
                    tb.ms_data_6->block_descriptor.block_size[1] =
                        (bsize & 0x00ff00)>>8;
                    tb.ms_data_6->block_descriptor.block_size[2] =
                        (bsize & 0x0000ff);
                    send_command_result(tb.ms_data_6,
                        MIN(sizeof(struct mode_sense_data_6), length));
                    break;
                default:
                    send_command_failed_result();
                    cur_sense_data.sense_key=SENSE_ILLEGAL_REQUEST;
                    cur_sense_data.asc=ASC_INVALID_FIELD_IN_CBD;
                    cur_sense_data.ascq=0;
                    break;
            }
            break;
        }

        case SCSI_START_STOP_UNIT:
            logf("scsi start_stop unit %d",lun);
            if((cbw->command_block[4] & 0xf0) == 0) /*load/eject bit is valid*/
            { /* Process start and eject bits */
                logf("scsi load/eject");
                if((cbw->command_block[4] & 0x01) == 0) /* Don't start */
                {
#ifdef HAVE_RW_USB_EJECT_CHECKS_FLUSH
                    /* The host stops or ejects the unit when it is done with
                     * it - "safely remove" - and may cut power next. Commit
                     * what the storage driver still holds in RAM, and the
                     * drive's own cache. A flush that got no answer fails
                     * the stop: the host isn't told it is safe, and the
                     * unit stays. A drive that refuses FLUSH CACHE isn't
                     * held up by it, here as at its sleep. */
                    if(flush_drive()) {
                        send_csw(UMS_STATUS_FAIL);
                        cur_sense_data.sense_key=SENSE_MEDIUM_ERROR;
                        cur_sense_data.asc=ASC_WRITE_ERROR;
                        cur_sense_data.ascq=0;
                        break;
                    }
#elif defined(HAVE_STORAGE_FLUSH)
                    /* The host stops or ejects the unit when it is done with
                     * it - "safely remove" - and may cut power next. Commit
                     * what the storage driver still holds in RAM, such as a
                     * flash translation layer's part-written pages. */
                    storage_flush();
#endif
                    if((cbw->command_block[4] & 0x02) != 0) /* eject */
                    {
                        logf("scsi eject");
                        ejected[lun]=true;
                    }
                }
            }
            send_csw(UMS_STATUS_GOOD);
            break;

        case SCSI_SYNCHRONIZE_CACHE_10:
        case SCSI_SYNCHRONIZE_CACHE_16:
            /* Every block written before is on the disk by now, or its
             * failure has failed this as a deferred error, above. The disk's
             * own cache follows, as at an eject. */
            logf("scsi synchronize cache %d",lun);
            if(!lun_present) {
                send_csw(UMS_STATUS_FAIL);
                cur_sense_data.sense_key=SENSE_NOT_READY;
                cur_sense_data.asc=ASC_MEDIUM_NOT_PRESENT;
                cur_sense_data.ascq=0;
                break;
            }
            if(cur_cmd.data_residue) {
                /* it has no data: a data phase is halted, as for an unknown
                   command */
                bool in = (cbw->flags & USB_DIR_IN) != 0;
                usb_drv_stall(in ? EP_IN : EP_OUT, true, in);
            }
            if(flush_drive()) {
                send_csw(UMS_STATUS_FAIL);
                cur_sense_data.sense_key=SENSE_MEDIUM_ERROR;
                cur_sense_data.asc=ASC_WRITE_ERROR;
                cur_sense_data.ascq=0;
                break;
            }
            send_csw(UMS_STATUS_GOOD);
            break;

        case SCSI_ALLOW_MEDIUM_REMOVAL:
            logf("scsi allow_medium_removal %d",lun);
            if((cbw->command_block[4] & 0x03) == 0) {
                locked[lun]=false;
                queue_broadcast(SYS_USB_LUN_LOCKED, (lun<<16)+0);
            }
            else {
                locked[lun]=true;
                queue_broadcast(SYS_USB_LUN_LOCKED, (lun<<16)+1);
            }
            send_csw(UMS_STATUS_GOOD);
            break;

        case USB_UFI_READ_FORMAT_CAPACITY: {
            logf("usb ufi read_format_capacity %d",lun);
            if(lun_present) {
                tb.format_capacity_data->following_length=htobe32(8);
                /* "block count" actually means "number of last block" */
                if (bcount > 0xffffffff)
                    tb.format_capacity_data->block_count = 0xffffffff;
                else
                    tb.format_capacity_data->block_count = htobe32(bcount - 1);
                tb.format_capacity_data->block_size = htobe32(bsize);
                tb.format_capacity_data->block_size |=
                    htobe32(SCSI_FORMAT_CAPACITY_FORMATTED_MEDIA);

                send_command_result(tb.format_capacity_data,
                    MIN(sizeof(struct format_capacity), length));
           }
           else {
               send_command_failed_result();
               cur_sense_data.sense_key=SENSE_NOT_READY;
               cur_sense_data.asc=ASC_MEDIUM_NOT_PRESENT;
               cur_sense_data.ascq=0;
           }
           break;
        }

        case SCSI_READ_CAPACITY_10: {
            logf("scsi read_capacity10 %d",lun);

            if(lun_present) {
                /* "block count" actually means "number of last block" */
                if (bcount >= 0xffffffff) {
                    tb.capacity_data_10->block_count[0] = 0xff;
                    tb.capacity_data_10->block_count[1] = 0xff;
                    tb.capacity_data_10->block_count[2] = 0xff;
                    tb.capacity_data_10->block_count[3] = 0xff;
                } else {
                    tb.capacity_data_10->block_count[0] = ((bcount-1) & 0xff000000)>>24;
                    tb.capacity_data_10->block_count[1] = ((bcount-1) & 0x00ff0000)>>16;
                    tb.capacity_data_10->block_count[2] = ((bcount-1) & 0x0000ff00)>>8;
                    tb.capacity_data_10->block_count[3] = ((bcount-1) & 0x000000ff);
                }
                tb.capacity_data_10->block_size[0] = (bsize & 0xff000000)>>24;
                tb.capacity_data_10->block_size[1] = (bsize & 0x00ff0000)>>16;
                tb.capacity_data_10->block_size[2] = (bsize & 0x0000ff00)>>8;
                tb.capacity_data_10->block_size[3] = (bsize & 0x000000ff);
                usb_fallback_capacity(bsize);

                send_command_result(tb.capacity_data_10,
                    MIN(sizeof(struct capacity_10), length));
            } else {
                send_command_failed_result();
                cur_sense_data.sense_key=SENSE_NOT_READY;
                cur_sense_data.asc=ASC_MEDIUM_NOT_PRESENT;
                cur_sense_data.ascq=0;
            }
            break;
        }
        case SCSI_READ_CAPACITY_16: {
            logf("scsi read_capacity16 %d",lun);

            if(lun_present) {
                /* "block count" actually means "number of last block" */
#ifdef STORAGE_64BIT_SECTOR
                    tb.capacity_data_16->block_count[2] =
                        ((bcount-1) & 0xff00000000ULL)>>40;
                    tb.capacity_data_16->block_count[3] =
                        ((bcount-1) & 0x00ff000000ULL)>>32;
#else
                    tb.capacity_data_16->block_count[2] = 0;
                    tb.capacity_data_16->block_count[3] = 0;
#endif
                    tb.capacity_data_16->block_count[4] =
                        ((bcount-1) & 0xff000000)>>24;
                    tb.capacity_data_16->block_count[5] =
                        ((bcount-1) & 0x00ff0000)>>16;
                    tb.capacity_data_16->block_count[6] =
                        ((bcount-1) & 0x0000ff00)>>8;
                    tb.capacity_data_16->block_count[7] =
                        ((bcount-1) & 0x000000ff);

                    tb.ms_data_10->block_descriptor.block_size[0] =
                        (bsize & 0xff000000)>>24;
                    tb.ms_data_10->block_descriptor.block_size[1] =
                        (bsize & 0x00ff0000)>>16;
                    tb.ms_data_10->block_descriptor.block_size[2] =
                        (bsize & 0x0000ff00)>>8;
                    tb.ms_data_10->block_descriptor.block_size[3] =
                        (bsize & 0x000000ff);

                tb.capacity_data_16->block_size[0] = (bsize & 0xff000000)>>24;
                tb.capacity_data_16->block_size[1] = (bsize & 0x00ff0000)>>16;
                tb.capacity_data_16->block_size[2] = (bsize & 0x0000ff00)>>8;
                tb.capacity_data_16->block_size[3] = (bsize & 0x000000ff);
                usb_fallback_capacity(bsize);

                uint16_t flags = htobe16((1<<12) | find_first_set_bit(block_size_mult));
                memcpy(tb.capacity_data_16->flags, &flags, sizeof(flags));

                tb.capacity_data_16->lowest_aligned_lba[0] = 0;
                tb.capacity_data_16->lowest_aligned_lba[1] = 1;

                send_command_result(tb.capacity_data_16,
                    MIN(sizeof(struct capacity_16), length));
            } else {
                send_command_failed_result();
                cur_sense_data.sense_key=SENSE_NOT_READY;
                cur_sense_data.asc=ASC_MEDIUM_NOT_PRESENT;
                cur_sense_data.ascq=0;
            }
            break;
        }
        case SCSI_READ_10:
            logf("scsi read10 %d",lun);
            if(!lun_present) {
                send_command_failed_result();
                cur_sense_data.sense_key=SENSE_NOT_READY;
                cur_sense_data.asc=ASC_MEDIUM_NOT_PRESENT;
                cur_sense_data.ascq=0;
                break;
            }
            cur_cmd.data[0] = tb.transfer_buffer;
            cur_cmd.data[1] = &tb.transfer_buffer[READ_BUFFER_SIZE];
            cur_cmd.data_select=0;
            cur_cmd.sector = block_size_mult *
                (cbw->command_block[2] << 24 |
                 cbw->command_block[3] << 16 |
                 cbw->command_block[4] << 8  |
                 cbw->command_block[5] );
            cur_cmd.count = block_size_mult *
                (cbw->command_block[7] << 8 |
                 cbw->command_block[8]);
            cur_cmd.block_size = block_size;

            logf("scsi read %llu %d", cur_cmd.sector, cur_cmd.count);

            if((cur_cmd.sector + cur_cmd.count) > block_count) {
                send_csw(UMS_STATUS_FAIL);
                cur_sense_data.sense_key=SENSE_ILLEGAL_REQUEST;
                cur_sense_data.asc=ASC_LBA_OUT_OF_RANGE;
                cur_sense_data.ascq=0;
            }
            else if(cur_cmd.count == 0) {
                answer_no_blocks(cbw);
            }
            else {
#ifdef USB_USE_RAMDISK
                memcpy(cur_cmd.data[cur_cmd.data_select],
                        ramdisk_buffer + cur_cmd.sector*cur_cmd.block_size,
                        MIN(READ_BUFFER_SIZE/cur_cmd.block_size,cur_cmd.count)*cur_cmd.block_size);
#else
                cur_cmd.last_result = storage_read_sectors(IF_MD(cur_cmd.lun,)
                        cur_cmd.sector,
                        MIN(READ_BUFFER_SIZE/cur_cmd.block_size, cur_cmd.count),
                        cur_cmd.data[cur_cmd.data_select]);
#endif
                send_and_read_next();
            }
            break;
#ifdef STORAGE_64BIT_SECTOR
        case SCSI_READ_16:
            logf("scsi read16 %d",lun);
            if(!lun_present) {
                send_command_failed_result();
                cur_sense_data.sense_key=SENSE_NOT_READY;
                cur_sense_data.asc=ASC_MEDIUM_NOT_PRESENT;
                cur_sense_data.ascq=0;
                break;
            }
            cur_cmd.data[0] = tb.transfer_buffer;
            cur_cmd.data[1] = &tb.transfer_buffer[READ_BUFFER_SIZE];
            cur_cmd.data_select=0;
            cur_cmd.sector = block_size_mult *
                 ((uint64_t)cbw->command_block[2] << 56 |
                 (uint64_t)cbw->command_block[3] << 48 |
                 (uint64_t)cbw->command_block[4] << 40 |
                 (uint64_t)cbw->command_block[5] << 32 |
                 (uint64_t)cbw->command_block[6] << 24 |
                 cbw->command_block[7] << 16 |
                 cbw->command_block[8] << 8  |
                 cbw->command_block[9]);
            cur_cmd.count = block_size_mult *
                (cbw->command_block[10] << 24 |
                 cbw->command_block[11] << 16 |
                 cbw->command_block[12] << 8 |
                 cbw->command_block[13]);
            cur_cmd.block_size = block_size;

            logf("scsi read %llu %d", cur_cmd.sector, cur_cmd.count);

            if((cur_cmd.sector + cur_cmd.count) > block_count) {
                send_csw(UMS_STATUS_FAIL);
                cur_sense_data.sense_key=SENSE_ILLEGAL_REQUEST;
                cur_sense_data.asc=ASC_LBA_OUT_OF_RANGE;
                cur_sense_data.ascq=0;
            }
            else if(cur_cmd.count == 0) {
                answer_no_blocks(cbw);
            }
            else {
#ifdef USB_USE_RAMDISK
                memcpy(cur_cmd.data[cur_cmd.data_select],
                        ramdisk_buffer + cur_cmd.sector*cur_cmd.block_size,
                        MIN(READ_BUFFER_SIZE/cur_cmd.block_size,cur_cmd.count)*cur_cmd.block_size);
#else
                cur_cmd.last_result = storage_read_sectors(IF_MD(cur_cmd.lun,)
                        cur_cmd.sector,
                        MIN(READ_BUFFER_SIZE/cur_cmd.block_size, cur_cmd.count),
                        cur_cmd.data[cur_cmd.data_select]);
#endif
                send_and_read_next();
            }
            break;
#endif
        case SCSI_WRITE_10:
            logf("scsi write10 %d",lun);
            if(!lun_present) {
                send_csw(UMS_STATUS_FAIL);
                cur_sense_data.sense_key=SENSE_NOT_READY;
                cur_sense_data.asc=ASC_MEDIUM_NOT_PRESENT;
                cur_sense_data.ascq=0;
                break;
            }
            if(LUN_READONLY(lun)) {
                send_csw(UMS_STATUS_FAIL);
                cur_sense_data.sense_key=SENSE_DATA_PROTECT;
                cur_sense_data.asc=ASC_WRITE_PROTECTED;
                cur_sense_data.ascq=0;
                break;
            }
            cur_cmd.data[0] = tb.transfer_buffer;
            cur_cmd.data[1] = &tb.transfer_buffer[WRITE_BUFFER_SIZE];
            cur_cmd.data_select=0;
            cur_cmd.sector = block_size_mult *
                (cbw->command_block[2] << 24 |
                 cbw->command_block[3] << 16 |
                 cbw->command_block[4] << 8  |
                 cbw->command_block[5] );
            cur_cmd.count = block_size_mult *
                (cbw->command_block[7] << 8 |
                 cbw->command_block[8]);
            cur_cmd.block_size = block_size;

            /* expect data */
            if((cur_cmd.sector + cur_cmd.count) > block_count) {
                send_csw(UMS_STATUS_FAIL);
                cur_sense_data.sense_key=SENSE_ILLEGAL_REQUEST;
                cur_sense_data.asc=ASC_LBA_OUT_OF_RANGE;
                cur_sense_data.ascq=0;
            }
            else if(cur_cmd.count == 0) {
                answer_no_blocks(cbw);
            }
            else {
#ifdef WRITE_BEHIND
                cur_cmd.force_unit_access = cbw->command_block[1] & 0x08;
                receive_block_data(write_slot(),
                        MIN(WRITE_BUFFER_SIZE, cur_cmd.count*cur_cmd.block_size));
#else
                receive_block_data(cur_cmd.data[0],
                        MIN(WRITE_BUFFER_SIZE, cur_cmd.count*cur_cmd.block_size));
#endif
            }
            break;
#ifdef STORAGE_64BIT_SECTOR
        case SCSI_WRITE_16:
            logf("scsi write16 %d",lun);
            if(!lun_present) {
                send_csw(UMS_STATUS_FAIL);
                cur_sense_data.sense_key=SENSE_NOT_READY;
                cur_sense_data.asc=ASC_MEDIUM_NOT_PRESENT;
                cur_sense_data.ascq=0;
                break;
            }
            if(LUN_READONLY(lun)) {
                send_csw(UMS_STATUS_FAIL);
                cur_sense_data.sense_key=SENSE_DATA_PROTECT;
                cur_sense_data.asc=ASC_WRITE_PROTECTED;
                cur_sense_data.ascq=0;
                break;
            }
            cur_cmd.data[0] = tb.transfer_buffer;
            cur_cmd.data[1] = &tb.transfer_buffer[WRITE_BUFFER_SIZE];
            cur_cmd.data_select=0;
            cur_cmd.sector = block_size_mult *
                ((uint64_t)cbw->command_block[2] << 56 |
                 (uint64_t)cbw->command_block[3] << 48 |
                 (uint64_t)cbw->command_block[4] << 40 |
                 (uint64_t)cbw->command_block[5] << 32 |
                 (uint64_t)cbw->command_block[6] << 24 |
                 cbw->command_block[7] << 16 |
                 cbw->command_block[8] << 8  |
                 cbw->command_block[9]);
            cur_cmd.count = block_size_mult *
                (cbw->command_block[10] << 24 |
                 cbw->command_block[11] << 16 |
                 cbw->command_block[12] << 8 |
                 cbw->command_block[13]);
            cur_cmd.block_size = block_size;

            /* expect data */
            if((cur_cmd.sector + cur_cmd.count) > block_count) {
                send_csw(UMS_STATUS_FAIL);
                cur_sense_data.sense_key=SENSE_ILLEGAL_REQUEST;
                cur_sense_data.asc=ASC_LBA_OUT_OF_RANGE;
                cur_sense_data.ascq=0;
            }
            else if(cur_cmd.count == 0) {
                answer_no_blocks(cbw);
            }
            else {
#ifdef WRITE_BEHIND
                cur_cmd.force_unit_access = cbw->command_block[1] & 0x08;
                receive_block_data(write_slot(),
                        MIN(WRITE_BUFFER_SIZE, cur_cmd.count*cur_cmd.block_size));
#else
                receive_block_data(cur_cmd.data[0],
                        MIN(WRITE_BUFFER_SIZE, cur_cmd.count*cur_cmd.block_size));
#endif
            }
            break;
#endif

#if CONFIG_RTC
        case SCSI_WRITE_BUFFER:
            if(cbw->command_block[1]==1 /* mode = vendor specific */
            && cbw->command_block[2]==0 /* buffer id = 0 */

            && cbw->command_block[3]==0x0c /* offset (3 bytes) */
            && cbw->command_block[4]==0
            && cbw->command_block[5]==0

            /* Some versions of itunes set the parameter list length to 0.
             * Technically it should be 0x0c, which is what libgpod sends */
            && cbw->command_block[6]==0 /* parameter list (3 bytes) */
            && cbw->command_block[7]==0
            && (cbw->command_block[8]==0 || cbw->command_block[8]==0x0c)

            && cbw->command_block[9]==0)
                receive_time();
            else
                reject_command(cbw);
            break;
#endif /* CONFIG_RTC */

#if (CONFIG_STORAGE & STORAGE_ATA)
    case SAT_ATA_PASSTHROUGH_12:
            if (cbw->command_block[1] == 0x08 &&
                cbw->command_block[2] == 0x0e &&
                cbw->command_block[4] == 0x01) {
                if (cbw->command_block[9] == 0xa1 ||
                    cbw->command_block[9] == 0xec) {
                    usb_storage_send_ata_identify();
                    break;
#ifdef HAVE_ATA_SMART
                } else if (cbw->command_block[9] == 0xb0) {
                    usb_storage_send_smart(cbw->command_block[3]);
                    break;
#endif
                }
            }
            send_csw(UMS_STATUS_FAIL);
            cur_sense_data.sense_key=SENSE_ILLEGAL_REQUEST;
            cur_sense_data.asc=ASC_INVALID_COMMAND;
            cur_sense_data.ascq=0;
            break;
    case SAT_ATA_PASSTHROUGH_16:
            if (cbw->command_block[1] == 0x08 &&
                cbw->command_block[2] == 0x0e &&
                cbw->command_block[6] == 0x01) {
                if (cbw->command_block[14] == 0xa1 ||
                    cbw->command_block[14] == 0xec) {
                    usb_storage_send_ata_identify();
                    break;
#ifdef HAVE_ATA_SMART
                } else if (cbw->command_block[14] == 0xb0) {
                    usb_storage_send_smart(cbw->command_block[4]);
                    break;
#endif
                }
            }
            send_csw(UMS_STATUS_FAIL);
            cur_sense_data.sense_key=SENSE_ILLEGAL_REQUEST;
            cur_sense_data.asc=ASC_INVALID_COMMAND;
            cur_sense_data.ascq=0;
            break;
#endif /* STORAGE_ATA */
        default:
            logf("scsi unknown cmd %x",cbw->command_block[0x0]);
            reject_command(cbw);
            break;
    }
}

/* SET_CONFIGURATION now precedes the storage handover. Keep the first
 * CBW pending until all Rockbox clients have acknowledged/unmounted. This
 * avoids falsely reporting an absent disk to a fast host and, importantly,
 * prevents READ/WRITE commands from racing Rockbox filesystem users. The
 * OUT endpoint is not rearmed until this CBW has received its CSW. */
static void handle_scsi(struct command_block_wrapper* cbw)
{
    if(!usb_exclusive_storage()) {
        state = WAITING_FOR_STORAGE;
        return;
    }
    handle_scsi_ready(cbw);
}

static void usb_storage_notify_event(intptr_t data)
{
    (void)data;
    if(!receiving_commands()) {
        if(usb_exclusive_storage())
            start_receiving_commands();
        return;
    }
    if(state == WAITING_FOR_STORAGE && usb_exclusive_storage())
        handle_scsi((struct command_block_wrapper*)cbw_buffer);
}

/* Count data only, never the CBW or CSW. A short result must report the
 * untransferred bytes instead of claiming that the whole request succeeded. */
static void account_data_transfer(int dir, int status, int length)
{
    bool data_in = state == SENDING_RESULT || state == SENDING_FAILED_RESULT ||
                   state == SENDING_BLOCKS;
    bool data_out = state == RECEIVING_BLOCKS;
#if CONFIG_RTC
    data_out |= state == RECEIVING_TIME;
#endif
    if(status == 0 && length > 0 &&
       ((data_in && dir == USB_DIR_IN) || (data_out && dir == USB_DIR_OUT)))
        cur_cmd.data_residue -= MIN(cur_cmd.data_residue, (unsigned int)length);
}

/* BOT cases Hi/Dn and Ho/Dn still have a data phase. Sending the CSW as
 * IN data makes the host wait for a second status that will never arrive. */
static void reject_command(const struct command_block_wrapper *cbw)
{
    cur_sense_data.sense_key = SENSE_ILLEGAL_REQUEST;
    cur_sense_data.asc = ASC_INVALID_COMMAND;
    cur_sense_data.ascq = 0;
    if(letoh32(cbw->data_transfer_length)) {
        bool in = (cbw->flags & USB_DIR_IN) != 0;
        /* Halt the data pipe first. The host clears it before reading CSW
         * (BOT 6.7.2 case 4 / 6.7.3 case 9). Queue CSW behind that halt. */
        usb_drv_stall(in ? EP_IN : EP_OUT, true, in);
    }
    send_csw(UMS_STATUS_FAIL);
}

/* A READ or WRITE of no blocks, which SCSI takes as no error: answered at
   once, a data phase the host meant halted as in reject_command(). Neither
   on to the disk, whose ATA command would take a count of 0 for 256 or
   65536 sectors, nor a receive or a send of nothing, where the host waits
   for the status. */
static void answer_no_blocks(const struct command_block_wrapper *cbw)
{
    if(cur_cmd.data_residue) {
        bool in = (cbw->flags & USB_DIR_IN) != 0;
        usb_drv_stall(in ? EP_IN : EP_OUT, true, in);
    }
#ifdef WRITE_BEHIND
    /* as at the end of a write with blocks: an earlier one that failed */
    send_csw(write_failed() ? UMS_STATUS_FAIL : UMS_STATUS_GOOD);
#else
    send_csw(UMS_STATUS_GOOD);
#endif
}

static void send_block_data(void *data,int size)
{
    usb_drv_send_nonblocking(EP_IN, data,size);
    state = SENDING_BLOCKS;
}

static void send_command_result(void *data,int size)
{
    usb_drv_send_nonblocking(EP_IN, data,size);
    state = SENDING_RESULT;
}

static void send_command_failed_result(void)
{
    usb_drv_send_nonblocking(EP_IN, NULL, 0);
    state = SENDING_FAILED_RESULT;
}

#if CONFIG_RTC
static void receive_time(void)
{
    usb_drv_recv_nonblocking(EP_OUT, tb.transfer_buffer, 12);
    state = RECEIVING_TIME;
}
#endif /* CONFIG_RTC */

static void receive_block_data(void *data,int size)
{
    usb_drv_recv_nonblocking(EP_OUT, data, size);
    state = RECEIVING_BLOCKS;
}

static void send_csw(int status)
{
    /* the plain drive's commands, counted for the accessory log */
    usb_fallback_scsi(cur_cmd.cur_cmd, status == UMS_STATUS_GOOD);
    csw_buffer->signature = htole32(CSW_SIGNATURE);
    csw_buffer->tag = cur_cmd.tag;
    csw_buffer->data_residue = htole32(cur_cmd.data_residue);
    csw_buffer->status = status;

    usb_drv_send_nonblocking(EP_IN, csw_buffer,
            sizeof(struct command_status_wrapper));
    state = WAITING_FOR_CSW_COMPLETION_OR_COMMAND;
    //logf("CSW: %X",status);
    /* Already start waiting for the next command */
    usb_drv_recv_nonblocking(EP_OUT, cbw_buffer, MAX_CBW_SIZE);
    /* The next completed transfer will be either the CSW one
     * or the new command */

    if(status == UMS_STATUS_GOOD) {
        cur_sense_data.sense_key=0;
        cur_sense_data.information=0;
        cur_sense_data.info_valid=false;
        cur_sense_data.deferred=false;
        cur_sense_data.asc=0;
        cur_sense_data.ascq=0;
    }
}

#if defined(USB_IPOD_IDENTITY) && !defined(BOOTLOADER)
/* Apple's firmware describes the iPod in XML, which a computer reads as
   pages of vital product data: 0xc0 lists the pages, from 0xc2 on, and each
   holds the next part. The description Apple's firmware gave is kept on the
   disk, and given the same way. */
#define IPOD_XML_FILE       "/iPod_Control/Device/SysInfoExtended"
#define IPOD_XML_PAGE       0xf8 /* bytes of XML in a page */
#define IPOD_XML_FIRST_PAGE 0xc2
#define IPOD_XML_PAGES      (0x100 - IPOD_XML_FIRST_PAGE)

static char ipod_xml[IPOD_XML_PAGE * IPOD_XML_PAGES + 1];
static int ipod_xml_size;
static char ipod_revision[5] = "1.62";

#if defined(IPOD_VIDEO) || defined(IPOD_COLOR)
#ifdef IPOD_VIDEO
#include "ipod_sysinfo_5g.h"
#else
#include "ipod_sysinfo_photo.h"
#include "hwcompat.h"
#endif

/* Apple's SysCfg in the flash: "SCfg", the number of entries at 0x14, and
   from 0x18 entries of a tag and 16 bytes, all little-endian, so the tags
   read backwards */
#ifdef IPOD_VIDEO
#define IPOD_SYSCFG ((const unsigned char *)0x20004000)
#else
/* the iPod photo's: its hardware revision is at 0x84 of it (hwcompat.h) */
#define IPOD_SYSCFG ((const unsigned char *)0x20002000)
#endif

static const unsigned char *syscfg_entry(const unsigned char *cfg,
                                         const char *tag)
{
    if(memcmp(cfg, "gfCS", 4))
        return NULL;
    uint32_t count = cfg[0x14] | cfg[0x15] << 8 | cfg[0x16] << 16
                   | (uint32_t)cfg[0x17] << 24;
    for(uint32_t i = 0; i < count && i < 32; i++) {
        const unsigned char *e = cfg + 0x18 + i * 20;
        if(!memcmp(e, tag, 4))
            return e + 4;
    }
    return NULL;
}

bool usb_storage_ipod_syscfg_text(const char *tag, char *text, size_t size)
{
    /* the tag's characters last to first, as the flash holds them */
    const char backwards[4] = { tag[3], tag[2], tag[1], tag[0] };
    const unsigned char *e = syscfg_entry(IPOD_SYSCFG, backwards);
    size_t n = 0;
    if(!e || size == 0)
        return false;
    while(n < 16 && n + 1 < size && e[n] > ' ' && e[n] < 0x7f) {
        text[n] = e[n];
        n++;
    }
    text[n] = '\0';
    return n > 0;
}

#ifdef IPOD_COLOR
/* The FireWire GUID, as Apple's flash makes it of "FwId" (code at 0xee2c of
   an iPod Video's flash, which has both forms): where its fourth byte is 0,
   as on the iPod photo, its first three are the GUID's low 24 bits, under
   Apple's 0x000A270002; otherwise the eight from its fifth on are the whole
   GUID, as on the iPod Video. False when that isn't Apple's, or is blank. */
static bool ipod_guid(const unsigned char *fw, uint32_t *high, uint32_t *low)
{
    if(fw[3] == 0) {
        *low = fw[0] | fw[1] << 8 | (uint32_t)fw[2] << 16;
        if(*low == 0 || *low == 0xffffff)
            return false;
        *low |= 0x02000000;
        *high = 0x000a2700;
        return true;
    }
    *low = fw[4] | fw[5] << 8 | fw[6] << 16 | (uint32_t)fw[7] << 24;
    *high = fw[8] | fw[9] << 8 | fw[10] << 16 | (uint32_t)fw[11] << 24;
    return (*high & 0xffffff00) == 0x000a2700
        && *low != 0 && *low != 0xffffffff;
}

/* The USB serial number as Apple's disk mode gives it on the iPod photo:
   "000000" and the GUID's low 24 bits where the flash keeps only those
   (Finder takes 0x000A270002 for the rest), else the whole GUID's 16 hex
   digits. Into serial[17]; false without a GUID, and then the computer gets
   Apple's disk mode, never a serial number of zeros. */
bool usb_storage_ipod_serial(char *serial)
{
    const unsigned char *fw = syscfg_entry(IPOD_SYSCFG, "dIwF");
    uint32_t high, low;
    if(!fw || !ipod_guid(fw, &high, &low))
        return false;
    if(fw[3] == 0)
        snprintf(serial, 17, "000000%06lX", (unsigned long)(low & 0xffffff));
    else
        snprintf(serial, 17, "%08lX%08lX", (unsigned long)high,
                 (unsigned long)low);
    return true;
}
#endif /* IPOD_COLOR */

/* Without the file Apple's firmware gave, as on an iPod RockWheel was put on
   from scratch: the description of a 5.5G with this iPod's own serial
   number, FireWire GUID and RAM, which is all that differs between them.
   On the iPod photo, of an iPod photo with its serial number and FireWire
   GUID, and the updater family Apple's firmware gives its revision. */
static bool make_ipod_xml(const unsigned char *cfg, int ram_mb)
{
    const unsigned char *sn = syscfg_entry(cfg, "mNrS");
    const unsigned char *fw = syscfg_entry(cfg, "dIwF");
    if(!sn || !fw)
        return false;

    char serial[17], guid[17], ram[8];
    int i;
    for(i = 0; i < 16 && sn[i] > ' ' && sn[i] < 0x7f; i++)
        serial[i] = sn[i];
    serial[i] = '\0';
    if(i == 0)
        return false;
#ifdef IPOD_COLOR
    /* the GUID the USB serial number is made of */
    uint32_t high, low;
    if(!ipod_guid(fw, &high, &low))
        return false;
    snprintf(guid, sizeof(guid), "%08lX%08lX", (unsigned long)high,
             (unsigned long)low);
#else
    /* as the USB serial, from the same two words */
    snprintf(guid, sizeof(guid), "%08lX%08lX",
             (unsigned long)(fw[8] | fw[9] << 8 | fw[10] << 16
                             | (uint32_t)fw[11] << 24),
             (unsigned long)(fw[4] | fw[5] << 8 | fw[6] << 16
                             | (uint32_t)fw[7] << 24));
#endif
    snprintf(ram, sizeof(ram), "%d", ram_mb);
#ifdef IPOD_COLOR
    /* from revision 0x60004 on, as Apple's firmware 1.2.1 has it */
    const char *updater = IPOD_HW_REVISION >= 0x60004 ? "11" : "5";
#endif

    const char *t = ipod_xml_template;
    int n = 0;
    while(*t && n < (int)sizeof(ipod_xml) - 1) {
        const char *value = NULL;
        if(*t == '@') {
            if(!strncmp(t, "@SERIAL@", 8))
                value = serial, t += 8;
            else if(!strncmp(t, "@GUID@", 6))
                value = guid, t += 6;
            else if(!strncmp(t, "@RAM@", 5))
                value = ram, t += 5;
#ifdef IPOD_COLOR
            else if(!strncmp(t, "@UPDATER@", 9))
                value = updater, t += 9;
#endif
        }
        if(value)
            while(*value && n < (int)sizeof(ipod_xml) - 1)
                ipod_xml[n++] = *value++;
        else
            ipod_xml[n++] = *t++;
    }
    ipod_xml_size = n;
    ipod_xml[n] = '\0';
    return true;
}

#ifdef IPOD_COLOR
/* Whether the description read from the file is this iPod's: its
   FireWireGUID the one the USB serial number is made of. Another iPod's,
   copied or restored from a backup, would have Finder hang at Loading. */
static bool ipod_xml_is_ours(void)
{
    static const char key[] = "<key>FireWireGUID</key>";
    const unsigned char *fw = syscfg_entry(IPOD_SYSCFG, "dIwF");
    uint32_t high, low;
    char guid[17];
    if(!fw || !ipod_guid(fw, &high, &low))
        return false;
    snprintf(guid, sizeof(guid), "%08lX%08lX", (unsigned long)high,
             (unsigned long)low);
    const char *v = strstr(ipod_xml, key);
    if(!v)
        return false;
    v += sizeof(key) - 1;
    while(*v == ' ' || *v == '\t' || *v == '\r' || *v == '\n')
        v++;
    if(strncmp(v, "<string>", 8))
        return false;
    v += 8;
    return !strncasecmp(v, guid, 16) && v[16] == '<';
}

/* The list after key in ipod_xml, from past its
   <array> (*from) to its </array> (returned), with no list inside it; NULL
   for any other shape */
static const char *ipod_xml_list(const char *key, const char **from)
{
    const char *p = strstr(ipod_xml, key);
    if(!p)
        return NULL;
    p += strlen(key);
    while(*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')
        p++;
    if(strncmp(p, "<array>", 7))
        return NULL;
    p += 7;
    const char *close = strstr(p, "</array>");
    const char *inner = strstr(p, "<array");
    if(!close || (inner && inner < close))
        return NULL;
    *from = p;
    return close;
}

/* The full-screen photo format 1013 in the AlbumArt list of the
   description, as ImageSpecifications has it, byte for byte, at the list's
   end, as the built-in one has it (ipod_sysinfo_photo.h): for a file read
   from the disk, in memory only, the file left as it is. A list that has
   it already, one of another shape, or no room, and it is as it was. */
static void ipod_xml_add_cover_format(void)
{
    static const char key[] = "<key>1013</key>";
    const char *from, *at, *to, *p;
    at = ipod_xml_list("<key>AlbumArt</key>", &from);
    if(!at)
        return;
    p = strstr(from, key);
    if(p && p < at)
        return;
    p = strstr(from, "<integer>1013</integer>");
    if(p && p < at)
        return;
    to = ipod_xml_list("<key>ImageSpecifications</key>", &from);
    if(!to)
        return;
    const char *entry = strstr(from, key);
    if(!entry || entry > to)
        return;
    p = entry + sizeof(key) - 1;
    while(*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')
        p++;
    if(strncmp(p, "<dict>", 6))
        return;
    const char *close = strstr(p + 6, "</dict>");
    const char *inner = strstr(p + 6, "<dict");
    if(!close || close > to || (inner && inner < close))
        return;
    /* with the space after it, up to the next entry or the list's end */
    close += 7;
    while(close < to && (*close == ' ' || *close == '\t' || *close == '\r'
                         || *close == '\n'))
        close++;
    const int len = close - entry;
    const int at_off = at - ipod_xml;
    int entry_off = entry - ipod_xml;
    if(ipod_xml_size + len > (int)sizeof(ipod_xml) - 1
       || (entry_off < at_off && entry_off + len > at_off))
        return;
    memmove(ipod_xml + at_off + len, ipod_xml + at_off,
            ipod_xml_size - at_off + 1);
    if(entry_off >= at_off)
        entry_off += len;
    memcpy(ipod_xml + at_off, ipod_xml + entry_off, len);
    ipod_xml_size += len;
}
#endif
#endif /* IPOD_VIDEO || IPOD_COLOR */

bool usb_storage_load_ipod_xml(void)
{
#ifdef IPOD_COLOR
    /* Finder takes no iPod whose USB serial number disagrees with its
       description's GUID: without a GUID, file or not, Apple's disk mode */
    char usb_serial[17];
    if(!usb_storage_ipod_serial(usb_serial))
        return false;
#endif
    int fd = open(IPOD_XML_FILE, O_RDONLY);
    if(fd < 0) {
#ifdef IPOD_VIDEO
        if(!make_ipod_xml(IPOD_SYSCFG, probed_ramsize))
#elif defined(IPOD_COLOR)
        if(!make_ipod_xml(IPOD_SYSCFG, 0)) /* its description has no RAM */
#endif
            return false;
    }
    else {
        ssize_t n = read(fd, ipod_xml, sizeof(ipod_xml) - 1);
        close(fd);
        ipod_xml_size = n > 0 ? n : 0;
        ipod_xml[ipod_xml_size] = '\0';
#ifdef IPOD_COLOR
        /* another iPod's file: this one's own description instead */
        if(!ipod_xml_is_ours() && !make_ipod_xml(IPOD_SYSCFG, 0))
            return false;
        ipod_xml_add_cover_format();
#endif
    }


    /* the revision in INQUIRY is the description's FireWireVersion */
    char *v = strstr(ipod_xml, "<key>FireWireVersion</key>");
    if(v && (v = strstr(v, "<string>")) != NULL) {
        v += 8;
        int i;
        for(i = 0; i < 4 && v[i] && v[i] != '<'; i++)
            ipod_revision[i] = v[i];
        ipod_revision[i] = '\0';
    }
    return ipod_xml_size > 0;
}

/* a page of vital product data into tb.transfer_buffer: its size, or -1
   when there is no such page */
static int fill_ipod_vpd(int page)
{
    unsigned char *p = tb.transfer_buffer;
    int pages = (ipod_xml_size + IPOD_XML_PAGE - 1) / IPOD_XML_PAGE;
    int n = 0;

    /* USB Drive's plain drive (usb_fallback.h) describes no iPod: its list
       of pages, which names itself alone */
    if(usb_fallback_plain()) {
        if(page != 0x00)
            return -1;
        p[4 + n++] = 0x00;
    }
    else if(page == 0x00 || page == 0xc0) {
        /* the pages there are: all of them, or those of the XML */
        if(page == 0x00) {
            p[4 + n++] = 0x00;
            p[4 + n++] = 0xc0;
        }
        for(int i = 0; i < pages; i++)
            p[4 + n++] = IPOD_XML_FIRST_PAGE + i;
    }
    else if(page >= IPOD_XML_FIRST_PAGE && page < IPOD_XML_FIRST_PAGE + pages) {
        int offset = (page - IPOD_XML_FIRST_PAGE) * IPOD_XML_PAGE;
        n = MIN(IPOD_XML_PAGE, ipod_xml_size - offset);
        memcpy(p + 4, ipod_xml + offset, n);
    }
    else
        return -1;

    p[0] = DIRECT_ACCESS_DEVICE;
    p[1] = page;
    p[2] = 0;
    p[3] = n;
    return 4 + n;
}
#endif /* USB_IPOD_IDENTITY && !BOOTLOADER */

static void copy_padded(char *dest, char *src, int len)
{
    for (int i = 0; i < len; i++) {
        if (src[i] == '\0') {
            memset(&dest[i], ' ', len - i);
            return;
        }
        dest[i] = src[i];
    }
}

/* build SCSI INQUIRY */
static void fill_inquiry(IF_MD_NONVOID(int lun))
{
    struct storage_info info;
    memset(tb.inquiry, 0, sizeof(struct inquiry_data));
    storage_get_info(lun,&info);
#if defined(USB_IPOD_IDENTITY) && !defined(BOOTLOADER)
    (void)info;
    if(usb_fallback_plain()) {
        /* USB Drive's plain drive (usb_fallback.h): Rockbox's name and
           RockWheel's, never Apple's */
        copy_padded(tb.inquiry->VendorId,"Rockbox",sizeof(tb.inquiry->VendorId));
        copy_padded(tb.inquiry->ProductId,"RockWheel Drive",sizeof(tb.inquiry->ProductId));
        copy_padded(tb.inquiry->ProductRevisionLevel,"1.00",sizeof(tb.inquiry->ProductRevisionLevel));
    }
    else {
        /* the names Apple's firmware gives, not the disk's */
        copy_padded(tb.inquiry->VendorId,"Apple",sizeof(tb.inquiry->VendorId));
        copy_padded(tb.inquiry->ProductId,"iPod",sizeof(tb.inquiry->ProductId));
        copy_padded(tb.inquiry->ProductRevisionLevel,ipod_revision,sizeof(tb.inquiry->ProductRevisionLevel));
    }
#else
    copy_padded(tb.inquiry->VendorId,info.vendor,sizeof(tb.inquiry->VendorId));
    copy_padded(tb.inquiry->ProductId,info.product,sizeof(tb.inquiry->ProductId));
    copy_padded(tb.inquiry->ProductRevisionLevel,info.revision,sizeof(tb.inquiry->ProductRevisionLevel));
#endif

    tb.inquiry->DeviceType = DIRECT_ACCESS_DEVICE;
    tb.inquiry->AdditionalLength = 0x1f;
//    memset(tb.inquiry->Reserved, 0, sizeof(tb.inquiry->Reserved)); // Redundant
    tb.inquiry->Versions = 4; /* SPC-2 */
    tb.inquiry->Format = 2; /* SPC-2/3 inquiry format */

    tb.inquiry->DeviceTypeModifier = DEVICE_REMOVABLE;
}

struct usb_class_driver usb_cdrv_storage = {
    .needs_exclusive_storage = true,
    .needs_cpu_boost = true,
    .config = 1,
    .ep_allocs_size = ARRAYLEN(ep_allocs),
    .ep_allocs = ep_allocs,
    .set_first_interface = usb_storage_set_first_interface,
    .get_config_descriptor = usb_storage_get_config_descriptor,
    .init_connection = usb_storage_init_connection,
    .init = usb_storage_init,
    .disconnect = usb_storage_disconnect,
    .transfer_complete = usb_storage_transfer_complete,
    .control_request = usb_storage_control_request,
    .notify_event = usb_storage_notify_event,
#ifdef HAVE_HOTSWAP
    .notify_hotswap = usb_storage_notify_hotswap,
#endif
};
