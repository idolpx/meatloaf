# Code size, memory and duplication clean-up, phase 3 (layer 5: hot paths) — implementation plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Remove allocation and copy work from the path and string helpers used on every file open, directory scan and URL parse, without changing output or behaviour.

**Architecture:** Evidence is from the saved release ELF snapshot `$TMPD/elf-phase2-task5` (HEAD `ea59f159`, Flash 4,646,117 / RAM 102,884) plus the Phase 2 debug snapshots `$TMPD/elf-phase2-debug` and `$TMPD/elf-phase2-debug-cut`. Layer 5 files were not touched by the Phase 2 SQL cut (`5a1022b0`), so the saved symbol sizes still apply. Each task starts with characterisation tests where the code is covered natively, then a small reversible edit, a release build size check, and a commit. No task may increase release Flash or RAM.

**Tech Stack:** C++17 (ESP-IDF 5.5.3, GCC 14.2.0), PlatformIO (`~/.platformio/penv/Scripts/pio.exe`), Unity native tests.

**Spec:** `docs/superpowers/specs/2026-12-24-code-size-and-cleanup-design.md` (layer 5).

## Measured inventory (release snapshot `$TMPD/elf-phase2-task5`)

Sizes are symbol sizes from
`xtensa-esp-elf-nm -C -S --size-sort "$TMPD/elf-phase2-task5"`.

Path and open/seek symbols:

| Symbol | Size | Note |
| --- | ---: | --- |
| `MFSOwner::File(std::string, bool)` | 0x889 (2,185 B) | Every open; builds `paths` vector and calls `joinToString` up to 4 times |
| `MFile::openStreamWithCache(...)` | 0x3ca (970 B) | Contains one call to `PeoplesUrlParser::dump()` at `4206baf9` |
| `MFile::cd(std::string)` | 0x39a (922 B) | Every `cd`; several `startsWith`/`endsWith`/`drop` calls |
| `MFile::cdParent(std::string)` | 0x216 (534 B) | `fullUrl()` + `endsWith` + `find_last_of` |
| `MFile::getSourceStream(...)` | 0x1e8 (488 B) | Copies `pathInStream` and each entry name for `compareFilename` |
| `PeoplesUrlParser::processPath()` | 0x233 (563 B) | 3+ `mstr::split` vectors per parse |
| `PeoplesUrlParser::resetURL(std::string)` | 0x182 (386 B) | Takes `std::string` by value; calls `cleanPath()` twice via `rebuildUrl()` |
| `PeoplesUrlParser::processAuthority(std::string)` | 0xa0 (160 B) | Uses `split('@', 2)` |
| `PeoplesUrlParser::processAuthorityPath(std::string)` | 0x9e (158 B) | Takes by value; `substr` copies |
| `PeoplesUrlParser::processUserPass(std::string)` | 0x4e (78 B) | Uses `split(':', 2)` |
| `PeoplesUrlParser::processHostPort(std::string)` | 0x3f (63 B) | Uses `split(':', 2)` |
| `PeoplesUrlParser::rebuildUrl()` | 0xfc (252 B) | Calls `cleanPath()` again |
| `PeoplesUrlParser::dump()` | 0x102 (258 B) | Only reachable in release through the unguarded call in `openStreamWithCache` |
| `parse_cache_fragment(const std::string&)` | 0x172 (370 B) | Parses the fragment three times (`cache`, `refresh`, `force`) |
| `strip_cache_fragment_from_url(const std::string&)` | 0xd0 (208 B) | Calls `fragmentValue` |
| `(anonymous)::get_value_from_pairs` | 0x146 (326 B) | Uses `util_tokenize` twice per key |
| `util_tokenize(std::string, char)` | 0x96 (150 B) | `std::stringstream` + `getline` |
| `util_get_canonical_path(std::string)` | 0x217 (535 B) | Takes by value; two `std::stack<std::string>`; called twice per URL parse |
| `MMediaStream::readStringUntil(uint8_t)` | 0x82 (130 B) | `std::stringstream` per call; leave unless a caller is shown to be hot |

String helper symbols:

| Symbol | Size | Note |
| --- | ---: | --- |
| `mstr::split(const std::string&, char, int)` | 0xca (202 B) | Re-copies the whole remainder with `rest = rest.substr(pos+1)` per token |
| `mstr::joinToString(iterator*, iterator*, std::string)` | 0xd0 (208 B) | Separator by value; appends a separator after every element then erases one char |
| `mstr::startsWith(const std::string&, const char*, bool)` | 0x97 (151 B) | Allocates two `std::string` per call (`substr` + pattern copy) |
| `mstr::endsWith(const std::string&, const char*, bool)` | 0x96 (150 B) | Same two allocations per call |
| `mstr::contains(std::string&, const char*, bool)` | 0x78 (120 B) | Copies the pattern into `std::string` and uses `std::search` |
| `mstr::contains(const char*, const char*, bool)` | 0x4e (78 B) | Copies the content into `std::string` |
| `mstr::compare(const std::string&, const std::string&, bool)` | 0x132 (306 B) | Allocates two `new bool[m+1]` arrays per wildcard comparison |
| `mstr::compareFilename(std::string&, std::string&, bool, bool)` | 0x5c (92 B) | First argument is non-const though it is never modified |
| `mstr::formatBytes` / `formatDuration` | 0x134 / 0x143 | Console/UI formatting, not on the open path; leave for now |

## Global Constraints

- Reference board `freenove-esp32-s3-wroom-1`. Saved release baseline for symbol sizes: `$TMPD/elf-phase2-task5` (Flash **4,646,117**, RAM **102,884**). Task 1 records a fresh release baseline for size deltas.
- `platformio.ini` is gitignored and currently `build_type = debug ;debug ;release` (user preference for testing). Set it to `release` for measurement builds; restore `debug` and rebuild/flash at close-out. The debug build compiles cleanly now (verified in Phase 2; the old `-Og` crash note in the design doc is no longer current).
- Always build with `--disable-auto-clean`, never pipe `pio` output, copy `firmware.elf` to `$TMPD/elf-phase3-taskN` after each build. `TMPD=$(cat /tmp/ml_build_dir)`.
- Native tests need MinGW on PATH: `export PATH="/tmp/mingw/mingw64/bin:$PATH"`. If `program.exe` is locked: `powershell.exe -NoProfile -Command 'Get-Process program -ErrorAction SilentlyContinue | Stop-Process -Force'`.
- No C64 is attached. COM3 hardware checks are limited to flash, boot to `READY.`, and console commands; record "not C64-checked". Do not run destructive SD commands (`updatedb start`, format).
- No user-visible behavior change: same URL fields, same filesystem resolution, same wildcard/filename matching, same console output. Do not silently change edge-case behavior; add a characterisation test before changing a helper.
- Do not edit anything under `components/`. New source files need the GPL v3 header from `AGENTS.md`.
- No claim of speedup without a timing measurement. Report the number and kind of allocations/copies removed, and the measured Flash/RAM delta.
- `git checkout -- sdkconfig.freenove-esp32-s3-wroom-1` if a build touches it.

## Review Focus

- URL parsing must keep these current cases identical: full URL with user/pass/host/port/path/query/fragment, scheme-less path, CBM `/:` separator (`/settings/:components.t`), `Special:FilePath` colon inside a segment, trailing `/`, `//` and `.`/`..` canonicalization, query-only, fragment-only, and both `#`/`?` in either order.
- `mstr::split` must keep its limit and empty-token behavior: empty input returns one empty part; a trailing delimiter adds an empty part; `limit <= 1` returns the whole input as one part.
- `mstr::joinToString` must keep its current output for empty parts and a single empty part (pin it in tests before touching the loop).
- `mstr::compare` wildcard semantics: `*` matches zero or more characters, `?` matches exactly one, full-string match, case sensitivity flag, empty pattern/content.
- `mstr::compareFilename` still reassigns its `filename` argument to the matched entry when `wildcard` is true, including `filename == "*"`. Only the `entry` parameter becomes `const`; keep the mutation of `filename`.
- `PeoplesUrlParser::resetURL` keeps the same fields and `rebuildUrl()` output. Dropping one `cleanPath()` must not change relative-path canonicalization.
- `MFile::openStreamWithCache` must no longer print URL fields to the console on a cache hit/open. No other serial output changes.

---

### Task 1: Baseline snapshot and a real URL parser native suite

**Files:**
- Modify: `test/native/test_PeoplesUrlParser/test_PeoplesUrlParser.cpp`
- Create: `test/native/test_PeoplesUrlParser/engine_sources.cpp` (GPL v3 header from `AGENTS.md`)
- Create: `test/native/test_PeoplesUrlParser/host_stubs.cpp` (GPL v3 header)

- [ ] **Step 1: Record the release baseline**

```bash
cd /c/src/meatloaf-specialty
sed -i 's/^build_type = debug ;debug ;release/build_type = release ;debug ;release/' platformio.ini
grep -n '^build_type' platformio.ini
TMPD=$(cat /tmp/ml_build_dir)
~/.platformio/penv/Scripts/pio.exe run -e freenove-esp32-s3-wroom-1 --disable-auto-clean > "$TMPD/build-phase3-baseline.log" 2>&1; echo "EXIT=$?"
grep -E 'RAM:|Flash:' "$TMPD/build-phase3-baseline.log"
cp .pio/build/freenove-esp32-s3-wroom-1/firmware.elf "$TMPD/elf-phase3-baseline"
```

Record the Flash/RAM numbers. Expected: build SUCCESS and Flash no worse than 4,646,117 (the SQL cut lowers it; record the actual number).

- [ ] **Step 2: Replace the stub test file with real characterisation tests**

`test/native/test_PeoplesUrlParser/test_PeoplesUrlParser.cpp` currently has the only test commented out. Add `#include "peoples_url_parser.h"` and tests that pin the current fields and rebuilt URLs for:
- `http://user:password@domain.com:80/filepath/file.ext?query#fragment`
- `smb://host/share/file.d64`, `tcp://:6400`, `mdns://_http._tcp`
- `/sd/disk.d64`, `/settings/:components.t`, `/wiki/Special:FilePath/A_b.jpg?width=1280`
- `a/b/../c`, `a//b`, trailing slash paths, empty string, query/fragment in both orders (`?q#f` and `#f?q`), and a nested URL-in-path case (`https://web.archive.org/web/20180901151341/http://vic20tapes.org/x.zip`)
- `hasScheme`, `pathToFile`, `root`, `base`, `rebuildUrl`, `queryParam`, `queryValue` and `fragmentValue` (including an empty-value case `a=`)
- `parse_cache_fragment()` and `strip_cache_fragment_from_url()` only if those translation units are compiled; otherwise test `fragmentValue` directly.

Use the current code as the oracle: the tests must pass before any source edit.

- [ ] **Step 3: Add native host sources for the suite**

`engine_sources.cpp` pulls the real helper sources into one host translation unit, following `test/native/test_archive_extract/engine_sources.cpp`:

```cpp
#include "../../../lib/utils/string_utils.cpp"
#include "../../../lib/utils/peoples_url_parser.cpp"
#define NATIVE_STUBS_REAL_UTILS 1
#include "../../../lib/utils/utils.cpp"
#include "../test_disk_write/native_stubs.cpp"
```

`host_stubs.cpp` supplies the two link stubs the archive suite uses for `utils.cpp`/URL parser tests: `int sam(int, char**)` (abort) and the real `MFile::MFile(std::string)` body (`resetURL(path)`). Reuse `test_archive_extract/host_stubs.cpp` verbatim for those two if it links cleanly.

- [ ] **Step 4: Run the new suite and the existing string suite**

```bash
export PATH="/tmp/mingw/mingw64/bin:$PATH"
powershell.exe -NoProfile -Command 'Get-Process program -ErrorAction SilentlyContinue | Stop-Process -Force' >/dev/null 2>&1
~/.platformio/penv/Scripts/pio.exe test -e native -f native/test_PeoplesUrlParser -f native/test_strings > "$TMPD/test-phase3-task1.log" 2>&1; echo "EXIT=$?"
grep -E 'PASS|FAIL|Tests|ERRORED' "$TMPD/test-phase3-task1.log" | tail -20
```

Expected: `test_PeoplesUrlParser` PASS; `test_strings` fails only at the known pre-existing `test_Punycode`.

- [ ] **Step 5: Commit**

```bash
git add test/native/test_PeoplesUrlParser/
git commit -m "add native URL parser characterisation suite"
```

---

### Task 2: Remove the unguarded URL dump from the SD cache path

**Why:** `lib/meatloaf/meatloaf.cpp:1297` calls `::PeoplesUrlParser::dump()` unconditionally inside the `#ifdef SD_CARD` cache branch. Each SD-cached open prints 13 `printf` lines (URL parts, root, base) and the single call keeps `PeoplesUrlParser::dump()` (0x102) and its format strings in the release firmware. The disassembly at `4206baf9` in `elf-phase2-task5` confirms the call is inside `MFile::openStreamWithCache`.

**Files:**
- Modify: `lib/meatloaf/meatloaf.cpp`

- [ ] **Step 1: Delete the call**

Remove the line `::PeoplesUrlParser::dump(); // Show url parts` from `MFile::openStreamWithCache`. Leave `PeoplesUrlParser::dump()` itself in place (it is still used under `#ifdef VERBOSE_HTTP` for debugging).

- [ ] **Step 2: Release build and verify the symbol is gone**

Build as in Task 1 Step 1, log `$TMPD/build-phase3-task2.log`, copy ELF to `$TMPD/elf-phase3-task2`.

```bash
~/.platformio/packages/toolchain-xtensa-esp-elf/bin/xtensa-esp-elf-nm -C "$TMPD/elf-phase3-task2" | grep 'PeoplesUrlParser::dump'
```

Expected: no output (the function and its strings are dropped from this release image); Flash drops below the Task 1 baseline; RAM does not increase.

- [ ] **Step 3: COM3 boot check**

Flash the release image with `pio run -e freenove-esp32-s3-wroom-1 -t upload --disable-auto-clean`, open COM3 at 2,000,000 baud, and confirm boot reaches `READY.`. Open a cached URL if the board is available and confirm no `mRawUrl:` block is printed. C64 not attached.

- [ ] **Step 4: Commit**

```bash
git add lib/meatloaf/meatloaf.cpp
git commit -m "openStreamWithCache: remove unconditional URL dump"
```

---

### Task 3: `mstr::split` and `joinToString` without repeated copies

**Why:** `mstr::split` (0xca) assigns `rest = rest.substr(pos+1)` on every token, so splitting an n-token path copies the shrinking tail n times. `MFSOwner::File` splits every open path; `PeoplesUrlParser::processPath` splits path, host/user and name parts. `mstr::joinToString` (0xd0) takes the separator by value, takes the vector by value in the overload, and builds the result without reserving.

**Files:**
- Modify: `lib/utils/string_utils.cpp`
- Modify: `lib/utils/string_utils.h`
- Modify: `test/native/test_strings/test_stringops.cpp`

- [ ] **Step 1: Add characterisation tests first**

Extend `test_mstrHelpers()` (or add new tests) to pin:
- `split("a,b,c", ',')` → 3 parts; `split("", ',')` → 1 empty part; `split("a,", ',')` → `{"a", ""}`; `split("a,b,c", ',', 2)` → `{"a", "b,c"}`; `limit = 1` → whole input.
- `joinToString` for `{"a", "b"}`, `{"a"}`, `{"", ""}`, and the current single-empty-part result. Run `test_strings` and record the existing output before changing the implementation.

- [ ] **Step 2: Rewrite the two helpers**

- `split`: keep the exact loop conditions and limit arithmetic, but track a `start` index and `toSplit.find(ch, start)` and `parts.emplace_back(toSplit, start, pos - start)`; one allocation/part instead of re-copying the remainder. Preserve the final `parts.push_back(toSplit.substr(start))`.
- `joinToString`: take `const std::string& separator` (both overloads; vector overload `const std::vector<std::string>&` unless a header user requires the copy), `reserve` the sum of element sizes plus separators, keep the existing separator/trailing-erase behavior exactly (see Review Focus).

- [ ] **Step 3: Run tests and release build**

Run Task 1 Step 4 (test_strings). Expected: only `test_Punycode` fails. Build release as Task 1 Step 1 to `$TMPD/elf-phase3-task3`; Flash must not increase; compare `xtensa-esp-elf-nm -C -S` sizes of `mstr::split` and `mstr::joinToString`.

- [ ] **Step 4: Commit**

```bash
git add lib/utils/string_utils.cpp lib/utils/string_utils.h test/native/test_strings/test_stringops.cpp
git commit -m "mstr: stop re-copying the tail in split/joinToString"
```

---

### Task 4: `startsWith`, `endsWith` and `contains` without temporary strings

**Why:** `startsWith` (0x97) and `endsWith` (0x96) each allocate two `std::string`s per call (`s.substr(...)` and a copy of the pattern), and call `strlen` twice. They run on every `cd`, URL rebuild and `MFSOwner` open. `contains` copies the pattern into a `std::string`; the `const char*` overload copies the whole content.

**Files:**
- Modify: `lib/utils/string_utils.cpp`
- Modify: `lib/utils/string_utils.h`
- Modify: `test/native/test_strings/test_stringops.cpp`

- [ ] **Step 1: Add tests for the edge cases**

Pin: empty string/pattern, `startsWith`/`endsWith` with pattern longer than the string, case-sensitive and case-insensitive matches, `contains` with an empty pattern, a missing pattern, and case-insensitive matching.

- [ ] **Step 2: Replace the bodies**

- `startsWith`: compare `s[0..plen)` with `pattern` directly using `compare_char` / `compare_char_insensitive`; keep the current null-pattern and empty-string return values.
- `endsWith`: compare from `s.size() - plen` directly; same guards.
- `contains(std::string&, const char*, bool)`: change to `const std::string&` in the header/definition; for case-sensitive use `content.find(match) != npos` (handle empty pattern using the same rule as current `std::search`), for case-insensitive use a direct scan or `std::search` with iterators over `match` (no `std::string` copy). For the `const char*` overload, avoid building a temporary `std::string` if a direct scan is short.

- [ ] **Step 3: Run tests and release build**

Run `test_strings`; expected only `test_Punycode` fails. Build release to `$TMPD/elf-phase3-task4`; Flash must not increase; compare `nm` sizes.

- [ ] **Step 4: Commit**

```bash
git add lib/utils/string_utils.cpp lib/utils/string_utils.h test/native/test_strings/test_stringops.cpp
git commit -m "mstr: compare prefixes/suffixes without temporary strings"
```

---

### Task 5: Wildcard `mstr::compare` without heap arrays, and const entry in `compareFilename`

**Why:** `mstr::compare` (0x132) allocates two `new bool[m+1]` arrays for every wildcard filename comparison. Directory listing and LOAD wildcard checks call it for every entry. `MFile::getSourceStream` also copies every entry name into `entryName` only because `compareFilename`'s first argument is non-const, although the function never changes it.

**Files:**
- Modify: `lib/utils/string_utils.cpp`
- Modify: `lib/utils/string_utils.h`
- Modify: `lib/meatloaf/meatloaf.cpp` (`getSourceStream` copy removal)
- Modify: `test/native/test_strings/test_stringops.cpp`

- [ ] **Step 1: Pin wildcard behavior in tests**

Add tests for `mstr::compare` with: exact match, mismatch, `*` at start/middle/end, multiple `*`, `?`, empty pattern/content, case-sensitive and case-insensitive. Add a `compareFilename` test showing that on a match with `wildcard == true` the second argument becomes the entry name, and that `filename == "*"` matches the first entry. Run `test_strings`; only `test_Punycode` may fail.

- [ ] **Step 2: Replace `mstr::compare`**

Use a single-pass greedy matcher with `size_t` indices and backtracking for `*`: O(1) extra memory, O(n) time, same full-string `*`/`?`/case rules as the current DP. Keep the case-insensitive comparison on `unsigned char` exactly as now.

- [ ] **Step 3: Make the entry parameter `const`**

Change `compareFilename(std::string &entry, std::string &filename, ...)` to `compareFilename(const std::string &entry, std::string &filename, ...)` in header and source. Keep `filename` mutable. In `MFile::getSourceStream`, pass `pointedFile` directly instead of copying to `entryName`.

- [ ] **Step 4: Run tests, other callers, release build**

Run `test_strings`, `test_csm_read` (also exercises `compareFilename`), and Task 1 URL suite. Build release to `$TMPD/elf-phase3-task5`; Flash must not increase; `nm` should show no change to `mstr::compare` semantics and the `MFile::getSourceStream` size should drop or stay.

- [ ] **Step 5: Commit**

```bash
git add lib/utils/string_utils.cpp lib/utils/string_utils.h lib/meatloaf/meatloaf.cpp test/native/test_strings/test_stringops.cpp
git commit -m "mstr: match wildcards without heap arrays; const entry in compareFilename"
```

---

### Task 6: `MFSOwner::File` hot-path cleanup and `MFile::getSourceStream`

**Why:** `MFSOwner::File` (0x889) runs on every open. It always copies the path into `head`, rebuilds `path`, and calls `joinToString` for an always-empty range (`pathIterator == end` at that point). Those copies are wasted for the common path with no `/:` separator.

**Files:**
- Modify: `lib/meatloaf/meatloaf.cpp`

- [ ] **Step 1: Skip the `/:` normalization when there is nothing to normalize**

At the top of `MFSOwner::File`, guard the `/:` block with `if (path.find("/:") != std::string::npos)`. Inside the block keep the existing tail/scheme/erase logic unchanged. This avoids several string copies for the common path while preserving query/fragment handling.

- [ ] **Step 2: Remove the always-empty `joinToString` call**

`auto sourcePathInStream = mstr::joinToString(&pathIterator, &end, "/");` runs before `pathIterator--`, when `pathIterator == end`, so it always returns `""`. Remove it; set `targetFile->pathInStream` only where the later, real `joinToString` result is produced. Keep the default-`default_fs` path's `pathInStream` empty as now.

- [ ] **Step 3: Verify**

No native suite compiles `meatloaf.cpp`. Build release to `$TMPD/elf-phase3-task6`; Flash must not increase; `nm` `MFSOwner::File` size should drop. Flash/upload to COM3 and run a harmless console path check (`cd /sd`, `ls` if an SD card is mounted; do not modify SD data), confirm boot to `READY.` and same output. C64 not attached.

- [ ] **Step 4: Commit**

```bash
git add lib/meatloaf/meatloaf.cpp
git commit -m "MFSOwner::File: skip needless path copies and empty join"
```

---

### Task 7: `PeoplesUrlParser` copy and split reductions

**Why:** `resetURL`, `processHostPort`, `processUserPass`, `processAuthority` and `processAuthorityPath` take strings by value; `processPath` splits path and name with vectors; `resetURL` canonicalizes the path twice (`cleanPath()` then `rebuildUrl()` → `cleanPath()`). The parser runs on every `MFile` construction and `parseURL` call.

**Files:**
- Modify: `lib/utils/peoples_url_parser.cpp`
- Modify: `lib/utils/peoples_url_parser.h`
- Modify: `test/native/test_PeoplesUrlParser/test_PeoplesUrlParser.cpp`

- [ ] **Step 1: Refactor under the Task 1 tests**

- Change private helper parameters and `resetURL` to `const std::string&` in header and source (`processHostPort`, `processUserPass`, `processAuthorityPath`, `processAuthority`, `resetURL`). Keep all assignments/output identical.
- Replace `mstr::split` in `processHostPort`, `processUserPass`, and `processAuthority` with direct `find(delim)` + `substr`; keep the existing two-part (`limit 2`) result including a missing delimiter leaving the second field unchanged.
- Replace the `processPath` name extraction `split(path, '/')` and extension extraction `split(name, '.')` with `rfind('/')` / `rfind('.')`; preserve the `/:` branch and all empty/trailing-slash cases.
- Remove the `cleanPath()` call immediately after `processPath()` in `resetURL`; `rebuildUrl()` already prepends `/` when needed and calls `cleanPath()`. Confirm the URL suite covers relative paths, `..`, and the nested URL-in-path case so this is proven equivalent; if any test output changes, keep the call and record why.
- Leave query/fragment `split` calls in `processPath` alone for this task.

- [ ] **Step 2: Run tests and release build**

Run Task 1 suite (plus `test_tcp`, which compiles the parser). Build release to `$TMPD/elf-phase3-task7`; Flash must not increase; compare `nm` sizes of `resetURL`, `processPath`, `processHostPort`, `processUserPass`, `processAuthority`, `processAuthorityPath`.

- [ ] **Step 3: Commit**

```bash
git add lib/utils/peoples_url_parser.cpp lib/utils/peoples_url_parser.h test/native/test_PeoplesUrlParser/test_PeoplesUrlParser.cpp
git commit -m "PeoplesUrlParser: remove copies, vector splits and duplicate canonicalization"
```

---

### Task 8: Query/fragment lookup and `util_tokenize` without `stringstream`

**Why:** `get_value_from_pairs` (0x146) calls `util_tokenize` twice per key; `util_tokenize` (0x96) uses `std::stringstream` + `getline` and copies the input by value. `parse_cache_fragment` calls `fragmentValue()` three times per URL that has a `#fragment`, so a cache fragment pays six tokenizer runs. This is hit on every cached open and on `queryValue`/`fragmentValue` callers.

**Files:**
- Modify: `lib/utils/utils.cpp`
- Modify: `lib/utils/utils.h` (parameter const refs if needed)
- Modify: `lib/utils/peoples_url_parser.cpp`

- [ ] **Step 1: Pin tokenizer and lookup behavior**

Via the URL suite, pin `queryValue` / `fragmentValue` / `queryParam` for: multiple pairs, missing key, case-insensitive key, value containing `=` (`a=1=2`), empty pair (`a=1&&b=2`), trailing `&`, and an empty value (`a=`). Add a direct `util_tokenize` vector test in the URL suite if it links that shape.

- [ ] **Step 2: Rewrite `util_tokenize`**

Replace the `stringstream`/`getline` loop with index scanning over the input that matches `std::getline`'s empty/trailing-delimiter behavior (trailing delimiter does not add an empty token; empty input returns an empty vector). Keep the by-value overload or change to `const std::string&` in header+source. Leave `util_tokenize_uint8` alone unless the same change is trivially equivalent.

- [ ] **Step 3: Rewrite `get_value_from_pairs`**

Scan `data` with `find('&')` and `find('=')` without creating `parts`/`kv` vectors or lowercasing whole strings per candidate. For case-insensitive matching, compare key characters case-insensitively instead of copying both keys through `util_tolower`. Preserve the current requirement that a pair has at least one character after `=` (the `a=` case) and return the first matching pair. Keep `queryValue`/`fragmentValue`/`parse_cache_fragment` behavior identical.

- [ ] **Step 4: Run tests and release build**

Run URL suite, `test_strings`, `test_ws`, `test_html_query`. Build release to `$TMPD/elf-phase3-task8`; Flash must not increase; compare `nm` sizes of `util_tokenize` and `get_value_from_pairs`.

- [ ] **Step 5: Commit**

```bash
git add lib/utils/utils.cpp lib/utils/utils.h lib/utils/peoples_url_parser.cpp test/native/test_PeoplesUrlParser/test_PeoplesUrlParser.cpp
git commit -m "url lookup: scan query/fragment pairs without stringstream or vectors"
```

---

### Task 9: Close out phase 3

**Files:** none.

- [ ] **Step 1: Run the final native suites**

```bash
export PATH="/tmp/mingw/mingw64/bin:$PATH"
powershell.exe -NoProfile -Command 'Get-Process program -ErrorAction SilentlyContinue | Stop-Process -Force' >/dev/null 2>&1
~/.platformio/penv/Scripts/pio.exe test -e native -f native/test_PeoplesUrlParser -f native/test_strings -f native/test_ws -f native/test_html_query -f native/test_cast -f native/test_csm_read -f native/test_tcp > "$TMPD/test-phase3-final.log" 2>&1; echo "EXIT=$?"
grep -E 'PASS|FAIL|Tests|ERRORED' "$TMPD/test-phase3-final.log" | tail -30
```

Expected: all PASS except the known pre-existing `test_Punycode` failure in `test_strings` (and any host-tooling failure that already exists on the branch; record it).

- [ ] **Step 2: Record release deltas and restore `build_type = debug`**

Collect Flash/RAM from `build-phase3-baseline.log` and each `build-phase3-taskN.log`; report per-task deltas and total. Set `platformio.ini` back to `build_type = debug ;debug ;release`, rebuild, copy the debug ELF, flash to COM3, and confirm boot reaches `READY.` and `config load` still works. Record that no C64 check ran.

- [ ] **Step 3: Next plan**

Layer 6 (IEC / fast-loader) comes next and is hardware-checked only. Do not start it here. The saved phase 3 ELF snapshots and `nm` size list feed the layer 6 plan.
