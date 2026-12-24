# Code size, memory and duplication clean-up, phase 4 (layer 6: IEC / fast-loader) — implementation plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Remove flash-resident duplication, copies and dead table rows in the IEC device and fast-loader control paths, without changing C64-visible behaviour or touching timed IRAM byte loops.

**Architecture:** Evidence is from the saved release ELF snapshots `$TMPD/elf-phase3-task8` (Flash 4,642,829 / RAM 102,884) and `$TMPD/elf-phase3-debug`, plus the review-cut ELF snapshot `$TMPD/elf-phase3-review` (Flash 4,642,833 / RAM 102,884). The review cut restores the parser split helper bodies (three parser functions 173 B smaller in total, with +177 B elsewhere in `.flash.text`) and trims tests; the IEC/fast-loader symbol inventory below is identical in `.iram0.text` and `.flash.rodata`. Each task starts with characterisation tests where the code is covered natively, then a small reversible edit, a release build size check, and a hardware check on the real C64. No task may increase release Flash or RAM, grow `.iram0.text`, or change the size of any IRAM fast-loader function.

**Tech Stack:** C++17 (ESP-IDF 5.5.3, GCC 14.2.0), PlatformIO (`~/.platformio/penv/Scripts/pio.exe`), Unity native tests.

**Spec:** `docs/superpowers/specs/2026-12-24-code-size-and-cleanup-design.md` (layer 6).

## Measured inventory (release snapshot `$TMPD/elf-phase3-task8`)

Sections from `xtensa-esp-elf-size -A "$TMPD/elf-phase3-task8"`:

| Section | Size (bytes) |
| --- | ---: |
| `.iram0.text` | 120,819 |
| `.flash.text` | 3,499,670 |
| `.flash.rodata` | 965,636 |
| `.dram0.data` | 55,676 |
| `.dram0.bss` | 47,208 |

`elf-phase3-review` has the same section sizes except `.flash.text` = 3,499,674 (+4 B); Flash 4,642,833 / RAM 102,884.

Group totals from `xtensa-esp-elf-nm -C -S --size-sort` (sum of symbols by class prefix):

| Group | Functions | Flash bytes | IRAM bytes |
| --- | ---: | ---: | ---: |
| `IECBusHandler::` | 194 | 32,519 | 29,444 |
| `IECFileDevice::` | 48 | 4,349 | 0 |
| `iecDrive::` | 80 | 13,455 | 0 |
| `iecChannelHandler*::` | 43 | 6,551 | 0 |
| `CbmDos::` | 57 | 12,791 | 0 |
| `iecFuji::` | 124 | 22,892 | 0 |
| `iecNetwork::` | 33 | 7,021 | 0 |
| fast-load detect (`IECFastLoadDetect`, `iecCrc16Update`, names) | 7 | 694 | 0 |

Flash-resident targets:

| Symbol | Size | Note |
| --- | ---: | --- |
| `iecDrive::open(uint8_t, const char*, uint8_t)` | 0xfb2 (4,018 B) in debug, 0xb9a (2,962 B) in release | Builds `std::string(cname)`, copies `req.name`, then runs the full open path |
| `iecChannelHandlerDir::readBufferData()` | 0xa1c (2,588 B) | Copies entry name and extension eagerly; builds header/NFO lines from temporary strings |
| `IECFileDevice::isFastLoaderRequest(const char*)` | 0x496 (1,174 B) | Repeated signature-claim blocks |
| `IECBusHandler::handleFastLoadProtocols()` | 0x48a (1,162 B) | Repeated transfer teardown blocks; flash-resident |
| `parseOpenSpec(uint8_t, const std::string&)` | 0x32a (810 B) | Copies raw input, field strings and erases prefixes |
| `IECBusHandler::runFastLoader(...)` | 0x23d (573 B) | Dispatch only; leave unless a measured duplicate appears |
| `IECFastLoadDetect::memWrite(...)` | 0x151 (337 B) | Detection loop and capture; leave |
| `IECFastLoadDetect::memExec(...)` | 0x9b (155 B) | Table lookup; leave |
| `iecCrc16Update(uint16_t, uint8_t)` | 0x31 (49 B) | Reflected `0xA001` CRC; must stay hand-written (no matching ROM CRC-16) |
| `iecChannelHandlerDir::addExtraInfo(std::string, std::string)` | 0xc3 (195 B) | Takes both arguments by value and shifts `text` with `erase(0, n)` per 16-byte chunk |

Fast-loader tables and rodata:

| Symbol | Size | Note |
| --- | ---: | --- |
| `s_crcTable` | 0x1e4 (484 B) | 121 entries including the `IEC_FLV_NONE` end marker; no duplicate CRC rows |
| `s_handlerTable` | 0x198 (408 B) | 102 entries; `s_handlerTableLen` uses the length instead of a sentinel |
| `IECFileDevice::isFastLoaderRequest` signature tables | 396 B named + 72 B anonymous SpeedDOS table = 468 B | 9 named `PROGMEM` arrays (Epyx, AR6, FC3, Hypra); the 18-row SpeedDOS table is inlined/anonymous in release |
| `s_captureTable` | 0x12 (18 B) | 2 rows plus sentinel; leave |
| `iecFastLoadFamily::families` | 0x41 (65 B) | Indexed by variant; leave |
| `iecFastLoadName` | absent in release; 0x1d function + 0x104 names table in debug | Already garbage-collected in release; do not add a call to it |

`handleFastLoadProtocols()` lookup detail: `memExec()` scans `s_handlerTable` in order and breaks at the first row where `variant == want && address == address`. The catch-all entry `{0x0205, IEC_FLV_NONE, 0}` at `fastload.cpp:328` is unconditional and therefore shadows the later `{0x0205, IEC_FLV_NONE, 1}` row at line 350 and the two identical `{0x0205, IEC_FLV_NONE, 0}` rows at lines 403 and 419. Only the two exact duplicate rows are safe to remove in this pass (8 B). The differently parameterised row at line 350 needs a separate review and is not changed here.

Largest IRAM fast-loader functions (must not be edited in this plan):

| Symbol | Size |
| --- | ---: |
| `IECBusHandler::transmitFC3Bytes(unsigned char*)` | 0x7d6 (2,006 B) |
| `IECBusHandler::transmitGeosByte(unsigned char, unsigned char)` | 0x6ba (1,722 B) |
| `IECBusHandler::transmitJiffyByte(unsigned char)` | 0x430 (1,072 B) |
| `IECBusHandler::transmitJiffyByteHost(unsigned char, bool)` | 0x425 (1,061 B) |
| `IECBusHandler::transmitJiffyBlock(unsigned char*, unsigned char)` | 0x3ee (1,006 B) |
| `IECBusHandler::transmitAR6Byte(unsigned char, bool)` | 0x3ea (1,002 B) |
| `IECBusHandler::transmitIECByteHost(unsigned char, bool, bool)` | 0x3c8 (968 B) |
| `IECBusHandler::receiveJiffyByteHost(unsigned char&, bool&)` | 0x3a7 (935 B) |

No-touch findings from the snapshots:

- Do not rewrite any `IECBusHandler::transmit*` / `receive*` timed byte loop, or move one out of IRAM. They account for 29,444 B of IRAM and are hardware-timed. Prior per-file `-Os` experiments on session files increased IRAM; do not repeat them.
- Do not touch `iecFastLoadName` or `iecFastLoadFamily`: the release image already drops the name function/table, and the family table is 65 B of indexed lookup.
- Do not bulk-rewrite `CbmDos` (12,791 B), `iecFuji` (22,892 B) or `iecNetwork` (7,021 B). They are command/JSON/HTTP feature adapters full of unique literals, not byte-timed fast-loader code, and no measured duplicate block exists in them.
- `IECBusHandler::runFastLoader()` and `IECFastLoadDetect::memWrite()`/`memExec()` are small enough that speculative helper extraction would risk growth; leave them unless a concrete duplicate appears.

## Global Constraints

- Reference board `freenove-esp32-s3-wroom-1`. Saved release baseline for all deltas: `$TMPD/elf-phase3-review` (Flash **4,642,833**, RAM **102,884**). The inventory snapshot `elf-phase3-task8` is 4 B smaller in Flash; use `elf-phase3-review` for Task 1 comparisons. Task 1 copies a fresh `$TMPD/elf-layer6-baseline` before any layer 6 source edit.
- `platformio.ini` is gitignored and the user preference is `build_type = debug ;debug ;release`; restore it to `debug` after measurement builds. Set `release` for every measurement build. `git checkout -- sdkconfig.freenove-esp32-s3-wroom-1` if a build modifies it.
- Always build with `--disable-auto-clean`; never pipe `pio` output. Copy `.pio/build/freenove-esp32-s3-wroom-1/firmware.elf` to `$TMPD/elf-layer6-taskN` after each measurement build. `TMPD=$(cat /tmp/ml_build_dir)`.
- Reject any task that increases release Flash, release RAM or `.iram0.text`, or that changes the size of any `IECBusHandler` IRAM symbol. The IRAM check is mandatory, not optional.
- Native tests need MinGW on PATH: `export PATH="/tmp/mingw/mingw64/bin:$PATH"`. If `program.exe` is locked: `powershell.exe -NoProfile -Command 'Get-Process program -ErrorAction SilentlyContinue | Stop-Process -Force'`.
- No C64 is attached to this machine at plan time. COM3 checks are limited to flashing the ESP32, booting to `READY.`, `config load`, `meminfo` and console commands. COM3 alone does **not** verify an IEC bus change: layer 6 is hardware-checked on a real C64, so Tasks 2–5 stay unverified and must not be claimed complete until the C64 checklist is run. Do not run destructive SD commands (`updatedb start`, format).
- No user-visible behaviour change: same CBM DOS OPEN parsing, same directory listing bytes, same fast-loader detection/claim and same teardown order. Add a characterisation test before changing a parser; use exact byte comparison for listing/NFO text.
- Do not edit anything under `components/`. New source files need the GPL v3 header from `AGENTS.md`.
- No claim of speedup without a timing measurement. Report allocations/copies removed plus the measured Flash/RAM delta.
- Branch: keep phase 3 and layer 6 work off `main`. Continue on `phase3-size-cleanup` (or a new branch created from it); `main` stays at phase 2 final `5a1022b0`.

## Review Focus

- `parseOpenSpec()` must keep these current behaviours identical: the input ends at the first NUL; fields split at commas like `util_tokenize()` (`A,,W`, trailing comma, empty name); REL `,L,<byte>` is never a write open; channel 1 is `out` only for non-REL; network `://` on channel >= 2 is `in|out`; prefix order `@`, `:`, `0:`, `/:` relative path, `CD:`/`CD_`/`CD^`/`CD/`; first shifted space `0xA0` ends the name; direct access `#` and `#<digits>`.
- `iecDrive::open()` must keep passing `cname` with C-string NUL semantics. Use a `std::string_view` over the C string, not `(cname, nameLen)`, so an embedded NUL cannot extend the spec.
- Directory listing must emit the same bytes as before: 32-byte main header line, `NFO` extra-info lines, long filenames, x00 header names/types, CBM extension padded/truncated to 5 bytes, host extension ` PRG`/` DIR`, `BLOCKS FREE.`/`BYTES FREE.` footer, and partition footer (`$=P`). The old expression in the NFO line is deliberately odd (`name.substr(4, 16)`); preserve its exact output.
- Fast-loader catch-all lookup must keep returning the same `variant`, `param` and `matched` for every table address: in particular `{0x0205, NONE, 0}`, `{0x020b, NONE, 1}`, `{0x020a, NONE, 2}` and `{0x0209, NONE, 0}`. Do not change table scan order or lookup semantics.
- `isFastLoaderRequest()` claim helper must preserve per-branch state changes. Epyx sets `m_uploadCtr = 0` only; AR6/FC3/Hypra/SpeedDOS also clear `m_eoi` and set `m_channel` 0/1; Dolphin sets `m_channel`/`m_eoi` but does **not** clear `m_uploadCtr`. Debug messages stay unchanged.
- `handleFastLoadProtocols()` teardown order is not uniform. Preserve it exactly:
  - Epyx load, Hypra, Turbodisk: lines HIGH -> close `0xE0` -> clear protocol.
  - SpeedDOS: lines HIGH -> close `0xE0` -> ATN check -> clear protocol (leave special ATN path unchanged).
  - Action Replay 6 load: lines HIGH -> clear protocol -> close `0xE0` only when `res < 0`.
  - Action Replay 6 save, Epyx sector: lines HIGH -> clear protocol.
  - Final Cartridge 3 save: lines HIGH -> clear protocol -> close `0xE1`.
  - Final Cartridge 3 load/image and Epyx header error: clear protocol with no line/close block.
  - Dolphin burst paths: leave unchanged.
- No edits to pin accessors, `delayMicrosecondsISafe`, `waitTimeout`, or any IRAM byte send/receive body.

---

### Task 1: Baseline snapshot and native characterisation for open parsing and detection

**Files:**
- Modify: `test/native/test_dos_parse/test_dos_parse.cpp`
- Modify: `test/native/test_fastload_detect/test_fastload_detect.cpp`

- [ ] **Step 1: Copy the baseline ELF and record sections**

```bash
cd /c/src/meatloaf-specialty
TMPD=$(cat /tmp/ml_build_dir)
cp "$TMPD/elf-phase3-review" "$TMPD/elf-layer6-baseline"
~/.platformio/packages/toolchain-xtensa-esp-elf/bin/xtensa-esp-elf-size -A "$TMPD/elf-layer6-baseline" | grep -E '^\.iram0\.text |^\.flash\.text |^\.flash\.rodata |^\.dram0\.data |^\.dram0\.bss '
NM=~/.platformio/packages/toolchain-xtensa-esp-elf/bin/xtensa-esp-elf-nm
$NM -C -S "$TMPD/elf-layer6-baseline" | grep -E 'IECBusHandler::transmit|IECBusHandler::receive|IECBusHandler::waitTimeout' > "$TMPD/layer6-iram-baseline.txt"
wc -l "$TMPD/layer6-iram-baseline.txt"
```

Expected: `.iram0.text` is no larger than 120,819 B, and the IRAM baseline list contains the timed transmit/receive symbols. Record the Flash/RAM totals from `build-phase3-review.log`.

- [ ] **Step 2: Pin OPEN parsing edge cases before changing it**

Add to `test_dos_parse.cpp`:
- Embedded NUL: `parseOpenSpec(2, std::string("FOO\0BAR,S,W", 11))` has name `FOO`, mode `in` (no `,S,W` after the NUL).
- Prefix order: `@:FOO`, `@0:FOO`, `:FOO`, `0:FOO`, `CD/X`, `CD_X`, `CD^X`, and `/DIR/:FILE` keep their current names/overwrite flags.
- `,L` on channel 1 stays `in`; `,S` on channel 1 stays `out`.

Run before any source edit; all must pass.

- [ ] **Step 3: Pin fast-loader catch-all rows before changing the table**

Add tests to `test_fastload_detect.cpp` that reset the detector, call `memExec` for `0x0205`, `0x020b`, `0x020a`, `0x0209` and `0x0417`, and assert `matched == true`, returned variant `IEC_FLV_NONE` and the current `param` (`0, 1, 2, 0, 0` respectively). Include one repeated `0x0205` call to prove the first match wins across calls. Run before the table edit; all must pass.

- [ ] **Step 4: Run the native suites**

```bash
export PATH="/tmp/mingw/mingw64/bin:$PATH"
powershell.exe -NoProfile -Command 'Get-Process program -ErrorAction SilentlyContinue | Stop-Process -Force' >/dev/null 2>&1
~/.platformio/penv/Scripts/pio.exe test -e native -f native/test_dos_parse -f native/test_fastload_detect > "$TMPD/test-layer6-task1.log" 2>&1; echo "EXIT=$?"
grep -E 'PASS|FAIL|Tests|ERRORED' "$TMPD/test-layer6-task1.log" | tail -20
```

Expected: both suites PASS.

- [ ] **Step 5: Commit**

```bash
git add test/native/test_dos_parse/test_dos_parse.cpp test/native/test_fastload_detect/test_fastload_detect.cpp
git commit -m "add layer 6 open/detection characterisation tests"
```

---

### Task 2: `parseOpenSpec` and `iecDrive::open` without temporary strings

**Why:** `parseOpenSpec` (0x32a) copies `rawIn` into `raw`, allocates `f1`/`f2`, then shifts `name` with repeated `erase(0, n)`. `iecDrive::open` builds `std::string(cname)` for the parser and copies `req.name` again. Every IEC OPEN pays these copies before any file lookup.

**Files:**
- Modify: `lib/device/iec/drive/dos/open_spec.cpp`
- Modify: `lib/device/iec/drive/dos/open_spec.h`
- Modify: `lib/device/iec/drive.cpp`
- Test: `test/native/test_dos_parse/test_dos_parse.cpp`

- [ ] **Step 1: Change the parser to a `std::string_view` input**

Include `<string_view>` in `open_spec.h`; declare `OpenRequest parseOpenSpec(uint8_t channel, std::string_view rawIn);`. In the implementation:
- Make `raw` a `std::string_view` cut at the first NUL, with no `std::string` copy.
- Keep the comma-index arithmetic and represent `f1`/`f2` as `std::string_view` slices. Compare single-letter types and `R`/`W` directly from those views.
- Keep `name` as a view/index range while stripping `@`, `:`, `0:`, `/:`, `CD` and cutting at `0xA0`; do not call `erase`. Set `r.overwrite` at the same points as before. Assign `r.name` once at the end with `assign` from the final range.
- Keep the `://` mode check and direct-access digit check against the view.

Update the test helper `P()` to pass the string directly (the `std::string` conversion is implicit). Do not change test expectations.

- [ ] **Step 2: Remove the two copies in `iecDrive::open`**

Change `parseOpenSpec(channel, std::string(cname))` to `parseOpenSpec(channel, std::string_view(cname))` (explicitly using the C-string constructor to keep NUL semantics; do not use `nameLen`). Change `std::string name = req.name;` to `std::string name = std::move(req.name);`. Keep `req.mode`, `req.overwrite`, `req.direct_access` and all VDrive/open logic unchanged.

- [ ] **Step 3: Run tests and release build**

```bash
export PATH="/tmp/mingw/mingw64/bin:$PATH"
powershell.exe -NoProfile -Command 'Get-Process program -ErrorAction SilentlyContinue | Stop-Process -Force' >/dev/null 2>&1
~/.platformio/penv/Scripts/pio.exe test -e native -f native/test_dos_parse -f native/test_PeoplesUrlParser -f native/test_strings > "$TMPD/test-layer6-task2.log" 2>&1; echo "EXIT=$?"
grep -E 'PASS|FAIL|Tests|ERRORED' "$TMPD/test-layer6-task2.log" | tail -20
```

Expected: `test_dos_parse` and `test_PeoplesUrlParser` PASS; `test_strings` fails only at the known pre-existing `test_Punycode`.

Build release as Task 1, copy the ELF to `$TMPD/elf-layer6-task2`, and check:
- Flash <= `$TMPD/elf-layer6-baseline`; RAM <= baseline; `.iram0.text` <= baseline.
- IRAM symbol list/sizes are identical to `$TMPD/layer6-iram-baseline.txt`.
- Compare `nm` sizes of `parseOpenSpec` and `iecDrive::open` against baseline.

If Flash grows, simplify the parser expression(s) or revert; do not commit a size regression.

- [ ] **Step 4: Hardware check and commit**

Flash the release image, confirm COM3 boot reaches `READY.` and `config load` works, and run the C64 OPEN checks in Task 6 (normal PRG/SEQ/REL load, `@:FILE`, `CD:` path, network URL channel mode). If no C64 is attached, record `C64 not checked`; do not claim the bus behaviour verified.

```bash
git add lib/device/iec/drive/dos/open_spec.cpp lib/device/iec/drive/dos/open_spec.h lib/device/iec/drive.cpp test/native/test_dos_parse/test_dos_parse.cpp
git commit -m "iec open: parse from string_view and move parsed name"
```

---

### Task 3: Directory entry and NFO line formatting without eager copies

**Why:** `readBufferData` (0xa1c) copies `entry->name` and `entry->extension` up front, then overwrites them for path/x00 entries and builds `ext` with `" " + ext + " "` and `substr`/`std::string(n, ' ')`. `addExtraInfo` takes both arguments by value and shifts the remaining text with `erase(0, s.size())` for every 16-byte NFO chunk. The NFO header line builds several temporary strings before `strcpy`.

**Files:**
- Modify: `lib/device/iec/drive.cpp`
- Modify: `lib/device/iec/drive.h`
- Test: none native; exact-listing check on hardware (see Task 6)

- [ ] **Step 1: Select the entry name and extension once**

In the file-entry branch:
- Choose the name source first into one `std::string name`: `x00_name` when `x00_letter`, else `entry->pathInStream` when it is non-empty and does not contain `entry->name`, else `entry->name`.
- Choose extension once: `x00TypeName(x00_letter)` when `x00_letter`, else `entry->extension`. Keep the `_` clear, host extension hiding, `isCBM`/`cast` checks and all checks on the original `entry` exactly as now.
- Replace `ext = " " + ext + " "` with an insert/append that produces the same five-or-more-character string; replace `ext = ext.substr(0, 3/5)` with `resize` and `ext += std::string(n, ' ')` with `append(n, ' ')`.
- Keep `name`/`ext` conversions (`encodeACE`, `toPETSCII2`, `replaceAll`) in the same order.

- [ ] **Step 2: Build the NFO and main-header lines with fewer temporaries**

- Change `addExtraInfo` to `void addExtraInfo(const std::string& title, const std::string& text)` in both header and source. Keep the exact `"NFO [" + title + "]"` and `"NFO " + chunk` output; iterate with a `pos` offset instead of `erase`.
- In the extra-info branch, write the 27 bytes at `m_data + 4` directly as in the old result: fill with spaces, place `"` at offset 7, copy up to 16 bytes from `m_headers[...]` offset 4, place the closing `"`, copy the 3-byte `"NFO"` prefix to offset 26, set `m_data[31] = 0`. Do not use string concatenation.
- In the main-header `id` branch, replace `id.substr(0, 5)` and `id += std::string(...)` with `resize`/`append`, keeping the exact 5-byte field.
- Leave the footer and directory request logic unchanged.

- [ ] **Step 3: Release build and differences**

Build release, copy the ELF to `$TMPD/elf-layer6-task3`, and check Flash <= Task 2, RAM <= baseline, `.iram0.text` and IRAM symbols unchanged. Compare `readBufferData` and `addExtraInfo` sizes. If the code grows without a clear copy reduction, revert the expression churn and keep only the name/extension single-copy change that measures smaller.

- [ ] **Step 4: Hardware check and commit**

On the C64, list: a directory with long host names, a directory with x00/P00 header names and NFO extra info, a CBM/D64 image (5-byte extensions), a directory with `BLOCKS FREE.` and one with `BYTES FREE.`, and `$=P` if non-destructive. Compare the listing against the baseline image line by line, including spacing and quotes. If no C64 is attached, record `C64 not checked` and do not claim this step verified.

```bash
git add lib/device/iec/drive.cpp lib/device/iec/drive.h
git commit -m "iec directory: format entries and NFO lines with fewer copies"
```

---

### Task 4: Fast-loader table cleanup and signature-claim helper

**Why:** `s_handlerTable` (0x198) contains two exact duplicate `{0x0205, IEC_FLV_NONE, 0}` rows that the first-match scan can never reach (lines 403 and 419), wasting 8 B of rodata. `isFastLoaderRequest` (0x496) repeats the same `fastLoadRequest` + `m_uploadCtr = 0` + `m_eoi = false` + `m_channel = n` + `return true` sequence for Action Replay 6, Final Cartridge 3, HypraLoad and SpeedDOS.

**Files:**
- Modify: `lib/bus/iec/fastload.cpp`
- Modify: `lib/bus/iec/IECFileDevice.cpp`
- Modify: `lib/bus/iec/IECFileDevice.h`
- Test: `test/native/test_fastload_detect/test_fastload_detect.cpp`

- [ ] **Step 1: Remove only the two exact duplicate handler rows**

Delete the `{ 0x0205, IEC_FLV_NONE, 0 }` rows at the old lines 403 and 419; keep the first `{ 0x0205, IEC_FLV_NONE, 0 }` at line 328 and the differently parameterised `{ 0x0205, IEC_FLV_NONE, 1 }` at line 350. Update the comment above `s_handlerTableLen` if the duplicate explanation is stale. Do not reorder any row.

Run `test_fastload_detect`; every catch-all test from Task 1 must still pass and `nm` must show `s_handlerTable` at 0x190 (400 B), 8 B smaller.

- [ ] **Step 2: Add one private claim helper for the identical loader branches**

Add a private `bool claimFastLoader(uint8_t family, uint8_t protocol, uint8_t channel);` to `IECFileDevice`. Its body is only:

```cpp
fastLoadRequest(family, protocol);
m_uploadCtr = 0;
m_eoi = false;
m_channel = channel;
return true;
```

Use it for the eight identical sites: Action Replay 6 load/save/load-image, Final Cartridge 3 load/load-image/save, HypraLoad load and SpeedDOS load. Do not use it for Epyx (which clears only `m_uploadCtr`) or Dolphin (which does not clear `m_uploadCtr` and uses channel 0/1 with `m_eoi` clearing). Keep every `#if DEBUG>0` message and every `fastLoadRequest` family/protocol pair unchanged. If the compiler inlines the helper at all eight sites and Flash does not drop, mark it `__attribute__((noinline))` only after checking that it stays flash-resident and that debug logging order is acceptable; never mark it IRAM.

- [ ] **Step 3: Run tests and release build**

Run `test_fastload_detect`; then build release and copy the ELF to `$TMPD/elf-layer6-task4`. Check:
- `s_handlerTable` is 8 B smaller and `s_crcTable`, signature tables and `families` are unchanged.
- Flash <= Task 3; RAM <= baseline; `.iram0.text` and IRAM symbol sizes identical to baseline.
- `isFastLoaderRequest` and `claimFastLoader` total size is lower than the baseline `isFastLoaderRequest`.

- [ ] **Step 4: C64 fast-loader check and commit**

On the C64, exercise the loaders whose claim path changed: Epyx FastLoad, Action Replay 6 load/save and AR3 image load, Final Cartridge 3 load/snapshot/save, HypraLoad and SpeedDOS. For each, load a small file and for the save variants save a small file; confirm the result matches the baseline firmware. Also run one unchanged loader smoke test (for example Turbodisk or Final Cartridge 3 freeze). If no C64 is attached, record `C64 not checked`; do not claim the fast-loader paths verified.

```bash
git add lib/bus/iec/fastload.cpp lib/bus/iec/IECFileDevice.cpp lib/bus/iec/IECFileDevice.h test/native/test_fastload_detect/test_fastload_detect.cpp
git commit -m "fastload: drop shadowed handler rows and share claim helper"
```

---

### Task 5: `handleFastLoadProtocols` teardown helper

**Why:** `handleFastLoadProtocols` (0x48a) repeats the end-of-transfer sequence across Epyx, Hypra, Turbodisk, Action Replay 6, Final Cartridge 3 and the other flash-resident handlers. Only the flash-resident control block is touched; the timed byte loops stay in IRAM untouched.

**Files:**
- Modify: `lib/bus/iec/IECBusHandler.cpp`
- Modify: `lib/bus/iec/IECBusHandler.h`

- [ ] **Step 1: Extract the common flash-resident teardown**

Add two small flash-resident methods to `IECBusHandler` (no `RAMFUNC`, no IRAM section):
- `void idleFastLoadLines()`: writes CLK HIGH and DATA HIGH.
- `void closeFastLoadFile(uint8_t secondary)`: calls `m_currentDevice->listen(secondary)` then `m_currentDevice->unlisten()`.

Then replace only these exact-order groups:
- Epyx load, HypraLoad, Turbodisk: `idleFastLoadLines(); closeFastLoadFile(0xE0); m_currentDevice->m_flProtocol = IEC_FL_PROT_NONE;`
- Action Replay 6 save, Epyx sector: `idleFastLoadLines(); m_currentDevice->m_flProtocol = IEC_FL_PROT_NONE;`
- Action Replay 6 load (`res != 1`): `idleFastLoadLines(); m_currentDevice->m_flProtocol = IEC_FL_PROT_NONE; if (res < 0) closeFastLoadFile(0xE0);`
- Final Cartridge 3 save (`res != 1`): `idleFastLoadLines(); m_currentDevice->m_flProtocol = IEC_FL_PROT_NONE; closeFastLoadFile(0xE1);`

Do not fold the SpeedDOS block (ATN check sits between close and clear), the Dolphin burst blocks, or the FC3 load/image and Epyx header branches (clear only) unless an exact sequence match exists without reordering. Keep all comments attached to their branches. Verify the generated functions are in `.flash.text` (address not in `0x4037...`).

- [ ] **Step 2: Release build and IRAM check**

Build release, copy the ELF to `$TMPD/elf-layer6-task5`, and check Flash <= Task 4, RAM <= baseline, `.iram0.text` exactly unchanged, and IRAM symbol sizes identical to `$TMPD/layer6-iram-baseline.txt`. Compare `handleFastLoadProtocols` + new helper sizes. If the helpers are larger than the duplicated blocks, revert the task; do not keep a size regression for style.

- [ ] **Step 3: C64 fast-loader check and commit**

On the C64, run load and/or save for every loader whose teardown path changed: Epyx load/header, HypraLoad, Turbodisk, Action Replay 6 load/save and AR3 image load, Final Cartridge 3 load/image/save, and one unchanged loader smoke test (SpeedDOS or GEOS). Verify that files transfer, the drive returns to idle, and the next command works without a reset. If no C64 is attached, record `C64 not checked`; do not claim this step verified.

```bash
git add lib/bus/iec/IECBusHandler.cpp lib/bus/iec/IECBusHandler.h
git commit -m "fastload: share flash-resident transfer teardown helpers"
```

---

### Task 6: Close out layer 6

**Files:** none.

- [ ] **Step 1: Run the final native suites**

```bash
export PATH="/tmp/mingw/mingw64/bin:$PATH"
powershell.exe -NoProfile -Command 'Get-Process program -ErrorAction SilentlyContinue | Stop-Process -Force' >/dev/null 2>&1
~/.platformio/penv/Scripts/pio.exe test -e native -f native/test_dos_parse -f native/test_fastload_detect -f native/test_PeoplesUrlParser -f native/test_strings -f native/test_ws -f native/test_html_query -f native/test_cast -f native/test_csm_read > "$TMPD/test-layer6-final.log" 2>&1; echo "EXIT=$?"
grep -E 'PASS|FAIL|Tests|ERRORED' "$TMPD/test-layer6-final.log" | tail -30
```

Expected: all PASS except the known pre-existing `test_Punycode` failure in `test_strings`. Do not include `test_tcp` (pre-existing host `arpa/inet.h` failure).

- [ ] **Step 2: C64 hardware checklist**

With the C64 attached, run the checks listed in Tasks 2–5 and record the loader/program and result for each. Minimum set:
- OPEN/LOAD/SAVE on normal host paths, D64/D71/D81 images, `@:` overwrite, `CD:` path, REL files on channel 1/2.
- Directory listings: host long names, x00/P00 headers, NFO extra info, CBM extension field, `BLOCKS FREE.`/`BYTES FREE.`, `$=P` (read-only check).
- Fast-loader starts: Epyx, AR6 load/save, FC3 load/save/snapshot, HypraLoad, SpeedDOS, Turbodisk, plus one GEOS/Wheels resident loader smoke test.
- After every fast-loader transfer, confirm the drive returns to idle and the next OPEN/LOAD works.

If no C64 is attached, this whole step is `not run`; record it and keep layer 6 open.

- [ ] **Step 3: Record deltas and restore the user build setting**

Collect Flash/RAM from `build-phase3-review.log` and each `build-layer6-taskN.log`; report per-task and total deltas, plus the IRAM section/symbol comparison. Compare `meminfo` on COM3 before/after (free internal heap, largest internal block). Set `platformio.ini` back to `build_type = debug ;debug ;release`, rebuild, copy the debug ELF to `$TMPD/elf-layer6-debug`, flash to COM3, confirm boot reaches `READY.` and `config load` works. Record the C64 status explicitly.

- [ ] **Step 4: No follow-on work in this plan**

Layer 6 is the last layer in the design. Report the final numbers and any deferred items (the shadowed `param 1` `0x0205` row, `iecFuji`/`iecNetwork`/`CbmDos` feature adapters, and any task that could not be C64-checked).
