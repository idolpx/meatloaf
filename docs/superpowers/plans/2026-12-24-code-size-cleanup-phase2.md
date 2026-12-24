# Code size and duplication clean-up, phase 2 (console text, protocol text, CRC-32) — implementation plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Cut the remaining large blocks of dead text in `.flash.rodata` (nlohmann `JSON_ASSERT` strings), remove the small safe duplication in console SQL text, and replace the remaining hand-rolled CRC-32 loops with `esp_rom_crc32_le`, without changing behaviour.

**Architecture:** Evidence comes from the Phase 1 release ELF (`$TMPD/elf-task8`, HEAD `b549cea5`) and the per-object `.rodata` sections in `.pio/build/freenove-esp32-s3-wroom-1/lib/`. Each task is small and reversible; every task ends with a release build that must not increase Flash or RAM, and the native suites that cover the edited code.

**Tech Stack:** C++ (ESP-IDF 5.5.3, GCC 14.2.0), PlatformIO (`~/.platformio/penv/Scripts/pio.exe`), Unity native tests, ESP ROM (`esp_rom_crc32_le`), nlohmann `json.hpp` (vendored in `components/nlohmann/`, not edited).

**Spec:** `docs/superpowers/specs/2026-12-24-code-size-and-cleanup-design.md` (layers 3–4, plus the CRC-32 item left over from layer 2).

## Measured inventory (release build, HEAD `b549cea5`)

All numbers are from `$TMPD/elf-task8` (same image as the Phase 1 final build) unless marked "object" (pre-link, so it over-counts strings the linker merges).

- Phase 1 end state: Flash **4,735,849** / 10,485,760 bytes, RAM **102,884** / 327,680 bytes. `firmware.elf` snapshot: `$TMPD/elf-task8`. Build is `build_type = release` in `platformio.ini` (line 124) with `--disable-auto-clean`.
- `.flash.rodata` = 1,049,120 bytes. Printable strings in it: 18,571 occurrences, 425,383 bytes; 17,857 unique. **Only 7,777 bytes are duplicate occurrences**, so the compiler/linker string merge already removes identical literals. Example: `Invalid device ID. Must be 0-30.\r\n` appears 6 times in `IECCommands.cpp` and **once** in the ELF; `updatedb: SD card not mounted` appears 4 times in source and once in the ELF.
- Classification of `.flash.rodata` strings:
  - **81,140 bytes / 153 strings** are nlohmann assert text: `__PRETTY_FUNCTION__` signatures (e.g. `static T* nlohmann::json_...::create(...)`, up to 3,426 bytes) and assert expressions (`m_data.m_type != value_t::object || ...`). They are present because C++ TUs compile with `-fno-exceptions -fno-rtti` and **no `-DNDEBUG`**, so `assert()` is active and `JSON_ASSERT(x)` expands to `assert(x)` → `__assert_func` with `__ASSERT_FUNC` = `__PRETTY_FUNCTION__`. Both the `psram_json` (`PsramAllocator`) and plain `nlohmann::json` instantiations contribute (62 vs 81 of the 143 strings that name `nlohmann`).
  - **9,390 bytes / 137 strings** are nlohmann lexer/parser error messages (`invalid string: control character ... must be escaped ...`, `attempting to parse an empty input ...`). These are real error text, kept.
  - ~812 bytes stdlib messages (`basic_string`, `std::vector`), kept.
  - The rest is first-party and vendor text.
- `DEBUG` is disabled in release (`include/debug.h`), so `Debug_print*` text is already compiled out. `Serial.printf`/`console.printf` in `lib/meatloaf` is only 7 lines (tape decoder progress, one CSIP line).
- Console object own literals (pre-link, excluding nlohmann/std messages): **30,559 bytes** — `VFSCommands.cpp` 9,636; `IECCommands.cpp` 6,428; `IECDiskCommands.cpp` 3,242; `NetworkCommands.cpp` 2,948; `SystemCommands.cpp` 2,771; `PS2Commands.cpp` 1,016; `CoreCommands.cpp` 917; `GPIOCommands.cpp` 804; rest smaller.
- `lib/meatloaf` object own literals (pre-link, same filter): **34,978 bytes** — `cast_chromecast_json.cpp` 3,111; `meatloaf.cpp` 2,935; `cast_sonos_ws.cpp` 2,884; `cast_airplay2_store.cpp` 2,648; `cast_airplay2.cpp` 1,746; `cast_youtube_lounge.cpp` 1,691; `network/http.cpp` 1,456; `cast_airplay2_proto.cpp` 1,094; `cast_sonos.cpp` 974; `cast_chromecast.cpp` 957; `cast_roku_xml.cpp` 900.
- `VFSCommands.cpp` SQL literals: 31 parts, 1,068 bytes. Repeated fragments in the source: `FROM files JOIN dirs ON dirs.id = files.dir_id` ×3 (46 B each), `dirs.path || '/' || files.name, files.size, files.is_dir` ×4 and `ORDER BY dirs.path, files.name` ×2; the `status` table definition is written twice (fresh schema at ~line 1795 and `CREATE TABLE IF NOT EXISTS status` migration at ~line 1846).

## Layer 3–4 findings that need no code task

- Literal deduplication of identical messages, help strings, JSON keys, HTTP header names and MIME entries is already done by the linker (`-fmerge-constants` / `.rodata.str1.*` merge). Sharing repeated literals in source (for example `No device selected...`) would save **0 flash bytes**. Do not spend a task on it.
- JSON keys, URNs and HTTP header fragments in `lib/meatloaf/service/cast/*` (the top own-string files above) are mostly unique text needed by the protocols. Prefix sharing between different strings (`Content-Type: ` + value) needs runtime composition whose code cost is close to the text saved. Leave them alone.
- Switching `cast_*` from plain `nlohmann::json` to `psram_json` would remove one template instantiation, but `test_cast` and `test_cast_hap` compile those files natively and `mlConfig.h` pulls `<esp_heap_caps.h>`. Deferred: not worth a native-test stub for this phase.
- `wifi` has a `WIFI_USAGE` constant for the runtime message and repeats the same usage list inside the `wifi` help string (`NetworkCommands.cpp:716`, ~105 bytes). Building the help string from a shared `std::string` adds static init and code; net gain is not reliably positive. Leave it.

## Hand-rolled CRC-32 loops (for this plan)

| Location | Status | Equivalent ROM call | Action |
| --- | --- | --- | --- |
| `lib/printer-emulator/png_printer.cpp:33` `pngPrinter::rc_crc32` | Standard reflected CRC-32 (`~crc` in/out, `0xedb88320`), table built at run time into a `static uint32_t table[256]` (`.bss` = 1,024 B + 4 B flag) | `esp_rom_crc32_le(crc, buf, len)` from `esp_rom_crc.h` | **Task 4** |
| `lib/vdrive/p64.c:31` `P64CRC32` | Standard CRC-32 with a 16-entry nibble table, init `0xffffffff` / final `^0xffffffff`, `Len==0` returns 0. Symbol is linked (`42101df0 t P64CRC32`). Ported third-party P64 code (permissive header must stay). | `esp_rom_crc32_le(0, Data, Len)` | **Task 5 (approved by user)** |
| `lib/vdrive/minz.c:205` `mz_crc32` | Vendored miniz; the symbol resolves to ROM in this build (`40000798 A mz_crc32`), so the C body is not linked | n/a | None; do not edit vendored miniz |
| `lib/bus/iec/fastload.cpp:32` `iecCrc16Update` | CRC-16 reflected `0xA001`; no ROM CRC-16 matches it (see `AGENTS.md`) | none | Keep hand-written |
| Already on ROM | `lib/utils/string_utils.cpp` (`crc32`), `lib/console/Commands/IECCommands.cpp`, `lib/console/Commands/XFERCommands.cpp`, `lib/hardware/GOCartLink.cpp` | `esp_rom_crc32_le` | None |

## Global Constraints

- Reference board `freenove-esp32-s3-wroom-1`. Baseline for every task: Flash **4,735,849**, RAM **102,884**. No task may increase either; record the delta.
- Size measurements use `build_type = release` in `platformio.ini` (line 124), because the debug `-Og` build crashes GCC 14.2.0 in `esp_lcd_panel_rgb.c`. The user wants `build_type = debug` for testing, so Task 6 restores `debug` and attempts a debug build.
- No C64 is attached for this phase. Record the COM3 hardware checks as not done; the board itself is still available on COM3 for flash and serial boot checks.
- Always build with `--disable-auto-clean`, never pipe `pio` output, copy `firmware.elf` to `$TMPD/elf-phase2-taskN` after each build. `TMPD=$(cat /tmp/ml_build_dir)`.
- Native tests need MinGW on PATH: `export PATH="/tmp/mingw/mingw64/bin:$PATH"`. If `program.exe` is locked: `powershell.exe -NoProfile -Command 'Get-Process program -ErrorAction SilentlyContinue | Stop-Process -Force'`.
- ROM calls and other device-only code go behind `#ifdef ESP_PLATFORM` with the current path kept for native builds.
- Do not edit anything under `components/` (nlohmann, mbedtls, libarchive, …). No new source files are needed in this phase; if one is added it needs the GPL v3 header from `AGENTS.md`.
- No user-visible text change: same messages, same help output, same CRC results. `JSON_ASSERT` on failure must still abort (the only difference is that the abort no longer prints the assert text).
- `git checkout -- sdkconfig.freenove-esp32-s3-wroom-1` if a build touches it.

## Review Focus

- After Task 2, no string starting `static T* nlohmann` or containing `m_data.m_type !=` may remain in `.flash.rodata`, and a bad `mlConfig` JSON access must still abort instead of continuing. `JSON_ASSERT(x)` must keep evaluating `x` once, the way `assert(x)` does.
- Task 3 SQL changes must leave the schema and query results identical: same tables, columns, indexes, FTS5 options, `ORDER BY`, and parameter order. `locate` FTS and LIKE paths must both still build.
- Task 4: `esp_rom_crc32_le(0, buf, len)` must give the same value as the current table code for empty input and split/multi-byte inputs. The PNG chunk CRCs (`header[4..20]`, `PLTE` data, `IDAT` stream, Adler bytes) must not change.
- Task 5: `P64CRC32` with `Len==0` returns 0 both ways; `test_p64_read` must still pass.

---

### Task 1: Baseline snapshot and inventory check

**Files:** none.

- [ ] **Step 1: Snapshot the current ELF and record the baseline**

```bash
TMPD=$(cat /tmp/ml_build_dir)
cp .pio/build/freenove-esp32-s3-wroom-1/firmware.elf "$TMPD/elf-phase2-baseline"
ls -l "$TMPD/elf-phase2-baseline" "$TMPD/elf-task8"
```

If `.pio/build` was wiped, rebuild first:
`~/.platformio/penv/Scripts/pio.exe run -e freenove-esp32-s3-wroom-1 --disable-auto-clean > "$TMPD/build-phase2-baseline.log" 2>&1; echo "EXIT=$?"; grep -E 'RAM:|Flash:' "$TMPD/build-phase2-baseline.log"` — expected `Flash: used 4735849 bytes`, `RAM: used 102884 bytes`.

- [ ] **Step 2: Confirm the assert-string count**

```bash
~/.platformio/packages/toolchain-xtensa-esp-elf/bin/xtensa-esp-elf-objdump -s -j .flash.rodata "$TMPD/elf-phase2-baseline" > "$TMPD/rodata-baseline.txt"
python3 "$TMPD/roclass.py" "$TMPD/elf-phase2-baseline"
```

Expected: `nlohmann` strings total 143, 80,583 bytes (the 81,140-byte assert set includes 153 strings when `m_data.m_`/`BasicJsonType`/`value_t::` are added). Record the output; Task 2 uses it as the "before" figure.

No commit.

---

### Task 2: Remove nlohmann `JSON_ASSERT` text (layers 3 and 4)

**Why:** C++ TUs have no `-DNDEBUG`, so `JSON_ASSERT(x)` → `assert(x)` → `__assert_func` with `__PRETTY_FUNCTION__`. That puts 81,140 bytes of template signatures and assert expressions in `.flash.rodata` (console `IECCommands.cpp`/`SystemCommands.cpp`/`VFSCommands.cpp`, `mlConfig`, `meatloaf.cpp`, the cast JSON files) and emits an assertion call at each of the 146 `JSON_ASSERT` sites. `JSON_THROW` is already `std::abort()` under `-fno-exceptions`, so the exception paths already fail-stop without text.

**Files:**
- Modify: `lib/config-ml/mlConfig.h`
- Modify: `lib/meatloaf/data/json.h`
- Modify: `lib/meatloaf/service/cast/cast_chromecast_json.cpp`
- Modify: `lib/meatloaf/service/cast/cast_sonos_ws.cpp`
- Modify: `lib/meatloaf/service/cast/cast_youtube_lounge.cpp`
- Modify: `lib/meatloaf/service/cast/cast_airplay2_store.cpp`
- Test: `test/native/test_cast`, `test/native/test_cast_hap`

**Interfaces:** none change. All six TUs include `<json.hpp>` themselves; the macro must be defined before that include in each one.

- [ ] **Step 1: Run the native suites that compile the cast JSON files**

```bash
export PATH="/tmp/mingw/mingw64/bin:$PATH"
~/.platformio/penv/Scripts/pio.exe test -e native -f native/test_cast -f native/test_cast_hap > "$TMPD/test-phase2-task2-pre.log" 2>&1; echo "EXIT=$?"; grep -E 'PASS|FAIL|Tests' "$TMPD/test-phase2-task2-pre.log"
```

Expected: PASS. (`test_cast` includes `cast_sonos_ws.cpp`, `cast_chromecast_json.cpp`, `cast_youtube_lounge.cpp`; `test_cast_hap` includes `cast_airplay2_store.cpp`.)

- [ ] **Step 2: Define `JSON_ASSERT` before `<json.hpp>` in the six files**

In each file, immediately before the `#include <json.hpp>` line (add `#include <cstdlib>` if the file does not already include it before that point), add:

```cpp
// This build has no -DNDEBUG, so nlohmann's default JSON_ASSERT -> assert()
// pulls __PRETTY_FUNCTION__ strings into .flash.rodata. Keep the abort on a
// failed invariant, without the assert text.
#ifndef JSON_ASSERT
#define JSON_ASSERT(x) do { if (!(x)) std::abort(); } while (0)
#endif
```

Check the include order in each file so the macro is in effect before `<json.hpp>` is expanded. Do not edit `components/nlohmann/json.hpp`. Do not touch `JSON_THROW`/`JSON_NOEXCEPTION`.

- [ ] **Step 3: Run the native suites again**

Run the Step 1 command. Expected: PASS.

- [ ] **Step 4: Release build and verify the text is gone**

```bash
~/.platformio/penv/Scripts/pio.exe run -e freenove-esp32-s3-wroom-1 --disable-auto-clean > "$TMPD/build-phase2-task2.log" 2>&1; echo "EXIT=$?"
grep -E 'RAM:|Flash:' "$TMPD/build-phase2-task2.log"
cp .pio/build/freenove-esp32-s3-wroom-1/firmware.elf "$TMPD/elf-phase2-task2"
python3 "$TMPD/roclass.py" "$TMPD/elf-phase2-task2"
~/.platformio/packages/toolchain-xtensa-esp-elf/bin/xtensa-esp-elf-objdump -s -j .flash.rodata "$TMPD/elf-phase2-task2" | grep -c 'static T\* nlohmann'
```

Expected: SUCCESS; Flash and RAM do not increase (expected drop is tens of KB); the `nlohmann` string count falls to the lexer/parser error text only; the `grep -c` is `0`. Record the Flash delta.

- [ ] **Step 5: Hardware check on COM3 (boot and config JSON)**

Flash with `~/.platformio/penv/Scripts/pio.exe run -e freenove-esp32-s3-wroom-1 -t upload --disable-auto-clean > "$TMPD/upload-phase2-task2.log" 2>&1; echo "EXIT=$?"`, open the serial port at 2,000,000 baud, and check: boot reaches `READY.`, `config` prints the JSON tree, `config load` prints `Config reloaded`, and a reboot returns to `READY.`. No C64 is attached, so this is the only hardware check. If the board is not available, record "not hardware-checked".

- [ ] **Step 6: Commit**

```bash
git add lib/config-ml/mlConfig.h lib/meatloaf/data/json.h lib/meatloaf/service/cast/cast_chromecast_json.cpp lib/meatloaf/service/cast/cast_sonos_ws.cpp lib/meatloaf/service/cast/cast_youtube_lounge.cpp lib/meatloaf/service/cast/cast_airplay2_store.cpp
git commit -m "drop nlohmann assert text from release builds"
```

---

### Task 3: Console SQL text: one shared query prefix and one `status` definition (layer 3)

**Why:** `lib/console/Commands/VFSCommands.cpp` holds 31 SQL literal parts (1,068 bytes). The locate/rebuild queries repeat `SELECT dirs.path || '/' || files.name, files.size, files.is_dir FROM files JOIN dirs ON dirs.id = files.dir_id` and `ORDER BY dirs.path, files.name`, and the `status` table is spelled out twice (fresh schema and migration). Sharing these saves a few hundred bytes of `.flash.rodata`; it is small, so keep it only if the build shows a net drop.

**Files:**
- Modify: `lib/console/Commands/VFSCommands.cpp`

**Interfaces:** none change. The SQL strings sent to SQLite stay semantically identical (same statement text after string composition).

- [ ] **Step 1: Record the current SQL strings**

Read `lib/console/Commands/VFSCommands.cpp` around lines 1765–1810 (fresh schema), 1840–1855 (status migration), 2220–2240 (`fts_sql` / `like_sql`), and line ~1605–1620 (FTS rebuild `SELECT`). Note the exact statements and their order/parameters.

- [ ] **Step 2: Share the repeated fragments**

- Keep one `static const char` constant for the common SELECT column + JOIN clause and one for `ORDER BY dirs.path, files.name`. Build `fts_sql` and `like_sql` (and the FTS rebuild SELECT if it uses the same clause) from those constants with `std::string` concatenation at the point of use. Keep the `WHERE` clause and `?` parameter order exactly as now.
- Make the `CREATE TABLE IF NOT EXISTS status (...)` migration use the same column list as the fresh `CREATE TABLE status (...)`. Either build both from one column-list constant or drop the duplicate `DROP/CREATE status` and use one `CREATE TABLE IF NOT EXISTS status` statement; the resulting schema must be identical.
- Do not change any user-facing message or command output.

- [ ] **Step 3: Release build and compare**

Build as in Task 2 Step 4 (log `$TMPD/build-phase2-task3.log`, ELF to `$TMPD/elf-phase2-task3`). Expected: SUCCESS and Flash below Task 2's Flash. If Flash does not drop, revert the task (do not commit) and record the measurement.

There is no native test that compiles `VFSCommands.cpp` (console-only translation unit). Check the edited SQL by reading the final statement strings; do not run `updatedb start` on the user's SD card (it writes the locate database). A boot + `help` smoke check on COM3 is enough if a build is flashed; otherwise record "build-only checked".

- [ ] **Step 4: Commit**

```bash
git add lib/console/Commands/VFSCommands.cpp
git commit -m "console: share repeated SQL fragments in the locate database"
```

---

### Task 4: `pngPrinter::rc_crc32` via `esp_rom_crc32_le` (CRC-32 clean-up)

**Why:** The PNG printer keeps a 1,024-byte `static uint32_t table[256]` in `.bss` and a 4-byte `have_table` flag (measured in `png_printer.cpp.o`: `.bss` 1,028 bytes), plus 127 bytes of `.text` for `rc_crc32` and the table-generation loop. The algorithm is standard reflected CRC-32 (`~crc` on entry and exit, polynomial `0xedb88320`), the same function as `esp_rom_crc32_le(crc, buf, len)` from `<esp_rom_crc.h>` (already used in `lib/utils/string_utils.cpp`, `XFERCommands.cpp`, `IECCommands.cpp`, `GOCartLink.cpp`).

**Files:**
- Modify: `lib/printer-emulator/png_printer.cpp`
- Modify: `lib/printer-emulator/png_printer.h` (only if the single-byte overload needs a guard; it is an inline wrapper calling `rc_crc32(crc, &c, 1)` and can stay)

**Interfaces:** unchanged `uint32_t rc_crc32(uint32_t crc, const uint8_t *buf, size_t len)` and the inline `rc_crc32(uint32_t crc, uint8_t c)`. The function is a member of `pngPrinter` and all call sites keep compiling.

- [ ] **Step 1: Replace the body on the device, keep the current code for native**

In `lib/printer-emulator/png_printer.cpp`:

```cpp
#ifdef ESP_PLATFORM
#include <esp_rom_crc.h>
#endif

uint32_t pngPrinter::rc_crc32(uint32_t crc, const uint8_t *buf, size_t len)
{
#ifdef ESP_PLATFORM
    return esp_rom_crc32_le(crc, buf, len);
#else
    // existing table implementation (used by host builds)
    ...
#endif
}
```

Remove the now-unused static table and flag from the device branch only (keep them inside the `#else` body so native builds behave as before). Do not change callers.

- [ ] **Step 2: Release build and check symbols and memory**

Build as in Task 2 Step 4 (log `$TMPD/build-phase2-task4.log`, ELF `$TMPD/elf-phase2-task4`). Check:

```bash
~/.platformio/packages/toolchain-xtensa-esp-elf/bin/xtensa-esp-elf-nm "$TMPD/elf-phase2-task4" | grep -E 'rc_crc32|esp_rom_crc32'
~/.platformio/packages/toolchain-xtensa-esp-elf/bin/xtensa-esp-elf-size -A .pio/build/freenove-esp32-s3-wroom-1/lib/printer-emulator/png_printer.cpp.o | grep -E 'bss|text'
```

Expected: SUCCESS; `.bss` for `png_printer.cpp.o` drops by ~1,028 bytes (RAM `bss` figure down ~1 KB if the linker does not drop it otherwise); Flash does not increase; `esp_rom_crc32_le` is referenced. Note: the CRC is a device-only branch; no native test covers the PNG printer.

- [ ] **Step 3: Commit**

```bash
git add lib/printer-emulator/png_printer.cpp
git commit -m "pngPrinter: use esp_rom_crc32_le for PNG chunk CRCs"
```

---

### Task 5: `P64CRC32` in `lib/vdrive/p64.c` (approved by user)

**Why:** `P64CRC32` is a second hand-rolled standard CRC-32 (16-entry nibble table, init `0xffffffff`, final `^0xffffffff`, returns 0 for `Len==0`), linked into the firmware (`42101df0 t P64CRC32`, 16-entry table in `.rodata` = 64 bytes). `esp_rom_crc32_le(0, Data, Len)` gives the same value, including `Len==0 → 0`. It is ported third-party P64 code (permissive licence header must stay); the user approved this change.

**Files:**
- Modify: `lib/vdrive/p64.c`

- [ ] **Step 1: Guard the replacement**

Keep the current implementation in the `#else` branch for native builds:

```c
#ifdef ESP_PLATFORM
#include <esp_rom_crc.h>
#endif

static p64_uint32_t P64CRC32(p64_uint8_t* Data, p64_uint32_t Len) {
#ifdef ESP_PLATFORM
    return esp_rom_crc32_le(0, Data, Len);
#else
    /* existing nibble-table implementation */
#endif
}
```

- [ ] **Step 2: Test and build**

```bash
export PATH="/tmp/mingw/mingw64/bin:$PATH"
~/.platformio/penv/Scripts/pio.exe test -e native -f native/test_p64_read > "$TMPD/test-phase2-task5.log" 2>&1; echo "EXIT=$?"; grep -E 'PASS|FAIL|Tests' "$TMPD/test-phase2-task5.log"
```

Expected: PASS. Then the release build (Task 2 Step 4, ELF `$TMPD/elf-phase2-task5`); Flash must not increase.

- [ ] **Step 3: Commit**

```bash
git add lib/vdrive/p64.c
git commit -m "P64CRC32: use esp_rom_crc32_le on the device"
```

---

### Task 6: Close out phase 2

**Files:** none.

- [ ] **Step 1: Summarise the measurements**

Collect `Flash:` and `RAM:` from the baseline and each task build; report each delta, the total delta, and which hardware checks ran. Run the native suites once more together:

```bash
export PATH="/tmp/mingw/mingw64/bin:$PATH"
~/.platformio/penv/Scripts/pio.exe test -e native -f native/test_cast -f native/test_cast_hap -f native/test_strings -f native/test_ws -f native/test_html_query > "$TMPD/test-phase2-final.log" 2>&1; echo "EXIT=$?"; grep -E 'PASS|FAIL|Tests' "$TMPD/test-phase2-final.log"
```

Note the known pre-existing `test_Punycode` failure in `test_strings` (fails on HEAD, not caused by these tasks); all other tests must pass.

- [ ] **Step 2: Restore `build_type = debug` for testing**

The user wants `build_type = debug` in `platformio.ini` for testing. Set line 124 to `build_type = debug ;debug ;release` and attempt a debug build. The `-Og` GCC 14.2.0 crash in `esp_lcd_panel_rgb.c` may still block it; record the result.

- [ ] **Step 3: Remaining layers**

Layer 5 (hot paths) and layer 6 (IEC/fast-loader, hardware-checked only) are the next plan. The `.flash.rodata` measurements and symbol lists above feed the layer 5 plan; do not start them here.
