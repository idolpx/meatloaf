# IEC Fast Serial Host Test Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** `iec fast` talks Fast Serial and burst to a real 1571 or 1581 and checks every byte against the standard protocol, so the open questions about the handshake can be answered on the drives.

**Architecture:** The bit and handshake code is a set of always-inlined templates over a pin interface, so the same code runs on a board and against a simulated drive in a native test. On a board it is compiled into a fourth image of the shared IRAM region. `IECHost` gets the transactions, and one console command compares the results.

**Tech Stack:** C++ on ESP-IDF through PlatformIO, Unity native tests, Python unittest for the build tools.

**Spec:** `docs/superpowers/specs/2026-12-30-iec-protocol-swapping-design.md`, section "Fast Serial: host test". Protocol sources: `docs/loaders/cbm-fast-serial.md`.

## Global Constraints

- Built on PR 240. Not in this plan: the drive side of Fast Serial, burst in `iec dump`/`write`/`copy`, moving loaders into the region.
- Existing timed code does not change. An image is at most 4096 bytes and no larger than needed to keep the region's size.
- No `#if` on a board or platform in shared code. A board without SRQ gets a message, not a build error.
- `iec fast <id> write` runs only after the countdown that `iec write` uses.
- A write command whose standard bytes were late or not acknowledged is ended without data.
- Host mode sends no SRQ progress during these commands.
- GPL v3 header on new source files, except tests.

## Decision that differs from the spec

The spec's table puts the host side of Fast Serial in the `host` image. That image has about 250 bytes left in its slot, so this code gets its own image, `fast`. It uses no IRAM as long as it is smaller than `host`.

## Review Focus

1. The drive stops part way through a sector: the command ends in bounded time, names the byte, and releases the lines.
2. A 1541 (no SRQ), or a drive that never answers fast: the command says so and stops after the standard read.
3. A stall while the drive makes the clock: the byte is reported as late, never as a good byte with wrong bits.
4. A file of 0, 1, 254 or 255 bytes: the last burst block has the right length.
5. The write test fails half way: the original block goes back with `U2`, and the command says when it could not.

## Tasks

### Task 1: Burst commands and answers

**Files:** Create `lib/bus/iec/iec_burst.h`, `lib/bus/iec/iec_burst.cpp`; Test `test/native/test_iec_burst/test_iec_burst.cpp`

**Produces:**
```cpp
size_t iecBurstRead (uint8_t *cmd, bool logical, uint8_t t, uint8_t s, uint8_t count);  // 6: U0 $00/$80 t s n
size_t iecBurstWrite(uint8_t *cmd, bool logical, uint8_t t, uint8_t s, uint8_t count);  // 6: U0 $02/$82 t s n
size_t iecBurstInterleave(uint8_t *cmd, uint8_t sectors);                               // 4: U0 $08 n
size_t iecBurstLoad(uint8_t *cmd, size_t size, const char *name);                       // U0 $9F name; 0 = too long
bool iecBurstFailed(uint8_t status);            // low four bits >= 2
const char *iecBurstErrorText(uint8_t status);
uint8_t iecBurstNextSector(uint8_t s, uint8_t interleave, uint8_t sectors);
```

- [x] Write tests with the exact bytes above, statuses 0, 1, 2, 5, 8, 15, and interleave 5 visiting each sector of 21, 19, 18 and 17 once. Run `pio test -e native -f native/test_iec_burst`: fails to build.
- [x] Implement; same command passes; commit.

### Task 2: Fast bytes and the burst handshake

**Files:** Create `lib/bus/iec/protocol/fastserial.h` (replace the placeholder); Test `test/native/test_iec_fastserial/test_iec_fastserial.cpp`

**Produces:** templates in `namespace fastserial` over `Pins` (`clk() data() srq() setClk(b) setData(b) setSrq(b) now() us(n) breathe()`):
```cpp
enum class Result : uint8_t { Ok, NoStart, LostClock, Late };
template<class P> void   sendByte(P&, uint8_t);                          // also the host request
template<class P> Result receiveBits(P&, uint8_t &b, uint32_t waitUs);   // eight SRQ clocks
template<class P> Result burstByte(P&, bool &clk, uint8_t &b, uint32_t waitUs);
template<class P> Result burstSend(P&, bool &seen, uint8_t b, uint32_t waitUs);
template<class P> Result burstStatus(P&, uint8_t &status, uint32_t waitUs);
template<class P> Result serialByte(P&, uint8_t &b, bool &eoi, bool &fast);
template<class P> uint8_t countAnswer(P&, uint32_t waitUs);
```

- [x] Write a simulated drive on a second thread in lockstep virtual time. Tests: MSB first; a 1571's 7 us bits and a 1581's shorter ones; 258 burst bytes; drive stops after byte 100 gives `LostClock` or `NoStart` in bounded time; a stall gives `Late`; send plus status; serial byte fast, standard and with EOI; answer of 8 pulses and of none.
- [x] Implement until they pass; commit.

### Task 3: The fourth image

**Files:** Modify `iec_image.h`, `iec_region.cpp`, `iec_region_store.cpp`, `iec_region_s3.cpp`, `iec_overlay.ld`, `iec_overlay.py`, `IECHost.cpp` (`regionTest`), `IECCommands.cpp` (`iec state`), `test/tools/test_iec_image_calls.py`, `test_iec_region_s3.py`, `test_iec_image_store.py`; Create `lib/bus/iec/protocol/fastserial.cpp`

**Produces:** `IECImage::Fast` and `IECBusHandler` members `sendFastByteHost`, `countFastAnswerHost`, `receiveFastIECByteHost`, `receiveBurstHost`, `sendBurstHost`, and SRQ output registers.

- [x] Extend the tool tests to four images and see them fail; implement; `python3 -m unittest discover -s test/tools` passes; commit.

### Task 4: Host transactions

**Files:** Create `lib/bus/iec/IECHostFast.cpp`; Modify `lib/bus/iec/IECHost.h`, `IECHost.cpp`

**Produces:** on `IECHost`: `fastProbe`, `readFileFast`, `burstLoad`, `burstRead`, `burstWrite`, `burstWriteAbandon`, each with an `IECFastReport` (bytes, result, status, levels, time).

- [x] Implement; both boards build; commit.

### Task 5: `iec fast` and the documents

**Files:** Create `lib/console/Commands/IECFastCommands.h`, `.cpp`; Modify `IECDiskCommands.h/.cpp` (share helpers), `IECCommands.cpp`; Docs `docs/iec-host.md`, `docs/loaders/cbm-fast-serial.md`

- [x] `iec fast <id> <file>`, `iec fast <id>`, `iec fast <id> write` as in the spec. Write test order: save the block with `U1`, end a write command without data and compare, burst-write a pattern and compare, put the original back.
- [x] Build `lolin-d32-pro` and `esp32-s3-devkitc-1`, record IRAM against the start of the branch, run `iec region` and `iec fast 8` in the emulator (no drive: a clean error).
- [x] Run the affected native suites and the tool tests; commit; open the pull request.

### Task 6: On the real drives (waits for the 1571 and 1581)

- [ ] `iec fast 8`, `iec fast 8 <file>` for files of 0, 1, 253, 254 and larger, and `iec fast 8 write` on a scratch disk, with a logic analyzer capture of each. Record: start level of CLK, first wait, the change of direction on a write, the one-block length, the 1581's logical bit, and whether ending a write without data writes nothing.
