# lz4 optimization

Branch: `opt/lz4`. Base: fresh release build of the layer tip with the current
`platformio.ini` (parent 4,724,125 B Flash, 104,300 B RAM).

## Change

Compile the vendored `lz4` component with `-Os`. The firmware `sdkconfig` selects
`CONFIG_COMPILER_OPTIMIZATION_DEBUG`, so debug and release builds compile lz4 with
`-Og`; `-Os` overrides it on the component target. The linked code is the LZ4 block
decompressor (`LZ4_decompress_safe` and its dictionary variants) called by
libarchive's LZ4 read filter. The other lz4 sources (`lz4frame.c`, `lz4hc.c`,
`xxhash.c` and `lz4file.c`) are compiled but not linked into the ELF. No source files
were changed; LZ4 decompression may run a little slower.

`compile_commands.json` lists `-Og -Os` for all five lz4 sources (`lz4.c`,
`lz4file.c`, `lz4frame.c`, `lz4hc.c` and `xxhash.c`) before PlatformIO removes it on
`platformio.ini` restore.

## Result (release, freenove-esp32-s3-wroom-1)

| Value | Base | Opt | Delta |
| --- | ---: | ---: | ---: |
| Flash (PlatformIO) | 4,724,125 B | 4,723,949 B | −176 B |
| RAM (PlatformIO) | 104,300 B | 104,292 B | −8 B |
| `.flash.text` | 3,555,566 B | 3,555,462 B | −104 B |
| `.flash.rodata` | 988,904 B | 988,832 B | −72 B |
| `.iram0.text` | 122,471 B | 122,471 B | 0 B |
| `.dram0.data` | 56,156 B | 56,156 B | 0 B |
| `.dram0.bss` | 48,144 B | 48,136 B | −8 B |
| `.xt.lit` | 11,088 B | 11,080 B | −8 B |
| `.xt.prop` | 408,936 B | 408,924 B | −12 B |

lz4 symbols in the ELF: 4,181 B -> 3,486 B (−695 B). The two data tables
(`inc32table`, `dec64table`, 32 B each) do not change. 4 functions were removed (85 B:
`LZ4_readLE16` 35 B, `LZ4_write32` 26 B, `LZ4_read16` 17 B, `LZ4_isLittleEndian`
7 B) and 4 were resized (net −610 B: `LZ4_decompress_safe` 936 → 772 B,
`LZ4_decompress_safe_withPrefix64k` 936 → 776 B,
`LZ4_decompress_safe_withSmallPrefix` 960 → 800 B,
`LZ4_decompress_safe_forceExtDict` 1,092 → 966 B); `LZ4_decompress_safe_usingDict`
stays 108 B. The rest of the net change is link-order drift: +133 B in other text symbols
and −21 B in other data symbols (one 21 B local `__func__$7` string symbol
removed), net +112 B; plus +407 B of unnamed literal-pool, rodata and alignment
bytes; −695 + 112 + 407 = −176 B. `.dram0.bss` shrank by 8 B from alignment padding; all 754
BSS symbols are unchanged, so RAM is −8 B. All 947 `.iram0.text` symbols are
unchanged, including the IRAM fast-loader symbols.

Warnings: 35 baseline, identical (no new warnings).

## Verification

- Host differential test: `-Og` and `-Os` builds of the component sources (MinGW gcc,
  x86_64) ran the same harness and produced 12,623 identical output lines (return
  codes, error names, sizes and FNV-64 hashes):
  - Block compress/decompress: `LZ4_compress_default` and
    `LZ4_decompress_safe`/`LZ4_decompress_safe_partial` over 32 sizes from 0 to
    200,000 bytes and 5 data patterns (random, arithmetic, zeros, repeated text,
    runs), with exact, too-small and extra destination capacity; fast compression
    accelerations 0, 1, 2, 7 and 65,537; `LZ4_compress_destSize` with 6 targets; HC
    levels 0–12, 99 and −1 over 6 sizes and 3 patterns; dictionary and streaming
    compress/decompress (`LZ4_loadDict`, `LZ4_compress_fast_continue`,
    `LZ4_decompress_safe_usingDict` with external, small and prefix-64K dictionaries,
    `LZ4_decompress_safe_continue`, `LZ4_decompress_safe_partial_usingDict`).
  - Frame compress/decompress: 4,320 `LZ4F_compressFrame` combinations over 6 sizes,
    3 data patterns, block sizes 64 KB to 4 MB, linked and independent blocks,
    content and block checksums, content size present or absent, and levels 0, 1 and
    9, each decoded whole; chunked decode at 1, 7, 64 and 1,024 bytes; streaming
    compress with `LZ4F_compressBegin`/`compressUpdate`/`flush`/`compressEnd` at 1,
    13, 4,096 and 65,536 byte chunks; mutated and truncated frames.
  - Mutations: 24 single-byte mutations and 8 truncations per block for two sizes
    and two patterns; 20 mutated and 20 truncated dictionary blocks; xxHash-32/64
    over 8 sizes, 2 patterns and 3 seeds.
- Host timing (x86_64, 200 kB input, old `-Og` vs new `-Os`): `LZ4_decompress_safe`
  took 0.62–0.65 s for 40,000 decodes on both builds, and `LZ4F_decompress` took
  0.14–0.15 s for 10,000 decodes on both builds (about the same); host timing is not
  ESP32 timing.
- LZ4 frame, HC and xxHash code is not linked into the firmware ELF; the tests cover
  it because the component compiles it.
- No behavior change: only the compile optimization level changed; the same source
  compiles to the same logic.
- Not flashed to hardware; C64 not checked.
