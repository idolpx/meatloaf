# liblzma optimization

Branch: `opt/liblzma`. Base: fresh release build of the layer tip with the
current `platformio.ini` (parent 4,724,125 B Flash, 104,300 B RAM).

## Change

Compile the vendored `liblzma` component with `-Os`. The firmware `sdkconfig`
selects `CONFIG_COMPILER_OPTIMIZATION_DEBUG`, so debug and release builds compile
liblzma with `-Og`; `-Os` overrides it on the component target. `config.h`
already sets `HAVE_SMALL`; the linked code is the `.xz`, `.lzma` and raw LZMA
decoder paths used by libarchive (including lzip, 7-Zip and zipx), with the CRC32,
CRC64 and SHA-256 checks. No source files were changed; XZ/LZMA decompression
may run a little slower.

`compile_commands.json` lists `-Og -Os` for all 72 liblzma sources before
PlatformIO removes it on `platformio.ini` restore.

## Result (release, freenove-esp32-s3-wroom-1)

| Value | Base | Opt | Delta |
| --- | ---: | ---: | ---: |
| Flash (PlatformIO) | 4,724,125 B | 4,722,017 B | −2,108 B |
| RAM (PlatformIO) | 104,300 B | 104,292 B | −8 B |
| `.flash.text` | 3,555,566 B | 3,553,466 B | −2,100 B |
| `.flash.rodata` | 988,904 B | 988,896 B | −8 B |
| `.iram0.text` | 122,471 B | 122,471 B | 0 B |
| `.dram0.data` | 56,156 B | 56,156 B | 0 B |
| `.dram0.bss` | 48,144 B | 48,136 B | −8 B |
| `.xt.lit` | 11,088 B | 11,096 B | +8 B |
| `.xt.prop` | 408,936 B | 408,948 B | +12 B |

liblzma symbols in the ELF: 21,077 B -> 18,712 B (−2,365 B). 12 symbols were
removed (3,774 B), 1 was added (138 B), and 60 symbols were resized (net
+1,271 B; largest: `lzma_decode` 3,928 → 3,404 B, `lzma_code` 562 → 396 B,
`lzma_index_hash_decode` 754 → 636 B; SHA-256 `transform` was folded into
`process`, 71 → 2,901 B). The rest of the net change is link-order drift:
+108 B in other text symbols and +149 B of unnamed literal-pool, rodata and
alignment bytes; −2,365 + 108 + 149 = −2,108 B. The RAM change is 8 B of BSS
alignment padding; BSS symbols do not change.

Warnings: 35 baseline, identical (no new warnings).

## Verification

- Host differential test: `-Og` and `-Os` builds of the component sources (MinGW
  gcc, x86_64) decoded 49 inputs: `.xz` and `.lzma` files with all four check
  types (none, CRC32, CRC64, SHA-256) and presets 0, 6 and 9, concatenated
  streams, raw LZMA1 streams (the lzip/7-Zip/zipx decoder path), and corrupt, truncated
  or trailing-junk files. Return codes, output sizes and output hashes were
  identical for every input.
- No behavior change: only the compile optimization level changed; the same
  source compiles to the same logic.
- Not flashed to hardware; C64 not checked.
