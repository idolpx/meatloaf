# Sam's Journey

**Status:** Implemented and fixed on `main` (fix commit `9f89f6f8`, 2026-12-21). No dedicated branch. Worked on at the start of the loader loop against the test image.
**Family:** software session loader | **Source:** `lib/bus/iec/protocol/samsjourney.cpp` | **Branch:** n/a

## Detection

- Variant `IEC_FLV_SAMSJOURNEY` (27), family `IEC_FP_SAMSJOURNEY` (20).
- CRC table entry: `0x6af4` -> `IEC_FLV_SAMSJOURNEY`; this is the CRC of the penultimate M-W, not the final one.
- Handler table row: M-E address `0x0400` -> `IEC_FLV_SAMSJOURNEY`.
- Detection is in `lib/bus/iec/fastload.cpp`; the family is enabled in `IECFileDevice::begin()`.

## Protocol and implementation

- Session owner. After the M-E, `runSamsJourneyLoader()` disables the ATN interrupt and serves commands until the session ends.
- Command framing: command byte, argument length byte, then that many argument bytes. Only the first four argument bytes are kept.
- Commands:
  - `0x01` scan directory
  - `0x02` read file by name byte
  - `0x03` write file by name byte
  - `0x82` read file by track/sector
  - `0x83` write file by track/sector
  - anything else returns a `0xFF` error block.
- File names are one-byte values sent as two hexadecimal characters; track/sector pairs encode the same byte as `((track-1) << 4) | sector` (track 1-16, sector 0-15).
- Responses: length byte (`data length + 2`), continue marker (`0` = more follows, `1` = last block, `0xFF` = error), then the data. Blocks carry up to 254 bytes.
- Sending is clocked by ATN transitions, not CLK: four ATN transitions per byte carry two bits each on CLK and DATA. The byte is inverted first so a set bit leaves its line released. Because ATN is part of the protocol, the ATN interrupt must stay disabled.
- Receiving is fully handshaked, one bit per step, least-significant bit first; the drive acknowledges on the line the computer did not use.
- File access goes through the normal channel interface (`samsOpenByName`, `talk`/`read`, `listen`/`write`), so it is not limited to sector-addressed media. Save uses the `@:` overwrite prefix.
- Directory scan opens `"$"`, parses the BASIC listing line by line for a quoted name followed by `PRG`, and hex-decodes the two-character name. Only PRG entries are reported. Entries go out one behind so each new entry is sent with marker 0 and the last with marker 1; an empty directory sends the placeholder entry `{0xFF, 0, 0}`.
- `samsWaitATN`, `receiveSamsByte` and `transmitSamsByte` are `RAMFUNC`; the file and directory helpers are in flash.
- On exit the loader releases CLK/DATA, restores the ATN interrupt and calls `atnRequest()` if ATN is asserted.

## Current state and history

- Ported from sd2iec's `fl-samsjourney.c` in the August 2026 loader framework.
- First hardware run in the loader loop showed the loader being detected (M-E address `0x0400`) and then the drive reporting `attempt to read from unopened channel[0]` / status `61,FILE NOT OPEN` after the loader. Commit `9f89f6f8` (`refactor: streamline canWrite checks and improve command handling in IECFileDevice and samsWriteFile`, 2026-12-21) fixed two things on `main`:
  - `IECFileDevice::processPending()` now returns immediately for `IFD_EXEC`, so the command that started the session is not run a second time from `canWrite()`.
  - `samsWriteFile()` now selects the data channel (`listen(0x61)`) and lets the queued OPEN run before sending the success marker, instead of opening/closing the channel for every received byte. It also flushes with `canWrite()` before `unlisten()`.
- Commit `1d2cdf1f` on `fix/n0sdos-loader` only renames the `N0SDOS` mention in the header comment to `N0SD0S`.
- Test image: `/sd/loaders/samsjourney/SamsJourneySeasonsSpecialV1_1+5D-GP.d64`. Log `/tmp/meatloaf_serial.log` from the initial session shows the detection and the channel error above.
- The fix is already on `main`; no separate branch exists for this loader.

## Known issues, fixes tried, and next steps

- Nothing is known to be broken on `main` after `9f89f6f8`, but there is no automated test and no later regression run is recorded in the repository.
- The directory scan relies on the `$` listing format (quoted name followed by `PRG`), so a DOS/listing variant that changes that text would show an empty or wrong directory.
- Next: re-run Sam's Journey end to end on `main`, including a save if the game uses command `0x03`/`0x83`, and confirm disk changes.

## Test media and references

- `/sd/loaders/samsjourney/SamsJourneySeasonsSpecialV1_1+5D-GP.d64`.
- sd2iec: `doc/samsjourney.txt`, `src/fl-samsjourney.c`.
- Meatloaf notes: `AGENTS.md` entry "Sam's Journey reads the directory through `$`, not through disk structures" and the ATN-clocked loader note.
