# Code size and duplication clean-up, phase 1 (strings and encoding) — implementation plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Shrink the release firmware and remove duplicate string/encoding helpers in `lib/utils` and the base64 calls, without changing behaviour.

**Architecture:** Characterisation tests first in the native suites (`test_strings`, `test_ws`, `test_cast`, `test_html_query`), then one small refactor per task, then a release build of `freenove-esp32-s3-wroom-1` to record the flash/RAM delta. No bus code is touched in this phase.

**Tech Stack:** C++ (ESP-IDF 5.5.3, GCC 14.2.0), PlatformIO (`~/.platformio/penv/Scripts/pio.exe`), Unity native tests, ESP ROM / mbedtls.

**Spec:** `docs/superpowers/specs/2026-12-24-code-size-and-cleanup-design.md`

## Global Constraints

- Reference board: `freenove-esp32-s3-wroom-1`. Baseline release build (2026-12-23): Flash 4,741,097 / 10,485,760 bytes, RAM 102,892 / 327,680 bytes, `firmware.bin` 4,741,504 bytes. No task may increase the flash figure; report the delta for each.
- `build_type = release` in `platformio.ini` (line 124) for the whole plan; Task 1 sets it and the last task decides whether to restore `debug`. The debug build (`-Og`) crashes GCC 14.2.0 in `components/esp_lcd/rgb/esp_lcd_panel_rgb.c`; do not use it.
- Builds can be wiped by PlatformIO auto-clean (a changed `platformio.ini` checksum). Always pass `--disable-auto-clean` and copy `firmware.elf` to the temp folder after each build.
- PlatformIO invocation: `~/.platformio/penv/Scripts/pio.exe`; never pipe its output through `head`/`tail`; redirect to a file and grep it. If the native test binary is locked, `powershell.exe -NoProfile -Command 'Get-Process program -ErrorAction SilentlyContinue | Stop-Process -Force'`.
- No behaviour change: same output, same case, same error cases. Keep `mstr::` names and signatures unless a task says otherwise.
- Device-only code (ESP ROM, mbedtls) goes behind `#if defined(ESP_PLATFORM) && !defined(TEST_NATIVE)` with the current path kept for native builds.
- New source files need the GPL v3 header from `AGENTS.md`. This phase edits existing files only.
- `iecCrc16Update()` stays hand-written (no ROM CRC-16 matches it).
- Commit after each task with the message given in the task.

## Review Focus

- `mstr::toHex` must stay uppercase with two digits per byte and `""` for empty input; a missing leading zero or lowercase breaks the fast-loader debug output and tooling.
- `mstr::urlEncode` keeps `/` and `+` literal and escapes everything else as uppercase `%XX`; `mstr::urlDecode` turns `+` into space only when `alter_pluses` is true, leaves malformed `%` text literal, and keeps the old stop-at-NUL behaviour.
- `mstr::toLowerCopy` on bytes >= 0x80 must leave them unchanged (C locale `std::tolower`), matching `mstr::toLower`.
- `mstr::trim` replacing `cast_command.cpp`'s local trim must give the same result for `\r`, `\n`, `\t` and space at both ends.
- Base64: `wsBase64`/`adbBase64` must stay padded standard base64, `""` for empty input, and `adbPublicKeyBlob` must keep its trailing NUL byte.

---

### Task 1: Baseline release build and ELF snapshot

**Files:** none (no source edit).

**Interfaces:** none.

- [ ] **Step 1: Set release build and run the build**

```bash
cd /c/src/meatloaf-specialty
sed -i 's/^build_type = debug ;debug ;release/build_type = release ;debug ;release/' platformio.ini
grep -n '^build_type' platformio.ini
TMPD=$(mktemp -d); echo "$TMPD" > /tmp/ml_build_dir
~/.platformio/penv/Scripts/pio.exe run -e freenove-esp32-s3-wroom-1 --disable-auto-clean > "$TMPD/baseline.log" 2>&1; echo "EXIT=$?"
```

Later tasks use `TMPD=$(cat /tmp/ml_build_dir)` and do not create a new temp folder.

Expected: `EXIT=0`, and `grep -E 'RAM:|Flash:' "$TMPD/baseline.log"` shows the lines below.
Record: `RAM: used 102892 bytes from 327680`, `Flash: used 4741097 bytes from 10485760`.

- [ ] **Step 2: Snapshot the ELF and record sizes**

```bash
cp .pio/build/freenove-esp32-s3-wroom-1/firmware.elf "$TMPD/elf-baseline"
~/.platformio/packages/toolchain-xtensa-esp-elf/bin/xtensa-esp-elf-size -A .pio/build/freenove-esp32-s3-wroom-1/firmware.elf > "$TMPD/size-baseline.txt"
```

Expected: both files exist. `sdkconfig.freenove-esp32-s3-wroom-1` may be modified by the build; revert it with `git checkout -- sdkconfig.freenove-esp32-s3-wroom-1`.

No commit (no source change).

---

### Task 2: `mstr::toHex` without `stringstream` (and repair the native test file)

**Files:**
- Modify: `test/native/test_strings/test_stringops.cpp`
- Modify: `lib/utils/string_utils.cpp`

**Interfaces:**
- Produces: unchanged `std::string mstr::toHex(const uint8_t *input, size_t size)` and `std::string mstr::toHex(const std::string &input)`.

- [ ] **Step 1: Repair the test file and add the characterisation test**

In `test/native/test_strings/test_stringops.cpp`, delete the duplicate `void process()` block (lines 91-99; the file has two identical copies and does not compile in HEAD). Then add before `process()`:

```cpp
void test_toHex() {
    const uint8_t bytes[] = {0x00, 0x0F, 0xA5, 0xFF};
    TEST_ASSERT_EQUAL_STRING("000FA5FF", mstr::toHex(bytes, sizeof(bytes)).c_str());
    TEST_ASSERT_EQUAL_STRING("0102", mstr::toHex(std::string("\x01\x02", 2)).c_str());
    TEST_ASSERT_EQUAL_STRING("", mstr::toHex(std::string("")).c_str());
}
```

and add `RUN_TEST(test_toHex);` after `RUN_TEST(test_Punycode);` in `process()`.

- [ ] **Step 2: Run the test against the current code**

```bash
~/.platformio/penv/Scripts/pio.exe test -e native -f native/test_strings > "$TMPD/test-task2.log" 2>&1; echo "EXIT=$?"; grep -E 'PASS|FAIL|Tests' "$TMPD/test-task2.log"
```

Expected: `EXIT=0`, all tests PASS (the current `stringstream` code already gives this output; the test pins it).

- [ ] **Step 3: Replace the `stringstream` in `mstr::toHex`**

In `lib/utils/string_utils.cpp`, replace the body of `toHex(const uint8_t *input, size_t size)` with a reserved `std::string`, a `static const char HEX[] = "0123456789ABCDEF";` table and `push_back` of `HEX[b >> 4]`, `HEX[b & 0x0F]` for each byte. Keep the `toHex(const std::string &)` overload unchanged.

- [ ] **Step 4: Run the test again**

Run the Step 2 command. Expected: PASS. Then release build (same command as Task 1 Step 1, log to `$TMPD/build-task2.log`), copy the ELF to `$TMPD/elf-task2`, and compare `Flash:` to the baseline. Expected: SUCCESS and Flash <= 4,741,097.

- [ ] **Step 5: Commit**

```bash
git add lib/utils/string_utils.cpp test/native/test_strings/test_stringops.cpp
git commit -m "mstr::toHex: build the hex string directly; repair test_strings"
```

---

### Task 3: `mstr::urlEncode` and `mstr::urlDecode` without streams or `new[]`

**Files:**
- Modify: `test/native/test_strings/test_stringops.cpp`
- Modify: `lib/utils/string_utils.cpp`

**Interfaces:**
- Produces: unchanged `std::string mstr::urlEncode(const std::string &s)`, `std::string mstr::urlDecode(const std::string& s, bool alter_pluses)`, `std::string mstr::urlDecode(const std::string& s)`; the in-place `void mstr::urlDecode(char *s, size_t size, ...)` overloads stay as they are.

- [ ] **Step 1: Add characterisation tests**

Add to `test/native/test_strings/test_stringops.cpp`:

```cpp
void test_urlEncode() {
    TEST_ASSERT_EQUAL_STRING("", mstr::urlEncode("").c_str());
    TEST_ASSERT_EQUAL_STRING("abc-_.~/+", mstr::urlEncode("abc-_.~/+").c_str());
    TEST_ASSERT_EQUAL_STRING("a%20b%26c%3Dd", mstr::urlEncode("a b&c=d").c_str());
    TEST_ASSERT_EQUAL_STRING("%25%3F", mstr::urlEncode("%?").c_str());
    TEST_ASSERT_EQUAL_STRING("%80", mstr::urlEncode(std::string("\x80", 1)).c_str());
}
void test_urlDecode() {
    TEST_ASSERT_EQUAL_STRING("a b", mstr::urlDecode("a+b").c_str());
    TEST_ASSERT_EQUAL_STRING("a+b", mstr::urlDecode("a+b", false).c_str());
    TEST_ASSERT_EQUAL_STRING("a%b", mstr::urlDecode("a%zzb").c_str());
    TEST_ASSERT_EQUAL_STRING("A%", mstr::urlDecode("A%").c_str());
    TEST_ASSERT_EQUAL_STRING("ab", mstr::urlDecode("a%00b").c_str());
}
```

Register both with `RUN_TEST(...)` in `process()`.

- [ ] **Step 2: Run the tests against the current code**

Run the Task 2 Step 2 test command. Expected: PASS.

- [ ] **Step 3: Replace `ostringstream` in `mstr::urlEncode`**

Reserve `s.size()` bytes. For each `unsigned char c`: if `isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~' || c == '/' || c == '+'`, append `c`; else append `'%'` and the two uppercase hex digits from the Task 2 table. Same accepted-character set as now.

- [ ] **Step 4: Rewrite `std::string urlDecode(const std::string&, bool)` to build one `std::string`**

Loop with index `i` while `i < s.size() && s[i] != '\0'`. On `alter_pluses && s[i] == '+'` append `' '` and `i++`; else on `%` with `i + 2 < s.size()` and both next chars `isxdigit` decode with `fromHex`, `i += 3`, and stop the loop if the decoded byte is 0; else append `s[i++]`. The stop-at-NUL rule preserves the old behaviour (old code stopped at the first NUL in the buffer and `std::string(buffer)` truncated there).

- [ ] **Step 5: Run the tests, then the release build**

Run Task 2 Step 2, then the release build as in Task 2 Step 4 (copy ELF to `$TMPD/elf-task3`, record Flash delta). Expected: PASS, SUCCESS, Flash <= baseline.

- [ ] **Step 6: Commit**

```bash
git add lib/utils/string_utils.cpp test/native/test_strings/test_stringops.cpp
git commit -m "mstr::urlEncode/urlDecode: no stringstream, no temp buffer"
```

---

### Task 4: `mstr::toLowerCopy`, and merge the local lower/trim copies

**Files:**
- Modify: `lib/utils/string_utils.h`, `lib/utils/string_utils.cpp`
- Modify: `lib/www/webdav/webdav_server.cpp`
- Modify: `lib/meatloaf/network/http/html_query.cpp`
- Modify: `lib/meatloaf/network/ws/ws_proto.cpp`
- Modify: `lib/meatloaf/service/cast/cast_command.cpp`
- Modify: `test/native/test_html_query/engine_sources.cpp`
- Test: `test/native/test_strings/test_stringops.cpp`, `test/native/test_ws/test_ws.cpp`, `test/native/test_cast/test_cast.cpp`, `test/native/test_html_query/test_html_query.cpp`

**Interfaces:**
- Produces: `std::string mstr::toLowerCopy(const std::string &s)` — returns a lowercased copy, same character mapping as `mstr::toLower` (`std::tolower` on `unsigned char`).

- [ ] **Step 1: Add the tests and run them (the `toLowerCopy` test fails to link until Step 2)**

In `test/native/test_strings/test_stringops.cpp` add and register:

```cpp
void test_toLowerCopy() {
    TEST_ASSERT_EQUAL_STRING("hello", mstr::toLowerCopy("HeLLo").c_str());
    TEST_ASSERT_EQUAL_STRING("", mstr::toLowerCopy("").c_str());
    TEST_ASSERT_EQUAL_STRING("already", mstr::toLowerCopy("already").c_str());
    TEST_ASSERT_EQUAL_STRING(std::string("\xc1", 1).c_str(), mstr::toLowerCopy(std::string("\xc1", 1)).c_str());
}
void test_trim() {
    std::string s = " \t\r\nhello world\r\n\t ";
    mstr::trim(s);
    TEST_ASSERT_EQUAL_STRING("hello world", s.c_str());
}
```

Run the test command. Expected: FAIL to build (`toLowerCopy` not declared); `test_trim` passes already.

- [ ] **Step 2: Add `mstr::toLowerCopy`**

Declare in `lib/utils/string_utils.h` next to `void toLower(std::string &s);`. Define in `lib/utils/string_utils.cpp`:

```cpp
std::string toLowerCopy(const std::string &s)
{
    std::string out = s;
    toLower(out);
    return out;
}
```

Run the test command. Expected: PASS.

- [ ] **Step 3: Replace the duplicate helpers at the call sites**

- `lib/www/webdav/webdav_server.cpp`: remove the static `toLowerCopy(std::string)` (line 60) and call `mstr::toLowerCopy(leafName)` at line 88. `string_utils.h` is already included.
- `lib/meatloaf/network/http/html_query.cpp`: remove the local `toLowerCopy` (line 40), keep `toLowerAscii` (line 75 uses it), add `#include "string_utils.h"`, and use `mstr::toLowerCopy` at the two call sites (lines 142, 144). In `test/native/test_html_query/engine_sources.cpp` add, before the `html_query.cpp` include, the same three lines `test_ws` uses: `punycode.cpp`, `U8Char.cpp`, `string_utils.cpp` from `lib/utils`.
- `lib/meatloaf/network/ws/ws_proto.cpp`: add `#include "string_utils.h"`; remove the static `lower(std::string)` (line 112); use `mstr::toLowerCopy` in `headerValue` (line 135) and `hasToken` (line 144). Keep the static `trim` there: it trims only space/tab (HTTP OWS), which is not `mstr::trim`.
- `lib/meatloaf/service/cast/cast_command.cpp`: remove `lowerAscii` (line 29) and `trim` (line 37). Replace each `lowerAscii(x)` (lines 61, 168, 210, 305, 466) with `mstr::toLowerCopy(x)`. Replace each `trim(x)` with a copy trimmed in place: for example `std::string l = line; mstr::trim(l);` and `std::string arg = ...; mstr::trim(arg);` for the three uses at lines 59, 62, 84.

- [ ] **Step 4: Run all four native suites and the release build**

```bash
~/.platformio/penv/Scripts/pio.exe test -e native -f native/test_strings -f native/test_ws -f native/test_cast -f native/test_html_query > "$TMPD/test-task4.log" 2>&1; echo "EXIT=$?"; grep -E 'PASS|FAIL|Tests' "$TMPD/test-task4.log"
```

Expected: all PASS. Then the release build as in Task 2 Step 4 (`$TMPD/elf-task4`, Flash <= baseline).

- [ ] **Step 5: Commit**

```bash
git add lib/utils/string_utils.h lib/utils/string_utils.cpp lib/www/webdav/webdav_server.cpp lib/meatloaf/network/http/html_query.cpp lib/meatloaf/network/ws/ws_proto.cpp lib/meatloaf/service/cast/cast_command.cpp test/native/test_html_query/engine_sources.cpp test/native/test_strings/test_stringops.cpp
git commit -m "merge duplicate lower/trim helpers into mstr"
```

---

### Task 5: `mstr` helpers take const references

**Files:**
- Modify: `lib/utils/string_utils.h`, `lib/utils/string_utils.cpp`
- Test: `test/native/test_strings/test_stringops.cpp` and the other native suites that include `string_utils.cpp`

**Interfaces:**
- Signatures become (call sites compile unchanged):
  - `bool startsWith(const std::string &s, const char *pattern, bool case_sensitive = true)`
  - `bool endsWith(const std::string &s, const char *pattern, bool case_sensitive = true)`
  - `std::string drop(const std::string &str, size_t count)`
  - `std::string dropLast(const std::string &str, size_t count)`
  - `std::vector<std::string> split(const std::string &toSplit, char ch, int limit = 9999)`
  - `std::string parent(const std::string &path, const std::string &plus = "")`
  - `std::string localParent(const std::string &path, const std::string &plus)`
  - `std::string joinToString(std::vector<std::string> strings, const std::string &separator)`

- [ ] **Step 1: Add a test that pins the existing results**

Add to `test/native/test_strings/test_stringops.cpp` and register:

```cpp
void test_mstrHelpers() {
    TEST_ASSERT_TRUE(mstr::startsWith("hello.txt", "hel"));
    TEST_ASSERT_FALSE(mstr::startsWith("hello.txt", "txt"));
    TEST_ASSERT_TRUE(mstr::endsWith("hello.txt", ".txt"));
    TEST_ASSERT_EQUAL_STRING("llo", mstr::drop("hello", 2).c_str());
    TEST_ASSERT_EQUAL_STRING("hel", mstr::dropLast("hello", 2).c_str());
    std::vector<std::string> p = mstr::split("a,b,c", ',');
    TEST_ASSERT_EQUAL(3, (int)p.size());
    TEST_ASSERT_EQUAL_STRING("b", p[1].c_str());
    TEST_ASSERT_EQUAL_STRING("/a", mstr::parent("/a/b").c_str());
}
```

Run the test command. Expected: PASS on current code.

- [ ] **Step 2: Change the parameters to const references**

In `string_utils.h` and `string_utils.cpp`, change the declarations and definitions listed above from by-value `std::string` to `const std::string &`. In `split`, keep the existing body but start with `std::string rest = toSplit;` and use `rest` for the scanning/erasing. Do not change any other function.

- [ ] **Step 3: Run the native tests and the release build**

Run the Task 4 Step 4 test command. Expected: PASS. Then the release build (`$TMPD/elf-task5`, Flash <= baseline).

- [ ] **Step 4: Commit**

```bash
git add lib/utils/string_utils.h lib/utils/string_utils.cpp test/native/test_strings/test_stringops.cpp
git commit -m "mstr string helpers take const references"
```

---

### Task 6: One base64 encoder for `wsBase64` and `adbBase64`

**Files:**
- Modify: `lib/meatloaf/network/ws/ws_proto.cpp`
- Modify: `lib/meatloaf/service/cast/cast_adb.cpp`
- Modify: `test/native/test_ws/engine_sources.cpp`, `test/native/test_cast/engine_sources.cpp`
- Test: `test/native/test_ws/test_ws.cpp`, `test/native/test_cast/test_cast.cpp` (existing tests `test_base64_padding`, `test_sha1_vectors`, `test_adb_base64`, `test_adb_public_key_blob`)

**Interfaces:**
- Consumes: `Base64::encode(const void *src, size_t len, size_t *out_len)` from `lib/encoding/base64.h` (global object `base64`), which returns a NUL-terminated `std::unique_ptr<char[]>`; `*out_len` excludes the NUL.
- Produces: unchanged `std::string wsBase64(const std::string &raw)` and `std::string adbBase64(const std::string &bytes)`.

- [ ] **Step 1: Run the existing tests to see them pass**

```bash
~/.platformio/penv/Scripts/pio.exe test -e native -f native/test_ws -f native/test_cast > "$TMPD/test-task6-pre.log" 2>&1; echo "EXIT=$?"
```

Expected: PASS.

- [ ] **Step 2: Use the shared encoder**

- In both files add `#include "../../../encoding/base64.h"` (cast_adb is one directory deeper in `lib/meatloaf/service/cast/` too, so the same relative path).
- `wsBase64`: call `base64.encode(raw.data(), raw.size(), &len)`; if the pointer is null return `""`, else return `std::string(out.get(), len)`. Delete the local table and loop.
- `adbBase64`: same replacement; empty input must still return `""`.
- Add `#include "../../../lib/encoding/base64.cpp"` to `test/native/test_ws/engine_sources.cpp` and `test/native/test_cast/engine_sources.cpp` (before `ws_proto.cpp` / `cast_adb.cpp` respectively).

- [ ] **Step 3: Run the tests and the release build**

Run Step 1's command. Expected: PASS. Then the release build (`$TMPD/elf-task6`): expected SUCCESS and Flash below baseline (two tables and loops removed).

- [ ] **Step 4: Commit**

```bash
git add lib/meatloaf/network/ws/ws_proto.cpp lib/meatloaf/service/cast/cast_adb.cpp test/native/test_ws/engine_sources.cpp test/native/test_cast/engine_sources.cpp
git commit -m "use the shared base64 encoder in ws and adb"
```

---

### Task 7: SHA-1 via mbedtls on the device for `wsSha1`

**Files:**
- Modify: `lib/meatloaf/network/ws/ws_proto.cpp`
- Test: `test/native/test_ws/test_ws.cpp` (`test_sha1_vectors`, `test_accept_key_rfc6455`)

**Interfaces:**
- Consumes: `mbedtls_sha1_ret(const unsigned char *input, size_t ilen, unsigned char output[20])` from `<mbedtls/sha1.h>` (device builds only).
- Produces: unchanged `std::string wsSha1(const std::string &data)`.

- [ ] **Step 1: Run the existing tests to see them pass**

`~/.platformio/penv/Scripts/pio.exe test -e native -f native/test_ws` — expected PASS.

- [ ] **Step 2: Use mbedtls on the device**

In `lib/meatloaf/network/ws/ws_proto.cpp`, guard `#include <mbedtls/sha1.h>` and the new body with `#if defined(ESP_PLATFORM) && !defined(TEST_NATIVE)`: compute into `unsigned char digest[20];`, return `std::string(reinterpret_cast<const char *>(digest), 20)`. Keep the current hand-written SHA-1 body in the `#else` branch so the native test keeps its original code.

- [ ] **Step 3: Run the test and the release build**

Run Step 1's command (native `#else` path). Expected: PASS. Then the release build (`$TMPD/elf-task7`, Flash delta recorded, SUCCESS expected). The device branch is checked by compile and later hardware use of `wss://`, not by a native test.

- [ ] **Step 4: Commit**

```bash
git add lib/meatloaf/network/ws/ws_proto.cpp
git commit -m "wsSha1: use mbedtls SHA-1 on the device"
```

---

### Task 8: ROM MD5 on the device for the config hash and `Hash`

**Files:**
- Modify: `lib/config-ml/mlConfig.cpp`
- Modify: `lib/encoding/hash.cpp`

**Interfaces:**
- Consumes: `esp_rom_md5_init`, `esp_rom_md5_update`, `esp_rom_md5_final`, `md5_context_t` from `<esp_rom_md5.h>` (ESP32-S3 ROM), device builds only.
- Produces: unchanged `std::array<uint8_t, 16> MeatloafConfig::_json_hash(const psram_json &j)` and `void Hash::compute_md5()`.

- [ ] **Step 1: Guard the ROM include and use it**

- `lib/config-ml/mlConfig.cpp`: wrap the ROM include with `#if defined(ESP_PLATFORM) && !defined(TEST_NATIVE)`. In `_json_hash` use the ROM calls under that guard (`init`, `update` with `(uint32_t)s.size()`, `final`); keep `mbedtls_md5(...)` in the `#else` branch.
- `lib/encoding/hash.cpp`: same include guard and same call sequence in `Hash::compute_md5()` inside the `if (key.empty())` case (feed `accumulated_data.data()` / `accumulated_data.size()`); keep the `compute_md(...)` HMAC branch and the native `mbedtls_md5` path unchanged.

- [ ] **Step 2: Verify the build and the ROM symbol**

Run the release build (Task 1 Step 1 command). Expected: SUCCESS. Check the symbol:

```bash
~/.platformio/packages/toolchain-xtensa-esp-elf/bin/xtensa-esp-elf-nm .pio/build/freenove-esp32-s3-wroom-1/firmware.elf | grep esp_rom_md5
```

Expected: at least one line. Copy the ELF to `$TMPD/elf-task8` and record the Flash delta. Run the native suites from Task 4 Step 4 to show the native path still builds (expected PASS) — the ROM branch is not compiled natively, so also note in the report that correctness of the ROM path is checked on hardware only.

- [ ] **Step 3: Hardware check (only with the user's approval to flash COM3)**

Flash with `~/.platformio/penv/Scripts/pio.exe run -e freenove-esp32-s3-wroom-1 -t upload --disable-auto-clean` and read the serial log at 2,000,000 baud: boot must be clean, and a config save/reload (`config` command) must not loop or lose settings. If flashing is not approved, report the item as "not hardware-checked".

- [ ] **Step 4: Commit**

```bash
git add lib/config-ml/mlConfig.cpp lib/encoding/hash.cpp
git commit -m "use ESP ROM MD5 for config hash and Hash"
```

---

### Task 9: Close out phase 1

**Files:** none.

- [ ] **Step 1: Summarise the measurements**

Collect the `Flash:` and `RAM:` lines from the baseline and task builds, compare with the `xtensa-esp-elf-size -A` snapshots, and write one short paragraph in the reply: per-task flash delta, total delta, RAM delta, native suites run, anything not hardware-checked. Then run the native suites once more together (Task 4 Step 4 command) as the phase gate.

- [ ] **Step 2: Decide `build_type` with the user**

Ask whether `platformio.ini` should stay `build_type = release` (debug `-Og` crashes GCC 14.2.0 in IDF's `esp_lcd_panel_rgb.c`) or be restored to `debug`. Restore `git checkout -- sdkconfig.freenove-esp32-s3-wroom-1` if the build touched it.

- [ ] **Step 3: Next plan**

The ELF snapshots and `xtensa-esp-elf-nm --size-sort -S` on `firmware.elf` feed the next plan (spec layers 3-4: console text and `lib/meatloaf` protocol text), then layer 5 (hot paths) and layer 6 (IEC/fast-loader, hardware-checked only). Also grep for hand-rolled CRC-32 loops that could call `esp_rom_crc32_le` (it is already used in 4 files) and list them for the next plan. Do not start these in this plan.
