# bzip2 optimization

Branch: `opt/bzip2`. Base: fresh release build of the layer tip with the
current `platformio.ini` (parent 4,724,125 B Flash, 104,300 B RAM).

## Change

Compile the vendored `bzip2` component with `-Os`. The firmware `sdkconfig`
selects `CONFIG_COMPILER_OPTIMIZATION_DEBUG`, so debug and release builds compile
bzip2 with `-Og`; `-Os` overrides it on the component target. The linked code is
the bzip2 decoder used by libarchive (the bzip2 filter, 7-Zip, XAR and ZIP
handlers). Both the normal and low-memory paths stay linked because libarchive
calls `BZ2_bzDecompressInit()` with `small` 0 and 1. No source files were
changed; bzip2 decompression may run a little slower.

`compile_commands.json` lists `-Og -Os` for all 7 bzip2 sources before
PlatformIO removes it on `platformio.ini` restore.

## Result (release, freenove-esp32-s3-wroom-1)

| Value | Base | Opt | Delta |
| --- | ---: | ---: | ---: |
| Flash (PlatformIO) | 4,724,125 B | 4,722,529 B | −1,596 B |
| RAM (PlatformIO) | 104,300 B | 104,292 B | −8 B |
| `.flash.text` | 3,555,566 B | 3,553,986 B | −1,580 B |
| `.flash.rodata` | 988,904 B | 988,888 B | −16 B |
| `.iram0.text` | 122,471 B | 122,471 B | 0 B |
| `.dram0.data` | 56,156 B | 56,156 B | 0 B |
| `.dram0.bss` | 48,144 B | 48,136 B | −8 B |
| `.xt.lit` | 11,088 B | 11,080 B | −8 B |
| `.xt.prop` | 408,936 B | 408,924 B | −12 B |

bzip2 symbols in the ELF: 15,482 B -> 13,585 B (−1,897 B). 5 symbols were
removed (2,854 B; `unRLE_obuf_to_output_SMALL`, `unRLE_obuf_to_output_FAST` and
`makeMaps_d` were folded into their callers) and 7 were resized (net +957 B;
largest: `BZ2_bzDecompress` 298 → 2,598 B, `BZ2_decompress` 8,697 → 7,445 B).
The rest of the net change is link-order drift: +197 B in other text symbols and
+104 B of unnamed literal-pool, rodata and alignment bytes; −1,897 + 197 + 104 =
−1,596 B. The RAM change is 8 B of BSS alignment padding; BSS symbols do not
change.

Warnings: 35 baseline, identical (no new warnings).

## Verification

- Host differential test: `-Og` and `-Os` builds of the component sources (MinGW
  gcc, x86_64) decoded 15 `.bz2` files: empty, 1 KB text, 16 KB random and
  100 KB mixed data at compression levels 1 and 9, concatenated streams, and
  corrupt, truncated or trailing-junk files. Each file was decoded with both
  `small=0` and `small=1` (the normal and low-memory paths) with chunked input.
  Return codes, stream counts, output sizes and output hashes were identical for
  every input (30 result lines).
- No behavior change: only the compile optimization level changed; the same
  source compiles to the same logic.
- Not flashed to hardware; C64 not checked.
