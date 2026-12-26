# zlib

[Back to summary](README.md)

| | |
| --- | --- |
| Branch | `opt/zlib` |
| Commit | `zlib: build for size and use the byte-wise CRC-32` |
| Component | `components/zlib/` |
| Parent | layer cleanup tip rebased on `main` (fresh release build) |

## Change

The firmware sdkconfig selects `CONFIG_COMPILER_OPTIMIZATION_DEBUG`, so debug and release
builds both compile zlib with `-Og`. Compile the zlib component target with `-Os` instead,
in every build type. The source logic does not change; compression, decompression and
CRC-32 speed may change with `-Os` and the byte-wise table.

Also define `Z_TESTW=0`. This makes `crc32.c` use the byte-wise CRC-32 table and leaves out
the optional braided CRC-32 tables and code (the 4,096 B `crc_braid_table` and the braided
loop). CRC-32 results are the same; CRC-32 of large buffers is slower (host timing below).
The `gz*` functions, deflate and inflate stay enabled because the console `gzip`/locate
database code and `lib/vdrive/zfile.h` use them.

File changed: `components/zlib/CMakeLists.txt` (+11/−1).

## Results

Release build, `freenove-esp32-s3-wroom-1`:

| Metric | Before | After | Delta |
| --- | ---: | ---: | ---: |
| Flash | 4,645,921 B | 4,639,117 B | −6,804 B |
| RAM | 103,476 B | 103,476 B | 0 B |

- `.flash.text` 3,500,870 → 3,498,194 B (−2,676 B); `.flash.rodata` 965,812 → 961,684 B
  (−4,128 B); `.xt.lit` +8 B; `.xt.prop` +12 B. `.iram0.text` (122,471 B), `.dram0.data`
  (55,740 B) and `.dram0.bss` (47,736 B) are unchanged.
- zlib symbols in the ELF: 33,921 → 26,665 B (−7,256 B), 93 → 80 symbols. `crc32.h`
  5,120 → 1,024 B (−4,096 B, `crc_braid_table` removed); `crc32.c` 626 → 256 B
  (`crc32_z` 578 → 240 B); `deflate.c` 7,802 → 7,028 B; `trees.c` 5,974 → 4,991 B;
  `inflate.c` 5,356 → 4,685 B; `gzwrite.c` 1,030 → 902 B; `gzlib.c` 730 → 649 B;
  `gzread.c` 106 → 103 B; `gzclose.c` 40 → 35 B; `inftrees.c` 1,113 → 993 B;
  `inffast.c` 966 → 910 B; `adler32.c` 536 → 567 B (+31 B).
- 14 symbols are removed (6,672 B) and 1 is added (105 B).
- The rest of the net change is link-order drift: −8 B in lib/www and +460 B of unnamed
  literal-pool and alignment bytes; −7,256 − 8 + 460 = −6,804 B.
- The base ELF is the fresh release build of the same layer-tip code tree (saved from the
  previous component's base build); the trees differ only in `docs/` files.

## Verification

- `compile_commands.json` lists `-Og ... -Os` and `-DZ_TESTW=0` for all 15 zlib C sources.
- Build is clean: the 35 baseline warnings are identical and zlib adds none.
- Host differential tests: old `-Og` and new `-Os -DZ_TESTW=0` builds matched for CRC-32
  one-shot and incremental updates (35 lengths up to 100,000 bytes at up to four
  alignments), `crc32_combine`, Adler-32, and 32 gzip deflate/inflate round trips at levels
  0, 1, 6 and 9: 200 output lines identical, 0 mismatches.
- The same builds also matched for 28 `gzopen`/`gzwrite`/`gzread`/`gzseek`/`gztell`/
  `gzclose` cases at levels 0, 1, 6 and 9 over sizes from 0 to 200,000 bytes: compressed
  bytes and read-back data are identical, with 29 output lines identical and 0 errors.
- Host timing (x86_64 gcc, 1.6 MB input, median of 3 runs, CPU time): CRC-32 0.0150 →
  0.0640 s (about 4.3× slower); deflate level 9 0.1390 → 0.1250 s (about 10% faster);
  inflate 0.1530 → 0.1990 s (about 30% slower). Host timing is not ESP32 timing.
- No hardware test covers the rebuilt library.
- Not flashed to hardware; C64 not checked.
