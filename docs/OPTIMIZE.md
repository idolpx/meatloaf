# Optimizing Meatloaf components and source files

This guide records how to reduce the release image of Meatloaf in a safe, repeatable way. It
covers both Meatloaf source files (`lib/`, `src/`) and third-party components (`components/`).
Read `AGENTS.md` first; its rules still apply.

## Contents

- [Hard rules](#hard-rules)
- [Where the size comes from](#where-the-size-comes-from)
- [Measure a change](#measure-a-change)
- [Find the component and the file](#find-the-component-and-the-file)
- [Choose a lever](#choose-a-lever)
- [Verify behavior](#verify-behavior)
- [Compare old and new ELFs](#compare-old-and-new-elfs)
- [Branch, commit and close-out](#branch-commit-and-close-out)
- [Completed component branches](#completed-component-branches)
- [Quick checklist](#quick-checklist)
- [References](#references)

## Hard rules

- Do not grow release Flash, RAM, `.iram0.text`, or the size of any IRAM fast-loader symbol.
- Keep behavior the same. The C64 must see the same bytes, timing and messages. If a change
  must alter behavior, stop and ask.
- Do not claim a speedup without a timing measurement. If a size change makes a path slower,
  measure it and say so.
- Do not touch timed IEC / fast-loader code unless the change is checked on real hardware.
  `docs/superpowers/plans/2026-12-24-code-size-cleanup-phase4.md` lists the fast-loader
  functions that must keep their exact code and size.
- Keep vendored license headers as they are. Do not add comments to a vendored file header.
  Build files (`components/<name>/CMakeLists.txt`) and Meatloaf port headers may be edited.
- New Meatloaf source files need the GPL v3 header from `AGENTS.md`.
- Commit messages have no AI agent attribution: no "Generated with ..." line and no
  `Co-Authored-By` trailer. See `AGENTS.md` on `main`, section "No AI attribution".
- `platformio.ini` is untracked and must end at `build_type = debug ;debug ;release` (line
  124). Do not commit it. Do not commit `sdkconfig.*` changes from a build.
- Do not push commits unless the user asks.

## Where the size comes from

The firmware uses PlatformIO with ESP-IDF 5.5.3 and GCC 14.2.0.

- Most board `sdkconfig` files (25 of 29, including the reference board
  `freenove-esp32-s3-wroom-1`) select `CONFIG_COMPILER_OPTIMIZATION_DEBUG=y`. Both debug
  and release builds then compile with `-Og`, not `-O2` or `-Os`. A component gets `-Os`
  only when its CMake target asks for it: `opt/expat` adds it in
  `components/expat/CMakeLists.txt`, `opt/mdns` adds it in
  `components/mdns/CMakeLists.txt` (see
  `git show opt/mdns:components/mdns/CMakeLists.txt`), and `opt/libnfs`, `opt/libsmb2`,
  `opt/zlib`, `opt/afpfs-ng`, `opt/bzip2`, `opt/esp_littlefs`, `opt/fsplib`, `opt/led_strip`,
  `opt/liblzma`, `opt/lz4` and `opt/monocypher` add it in their component
  `CMakeLists.txt`. Each completed change was developed on its own `opt/<name>` branch; all
  completed branches are now applied on `main`.
- First-party `lib/` sources are globbed by `src/CMakeLists.txt` into the ESP-IDF CMake
  target `__idf_src`. `opt/central-os` builds selected source directories for size with
  one forced-include header (`include/os_optimize.h`, guarded by `ESP_PLATFORM` and
  `__GNUC__`) and one path-filtered pre extra script (`os_optimize.py`, wired as
  `pre:os_optimize.py` in `[esp32_base]` `extra_scripts`). The script adds `-include`
  only for the selected paths through SCons `CCCOM`/`CXXCOM`; PlatformIO build
  middlewares do not see the ESP-IDF `__idf_src` targets. Selected paths are
  `lib/device/iec/`, `lib/meatloaf/media/` (excluding vendored `media/disk/gcr/`),
  `lib/meatloaf/service/cast.cpp` + `cast/`, `lib/vdrive/`, `lib/console/`,
  `lib/meatloaf/network/` and `lib/www/`.
- `build_type = release` in `platformio.ini` (line 124) selects the release build type. Use
  it for all size measurements.
- The reference board for size work is `freenove-esp32-s3-wroom-1` (ESP32-S3-WROOM-1-N16R8).
  `platformio.ini` selects the user's board, so pass `-e freenove-esp32-s3-wroom-1` to
  PlatformIO.
- The linker runs garbage collection: a function or table that the program never references
  is not in the ELF and costs nothing. Fix only what the linked ELF contains.

## Measure a change

### Build

`pio` is not on `PATH` on this machine. Use `~/.platformio/penv/Scripts/pio.exe`. Redirect
the full log to a file and check the exit code; never pipe `pio` through `head` or `tail`.

Build and save the base release ELF from the branch base **before** you edit any file, as
`$TMPD/elf-<name>-base`. If an earlier session already saved one, check that it is from the
same base commit. Build the optimized ELF the same way and save it as `$TMPD/elf-<name>`.
All comparisons below need both files.

```bash
TMPD=<temp folder outside the repo>
cp platformio.ini "$TMPD/platformio.ini.before-<name>"
sed -i '124s/build_type = debug ;debug ;release/build_type = release ;debug ;release/' platformio.ini
~/.platformio/penv/Scripts/pio.exe run -e freenove-esp32-s3-wroom-1 --disable-auto-clean \
  > "$TMPD/build-<name>.log" 2>&1; echo $? > "$TMPD/build-<name>.exit"
cp .pio/build/freenove-esp32-s3-wroom-1/firmware.elf "$TMPD/elf-<name>"
cp "$TMPD/platformio.ini.before-<name>" platformio.ini
```

- A cold build takes about 16 minutes. An incremental build takes about 2 to 3 minutes. Run
  long builds in the background and poll the exit file.
- The VS Code PlatformIO extension can wipe `.pio/build/<env>` when `platformio.ini`
  changes. Copy the ELF and the log out of `.pio/` as soon as the build ends.
- Restore `platformio.ini` to `build_type = debug ;debug ;release` right after the build.
- When a component source file is added or removed, delete
  `.pio/build/<env>/CMakeCache.txt` or the build directory first: the source glob is cached.
- If a build modifies a tracked `sdkconfig.<env>`, revert it with
  `git checkout -- sdkconfig.<env>`.
- Windows Python cannot open `/tmp/...` paths. Pass Windows paths
  (`C:/Users/<user>/AppData/Local/Temp/...`) when a Python script reads or writes files.

### Read the numbers

The PlatformIO summary prints the Flash and RAM totals:

```text
RAM:   [===       ]  31.4% (used 102884 bytes from 327680 bytes)
Flash: [====      ]  44.0% (used 4615385 bytes from 10485760 bytes)
```

Get the section sizes with `xtensa-esp32-elf-size -A`:

```bash
SZ=~/.platformio/packages/toolchain-xtensa-esp-elf@14.2.0+20251107/bin/xtensa-esp32-elf-size.exe
$SZ -A "$TMPD/elf-<name>" | grep -E '^\.(flash\.text|flash\.rodata|iram0\.text|dram0\.data|dram0\.bss|xt\.lit|xt\.prop) '
```

Record these values for the base ELF and the optimized ELF:

| Value | Base | Opt | Rule |
| --- | ---: | ---: | --- |
| Flash (PlatformIO summary) | | | must not go up (target: go down) |
| RAM (PlatformIO summary) | | | must not go up |
| `.flash.text` | | | code and literal pools |
| `.flash.rodata` | | | constant data and strings |
| `.iram0.text` | | | must not go up |
| `.dram0.data`, `.dram0.bss` | | | must not go up |
| `.xt.lit`, `.xt.prop` | | | Xtensa relaxation sections; report them, but they are not loaded in flash |

The same `bin` directory holds `xtensa-esp32-elf-nm.exe` and
`xtensa-esp32-elf-addr2line.exe`. They show where the bytes are.

### Find the component and the file

Rank components and files by the total size of their symbols in the ELF. Keep the symbols in
a list, not in a dictionary keyed by name: two local symbols in different files can have the
same name.

```python
# rank.py <elf>
import collections
import os
import re
import subprocess
import sys

NM = os.path.expanduser(
    "~/.platformio/packages/toolchain-xtensa-esp-elf@14.2.0+20251107/bin/xtensa-esp32-elf-nm.exe")
A2L = os.path.expanduser(
    "~/.platformio/packages/toolchain-xtensa-esp-elf@14.2.0+20251107/bin/xtensa-esp32-elf-addr2line.exe")

elf = sys.argv[1]
out = subprocess.run([NM, "-S", "--defined-only", elf], capture_output=True,
                     text=True, errors="ignore").stdout
syms = []
for line in out.splitlines():
    p = line.split(None, 3)
    if len(p) < 4 or p[2] not in "tTdDrRbB":
        continue
    try:
        syms.append((int(p[0], 16), int(p[1], 16), p[3].strip()))
    except ValueError:
        pass
locs = subprocess.run([A2L, "-e", elf], input="\n".join(hex(a) for a, _, _ in syms),
                      capture_output=True, text=True, errors="ignore").stdout.splitlines()
groups = collections.Counter()
for (_, size, _), loc in zip(syms, locs):
    f = loc.rsplit(":", 1)[0].replace("\\", "/")
    m = re.search(r"/components/([^/]+)/", f)
    if m:
        g = "components/" + m.group(1)
    elif "/lib/" in f:
        g = "lib/" + f.split("/lib/")[1].split("/")[0]
    elif "/framework-espidf/" in f:
        g = "esp-idf"
    else:
        g = "other"
    groups[g] += size
for g, v in groups.most_common(30):
    print(f"{v:8d} {g}")
```

Then list the largest symbols in the chosen component:

```bash
NM=~/.platformio/packages/toolchain-xtensa-esp-elf@14.2.0+20251107/bin/xtensa-esp32-elf-nm.exe
$NM -C -S --size-sort "$TMPD/elf-<name>" | grep -iE '<pattern>' | tail -40
```

Sizes to look for:

- large functions (a switch that becomes a table, duplicated blocks, debug or CLI code);
- large constant tables (character tables, compressed data, strings): `nm` types `d`, `D`,
  `r` and `R` are data or rodata;
- strings in `.flash.rodata` with no symbol: account for them as "unnamed" bytes when you
  reconcile the totals;
- `nm` types `t`/`T` are functions, `d`/`D`/`r`/`R` are data and rodata, `b`/`B` are bss.

Snapshot of the largest attributed groups in the base release ELF `8d7c217d` (before the
`opt/*` branches; re-run the script on the current base before choosing). That build was
Flash 4,642,261 B and RAM 102,884 B on `freenove-esp32-s3-wroom-1`.

| Group | Bytes | Status / note |
| --- | ---: | --- |
| `components/sqlite3` | 416,367 | already builds with `#pragma GCC optimize("Os")` and `SQLITE_OMIT_*` in `components/sqlite3/private_include/config_ext.h`; read the config before changing flags |
| `lib/meatloaf` | 365,670 | first-party source; see the source-level rules |
| `components/libssh` | 244,032 | `opt/libssh` done (−81,460 B from its base) |
| `components/gumbo` | 230,086 | `opt/gumbo` done (−138,396 B from its base) |
| `components/libarchive` | 178,328 | `opt/libarchive` done (−13,968 B from its base) |
| `components/mbedtls` | 136,357 | |
| `components/tapclean` | 115,861 | `opt/tapclean` done (−10,476 B from its base) |
| `components/lwip` | 106,792 | |
| `lib/device` | 94,542 | first-party source |
| `lib/bus` | 83,513 | first-party source; IEC timing code is protected |
| `components/expat` | 77,950 | `opt/expat` done (−26,876 B from its base) |
| `components/libnfs` | 73,704 | `opt/libnfs` done (−13,896 B from its base) |
| `lib/vdrive` | 71,117 | first-party source |
| `lib/console` | 68,021 | first-party source |
| `components/wpa_supplicant` | 66,438 | |
| `components/afpfs-ng` | 62,786 | `opt/afpfs-ng` done (−4,072 B from its base) |
| `components/libsmb2` | 60,700 | `opt/libsmb2` done (−16,248 B from its base) |
| `components/zstd` | 59,794 | `opt/zstd` done (−20,080 B from its base) |
| `lib/www` | 37,384 | first-party source |
| `components/mdns` | 34,144 | `opt/mdns` done (−2,284 B from its base) |
| `components/zlib` | 33,921 | `opt/zlib` done (−6,804 B from its base) |
| `components/esp_littlefs` | 25,828 | |
| `components/monocypher` | 23,599 | |
| `components/liblzma` | 21,077 | |
| `components/bzip2` | 15,482 | |

Thirty-five `opt/<name>` branches were created. Of these, 33 are applied on `main`:
23 branch from the layer tip `d180e8f9`, six newer branches (nlohmann, hagl,
hagl_esp_mipi, libiscsi, retropixels, esp32-I2Cbus) branch from `dadfa9dd`, and four
newer branches (lzma, openai, st7789, tjpgd3) branch from `51678acb`. The four applied
branches were deleted after apply. `opt/nlohmann` cuts 44,728 B Flash in the reference
build and does not change RAM, while the other applied branches cover components that
are off in the reference build. The lzma, openai, st7789 and tjpgd3 components are not
linked in the reference image, so their release delta is 0 B, while their component
object text falls by 12,262 B, 4,794 B, 21,019 B and 1,149 B. A fresh release build of
`51678acb` and the combined build of those four both measured 4,239,317 B Flash and
102,212 B RAM with 35 warnings; a clean release rebuild at `3aac373a` with them applied
measured 4,240,757 B Flash and 102,204 B RAM with 35 warnings (1,440 B of repeat-build
link-order drift in other symbols, with no linked code from the four components). Two
branches still have no commit: ArduinoJson (header-only, unused) and hagl_hal
(include-path shim, no sources); both placeholder branches stay empty at `d180e8f9`. See
[docs/optimize/README.md](optimize/README.md).

## Choose a lever

Pick the simplest lever that removes the most bytes without changing behavior, measure it,
then stop. The examples below are from the `opt/*` commits; `git log opt/<component>` has
the full messages.

### 1. Component compile options

Add options on the component target in `components/<component>/CMakeLists.txt`, next to the
existing target definitions, with a short comment that says why:

```cmake
# Size: ...
target_compile_options(${COMPONENT_LIB} PRIVATE -Os)
```

- `opt/mdns`: `-Os` on the mDNS component. The component code shrank by 3,677 B; release
  Flash changed by −2,284 B (the rest is link-order drift). The mDNS task may run a little
  slower.
- `opt/expat`: `-Os` plus `XML_MIN_SIZE`. Expat symbols shrank 77,950 → 50,270 B
  (−27,680 B); release Flash −26,876 B.
- When both `-Og` and `-Os` reach the compiler, `-Os` wins (`-ggdb -Og -Os` in the DWARF
  producer). Check `compile_commands.json` in `.pio/build/<env>/` for the real command.
- `-Oz` gave the same object sizes as `-Os` for expat in a local compile test. Use `-Os`,
  as mdns and expat do.
- Some components already set their own optimization inside the source (sqlite3 has
  `#pragma GCC optimize("Os")` in `components/sqlite3/private_include/config_ext.h`). Check
  first so you do not duplicate it. The comment in that file saying the builder ignores
  per-component `-O` options is old; the mdns and expat builds show `-Os` in
  `compile_commands.json` and in the DWARF producer, so the target option works.

### 2. Vendored library options

Read the library's build files and configuration headers for options that remove unused
codec variants or use a smaller generic implementation. Set them on the component target:

```cmake
target_compile_definitions(${COMPONENT_LIB} PRIVATE OPTION=1)
```

- `opt/zstd`: `HUF_DISABLE_FAST_DECODE=1`, `HUF_FORCE_DECOMPRESS_X1=1`,
  `ZSTD_FORCE_DECOMPRESS_SEQUENCES_SHORT=1`. Release Flash −20,080 B. All variants decode
  the same bytes; large literal blocks and long histories may decode a little slower.
  `HUF_DISABLE_FAST_DECODE` only removes a 64-bit fast loop that returns at once on the
  32-bit target.
- `opt/expat`: `XML_MIN_SIZE`. Builds one generic tokenizer instead of a 1-byte copy and two
  2-byte copies. All encodings stay available. Byte classification becomes a function call
  per byte, so XML parsing is slower (about 1.4× on the host for a 1.6 MB document).

Before you enable an option, prove in the library source what it removes and that the
remaining path produces the same result.

### 3. Remove dead code on ESP32

Prove a path can never run in this build, then compile it out with `#ifdef ESP_PLATFORM`
(or the matching feature macro). Keep the other path so shared vendored code still builds
elsewhere.

- `opt/libarchive`: `archive_string_normalize_D` and its 11,172 B table are only used on
  `__APPLE__` or by an internal setter that does not exist in this build. Replace the
  program-filter path with the error a failed child spawn gives, so the linker drops the
  filter, the child helpers and the `printf`. Release Flash −13,968 B (`.rodata` −11,344 B,
  `.text` −2,624 B).
- Do not remove a path just because Meatloaf "probably" does not call it: show that no call
  path can reach it, or make the leaf return the same error and let the linker drop the
  callers.

### 4. Embedded-only text and CLI code

Compile out text and tables that only the command-line tool or a report uses when the build
does not need them.

- `opt/tapclean`: shrink the CLI-only loader switch table, use a pointer table for loader
  names, and compile out the unused info report formatting in the embedded build. Release
  Flash −10,476 B, across 70 small scanner files.
- Do not reword user-visible messages merely to save bytes.

### 5. Shrink or replace data tables

- **Generated lookup tables.** `opt/gumbo` replaced the gperf table (2,231 HTML named
  character references in a 12,647-slot wordlist, a 12,647-byte length table and an 18.9 KB
  string pool, about 183 KB) with a sorted table and a binary search. Release Flash
  −138,396 B. Verify every entry, prefixes and suffixes, and random inputs against the old
  lookup.
- **Packed tables.** `opt/libssh` stored 425 ed25519 affine points as 256 B each (one byte
  per slot in `uint32_t v[32]` `fe25519` limbs). Pack them as 64 bytes (x[32], y[32]) and
  unpack on use. Table 108,800 → 27,200 B; release Flash −81,460 B; code +140 B; ed25519
  signing is slightly slower. Check the unpack invariants on every entry (here: the high
  bit of each coordinate's last byte is clear, so `fe25519_unpack` gives the same limbs).
- Generate new tables from the old source with a one-off script; do not type them by hand.
  Keep the generated file's license header as the project requires.

### 6. First-party source files

For `lib/`, `src/` and other Meatloaf-owned code:

- Replace a long `switch` with a lookup table when it is a mapping, not logic. `opt/ps2`
  replaced the 95-case `PS2Keyboard::type()` switch (1,812 B) with a 95-entry table plus a
  191 B function and a 190 B table. Verify the table row by row against the old mapping.
- Share identical blocks and fold error paths: `opt/mlff` shared two NVS setup blocks,
  merged duplicate `printf` calls with the same output, dropped an unused counter and folded
  a duplicate failure path: −52 B.
- Avoid copies: take `std::string` and other inputs by const reference, append into the
  caller's vector, edit `toLower` in place, and stop copying node lists on lookups.
  `opt/gumbo-query` did this for −796 B and kept `native/test_html_query` passing.
- Avoid temporary strings and heap arrays in helpers: phase 3 rewrote `mstr` prefix, suffix,
  contains, split and join helpers, wildcard compare, `PeoplesUrlParser` and URL query
  lookup without `stringstream`, vectors or per-call copies. Add a native characterisation
  suite before changing a parser (`test/native/test_PeoplesUrlParser`, `test_EdUrlParser`,
  and others).
- Use ROM or library helpers when results are bit-identical: `esp_rom_crc32_le`,
  `esp_rom_md5`, mbedtls SHA-1. Keep the existing software path for native builds behind
  `#if defined(ESP_PLATFORM) && !defined(TEST_NATIVE)`. Do not use `esp_rom_crc16_*` for the
  fast-loader CRC: `iecCrc16Update()` uses reflected `0xA001`, which no ROM variant matches.
- Reduce assert or debug text only where behavior is the same (nlohmann `JSON_ASSERT` still
  aborts, but no longer prints the assert text).
- Do not touch timed IEC fast-loader routines or move code out of IRAM to save flash. See
  `docs/superpowers/plans/2026-12-24-code-size-cleanup-phase4.md`.

## Verify behavior

Measure first, then prove behavior did not change. Embedded code is not easy to run under a
debugger, so host builds and native tests are the main tools.

### Host differential tests

Compile the old and new code for the host with MinGW gcc (`/tmp/mingw/mingw64/bin/gcc.exe`,
or put `/tmp/mingw/mingw64/bin` on `PATH`). Run the same inputs and diff the outputs and exit
codes.

Cover these, depending on the code:

- every branch of the replaced code (all table rows, every encoding, every switch case);
- edge values: 0, 1, max, `0xFF`, negative values, empty input, malformed input;
- streaming or chunked input at several chunk sizes (1, 5, 13, 64, whole buffer) when a
  parser processes buffers;
- a random or mutation fuzz set against the old implementation (hundreds of inputs);
- output traces: callbacks, errors, line and column numbers, return values, packed bytes.

Examples already done:

- libssh: old and new `ge25519_scalarmult_base()` returned the same packed point for 300
  scalars (random plus edge values).
- expat: identical callback traces, errors and positions for 22 documents × 4 chunk sizes
  and 600 random or fuzzed inputs × 4 chunk sizes, plus every high byte/UTF-8/UTF-16 edge
  case.
- zstd: both builds decoded a 416-frame corpus to the same bytes (13,997 checks each),
  including one-shot and streaming with many chunk sizes.
- gumbo: all 2,231 entries, all prefixes and suffixes, and 200,000 random strings matched.

For a table, keep the old and new lookup side by side in the harness. For code with several
paths, log which path ran so you know the tests reached them. For a timing trade-off, time
the same input on old and new on the host and report the relative cost (expat: about 1.4×
on a 1.6 MB WebDAV response). Host timing is not ESP32 timing.

### Native tests

Where a native test suite covers the code, run the focused suite, for example:

```bash
export PATH="/tmp/mingw/mingw64/bin:$PATH"
~/.platformio/penv/Scripts/pio.exe test -e native -f native/test_html_query
```

Keep the native build working when adding device-only code: guard ROM calls with
`#if defined(ESP_PLATFORM) && !defined(TEST_NATIVE)` and keep the existing code for the
host. If a test binary is locked (`Access is denied` on `program.exe`), stop the old
`program` process first.

### Hardware checks

When the board is connected and the change affects runtime behavior, flash the build and
test it: the S3 board `freenove-esp32-s3-wroom-1` (COM3 in the design doc) and the
`fujiloaf-rev0` board on COM7. For C64-visible changes (IEC, fast loaders, directory
listings, file streams), a C64 check is required; a boot or console check alone does not
verify the bus. When you cannot check on hardware, write it in the commit message exactly:
"Not flashed to hardware; C64 not checked." (or "Hardware not checked.").

## Compare old and new ELFs

Build the optimized release ELF and compare it with the saved base ELF:

1. Flash and RAM totals from the two PlatformIO logs.
2. Section sizes from `size -A` (table above). Require RAM and `.iram0.text` to stay the
   same or shrink.
3. Symbol sizes. Reconcile the whole change, because a clean build regenerates the link line
   and Xtensa linker relaxation moves unrelated symbols slightly:
   - Sum the sizes of the symbols attributed to the changed component or file in the base
     ELF and in the optimized ELF (`addr2line -e ELF`). That is the component's real delta.
   - Sum the same for all other symbols. That is link-order drift; it can be positive or
     negative. Do not report it as part of the optimization.
   - Unnamed literal-pool and alignment bytes are the difference between the Flash delta
     and the total symbol delta. Report them.
   - Check the arithmetic:
     `component delta + non-component drift + unnamed/alignment = Flash delta`.
   - Use the list-based accounting from the ranking script; do not key symbols by name
     (local symbols can share a name).

   Worked example (expat): Flash −26,876 B; expat symbols −27,680 B; non-expat symbols
   +1,843 B (gumbo +1,925 B); unnamed literal-pool and alignment −1,039 B;
   −27,680 + 1,843 − 1,039 = −26,876 B. Example (zstd): a rebuild after CMake reordered the
   link line measured +1,628 B of unrelated gumbo relaxation drift with the same object
   files; report that separately.

4. Record the component's internal symbol changes: removed symbols and their total bytes,
   added symbols and their total bytes, and notable resized functions. Example (expat): 90
   expat symbols removed (28,657 B), 18 added (1,159 B).
5. Check warnings: compare the warning lines of the base and optimized logs. The optimized
   build must add no new warning. The count can stay the same as the base.
6. Confirm the intended flags are in the build: `compile_commands.json` in
   `.pio/build/<env>/` lists the flags per source, and
   `xtensa-esp32-elf-readelf --debug-dump=info` on the object shows the producer string.

## Branch, commit and close-out

- Start from the current optimization base (`main`). Use one component per branch,
  `opt/<component>`. The older `opt/*` branches branch from the layer tip `d180e8f9` on
  `main`; newer branches branch from current `main` when created. The empty
  `ArduinoJson` and `hagl_hal` branches sit at `d180e8f9`. Develop new optimization work
  on a branch, not directly on `main`; the completed branches from this sweep have now been
  applied to `main`.
- Keep each commit small and reversible. The commit message records what changed, why, the
  trade-offs, the measured numbers, the verification, and what was not checked.
- Follow the commit-message rule in `AGENTS.md` (on `main`): no AI agent attribution, no
  "Generated with ..." line, no `Co-Authored-By` trailer.
- Example message shape:

  ```text
  expat: build for size with one generic tokenizer

  <why and what; what is slower, if anything>

  Release Flash: 4,642,261 -> 4,615,385 B (-26,876 B).
  .flash.text ...; .flash.rodata ...; RAM ...; .iram0.text ...
  <component> symbols in the ELF: 77,950 -> 50,270 B (-27,680 B).
  The rest of the net change is link-order drift ... (+... B ...,
  -... B unnamed literal-pool and alignment bytes; ... = ... B).
  <flags and warnings note>.

  Verified on the host: ... Not flashed to hardware; C64 not checked.
  ```

- Close-out checks: `platformio.ini` line 124 is `build_type = debug ;debug ;release`;
  `git status` shows no unintended files (no `sdkconfig.*` changes, no temporary files); the
  saved ELF and log are in the temp folder, not in the repo; do not push unless asked.
- If an audit is requested, run it once, fix the findings you agree with, check them, and do
  not re-audit.

## Completed component branches

| Branch | Change | Release Flash delta | Notes |
| --- | --- | ---: | --- |
| `opt/mlff` | shared NVS setup, merged duplicate prints | −52 B | |
| `opt/ps2` | 95-entry typing table; shared mouse helpers | −1,256 B | PS/2 hardware not checked |
| `opt/gumbo-query` | const references, append in place | −796 B | `native/test_html_query` passes |
| `opt/tapclean` | smaller loader tables; no report text in embedded build | −10,476 B | |
| `opt/libarchive` | drop dead NFD path and program-filter machinery | −13,968 B | `.flash.rodata` −11,344 B |
| `opt/gumbo` | sorted character-reference table | −138,396 B | verified 2,231 entries plus fuzz |
| `opt/zstd` | one Huffman and one sequence decoder | −20,080 B | large blocks may decode slower |
| `opt/mdns` | component built with `-Os` | −2,284 B | may run a little slower |
| `opt/libssh` | packed ed25519 base-point table | −81,460 B | signing slightly slower |
| `opt/expat` | `-Os` plus `XML_MIN_SIZE` | −26,876 B | XML parsing about 1.4× slower on host |
| `opt/libnfs` | build with `-Os`, const null verifier | −13,896 B | host XDR test; not on hardware |
| `opt/libsmb2` | build with `-Os`, sorted error-name table | −16,248 B | host differential test, 201,535 checks |
| `opt/zlib` | build with `-Os`, byte-wise CRC-32 | −6,804 B | host test incl. `gz*`; console check on `fujiloaf-rev0` (debug); CRC-32 4.3×, inflate 1.3× slower on host |
| `opt/afpfs-ng` | component built with `-Os` | −4,072 B | not flashed to hardware; C64 not checked |
| `opt/bzip2` | component built with `-Os` | −1,596 B | host decoder test; not flashed to hardware |
| `opt/central-os` | one forced include for cast, media, IEC device, vdrive, console, network and www sources | −50,404 B | all 951 IRAM symbol entries unchanged; not on hardware |
| `opt/esp_littlefs` | component built with `-Os` | −3,364 B | not flashed to hardware; C64 not checked |
| `opt/fsplib` | component built with `-Os` | −188 B | host packet and parser test; not flashed to hardware |
| `opt/led_strip` | component built with `-Os` | −400 B | no source change; host differential test; LED strip checked on `fujiloaf-rev0` |
| `opt/liblzma` | component built with `-Os` | −2,108 B | host decoder test; not flashed to hardware |
| `opt/lz4` | component built with `-Os` | −176 B | host block/frame test; not flashed to hardware |
| `opt/monocypher` | component built with `-Os` | −3,100 B | host crypto test; not flashed to hardware |
| `opt/sqlite3` | omit unused SQL features; drop memsys5 allocator | −35,756 B | host SQL test; RAM −2,096 B |

Baselines differ between branches (each branch was measured against its own base; the ten
older branches used a fresh `8d7c217d` build; `opt/libnfs`, `opt/libsmb2` and `opt/zlib`
used the layer work rebased on `main`, 4,645,921 B Flash and 103,476 B RAM; the nine newer
component branches used a fresh layer-tip build with the current `platformio.ini`,
4,724,125 B Flash and 104,300 B RAM; `opt/central-os` used 4,724,389 B Flash and 104,300 B
RAM). The deltas above are the measured deltas recorded in each commit message. All
completed `opt/*` branches are applied on `main`. For the 23-branch snapshot above, a
combined release build on `main` with those branches applied (with `pre:os_optimize.py`
added to local `platformio.ini`) measured 4,280,933 B Flash and 102,124 B RAM, with 35
warnings, the same as the pre-branch build, and `.iram0.text` (122,471 B) and all 951
IRAM symbol entries unchanged. The detail files, the later applied branches and the
latest clean rebuild totals are in [docs/optimize/README.md](optimize/README.md).

## Quick checklist

1. Save a base release ELF and log (reference board, `build_type = release`).
2. Rank components and files; pick the largest reachable target.
3. Pick the simplest lever: compile flag, then library option, dead code, table, source
   simplification.
4. Build release; save ELF and log; restore `platformio.ini` to debug.
5. Compare Flash, RAM, sections and symbols; require no RAM or IRAM growth; reconcile drift.
6. Verify behavior on the host (corpus, edge cases, chunk sizes, fuzz) and run focused
   native tests.
7. Check for new warnings and confirm the flags reached the compiler.
8. State what was not checked (hardware, C64).
9. Commit on `opt/<component>` with the measured numbers and no AI attribution.
10. Clean up: `platformio.ini` debug, no `sdkconfig.*` changes, no temp files in the repo.

## References

- `AGENTS.md` (on `main`): license headers, commit-message rule, PlatformIO traps, native tests.
- `docs/superpowers/specs/2026-12-24-code-size-and-cleanup-design.md`: goals, constraints and
  the layer list for the code size sweep.
- `docs/superpowers/plans/2026-12-24-code-size-cleanup-phase1.md` through
  `phase4.md`: the layer plans, baseline snapshots and protected IEC/fast-loader code.
- `git log opt/<component>`: full commit messages for each completed component branch.
