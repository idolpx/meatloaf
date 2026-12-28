# tjpgd3 optimization

Branch: `opt/tjpgd3`. Base: fresh release build of current `main` (`51678acb`)
on `freenove-esp32-s3-wroom-1` with local `pre:os_optimize.py` and
`build_type = release` (4,239,317 B Flash, 102,212 B RAM, 35 warnings). Applied on
`main` in commit `60271cd7`; a clean rebuild at `3aac373a` measured 4,240,757 B Flash
and 102,204 B RAM with 35 warnings (link-order drift in other symbols; see
[README.md](README.md)).

## Change

Compile the `tjpgd3` component target with `-Os` in its `CMakeLists.txt`. Also
set `JD_TBLCLIP` to `0` in `tjpgdcnf.h`: this replaces the 1 KB `Clip8` lookup
table with the decoder's equivalent branch-based saturation function. The
comment in the configuration file already names this 1 KB trade-off (the
branch version is a little slower).

`compile_commands.json` lists `-Og -Os` for `tjpgd.c`.

## Result (release, freenove-esp32-s3-wroom-1)

The reference image links no code from this component. HAGL has its own
`components/hagl/src/tjpgd.c`, and no other source includes `tjpgd3`. Release
Flash and RAM are unchanged from the fresh base:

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
size measured with the reference compiler commands fell from 5,012 B to
3,863 B (−1,149 B); data and BSS are unchanged. This is a saving only when a
build links the decoder.

Warnings: 35 baseline, identical (no warnings from the component in either
build).

## Verification

- Host differential test: the old and new TJpgDec sources decoded three JPEG
  files (`paintface.jpg`, `logo.160x80.jpg` and the truncated
  `docs/pi1541/below.jpg`). Return codes, dimensions, byte counts and output
  hashes were identical. Not flashed to hardware; C64 not checked.
