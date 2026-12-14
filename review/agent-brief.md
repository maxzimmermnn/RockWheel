# Brief for every review agent (Phase 1)

Repo: `/Users/maxzimmermann/Documents/rockwheel-classic/RockWheel`, branch `ipod6g`.
Write your report in English to `review/<your-name>.md`.

## Read first

1. `CLAUDE.md` (project goal, hard rules, build commands, PATH caveat).
2. `PORTING.md`: what was ported, decided against, already measured on the device.
   In particular "Bewusst nicht umgesetzt", "Bekannte Probleme" (four test targets that
   are red on upstream too), the device measurements and logs in
   `../device-logs-2026-12-04/` and `../device-logs-2026-12-09/`.
3. `review/README.md` (rules, finding format, severities), `review/diffs.md`,
   `review/scope-areas.md`.

Scope files: `review/scope.txt` (tier, area, flags P/R/M, path),
`review/scope-tierA-files.txt` (Tier-A sources + headers), `review/scope-all-files.txt`.
Only code in the `ipod6g` build counts. `#if` branches not taken on `ipod6g`
(`firmware/export/config/ipod6g.h`, `CONFIG_CPU == S5L8702`, `NUM_CORES == 1`,
`HAVE_RW_NO_ITUNES`, `MEMORYSIZE == 64`) are out of scope, except where the port changed
a guard and `ipodvideo` could be affected.

Fresh builds (do not delete or reconfigure them): `build-review-ipod6g` (device,
`make V=1` log in `make.log`, `rockbox.map`, `rockbox.elf`), `build-review-ipodvideo`,
`build-review-sim-ipod6g` (simulator, `simdisk/`). The older `build-*` folders, in
particular `build-ipodvideo-base`, must not be touched. If you need your own build, use a
new folder named `build-review-<your-name>-*`, and use the clean PATH from `CLAUDE.md`:
`PATH="$HOME/rockbox-toolchain/bin:/opt/homebrew/bin:/usr/bin:/bin:/usr/sbin:/sbin"`.

The device: iPod Classic 7G, S5L8702 (ARM926EJ-S, ARMv5TE, 216 MHz max), 64 MB RAM,
320x240, iFlash with a 512 GB microSD, FAT32, 32 KB clusters, **4096-byte logical
sectors** over USB, about 4100 songs in the library now (mostly FLAC with ReplayGain
tags, some 24/96) and many more planned, `/Playlist-Tracks/` with `database.ignore`
(about 1270 FLAC), 17 playlists in `/Playlists` rewritten by every sync, sync by plain
file copy (tool "Crate"), no iTunes.

## Hard rules (verbatim, no exceptions)

- Never run `install.sh`, `install.ps1`, `ipodpatcher`, `mks5lboot`, `dd`,
  `diskutil eraseDisk`/`partitionDisk`, or anything that formats, changes partitions or
  writes a bootloader.
- Never write anything to `/Volumes/*`. No `sudo`.
- Do not change production code. Write only in `review/` and in your own
  `build-review-<your-name>-*` folders or `/private/tmp/claude-501/s/112905695196/scratchpad/<your-name>/`.
  No `git commit`, `git checkout`, `git stash`, `git reset` or anything else that changes
  the working tree or branches. Read-only git commands (`log`, `show`, `diff`, `blame`,
  `cherry`) are fine.
- Clock frequencies above the existing maxima, SDRAM timings, voltages and PMU settings:
  findings only, with reason and risk.
- Bulky test data (corpora, big files, 10k-file folders) goes to the scratchpad or a
  `build-review-*` simdisk, not into `review/`. Only minimized repros go to `review/repro/`.
  The disk is 94 % full (about 115 GB free): keep generated data under 10 GB.
- A finding counts only with a concrete failure scenario: which input or state leads to
  which wrong behaviour (crash, data loss, hang, wrong display, battery drain). Style
  criticism and "could theoretically" without a scenario are not findings.
- Items already decided in `PORTING.md` come back only with a new failure scenario that
  the recorded reason does not cover.

## How to work

Read the code and follow the call chains (who calls this, with which values, from which
thread, holding which lock). Do not only grep. Check every claim against the
`ipod6g` config (is this path compiled? which `#if` branch?). Prefer fewer, solid findings
over many weak ones; mark your confidence. Use the finding format from `review/README.md`
with your prefix, numbered from 01. End the report with a short list of what you checked
and found fine, so later phases know what was covered.
