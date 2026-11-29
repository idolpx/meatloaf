# WebDAV transfers: fast, reliable, Finder and Explorer clean

Date: 2026-11-28. Branch: `fix/webdav-transfers` (from `feature/cmdhd-geos` HEAD `5f19a9ae`).
Board used for every measurement: `fujiloaf-rev0` (ESP32-WROVER, 8 MB PSRAM, PCB antenna),
WiFi mesh with a node in the same room, client a Mac on the same SSID (5 GHz, -50 dBm).

## Intent

Copying files to and from Meatloaf over WebDAV is slow and fails often: a transfer hangs until
the client times out, and when it does complete it still stalls at the end. The goal is that
copying to and from `/sd` in macOS Finder and Windows Explorer works every time, runs at a
speed the link allows, and leaves the device responsive while it happens. WebDAV features the
two clients depend on that are missing or faked get completed along the way.

## What was measured before any design

Every number here was taken on hardware during brainstorming (curl from the Mac, serial log
from the device, one `tcpdump` capture). They decide what this design does.

| 1 MB unless noted | original firmware | + TCP window 23 KB | + join strongest AP |
|---|---|---|---|
| upload, body discarded (network only) | - | 2-12 KB/s, never finished | 53-133 KB/s |
| upload to `/sd`, Content-Length | 60 s timeout, file truncated | (256 KB) 4.6-60 s | 13-16 s, 67-78 KB/s |
| upload to `/sd`, chunked + `X-Expected-Entity-Length` (Finder style) | no response | (256 KB) ~50 s | 15-16 s |
| download from `/sd` | 14-49 KB/s | (256 KB) 71-74 KB/s | 178-197 KB/s |

Root causes, in order of size:

1. **The board was associated with a distant mesh node.** `WiFiManager::connect()` used ESP-IDF's
   default fast scan, which joins the FIRST AP it hears for the SSID. It sat on
   `14:91:82:9C:A8:27`; with an all-channel scan sorted by signal it joins `58:EF:68:43:90:8D`
   at -34 dBm. The capture taken before that change showed 197 retransmissions for 784 data
   segments, ACK delays of 300-600 ms against a 27 ms idle ping, and the device's advertised
   window open the whole time (zero zero-window events) - frames were lost on the air, not in
   Meatloaf.
2. **The TCP receive window (65534) exceeded the WiFi RX capacity** (10 static / 32 dynamic RX
   buffers, AMPDU RX window 16). Lowering it to 23040 made transfers complete at all on the bad
   link. Whether it still matters on a good link is not yet known (see Phase 1).
3. **Uploads to `/sd` run at about half the network rate** (70 vs 133 KB/s). Each `httpd_req_recv`
   returns roughly one segment and is written to the SD card immediately, with a `Debug_printf`
   per piece.

Still unexplained: idle ping remains uneven after the AP fix (min 9 ms, avg 385 ms, max 1.3 s).
Finder and Explorer themselves have NOT been exercised yet - every measurement above is curl.

## Goals

- Copy to and from `/sd` (and flash `/`) in Finder and Explorer completes every time, for single
  files from 0 bytes to at least 50 MB and for folders of a few hundred small files.
- Throughput close to what the link allows: uploads to `/sd` within ~80% of the discard rate,
  downloads at the network rate.
- No stall at the end of a transfer; the client sees its final status immediately.
- The device stays usable during a transfer: other WebDAV requests (Finder's parallel PROPFINDs)
  are not stuck behind it for its whole duration, and the console and IEC bus are unaffected.
- WebDAV behaviour both clients rely on is real, not faked: locking, free space, correct dates,
  MOVE that works wherever COPY does, byte-exact GET with length and ranges.

## Non-goals

- `.config` network mounts (the user has not used them). They must not regress, and MOVE/GET
  should go through `MFile` so they would work, but they are not a test target.
- Authentication. The server is open today and stays open.
- HTTPS.
- WebDAV-on-port-other-than-80, or splitting the web UI from WebDAV.
- Making boards without PSRAM fast. They must still build and not regress.

## Anti-goals

- Anything that makes the C64 side worse: IEC timing, internal-DRAM budget (no new permanent
  task stacks unless Phase 4's measurement justifies one), or the web UI's own pages.
- Silent data loss: a client must never be told 201/200 for a file that was not written whole.
- Changing what the web UI serves from its own web root (templates and `.gz` there are features).

## Constraints

- esp_http_server, single `httpd` task (priority 12, core 0, 8 KB stack), `max_open_sockets` 10,
  `lru_purge_enable`. *(Correction, found while building: this IDF (5.5.3) DOES have
  `httpd_req_async_handler_begin`/`_complete`; the first search only looked at the `.c` sources.
  Approach B uses it.)*
- Task stacks are internal DRAM only (AGENTS.md); ~35 KB internal free at idle on this board.
- `httpd_resp_send_chunk()` always uses chunked encoding; sending a real `Content-Length` with a
  streamed body means writing the status line and headers ourselves with `httpd_send()`.
- Chunked request bodies are only readable through the existing recv-override tee
  (`body_capture.*`); keep it.
- macOS webdavfs holds back the final `0\r\n\r\n` of a chunked PUT until it has a response
  (`request.cpp` documents this); the server must answer after `X-Expected-Entity-Length` bytes.
- `platformio.ini` is gitignored; build-flag changes go in `platformio.ini.sample`.
- No native test harness exists for `lib/www`; verification is on hardware.

## Approaches considered

- **A. Fix inside the current server** (chosen). Measure, then fix transport, write path, GET,
  and the WebDAV surface in place. Lowest risk; the measurements show the server is mostly
  waiting on the network, not CPU-bound.
- **B. A plus a worker task for long GET/PUT bodies**, so one transfer does not block the httpd
  task. Costs 8-16 KB of internal DRAM per worker. Adopted only if Phase 4's measurement shows
  head-of-line blocking still hurts Finder/Explorer after A.
- **C. Replace esp_http_server with a purpose-built WebDAV server.** Full control, but a rewrite
  that drags the lazy-start listener, websockets and proxy along. Rejected unless A hits a wall.

The user chose A, with B only if the numbers call for it.

## Design

### Phase 1 - Transport (mostly done, needs finishing)

1. **Join the strongest AP** - already implemented in `lib/hardware/fnWiFi.cpp`: both
   `connect()` and `test_connect()` set `scan_method = WIFI_ALL_CHANNEL_SCAN`,
   `sort_method = WIFI_CONNECT_AP_BY_SIGNAL`; `WIFI_EVENT_STA_CONNECTED` logs bssid, channel and
   rssi. This applies to every board (shared code). Cost: a slower initial scan (all channels).
2. **Show the link in `ifconfig`**: add RSSI, channel and BSSID-of-AP lines from
   `esp_wifi_sta_get_ap_info()` to the console `ifconfig` output, so a bad association is visible
   without a capture.
3. **TCP window**: re-measure on the good link with 65534 vs 23040 (same bench, 3 runs each,
   upload and download). If 23040 is not worse, keep it on `fujiloaf-rev0` and apply the same
   value to every PSRAM board whose RX buffer settings match (the 21 sdkconfigs still at 65534;
   non-PSRAM boards keep their own smaller values). If 65534 is measurably better, revert the
   fujiloaf change. Either way record the numbers in AGENTS.md.
4. **Idle ping jitter**: one look - does it correlate with a task (display, SNTP, mDNS) or with
   the AP? Record what is found; fix only if it is in our code and cheap.

### Phase 2 - Upload write path

1. In `doPut`, accumulate received bytes into the 16 KB buffer and write to the stream only when
   it is full (and once at the end). Both the Content-Length and chunked branches.
2. Remove the per-piece `Debug_printf("received: ...")` and the per-chunk `sent:` print in GET;
   replace with one line at the end (bytes, ms, KB/s).
3. Measure whether `stream->close()` on SD (FAT flush) is a visible tail; if it is, note it.
4. Truncated or failed bodies keep returning an error (never 201/200), and the partial file is
   removed so a retry starts clean. Writes stay IN PLACE (user's decision): a failed overwrite
   loses the previous file, which is accepted - no temp-file-and-rename.

### Phase 3 - Ending a transfer cleanly

1. Verify with a capture whether the final response is lost when the handler returns
   `ESP_FAIL` (the not-reusable chunked case) given `SO_LINGER{1,0}` turns close into RST.
2. If it is: drop the abortive linger, or for the not-reusable case flush the response and
   `shutdown(SHUT_WR)` before returning so the status reaches the client before the socket goes.
   The SO_LINGER comment's premise (TIME_WAIT exhausts `LWIP_MAX_SOCKETS`) must be re-checked -
   in lwIP a TIME_WAIT pcb holds a pcb, not a socket descriptor - and the change verified against
   rapid Explorer navigation (the case the comment was written for).
3. Expected outcome: Finder's chunked PUT completes with the status visible immediately, and the
   following request on a new connection works.

### Phase 4 - GET, HEAD, ranges

1. **Register GET for WebDAV paths.** Files OUTSIDE the web root (`httpdocs`: `/www/` or
   `/sd/www/`) are served raw by `WebDav::Server::doGet`: no template parsing, no `.gz`
   substitution, streamed in 16 KB pieces, with a real `Content-Length` (status line and headers
   written via `httpd_send()`), `ETag`, `Last-Modified`, `Content-Type` by extension and
   `Accept-Ranges: bytes`. Inside the web root the choice is by CLIENT (user's decision): a
   request that identifies as a WebDAV client - User-Agent containing `WebDAVFS` (macOS),
   `Microsoft-WebDAV-MiniRedir` (Windows) or `litmus`, or carrying a `Translate: f` header -
   also gets raw bytes from `doGet`; browsers keep getting `get_handler`/`send_file`'s templated
   and `.gz` output, unchanged. Directory GETs always go to `send_file` (the web UI's index).
   (Builder's call how to route: one GET handler that dispatches on path and client is simplest.)
2. Never bound the read loop by `stream->size()` alone: read until the stream returns 0, so a
   stream that does not know its size is not served empty. When the size is unknown, fall back
   to chunked.
3. **Range**: single `bytes=a-b`, `a-` and `-n` ranges for seekable streams -> 206 with
   `Content-Range`; unsatisfiable -> 416; multi-range -> serve the whole file (200).
4. **HEAD**: same headers as GET (length, type, ETag, Last-Modified, Accept-Ranges), no body.
   For a directory, 200 with no length.
5. **Status mapping**: `Response::setStatus()` must map every code it can be given (add 206,
   302, 304, 416, 423, 502, 503, 507 is present; anything else maps to 500 with a log line) -
   never pass NULL to `httpd_resp_set_status`.
6. **Head-of-line measurement** (decides Approach B): while a 20 MB download runs from Finder,
   time a PROPFIND of `/sd` from curl. If it waits for the transfer, and Finder/Explorer
   noticeably freeze, raise it with the user before building a worker task.

### Phase 5 - WebDAV surface

1. **PROPFIND**
   - Accumulate the multistatus XML into ~4 KB and send that as one chunk, instead of one chunk
     per entry.
   - `Depth: infinity` -> 403 with `<D:propfind-finite-depth/>` (RFC 4918 9.1).
   - Collection hrefs end in `/`; the href of the requested resource matches the request URI
     form exactly (Explorer is strict about this).
   - Add `D:displayname`, `D:supportedlock`, `D:lockdiscovery` (current lock if any),
     `D:quota-available-bytes` / `D:quota-used-bytes` for the filesystem the path is on
     (flash via LittleFS info, `/sd` via FATFS free clusters; omit when unknown).
   - `D:creationdate` in ISO 8601 (`2026-11-28T13:33:57Z`); `getlastmodified` stays RFC 1123.
   - Keep using the directory-listing entry as the hint (no per-entry re-resolve).
   - Drain the request body (PROPFIND bodies are ignored, all props are always returned).
2. **LOCK / UNLOCK**: a small in-memory lock table (path -> token, owner, depth, timeout;
   bounded, e.g. 32 entries, expired entries reclaimed). LOCK on a missing file creates an empty
   file and answers 201; refresh (`If:` header, no body) extends the timeout; a conflicting
   exclusive lock answers 423. Unique tokens (`opaquelocktoken:` + random UUID). UNLOCK removes
   by token, 204; unknown token 409. PUT/DELETE/MOVE on a locked path without the token -> 423.
   Locks are not persisted across reboot.
3. **MOVE**: when both ends are local paths on the same filesystem (both on `/sd`, or both on
   flash), keep POSIX `rename()` - it is instant for files and whole folders, across directories.
   Only across filesystems (flash <-> `/sd`) or for network / `.config` paths fall back to `MFile`
   copy-then-delete, unlinking the source only after the copy fully succeeds, as the console `mv`
   does. Overwrite semantics unchanged. *(Builder-check clarification: copy-then-delete within one
   filesystem would turn a Finder drag into a minutes-long rewrite.)*
4. **Finder `._*` / `.DS_Store`**: today they are acknowledged (201) and dropped, then 404 on
   PROPFIND. Decision for the builder after testing in Finder: either keep dropping them but make
   PROPFIND/GET consistent with what PUT claimed, or store them like any file. Pick whichever
   Finder copies cleanly with (no -36/-43), and record which and why.
5. **PROPPATCH**: keep answering success, but answer per property in the 207 body (Explorer sends
   `Win32*` properties and checks the response lists them).
6. **OPTIONS**: unchanged headers; confirm `DAV: 1, 2` only once LOCK is real.
7. **DELETE**: 204 on success (currently 200), 404 when missing.

## Verification

Each phase ends with a measured result on `fujiloaf-rev0`; numbers go in the AGENTS.md entry.

- **Bench script** (curl): 0 B, 1 KB, 1 MB, 20 MB uploads (Content-Length and Finder-style
  chunked) and downloads to `/sd`; content compared byte for byte; 3 runs each.
- **Finder** via `mount_webdav` and real Finder drag-and-drop: single 20 MB file both ways, a
  folder of ~200 small files both ways, rename, delete, new folder, overwrite, `._` handling.
  No errors, no end-of-transfer stall, total time recorded.
- **litmus** (WebDAV compliance suite; build it from source on the Mac): basic, copymove, props,
  locks suites. Target: no failures in basic/copymove/locks; props failures only for
  dead-property storage, which stays out of scope.
- **Windows Explorer** (the user runs this): map `\\meatloaf.local\DavWWWRoot` or
  `http://<ip>/`, copy a 20 MB file and a folder both ways, rename, delete. Note: Explorer's
  default 50 MB file limit (`FileSizeLimitInBytes`) is a client setting, not a server bug.
- **Regression**: the web UI pages load, websocket console works, a C64 `LOAD"$",8` during an
  idle web server is unaffected, internal free heap after a 20 MB transfer is back within 1 KB
  of where it started.
- Build `lolin-d32-pro` and `esp32-s3-devkitc-1` as well as `fujiloaf-rev0` (flash-text window on
  the ESP32 boards is tight - check `iram0_2_seg` headroom).

## Left to the builder

- How GET is routed between `doGet` and `send_file` (as long as web-root behaviour is unchanged).
- The PROPFIND buffer size and the lock-table size, within the bounds above.
- How Phase 3 closes the socket, once the capture says what is actually happening.
- The `._*` decision in Phase 5.4, recorded with its reason.
- Order of work inside a phase. Phases go in order; Phase 1's window decision can be made in
  parallel with Phase 2.
