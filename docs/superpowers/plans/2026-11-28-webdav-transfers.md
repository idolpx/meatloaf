# WebDAV Transfers Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Copying to and from `/sd` and flash over WebDAV works every time in Finder and Windows Explorer, at link speed, without stalling at the end, with real locking, free space, ranges and correct metadata.

**Architecture:** Fix in place inside esp_http_server (spec Approach A). Transport first (WiFi association, TCP window), then the upload write path, connection close, a raw streaming GET/HEAD path for WebDAV clients, and a reworked PROPFIND/LOCK/MOVE surface. Pure logic (range parsing, dates, client detection, lock table) lives in one ESP-free unit so it can be tested natively; everything touching sockets is verified on hardware with curl scripts, `mount_webdav`/Finder and `litmus`.

**Tech Stack:** ESP-IDF via PlatformIO, esp_http_server, lwIP, C++17, Unity (native tests), bash + curl + tshark (hardware checks).

**Spec:** `docs/superpowers/specs/2026-11-28-webdav-transfers-design.md`

## Global Constraints

- Board for all hardware checks: `fujiloaf-rev0` at `meatloaf.local` (192.168.1.144). Also build `lolin-d32-pro` and `esp32-s3-devkitc-1` in the final task.
- Build: check `pgrep -fl "[p]io run"` first and never run two builds; `PATH=~/.platformio/penv/bin:$PATH pio run -e fujiloaf-rev0`. Redirect output to a file and grep it; never pipe pio through `tail`.
- Flash recipe (the capture daemon holds the port): `S=.claude/skills/commodore64-debugging/scripts; ~/.platformio/penv/bin/python $S/meatloaf_debug.py capture stop; PATH=~/.platformio/penv/bin:$PATH pio run -e fujiloaf-rev0 -t nobuild -t upload; MEATLOAF_CAPTURE_TS=1 ~/.platformio/penv/bin/python $S/meatloaf_debug.py capture start`. Serial log: `/tmp/meatloaf_serial.log`.
- Never report 201/200 for a file not written whole. Writes stay in place; a failed overwrite loses the old file (user decision) but the partial file is removed.
- WebDAV clients (User-Agent contains `WebDAVFS`, `Microsoft-WebDAV-MiniRedir` or `litmus`, or header `Translate: f`) get raw bytes everywhere, web root included. Browsers keep `send_file`'s templated/`.gz` output unchanged. Directory GETs always go to `send_file`.
- MOVE: POSIX `rename()` when both ends are local and on the same filesystem (both `/sd…` or both flash); `MFile` copy-then-delete only across filesystems or for network paths; unlink source only after the copy fully succeeds.
- No new permanent task stacks (Approach B needs the user's go-ahead after Task 8's measurement).
- `ESP-IDF is -fno-exceptions`: no `std::stoi`; parse with `strtoull` and check the end pointer.
- Every behaviour change gets a line in AGENTS.md (one dated entry, written in Task 9), with measured numbers.
- Commit messages carry no AI attribution.

## Review Focus

1. **Zero-byte files**: PUT with `Content-Length: 0`, and a chunked PUT whose first chunk is `0`, must create an empty file (201); GET of it returns 200 with `Content-Length: 0`. Pinned in Task 3 and Task 5.
2. **Awkward names**: spaces, `+`, `%`, `#`, and non-ASCII (`é`, `┴`) must round-trip: PUT under the encoded name, PROPFIND lists an href that decodes back to the same name, GET returns the bytes. `+` must not become a space. Pinned in Task 6.
3. **Client gives up mid-upload** (curl killed at ~50%): the partial file is gone, the server answers the next request within a second, internal heap returns to its idle level. Pinned in Task 3.
4. **Ranges at the edges**: `bytes=0-0`, `bytes=-1`, `bytes=<size-1>-`, `bytes=<size>-` (416), `bytes=-0` (416), a range on a 0-byte file (416). Pinned in Task 2 (native) and Task 5 (hardware).
5. **LOCK then PUT with the token** (what Finder and Office do): LOCK creates the file, PUT carrying `If: (<token>)` succeeds, PUT without it answers 423, UNLOCK frees it. Pinned in Task 7.

---

### Task 1: Transport - link visibility, TCP window decision, bench scripts

**Files:**
- Modify: `lib/hardware/fnWiFi.cpp` (already changed in the working tree: all-channel scan, sort by signal, connect log line - commit it as is)
- Modify: `lib/console/Commands/NetworkCommands.cpp:225-245` (`ifconfig`)
- Modify: `sdkconfig.fujiloaf-rev0` (TCP window, already 23040 in the working tree) and, depending on Step 5, the 21 PSRAM sdkconfigs at 65534
- Create: `test/hardware/webdav_bench.sh`
- Create: `test/hardware/webdav_check.sh`

**Interfaces:**
- Produces: `test/hardware/webdav_bench.sh [host] [sizes...]` prints one line per transfer `<op> <bytes> <http_code> <seconds> <bytes/s> <same|DIFFERENT|->`, 3 runs each, cleans up its files. `test/hardware/webdav_check.sh [host]` runs named checks and prints `PASS <name>` / `FAIL <name>: <detail>`, exit status = number of failures. Later tasks add checks to it as bash functions `check_<name>`.

- [ ] **Step 1: Write `webdav_bench.sh`.** Generates random files in `${TMPDIR}` for each size (default `0 1024 1048576 20971520`), per run does: PUT with Content-Length, PUT chunked with `X-Expected-Entity-Length`, GET of the first and `cmp` against the source, a discard PUT to `/sd/._zzbench.bin` (network-only rate). Target files `/sd/zz_bench_*.bin`, DELETEd at the end. Mirrors the brainstorming bench (`curl -w "%{http_code} %{time_total} %{speed_upload}"`).

- [ ] **Step 2: Write `webdav_check.sh` with its framework and the first check** `check_options`: `OPTIONS /` answers 200 with a `DAV:` header containing `1` and `2`.

- [ ] **Step 3: Add RSSI, channel and AP BSSID to `ifconfig`.** After the `Status:` line, call `esp_wifi_sta_get_ap_info(&ap)`; on `ESP_OK` print `AP BSSID: %02X:…`, `Channel: %d`, `RSSI: %d dBm`. Nothing printed when not connected.

- [ ] **Step 4: Build, flash, verify the link.** Run `meatloaf_debug.py send "ifconfig" --wait 1.5`. Expected: `RSSI:` line present, AP BSSID `58:EF:68:43:90:8D` (or whichever is strongest), RSSI better than -60.

- [ ] **Step 5: Decide the TCP window.** Run `webdav_bench.sh meatloaf.local 1048576` three times at 23040 (current). Set `CONFIG_LWIP_TCP_WND_DEFAULT` and `CONFIG_TCP_WND_DEFAULT` back to 65534 in `sdkconfig.fujiloaf-rev0`, rebuild (full rebuild, ~16 min), flash, rerun three times. Keep whichever is not worse; on a tie keep 23040. If 23040 wins, apply both keys = 23040 to every sdkconfig that has `CONFIG_LWIP_TCP_WND_DEFAULT=65534` and `CONFIG_SPIRAM=y` (non-PSRAM boards keep their own values). Record both result sets in the commit message.

- [ ] **Step 6: Idle ping jitter, one look.** `ping -c 50 -i 0.2 meatloaf.local` with nothing else running, then again with `meatloaf_debug.py send "ps"` checks before/after. If the max RTT stays > 300 ms, note the numbers in the commit message for the AGENTS.md entry; do not chase it further in this plan unless it is clearly a task of ours.

- [ ] **Step 7: Run `webdav_check.sh`.** Expected: `PASS options`, exit 0.

- [ ] **Step 8: Commit.**
```bash
git add lib/hardware/fnWiFi.cpp lib/console/Commands/NetworkCommands.cpp sdkconfig.* test/hardware/webdav_bench.sh test/hardware/webdav_check.sh
git commit -m "fix(wifi): join strongest AP, show link in ifconfig; tune TCP window"
```

### Task 2: ESP-free WebDAV helpers with native tests

**Files:**
- Create: `lib/www/webdav/dav_util.h`, `lib/www/webdav/dav_util.cpp` (no ESP, lwIP or httpd includes; `<string>`, `<ctime>`, `<cstdint>`, `<functional>`, `<vector>` only)
- Create: `test/native/test_webdav_util/test_webdav_util.cpp`, `test/native/test_webdav_util/engine_sources.cpp` (`#include "../../../lib/www/webdav/dav_util.cpp"`, pattern of `test/native/test_console_dos/engine_sources.cpp`)

**Interfaces:**
- Produces (namespace `WebDav`):
  - `struct ByteRange { uint64_t first; uint64_t last; };` (inclusive)
  - `enum class RangeResult { None, Satisfiable, Unsatisfiable, Whole };` - `None`: no/unparsable header; `Whole`: multi-range (serve 200).
  - `RangeResult parseRange(const std::string &header, uint64_t size, ByteRange &out);`
  - `std::string formatIso8601(time_t t);` -> `"2026-11-28T13:33:57Z"` (UTC)
  - `bool isDavClient(const std::string &userAgent, const std::string &translate);`
  - `uint32_t parseLockTimeout(const std::string &timeoutHeader);` -> default 600, `Infinite` -> 3600, clamp to [1, 3600]
  - `std::string extractLockToken(const std::string &ifOrLockTokenHeader);` -> the `opaquelocktoken:…` inside `<…>`, or `""`
  - `struct Lock { std::string path, token, owner; bool deep; time_t expires; };`
  - `class LockTable { public: enum class Status { Ok, Conflict, Full, NotFound };`
    `LockTable(size_t capacity, std::function<uint32_t()> rng);`
    `Status acquire(const std::string &path, bool deep, const std::string &owner, uint32_t timeoutSec, time_t now, std::string &tokenOut);`
    `Status refresh(const std::string &token, uint32_t timeoutSec, time_t now);`
    `Status release(const std::string &path, const std::string &token, time_t now);`
    `bool blocks(const std::string &path, const std::string &ifHeader, time_t now) const;` (locked by itself or by a deep lock on an ancestor, and no token in `ifHeader` matches)
    `const Lock *find(const std::string &path, time_t now) const; };`
  - Tokens: `opaquelocktoken:` + RFC 4122 v4 UUID text from four `rng()` words. Expired locks are reclaimed lazily by every call that takes `now`.

- [ ] **Step 1: Write the failing tests.**
```cpp
void test_range_basic() { ByteRange r;
  TEST_ASSERT(parseRange("bytes=0-0", 10, r) == RangeResult::Satisfiable); TEST_ASSERT_EQUAL_UINT64(0, r.first); TEST_ASSERT_EQUAL_UINT64(0, r.last);
  TEST_ASSERT(parseRange("bytes=2-", 10, r) == RangeResult::Satisfiable); TEST_ASSERT_EQUAL_UINT64(9, r.last);
  TEST_ASSERT(parseRange("bytes=-3", 10, r) == RangeResult::Satisfiable); TEST_ASSERT_EQUAL_UINT64(7, r.first);
  TEST_ASSERT(parseRange("bytes=5-100", 10, r) == RangeResult::Satisfiable); TEST_ASSERT_EQUAL_UINT64(9, r.last); }
void test_range_edges() { ByteRange r;
  TEST_ASSERT(parseRange("bytes=10-", 10, r) == RangeResult::Unsatisfiable);
  TEST_ASSERT(parseRange("bytes=-0", 10, r) == RangeResult::Unsatisfiable);
  TEST_ASSERT(parseRange("bytes=0-", 0, r) == RangeResult::Unsatisfiable);
  TEST_ASSERT(parseRange("bytes=5-2", 10, r) == RangeResult::None);
  TEST_ASSERT(parseRange("", 10, r) == RangeResult::None);
  TEST_ASSERT(parseRange("items=0-1", 10, r) == RangeResult::None);
  TEST_ASSERT(parseRange("bytes=0-1,4-5", 10, r) == RangeResult::Whole); }
void test_iso8601() { TEST_ASSERT_EQUAL_STRING("1970-01-01T00:00:00Z", formatIso8601(0).c_str());
  TEST_ASSERT_EQUAL_STRING("2026-11-28T13:33:57Z", formatIso8601(1795872837).c_str()); }
void test_dav_client() { TEST_ASSERT_TRUE(isDavClient("WebDAVFS/3.0.0 (03008000) Darwin/22.6.0", ""));
  TEST_ASSERT_TRUE(isDavClient("Microsoft-WebDAV-MiniRedir/10.0.19045", ""));
  TEST_ASSERT_TRUE(isDavClient("litmus/0.13 neon/0.32", ""));
  TEST_ASSERT_TRUE(isDavClient("Mozilla/5.0", "f"));
  TEST_ASSERT_FALSE(isDavClient("Mozilla/5.0 (Macintosh) Safari/605", "")); }
void test_timeout() { TEST_ASSERT_EQUAL_UINT32(600, parseLockTimeout(""));
  TEST_ASSERT_EQUAL_UINT32(120, parseLockTimeout("Second-120"));
  TEST_ASSERT_EQUAL_UINT32(3600, parseLockTimeout("Infinite, Second-4100000000"));
  TEST_ASSERT_EQUAL_UINT32(3600, parseLockTimeout("Second-99999")); }
void test_lock_cycle() { /* rng returns a counter */
  acquire("/sd/a",false,…,600,now,tok) == Ok; tok starts with "opaquelocktoken:" and is 16+36 chars;
  acquire("/sd/a",…) == Conflict; blocks("/sd/a","",now) true; blocks("/sd/a","(<"+tok+">)",now) false;
  refresh(tok,600,now+500)==Ok; blocks at now+1000 still true; at now+1101 false (expired);
  release with wrong token == NotFound; release with tok == Ok; find == nullptr; }
void test_lock_deep_and_capacity() { deep lock on "/sd/dir" blocks "/sd/dir/x" but not "/sd/dirx";
  table of capacity 2 returns Full on the third acquire, Ok again once one expires; }
void test_extract_token() { TEST_ASSERT_EQUAL_STRING("opaquelocktoken:abc", extractLockToken("(<opaquelocktoken:abc>)").c_str());
  TEST_ASSERT_EQUAL_STRING("opaquelocktoken:abc", extractLockToken("<opaquelocktoken:abc>").c_str());
  TEST_ASSERT_EQUAL_STRING("", extractLockToken("(Not <DAV:no-lock>)").c_str()); }
```

- [ ] **Step 2: Run to verify they fail.** `~/.platformio/penv/bin/pio test -e native -f native/test_webdav_util > $TMPDIR/t.log 2>&1; grep -E "PASS|FAIL|Error" $TMPDIR/t.log`. Expected: build error (header missing).

- [ ] **Step 3: Implement `dav_util.h/.cpp`** to the interfaces above. `formatIso8601` uses `gmtime_r` + `strftime("%Y-%m-%dT%H:%M:%SZ")`. Number parsing via `strtoull` with end-pointer checks.

- [ ] **Step 4: Run to verify they pass.** Same command. Expected: 8 tests, 0 failures.

- [ ] **Step 5: Commit.** `git add lib/www/webdav/dav_util.* test/native/test_webdav_util && git commit -m "feat(webdav): ESP-free helpers for ranges, dates, locks"`

### Task 3: Upload write path

**Files:**
- Modify: `lib/www/webdav/webdav_server.cpp` (`Server::doPut`)
- Modify: `test/hardware/webdav_check.sh`

**Interfaces:**
- Consumes: Task 1 scripts.
- Produces: `doPut` writes in full 16 KB blocks; on any failure removes the target and returns 500 (or 507 when the write itself failed for space); logs one line `PUT <path> <bytes> in <ms> ms (<KB/s>)`.

- [ ] **Step 1: Add hardware checks** (they fail or misbehave on current firmware): `check_put_zero_cl` (PUT 0 bytes with Content-Length -> 201, PROPFIND Depth 0 shows `getcontentlength>0<`), `check_put_zero_chunked` (chunked body `0\r\n\r\n` with `X-Expected-Entity-Length: 0` -> 201, file exists, length 0), `check_put_roundtrip_1m` (1 MB CL and chunked, GET `cmp` identical), `check_put_abort` (start a 20 MB PUT, kill curl after 3 s; within 2 s `OPTIONS /` answers 200; 3 s later PROPFIND of the target answers 404).

- [ ] **Step 2: Run `webdav_check.sh` on current firmware and record which fail.** Expected: at least `put_abort` fails (partial file remains).

- [ ] **Step 3: Rework `doPut`.** Fill the 16 KB buffer across `readBody`/`readBodyChunked` calls and `stream->write` only when full and once at the end; check every write's return. Remove the per-piece `Debug_printf`. On error: `stream->close()`, then remove the target through the same `FlashMFile`/`MFSOwner` object (`mfile->remove()`), return 500. Zero-length bodies must still create the file (open/close with no write).

- [ ] **Step 4: Build, flash, run `webdav_check.sh`.** Expected: all `put_*` PASS. Then `webdav_bench.sh meatloaf.local 1048576`. Expected: PUT-CL to `/sd` at >= 80% of the discard rate in the same run.

- [ ] **Step 5: Commit** with the before/after bench numbers in the message.

### Task 4: End-of-transfer close

**Files:**
- Modify: `lib/www/web_server.cpp` (`httpd_open_fn`, SO_LINGER)
- Modify: `lib/www/webdav/handler.cpp` (`finish()` and the non-reusable path)

**Interfaces:**
- Consumes: Task 3 `doPut`.
- Produces: a non-reusable connection (unterminated Finder chunked body) still delivers its full response before the socket closes.

- [ ] **Step 1: Capture the current behaviour.** Ask the user to run `sudo tcpdump -i en0 -w <scratchpad>/close.pcap host 192.168.1.144`, then run the Finder-style chunked PUT of 1 MB with `X-Expected-Entity-Length`. With `tshark -r close.pcap -Y "http.response || tcp.flags.reset==1"` determine whether the 201 reaches the client before the RST, and whether any RST carries unacked response bytes.

- [ ] **Step 2: Fix according to Step 1.** If the response can be lost: remove `SO_LINGER{1,0}` from `httpd_open_fn`, and in `webdav_handler` for the non-reusable case call `shutdown(httpd_req_to_sockfd(req), SHUT_WR)` after the response is sent and before returning `ESP_FAIL`. If the capture shows the response always arrives, leave the close alone and record that.

- [ ] **Step 3: Check the reason SO_LINGER was added still holds.** Run 300 sequential `PROPFIND Depth:1 /sd/` requests with `curl --no-keepalive` in a loop; then `meatloaf_debug.py send "netstat"`. Expected: every request 207, no `accept` failures in the serial log, socket count back to idle.

- [ ] **Step 4: Add `check_put_chunked_status_fast`** to `webdav_check.sh`: the Finder-style chunked 1 MB PUT's `time_total` is within 1 s of its CL counterpart, status 201. Run the full check script. Expected: all PASS.

- [ ] **Step 5: Commit.**

### Task 5: GET and HEAD for WebDAV clients, ranges, status mapping

**Files:**
- Modify: `lib/www/webdav/webdav_server.cpp` (`doGet`, `doHead`)
- Modify: `lib/www/webdav/response.h` (`setStatus`, new raw-header sender)
- Modify: `lib/www/web_server.cpp` (`get_handler` dispatch)
- Modify: `lib/www/webdav/handler.cpp` (export a `webdav_get(httpd_req_t*)` entry for the dispatcher)
- Modify: `test/hardware/webdav_check.sh`

**Interfaces:**
- Consumes: `parseRange`, `isDavClient` (Task 2).
- Produces:
  - `esp_err_t webdav_get(httpd_req_t *req);` declared in `lib/www/webdav/handler.h` - runs `Server::doGet` with the same Request/Response/finish handling as `webdav_handler`.
  - `bool Response::sendHeadersRaw(int status, uint64_t contentLength, bool hasLength);` - writes status line, the stored headers, the DAV headers and `Content-Length` via `httpd_send()`; body then via `Response::sendRaw(const char*, size_t)` (also `httpd_send`, looping until all bytes are sent).
  - `get_handler` routing: if the decoded path is a file (not a directory) and (`isDavClient(User-Agent, Translate)` or the path is outside `httpdocs`) -> `webdav_get`; otherwise `send_file` as today.

- [ ] **Step 1: Add hardware checks:** `check_get_length` (GET a 1 MB file with UA `WebDAVFS/3.0`: `Content-Length: 1048576`, no `Transfer-Encoding`, bytes identical), `check_get_zero` (0-byte file: 200, `Content-Length: 0`), `check_get_ranges` (on a 1000-byte file: `bytes=0-0` 206 `Content-Range: bytes 0-0/1000` and 1 byte; `bytes=-1` the last byte; `bytes=999-` 1 byte; `bytes=1000-` 416 with `Content-Range: bytes */1000`; multi-range 200 full body), `check_head` (same `Content-Length`/`ETag`/`Last-Modified`/`Accept-Ranges: bytes` as GET, empty body), `check_webroot_raw` (`/www/index.html` with UA `WebDAVFS` returns bytes identical to the file as uploaded; with UA `Mozilla/5.0` still returns the templated page - assert it differs or contains no `{{`-style template markers, whichever the templates use).

- [ ] **Step 2: Run them on current firmware.** Expected: `get_length`, `get_ranges`, `head`, `webroot_raw` FAIL.

- [ ] **Step 3: `Response::setStatus`** maps 200 201 204 206 207 302 304 400 403 404 405 408 409 412 415 416 423 500 501 502 503 507; any other code logs and maps to 500. Add the `HTTPD_*`-style strings for the ones esp_http_server lacks.

- [ ] **Step 4: Rewrite `doGet`/`doHead`.** Resolve with `webdav_mfile`; open the source stream; size from `stream->size()`. Known size: `sendHeadersRaw` with `Content-Length` (whole or range), `ETag`, `Last-Modified`, `Content-Type` from extension (reuse `set_file_content_type`'s table or a small local one), `Accept-Ranges: bytes`; for a range `stream->seek(first)`, 206, `Content-Range: bytes first-last/size`; read 16 KB at a time until `last` is reached or `read` returns 0. Unknown size (0 and stream not at EOF) or non-seekable stream with a range request: ignore the range, chunked 200. Unsatisfiable: 416 with `Content-Range: bytes */size`. One log line at the end with bytes and KB/s. HEAD: same headers, no body.

- [ ] **Step 5: Route GET in `get_handler`** per the Interfaces rule. Proxy-base forwarding stays first, unchanged.

- [ ] **Step 6: Build, flash, run `webdav_check.sh`, then load the web UI in a browser (`http://meatloaf.local/`).** Expected: all checks PASS; the web UI renders as before. Bench: GET at >= the 178 KB/s measured before.

- [ ] **Step 7: Commit.**

### Task 6: PROPFIND

**Files:**
- Modify: `lib/www/webdav/webdav_server.cpp` (`doPropfind`, `sendPropResponse`, `sendMultiStatusResponse`), `lib/www/webdav/webdav_server.h`
- Modify: `test/hardware/webdav_check.sh`

**Interfaces:**
- Consumes: `formatIso8601` (Task 2), `LockTable::find` (Task 7 adds lockdiscovery content; this task emits an empty `<D:lockdiscovery/>`).
- Produces: `Server` gains a `std::string xmlBuf` flushed via `sendChunk` whenever it passes 4096 bytes and at the end.

- [ ] **Step 1: Add hardware checks:** `check_propfind_infinity` (Depth infinity -> 403, body contains `propfind-finite-depth`), `check_propfind_collection_href` (Depth 1 on `/sd/`: the first href is exactly `/sd/`, every `<D:collection/>` entry's href ends in `/`), `check_propfind_props` (Depth 0 on a file contains `displayname`, `supportedlock`, `lockdiscovery`, a `creationdate` matching `^[0-9]{4}-[0-9]{2}-[0-9]{2}T[0-9:]{8}Z$`; Depth 0 on `/sd/` contains `quota-available-bytes` > 0), `check_names` (Review Focus 2: PUT `a b+c%25#é┴.txt` percent-encoded, Depth 1 listing contains an href that `python3 -c urllib.parse.unquote` turns back into that exact name, GET returns the bytes, DELETE 204), `check_propfind_speed` (Depth 1 on `/sd/` with >= 30 entries completes in under 1.0 s; record the time).

- [ ] **Step 2: Run on current firmware.** Expected: infinity, href, props, names FAIL; record the propfind time.

- [ ] **Step 3: Implement.** Batch XML into `xmlBuf`; Depth infinity -> 403 with the RFC 4918 body; href for collections ends in `/` (and the requested resource's href uses the request URI form); add `D:displayname` (leaf name, XML-escaped), `D:supportedlock` (exclusive + shared write entries), `D:lockdiscovery`, `D:creationdate` via `formatIso8601`, quota props for the containing filesystem (`fnSDFAT.total_bytes()/used_bytes()` for paths under `/sd`, `fsFlash` otherwise; omit when total is 0). XML-escape every text value (`&`, `<`, `>`). Drain the request body with the existing `discardRequestBody`. Keep the listing-entry hint.

- [ ] **Step 4: Build, flash, run `webdav_check.sh`.** Expected: all PASS; propfind time no worse than Step 2.

- [ ] **Step 5: Commit.**

### Task 7: Real locking

**Files:**
- Modify: `lib/www/webdav/webdav_server.cpp` (`doLock`, `doUnlock`; guards in `doPut`, `doDelete`, `doMove`, `doProppatch`), `lib/www/webdav/webdav_server.h` (own a `LockTable`, capacity 32, `rng = esp_random`)
- Modify: `test/hardware/webdav_check.sh`

**Interfaces:**
- Consumes: `LockTable`, `parseLockTimeout`, `extractLockToken` (Task 2).
- Produces: 423 from guarded methods when `locks.blocks(path, ifHeader, time(nullptr))`.

- [ ] **Step 1: Add hardware checks:** `check_lock_create` (LOCK on a missing path -> 201, file exists with length 0, `Lock-Token` header present and unique across two LOCKs on different paths), `check_lock_put` (Review Focus 5: PUT without `If` -> 423; PUT with `If: (<token>)` -> 200/201; UNLOCK with the token -> 204; PUT without `If` then succeeds), `check_lock_conflict` (second LOCK on the same path -> 423), `check_lock_refresh` (LOCK with `If: (<token>)` and no body -> 200, same token, timeout header echoed), `check_unlock_unknown` (409), `check_lockdiscovery` (PROPFIND Depth 0 of a locked file shows the token in `lockdiscovery`).

- [ ] **Step 2: Implement `doLock`/`doUnlock`.** Parse `lockscope`/`owner` from the request body loosely (substring search is enough; exclusive vs shared, owner href text). Refresh when the body is empty and `If` carries a token. LOCK on a missing file creates it (open `out`, close) and answers 201, else 200. Response body as today but with the real token, depth and `Second-<n>` timeout. Full table -> 503. Add the 423 guard to PUT, DELETE, MOVE (source and destination), PROPPATCH. Fill `lockdiscovery` in PROPFIND from `locks.find()`.

- [ ] **Step 3: Build, flash, run `webdav_check.sh`.** Expected: all PASS.

- [ ] **Step 4: Commit.**

### Task 8: MOVE, DELETE, PROPPATCH; head-of-line measurement

**Files:**
- Modify: `lib/www/webdav/webdav_server.cpp` (`doMove`, `doDelete`, `doProppatch`)
- Modify: `test/hardware/webdav_check.sh`

**Interfaces:**
- Consumes: the copy loop in `mfile_copy_recursive` (reuse it for the cross-filesystem case).
- Produces: `static bool sameLocalFs(const std::string &a, const std::string &b);` - true when neither contains `://` and both are under `/sd` or neither is.

- [ ] **Step 1: Add hardware checks:** `check_move_same_fs` (MOVE a 20 MB file from `/sd/zz_a/` to `/sd/zz_b/` completes in under 1 s, 201, source gone), `check_move_dir` (MOVE a folder of 20 files within `/sd`, all present after), `check_move_cross_fs` (MOVE a 10 KB file from `/` to `/sd/`, 201, content identical, source gone), `check_delete_status` (DELETE existing -> 204, missing -> 404), `check_proppatch_props` (PROPPATCH setting `Z:Win32LastModifiedTime` -> 207 whose body names that property with 200).

- [ ] **Step 2: Implement.** MOVE per Global Constraints; cross-filesystem copy then `mfile_rm_rf(source)` only after a fully successful copy. DELETE returns 204. PROPPATCH: parse property element names from the body (loose tag scan of `<…:Name` inside `<D:prop>`), echo each in the 207 with `HTTP/1.1 200 OK`.

- [ ] **Step 3: Build, flash, run `webdav_check.sh`.** Expected: all PASS.

- [ ] **Step 4: Head-of-line measurement (decides Approach B).** While `curl` downloads a 20 MB file, run `PROPFIND Depth:1 /sd/` every second for the duration and record each time. If the PROPFINDs wait for the download (> 5 s), stop and tell the user with the numbers - Approach B needs their go-ahead. Otherwise record the numbers.

- [ ] **Step 5: Commit.**

### Task 9: Real clients, other boards, documentation

**Files:**
- Modify: `lib/www/webdav/webdav_server.cpp` (only if the `._*` decision changes behaviour)
- Modify: `AGENTS.md` (one dated entry under Recent Changes; durable rules under Important Notes)
- Create: `test/hardware/README-webdav.md` (how to run the two scripts and litmus)

**Interfaces:**
- Consumes: everything above.

- [ ] **Step 1: litmus.** Build neon-litmus from source on the Mac in the scratchpad (`litmus-0.14` tarball, `./configure && make`), run `./litmus http://meatloaf.local/sd/zz_litmus/` (create the folder first). Expected: `basic`, `copymove`, `locks` suites with no failures; `props` failures only for dead-property storage. Fix anything else in the owning task's code and rerun.

- [ ] **Step 2: Finder via `mount_webdav`.** `mkdir $TMPDIR/ml && mount_webdav -i http://meatloaf.local/ $TMPDIR/ml` (or Finder > Go > Connect to Server). Copy a 20 MB file and a folder of ~200 small files in and out (`cp -R`, timed), rename, delete, new folder, overwrite. Then the same by drag-and-drop in Finder. Expected: no errors, no end stall; record times.

- [ ] **Step 3: Decide `._*` handling.** Copy files with resource forks/xattrs (`xattr -w com.test.x 1 f`) in Finder with the current drop-and-201 behaviour; if Finder shows -36/-43 or leaves stray files, switch to storing `._*`/`.DS_Store` as ordinary files (remove the junk filters from PUT/PROPFIND/GET/DELETE but keep `desktop.ini`/`Thumbs.db` filtered) and retest. Record which and why in AGENTS.md.

- [ ] **Step 4: Windows Explorer - hand to the user.** Ask them to map `http://meatloaf.local/` (Map network drive or `\\meatloaf.local\DavWWWRoot`), copy a 20 MB file and a folder both ways, rename, delete, and report errors and times.

- [ ] **Step 5: Regression.** Web UI pages and websocket console work; `meatloaf_debug.py send "meminfo"` before and after a 20 MB transfer differ by under 1 KB internal free; build `lolin-d32-pro` and `esp32-s3-devkitc-1` and check `.flash.text` and `.iram0.text` with `xtensa-esp32-elf-size -A` against the `iram0_2_seg` / `iram0_0_seg` limits in AGENTS.md.

- [ ] **Step 6: AGENTS.md entry** with the measured before/after tables (brainstorming's, plus each task's), the strongest-AP rule, the TCP-window decision, the GET routing rule, the close behaviour and the `._*` decision. Write `test/hardware/README-webdav.md`.

- [ ] **Step 7: Final full run of `webdav_check.sh` and `webdav_bench.sh`, then commit.**
