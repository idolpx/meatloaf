# IEC Host Disk Images Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Make Meatloaf's IEC host dump, write and copy whole disk images on physical Commodore drives (1541/1571 verified, 1581/CMD built). JiffyDOS host send/receive must be reliable. A logic-analyzer skill makes bus captures a repeatable step of the work.

**Architecture:** There are three layers:
- **Pure data** (`iec_disk_image.*`): formats, geometry, drive classification, format choice, error-byte mapping. Natively tested.
- **Block mover** (`IECBlockMover.*`): an interface plus the standard `U1`/`B-P`/`U2` implementation on `IECHost`.
- **Commands** (`IECDiskCommands.cpp`): dump, write, copy. They talk only to the mover and the pure layer.

The analyzer skill lives in `.claude/skills/iec-logic-analyzer/`. It holds a C libusb capturer and a stdlib-only Python IEC decoder with its own unit tests.

**Tech Stack:** ESP-IDF C++ (PlatformIO), Unity native tests (`pio test -e native`), C + libusb-1.0 (capture), Python 3 stdlib (decoder, `unittest`), VICE `c1541` (image validation), U64 REST + serial console (via `commodore64-debugging`).

**Spec:** `docs/superpowers/specs/2026-12-14-iec-host-disk-images-design.md` (read it with this plan; `docs/iec-host.md` is the protocol reference).

## Global Constraints

- Follow every rule in `docs/iec-host.md` §5:
  - open channel 15 once, then `sendCommandReopen` (PRINT#15);
  - never CLOSE 15 inside a block loop;
  - reset 15 before opening the block channel;
  - no leading CR on a command.
- Every failure path reaches `exitHostMode()` (the existing `IECHost` methods already do this; new code must not bypass them).
- Block verification is the status plus exactly 256 bytes ending in EOI. A host-side failure that retries cannot fix is fatal and never recorded as a zero-filled block.
- Only DOS read errors 20–29 are zero-filled and recorded. Error byte = `dosCode - 18` (20→`0x02` … 29→`0x0B`), `0x01` = no error.
- The image sizes are fixed:

  | Format | Plain image | With error bytes |
  |---|---|---|
  | D64 | 174848 | 175531 |
  | D71 | 349696 | 351062 |
  | D81 | 819200 | 822400 |

  The error-info variant is written only when at least one block had an error.
- `write`/`copy` require explicit device id(s), print the drive type and the target disk's header name/ID, then wait out a 5 s countdown where ESC cancels.
- When retries and recovery fail, the command aborts: it prints the `iec state` style line diagnosis, says the drive likely needs a power cycle, and removes the partial file.
- **Reliable JiffyDOS host send/receive is a requirement.** Shipping with Jiffy disabled is not acceptable.
- Disk access for write/copy tests uses a **scratch disk the user inserts and confirms**. The 1541's current disk holds user files.
- Raw captures never go into git (`.captures/` is gitignored). Findings go to `docs/iec-host.md`.
- Builds: `PATH=~/.platformio/penv/bin:$PATH pio run -e lolin-d32-pro` (the flashed board). Run `pgrep -f "[p]io run"` first and never run two builds at once. The user may be building.
- Keep flash text small: `lolin-d32-pro`/`fujiloaf-rev0` have little `iram0_2_seg` headroom. No large tables.
- Before declaring a physical-drive failure, check that no virtual drive shares the ID (`devices.json`, boot log; doc §9).

## Review Focus

1. **The drive wedges mid-dump** (DATA held low). Expect an abort with a diagnosis and no partial file, not 600 timed-out "blocks". Pinned in Task 6 (`iecDumpShouldAbort` test) and the Task 6 hardware step.
2. **The image extension does not match the drive** (`.d81` to a 1541, `.d71` to a 1541). Expect a refusal before any write. Pinned in Task 2 (`test_write_refuses_*`).
3. **A drive-side read error on one block** (e.g. 23). The dump must finish, write the error-info variant and print the block in its summary. Pinned in Task 2 (`test_error_byte_*`) and Task 6 (`test_dump_error_summary`).
4. **ESC during a write countdown or mid-transfer.** No further blocks may be written, and the bus must be released. Pinned in the Task 7 hardware steps.
5. **Unknown drive** (non-CBM ROM, sd2iec). Expect a dump only when the extension names a format, with a printed warning, and refusal otherwise. Pinned in Task 2 (`test_choose_unknown_*`).

---

## File Structure

| File | Responsibility |
|---|---|
| `.claude/skills/iec-logic-analyzer/SKILL.md` | When/how to capture, channel map, firmware, pitfalls |
| `.claude/skills/iec-logic-analyzer/scripts/iec_cap.c`, `build.sh` | libusb fx2lafw capturer (raw, 1 byte/sample) |
| `.claude/skills/iec-logic-analyzer/scripts/iec_decode.py` | raw capture → annotated IEC transactions, VCD export |
| `.claude/skills/iec-logic-analyzer/scripts/test_iec_decode.py` | decoder unit tests on synthetic waveforms |
| `lib/bus/iec/iec_disk_image.h/.cpp` | formats, geometry, classification, format choice, error bytes (no device includes) |
| `test/native/test_iec_disk_image/` | native tests for the above |
| `lib/bus/iec/IECHost.h/.cpp` | add `memoryRead()`; Jiffy byte fixes |
| `lib/bus/iec/IECBlockMover.h/.cpp` | mover interface + `IECStandardMover` |
| `lib/console/Commands/IECDiskCommands.cpp/.h` | `iec dump`, `iec write`, `iec copy` (moved out of `IECCommands.cpp`) |
| `lib/console/Commands/IECCommands.cpp` | dispatch to the new file; `iec scan` prints drive type |
| `docs/iec-host.md` | findings, capture excerpts, updated command reference |

---

### Task 1: Logic-analyzer skill

**Files:**
- Create: `.claude/skills/iec-logic-analyzer/SKILL.md`, `scripts/iec_cap.c`, `scripts/build.sh`, `scripts/iec_decode.py`, `scripts/test_iec_decode.py`
- Modify: `.gitignore` (add `.captures/`)

**Interfaces:**
- Produces:
  - `iec_cap <seconds> <outfile> [rate_hz]` (default 2000000), which writes raw samples. Bit 0 ATN, 1 CLK, 2 DATA, 3 SRQ, 4 RESET; 1 = line high.
  - `iec_decode.py <raw> [--rate HZ] [--vcd out.vcd] [--from S --to S]`, which prints one line per IEC byte, for example: `t=1.234567 ATN  0x28 LISTEN 8 [jiffy-ans 96us]`, `t=… DATA 0x41 'A' EOI`. It also reports `STUCK DATA low 523ms at t=…` for any line held low over 100 ms with no ATN activity.
  - The Python module exposes `decode(samples: bytes, rate: int) -> list[Event]` (`Event(t_us: float, kind: str, value: int|None, note: str)`).

- [ ] **Step 1: Write decoder tests** in `test_iec_decode.py` (`unittest`). Use a helper `synth(bytes_under_atn, data_bytes, eoi_last=True, jiffy_answer=False, rate=1_000_000)` that builds a standard-IEC waveform: bits LSB first, CLK low→high = bit valid, listener DATA ack. Tests:
  - `test_listen_open15_unlisten`: ATN bytes `0x28 0xFF 0x3F` decode to kinds `ATN` with notes `LISTEN 8`, `OPEN 15`, `UNLISTEN`.
  - `test_data_bytes_with_eoi`: data `b"UI"` decodes as `0x55`, `0x49` with EOI on the last byte only.
  - `test_jiffy_answer_detected`: a 96 µs DATA-low pulse during the gap before bit 7 sets note `jiffy-ans`.
  - `test_stuck_line_reported`: DATA low for 200 ms with ATN high gives an event of kind `STUCK`.
- [ ] **Step 2: Run** `python3 -m unittest .claude/skills/iec-logic-analyzer/scripts/test_iec_decode.py`. Expected: FAIL (module missing).
- [ ] **Step 3: Implement `iec_decode.py`.** Use only the stdlib. Build an edge list with one pass over the bytes, then run a per-line state machine. A Jiffy *data phase* is reported as `JIFFY ?? (n bytes, timing only)` unless the decoder can sample the 2-bit pairs at the documented points (doc §7). That is enough to see where a transfer stops.
- [ ] **Step 4: Run the tests.** Expected: PASS.
- [ ] **Step 5: Port `/tmp/ml_cap.c` into `scripts/iec_cap.c`.** It must also handle the analyzer after a replug: when the device enumerates without fx2lafw firmware (product string is not `fx2lafw`), print the exact firmware-load command and exit 2. Find the firmware file name and the loader (`fxload`, or a libusb RAM write to `0xE600`) by research; record them in SKILL.md. `build.sh` compiles with `clang -O2 … -lusb-1.0` and installs into `.captures/bin/`.
- [ ] **Step 6: Write `SKILL.md`.** Cover:
  - triggers: IEC bus hang, stuck line, Jiffy timing, "capture the bus";
  - the channel map and wiring;
  - the capture recipe: start `iec_cap` in the background with `run_in_background`, then send the console command through `commodore64-debugging`'s serial helper, then decode;
  - sample rate: 1 MHz is enough for standard IEC; use 2 MHz for Jiffy;
  - the gotchas: one capture per question, captures go to `.captures/`, and the analyzer can hold USB bandwidth, so stop it before flashing.
- [ ] **Step 7: Live check.** Build `iec_cap`. Capture 5 s while running `iec scan 8 8` on the board. Decode it; expected: an `ATN 0x28 LISTEN 8` line and the drive's `73,…` status bytes.
- [ ] **Step 8: Commit** with `git commit -m "skill: iec-logic-analyzer capture and decoder"`.

---

### Task 2: Pure image model and native tests

**Files:**
- Create: `lib/bus/iec/iec_disk_image.h`, `lib/bus/iec/iec_disk_image.cpp`, `test/native/test_iec_disk_image/test_iec_disk_image.cpp`

**Interfaces:**
- Produces:
```cpp
enum IECImageFormat : uint8_t { IEC_IMG_D64, IEC_IMG_D71, IEC_IMG_D81, IEC_IMG_DNP, IEC_IMG_DHD, IEC_IMG_UNKNOWN };
enum IECDriveType   : uint8_t { IEC_DRV_UNKNOWN, IEC_DRV_1541, IEC_DRV_1571, IEC_DRV_1581,
                                IEC_DRV_CMD_HD, IEC_DRV_CMD_FD, IEC_DRV_CMD_RAMLINK, IEC_DRV_CMD_RD };
struct IECGeometry { IECImageFormat fmt; uint16_t tracks; uint32_t blocks; };
IECGeometry   iecGeometry(IECImageFormat fmt, uint16_t nativeTracks = 0);      // DNP: tracks = nativeTracks
uint16_t      iecSectorsPerTrack(IECImageFormat fmt, uint16_t track);           // 0 = no such track
uint32_t      iecImageSize(const IECGeometry& g, bool withErrors);
IECImageFormat iecFormatFromName(const char* filename);                          // by extension, case-insensitive
IECImageFormat iecFormatFromPartitionType(uint8_t cmdType);                     // CMD G-P type: 1 NAT->DNP, 2 1541->D64, 3 1571->D71, 4 1581->D81
IECDriveType  iecClassifyDrive(const uint8_t fea4[2], const uint8_t a6e8[2], const uint8_t e5c5[2], const char* uiStatus);
const char*   iecDriveName(IECDriveType t);
// Format for a dump; returns IEC_IMG_UNKNOWN and sets *why on refusal.
IECImageFormat iecChooseDumpFormat(IECDriveType drive, IECImageFormat requested, const char** why);
// Can this drive (or partition format) take this image? false + *why on mismatch.
bool          iecCanWrite(IECDriveType drive, IECImageFormat partitionFmt, IECImageFormat image, const char** why);
uint8_t       iecErrorByte(uint8_t dosCode);                                     // 0/1 -> 0x01, 20..29 -> code-18, else 0
```

- [ ] **Step 1: Write the tests** (the include pattern follows `test_device_identity`: `#include "../../../lib/bus/iec/iec_disk_image.cpp"`):
  - `test_d64_geometry`: 683 blocks, 174848 / 175531 bytes. `spt(17)=21`, `spt(18)=19`, `spt(25)=18`, `spt(31)=17`, `spt(36)=0`.
  - `test_d71_geometry`: 1366 blocks, 349696 / 351062 bytes, `spt(36)=21`, `spt(53)=19`, `spt(71)=0`.
  - `test_d81_geometry`: 3200 blocks, 819200 / 822400 bytes, `spt(80)=40`.
  - `test_dnp_geometry`: `iecGeometry(DNP, 4).blocks == 1024`, `spt=256`.
  - `test_classify`:
    - `"HD"` at FEA4 → CMD_HD;
    - `"58"` at A6E8 → 1581;
    - `"57"` at E5C5 → 1571;
    - `"54"` → 1541;
    - all zeros plus `"73,CBM DOS V2.6 1541,00,00"` → 1541;
    - all zeros plus `"73,SD2IEC V1.0"` → UNKNOWN.
  - `test_choose_native`: 1541+UNKNOWN→D64, 1571+UNKNOWN→D71, 1571+D64→D64, 1581→D81.
  - `test_choose_refuses`: 1541+D71 and 1541+D81 → UNKNOWN with a non-null `why`.
  - `test_choose_unknown_drive`: UNKNOWN+UNKNOWN is refused; UNKNOWN+D64 → D64.
  - `test_write_refuses_mismatch`: 1541←D81 and 1541←D71 are false; 1571←D64 and 1571←D71 are true; CMD_HD with partFmt D81 ← D64 is false.
  - `test_error_byte`: 0→`0x01`, 20→`0x02`, 23→`0x05`, 29→`0x0B`, 66→0.
- [ ] **Step 2: Run** `pio test -e native -f native/test_iec_disk_image`. Expected: compile FAIL.
- [ ] **Step 3: Implement `iec_disk_image.cpp`** with no device includes. D71 side 2 repeats the D64 zones for tracks 36–70.
- [ ] **Step 4: Run the tests.** Expected: all PASS, none ignored.
- [ ] **Step 5: Commit** with `git commit -m "iec: disk image geometry and drive classification"`.

---

### Task 3: Diagnose and fix the stopping standard dump (Jiffy off)

Investigation task: the deliverable is the exit criterion, not a predetermined change. Use `superpowers:systematic-debugging` and the Task 1 skill.

**Files:** whatever the root cause is in (likely `IECHost.cpp`, `IECCommands.cpp`). Findings go in `docs/iec-host.md` §8.

- [ ] **Step 1: Confirm the drive is idle.** The user power-cycles the 1541 when needed. Check that `iec state` shows ATN/CLK/DATA high and that no virtual drive is on ID 8.
- [ ] **Step 2: Capture a dump.** `iec jiffy disable`, start a 600 s capture, then `iec dump 8 /sd/t1.d64`.
- [ ] **Step 3: If it stops, decode the last 50 ms before the stop.** Name the failing phase: command, status, B-P, TALK, byte N. Fix the root cause in `IECHost`, not by adding waits in the command, unless the capture shows the drive itself is busy.
- [ ] **Step 4: Exit criterion.** Three consecutive dumps, each 174848 bytes, with identical `md5`. `c1541 /path/t1.d64 -list` matches the disk's `iec dir 8`, and `c1541 -validate` on a copy leaves it byte-identical.
- [ ] **Step 5: Commit** the fix with a message naming the root cause, plus the doc update.

---

### Task 4: Reliable JiffyDOS host receive and transmit

Investigation task with a hard exit criterion (spec requirement).

**Files:** `lib/bus/iec/IECHost.cpp` (`receiveJiffyByteHost`, `transmitJiffyByteHost`, plus the turnaround around them) and `docs/iec-host.md` §7.

- [ ] **Step 1: Add an error counter.** Add `IECHost::jiffyStats()` returning `struct { uint32_t rxBytes, txBytes, rxAnchorMiss, txNoAck; }`. Print it in `iec state` so failures are counted, not guessed.
- [ ] **Step 2: Capture the real C64 as a reference** (C64U with JiffyDOS, driven through `commodore64-debugging`): `LOAD"$",8`, then a `U1` block read in BASIC (`OPEN15,8,15:OPEN2,8,2,"#":PRINT#15,"U1 2 0 18 0":FOR I=0TO255:GET#2,A$:NEXT`). Decode the pair sample points the C64 uses and compare them with the `JR_*` constants and with the 11/24/35/48 µs send points.
- [ ] **Step 3: Capture Meatloaf** doing the same block read with `iec jiffy enable`. Fix the differences. Remember that `noInterrupts()` does not mask level-4/5 interrupts (AGENTS.md fast-loader note): place sample points for margin, keep the routines `RAMFUNC`, and keep flash out of them. Check with `objdump` that no `0x3f4…`/`0x400d…` address is referenced.
- [ ] **Step 4: Exit criterion.** With Jiffy enabled:
  - three consecutive 683-block dumps with identical md5, equal to the Task 3 image;
  - `jiffyStats` reports 0 anchor misses and 0 missing acks;
  - the log shows `protocol: JiffyDOS` (`lastReadUsedJiffy()` true) for the block reads.

  `iec write` is verified with Jiffy in Task 7.
- [ ] **Step 5: Commit** the fixes and the doc section, with measured timings.

---

### Task 5: Drive detection (`memoryRead`) and `iec scan` drive type

**Files:**
- Modify: `lib/bus/iec/IECHost.h/.cpp`, `lib/console/Commands/IECCommands.cpp` (`iecScan`)

**Interfaces:**
- Consumes: `iecClassifyDrive`, `iecDriveName` (Task 2).
- Produces:
  - `uint8_t IECHost::memoryRead(uint8_t devnr, uint16_t addr, uint8_t len, uint8_t* buf)` returns the bytes read (0 on failure). It sends `M-R` + lo + hi + len as binary through `sendCommandReopen` (add a length-taking overload: `bool sendCommandReopen(uint8_t devnr, const uint8_t* cmd, uint8_t len)`, because the address may contain `0x00`). It then reads channel 15 with `readChannel`.
  - `IECDriveType IECHost::detectDrive(uint8_t devnr)` runs the three `M-R` probes plus `UI` and classifies.

- [ ] **Step 1: Implement both.** No native test is possible (needs `IECHost`); the classifier itself is already tested.
- [ ] **Step 2: Add the type to `iec scan`.** Print `type[1541]` per present device.
- [ ] **Step 3: Hardware check.** `iec scan 8 8` on the JiffyDOS 1541 prints `type[1541]` and `M-R $E5C5` returns `54`. Repeat with the stock 1571 (the user attaches it at ID 9 or swaps it in): expected `type[1571]`, `57`.
- [ ] **Step 4: Commit** with `git commit -m "iec host: M-R drive detection"`.

---

### Task 6: Block mover and `iec dump` for every format

**Files:**
- Create: `lib/bus/iec/IECBlockMover.h/.cpp`, `lib/console/Commands/IECDiskCommands.h/.cpp`
- Modify: `lib/console/Commands/IECCommands.cpp` (remove `iecDump`/`iecWrite`/`iecSectorsPerTrack`/`iecSendBlockCommand`, dispatch `dump`/`write`/`copy` to the new file, update the usage strings); `src/CMakeLists.txt` only if `lib/console` sources are listed by hand there (check first).
- Test: `test/native/test_iec_disk_image` (add `iecDumpShouldAbort`)

**Interfaces:**
- Consumes: Task 2's API, `IECHost::detectDrive`, `memoryRead`, and the existing `IECHost` channel calls.
- Produces:
```cpp
enum IECBlockResult : uint8_t { IEC_BLK_OK, IEC_BLK_DRIVE_ERROR, IEC_BLK_FATAL };
class IECBlockMover {
public:
    virtual ~IECBlockMover() = default;
    virtual bool begin(uint8_t devnr, IECImageFormat fmt, uint8_t partition) = 0; // partition 0 = none
    virtual IECBlockResult readBlock(uint16_t t, uint8_t s, uint8_t buf[256], uint8_t* dosCode) = 0;
    virtual IECBlockResult writeBlock(uint16_t t, uint8_t s, const uint8_t buf[256], uint8_t* dosCode) = 0;
    virtual void end() = 0;
    virtual const char* lastError() const = 0;
};
class IECStandardMover : public IECBlockMover { explicit IECStandardMover(IECHost& host); /* … */ };
// In iec_disk_image: abort policy, pure so it is testable.
bool iecDumpShouldAbort(uint8_t consecutiveFatal);   // true at >= 1 (FATAL already includes the mover's retries)
```
- Command syntax (my call): `iec dump <id> [p<n>] <file>`, `iec write <id> [p<n>] <file>`, `iec copy <src> [p<n>] <dst> [p<n>]`.

- [ ] **Step 1: Add the `test_dump_error_summary` native test.** The dump's bookkeeping lives in a pure helper `struct IECDumpTally { uint32_t blocks, errors; uint8_t* errorBytes; void record(uint32_t idx, uint8_t dosCode); bool any() const; }` in `iec_disk_image`. Recording 23 at index 5 sets `errorBytes[5] == 0x05`, `any() == true`, and leaves every other entry at `0x01`.
- [ ] **Step 2: Run the test.** It fails. Implement the helper. It passes.
- [ ] **Step 3: Implement `IECStandardMover`** by moving the existing sequence out of `IECCommands.cpp`:
  - in `begin`: `U0>M1` for D71, `CP<n>` for a partition, channel order reset-15 → open `#` on channel 2 → open 15;
  - in `readBlock`: `U1 2 0 t s` → status → `B-P 2 0` → read 256 with EOI.

  Map the results:

  | Status / outcome | Result |
  |---|---|
  | `00` | OK |
  | `20`–`29` | DRIVE_ERROR, with `*dosCode` set |
  | a short block or a bus failure that survives the existing recovery path | FATAL |
  | any other status | FATAL |

  `writeBlock` writes 256 bytes to channel 2, then `B-P 2 0` first, then `U2 2 0 t s`, then reads the status.
- [ ] **Step 4: Implement `iecDump` in `IECDiskCommands.cpp`.**
  1. Detect the drive, choose the format with `iecChooseDumpFormat` (from the extension), and print `"#8 1541 -> D64 (683 blocks)"`.
  2. For a partition: `CP<n>`, `G-P`, then `iecFormatFromPartitionType` + the size.
  3. Stream blocks to the `MFile` in track/sector order, zero-filling DRIVE_ERROR blocks.
  4. On FATAL: print the mover error plus the line levels from `host.lastLevels()` and "power-cycle the drive if DATA stays low", remove the file, and return failure.
  5. Append the error bytes when `tally.any()`.
  6. Print progress every 32 blocks, and finish with the summary: blocks, error blocks (t/s + code), elapsed, and protocol (Jiffy/standard).
  7. Poll ESC every block (`console_cancel.h`); on cancel, remove the file.
- [ ] **Step 5: Handle DHD (research inside this step).** Decide from the CMD HD manual and VICE (`src/drive/iec/cmdhd.c`, `vdrive`) whether system-area blocks can be read over the bus.
  - If they can, implement `.dhd` dump via that access.
  - If not, `iec dump <hd-id> x.dhd` prints `whole-drive .dhd dump is not possible over the bus; dump partitions with p<n>` and fails.

  Record the finding in `docs/iec-host.md`.
- [ ] **Step 6: Build** `lolin-d32-pro`. Expected: links; record `.flash.text` from `xtensa-esp32-elf-size -A`.
- [ ] **Step 7: Hardware checks.**
  - 1541: `iec dump 8 /sd/t2.d64` gives md5 equal to the Task 4 image, with Jiffy on and off.
  - Drive switched off mid-dump: the abort message appears, `/sd/t2.d64` does not exist, and `iec state` shows the bus released.
  - 1571: `iec dump 9 /sd/s.d71` gives 349696 bytes and `c1541 -list` works; `iec dump 9 /sd/s.d64` gives 174848 bytes, equal to the first half of `s.d71`.
- [ ] **Step 8: Commit** with `git commit -m "iec: block mover and format-aware iec dump"`.

---

### Task 7: `iec write` and `iec copy`

**Files:**
- Modify: `lib/console/Commands/IECDiskCommands.cpp`

**Interfaces:**
- Consumes: `IECBlockMover`, `iecCanWrite`, `iecFormatFromName`, `iecGeometry`, `iecImageSize`.

- [ ] **Step 1: Implement `iecWrite`.**
  1. The id is mandatory. Open the image and derive the format from its extension. Accept either the plain or the error-info size; any other size is refused with the expected sizes printed.
  2. Detect the drive, check `iecCanWrite`, then read and print the target's header name/ID (`U1` 18/0 on D64/D71, 40/0 on D81, partition header for DNP).
  3. Run the 5 s ESC countdown.
  4. Write every block. A DRIVE_ERROR on write (e.g. 26 write protect) is fatal for write. Ignore the image's error bytes on write.
  5. Print the summary.
- [ ] **Step 2: Implement `iecCopy`.**
  1. Detect both drives. Require the same chosen format, and partition sizes equal for DNP.
  2. Print both, then run the countdown.
  3. Per block: `src.readBlock` → `dst.writeBlock`. Use two `IECStandardMover` instances sharing one `IECHost` (transactions alternate; each mover keeps its own channels open).
  4. A source DRIVE_ERROR writes zeros and is listed in the summary.
- [ ] **Step 3: Build.**
- [ ] **Step 4: Hardware checks.** Before the first write, ask the user to insert a scratch disk and confirm.
  - Make `ref.d64` on the host with `c1541 -format test,01 d64 ref.d64 -write <some prg>`, then upload it to `/sd`.
  - `iec write 8 /sd/ref.d64` → `iec dump 8 /sd/back.d64` → `cmp` against `ref.d64`, with Jiffy on and off.
  - Press ESC during the countdown: no `U2` appears in the decoded capture.
  - Write a `.d81` to the 1541: refused before the countdown.
  - With the 1571 attached: `iec write 9 /sd/ref71.d71` and dump it back for comparison; `iec copy 8 9` (D64 geometry) then compare dumps of both drives.
- [ ] **Step 5: Commit** with `git commit -m "iec: iec write and iec copy"`.

---

### Task 8: Documentation and wrap-up

**Files:**
- Modify: `docs/iec-host.md` (§8 rewritten for the new commands, §10 reference, §11 open items), `AGENTS.md` (one "Recent Changes" entry: what is hardware-verified on the 1541/1571, and that 1581/CMD/DHD are build-only), `.claude/skills/iec-logic-analyzer/SKILL.md` (anything learned in Tasks 3–7)

- [ ] **Step 1: Update the docs** with measured numbers: dump time with and without Jiffy, md5s, and flash text.
- [ ] **Step 2: Run** `pio test -e native -f native/test_iec_disk_image -f native/test_device_identity`. Expected: PASS.
- [ ] **Step 3: Commit** with `git commit -m "docs: iec host disk images"` and run `graphify update .`.
