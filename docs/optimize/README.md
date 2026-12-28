# Optimization summary

Status: 2026-12-28. Reference board: `freenove-esp32-s3-wroom-1` (10,485,760 B Flash,
327,680 B RAM). All numbers are from release builds with `build_type = release` and
`--disable-auto-clean`.

The work has two parts:

- **Layer cleanups** on strings, encoding, text, parsers and IEC code. They are on the
  `phase3-size-cleanup` line (17 commits after `5a1022b0`, ending at `8d7c217d`) and cut
  the design baseline from 4,741,097 B to 4,642,261 B of Flash.
- **Thirty-three optimization branches**. Each of the first twenty-three (the table
  below) was developed on its own `opt/<name>` branch and is applied on local `main`.
  Ten were measured against a fresh build
  of `8d7c217d`; libnfs, libsmb2 and zlib were measured against the layer work rebased
  onto `main` (which has newer changes after `8d7c217d`); afpfs-ng, bzip2, central-os,
  esp_littlefs, fsplib, led_strip, liblzma, lz4, monocypher and sqlite3 were measured
  against a fresh build of the layer tip with the current `platformio.ini` (parent
  4,724,125 B Flash and 104,300 B RAM for the component branches; 4,724,389 B Flash and
  104,300 B RAM for central-os). Each was measured on its own release build. Detail files
  are in this folder. The 29 earlier applied branches branch from the layer tip
  `d180e8f9` on `main` (23 branches) or from current `main` (`dadfa9dd`, six newer
  branches: `opt/nlohmann`, `opt/hagl`, `opt/hagl_esp_mipi`, `opt/libiscsi`,
  `opt/retropixels` and `opt/esp32-I2Cbus`). Four newer branches on current `main`
  (`51678acb`) are now applied on `main` (commits `39945fee`, `e3d00f06`, `9ca75e46`
  and `60271cd7`): `opt/lzma`, `opt/openai`, `opt/st7789` and `opt/tjpgd3`; none of
  their code is linked in the reference image. The two placeholder branches
  `opt/ArduinoJson` and `opt/hagl_hal` stay empty at `d180e8f9`.

## Overall result

| Milestone | Commit | Flash (B) | Delta (B) | RAM (B) |
| --- | --- | ---: | ---: | ---: |
| Design baseline (2026-12-23) | - | 4,741,097 | - | 102,892 |
| Phase 1 end: strings and encoding | `b549cea5` | 4,735,849 | −5,248 | 102,884 |
| Phase 2 end snapshot: text and CRC-32 | `ea59f159` | 4,646,117 | −89,732 | 102,884 |
| Console SQL cut (fresh build) | `5a1022b0` | 4,645,333 | −784 | 102,884 |
| Phase 3 end: hot paths (review cut) | `5e36d382` | 4,642,833 | −2,500 | 102,884 |
| Layer 6 end: IEC and fast-loader | `8d7c217d` | 4,642,261 | −572 | 102,884 |
| **Layer work total** | `8d7c217d` | **4,642,261** | **−98,836** | **102,884** |
| Optimization branches, sum of deltas | twenty-three branches | - | **−433,756** | - |
| **Combined release build on `main`, 23 branches** (2026-12-28) | first 23 branches | **4,280,933** | **−460,164** | **102,124** |

- Layer work: Flash 4,741,097 → 4,642,261 B (−98,836 B, −2.1 %); RAM 102,892 → 102,884 B
  (−8 B). `.iram0.text` stays at 120,819 B; `.dram0.data` (55,676 B) and `.dram0.bss`
  (47,208 B) are unchanged.
- Optimization branches: the twenty-three measured deltas add up to −433,756 B
  (423.6 KiB). Layer work plus this sum is −532,592 B (520.1 KiB) from the design baseline
  (−11.2 %). This is an arithmetic estimate only because the branches were measured
  separately; branch deltas are not additive. libnfs, libsmb2, zlib and the ten branches
  measured on the layer tip use newer bases than the ten older branches.
- Rebuilds of the same tree can move the total by hundreds of bytes (about 1.6 KB in the
  zstd rebuild) because of link-order drift. Treat small deltas as approximate.
- The layer work and the first 23 optimization branches are applied on local `main`. A
  combined release build on `main` with those 23 branches (and `pre:os_optimize.py` added
  to local `platformio.ini`) passed:
  Flash 4,280,933 B (−460,164 B, −9.7 % from the design baseline) and RAM 102,124 B
  (−768 B), with 35 warnings, the same as the pre-branch build. This is 72,428 B larger
  than the arithmetic sum because the branch deltas are not additive. `.iram0.text` stays
  122,471 B and all 951 IRAM symbol entries are unchanged. No runtime test was run on the
  combined image. A second clean build of the same tree gave 4,279,453 B Flash and
  102,116 B RAM, so treat small differences as link-order drift. The later applied
  branches and the latest clean rebuild totals are in the sections below.

## Layer cleanups

| Phase | Scope | End commit | Flash end (B) | Delta (B) |
| --- | --- | --- | ---: | ---: |
| 1 | strings and encoding, shared base64, SHA-1, ROM MD5 | `b549cea5` | 4,735,849 | −5,248 |
| 2 | nlohmann assert text, console SQL, ROM CRC-32 | `5a1022b0` | 4,645,333 | −90,516 |
| 3 | `mstr` helpers, URL parser, path and stream open hot paths | `5e36d382` | 4,642,833 | −2,500 |
| 4 (layer 6) | IEC open/directory formatting, fast-loader tables and helpers | `8d7c217d` | 4,642,261 | −572 |
| **Total** | | `8d7c217d` | **4,642,261** | **−98,836** |

Phase 2 is the `ea59f159` snapshot (4,646,117 B, −89,732 B) plus the console SQL cut at
`5a1022b0` (4,645,333 B on the fresh phase 3 baseline build, −784 B).

- **Phase 1, strings and encoding (`3cc8e322` → `b549cea5`).** `mstr::toHex` builds its
  result directly; `mstr::urlEncode` and `urlDecode` drop `stringstream` and temp buffers;
  duplicate `toLower`/`trim` helpers are merged into `mstr`; string helpers take
  `const&`; ws and adb use the shared base64 encoder; ws SHA-1 uses mbedtls on the device;
  the config hash and `Hash` use ESP ROM MD5.
- **Phase 2, text and CRC-32 (`5a1022b0`).** nlohmann `JSON_ASSERT` aborts without the
  `__PRETTY_FUNCTION__` assert text, removing about 81 KB of assert strings from
  `.flash.rodata`; repeated SQL fragments in the locate console commands are shared; the
  console status table no longer builds SQL strings at runtime; PNG and P64 CRC-32 use
  `esp_rom_crc32_le`.
- **Phase 3, hot paths (`3eb33189` → `5e36d382`).** `mstr` split/join, prefix/suffix
  compare and wildcard matching avoid temporary strings and heap arrays;
  `openStreamWithCache` drops an unconditional URL dump; `MFSOwner::File` skips path
  copies; `PeoplesUrlParser` and URL lookup remove copies, vector splits and duplicate
  canonicalization.
- **Phase 4, layer 6, IEC and fast-loader (`b4c8e8d5` → `8d7c217d`).** Open parsing takes
  a `string_view`; directory and NFO line formatting makes fewer copies; the fast-loader
  handler table drops two unreachable 0x0205 rows and eight repeated claim blocks use one
  flash-resident helper; Punycode skips invalid UTF-8 instead of emitting NUL; dead guards
  and a redundant parse flag are removed. Timed IRAM byte loops are not touched
  (`.iram0.text` stays 120,819 B). Characterisation tests were added for OPEN parsing and
  fast-loader rows.

The layer work and `opt/zlib` were flashed on `fujiloaf-rev0` in a debug build for a
console-only check (see [zlib.md](zlib.md)). The `opt/led_strip` build was flashed on
`fujiloaf-rev0`, where the `display_rgb` task, the `led` console commands and the 5-LED
strip worked (see [led_strip.md](led_strip.md)). C64 checks are pending. Other branches
were not flashed to hardware.

## Optimization branches

| Component | Branch | Change | Flash delta | Detail |
| --- | --- | --- | ---: | --- |
| mlff | `opt/mlff` | shared NVS setup, merged prints | −52 B | [mlff.md](mlff.md) |
| ps2 | `opt/ps2` | 95-entry typing table, shared mouse helpers | −1,256 B | [ps2.md](ps2.md) |
| gumbo-query | `opt/gumbo-query` | const references, append matches in place | −796 B | [gumbo-query.md](gumbo-query.md) |
| tapclean | `opt/tapclean` | smaller loader tables, no report text in embedded build | −10,476 B | [tapclean.md](tapclean.md) |
| libarchive | `opt/libarchive` | dead NFD path and program-filter code removed on ESP32 | −13,968 B | [libarchive.md](libarchive.md) |
| gumbo | `opt/gumbo` | sorted character-reference table with binary search | −138,396 B | [gumbo.md](gumbo.md) |
| zstd | `opt/zstd` | one Huffman decoder and one sequence decoder | −20,080 B | [zstd.md](zstd.md) |
| mdns | `opt/mdns` | component built with `-Os` | −2,284 B | [mdns.md](mdns.md) |
| libssh | `opt/libssh` | packed ed25519 base-point table | −81,460 B | [libssh.md](libssh.md) |
| expat | `opt/expat` | `-Os` plus `XML_MIN_SIZE` | −26,876 B | [expat.md](expat.md) |
| libnfs | `opt/libnfs` | component built with `-Os`, const null verifier | −13,896 B | [libnfs.md](libnfs.md) |
| libsmb2 | `opt/libsmb2` | component built with `-Os`, sorted error-name table | −16,248 B | [libsmb2.md](libsmb2.md) |
| zlib | `opt/zlib` | component built with `-Os`, byte-wise CRC-32 | −6,804 B | [zlib.md](zlib.md) |
| afpfs-ng | `opt/afpfs-ng` | component built with `-Os` | −4,072 B | [afpfs-ng.md](afpfs-ng.md) |
| bzip2 | `opt/bzip2` | component built with `-Os` | −1,596 B | [bzip2.md](bzip2.md) |
| central-os | `opt/central-os` | one forced include for cast, media, IEC device, vdrive, console, network and www sources | −50,404 B | [central-os.md](central-os.md) |
| esp_littlefs | `opt/esp_littlefs` | component built with `-Os` | −3,364 B | [esp_littlefs.md](esp_littlefs.md) |
| fsplib | `opt/fsplib` | component built with `-Os` | −188 B | [fsplib.md](fsplib.md) |
| led_strip | `opt/led_strip` | component built with `-Os` | −400 B | [led_strip.md](led_strip.md) |
| liblzma | `opt/liblzma` | component built with `-Os` | −2,108 B | [liblzma.md](liblzma.md) |
| lz4 | `opt/lz4` | component built with `-Os` | −176 B | [lz4.md](lz4.md) |
| monocypher | `opt/monocypher` | component built with `-Os` | −3,100 B | [monocypher.md](monocypher.md) |
| sqlite3 | `opt/sqlite3` | omit unused SQL features, drop memsys5 allocator | −35,756 B | [sqlite3.md](sqlite3.md) |
| **Total** | | | **−433,756 B** | |

- For the ten older branches, the measured parent is a fresh release build of `8d7c217d`;
  their parent totals vary between 4,641,969 B and 4,642,509 B because of link-order
  drift. `opt/libnfs`, `opt/libsmb2` and `opt/zlib` were measured against the layer work
  rebased on the newer `main`; their fresh parent build measured 4,645,921 B Flash and
  103,476 B RAM. The nine newer component branches were measured against a fresh build of
  the layer tip with the current `platformio.ini` (4,724,125 B Flash, 104,300 B RAM), and
  central-os against 4,724,389 B Flash, 104,300 B RAM. All branch commits are now applied
  to `main`; branch commit hashes change and are not listed here. The ten older branches
  keep their original measurements.
- The recorded branch measurements show no growth in Flash, RAM or `.iram0.text`. zstd,
  mdns, bzip2, esp_littlefs, led_strip, liblzma, lz4 and monocypher show 8 B less RAM (BSS
  alignment padding); libnfs, afpfs-ng and central-os 16 B less; libsmb2 40 B less
  (`.dram0.data` −32 B, `.dram0.bss` −8 B); sqlite3 2,096 B less (`.dram0.data` −1,936 B,
  `.dram0.bss` −160 B); the other ten show RAM unchanged. A later rebuild of gumbo
  measured 8 B more RAM; see [gumbo.md](gumbo.md).
- Trade-offs: mDNS may run a little slower; expat XML parsing is slower (about 1.4× the
  old time on a 1.6 MB WebDAV response on the host); libssh signing is slightly slower;
  zstd large literal blocks and long histories, bzip2, liblzma and lz4 decompression may
  decode a little slower; libnfs NFS transfers, afpfs-ng AFP transfers, libsmb2 SMB
  transfers and fsplib FSP transfers may run a little slower; monocypher HAP crypto and the
  code covered by central-os (cast, media, IEC device, vdrive, console, network and www)
  may run slower; sqlite3 removes only unused SQL features; led_strip driver speed was not
  measured. On the host (x86_64, 1.6 MB input, old `-Og` vs new `-Os -DZ_TESTW=0`), zlib
  CRC-32 took about 4.3× the old time, inflate about 1.3×, and deflate level 9 about 0.9×;
  LZ4 block and frame decode times were about the same on old and new; host timing is not
  ESP32 timing.
- Verification: `native/test_html_query` passes for gumbo-query. gumbo, zstd, libssh and
  expat were checked with host differential tests against the old code. libnfs was checked
  with a host differential XDR test (5 NFSv3/NFSv4 messages, `-Og` vs `-Os`: identical
  bytes and decoded fields) with stubbed RPC helpers; it does not test RPC transport or
  the NFS client. For libsmb2, old and new `nterror_to_str()` matched on the host for all
  508 statuses, neighbors, edge values and 200,000 random values (201,535 checks). For
  zlib, old `-Og` and new `-Os -DZ_TESTW=0` builds matched on the host for CRC-32 over 35
  lengths up to 100,000 bytes and alignments, `crc32_combine`, Adler-32 and 32 gzip round
  trips at levels 0, 1, 6 and 9 (200 output lines identical), and 28
  `gzopen`/`gzwrite`/`gzread`/`gzseek`/`gztell`/`gzclose` cases at levels 0, 1, 6 and 9
  over sizes from 0 to 200,000 bytes (compressed bytes and read-back data identical, 29
  output lines). For bzip2, old `-Og` and new `-Os` host builds decoded 15 `.bz2` files
  (levels 1 and 9, concatenated, corrupt, truncated and trailing-junk files, `small=0` and
  `small=1`) with identical return codes, stream counts, output sizes and hashes. For
  liblzma, host builds decoded 49 `.xz`, `.lzma` and raw LZMA1 inputs (all check types,
  presets 0, 6 and 9, concatenated, corrupt and truncated files) with identical return
  codes, output sizes and hashes. For lz4, host builds matched on 12,623 output lines over
  block, HC, dictionary, streaming frame, xxHash and malformed-input tests. For fsplib,
  host builds matched on FSP packet read/write, directory parsing and file-handle helper
  tests (10,734 lines, identical return codes and errno values). For monocypher, host
  builds matched on 40 inputs covering SHA-512, HMAC, HKDF, X25519, Ed25519, ChaCha20-IETF
  and Poly1305. For sqlite3, old and new builds matched on the host for the
  `locate`/`updatedb` SQL paths: 52 output lines identical, with only the unused `json()`
  and `date()` functions now rejected. For led_strip, `compile_commands.json` lists
  `-Og -Os` for all four compiled sources, and the build was flashed to `fujiloaf-rev0`
  (COM7): the `display_rgb` task runs, the `led` console modes and count resize work,
  `reboot` returns to the console, and the 5-LED strip shows the rotating pastel idle
  colours. For central-os, the first-step release build showed the forced include on 71
  of 1,047 compiled C/C++ targets; the extension adds `lib/vdrive/`, `lib/console/`,
  `lib/meatloaf/network/` and `lib/www/`; `.iram0.text` and all 951 IRAM symbol entries were
  unchanged. No C64 test was done; see [zlib.md](zlib.md) for the `fujiloaf-rev0` console
  check and [led_strip.md](led_strip.md) for the LED check. The other branches were not
  flashed to hardware.

## Remaining component branches (applied)

These six branches are based on `dadfa9dd` and are applied on `main`. A fresh base release
build of `dadfa9dd` measured 4,284,717 B Flash, 102,212 B RAM and 35 warnings. The
combined release build of all six branches measured 4,239,989 B Flash (−44,728 B),
102,212 B RAM (unchanged) and the same 35 warnings.

| Component | Branch | Change | Flash delta | Detail |
| --- | --- | --- | ---: | --- |
| nlohmann | `opt/nlohmann` | all device JSON uses `psram_json`, `lib/config-ml` built with `-Os` | −44,728 B | [nlohmann.md](nlohmann.md) |
| hagl | `opt/hagl` | component built with `-Os` | 0 B in reference | [hagl.md](hagl.md) |
| hagl_esp_mipi | `opt/hagl_esp_mipi` | component built with `-Os` | 0 B in reference | [hagl_esp_mipi.md](hagl_esp_mipi.md) |
| libiscsi | `opt/libiscsi` | component built with `-Os` | 0 B in reference | [libiscsi.md](libiscsi.md) |
| retropixels | `opt/retropixels` | component built with `-Os` | 0 B in reference | [retropixels.md](retropixels.md) |
| esp32-I2Cbus | `opt/esp32-I2Cbus` | component built with `-Os` | 0 B in reference | [esp32-I2Cbus.md](esp32-I2Cbus.md) |

The five `-Os` branches cover components that are off or unreferenced in the reference
build (display pinmaps without `PIN_TFT_MOSI`, `DISABLE_ISCSI`, `DISABLE_RETROPIXELS` and
optional GPIOX I2C expanders). They change 0 bytes in the reference ELF and apply when a
build enables those features. `pio test -e native -f native/test_cast` passed 154 cases;
no hardware flash or C64 test was done.

## Last component branches (applied)

These four branches are based on `main` (`51678acb`) and are applied on `main` in
commits `39945fee` (lzma), `e3d00f06` (openai), `9ca75e46` (st7789) and `60271cd7`
(tjpgd3). They were deleted after they were applied. A fresh base release build measured
4,239,317 B Flash, 102,212 B RAM and 35 warnings. This is 672 B below the earlier
4,239,989 B nlohmann combined build for the same tree, a repeat-build difference in zstd;
the four branches use the fresh build as their base. The combined release build of all
four branches measured the same 4,239,317 B Flash, 102,212 B RAM and 35 warnings, and all
30,670 ELF symbols and their sizes matched the base build. A clean release rebuild at
`3aac373a` with the four branches applied measured 4,240,757 B Flash (+1,440 B), 102,204 B
RAM (−8 B) and 35 warnings, with the same 30,670 symbols; this is repeat-build link-order
drift in other symbols (SMB, bzip2, ssh and libarchive), not linked code from the four
components. None of the four components is linked in the reference image, so each branch
cuts only the component's own object code for builds that enable it. The detail files are
now on `main`.

| Component | Branch | Change | Flash delta | Detail |
| --- | --- | --- | ---: | --- |
| lzma | `opt/lzma` | `-Os` plus `Z7_LZMA_SIZE_OPT` loops in the LZMA decoder | 0 B in reference; object text −12,262 B | [lzma.md](lzma.md) |
| openai | `opt/openai` | component built with `-Os` | 0 B in reference; object text −4,794 B | [openai.md](openai.md) |
| st7789 | `opt/st7789` | `-Os`; miniz archive, zlib and stdio APIs disabled in `decoders/miniz.h` | 0 B in reference; object text −21,019 B | [st7789.md](st7789.md) |
| tjpgd3 | `opt/tjpgd3` | `-Os` plus `JD_TBLCLIP=0` (no 1 KB clipping table) | 0 B in reference; object text −1,149 B | [tjpgd3.md](tjpgd3.md) |

The object text totals use the reference compiler commands on the 47 lzma, 1 openai, 7
st7789 and 1 tjpgd3 sources. Host differential tests of the old and new code gave identical
results for 20 LZMA streams (including corrupt and truncated input), 11 PNG files decoded
through pngle/miniz, and three JPEG files for tjpgd3. `ArduinoJson` is header-only with no
compiled source and only a commented include, and `hagl_hal` is an include-path shim with
no sources; the `opt/ArduinoJson` and `opt/hagl_hal` placeholder branches stay empty at
`d180e8f9`. No hardware flash or C64 test was done.

## Constraints and method

- No release growth in Flash, RAM, `.iram0.text` or IRAM fast-loader symbol sizes; C64
  behavior must stay the same.
- Every component task was built as a release build for `freenove-esp32-s3-wroom-1` with
  `--disable-auto-clean`; `platformio.ini` line 124 was restored to
  `build_type = debug ;debug ;release` after measurements.
- Totals alone can mislead when the linker changes order. The component tasks also compare
  sections and symbols, and state the link-order drift separately.
- Workflow and levers are in [docs/OPTIMIZE.md](../OPTIMIZE.md). The design and phase
  plans are in `docs/superpowers/`.

## Related documents

- [docs/OPTIMIZE.md](../OPTIMIZE.md): how to measure, choose levers, verify and commit
  component optimizations.
- [Design: code size and cleanup](../../docs/superpowers/specs/2026-12-24-code-size-and-cleanup-design.md):
  baseline, goals, constraints and layers.
- Phase plans on `main`: [phase 1](../../docs/superpowers/plans/2026-12-24-code-size-cleanup-phase1.md)
  and [phase 2](../../docs/superpowers/plans/2026-12-24-code-size-cleanup-phase2.md).
  The phase 3 and phase 4 plans (`2026-12-24-code-size-cleanup-phase3.md` and
  `phase4.md`) are on the `phase3-size-cleanup` branch.
