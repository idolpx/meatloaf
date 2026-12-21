# IEC host disk images: dump, write, copy — and a logic-analyzer skill

Date: 2026-12-14. Branch: `build-iechost`.

## Intent

Meatloaf can be the IEC bus master (`IECHost`, see `docs/iec-host.md`). This
work makes it a disk-image tool for real Commodore drives, the way OpenCBM's
`d64copy`/`imgcopy` are on a PC, so a physical drive can be:

1. **Archived** — a whole disk read to an image file on Meatloaf's flash/SD (or any
   writable `MFile` URL).
2. **Restored** — an image file written back to a physical disk.
3. **Copied** — one physical drive to another, with no file in between.

The image format follows the drive: 1541 → `.d64`; 1571 → `.d71` (or `.d64` if
asked); 1581 → `.d81`; CMD HD → `.dhd` for the whole drive, or, when a
partition is named, the partition's own type (`.d64`/`.d71`/`.d81`/`.dnp`).

A second deliverable is a **project skill for the attached logic analyzer**, so
IEC bus captures are a repeatable, documented step of the debug loop instead of
ad-hoc scripts in `/tmp`. It is written first, because it is the tool that
explains why today's dump stops part-way.

## Current state (verified 2026-12-14)

- `iec dump` and `iec write` exist in `lib/console/Commands/IECCommands.cpp`
  (1541 geometry hard-coded, `U1` + `B-P 2 0` + channel read; `U2` for write).
- No dump has reached 683 blocks: runs stopped after 6–316 blocks with a short
  block and `00, OK`. The `B-P` fix believed to explain this is untested — the
  drive was wedged at the time. `iec write` has never run end to end.
- `IECHost` has no `M-R` helper; drive identification today is `UI` only.
- The analyzer is a Saleae-Logic clone running fx2lafw (USB `0925:3881`).
  `sigrok-cli` from Homebrew failed to install. Captures so far used
  `/tmp/ml_cap.c` (libusb) / `/tmp/ml_cap.py` (pyusb) plus ~40 one-off Python
  decoders in `/tmp`, all of which are lost on reboot. Channel map:
  D0 ATN, D1 CLK, D2 DATA, D3 SRQ, D4 RESET; one byte per sample.
- Test hardware: a **JiffyDOS 1541** on the bus now (ID 8); a **stock 1571**
  can be attached. **No 1581, no CMD HD.** A C64 Ultimate (REST at
  `192.168.1.64`) is on the same bus; `commodore64-debugging` drives it.

## Goals

1. `iec dump <id>[ <partition>] <file>` reads a complete image from a physical
   drive, choosing the format from the detected drive (and the file extension
   where the drive allows a choice).
2. `iec write <id>[ <partition>] <file>` writes a complete image to a physical
   drive, refusing an image whose geometry does not fit the drive.
3. `iec copy <src-id>[ <partition>] <dst-id>[ <partition>]` copies drive to
   drive block by block, refusing mismatched geometry.
4. Drive type detection by ROM signature, reported by `iec scan` and used by
   the three commands.
5. Error bytes: a dump records each block's read result and writes the
   error-info variant of the image (`.d64` 175531 bytes, `.d71` 351062,
   `.d81` 822400) when any block had an error; a clean dump writes the plain
   image. A block that cannot be read after retries is filled with zeros and
   its error code recorded — the dump continues.
6. Progress and a summary: blocks done/total, retries, error blocks, elapsed
   time; ESC cancels (existing `console_cancel` mechanism), leaving a partial
   file removed.
7. A pluggable block-transfer layer so a faster mover (OpenCBM-style "warp"
   drive code) can be added later per drive type without changing the commands.
8. A logic-analyzer skill (see below), used during this work.

## Non-goals

- Warp/turbo transfer (drive-code upload). The seam is built; the mover is not.
- Writing error bytes back to a disk (a standard drive cannot create them).
- GCR/nibble-level copies (`.g64`/`.nib`), copy protection, half tracks.
- 40/42-track 1541 images (could be added later as a geometry option).
- Partition creation or formatting on a CMD HD.
- File-level copy (`iec load`/`iec save` already exist and are not changed).

## Anti-goals (would count as failure even if it "works")

- A dump that reports success with missing, duplicated or shifted blocks. Every
  block must be verified as exactly 256 bytes from the requested track/sector.
- Writing to a disk after a geometry mismatch, or without the user naming the
  target explicitly. `write`/`copy` overwrite a whole disk; they must not run
  against the wrong drive type.
- Leaving the bus in host mode or a line held after any failure path.
- Silent format guessing: the chosen format and the reason are printed.

## Constraints

- Timing-critical host code runs on the console executor task with interrupts
  off in byte loops; it must follow the rules in `docs/iec-host.md` (open
  channel 15 once, never CLOSE 15 inside a block loop, reset 15 before opening
  the block channel, etc.).
- A wedged 1541 can only be cleared by its own power cycle — the board's RESET
  line is input-only. Unattended testing must stop and ask the user when the
  drive holds DATA low and does not answer.
- The disk currently in the 1541 holds the user's files. **`iec write`/`iec copy`
  are tested only on a scratch disk the user inserts and confirms.**
- A virtual drive at the same ID as a physical one breaks every transaction;
  check `devices.json` / boot log before trusting a failure (doc §9).
- Flash text budget is tight on ESP32 (non-S3) boards; keep the code compact
  and avoid large tables.
- Image writing goes through `MFile` (works on flash, SD, network); reading for
  `write` likewise.

## Approaches considered

- **A. Standard command channel only** — `U1`/`B-P`/read, `U2` write. Works on
  every drive incl. CMD; JiffyDOS speeds it automatically; error bytes come from
  each `U1` status; slow (~5–10 min per `.d64` stock).
- **B. Warp first** — upload 6502 code per drive type and stream tracks over a
  custom 2-bit protocol. ~3–4x faster, but needs per-drive code (none for CMD),
  and an open-loop ESP32 timing protocol on a bus that has not yet finished one
  standard dump.
- **C. A behind a pluggable transfer layer** — chosen by the user. Build the
  whole feature on the standard path with the block mover as its own
  interface, so warp can be added later for 1541/1571 without touching the
  commands.

## Design

### Drive identification

Add `IECHost::memoryRead(devnr, addr, len, buf)` (`M-R` via `sendCommandReopen`
on channel 15, reply read from channel 15). Identify in this order — the same
probes C64 OS uses and Meatloaf already answers as a device (see AGENTS.md
"C64 OS identifies a drive"):

| Probe | Answer | Drive |
|---|---|---|
| `M-R $FEA4` | `HD` / `FD` / `RD` / `RL` | CMD HD / FD / RAMDrive / RAMLink |
| `M-R $A6E8` | `58` | 1581 |
| `M-R $E5C5` | `57` | 1571 |
| `M-R $E5C5` | `54` | 1541 |
| `UI` status text | fallback | best effort (e.g. `1541`, `1571`, `1581` in the text) |

Unknown → refuse dump/write unless the user forces a format by extension
(builder's call on the exact override syntax).

### Geometry

One small table of image formats, each giving tracks, sectors-per-track
function, block count, image size, error-info size, and how the drive must be
prepared:

| Format | Layout | Blocks | Preparation |
|---|---|---|---|
| D64 | 35 tracks, 21/19/18/17 | 683 | none |
| D71 | 70 tracks (side 2 = tracks 36–70, same zones) | 1366 | `U0>M1` (1571 double-sided mode) |
| D81 | 80 tracks × 40 | 3200 | none |
| DNP / CMD partition | per partition size | from partition info | `CP<n>` |
| DHD | whole CMD HD | from drive | see "CMD HD" below |

Meatloaf's media layer (`lib/meatloaf/media/disk/*`) already knows these
geometries; reuse what is reachable without device-layer includes, or keep a
compact host-side table — builder's call.

Format choice for a dump: the drive's native format, unless the file extension
names another format the drive can produce (`.d64` on a 1571 = side 1 only).
For write/copy: the image's format must be one the drive can hold (`.d64` →
1541/1571; `.d71` → 1571; `.d81` → 1581; partition images → a CMD partition of
the same type and size).

### Block transfer layer

An interface roughly `begin(drive, format)`, `readBlock(t, s, buf, &status)`,
`writeBlock(t, s, buf, &status)`, `end()`. The first implementation is the
standard mover (today's `U1`/`B-P`/`U2` sequence moved out of
`IECCommands.cpp`, with its retry and recovery). The commands only talk to the
interface. A future warp mover plugs in per drive type.

### Commands

- `iec dump <id> [p<n>] <file>` — detect, choose format, open file, read every
  block in track/sector order, write the image (+ error bytes if any), print
  summary.
- `iec write <id> [p<n>] <file>` — detect, open image, validate geometry against
  the drive, write every block, verify status per block, print summary.
- `iec copy <src> [p<n>] <dst> [p<n>]` — detect both, require identical format,
  read from src and write to dst block by block (one block buffered; both drives
  on the same bus, so transactions alternate).
- `iec scan` additionally prints the detected drive type.

Partition argument syntax (`p<n>`) is a proposal; the builder may choose any
unambiguous form.

### CMD HD

Partition dumps/writes: `CP<n>`, then `G-P` for type and size, then the same
`U1`/`U2` loop. Whole-drive `.dhd`: needs block access to the system area and
partition table below the partition level; **whether the HD's DOS exposes this
over the bus is unknown** and is for the builder to research (CMD HD manual,
VICE's CMD HD emulation). If it is not reachable, `.dhd` dumps are reported as
unsupported rather than faked from partitions. Nothing CMD-related can be
hardware-verified here; it is built and reviewed only.

### Logic-analyzer skill

`.claude/skills/iec-logic-analyzer/` (project skill, beside
`commodore64-debugging`):

- `SKILL.md`: when to capture, wiring/channel map, how to start a capture
  around a console command, how to read the result, known pitfalls (fx2lafw
  firmware must be present on the device after a replug; sample-rate choice —
  1 MHz is enough for standard IEC, JiffyDOS needs higher; one capture per
  question).
- `scripts/`: one capture tool (consolidating `/tmp/ml_cap.c`/`ml_cap.py`;
  background capture triggered alongside a console command), and one IEC
  decoder that turns a raw capture into an annotated transaction list: ATN
  windows, command bytes named (LISTEN 8, OPEN 15, …), data bytes with EOI,
  JiffyDOS detection marks, turnaround and per-bit timing, and stuck-line
  detection. Optional VCD export for PulseView.
- It is used in this work to diagnose the stopping dump and to confirm each
  transfer path on the wire.

## Verification

- 1541 (JiffyDOS, Jiffy on and off): full `.d64` dump completes three times in a
  row with identical output; compared with `c1541` reading the image (directory,
  BAM, `-validate` unchanged) and, where possible, with the same disk read by
  the C64 (`LOAD"$"`).
- 1541 write: on a **scratch disk**, write a known `.d64` (e.g. one created by
  `c1541`), dump it back, byte-compare.
- 1571 (stock, attached by the user): `.d71` dump, `.d64` dump (side 1),
  `.d71` write + read-back on a scratch disk.
- Copy: 1541 → 1571 (as `.d64` geometry) and back, byte-compared via dumps.
- Error bytes: a disk with a known bad block if available; otherwise verified
  natively by injecting a failing status into the mover.
- 1581, CMD HD, `.dhd`: build-verified only; stated as such.
- Analyzer captures of a clean dump and of every failure investigated, kept
  under the skill's documented location, with findings added to
  `docs/iec-host.md`.

## Decisions from review (designer's calls, open to correction)

- **Block verification** is status + exact length: every `U1` must answer a
  status the mover understands and deliver exactly 256 bytes ending in EOI. A
  standard drive never echoes track/sector, so that is the strongest per-block
  proof available. Repeatability is proven by the three identical dumps and
  `c1541` validation, not by re-reading every block. An optional `verify` flag
  on `dump` (read each block twice, compare) is allowed but not required.
- **Explicit target**: `write` and `copy` require the device id(s) — no
  fallback to the selected device. Before writing, the command prints the
  detected drive type and the target disk's current header name and ID (read
  from the directory) and the user has ESC to cancel during a short countdown
  (builder picks the length, e.g. 5 s). No y/N prompt.
- **Error codes**: only drive DOS read errors (20–29, as reported by `U1`) are
  zero-filled and recorded in the error-info bytes. A host-side failure (short
  block with `00, OK`, bus timeout, no TALK answer) is retried by the mover; if
  retries fail it is **fatal** — never recorded as a zero-filled "good" block.
- **Drive stops answering**: abort the command after the mover's retries and
  recovery fail; print the `iec state` diagnosis and say the drive likely needs
  a power cycle. The partial image file is removed.
- **Phase order**: (1) logic-analyzer skill; (2) diagnose and fix the
  stopping dump — byte-layer/JiffyDOS fixes are in scope — until a 683-block
  1541 dump completes three times with Jiffy off; (3) the same with Jiffy on;
  (4) transfer layer, detection, formats, write, copy. **Reliable JiffyDOS host
  receive and transmit (`receiveJiffyByteHost()`, `transmitJiffyByteHost()`)
  is a requirement (user decision)**: shipping with Jiffy disabled is not an
  acceptable outcome. Phase 3's exit is three identical 683-block dumps and a
  verified write with Jiffy on.
- **Baseline**: the uncommitted IEC host/JiffyDOS work present on 2026-12-14
  was committed as the starting point (user decision).
- **Captures**: raw captures stay out of git (a gitignored directory the skill
  names, default under `/tmp` or `.captures/`); what is committed is the
  decoder output excerpts and findings in `docs/iec-host.md`.

## Left to the builder

- Exact command syntax for partitions and format overrides.
- Whether geometry lives in a host-side table or reuses media classes.
- Capture tool language (C/libusb vs Python/pyusb) and decoder structure.
- Retry counts and timeouts in the standard mover.
- The CMD HD `.dhd` research and its outcome.
