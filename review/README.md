# Review: RockWheel on iPod Classic 7G (`ipod6g`)

Started 2026-12-14 on branch `ipod6g` (`4eb74aa285`). Task description:
`../rockwheel-ipod6g-review-prompt.md` (outside the repo).

## Scope

Only code that the `ipod6g` build really compiles. The list comes from the `-c` lines of
`make V=1` in fresh builds (`build-review-ipod6g`, `build-review-sim-ipod6g`), see
`scope.txt` (all files, with tier) and `scope-areas.md` (grouped by area).

- **Tier A** (review in depth): port changes, RockWheel features, Rockbox core
  (kernel, FAT, dircache, tagcache, playback, buffering, playlist, settings), firmware
  common code, `s5l8702` drivers, USB stack, rbcodec metadata and DSP, FLAC codec,
  JPEG/BMP/PNG decoders, pictureflow, config headers (`ipod6g.h`, `ipodvideo.h`,
  `config.h`, `config/*.h` used by the build).
- **Tier B** (only where an agent's topic leads there): other codecs and libraries.
- **Tier C** (listed, not reviewed): games, demos, other plugins.

Diffs: see `diffs.md`.

## Rules (from `CLAUDE.md` and the task)

- Nothing that formats, changes partitions or writes a bootloader (`install.sh`,
  `install.ps1`, `ipodpatcher`, `mks5lboot`, `dd`, `diskutil eraseDisk/partitionDisk`).
- Nothing is written to `/Volumes/*` (the iPod). No `sudo`.
- The review phase changes no production code. Agents write only in `review/` and in
  their own `build-review-*` folders or the scratchpad. No commits.
- Clock frequencies above the existing maxima, SDRAM timings, voltages and PMU settings:
  findings only, with reason and risk. No changes.
- The `ipodvideo` build must keep building and behaving as before.
- Items already decided in `PORTING.md` ("Bewusst nicht umgesetzt", "Bekannte Probleme",
  the four known-red test targets, the CE-ATA `sleep(HZ)`) come back only with a new
  failure scenario that the recorded reason does not cover.
- A finding counts only with a concrete failure scenario: which input or state leads to
  which wrong behaviour (crash, data loss, hang, wrong display, battery drain). No style
  criticism, no "could theoretically" without a scenario.

## Process

1. Phase 0: fresh builds, warnings (`warnings.md`), scope, diffs.
2. Phase 1: seven parallel review agents, each writes `review/<name>.md`:
   `port`, `rockwheel-features`, `rockbox-core`, `upstream-fixes`, `hardware-drivers`,
   `static-dynamic`, `performance`.
3. Phase 2: `findings.md` (merged, deduplicated); every finding of severity medium or
   higher checked by a fresh verifier that sees only ID, file:line and the claim.
   Verdict: CONFIRMED, PLAUSIBLE or REJECTED, with reasons.
4. Phase 3: `REPORT.md`, then wait for the user's OK.
5. Phase 4 (after OK only): branch `review-fixes`, one commit per fix.

## Finding format

Each finding is one section:

```
### <PREFIX>-<NN>: <one-line title>

- **Area:** port | rockwheel | core | upstream | hw | static | perf
- **File:** path/to/file.c:123 (more locations if needed)
- **Severity:** critical | high | medium | low
- **Scenario:** concrete input or state -> concrete wrong behaviour (crash, data loss,
  hang, wrong display, battery drain). Include the call chain.
- **Evidence:** code quotes, line numbers, tool output, repro file in `review/repro/`.
- **Proposal:** the fix, its risk, and whether `ipodvideo` is affected.
- **Status:** open | CONFIRMED | PLAUSIBLE | REJECTED (filled in by Phase 2)
```

Severity:

- **critical:** data loss on the card, corrupt file system, or a crash/hang in normal use.
- **high:** crash, hang or wrong playback in a plausible situation (large library,
  full card, USB unplugged, broken file), or clear battery drain.
- **medium:** wrong behaviour or noticeable slowness in a rarer but real situation.
- **low:** small effect, easy workaround.

Optimisations (agent `performance`) use the same format with the prefix `PERF` and add
**Gain**, **Risk** (incl. battery) and **How to measure**.

Prefixes: `PORT`, `RW`, `CORE`, `UP`, `HW`, `SD`, `PERF`.
