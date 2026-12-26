# tapclean

[Back to summary](README.md)

| | |
| --- | --- |
| Branch | `opt/tapclean` |
| Commit | `bc61eddb` `tapclean: shrink loader tables and drop report text in the embedded build` |
| Component | `components/tapclean/` |
| Parent | `8d7c217d` |

## Change

- In the embedded build (`TAPCLEAN_EMBEDDED`), the CLI-only loader switch table `ldrswt`
  becomes a `const` array with one `char exclude` field per loader, initialized to
  `FALSE`. The description and parameter strings (about 4.4 KB of table) are no longer
  built.
- Change `knam` from `const char [][48]` to a pointer table, `const char *const []`.
- In 68 scanner source files, compile out the expert read-error report formatting
  (`sprintf`/`strcat` into `info`) with `#ifndef TAPCLEAN_EMBEDDED`.

Files changed: 70 files, +412 / −6 (`src/main.c`, `src/mydefs.h` and 68 files under
`src/scanners/`).

## Results

Release build, `freenove-esp32-s3-wroom-1`:

| Metric | Before | After | Delta |
| --- | ---: | ---: | ---: |
| Flash | 4,642,453 B | 4,631,977 B | −10,476 B |
| RAM | 102,884 B | 102,884 B | 0 |

## Verification

Release build succeeded. No native or host test was recorded for this change. Hardware
not checked. Not flashed to hardware; C64 not checked.
