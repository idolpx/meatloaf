# Sparkle

**Status:** Implemented for 1.0, 1.5, 2.0, 2.1 and 3.2 including the high-score saver, **not hardware-tested**. No fix branch exists. Test images are present under `/sd/loaders/sparkle` but no loader-loop session has run them yet.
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
  - 1-bit receive (`sparkleReadByte()`): CLK is the clock, ATN is data, MSB first, bit values inverted, 2 us sampling delay. Used for the random bundle number and the save payload. Called with interrupts off from the send/receive paths and with `timeoutMs` 90 s (or 0 for bundle 0) while the demo may still be running.
- **High-score saver:** bundle `0x7E` (SPK_SAVER_BUNDLE) followed by save file `0x7F` (SPK_SAVE_FILE); `sparkleHandleSave()` receives 256 bytes with `sparkleReadByte()` and writes the sector with `epyxWriteSector()`. 2.x sets `saveActive` after the saver bundle; 3.2 always allows it. This requires writable media and the sector-write hook.
- **Disk flip:** on a wrong disk or a new side, `sparkleInitDisk()` compares `nextId` (decoded DISKID) and the production ID, and waits with `waitForDiskChange()` (media generation counter, 10 ms yields) while the computer may have given up (ATN asserted). A random bundle `0xFF` ends the session; `0x80` with `nextId & 0x80` means no more disks.
- **Session boundaries:** `runSparkleLoader()` disables the ATN interrupt while it owns the bus, restores it, releases CLK/DATA, and calls `atnRequest()` if ATN is low. It needs the sector hooks (`IEC_SUPPORT_SECTOROPS` includes `IEC_FP_SPARKLE` in `IECConfig.h`), and an image with 1541 track geometry (track 18 BAM + directory sectors 17/18); anything else fails `sparkleInitDisk()` and is declined.

## Current state and history

- Ported from sd2iec's `fl-sparkle.c` in commit `ab1b9c96` ("implement demo loaders", 2026-08-24); the revision table, encodings, directory layouts and production quirks were transcribed from sd2iec and its `doc/sparkle.txt`.
- PR #113 (merged into `main` at `9ae1ecae`, 2026-12-24) added `IEC_FP_SPARKLE` to `IECBusHandler::getSupportedFastLoaders()` and `IECFileDevice::begin()` (commit `876562ea`), so the family is now enabled and the catch-all can start the loader. Before PR #113 it was detected/named but never started.
- PR #113 also made the shared `clockedWriteByte()` apply its timeout to both ATN edges, which Sparkle's 2-bit send relies on; and changed `*_SLEEP` dispatch to `dev->setActive(false)`.
- No `fix/sparkle-loader` branch, no changes to `sparkle.cpp` since the port, no hardware log.

## Known issues, fixes tried, and next steps

- **Not hardware-tested.** All behaviour above is code + sd2iec reference + build verification.
- **Start with 1.x then 2.x/3.x:** `/sd/loaders/sparkle` (2026-12-24 board listing) contains:
  - `OMG Got Balls!.d64` (the only known 1.0 production, reports note), `XXX+I [Lethargy].d64`, `5 Shades of Grey [Lethargy].d64`, `We Love To Party [Lethargy].d64`, `Wavemode [Lethargy].d64`, `Colors [Lethargy] 1.d64`, `2.d64`, `3.d64`, `GTC2021_The_Musicdisk.d64`, `Dear_Dylan_EXON.d64`, `MementoMori-GP-Disk1.d64`-`3.d64` (Memento Mori/reMETA plain layout + inverted bundle number), `Abstracto_Side1_FINAL.d64`, `Abstracto_Side2_FINAL.d64`, `3sira_by_arise_A.d64`-`C.d64`, `Propaganda36_Side1.d64`, `Propaganda36_Side2.d64` (Propaganda 30 quirk), `Aloft-Side1.d64`-`Side3.d64` (Aloft quirk, multi-side flip), `Sledge of displace - Santas - Side A.d64`-`Side D.d64`.
- Record the `M-E address[…] crc[…] - <name>` log line for each test to see which boot CRC is matched and whether the loader reports `sparkle 1x/2x/32`.
- **Potential code gaps to check on hardware:**
  - **Likely data-line bug:** `sparkleReadByte()` clocks on CLK and reads the data bit from `readPinDATA()`. sd2iec's 1-bit receive for Sparkle reads the data bit from **ATN** (`clocked_read_byte(IEC_BIT_CLOCK, IEC_BIT_ATN, ...)` in `fl-sparkle.c`, used for both the random bundle number and the high-score saver payload). The two users are the 2.x+ random bundle request and `sparkleHandleSave()`; if a test hangs waiting for a random bundle or saves corrupt data, check this line first.
  - `runSparkleLoader()` is reached only through the `IEC_FLV_NONE` catch-all under `#if defined(IEC_FP_ULTRABOOT)` (see above).
  - All timing loops (`sparkleSendBundle()`, `sparkleReadByte()`, `sparkleHandleSave()`) are in flash except the shared `clockedWriteByte()` in IRAM. `noInterrupts()` only masks up to level 3, so ESP32 level-4/5 interrupts (~4 us) and flash cache misses can disturb samples; the AGENTS timing note applies.
  - `sparkleHandleSave()` writes the test disk through `epyxWriteSector()`. Test on a copy of the image or a read-only mount.
  - Multi-side disks depend on `waitForDiskChange()` waking when the mounted medium changes; the test loop swaps disks via the console/Web UI, which bumps `mediaGeneration()`.
  - BAM/directory reads use `epyxReadSector()`; images whose `imageType()` is not a 1541/D41 geometry will be declined. No VDrive-specific write path is used.
- **No fixes attempted yet** beyond enabling the family via PR #113.

## Test media and references

- `/sd/loaders/sparkle`: files listed above (the 2026-12-24 board listing has 27 images).
- `docs/superpowers/specs/2026-08-23-fastloader-framework-design.md`
- `AGENTS.md`: 2026-08-23/24 fast loader notes (Sparkle bundles, encodings, production quirks, disk-change counter)
- sd2iec: `/tmp/sd2iec/doc/sparkle.txt` (revision list, protocols, sector layout, production list), `/tmp/sd2iec/src/fl-sparkle.c`, `/tmp/sd2iec/src/doscmd.c`
- Commits: `ab1b9c96` (porter), `876562ea` (PR #113 enable + clocked change), `9ae1ecae` (PR #113 merged into `main`)
