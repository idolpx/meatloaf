# Code size, memory and duplication clean-up — design

## Intent

Make the firmware leaner and the code smaller to maintain: reduce the flash image size,
free internal RAM and heap headroom, make the hot paths cheaper, remove duplicate helpers,
use ESP ROM functions where they are equivalent, and cut text data where it does not change
what the user sees. All four goals at once, on the reference board the user has connected.

Reference board: `freenove-esp32-s3-wroom-1` (ESP32-S3-WROOM-1-N16R8, 16 MB flash, 8 MB
PSRAM), connected on COM3.

## Baseline (release build, 2026-12-23)

Measured with `build_type = release` (see Constraints) on `freenove-esp32-s3-wroom-1`:

- Flash: 4,741,097 of 10,485,760 bytes (45.2 %)
- RAM: 102,892 of 327,680 bytes (31.4 %)
- `firmware.bin`: 4,741,504 bytes

Every change is judged against these numbers.

## Goals

- A smaller flash image, measured with the release build above.
- More internal RAM / heap headroom, measured with the same build (static RAM and a
  boot-time heap check on hardware).
- Cheaper hot paths: string helpers, hex encoding, URL and base64 helpers, stream code.
- Duplicate code removed: one implementation per helper, shared by all callers.
- ROM functions used where they give the same result and the target has them.
- Text data reduced without changing user-visible behaviour: fewer and shorter string
  literals, no repeated tables.

## Non-goals

- Vendored code under `components/` (libarchive, libssh, zstd, gumbo, mbedtls, …) is not
  touched; it keeps its own licence headers and is not ours to change.
- The filesystem image (`data/BUILD_IEC.*`) is not part of this job.
- No change to what the C64 or the user sees, except where a smaller message is clearly
  the same message (for example, shared help text).
- No new features, no refactoring for its own sake.

## Constraints

- `AGENTS.md`: IEC fast-loader timing loops must not call flash-resident code or regular
  functions, and the pin accessors must stay `inline __attribute__((always_inline))`.
  Bus and fast-loader code is treated last and only with a hardware check on COM3.
- Native tests build for the host (`-D TEST_NATIVE`, PlatformIO `native` env) and have no
  ESP ROM. Every ROM call needs a `#if defined(ESP_PLATFORM) && !defined(TEST_NATIVE)` guard
  with the existing mbedtls/C path kept for native.
- `iecCrc16Update()` is the reflected `0xA001` CRC-16 that software fast loaders use.
  No `esp_rom_crc16_*` variant matches it; it stays hand-written.
- `build_type = debug` in `platformio.ini` (`-Og`) currently crashes GCC 14.2.0 with an
  internal segmentation fault in `components/esp_lcd/rgb/esp_lcd_panel_rgb.c`. `-Os` and
  `-O2` compile cleanly. Size measurements therefore use `build_type = release`; the user's
  `platformio.ini` is restored to `debug` after each measurement unless the user decides
  to keep `release`.
- The user's VS Code PlatformIO extension reacts to `platformio.ini` changes and can wipe
  `.pio/build/<env>`. Copy the ELF (and map, if present) to a temp folder after a
  measurement build, and pass `--disable-auto-clean` where it helps.
- Build environment facts from the baseline run (2026-12-23): the fresh ESP-IDF 5.5.3
  virtual environment needed `intelhex` in both `~/.platformio/penv` and
  `~/.platformio/penv/.espidf-5.5.3` before the bootloader/firmware bin step would run.

## Approaches

- **A. Measure-first sweep, layer by layer (chosen).** Get a release baseline, then work
  one layer at a time, smallest risk first: `lib/utils` string and encoding, then base64 /
  SHA-1 helpers, then console text, then `lib/meatloaf` protocol text, then hot paths, and
  IEC / fast-loader code last with hardware checks. Each step is a build size check, the
  native tests, and a hardware check for anything on the bus.
- B. Inventory first, no changes yet. Rank duplicate helpers, repeat strings and ROM
  candidates, and let the user choose items. Low risk, no gain yet.
- C. Only a few big wins: `toHex`, duplicated URL/base64 code, console help text, debug
  text. Skips the broad sweep.

## Decided

- Approach A.
- Reference board and measurement build: `freenove-esp32-s3-wroom-1`, release build,
  ELF copied to a temp folder after each build for symbol-level size checks.
- Exit criterion (builder call): no fixed byte or percent target. Each layer ends with its
  measured numbers; the sweep stops when the listed layers are done or the user stops it.
- RAM probe (builder call): the existing `meminfo` console command over COM3, read at a
  fixed point after boot; compare free internal heap and the largest internal free block.
- The four goals are pursued together; every change reports its effect on flash, RAM,
  speed where measurable, and code/maintenance.
- ROM use only where the ROM function is equivalent: `esp_rom_crc32_le` (already used in
  some places), `esp_rom_md5` for MD5, `esp_rom_delay_us`. `esp_rom_crc16_*` is not
  equivalent for the fast-loader CRC.
- Text data: shorten/merge only where behaviour is unchanged; prefer measured removal of
  duplicate tables and literals over rewording messages.
- Existing project conventions apply: GPL header on new source files, `mstr::` helpers stay
  in `lib/utils/string_utils.*`, native tests keep building.

## Layers (what the sweep covers)

1. **`lib/utils` strings and encoding.** Put one `toLowerCopy` in `mstr` and use it from the
   copies in `lib/www/webdav/webdav_server.cpp`, `lib/meatloaf/network/http/html_query.cpp`,
   `lib/meatloaf/network/ws/ws_proto.cpp` and `lib/meatloaf/service/cast/cast_command.cpp`
   where the character set is the same. Replace the `std::stringstream` in `mstr::toHex()`
   and `Hash::bytes_to_hex()`. Reduce unnecessary `std::string` copies in `mstr` helpers
   (pass by const reference). Use `esp_rom_md5` in `MeatloafConfig::_json_hash()` and in
   `Hash` where the platform has it, keeping mbedtls for native.
2. **Base64, SHA-1 and CRC.** `wsBase64()` and `adbBase64()` reimplement the standard
   encoder already in `lib/encoding/base64.*`; use one implementation where the dependencies
   allow. `wsSha1()` is a hand-written SHA-1 while mbedtls (hardware-accelerated on the S3)
   is already linked; use mbedtls on the device, keep the current code for native tests if
   needed. Check the remaining hand-rolled CRC/checksum loops.
3. **Console text.** Help and usage text in `lib/console/Commands/*` is the largest block of
   user-visible literals (~246 `Serial.printf` usage/error lines). Identify the largest
   repeated phrases and tables from the ELF `.flash.rodata` symbols, and merge or shorten
   only where the meaning is unchanged.
4. **`lib/meatloaf` protocol text.** JSON keys, HTTP header names, MIME tables and name
   tables. Measure the largest rodata symbols first; deduplicate identical literals and
   remove text that is already dead in release builds.
5. **Hot paths.** `mstr` helpers, hex encoding, URL decode, stream open/seek code where the
   ELF map or a simple timing shows a cost. No speculative rewrites.
6. **IEC / fast-loader code.** Only after the layers above, only with a hardware check on
   COM3, and never by moving timed code out of IRAM or into a call the timing cannot afford.

## Left to the builder

- Exact order and size of each step within a layer, driven by the ELF symbol/section
  measurements; keep steps small and reversible.
- Which strings are safe to shorten once the measured list exists.
- Whether `build_type = release` should become the permanent setting for this checkout
  (the debug `-Og` compiler crash is an environment problem outside this job).
- How to run the hardware check on COM3 for each step that touches the bus.
