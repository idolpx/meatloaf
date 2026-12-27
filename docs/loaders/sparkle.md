# Sparkle

**Status:** Fixed on `fix/all-protocols` and hardware-tested on 2026-12-27 on an **original ESP32** (`lolin-d32-pro` + C64 Ultimate, PAL, stock Kernal): single-disk tests pass for 1.0, 1.5, 2.0, 2.0 pre-release, 2.1, 3.2, 3.3 and 3.4; the Aloft Side 1 → Side 2 and Side 2 → Side 3 flips, the Memento Mori Disk 1 → Disk 2 flip and the Gamertro Side 1 → Side 2 flip (genuine 1.5) work (the next disk loads and runs); and the high-score saver writes on a writable copy of Propaganda #36 Side 2 (bookmark saves with SHIFT+B; original image unchanged). No fix branch exists.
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
  - 1-bit receive (`sparkleReadByte()`): CLK is the clock, **ATN is data** (sd2iec reads `IEC_BIT_ATN`), MSB first, bit values inverted, 2 us sampling delay. Used for the random bundle number and the save payload; called with interrupts off. `timeoutMs` is in milliseconds (90 = 90 ms); the first request after an init or a disk flip (`bundle == 0`) has no timeout, as in sd2iec, because the computer can take much longer than 90 ms to answer the ack. While the wait is quiet (no CLK edge for 2 ms) the routine briefly enables interrupts to feed the interrupt watchdog, so a long wait cannot reboot the board. The first version read DATA instead of ATN, so every random request decoded wrong.
- **High-score saver:** bundle `0x7E` (SPK_SAVER_BUNDLE) followed by save file `0x7F` (SPK_SAVE_FILE); `sparkleHandleSave()` acknowledges on DATA, receives 256 bytes with `sparkleReadByte()` (in reverse order below 3.2, forward from 3.2, as sd2iec's `handle_save` does) and writes the sector with `epyxWriteSector()`. 2.x sets `saveActive` after the saver bundle; 3.2 always allows it. This requires writable media and the sector-write hook. Hardware-tested on 2026-12-27 with Propaganda #36 Side 2 on a writable copy: SHIFT+B bookmark saves wrote two-byte changes to the save sector at track 40 sector 9 on the copy and left the original image unchanged. The favourite-tune save (SHIFT+T) is not verified (no image write was seen after selecting tune 2).
- **Bundle end:** `sparkleSendBundle()` ends with `fastWaitATN(LOW, 0)`, waiting for the computer's next request (ATN low). The first version waited for ATN HIGH, which returned at once and ran the next exchange while the computer was still busy.
- **Disk flip:** on a wrong disk or a new side, `sparkleInitDisk()` compares `nextId` (decoded DISKID) and the production ID, and waits with `waitForDiskChange()` (media generation counter, 10 ms yields) while the computer may have given up (ATN asserted). A random bundle `0xFF` ends the session; `0x80` with `nextId & 0x80` means no more disks. A real swap needs these details:
  - A directory (the `/` step of a mount) has no medium to read. A failed BAM read keeps the wait loop going instead of ending the session.
  - After the new image is mounted, the computer answers the drive's ack slowly: measured about 0.6 s after a 100 ms settle, and about 4 ms after a 2 s pause. `sparkleReadByte()` used to have a 90 ms timeout here (line `sparkleReadByte(bundle, 90)` in `d42819e6`; sd2iec has `bundle != 0 ? 90 : 0`), so the session ended 100 ms after `sparkle: disk flip ready` with `why[rand]`. A read with interrupts off for more than the 800 ms interrupt-watchdog limit also rebooted the board (`final5`). The first request (`bundle == 0`) now has no timeout and the read feeds the interrupt watchdog while it waits, so the computer's answer is accepted however late it comes.
  - `sparkleInitDisk()` waits 2 s after the image is mounted before it returns (`sparkle: disk flip ready`), so the computer has reached its request before the handshake is given.
  - The loop top treats an ATN release while it waits for the computer to release DATA as "not a request yet" (back to waiting for ATN low) instead of the end of the session, because the computer can let go of the bus for a moment before it asks for the next bundle.
  - Before acknowledging a random request the drive checks for about 40 us that ATN is still low, DATA high and CLK low. The computer leaves the lines in that state for a moment while it finishes clocking out a byte; an ack given in that moment was missed (the 2nd random request of Aloft Side 1 timed out after 90 ms on hardware when the check was not there).
- **Shared disk-change signal:** the flip wakes on `mediaGeneration` in `iecDrive::set_cwd()` (`lib/device/iec/drive.cpp`). The counter is now bumped only after `m_cwd` points at the new medium (and on a same-path `cd`, which reloads the image), not on the way through the directory. Before, a waiter could wake and read the old image or a directory, and the flip read the wrong BAM.
- **Session boundaries:** `runSparkleLoader()` disables the ATN interrupt while it owns the bus, restores it, releases CLK/DATA, and calls `atnRequest()` if ATN is low. It needs the sector hooks (`IEC_SUPPORT_SECTOROPS` includes `IEC_FP_SPARKLE` in `IECConfig.h`), and an image with 1541 track geometry (track 18 BAM + directory sectors 17/18); anything else fails `sparkleInitDisk()` and is declined.

## Current state and history

### Hardware verification on `fix/all-protocols` (2026-12-27)

Hardware: `lolin-d32-pro` (original ESP32) + C64 Ultimate, PAL, stock C64 Kernal, Meatloaf drives 9, 10, 16, 29 and 30 slept. Images under `/sd/loaders/sparkle`. The saver run used the C64 Ultimate REU settings `RAM Expansion Unit = Enabled` and `REU Size = 2 MB` (after a full U64 reboot).

- **Single-disk runs** with the fixed `sparkle.cpp` (build before the random-request stability check) passed for 1.0, 1.5, 2.0, 2.0 pre-release, 2.1, 3.2, 3.3 and 3.4 (test images: *OMG Got Balls!*, *Wavemode*, *We Love To Party*, *5 Shades of Grey*, *XXX+I*, *Colors*, *Memento Mori*, *Aloft* Side 1). Logs and screenshots: `/tmp/runs/sparkle_*_fix1.*`, `/tmp/runs/sparkle_aloft1_fix1.*`.
- **Aloft Side 1 → Side 2 flip** (3.4, `variant[63] enc[2]`, random request `0x81` → `nextId[02]`): the drive logs `sparkle: disk flip wait nextId[02]`, `sparkle: disk changed, id[02]`, `sparkle: disk flip ready`. Side 1 runs to the flip; after the console `cd` to `Aloft-Side2.d64` the session stays alive, Side 2's picture loads and runs, and the session ends with `why[reset]` only when the test script resets the C64 (`/tmp/runs/sparkle_aloft_fix2.*`: `sparkle: end ... why[reset]` at 268.8 s, end screenshot `sparkle_aloft_fix2_end.png`). The test-side flips were done with the console `cd` to the next image.
- **Earlier failing builds (for history):** with the 90 ms timeout for the first post-flip request (`final6`, firmware `20261227.06`) the session ended 100 ms after `sparkle: disk flip ready` with `why[rand]`; a diagnostic build with the flip working showed the computer answers the ack about 0.6 s after a 100 ms settle (`diag4`) or about 4 ms after a 2 s pause (`diag2`); a build with a 2 s read timeout and no watchdog feed rebooted the board (`final5`). See `/tmp/runs/sparkle_aloft_final2..6.*` and `/tmp/runs/sparkle_aloft_diag2..5.*`.
- **Aloft Side 2 → Side 3 flip** (3.4, `variant[63] enc[2]`, `nextId[04]`): the drive logs `sparkle: disk flip wait nextId[04]` (164.0 s), `sparkle: disk changed, id[04]` (164.4 s) and `sparkle: disk flip ready` (166.4 s) after the console `cd` to `Aloft-Side3.d64`. Side 3's picture loads and runs; the session ends with `sparkle: end variant[63] enc[2] nextId[FF] why[reset]` at 196.8 s (`/tmp/runs/sparkle_aloft_s23.*`, end screenshot `sparkle_aloft_s23_end.png`).
- **Memento Mori Disk 1 → Disk 2 flip** (2.0 pre-release, `variant[61] enc[1]`, `nextId[02]`): the drive logs `sparkle: disk flip wait nextId[02]` (158.0 s), `sparkle: disk changed, id[02]` (159.3 s) and `sparkle: disk flip ready` (161.3 s) after the console `cd` to `MementoMori-GP-Disk2.d64`. Disk 2 runs; the session ends with `sparkle: end variant[61] enc[1] nextId[03] why[reset]` at 191.5 s (`/tmp/runs/sparkle_memento_d12.*`, end screenshot `sparkle_memento_d12_end.png`).
- **High-score saver (Propaganda #36 Side 2 copy):** Side 1 ran and flipped to a fresh copy `/sd/spk_wr/p36s2_fin.d64` (196608 bytes, md5 matched the original before the run). The logs show `sparkle: disk flip wait nextId[02]` (101.6 s), `sparkle: disk changed, id[02]` (102.1 s), `sparkle: disk flip ready` (104.1 s) and `sparkle: end variant[63] enc[2] nextId[FF] why[reset]` (191.3 s). The navigation page was detected 29.3 s after flip ready (a navigation-page-size screenshot was already present at 24.3 s); cursor-right page turns worked. SHIFT+B on the second navigation page changed bytes 11/12 of track 40 sector 9 (`00 01` → `01 00`); after another cursor-right press, SHIFT+B changed bytes 9/10 (`00 00` → `01 0A`). After selecting tune 2 the header showed `♪2` (`_end.png`); SHIFT+T made no further image change. The original `/sd/loaders/sparkle/Propaganda36_Side2.d64` was unchanged at the end. Logs and screenshots: `/tmp/runs/sparkle_prop_saver.*`, `_nav.png`, `_page2.png`, `_saved1.png`, `_saved2.png`, `_tune2.png`, `_savedt.png`, `_end.png`.
- **Gamertro Disk 1 → Disk 2 (Side 1 → Side 2) flip** (genuine 1.5, `variant[60] enc[0]`, `nextId[02]`): *Gamertro* by Lethargy (2020), a two-side release, downloaded from c64.ch (`Lethargy-GAMERTRO.zip`, CSDb release 195843). Images on the board: `/sd/loaders/sparkle/Gamertro-Side1.d64` (md5 `0398a4a6be912f208e28b73675745bad`) and `Gamertro-Side2.d64` (md5 `8429af36fc528fbc2ca651f22bb63fa2`). Side 1 BAM params: `id[01]`, `nextId[02]`, bundle count 18 (`0x12`), interleave 4/3/3/3 (`f8=FC`, `f9=04`); Side 2: `id[02]`, `nextId[00]`, bundle count 12 (`0x0C`). The drive logs `sparkle: disk flip wait nextId[02]` (274.2 s; 236 s after RUN), `sparkle: disk changed, id[02]` (276.2 s) and `sparkle: disk flip ready` (278.2 s) after the console `cd` to Side 2. Side 2's mascot and subsequent demo screens run after the flip; the loader sends all 12 Side 2 bundles and ends naturally with `sparkle: end variant[60] enc[0] nextId[00] why[zero]` at 370.4 s (92 s after flip ready), and the script reset only after that. A Side 1-only control run stayed in the flip wait with Side 1's `GAMERTRO` scroll on screen and ended `why[init]` on reset; a Side 2-only run showed the same Side 2 content and ended `why[zero]`. Logs and screenshots: `/tmp/runs/sparkle_gamertro_flip2.*` (`_preflip.png`, `_post_01.png`-`_post_17.png`, `_end.png`), `/tmp/runs/sparkle_gamertro_d12.*`; control runs `/tmp/runs/sparkle_gamertro_s1.*` and `/tmp/runs/sparkle_gamertro_s2.*`.
- **Not tested:** a 1.0 multi-disk flip (the tested 1.x multi-disk image is 1.5), and the favourite-tune saver path (SHIFT+T).

### History

- Ported from sd2iec's `fl-sparkle.c` in commit `ab1b9c96` ("implement demo loaders", 2026-08-24); the revision table, encodings, directory layouts and production quirks were transcribed from sd2iec and its `doc/sparkle.txt`.
- PR #113 (merged into `main` at `9ae1ecae`, 2026-12-24) added `IEC_FP_SPARKLE` to `IECBusHandler::getSupportedFastLoaders()` and `IECFileDevice::begin()` (commit `876562ea`), so the family is now enabled and the catch-all can start the loader. Before PR #113 it was detected/named but never started.
- PR #113 also made the shared `clockedWriteByte()` apply its timeout to both ATN edges, which Sparkle's 2-bit send relies on; and changed `*_SLEEP` dispatch to `dev->setActive(false)`.
- No `fix/sparkle-loader` branch. The 2026-12-27 fixes on `fix/all-protocols` (commit `d42819e6`) are the first changes to `sparkle.cpp` since the port; they also include the shared `drive.cpp` disk-change signal fix and the Bitfire flip-wait change.

## Known issues, fixes tried, and next steps

- **Fixed on 2026-12-27:** 1-bit read from ATN (was DATA), bundle end waits ATN low (was high), saver in sd2iec order, flip wait through an unreadable directory, 2 s settle after a flip, a ~40 us random-request stability check (without it the 2nd random request of Side 1 timed out after 90 ms, `/tmp/runs/sparkle_aloft_final.log`), an ATN release while waiting for DATA no longer ends the session, and the shared `set_cwd()` media-generation bump after the new medium is in place.
- **Fixed (flip read):** the first request after a flip (`bundle == 0`) now has no timeout, as in sd2iec, and `sparkleReadByte()` feeds the interrupt watchdog when the wait is quiet for more than 2 ms. Before, `sparkleReadByte(bundle, 90)` aborted after 90 ms (the computer answers the ack about 0.6 s after a 100 ms settle), and a longer wait with interrupts off rebooted the board at the 800 ms interrupt watchdog. Verified on hardware (see above).
- **Next (general):** test a 1.0 multi-disk flip if a genuine 1.0 multi-disk image is available, verify the favourite-tune saver (SHIFT+T) if a save can be observed, and record the revision/encoding for the other `/sd/loaders/sparkle` productions.
- **Known limits:**
  - `runSparkleLoader()` is reached only through the `IEC_FLV_NONE` catch-all under `#if defined(IEC_FP_ULTRABOOT)` (see above).
  - All timing loops (`sparkleSendBundle()`, `sparkleReadByte()`, `sparkleHandleSave()`) are in flash except the shared `clockedWriteByte()` in IRAM. `noInterrupts()` only masks up to level 3, so ESP32 level-4/5 interrupts (~4 us) and flash cache misses can disturb samples; the AGENTS timing note applies. No transfer errors were seen in the tests above.
  - `sparkleHandleSave()` writes the test disk through `epyxWriteSector()`. Test on a copy of the image or a read-only mount.
  - BAM/directory reads use `epyxReadSector()`; images whose `imageType()` is not a 1541/D41 geometry will be declined.

## Test media and references

- `/sd/loaders/sparkle`: files listed above plus `Gamertro-Side1.d64` and `Gamertro-Side2.d64` (from *Gamertro* by Lethargy, c64.ch `Lethargy-GAMERTRO.zip`). The 2026-12-24 board listing had 27 images.
- `docs/superpowers/specs/2026-08-23-fastloader-framework-design.md`
- `AGENTS.md`: 2026-08-23/24 fast loader notes (Sparkle bundles, encodings, production quirks, disk-change counter)
- sd2iec: `/tmp/sd2iec/doc/sparkle.txt` (revision list, protocols, sector layout, production list), `/tmp/sd2iec/src/fl-sparkle.c`, `/tmp/sd2iec/src/doscmd.c`
- Commits: `ab1b9c96` (porter), `876562ea` (PR #113 enable + clocked change), `9ae1ecae` (PR #113 merged into `main`); 2026-12-27 fixes on `fix/all-protocols`.
- Test scripts used: `/tmp/loader_test.py` (single disk), `/tmp/sparkle_multi.py` (disk flip), `/tmp/sparkle_gamertro_flip.py` (dense post-flip screenshots).
