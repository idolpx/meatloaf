# sqlite3

[Back to summary](README.md)

| | |
| --- | --- |
| Branch | `opt/sqlite3` |
| Commit | `sqlite3: omit unused SQL features and the memsys5 allocator` |
| Component | `components/sqlite3/` |
| Parent | layer cleanup tip `d180e8f9` with the current `platformio.ini` (fresh release build) |

## Change

The locate database code (`lib/console/Commands/VFSCommands.cpp`) is the only caller of
SQLite in this build. Its statements are fixed: CREATE TABLE, CREATE INDEX, CREATE VIRTUAL
TABLE for FTS5, INSERT OR IGNORE/REPLACE, UPDATE, BEGIN/COMMIT, and SELECT with JOIN,
`IN (SELECT ...)`, `ORDER BY`, `SUM`, `count(*)` and LIKE. It uses DELETE journal mode and
three PRAGMAs.

Add `SQLITE_OMIT_*` options for features with no caller in this build:

- `SQLITE_OMIT_JSON` removes the JSON and JSONB SQL functions.
- `SQLITE_OMIT_DATETIME_FUNCS` removes the date and time SQL functions. The console's
  `strftime` call is the C library function and is not affected.
- `SQLITE_OMIT_AUTOINCREMENT` removes `AUTOINCREMENT` support; the schema uses plain
  `INTEGER PRIMARY KEY`.
- `SQLITE_OMIT_COMPLETE` removes the unused `sqlite3_complete()` API.
- `SQLITE_OMIT_DESERIALIZE` removes the unused `sqlite3_deserialize()` API.

The amalgamation's parser still references the code behind `SQLITE_OMIT_TRIGGER`,
`SQLITE_OMIT_WINDOWFUNC`, `SQLITE_OMIT_CTE`, `SQLITE_OMIT_VIEW`, `SQLITE_OMIT_ANALYZE`,
`SQLITE_OMIT_VACUUM` and `SQLITE_OMIT_REINDEX`; trying them stops the build or the link,
so they are not used.

Also remove `-DSQLITE_ENABLE_MEMSYS5` from the component compile options. Meatloaf never
calls `sqlite3_config(SQLITE_CONFIG_HEAP)`; it selects the system allocator and a PSRAM
allocator through `SQLITE_CONFIG_MALLOC`. Without the define the 11 memsys5 symbols are
not linked.

`SQLITE_OMIT_AUTOINCREMENT` turns one `if( pParse->pAinc ) ...;` into an empty body in
`sqlite3.c`, which adds a `-Wempty-body` warning. Add `-Wno-empty-body` to the component's
existing warning-suppression block.

Files changed: `components/sqlite3/private_include/config_ext.h` (+8),
`components/sqlite3/CMakeLists.txt` (+2/−1).

## Results

Release build, `freenove-esp32-s3-wroom-1`:

| Metric | Before | After | Delta |
| --- | ---: | ---: | ---: |
| Flash | 4,724,125 B | 4,688,369 B | −35,756 B |
| RAM | 104,300 B | 102,204 B | −2,096 B |

- `.flash.text` 3,555,566 → 3,524,194 B (−31,372 B); `.flash.rodata` 988,904 → 986,456 B
  (−2,448 B). `.iram0.text` is unchanged at 122,471 B.
- RAM: `.dram0.data` 56,156 → 54,220 B (−1,936 B); `.dram0.bss` 48,144 → 47,984 B
  (−160 B). `.xt.prop` 408,936 → 408,876 B; `.xt.lit` 11,088 → 11,048 B.
- The PlatformIO Flash total includes `.dram0.data`: −31,372 − 2,448 − 1,936 = −35,756 B.
- sqlite3 symbols in the ELF: 416,367 → 382,228 B (−34,139 B). 242 symbols are removed
  (38,224 B), 65 are added (5,004 B) and 187 change size (−919 B net). Removed functions
  include `isDate` 2,976 B, `jsonTranslateTextToBlob` 2,370 B, `jsonLookupStep` 1,265 B,
  `jsonTranslateBlobToText` 1,221 B, `jsonbValidityCheck` 916 B, `jsonMergePatch` 798 B,
  `jsonReturnFromBlob` 771 B, `strftimeFunc` 1,335 B, `datetimeFunc` 694 B, `timeFunc`
  582 B, `timediffFunc` 474 B, `parseHhMmSs` 471 B, `toLocaltime` 393 B, `memdbOpen`
  314 B and all 11 memsys5 symbols. `aDateTimeFuncs` shrinks 400 → 120 B. The JSON and
  window function pointer tables are renumbered (2,800 B and 600 B removed and re-added
  at the same size).
- The rest of the net change is link-order drift: +133 B outside sqlite3 (mdns +96 B,
  others +37 B) and −1,750 B of unnamed literal-pool and alignment bytes;
  −34,139 + 133 − 1,750 = −35,756 B.
- The base ELF is a fresh release build of the same layer-tip tree with the current
  `platformio.ini`. That file now leaves `DISABLE_AFP` commented for the reference board,
  so the base includes afpfs-ng and reads 4,724,125 B Flash / 104,300 B RAM rather than the
  4,642,261 B / 102,884 B layer-tip numbers in earlier detail files.

## Verification

- Host differential test (MinGW gcc, old and new `config_ext.h` with the same host OS
  overrides): a harness runs the `VFSCommands.cpp` SQL paths — schema creation, inserts,
  UPDATE, FTS5 `delete-all` and rebuild, 6 FTS5 prefix queries, 4 LIKE queries, `SUM`,
  scanned/pending directory selects, status insert/select, INSERT OR IGNORE and
  INSERT OR REPLACE. Both builds produced identical output on all 52 lines. The only
  differences are two rejected statements that are outside the caller's SQL:
  `SELECT json('{"a":1}')` and `SELECT date('now')` now return an error.
- Build is clean: the 35 baseline warnings are identical and sqlite3 adds none after
  `-Wno-empty-body`.
- `compile_commands.json` was not kept: PlatformIO removed the build directory when
  `platformio.ini` was restored after the build. The flags are set in
  `components/sqlite3/CMakeLists.txt`; the symbol changes confirm the `SQLITE_OMIT_*`
  defines reached the compiler.
- No hardware test covers this change. The connected `fujiloaf-rev0` build on COM7 sets
  `DISABLE_LOCATEDB`, so it does not link sqlite3; the `freenove-esp32-s3-wroom-1` board
  was not connected.
- Not flashed to hardware; C64 not checked.
