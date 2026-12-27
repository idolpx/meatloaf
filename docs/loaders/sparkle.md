# Sparkle

**Status:** Fixed on `fix/all-protocols` and hardware-tested on 2026-12-27 on an **original ESP32** (`lolin-d32-pro` + C64 Ultimate, PAL, stock Kernal): single-disk tests pass for 1.0, 1.5, 2.0, 2.0 pre-release, 2.1, 3.2, 3.3 and 3.4. The Aloft Side 1 → Side 2 disk flip is **not fully solved**: it worked only in a diagnostic build (2 s pause after the flip plus per-request logging), and the trimmed build ends the session about 100 ms after `sparkle: disk flip ready` (`why[rand]`). The high-score saver is rewritten to sd2iec order but is not hardware-tested. No fix branch exists.
**Family:** software session loader (boot revision recognised from the `M-E` command CRC; exact disk variant, encoding and production quirks read from the BAM sector) | **Source:** `lib/bus/iec/protocol/sparkle.cpp`, shared byte helper `protocol/clocked.cpp` | **Branch:** n/a

## Detection

Sparkle has **no row in the `M-W` CRC table and no handler-table row of its own**. It is reached through the catch-all `IEC_FLV_NONE` handler at `0x0205`/`0x0417` (the same catch-all used by Ultraboot and Spindle). `runSparkleLoader()` identifies the bootstrap from the `M-E` command bytes from index 5 to the end (`iecCrc16Update`, initial `0xFFFF`), checking both command length and CRC:

| Boot CRC | Command length | Family entered |
|---|---|---|
| `0x656F` | `0x23` | 1.0 |
| `0x36FE` | `0x28` | 1.5 |
| `0x1874` | `0x22` | 2.x |
| `0x6B82` | `0x28` | 3.2 |
| `0x8AD2` | `0x26` | 3.3 (handled in the 3.x path) |
| `0x284C` | `0x25` | 3.4 (handled in the 3.x path) |

The variant enum has five values: `IEC_FLV_SPARKLE_10` (59), `_15` (60), `_20` (61), `_21` (62), `_32` (63); names in `iecFastLoadName()` are `sparkle 10`, `sparkle 15`, `sparkle 20`, `sparkle 21`, `sparkle 32`. Then `sparkleInitDisk()` reads BAM sector 18/0 to choose the exact revision and byte encoding:

- For boot CRCs `0x6B82`/`0x8AD2`/`0x284C` (3.x): encoding is `SPK_ENC_21`; if `(bam[0xF9] & 0x7D) == 0x7D && bam[0xF6] != 0` it is `SPARKLE_21`, otherwise `SPARKLE_32`.
- Otherwise, switch on `bam[0xF9] & 0xC0`:
  - `0x00`: if `bam[0xF8] == (uint8_t)(0 - bam[0xF9])` then encoding is none; `bam[0xF8] != 0` gives 1.5, `0` gives 1.0 (with default interleaves 4/3/3/3). Otherwise variant = 2.0, encoding = `SPK_ENC_20` when `(bam[0xFE] & 0xC0) == 0xC0`, else `SPK_ENC_21FF`.
  - `0x80`: variant 2.0, `SPK_ENC_21`.
  - `0x40`: variant 2.1, `SPK_ENC_21`.
  - anything else: fail and decline.
- BAM parameter offsets are revision-specific (`s_spkParams[]`):

| Variant | DISKID | NEXTID | SAVER | IL0R | IL1R | IL2R | IL3R | PRODID |
|---|---|---|---|---|---|---|---|---|
| 1.0 | `0xFF` | `0xFD` | - | - | - | - | - | - |
| 1.5 | `0xFF` | `0xFD` | - | `0xF8` | `0xFA` | `0xFB` | `0xFC` | - |
| 2.0 | `0xFF` | `0xFE` | `0xF4` | `0xF9` | `0xFB` | `0xFC` | `0xFD` | `0xF1` |
| 2.1 | `0xFF` | `0xFB` | `0xF9` | `0xFA` | `0xFC` | `0xFD` | `0xFE` | `0xF6` |
| 3.2 | `0xFF` | `0xFB` | - | `0xFA` | `0xFC` | `0xFD` | `0xFE` | `0xF7` |

("`-`" means the revision has no such field and `sparkleParam()` returns 0.)

- **Production IDs** (3 bytes, compared without decoding): Median `BD E2 0A` and Median Final `BD 8C D3` set `hasSkew`; Propaganda 30 `92 D2 6F` sets `hasNsreset`; Aloft `81 6F 7C` sets `fullSubsct`. An older plain directory layout (2.0 pre-releases such as Memento Mori and reMETA) is detected while loading the directory: if `sparkleDecode(dirBuf[1]) == 0 && sparkleDecode(dirBuf[2]) == 21`, the directory is not reversed and **the bundle number is inverted** (`bundleInv`); otherwise the directory is reversed.
- **Catch-all guard note:** the `case IEC_FLV_NONE` block in `turbodisk.cpp` that calls `runSparkleLoader()` is wrapped in `#if defined(IEC_FP_ULTRABOOT)`, so disabling Ultraboot also compiles out Sparkle (and Spindle) catch-all attempts.

## Protocol and implementation

Sparkle sends **bundles**. Revision 1.x transfers a fixed sequence of bundles starting at sector 1 of track 1 and counts them down in `BAM[0xFE]`; 2.x+ supports random access for up to 128 bundles through a custom directory in sectors 17 and 18 of track 18 (`SPK_INIT_TRACK=18`, `SPK_DIR_START=17`; directory index = `bundle >> 6`, entry = `(bundle & 0x3F) * 4` bytes: track, sector, sector count, block pointer). A set `0x40` bit in the entry's track byte on 3.2+ marks the save plugin; the loader assumes it is the high-score saver.

- **Disk layout:** sectors are used whole (256 bytes, no CBM link bytes). Bundle data is contiguous; the number of sectors in the bundle is stored in the first block — offset `0xFF` for 1.0, offset `0x01` for earlier revisions and offset `0xFF` again for 3.2+ (the loader clears that byte before sending and, when a block pointer is present, rewrites the block pointer into the opposite offset). The directory track is skipped during sequential traversal.
- **Sector walk** (`sparkleAdvanceSector()`, `sparkleIterateSector()`, `sparkleTrackChanged()`): tracks 1-17 have 21 sectors, 18-24 have 19, 25-30 have 18, 31+ have 17. Interleave values are stored as two's-complement bytes in the BAM and selected per track range. Tracks below 18 correct the sector by one on wrap; Aloft applies that correction on every track. Median/Median Final apply a skew of 2 (and 19 has an extra -8 adjustment); Propaganda 30 resets to sector 0 on a track change. A per-sector used bitmap prevents re-sending a sector.
- **Encoding** (`sparkleDecode()`): 1.x is plain. 2.x+ use one of three encodings: `SPK_ENC_20` (low-nibble rule then high-nibble rule), `SPK_ENC_21` (`sparkleDecodeLow(v) ^ 0x70`), `SPK_ENC_21FF` (`sparkleDecodeLow(v) ^ 0xF0`). BAM parameters and directory sectors are stored pre-encoded, so the loader decodes them after reading; the reversed 2.x directory layout swaps the two halves `[0..0x80]` and `[j..0]` while decoding.
- **Byte protocols:**
  - 2-bit send for payload: identical for all revisions — ATN is the clock, CLK and DATA are the data lines; starts on a negative ATN edge, ends on a positive one (pairs b0/b1 ... b6/b7). Implemented with `clockedWriteByte(m_buffer[i], 1000)` from `protocol/clocked.cpp` (`RAMFUNC`, IRAM; commit `876562ea` added timeouts on both ATN edges).
  - 1-bit receive (`sparkleReadByte()`): CLK is the clock, **ATN is data** (sd2iec reads `IEC_BIT_ATN`), MSB first, bit values inverted, 2 us sampling delay. Used for the random bundle number and the save payload; called with interrupts off, with `timeoutMs` 90 s. The first version read DATA instead of ATN, so every random request decoded wrong.
- **High-score saver:** bundle `0x7E` (SPK_SAVER_BUNDLE) followed by save file `0x7F` (SPK_SAVE_FILE); `sparkleHandleSave()` acknowledges on DATA, receives 256 bytes with `sparkleReadByte()` (in reverse order below 3.2, forward from 3.2, as sd2iec's `handle_save` does) and writes the sector with `epyxWriteSector()`. 2.x sets `saveActive` after the saver bundle; 3.2 always allows it. This requires writable media and the sector-write hook. Not hardware-tested.
- **Bundle end:** `sparkleSendBundle()` ends with `fastWaitATN(LOW, 0)`, waiting for the computer's next request (ATN low). The first version waited for ATN HIGH, which returned at once and ran the next exchange while the computer was still busy.
- **Disk flip:** on a wrong disk or a new side, `sparkleInitDisk()` compares `nextId` (decoded DISKID) and the production ID, and waits with `waitForDiskChange()` (media generation counter, 10 ms yields) while the computer may have given up (ATN asserted). A random bundle `0xFF` ends the session; `0x80` with `nextId & 0x80` means no more disks. Two waits are needed for a real swap:
  - A directory (the `/` step of a mount) has no medium to read. A failed BAM read keeps the wait loop going instead of ending the session.
  - After the new image is mounted, the computer is busy for about two seconds and ignores a handshake given earlier. On hardware, a first random read after the swap timed out (`bundle 0x01` never arrived, even with a 90 s timeout) or ended at once because the RESET line read low, and a read with interrupts off for more than the 800 ms interrupt-watchdog limit rebooted the board. `sparkleInitDisk()` therefore waits 2 s after the image is mounted before it returns (`sparkle: disk flip ready`), and the flip then works without any test-side pause. Measured: with a 2 s pause the host answered the ack in about 4 ms; with 100 ms the handshake still completed about 0.6 s after the ack; with no pause it never completed.
  - The loop top treats an ATN release while it waits for the computer to release DATA as "not a request yet" (back to waiting for ATN low) instead of the end of the session, because the computer can let go of the bus for a moment before it asks for the next bundle.
  - Before acknowledging a random request the drive now checks for about 40 us that ATN is still low, DATA high and CLK low. The computer leaves the lines in that state for a moment while it finishes clocking out a byte; an ack given in that moment was missed (the 2nd random request of Aloft Side 1 timed out after 90 s on hardware when the check was not there).
- **Shared disk-change signal:** the flip wakes on `mediaGeneration` in `iecDrive::set_cwd()` (`lib/device/iec/drive.cpp`). The counter is now bumped only after `m_cwd` points at the new medium (and on a same-path `cd`, which reloads the image), not on the way through the directory. Before, a waiter could wake and read the old image or a directory, and the flip read the wrong BAM.
- **Session boundaries:** `runSparkleLoader()` disables the ATN interrupt while it owns the bus, restores it, releases CLK/DATA, and calls `atnRequest()` if ATN is low. It needs the sector hooks (`IEC_SUPPORT_SECTOROPS` includes `IEC_FP_SPARKLE` in `IECConfig.h`), and an image with 1541 track geometry (track 18 BAM + directory sectors 17/18); anything else fails `sparkleInitDisk()` and is declined.

## Current state and history

### Hardware verification on `fix/all-protocols` (2026-12-27)

Hardware: `lolin-d32-pro` (original ESP32) + C64 Ultimate, PAL, stock C64 Kernal, Meatloaf drives 9, 10, 16, 29 and 30 slept. Images under `/sd/loaders/sparkle`.

- **Single-disk runs** with the fixed `sparkle.cpp` (build before the random-request stability check) passed for 1.0, 1.5, 2.0, 2.0 pre-release, 2.1, 3.2, 3.3 and 3.4 (test images: *OMG Got Balls!*, *Wavemode*, *We Love To Party*, *5 Shades of Grey*, *XXX+I*, *Colors*, *Memento Mori*, *Aloft* Side 1). Logs and screenshots: `/tmp/runs/sparkle_*_fix1.*`, `/tmp/runs/sparkle_aloft1_fix1.*`.
- **Aloft Side 1 → Side 2 flip** (3.4, `variant[63] enc[2]`, random request `0x81` → `nextId[02]`): the drive logs `sparkle: disk flip wait nextId[02]`, `sparkle: disk changed, id[02]`, `sparkle: disk flip ready`. In the diagnostic build (2 s pause after the flip ready log, debug print at the loop top) the next request byte `0x01` arrived and bundles `T01..T20` were sent; Side 2's graphics loaded (`/tmp/runs/sparkle_aloft_diag2_end.png`, the Remender picture). The test-side flips were done with the console `cd` to the next image.
- **Trimmed build (`final6`, firmware `20261227.06`):** the flip does not complete. The session ends 100 ms after `sparkle: disk flip ready` with `sparkle: end ... why[rand]`: `sparkleReadByte()` returns false, and the only fast-false path is `!isResetPinIdle()`, so the RESET line reads low about 100 ms after the drive pulls DATA low to acknowledge the request. A 2 s monitor over the pins before the ack showed no line changes (RESET 1, ATN 0, CLK 0, DATA 1). With a read timeout of 2 s and interrupts off, the board's 800 ms interrupt watchdog rebooted the drive (`final5`): the computer did not answer the ack within that time. In `diag4` (100 ms settle) the computer answered the ack after about 0.6 s, the same 41 bundles were sent, but the screen stayed black. See `/tmp/runs/sparkle_aloft_final2..6.*` and `/tmp/runs/sparkle_aloft_diag2..5.*`.
- **No settle, timeout 0 or 90 s:** the flip stalls; the first random read after `disk flip ready` never gets a byte (`/tmp/runs/sparkle_aloft_diag3.log`, `/tmp/runs/sparkle_aloft_diag5.log`: `diag rand fail t[90039]`).
- **Not tested:** the high-score saver on a writable image, Side 2 → Side 3, and 1.x multi-disk flips.

### History

- Ported from sd2iec's `fl-sparkle.c` in commit `ab1b9c96` ("implement demo loaders", 2026-08-24); the revision table, encodings, directory layouts and production quirks were transcribed from sd2iec and its `doc/sparkle.txt`.
- PR #113 (merged into `main` at `9ae1ecae`, 2026-12-24) added `IEC_FP_SPARKLE` to `IECBusHandler::getSupportedFastLoaders()` and `IECFileDevice::begin()` (commit `876562ea`), so the family is now enabled and the catch-all can start the loader. Before PR #113 it was detected/named but never started.
- PR #113 also made the shared `clockedWriteByte()` apply its timeout to both ATN edges, which Sparkle's 2-bit send relies on; and changed `*_SLEEP` dispatch to `dev->setActive(false)`.
- No `fix/sparkle-loader` branch. The 2026-12-27 fixes on `fix/all-protocols` (commit `d42819e6`) are the first changes to `sparkle.cpp` since the port; they also include the shared `drive.cpp` disk-change signal fix and the Bitfire flip-wait change.

## Known issues, fixes tried, and next steps

- **Fixed on 2026-12-27:** 1-bit read from ATN (was DATA), bundle end waits ATN low (was high), saver in sd2iec order, flip wait through an unreadable directory, 2 s settle after a flip, a ~40 us random-request stability check (without it the 2nd random request of Side 1 timed out after 90 s, `/tmp/runs/sparkle_aloft_final.log`), an ATN release while waiting for DATA no longer ends the session, and the shared `set_cwd()` media-generation bump after the new medium is in place.
- **Open (flip):** the trimmed build ends 100 ms after `disk flip ready` (see Hardware verification). Next: find why the computer answers the ack after 0.6 s in one build and not at all in another, and whether the RESET line really goes low or `isResetPinIdle()` misfires. Do not hold interrupts off longer than the 800 ms interrupt-watchdog limit while waiting for the computer (`sparkleReadByte()` waits with interrupts off and has no watchdog feed).
- **Next (general):** test the high-score saver on a writable copy, Side 2 → Side 3 and a 1.x multi-disk flip (e.g. Memento Mori Disk 1-3), and record the revision/encoding for the other `/sd/loaders/sparkle` productions.
- **Known limits:**
  - `runSparkleLoader()` is reached only through the `IEC_FLV_NONE` catch-all under `#if defined(IEC_FP_ULTRABOOT)` (see above).
  - All timing loops (`sparkleSendBundle()`, `sparkleReadByte()`, `sparkleHandleSave()`) are in flash except the shared `clockedWriteByte()` in IRAM. `noInterrupts()` only masks up to level 3, so ESP32 level-4/5 interrupts (~4 us) and flash cache misses can disturb samples; the AGENTS timing note applies. No transfer errors were seen in the tests above.
  - `sparkleHandleSave()` writes the test disk through `epyxWriteSector()`. Test on a copy of the image or a read-only mount.
  - BAM/directory reads use `epyxReadSector()`; images whose `imageType()` is not a 1541/D41 geometry will be declined.

## Test media and references

- `/sd/loaders/sparkle`: files listed above (the 2026-12-24 board listing has 27 images).
- `docs/superpowers/specs/2026-08-23-fastloader-framework-design.md`
- `AGENTS.md`: 2026-08-23/24 fast loader notes (Sparkle bundles, encodings, production quirks, disk-change counter)
- sd2iec: `/tmp/sd2iec/doc/sparkle.txt` (revision list, protocols, sector layout, production list), `/tmp/sd2iec/src/fl-sparkle.c`, `/tmp/sd2iec/src/doscmd.c`
- Commits: `ab1b9c96` (porter), `876562ea` (PR #113 enable + clocked change), `9ae1ecae` (PR #113 merged into `main`); 2026-12-27 fixes on `fix/all-protocols`.
- Test scripts used: `/tmp/loader_test.py` (single disk), `/tmp/sparkle_multi.py` (disk flip).
