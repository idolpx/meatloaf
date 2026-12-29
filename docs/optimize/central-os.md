# central-os optimization

Branch: `opt/central-os`. Base: fresh release build of the layer tip with the current
`platformio.ini` (parent 4,724,389 B Flash, 104,300 B RAM).

## Change

Compile the selected first-party source directories for size through one forced-include
header and one PlatformIO pre extra script, instead of adding `#pragma GCC optimize("Os")`
to every source file. The firmware `sdkconfig` selects
`CONFIG_COMPILER_OPTIMIZATION_DEBUG`, so debug and release builds compile these sources
with `-Og`.

`lib/` sources are globbed by `src/CMakeLists.txt` into the ESP-IDF CMake target
`__idf_src` and compiled by the espressif32 framework's `compile_source_files()` path, not
by PlatformIO's SCons library path. A PlatformIO build middleware does not see these
targets, so `os_optimize.py` adds an SCons construction-variable hook (`OS_OPTIMIZE_FLAGS`)
to both `CCCOM` and `CXXCOM`. The hook returns `-include <project>/include/os_optimize.h`
only when the source file is under a selected path.

`include/os_optimize.h` contains the project GPL v3 header, an include guard, and:

```c
// Size: compile the selected first-party sources with -Os; the app build type selects -Og.
#if defined(ESP_PLATFORM) && defined(__GNUC__)
#pragma GCC optimize("Os")
#endif
```

Selected paths:

- `lib/device/iec/` (all 17 compiled `.cpp` files: the 13 linked files plus the four
  unlinked `cpm.cpp`, `modem.cpp`, `openai.cpp` and `voice.cpp`).
- `lib/meatloaf/media/`, excluding vendored `lib/meatloaf/media/disk/gcr/` (`gcr.cpp`,
  `prot.cpp` and `nibread.c`).
- `lib/meatloaf/service/cast.cpp` and all 29 `lib/meatloaf/service/cast/*.cpp` files.
- `lib/vdrive/`.
- `lib/console/`.
- `lib/meatloaf/network/`.
- `lib/www/`.

`os_optimize.py` is wired in `[esp32_base]` `extra_scripts` in `platformio.ini.sample`:

```ini
    pre:os_optimize.py
```

The local, untracked `platformio.ini` must include the same line for a build to apply the
optimization; after measurement it is restored to `build_type = debug ;debug ;release` on
line 124. The script is a pre script so the compiler commands exist before it wraps them.
Native host builds do not load it, and the header's `ESP_PLATFORM` guard keeps native
builds at their host optimization level.

No logic, data, headers or tables were changed. Runtime speed was not measured; cast,
media, IEC device, vdrive, console, network and www code may run slower at `-Os`.

The first step (`e71bed44`) covered the three original areas, which were also measured
separately on `opt/cast`, `opt/media` and `opt/device` with per-file pragmas. Together the
three areas were 67 linked first-party `.cpp` files in 2,713 selected symbols (426,193 B)
in the base ELF. Those three separate branches were dropped after their host-test results
were copied to this file. The extension adds four zero-IRAM areas: `lib/vdrive/`,
`lib/console/`, `lib/meatloaf/network/` and `lib/www/`. Their `e71bed44` paired symbol
totals, using the same method as the Result section, are 71,117 B, 77,891 B, 84,930 B
and 39,656 B. These totals include inline and header symbols emitted by their translation
units.

## Result (release, freenove-esp32-s3-wroom-1)

| Value | Base | `e71bed44` | Now | Delta |
| --- | ---: | ---: | ---: | ---: |
| Flash (PlatformIO) | 4,724,389 B | 4,694,385 B | 4,673,985 B | −50,404 B |
| RAM (PlatformIO) | 104,300 B | 104,284 B | 104,284 B | −16 B |
| `.flash.text` | 3,555,830 B | 3,525,658 B | 3,507,170 B | −48,660 B |
| `.flash.rodata` | 988,904 B | 989,072 B | 987,160 B | −1,744 B |
| `.iram0.text` | 122,471 B | 122,471 B | 122,471 B | 0 B |
| `.dram0.data` | 56,156 B | 56,156 B | 56,156 B | 0 B |
| `.dram0.bss` | 48,144 B | 48,128 B | 48,128 B | −16 B |
| `.xt.lit` | 11,096 B | 9,928 B | 9,664 B | −1,432 B |
| `.xt.prop` | 408,948 B | 377,808 B | 367,704 B | −41,244 B |

`Base` is the fresh layer-tip build. `e71bed44` is the first central-os commit (cast, media
and IEC device). `Now` adds `lib/vdrive/`, `lib/console/`, `lib/meatloaf/network/` and
`lib/www/`; Delta is Now − Base.

Extension from `e71bed44` to `Now`: Flash −20,400 B, RAM unchanged, `.flash.text` −18,488 B,
`.flash.rodata` −1,912 B, `.xt.lit` −264 B, `.xt.prop` −10,104 B; `.iram0.text`,
`.dram0.data` and `.dram0.bss` are unchanged.

All sized defined symbols in the `e71bed44` and `Now` ELFs (nm types `tTdDrRbBwW`):
4,159,223 B → 4,141,891 B (−17,332 B). Symbols are paired by name and type; a pair counts
as selected if its `e71bed44` or `Now` line mapping is under a selected path:

- Selected paths (all seven areas): 681,330 B → 673,592 B, −7,738 B. By area:
  - vdrive: 71,117 B → 60,303 B, −10,814 B.
  - console: 77,891 B → 80,173 B, +2,282 B.
  - network: 84,930 B → 85,233 B, +303 B.
  - www: 39,656 B → 39,791 B, +135 B.
  - the previous three areas: 407,736 B → 408,092 B, +356 B (link-order drift).
  These values include inline and header symbols emitted by the selected translation
  units; the headers themselves were not edited. Largest file reductions:
  `vdrive/vdrive-command.c` −2,998 B, `network/http.h` −1,447 B, `vdrive/vdrive.c`
  −1,411 B, `vdrive/vdrive-rel.c` −1,368 B, `vdrive/vdrive-iec.c` −969 B,
  `console/ute/ute.cpp` −746 B, `vdrive/vdrive-bam.c` −729 B, `network/http.cpp` −680 B,
  `www/template/template.cpp` −639 B. Some files grew as `-Os` changed inlining:
  `console/Commands/IECCommands.cpp` 5,751 → 8,980 B (+3,229 B), `network/ws.cpp`
  +1,172 B, `network/telnet.cpp` +754 B, `network/ws/ws_stream.cpp` +601 B,
  `console/Commands/SystemCommands.cpp` +385 B, `www/webdav/dav_util.cpp` +357 B.
- Weak C++ template and inline symbols from non-selected headers: 367,591 B → 361,397 B,
  −6,194 B.
- Other non-selected, non-weak symbols: 3,110,302 B → 3,106,902 B, −3,400 B. This is
  link-order drift and header template placement.
- Unnamed literal-pool, rodata and alignment bytes: −3,068 B.
- −7,738 − 6,194 − 3,400 − 3,068 = −20,400 B (Flash delta).

### First step: cast, media and IEC device (`e71bed44`)

For Base → `e71bed44`, all sized defined symbols in the ELF: 4,190,485 B → 4,159,223 B
(−31,262 B). Symbols are paired by name and type between the two ELFs. A pair counts as
selected if its base or opt line mapping is under one of the three selected paths; base
attribution is kept when `-Os` moves a function entry into an inlined header.

- Selected symbols (`lib/meatloaf/service/cast.cpp` and `cast/`, non-vendored
  `lib/meatloaf/media/`, and `lib/device/iec/`, all types): 426,193 B (2,713 symbols) →
  420,410 B (2,764 symbols), −5,783 B. By area:
  - cast: 171,857 B (840 symbols) → 170,337 B (866 symbols), −1,520 B.
  - media (non-vendored): 160,085 B (1,363 symbols) → 157,236 B (1,388 symbols), −2,849 B.
  - device: 94,251 B (510 symbols) → 92,837 B (510 symbols), −1,414 B.
  160 selected symbols were removed (15,815 B), 211 added (9,134 B) and 1,372 resized
  (net +898 B). Largest function reductions:
  `D64MStream::makeDirectory` 1,526 → 30 B, `D64MStream::validateDirectory`
  869 → 30 B, `ChromecastDriver::playYouTube` 2,574 → 1,884 B,
  `CASTMStream::execute` 1,488 → 799 B, `NIBMStream::parseHeader` 374 → 27 B,
  `HDDMStream::createEntry` 362 → 40 B, `iecPrinter::set_printer_type`
  559 → 371 B, `iecDrive::getStatus` 762 → 576 B, `AirPlay2RemoteSession::setupData`
  2,140 → 1,616 B, `AirPlay2MSession::setupAndQueue` 1,994 → 1,530 B,
  `iecFuji::mount_all` 554 → 422 B. Some functions grew as `-Os` changed inlining:
  `iecDrive::open` 2,986 → 3,584 B, `iecFuji::wifi_basic` 2,299 → 2,694 B,
  `iecChannelHandlerDir` constructors 866 → 1,256 B each,
  `TapeDecoder::harvestEntries` 702 → 1,120 B, `CfsAdmin::createPartition`
  834 → 1,238 B, `airplayParsePlaybackInfo` 506 → 1,126 B, `encodeObj`
  862 → 1,410 B, `mrpFrame` 258 → 658 B. Selected file deltas include inline and header
  symbols emitted by the selected translation units; the headers themselves were not
  edited. Some large file deltas: `cast/cast_airplay2.cpp` −2,360 B,
  `cast/cast_chromecast.cpp` −2,098 B, `disk/d64.cpp` −1,451 B, `hd/hdd.cpp` −1,317 B,
  `device/fuji.cpp` −1,320 B, `tape/csm.cpp` +487 B,
  `tape/tap.h` −480 B, `tape/tap.cpp` +434 B, `cast/cast_airplay2_proto.cpp` +833 B,
  `cast/cast_airplay2_store.cpp` +743 B, `cast/cast_sonos_ws.cpp` +680 B,
  `cast/cast_mrp_proto.cpp` +647 B, `cast/cast_companion_proto.cpp` +646 B.
- Weak C++ template and inline symbols from non-selected headers: 419,464 B (6,964 symbols)
  → 394,508 B (6,234 symbols), −24,956 B and 730 fewer symbols. Largest changes:
  `stl_tree.h` −7,101 B, `shared_ptr_base.h` −4,110 B, `stl_pair.h` −4,089 B,
  `stl_vector.h` −3,858 B, `vector.tcc` −3,067 B, `meat_media.h` +2,192 B,
  `allocated_ptr.h` −1,764 B, `stl_construct.h` −1,721 B, `basic_string.h` +1,394 B,
  `hashtable.h` +1,381 B, `meat_session.h` +1,237 B, `new_allocator.h` −1,274 B,
  `unique_ptr.h` +1,102 B, `stl_algobase.h` −1,080 B, `stl_uninitialized.h` −1,020 B.
- Other non-selected, non-weak symbols: 3,344,828 B (22,240 symbols) → 3,344,305 B
  (22,178 symbols), −523 B and 62 fewer symbols. This is link-order drift and header
  template placement.
- Unnamed literal-pool, rodata and alignment bytes: +1,258 B (`.flash.rodata` itself grew
  168 B; `.xt.lit` shrank 1,168 B and `.xt.prop` shrank 31,140 B).
- −5,783 − 24,956 − 523 + 1,258 = −30,004 B (Flash delta).

Named data and BSS symbols changed slightly (`d` 506,276 → 506,268 B, `b` 22,739 →
22,735 B; `D` and `B` unchanged); `.dram0.data` is unchanged at 56,156 B after alignment
padding and `.dram0.bss` shrank by 16 B, so RAM is −16 B. `.iram0.text` is unchanged at
122,471 B; all 951 IRAM symbol entries total 111,909 B in both ELFs, with zero changes in
address, size, type or name, including the fast-loader symbols. (Two IDF local symbols
share the name `s_select_best_tuning_config` at different addresses; counting entries by
address keeps both.) The timed IEC byte loops and fast-loader code live in `lib/bus/iec`
and were not touched.

Compiler warnings in the final non-verbose build: 35 baseline, identical 35 warning lines
(no new compiler warnings).

## Verification

- Extension build: the non-verbose release build with the four new paths completed with
  exit code 0 and the saved ELF is `elf-central-os-v2`. Flash is 4,673,985 B (−20,400 B
  from `e71bed44`), RAM is 104,284 B (unchanged), and the build had the same 35 warning
  lines as the `e71bed44` build. The path filter was checked directly with a mock SCons
  environment: `lib/vdrive/`, `lib/console/`, `lib/meatloaf/network/`, `lib/www/` and the
  first-step paths are selected; vendored `disk/gcr/`, `components/`, `lib/bus/iec/`,
  `lib/hardware/fnSystem.cpp` and `src/` stay outside. No verbose target count was made
  for the extension.
- First step (`e71bed44`): the final non-verbose release build completed with exit code 0
  and the saved ELF is `elf-central-os-final`. A verbose release build log of the same
  tree checked the script reach: 1,047 compiled C/C++ targets, with
  `-include C:/src/meatloaf-specialty/include/os_optimize.h`
  on exactly 71 targets and none missing or outside:
  - `lib/device/iec/`: 17 targets (including the four unlinked sources).
  - `lib/meatloaf/media/`: 24 targets; the 2 compiled vendored `disk/gcr/` targets had no
    force-include.
  - `lib/meatloaf/service/cast.cpp` + `cast/`: 30 targets.

  The verbose build failed only in PlatformIO's verbose display of the final `firmware.bin`
  action (`TypeError` in `SCons.Action.print_cmd_line` for an action with a null display
  string, after `firmware.elf` was linked). That verbose ELF measured 4,694,649 B Flash
  (−29,740 B, 264 B larger than the final non-verbose build, consistent with link-order
  drift); the final non-verbose build of the same tree completed with exit code 0 and gives
  the reported numbers.
- IRAM symbols were compared between the base and first-step ELFs with
  `xtensa-esp32-elf-readelf -S -W` and `xtensa-esp32-elf-nm -S --defined-only`, keyed by
  address so duplicate local names stay distinct: `.iram0.text` is 122,471 B in both, 951
  IRAM symbol entries sum to 111,909 B in both, and there are 0 changes in address, size,
  type or name. The same comparison between `elf-central-os-final` and
  `elf-central-os-v2` gives the same result: 122,471 B, 951 entries, 111,909 B, 0 changes.
- Host-test evidence from the three per-area branches (MinGW g++ 16.2.0, host default
  flags and with `-Os` added through `PLATFORMIO_BUILD_FLAGS`):
  - Cast: `native/test_cast` passed 154/154 at the host default flags and again with
    `-Os`. The additional cast suites have pre-existing Windows host issues:
    `test/native/test_cast_appletv/engine_sources.cpp` and
    `test/native/test_cast_hap/engine_sources.cpp` include both Monocypher sources in one
    translation unit and collide on `hash_reduce`; their fixture helpers build paths from
    `__FILE__`, which contains backslashes here, so path lookup fails; and the HAP host
    helper invokes `cc`, which is not in the MinGW bin. With temporary, uncommitted
    test-only workarounds (a Monocypher include rename and a temporary `cc` alias, all
    reverted) and `-Os` added: `test_cast_appletv` passed 32 cases and failed 9 only on
    fixture paths; `test_cast_hap` passed 56 cases, failed 11 only on fixture paths, and
    then exited with SIGSEGV after the last test. The HAP run had the same 56 passed /
    11 failed / SIGSEGV result at host default flags, so the crash is not caused by
    `-Os`.
  - Media: 15 media suites passed at the host default flags, 104 cases passed and 86
    skipped: `test_rel_stream` (16/16), `test_rel_p00` (16/16), `test_m2i_read` (6/6),
    `test_spy_read` (2 passed, 7 skipped), `test_wra_read` (5 passed, 9 skipped),
    `test_t64_read` (6 passed, 1 skipped), `test_csm_read` (26 passed, 1 skipped),
    `test_nib_read` (1 passed, 11 skipped), `test_p64_read` (1 passed, 12 skipped),
    `test_p81_read` (1 passed, 9 skipped), `test_g81_read` (0 passed, 8 skipped),
    `test_g64_read` (0 passed, 6 skipped), `test_g71_read` (0 passed, 6 skipped),
    `test_container_entries` (12 passed, 7 skipped), `test_archive_extract` (12 passed,
    9 skipped). Skips are sample-missing cases because the `.data/media` corpus is not
    present on this machine. The same host run with `-Os` passed `test_rel_stream`,
    `test_m2i_read`, `test_spy_read`, `test_wra_read`, `test_t64_read`, `test_csm_read`,
    `test_container_entries` and `test_archive_extract`: 85 passed, 34 skipped. Some
    media suites could not run on this Windows host for pre-existing reasons:
    `test_hdd_read` fails to compile because `hd/hdd.cpp:1575` uses `localtime_r`, which
    the MinGW compiler does not declare; `test_hdd_write` shares that source and was not
    built; `test_arc_read` fails to compile at
    `test/native/test_arc_read/test_arc_read.cpp:178` (`KNOWN_BAD[k].data/media`);
    `test_rel_d64` fails to compile in
    `test/native/test_disk_write/image_invariants.h:4` (`set: No such file or
    directory`); `test_disk_write` was not run because `c1541` is not installed. The host
    suites do not reach `dhd.cpp`, `partition_select.cpp`, `tap.cpp`, `tape_decoder.cpp`
    or `tcrt.cpp`.
  - Device: `native/test_dos_parse` passed 42/42 at the host default flags and again with
    `-Os`. This suite directly includes `drive/dos/open_spec.cpp`. The other 12 linked
    device sources have no native host suite.
  The host tests ran against per-file pragma copies of the same sources; this branch
  compiles the same selected paths, and the `ESP_PLATFORM` guard leaves native code
  unchanged. No host tests were run for the four added areas in this extension.
- Local untracked `platformio.ini` was restored to line 124
  `build_type = debug ;debug ;release` after the build. No hardware test; the build was
  not flashed and the C64 was not checked.
