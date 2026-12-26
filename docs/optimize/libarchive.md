# libarchive

[Back to summary](README.md)

| | |
| --- | --- |
| Branch | `opt/libarchive` |
| Commit | `c2e5ba01` `libarchive: drop dead NFD path and program-filter machinery on ESP32` |
| Component | `components/libarchive/` |
| Parent | `8d7c217d` |

## Change

- Compile out `archive_string_normalize_D` and its decomposition table on `ESP_PLATFORM`.
  The NFD flag is only set on `__APPLE__` or by an internal `set_opt` caller that does not
  exist in this build, so the normalizer, its helper and the 11,172 B table could never
  run.
- Replace the body of `__archive_read_program` on ESP32 with the same error a failed child
  spawn gives. The linker can then drop `program_filter_read`/`close`, `child_stop`,
  `__archive_check_child` and `__archive_create_child` with its `printf` text.

Files changed: `lib/archive_read_support_filter_program.c`, `lib/archive_string.c`,
`lib/archive_string_composition.h` (+32 / −2).

## Results

Release build, `freenove-esp32-s3-wroom-1`:

| Metric | Before | After | Delta |
| --- | ---: | ---: | ---: |
| Flash | 4,642,453 B | 4,628,485 B | −13,968 B |
| RAM | 102,884 B | 102,884 B | 0 |

Section deltas: `.flash.text` −2,624 B; `.flash.rodata` −11,344 B. `.iram0.text`
unchanged.

## Verification

Release build succeeded. No native or host test was recorded for this change. Not
flashed to hardware; C64 not checked.
