# Nippon

**Status:** Fixed on branch `fix/nippon-loader`, merged into combined branch `fix/all-protocols` (2026-12-25; originally based on `9f89f6f8`, before PR #113). Hardware-tested during the loader loop; commit `68574f73`, 2026-12-22.
**Family:** software session loader (block server) | **Source:** `lib/bus/iec/protocol/nippon.cpp` | **Branch:** `fix/nippon-loader` (merged into `fix/all-protocols`)

## Detection

- Variant `IEC_FLV_NIPPON` (20), family `IEC_FP_NIPPON` (16).
- CRC table entry: `0x43c1` -> `IEC_FLV_NIPPON` (checksum of the last 16-byte block uploaded at `$0410`).
- Handler table row: M-E address `0x0300` -> `IEC_FLV_NIPPON`.
- Detection is in `lib/bus/iec/fastload.cpp`; the family is enabled in `IECFileDevice::begin()`.

## Protocol and implementation

- Session owner and block server. It does not ask for a file: after the M-E it loops on a track byte and a sector byte and serves raw sectors through `epyxReadSector()` / `epyxWriteSector()`.
- Idle loop: release CLK/DATA, wait for ATN low, pull CLK low, wait for ATN high, then receive the track and sector bytes.
- Track byte with bit 7 set ends the session.
- Sector byte bit 7 selects direction: set = computer reads the sector (`epyxReadSector`, then 256 bytes sent), clear = computer writes it (256 bytes received, then `epyxWriteSector`).
- ATN is part of the bit protocol, not just an interrupt: a handshake checks ATN and treats it as "out of step/resync". For that reason the ATN interrupt is disabled for the whole session and ATN cannot be the abort condition; only RESET can stop a stuck transfer.
- Byte transfer is handshake-clocked, least-significant bit first, no absolute timing. A 3 us delay is used after releasing the lines for slow rise times.
- `nipponAbort`, `nipponWait`, `nipponHandshake`, `receiveNipponByte` and `transmitNipponByte` are `RAMFUNC`; `runNipponLoader()` is in flash.
- On exit the loader releases both lines, restores the ATN interrupt and calls `atnRequest()` if ATN is asserted.

## Current state and history

- Ported from sd2iec's `fl-nippon.c` in the August 2026 loader framework.
- Fix branch `fix/nippon-loader`, commit `68574f73` (`fix: make the Nippon fast loader work`):
  - `lib/device/iec/drive/dos/open_spec.cpp`: a leading `@` or `:` is a CBM-DOS overwrite prefix only on a write open. On a read it stays part of the filename, because Nippon opens a second-stage file literally named `"@"`. Before the fix the read stripped the `@` and matched the first directory entry instead.
  - `lib/bus/iec/protocol/nippon.cpp`: `nipponWait()` feeds the interrupt watchdog only when interrupts are off (`!haveInterrupts`). The idle wait runs with interrupts on, so the old unconditional `interrupts(); noInterrupts();` could leave the task spinning with system ticks disabled after the watchdog fired.
- Test evidence on the dev machine:
  - `/tmp/meatloaf_nippon.log` shows the drive opening `Nippon (1987)(Markt & Technik)(de)(Disk 1 of 3 Side A)(Haupt)[cr MHI].d64`, listing `@` inside the image (15360 bytes), and normal channel reads.
  - `/tmp/meatloaf_nippon2.log` shows `startFastLoader(): M-E address[0300] crc[43C1] - nippon`.
  - The fix commit was made right after those runs (01:35 local, 2026-12-22).
- The branch was merged into `fix/all-protocols` on 2026-12-25. It is based on `9f89f6f8`, so `git diff main..fix/nippon-loader` includes unrelated reverse changes from later `main` commits; only `68574f73` is the Nippon work.

## Known issues, fixes tried, and next steps

- Tried and fixed: leading `@` stripped on read opens; watchdog feed disabling interrupts during the idle wait.
- No later regression run is recorded after the branch commit; multi-disk switching (Disk 1 Side B and Disk 2/3) has not been verified in the repository record.
- The branch needs rebasing onto current `main` before merge (PR #113 changed nearby files, but not these two hunks).
- Next: rebase, run Nippon through disk changes, and merge.

## Test media and references

- `/sd/loaders/nippon` (German adventure, Markt & Technik, 1987):
  - `Nippon (1987)(Markt & Technik)(de)(Disk 1 of 3 Side A)(Haupt)[cr MHI].d64`
  - `...Disk 1 of 3 Side B)(Karte).d64`
  - `...Disk 2 of 3 Side A)(Stdt1).d64`
  - `...Disk 2 of 3 Side B)(Stdt2).d64`
  - `...Disk 3 of 3 Side A)(Back1).d64`
  - `...Disk 3 of 3 Side B)(Back2).d64`
  - `...Disk 3 of 3 Side A).d64`
- sd2iec: `doc/nippon-loader.txt`, `src/fl-nippon.c`.
- Meatloaf notes: `AGENTS.md` entries on session loader ATN handling and the three loaders that clock on something other than CLK (Nippon uses ATN as protocol signal).
