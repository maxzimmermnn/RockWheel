# Compiler warnings (Phase 0, fresh builds 2026-12-14, `ipod6g` at `4eb74aa285`)

All three builds use `-W -Wall -Wextra -Wundef -Wstrict-prototypes` (from `tools/configure`),
so the requested `-Wall -Wextra` build is the normal build.

| Build | Folder | Compiler | Result | Warnings |
|---|---|---|---|---|
| `ipod6g` device | `build-review-ipod6g` | arm-elf-eabi-gcc 9.5.0, `-mcpu=arm926ej-s -Os` | ok, `rockbox.ipod` 1,597,124 B, `rockbox.zip` 56 MB | **0** |
| `ipodvideo` device | `build-review-ipodvideo` | arm-elf-eabi-gcc 9.5.0 | ok, `rockbox.ipod` 1,686,940 B | **0** |
| `ipod6g` simulator | `build-review-sim-ipod6g` | Homebrew gcc-16 | ok, `make fullinstall` ok | **2** |

Simulator warnings:

```
lib/rbcodec/codecs/libfaad/ps_dec.c:393:8: warning: 'input_re1[0]' may be used uninitialized [-Wmaybe-uninitialized]
lib/rbcodec/codecs/libfaad/ps_dec.c:393:8: warning: 'input_re2[0]' may be used uninitialized [-Wmaybe-uninitialized]
```

(libfaad, AAC parametric stereo, Tier B; only gcc-16 reports it. Evaluated by the
`static-dynamic` agent.)

Not covered by the zero: 363 compiles in the device build pass `-w` (all Tier C: SDL ports
`apps/plugins/sdl/*`, `apps/plugins/puzzles/*`), so their warnings are suppressed.

`build-review-ipodvideo` (built from `ipod6g` HEAD `4eb74aa285`) is the reference for
Phase 4: after the fixes, the `ipodvideo` objects are compared against it.
