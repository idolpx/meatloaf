# openai optimization

Branch: `opt/openai`. Base: fresh release build of current `main` (`51678acb`)
on `freenove-esp32-s3-wroom-1` with local `pre:os_optimize.py` and
`build_type = release` (4,239,317 B Flash, 102,212 B RAM, 35 warnings). Applied on
`main` in commit `e3d00f06`; a clean rebuild at `3aac373a` measured 4,240,757 B Flash
and 102,204 B RAM with 35 warnings (link-order drift in other symbols; see
[README.md](README.md)).

## Change

Compile the `openai` component target with `-Os` in its `CMakeLists.txt`. The
firmware `sdkconfig` selects `CONFIG_COMPILER_OPTIMIZATION_DEBUG`, so the build
otherwise uses `-Og`. No source or behavior changed. `compile_commands.json`
lists `-Og -Os` for `OpenAI.c`.

## Result (release, freenove-esp32-s3-wroom-1)

The reference image links no code from this component; `lib/device/iec/openai.cpp`
is entirely commented out. Release Flash and RAM are unchanged from the fresh
base:

| Value | Base | Opt | Delta |
| --- | ---: | ---: | ---: |
| Flash (PlatformIO) | 4,239,317 B | 4,239,317 B | 0 B |
| RAM (PlatformIO) | 102,212 B | 102,212 B | 0 B |
| `.flash.text` | 3,317,086 B | 3,317,086 B | 0 B |
| `.flash.rodata` | 744,448 B | 744,448 B | 0 B |
| `.iram0.text` | 122,471 B | 122,471 B | 0 B |
| `.dram0.bss` | 47,928 B | 47,928 B | 0 B |

The combined release build of the four compiled components kept all 30,670
symbols and their sizes identical to the fresh base. The component object text
size measured with the reference compiler commands fell from 29,359 B to
24,565 B (−4,794 B); data and BSS are unchanged. This is a saving only when a
build links the client.

Warnings: 35 baseline, identical (no warnings from the component in either
build).

## Verification

- No source changed; only the component build flag. The OpenAI client may run
  a little slower when linked. Not flashed to hardware; C64 not checked.
