# Brief for every verifier (Phase 2)

You verify ONE claimed bug or optimisation in RockWheel (a Rockbox fork) as built for the
iPod Classic 7G (Rockbox target `ipod6g`). Repo:
`/Users/maxzimmermann/Documents/rockwheel-classic/RockWheel`, branch `ipod6g`.

Independence: you get only the ID, the location and the claim. **Do not read** the other
reports in `review/` (`port.md`, `rockwheel-features.md`, `rockbox-core.md`,
`upstream-fixes.md`, `hardware-drivers.md`, `performance.md`, `static-dynamic.md`,
`findings.md`, other files in `review/verify/`). You may read `CLAUDE.md`, `PORTING.md`,
`review/README.md`, `review/agent-brief.md` (rules and device facts), `review/scope*.txt`,
and of course all source code, git history and `rockbox/master`.

Device facts: S5L8702 (ARM926EJ-S, single core, 216 MHz boosted / 54 MHz normal), 64 MB,
iFlash with 512 GB microSD (reports 512-byte logical sectors; FAT32 BPB with 4096-byte
sectors, 32 KB clusters), mostly FLAC with ReplayGain, sync by file copy over USB with
macOS, no iTunes. Config: `firmware/export/config/ipod6g.h`.

Hard rules: no `install.sh`, `ipodpatcher`, `mks5lboot`, `dd`, nothing that formats or
writes a bootloader; nothing written to `/Volumes/*`; no `sudo`; no changes to production
code or branches in the main working tree (read-only git only). For experiments use a
throwaway worktree under `/private/tmp/claude-501/s/112905695196/scratchpad/verify-<ID>/`
(`git worktree add <dir> ipod6g --detach`; remove it with `git worktree remove --force`
when done) or your own build folder `build-review-verify-<ID>` in the repo root (clean PATH
from `CLAUDE.md`). The fresh reference builds `build-review-ipod6g`,
`build-review-ipodvideo`, `build-review-sim-ipod6g` must not be modified.

Task: decide whether the claim is true **on the `ipod6g` build**. Read the code, follow
the call chain (callers, threads, locks, `#if` branches really compiled for ipod6g), and
reproduce if you reasonably can (a host unit test, the simulator, a small harness, a
fuzz repro). Check the stated trigger: can a real user of this device reach it?

Write your result to `review/verify/<ID>.md`:

```
# <ID>: <title>
- **Verdict:** CONFIRMED | PLAUSIBLE | REJECTED
- **Severity (your view):** critical | high | medium | low
- **Reasoning:** the call chain and code facts (file:line) that decide it.
- **Reproduction:** what you ran and what came out, or why not possible.
- **Fix check:** is the proposed fix (if named) correct and sufficient? Side effects,
  effect on `ipodvideo`.
```

CONFIRMED = the code path and its effect are shown (by reproduction or an unbroken,
checked chain). PLAUSIBLE = the mechanism is real but the trigger or effect could not be
shown. REJECTED = the claim is wrong for ipod6g (path not compiled, guarded, unreachable,
or effect absent). Then answer with a short summary.

The machine is shared with other agents and fuzzers: build with `make -j4` at most.
