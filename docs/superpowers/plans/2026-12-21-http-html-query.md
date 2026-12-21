# Full-Mode HTTP HTML Query (`hq`) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Add CSS-selector HTML querying (`hq`) to Meatloaf's native full-mode `HTTPMStream`, mirroring the existing RFC 6901 JSON Pointer (`j`) command and reusing its JiffyDOS-safe Phase 1 / Phase 1.5 / Phase 2 read pipeline.

**Architecture:**
- Vendor `components/gumbo` (pure-C HTML5 parser) and `components/gumbo-query` (exception-free, PSRAM-routed CSS selector engine) from `idolpx/fujinet-firmware`.
- Build a pure C++ module `lib/meatloaf/network/html_query.{h,cpp}` with zero ESP-IDF dependencies so all parsing, CSS selection, text/UTF-8 normalization, last-selector caching, and bounds checks run natively under `test/native/test_html_query/`.
- Integrate `hq` into `HTTPMStream` (`lib/meatloaf/network/http.{h,cpp}`), generalizing the Phase 2 query result buffer (`_queryResultActive` / `_queryResult` / `_queryResultPos`) so `j` and `hq` share identical `available()` and EOI framing.
- Strictly native Meatloaf only — zero changes to FujiNet components (`iecNetwork`, `fnjson`, `network-protocol`, `iecFuji`).

**Tech Stack:** C++17, ESP-IDF / PlatformIO (`fujiloaf-rev0` + `native`), vendored `gumbo` (Apache-2.0) and `gumbo-query` (MIT), Unity native tests.

---

## Global Constraints

- **`DISABLE_HTML_QUERY` gates the whole feature.**
  - `lib/meatloaf/network/html_query.{h,cpp}` and all `hq` hooks in `lib/meatloaf/network/http.{h,cpp}` are guarded by `#if !defined(DISABLE_HTML_QUERY) && !defined(MIN_CONFIG) && !defined(MEATLOAF_FS) // MEATLOAF-GATE`.
  - When gated off, `gumbo` and `gumbo-query` are unreferenced and dropped by the linker.
  - Document `-D DISABLE_HTML_QUERY` in `platformio.ini.sample` beside the other `DISABLE_*` flags.
- **License headers:** Every new Meatloaf-authored file starts with the GPL v3 header (year 2026) before `#pragma once` / include guards / `// MEATLOAF-GATE`. Vendored `components/gumbo` and `components/gumbo-query` keep their original upstream headers untouched.
- **No C++ exceptions (`-fno-exceptions`):** No `std::stoi`/`std::stoul`, no `throw`/`try`/`catch`. Parse indices with manual digit loops (overflow-safe).
- **Memory safety:**
  - `gumbo-query` already routes Gumbo DOM allocations to PSRAM via `heap_caps_malloc_prefer(..., MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT, MALLOC_CAP_8BIT)`.
  - Enforce a default HTML body cap before parsing: **512 KB** on PSRAM builds (`CONFIG_SPIRAM`), **32 KB** on non-PSRAM builds, returning status `-99` + `"HTML too large"` when exceeded.
  - Free the cached `CDocument` on `c` (clear), next `s` (send), and `close()`.
- **Command dispatch order:** `hq` MUST be checked **before** the `h` request-header branch in `HTTPMStream::handleCommand()`, because CSS selectors frequently contain `:` (e.g. `li:first-child`, `a:not(.x)`).
- **Build hygiene:** Adding new components requires removing `.pio/build/<env>/CMakeCache.txt` before `pio run`.

---

## Command Grammar (`hq`)

Everything **before the first space** is the `hq` verb and modifiers; everything **after the first space** (trimmed) is passed verbatim to `gumbo-query` as a CSS selector. Only PETSCII/cc65-safe punctuation is used (`[ ] @ : ? *`).

| Command | Mode | Output (UTF-8 → PETSCII via `mstr::toPETSCII2`) |
|---|---|---|
| `hq <sel>` | `index = 0`, `Text` | Normalized text of match 0 (empty/EOI if none) |
| `hq? <sel>` | `Count` | Match count as ASCII digits (`"0"`, `"30"`, …) |
| `hq[<n>] <sel>` | `index = n`, `Text` | Normalized text of match `n` (empty/EOI if out of range) |
| `hq@<attr> <sel>` | `index = 0`, `Attr` | Attribute `<attr>` of match 0 (empty/EOI if missing) |
| `hq[<n>]@<attr> <sel>` | `index = n`, `Attr` | Attribute `<attr>` of match `n` |
| `hq:<mode> <sel>` | `index = 0`, `<mode>` | Extractor for match 0 (`text`, `raw`, `own`, `html`, `outer`, `tag`) |
| `hq[<n>]:<mode> <sel>` | `index = n`, `<mode>` | Extractor for match `n` |
| `hq[*] <sel>` | `All`, `Text` | All matches' normalized text joined by `\r` |
| `hq[*]@<attr> <sel>` | `All`, `Attr` | All matches' `<attr>` (skipping empty?) — joined by `\r` |
| `hq[*]:<mode> <sel>` | `All`, `<mode>` | All matches' extracted values joined by `\r` |

- **Text normalization** (`text` and `own` modes):
  - Replace common UTF-8 punctuation before `toPETSCII2()`: `U+00A0` (NBSP) → `' '`, `U+2018`/`U+2019` → `'\''`, `U+201C`/`U+201D` → `'"'`, `U+2013`/`U+2014` → `'-'`, `U+2026` → `"..."`, `U+2022` → `'*'`.
  - Collapse consecutive ASCII whitespace (`' '`, `'\t'`, `'\r'`, `'\n'`, `'\f'`, `'\v'`) into a single space and trim leading/trailing spaces.
- **Error semantics:**
  - 0 matches, out-of-range `[n]`, or missing attribute → empty result, immediate EOI (`ST AND 64`) on `GET#` (except `hq?` which returns `"0"`).
  - Invalid `hq` modifier syntax, empty selector, or oversized HTML → `responseStatus = -99` and short error message (`"HTML query syntax error"`, `"HTML too large"`, `"HTML parse error"`).

---

## Tasks

### Task 1: Vendor `components/gumbo` and `components/gumbo-query`
- [x] Download all 32 files into `components/gumbo/` and all 17 files into `components/gumbo-query/` from `idolpx/fujinet-firmware` (`master`), preserving upstream licenses and headers.
- [x] Add `gumbo-query` to `PRIV_REQUIRES` in `src/CMakeLists.txt`.
- [x] Document `-D DISABLE_HTML_QUERY` in `platformio.ini.sample`.
- [x] Verify: all files present, `CMakeLists.txt` valid, no extra FujiNet files pulled in.

### Task 2: Pure C++ HTML Query Engine (`lib/meatloaf/network/html_query.{h,cpp}`) + Native Unit Tests
- [x] Create `lib/meatloaf/network/html_query.h` and `lib/meatloaf/network/html_query.cpp` with Meatloaf GPL v3 (2026) header and `MEATLOAF-GATE` guard.
- [x] Implement:
  - `parseHtmlQueryCommand(const std::string& cmd, HtmlQuerySpec& out, std::string& errOut)`
  - `normalizeHtmlText(const std::string& utf8)`
  - `HtmlQueryEngine`: `setMaxDocumentBytes()`, `parse(const char* data, size_t len, std::string& errOut)`, `isParsed()`, `reset()`, `query(const HtmlQuerySpec& spec, std::string& resultOut, std::string& errOut)` with cached `CDocument`, cached source buffer span for `:html`/`:outer`, and last-selector cache (`_lastSelector`, `_lastNodes`).
- [x] Create `test/native/test_html_query/` (`engine_sources.cpp`, `test_html_query.cpp`) covering:
  - Grammar parsing (valid forms, case-insensitivity of verb/mode, invalid modifiers, empty selector, CSS selectors containing `:`, `[attr=val]`, `#id`, `>`, `,`).
  - CSS selectors against realistic & malformed HTML5 (unclosed `<p>`, `<br>`, `<img>`, `<meta>`, nested elements, HTML entities `&amp;`, `&nbsp;`, `&#x27;`).
  - `hq`, `hq?` (0 and N matches), `hq[n]` (in-range and out-of-range), `hq@attr`, `hq[n]@attr` (present and missing), `hq:raw`, `hq:own`, `hq:html`, `hq:outer`, `hq:tag`, `hq[*]`, `hq[*]@attr`, `hq[*]:tag`.
  - UTF-8 punctuation & whitespace normalization.
  - Last-selector caching across repeated queries and cache invalidation on `reset()` / re-`parse()`.
  - Size cap enforcement (`HTML too large`).
- [x] Verify: native test compiles and passes all assertions.

### Task 3: Integrate `hq` into `HTTPMStream` (`lib/meatloaf/network/http.{h,cpp}`)
- [x] Generalize Phase 2 query result state in `HTTPMStream` so `j` and `hq` share `_queryResultActive`, `_queryResult`, `_queryResultPos`, and `available()`.
- [x] Add `_pendingHtmlQuery` and `std::unique_ptr<HtmlQueryEngine> _htmlEngine` (under `MEATLOAF-GATE`).
- [x] Add `performHtmlQuery(const std::string& cmd)` in `http.cpp`:
  - Lazily parses `_bodyCapture` on first `hq` call.
  - Runs `HtmlQueryEngine::query()`, converts result via `mstr::toPETSCII2()`, stages into Phase 2 query buffer (or sets `ctx.responseStatus = -99` on error).
- [x] Dispatch `hq` commands in `HTTPMStream::handleCommand()` **before** the `h` request-header parser:
  - Immediate execution if `_bodyCapture` is populated + advance `_responseBufPos = _responseBuffer.size()`.
  - Deferred execution via `_pendingHtmlQuery` in Phase 1.5 if `_bodyCapture` is not yet populated.
- [x] Reset `_htmlEngine` and `_pendingHtmlQuery` in `c` (clear), `s` (send / Phase 1 new body), and `close()`.
- [x] Fix `performJsonQuery()` to use `cJSON_ParseWithLength((const char*)_bodyCapture.data(), _bodyCapture.size())` instead of `cJSON_Parse()`.
- [x] Verify: `test_http_full_client` and `test_html_query` native tests pass, and `fujiloaf-rev0` embedded firmware builds cleanly (and check flash delta).
