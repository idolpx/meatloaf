# N0SD0S (formerly N0SDOS) file loader

**Status:** Work is on branch `fix/n0sdos-loader`, rebased onto `main` at `9ae1ecae` (PR #113). Four commits: `c715f6a2`, `24d99666`, `1d2cdf1f`, `6f11b7e7`. Merged into combined branch `fix/all-protocols` (2026-12-25). Tested with real games through a C64 Ultimate debug stream; the latest CLK-low fix (`6f11b7e7`) was written on 2026-12-24 and has **not** been flashed or retested yet. Full issue history is below so this work can resume later.

| | |
|---|---|
| **Family** | Software session loader (file request / block stream, F128/N0SD0S) |
| **Family / variant ids** | `IEC_FP_N0SD0S` = 19 (`lib/bus/iec/IECConfig.h`), `IEC_FLV_N0SD0S_FILEREAD` = 26 (`lib/bus/iec/fastload.h`) |
| **Source** | `lib/bus/iec/protocol/n0sd0s.cpp` on the branch (renamed from `n0sdos.cpp`; `main` still has the old `n0sdos.cpp`). IFFL helpers in `lib/device/iec/drive.cpp` (`n0sd0sFileOffset()` and container capture on open). Detection rows in `lib/bus/iec/fastload.cpp`. |
| **Branch** | `fix/n0sdos-loader` (4 commits on top of `main` `9ae1ecae`) |
| **Test media** | `/sd/loaders/n0sd0s/`: at least `gngarcade.d64`, Robocop, Platoon, Defender of the Crown and other N0SD0S titles. Boot image used most: `gngarcade.d64` (Guns'n'Ghosts Arcade). |

## Detection

- Upload direction: N0SD0S uploads drive code with `M-W` and starts with `M-E`; the loader has a variant row in the CRC table and 8 handler-table rows.
- CRC table (`s_crcTable` in `fastload.cpp`, on the branch):

| CRC | Variant | Comment in table |
|---|---|---|
| `0x327d` | `IEC_FLV_N0SD0S_FILEREAD` | CRC up to `0x65f` to avoid junk data |
| `0x1a42` | `IEC_FLV_N0SD0S_FILEREAD` | N0SD0S F128 v1.8 (added by `c715f6a2`) |
| `0x6171` | `IEC_FLV_N0SD0S_FILEREAD` | N0SD0S v1.9 stage 2 |
| `0xa371` | `IEC_FLV_N0SD0S_FILEREAD` | N0SD0S v1.3 stage 2 |
| `0x731b` | `IEC_FLV_N0SD0S_FILEREAD` | N0SD0S v1.6W stage 2 |
| `0xca2d` | `IEC_FLV_N0SD0S_FILEREAD` | Grand Prix Circuit stage 2 |
| `0x64d9` | `IEC_FLV_N0SD0S_FILEREAD` | Defender of the Crown stage 2 |
| `0xd572` | `IEC_FLV_N0SD0S_FILEREAD` | Mean Streets |
| `0x8c05` | `IEC_FLV_N0SD0S_FILEREAD` | N0SD0S v1.8 ATN stage 2 |

- Handler table rows (`M-E` address -> variant):

| `M-E` address | Comment |
|---|---|
| `0x041b` | base N0SD0S |
| `0x06f2` | F128 v1.8 (added by `c715f6a2`) |
| `0x0581` | v1.6W stage 2 (Bruce Lee II) |
| `0x0759` | v1.9 stage 2 |
| `0x075a` | v1.3 / Grand Prix Circuit stage 2 |
| `0x07a0` | Defender of the Crown stage 2 (special Defender sender) |
| `0x06e8` | Mean Streets |
| `0x06e6` | v1.8 ATN stage 2 |

- The table comment warns that two-stage versions upload a 1541 stub first (`M-E $0581/$0583`) and only then the file-read code; claiming the stub as FILEREAD holds the bus while the C64 is still sending stage-2 `M-W` with the standard protocol.
- `0x1802` is excluded from the detection CRC in `memWrite()`: N0SD0S writes VIA 1 DDRB there to work around an Action Replay problem. `119` (device address) and `0x1c06`/`0x1c07` (VIA 2 timer) are also excluded for all loaders.
- The family is enabled in `IECFileDevice::begin()` and gated on `EXTRA_FASTLOADERS` like the other session loaders (`IECConfig.h`).

## Protocol and implementation

### High level (request/response)

- The computer first sends a file request; the low 7 bits of the request byte select file `NN.GA`, where `NN` is two uppercase hex digits. The loader scans for `NN.GA*`. (For the Defender command path the request is an 8-bit command that indexes a drive-side table instead; see below.)
- The loader serves 254-byte blocks:
  - full block: header `0x00`, then 254 bytes;
  - last partial block: header `byte_count + 2`, then `byte_count` bytes;
  - empty file or exact multiple of 254: header `0x01`.
- After the last byte of a file the computer stops reading and returns to its own loader. The drive must release the bus and wait for the next request; it must not send an end marker before the computer asks for another byte. `transmitN0SD0SByte(..., detectRequest=true)` implements the handshake: on a new request the computer holds DATA low for about 18 us; a receive start releases DATA after about 8.5 us. Sampling DATA at 9 us distinguishes the two so the request is not mistaken for the next header.
- File open uses the normal device interface (`openN0SD0SFile()` sends the file name on channel 0 with LISTEN/UNLISTEN); reading uses `talk(0)` + `read(m_buffer, 254)`. Closing is done by the loader itself (`listen(0xE0)` / `unlisten()`) because N0SD0S never sends its own CLOSE.
- **CLK must stay low during file open/close** (`6f11b7e7`): the C64 starts its next byte as soon as CLK rises, so CLK is only released inside `transmitN0SD0SByte()` after the file operation finishes. Otherwise the start pulse can arrive while the loader is busy and be missed.

### IFFL containers (`1d2cdf1f`)

Newer N0SD0S disks do not store `NN.GA` files. The intro opens one IFFL container by name, uploads a table of 24-bit file start offsets to drive RAM, and the same request byte indexes that table:

- `drive.cpp` remembers the last non-`NN.GA` name opened in `m_n0sd0sContainer`; `n0sd0sContainer()` returns it and `n0sd0sFileOffset(file, offset)` reads the drive RAM table:
  - `$0400 + file` = offset low byte (and `$0400` must be 0 for a valid table),
  - `$0480 + file` = offset high byte,
  - `$0780 + file` = offset top byte,
  - `offset = (hi << 16) | (lo << 8) | sec`, and `file == 0` is always accepted while later files require a non-zero offset.
- When an offset table is present, the loader opens the container, skips to the requested offset, and sends the first block header once. The rest of the file is a **raw stream with no further block headers**: the Robocop-family IFFL receiver stores a second header as file data and desynchronises.
- The `$0800` receiver counts its own length and stops when that count wraps, which can be a few dozen bytes past the next table entry. Cutting the stream at the next offset leaves the receiver short, and leftover bytes are mistaken for the next file request. So the loader keeps sending until the computer stops; the next request seeks to its own table offset.
- If a full 254-byte block is available, `shortFile`/`remain` are computed from the next table entry for logging and first-chunk sizing; a failed `NN.GA` directory scan must not delay the first IFFL payload byte or the C64 receiver gives up.
- If the container path is missing or the table has no entry, the loader falls back to the normal `NN.GA` open, and a missing or empty file ends with `0x01`.

### Defender of the Crown (`M-E 0x07A0`)

Defender uses a separate path selected by `address == 0x07A0` in `runN0SD0SLoader()`:

- **Low-level sender is different.** Defender starts the 8-bit request immediately and shifts **least-significant bit first**, with CLK pulled for 0 and DATA for 1 (the opposite of the other N0SD0S senders). The normal both-lines handshake eats that first bit, so the Defender path does not do it. `receiveN0SD0SByte(data, lsbFirst=true)` handles the reversed line polarity and bit order while keeping the acknowledge handshake.
- **Transmit side** (`transmitDefenderByte()` / `transmitDefenderPhases()`): the receiver does not start a byte by pulling DATA low. The drive releases both lines, waits for the computer to hold them released (a 1 us release pulse while the receiver finishes the previous byte must be ignored; it checks that both stay high for 8 us), then writes four line states 8 us apart using the same nibble table, and holds CLK low until the next byte is ready. The wait and the phase writes are in IRAM; a flash cache miss after the computer starts its sample clock would shift every sample.
- **Crack stage 1 table build** (`defenderBuildTables()`): Meatloaf cannot execute the 6502 stage-1 scanner, so it walks the disk itself. It starts from track 17 sector 0, requires header bytes `0x11 0x0A`, copies initial table bytes from `page[0x5A+i]` and `page[0xAD+i]`, follows each sector's next-track/next-sector link bytes, and writes the resolved track/sector table into the same page. `defenderSectorsOnTrack()` mirrors 1541 zone sizes (21 for tracks 1-17, 19 for 18-24, 18 for 25-30, 17 for 31-35).
- **Stage 2** sends a sector chain, not an IFFL slice and not an `NN.GA` file. Command `$28` is START GAME: table entry `$28` through the sector before entry `$29`. `start = page[0x07+req] + 2`; the start index is sent once on the first sector, then bytes from that index through 255; every later sector is bytes 2..255. It stops at the table's stop track/sector, at a zero next-track link, or after 120 sectors. After a transfer it releases the bus and ignores the C64's leftover DATA-low until both lines are released before reading the next request.

### Low-level byte transport (normal N0SD0S)

- **Receive is fully handshaked**: the computer pulls exactly one line low to present a bit (`DATA low = 0`, `CLK low = 1`), the drive acknowledges on the other line, the computer releases its line and the drive releases the ack. Bits arrive most significant first. Both lines low at the same time are ignored until exactly one line presents a bit (a residual handshake edge could otherwise be decoded as a bit).
- **Send is clocked by the drive**: CLK high waits for the computer's DATA-low start pulse. Four line states go out at 9, 17, 25, 33 us from the start pulse, then the idle state (CLK low, DATA high) at 43 us. A lookup table `s_n0sd0sLineTable[16]` maps each nibble to the four 2-bit line states; bit 3 of a table value drives CLK low and bit 1 drives DATA low. `detectRequest=true` samples DATA at 9 us after the start pulse to tell a new file request from a header receive.
- **`s_n0sd0sLineTable` is `DRAM_ATTR`**: the Defender sender reads it inside the timed byte; a flash table stalls on a cache miss.
- **Waits feed the watchdog** with `interrupts(); noInterrupts(); timer_reset()` so a switched-off C64 cannot hold the IEC task forever.
- **IRAM layout constraints** (measured on the old map; do not casually change):
  - `transmitN0SD0SByte`, `transmitDefenderPhases` and `delayMicrosecondsISafe` are in IRAM/RAMFUNC.
  - `receiveN0SD0SByte` stays in flash (it is handshaked, so timing is not critical) and needs the IRAM for Defender.
  - `transmitDefenderByte` is a flash wrapper around the IRAM phase sender.
  - `sendN0SD0SBlock` must stay in flash. Moving it to IRAM filled `iram0_0_seg` to 216 bytes free, and a leftover of 212-219 bytes makes `tlsf_add_pool` abort at boot.
  - `openN0SD0SFile` and `skipN0SD0SBytes` stay in flash.
  - Remaining IRAM free on `lolin-d32-pro` after the branch work: 164 bytes. Hazard: level-5 interrupts take about 4 us while the C64 sampling margin is about 4-5 us.
- Session setup disables the ATN interrupt, releases CLK/DATA, waits 200 us after M-E, and for normal N0SD0S waits for the computer to pull a line low (L5720 entry), then pulses both lines low for 25 us and releases. A short settle loop (up to 3 x 5 us) lets an already-presented first request bit start immediately. On exit it releases CLK/DATA, restores the ATN interrupt and calls `atnRequest()` if ATN is asserted.

## Commit history on `fix/n0sdos-loader`

1. **`c715f6a2` — Fix N0SDOS F128 loader block transfer and request handshake** (2026-12-23)
   - Added the F128 v1.8 CRC `0x1a42` and handler `0x06f2`.
   - Reworked the old loader into the block sender: full and partial blocks, no unsolicited EOF header, bus released after the last partial block.
   - Request bits are decoded only when exactly one line is low (ignores both-low states).
2. **`24d99666` — Fix N0SDOS loader end-of-file and next-request handshake** (2026-12-23)
   - Added the EOF/next-request handshake (`detectRequest`), including the 9 us DATA check that distinguishes a new request pulse from a receive start.
3. **`1d2cdf1f` — add support for IFFL files, rename N0SDOS to N0SD0S** (2026-12-24)
   - Renamed the family to `IEC_FP_N0SD0S` / `IEC_FLV_N0SD0S_FILEREAD` and `n0sdos.cpp` -> `n0sd0s.cpp`.
   - Added the IFFL container path and drive-side `m_n0sd0sContainer` / `n0sd0sFileOffset()` table reader.
   - Added the new CRC and handler rows for the N0SD0S variants (table above), excluding `0x1802` from the CRC.
   - Added the Defender-specific LSB-first receive path, defender sender, sector walk table builder and START GAME chain path.
   - Updated `AGENTS.md`, `README.md` and the fastloader framework spec.
4. **`6f11b7e7` — Hold N0SD0S CLK low during file open and close** (2026-12-24)
   - Holds CLK low while opening/closing files and releases it only inside `transmitN0SD0SByte()` just before waiting for the start pulse. **Not yet flashed or hardware-tested.**

## Hardware test history and issue analysis (save for resume)

Test environment: board at `192.168.1.102` (HTTP + TCP console port 23), C64 Ultimate at `192.168.1.64` (firmware 1.2.1, REST debug stream/readmem/writemem), test images in `/sd/loaders/n0sd0s/`. Traces and logs referenced below are in `/tmp/n0sdos-test/` on the development machine (temporary location; copy out if it matters).

- **First successful chain (pre-branch):** `final_serial_b5.log` showed only the full request chain `0C, 06, 00, 0D, 00`. With `gngarcade.d64`, entering the game goes Return -> `0C/06/00` (first screen, waits for fire) -> fire -> `0D` -> `00` #2 -> gameplay. The loader was still not reliable: a second request (`00` #2) and the partial-block/EOF handshake were missing or wrong in main's loader.
- **U64 readmem polling corrupts the run.** Polling drive memory through the U64 readmem REST API while the C64 is running stalls the C64 and corrupts the N0SD0S handshakes. All meaningful captures after this finding used the poll-free script `gng_nopoll.py`; treat any earlier readmem-polled trace with suspicion.
- **`FREEZE_trace_b7.bin` (94.6 MB)** — apparent freeze after 0D:
  - `0D` loaded at `$3B00-$4E00`; the finalizer at `$57D2` ran, `CLI` at `$57F7`, raster handler ran.
  - The stale `06/00` caller at `$534F` executed `JMP $3C9C`; the `0D` image contains `$42` (6510 JAM) at `$3C9C` -> CPU jammed at packet 38806. No writes after, no IRQ# low after.
  - Cause: `00` #2 was never requested; the old polling overlapped the 0D handshake. **This was not an I-flag lockup.**
- **`NOSTAGE_trace_b4.bin`** — `06/00` corrupted inside the `$57D2` finalizer (`A9` -> `85` at `$57D8`, `85 3A`/`85 00`), stock KERNAL IRQ `$FF48`, `D01A=F6`, CPU waiting at `$3AB4`. Showed the old path was not staging the loader correctly.
- **`CHAINFAIL_trace_b1.bin`** — poll-free, no-fire first screen stayed healthy for 80 s: 13-17k writes/s, `$0700` changed `0 -> 80`, IRQ# low about 93k/s. Confirms the first screen and its handshake are healthy when polling is removed.
- **`fail_trace_b1.bin` (on `.08` firmware)** — first screen OK; after fire, `request[0D]` in 0.3 s, all 2909 bytes sent (`avail[0] pos[2909]`), loader ran 7.0-8.31 s then returned to the first screen, no `00` #2; RAM `$3C9C` still `2C B9 42 30`. `fail_ram_b2.bin` showed the same with `$0700` frozen `0x97`, `D01A=F1`. This is the failure that led to the partial-block/EOF handling changes in `c715f6a2` and `24d99666`.
- **`FALSE_FREEZE_trace_b5.bin`** — the capture script declared a freeze while the loader was still running; not a genuine freeze. Do not use as freeze evidence.
- **`BADSTAGE_trace_b5.bin`, `CORRUPT_b2_*`** — earlier captures from the stale-stage/corruption phase; kept for reference in `/tmp/n0sdos-test/`.
- **Defender artifacts** (`defender-start-decode.txt`, `defender-polarity.txt`, `defender-startgame.decode.txt`, `defender-trainer*.txt`, `defender-reload.decode.txt`, `defender-end-edges.txt`): edge traces and decodes used to work out the Defender LSB-first request, the both-lines-released lead-in, the 8 us phase spacing, and the START GAME table chain now implemented in `n0sd0s.cpp`.
- **Robocop/Platoon artifacts** (`robocop-screens.txt`, `robocop-after-run.txt`, `robocop-drive-ram.txt`, `robocop-rom-screens.txt`, `platoon-screens.txt`, `platoon-after-run.txt`): captures from the IFFL work. The table-driven IFFL stream and the "keep sending past the next table entry" rule came from these runs.
- **Current state of the latest fix:** `6f11b7e7` (CLK low during open/close) was committed but not built/flashed/retested. With `main` at PR #113 (`9ae1ecae`), the IRAM budget for the board changed (PR added Spindle/Bitfire IRAM work and template changes); verify free IRAM and boot (`tlsf_add_pool`) when flashing. Any new capture must be poll-free (`gng_nopoll.py`) to be meaningful.

## Known issues / open items

- **Latest CLK-low fix untested on hardware.** Flash branch build (`pio run -e lolin-d32-pro -t upload`), boot cleanly, run a poll-free GNG capture: Return -> first screen (wait fire) -> fire -> expect `request[0D]` then `00` #2 and gameplay, no JAM.
- **Second request (`00` #2) still needs verification** under the new partial-block/EOF handshake.
- **Defender of the Crown** path has code and traces but no recorded complete run to gameplay with the current implementation.
- **IFFL edge cases**: missing container/table, exact-multiple file sizes, and files whose receiver over-reads past the next table entry. The "send until the computer stops" rule intentionally overruns table boundaries; check this against Robocop/Platoon again.
- **IRAM timing risk**: 164 bytes free on `lolin-d32-pro` before PR #113; level-5 interrupts are about as long as the C64's sampling margin. Keep `sendN0SD0SBlock` in flash; do not move it to IRAM (boot abort).
- **U64 polling**: never poll drive RAM during a run; only the poll-free capture method is trusted.
- **Do not lose this document** when rebasing the branch; the history above is the only record of several dead ends.

## Test tooling (commands and paths)

- Build/upload: `cd /Users/jjohnston/src/idolpx/meatloaf && ~/.platformio/penv/bin/pio run -e lolin-d32-pro -t upload > /tmp/n0sdos-test/<log> 2>&1` (exit 0 previously; do not pipe `pio` output through head/tail).
- Board console: TCP `192.168.1.102:23`; send `\r` after each command with a short delay (`use 8`, `cd /sd/loaders/n0sd0s`, `ls`). Console echoes and logs to the same socket; wait for the prompt before the next command.
- U64 REST: `http://192.168.1.64` (`/v1/info` works); debug stream, readmem/writemem/input/reset. Use only without drive-RAM polling during N0SD0S runs.
- Python: system `python3` lacks `requests`/`serial`; use `/usr/local/bin/python3.12` with `PYTHONPATH=/usr/local/lib/python3.9/site-packages`. Numpy trace analyzers use plain `python3.12` without that `PYTHONPATH`.
- Poll-free capture script: `/tmp/n0sdos-test/gng_nopoll.py` (helpers for screen capture and trace parsing). Related scripts: `analyze_trace.py`, `decode_f128.py`, `decode_n0s.py`, `an_freeze7.py`, `an_b1_*.py`.
- Captures/logs: `final_serial_b*.log` (screen/boot logs from testing), `fail_trace_b1.bin`, `CHAINFAIL_trace_b1.bin`, `FREEZE_trace_b7.bin`, `NOSTAGE_trace_b4.bin`, `FALSE_FREEZE_trace_b5.bin`, `CORRUPT_b2_trace.bin`, `BADSTAGE_trace_b5.bin`.

## References

- sd2iec: `src/fl-n0sdos.c` (original file read), `src/avr/fastloader-ll.S` (`n0sdos_send_byte` timing), and the `n0sdos`/`n0sd0s` protocol notes in the sd2iec source comments.
- Meatloaf branch source: `lib/bus/iec/protocol/n0sd0s.cpp` on `fix/n0sdos-loader` (copy saved at `/tmp/n0sd0s_branch.cpp` during this session).
- `AGENTS.md` N0SD0S notes (session loader rules, IRAM/flash gate, N0SDOS never sends an end marker on its own — this applies to the old N0SDOS protocol; the branch's N0SD0S file-read handshake is documented above).
- `docs/superpowers/specs/2026-08-23-fastloader-framework-design.md` for the session-loader framework.
