# Review: hardware-drivers (`HW`)

Agent: hardware-drivers, Phase 1, 2026-12-14, branch `ipod6g` (`4eb74aa285`).
Scope: `firmware/target/arm/s5l8702/**`, `s5l87xx.h`, `mmu-arm.S`, `system-arm*.c`,
`crt0.S`/`app.lds`, and the common drivers they call (ATA common code, `storage.c`,
`fat.c` transfer path, `usb-designware.c`, `usb_core.c`, `usb_storage.c`, `pcm*.c`,
`backlight.c`, `powermgmt.c`, `button-clickwheel.c`, `lcd-16bit.c` hooks).

Method: code reading and call-chain tracing against the `ipod6g` config; symbol addresses
and sizes checked in `build-review-ipod6g/rockbox.elf` with `arm-elf-eabi-nm -n -S`.
Device facts taken from `../device-logs-2026-12-0*/` and the code: the card reports **512-byte
logical ATA sectors**, and the volume's BPB has 4096 bytes per sector. The boot line
"122210 sectors in 478 reads" for the FAT of 15.6 M clusters means 128 entries, i.e. 512
bytes, per sector, at 256 sectors per read. `disk_mount()` found the partition at
`pinfo.start * 8` (`disk_sector_multiplier = 8`) and calls `ata_set_phys_sector_mult(8)`.
`fat.c` and `file.c` work in the storage's 512-byte units (`fat_bpb->sector_size = 512`,
the BPB values multiplied by `secmult = 8`). USB works in 4096-byte host blocks
(`block_size_mult = 8`). LBA48 is in use, because 512 GB / 512 B > 2^28. Consequence: every
`fat.c` write that is not a whole aligned 4 KB block goes through `ata-common.c`'s
read-modify-write (see the section answering the coordinator's question).

The list of what was checked and found fine is at the end.

## Findings

### HW-01: The FAT bounce buffer is shared by concurrent unaligned transfers without a lock (wrong data read or written)

- **Area:** hw
- **File:** firmware/common/fat.c:283-299 (buffer), firmware/common/fat.c:3140-3165 (`transfer()`); firmware/export/config/ipod6g.h:15 (`STORAGE_NEEDS_BOUNCE_BUFFER`); firmware/common/file.c:1033-1090 (`read()`/`write()` both take the global lock as READER); firmware/kernel/mutex.c `mutex_unlock()` (switches to a higher-priority waiter)
- **Severity:** medium (mechanism certain; precondition: two threads in unaligned whole-sector `read()`/`write()` on the card at the same time. I found the users on each side, see Evidence, but could not prove that two of them overlap in normal use. If Phase 2 finds such a pair, this is critical.)
- **Scenario:** Of the two RockWheel targets, only `ipod6g` sets `STORAGE_NEEDS_BOUNCE_BUFFER`; its DMA ATA driver needs 32-byte-aligned buffers (`commit_discard_dcache()` before the DMA, nothing after). A whole-sector run (512 bytes, the unit `fat.c` works in here) whose buffer is not 32-byte aligned goes through `fat_bounce_buffers[0]` (40 KB, one per volume). Nothing serializes users of that buffer:
  1. `rbfs_read()` and `rbfs_write()` both use `GET_FILESTR(READER, …)`, so two threads can be inside `fat_readwrite()` -> `transfer()` at once (the mrsw lock admits several readers).
  2. Write case: thread A (e.g. the tagcache thread flushing `tagfile_wbuf`, an 8 KB buffer at 0x082932e0 whose whole-sector part starts at `tagfile_wbuf + head`, with `head` the bytes that complete the current sector, so almost never 32-aligned) copies into the bounce buffer, calls `storage_write_sectors()`, and blocks in `semaphore_wait(&ata_wakeup)` while the ATA DMA reads the bounce buffer. Thread B starts its own unaligned whole-sector write, for example the UI thread's `write(pix, pixels, BIG_BYTES)` (library_playlists.c:3515, 7200 bytes from `static fb_data big[]` at 0x082ccf14, which is only 4-byte aligned). `memcpy(xfer_buf, buf, …)` at fat.c:3147 runs **before** B takes `ata_mutex`, so it overwrites the bounce buffer while A's DMA is still reading it. The ARM926 D-cache is read-allocate, so most of B's stores go straight to SDRAM, and A's sectors reach the card partly with B's data. The result is a silently corrupted file on the card: a tag file / database, a cover cache or a playlist index.
  3. Read case: A (lower priority) reads into the bounce buffer. At `mutex_unlock(&ata_mutex)` a higher-priority waiter B is switched in at once (`THREAD_SWITCH` in `mutex_unlock()`), DMAs its own sectors into the same bounce buffer (after `commit_discard_dcache()`) and returns. When A resumes, `memcpy(buf, xfer_buf, …)` at fat.c:3153 copies B's sectors. A gets wrong data, and if A was reading to modify and write back, the corruption reaches the card.
- **Evidence:** fat.c:3140-3165 has no lock around the bounce buffer, and `transfer()` (fat.c:3112) is called without any fat-level mutex (`grep mutex firmware/common/fat.c`: none). Mainline fixed exactly this with `f6e8606c6f` ("fat: use single bounce buffer for all drives"), which adds `fat_bounce_mutex` around the copy and the transfer. PORTING.md declined `f6e8606c6f` only because it "trifft RockWheels stark umgebautes fat.c", not for lack of a failure scenario. This race is the new scenario. RockWheel does far more concurrent file I/O than stock Rockbox: covers and playlist tags made during idle on the UI thread, library check and commit on the tagcache thread after every USB disconnect, playback buffering. Most RockWheel buffers use `STORAGE_ALIGN_BUFFER`. These unaligned users go through the bounce buffer:
  - tagcache thread: `tagcache.c` `tagfile_wbuf` writes (8 KB, written from `tagfile_wbuf + head`).
  - UI thread: `library_playlists.c` cover pixels, both the 7200-byte writes from `big` (4-byte aligned) at :3515 and the reads into `ALIGN_UP(pool, 8)` at :3672.
  - plugins: `read()`/`write()` on plugin buffers.

  `lp_covers_all()` runs after the tagcache import has finished (root_menu.c:2946), so that pair does not overlap. The pairs that remain are the UI thread's playlist covers made while idle, overlapping a background tagcache write or a plugin's I/O. Playback audio (buffering.c aligns offset against address) and FLAC metadata (reads of 260 bytes or less) do not use the bounce buffer. Because the I/O unit is 512 bytes here, not 4 KB, every unaligned `read()`/`write()` of 512 bytes or more that covers a whole sector takes this path.
- **Proposal:** Take only the locking part of `f6e8606c6f`: a `static struct mutex fat_bounce_mutex` (initialised in `fat_init()`) held from before the `memcpy` into the bounce buffer until after the `memcpy` out of it, per loop iteration. Lock order bounce -> `ata_mutex` is new and nothing takes it the other way round. The risk is small (about 10 lines, no change to buffer size or layout). `ipodvideo` is not affected because it has no `STORAGE_NEEDS_BOUNCE_BUFFER` and the code is inside that `#ifdef`, so it stays byte-identical.
- **Status:** open

### HW-02: Shutdown below 3500 mV with the card powered: keep-power never ends, so the power-off waits for the 20 s forced cut

- **Area:** hw
- **File:** firmware/target/arm/s5l8702/ipod6g/storage_ata-6g.c:582-586 (`ata_keeps_power()`), :1081-1087 (`ata_spindown()`), :1317-1360 (`ata_event()`); firmware/powermgmt.c:1449-1468 (`shutdown_hw()`); firmware/backlight.c:620-627 and :855-866 (`SYS_POWEROFF` locks the light on), :773-774 (no timeouts while locked); apps/misc.c:560-660 (`clean_shutdown()`)
- **Severity:** medium
- **Scenario (deterministic):** The battery is below `battery_level_disksafe` (3500 mV) and the card is powered when the shutdown begins. Two common ways: (a) the user powers off by holding Play with the screen lit, at a low battery; (b) the battery crosses `battery_level_shutoff` (3300 mV) while the user is using the iPod, which forces a shutdown. With `HAVE_RW_ATA_FLASH_KEEPS_POWER` a lit screen means a powered card, either kept or woken by `Q_STORAGE_WAKE_AHEAD` when the light came on. Then:
  1. `SYS_POWEROFF` makes the backlight thread set `locked = true` and, because `show_shutdown_message` defaults to on, run `backlight_update_state()`. That sets `backlight_timer > 0`, and while locked `SYS_TIMEOUT` is never handled, so `is_backlight_on(true)` stays true until power is cut.
  2. In `clean_shutdown()`, `battery_level_safe()` is false, so `shutdown_hw()` skips `storage_spindown(1)` ("do not save on critical battery"). `ata_sleep_asked`, the fix from `a1d5e22f8b` for the 20 s power-off, is never set.
  3. `ata_keeps_power()` stays true. The idle `Q_STORAGE_SLEEPNOW` only flushes and sets `ata_kept`, and every later `Q_STORAGE_TICK` reports the disk active.
  4. `shutdown_hw()` spins in `while (storage_disk_is_active()) sleep(HZ/10);` until `shutdown_timeout` (20 s) runs out and `power_thread_step()` calls `power_off()`, with the card still powered and no STANDBY IMMEDIATE.

  Result: such a shutdown takes 20 s with the backlight lit and the card powered, on a cell at or below its cut-off voltage. That is extra drain at the worst moment. Before the port, the card slept after the remaining spindown time (at least 3 s).
- **Race-dependent variants (lower confidence):** (c) Battery empty while music plays with the screen dark, so the card is off. `SYS_POWEROFF` lights the screen, and `backlight_update_state()` posts `storage_wake_ahead()`. `ata_powered` only becomes true at the end of `ata_power_up()` (about 340 ms of `sleep()`). The battery-empty path in `clean_shutdown()` does little before `shutdown_hw()`'s loop (`audio_stop()`, `audiohw_close()`, the `classic_power_empty_screen()` draw), so it may see the card still off and power off at once, or see it on and wait 20 s. (d) The same race at a safe battery when nothing in `system_flush()` touches the disk: `shutdown_hw()`'s `if (storage_disk_is_active()) storage_spindown(1);` can run during the power-up and skip the `spindown(1)`.
- **Evidence:** Code path as quoted. `battery_level_disksafe = 3500` and `battery_level_shutoff = 3300` (powermgmt-6g.c:28-30). `show_shutdown_message` defaults to true (settings_list.c:2925). The fix in PORTING.md ("Ein Schlaf-Timer unter dem Minimum der Einstellung … hebt das Versorgt-Halten jetzt auf") depends on `storage_spindown(1)`, which this path does not call.
- **Proposal:** End keep-power with any shutdown, not only with a short spindown. Option A: `ata_keeps_power()` also returns false once a shutdown is pending, through a hook from `sys_shutdown_common()`. Option B: under `#ifdef HAVE_RW_ATA_FLASH_KEEPS_POWER`, `shutdown_hw()` calls `storage_spindown(1)` unconditionally and before the `storage_disk_is_active()` test, which also covers variant (d). Also consider not posting `storage_wake_ahead()` from `backlight_update_state()` when the light is being locked for a power-off, which closes (c). Low risk. `ipodvideo` is not affected if guarded by `HAVE_RW_ATA_FLASH_KEEPS_POWER`.
- **Status:** open

### HW-03: Keep-power marks the card "flushed" whatever the flush returned (no retry while lit), and the power cut after it rests on an unchecked 1 s flush

- **Area:** hw (the RockWheel-specific part is the `HAVE_RW_ATA_FLASH_KEEPS_POWER` branch. The underlying driver flaw is fixed in mainline `94313491ab`, which is not on the branch, and upstream-fixes may list that part.)
- **File:** firmware/target/arm/s5l8702/ipod6g/storage_ata-6g.c:1090-1167 (`ata_flush_cache()`, `ata_flush()`, `ata_sleepnow()`), :1333-1342 (the `HAVE_RW_ATA_FLASH_KEEPS_POWER` branch of `Q_STORAGE_SLEEPNOW`); firmware/usbstack/usb_storage.c `flush_drive()`
- **Severity:** medium (data loss on the card, but only with a card that takes over 1 s to write back its cache; not seen in the 1.31 GB write-behind test in PORTING.md)
- **Scenario:** RockWheel part: when the idle timeout fires with the screen lit, the keep-power branch of `Q_STORAGE_SLEEPNOW` (storage_ata-6g.c:1333-1342) calls `ata_flush_cache()`. That function returns `void` and waits at most `ata_wait_for_rdy(1000000)`, whose result is discarded. The branch then sets `ata_kept = true` regardless. From then on `Q_STORAGE_TICK` reports the disk active and no flush is retried for as long as the screen stays lit. When the screen goes dark, `ata_sleepnow()` does one more unchecked 1 s flush and STANDBY IMMEDIATE, then `ata_power_down()` cuts the card's supply through the PMU.
  Concrete case: a large copy over USB with write-behind (about 9 MB/s into the iFlash microSD) leaves the card busy with garbage collection for more than 1 s. The host's SYNCHRONIZE CACHE goes through `flush_drive()` -> `ata_flush()`, which times out silently and reports success. After the host ejects, the idle flush also times out silently, and the card's power is cut when the screen goes dark while its cache is still being written back. Data the host was told was safe is lost or the file system is torn. The same applies to the normal shutdown path and to HW-02's forced power-off.
- **Evidence:** `ata_flush_cache()` returns `void`, and its `ata_wait_for_rdy(1000000)` results are discarded (storage_ata-6g.c:1115-1118). `ata_sleepnow()` powers down unconditionally (`if (ceata || ata_disk_can_sleep() || canflush) ata_power_down();`). Mainline `94313491ab` ("ipod6g: don't cut drive power before the cache flush completes", 2026-10-26) cites filesystem corruption from exactly this and keeps the drive powered when the flush fails. The two ATA timeout backports from 2026-11-26 cite "silent data loss with some SD card adapters … under sustained write loads".
- **Proposal:** Cherry-pick `94313491ab`: 3 s flush/standby timeouts, `ata_flush_cache()` returns an error, and `ata_sleepnow()` keeps power and calls `ata_set_active()` on failure. Then make the keep-power branch set `ata_kept` only when `ata_flush_cache()` returned 0, and otherwise call `ata_set_active()` so the flush is retried after the next idle period. Expect a conflict in `ata_event()` and `ata_spindown()` because of the RockWheel hunks. The risk is low, and `ipodvideo` is not affected (the file is `ipod6g`-only).
- **Status:** open

### HW-04: USB bulk-only reset during a write's data phase is only handled for the ARC controller; on DesignWare the armed receive and its write-behind slot are left behind

- **Area:** hw
- **File:** firmware/usbstack/usb_storage.c:1043-1075 (`USB_BULK_RESET_REQUEST`), :1753-1756 (`write_slot()`), :766-830 (`RECEIVING_BLOCKS`)
- **Severity:** low
- **Scenario:** A host gives up on a WRITE(10) during its data phase and sends a Bulk-Only Mass Storage Reset. This can happen when a failing card makes the writer thread retry for longer than the host's command timeout while the USB thread waits in `write_slot()`. On the iPod 6G the reset handler takes the `#else` (non-ARC) branch, which only sets `state = WAITING_FOR_COMMAND`:
  1. The OUT endpoint is still armed with the 24 KB receive into a write slot.
  2. The slot taken by `write_slot()` is not returned. The ARC branch does `semaphore_release(&slots_free)`.
  3. The host's next CBW (31 bytes) completes that receive. `handle_scsi()` then parses the old CBW in `cbw_buffer`, whose signature was cleared, so it stalls both endpoints, and no CBW receive is armed any more.
  4. Every reset recovery the host attempts fails the same way, until it escalates to a port reset. The port reset leads to `usb_storage_init_connection()`, which re-arms the receive and re-initialises the slots.

  The disk is not written with garbage (the stray CBW never reaches `queue_write()`). The cost is an extra failed recovery cycle, and a host that does not escalate to a port reset sees the drive hang.
- **Evidence:** `git blame`: the ARC branch is RockWheel's (`af3c4ead01`), and the `#else` branch is Rockbox's (`e2ee665cce`), which re-arms only in `WAITING_FOR_STORAGE`. Write-behind was never run on DesignWare before this port (PORTING.md "Größte Risiken" 2/3).
- **Proposal:** In the non-ARC branch, when `state == RECEIVING_BLOCKS` (or `SENDING_*`), flush the endpoints with the DesignWare equivalent of `usb_drv_reset_endpoint()`, release the slot under `WRITE_BEHIND`, and re-arm `usb_drv_recv_nonblocking(EP_OUT, cbw_buffer, MAX_CBW_SIZE)`. This needs testing with a host-side reset (for example `sg_reset`/libusb on the Mac). Low priority. `ipodvideo` (ARC branch) is not affected.
- **Status:** open

## Checked and found fine (or not a finding)

Storage / ATA (`storage_ata-6g.c`, `ata-common.c`, `storage.c`):
- Sector geometry and `ata-common.c` read-modify-write: see the section "Answer: 512-byte logical vs 4096-byte BPB" below. `sector_cache` (0x083f7d60) and `identify_info` (0x083f7ac0) are 32-byte aligned.
- DMA coherency in `ata_transfer_sectors()`: whole-cache `commit_dcache()` before writes and `commit_discard_dcache()` before reads, nothing after (fine on the ARM926, which does no speculative line fills) **provided** the buffer is 32-byte aligned and padded. `STORAGE_WANTS_ALIGN` and `STORAGE_NEEDS_BOUNCE_BUFFER` guard this in `fat.c` (see HW-01 for the unlocked bounce buffer). `fat_map_read()` refuses unaligned buffers (-3), and `list_covers.c` aligns its slots to 4096.
- LBA28/LBA48 chunking (`MIN(ata_lba48 ? 65536 : 256, count)`, where a sector count of 256 is written as 0), per-sector retries (stop at the first sector that fails 3 times), and the 2 s timeout backports `b617799319`/`6467e578c3` match mainline exactly. Cost of a bad block: about 4 × (2 s + reset), bounded.
- `INT_ATA` and the `ata_wakeup` semaphore: drained before each DMA start, and the mask is cleared in the ISR, so a late IRQ after a timeout is harmless.
- `HAVE_RW_ATA_FLASH_KEEPS_POWER` state machine (`ata_kept`, `Q_STORAGE_TICK`, `Q_STORAGE_SLEEPNOW`, `Q_STORAGE_WAKE_AHEAD`): all ATA work happens under `ata_mutex` on the storage thread. The normal (safe-battery) shutdown is covered by `ata_sleep_asked`. USB mode sends no ticks. A disk that spins is excluded by `ata_disk_isssd()`. The exceptions are HW-02 and HW-03.
- `ata_power_up()` failing from `Q_STORAGE_WAKE_AHEAD` leaves `ide_power_enable(true)` with `ata_powered = false`, so the card stays powered until the next access retries the power-up. This needs a card that fails IDENTIFY, where everything fails anyway, so it is not reported.
- `list_covers.c` on the 6G: `FLASH_WAKES` is 0 (no `HAVE_ATA_POWER_OFF`), and `wake_ahead()` posts `Q_STORAGE_WAKE_AHEAD`, which the port now handles. A UI read during the 330 ms power-up waits on `ata_mutex` as it would anyway. `HAVE_RW_ATA_WAIT_CONTROL` correctly excludes the PP-only `ata_spin_waits()`/`ata_dma_yield_always()`.
- CE-ATA branch (`sleep(HZ)` under the mutex): not taken with this PATA iFlash (`ceata = PDAT(11) & BIT(1)`), and already recorded in PORTING.md.

USB (DesignWare, `usb_core.c`, `usb_storage.c` write-behind):
- `usb-designware.c` on the S5L8702: `commit_dcache_range()` before IN, `discard_dcache_range()` before OUT (partial edge lines are cleaned and invalidated in `mmu-arm.S`), no post-DMA discard (none needed without speculative fills).
- Buffer placement verified in the ELF: `_cbw_buffer` (512 B at 0x08373980), `_csw_buffer` (32 B at 0x08373ba0), `_transfer_buffer` (384 KB at 0x08373fe0), `usb_control_data` (256 B at 0x083735c0) and `_ep0_buffer` (64 B at 0x083db300) are all 32-byte aligned with sizes that are multiples of 32, so no neighbour shares a cache line.
- Write-behind on this controller: slots are 24 KB-aligned offsets into the static buffer. The CPU writes `tb.transfer_buffer` only for SCSI replies, which come after `wait_for_writes()` and are committed by the send. The writer's whole-cache `commit_dcache()` cannot write stale lines over a slot that USB is filling (the OUT start discards that range, and the CPU never reads or writes a slot in flight). Merging requires contiguous memory, and `jobs_queued`/`jobs_done` are only changed under semaphores on a single core. Bus reset and disconnect are deferred to the USB thread (`USB_NOTIFY_BUS_RESET`), and `usb_storage_disconnect()` waits for the writer. The units are storage sectors (512) times `block_size_mult`, consistent with `WRITE_MERGE_MAX`.
- `iap2/library.c` `REPORT_VIEW()`: correct on DesignWare (the send commits the range). The iAP class drivers only send (IN) on bulk/interrupt, and their OUT reports come through EP0 into the aligned `usb_control_data`. `usb_iap_fast_transfer_complete()` (ISR) only compares the endpoint.

LCD, Night Shift, backlight:
- `lcd_update_rect()`: hooks run before `lcd_mutex`, clipping is new and correct, `displaylcd_wait_dma()` runs before `lcd_dblbuf` is rewritten, and `commit_dcache()` comes before the LCD DMA (which only reads memory). `copy_tinted()` handles odd widths. `tint_low` is rebuilt under `lcd_mutex`. The recursive `lcd_mutex` in `lcd_awake()` -> `lcd_update()` is fine (Rockbox mutexes are recursive). `lcd_dblbuf` (0x0834db80) is aligned. `lcd_waking` was already decided in PORTING.md and is not repeated.
- Clock gates: `clockgate_enable()` now masks IRQs (backport `751c41c140`, applied cleanly). Remaining direct read-modify-writes of `PWRCON(1)`, the register that holds the wheel gate the Hold tick changes: `sink_dma_init()` (boot, before buttons run), `pcm_rec_dma_init()` (once per boot, on the first recording screen) and `uart-s5l8702.c` (boot only). Only the recording one can meet a Hold change, in a window of a few instructions once per boot, so it is negligible and not reported. The `PWRCON(0)` read-modify-writes in `storage_ata-6g.c` and `dma-s5l8702.c` share no bit with any interrupt-context user.

Wheel, buttons, Hold:
- RockWheel's `button-clickwheel.c` runs `ipod_4g_button_read()` in `INT_WHEEL`, and `button_read_device()` (Hold, `wheel_lift()`) in the tick. Both are IRQs on a non-nesting VIC handler (`irq_handler()` in `system-s5l8702.c`), so they cannot interleave. The helpers it calls from the ISR (`button_dark_wheel()`, `is_backlight_on()`, `button_queue_empty()`, `button_queue_clears()`, `backlight_on()`) only read flags or post to queues. Hold comes from `pmu_holdswitch_locked()`, a cached flag with no I2C in the tick. The PP-only code (`button_crash_pressed()`, `DEV_EN`) is under `CPU_PP`/`HAVE_HANG_CATCHER`, which `ipod6g` does not build.
- `button-target.h` Wake Screen masks: consistent with the other click-wheel iPods.

Timers, CPU frequency:
- `TECNT` in pictureflow (0x3C7000B4 = `TIMER_BASE + 0xB4`): timer E runs at 1 MHz from OSC0 with a full 32-bit interval, independent of the CPU clock level. `anim_clock_tick()` uses unsigned differences, so wrap-around is fine.
- `cpu_boost()` / `set_cpu_frequency()`: there is no boost lock on single core, but the only blocking step (`pmu_set_cpu_voltage()` over I2C) busy-waits inside the I2C mutex, so no thread can interleave between the counter update and the frequency change. RockWheel's `unboosted_frequency()` refactor is equivalent. No clock, voltage or SDRAM setting was changed by the port.

Audio:
- `pcm-s5l8702.c`: TX DMA uses `commit_dcache_range()` before queueing, `dblbuf` and the LLIs are `CACHEALIGN_ATTR`, and the mixer's frame is written by the CPU in the DMA callback and committed before it is queued. RockWheel's `mixer_start_pcm()` restart (`pcm_play_stop_int()`) maps to `sink_dma_stop()`, which is safe to call repeatedly. `dac_wake()` compiles to nothing on `ipod6g` (no `HAVE_DAC_STANDBY`).
- Volume table `7f12fda7d8`: entries are within the CS42L55's -60..+12 dB (`cs42l55.h:28`) and monotonic. The lookups in `misc.c` only search for values that are in the table.

Power, PMU, system:
- `power-6g.c`, `powermgmt-6g.c`, `pmu-6g.c`: unchanged by the port. RockWheel's `HAVE_IDLE_SLEEP`/`HAVE_BATTERY_LEVEL_HOLD`/hang-catcher code is not built (no `sleep_enter`, `hang_hold` or `battery_level_kept` in `rockbox.elf`).
- `system-arm-classic.c`: the crash-stack and panic-record parts are `CPU_PP`/`HAVE_PANIC_RECORD` only. On the S5L8702 `UIE()` now passes `__get_sp()` from abort mode as before.
- RockWheel's `UNCACHED_ADDR`/COP/cache-maintenance additions in common code are all under `HAVE_CODEC_COP` (not built), except `iap2/library.c`, which the port guarded.
- Startup, cache and IRAM: `git diff f3ffe789ef..ipod6g` is empty for `s5l8702/crt0.S`, `s5l8702/app.lds` and `arm/mmu-arm.S`. `CACHE_FUNCTIONS_AS_CALL` is not referenced anywhere in `firmware/`, `apps/` or `lib/`, so no RockWheel guard skips a cache operation on it. The plugin and codec loaders still pass `commit_discard_idcache` (plugin.c:567, codecs.c:112, codec_crt0.c:81), and `lc-rock.c:89` calls it after loading. Core `.iram` is 0x2804 of 0xc000 bytes (`rockbox.map`).
- `PCON14` read-modify-writes besides the Hold tick's (button-clickwheel.c:416/508): `spi_init()` port 2 only (the bootflash dump in the debug menu uses `SPI_PORT` 0, so it is not reached), and `videoout-6g.c:282/297` (thread context, bits 16-19, inside the wheel's 0x00ffff00 field). The latter is upstream (`d2ae775f0a`, in the RockWheel base) and runs only when the TV-out setting changes. An interleaving needs Hold to toggle within those few instructions, so it is not reported.

## Answer: 512-byte logical vs 4096-byte BPB (question passed on from rockbox-core)

The facts on the device: the iFlash card reports 512-byte logical sectors. IDENTIFY word 106 does not set B12, so `log_sector_size = 512` (storage_ata-6g.c:1197-1202). It does not set B13 either, so `ata_get_phys_sector_mult()` starts at 1. The MBR counts in 4 KB units, so `disk_mount()` mounts the partition at `pinfo.start * 8` (disk.c:451-461), and `ata_set_phys_sector_mult(8)` raises `phys_sector_mult` to 8 (disk.c:489, ata-common.c:326-335). `fat.c` works in 512-byte units (`fat_bpb->sector_size = 512`, BPB values multiplied by `secmult = 8`), which matches the device log's 122210 FAT sectors at 128 entries each. `disk_cache` buffers are `MAX_VARIABLE_LOG_SECTOR` (4096) bytes, of which only 512 are used per entry.

**(1) Read-modify-write: yes, on every metadata write.** `dc_writeback_callback()` (fat.c:413-436) writes one 512-byte sector per call, once per FAT copy. `ata_write_sectors()` (ata-common.c) then reads the enclosing 4 KB unit into `sector_cache` (or finds it there), replaces the 512 bytes and writes all 8 sectors. The same happens at the head and tail of a `transfer()` run that does not start or end on a 4 KB boundary. Whole aligned 4 KB units (cluster-aligned file data, all USB host I/O, since `block_size_mult = 8`) bypass it. RockWheel invalidates `sector_cache` on such whole-unit writes (ata-common.c, "a partial read or write of it later must not find the old contents"), so the cache never holds stale contents. There is no "neighbour already safely written" assumption to break:
- the RMW runs entirely under `ata_mutex` and is synchronous, so each `storage_write_sectors()` call completes (or panics in `dc_writeback_callback()`) before `fat.c` issues its next write. `fat.c`'s write order is kept.
- the 7 neighbouring sectors are rewritten with their current on-card contents: the copy just read, or the cached copy, which equals the card because every change to that unit goes through the same cache under the same mutex.
- a power cut during that 4 KB write can corrupt the neighbours, but an SD card's flash page is at least 4-16 KB and the card does its own read-modify-write of that page for any 512-byte write. The host-side RMW therefore adds no torn-write exposure that a plain 512-byte write would not already have.

The only effect is that every metadata write costs a 4 KB read (on a cache miss) plus a 4 KB write instead of 512 bytes. That is small next to the card's internal page programming, and the device log shows no cost from it. **Not a finding.**

A failed `flush_current_sector()` leaves the modified data in `sector_cache` marked valid. A later partial read would see data that is not on the card. But `dc_writeback_callback()` panics on any write error, so normal use never continues past it. Not a finding.

**(2) 512-vs-4096 handling: correct for this card.**
- Word 106 is decoded per ATA-8: B15=0, B14=1, B12 means words 117-118 count 16-bit words (×2). B13 with bits 3:0 gives physical = 2^n logical.
- Word 209's alignment field panics if it is non-zero.
- `ata_get_phys_sector_mult()`'s "512e" probe only runs for B13 drives.
- The partition start (×8) and every BPB area (reserved sectors, FAT size, cluster size, all ×8) are multiples of 8 sectors, so clusters fall on 4 KB boundaries on the card.
- LBA48 is selected from IDENTIFY, and transfer chunks are at most 65536 logical sectors.
- The CE-ATA branch (`cnt <<= identify_info[106] - 9`) is not taken with this PATA card.

The one thing the 512-byte unit changes is HW-01: an unaligned `read()`/`write()` from 512 bytes up, not from 4 KB up, uses the shared bounce buffer.

## Not covered

- Writer thread stack (1 KB) on the error path (`ata_reset()`, `ata_power_up()` inside `ata_transfer_sectors()` on the writer thread). PORTING.md measured about 400 B on the normal write path only. `-fstack-usage` on `storage_ata-6g.c` and `usb_storage.c` would settle it.
- `USB_BATCH_NON_NATIVE` (iAP digital audio over the DesignWare isochronous endpoint, batch completion in ISR context) and `usb_audio`'s receive buffer: not traced. Only active with an iAP accessory that selects configuration 2.
- `videoout-6g.c` (upstream, TV out): uses `PCON14` bits 16-19, which overlap the wheel pin field that the Hold handler rewrites. Whether that breaks TV out after a Hold toggle was not checked (no hardware documentation for those pins).

