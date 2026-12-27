# libsmb2

[Back to summary](README.md)

| | |
| --- | --- |
| Branch | `opt/libsmb2` |
| Commit | `libsmb2: build for size and replace the error-name switch with a table` |
| Component | `components/libsmb2/` |
| Parent | layer cleanup tip rebased on `main` (fresh release build) |

## Change

The firmware sdkconfig selects `CONFIG_COMPILER_OPTIMIZATION_DEBUG`, so debug and release
builds both compile libsmb2 with `-Og`. Compile the libsmb2 component target with `-Os`
instead, in every build type. The source logic does not change; SMB transfers may run a
little slower.

Replace `nterror_to_str()`'s 508-case `switch` with a sorted table of status code and name
pairs and a binary search. The covered statuses, the returned strings and the `"Unknown"`
fallback stay the same. IDF compiles with `-fno-jump-tables`, so the old switch was a
9,793 B decision tree; the new lookup function is 54 B plus the 4,064 B table. The table
was generated from the old switch and checked against it (see Verification).

Files changed: `components/libsmb2/CMakeLists.txt` (+5),
`components/libsmb2/lib/errors.c` (+532/−1019).

## Results

Release build, `freenove-esp32-s3-wroom-1`:

| Metric | Before | After | Delta |
| --- | ---: | ---: | ---: |
| Flash | 4,645,921 B | 4,629,673 B | −16,248 B |
| RAM | 103,476 B | 103,436 B | −40 B |

- `.flash.text` 3,500,870 → 3,481,630 B (−19,240 B); `.flash.rodata` 965,812 → 968,836 B
  (+3,024 B, including the 4,064 B name table); `.xt.lit` +408 B; `.xt.prop` +612 B.
- RAM: `.dram0.data` 55,740 → 55,708 B (−32 B); `.dram0.bss` 47,736 → 47,728 B (−8 B).
  `.iram0.text` (122,471 B) is unchanged.
- libsmb2 symbols in the ELF: 60,700 → 48,675 B (−12,025 B). `errors.c` 11,067 → 4,949 B;
  `nterror_to_str` 9,793 → 54 B, `nterror_to_errno` 1,274 → 831 B; the name table is
  4,064 B. All other files shrink by 5,907 B net with `-Os` (`lib/compat.c` grows 12 B).
- The rest of the net change is link-order drift: +173 B in libarchive, −384 B in zstd,
  −40 B in libnfs, −8 B in lib/www, and −3,964 B of unnamed literal-pool and alignment
  bytes; −12,025 − 259 − 3,964 = −16,248 B.
- The base ELF is the fresh release build of the same layer-tip code tree (saved from the
  previous component's base build); the trees differ only in `docs/optimize/` files.

## Verification

- `compile_commands.json` lists `-Og ... -Os` for all 48 libsmb2 C sources.
- Build is clean: the 35 baseline warnings are identical and libsmb2 adds none.
- Host differential test: old and new `nterror_to_str()` matched for all 508 statuses, each
  status ±1, 11 edge values and 200,000 random 32-bit values: 201,535 checks, 0 failures.
- No SMB server, RPC transport or hardware test covers the rebuilt library. No timing
  measured.
- Not flashed to hardware; C64 not checked.
