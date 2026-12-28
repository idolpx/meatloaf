# lzma optimization

Branch: `opt/lzma`. Base: fresh release build of current `main` (`51678acb`) on
`freenove-esp32-s3-wroom-1` with local `pre:os_optimize.py` and
`build_type = release` (4,239,317 B Flash, 102,212 B RAM, 35 warnings). Applied on
`main` in commit `39945fee`; a clean rebuild at `3aac373a` measured 4,240,757 B Flash
and 102,204 B RAM with 35 warnings (link-order drift in other symbols; see
[README.md](README.md)).

## Change

Compile the vendored 7-Zip SDK (`components/lzma`, separate from `liblzma`) with
`-Os`, and define the SDK's own size option `Z7_LZMA_SIZE_OPT`. In `LzmaDec.c`
that option replaces the unrolled literal and length bit-tree decoders with
loops. The decoded bytes and return codes are unchanged; decoding may be a
little slower.

`compile_commands.json` lists `-Og -Os -DZ7_LZMA_SIZE_OPT` for all 47 component
sources.

## Result (release, freenove-esp32-s3-wroom-1)

The reference image links no code from this component: libarchive uses
`components/liblzma`, and no source includes this SDK. Release Flash and RAM
are unchanged from the fresh base:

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
size measured with the reference compiler commands fell from 106,874 B to
94,612 B (−12,262 B); data and BSS are unchanged. This is a saving when a build
links the SDK, not in the reference image.

Warnings: 35 baseline, identical (no warnings from the component in either
build).

## Verification

- Host differential test: the old and new `LzmaDec.c` (new with
  `-DZ7_LZMA_SIZE_OPT`) decoded 20 LZMA_Alone streams. The set covers text,
  zeros, random and pattern data at presets 0, 6 and 9, empty and small inputs,
  plus truncated and corrupt streams. Return codes, status values, output
  sizes, remaining input counts and FNV hashes of decoded bytes were identical.
- No source changed; only the component build flags. Not flashed to hardware;
  C64 not checked.
