# AGENTS.md

This file provides guidance to coding tools when working with code in this repository.

Behavioral guidelines to reduce common LLM coding mistakes. Merge with project-specific instructions as needed.

**Tradeoff:** These guidelines bias toward caution over speed. For trivial tasks, use judgment.

## 1. Think Before Coding

**Don't assume. Don't hide confusion. Surface tradeoffs.**

Before implementing:
- State your assumptions explicitly. If uncertain, ask.
- If multiple interpretations exist, present them - don't pick silently.
- If a simpler approach exists, say so. Push back when warranted.
- If something is unclear, stop. Name what's confusing. Ask.

## 2. Simplicity First

**Minimum code that solves the problem. Nothing speculative.**

- No features beyond what was asked.
- No abstractions for single-use code.
- No "flexibility" or "configurability" that wasn't requested.
- No error handling for impossible scenarios.
- If you write 200 lines and it could be 50, rewrite it.

Ask yourself: "Would a senior engineer say this is overcomplicated?" If yes, simplify.

## 3. Surgical Changes

**Touch only what you must. Clean up only your own mess.**

When editing existing code:
- Don't "improve" adjacent code, comments, or formatting.
- Don't refactor things that aren't broken.
- Match existing style, even if you'd do it differently.
- If you notice unrelated dead code, mention it - don't delete it.

When your changes create orphans:
- Remove imports/variables/functions that YOUR changes made unused.
- Don't remove pre-existing dead code unless asked.

The test: Every changed line should trace directly to the user's request.

## 4. Goal-Driven Execution

**Define success criteria. Loop until verified.**

Transform tasks into verifiable goals:
- "Add validation" → "Write tests for invalid inputs, then make them pass"
- "Fix the bug" → "Write a test that reproduces it, then make it pass"
- "Refactor X" → "Ensure tests pass before and after"

For multi-step tasks, state a brief plan:
```
1. [Step] → verify: [check]
2. [Step] → verify: [check]
3. [Step] → verify: [check]
```

Strong success criteria let you loop independently. Weak criteria ("make it work") require constant clarification.


---

**These guidelines are working if:** fewer unnecessary changes in diffs, fewer rewrites due to overcomplication, and clarifying questions come before implementation rather than after mistakes.

## License header on new source files

Every new source file Meatloaf authors (`.c`, `.cpp`, `.h`, `.hpp`, `.py`, `.sh`, under `lib/`,
`src/`, `include/`, `components/` or anywhere else in the repo) starts with the project's
GPL v3 header, before anything else, including `#pragma once`, include guards and the
`// MEATLOAF-GATE` line. Use the year the file is created:

```
// Meatloaf - A Commodore 64/128 multi-device emulator
// https://github.com/idolpx/meatloaf
// Copyright(C) 2026 James Johnston
//
// Meatloaf is free software : you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// Meatloaf is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with Meatloaf. If not, see <http://www.gnu.org/licenses/>.
```

Python and shell files use the same text with `#` instead of `//` (after a `#!` line, if any).
**Vendored third-party code keeps its own license header** (libarchive, libsmb2, afpfs-ng, VICE,
tapclean, sd2iec ports and the like): never replace or add to it. A file ported from such code
names its origin and license below the Meatloaf header. Generated files (fixtures, tables
produced by a script) need no header.
Test files (everything under `test/`, and `src/ml_tests.*`) need no header either.

## No AI attribution

Name no AI tool or its vendor in anything that lands in the repo or on GitHub: code, comments,
docs, file and directory names, branch names, commit messages, pull request titles and
descriptions, issues and review comments. That includes the `Co-Authored-By` trailer,
"Generated with" footers and session links that some assistants add by default. A commit message
or pull request describes only the change.

The files that configure an assistant (`AGENTS.md`, `CLAUDE.md`, `.claude/`) are exempt.

## What is Meatloaf?

Meatloaf is an ESP32-based hardware device that emulates a floppy drive and other peripherals for Commodore computers (C64/C128/VIC20/+4). It connects to the IEC serial port and enables loading software from internal flash, SD cards, or via WiFi from various network protocols (HTTP, SMB, FTP, WebDAV, etc.). It also functions as a WiFi modem for telnet BBS access and provides a JSON parser for web service integration directly from BASIC v2.

## Build System

This project uses **ESP-IDF framework via PlatformIO** for embedded builds.

### Initial Setup

1. Copy `platformio.ini.sample` to `platformio.ini`
2. Edit `platformio.ini`:
   - Uncomment ONE environment under `[meatloaf]` section for your hardware
   - Set `flash_size` (4m, 8m, 16m, or 32m)
   - Set WiFi credentials (`wifi_ssid`, `wifi_pass`)
   - Set `upload_port` and `monitor_port` in `[env]` section

### Build Commands

The `build.sh` script provides the primary build interface:

```bash
# Clean and build
./build.sh -cb

# Clean, build, upload firmware, and monitor
./build.sh -cbum

# Upload filesystem only (WebUI, data files)
./build.sh -f

# Monitor only
./build.sh -m

# Build specific environment
./build.sh -e lolin-d32-pro -cb

# Dev mode build
./build.sh -d -cb
```

Common PlatformIO commands (when not using build.sh):

```bash
# Build for default environment
pio run

# Upload firmware
pio run -t upload

# Upload filesystem
pio run -t uploadfs

# Monitor serial output
pio device monitor -p <port> -b 2000000 --filter esp32_exception_decoder

# Clean
pio run -t clean
```

### Filesystem Upload

The filesystem must be uploaded ONCE before first firmware upload:
- Contains WebDAV server files, web UI, help files, and system configuration
- Located in `data/BUILD_<PLATFORM>.<FLASH_SIZE>/` directories
- Upload via PlatformIO: `Upload Filesystem Image` under Platform section

## Architecture Overview

### Bus System

The core architecture is built around a **bus system** that manages communication between the Commodore computer and virtual devices:

- **`systemBus`** (lib/bus/iec/iec.h): Main IEC bus handler that coordinates all device communication
- **`IECBusHandler`**: Low-level protocol handler for IEC serial bus timing and signals
- **`IECDevice`**: Base class for all virtual devices attached to the bus

Devices can be configured to respond to IDs 4-30 simultaneously, enabling multiple virtual drives, printers, and network adapters.

### Stream Abstraction (Meatloaf Filesystem)

The unique feature of Meatloaf is its **hierarchical stream abstraction** that allows transparent access to nested data sources:

**Stream Types:**

1. **Bottom Streams**: Root-level protocols (HTTP, SMB, FTP, TCP, WebSocket, local flash)
2. **Decoder Streams**: Container formats (D64/D81 disk images, ZIP/RAR archives, TAR files)
3. **Source Streams**: Raw byte streams that feed decoder streams

**URL Resolution**: Paths are parsed **right-to-left** to build nested stream hierarchies. Example:

```
http://server.com/files/game.zip/disk.d64/start.prg
```

Resolves to: `FileStream(D64Stream(ZipStream(HttpStream)))`

**Key Classes:**

- **`MStream`** (lib/meatloaf/meat_media.h): Base stream class with position, size, seek capabilities
- **`MFile`**: File abstraction built on MStream
- Filesystem implementations in `lib/meatloaf/media/` and `lib/meatloaf/network/`

See `docs/filesystems.md` for detailed documentation on implementing new filesystems.

### Device Layer

Located in `lib/device/`:

- **`device.h`**: Base device interface
- **`disk.h`**: Disk drive device abstraction
- **`printer.h`**: Printer device abstraction
- **`lib/device/iec/`**: IEC-specific device implementations (drives, printers, network devices)

Each device responds to CBM-DOS commands and can stream data from any MStream-compatible source.

### Major Components

```
lib/
├── bus/                    # Bus protocol handlers
│   ├── iec/               # IEC serial bus implementation
│   ├── gpib/              # GPIB bus support
│   └── userport/          # Parallel userport interface
├── meatloaf/              # Core stream/filesystem abstraction
│   ├── media/             # Container formats (D64, D81, archives)
│   ├── network/           # Network protocols (HTTP, FTP, SMB, etc.)
│   └── service/           # mDNS Network Service Discovery
├── device/iec/            # Virtual IEC devices
├── www/                   # Web server (WebDAV, REST API, GraphQL)
├── console/               # Command-line interface over serial/TCP
├── fuji/                  # FujiNet compatibility layer
├── config/                # Configuration management
└── wifi/                  # WiFi connection handling
```

### Hardware Abstraction

- Pin mappings in `include/pinmap/` - one header per board variant
- Build defines hardware capabilities via PlatformIO build_flags:
  - `PINMAP_*`: Selects pin configuration
  - `SD_CARD`: Enables SD card support
  - `ENABLE_DISPLAY`: Enables display subsystem
  - `ENABLE_CONSOLE`: Enables serial console
  - `IEC_SPLIT_LINES`, `IEC_INVERTED_LINES`: IEC hardware variations

### Entry Point

`src/main.cpp` initializes:
1. NVS flash storage
2. WiFi subsystem
3. Filesystem (flash + SD)
4. System bus and attached devices
5. Optional services (console, display, WebDAV)

## Build Platforms

Two main build platforms (set in `platformio.ini`):

- **`BUILD_IEC`**: Standard IEC serial bus mode (default)

## Common Development Patterns

### Adding a New Network Protocol

1. Create new class in `lib/meatloaf/network/` extending `MStream`
2. Implement `getDecodedStream()` or override `getSourceStream()` for bottom streams
3. Register URL scheme in the stream factory/resolver
4. See detailed architecture documentation in `lib/meatloaf/AGENTS.md` (includes SMB, HTTP, and other protocol implementations). `lib/meatloaf/CLAUDE.md` is only a bridge to it and holds no content.

### Archive Support (libarchive)

Meatloaf uses libarchive to provide transparent access to compressed and archived files:

**Supported Formats:**
- **Compressed files**: `.gz`, `.bz2`, `.xz`, `.lz`, `.z`, `.zst`, `.lz4`
- **Archives**: `.tar`, `.tar.gz`, `.tgz`, `.tar.bz2`, `.tar.xz`, `.zip`, `.7z`, `.rar`, `.iso`, `.cpio`
- **Disk images**: Can be nested (e.g., `game.d64.gz` → `game.d64`)

**Implementation Details:**
- **Location**: `lib/meatloaf/media/archive/archive.cpp` and `archive.h`
- **Classes**: `Archive`, `ArchiveMSession`, `ArchiveMStream`, `ArchiveMFile`
- **libarchive callbacks**: Custom read, skip, and seek callbacks for stream integration
- **Caching**: `ArchiveMSession` caches extracted entry data via `MSession::CachedFile` (supports HIMEM on ESP32-WROVER)

**Key Behaviors:**
1. **Compressed-only files** (`.gz`, `.bz2`, etc.):
   - Synthesize single entry with filename = archive name minus compression extension
   - Set `m_isCompressedOnly` flag to prevent reading past first entry
   - Size reported as 0 during listing (determined on actual file access)

2. **Compressed archives** (`.tar.gz`, `.zip`, etc.):
   - List all entries by reading headers sequentially
   - Cannot seek in compressed streams - must read/discard data to advance
   - After reading each entry header, consume all file data (including tar padding) before reading next header
   - Use `archive_read_data()` in loop until returns 0 to handle padding automatically

3. **Callback Implementation**:
   - **`cb_read`**: Provides data blocks from source stream
   - **`cb_skip`**: Returns 0 to force libarchive to use read callback (seeking doesn't work in compressed streams)
   - **`cb_seek`**: Only allows SEEK_SET to position 0 (rewind), fails other seeks gracefully

4. **Error Handling**:
   - Expected EOF errors suppressed: "Truncated input", "decompression failed", "bad header checksum"
   - These occur when libarchive reads past last entry in compressed archives
   - Only unexpected errors are logged

5. **Entry Caching (ArchiveMSession)**:
   - Extracted archive entries are cached in RAM (or HIMEM on ESP32-WROVER) via `ArchiveMSession`
   - `ArchiveMSession` extends `MSession` with `getEntry()` to extract-and-cache archive entries
   - `MSession::CachedFile` provides platform-aware storage: HIMEM page-mapped on ESP32+SPIRAM, heap otherwise
   - `CachedFile` supports `read(offset, buf, count)`, `write(offset, buf, count)`, `loadFromStream(MStream*, size)`, and `loadViaReader(size, reader)`
   - After caching, `ensureData()` releases the archive handle and source stream chain to free memory
   - `seekPath()` checks the session cache first, avoiding re-opening the archive (prevents DMA exhaustion)
   - Session keyed as `"archive:" + archiveUrl` (one colon, no slashes — verified 2026-08-16; the constructor and both `find`/`add` sites agree), managed by SessionBroker with keep-alive disabled. It never goes through `SessionBroker::obtain()`, so its `getScheme()` is unused

**Recent Changes (March 8, 2026):**
- **NFS crash fix** (`lib/meatloaf/network/nfs.h`): Set `keep_alive_interval = 0` in `NFSMSession` constructor to disable SessionBroker keep-alive. NFSv3 is stateless — no server-side session to maintain. The keep-alive was racing with the IEC task (core 1) doing `seekFileSize()` NFS reads; concurrent libnfs socket access from core 0 corrupted the heap, overwriting the SPI3 bus lock interrupt handle with `0x6400` and crashing the display task.
- **`seekFileSize()` fix** (`lib/meatloaf/meat_media.cpp`): Commented out `console.printf()` in the block-chain loop (code comment said to leave it commented but it was active). With `ENABLE_CONSOLE_TCP`, each call invoked `tcp_server.send()` → TCP socket write from IEC task (core 1), concurrent with NFS socket reads — hundreds of unprotected LwIP socket calls per `seekFileSize()` caused the same `0x6400` heap corruption. Both prints converted to `Debug_printv` / removed.

**Recent Changes (March 7, 2026):**
- Rewrote `driveMemory` class in `lib/device/iec/drive.h` for lower internal RAM usage:
  - Shared PSRAM ROM cache: all drives sharing the same ROM filename share one buffer (via `weak_ptr` Meyers-singleton cache); saves 9× ROM file handles and eliminates per-access SD I/O
  - Lazy RAM allocation: `ram` vector stays empty until first `write()` call; saves ~18 KB at boot
  - Direct `memcpy` for ROM reads instead of seek+read on `MStream`
  - Added `#include <esp_heap_caps.h>` for `MALLOC_CAP_SPIRAM` allocation
- Confirmed `SessionBroker` task stack must remain at 8192 bytes (4096 causes stack overflow → FreeRTOS heap corruption → crashes in unrelated tasks)

**Recent Changes (February 19, 2026):**
- Added `ArchiveMSession` for caching extracted archive entries via SessionBroker
- Enhanced `MSession::CachedFile` with HIMEM support, `read()`/`write()` API, and `loadFromStream()`/`loadViaReader()` (archive-specific loading moved to `ArchiveMSession::loadEntryFromArchive`)
- Refactored `ArchiveMStream` to use session-based caching instead of bespoke HIMEM code
- After caching entry data, source chain (Archive + source stream) is released to recover memory
- `seekPath()` checks session cache first to avoid re-opening archives when entry already cached

**Recent Changes (February 17, 2026):**
- Fixed standalone compressed file listing (`.gz`, `.bz2`, etc.) to show entry with extension removed
- Fixed compressed archive listing (`.tar.gz`) to list all entries, not just first
- Implemented proper data consumption between headers to position stream correctly
- Added compressed-only file detection and handling
- Suppressed expected end-of-archive errors during directory listing

**Example Usage:**
```
cd /sd/archives/game.d64.gz    # Access compressed disk image
ls                              # Shows: game.d64
cd game.d64                     # Navigate into decompressed disk image

cd /sd/archives/files.tar.gz   # Access compressed tar archive
ls                              # Lists all files in archive
```

### mDNS Network Service Discovery

Meatloaf includes mDNS-based service discovery for browsing available network services:

**Key Components:**
- **`MDNSMSession`** (`lib/meatloaf/service/mdns.h/cpp`): mDNS client for service discovery
- **`MDNSMFile`** (`lib/meatloaf/service/mdns.h/cpp`): Filesystem interface for MDNS
- **mDNS Integration**: Uses ESP-IDF mDNS stack with custom PTR query handling

**Usage:**
- Access via `mdns://` URL scheme
- Root directory lists available service types (e.g., `_http._tcp`, `_smb._tcp`)
- Service type directories list individual service instances
- Services can be accessed via their network protocols (SMB, HTTP, etc.)

**Implementation Details:**
- Meta-queries (`_services._dns-sd._udp`) discover available service types
- PTR record parsing handles mDNS response format correctly
- Service discovery is cached for performance
- Thread-safe with mutex protection

**Recent Changes (February 7, 2026):**
- Fixed mDNS PTR record parsing for meta-queries
- Corrected instance name construction from PTR data responses  
- Implemented service type discovery without redundant instance querying
- Added proper caching of discovered service types
- Updated directory listing to show complete service type names

### Adding Support for a New Board

1. Create pinmap header in `include/pinmap/<board>.h`
2. Define all GPIO pins: IEC lines, SD card, buttons, LEDs, display
3. Add environment to `platformio.ini.sample` with appropriate build flags
4. Add board definition to `boards/` if custom board config needed

### Working with IEC Bus

The IEC bus runs on FreeRTOS with tight timing requirements. Key points:

- Bus service runs in `systemBus::service()` loop
- Device handlers must respond within microsecond timing windows
- Use `IECBusHandler` methods for low-level line control
- Debug with timing-aware logging (can affect protocol timing)

## Version Management

- Version defined in `include/version.h`
- `FN_VERSION_MAJOR`, `FN_VERSION_MINOR`: Manually updated
- `FN_VERSION_BUILD`: Git commit hash (updated by build_version.py if enabled)
- `FN_VERSION_DATE`: Build timestamp

## Configuration Files

- `data/BUILD_IEC.*/.sys/config.json`: System configuration
- `/.sys/config.ini`: Wi-Fi network names and FujiNet settings. A Wi-Fi password typed into it is moved to the secrets folder at the next boot
- `/.sys/secrets/` (internal flash only, made at run time): passwords and private keys, see `docs/secrets.md`
- NVS partition stores runtime settings

## Debugging

Build flags in `platformio.ini`:

```ini
-D DEBUG_SPEED=2000000       # Serial debug baud rate
-D VERBOSE_DISK              # Disk operation logging
-D VERBOSE_HTTP              # HTTP protocol logging
-D VERBOSE_PROTOCOL          # IEC protocol logging
-D DEBUG_TIMING              # Timing measurements
-D VERBOSE_MDNS               # MDNS/mDNS service discovery logging
-D RUN_TESTS                 # Enable test code
```

Monitor with exception decoder: `monitor_filters = esp32_exception_decoder`

**mDNS Debugging:**
- ESP-IDF mDNS component includes built-in debug output
- Enable `CONFIG_LWIP_DEBUG` and `CONFIG_MDNS_DEBUG` in sdkconfig for detailed mDNS packet logging
- MDNS uses debug prints for service discovery operations

### Console UART Configuration

`monitor_speed = 2000000` in `platformio.ini`. Every board sdkconfig **must** set both the modern and legacy compat console blocks to match:

```
CONFIG_ESP_CONSOLE_UART_CUSTOM=y
CONFIG_ESP_CONSOLE_UART_BAUDRATE=2000000
CONFIG_CONSOLE_UART_CUSTOM=y
CONFIG_CONSOLE_UART_BAUDRATE=2000000
```

`sdkconfig.defaults` and `sdkconfig.defaults.esp32s3` now include all four lines so newly generated sdkconfigs are correct automatically.

**Critical: UART clock source.** `lib/console/console_settings.c` uses `UART_SCLK_DEFAULT` (APB = 80 MHz on ESP32, XTAL = 40 MHz on S3) rather than the original `UART_SCLK_REF_TICK`. REF_TICK is only 1 MHz and cannot generate baud rates above ~250 kbps — using it at 2 Mbps produces garbage output. `UART_SCLK_DEFAULT` divides cleanly to exactly 2 Mbps on both chip families.

**Checklist when a board console shows garbage or no output:**
1. Verify both `CONFIG_ESP_CONSOLE_UART_BAUDRATE` and `CONFIG_CONSOLE_UART_BAUDRATE` are 2000000 in its sdkconfig.
2. Verify `CONFIG_ESP_CONSOLE_UART_CUSTOM=y` (not `_DEFAULT`).
3. Verify the USB-serial chip supports 2 Mbps (CP2102 maxes at 1 Mbps — use 921600 for those boards).

### Display Subsystem (HAGL/MIPI)

`PIN_TFT_MOSI` is the compile-time guard for the display driver. HAGL is compiled and `hagl_init()` is called **only** when this macro is defined in the board's pinmap header.

- **Boards with a wired display** (`pocket-dongle-s3`, `esp32-1732s019`): define `PIN_TFT_MOSI` and all other `PIN_TFT_*` pins in their pinmap; sdkconfigs carry the correct GPIO numbers.
- **Boards with `ENABLE_DISPLAY` but no physical display** (all others): `PIN_TFT_MOSI` is **not** defined; sdkconfigs set all six HAGL pin Kconfigs to -1.

When a board sdkconfig is regenerated by IDF, the HAGL Kconfig defaults (MOSI=23, CLK=18, CS=14, DC=27, RST=33, BL=32) are ESP32-WROVER generic values. If they survive into a build for a board that lacks `PIN_TFT_MOSI`, `hagl_init()` is skipped by the code guard and no crash occurs. If they somehow reach a board with conflicting GPIO assignments, the -1 defaults in `sdkconfig.defaults` / `sdkconfig.defaults.esp32s3` override them for new boards.

**Stub class pattern:** `lib/display/lcd.h` defines a no-op `DisplayLCD` class in the `#else` branch of `#ifdef PIN_TFT_MOSI`. Call sites guarded by `#ifdef ENABLE_DISPLAY` compile cleanly without HAGL on all boards.

**The LED strip has no global.** `lib/display/display.h` holds `Display`, whose functions do nothing, and `DisplayLEDs` (`led_strip.h`) overrides them. `src/main.cpp` makes the one the board has and hands it to `Meatloaf.setDisplay()`, before `Meatloaf.setup()`, and to the console commands, so code under `lib/` calls it without `#ifdef ENABLE_DISPLAY`. `activity()` lasts until `idle()`, `progress()` or `status()`: a listing turns it on in `readBufferData()`, because the `setStatusCode(ST_OK)` that ends `iecDrive::open()` would end one started in the handler's constructor.

### Internal Heap and PSRAM Allocation

The ESP32's internal DRAM heap is small (~239 KB total on a WROVER) and mostly consumed by WiFi + lwIP at boot. Only ~3–11 KB is typically free after init. Key rules:

**`CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL`** — allocations at or below this threshold stay in internal DRAM; larger ones go to PSRAM. The IDF default is 1024; **every PSRAM board here uses 128** (2026-08-12). It was 512, which captured exactly the allocations a file-heavy workload is made of — the FATFS per-file sector cache (512 B), the LFN working buffer (~512 B at `CONFIG_FATFS_MAX_LFN=255`), newlib `FILE`s, and most `MFile`/`std::string` traffic, about 1.5 KB of internal DRAM per open file — which drove internal free below 2 KB and broke SD I/O (the SDMMC DMA bounce buffer has no PSRAM fallback) and `fopen()` (its newlib lock must be internal). Lowering it pushes those to PSRAM at the cost of cache-miss latency on small allocations. The 7 non-PSRAM configs do not have this key.

**`CONFIG_SPIRAM_MALLOC_RESERVE_INTERNAL`** — must be **32768** (the IDF default) on all PSRAM boards. This carves out an internal-RAM pool that plain `malloc()` cannot touch, reserved for allocations that have no PSRAM fallback: FreeRTOS locks/semaphores, task stacks, DMA buffers. It was set to 512 (and 0 in `sdkconfig.defaults`), which let httpd session buffers and socket structs drain internal heap to zero under web load — the next `fopen()` then aborted in newlib's `lock_init_generic` (a mutex allocation that must be internal returned NULL). With the reserve restored, ordinary allocations spill to PSRAM when internal gets tight and lock/stack allocations always succeed. **Measured again on 2026-08-09** (lolin-d32-pro, hardware): at 512 an `updatedb` scan hit a wall of `sdmmc_read_sectors: not enough mem` the moment the lazy web server started, because the SDMMC driver needs a 512-byte `MALLOC_CAP_DMA` bounce buffer per sector and httpd's ordinary allocations had taken the internal heap. At 32768 those failures vanished entirely and the scan ran to completion. It is now 32768 on all 21 PSRAM boards and in `sdkconfig.defaults`; the 6 non-PSRAM boards do not have the key.

**Task stacks are internal-DRAM only — there is NO PSRAM fallback.** `CONFIG_FREERTOS_TASK_CREATE_ALLOW_EXT_MEM=y` appears in the sdkconfigs but is not an effective option on this IDF, and `CONFIG_SPIRAM_ALLOW_STACK_EXTERNAL_MEMORY=y` only permits external stacks for `xTaskCreateStatic`/pthread — plain `xTaskCreate`/`xTaskCreatePinnedToCore` always allocates the stack from internal DRAM and **fails** when it can't (proven empirically July 3 2026: REPL task creation failed repeatedly with 3.7 MB PSRAM free). Budget internal RAM accordingly: every 16 KB command-capable stack (REPL, tcp_session, httpd) is a hard internal-RAM cost, task creation can fail at runtime and callers must retry gracefully, and moving stacks to PSRAM is not an option (console commands perform flash operations, which forbid PSRAM stacks anyway).

**RTC memory** — `RTC_SLOW_ATTR` puts a static variable in RTC SLOW memory (8 KB, both cores, ESP32 and S3), which saves the same amount of internal DRAM. libssh's cipher table (6,952 bytes) is there; about 1,150 bytes are left, and going over fails the link. The bootloader loads it again on every restart except a wake from deep sleep. Use it only for data that is rarely touched: it is slow. It cannot hold task stacks (FreeRTOS refuses them), DMA buffers (SD and SPI would copy sector by sector, as with PSRAM), locks or atomics, or anything read during bus timing. **Do not use `RTC_FAST_ATTR`**: on the ESP32 only core 0 can reach it and the bus runs on core 1; on the S3 it is already part of the normal heap (`CONFIG_ESP_SYSTEM_ALLOW_RTC_FAST_MEM_AS_HEAP`).

**`mlConfig` / `psram_json`** — `MeatloafConfig::_data` uses `psram_json` (`nlohmann::basic_json` with `PsramAllocator<T>`), defined in `lib/config-ml/mlConfig.h`. Every JSON node (map entries, array storage, string objects) is allocated from PSRAM. Falls back to internal heap if PSRAM is unavailable. This prevents the parsed config tree from exhausting internal DRAM.

**`Debug_memory()` macro** — defined in `include/debug.h`:
```c
Debug_printv("Heap[%lu] Low[%lu] Task[%u]",
    esp_get_free_heap_size(),           // total free (PSRAM + internal)
    esp_get_free_internal_heap_size(),  // current internal free ("Low" = internal, not a watermark)
    uxTaskGetStackHighWaterMark(NULL)); // current task stack bytes remaining
```
The `Low` field is current internal free, not a watermark. The all-time watermark is `ESP.getMinFreeHeap()`.

### Drive ROM and RAM Memory Management

`driveMemory` (in `lib/device/iec/drive.h`) manages the 6502-mapped memory space for each virtual drive:

**ROM (drive firmware)**:
- ROM bytes are shared across all drives that load the same file via a static `weak_ptr` cache (`getRomCache()`)
- First call to `setROM(filename)` loads the file into PSRAM (`heap_caps_malloc(MALLOC_CAP_SPIRAM)`) with heap fallback
- Subsequent drives get a `shared_ptr` to the same buffer — no re-read, no extra RAM
- Cache entry is a `weak_ptr` so it automatically clears when the last drive releases it
- ROM reads use direct `memcpy` from the in-memory buffer — no per-access file I/O

**RAM (drive scratch memory)**:
- `ram` vector is **lazy-allocated**: zero bytes at startup, `resize()` on first `write()` call
- Saves ~18 KB on boot when drives are created but never write RAM (typical for most sessions)

**Important**: Do **not** reduce `SessionBroker` task stack below 8192 bytes. HTTP/TNFS session servicing calls deep into the network stack; 4096 bytes causes stack overflow, which silently corrupts FreeRTOS heap structures and manifests as crashes in completely unrelated tasks (e.g., the display SPI task).

### Disk Image Write Test Suite (native)

`pio test -e native -f native/test_disk_write` runs the disk-image write verification suite for
D64/D71/D80/D81/D82/DNP on the development host. It needs VICE's `c1541`; set the `C1541` env var if
it is not on PATH.

**Read `test/native/test_disk_write/README.md`** — it is the authoritative reference for how to run
the suite, what it requires, how to read its output, and the two traps that previously produced
green results which meant nothing (c1541's silent BAM repair, and `seekEntry()`'s stream-position
fast path). This entry is only a pointer; do not duplicate the detail here, it will drift.

Status: `format()` produces a valid image on all six formats (D64/D71/D80/D81/D82/DNP); suite is
105 cases, 100 passing, 5 deliberate scenario skips — write, delete and unscratch, each run once
per format. Nine engine bugs found and fixed — findings in
`docs/superpowers/findings/2026-08-05-disk-write-findings.md`. Tests blocked by an open finding are
`TEST_IGNORE_MESSAGE`'d citing it, with the body intact — lift the guard and re-run to verify a fix.
`N0:name,id[,track_count[,error_info]]` creates 40/42-track D64, 81-track D81 or multi-track DNP.

`lib/meatloaf` compiles for the host because `meat_media.h` guards its `device/iec` includes behind
`TEST_NATIVE`. Keep new `lib/meatloaf` code free of device-layer includes or the native suite stops
building. The `[env:native]` config lives in `platformio.ini.sample` because `platformio.ini` is
gitignored.

### PlatformIO invocation traps (this machine)

- **`pio` is not on PATH** — use `~/.platformio/penv/Scripts/pio.exe`. A bare `pio` fails with
  "command not found" but a wrapping pipeline can still exit 0, so the build looks like it ran.
- **Never pipe `pio` through `| tail`/`| head`** — it discards the error text and leaves only the
  summary, so a failure looks unexplained. Redirect full output to a file, then grep it.
- **"Access is denied" on `program.exe`** at the native build step means a previous test binary is
  still running and holding the file: `Get-Process program | Stop-Process -Force`. It reads as a hang.
- **Adding/removing a component source file needs `.pio/build/<env>/CMakeCache.txt` deleted** — the
  source glob is cached, so a removed file still errors with "Source not found".

## Important Notes

- **A software fast loader is identified by a CRC-16 with the REFLECTED polynomial `0xA001`, initial value `0xFFFF`** — AVR libc's `_crc16_update`, which sd2iec calls `crc16_update`. Ported as `iecCrc16Update()` in `lib/bus/iec/fastload.cpp`; verified against the published vectors (`0x4B37` for `"123456789"` from `0xFFFF`, `0xBB3D` from `0`). **No `esp_rom_crc16_*` variant can reproduce sd2iec's published constants** — they are all `0x1021` based — so a table of loader CRCs is worthless without this exact routine. The earlier `esp_rom_crc16_be` hash in `driveMemory` was never comparable with anything and has been removed.
- **Four things about that CRC are load-bearing and each one silently breaks detection on its own.** (1) **Writes to address 119 and to `0x1C06`/`0x1C07` must not reach the CRC** — the first is a 1541-style device-address change, the others are the VIA timer, and neither carries loader code; a loader preceded by one of them hashes differently than every table says. (2) **The table is consulted after EVERY `M-W`, not only at `M-E`** — a loader is recognisable part way through its upload while later blocks keep adding to the CRC. (3) **`previous_loader` is required for multi-stage loaders**: FC3 and GEOS upload once and then send a second `M-E` with nothing in between, so that round detects nothing and must fall back to what the previous round found. (4) **GI Joe has no end-of-upload CRC at all** — it is uploaded in a dozen different chunkings — and is matched mid-stream on CRC `0x38A2` arriving together with a `0x60` byte.
- **Detection must see an `M-E` even when something else consumes it.** `IECFileDevice::isFastLoaderRequest()` runs the CRC feed and `memExec()` BEFORE the `m_uploadCtr` signature matchers, because a matcher that claims the command would otherwise leave the detector's CRC accumulating into the next loader's upload. The two mechanisms are deliberately both alive: the signature matcher owns Epyx, AR6, FC3, Hypra-Load and SpeedDOS (it is hardware-proven and it also sets `m_channel`/`m_eoi`), the CRC path owns the rest.
- **`IECFileDevice::startFastLoader()` is called for every `M-E` that RESOLVED to a loader; an `M-E` that matched nothing goes to `fastLoaderNotMatched()` instead.** Before 2026-11-27 this note claimed `startFastLoader()` saw the unmatched ones too, and so did its header comment, but the dispatch only ever called it on `flMatched || flVariant != IEC_FLV_NONE` - an unrecognised `M-E` left no log line at all (found when a CMD HD GEOS boot hung with nothing logged after its `M-E`). `iecDrive::fastLoaderNotMatched()` now logs `M-E address[...] crc[...] - no known fast loader`; an unrecognised `M-E` plus its CRC is the only evidence of a loader that is not in the table yet. **Do not widen the `startFastLoader()` condition to get that log**: an unmatched `M-E` would then be offered to the catch-all claimers (Ultraboot, Spindle). A loader that is detected but not implemented returns false, which lets the `M-E` through so the computer falls back to the standard protocol instead of waiting for a transfer that never starts.
- **A CMD HD/FD's GEOS turbo is RESIDENT in its DOS, so CMD's GEOS drivers upload nothing** (`CmdHdDos::cmdGeos()`). gateWay's `HardDrive` and `HD1581` drivers (disassembled out of `GEOBOOT` on `hdbackup.dhd` partitions 20 and 38) send `GEOS\0` once per drive, then `M-E $040F` on every turbo entry, and speak exactly the 1581 GEOS command set (`$049B` init, `$04CC` read, `$047C` write, `$032B` status, `$031F` transmit, `$04B9` flush, `$0457` quit). With no upload there is no CRC to detect, so `GEOS` arms the detector with `IECFastLoadDetect::setResident(IEC_FLV_GEOS_S23_1581, IEC_FLRX_GEOS_CMDHD)` and the existing previous-loader fallback and `0x040f` handler row start `runGeosLoader()`; any later `M-W` clears it, as it clears every previous-round detection, and so does a bus RESET (`IECFileDevice::reset()`; GEOS re-sends `GEOS` when it boots). `GEOS` answers 31 on any other DOS, and on a CMD image too when no session could run (a build without `EXTRA_FASTLOADERS`, or the GEOS family disabled). With `VD+` the command is intercepted before VICE's DOS, since a CMD image then bypasses `CmdHdDos`; the session reads its blocks through `m_vdrive` (not hardware-tested). **The bytes are the 1581-2.1 layout, not GEOS 2.0's** - the 2 MHz variant died at the very first status byte (the C64 misread the length and clocked for bytes that never came, which Meatloaf then received as an all-zero command). **The timing is `IEC_FLRX_GEOS_CMDHD`, derived from the driver's own C64 routines, not sd2iec's**: its send stores bit pairs at 9.1/22.3/33.5/43.6 us after the start edge (PAL; x0.963 NTSC) and its receive reads at 10.2/18.3/28.4/38.6 us, so samples sit ~1.5 us after each store and writes ~1 us after each read, leaving 6-10 us of margin. That absorbs ONE ~4 us stall per byte, not two: a late start-edge detection plus a stall at the same sample would exceed the 7.1 us NTSC lead at sample 3. **Only PAL has been tested.** The sd2iec points left 3-4.5 us and failed one boot in two to three. **Hardware-verified 2026-11-27** (fujiloaf-rev0 + C64 Ultimate, VDrive off): `/sd/hdbackup.dhd` partition 20 (HardDrive driver, native) booted to the gateWay desktop 3/3 and partition 38 (HD1581 driver, 1581-type) 2/2, each a full 462-command turbo session. Opening and saving files inside gateWay was NOT tested - GEOS reads the keyboard and mouse itself, so neither can be injected over the U64 REST API.
- **A fast loader's timed loop must touch nothing in flash, and `noInterrupts()` does not make it uninterruptible.** Measured on fujiloaf-rev0 with a cycle-count probe around each GEOS sample point: normally 12 cycles late, sometimes ~960 (4 us) - enough to sample the next bit pair, which showed up as single flipped bits in command bytes (`$04CC` read as `$044C`, `$031F` as `$831F`). Two causes, both fixed: (1) **flash**: the GEOS timing tables were `const` (flash rodata) and `IECBusHandler::isResetPinIdle()` - called on every iteration of every loader's edge-wait loop - was not `RAMFUNC`; a flash cache miss on a PSRAM board stalls for microseconds. Tables are now `DRAM_ATTR`, `isResetPinIdle()` is `RAMFUNC`, so are the GEOS block loops that run between timed bytes (`geosWaitCLK`, `geosTransmitByteWait`, `geosTransmitBuffer`, `geosReceiveBuffer`, `geosReceiveLenBlock`), and the waits are integer half-microseconds instead of `timer_wait_until(x / 2.0)` (software double maths between two samples). Check with `xtensa-esp32-elf-objdump -d` that a loader's byte routines reference no `0x3f4xxxxx`/`0x400dxxxx`-`0x403fxxxx` address. (2) **level-4/5 interrupts**: `noInterrupts()` is `portDISABLE_INTERRUPTS()`, which masks only up to level 3, so the ESP32's high-priority interrupts (e.g. the DPORT access workaround, `CONFIG_SOC_DPORT_WORKAROUND_DIS_INTERRUPT_LVL=5`) still stall the bus task by up to ~4 us even with every flash access gone. That one cannot be switched off from here, so **a protocol with no per-bit handshake needs its sample and write points placed for the most margin the computer's own code allows**, not copied from an AVR implementation whose latency is near zero. Every other software loader in `lib/bus/iec/protocol/` has the same exposure and none is hardware-verified. **Unverified limit: native partitions over 127 tracks** - the driver flags a link-only read by setting bit 7 of the `$04CC` track byte (the following `$031F` sees that byte left in the command buffer and sends 2 bytes), and the session masks bit 7 off, so a full read of track 130 is indistinguishable from a link-only read of track 2. How a real CMD HD resolves that is not known. `test/native/test_fastload_detect` covers the detector half; the DOS and session half are hardware-only.
- **Wheels 64 on a CMD HD image (`/sd/wheels64en.dhd`) UPLOADS its drive code**, unlike gateWay: `M-W $0300-$05FF` then `M-E $0300`, CRC `$E885` (HD native; `$4ECA` emulation) = `IEC_FLV_WHEELS_S2`, then bare `M-E $0300` re-entries (logged `crc[FFFF]`). Three defects stopped it, all in the session/byte layer, none in detection: (1) **`IEC_FLRX_WHEELS_2MHZ` was wired to the Wheels 4.4 1581 byte routines**; sd2iec's `RXTX_WHEELS_2MHZ` is `{ geos_get_byte_2mhz, geos_send_byte_1581_21 }`, the GEOS layout, so every command decoded as garbage and Wheels reset the C64. (2) **Timing**: with sd2iec's points the kernel loaded but crashed at a different address each boot (`Error near $0033`, `$04FC`). The HD entries now use `IEC_FLRX_WHEELS_CMDHD`, derived from Wheels' own C64 code in `SYSTEM1`: its send (`$5970`) writes pairs at cycles 9/22/33/43 after pulling CLK, exactly gateWay's, so it reuses the GEOS_CMDHD receive points; its receive (`$5826`) reads at cycles 12/20/30/40, ~2 us later than gateWay's, so it gets its own send points (1/13/21.5/31.5 us, hold 43.5). The FD and Wheels 128 entries keep sd2iec's timing - their C64 code was not read. (3) **`geosWaitCLK` fed the watchdog with `interrupts(); noInterrupts();` unconditionally**, but the sessions call it with interrupts ON, so a session ending in that wait (reset, idle computer) returned with interrupts masked and the interrupt watchdog rebooted the board; it now feeds only when `!haveInterrupts`, as `IECBusHandler.cpp`'s waits do. That also covers the GEOS session. `runWheelsStage2Loader()` logs `wheels s2: quit/ended ... after N commands` plus its last 8 commands once the bus is released; the print must come after `interrupts()` - a `Debug_printv` with interrupts off `abort()`s in newlib's lock. **Wheels needs an REU**: without one it stops at `Wheels requires ram expansion`; enabling the U64's REU took a full `machine:reboot` before Wheels saw it. **Hardware-verified 2026-11-28** (fujiloaf-rev0 + C64 Ultimate, PAL, 2 MB REU): `LOAD"STARTER",8` / `RUN` reaches the input-driver dialog after 66 + 159 + 12 clean commands. The desktop itself, file operations, writes, and the stand-in answers to `NATIVE_FREE`/`GET_CURRENT_PART_DIR` (`$FFFF`, 18/1/1 - wrong for a native partition, whose root header is 1/1) are NOT yet tested.
- **`IECBusHandlerInternal.h`'s globals are one definition, not one per file.** `IECBusHandler.cpp` defines `IEC_BUSHANDLER_DEFINE_GLOBALS` before including it and so provides them; every other file gets `extern`. **Never turn them back into file-scope statics in that header** — every translation unit would get its own copy, so `timer_init()` in one file leaves another file's `timer_cycles_per_us_div2` at zero and every `timer_wait_until()` there returns IMMEDIATELY, and the `haveInterrupts` flag that `waitPinDATA`/`waitPinCLK` read to decide whether they may feed the watchdog goes out of step with the `noInterrupts()` that set it. The deleted `protocol/_protocol.h` had exactly this defect.
- **The pin accessors are definitions in `IECBusHandlerInternal.h`, not declarations, and they are `inline __attribute__((always_inline))`**: every pin access in a bit loop is a register access, not a call. That costs ~7.4 KB of IRAM on lolin-d32-pro (measured 2026-12-16), paid for by `CONFIG_SPIRAM_CACHE_LIBTIME_IN_IRAM` being OFF (see the IRAM note below). Do not drop to plain `inline`: at `-Og` it leaves an out-of-line copy per translation unit in IRAM. Any file that calls them must include `IECBusHandlerInternal.h`, which is why `IECHost::currentLevels()` lives in `IECHost.cpp` and not inline in `IECHost.h` (console code includes that header). `isResetPinIdle()`, `readPinRESET()` and `readPinSRQ()` are inlined the same way (487 bytes of IRAM on lolin-d32-pro).
- **Turbodisk's first block is a judgement call, not a fact.** sd2iec sends the two load-address bytes on their own and then still streams a full 254 bytes out of the same 254-byte sector buffer starting two bytes further in, so its last two bytes come from the next buffer in the array rather than from the file. Either the receiver wants 2 + 254 = 256 bytes of file on that block and sd2iec has a benign over-read, or it wants 2 + 252 and discards two. `transmitTurbodiskBlock()` takes the first reading and reads 256 bytes for the first block. **If a Turbodisk load is correct through byte 253 and corrupt from 254, the other reading is right** and the fix is the one constant.
- **`IEC_FLV_*` (variant) and `IEC_FP_*` (family) are different id spaces and both are needed.** A family is a bit index in the enable mask — what a user turns on. A variant is one concrete uploaded routine; several share a family (FC3 has load/save/freezed, GEOS one per drive type and version). The variant numbering mirrors sd2iec's `FL_*` exactly so its tables transcribe without re-numbering, and `iecFastLoadFamily()` is the one place that maps between them.
- **IEC timing is critical**: Code changes in bus handlers can break compatibility
- **PSRAM availability**: Some boards have PSRAM (ESP32-WROVER), others don't (ESP32-WROOM32). Adjust memory allocation accordingly.
- **Filesystem first**: Always upload filesystem before testing WebDAV or web features
- **URL parsing**: The right-to-left URL resolution is fundamental to how streams compose
- **Device IDs**: Drive 8 is default, but device can respond to multiple IDs (4-30) simultaneously
- **Network Service Discovery**: Use `mdns://` to browse available network services via mDNS
- **mDNS PTR queries**: Meta-queries for service discovery use `_services._dns-sd._udp` PTR records
- **URL cache fragments**: Network streams can enable SD caching with `#cache=sd`. Add `&refresh=1` or `&force=1` to bypass cache. Cache logic lives in `MFile::openStreamWithCache()` and uses `PeoplesUrlParser::fragmentValue()` for parsing. FTP files are always cached on SD. A copy is written as `.part` and renamed once it is whole, so a download that breaks off is never kept.
- **A `read()` that answers 0 does not mean the whole file arrived**: a connection that broke off looks the same. Anything that stores what it read from a stream must ask `MStream::isWholeFile(total)` afterwards. It goes by the size when there is one, because FSP and SFTP set no error, and by `error()` when there is none.
- **A cache must hand back BYTES, never a decoded stream — `MSession::CachedFile::openStream()` resolves its SD path with `MFSOwner::File(path, /*default_fs=*/true)`.** A cache entry is stored under the remote file's own NAME, so resolving it normally re-applies extension sniffing and `getSourceStream()` then wraps it in a decoder: caching `xmasdemo.rp9` produced an `ArchiveMStream` over the cached bytes, with an empty `pathInStream` so it was never seeked to an entry, reporting `size() == 0` and reading nothing. The CALLER's own decoder then bid on zero bytes and reported `Unrecognized archive format` — a failure that names the archive layer while the fault is two levels down in the cache. **The caller is the one that knows what the content is and wraps its own decoder; the cache must be transparent.** This affected EVERY container with a recognised extension (`.rp9`, `.zip`, `.d64`, `.gz` …) on any protocol, and was invisible for extension-less files, which is why FTP `hex wedge` and `cp ccgms` had worked. `default_fs=true` forces `defaultFS` for both target and source and is the established "raw bytes" primitive — `driveMemory::setROM()` reads its ROMs off `/sd` the same way.
- **`Unrecognized archive format` with `srcSize[0]` in the same line means the SOURCE is empty, not that the archive is bad.** `Archive::open()`'s failure line prints the first bytes with the source's size and position for exactly this reason; an empty `first bytes[]` with `srcSize[0]` says nothing ever reached libarchive. A `seekOk[0]` on the preceding line is the same signal one step earlier. Check the source stream before suspecting the format code.
- **SessionBroker stack size**: Must remain at 8192 bytes minimum — HTTP/TNFS network operations require the full depth. Stack overflow here causes seemingly unrelated FreeRTOS crashes.
- **Drive count**: `iecFuji` holds 8 drives (`_fnDisks[8]`) plus `iecMeatloaf` is a 9th drive — all call `begin()` → `setROM()`. The shared ROM cache ensures only one copy of each ROM is loaded regardless of drive count.
- **NFS keep-alive disabled**: `NFSMSession` sets `keep_alive_interval = 0`. NFSv3 is stateless so keep-alive is unnecessary, and calling it while the IEC task is doing NFS I/O causes concurrent libnfs socket access → heap corruption. Any stateless protocol session should disable keep-alive the same way.
- **`console.printf()` in I/O loops**: With `ENABLE_CONSOLE_TCP`, `console.printf()` sends data over a TCP socket from whatever task calls it. Calling it from the IEC task (core 1) during network I/O creates unprotected concurrent LwIP socket access → heap corruption. Use `Debug_printv()` (UART only) inside I/O hot paths instead.
- **Console baud rate**: `monitor_speed` is 2,000,000 baud. Every board sdkconfig must have `CONFIG_ESP_CONSOLE_UART_CUSTOM=y` and both baudrate keys set to 2000000 (modern block + legacy compat block). The console UART uses `UART_SCLK_DEFAULT` — never `UART_SCLK_REF_TICK`, which is limited to ~250 kbps.
- **HAGL display guard**: HAGL is only compiled when `PIN_TFT_MOSI` is defined in the board's pinmap. Boards with `ENABLE_DISPLAY` but no wired display must have all six `CONFIG_MIPI_DISPLAY_PIN_*` values set to -1 in their sdkconfig to prevent GPIO conflicts at boot.
- **`esp_ping_new_session()` OOM**: The ping task stack is allocated from internal DRAM by `xTaskCreate`. **There is no PSRAM fallback** — `CONFIG_FREERTOS_TASK_CREATE_ALLOW_EXT_MEM=y` is set on all PSRAM boards but is not an effective option on this IDF (see "Task stacks are internal-DRAM only" above), so creation genuinely fails when internal heap is too fragmented. Always check the `esp_err_t` return of `esp_ping_new_session` before calling `esp_ping_start` — a NULL handle causes a hard fault.
- **Reading a config node with `value()` is an `abort()` waiting for a stale `devices.json`, and `contains()` does not prevent it.** ESP-IDF is `-fno-exceptions`, so every nlohmann type error terminates the device instead of throwing: `value()` on a node that is not an object is **type_error.306**, a field that will not convert to the default's type is **302**, a non-const `operator[]` writing through a node that is neither null nor an object is **305**, and `it.key()` on an iterator over a primitive is **207** — nlohmann iterates a primitive happily, yielding one element. `contains()` answers false for a non-object, so it guards the CONTAINER and says nothing about the type of the field it found; that is exactly what all five call sites had. Use **`json_int()` / `json_str()`** (`lib/config-ml/mlConfig.h`), which check `is_object()` and then the field's own type. `mlConfig["key"]` itself is already safe — it returns a static null on a miss. **Measured 2026-09-16**: a board whose flash `/.sys/devices.json` still held the older `"ps2": 0` shape (a number where `{"enabled": 0}` now goes) boot-looped inside `PS2KeyboardDevice::reloadConfig()`, which `main_setup()` calls at `src/main.cpp:301` **before the console exists** — so there was no way to intervene, and the only recovery was a reflash. The boot log now reads `ps2: config node is [number], not an object -- keyboard disabled`, which is what settled 306 against 302; the backtrace alone cannot, since `value<int>(char const(&)[8], int&&)` is the same frame for both. The shipped templates under `data/BUILD_IEC.*/` all carry the object shape, so **this is an upgrade-path defect** — only a board carrying a `devices.json` written by older firmware reaches it, which is every board that has ever saved config. The other four sites (`led_strip` ×2 in `DisplayLEDs::start()`/`reloadConfig()`, `iec.<devnr>` ×2 in `iecDrive::reloadConfig()`/`restoreActiveFromConfig()`) read SIBLING keys of that same object and were fixed together: fixing only ps2 would have flashed a board that boot-looped in `led_strip.cpp` instead, and `restoreActiveFromConfig()` runs on the real-time IEC bus task's RESET path. `PS2KeyboardDevice::persistConfig()` had the 305 form of it, so the very config that aborted the boot would also have aborted the first save.
- **`nlohmann::json` and internal heap**: `nlohmann::json` default-allocates all node objects (map entries, string objects, array slots) from `malloc`, which on PSRAM boards falls into internal DRAM for small objects. Use `psram_json` (defined in `lib/config-ml/mlConfig.h`) for any long-lived JSON trees. ESP-IDF compiles with `-fno-exceptions` — do not use `throw` in allocators; use `abort()` instead. For the same reason never use `std::stoi`/`std::stof` on input from the C64 or the network: they throw on malformed input, which becomes `std::terminate`. Use `strtol` and validate `*end == '\0'`.
- **`MFile::exists()` for local paths**: Uses `stat()` when `scheme` is empty. Media filesystem subclasses (D64, archive, etc.) that set `_exists = true` in their constructors are overridden for local paths — only actual on-disk existence matters. Network paths (non-empty scheme) still use `_exists` since `stat()` doesn't apply to remote resources.
- **Existence checks: use `exists()`, never a trial stream open**: network stream `open` can be lazy — `fsp_fopen` succeeds for ANY name (only `fsp_stat` tells the truth), so `getSourceStream()!=null && isOpen()` is NOT proof a file exists. Filesystems that can check for real must override `exists()` (FSPMFile stats `path` — NOT `pathInStream`, which is empty for plain files).
- **WebDAV local path routing (`webdav_mfile()`)**: a path that exists locally (`stat()` succeeds) is a `FlashMFile`, never a media filesystem, so `.d64`/`.gz` existence is real and no `.config` probe is paid. A missing path goes through `MFSOwner::File()` only when some parent folder holds a `.config`; if the result has a non-empty `scheme` it is a network redirect and is used, otherwise it falls back to `FlashMFile`. (Before 2026-11-28 every path went through `MFSOwner::File()` first - 30-150 ms per request on SD.)
- **Config JSON split**: `config.json` holds all settings except the `"devices"` key. `devices.json` holds `{"devices": {"iec": {...}, "ps2": 0, ...}}`. `mlConfig.save()` detects dirtiness automatically — it hashes the current `config`/`devices` sections and compares against the hash captured at the last load/save, writing (and rehashing) only the file(s) that actually differ, or nothing at all if neither changed. There are no dirty flags to set; just mutate `mlConfig.data()` and call `save()`.
- **HTTP error responses**: `send_http_error()` must call `httpd_resp_set_status()` before sending the body — ESP-IDF defaults to 200 OK if status is never explicitly set. A missing `.html`/`.xml`/`.json` page goes through it too, so the custom page in `error/` is served with that status; `send_file_parsed()` gets the error number from there and answers in plain text when that page is missing, which keeps the two from looping. A page that exists only gzipped (`index.html.gz`) is served as it is.
- **`.config` redirect in HTTP server**: `send_file()` tries flash first, then falls back to `MFSOwner::File(uri)` so paths under mount points (e.g. `/zimmers.net/pub/00INDEX`) are fetched via the network URL from the parent `.config` `base_url` rather than returning 404.
- **Console/task-stack architecture (verified July 4 2026, updated July 22 2026)**: Task stacks are internal-DRAM only — `xTaskCreate` has NO PSRAM fallback (proven: 16 KB and even 6 KB creations failed with 3.7 MB PSRAM free), and creation can fail from FRAGMENTATION even when aggregate free heap looks fine — check `heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)`, not just free size. Therefore: (1) all console commands run on one refcounted 16 KB `console_exec` task (`Console::runCommand`/`runOnExecutor`, serialized by mutex), created on first console activation via `execAcquire()` and deleted when the last session releases; `runOnExecutor(std::function<void()>)` is a sibling of `runCommand()` for system code that needs the same deep-stack headroom without a registered command (e.g. the boot-time network-drive retry in `main.cpp`); (2) the I/O shells are small persistent boot-created tasks — `console_repl` 6 KB (dormant in `fgetc()`, REPL loop on first byte, dormant again on `exit`; the task is never re-created), `tcp_session` 4 KB (fed by the listener via task notifications), `console_tcp` listener 2.5 KB (rebinds on any failure, never exits); (3) `exit` AND `reboot` are intercepted directly in the I/O shells (`repl_task()`/`execute()` in `Console.cpp`) so both work even when the executor can't be created or is busy — both commands live in `CoreCommands.cpp`, registered via `registerCoreCommands()`; (4) stdio is per-task — the executor adopts the TCP stdout tee around remote-origin commands; (5) `exit` command logic uses `console.execOrigin()` (ORIGIN_SERIAL vs ORIGIN_REMOTE), never task identity. Budget: `bus_iec` stack is 20480 (ps HWM showed <800 B used; re-check after heavy C64 sessions). `esp_wifi_init()` is the single largest internal-RAM consumer at boot (~66-80 KB, plus it roughly halves the largest contiguous free block) — see the July 22 2026 changelog entry for the full set of tuned `CONFIG_ESP_WIFI_*`/`CONFIG_ESP32_WIFI_*` buffer-count keys (now in every board sdkconfig plus `sdkconfig.defaults`/`.esp32s3`), which recovers ~24 KB with no observed throughput regression. The web server stays fully lazy (`www_lazy` port-80 listener + transparent loopback-proxy handover on first access). IEC (priority 17, core 1) outranks every service task (core 0, priority ≤ 12).
- **The lwIP `tcpip` task is pinned to core 0 on every board** (`CONFIG_LWIP_TCPIP_TASK_AFFINITY_CPU0=y` plus the legacy `CONFIG_TCPIP_TASK_AFFINITY_CPU0`, in all board sdkconfigs and both `sdkconfig.defaults` files, 2026-11-25). It runs at priority 18, ABOVE `bus_iec` (17), and IDF leaves it unpinned by default, so it could be scheduled onto core 1 and preempt the bus mid-transaction. Core 1 is the IEC task's alone. **A bus that drops commands is not evidence against this**: the drops on fujiloaf-rev0 (C64 `?DEVICE NOT PRESENT`, ST=-125, every build back to July and with or without the pin, and nothing in the Meatloaf log because the transaction never reached `executeData`) were a LONG IEC CABLE. A short cable gave 3 x 500 `M-R` commands with 0 timeouts, while the long one had dropped after 7-317. With the long cable Meatloaf also broke traffic to the Ultimate's own drive 9 unless it was taken off the bus with `iec sleep`. Check the cable before you bisect firmware.
- **Web server structure**: `lib/www/` is organized into subdirectories by concern. The lifecycle class is `HttpServer` (`lib/www/web_server.h`), global instance `httpServer`. Sub-module handlers are plain free functions — not class methods: `proxy_handler`/`proxy_register` in `lib/www/proxy/proxy.h`, `ws_handler`/`ws_send_all`/`ws_register` in `lib/www/ws/ws.h`, `webdav_handler`/`webdav_register` in `lib/www/webdav/handler.h`. `ws_command.h/cpp` lives in `lib/www/ws/`. File-serving helpers (`send_file`, `send_file_parsed`, MIME utils) are file-scope statics in `web_server.cpp` — not class methods. Two members of `HttpServer` are public for use by sub-modules: `s_server` (needed by `ws_send_all`) and `send_http_error()` (needed by webdav and proxy handlers).
- **HTTP proxy**: `/proxy?<url>` endpoint in `lib/www/proxy/proxy.cpp` forwards the request with the same method, probing a known header list and stripping `X-` prefixes (so clients can pass `X-Authorization` to bypass CORS restrictions). `esp_http_server` has no per-header enumeration API — there is no server-side equivalent of the client-side `HTTP_EVENT_ON_HEADER`. The known-header probe list is the correct pattern.
- **SQLite FTS and `locate`** (`lib/console/Commands/VFSCommands.cpp`): The scan `db` handle must be closed before calling `updatedb_fts_rebuild()` — `sqlite3_shutdown()` inside the rebuild returns `SQLITE_BUSY` when a connection is open, silently failing to swap in the PSRAM allocator. `locate` detects leading wildcards or `?` in the search term and uses LIKE directly (FTS5 only supports trailing `*` prefix queries); if FTS returns 0 results it falls back to LIKE. `updatedb_fts_rebuild()` always calls `updatedb_compress_gz()` at the end so `/sd/.locate.gz` stays in sync after every index build.
- **`gzip` / `unzip` commands** (`lib/console/Commands/VFSCommands.cpp`): `gzip <src> [dst.gz]` compresses any file at level 9 with a PSRAM buffer and 512 KB progress intervals. `unzip <archive> [dest]` extracts any libarchive-supported format (zip, tar, gz, 7z, rar…) showing per-entry size and byte progress for large entries. Both work on flash and SD. `unzip` is excluded from `MIN_CONFIG` builds (no libarchive).
- **Writing into disk images**: SAVE into D64/D71/D81/DNP (and DHD partitions) is supported via the MStream path — streamed one block at a time with CBM-style allocation (first block nearest the directory track, file/directory interleave, BAM updated per block, rollback + `72,DISK FULL` on failure, directory extended on the directory track only). The old blanket `media_image` write block in `drive.cpp` is now gated on `!isWritable || pathInStream.empty()`. Write errors surface AFTER close: `iecChannelHandlerFile`'s destructor maps `m_stream->error()` to the drive status.
- **Media stream `mode`**: `MFile::getSourceStream()` sets `decodedStream->mode` (it is otherwise uninitialized) and opens the CONTAINER chain `in|out` ("r+") when writing a file inside an image — plain `out` would truncate the image on flash/SD.
- **PIO lib builder skips `.c` under `lib/meatloaf`**: C sources there are silently not compiled (pre-existing example: `gcr/nibread.c`). Any C code the meatloaf lib needs must live in an ESP-IDF component (that is why the tapclean tape engine is `components/tapclean/`). Remember the CMakeCache delete trick after editing a component CMakeLists.
- **CMD media images (DHD, D1M/D2M/D4M)**: `DHDImageRegistry` (lib/meatloaf/media/hd/dhd.h/cpp) keeps per-image partition tables + the "currently selected partition" (default partition on first use). `getFile()` (shared `DHDCreatePartitionFile()`, used by `dhdFS` and `dxmFS` in media/disk/dxm.h) returns a `D64MFile`/`D71MFile`/`D81MFile`/`DNPMFile`-based wrapper decoding through a `DHDOffsetStream` window at the partition offset — a D1M thus resolves to D81 or DNP by its partition type. HD images: system partition scanned on 64 KiB boundaries ("CMD HD" boot magic), table at sys+65536, **a maximum of 254 partitions**, numbered 1-254 (table entry 0 is the system partition, which supplies the disk label and holds the partition table; its type byte is `$FF` in every real image). **There is no entry 255** — `vdrive.c:1180` caps at 254 ("CMD HDs can access 254 partitions (255 is system)") and `vdrive.c:1201` remaps physical entry 0 onto *logical* slot 255, so VICE's "255" is that same system partition under a different numbering, not a 255th user partition. Reading entry 255 goes 32 bytes past the real table and can fabricate a phantom partition. **Entry 0 IS listed** — by `LOAD"$=P"` (extension `sys`) and by the `partition` console command (type `SYS`) — because it is a real table entry, but `DHDImageRegistry::select()` refuses partition 0 outright, so it can never be mounted by number, by name, or via `CP0`. Two consequences of listing it: `parts` is never empty, so "is there anything mountable" must count entries with `number != 0` (that is what the "No usable partitions" guard does), and the default-selection fallback must pick the first USER partition, never `parts[0]`. FD images: fixed system partition (0x640/0xC80/0x1900 blocks for D1M/D2M/D4M), "CMD FD SERIES" magic, table at sys+2048, 31 partitions. `CP<n>` (drive) and the `partition` console command are the ONLY ways to change partitions — matching the real CMD HD, which does not switch on LOAD or CD. `LOAD"$=P"` lists them. A partition name or number as the FIRST in-image path component binds THAT PATH to that partition (`DHDResolvePartition()`) so LOAD/SAVE/listing can cross partitions — but it never calls `select()`, so it does not change what the image has selected. Resolution order: in-range number, then `byName()`, else it is a file — **a file wins over a same-named partition** (since 2026-11-30; `DHDRootHasEntry()` / the `isEntry` predicate checks `<container>/0/<name>` - 0 is the selected partition, so the check cannot recurse), and the partition stays reachable by number. C64 OS's IDE64 installer names the partition `C64OS` and puts `C64OS` at its root; `LOAD"C64OS"` must load the file. The same rule applies to IDE64 CFS (`hddResolvePartitionIn()`). **A partition NUMBER of 0 in a path means "the currently selected partition"** (`vdrive.c:1324`), NOT table entry 0, the system partition — never resolve 0 via `byNumber()`. **Three separate things are called "partition" here and must not be conflated:** `Image::selected` (which partition of the image is current), `Image::cached_part` (which partition the ImageBroker's cached stream decodes), and `D64MStream::partition` (the sub-partition WITHIN a decoded disk — a 1581 CBM / CMD native sub-partition, reached via `curPartition()`, and nothing to do with the CMD HD partition). Two mechanisms are BOTH required and neither works alone: `D64MFile::brokerUrl()` (overridden to append the partition number) makes `ImageBroker`'s rebuild resolve the right partition, and `normalizePath()` disposes a stream cached for a different one — the broker keys on the container and cannot tell partitions apart. Without them the five operations that read the cached stream (`rewindDirectory`, `getNextFileInDir`, `isDirectory`, `exists`, `getCreationTime`) silently answer for the selected partition. `entryUrlFor()` (the other overridable `D64MFile` virtual) names the partition BY NUMBER in emitted entry URLs — names may contain `/`, spaces and PETSCII. No slash-based partition syntax is possible: `util_get_canonical_path()` collapses runs of `/`. Selection changes dispose the ImageBroker entry (`DHDImageRegistry::disposeCachedStream()`, whose key must mirror `ImageBroker::obtain()`) so listings re-decode.
- **IDE64 CFS images (.hdd) follow the same partition model as CMD images.** `HDDImageRegistry` (lib/meatloaf/media/hd/hdd.h/cpp) holds the per-image partition table and selection exactly as `DHDImageRegistry` does; `HDDResolvePartition()` binds a partition to a path without ever calling `select()`; `hdpart::` (media/hd/partition_select.h) is the one surface `CP<n>` and the `partition` console command both use. **Partition 0 means "the currently selected partition" in a path and is refused by `select()`, identical to DHD.** Two things are CFS-specific: (1) **there are two numbering spaces** — the raw table SLOT 0-15, which is how the 16-entry partition directory is laid out and what the boot sector's DP byte holds, and the partition NUMBER 1-N, which counts only VALID entries and is what paths, `CP<n>`, `$=P` and the `partition` command speak. `parse()` converts DP between them exactly once; nothing downstream sees a slot, and the numbering must match `HDDMStream::seekPartitionEntry()` entry for entry. (2) There is **no `cached_part`/`brokerUrl()` machinery and no dispose-on-select**, because `HDDMStream` re-derives its position from `seekDirectory(pathInStream)` on every operation, so a broker-cached stream carries no partition identity that can go stale. Only CFS-type partitions (`type == 1`) are selectable; unformatted, GEOS and reserved types are listed but refused.
- **The CFS boot sector's default-partition byte is `$03`, not `$01`** (`HDDMStream::BootSector`). The spec's table is colspan-encoded — `Unused` spans `$00-$02`, `DP` is `$03`, `@Last disk sector` spans `$04-$07` — and the struct had both `default_partition` and `last_sector` off by two. It was latent because every sample image in `.data/media/hdd/` has `$00-$03 = 00 00 00 00`. The corpus invariant that pins it: `@Last disk sector == @Partition directory backup + 1`, since the backup directory lives on the last sector of the disk.
- **`HDDMStream` must never call `HDDImageRegistry`.** The selection is written into `HDDMStream::selected_partition` by `HDDMFile` (`applyPartition()`), at all five sites that touch a stream: `getDecodedStream()`, `rewindDirectory()`, `getNextFileInDir()`, `isDirectory()`, and `exists()`. A registry lookup from inside the stream would need `MFSOwner::File()`, which `abort()`s under the native test stubs — and `FileContainerStream` sets `url` to a path ending in `.hdd`, so the lookup would fire. `selected_partition == 0` means "fall back to the boot sector's DP" — unambiguous precisely because partitions are numbered from 1 — and is what a directly constructed stream gets.
- **CFS stores FILE DATA in a data sector as four interleaved 128-byte columns** — file byte `n` of a sector sits at sector offset `(n % 128) * 4 + (n / 128)`. `HDDMStream::readFile()` must therefore read the sector WHOLE (`loadDataSector()`) and de-interleave it; the requested range cannot be read straight out of the image, and a partial-sector read cannot be de-interleaved at all. **Only file data is stored this way** — boot, partition, directory and tree sectors are all linear, which is exactly why listings, partition parsing and the tree walk worked perfectly for months while every byte of every file came back transposed (a PRG loaded with the right length and LISTed as nothing). The published CFS 0.11 spec documents the tree geometry (8 next-tree + 128 data pointers, 64 KB at depth 1 — which the code already had right) but says nothing about byte order inside a data sector, so linear was the natural wrong guess. Established empirically, three ways: de-interleaving turns a PRG into a BASIC program whose line-link chain walks correctly across sector boundaries (`$0801 → $0828 → $084F → …`), turns the `man` association tables into ordered text, and holds on Soci/Singular's OWN IDE64 image as well as a C64 OS one — two independently authored images, so it is the format and not a quirk of one image. **Do not "simplify" `readFile()` back to a direct read.**
- **The CFS block tree is fusecfs's layout, not a depth-first reading of the spec** (`HDDMStream::treePath()`): the 64 KB block number pos/65536 is written in bijective base 8, one 3-bit digit per level below the root, and each digit is BIT-REVERSED - the second 64 KB subtree is slot 4, not slot 1. The depth-first reading agreed only below 128 KB, so every file past 128 KB read zeros from there (measured on C64 OS's `1.08.UPDATE.CAR`; copied off the image after the fix it is byte-identical to a host reader following fusecfs). Reader and writer share `treePath()`, so only a test that inspects the slot (`test_write_crosses_128k_reads_back_and_uses_fusecfs_slots`) or real data can catch a change to it.
- **CFS writing follows fusecfs 2.0.4, the reference implementation, wherever the spec is silent** (`hdd.cpp`, "Writing"): only the ACTIVE usage bitmap is written (sector 0 or 1 of each 4096-sector group, chosen by the root-directory pointer's BITMAP bit); a bit per sector of the group, MSB first, SET = free, bits 0-1 the two bitmap sectors; file data is allocated from group offset 128, directory and tree sectors from offset 2. A scratch clears the attribute byte to free and frees the sectors - nothing goes to the deleted-files directory - and a directory sector left empty (not the first) is unlinked. The partition directory and its backup are never written. New entries are CLOSED=0 until `close()`; a write that fails (disk full) frees every sector it took and the entry. Free blocks are counted from the ACTIVE bitmap (`countFreeBlocks()` read sector 0 of each group before). Writes need the partition start pointer's WRITEABLE bit.
- **A CFS partition's `@End` pointer is EXCLUSIVE and `@Last disk sector` is the sector COUNT** (fusecfs: `sector < end`; real images put the backup partition directory exactly at the last partition's end, and on the last sector). Meatloaf had `@End` inclusive in the allocator, `freeSector()`, the free-block walk and the registry's size; the allocator now stops at `@End` whatever the bitmap says. A partition need not be whole 4096-sector groups.
- **CFS REL, links and partition admin** (`hdd.cpp`): a REL is a normal tree file with the record length at `$13` and a 3-byte size; holes read `$FF` at a record start, and a NEWLY ALLOCATED data sector of a REL must start with that pattern or a record sharing it with a written one reads `$00`. Links are followed transparently (in the middle of a path too; depth 8; relative to the link's folder, `/` = partition root); delete/rename pass `follow_last = false`. `LINK:` must be excluded from CBM `L` (lock). `CfsAdmin` works on the raw image (create grows the file when no gap fits; GEOS = reserved type-2 space only; pack moves partitions down and must rewrite EVERY absolute pointer in a moved CFS partition - CMD pointers are partition-relative, CFS's are not - with a partition past the image end as a barrier). An image with no CFS partition parses with nothing selected and its root opens, so `MD:new.hdd` then `partition:create` works.
- **`cp -r` opens every entry through its folder** (`entryAsFile()`, `VFSCommands.cpp`): resolving `<dir>/name` extension-sniffs the name, so C64 OS's `ft.prg.d64` (a 15-byte setting) became a D64 nested in the image. Inside an image the folder's MFile IS the image, and appending the name to its `pathInStream` lets the image's own decoder serve the bytes; on a host folder the raw resolver does. The C64 side has the same exposure for such names and was not changed.
- **A `.dnp` format fills 256-sector tracks and `N0:` keeps an existing `.dnp`'s size**: `initializeBlocks()` counted in `uint8_t`, so a native track's 256 sectors wrapped to 0 and `t <= 255` never ended - `N0:name,id,255` hung the drive with nothing logged. `N0:` without a track count on an existing `.dnp` now keeps its size (`prior_size`), as a CMD native partition does; it used to make a 16 MB image one track. A 16 MB format takes several minutes on SD.
- **A path component made only of `*`/`?` is not a partition reference** (`hddResolvePartitionIn()`, `DHDResolvePartition()`) — `byName()` honours wildcards, so a bare `*` matched the FIRST partition, `normalizePath()` stripped it from the path, and `LOAD"*"` became a listing of that partition's root instead of loading a file. A pattern carrying real name characters (`C64*`) still resolves a partition. Relatedly, `HDDMStream::seekEntry()` skips directories and separators when the pattern is all-wildcard, since the CBM "first entry" idiom means the first loadable FILE — a CFS partition root typically opens with the `%DELETED FILES%` directory. `D64MStream::seekEntry()` skips DEL entries for the same reason but does NOT skip subdirectories, so `LOAD"*"` in a DNP/DHD partition whose first entry is a directory still returns a listing (open).
- **`CP<n>` has three failure codes, split by WHAT failed** (`iecDrive::changePartition()`): **31 INVALID COMMAND** — reserved for media with no partition concept; **since 2026-11-29 a medium with no partition table (DNP, D64, a plain folder) answers like sd2iec — one partition, 1: `CP1`/`C<shift-P>1` give `02,PARTITION SELECTED,01,00` and change nothing, other numbers 77** (`CbmDos::cmdChangePartition()`; see the C64 OS notes below). **30 SYNTAX ERROR** — the argument is not a partition number: it did not parse, or it exceeds the one-byte range a CBM partition number occupies (`CP256` and up). **77 SELECTED PARTITION ILLEGAL** — it IS a well-formed number (0-255) that this image has no partition for. So `CP0` returns 77, not 30 — 0 is reserved for "the currently selected partition" and is therefore never a real partition — and so do all of 17-255 on a CFS image, whose table only ever holds 16 entries. The per-format bound on which partitions actually exist lives in `hdpart::select()` (CMD 1-254, CFS 1-16); `changePartition()` owns only the is-this-a-number-at-all check. **Beware the constant names in `include/cbm_defines.h`: `ST_SYNTAX_UNKNOWN` is 30 and `ST_SYNTAX_INVALID` is 31** — they do not read in numeric order, and using the wrong one silently emits the wrong status to the C64. Code 30 had no entry in `iecDrive::statusMessage()`'s switch until CP started using it, so it printed `30,UNKNOWN ERROR`; it now prints `30,SYNTAX ERROR`.
- **A `.p81` shares a P64's container and nothing else — it is MFM, not GCR.** `P81MStream` inherits the header, chunk stream, range decoder, seam overlap and track cache from `P64MStream`, and replaces everything downstream of the pulses: a fixed 2 µs cell (32 samples) instead of the 1541 clock/counter, `$4489` sync instead of ten 1 bits, CRC-16/CCITT instead of an XOR checksum, 512-byte sectors split into two CBM blocks, two sides, whole cylinders instead of half tracks (`cylinder = half_track - 2`), one speed zone. This was measured, not assumed — the pulse spacings on a real image are exactly 4/6/8 µs — and neither the P64 reference implementation nor VICE decodes a P64-1581 at all. **The P64 side bit is INVERTED relative to the head in the address marks: side 0 carries head 1.** Both surfaces decode cleanly either way, so only a block chain or a directory listing catches it being wrong; a full-disk CRC sweep will not. Mapping: CBM track 1-80 → cylinder `track-1`, block 0-39 → head `block/20`, physical sector `((block%20)/2)+1`, half `block%2`; chunk key `(side << 7) | (cylinder + 2)`, cache id `cylinder*2 + head`. To make this possible `P64MStream` now keys its chunk table on the RAW HTPx signature byte (side in bit 7) and exposes `imageSignature()`, `chunkKeyFor()`, `trackBufferBytes()`, `overlapBytes()`, `resetEmitState()`, `emitDelta()` and `loadSector()` as virtuals — `emitDelta()` is the seam between the two formats, taking one flux gap and producing bits.
- **A P64 is flux, not sectors, and a flux image cannot be held in RAM.** `P64MStream` decodes ONE track at a time and never materializes the pulse list — the reference implementation builds a linked list of `TP64Pulse` and then walks it, which is ~0.5 MB for one track and ~22 MB for an image, so the decode and the pulse→GCR conversion are folded into a single streaming pass (the range decoder emits positions in increasing order, which is the order the GCR logic consumes them in). **A P64 holds ONE rotation whose position 0 is wherever the imaging hardware started, not a gap, so the rotation is decoded with an OVERLAP** — the pulse stream is replayed with every position shifted a revolution later, continuing the same read-logic state, because a sector straddling position 0 is split across two ends of the bitstream that do not join (the bit cell phase at 0 is unrelated to the phase where the rotation ran out) and wrapping the sync scan is not enough. Remove that and a handful of sectors per disk — each with its data block past ~95% of the rotation — silently come back with bad checksums while the other 670-odd are perfect. Three more consequences that are easy to undo by accident: the track buffer must be CLEARED before each decode because bits are OR-ed into it and the one-track cache would otherwise leave the previous track's tail in the wrap-around region a sync scan reads; a weak pulse (`strength < 0x80000000`) must not update `last_position`, since it is a non-event rather than a shifted one; and `readContainer()` needs its own cursor into the decoded sector rather than `_position`, which is the position in the FILE being read — `G64MStream::readContainer()` indexes its sector buffer by `_position` and is therefore wrong for any file longer than one block. The GCR bitstream a P64 produces is NOT byte-aligned, so sector search is bit-resolution (ported from VICE's `gcr.c`); G64's byte-wise `findSync()` does not apply. Decoding a track costs a transient ~1 MB probability table, so P64 effectively requires PSRAM, and that table is `malloc`'d and NULL-checked rather than a `std::vector` because ESP-IDF is `-fno-exceptions`. Read-only, side 0, `.p64` only — `.p81` is a different geometry.
- **A decoder's working tables belong on the HEAP, never in a stack frame.** Task stacks here are internal-DRAM only and small — `console_exec` is 16 KB, `bus_iec` 20 KB — while a decompressor's tables are measured in tens of KB. `ArcDecoder` (LZW string table + Huffman tables, ~14.4 KB) was a local in `ARCMStream::extractEntry()` and rebooted the board on the first `.arc` entry read. **The frame is reserved on function ENTRY**, so the overflow happens before a line of the decoder runs and the fault lands wherever the next deep call happens to touch — in that case a `LoadProhibited` inside newlib's `memcpy` in `_fread_r`, with a NULL source and a length equal to the request. That signature reads exactly like a corrupted `FILE` and is worth recognising, because it sent a whole investigation into the heap: `_r` reaching the full request size with `_p` NULL is unreachable through newlib's own code, which looks like proof of corruption and is really just a smashed stack. **Reproduce the crash and read the panic line before theorising** — FreeRTOS names it outright (`***ERROR*** A stack overflow in task console_exec has been detected`), and a register-level reading of the earlier dump cannot get there. Allocate with `malloc` + a NULL check and placement-new (ESP-IDF is `-fno-exceptions`, so a throwing `new` is an `abort()`), the same pattern `p64.cpp` uses for its probability table and `components/tapclean` uses for its engine state.
- **Names are UTF-8 everywhere inside Meatloaf; PETSCII exists only at the IEC boundary.** `MFile::name`, `pathInStream`, entry URLs, `MStream::media_header` and `media_id` are UTF-8 whatever produced them. A media filesystem that reads PETSCII off the disk converts it ONCE, in `getNextFileInDir()`, **before the entry URL is built from the name** — so the name a listing shows is the name `seekEntry()` matches and the name that can be typed back. `iecChannelHandlerDir` (`drive.cpp`) converts to PETSCII on the way to the C64, and nothing else does. **`mstr::compareFilename()` is EXACT-match unless the pattern carries a wildcard** (case-insensitive `mstr::compare` is only reached in the wildcard branch), so both sides genuinely have to agree — a `LOAD"GAME"` works because `iecDrive` already `toUTF8`s the incoming PETSCII to `game`.
- **A literal destined for a C64 listing must be written LOWERCASE.** PETSCII `$41-$5A` map to UTF-8 *lowercase* `a-z`, so `toPETSCII2("game")` is `$47 $41 $4D $45` — what the C64 draws as `GAME` — while `toPETSCII2("GAME")` lands in the shifted `$C1-$DA` range and draws as graphics. This is why `media_header`/`media_id` literals (`"i2c bus"`, `"ide64"`, `"end of tape"`, `"cmd hd"`) are lowercase and why `PRODUCT_ID` is NOT used for the directory header — it stays uppercase because the status channel and the serial banner take it raw. Same rule as the `exec` command's PETSCII encoding.
- **`isCBM` (formerly `isPETSCII`) is a property of the CONTAINER, not of an entry.** It no longer describes an encoding; it says the entry came from CBM DOS media, which still governs two things at the IEC boundary: `extension` is already a CBM type field (from `decodeType()`) so the DIR/PRG synthesis must not run, and a CBM name may hold graphics characters that are U+E0xx in UTF-8 and round-trip exactly through `toPETSCII2()` — running them through `U8Char::encodeACE()` first would punycode them to `xn--…`. **Never read it off an entry**: entries are built by `MFSOwner::File(entryUrl)`, so their class is chosen by extension-sniffing their own name — `GAME` inside a D64 became a `D64MFile` while `GAME.PRG` became a `PRGMFile`, and the flag differed within one listing. That bug was found twice (`ark.cpp` patched it by accident in one format; `ls` still had it in 2026-08-17).
- **`toUTF8`, not `util_petscii_to_ascii_str`, for anything that must survive the round trip.** Both render the same glyph, but only `toUTF8`'s lowercase form comes back through `toPETSCII2` as the original byte. TCRT used the latter and had to change.
- **Two internal fields deliberately stay raw**: `HDDMStream::dir_label` and `HDDImageRegistry::Image::disk_label` hold the media's own bytes (native tests assert them), so their consumers — `media_header` and `hdpart::View` — convert. `DHDImageRegistry` converts at parse instead; the asymmetry is intentional and documented at both sites.
- **CBM directory entries store BLOCKS, not bytes** — there is no byte-size field anywhere in a D64/D71/D81/DNP/DHD directory. Every byte figure Meatloaf shows for a file inside an image is a derived over-estimate, and the two call sites deliberately disagree: `ls` uses `entry.blocks * block_size` (256/block, i.e. space occupied on disk) while `D64MStream::seekPath()` uses `entry.blocks * (block_size - 2)` (254/block, the data capacity). The TRUE size is only knowable by walking the block chain to its last block and reading its link bytes: `track == 0` marks the last block and the sector byte is the last-used byte index, so data = `sector - 1` bytes. Reads are correct regardless — the chain-end marker always fires before either over-estimate is reached — so a `cat`/`hex` that returns far fewer bytes than `ls` advertised is CORRECT, not a truncation bug (real example: `settings.ihf`, 1 block, `ls` says 256, actual content is 6 bytes). `seekFileSize()` (`meat_media.cpp`) does the exact walk but is deliberately commented out at the `seekPath()` call site: it costs one read per block per file (hundreds of RPCs over the network, thousands of block reads for one directory listing), which is why the estimate is used instead.
- **`getNextFileInDir()` must honor `rewindDirectory()`'s return value**: `if (!dirIsOpen && !rewindDirectory()) return nullptr;`. A failed rewind has ALREADY called `resetEntryCounter()` on the shared ImageBroker stream, so reading on hands back entry 0 forever while `dirIsOpen` stays false — an endless listing, not an empty one. This bites any implementation whose `rewindDirectory()` can fail AFTER resetting the counter, which is the `seekDirectory(pathInStream)` failure path in `D64MFile` and `HDDMFile` (both fixed). Other formats (archive, m2i, t64, tcrt, ark, lbr, lnx) only fail before the reset and cannot loop.
- **SD card mount/unmount** (`lib/FileSystem/fnFsSD.cpp`): `esp_vfs_fat_mount_config_t` MUST be zero-initialized (`= {}`) — it has five fields, the file's top-of-file `#pragma GCC diagnostic ignored "-Wmissing-field-initializers"` suppresses any warning, and a bare stack declaration left `disk_status_check_enable`/`use_one_fat`/`allocation_unit_size` reading stack garbage. **`disk_status_check_enable` stays off**: with it on, every file access sends the card a status command, and one failed answer can make FATFS remount the volume, so every file already open fails (`FR_INVALID_OBJECT`) and its unsaved data is lost. A pulled card is noticed anyway, because its reads and writes fail. `FileSystemSDFAT::stop()` unmounts, which writes NOTHING (`f_mount(NULL)` only drops the volume; a file's data, FAT and directory entry are written when it is closed or synced), and is called LAST in `main_shutdown_handler()`, after the bus and network sessions stop; `ESP.restart()` is `esp_restart()`, which runs registered shutdown handlers, so the console `reboot` is covered — a crash or power cut is NOT. The SDSPI mount retries 3× (dropping to `SDMMC_FREQ_DEFAULT / 2` after the first failure) because a single transient `ESP_ERR_INVALID_CRC` used to disable the card for the whole session. The SDMMC branch has no retry yet.
- **`CONFIG_FATFS_SECTOR_4096=y` is NOT an SD card setting** — it appears in every board sdkconfig and looks alarming, but in this IDF `FF_SS_SDCARD` is hardcoded to 512 and `FF_MIN_SS`/`FF_MAX_SS` come from `MIN`/`MAX(512, CONFIG_WL_SECTOR_SIZE)`. That puts FATFS in variable-sector mode, where it queries `GET_SECTOR_SIZE` and gets the card's real 512. Do not "fix" it.
- **Tape images (.tap/.dmp/.htap)**: decoded by the vendored TAPClean engine (`components/tapclean`, ~90 loader scanners incl. Cyberload, Visiload, US Gold, Novaload, Freeload and a Meatloaf-added Turbotape-64-fast scanner). The image is fetched into PSRAM and scanned PROGRESSIVELY on demand (512 KB prefix, doubling; DMP/HTAP/TAP-v2 converted to TAP v1 on the fly as they stream in); every program is extracted (neighbouring blocks united into loadable PRGs, loader-internal header blocks folded in for their names, CBM boot stubs of turbo tapes dropped with their name transferred to the payload, repeat copies deduped), and once fully scanned the pulse buffer is freed — only the decoded programs stay resident. Sequential datasette semantics unchanged: each directory request returns ONE entry, `no more entries` at tape end, then rewind. A `.idx` sidecar (`<offset>[:<length>] <name>`) switches to a normal full listing with random access. Drive commands: `T-C <ms|MMM:SS>` sets the tape counter (read position by time), `T-I` scans the tape and writes the `.idx`. `TAPMStream` exposes `counterMs()/durationMs()/counterString()`. The tapclean engine is global-state; `TapeDecoder` serializes scans with a static mutex. **Tape decode now effectively requires PSRAM** (whole image + decoded programs in RAM during the scan).

- **CSM tape images (.csm) are decoded blocks, not pulses — but they BEHAVE as a datasette, exactly like TAP.** Layout is `[192-byte header block][data block]` repeated, ended by a type-`$05` header that has **no data block after it** (its address fields are NOT a length — the jsvic20 reference decoder reads them as one and overruns four of the twelve corpus samples). The data block holds **raw program bytes with no load-address prefix**; the two bytes a PRG starts with are synthesized from the header's start address. There is no directory, so `readHeader()` WALKS the container — entry *n*'s offset is the sum of every preceding block — but no pulse decoding, TAPClean or PSRAM is involved, which is the one way it differs from TAP internally. A listing returns ONE entry per request, shows `END OF TAPE` at the end and rewinds for the next; loads search forward from the head and wrap once. Read-only. **`serveCurrent()` clears `have_current`** — serving moves the head past the entry, and without that a repeated `LOAD"NAME"` re-serves the same one, so a tape whose loader and payload share a name (Abductor.csm, and the norm for multi-part tapes) could never reach the payload. Names are `mstr::rtrimPad()`-trimmed; an entry the tape leaves unnamed lists under the media file's name, and duplicates resolve positionally rather than ambiguously.
- **`seekNextEntry()` + `isBrowsable()` are how sequential media resolve a name — not `seekPath()`.** That branch of `MFile::getSourceStream()` was unreachable dead code until 2026-08-15: nothing overrode `seekNextEntry()` and nothing returned `isBrowsable() == true`, since `MMediaStream::isRandomAccess()` is unconditionally true. `CSMMStream` and `TAPMStream` now implement it; TAP is idx-aware (a `.idx` sidecar keeps it random-access on `seekPath()`, without one it is a datasette). The contract: advance one entry, SERVE it, return its name; **wrap at the end of the media** and return `""` only after a full lap, so a name behind the head is reachable and a miss still terminates. Lap detection is per-stream, never in the shared tape state — a fresh stream is built per open, so it starts clean with no reset to get wrong.
- **The datasette position must live in state shared per container URL** (`CSMState`/`TapeState`, weak_ptr registry) — `MFile::getSourceStream()` builds a FRESH stream per open while directory listings use the ImageBroker instance, so a per-instance position would make `LOAD"*"` after a listing rewind to entry 0. The aliasing reference members must be declared after `state`; they are bound in the constructor's init list.
- **C64 OS identifies a drive from the first two characters of five replies, and only an sd2iec/CMD/IDE64-class drive gets partitions and paths** (`OS/LIBRARY/IEC.LIB.R`): `M-R $FEA4` `HD`/`FD`/`RD`/`RL`, `M-R $E5C5` `54`/`57`, `M-R $A6E8` `58`, `M-R $0002` `E6`, then `X?` `09` (sd2iec's long-version status) - otherwise type `$01` and the boot stalls. Meatloaf answers `X?` with `09,MEATLOAF CBM <fw>,00,00` (`sd2iec_dos.cpp`), so it is taken for an SD2IEC. **Device 30 (`iecMeatloaf`) answers `X?` too** and C64 OS then treats it as a second drive; in one boot it flooded device 30 with OPENs named after status strings. Left as is by decision (2026-11-29) - every C64 OS boot here ran with `iec sleep 30`.
- **C64 OS 1.08 identifies drives WITHOUT `X?`** (`OS/LIBRARY/IEC.LIB.R`): `M-R $FEA4` (`HD`/`FD`/`RD`/`RL` = CMD), `$E5C5`, `$A6E8`, `$0002` = `E6` (IDE64), then the `UI` reply's text (`73,SD...` SD2IEC, `U64IEC`, `PI`, `VI`). Anything else is a plain drive and gets no paths (bare names, `62` on its drivers). An IDE64 CFS image answers `IDE64` at $0000 through `M-R` (`Ide64Dos::memoryIdentity()`), as the real cartridge does; a CMD HD image and a plain `.dnp` answer `HD` at $FEA4, a D1M/D2M/D4M `FD` (`memoryIdentity()` returns an address and bytes; `overlayMemoryIdentity()` lays them over the M-R reply). **`UI`/`U9` answer `73` and change nothing** (sd2iec); C64 OS sends it to every drive while probing. **1.08's `REUBOOT.O` resumes a session saved at REU $000000 (`C64 OS`)** and C64 OS saves one on every boot, failed ones included - clear it or hold SHIFT+C=+CTRL when testing, or a broken earlier boot is what you see.
- **A container file inside a SUBFOLDER of an image** (`image.hdd/os/drivers/kbd.c64`): `MFSOwner::File()` builds the container's source from `.../image.hdd/os/drivers`, which carries `os/drivers` as its own pathInStream - the entry is APPENDED to it (it was overwritten, so the lookup happened at the image root). **The P00 decoder serves a file without a `C64File` signature whole** (`.c64` is in its list; C64 OS keeps `KBD.C64` as a plain PRG).
- **C64 OS opens every file reference with `C<shift-P><partition>` (requires 02) then `CD<path>`, and takes the partition byte from the third byte of `G-P`'s reply** (`OS/KERNAL/FILE.O`). So on a medium with no partition table `G-P` returns sd2iec's single-partition record (`buildSinglePartitionInfo()`, `open_spec.cpp`) and `CP1` answers 02. **`G-P`'s partition byte may be `$0D`** (13): `parseGetPartition()` drops a trailing CR only when it follows the byte. **The binary `C<shift-P>` arrives as `$43 $D0`, not `'p'`** - the dispatch tested `'p'` and never matched, on DHD images too; `isPartitionCommand()`/`parsePartitionCommand()` read `m_raw`. A plain `.dnp` lists as partition 1 (`DNPMFile` sets `media_partition`); `C64OS SETUP` line 40 does `ASC()` of that byte and a 0 is `?ILLEGAL QUANTITY`.
- **`$[path:]pattern[=type]` on local media lists only the matches, and the NFO lines follow `settings.directory.nfo_header`** (`parseDirectoryRequest()`, `iecChannelHandlerDir::setPattern()`, `nfoHeaderEnabled()`). Forms: `$:NAME`, `$NAME*` (`$0:NAME*`), `$*=P`, `$//OS/:*`, `$/DIR/:PAT=U`; a path lists that directory WITHOUT moving the working directory, and the match uses the x00 header name/type when that is what the listing shows. A filtered listing drops the synthetic `SD`/`NETWORK` entries. **`nfo_header` defaults to 1 and must be 0 for C64 OS**: a program reads entries, not a screen - C64 OS reads `$:UTILITIES.M` for one entry and takes every entry of `//OS/DESKTOP/1/` as an alias (it opened `:[PATH]`). **`mstr::compareFilename()` OVERWRITES its pattern argument with the name it matched** - always pass a copy; passing the listing's own pattern made `$*` list one entry. A network `$NAME*` still goes to its server.
- **`settings.directory.extension_types` (default 1)** decides the type column for HOST files (`extensionTypesEnabled()`, `drive.cpp`): on, a host file lists its own extension (`D64`, `TXT`); off, only CBM types - an extension that is one (`del/seq/prg/usr/rel/cbm/dir/???`) is kept, anything else lists as `PRG` (`DIR` for a folder - a disk image is a file here, so `PRG`), and a `=P`/`=D` type filter matches what is shown. Entries inside images and x00 header-named entries already carry a CBM type and are unaffected.
- **CMD path semantics for `CD` and `$path:` live in `iecDrive::cmdPath()`/`dosSetCwd()`, NOT in `MFile::cd()`**: inside a container a single leading `/` descends from the current directory (`CD/OS/SETTINGS/`), `//` is the image root, `CD/` alone stays put, a leading `:` is dropped (`CD:/OS/`), and a relative path that is not found falls back to the host reading (so `CD/sd/games` still leaves an image). It was first put in `MFile::cd()` and moved, because `mount` and `reloadConfig()` pass absolute host paths through `set_cwd()` -> `cd()` and would have been resolved inside the image. A listing inside a native DIR shows that DIR's own header (`D64MStream::enterDirectory()` reads it), as VICE's vdrive does; c1541's `dir` ignores `@ cd` and is no oracle for this - use `VD+` on the device.
- **Loading a directory by name moves the drive into it inside an image too** (`LOAD"OS",8` lists `//OS/` and then `LOAD"UTILITIES",8` finds it): the directory open calls `set_cwd(f->fullUrl(), true)`. It was `f->url`, which inside an image is the CONTAINER, so the listing appeared and the drive stayed at the image root - present on `main` too, found 2026-11-30.
- **A bus RESET puts the drive back at the root of the mounted image** (`iecDrive::applyResetCwd()`, deferred to the next open/command because `reset()` runs on the IEC task; it persists like `set_cwd()`, and any `set_cwd()` in between - a console `cd` - cancels it). C64 OS's booter `C64OS` is at the image root; after a reset inside `//OS/` it was FILE NOT FOUND.
- **`MD`/`RD` work inside CMD native partitions (DNP, DHD/D1M native) and `R:` renames a DIR** (`D64MStream::makeDirectory()`/`removeDirectory()`/`renameFile()`), laid out as VICE's `vdrive_command_mkdir()` (header: link, `$02`=`H`, name `$04`, partition id `$16`, `1H` `$19`, own t/s `$20`, parent header `$22`, parent entry t/s/offset `$24-$26`; empty dir block `00 FF`; closed 2-block `$86` entry). `RD` only removes an EMPTY DIR and answers `01,FILES SCRATCHED,<0|1>`. `R:` of a DIR renames its header block too, and a DIR's entry block count grows with its chain (VICE's `newnpsec`). A native partition is formatted with `H` at `$02` and DOS type `1H`. **The header's DOS type comes from `D64MStream::dosTypeChars()`** (default `2A`; D81/C81 `3D`, D80/D82 `2C`, DNP `1H`; D90 writes its own `3A` in `D90MStream::formatImage()`) - `writeHeader()` used to write `2A` for every format; `test_format_writes_the_dos_type_c1541_writes` checks each against c1541. `.d40` (`dos_version` 1) has no c1541 oracle and is unverified. **`D64MFile::openForUpdate()` opens the CONTAINER** (pathInStream cleared): opening the entry path `in|out` makes `seekPath()` create a FILE for a missing name and fails on a DIR. Accepted consequence: in a DHD, a path naming a NON-selected partition is updated in the selected one. C64 OS setup's Fresh installation needs all three (`MD:OS` -> 63, `R:OS.BAK=OS`, `MD:OS`, `RD:OS`, then `c64restore` makes 52 directories).
- **The `c64os.dnp` the user started with had lost the shift bit on every capital in its directory names** (`APP LAUNCHER` for `$C1 PP $CC AUNCHER`, `TESTGROUND` for `$D4 EST $C7 ROUND`) while C64 OS's own data used the shifted forms; matching inside images is exact on sd2iec/CMD/VICE, so it stopped at App Launcher. A Fresh installation through Meatloaf rebuilt `//OS` from `RESTORE.CAR` with the right names. Do not make name matching case-insensitive to paper over such an image.
- **`MFile::url` is NOT the file's path — use `fullUrl()`**: for anything inside a container, `url` is the CONTAINER's path and the position within it is held separately in `pathInStream`. Any code that flattens an `MFile` back into a path string, or joins a child name onto it, must use `fullUrl()` (which rejoins the two) or it silently addresses the container instead. This is a data-loss bug, not a cosmetic one: `rm fb` inside `hdbackup.dhd` passed `target->url` onward and **deleted the whole disk image** from the SD card. The same mistake was independently present in `rm`'s wildcard branch, in `resolve_path()` (so `cp`/`mv`/`unzipx`/`wget`/`gzip` all resolved relative names against the container root rather than the current subdirectory inside it), in `wget`'s destination and in `mount`'s default filename. `url` is only correct when you specifically want the container — e.g. `DHDImageRegistry::containerOf(getCurrentPath()->url)`.
- **`MMediaStream::mode` is uninitialised on a directly constructed stream** — only `MFile::getSourceStream()` sets it. If the garbage happens to have the `out` bit set, `seekPath()` takes the WRITE branch and **creates** the entry it was asked to find, so lookups report deleted files as present and reads return 0 bytes. It surfaces as *intermittent* failures that move between formats from run to run. Any code building a stream directly (tests using `f.make()`, engine helpers) must set `mode` before calling `seekPath()`.
- **`MStream::read()` returns at most one block** — a caller wanting a whole file must loop until it returns 0. A single call reading exactly 254 of 800 bytes looks like corruption and is not.
- **CBM scratch/unscratch semantics** (`d64.cpp`): a scratch zeroes ONLY the entry's type byte (offset +2). The name, start track/sector and block count all survive, which is what makes recovery possible — a file is recoverable until its directory slot is reused or its blocks are handed to a new file. `unremoveFile()` walks the chain, refuses if ANY block has since been allocated (recovering anyway cross-links two files onto the same blocks), and only then reallocates and sets the type to PRG. The original type is genuinely lost, since that is the byte a scratch destroys. The walk is a separate collecting pass that modifies nothing, because a half-finished recovery is worse than the delete it was undoing, and it is bounded by the entry's block count because the links live in blocks that are currently free and may be overwritten garbage.
- **HTTP reads that return bytes nobody wrote are an `esp_http_client` defect, not your code**: if a network read hands back ESP-IDF heap canaries (`0xBAAD5678`), stray ASCII, or crashes in `memcpy` inside `esp_http_client_read()`, suspect a re-request on a handle whose previous response was not fully consumed. `esp_http_client_prepare()` did not reset the response buffer (esp-idf#18359), so the next request parsed the previous response's leftovers. `patch_framework.py` applies the fix as a pre-build step — **delete it once the framework package ships the fix**. `Archive::open()`'s failure line prints the first bytes it was handed, which is how to tell this apart from a genuinely corrupt file in one line.
- **An MFile's identity does not survive `getSourceStream()`**: for a single-file compression `ArchiveMFile::getDecodedStream()` ends with `resetURL(base())` (repointing it at its containing directory so the CWD is right after a `LOAD`), which leaves `name` EMPTY. Capture any name you need BEFORE opening the stream, or ask `getDownloadFilename()` afterwards — `ArchiveMFile` answers it with the entry it resolved (gzip FNAME, or the URL basename percent-decoded), and `HTTPMFile` with the `Content-Disposition` name. Reading `name` after the open has produced a write to `<dest>/` (a directory) and a file named after the raw URL basename.
- **Console file commands go through `MFile`, not POSIX**: `cat`, `hex`, `ls`, `cp`, `mv`, `rm`, `mkdir`, `rmdir`, `wget` and `unzipx` all resolve via `MFSOwner`, so they work inside disk images and archives and over the network. `cp`/`mv` were POSIX (`fopen`/`rename`) until 2026-08-09 and could only see real files on flash and SD. `mv` is a true rename only within one directory — `MFile::rename()` takes a NAME relative to the file's own directory, not a path — and is copy-then-delete for anything else, unlinking the source only after the copy fully succeeds.
- **`use <id>` selects the device the console drives; `exec` sends it a DOS command** (`lib/console/Commands/IECCommands.cpp`). Drives are resolved through `Meatloaf.get_disks()` plus device 30, NOT `IEC.findDevice()` — that returns an `IECDevice*` which cannot be narrowed to `iecDrive*` without RTTI. Selecting takes the device to the console's cwd and it FOLLOWS from then on: the hook is inside `setCurrentPath()` (`Helpers/PWDHelpers.cpp`), so every cwd change propagates (`cd`, `partition`, …), not just `cd`. It calls `iecDrive::consoleSetCwd()`, which uses `set_cwd(url, verified=true)` because the console already validated the path — the unverified path re-runs `isDirectory()`/`exists()`/`getSourceStream()` and costs redundant network round trips. `%dev%` in the console prompt expands to the bare selected id (empty when none); the separator lives in the prompt template, not the token.
- **The drive command channel lives in a DOS layer, `lib/device/iec/drive/dos/`, and reaches the drive ONLY through `DosHost`.** `CbmDos` is split over three files by command family: `cbm_dos.cpp` (CBM DOS 2.6 / 1581, plus `execute()` and the shared helpers), `sd2iec_dos.cpp` (SD2IEC and CMD extensions: CP, MD/RD, PWD, T-R/T-W, XR, and the G-P/R-P/D-P stubs) and `meatloaf_dos.cpp` (CD, E?+/-, F-P, U{Shift-J}, T-C/T-I, `auth:`). `execute()` tries `cmdMeatloafPrefix()` -> `cmdCbm()` -> `cmdSd2iec()` -> `cmdMeatloafExtended()`; each dispatcher only decides WHICH command it is, and every command is its own function - keep it that way. `CmdHdDos` and `Ide64Dos` subclass it for CMD HD/FD and IDE64 CFS images (`CmdHdDos` implements G-P, R-P and D-P through `DHDImageRegistry`); `open_spec.cpp` holds the pure parsers (`parseOpenSpec`, `parsePositionCommand`, `parseBlockParams`), the only part natively tested (`test_dos_parse`). Spec: `docs/superpowers/specs/2026-11-23-dos-split-and-rel-design.md`. A DOS never touches `iecDrive` members; everything goes through the `dos_host.h` interface, which is what makes the parsers and the DOS swap reasonable. **Binary arguments (`M-R`/`M-W`/`M-E`, `P`, `G-P`, `D-P`, `T-WD`/`T-WB`) are read from `m_raw`, never from `command`**: `command` is CR-stripped, so an argument byte of `$0D` in last position is gone from it.
- **The DOS swap is DEFERRED, and `ensureDos()` is the only place `m_dos` is created or replaced.** `set_cwd()` is called BY the DOS (CD, CP), so swapping inside it would delete the object whose member function is on the stack. `selectDos()` only records `m_dosKind`; `ensureDos()` runs at the top of `open()` and in `executeData()` before the DOS runs. Never assign `m_dos` anywhere else.
- **REL files: `RELStorage` / `RELMStream` (`lib/meatloaf/media/file/rel.h/.cpp`) separate record logic from where the bytes live.** `RELMStream` does records (position, read, write, grow-on-write, 51/50 status); a `RELStorage` does bytes (`D64RelStorage` via side sectors in D64/D71/D80/D81/D82/DNP images, `P00RelStorage` for `.r00`). Rules that bite: the storage owns a `shared_ptr` to its stream (it used to hold a raw pointer that could outlive it); `MStream::relStorage()` returns nullptr unless the stream is owned by a `shared_ptr` (it relies on `enable_shared_from_this`); **a REL channel opens its own per-open stream and never ImageBroker's shared one**; `~D64RelStorage` disposes the ImageBroker entries for the container after a grow, or listings show stale block counts; a P00 REL channel must be opened `in|out` to be writable, and on read-only media the open falls back to read-only (writes answer 26). A new REL has one record (`growTo(1)` at create, as VICE).
- **REL record advance semantics.** The EOI of a write ends the record AND advances to the next; a `read()` returning 0 has ALREADY advanced, so the channel handler must not also call `endRecord()` on the read side. `iecChannelHandlerRel` reads status immediately after each call; `RELMStream` resets it to 00 at the start of every read/write/position, so `status()` reports that call only. A write that ends in an error (26/51/52/72) CONSUMES all its bytes, as a 1541 does, so `IECFileDevice` does not retry the failing grow on every flush; the error stays for channel 15.
- **Accepted divergences from VICE (all deliberate, none hardware-checked):** the same-sector over-read for a `P` into the zero tail of a record (`vdrive_rel_read` length `bufptr+254-position`) is not emulated, one byte is returned; scratching a REL frees its super side sector (VICE leaks it); a grow is all-or-nothing (VICE keeps partial growth) and leaves the BAM unchanged on failure; `NAME,L,<len>` on an existing non-REL answers 64 (VICE makes a duplicate entry); an explicit `,P/,S/,U` on a REL opens it as REL (VICE answers 62); a REL created and closed without a write has one data block. **VDrive advances a REL record at the EOI of a write** (`VDrive::endOfWrite()` -> `vdrive_iec_listen()`), as the native path does; VICE does it at the next LISTEN, which differs only for a read straight after a write with no `P` between. Before 2026-11-25 `VDriveClass` never called it, so every VDrive REL write landed in the record the last `P` selected.
- **`.r00` host naming and the header-name option.** A REL on a plain directory is a P00 container named `<name>.r00` (`relHostFilename()`; header name = the stem lowercased, then PETSCII, 16 bytes, so a CBM name sanitised to `_` keeps the `_`). A missing-file OPEN on a plain filesystem also looks up `<name>.r00`. `.u00` is now handled by the P00 decoder like `.p00`/`.s00` (it used to be served raw with its 26-byte header). **`config.settings.directory.x00_header_names` (default 0; templates under `data/BUILD_IEC.*`)** lists x00 files by the name inside the header with a lowercase type column, and resolves OPEN by that name after the host name misses; it is read once per listing and once per OPEN, and works on network filesystems through the decoded stream's `MStream::x00Header()` (one remote header read per x00 entry). The first version was under `preferences`; it moved to `settings.directory` by decision.
- **A CMD native partition's BAM is MSB-first** - bit 7 of each byte is the lowest sector, the reverse of every CBM floppy (D2M-DNP.TXT's diagram and its `0F` example; VICE `vdrive-bam.c` does `sector ^= 7` for NP only). `D64MStream::bamBitMask()` is the one place the mask is made and `DNPMStream` overrides it; it covers DNP files, DHD native partitions and D1M/D2M/D4M native ones. It was LSB-first until 2026-11-25 and **every DNP write before that mirrored its bits**: on a CMD-made partition the reserved 1/32-1/34 read as free, so the first allocation overwrote two BAM sectors and the directory. Nothing caught it because **DNP has no c1541 oracle** - VICE cannot attach a native partition, so the engine was only ever checked against itself and a defect on both sides agreed. `test_dnp_bam_is_msb_first` checks raw bytes against the CMD layout instead; any new native-partition test must do the same.
- **`MFSOwner::File(url, true)` honours a URL's scheme**: with `default_fs` a path that has a scheme goes to that scheme's filesystem (still no extension sniffing), everything else to `defaultFS`. Before 2026-11-25 it forced `defaultFS` for `smb://` too, so a network file had no raw resolver.
- **Network files are writable media (`MFile::isWritable = true`) on SMB, NFS, AFP, SFTP, TNFS, FTP and FSP** (2026-11-25); permission is decided by the server at open/write, not by the flag. The flag gates SAVE into an image, `N0:`/`S0:`/`R0:` and REL inside an image, and `MFSOwner::File()` copies it from the container to every entry inside. **FTP and FSP can only write whole files**: an in-place (`in|out`) open is refused - FTP's stream returns `ENOTSUP` itself, since it used to turn `in|out` into `"w"` (a `STOR` that TRUNCATES the server's file), and `fsp_fopen` already refuses `"r+"`. So on those two, writing inside an image or growing an existing `.r00` fails cleanly instead of destroying the file. `iecDrive::sectorStream()` (the fast-loader block fallback) opened its container `in|out` with no fallback, so on an FTP-mounted image the first block read truncated the image; it now falls back to read-only.
- **FTP whole-file writes did not exist until 2026-11-25, whatever the line above implied.** `FileSystemFTP::filehandler_open()` sent every non-read mode to `cache_file()`, which RETRs the file into the cache and never uploads anything, so every FTP write - console `cp`, a C64 `SAVE`, a `.r00` create - failed at open. `FileHandlerFTP` now has a STOR mode (`lib/FileSystem/fnFileFTP.*`): STOR is sent at open so a refusal surfaces there, writes stream to the data socket in 512-byte chunks, and **`close()` is where the upload is confirmed or not** - it drops our end of the data socket and waits for the server's 2xx. That matters because a server may accept the STOR (150) and refuse only at the end: the C64 Ultimate does exactly that for a missing directory (`452`). `FTPMStream::close()` turns a failed confirmation into `_error = EIO`, and the console `cp`/`mv` check `out->error()` after close, so a refused upload is reported (and `mv` keeps its source) instead of printing a byte count. Append and `r+` are still refused (`ENOTSUP`); writes bypass `FileCache`, since a cached copy written to would never be uploaded. **Hardware-verified against the C64 Ultimate's FTP server** (`ftp://192.168.1.64/sd/...`): `mkdir`, `cp` up (byte-identical round trip by md5), overwrite, refused upload reported, `rm`, `rmdir` (refuses non-empty, correctly), `rm -r` of a nested tree, and a C64 `SAVE` + `LOAD` + `RUN` over FTP, cold session and warm. A REL create on FTP fails cleanly (nothing left behind) but answers `72,DISK FULL`, because `createRelStream()` returns only nullptr and the drive cannot tell "no room" from "cannot write in place".
- **`FileSystemFTP::exists()` asks `is_dir()` (one CWD) first.** It used to LIST the path and require an entry, so an EMPTY directory read as missing and `cp file ftp://host/emptydir/` tried to create the directory as a file.
- **A recursive walk must read the whole listing before descending** (`rm_path()` in `VFSCommands.cpp`, `mfile_rm_rf()`/`mfile_copy_recursive()` in `webdav_server.cpp`). A network filesystem keeps ONE listing per session, not per MFile, so recursing into a child mid-walk replaced the parent's listing with the child's - on FTP `rm -r` removed the first subdirectory and stopped.
- **`MFile::remove()` deletes a container on a network path through its scheme's filesystem** (the raw resolver), with a re-entry guard because about half the root filesystems do not override `remove()`. It used to call POSIX `::remove("smb://...")`, so `rm` of a `.r00`, `.d64`, `.zip` ... on any network share answered "No such file" while the file was there. The body moved from `meatloaf.h` to `meatloaf.cpp`; the native suites get a local-only copy from `test/native/test_disk_write/native_stubs.cpp`.
- **SMB delete-on-close is deferred while ANY client holds the file open** - a Mac with the share mounted holds handles, so a delete answers success and the file stays until that client lets go. Unmount before judging an `rm` by a host-side listing.
- **`SMBMStream::open()` maps modes as `std::filebuf`**: plain `out` is create+truncate, `app` create+append, `in|out` opens an existing file only. Plain `out` used to be `O_WRONLY` with no `O_CREAT`, so no new file could be made over SMB through it.
- **`pio test -e native` works on macOS since 2026-11-25.** The libarchive host build (`test/native/test_archive_extract/host/`) was written for mingw and broke on any POSIX host in four places: the ESP32 `config.h` `#define`s `intmax_t`/`uintmax_t` (the host `config.h` now `#undef`s them), `host_posix_compat.h`'s `mkdir` shim and `host_support.c`'s `localtime_s` wrappers are mingw-only (gated on `_WIN32` - `host_support.c` inside the file, because PlatformIO's test builder compiles every source in the test folder whatever the build script does), the `basename` shim is needed on macOS too (its `libgen.h` takes only `char*`), a POSIX host builds `filter_fork_posix.c` with fork enabled (the program filter links `__archive_create_child`), the stub `sys/wait.h` shadowed the real one (now `#include_next` on POSIX), and macOS libc already has `strlcpy`/`strlcat`. **`test_hdd_read` hangs in uninterruptible wait on macOS** (state `UE`, unkillable) and takes the whole run with it - run suites with `-f` until that is understood. A local `platformio.ini` copied before `test_modem_at` gained its six `-I` paths fails that suite; diff `[env:native]` against the sample. `lib/device` is never compiled natively, so DOS/channel/`open()` wiring is hardware- or build-verified only.
- **Build notes on this machine for the firmware:** check `pgrep -f "[p]io run"` first (the bracket stops pgrep matching itself) and never run two builds at once; use `PATH=~/.platformio/penv/bin:$PATH pio run -e <env>` - the bare `/usr/local/bin/pio` is 6.1.19 and its `build_firmwarezip.py` wipes `.pio/build`.
- **`exec` PETSCII-encodes and does nothing else — so DOS commands must be TYPED IN LOWERCASE.** `mstr::toPETSCII2()` reverse-maps through `U8Char::utf8map`, where PETSCII `$41-$5A` map to UTF-8 *lowercase* `a-z`; lowercase input therefore yields `$41-$5A`, exactly what an unshifted C64 sends and what `executeData()` dispatches on ("CD", "N0", "T-Z"). **Uppercase input is not equivalent** — it maps to the SHIFTED range, valid PETSCII that matches no command; not a silent trap, since `executeData()` falls through to `ST_SYNTAX_INVALID` and `exec M-R` answers `31,INVALID COMMAND`. Measured on the real map: `m-r` → `4D 2D 52` ✅, `M-R` → `CD 2D D2` ✗, `i0:` → `49 30 3A` ✅, `I0:` → `C9 30 3A` ✗, `cd:games` → `43 44 3A 47 41 4D 45 53` ✅. **Nothing is case-folded, deliberately**: a `toLower()` was tried and removed, because commands and their parameters can be mixed case and lowercasing the line to make the VERB match corrupts every filename and path in it. Binary bytes (`M-R`/`M-W`/`B-P` carry addresses and data that are not text) are written `0x` followed by an EVEN number of hex digits, and pass through unconverted. **One `0x` introduces a RUN of bytes, not a single one** — `0x000009` is `00 00 09`, the same three bytes as `0x000x000x09`; the run stops at the first character that is not a hex digit, which is what keeps the per-byte form working. It was one byte per `0x` until 2026-08-19, and the failure was silent and confusing: `exec m-r0x000005` left `0005` as TEXT, so the drive read `00 30 30 30 35` and answered `address[3000] size[48]` — a plausible-looking read of the wrong place, not an error. The ambiguity the run form accepts, deliberately: an escape followed by text starting with two hex digits swallows them (`0x00cd` is `00 CD`), tolerable because every command carrying binary is all binary after the verb. Spacing is sent exactly as typed, because `B-P 2 0` needs its separators while `M-R` needs its address bytes butted against the verb (`exec m-r0x000009`).
- **`M-W` takes a COUNT byte: `M-W <addr lo> <addr hi> <count> <data…>`.** Omitting it is the other half of the confusion above — `exec m-w0x0000010203040506070809` is not "write 9 bytes at $0000", it is count `01` and one byte of data. The full line is `exec m-w0x000009010203040506070809`. `M-R` is `<lo> <hi> <count>` with no data, so `exec m-r0x000009` reads 9 bytes at $0000.
- **`esp_console_run()` splits a line into at most `CONSOLE_MAX_CMDLINE_ARGS` arguments and SILENTLY DROPS the rest** (`lib/console/console_settings.c`). There is no error and no truncation marker — the command simply never sees the tail. It was **8** (the IDF example's value, which reserves one slot for the NULL, so seven words), and `write 2 hello from the console 0x0D0x00 second line` wrote everything up to `console` and reported `00, OK`. Now 32; the cost is one `calloc` of that many pointers per line. `exec` had the same trap and nobody had reached it. Related: the splitter only strips a LEADING quote, so `"a b"0x0D"c d"` yields `a b`, `0x0D"c`, `d"` — quoting keeps spaces inside one argument but is not a general escape, and `joinArgs()` collapses runs of whitespace to one space because that is all the splitter leaves.
- **The console's file channels are driven by `open`/`read`/`write`/`close`, and the channel number IS the secondary address** (`lib/console/Commands/IECCommands.cpp`). **All three of `open 15`, `read 15` and `write 15` are special-cased, because channel 15 NEVER reaches `iecDrive::open()`/`read()`/`write()` on the bus** — `IECFileDevice` intercepts it, answering a read from `getStatusData()` and routing a write to `executeData()` (`IFD_EXEC` is set only when `m_channel == 15`). So `open 15 i0:` and `write 15 i0:` both run the command, as `OPEN 15,8,15,"I0"` and `PRINT#15,"I0"` do, and `read 15` returns the status line, as `INPUT#15,A$` does. Without the special cases the file path is taken and all three answer `61,FILE NOT OPEN`. `read 15` prints the status ONCE and returns — falling through to the shared `reportStatus()` would consume a second one. Five public wrappers on `iecDrive` — `consoleOpen`/`consoleRead`/`consoleWrite`/`consoleClose`/`consoleStatus` — are the only console-facing surface; `open()`/`read()`/`write()`/`close()` stay protected and are called VIRTUALLY so device 30 still reaches `iecMeatloaf`. `consoleStatus()` is the status-consuming tail factored out of `consoleExecDos()`. `close` with no argument sweeps channels 0-15, which is safe because `close()` is a no-op on a channel that is not open — VDrive has no per-channel query to ask instead.
- **A direct-access channel (`OPEN <ch>,8,<sa>,"#"`) is a real 256-byte BUFFER, as on a CBM drive and in VICE (`iecChannelHandlerBlock`, `drive.h`).** Reads and writes move bytes between the bus and the buffer; only `U1`/`B-R` fill it from the disk and only `U2`/`B-W` write it back. It used to be a seek into the image, so `PRINT#2,D$` before a `U2` landed on whatever block the channel last pointed at - block 0 (track 1 sector 0) after the OPEN - corrupting writable images. Semantics, from `vdrive-iec.c`/`vdrive-command.c`: open = pointer 1, length 256; a read returns `buf[ptr++]` and the byte at `length-1` carries EOI, the pointer wrapping to 1, **and every read after that answers 0 until the buffer is positioned again** (`B-P`, `U1`/`B-R`, `U2`/`B-W`, a write) - IECFileDevice reads ahead, its `talk()` clears the EOI flag, BASIC does every `GET#` as its own TALK and the bus handler asks for the next byte BEFORE the UNTALK, so a single 0 (or VICE's wrap) lost the EOI and the C64 read X Y Z X Y Z... with ST 0; a 0 that lasts is what a file's end gives. Reading past EOI on a `#` channel therefore answers ST 66 instead of wrapping as VICE does - the one deliberate divergence; a write wraps to 0; `U1` = pointer 0, length 256; `B-R` = pointer 1, length = byte 0 + 1; `B-W` sets byte 0 to `max(pointer-1, 1)`, writes, pointer 1; `U2` writes the buffer as it is; `B-P` sets the pointer (low byte). Block commands and `B-P` on any OTHER channel answer **70 NO CHANNEL**, as VICE does. The `#` channel opens the container `in|out` whenever the image is writable (a CBM drive's `#` is always read/write - programs never pass `,W`), falling back to read-only, where `U2`/`B-W` answer 26; never plain `out`, which truncates the image. **`F-P` (Meatloaf) switches the channel to STREAM mode** - the whole container from an absolute offset through the ordinary file path - and `U1`/`B-R` put it back; the container's real length is captured at open via the raw resolver (`MFSOwner::File(url, true)`) for that view, and is 0 (uncapped) when that fails, as it does inside an archive. **Every repositioning must also call `clearReadBuffer(channel)`**: `IECFileDevice` reads up to two bytes AHEAD per channel, and without the clear they are sent as the next block's first two bytes - its track/sector link. VDrive's path always did this; the native path did not, which sent block-walking programs off to tracks like 50 (`66,ILLEGAL TRACK OR SECTOR`) with VDrive off and fine with it on. The seek still matters beyond the data: `sectorByteOffset()` validates track/sector (66) and some fast loaders expect the drive's registers updated by a block command.
- **A 1581 CBM sub-partition is entered as a disk of its own** (`D64MStream::enterDirectory()`, type 5): a `Partition` is pushed whose header is the partition's first block, whose directory comes from the header link, and whose BAM records are moved onto the partition's first track; `seekDirectory()` pops back to the root. It used to switch only the directory chain, so a listing looked right while a SAVE took its blocks from the ROOT BAM, outside the partition (found on hardware: `INSUB` listed in the partition with its data at 39/4, partition on tracks 50-59). The `/` command answers `02,PARTITION SELECTED,<first>,<last>` (VICE: 50,59) and `/` alone `02,...,01,80`. `test_d81_partition_save_uses_its_own_bam` pins it. CMD native DIRs (type 6) share their partition's BAM and are not pushed.
- **Block command arguments are parsed the VICE way, by `parseBlockParams()`**: they start after the colon (or after the command word when there is none), separators are space, comma, `)`, `#` and `$1D`, numbers are decimal, and a letter or digit glued to the fourth number is 30. The old `util_tokenize_uint8(command)` split on spaces only, so the common `PRINT#15,"U1:2,0,18,1"` parsed as one argument and answered 30. `B-A`/`B-F` are `<drive> <track> <sector>` - the old code used drive as the track. A `B-A` on an allocated block answers 65 NO BLOCK naming the next free block (`suggestFreeBlock()`), 0/0 when there is none.
- **`F-P` (File Position, a Meatloaf addition) is an ABSOLUTE offset into the file or container and is parsed 32-bit**, never through a `uint8_t` tokenizer (`300` used to wrap to 44 and answer OK). `B-P` is the buffer pointer and nothing else. Both go through `iecDrive::positionChannel()`.
- **`V` rebuilds the BAM (`D64MStream::validate()`), modelled on `vdrive_command_validate()`.** Everything free plus what the format reserves (`initializeBlockAllocationMap()`, the BAM record sectors, the header sector - exactly what format lays down), then every block the directory reaches: file chains, REL side sectors (with the super side sector), GEOS info + VLIR records, 1581 CBM partitions (contiguous) and CMD native DIRs (recursively). Unclosed files are scratched and wrong block counts corrected. **It writes through block by block, so the BAM sectors are backed up first and put back on any failure** (a cross-link answers 65 and leaves the image byte-identical). D9060/D9090 answer 74. Verified natively against c1541 `-validate` on D64/D71/D80/D81/D82, byte for byte, and the restore is mutation-checked. **c1541 picks the image type from the file EXTENSION**: a copy named `x.d81.c1541` attaches as a DHD, prints `Unknown disk type 10. Cannot read BAM.` and changes nothing, which reads as a BAM disagreement; D64/D71 only survive that because c1541 also sniffs by size.
- **The DOS layer is hardware-verified (2026-11-27, fujiloaf-rev0 + C64 Ultimate with JiffyDOS, native DOS, VDrive off)**, each result checked on the host with c1541 against the image fetched over HTTP: a `U1` directory-chain walk with `STR$` spacing (18/1 -> 18/4 -> 18/7, the original failure), `B-R`/`B-W` with commas and the count byte, `U2` write-then-read, a full `U1` block = 256 bytes then EOI, `M-W`/`M-R` with $0D bytes, `B-A`/`B-F` with the 65 suggestion, `U9`/`UJ`/`U0`, `T-RA`/`T-WA`/`T-WI`/`T-WD`/`T-WB`, SEQ create, `C` copy and concatenate, `R`, `L`, `R-H`, `V` restoring a damaged BAM byte-identical, `S` with a wildcard, `N0:`, REL `P`, `/` into a VICE-made 1581 partition, and `G-P`/`R-P` on a CMD HD copy, plus the error answers (70, 30, 66, 74, 31, 98, 62, 63). **`D-P` was verified the same day on a D1M** (`test.d1m` from `fsp://meatloaf.cc/content/disk/dxm`, rebuilt on the host with three 342-LBA 1541 partitions holding c1541-made D64s): deleting partition 1 moved TWO to LBA 0 and THREE to 342 byte-identical, changed exactly 5 bytes of the system area (one type byte, two start fields), both still mount and list, partition 1 then answers 77, and `D-P` on a CMD HD answers 31. c1541 cannot create CMD FD images, and every FD image on that server has a single partition, so a multi-partition one has to be built by hand. Two traps when driving this from a script: `T-WA`/`T-WI` text follows the four command letters (not the first colon - the time has colons), and the console `pwd`/`ls` show the CONSOLE's cwd, not the drive's, after a `/` or `CD` sent with `exec`.
- **A file created in a disk image takes its CBM type from the OPEN** (`MStream::setWriteFileType()`, called from `iecDrive::open()` and by `C` copy, which reads the source's type with `MStream::cbmFileType()` - an MFile resolved by name has no `extension`, so copy made every file a PRG until that): `,S`/`,P`/`,U` as given, and with no type PRG on channels 0/1, SEQ on a data channel, as the 1541 ROM does. Every created file used to be a closed PRG, whatever the OPEN said. VICE leaves the type at 0 (DEL) there; that looks like a VICE quirk and was not followed.
- **Repositioning a channel needs THREE things, and doing only the obvious one leaves it silently wrong.** (1) The channel's buffer must be invalidated (`iecChannelHandler::repositioned()`) — `read()` serves from `m_data` before it touches the stream, and `readBufferData()` has filled up to `BUFFER_SIZE` AHEAD, so a seek back to 0 followed by a read returned the second half of the stale buffer and looked exactly like a continuation. (2) The position must be parsed as **32-bit**: `util_tokenize_uint8()` is `atoi` truncated to `uint8_t`, so `300` silently WRAPPED to 44 and answered OK. (3) `D64MStream::seek()` must **walk the block chain** from `entry.start_track/start_sector`, 254 data bytes per block, and land with `sector_offset = 2 + remainder` so `readFile()` does not re-read the link it was just handed — `MMediaStream::seek()` seeks the CONTAINER, which is meaningless for a file scattered across blocks and left every later read returning zeros. Note `m_channels` has 16 entries and was indexed with an unbounded byte, so `200` as a channel read past the object; every command that takes a channel bounds it now, and refuses a directory channel, whose `getStream()` is nullptr and was dereferenced unchecked.
- **A `case` in `executeData()`'s command switch without a `break` reaches `I` and RESETS THE DRIVE.** `case 'F'` was added without one, so any unmatched `F-*` reinitialised the device. The switch is long enough that the fall-through is not visible at the point of editing.
- **`channels` reports the CHANNEL's position, never `m_stream->position()` — the two are not the same number and the gap differs per path.** A read fills a whole `BUFFER_SIZE` (512) ahead, so the stream LEADS: reading 256 bytes off a fresh channel leaves the stream at 512, which is what `channels` printed before this was fixed. `iecChannelHandler::write()` buffers until full, so there the stream LAGS. `iecChannelHandlerFile::write()` passes straight through, so those agree. The correction cannot be derived from the buffer occupancy because it needs to know which of the three applies, and the direction is not reliably knowable — `m_stream->mode` is uninitialised for a stream inside a disk image, which is exactly why `writeBufferData()`'s own mode check is commented out. So `iecChannelHandler` counts `m_position` as bytes cross the boundary. **Every override that moves bytes must advance it**: `iecChannelHandlerFile::write()` returns before reaching the base and does so itself — missing that showed a write channel frozen at 0 while bytes were landing on disk. A directory channel has a real position but no size (`-`), since its listing is generated rather than read.
- **A channel's name is captured at open from `MFile::fullUrl()`, not from the stream.** `MStream` carries only `url`, which for anything inside a container is the CONTAINER's path — `handler->name()` would otherwise show `goonies.d64` for every channel open inside it instead of `goonies.d64/the goonies+`. Set at both handler construction sites in `iecDrive::open()`.
- **CMD partition administration (Meatloaf commands, CMD HD and FD images; 31 elsewhere)**: `partition:create,<name>,<nat|1541|1571|1581>[,<tracks>][,@<n>]`, `partition:delete,<n>[,<n>...]`, `partition:default,<n>`, `partition:dump,<n>[,<file>]` (`CmdHdDos::cmdPartitionAdmin()` -> `DHDImageRegistry::createPartition/deletePartitions/setDefaultPartition/dumpPartition`). On real hardware only HD-TOOLS/FD-TOOLS do these, so the syntax is ours. The fixed types size themselves (342/683/1600 LBAs); `nat` takes TRACKS, 1-255, each 256 blocks = 128 LBAs. Create uses the lowest free table slot, first-fit placement unless `@<n>` puts it where partition n starts and moves everything from there up (top down, overlap-safe), formats it, and answers `00, OK,<slot>,00`. `dump` writes a standalone .d64/.d71/.d81/.dnp beside the container - **a 1541 partition window is 342 LBAs = 175104 bytes, 256 more than a D64, and c1541 then takes the file for a DHD**, so the dump is cut to 174848. **`D-P` now works on an HD too**: VICE allows it on an FD only because there the system partition is at the END; on an HD it is wherever it was formatted (LBA 384, 144 LBAs on the reference image), so the pack starts after it. A partition not wholly inside the image (the reference image has entries running past its end) is treated like a foreign one - never moved, nothing moved onto it - because the data is moved before the table is written. Deleting an empty partition answers 77 (VICE only range-checks). Table entries keep bytes 0-1, which on the first entry of each table sector are that sector's link; the default partition is `cfg[$E2]` at system partition + $500. **`N0:` inside a CMD partition no longer goes through `D64MFile::format()`**, whose `trunc` reaches the whole container when `pathInStream` is empty - `DHDPartitionMFile::format()` opens `in|out` and formats inside the window. Hardware-verified 2026-11-27 on a copy of `meatloaf.40.dhd`: delete,1,20 packed 10/30/5 down to LBA 528 with every byte intact, first-fit 1541 and 4-track nat creates, a 1581 insert `@10` moving five partitions up 1600 LBAs (all byte-identical after, the 16 MB one included), `default` surviving a reboot, dumps read by c1541, `N0:` in a partition leaving the container at full size. **`partition:...` must be excluded from `cmdCbm()`'s `P` case** - it is otherwise taken for the binary REL `P` and answers 70.
- **New CMD containers are made with `N0:` or `MD:`** and a `.dhd` / `.d1m` / `.d2m` / `.d4m` name (`DHDImageRegistry::createImage()`; also in VDrive mode, whose own `N:` cannot create them; 63 if the file exists). There is deliberately no `partition:` verb for it: the `partition:` commands manipulate partitions, not media files. **A DHD is minimal and elastic**: a new one is just its system partition (272 LBAs = 139264 bytes), `partition:create` grows it when no gap fits (first-fit appends at the end; `@<n>` inserts extend it too; up to the 4 GB FAT32 limit), and a delete truncates it back to the end of the last partition after the pack (`truncate()`, local files only - a network share keeps its size). **`partition:pack`** does that pack and truncate without deleting anything (`deletePartitions()` with an empty list): verified on a DHD with a 386-LBA gap and 200 empty LBAs at the end, which packed back byte-identical to the image it was made from. An FD is its fixed size (a pack still closes its gaps). **Media in partitions** (Meatloaf commands): `partition:write,<n>,<file>` copies a D64/D71/D81/DNP into partition n (64 on a type mismatch, 52 if too big, error-info dropped, the rest of the window zeroed); `partition:create,<name>,<file>[,#<slot>][,@<n>]` creates a partition of the file's type and size and writes it in instead of formatting; `#<slot>` picks the table slot (0 or none = lowest free; 63 taken, 77 out of range). Files resolve against the image's directory unless absolute or a URL. **`partition:dump,0` on a CMD HD saves its system partition - the drive's DOS - to `/sd/.sys/cmdhd.sys`**, and a new DHD's system partition is built from it (DOS and config kept, table emptied, entry 0 re-pointed); without it a DHD gets only the magic, table and config, which works in Meatloaf and VICE's virtual drive but not on hardware. A new DHD's system partition is at LBA 128 (VICE's `vdrive_find_sys()` only looks at 128-LBA steps up to 1024); an FD's is at the end, as VICE lays it out. A new image has no partitions, so `DHDImageRegistry::parse()` now accepts an empty table (nothing selected; `current()` answers nullptr for 0, because `byNumber(0)` is the SYSTEM partition); its first partition becomes the default. `partition:default` writes $E2 and $E3 (real images and VICE keep them equal). **Real CMD FD images store the data-area size with its high byte at cfg $71 and its low byte at $A9** (D1M 06/40, D2M 0C/80, D4M 19/00), and a native partition is whole 128-LBA tracks (a D1M's is $600, not $640); VICE's `vdrive_command_format_internal()` wrote the size little-endian at $70-$71 and gave a D1M a 12.5-track native partition. Both fixed in the vendored VICE (`MEATLOAF:`), and VDrive's `N:name,id,DDN/HDN/EDN` of a D1M/D2M/D4M now matches the real images' config sector and partition entry byte for byte. VDrive still cannot CREATE an FD image (`N:x.d1m` answers 25, 'Wrong image type', and leaves a 0-byte file - unchanged); `VD-` keeps the VDrive object attached, only `CD_` closes it. Hardware-verified 2026-11-27 on new D1M/D2M/D4M/DHD images (1541, 1571, 2-track native, from-file D64/D81, write D71, mismatch, full disk, dump, delete+pack, every partition byte-identical after; a DHD growing 139264 -> 314368 -> 445440 -> 1264640 -> 1614336 and shrinking back on delete) and from a C64 (`N0:`/`MD:` from BASIC, `CD` in, create, save, delete, shrink to minimal).
- **Console paths: a single leading `/` is absolute on the host, whatever the current path** (`resolveConsolePath()`, `lib/console/Helpers/PWDHelpers.h`; used by `cd`, `ls`, `rm`, `md`, `rd` and the display command). `MFile::cd()` must NOT change - it follows CBM DOS, where on a network path `/DIR` descends from the current directory, and the drive relies on that - so with the console in `fsp://host/dir`, `ls /sd` listed `fsp://host/dir/sd`. `//` keeps `cd()`'s meaning. `cp` takes a wildcard in the last source component (`cp test.* /sd`, every match INTO the target directory, listing read whole first), prints progress past 64 KB, and ESC cancels it and removes the partial file. **FSP runs at about 5-17 KB/s**, so one CMD FD image is minutes of silence: a copy that looked hung (and was reset twice) was simply slow.
- **`exec` no longer refuses while channels are open.** The guard existed because a C64 owns the drive while it has channels open, but the console's own `open` leaves one open and reading status mid-transfer is most of the point. The race it guarded against is real and accepted: it is the same exposure `mount` and `partition` already carry.
- **ESC cancel picks its transport from `console.execOrigin()`** (`lib/console/console_cancel.h/.cpp`), checked every `DOS_CANCEL_INTERVAL` (256) bytes by `read`, `cat` and `hex`. Serial polls `stdin` non-blocking; TCP calls `TCPServer::pollCancel()`, a `recv(MSG_DONTWAIT)` on the client socket. **That poll is safe from the console executor task and ONLY from there** — while a command runs, `session_task()` is blocked inside `console.execute()` and is not reading the socket, so there is no second reader. Branching on the origin matters: polling unconditionally would make a serial-origin command steal an idle TCP client's type-ahead. **Bytes that are not ESC are discarded** on both transports; type-ahead entered during a long command is lost, as it already is for `rx`/`tx`. A cancelled `read` leaves its channel OPEN and positioned — verified: cancelling at 5120 bytes and reading again resumed at `pos[5120]`.
- **`driveMemory::read()`'s return value is what `M-R` publishes, not the requested count.** It answers 0 for an unmapped address (anything from `$1000` to `$7FFF`), and `executeData()` sets a status of exactly what it got — so an out-of-range `M-R` yields an EMPTY status and the canned DOS status is served instead, rather than 48 bytes of stack. RAM below `$1000` reads as zeros before the lazy allocation has happened, since a drive always has RAM and an `M-R` before any `M-W` is ordinary. Note `read()`/`write()` both test `addr < 0x0FFF`, which excludes `$0FFF` itself — pre-existing, unfixed.
- **`IECFileDevice::peekStatus()` / `GPIBFileDevice::peekStatus()`** return the UNREAD part of the status buffer — what the bus master would receive if it read the status channel now — without consuming it; `clearStatus()` consumes. Returning 0 means empty, which is the same test `read()` uses to decide whether to call `getStatusData()`. `iecDrive::consoleExecDos()` follows that exact order, so a reply pushed by `setStatus()` (how `iecMeatloaf` answers FujiNet commands) wins over the canned DOS status instead of being left queued for the C64. Both bus classes must keep this in step — `drive.cpp` compiles against either.
- **A CBM status can carry raw binary** (`M-R` answers with drive memory), so anything rendering one to a human must hex-dump it when a byte falls outside `0x20-0x7E` rather than printing it as text. `printStatus()` in `IECCommands.cpp` is the reference.
- **A Lynx block is 254 bytes, and `MStream::block_size` is 256 — never use the inherited member for LNX geometry.** `lnx.cpp` used it for all three of the entry size, the data start offset and the per-entry stride, so **every entry came out two bytes late per block**: the first byte a caller saw was the third byte of the file, and a PRG lost its `01 08` load address, appearing to start at its BASIC link pointer. A Lynx archive is a CBM file laid out in disk blocks with the two link bytes stripped, so a block carries 254; `LSU` is the INDEX of the last used byte within the 256-byte sector, where data begins at index 2, so the last block contributes `lsu - 1`. Correct: `data_start = directory_blocks * 254`, `stride = block_count * 254`, `size = (block_count - 1) * 254 + (lsu - 1)`. **Derive the stride from the declared block count, not from the byte size rounded up** — the two differ in the last block, so deriving it from the size compounds any error in the size.
- **The invariant that settles LNX arithmetic against media nobody here wrote: entries tile the archive, so the last one ends at EOF** (within its final partly-used block). On `Tetrix.lnx` that is exact — `254 + 77*254 = 19812`, `+ (254 + 176) = 20242 = EOF` — and it is what `test_lnx_real_archive_entries_tile_the_file` asserts over a real sample. With 256-byte blocks the walk overshoots and the last entry runs past the end, which is the cheapest possible detector.
- **A SPYne is the LNX geometry again, and gets the 254 rule with it** (`media/archive/spy.h/.cpp`, read-only). Files are stored uncompressed, each occupying a whole number of 254-byte blocks; the extraction code is the first 15 blocks, the central directory starts at block 15 ($0EE2), and file data starts in the block after the directory ends — so `data_start = (15 + ceil(entries/8)) * 254`. Size is `(blocks - 1) * 254 + (lsu - 1)`, the same LSU convention LNX uses. **Eight entries fit one directory block, and the eighth is 30 bytes rather than 32**: `7 * 32 + 30 = 254` exactly, because the eighth entry's two filler bytes would cross the boundary and so are never written. The stride WITHIN a block and the stride BETWEEN blocks are therefore different numbers, and a flat `i * 32` walks two bytes further adrift with every block. **There is no signature** — the format has none — so `readHeader()` validates that the first directory entry is structurally one (type $81-$83, last-file marker $00 or $FF); the $02A7 load address is logged when it differs but not required. The walk ends at the entry whose marker is $00.
- **A SPYne's computed end misses EOF in BOTH directions, by under one block, and that is the tiling invariant to assert** — not LNX's exact-tiling one, which fails here. Over when the archiver stored no padding after the last file's real bytes (three of the five corpus containers), under when the container carries a few trailing bytes (NTSC4K-2 by 42, TURBO-MP by 20). Reads clamp to `_size` and a short return at the end is correct, not truncation.
- **Wraptor (`.wra`/`.wr3`) is ONE implementation for both extensions** (`media/archive/wra.h/.cpp`, read-only). The version difference is entirely in how Wraptor 1/2 versus 3 reconstruct GEOS files — a bug-fix lineage, not a container or compression change — and since nothing here reconstructs a GEOS file there is nothing to switch on. Layout is a bare concatenation: `FF 42 4C FF`, a NUL-terminated name, a type byte (1 SEQ, 2 PRG, 3 USR, 4 GEOS), then LZSS data running to two bytes before the next signature. Those two bytes are a CRC **whose algorithm the format documentation does not give**, so nothing verifies it. There is no directory, no stored size and no next-entry offset — the entry list is a buffered signature scan, and a hit not followed by a plausible name and a valid type byte is dropped as a false positive so the entry before it keeps running to the next real signature.
- **Wraptor's LZSS is MSB-first, and its dictionary offset is an ABSOLUTE index into the 32 KB output window, not a distance back.** One flag bit selects a literal (8 bits) or a code; a code of 0 escapes to either end-of-stream or "widen the code by one bit", starting at 8. The copy source is `window[(offset - 1 + i) % 32768]` — one-based, and the window wraps rather than sliding. **Bit order was established by measurement**, from the worked example in the format document: MSB-first yields `01 08` and then a BASIC link pointer that walks correctly, LSB-first yields nothing that parses. Do not "fix" it by symmetry with another format.
- **A Wraptor GEOS payload carries nine bytes Wraptor invented, and they are NOT stripped.** Layout, established by inspection since the format document does not describe it: structure (0 sequential, 1 VLIR), GEOS file type, year, month, day, hour, minute, block count low/high — then the GEOS info sector at offset 9, whose first three bytes are always `03 15 BF`. **The payload is served verbatim**, matching what D64 already does for VLIR (`AGENTS.md`: there is no VLIR support anywhere in the codebase); stripping would need a content heuristic that the corpus, being 100% GEOS, cannot validate the negative case of. Two of those fields are duplicated inside the info sector 254 bytes further on, which is what makes the decode self-checking — see the native suite.
- **The Wraptor type byte does not mean what the format document implies, so never use it to detect a GEOS payload.** It tracks the C64 file type, not GEOS-ness: every type-4 entry in the corpus reports PRG in its info sector and every type-3 one reports USR, while BOTH carry the nine-byte GEOS header. So `.decodeType()` maps 4 to `prg`, and anything wanting to know whether a payload is GEOS must look at the payload.
- **A Wraptor name's encoding is decided PER NAME, not per archive** (`WRAMStream::decodeName()`). Wraptor writes the name exactly as the CBM directory held it and flags nothing, and one archive can hold both kinds: a plain CBM name is PETSCII, a GEOS name is the ASCII GEOS itself uses (`ReadPaint`, `M.Randall`). PETSCII has no ASCII lowercase range — $61-$7A are graphics there — so a name carrying any of those bytes is GEOS ASCII and passes through untouched; anything else is read as PETSCII and `toUTF8()`d, which lowercases it (`GEOS` is held as `geos`) per the repository-wide convention. Running `toUTF8()` over a GEOS name instead maps its lowercase bytes to graphics characters. Both sides — the listing and the lookup — must call this one function.
- **A Wraptor listing reports the COMPRESSED span, and the true size only exists after decoding.** Nothing in the container states the decompressed length, and the format document calls decode-to-list "very slow"; `seekPath()` sets the real `_size`. The 32 KB window is heap-allocated with `malloc` + placement new (`-fno-exceptions`, and a 32 KB stack frame is reserved on function ENTRY — the defect `ArcDecoder` shipped with), and decoding one entry needs the window plus the compressed span plus the whole output at once, so **WRA is effectively a PSRAM-board feature**. A stream that runs out of input before its own end marker FAILS rather than serving a short file that looks whole.
- **The `.data/media` corpus moved into `.data/media/archive/<format>/` and five `test_container_entries` cases still pointed at the old paths**, so they had been silently `TEST_IGNORE`-skipping rather than testing anything — including `test_ark_real_archive_data_offsets`, which covers the same class of defect as the LNX one. Paths fixed; the suite now runs 19/19 with none skipped. **A skipped corpus test reads as a pass in the summary line** — check the skip count, not just the status, after any corpus reorganisation.
- **A CBM `.sfx` is a PRG wrapped round an LHA archive, and libarchive will not find it without being told.** `archive_read_format_lha_bid()` enters its self-extracting scan only when the file starts with `MZ` — a DOS/PE executable — and a Commodore self-extractor starts with a two-byte load address (`01 1C` on the sample), so the bidder saw no header, bid 0, and **`raw` won with a single bogus entry spanning the whole file**: `Archive format: (null)`, `filter none`, one `d`-flagged entry the exact size of the container. New `lha:sfx` option sets `lha->opt_sfx`, and both gates — the bidder and `read_header`'s call to `lha_skip_sfx()` — now accept `MZ || opt_sfx`. `Archive::open()` sets it for `.sfx` and registers lha alone. **The scan is opt-in on purpose**: it reads up to 20 KB ahead, and the unknown-extension fallback registers lha speculatively for every file it cannot name, so making it unconditional would put a 20 KB probe in front of every `.gz`. `lha_skip_sfx()` itself was already MZ-agnostic and needed no change — it just scans for a header, and consumes 0 when the archive starts at offset 0, so a plain `.lha` renamed `.sfx` still works.
- **A bidder CAN reach its own format data**: `choose_format()` sets `a->format` to the slot being bid before calling it ("Set up a->format for convenience of bidders"), even though `archive_read_open1()` only assigns `a->format` for real after the winner is chosen. That is what lets the bidder read `opt_sfx`.
- **An ARC-based `.sfx` is still not handled.** `.sfx` now resolves to lha only, so a self-extracting ARC fails the open instead of producing raw garbage — which is the better failure, but it is not support. `arcFS` handles `.sda` (the ARC equivalent) by a completely separate path, keyed on its own extension, and its BASIC-loader skip is ARC-specific — the line-number arithmetic `(line - 6) * 254` gives 503936 for this LHA sample, so it does not transfer.
- **A decoder whose end of entry is an OUTPUT byte count must reconcile `entry_bytes_remaining`** (`archive_read_support_format_lha.c`). `-lh5-`/`-lh6-`/`-lh7-` end when their input runs out, so libarchive's bookkeeping balances by construction. `-lh1-` ends when it has emitted `origsize` bytes and can leave compressed bytes behind — and nothing else ever takes them, because `archive_read_format_lha_read_data_skip()` consumes `entry_unconsumed` and then returns early once the entry is finished. The leftovers must be folded into `entry_unconsumed` on EOF or **every later header is read from the wrong offset**: with the fold disabled, a 25-entry `.lzh` walks as 1 entry. Normally there is nothing to fold, since the bit reader fills a 64-bit cache greedily and has already taken the encoder's few trailing flush bytes — it bites when the two sizes genuinely disagree (an entry whose `origsize` is 0, or a header that under-reports it), which is why the regression test forges a short `origsize` rather than trusting a real archive to reach it.
- **The 128 KiB window all the lzh decoders share must be pre-filled one byte BELOW the real window size.** A match may reach a full window back, and at `w_pos == 0` a distance of `w_size` selects `ds->w_size - w_size - 1` — one byte below what `memset(w_buff + w_size - real, 0x20, real)` filled. The original decoders answer `0x20` there (a circular buffer of exactly `real` bytes, pre-filled with spaces); the old code returned whatever the PREVIOUS entry left at that byte, so the defect was nondeterministic across entries rather than reproducible. Upstream had this edge for `-lh5-`/`-lh6-`/`-lh7-` too; it is now `real + 1`. A wrong byte here is a CRC failure that looks like a Huffman bug. Note the arithmetic assumes `ds->w_size > real` — true for every method (12-16 bits against a 17-bit buffer), but it underflows the buffer if the expanded window is ever set equal to the real one.
- **`seekEntry()`'s size probe must only run for a compressed STREAM, never for an entry inside a container** (`lib/meatloaf/media/archive/archive.cpp`). When `archive_entry_size()` is 0 the probe re-opens the archive and counts decompressed bytes — and that re-open re-reads from the FIRST entry, which **resets a name walk already in progress**. Inside a real container a size of 0 means the file IS empty, so the probe is both unnecessary and fatal: any name sitting past an empty entry can never be reached, and the lookup re-opens the archive about once a second forever. Found on hardware — entry 66 of the 997 in `mce.lha` is an empty file, and `hex mce.lha/MCE.info` never returned. The gate is `isRawCompressedEntry || (entry.size == 0 && hasCompressionFilter())`: a `.gz`/`.bz2` has one entry and a meaningless size field, which is exactly when re-reading from the first entry is correct. Note a regression here presents as a HANG, not an error — the native test that pins it hangs the suite rather than failing it.
- **`archive_read_support_format_all()` is deliberately NOT called in `Archive::open()`'s unknown-extension fallback** (`lib/meatloaf/media/archive/archive.cpp`). That one reference is the only thing linking the cab, mtree, warc and ar readers — **~31 KB of flash text** for formats a Commodore device does not meet, and a plain ESP32 links within ~1 KB of its `iram0_2_seg` window. The fallback registers every format Meatloaf can name by extension, so any of them is still recognized from content alone; adding a format to the extension list means adding it here too. **`empty` is in that list on purpose** — it is what gives a zero-byte file a clean empty listing, and without it that file falls to `raw`, which bids 1 on anything and synthesizes one entry named `data`.

- **`ftps://` asks for TLS up front; `ftp://` gets it opportunistically, on a retry.** With `ftp://`, `fnFTP::login()` connects in the clear and only reconnects with `AUTH TLS` when the server refuses a command with a 4xx/5xx whose text names TLS or SSL (`_tls_required`, set at the banner, at USER and at PASS — servers differ on which one they refuse), so a plaintext server pays nothing. With `ftps://`, `FileSystemFTP::start()` calls `fnFTP::require_tls()` from the parsed scheme and the first attempt is already the TLS one, saving the wasted round trip. **The retry must be capped by whether THIS attempt used TLS (`used_tls`), not by `_tls_required`** — which `ftps://` sets before the first attempt, so testing it would retry a TLS login that had already failed.
- **The PORT decides implicit vs explicit FTPS, not the scheme.** `implicit_tls()` is `control_port == 990` and nothing else, so `ftp://host:990` is implicit too — 990 means implicit whatever the URL called itself. Implicit handshakes the moment the socket is up and reads the banner already encrypted; there is no `AUTH TLS` and no plaintext phase to fall back from, so a failure there is fatal rather than a retry. **`ftps://host` with no port stays EXPLICIT on 21** — deliberate, decided 2026-08-18: RFC 4217 deprecates the separate-port form, modern servers deploy explicit, and meatloaf.cc has no 990 listener, so defaulting to 990 would break the most likely URL. (curl maps `ftps://` to implicit-990; Python ftplib, WinSCP and FileZilla do not. The ecosystem is genuinely split.)
- **`PBSZ`/`PROT` are gated on `control->is_tls()`, NOT on the `AUTH TLS` branch.** Implicit FTPS never enters that branch, and it still needs a protected data channel; keeping them inside it silently left `_data_protected` false for every implicit connection. The `AUTH TLS` branch itself is additionally gated on `!control->is_tls()` so implicit does not try to upgrade a connection that is already encrypted.
- **Implicit FTPS is NOT hardware-verified.** meatloaf.cc has no 990 listener, and a local stub server could not be reached (Windows Firewall blocks inbound, and elevation was unavailable) — and would have failed the CA-bundle check with a self-signed certificate anyway. Explicit FTPS on both `ftp://` and `ftps://` was re-verified on hardware after the restructure. To close this, point it at a real implicit-FTPS server whose certificate chains to a public CA.
- **`FTPSMSession` exists ONLY so SessionBroker keys ftps:// separately.** `obtain<T>()` builds the key from `T::getScheme()`, and explicit FTPS shares port 21 with plain FTP — so unlike http/https, the port cannot distinguish them, and without a distinct class a server accepting both would hand an `ftps://` caller whatever session an `ftp://` caller opened first. It overrides `getScheme()` and `urlScheme()` and nothing else. `FTPMSession`'s scheme-taking constructor exists for the same reason: the `key` member must be spelled exactly as `obtain()` spells it. Both `obtain<>` call sites (`FTPMFile` ctor, `FTPMStream::open()`) must branch on the scheme identically.
- **The control socket is UPGRADED IN PLACE, which means the descriptor changes owner.** The banner and `AUTH TLS` are exchanged in the clear, so esp-tls has to adopt an already-connected socket: `esp_tls_init()` → `esp_tls_set_conn_sockfd()` → `esp_tls_set_conn_state(ESP_TLS_CONNECTING)` → `esp_tls_conn_new_sync()`, which then skips its own TCP connect. **`esp_tls_conn_destroy()` closes that descriptor**, so `fnTcpClient` must let go of it or it is closed twice — the second close landing on whatever unrelated fd has since taken the number. That is what `fnTcpClient::detach()` (new) is for: it returns the descriptor and clears the handle without closing. Capture `localIP()` BEFORE detaching; esp-tls does not offer it, and PORT (active mode) needs it.
- **`fnFtpControl` is the control connection AND the data connection.** It presents exactly the surface `fnFTP` asks of a socket and holds either an `fnTcpClient` or a TLS session, so all ~70 call sites read the same in both modes. Three things in it are not obvious: `available()`/`peek()` need a buffer (`_rx`) because TLS has no `FIONREAD`, and a fill must ask `esp_tls_get_bytes_avail()` BEFORE polling the socket — mbedTLS can already hold a decrypted record while the socket reads empty; the descriptor is set `O_NONBLOCK` *after* the handshake (the handshake itself must block, and `fnTcpClient::connect()` already restores blocking mode when it returns), so every read and write has to treat `ESP_TLS_ERR_SSL_WANT_READ`/`WANT_WRITE` as "retry", not as failure; and `start_tls()` refuses if anything is already waiting on the socket, since a server has nothing to say between its `234` and the handshake.
- **The data channel needs its own TLS session, and `PROT P` is asked for unconditionally once the control channel is protected.** A refusal fails the login when the URL is `ftps://` (`request_data_tls()`); under `ftp://`, where only the server asked for TLS, `_data_protected` stays false and data goes in the clear. **This costs a SECOND concurrent TLS session for the duration of every transfer**, which at `CONFIG_MBEDTLS_SSL_IN_CONTENT_LEN=16384` is ~32 KB of RX buffers; on a PSRAM board `CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC=y` puts those in PSRAM, and on a board without PSRAM the handshake will simply fail and the transfer reports an error. **FTPS is a PSRAM-board feature.** The handshake runs AFTER the `150`, in `start_data_tls()` at the one point both `open_file()` and `open_directory()` pass through, because that is when the server is listening for it. When it fails, `start_data_tls()` also reads the reply the server still owes for the transfer, or the next command would take it for its own.
- **esp-tls neither says goodbye nor times out on an adopted socket.** `esp_tls_conn_destroy()` sends no close_notify, so `fnFtpControl::stop()` sends it (a server may take an upload without it for a broken off one), and `cfg.timeout_ms` is only looked at between blocking reads, so `start_tls()` sets the socket's own timeout first. `test/native/test_ftps_client` runs this ESP32-only code on the host against a stand-in for esp-tls that encrypts nothing; real TLS is board-only.
- **Do NOT assume the data channel can stay in the clear because the server's control-channel refusal said "control channel".** ProFTPD answers `550 SSL/TLS required on the control channel` and then `522 SSL/TLS required on the data channel` separately, and `PROT C` is refused with `534 Unwilling to accept security parameters`. Both had to be observed. Note the 534 was first seen on an ANONYMOUS session and could have been a per-user policy — it was re-confirmed against an authenticated one before `PROT P` was scoped.
- **TLS session reuse is NOT implemented and the server must not require it.** RFC 4217 data connections conventionally resume the control session, and many servers enforce that (ProFTPD's `TLSOptions NoSessionReuseRequired` is the escape hatch); esp-tls cannot resume here because `CONFIG_ESP_TLS_CLIENT_SESSION_TICKETS` is not set on any board. meatloaf.cc accepts a fresh session — **verified before writing any code** with a Python `ftplib.FTP_TLS` subclass that deliberately wraps the data socket without passing `session=`, listing 43 entries either way. A server that does require reuse will refuse every transfer no matter how correct the rest is; that is a sdkconfig change plus `esp_tls_get_client_session()`/`cfg.client_session`, not a bug in this code.
- **The certificate CHAIN is verified against the CA bundle; the NAME in it is not** (`cfg.skip_common_name = true`). FTPS is routinely served under a certificate issued for the machine rather than the name dialled — meatloaf.cc answers with one for `vpsl.techknowpro.com` — and refusing those makes the feature unusable against real servers. The cost is real and worth stating: credentials on that channel are protected from eavesdroppers but not from an active attacker holding any CA-issued certificate. For a server you control, adding the FTP hostname to the certificate's SAN is the actual fix.
- **Credentials in an FTP URL never reached the client** (`network/ftp.h`, `network/ftp.cpp`) — `FTPMSession::connect()` built `ftp://host[:port]` and called `_fs->start(base)` with both credential arguments defaulted, so `fnFsFTP.cpp` substituted `anonymous` / `fujinet@fujinet.online` for EVERY connection. Fixed with SMB's pattern: `ftpSessionHost()` embeds `user[:password]@` in the SessionBroker host key (so the credentials reach the constructor before `connect()` runs, and two users of one server get two sessions), the constructor splits them back off, and `connect()` passes them — **as `nullptr`, not `""`, when absent**, since `start()` tests the pointer and an empty string would send a literal empty `USER`. Both `obtain<FTPMSession>()` call sites (`FTPMFile` ctor and `FTPMStream::open()`) must build the key the same way.
- **An FTP transfer must have OUR end of the data socket closed, promptly and unconditionally.** The server half-closes when it has sent everything, then waits for our FIN before emitting its `226`; it gives up only after its own timeout, measured at a constant **10396 ms** on zimmers.net. So every operation stalls ~10 s AFTER the last byte, and it presents as a hang rather than an error. This bit three times in one session: `close_directory()` guarded `data->stop()` with `if (data->connected())` — which is never true by then, because `connected()` has already peeked and seen the FIN, which is what prints `fnTcpClient disconnected because no bytes to read`; `next_directory_line()` ended a listing without closing; and `FileHandlerFTP::read()` left the socket for `close()` instead of ending the transfer the moment the file was complete. **Never guard the close on `connected()`**, and end the transfer at end-of-data, not at handle destruction.
- **`MALLOC_CAP_SPIRAM` on its own can NEVER be satisfied on a board without PSRAM** — `heap_caps_realloc(p, n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)` in `FileHandlerMem::grow()` therefore failed unconditionally there, whatever the heap looked like, so every memory-cached file (i.e. every file read over FTP or HTTP, since `FileCache` keeps them in RAM until its 200 KB threshold and only ever spills to SD) failed on those boards. Always follow a SPIRAM request with a `MALLOC_CAP_8BIT`/`MALLOC_CAP_DEFAULT` retry, the way `PSRAMAllocator` does. A capability request is a hard filter, not a preference.
- **`PSRAMAllocator::allocate()` aborts on failure rather than returning NULL** (`include/PSRAMAllocator.h`). ESP-IDF builds `-fno-exceptions`, so a container that gets NULL from its allocator uses it anyway: `std::vector`'s `_M_realloc_append` wrote through it and produced `StoreProhibited` at `EXCVADDR 0x1100` — 16 `fsdir_entry`s past address zero — which reads as memory corruption rather than exhaustion. It now logs the size it could not satisfy plus free and largest-block, then aborts.
- **`fnTcpClient::available()` PULLS data into a `std::string`; it is not a counter.** `updateFIFO()` used to resize that string to the whole `FIONREAD` count in one go, which during a fast transfer is several KB and aborts in `operator new` on a small heap. It is now capped at `FNTCP_RX_CHUNK_SIZE` (2048) per call — every caller loops on `available()`, so the remainder simply stays in the socket. The old `for (count = res; count; count -= result)` loop also spun forever if `recv()` returned 0 (peer closed), since `count` never decreased.
- **Free heap and largest CONTIGUOUS block are different questions, and only the second one explains an allocation failure.** `meminfo` prints both. The numbers that settled this session, on an `esp32-wroom32` (no PSRAM): 27 KB free / 14324 largest at idle, and **5960 free / 1972 largest during an FTP transfer** — the data socket and in-flight data cost ~17 KB. Nothing on that board can allocate 8 KB while a transfer is running, which is why the whole-file cache had to go.
- **`CONFIG_LWIP_TCP_WND_DEFAULT` must be small on a board without PSRAM.** It was 65534 on `esp32-wroom32` — a 64 KB receive window advertised by a device with ~23 KB of 8-bit heap, so lwIP accepted far more than the heap could hold and the abort landed in whatever allocated next. Now 5760 (4×MSS), with `SND_BUF` to match and `RECVMBOX` 64 → 16. This is the change that turned a board reset into a clean failure. PSRAM boards do not need it — an earlier experiment on `lolin-d32-pro` was reverted for that reason.
- **FTP file reads STREAM; they are not cached first** (`lib/FileSystem/fnFileFTP.h/.cpp`). `FileHandlerFTP` reads straight off the live RETR connection through a 512-byte buffer, so the RAM cost is the same whatever the file's size. **The transfer starts LAZILY, on the first read** — that is what lets `FTPMStream::open()` keep its seek-to-end/tell/seek-to-start size probe with no network traffic, and is why that code needed no change. Backwards seeks (and forward seeks past 8 KB) restart the transfer at the new offset with `REST`; shorter forward seeks read and discard. `FileCache::open()` is still tried first, so `#cache=sd` is unaffected, and a server that will not answer `SIZE` falls back to the old caching path. A transfer that the server broke off resumes at the same offset, once per `read()`, with a new login if needed. **`REST` itself is not hardware-verified** — every read on a board so far has been forward-only.
- **`DISABLE_DIRCACHE` (undefined by default) makes `FileSystemFTP` stream its directory listing** instead of caching it. `DirCache` holds a `fsdir_entry` per entry — `char filename[256]` plus size and flags, **272 bytes** — from the internal heap on a board without PSRAM, which is the largest single cost of an `ls` over FTP. With the flag set, one entry is held at a time: no sorting (`FTPMFile` passes `DIR_OPTION_UNSORTED` anyway, so only a fuji host slot notices), no listing re-use, and `dir_seek()` re-lists and skips forward. Only `FileSystemFTP` honours the flag; SD, NFS, SMB, HTTP and TNFS still cache unconditionally.
- **`FTPMFile::readEntry()`'s `dir_open` test was inverted** (`if (!fs->dir_open(...))`) — `dir_open` returns true on success, so the scan loop only ever ran on a listing that had FAILED to open, and an FTP wildcard could never match. Fixed; note the same call must `dir_close()` on both exits now that streaming leaves the data connection open.
- **There are TWO independent size limits and relieving one does nothing for the other.** `iram0_2_seg` is the flash-text window — 3,342,304 bytes (0x32ffe0) on every ESP32 (non-S3) board, which is what `.flash.text` has to fit. `iram0_0_seg` is real IRAM — 131,072 bytes, holding `.iram0.vectors` + `.iram0.text`, i.e. everything marked `IRAM_ATTR`/`RAMFUNC` plus the ISRs and newlib functions ESP-IDF places there. A fast loader costs BOTH: its detection tables and session code are flash, its bit-banging byte codecs are IRAM. Enabling `EXTRA_FASTLOADERS` on a WROVER board after freeing 375 KB of flash text still failed to link — `region 'iram0_0_seg' overflowed by 2164 bytes`. Read the region name in the error before assuming which budget you are out of.
- **Everything under `lib/` is linked as a PLAIN OBJECT, not an archive member**, so the linker cannot drop it and gating its callers frees nothing. `lib/meatloaf/codec/retropixels.cpp` had no caller anywhere in the tree and still pulled in all 65 KB of `libretropixels.a`. A feature gate therefore has to wrap the whole translation unit (`#ifndef DISABLE_X` around the entire `.cpp`), and then separately gate the header include, the filesystem instance, and its entry in `MFSOwner`'s list. Components under `components/` are ordinary archives and DO drop when unreferenced — which is the only reason gating the caller works at all.
- **`DISABLE_*` feature gates** (`platformio.ini`, marked `MEATLOAF-GATE` in the source) each drop one large library from the link. Measured on `fujiloaf-rev0` by diffing the linker map of an all-gates build against the baseline, so the figures include the gated library AND its caller code: `DISABLE_LOCATEDB` 406,890 (sqlite3), `DISABLE_SSH` 139,761 (libssh), `DISABLE_TAPE` 119,284 (tapclean), `DISABLE_NFS` 85,287, `DISABLE_WEBDAV_CLIENT` 78,796 (expat — the WebDAV *server* is unaffected), `DISABLE_RETROPIXELS` 75,494, `DISABLE_ISCSI` 52,633, `DISABLE_AFP` 48,810. All ten together free **1,067,152 bytes**. Set them per-board in the `[env:...]` section, never in the shared `build_flags`. Note `DISABLE_LOCATEDB` sits inside `#ifdef SD_CARD` and frees nothing on a board without an SD slot, and the tape/sftp/nfs/afp/iscsi filesystems are already inside `#ifndef MIN_CONFIG`, so those gates are no-ops on a `MIN_CONFIG` board.
- **`CONFIG_SPI_MASTER_ISR_IN_IRAM` is the biggest IRAM lever on a WROVER board.** It is worth 3,542 bytes, which is what makes `EXTRA_FASTLOADERS` fit. `libc.a`'s IRAM comes from the `CONFIG_SPIRAM_CACHE_LIB*_IN_IRAM` options, which are NOT mandatory: their Kconfig help says they only let those functions run while the flash cache is disabled. `CONFIG_SPIRAM_CACHE_LIBTIME_IN_IRAM` is OFF on every WROVER board and in `sdkconfig.defaults` (2026-12-16; ~8 KB: `strftime`, `strptime`, `mktime`, `tzset`, `localtime_r`, `gmtime_r`, called only from task context, e.g. `iecClock::task()`), which pays for the inlined pin accessors. `CONFIG_SPIRAM_CACHE_LIBIO_IN_IRAM` is OFF for `fujiloaf-rev0`, `lolin-d32-pro` and `iec-nugget` (2026-12-29, ~3 KB: `fwrite`, `fflush`, `ungetc` and the rest of stdio, called only from task context). The other LIB groups are still on; check that nothing calls a group with the cache off before turning it off. `CONFIG_RINGBUF_PLACE_FUNCTIONS_INTO_FLASH` and `CONFIG_RINGBUF_PLACE_ISR_FUNCTIONS_INTO_FLASH` are ON for the same three boards (2026-12-29, 1,732 and ~3.3 KB). The IFFL loaders had put `fujiloaf-rev0` 1,692 bytes over `iram0_0_seg`; with LIBIO off and the second ring buffer option it has 4,636 free. The second option is safe only while no driver that uses a ring buffer installs its interrupt with `ESP_INTR_FLAG_IRAM`, and it removes `CONFIG_UART_ISR_IN_IRAM` as a choice. No Meatloaf code uses a ring buffer; the UART driver behind the console does, and its interrupt already ran from flash. The WiFi IRAM optimisations are already off. Turning the SPI master ISR out of IRAM means an SPI transaction cannot be serviced while the flash cache is disabled — nothing here does that, SD and display both run from ordinary tasks — at the cost of a little ISR latency. **Not hardware-verified.**

- **A cipher that round-trips is not a cipher that interoperates.** The vendored CAST5 in `components/afpfs-ng/esp32/cast5.c` shipped with four of its eight S-boxes fabricated (S3 held Blowfish constants; S4, S7 and S8 were invented). Encrypt/decrypt agreed with each other perfectly, so every round-trip test passed while every AFP server disagreed — surfacing only as `Login error: Authentication failed` with a DHX2 nonce mismatch, three layers away from the cause. **Any block cipher, hash or codec vendored into this tree must be checked against its specification's published vectors, not against itself.** For CAST5 that is RFC 2144, and **B.1 is not sufficient**: one 16-round encryption touches ~6% of S1-S4 and one key schedule ~31% of S5-S8, so a table wrong further down passes it and then fails intermittently in the field, because DHX2's random `Ra` selects different entries every login. **B.2, the full maintenance test, is the gate** — a million iterations that saturate all 2048 constants. `test/native/test_cast5/` runs both.
- **AFP's DSI event loop is a THREAD, and three separate bugs came from forgetting that.** It is started once per boot by `afp_main_quick_startup()` and walks the global server list on its own. (1) `AFPMSession::disconnect()` called `afp_free_server()`, which frees the server and its `incoming_buffer` **while still linked into that list** — the loop then reads into freed memory, surfacing later as `CORRUPT HEAP: Bad head ... got <a pointer>` inside an unrelated `free()`. `afp_server_remove()` is the correct entry point: it unlinks first. (2) The list had no lock at all; it now has one (`afp_server_list_lock()`), and the loop publishes the server it is about to read from (`afp_server_loop_set()`) so `afp_server_remove()` waits rather than freeing underneath it. (3) **The lock must NOT be held across `dsi_recv()`** — nothing in afpfs-ng sets `O_NONBLOCK`, so a server that goes quiet mid-message parks the loop inside `read()` indefinitely, and holding the lock there stalls every other AFP caller including the console. That was tried, flashed, and produced a completely dead device. `afp_server_remove()` calls `shutdown()` on the socket before waiting, which is what makes the wait bounded.
- **`afp_unmount_volume()` tears the whole server down when it unmounts the LAST mounted volume** — it logs out and calls `afp_server_remove()` itself, then returns -1, which `afp_unmount_all_volumes()` reports as failure rather than as "already gone". So the obvious teardown sequence (unmount all, then log out, then remove) is a use-after-free on essentially every disconnect. Guard the tail with `server_still_valid()`.
- **A joinable pthread on ESP-IDF keeps its stack and TCB until someone joins it.** `dsi.c`'s `DSI_DSIAttention` branch spawned an 8192-byte handler thread that nothing ever joined, leaking ~9 KB of INTERNAL DRAM per attention packet an AFP server sent. It presents as a one-time step in the heap, not a drip, which is what identifies it: measured 16864 → 7736 bytes free the moment one arrived, then flat. `pthread_attr_setdetachstate(PTHREAD_CREATE_DETACHED)`. **Audit every `pthread_create` in vendored code for this** — it is free on glibc and permanent here.
- **`pthread_kill()` is a no-op stub on this platform, so any upstream code that relies on a signal to cut a `select`/`pselect` short is now a polling loop that never polls.** `afp_main_loop()` waited 30 s and expected `signal_main_thread()` to wake it when a socket was added; `esp32_compat.c` documents the stub but the 30 s it invalidates was never adjusted. A connect adds its socket *after* the loop copied its fd set, so the reply to `DSIOpenSession` sat unread for the full period — twice, counting the retry — making an AFP connect take **~60 s**. Polling at 100 ms on `ESP_PLATFORM` takes it to **1.3 s**. Only fds added mid-select are affected; traffic on an already-registered socket wakes the loop immediately, which is why listings and reads were always fast. The stale `I have no idea what this is a reply to` line went away with it — that was a reply arriving after its request had been dropped during the stall.
- **A one-line stub can invalidate a constant somewhere else entirely, and nothing links the two.** Both the 30 s `pselect` above and the leaked attention thread are that shape: correct-looking upstream code whose assumption a compatibility shim quietly removed. When adding a stub to `esp32_compat.c`, grep for what depends on the behaviour being stubbed out.
- **`server_still_valid()` is the "did the library already free this" test** and it takes the list lock, so it must not be called while holding it, and never across `afp_logout()` with `DSI_DO_WAIT` — that waits for the event-loop thread, which needs the same lock.

- **The console executor's stack is sized per command, and the TARGET decides, not the command.** Measured high-water marks on `console_exec`: task entry 1720, `help` 2016, `ls` on flash 2480, `cd /sd` + `ls` 3188, a d64 image 3828, an HTTPS GET including the TLS handshake 4360 (mbedTLS buffers are in PSRAM, so TLS is cheap here), and **AFP 9332** — afpfs-ng nests three 768-byte `AFP_MAX_PATH` buffers per call and is the only path that needs a big stack. `ls` is 2480 on flash and 9332 inside an AFP volume, so a per-command list would be the wrong axis: `Console::execStackFor()` returns DEEP (16384) when the command line **or the current working path** carries a `://`, or when the command is one of the channel commands `write`/`read`/`open`/`close`, or `run` (a script runs its lines on the same stack) (they move data through whatever stream the channel holds, and `write 2 play youtu.be/<id>` has no scheme yet a cold YouTube play on a tvOS Apple TV used ~11.9 KB), and SMALL (8192) otherwise. The cost of that conservatism is that a trivial command typed while standing in a network path still asks for 16 KB — which is what EVERY command did everywhere before, so it is strictly better than the old behaviour.
- **`ensureExecTask()` deletes before it creates, yields, and falls back.** Deleting first matters because holding 8 KB while asking for 16 KB is how the allocation fails on a tight internal heap; the `vTaskDelay(20)` after `vTaskDelete()` matters because the stack is reclaimed by the idle task, so an immediate re-create can fail on memory that is already free in all but bookkeeping. And when the DEEP creation fails it re-creates a SMALL executor, so the console stays usable — `meminfo`, `reboot` and all local commands still run, and only the command that wanted the deep stack is refused. **Before this, a failed re-creation left no executor at all and the console was dead until reboot.**
- **The executor grows but never shrinks until the idle timeout.** One AFP command leaves it at 16 KB for as long as commands keep arriving; `ConsoleExecMSession`'s 3-minute idle free is what returns it. Deliberate — shrinking on every transition would mean a delete/create pair per command, which is the churn that causes the fragmentation in the first place.

- **A GCR decoder must read its track into RAM once — `G64MStream` now caches the whole half-track (`track_data`, keyed on `cached_track`).** `findSync()` walks GCR ONE BYTE AT A TIME and `readSectorHeader()`/`readSector()` take it five bytes at a time (65 reads per sector for the data alone), so a listing is tens of thousands of container reads. That is merely slow on SD and ruinous over a network filesystem, where each read is a round trip: an `ls` inside a `.g64` on an AFP volume took **61 seconds**, and 2.2 s with the cache. `.nib` already had this fix (`loadTrack()`); `.g64` did not, and `.g71` inherits it from `G64MStream`. The three helpers (`trackPos()`/`trackSeek()`/`trackRead()`) take ABSOLUTE container offsets so the call sites read exactly as the `containerStream->` ones did. **The same shape is worth checking in any decoder that scans a container byte-wise** — it is invisible until the container is remote.
- **AFP byte-range locking is disabled per volume (`VOLUME_EXTRA_FLAGS_NO_LOCKING`), and it must stay that way.** `ll_read()` takes a byte-range lock, reads, then unlocks around EVERY read, and until 2026-12-30 **a failed UNLOCK was reported as `-EIO` even when the read itself succeeded** (`ll_read`'s `ll_handle_unlocking()` branch). That surfaced as a 5-byte read at a mid-file offset failing forever — `ml_read error -5 size[5] pos[135625] fsize[333744]` repeating every ~10 s, the 10 s being the DSI wait — while every earlier read of the same file was fine. Meatloaf is a single reader of these volumes, so the locks buy nothing and cost two extra DSI round trips per read. Set in `AFPMSession::getVolume()` right after `afp_connect_volume()`.
- **`ll_read()` must request `bufsize`, not `size`.** `buffer.maxsize` is clamped to the server's `rx_quantum` but the request was not, so any read larger than the quantum told the server to send more than the reply buffer could hold. Not what caused the `-EIO` above (the quantum here is 131072 and the failing read was 5 bytes), but wrong all the same, and it would bite the moment a caller asked for more than the quantum. A short read is the correct outcome — callers loop, `MMediaStream::readContainer()` among them.
- **The size/offset detail on `AFPMStream::read()`'s error line is what makes this class of bug findable.** `ml_read error -5` alone says nothing; `size[5] pos[135625] fsize[333744] quantum[131072]` immediately ruled out the quantum, ruled out EOF, and pointed at the lock path. Keep it.
- **A bounded HTTP range response is not "the file at that offset" — `MeatHttpClient::seek()`'s "already at pos" fast path is only valid for an OPEN-ENDED range.** With `bytes=N-` (the `_sequentialAccess` form) the response runs to real EOF, so `pos == _position` genuinely means the next byte is `pos`. With a bounded `bytes=A-B` it does not: the response carries only `[A..B]`, and any drift in the paging arithmetic serves the wrong part of the file with no error anywhere. A D81 directory read took that path at offset 400128 against a response ending at 400143 and was handed the BAM instead — recognisable in the entry hex as `FF FF FF FF 28 FF FF FF FF FF 28 …`, the D81 BAM pattern of `0x28` (40 sectors free) followed by five bitmap bytes. Entry 0 of a sector is also where `next_track`/`next_sector` come from, so the link read `FF FF` and the listing stopped after exactly one directory sector (8 entries). **That guard was itself a workaround for esp-idf#18359** — re-requesting on a reused handle returned unwritten buffers — so it is safe to drop only because `patch_framework.py` now fixes that. The two are coupled; do not restore one without the other.
- **Never request more from an open range than it can serve.** `MeatHttpClient::read()` caps `size` to `_rangeEnd - _position + 1`, which turns an over-long request into a SHORT read that re-pages, instead of a full count whose tail the response never carried and whose bytes the caller therefore never wrote. **The re-page test must compare against the CALLER's original size, not the capped one** — capped, a full read looks complete and never re-pages.
- **A Range request must ask for exactly what is wanted.** `rangeEnd` was `position + size + 5`, over-fetching 6 bytes on every request. That existed only to guarantee a short read, because the re-page test was `bytesRead > 0 && bytesRead < size` and a range consumed EXACTLY returns 0 next time, which was indistinguishable from real EOF. The margin left 6 unconsumed bytes in every response, so a caller that seeks rather than reading straight through slid 6 bytes further out of alignment per request. Fixed at the cause: a 0-byte read now means "range exhausted" whenever the total size is known and `_position` has not reached it, and it re-reads from the newly opened range rather than reporting EOF.
- **`MeatHttpClient::_error` is sticky, and a keep-alive the server dropped therefore failed the SUCCESSFUL retry that followed it.** `HTTP_EVENT_ERROR` sets `_error = 1` from the event handler; **nothing ever cleared it** — `init()` resets `_size`, `_position` and `lastRC` and leaves `_error` alone. A reused connection the server had already closed is an EXPECTED condition, and `processRedirectsAndOpen()` handles it properly (`reused connection was closed by the server, reconnecting`, then `continue` without spending a retry slot) — but the reconnect's clean **200** then hit `else if (lastRC > 399 || _error != 0)` and was reported as `opening stream failed, httpCode=200`. **A 200 in that message is the signature**: the status is fine and it is `_error` that failed the request. The caller got `_is_open == 0` and the C64 got a **zero-byte LOAD** — `Sent 0 bytes`, no error the program can distinguish from an empty file. Fixed by clearing `_error` at the top of `openAndFetchHeaders()`, after both early returns (a call that never attempted anything must not clear a prior error, and those paths return 0 into the `lastRC <= 0` fatal branch anyway). That is the one funnel both callers pass through — `processRedirectsAndOpen()`'s loop and `read()`'s re-page. **Hardware-verified 2026-09-20** on fujiloaf-rev0 driving a real C64 (Ultimate 64, JiffyDOS) running KoalaScope against `vortex.jammingsignal.com:8064`: the defect path was REACHED (one `reconnecting`, with `Error write request` / `Connection reset by peer` preceding it) and produced **zero** `opening stream failed`, **zero** `_is_open=0` and **zero** `Sent 0 bytes`, with 12/12 pictures delivering all 10003 bytes — the load that absorbed the reconnect took 4.43 s against 2.88 s for the others. **Verify this one on the log PAIR, never on the outcome**: the drop is a server-side race, so a run where the slideshow simply plays is equally consistent with the drop not having happened — if `reconnecting` does not appear, the test never reached the defect. There is no native test; `MeatHttpClient` needs `esp_http_client`, so this is hardware-verified only.
- **A chunked response with no Content-Length leaves `HTTPMStream::size()` at 0 forever on the full-mode path, and that is not a bug to "fix" by assigning `_size`.** `iecDrive::open()` forces `in|out` when the name carries `://` and the channel is >= 2 (what `OPEN 2,8,2,"http://..."` does), and that path reaches `HTTPMStream::read()`'s SIMPLE-GET fallback, which never puts a size on the stream — so `available()` sits on its unconditional `HTTP_BLOCK_SIZE` hint and `eos()` is never true. It still terminates correctly: the refill loop ends when a read returns 0 and `readBufferData()` latches `m_eos` on `m_len == 0`. **Copying `client->_size` onto the stream would TRUNCATE it** — on a chunked response that member is an accumulator (`_size += evt->data_len` in `HTTP_EVENT_ON_DATA`), i.e. bytes RECEIVED so far, so `available()` would become "received minus consumed" and read 0 whenever the reader catches up to the current chunk. For the same reason a `_size` far below the real length in a log line (`_size=351` for a 10003-byte file) is not a header-parsing fault, it is how much had arrived when the line printed. Measured 2026-09-20 on `vortex.jammingsignal.com:8064`, which serves chunked, sends no Content-Length and ignores `Range:` entirely.
- **`patch_framework.py` must be enabled in `platformio.ini`, and it is gitignored so nothing warns when it is not.** It was commented out locally while `platformio.ini.sample` had it on, so esp-idf#18359 was unpatched on framework-espidf@3.50503.0 and a D64 over HTTP aborted with `assert failed: http_on_body esp_http_client.c:318 (res_buffer->orig_raw_data == res_buffer->raw_data)` — body bytes arriving during `fetch_headers` on a handle whose previous response was left partly consumed. Still required at this version: 3.50503.0 is IDF 5.5.3 and upstream's own fix (`esp_http_client_clear_response_buffer()`, which `openAndFetchHeaders()` already has an `ESP_IDF_VERSION`-guarded call waiting for) lands in 5.5.5. **Check for the `MEATLOAF-PATCH` marker in the framework's `esp_http_client.c` before debugging any stale-buffer HTTP symptom.**

- **WiFi keeps trying to reconnect once its attempts are used up only with `wifi.auto_reconnect` on** (`config.json`, default 0; `config wifi.auto_reconnect 1` turns it on). It is read each time a retry is scheduled or fires. With it off the board stays offline after the attempts and the stored networks, as before. With it on, after `FNWIFI_RECONNECT_RETRIES` (4) attempts and the stored networks, `WiFiManager::_wifi_event_handler()` arms a one-shot `esp_timer` for `FNWIFI_RECONNECT_DELAY_S` (30 s). The timer only posts an event; the handler then calls `connect()` for the saved network, and a failed round arms the timer again. A disconnect that arrives during a scan arms it too. `stop()` ("wifi disconnect", "wifi disable"), `join()`, any new `connect()` and a successful connection cancel it, and it does nothing while WiFi is disabled or no network is saved. A scan that fails to start clears `_scan_in_progress` whatever the option says, since no `WIFI_EVENT_SCAN_DONE` follows and a stuck flag would block even the first attempts. Not yet verified on a board.
- **A board that transfers badly over WiFi may simply be on the wrong mesh node.** `WiFiManager::connect()`/`test_connect()` used ESP-IDF's default fast scan, which joins the FIRST AP it hears for the SSID; they now set `scan_method = WIFI_ALL_CHANNEL_SCAN` and `sort_method = WIFI_CONNECT_AP_BY_SIGNAL` (`lib/hardware/fnWiFi.cpp`). The connect event logs `bssid[...] channel[...] rssi[...]` and the console `ifconfig` shows `Channel:` and `RSSI:`. **Check RSSI before debugging any network throughput problem**: on fujiloaf-rev0 with a mesh node in the same room the board sat on a distant node, and a capture showed 197 retransmissions for 784 segments, 300-600 ms ACK delays and the advertised window open the whole time - the loss was on the air, not in Meatloaf. Joining the strongest node (-34 dBm) took 1 MB uploads from a 60 s timeout to 13-16 s.
- **`CONFIG_LWIP_TCP_WND_DEFAULT` is 23040 (16 x MSS) on every PSRAM board with `RX_BA_WIN=16`, and in both `sdkconfig.defaults` files.** 65534 let the sender burst more segments than the WiFi RX buffers (10 static / 32 dynamic, AMPDU window 16) can hold; the overflow is dropped and each drop costs a retransmission timeout starting at 1.5 s. Measured on a good link (fujiloaf-rev0, 1 MB, 3 runs): 23040 gave PUT /sd 77-101 KB/s and network-only 216-440 KB/s, 65534 gave 45-67 and 61-73. The five non-PSRAM boards (RX_BA_WIN=6) were left at their own values, untested.
- **httpd never removes the start of a chunked request body from its read-ahead, and runs it as the next request.** It parses up to 128 bytes past the headers and keeps them in `sd->pending_data`; a chunked request has `remaining_len == 0`, so its own cleanup skips them. `Request` reads that body through `body_capture.cpp` instead, so the bytes stay behind: the next request on the connection answered 400, and a file whose text starts with `DELETE /x HTTP/1.1` had that line EXECUTED. `Request::finishBody()`, called after every response, drops them with `body_capture_drop_read_ahead()`. It also reads the end of the framing (CRLF, zero chunk; at most 500 ms) of an upload that was answered as soon as its last data byte arrived (`X-Expected-Entity-Length`, Finder), because closing a socket with unread bytes resets it and the client can lose the answer. TCP keepalive (5 s idle, 5 probes 1 s apart) ends a transfer whose client vanished after about 10 s; a slow client answers the probes.
- **esp_http_server calls a URI handler only after it has parsed the first BODY byte** (`cb_on_body` sets `PARSING_COMPLETE`, `httpd_parse.c`). So no handler can answer `Expect: 100-continue` in time - every client that sends it waited out its own timeout (1 s for curl) first. `body_capture.cpp`'s recv override sees the raw header block and sends `100 Continue` the moment it is complete; `Request::handleExpect()` skips its own send when that happened.
- **httpd's own response functions are slow on WiFi: `httpd_resp_send()`/`_send_chunk()` write the status line, every header and every chunk's framing as separate writes**, and with `TCP_NODELAY` each is its own packet (~55 ms per response, even with no body). `WebDav::Response` writes everything itself through `httpd_send()` - headers and a small body in one write, each chunk with its framing in one write (`sendHeadersRaw`, `sendChunk`, `sendBody`). Nothing in the WebDAV path may call `httpd_resp_*` to send; `HttpServer::send_http_error()` (browser HTML error pages for GET) is the one exception.
- **WebDAV GETs do not go through `send_file()`.** `get_handler` sends a GET of an existing file to `webdav_get()` (raw bytes, `Content-Length`, ETag, `Range`) when the client is a WebDAV client (`WebDav::isDavClient()`: User-Agent `WebDAVFS`, `Microsoft-WebDAV-MiniRedir`, `litmus`, or `Translate: f`) or the file is outside the web root. `send_file()` templates `.html`/`.xml`/`.json` and swaps in `foo.gz` for `foo`, so a Finder copy of the web UI came back altered and at a different size from its PROPFIND length. Browsers inside the web root and every directory GET keep `send_file()`.
- **Big WebDAV GETs and PUTs (> 64 KB) run on a `webdav_io` task, one at a time** (`WebDav::TransferWorker`, `lib/www/webdav/transfer_worker.cpp`, on the general `BackgroundJob` in `lib/task`) via `httpd_req_async_handler_begin()`; httpd skips a socket owned by an async request for `select()` and LRU purge, so listings and small requests keep being served. Before, a Depth 1 PROPFIND issued during a 20 MB download waited 106 s. Whether one is running already and whether memory suffices is checked BEFORE `begin()`, because once it succeeds the original request can no longer read its body; otherwise, or when the task cannot be created, the transfer runs inline. **The task lives only as long as its transfer** - resident, its 8 KB internal stack cut the largest free internal block from 32 KB to 11 KB - and logs the stack it left free (`webdav_io least free stack[N]`). **None of this is global**: `HttpServer`'s state owns the `WebDav::Server`, that owns its `transfers`, and handlers reach both through `user_ctx`, which `webdav_get()`'s own registration in `web_server.cpp` must set too. `WebDav::Server`'s lock table is shared by both tasks and guarded by `lockMu`. **Three rules the final review found the hard way:** (1) `httpd_stop()` frees every session and the server state WITHOUT waiting for async requests, so `HttpServer::stop()` calls `transfers.stop()` first and frees the `WebDav::Server` last - it refuses new transfers, `shutdown()`s the running job's socket and waits for the task to end (before, a WiFi drop mid-transfer left the worker writing to freed state and possibly a recycled fd). (2) `httpd_req_async_handler_begin()` zeroes the original's `remaining_len`, so httpd no longer drains an unread body: `Request` counts body bytes read and `connectionReusable()` is false while a Content-Length body is unfinished - a refused 130 KB upload whose body held `DELETE ...` lines had those lines EXECUTED as requests. (3) To close an async connection, call `WebDav::body_capture_end_input()` and then `shutdown(fd, SHUT_RD)`, both BEFORE `httpd_req_async_handler_complete()` (`shutdown()` alone still hands out the data lwIP had queued, and a refused 128 KB upload had its body executed in 2 of 13 tries); `httpd_sess_trigger_close()` races either way (before complete, httpd can delete and reuse the slot while `for_async_req` is set; after it, httpd parses the leftover body first). **A request that needs the file a transfer has open waits until it is over** (`Server::interferes()`, `wait_for_file_in_use()`): FatFs is built with `CONFIG_FATFS_FS_LOCK=0`, so a DELETE or an overwrite during a big upload would hit the open file. The task gives a connection back before the transfer counts as over, so `TransferWorker::start()` first waits for one that has no socket any more; without that the client's next big transfer ran on the httpd task and blocked everything.
- **A PUT/GET/COPY buffer must be internal DMA-capable RAM for the SD card** (`DAV_IO_BUF`, 8 KB; 4 KB when that does not fit beside the `webdav_io` stack; PSRAM only after both). From a PSRAM buffer the SDSPI driver bounces every 512-byte sector as a separate single-block write: a 4 MB PUT spent 38.6 s inside `write()` from PSRAM against 11-12 s from DMA RAM. 4 KB measured PUT -15%, GET -9%; 16 KB the same as 8 KB.
- **WebDAV COPY and MOVE must not delete the destination until the source is known to survive it.** `pathsOverlap()` (`dav_util.cpp`) refuses a copy or move onto itself or between a folder and something inside it (403), and COPY checks that the source exists first. On `/sd` it ignores case, because FAT finds `a.txt` as `A.TXT`: a MOVE that only changes case is a rename, not an overwrite. MOVE within one filesystem renames first and deletes the destination only when the rename says it is in the way. A MOVE between flash and `/sd` deletes the source only when every byte was read and the destination closed without an error.
- **A WebDAV lock is checked against what the request really changes** (`Server::lockStatus()`). DELETE, MOVE and a COPY that replaces its destination also need the tokens of the locks BELOW the path (`LockTable::blocksRemoval()`); PUT, MKCOL and PROPPATCH only those covering it. A list in the `If` header is about the resource its tag names, not always the request URI, so a client may send only the destination's token. On `/sd` a lock ignores case, as FAT does.
- **On FAT, `stat()` of a name scans its whole directory**, so per-request cost grows with folder size - in a 200-file folder each `stat()` is ~30 ms, and a Finder copy makes ~12 requests per file. `webdav_mfile()` therefore serves a path that exists locally as a `FlashMFile` without `MFSOwner::File()` (the same local-first precedence `send_file()` has), routes a missing path through `MFSOwner` only when a parent folder holds a `.config` (absence remembered per folder for 10 s), and the `.config` caches are cleared only when a `.config` or a folder is written, removed, copied or moved (`configTouched()`) - not after every PUT and DELETE.
- **A `#` in a local path is part of the name; in a URL it starts the fragment.** `MFile`'s constructor calls `resetURL(path, true)`, which keeps the `#` when there is no scheme and no host, and `MFSOwner::File()` looks for a fragment only when the path has a scheme. Any other `resetURL()` on a local path must pass `true` too, or `a#b.txt` becomes `a`. A missing `#` name below a `.config` is not redirected by WebDAV, because the redirect makes it a URL.
- **WebDAV refuses names containing `?` with 403** (`Server::uriToPath()`). MFile parsing reads it as a query and would store `a?b.txt` as `a`; a refused copy is better than a silently renamed one. `+` in a path is a literal plus (`urlDecode(uri, false)`) - Finder sends it unencoded and it used to be stored as a space.
- **`/.sys/secrets` and everything below it answers 403 to every web and WebDAV method** (OPTIONS answers its usual 200), in any spelling of the path (`WebDav::isPrivateKeyPath()`, called by `Server::uriToPath()` and `send_file()`, which checks the path the MFile RESOLVED to, since the URL parser drops a `//host`, a `scheme:` and a `/:`); so do the five old names `/.sys/airplay.json`, `.tmp`, `.bak`, `/.sys/adbkey`, `.tmp`, for boards that went back to older firmware for a while; a folder COPY leaves them out, and a MOVE, DELETE or overwrite of a folder that holds one is refused, as is renaming a folder that would bring one in (`folderMovePlantsPrivateKey()`, also in `FlashMFile::rename()` and `FileSystemLittleFS::rename()`) - the rule is in `lib/utils/private_files.*`. **The console, a `LOAD` from the C64 and the FujiNet flash filesystem cannot open or rename them either**: `FlashHandle::obtain()`, `FlashMFile::rename()` and `FileSystemLittleFS` refuse, and a console command that uses POSIX calls opens with `fopenUnlessPrivate()` - use it in any new one. Deleting them there is allowed: it is how a secret is reset (then reboot, the firmware holds a copy in RAM). The modules that own the secrets use plain `fopen()`.
- **New secrets go in `secrets()` (`lib/utils/secrets.h`: name/value pairs, one JSON file per kind, written as `.tmp` and renamed) or as a file in `/.sys/secrets`; nothing has to be named anywhere.** Never in `config.json`, `config.ini`, on the SD card or in a log line. A secrets file that exists but cannot be read is an error and is never replaced. Older places are emptied at boot (`secrets_move.cpp`, `wifi_secrets.cpp`, `config_secrets.cpp`), and only after the new file is written. User help: `docs/secrets.md`.
- **`mstr::sha1()` built its hex string from the digest as a C string**, so a `0x00` byte truncated it (4 of 34 ETags in an `/sd` listing; empty when the first byte was 0). It now uses all 20 bytes. ETags changed once for every file.

- **`cast://` is a command/status channel, and `CASTMStream::read()` MUST alternate one status line with a 0** (`lib/meatloaf/service/cast/cast_stream.cpp`). `IECFileDevice` latches EOS the first time `readBufferData()` sees `m_len == 0`, so a read that returns 0 twice in a row kills the channel, while a read that never returns 0 hands a C64 an endless status. Each refill therefore builds exactly one fresh line (one driver `status()` query, reflecting any command written since) and the next stream read returns 0, which ends that same channel fill (`readBufferData()` breaks on `got == 0`) - so the CHANNEL never ends: `INPUT#` stops at the CR, a `GET#` loop waiting for `ST=64` runs forever, and the console `read` stops a `cast://` channel after its first CR (2026-12-07; before that it streamed lines until ESC); `eos()` is false while open and `write()` discards a partially delivered line. Pinned by `test_stream_read_alternates_line_then_zero`. `IECFileDevice` reads up to two bytes ahead, so a line can be one `INPUT#` older than the moment it is read; but a WRITE on a read/write channel now calls `clearReadBuffer(channel)` (`iecDrive::write`), so those bytes are dropped and the next `INPUT#` after a `PRINT#` starts at the fresh line, not a mid-line fragment such as `plpaused`. Status lines are capped at 88 bytes including the CR (C64 `INPUT#`'s buffer): the source field keeps its tail behind `...`.
- **A cast command is assembled by `CastLineBuffer`, not per `write()`**: a command may arrive split across writes or exceed one IEC chunk (a long URL); a line over 1024 bytes is an error line, never a crash. Commands arrive PETSCII -> `mstr::toUTF8()` -> parsed; status leaves via `mstr::toPETSCII2()`. Status format is exactly `<state>,<position>,<duration>,"<source>"` + CR, states `idle|buffering|playing|paused|error`, position/duration whole seconds and empty when unknown; `"` in a source or error is replaced with `'` and control characters are stripped so one status stays one `INPUT#` field. Never case-fold URLs, ids or paths; only verbs and status words.
- **Local files are served by Meatloaf's own web server.** `castLocalUrl()` accepts only an absolute path and builds `http://<meatloaf ip>/<per-segment percent-encoded path>`; it refuses `..`/`//` traversal, anything under `WWW_ROOT "/"` or `"/sd" WWW_ROOT "/"` (the web UI would otherwise be offered as media) and anything the `local_file_ok` callback (a real on-disk regular-file check) rejects, so a path inside a disk image, a directory or a missing file is refused with a message.
- **`MSession` has a hold count (`hold()`/`unhold()`/`isHeld()`), and `SessionBroker::service()` treats a held session as in use. The Chromecast, Fire TV, AirPlay, AirPlay 2 and WebSocket sessions use it.** So does the NFS session, through `SessionHold`, while it mounts an export or opens a file. Before the broker disposes a session it checks again, under the lock, that nobody used, reconnected or replaced it while the pass was out on the network (`still_due()`, natively tested in `test_session_broker`). The broker decides "in use" by matching drive/console cwds against the session URL; a cast cwd is `cast://<device name>` while the session is `ccast://<ip>`, so it never matched and a Chromecast session was disposed ~5 s after every command. The driver holds the session for its own lifetime (= the open stream). `unhold()` is a compare-exchange that never goes below 0.
- **A Chromecast session's recursive mutex covers EVERY use of its TLS socket**, `keep_alive()`, `disconnect()` and the destructor included, because the broker's keep-alive runs on the broker task while commands run on the IEC task - the same unlocked-socket race as the NFS `0x6400` corruption. A command holds the lock across its whole sequence (a `Guard`: acquire IO + lock) so a keep-alive drain can never swallow a reply the command is waiting for; `keep_alive()` takes it with a zero wait and returns true (busy = alive) when a command holds it, and `disconnect()` waits at most 500 ms because the broker calls it under its own global lock. After a reconnect `keep_alive()` opens the receiver virtual connection (`CONNECT`) before `PING`, and it drops the connection when nothing has arrived for 15 s (the receiver PINGs every 5 s).
- **Every Chromecast wait is bounded by an absolute deadline, and each loop must test the deadline itself.** `receive()` only checks its deadline in the no-data branch, so a frame flood keeps a loop spinning forever: `request()`, the keep-alive drain and the launch wait (`play()` waiting for the launched app's transportId) all check `nowMs()` at the TOP of every iteration. Bounds: each reply wait 3 s; a control or status command 5 s; `play` 12 s (connect + LAUNCH + LOAD + settle cannot reliably fit 3 s); an unreachable device still fails at the 3 s connect bound. The LAUNCH reply and the transport wait share one launch bound (6 s for the default media receiver, 12 s for a cold YouTube app) inside the play budget. **The LOAD reply waits for the whole play budget, not one reply time**: a receiver answers LOAD only when the media has started or failed, measured 1.9-2.8 s for a remote mp4 on an onn. 4k streaming box (2026-12-08), so a 3 s wait reported `no response` for a movie that went on to play. A LOAD that gets no reply on a live connection counts as started. An idle/finished media status clears `media_session_id` (`ccUpdateMedia()`) so a dead session is never reused, and every control re-reads receiver and media status first.
- **`MeatSocket` has an optional TLS mode (`setTLS(true)` before `open()`) backed by esp-tls, and `TCPSMSession` (scheme `tcps`) is its session class** (`lib/meatloaf/network/tcp.h`). The key is spelled `tcps://host:port` exactly as `SessionBroker::obtain()` builds it (the reason `FTPSMSession` exists). The certificate is NOT verified (`skip_common_name`, no CA bundle; needs `CONFIG_ESP_TLS_SKIP_SERVER_CERT_VERIFY=y`, set in the board sdkconfigs and `sdkconfig.defaults` but not in `sdkconfig.defaults.esp32s3`) because a Chromecast presents a self-signed device certificate. `readTLS()` checks `esp_tls_get_bytes_avail()` before polling the socket; a fatal TLS error drops the handle and returns 0 (so `TCPMStream` sees EOF and `isOpen()` goes false) rather than -1, which `TCPMStream` would cast to 0xFFFFFFFF. `setTLSWriteTimeout(ms)` bounds `writeTLS()` (default 10 s; the Chromecast session sets it to what is left of the command deadline before each write). The plain `tcp://` path (modem, IRC) is untouched. There is no `tcps://` filesystem.
- **The Roku driver uses a raw `esp_http_client` handle per request, not `MeatHttpClient` (accepted deviation from the spec).** A fresh handle per request avoids `MeatHttpClient`'s sticky `_error` and range-paging state; each request has a 3 s socket timeout plus an absolute 3 s read deadline, and pause/resume share one budget for the state query and the key press. The `esp_http_client` timeout is per operation, so a pathological trickling server can use ~2-3x the budget. It duplicates a little of `castHttpGet()` in `cast.cpp`, which stays separate (static, GET-only).
- **Cast discovery is bounded, and mDNS runs CONCURRENTLY with SSDP**: the four PTR searches (`_googlecast`, `_airplay`, `_amzn-wplay`, `_sonos`) are started with `mdns_query_async_new()` for a 2.5 s window, SSDP collects for the same 2.5 s while they run, and the results are collected afterwards (`mdns_query_async_get_results()` hands them over only once a search has FINISHED, and the caller frees them; a search still running cannot be deleted). The mDNS task resends an active query every 1000 ms. **Do not go back to one sequential `mdns_query_ptr()` per type**: the mDNS session is freed when idle, so every discovery starts with `mdns_init()`, and a single 650 ms query sent right after it was answered by nothing - the Google Home vanished from two listings in a row (2026-12-05) while the Mac saw it. After the change 5 of 5 discoveries listed all six players in 3.3 s. mDNS hostname lookups (an A query for a hostname with no address, 300 ms each) share one absolute deadline (window + 800 ms); the Roku/Samsung/Sonos description GETs get their own 800 ms from when the mDNS results have been collected (2026-12-20: that collection often ends at 2.6-3.1 s, past the shared deadline, so those players were listed by IP - a different one on each search); a player whose name is not found in time falls back to its IP and logs `no name from <ip>` (worst case ~6.2 s on the IEC task); the list is cached 60 s and `find()` forces one rediscovery only when its own call did not just run one. `castAssignNames()` lowercases names, de-duplicates them and replaces `/`, `:`, `\`, `,`, `*`, `?`, `=` and `"` with `-`. Samsung's hostname-LOCATION `getaddrinfo` is still unbounded.
- **mDNS data lives in PSRAM on every PSRAM board (`CONFIG_MDNS_MEMORY_ALLOC_SPIRAM=y`, 2026-12-19; also the vendored component's default when there is PSRAM).** The library allocates with explicit capabilities, so `CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL` does not reach it: with the stock `_INTERNAL` setting the results of one discovery held ~21 KB of internal RAM until they were freed, and left it fragmented for good. Measured on lolin-d32-pro over five searches with ten players around: lowest internal free 5.1 KB -> 24.5 KB, largest internal block afterwards 6.9 KB -> 25.6 KB. The mDNS task's 4 KB stack stays internal.
- **A `cast://` listing always shows each player's type** in the CBM type column, cut to three letters (`rok`, `son`, `cca`, `atv`, `ftv`, `tiz`), whatever `settings.directory.extension_types` says (`iecChannelHandlerDir::readBufferData()`, `m_dir->scheme != "cast"`). It is not a host file extension, and C64 programs choose commands by it (castmas offers a Sonos only music and radio). With extension_types off (as for C64 OS) every player used to list as `PRG`.
- **A colon in a URL path is kept unless it follows a `/`** (`PeoplesUrlParser::processPath()`): only `dir/:file` is the CBM separator, the same rule `MFSOwner::File()` applies. Any colon used to be taken as the separator, so `https://commons.wikimedia.org/wiki/Special:FilePath/x.jpg` was fetched as `.../SpecialFilePath/...` (404). Tested in `test_archive_extract` (`test_url_path_*`), the suite that compiles the real parser.
- **An AirPlay photo's 15 s (`AIRPLAY_PHOTO_MS`) covers sending it to the receiver and its reply, and starts once the image is open and its first chunk read.** Opening the image is one blocking call that no deadline can cut short (the HTTP client's own timeouts bound it), so a play can hold the IEC task for those plus 15 s. Wikimedia was measured at ~9 s to open and ~12 s more for the first read (two TLS connections through its redirect), against ~1 s for `api.meatloaf.cc` - so castmas's sample pictures are hosted on `api.meatloaf.cc/media/images/`.
- **`DISABLE_CAST` gates the whole cast filesystem** (each `lib/meatloaf/service/cast/*.cpp` is wrapped whole in `#if !defined(DISABLE_CAST) && !defined(MIN_CONFIG) // MEATLOAF-GATE`, so MIN_CONFIG boards carry none of it; because `lib/` sources are plain objects; `castFS` is registered only inside the `#ifndef MIN_CONFIG` service section of `lib/meatloaf/meatloaf.cpp`). **Per-board gates, by decision**: `lolin-d32-pro` sets `-D DISABLE_CAST` (with cast its `iram0_2_seg` overflowed by 17,625 B); `fujiloaf-rev0` keeps cast and sets `-D DISABLE_LOCATEDB -D DISABLE_TAPE` (user decision 2026-12-04, chosen over `DISABLE_WEBDAV_CLIENT`), so it has no `locate`/`updatedb` and no `.tap`/`.dmp`/`.htap`; `esp32-s3-devkitc-1` needs no gate.

- **`ws://` / `wss://` is a WebSocket CLIENT channel** (`lib/meatloaf/network/ws_proto.*` RFC 6455 framing and handshake, `ws_stream.*` the channel, `ws.*` `WSMSession`/`WSMFile`/`WSMFileSystem`; spec `docs/superpowers/specs/2026-12-09-websocket-client-and-sonos-clip-design.md`). **One connection per OPEN** (the broker key carries a serial, `ws://host:port/path#<n>`, so two OPENs of one URL never share; the stream holds the session and releases it on close). Each line PRINTed (to CR; LF ignored) is one text message, PETSCII -> UTF-8; each message received reads back as ONE line ending in CR (text: inner CRs dropped, UTF-8 -> PETSCII; binary: raw), and a message is never split, whatever its length (up to `WS_MESSAGE_MAX`, 16 KB). With nothing received for 1 s (`WS_READ_WAIT_MS`) a read returns an EMPTY line (a lone CR), so an `INPUT#` never hangs; a server close ends the channel (EOS). Like `cast://`, every refill is one line followed by a 0, so the channel never latches EOS while open, and the console `read` stops a `ws://` channel at its CR. **`MStream::discardsReadAheadOnWrite()`** (default true) is what lets `iecDrive::write` drop the two read-ahead bytes on an `in|out` channel after a PRINT# (the `cast://` behaviour); `WSMStream` answers false, because those bytes are part of a message the server already sent and dropping them would lose data. Pings are answered while a read waits; there is no broker keep-alive (`keep_alive_interval = 0`), but after 30 s of silence (`WS_PING_IDLE_MS`) a read sends a PING and closes when nothing arrives within 10 s (`WS_PONG_WAIT_MS`), and a `recv()` reset (ECONNRESET/ENOTCONN/ETIMEDOUT/EPIPE/ECONNABORTED, which `MeatSocket::read()` reports as "no data") ends the channel. A line that ends exactly at the size a `read()` asked for owes no 0 (the fill loop stops on a full 512-byte buffer without reading again), or a 511/1023/... byte message latched EOS. `iecChannelHandlerFile::write()` keeps its buffered bytes when `discardsReadAheadOnWrite()` is false. Server certificates are not verified (as for `tcps://`), but **a NAMED host now gets SNI**: `MeatSocket::openTLS()` used `skip_common_name`, which also drops SNI, and Fly-hosted echo.websocket.org closed every handshake (-0x7280); IP literals keep the old behaviour, so Chromecast and Sonos are unchanged. Gated by `DISABLE_WS` (whole-file, plus the `meatloaf.cpp` registration). **Hardware-verified 2026-12-09** (fujiloaf-rev0 console, device 30): `wss://echo.websocket.org/` greeting, echo and the 1 s empty line; a 150-character message whole; a local test server's close (Meatloaf answers close 1000, the channel ends, the broker drops the session); `wss://10.255.255.1/` fails in about 5 s with 74. Not driven from a C64.
- **`ai://` is a conversation channel** (`lib/meatloaf/network/ai.*` and `ai/`, details in `lib/meatloaf/AGENTS.md`, user help `docs/ai.md`, spec `docs/superpowers/specs/2026-12-31-ai-filesystem-and-secrets-design.md`). An API key belongs to an ORIGIN (scheme, host, port), not to a provider name: it is looked up by the url of each request and goes nowhere else, redirects are not followed, and it is never logged. A read holds the bus task for up to 60 s, so the other drives do not answer meanwhile.
- **`include/cbm_defines.h` defines a macro `TIMED_OUT`** (-1), which breaks any enum member of that name in a file that sees it.
## Recent Changes (December 16, 2026)

### IEC host: dump, write and copy physical disks

Branch `build-iechost` (spec `docs/superpowers/specs/2026-12-14-iec-host-disk-images-design.md`, plan
`docs/superpowers/plans/2026-12-14-iec-host-disk-images.md`). `iec dump`, `iec write` and `iec copy` move whole
disks between images and real drives, OpenCBM-style (`U1`/`U2` + `B-P` on a `#` channel), with JiffyDOS bytes when
the drive answers. The full reference, every rule below and the measured table are in `docs/iec-host.md` sections
4, 7 and 8; the capture workflow is the `iec-logic-analyzer` skill.

- **Hardware-verified** (lolin-d32-pro, every result compared by MD5 with the source): 1541 JiffyDOS 5.0 write
  419 s and dump 280 s; 1571 D71 write 1113 s and dump 894 s, including a single-sided disk formatted double-sided
  first; `iec copy 8 9` 1541 -> 1571 785 s; 1581 JiffyDOS 6.0 D81 write 853 s and dump 534 s; ESC; a drive switched
  off mid-dump. **Not hardware-tested**: CMD HD/FD partitions, DNP, a `U2` cut short. A whole `.dhd` is refused.
- **The transfer runs on core 1** (`iec_host` task, 8 KB (peak 3,920 B measured), priority 18, above the never-blocking bus task's 17),
  not in the console task on core 0 with Wi-Fi: the same JiffyDOS write had 345 late bytes on core 0, 1 on core 1.
- **`noInterrupts()` does not stop every stall**: a 244 us one ended a 1571 write. Late bytes are detected on the
  host's own clock (`jiffyStats().txLate/rxLate/stdTxLate`), the block or command is sent again, and a `U2` that
  failed or was late gets every block a truncated copy could have hit written again (`iecU2StrayTargets()`:
  sector/10, and sector/100 on a DNP; queued in the mover, drained after each block). A 256-byte read must end in
  EOI or it is read again. A Meatloaf virtual device at the same ID is refused.
- **An unaddressed stock 1571 pulls DATA ~59 us at ~495 us after every ATN release**: the first standard byte after
  a turn-around waits until 700 us. Without it a 1581's `73` read as `53`.
- **A 1571 knows its sides from the disk, not the BAM flag** (`U1` 36/0 answers 66 on a single-sided disk). A D64
  onto a double-sided disk warns that the back side is lost; a failed check warns too, with the reason.
- **lolin-d32-pro IRAM is at 129,615 of 131,072 bytes (1,457 free)** after inlining the pin accessors and moving libc's time functions to flash (2026-12-16); fujiloaf-rev0 1,301 free, iec-nugget 1,425.
- Open: one `no device pulled DATA low after ATN` failure (1571 write, block 29/12) was never captured.

## Recent Changes (December 2026)

### `cast://`: list and control Roku and Chromecast players from a C64

Branch `feature/cast-fs` (spec `docs/superpowers/specs/2026-12-01-cast-filesystem-design.md`, plan `docs/superpowers/plans/2026-12-01-cast-filesystem.md`; file map and driver interface in `lib/meatloaf/AGENTS.md`). Durable rules are in Important Notes above. **Partly hardware-verified (2026-12-04, fujiloaf-rev0, console only - no C64 has driven it yet):**
- **Discovery:** `ls cast://` lists the Google Home, an LG webOS TV and two Rokus in ~3.3-3.7 s, with a second listing served from the cache.
- **Chromecast (Google Home):** TLS connect; `play` of a remote mp3 and of a flash file served by Meatloaf's own web server; `pause`, `resume`, `seek 60`, `seek -10`, `ff 30`, `rew 20` and `stop`, each confirmed in the following status; `next` on a single item answers OK and does nothing; a 404 URL answers `error,,,"load failed"` in ~1.5 s.
- **Memory:** internal heap with a session up is 37 KB free, largest block 24 KB.
- **Keep-alive (2026-12-05):** a Chromecast channel held open for 4.5 minutes with a status read each minute kept its one TLS session - no reconnect, no `TCPMSession created` after the first, no errors - while the 60 s discovery session was disposed as designed. Internal heap low 35.7 KB.
- **Roku:** not verified. Both Rokus answered ECP with 403, which means Settings > System > Advanced system settings > Control by mobile apps is not "Permissive"; it now reports that.

**Three defects found on hardware and fixed:**
- **A Chromecast LOAD reply is `playerState:"IDLE"` with `extendedStatus.playerState:"LOADING"`.** It was read as a dead session, so every successful `play` answered `load failed`. A failed fetch only shows after that reply, so `play()` now waits for the load to start or fail (`ccLoadProgress()`). **A file the receiver cannot decode is reported AFTER a LOAD reply that says PLAYING** - an `ERROR` frame (`requestId` 0, `detailedErrorCode` 102 = MEDIA_DECODE) and then `IDLE`/`ERROR`, ~50 ms later (onn. 4k streaming box, 2026-12-08). The receiver then drops the media session, so every later status reads plain `idle` and the failure was invisible. `play()` therefore listens `CC_LOAD_SETTLE_MS` (1.5 s) past a start, and `ccLoadProgress()` maps the `ERROR` frame to `cannot decode this media` / `media network error` (103) / `media format not supported` (104) / `media error <n>`.
- **Each Roku was listed twice**, once from AirPlay mDNS and once from ECP SSDP. The list now keeps one entry per IP (`castDedupeByIp()`).
- **The Fire TVs were skipped**, since their PTR answer carries a hostname (`192-168-1-151.local`) but no A record. Discovery now asks `mdns_query_a()` for it (300 ms each, only inside the 3 s window), and names a Fire TV from TXT `n` - its instance name is `amzn.dmgr:<id>:...`. Verified 2026-12-05: both Fire TVs list as `firetv (livingroom)` and `james's fire tv (kitchen)`, and discovery takes 3.8 s instead of 3.3 s. They were still stubs then; see the Fire TV ADB entry below.

- **What it does.** `LOAD"$"` of `cast://` (or `ls cast://`) lists the discovered players (header `cast devices`; type column `roku`, `ccast`, `atv`, `ftv`, `tizen`, `sonos`). Opening `cast://<device name>` gives a command channel: write a line, read one status line back (`<state>,<position>,<duration>,"<source>"`). Commands: `play <url|absolute local path|youtube link>` (`play` alone resumes, 2026-12-07), `pause`, `resume`, `stop`, `seek <n>` / `seek +<n>` / `seek -<n>`, `ff [n]`, `rew [n]`, `next`, `prev`, `vol <0-100>` / `vol +<n>` / `vol -<n>` (`volume` too), `mute`, `unmute`.
- **Act on open (`#` fragment)**: `cast://<name>#<link>` opens the player and plays `<link>`; `cast://<name>#c=<command>` sends one command; `cast://<name>#u=<link>&c=<command>` plays then sends the command (skipped if the play fails); with no `<name>` (`cast://#...`) the LAST player opened by name is used, kept in `config.json` as `cast.last_device` and written only when it changes. Parsed by `castParseOpenTarget()` (`cast_command.cpp`, in `test_cast`): a link is kept as typed (it may hold `&` and `=`, so `u=` ends at the LAST `&c=`), a command is percent-decoded (`c=vol%2050`). A failure is the first status line, as for a written command. **`MFSOwner::File()` keeps a fragment that contains `/` out of the path split** (it is put back on the last component after the filesystem is chosen), so a link's `.mp4`/`.zip`/`.net` components are never sniffed as containers; a fragment with no `/` (`#cache=sd`) splits as before. Hardware-verified 2026-12-07 from a C64 against the kitchen Fire TV: `cast://#<youtube link>` (last device), `cast://<name>#<mp4>`, `cast://#u=<mp4>&c=pause`, `cast://#c=stop`, `cast://#c=bogus` answering `error,,,"unknown command"`.
- **Supported devices.** Roku (ECP), Chromecast (CastV2 over TLS) and Sonos (UPnP AVTransport, port 1400; audio URLs only, YouTube refused; `seek`, `ff`/`rew`, `next`/`prev` all supported; a non-coordinator group member refuses commands) are implemented. **Volume**: Chromecast sets the receiver (device) volume with `SET_VOLUME` on the receiver namespace, so it needs no media session, and a step reads the level from receiver status first; Sonos uses RenderingControl (`SetVolume`, `SetRelativeVolume`, `SetMute`), which acts on that one speaker even in a group; Roku ECP has only keys, so `vol +n`/`-n` presses VolumeUp/Down up to 25 times in one 5 s budget, an absolute level answers `roku can only step volume`, and `mute`/`unmute` both press the VolumeMute TOGGLE - and only a Roku TV (or a TV obeying HDMI-CEC) acts on them. The status line does not carry the volume: Roku cannot report it. **Sonos: a link with no audio extension is sent in the radio form `x-rincon-mp3radio://<host/path>`** (`sonosPlayUri()`, the rule SoCo uses): a Sonos picks the format from the extension and answers UPnP **714** (`unsupported media type`) to a plain radio stream such as `http://relay3.slayradio.org:8000/`; the speaker reports such a track as `x-rincon-mp3radio://http://...`, which the status turns back into the link. **Hardware-verified 2026-12-20** on a Play:1 (S2 27.5, `main bedroom`): play of a .mp3 station, an https .mp3 stream, an archive.org .mp3 file and slayradio; stop. Not verified: pause/seek/next/volume/mute/`clip`, groups. A Sonos is looked for both ways - SSDP and mDNS `_sonos._tcp` (instance `<uuid>@<room>`, port 1443 is the WebSocket API, so the entry gets 1400) - because a lost SSDP reply left it out of one listing in ~8; the two entries are merged by IP. **Fire TV is driven over ADB** (TCP 5555; the user turns on Developer options > ADB debugging and presses Allow once): `play` opens a YouTube watch URL in the YouTube app, or a URL with `-t <type>` in whatever player app takes it, falling back to the Silk browser; pause/resume/stop/`ff`/`rew`/`next`/`prev`/volume steps/mute are `input keyevent`; status is `dumpsys media_session` (state, position), or `playing` with source `browser` when Silk has the focus; `seek` and an absolute `vol` are refused. **Apple TV is driven over AirPlay 1** (Apple TV 2nd/3rd gen with device verification off; tvOS Apple TVs (HD, 4K) take the AirPlay 2 path in the entry below; HomePods need pairing and answer `airplay pairing not supported yet`): `play` POSTs the link to `/play` and the receiver fetches and decodes it; pause/resume are `/rate`, seek/`ff`/`rew` `/scrub`, status `/playback-info` (a plist; only top-level keys count, since `loadedTimeRanges` carries its own `duration`, and `readyToPlay` - not `playbackBufferEmpty`, which stays true while playing or paused - tells paused from buffering); YouTube page links, volume and `next`/`prev` are refused. A receiver that answers 404/501 to `/play` (Roku, LG) reports `this airplay receiver cannot play links`. **A live stream cannot be seeked**: `/scrub` reports duration 0 and seeking it stops the stream, so `seek`/`ff`/`rew` answer `cannot seek this stream` (its `/playback-info` duration is a meaningless 67112 s on an Apple TV 3, passed through as reported). **Hardware-verified 2026-12-07 from a C64** on an Apple TV 3rd gen (`AppleTV3,1`, build 12H1006): the 1080p Big Buck Bunny mp4 plays; pause, a 60 s idle, resume, `seek 60`, `ff 30`, `rew 20`, `stop`; the YouTube refusal; `CLOSE` of the channel leaves it playing (the session's own keep-alive holds the connection); Radio Paradise mp3 plays and refuses `seek +30`. Not verified: unplugging the receiver mid-play, a 2nd gen. Console `ls cast://` shows each AirPlay receiver's model (TXT `model`) after its name. **Samsung Tizen is listed but is a stub** answering `not supported`. **YouTube on a Chromecast launches its own YouTube app** (`233637DE`) and drives it through the YouTube lounge API, the protocol casttube/pychromecast use (`cast_youtube_lounge.h/.cpp`, natively tested): ask the app for its `screenId` on `urn:x-cast:com.google.youtube.mdx`, then three HTTPS POSTs to www.youtube.com (lounge token, bind, `setPlaylist`) on one keep-alive connection, outside the session lock. A plain media `LOAD` of the video id to that app is IGNORED (measured 2026-12-07), and the form keys are `req0` + casttube's name (`req0_videoId`, `req0__sc`) - `req0__videoId` is accepted with a 200 and silently does nothing. Once playing, the app reports on the ordinary media namespace, so status and every control are the default path. Budget 20 s (`CC_YOUTUBE_MS`); the app launch alone gets 12 s (`CC_YT_LAUNCH_MS`) because **a cold YouTube app took 7.4 s to get a transport** (measured 2026-12-07) - with the default 3 s the first play after the app was closed answered `launch failed` and the second worked. Each step logs a `youtube:` line. **Hardware-verified 2026-12-07** (fujiloaf-rev0 console, Chromecast with Google TV): `cast://#<youtube link>` plays from a cold app on the first open. On a Roku it launches channel 837. `next`/`prev` are Chromecast-only (queue jump); Roku answers `not supported`, as it does for `seek`.
- **tvOS Apple TVs (HD, every 4K) are driven over AirPlay 2** (`cast_airplay2*.cpp`, `cast_hap*.cpp`; spec `docs/superpowers/specs/2026-12-10-cast-airplay2-pairing-design.md`, user help `docs/cast-appletv.md`). **Not `/play`**: on tvOS 27.3 `POST /play` answers 200, shows a spinner and `/playback-info` answers 403 (pyatv fails the same way). The working route is node-appletv-remote's: HAP pair-verify, encrypted RTSP `SETUP`, the event connection, `RECORD`, a type-130 remote-control stream, then binary-plist `/command`s (`insertPlayQueueItem`, `setProperty actionAtItemEnd`, `setRate`), `POST /feedback` every 2 s. Model `AppleTV5,*` or later takes this path; `AppleTV2,*`/`3,*` keep the AirPlay 1 driver. **Pairing** is `play` on an unpaired TV (`POST /pair-pin-start`, the TV shows a PIN, answer `pair with the pin shown on the tv`), then `pair <pin>` (SRP-6a 3072-bit/SHA-512, pair-setup M1-M6; answers `paired`); the session holds the PIN connection 60 s so the PIN survives a closed channel. Keys live in **`/.sys/secrets/airplay.json` on internal flash** (never SD): one controller identity for every TV plus per TV `{id, pk}` keyed by `deviceid`. Only an authentication refusal at pair-verify (`tv no longer paired`: HAP error 2, or HTTP 401/403/470 - the user removed the pairing on the TV) drops that TV's entry and starts a new PIN; `unknown tv` and `bad signature from the tv` also start a PIN but keep the entry until a new pairing replaces it. The controller identity and other TVs are always kept. **Only ENOENT means "no store"** (`airplay2StoreOpenFailed()`): any other failed open or a short read is Retry, which caches and saves nothing, because an empty store cached under memory pressure would be written over every TV's pairing. A store that cannot be parsed or is over 8 KB (`Airplay2Load::Damaged`) is renamed to `airplay.json.bak` beside it by the next save before it is replaced (`airplay2StoreWriteFile()`), replacing an older backup; when that rename fails, or the old file cannot be read, the save fails and leaves it in place. **Pair-setup M5 sends the controller name** (TLV 0x11 = OPACK `{"name":"Meatloaf"}`); without it the TV listed the pairing as "Unknown" (user confirmed on 2026-12-19 that it now shows "Meatloaf", under "Remote App and Devices"). **Allow Access must be "Anyone on the Same Network"**: with "Everyone" `pair-pin-start` answers 200 and no PIN appears. **Progressive MP4 plays** on the 4K 2nd gen (tvOS 27.3): 1080p 634 s over http in 3.4 s, an https 1080p clip in 1.9 s, end of item reported as `idle`; the spec's "MP4 does not start" is wrong (one of the links used in the original tests, `commondatastorage.googleapis.com/gtv-videos-bucket/.../BigBuckBunny.mp4`, answers 403 to everyone now; whether that explains the original result is not known). node-appletv-remote reports the HD and 4K 1st gen (tvOS 26.6) refusing MP4, untested here, so a start that does not happen within 12 s answers `apple tv did not start this link` plus `(mp4 links may need hls on this apple tv)` for a non-`.m3u8` link; a dead link gives the same text. Seek works since 2026-12-20 (see the YouTube entry below); `/photo` answers 501 so images answer `not supported on this apple tv`. **A video that replaces a running one is paused by the TV a moment later**, as it finishes shutting the old session down (also right after `stop`), and would stay at 0. `Airplay2StartGate` (natively tested) answers that pause with `setRate 1` (at most 3 times, then a lasting pause is accepted) and confirms the start once `playing` has held for 1 s; a video that started but never settled within the 12 s window is left running and answers OK; a first play is unchanged. **Bounds**: `pair` 15 s (two 3072-bit modexps), verify+setup+queue 8 s, startup confirmation 12 s (plus at most one reply still awaited, 3 s), controls 5 s. Pair-verify and SRP never run on the broker task; the heartbeat and event draining run from `keep_alive()` there, and the session holds itself from a confirmed start so closing the channel leaves the video playing (measured past 75 s). Crypto: Monocypher (X25519, Ed25519, ChaCha20-Poly1305, SHA-512, HMAC, HKDF); mbedTLS supplies only the bignum for SRP; `test_cast_hap` checks RFC 8439/7748/8032/5869 vectors and an SRP transcript from the host tool `test/native/test_cast_hap/host/make_srp_vector.py`, which **needs `srptools==1.0.1`** (2.0 changes behaviour and breaks pyatv). `DISABLE_AIRPLAY2` drops all of it (whole-file gates; `.flash.text` fujiloaf-rev0 2,996,145 with, 2,917,609 without, 2,916,705 before the feature; no IRAM cost). **Hardware-verified 2026-12-19** (lolin-d32-pro, console on device 30, Living Room Apple TV 4K 2nd gen `AppleTV11,1`, tvOS 27.3): PIN shown, pair-setup 0.65 s, HLS bip-bop playing ~1.5 s after the command, pause/resume (user saw both), seek refused, playback continuing over a minute after `close`, `stop`, play after a reboot with no PIN, removed pairing detected, dropped and re-paired (667 ms), MP4 as above, `/photo` 501. Apple TV 3 (`AppleTV3,1`) regression passed on the same firmware (mp4, pause, resume, seek, ff, rew, stop). Stacks: pairing used ~3.6 KB of `console_exec`, play ~4.8 KB; `session_broker` had 4,040 of 8,192 bytes free; internal heap 32-33 KB free with a session up. **Not verified**: driving it from a C64 (console only); the Apple TV HD and 4K 1st gen; the esp32-s3 boards at runtime; why AirPlay was found switched off in the TV's settings once during testing (a photo send, retried, did not reproduce it). Console testing: `write <ch> play <url>` needs a trailing `0x0D`, since the cast channel acts on a CR.
- **YouTube and seek on tvOS Apple TVs (2026-12-20; spec `docs/superpowers/specs/2026-12-19-cast-appletv-youtube-design.md`, findings `docs/superpowers/findings/2026-12-19-youtube-on-apple-tv-findings.md`, user help `docs/cast-appletv.md`).** A YouTube link takes a SECOND route besides AirPlay 2: the **Companion** link (OPACK over a framed ChaCha20 connection, `cast_opack`, `cast_companion_proto`; same HAP pairing as AirPlay, accepted 4/4 from sleep, first connect ~2.0 s) wakes the box and `_launchApp youtube://www.youtube.com/watch?v=<id>`; the **MRP** remote-control stream (`cast_mrp_proto`, hand-written protobuf, tunnelled in the AirPlay 2 type-130 stream; `cast_airplay2_remote` holds both) gives status and seek. Durable facts: (1) **an asleep box refuses the launch** (`Open URL failed`), so wake first and retry each second up to 6 s; both `_sessionStart` and `TVRCSessionStart` are sent (separately) and are needed before the app list is answered on tvOS 27.4. (2) **MRP `Idle` with no title means "waiting", not "nothing"**: the profile picker, the "Open in YouTube?" prompt and a loading app all read that way; the driver says what it waits for and gives up after 300 s, but never reads an unknown status (MRP down) as idle. `Paused` with no title before the video was first seen counts as still loading. (3) **MRP now-playing arrives only with `artworkUpdates` ON** (6/6 silent without, 3/3 with; the spec said off), the 64 KB frame cap applies (measured max 2201 B); `HapCipher` takes a max frame size (default 1024) because this channel uses bigger frames. (4) **The TV's clock**: positions are as of a timestamp on the TV's clock, so `MrpModel` estimates the TV's present time from `lastPlayingTimestamp`; a position right after a pause freezes the extrapolated value. (5) **YouTube refuses MRP Stop (404)**: `stop` falls back to Pause (video stays frozen on screen, user confirmed) and status reads `idle`; stop with no MRP: never-seen watch answers OK, seen answers an error, the watch ends either way. (6) YouTube reports `Paused` for a few seconds while a seek loads; the seek is held 3 s against stale reports (`ffa8b1e8`) and reports arrive ~2 s late (first seek 479 ms, later ~50 ms). A status read right after `resume` can still show `paused` (TV reports ~0.7 s later). (7) **Ordinary link over YouTube, and YouTube over an ordinary link, switch by themselves** with no sound from the old one; the ordinary-link video is stopped only after Companion/MRP are open (a failed YouTube play must not cost the running video; the spec's step order was changed). (8) **Waking the box did not turn the TV set on** (3 tries): that needs HDMI-CEC (Apple TV Settings > Remotes and Devices > Control TVs and Receivers, and the TV's CEC); not Meatloaf's to fix, documented. (9) The profile picker is NOT reliable for a closed app: seen after the box had slept, not after the app was swiped closed with the box awake, nor from a C64 with the app open. Meatloaf never answers the picker or the first-time "Open in YouTube?" prompt. (10) While YouTube buffers MRP reports Playing with rate 0; since 2026-12-29 `YouTubeWatch::status()` reports that as `buffering`, only when a rate of 0 was actually sent (`MrpPlaying::rate_zero`), and `MrpPlaying::state` stays Playing for seek and stop (native tests only, not hardware-checked). Known and deferred: an image shown from another channel answers `nothing playing`; the TV-clock estimate only rises; `playYouTube` ignores a failed `app()` snapshot. **Hardware-verified 2026-12-20** (lolin-d32-pro, Apple TV 4K `AppleTV11,1`, tvOS 27.4, user at the TV): nobody picks (buffering text, idle after 300 s), asleep box woken and playing after the pick, pause/resume, channel closed and reopened per command, other video while playing, stop, ordinary link over YouTube and back, app closed; seek 300 / ff 30 x2 / rew 60 gave 300, 333, 363, 305 and the user saw the jumps; **from a C64** (castcmd.bas on device 8): listing of 9 players, open "living room", play YouTube with shifted-PETSCII capitals, seek 120, ff 30, pause, rew 20 while paused, resume, stop, status with title/time. Minimum internal RAM since boot 21-23 KB. **Builds 2026-12-20 (HEAD efa1868f + docs)**: fujiloaf-rev0 `.flash.text` 3,041,181 (2,996,145 with AirPlay 2 before this feature: +45,036; window 3,342,304), `.iram0.text` 127,871 + vectors 1,028 (IRAM window 131,072: ~2,170 free); lolin-d32-pro (cast on) `.flash.text` 3,031,693, `.iram0.text` 127,715, app Flash 38.8% RAM 29.3%, and 2,910,157 with `-D DISABLE_AIRPLAY2` (-121,536, builds clean); esp32-s3-devkitc-1 links, Flash 87.0% (4,563,613 of 5,242,880), RAM 31.0%. **Memory (lolin-d32-pro, silent HLS clip, MRP open after a seek)**: internal free 42 KB idle -> 33 KB with the session up (min since boot 28 KB, largest internal block 22,516), `console_exec` HWM 11,316 B of its stack, `session_broker` 3,836 B free of 8,192; after `stop` + `close` and 75 s the session was disposed and internal free was back to 38 KB (largest block stays 22,516 - fragmentation, not a leak); 10 rounds of open/play/seek/stop/close ran with no error; rounds 1-8 were measured at 36-37 KB, 9-10 were not. Native: every suite except `test_hdd_read` run with `-f`; only `test_strings`, `test_arc_read`, `test_EdUrlParser` fail (as before); `test_cast` 151/151, `test_cast_appletv` 41/41, `test_cast_hap` 67/67. **Not verified**: reopening after a TV-side drop; "youtube app not installed"; Apple TV HD and 4K 1st gen; castmas on the Apple TV; the S3 boards at runtime; TV unplugged / AirPlay switched off mid-command (cannot be done without touching the user's TV).
- **`clip <link> [volume]` (Sonos only) plays an alert OVER the current audio without stopping it** (`SonosDriver::clip`, `cast_sonos_ws.h/.cpp`): a private `wss://<ip>:1443/websocket/api` connection (subprotocol `v1.api.smartspeaker.audio`, header `X-Sonos-Api-Key`), `[{},{}]` for the household id, `groups:1 getGroups` for the player whose `websocketUrl` is that URL (it must list `AUDIO_CLIP`), then `audioClip:1 loadAudioClip` with the link as `streamUrl`; whole command bounded by `SONOS_CLIP_MS` (6 s), connection closed on every path; household and player ids cached for the driver's life. A trailing number 0-100 is the volume (over 100 answers `bad volume`, so a link that really ends in ` <digits>` needs `%20`). Every other driver answers `not supported` (the `CastDriver::clip` default), and so does Sonos on a `DISABLE_WS` build. **Not verified on a speaker** - there is none on the network; the reply shapes come from Sonos's documentation, not a capture. Hardware 2026-12-09 (fujiloaf-rev0 console): the Roku Ultra, the onn. box and the Apple TV answer `error,,,"not supported"` and the Roku's playback carried on. Builds 2026-12-09: fujiloaf-rev0 `.flash.text` 2,913,181, lolin-d32-pro (cast on) 2,903,641, esp32-s3-devkitc-1 links; no board needs `DISABLE_WS`.
- **Supporting changes outside `service/cast/`**: `MeatSocket` TLS mode and `TCPSMSession` (`network/tcp.h`), `setTLSWriteTimeout()`, the `MSession` hold count, the `SessionBroker::service()` in-use test and the public `SessionBroker::disposeIfUnused()` (disposes one session only if nobody holds, uses or replaced it; used for the Apple TV remote sessions).
- **Measured (2026-12-04, HEAD `2e683cdc`)**:

| board | cast | Flash / RAM | `.flash.text` (window 3,342,304) | IRAM text+vectors (window 131,072) |
|---|---|---|---|---|
| fujiloaf-rev0 | enabled, `DISABLE_LOCATEDB` + `DISABLE_TAPE` | 36.7% / 29.1% | 2,831,861 (510,443 free) | 128,743 (2,329 free) |
| esp32-s3-devkitc-1 | enabled | 82.6% / 30.8% | not measured (S3 window larger) | not measured |
| lolin-d32-pro | `DISABLE_CAST` | 42.3% / 32.3% | 3,340,445 (1,859 free), re-measured 2026-12-04 at the final-fix commit | 128,915 (2,157 free) |

  Cast cost on `fujiloaf-rev0`: ~19.7 KB flash text with the Task 5 stubs, ~21 KB with both drivers, no IRAM (per-task measurements, not re-diffed at the end). With cast and without `DISABLE_LOCATEDB`/`DISABLE_TAPE`, `fujiloaf-rev0` overflowed `iram0_2_seg` by 2,113 bytes; `lolin-d32-pro` with cast overflowed it by 17,625 (Task 5) and links without.
- **Native**: `test_cast` 55/55. Full suite (`pio test -e native -i native/test_hdd_read`; that suite hangs on macOS): 688 cases, 594 succeeded, 91 skipped; the only errored suites are the pre-existing `test_strings`, `test_arc_read` and `test_EdUrlParser`.
- **Hardware checks pending** (`fujiloaf-rev0` or an S3 board, with a real Roku, Chromecast and C64): discovery listing and timing (mDNS + SSDP inside ~3 s, the 60 s cache, a Roku's friendly name); every command and the status line on both players; repeated `INPUT#` with no command between, and a read before any command; `play` of a local file with spaces, one in the web root (must be refused) and one inside an image; **unplug the player mid-session - the error must return within the command budget (Roku ~3 s per reply; a Chromecast connect is bounded by the command budget, ~5 s, hardware-unverified) and never hang the bus**; a long URL split across IEC chunks; plain `tcp://`/modem and IRC regression on a TLS-enabled build; Chromecast TLS handshake time and the broker-task stack on first connect, LAUNCH latency and whether the 9 s `play` bound is enough, the 5 s keep-alive and 15 s silence rule over several minutes, the held session surviving idle, internal heap with a session up, `QUEUE_UPDATE` on a single-item queue (may get no reply), the `CONNECT` after a `keep_alive()` reconnect; Roku `Fwd`/`Rev` semantics for `ff`/`rew` on channels other than Meatloaf Player, and `stop` possibly reporting an error after `Back` was delivered.
- **Known, deferred minors**: `CASTMStream::open()` does not reset the line buffer or a pending error; `buildLine()` has no guard for an empty formatted line (would latch EOS); `test_cast`'s `engine_sources.cpp` includes `../test_disk_write/native_stubs.cpp`; no `updateActivity()` on the cast session; `airplay`/`googlecast` mDNS matching also finds speakers and Macs (design choice); no tests for a >127-byte varint payload or malformed CastV2 inputs beyond oversize; an IPv6 SSDP `LOCATION` yields ip `[`; a Roku `ms` value overflowing int32 or `12abc ms` is accepted; XML/JSON entities in status are not decoded; `ccParseMediaStatus` leaves `media_session_id` unchanged on idle (the driver clears it); a dispose racing a command can orphan a session or stall 500 ms; `seekTo` is not clamped to the duration; the Chromecast write timeout has a 100 ms floor.

### Roku links through Meatloaf Player; images on every player

Spec `docs/superpowers/specs/2026-12-09-cast-roku-player-design.md`, plan `docs/superpowers/plans/2026-12-09-cast-roku-player.md`, user help `docs/cast-roku.md`.
- **Roku OS 16 no longer plays links through `/input/15985`** ("Play on Roku"), so every non-YouTube `play` on a Roku did nothing. Links now play in **Meatloaf Player**, a SceneGraph channel (`tools/roku-player/`, Video/Audio/Poster nodes) compiled into the firmware as `cast_roku_player_zip.h` (2.8 KB of read-only data - DROM, not the full `iram0_2_seg`) and installed by the driver as the Roku's developer (`dev`) channel. Launch and ECP input events carry `u`, `t` (`v`/`a`/`i`; none = the channel asks the server's Content-Type), `seek`, `cmd`, which also gives Roku `seek`/`ff`/`rew`.
- **Developer Mode cannot be turned on over ECP** (the Home×3, Up×2, R, L, R, L, R sequence sent over ECP does nothing; tried twice): a Roku with it off answers `roku: turn on developer mode, password meatloaf`; the user does it with the remote. Never send that sequence - on a Roku in Developer Mode the same screen offers "Disable installer".
- **The Roku's developer installer closes the connection after its 401 digest challenge**, and `esp_http_client_perform()` turns digest auth on by itself on ANY 401 challenge and resends on that closed connection (`ESP_ERR_HTTP_FETCH_HEADER` after 32 ms - even for a request configured without auth). So `RokuDriver::install()` does digest by hand: an empty POST for the challenge, then the upload with its `Authorization` on a new connection, with `esp_http_client_open/write/fetch_headers/read`, never `perform()`. Install measured 4.2 s (Roku Ultra), bound 12 s.
- Developer mode and the installed version are checked on the first non-YouTube `play` of a driver (one open channel); a version that differs from `ROKU_PLAYER_VERSION` is reinstalled. A non-default password, set with `install <password>`, is saved in `/.sys/secrets/roku.json` by serial number only after the Roku accepts it.
- **Images**: `castContentType()` knows jpg/jpeg/png/gif/bmp/webp (`CastKind::Image`; `CastMedia::media`). Roku shows them in Meatloaf Player (media-player says `close`; `/query/active-app` says it is ours), Chromecast through the default media receiver (it reports a shown picture as `PAUSED,0,0`), Fire TV in whatever takes `image/*` (Silk on the kitchen TV), AirPlay by streaming the image from an `MStream` into `PUT /photo` in 4 KB chunks (JPEG only, needs a Content-Length; never saved or held whole), Sonos refuses. While a picture shows the status is `playing` with no time and pause/seek answer `not supported for images`.
- **Hardware-verified 2026-12-09** (fujiloaf-rev0 console): Roku Ultra - self-install over an older channel, mp4 play, `seek 600`, `ff 30`, `rew 30`, pause/resume, a radio stream with no extension, a jpg, no reinstall on later plays, controls after close/reopen, `install wrongpass` rejected and not saved, `install meatloaf`; Bedroom Roku (Developer Mode off) - the message; Chromecast (onn. box) and Fire TV (kitchen) jpg. Later the same day: **AirPlay photo** on the Apple TV 3 (125 KB jpg over HTTPS, 0.9 s, 200; status `playing`, pause refused) and **castmas from a C64** on the Roku Ultra (8 players listed, TRON plays, F/P/R, "keep what is playing" shows the title, changing to another movie). **Not verified**: a Roku whose password is not `meatloaf` end to end; whether each picture was seen on screen (status only).
- **An image sent by `PUT /photo` must be read with `setSequentialAccess(true)`** (`AirPlayDriver::showPhoto()`). Without it an HTTP stream fetches every 4 KB `read()` as its own bounded range request; over HTTPS a 125 KB photo took 11.5 s and ran out the 15 s budget, reported as `no response` while the Apple TV accepted the same file from a Mac in 0.46 s. The setting is put back on return because the HTTP client is shared per host. A send that fails or times out now says `image send failed` / `image send timed out`.
- `cast_roku_player_zip.h` carries the channel's source as comments (written by `tools/roku-player/build.py`); the zip bytes are unchanged by that.

### Fire TV over ADB

Spec `docs/superpowers/specs/2026-12-05-cast-firetv-adb-design.md`, plan `docs/superpowers/plans/2026-12-05-cast-firetv-adb.md`. Files: `cast_adb.h/.cpp` (pure: message codec, Android public-key blob, shell commands, `dumpsys` parsing; in `test_cast`), `cast_adb_key.h/.cpp` (the RSA key), `cast_firetv.h/.cpp` (`FireTvMSession` scheme `adb`, `FireTvDriver`).
- **One RSA-2048 key for every TV, as PEM on INTERNAL flash at `/.sys/secrets/adbkey`**, never the SD card (`mlConfig` follows the card; a new key means a new prompt on every TV). Made once on a background task (`adb_keygen`, core 0, 6 KB stack; measured 1.2 s and 4076 bytes of stack left on fujiloaf-rev0); the command that triggers it answers `generating adb key, try again`. The key is written to `adbkey.tmp` and renamed over `adbkey` (`adbKeyWriteFile()`), as `airplay.json` is, so a power cut or a full flash leaves the old file intact.
- **The Allow prompt keeps its connection.** A TV that does not know the key gets `AUTH RSAPUBLICKEY`, shows "Allow debugging?", and answers `CNXN` only when Allow is pressed. The session keeps that connection (closing it may dismiss the prompt), answers `allow debugging on the tv` until the `CNXN` arrives, and gives it up after 60 s; `keep_alive()` does not read while it is pending or it would swallow that `CNXN`.
- **A Fire TV takes only ONE unauthorised ADB connection at a time and RESETS every other one** (measured 2026-12-05 on the living room TV: with the Mac's `adb` server holding an unauthorised connection, Meatloaf's `CNXN` and a Python probe were both reset; after `adb kill-server` the TV answered `AUTH` at once). So a Mac or phone left trying to connect blocks Meatloaf - `adb kill-server` there - and Meatloaf's own pending connection blocks them.
- **While an Allow prompt is on screen the TV resets every new unauthorised connection, even after the connection that raised it is gone** (measured 2026-12-05: after a reboot of the board, Meatloaf and a Mac probe were both reset with no adb client running). Answering the prompt clears it; since it was raised for Meatloaf's key, Allow there authorises Meatloaf. Not yet confirmed by pressing it.
- `MeatSocket::read()` reports every `recv()` failure as "no data", so `FireTvMSession::receive()` reads `errno` itself (ECONNRESET/ENOTCONN/ETIMEDOUT/EPIPE/ECONNABORTED = dead), and a shell that gets no OKAY at all counts as a lost connection: either way the same command reconnects once. A key file that cannot be read for want of memory or flash is retried, never replaced.
- `status` pipes `dumpsys` through `grep` so the 8 KB output cap cannot cut off the active session.
- Measured: fujiloaf-rev0 `.flash.text` 2,860,837 (+15,464), IRAM unchanged at 127,715. `test_cast` 81/81.
- **Hardware (fujiloaf-rev0, from a C64 running `examples/cast/castvideo.bas`):** living room TV (.151): key generated, offered, `allow debugging on the tv`; not yet allowed. **Kitchen TV (.125), 2026-12-07, after Allow:** YouTube link opens in the YouTube app (`com.amazon.firetv.youtube`, a Cobalt app) and pause, resume and stop work; with no player app installed an mp4 link opened in Silk (status `playing`, `browser`); with VLC installed the same link opens in VLC (`org.videolan.vlc`) and pause, resume and stop work. Not verified: seek-like keys (`ff`/`rew`), volume, mute.
- **YouTube ignores the stop key (86)** while honouring 126/127/85 (measured from a Mac over adb). So `stop` sends 86, reads the status, and if a media session is still playing/paused/buffering runs `am force-stop <package>` (`adbStopCommand()`; the browser is `com.amazon.cloud9`; the package name is checked to be `[A-Za-z0-9._]`).
- **A media session's `position` is as of its `updated` field** (elapsed-realtime ms), so while playing it stays frozen in `dumpsys`. `status` appends `cat /proc/uptime` and `adbParseMediaSession()` adds `(uptime - updated) * speed` when the state is playing. A YouTube session right after a cold start reports `state=3, position=-1, speed=0.0` until playback really starts.
- **An AUTHORISED Mac `adb` connection also blocks Meatloaf** (2026-12-07, kitchen TV): with the Mac connected, Meatloaf's connections opened and got nothing back (`no response`, a new session every ~100 ms from the C64's status loop); `adb disconnect` on the Mac and Meatloaf worked at once.

## Recent Changes (November 30, 2026, late)

### IDE64 CFS: REL files, links, partition admin

Findings `docs/superpowers/findings/2026-11-30-cfs-rel-links-partitions-findings.md`. Native
`test_hdd_write` 30/30; hardware: BASIC REL on a `.hdd`, `LOAD`/`CD` through links, `MD:new.hdd` +
create (CFS and GEOS) + delete + pack with byte-exact sizes. Also fixed: `@End` is exclusive. Not
verified against a real IDE64 or IDEDOS.

## Recent Changes (November 30, 2026, evening)

### C64 OS 1.08 on CMD/DNP/IDE64 media; IDE64 CFS write support

Branch `feature/c64os-hdd-boot` (spec `docs/superpowers/specs/2026-11-30-c64os-108-media-and-cfs-write-design.md`,
findings `docs/superpowers/findings/2026-11-30-c64os-108-media-findings.md`). Durable rules are in
Important Notes. **Hardware-verified:** `c64os108.hdd` (written entirely by the new CFS writer),
`c64os108.dnp`, `c64os108.dhd` and `c64os108.d4m` in `/sd/c64os/` each boot C64 OS 1.08 to the desktop twice on
device 12; BASIC `SAVE`/`LOAD`/`S:`/`MD:`/`RD:` on a `.hdd`; `$=P` and `G-P` on `.hdd` and DHD.
**Not verified:** C64 OS saving a setting into a `.hdd` (its UI cannot be driven over the U64 API),
partition switching on a multi-partition `.hdd` (none on the card), CFS REL/links/partition creation.

## Recent Changes (November 30, 2026)

### C64 OS 1.08 boots from an IDE64 .hdd on device 12

Branch `feature/c64os-hdd-boot` (spec `docs/superpowers/specs/2026-11-30-c64os-hdd-boot-design.md`,
findings and screenshot `docs/superpowers/findings/2026-11-30-c64os-hdd-boot-findings.md`).
Fixed: a file beats a same-named partition (CFS and CMD); `UI` answers 73 only and DOS resets keep
the cwd; `M-R` identifies a CFS image as IDE64; container files in image subfolders; header-less
P00/`.c64`. **Hardware-verified:** two consecutive boots to the File Manager desktop (fujiloaf-rev0,
C64 Ultimate, REU session cleared, device 30 asleep). `test_hdd_read`'s new resolver test is written
but not run (the suite hangs on macOS). Not verified: device 30 awake, CMD/.dnp under 1.08, writes.

## Recent Changes (November 29, 2026)

### C64 OS installs and boots from a plain .dnp and from a DHD partition

Branch `feature/c64os-boot` (spec `docs/superpowers/specs/2026-11-29-c64os-dnp-boot-design.md`,
plan `docs/superpowers/plans/2026-11-29-c64os-boot.md`, findings and screenshots in
`docs/superpowers/findings/2026-11-29-c64os-boot-findings.md`). Durable rules are in Important
Notes above. Board fujiloaf-rev0, C64 Ultimate fw 1.2.1, JiffyDOS, device 30 asleep.

- **Hardware-verified:** `C64OS SETUP` Fresh installation on a copy of `c64os.dnp` (725 files, 52
  directories, about 16 minutes, no DOS errors beyond setup's own expected 63), two boots to the App
  Launcher desktop from the `.dnp`, the configured partition copied into a new `.dhd` (`N0:` +
  `partition:create`) booting to the desktop twice, then the `.dnp` once more. Subdirectory listing
  headers match VICE's vdrive byte for byte on both.
- **Fixed, in the order the boot hit them:** subdirectory header (own header block); `CD/DIR/`
  inside an image; DNP partition byte 0; `X?`; reset left the drive in a subdirectory; `G-P` and
  `C<shift-P>` with no partition table (and `$D0` never recognised); `$:NAME` unfiltered with NFO
  lines; NFO lines in every in-image listing; `MD`/`RD`/`R:` of a DIR in native partitions.
- **Tests:** `test_disk_write` 149 cases (144 pass, the 5 existing skips; 12 new for the subdirectory
  header, MD (incl. a failed write at every point), RD and renaming a DIR, each mutation-checked); `test_dos_parse` 35/35 (5 new). The
  `lib/device` changes (X?, CP/G-P wiring, `$:` filter, NFO suppression, reset, `dosSetCwd`) are
  hardware-verified only.
- **Not verified:** a C64 OS boot with device 30 awake; real CMD HD or sd2iec hardware side by side;
  C64 OS updates 1.01-1.09; network-mounted images; cross-partition `R`/`L`/`MD` paths in a DHD.
- **Follow-up the same day:** the NFO lines are governed by `settings.directory.nfo_header` (turn it off for C64 OS) instead of being suppressed inside images; `$*` listed one entry (`compareFilename()` mutated the shared pattern) - fixed; the review's deferred items fixed: `$path:pattern=type`, x00 names in filtered listings, reset persists and yields to a console `cd`, `CD/`/`CD:/OS/`/host fallback, no root-header re-read per lookup, `R:` renames a DIR's header, DIR block counts, `G-P` with `$0D`; and a native partition is formatted `1H`, not `2A`.
- **fujiloaf-rev0 builds with `DISABLE_AFP`** (its section of `platformio.ini.sample`, decided 2026-11-30): merging `main` (WebDAV, CMD HD GEOS) with this work overflowed its `iram0_2_seg` by 6,841 bytes - `main` alone had left ~159 bytes. AFP (~48.8 KB) was chosen over `.7z` (~15.8 KB) or trimming debug text. **`afp://` is not available on fujiloaf-rev0**; lolin-d32-pro and the S3 boards still have it.
- **Pitfall when testing (fixed 2026-11-30):** naming the DHD partition `C64OS` made `LOAD"C64OS"` load the PARTITION;
  a same-named file now wins.

## Recent Changes (November 28, 2026)

### WebDAV: fast, reliable Finder and Explorer transfers

Branch `fix/webdav-transfers` (spec `docs/superpowers/specs/2026-11-28-webdav-transfers-design.md`, plan
`docs/superpowers/plans/2026-11-28-webdav-transfers.md`). Durable rules are in Important Notes above.
Reported as: transfers to and from `/sd` hang until they time out, and even a successful one stalls at
the end. Board fujiloaf-rev0, Mac on the same mesh SSID.

| 1 MB to/from /sd | start | end |
|---|---|---|
| PUT, Content-Length | 60 s timeout, file truncated | 300 KB/s |
| PUT, chunked (Finder) | no response | 324 KB/s, no start wait |
| GET | 14-49 KB/s | ~200 KB/s, Content-Length + Range |
| PROPFIND Depth 1 /sd (35 entries) | 1.6 s | 0.8-0.9 s |
| listing during a 20 MB GET | waits 106 s | < 3 s |
| Finder (webdavfs) 200 small files in / out | 397 s / 90 s | 197 s / 56 s |

- **The biggest causes were not in the WebDAV code**: the board was on a distant mesh node, and the TCP
  window was larger than the WiFi RX path could absorb. Then: unbuffered SD writes from a PSRAM buffer,
  `Expect: 100-continue` never answered before the body, and fragmented httpd responses.
- **Functionality completed**: real LOCK/UNLOCK (exclusive and shared, 423, refresh, lockdiscovery, If
  header evaluation per RFC 4918 10.4 with exact token match and etag), PROPFIND finite depth, collection
  hrefs with `/`, displayname/supportedlock/quota props, ISO 8601 creationdate, XML-escaped values, 400 on
  a malformed body; MOVE across filesystems (copy then delete) and instant rename within one; COPY
  Overwrite of a folder; 409 for a missing parent on PUT/COPY/MOVE; PROPPATCH echoes the properties it was
  sent; DELETE 204; HEAD with length; a partial upload is removed; full status-code mapping.
- **Verified**: `test/hardware/webdav_check.sh` 32 checks; litmus 0.18 basic 15/16, copymove 13/13,
  locks 40/40, http 4/4, props 25/33 (the failures are `#` names and dead properties, both deliberate);
  Finder's client via `mount_webdav` (20 MB both ways byte-identical, 200 files both ways, rename,
  overwrite, tree delete, xattr files); `.config` redirect through WebDAV; native `test_webdav_util`
  14/14 (ranges, dates, client detection, If headers, lock table, XML check); internal heap identical
  before and after a 20 MB round trip. See `test/hardware/README-webdav.md`.
- **Not verified**: Windows Explorer (to be run by the user), Finder's GUI drag-and-drop (webdavfs from
  the shell only), `.config` network mounts beyond one GET/PROPFIND, and the five non-PSRAM boards' TCP
  window.
- **ESP32 (non-S3) flash text is full**: fujiloaf-rev0 `.flash.text` 3,342,145 of 3,342,304 (159 bytes
  free) after this work, with per-request debug lines removed to fit. **lolin-d32-pro does not link** (as of that
  work; measured 2026-12-04 on `feature/cast-fs`, it links again without cast, `.flash.text` 3,340,401 -
  the 2,089 B overflow was not present there): it
  already overflowed `iram0_2_seg` by 2,089 bytes on `main` (`b55808ef`) and this branch adds ~16.4 KB
  (18,449 bytes over). esp32-s3-devkitc-1 builds (`.flash.text` 3,231,958).
- **Pre-existing, fixed 2026-12-29**: a browser GET of `/index.html` when only `index.html.gz` exists answered
  200 with the body `Error 404` (`send_file_parsed()`).

## Recent Changes (November 25, 2026)

### DOS split and REL: hardware session and the bugs it found

Board `freenove-esp32-s3-wroom-1`, console over native USB, no SD card (all on flash), no C64. Scratch images were made on the board with `exec vd+` + `exec n:<name>.d64,<id>`, because the board could not reach the host over WiFi.

**Hardware-verified:** native REL in a D64 (`,L` create, binary `P`, write, reopen, read back the record; an empty record reads `FF`; `P` on an unopened channel answers 70); `.r00` REL in a flash folder and at the flash root (`P` past the end answers 50 and the write then grows, as VICE); a new `.r00` is 46 bytes (one record); header-name listing on and off; the no-argument `close` sweep flushes a REL; VDrive REL writes advance records; `N:` image creation; a 40-track `n0:` lists 749 blocks free.

**Fixed:**
- **40-track D64 BAM** (`D64MStream::setTrackCount()`, `d64.h`): one BAM record covered tracks 1-40 at 18/0 offset 4, so tracks 36-40 read the disk name at $90 as free counts (1388 free on a fresh image, 1291 for another name). Tracks 36+ now live in a second record at $AC, the DolphinDOS layout VICE uses (`BAM_EXT_BIT_MAP_1541`). Used by both the reader's size switch and `formatImage()`. Native test `test_extended_d64_bam_lives_at_dolphin_offset` (40 and 42 tracks; after format and after reopen).
- **VDrive REL record advance** (`VDrive::endOfWrite()`, `drive.cpp` write path): see Important Notes.
- **Every `n0:` on flash answered 25 WRITE ERROR although the format succeeded** (`FlashMStream::write`): `_size` is taken at open and `read()` caps at it, so on a file opened `w+` every BAM read-back during the format returned 0 bytes and `initializeDirectory()` failed. `write()` now grows `_size`. `formatImage()` logs which step failed.
- **An open's error was overwritten with 00** (`iecDrive::open()`): the error branch calls `set_cwd()`, which answers 00, so 50 on a REL length mismatch (and any other open error inside a container) read back as OK. The code is saved and restored around the move.
- **50, 51, 52 printed `UNKNOWN ERROR`** - messages added (`RECORD NOT PRESENT`, `OVERFLOW IN RECORD`, `FILE TOO LARGE`).
- **A `.r00` at the root could not be created** (`openMissingRel()`): `f->base()` there is `//` and one slash was stripped; and for a root file `MFSOwner::File()` makes `/` the source, so `MFile::exists()` fell back to "does `/` exist" (true, then 64) and `P00MFile` wrote through the directory (72). A local host `.r00` is now checked and reached through `MFSOwner::File(url, true)`.
- **VDrive `N:` answered 31 after 00** - the branch fell out of the switch into the final `ST_SYNTAX_INVALID` (also on `main`). Returns now.
- **P00 `_size` underflow** on a container shorter than 26 bytes (logged as `size[-26]`) - clamped to 0.

**Measured:** `lolin-d32-pro` `.flash.text` 3275653 (+1796 since `3f7a94ff`; window 3342304), `.iram0.text` 126931. Native (pio, macOS): `test_rel_stream`, `test_rel_p00`, `test_rel_d64`, `test_dos_parse` 66/66; `test_disk_write` 106 run, 0 failures, 5 ignored.

**Later the same day, with an SD card in:** D71 and D81 REL on `/sd`. A D71 REL reads its record back, and one needing more than six side sectors answers `52,FILE TOO LARGE` (no super side sector on a D71). On a D81, `P` to record 800 at length 254 grows the file to 808 blocks (800 data + 7 side sectors + 1 super side sector) and record 800 reads back. **Phase 1 baseline:** the D64 part of `test/hardware/dos_commands.sh` run on a fresh image under `main` (built in a worktree) and under this branch gives identical results for every command except VDrive `N:`, which answers 31 on `main` and 00 here - the fall-through fixed above. Note the script's `exec cd_` leaves the drive at the image's parent once `md:x`/`cd:x` fail on a D64, so everything after it (including `n0:` and `"#"`) runs against `/sd`; the 25 and 74 there are the script, not a regression.

**Later still, with CMD HD, IDE64, D80, D82, DNP and D9060/D9090 images on the card and an SMB share:**
- **`CP` on hardware**, CMD HD (`meatloaf.40.dhd`, partitions 1/5/10/20/30) and IDE64 (`ide320101231.hdd`, one partition): `CP1` 02, `CP0` 77, `CP256` 30, `CP255`/`CP2` 77 on the CMD HD, `CP17`/`CP2` 77 on the IDE64, `I0` 73; `CP1` on a D64 31. Every code matches the rules in Important Notes. Not compared against `main`.
- **REL on hardware**: D80 (small REL reads back; record 800 at 254 answers 52 - no super side sector on an 8050; free 2052 -> 2047), D82 (808 blocks, record 800 and an `FF` record 1 read back, free 4133 - 4 - 808 = 3321), DNP (808 blocks), and the 1541, 1571 and 1581 partitions inside a DHD.
- **A REL in a DHD native partition corrupted it** - the BAM bit-order defect in Important Notes. Fixed (`efe4dd76`) and pinned by `test_dnp_bam_is_msb_first`. **Hardware-verified on a clean copy**: the CMD-written BAM byte for track 1 sectors 32-39 is `$1F` (32-34 allocated MSB-first; LSB-first it reads as 32-36 free, exactly the damage). A REL `,L,254` with `P` to record 800 then leaves 1/32 and 1/33 byte-identical, adds a REL entry (type `$84`, start 1/35, side 1/55, 808 blocks) beside `apps` and `games` in 1/34, changes the BAM only from `$1F` to `$00` in that byte, reads record 800 back, and `games` still lists. Note `cp` refuses a `.dhd` (as it does a `.d64`), so a clean image has to arrive by WebDAV or card swap.
- **`.r00` REL over SMB** (`smb://.../meatloaf/reltest`) failed three ways and works after `d1b6f4df`: create, reopen, `P` past the end grows (record 5), records 1/5/3 read `FIRST`/`FIFTH`/`FF`, the file is 126 bytes = 26 + 5 x 20.
- **REL and SAVE inside a D64 on SMB** (network files writable, decided by the user): a `c1541`-formatted `relnet.d64` on the share took a REL `,L,30` (record 10 reads back) and a PRG (`HELLO` reads back); `c1541` from the Mac (share mounted) lists `small` REL 3 / `prg` 1 / 660 free, `-validate` leaves the image byte-identical, and `-read prg` gives `HELLO`. FTP/FSP/NFS/AFP/SFTP/TNFS writability is build-verified only - no server for them here.
- **A DNP made by CMD hardware or VICE** (`wheels128en.dnp`, 62030 free): a REL with `P` to record 800 allocates exactly 808 blocks, every one free in the CMD BAM beforehand, frees none, leaves the header and BAM header bytes unchanged, and its start (13/178) and side sector (13/198) are among them; record 800 reads back. The entry reused a scratched slot (`DetailShop 128`, type `$00`), as a CBM drive does.
- **FIXED: every SMB delete killed the connection - the server crashed, and the drive had nothing to do with it.** First recorded as "only while a drive's cwd is in that folder"; that was wrong, it happened with the drive on flash too. Samba 4.19.5's `smbd` panicked processing the CLOSE of libsmb2's delete (`assert failed: (fh->fd == -1) || (fh->fd == AT_FDCWD)`, `fd_handle.c:39`, in `file_free()` from `smbd_smb2_request_process_close`), AFTER deleting the file; the board sees the TCP connection end (`smb2_service failed` with an empty error, ~6 s later). Trigger: libsmb2's unlink/rmdir/mkdir CLOSE carried `SMB2_CLOSE_FLAG_POSTQUERY_ATTRIB`, which nothing reads; `create_cb_1()` in `components/libsmb2/lib/libsmb2.c` now sends flags 0 (marked `MEATLOAF:`). Verified 2026-11-25: repeated `cp`+`rm` on one connection, with and without drive 8 in the folder, `rm -r` of a folder, `mkdir`, and no panic in the server log. **Only the server's log could settle this** - from the board it is indistinguishable from a network drop. Also removed: `SMBMStream`'s constructor obtained a session by host alone, i.e. a second credential-less session (whose connect timed out) for every stream; `open()` obtains the right one. `rmDir()` was missing on every network filesystem, so the console `rmdir` always failed there (`rm -r` worked); it now exists on SMB, AFP, NFS, FSP, SFTP and TNFS - the ones with a real `mkDir()` - each the same call its `remove()` already made for a directory. FTP got both `mkDir()` and `rmDir()` (it had neither) through `FileSystemFTP::mkdir()`/`rmdir()` -> `MKD`/`RMD`. Only SMB is hardware-verified; FTP is build-verified only (no writable FTP server reachable from the board). `FTPMFile::remove()` sends `RMD` for a directory and `DELE` otherwise (it was `DELE` only, so `rm -r` could empty an FTP directory but not remove it).
- **FIXED: VDrive `N:` could not create an image anywhere a URL carries a dot before the file name** - i.e. every network URL with an IP or dotted host. `VDrive::createDiskImage()` took the image type from `strchr(filename, '.')`, the FIRST dot, so `smb://.../192.168.1.220/.../x.d64` gave type `168.1.220/...`, matched nothing and answered `25,WRITE ERROR` before any I/O. It now takes the extension of the last path component. Verified on SMB 2026-11-25: a 174848-byte D64 that `c1541` lists as empty with 664 blocks free. **With VDrive on (`VD+`), the console cannot `cd` into any disk image** - `findParentFS()` skips `vdrive_compatible` filesystems so VDrive gets the image as a plain file (by design since `d1214d27`); `VD-` restores it.
- D9060/D9090 were only listed, never written, at this point - **since fixed: see "Parked items cleared" below.**

**From a real C64, later that day** (fujiloaf-rev0, C64 Ultimate with the JiffyDOS ROM, short IEC cable):
- **REL in a D64**: the Task 9 program (`,L,20` create, binary `P`, write 10 records, reopen without `,L`, read records 7/3/10, `50,RECORD NOT PRESENT` past the end) 3/3, and a 100-record write/read-back 2/2 with no ST errors. `c1541` lists both RELs with the right block counts (1+1 and 8+1), `-validate` leaves the image byte-identical, and walking the chains gives every record exactly as written, unused records `$FF` + zeros. (`c1541 -read` refuses a REL, so read it by walking the chain.)
- **`.r00` in a plain SD folder**: the same program creates a 226-byte `.r00` (26 + 10 x 20) with `C64File`, header name `RECS` (PETSCII) and record length `$14`. A `P` past the end of a `.r00` answers 50 and the write then grows it, as VICE.
- **`x00_header_names`**: off, the listing shows host names; on, it shows `recs`/`scores` REL and `game` PRG. `LOAD"GAME"`, `LOAD"GA*"` and opening `scores` as REL all work - after a fix: `x00FindByHeader()` returned the bare directory-listing entry, so a `.p00` loaded with its 26-byte header and a `.r00` answered 62; the match is now re-resolved by URL. **Cost, measured**: a 200-entry folder of nothing but `.p00` lists in 8.97 s off and 17.6 s on (3 runs each) - about **43 ms per x00 entry** on SD, the header read going through a full `MFSOwner::File()` + decoded stream. Non-x00 entries cost nothing.
- **Bus**: with the short cable, 500 `M-R` commands x 3 with 0 timeouts on the branch with the tcpip task pinned. An apparent drive-side hang in long `LOAD"$"`s turned out to be the test harness polling the U64 (see the debug skill: a REST memory read stalls the 6510 past the bus's 1 ms handshakes).

- **REL in a CMD-made `.dnp`, after the bit-order fix**: on a copy of `wheels128en.dnp` (made with `VD+` then `cp`, since `cp` refuses images otherwise), the 10- and 100-record programs both pass from the C64. Against the original's BAM: the 13 new blocks (`RECS` 1 data + super side + side, `STRESS` 8 + 2, both with a super side sector, byte 2 = `$FE`) were all free MSB-first beforehand and all allocated after, the free count drops by exactly 13, and the only other sectors changed are the BAM sector covering those tracks (1/4) and the directory sector taking the entries (10/162). Every existing entry still lists. **The SD card's `wheels128en.dnp` itself already carries an `RBIG` REL (808 blocks) from the November 25 session above** - that test ran on the image, not a copy.

- **DHD/HDD against `main`**: a read-only script (`partition`, `ls`, `CP1`/`CP0`/`CP256`/`CP255`/`CP2`/`CP5`/`CP10`/`CP17`, `I0`, on `meatloaf.40.dhd` and `ide320101231.hdd`) plus the C64's own `LOAD"$=P"` and `LOAD"$"` of both images give identical results on `main` (`94b145b7`) and the branch, apart from the starting drive cwd and two `main`-only log lines. The C64 listings are byte-identical. **`meatloaf.40.dhd`'s main partition also carries an `rnat` REL (808 blocks) from an earlier test.** A 26-byte (record-less) `.r00` was seen once, created with VDrive on under an earlier build in this session, and did not reproduce afterwards.

**Parked items cleared, the same evening:**
- **D9060/D9090 are writable** (`media/hd/d90.h`). The BAM is a chain of blocks ending at track 255, each covering a track range (byte 4 = lowest, byte 5 = highest + 1) with one **5-byte entry per 32-sector group** (count + 32 bits, LSB-first) from offset `$10`: 6 groups per track on a D9090, 4 on a D9060, so 8 and 12 tracks per BAM block. `D90MStream::readBAMChain()` turns the chain into one `block_allocation_map` record per block, and the new `D64MStream::bamGroupSectors()` virtual (0 everywhere else, 32 here) makes the BAM helpers address groups through one `bamIndex()`. The directory track is open to file data (`dedicated_directory_track = false`; VICE: "reserved DIR space is skipped on all drives except D9090/60"), and **"blocks free" leaves out track 0**, exactly as `vdrive_bam_free_block_count` does - track 0 is still allocatable. **Formatting has its own `D90MStream::formatImage()`** (the floppy one still refuses `dos_version == 0xFF`): config sector 0/0, bad-block list 0/1, header 76/20 linking to directory 76/10, BAM block k at sector 0 of track `1 + k*n` CLIPPED to 152 (n = 8 on a D9090, 12 on a D9060; unclipped, the 20th D9090 block lands on track 153), whole image zero-filled first (a FAT seek past EOF leaves the card's old bytes). Its output is **byte-identical to c1541's format**. Head count: the image's old size, else the extension (`.d60` D9060, `.d90`/`.d96` D9090). **`D64MFile::format()` opens the image `trunc`, so the size is gone before `formatImage()` runs** - it reads the size through the raw resolver first and passes it as `D64MStream::prior_size`; without that, `N0:` on a D9060 named `.d90` silently became a D9090 (found on hardware; calling `formatImage()` directly in a test cannot see it). VDrive `N:` maps `d96` to `DISK_IMAGE_TYPE_D90` and `d60` to a create-only `DISK_IMAGE_TYPE_D60` (D9060 size, probed back as D90). Native tests (`test_d90_*`, both head counts) check our free count against c1541's, a 300-block save that c1541 lists, reads back byte-identical and validates without changing, a remove that returns every block, a new-image format of each extension byte-identical to c1541's, and a reformat that keeps the geometry; turning the groups off fails three of them. **c1541 prints `Error - Import GCR: Unknown GCR image version 1.` on every D90 attach**; `c1541_run()` drops that line, or every oracle check fails on a D90. A D9060 is made with c1541 by attaching a file pre-sized to 5013504 bytes; `-format ... d90` alone always makes a D9090. **Hardware-verified 2026-11-26** (fujiloaf-rev0, SD): `MD:` of `.d60`/`.d90`/`.d96` byte-identical to c1541's format, `N0:` reformat of a D9060 byte-identical and still a D9060, VDrive `N:v60.d60` a D9060 (19441 free, validate unchanged); a 7.5 MB format takes ~40 s on SD.
- **REL**: a grow allocates its write buffer before claiming any block (an out-of-memory after claiming leaked them). A create whose first record cannot be grown, or whose storage cannot be allocated, takes its directory entry back instead of leaving a 0-block REL - **a deliberate divergence from VICE**, which leaves it. New tests pin the D80 and D82 `relBlocksMax` limits (52, image unchanged) and side-sector / super-side-sector-group allocation failures (72, image unchanged); the D82 limit and the grow rollback were mutation-checked (the D80 limit has a second guard - no super side sector - so its mutation survives by design).
- **x00 listing size** leaves out the 26-byte PC64 header when the entry is listed under its header name. **Raw `P`** is taken as `PWD` only when the command is exactly those three bytes (plus BASIC's CR). **`relHostFilename()`** decodes strictly: a lone continuation byte, a truncated or overlong sequence, a surrogate or a byte that can never lead becomes `_`.
- **`unzipx` and libarchive names**: a zip whose names carry the UTF-8 flag and any non-ASCII character extracted **nothing** - libarchive answers `ARCHIVE_WARN` ("Pathname cannot be converted from UTF-8 to current locale"; there is no iconv here) and the walk treated the warning as the end. `headerRead()` accepts `ARCHIVE_WARN`, and `entryPathname()` prefers `archive_entry_pathname_utf8()` - but neither recovers the name: on a failed conversion libarchive keeps NO pathname, so the entry was then skipped as unnamed. **The fix is in the vendored `default_iconv_charset()` (`components/libarchive/lib/archive_string.c`, marked `MEATLOAF:`): on `ESP_PLATFORM` it answers `UTF-8`**, which is what every name inside Meatloaf is; newlib's C locale reports ASCII. Verified on hardware: a UTF-8-flagged `a┴b.prg` extracts under its own name. Separately, a name holding raw non-UTF-8 bytes (a C64 archiver's PETSCII) was written verbatim; `unzip_storable_component()` turns malformed bytes and FAT-illegal characters into `_`. PETSCII graphics already in UTF-8 (U+E0xx) are kept: FAT stores and `rm` removes them, verified on hardware.
- **`rm` with a wildcard after a path** (`rm /sd/x/pl*`) matched the whole argument against the CURRENT directory, so it never matched; it now filters the named directory, as `ls` does.
- **`cp` of a disk image or archive** copies the file. It refused with "is a directory", because an image resolves as one; when the raw resolver (`MFSOwner::File(path, true)`) says the source is a regular file it is copied as bytes, and the destination is resolved raw too, so only a real directory counts as "copy into".
- Already done earlier, nothing to change: the dead `iecChannelHandlerRel::m_written` field and the plan-state comments.

## Recent Changes (November 24, 2026)

### DOS split and native REL files

Branch `feature/dos-split-rel` (commits `72ef286a..3f7a94ff`, plan `docs/superpowers/plans/2026-11-23-dos-split-and-rel.md`, spec `docs/superpowers/specs/2026-11-23-dos-split-and-rel-design.md`). Durable rules are in Important Notes above.

- **Phase 1:** the command channel moved out of `iecDrive` into `CbmDos` + `CmdHdDos`/`Ide64Dos` behind `DosHost`, with pure OPEN-spec and `P` parsers. **Phase 2:** native REL (`RELMStream`/side sectors in all six image formats, P00 `.r00`), `NAME,L,<len>` OPEN, record channel, binary `P<ch><rec lo><rec hi><pos>` with one trailing CR always dropped first, as VICE does (the old text `P` is gone). **Phase 3:** `settings.directory.x00_header_names`, plus `.u00` through the P00 decoder.
- **Measured (host, direct compile, 2026-11-24):** `test_dos_parse` 22/22, `test_rel_stream` 16/16, `test_rel_d64` 12/12 (c1541 read-back and validate on D64/D71/D81/DNP), `test_rel_p00` 13/13, `test_disk_write` 105 cases 0 failures 5 ignored (identical to the pre-work baseline). None skipped in the new suites.
- **Measured (firmware):** `lolin-d32-pro` `.flash.text` 3258665 before this work, 3273793 at `3f7a94ff` (+15128; capacity 3342304). Task builds: lolin Flash 41.8% / RAM 32.5%, `esp32-s3-devkitc-1` Flash 80.5% / RAM 30.9%. IRAM not re-measured at the end (126931 text + 1028 vectors at Task 9).
- **NOT hardware-verified, and not driven from a real C64 - nothing in this branch has run on a board:** the whole DOS move, `CmdHdDos`/`Ide64Dos` selection, the REL channel, binary `P`, `,L` OPEN, the read-only fallback, the `.r00` host lookup, header-name listing and lookup (including the network header read and its per-entry cost), and the ImageBroker dispose after a grow. `lib/device` has no native coverage. The hardware baseline script is `test/hardware/dos_commands.sh`; the deferred command sequences are in the Task 9 and Task 10 reports under `.superpowers/sdd/2026-11-23-dos-split-and-rel/`, and the Phase 1 baseline rerun (expected unchanged except `P`) is still to do in a session with the user.
- **Pre-existing bug found, fixed 2026-11-25:** a 40-track D64 created by the engine reported 1388 blocks free - see the 2026-11-25 entry.
- **Minor items parked** (see the SDD ledger): `grow()` OOM after claiming leaks blocks; a failed REL write returns 0 so a flush retries the failing grow; the listing block count of an x00 file includes its 26-byte header; `relHostFilename` does not validate UTF-8 continuation bytes; a raw `P` with channel `$57` and record-lo `$44` is taken as PWD.

## Recent Changes (September 18, 2026)

### Console and modem mode share one serial baud rate, changeable at runtime

There was no way to change the console UART's rate without a reflash. Two
callers needed it: a terminal or real Commodore driving **modem mode** at
300-19200 baud, which cannot talk to a port fixed at `DEBUG_SPEED` (2000000),
and a debug console on a board whose USB-serial bridge cannot reach 2 Mbps
(AGENTS.md already notes CP2102 maxes near 1 Mbps). Design in
`docs/superpowers/specs/2026-09-18-console-modem-baud-rate-design.md`.

- **One rate, shared by both modes.** There is one physical UART0, so a
  separate "console rate" and "modem rate" would be a fiction. `baud <n>` at
  the shell and `AT+IPR=<n>` in modem mode both end at the same
  `consoleBaudSet()`.
- **Five boards have no UART console and must refuse, not silently
  succeed.** Surveyed across the **26 per-board sdkconfigs** (`ls
  sdkconfig.*` lists 28; `sdkconfig.defaults` and
  `sdkconfig.defaults.esp32s3` are shared base templates, not boards, and
  are excluded — both carry `CONFIG_ESP_CONSOLE_UART_CUSTOM=y`, which is
  exactly what inflates a naive count of all 28 files by two; watch for
  this on any future re-count): **21** use
  `CONFIG_ESP_CONSOLE_UART_CUSTOM`, four (`esp32-s3-devkitc-1`,
  `esp32-s3-makemagazin`, `freenove-esp32-s3-wroom-1`, `pocket-dongle-s3`) use
  `CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG`, and one (`esp32-s3-super-mini`) uses
  `CONFIG_ESP_CONSOLE_USB_CDC`. On those five `CONFIG_ESP_CONSOLE_UART_NUM` is
  -1 and a rate set there is simply discarded by the USB stack — exactly why a
  pyserial session can open `freenove-esp32-s3-wroom-1` at 2000000 and work
  regardless of what `baud`/`AT+IPR` are told. `consoleBaudSupported()` gates
  both entry points and both refuse with `this console is <transport>, it has
  no baud rate` / `ERROR` rather than accepting a value and reporting success
  for a rate that was never applied — the same "a register that accepts a
  value and does nothing is worse than a refusal" rule the S7 finding
  established.
- **Apply before persist, never the reverse.** `consoleBaudSet()` calls
  `uart_set_baudrate()` and only on `ESP_OK` writes `preferences.baud` and
  calls `mlConfig.save()`; on failure it restores the previous rate and
  persists nothing. Persisting first would make a rate the driver rejects the
  rate the next boot reads — unrecoverable without a reflash or an SD/flash
  edit, which is the one failure this design exists to rule out.
- **Two apply paths exist because one call site genuinely cannot serve
  both modes, not from a lack of refactoring.** Shell mode has no pump —
  `console_exec` is blocked inside the command for the command's whole
  duration, so `baud <n>` calls `consoleBaudSet()` inline, at the end of the
  command, after its own notice has been printed. Modem mode does have a
  pump (`modem_shell_pump()`, `Console.cpp:125`): `AT+IPR=<n>` runs on the
  modem task, whose `OK` reply is still sitting in the `ModemPort` `tx_`
  StreamBuffer when the handler returns — switching the UART there would
  clock that very reply out at the new rate as garbage. So `AT+IPR=<n>` only
  calls `consoleBaudSetPending()`, and the shell-task pump applies it with
  `consoleBaudApplyPending()` **after** it has drained `tx_` to the fd, the
  first point the reply is known to be on the wire. (The modem task cannot
  write the fd itself either way — `lib/modem/modem_port.h` documents that
  two tasks touching one console fd is the condition behind the NFS `0x6400`
  heap corruption.) Both paths converge on the same validate/drain/switch/
  persist sequence inside `consoleBaudSet()`, so there is still exactly one
  piece of code that reconfigures the UART.
- **`read_number()` was clamped at 1,000,000**, a limit every existing
  S-register caller was happy with because no register needs a seven-digit
  value. `AT+IPR=2000000` — this project's own console rate — would have
  silently become 1000000 and answered `OK` for a rate the user never asked
  for. Fixed with a defaulted third parameter (`limit = 1000000`); the
  `AT+IPR` call site passes `10000000`, comfortably clearing the 4,000,000
  ceiling `BAUD_MAX` enforces, so the range check happens in exactly one
  place instead of being half-done by a silent clamp. Every existing caller
  is unchanged.
- **Widening the parser to accept `+NAME=<n>` and `+NAME?` for `AT+IPR` also
  made `AT+SHELL?` and `AT+SHELL=1` parse**, where before they failed the
  whole line. The unchanged `SHELL` handler would then have exited modem mode
  while reporting `OK` for what is really a typo. Guarded: `cmd.query ||
  cmd.assign` on the `SHELL` branch now returns false (`ERROR`) before doing
  anything, so a stray `?` or `=1` is reported rather than silently accepted
  — the same rule the accepted-verb list in the September 17 Hayes-compat
  entry above already establishes for this codebase.
- **The pending-rate handoff was a plain `volatile int` read-then-clear in
  two separate steps**, which let a rate set by one `AT+IPR=<n>` land in the
  gap between the pump's read and its clear and be silently dropped. Replaced
  with `std::atomic<int>::exchange(0)`, making the read-and-clear one
  indivisible step: a rate set while the pump is mid-apply is either taken by
  this pass or left intact for the next one, never lost.
- **A batched `AT+IPR=<n>+SHELL` on one line could strand the pending rate
  past its own session and apply it to whichever session's pump ran next** —
  possibly the OTHER console entirely, since `s_pending` is process-global.
  `SHELL` detaches the ports and returns from the pump loop before the
  pump's own per-pass `consoleBaudApplyPending()` (called after each write)
  gets another chance to run against that iteration's reply. Closed by a
  second, unconditional `consoleBaudApplyPending()` after the pump's
  post-loop bounded drain (`for (i<64 && drainTx()>0...)`) and before
  `modem.detach()` — by the time that runs, the reply is provably on the wire
  and there is no more modem-side work left that a rate switch could corrupt.
- **The `DEBUG_SPEED` boot window is the documented no-network recovery
  path, by design, not by accident.** The persisted rate is restored only
  after `mlConfig.load()` (config lives on flash/SD, not mounted until line
  267 of `main_setup()`), never at `console.begin()`. Every line before that
  point — shutdown-sequence messages on a reboot, then the fresh ROM
  bootloader and early `app_main()` startup — is always emitted at
  `DEBUG_SPEED` (2000000) regardless of what is persisted, so a wrong or
  forgotten persisted rate can never hide the one log a user with no network
  and no working terminal still has.
- **`lolin-d32-pro` did not define `ENABLE_MODEM`** before this task, so
  `AT+IPR` and all of `modem_shell_pump()` were not compiled on the only
  connected board with a UART console — the shell half (`baud`) worked, the
  modem half was unreachable. Added `-D ENABLE_MODEM` beside
  `-D ENABLE_CONSOLE_TCP` in `[env:lolin-d32-pro]`. (`platformio.ini` is
  gitignored, so at the time this entry was written it was the only record
  of the change; the 2026-09-19 review fixed that — the flag is now in
  `platformio.ini.sample` for that env, so a fresh checkout gets it.) This is an
  ESP32-WROVER with the small ~3.3 MB `iram0_2_seg` flash-text window and
  `EXTRA_FASTLOADERS` already consuming most of its margin (see the August
  25 entry — 87,271 bytes free at the time, in that SAME `.flash.text`
  budget); enabling the whole modem subsystem there for the first time was
  the real risk in this task, not a formality. **Two different budgets, do
  not conflate them** (the August 25 entry itself warns of exactly this):
  the app-partition figures below are `Flash:`/`RAM:` from the build
  summary, a different denominator from `iram0_2_seg`. It fit both: app
  partition RAM 32.4% (106,020/327,680, Task 5's figure, same HEAD, not
  re-measured here) → 32.5% (106,500/327,680), Flash 41.7%
  (4,374,568/10,485,760) → 42.0% (4,409,192/10,485,760) — **+480 bytes RAM,
  +34,624 bytes flash on the app partition**. Separately, and this is the
  figure that actually answers the brief's overflow question,
  `xtensa-esp32-elf-size -A` on the flashed `firmware.elf` gives
  `.flash.text` = 3,297,793 bytes against the 3,342,304-byte `iram0_2_seg`
  window — **44,511 bytes free**, not re-measured without `ENABLE_MODEM` so
  no delta is claimed, only that it fits now. No
  `iram0_2_seg` overflow message from either a full
  clean build or the final `-t upload` build — both would abort the link,
  and both produced a working `firmware.elf` that flashed and ran the
  entire rest of this task's verification. A separate, earlier build of
  this same board+flags (found already in the scratchpad, of uncertain
  provenance, not reproduced or trusted as evidence) reported Flash
  4,373,444 — 35,748 bytes BELOW this task's own measured figure. Not
  investigated further since it is not this task's build; the numbers
  reported above are from a build this task performed, flashed, and then
  drove through the rest of the verification below. `freenove-esp32-s3-
  wroom-1` and `esp32-s3-devkitc-1` already carried `ENABLE_MODEM` from the
  original 2026-09-08 modem-mode work and needed no change.
- **`iram0_0_seg` (real IRAM, 131,072 bytes) is now tighter on
  `lolin-d32-pro` than the August 25 entry's warning about this segment
  class suggests, and this is worth its own line because it will bite the
  next person to touch this board, not just this feature.** With
  `ENABLE_MODEM` on, `.iram0.vectors + .iram0.text` = 128,279 bytes —
  **2,793 bytes free**. The August 25 entry measured ~4.8 KB free for this
  segment on `fujiloaf-rev0` (a different WROVER board, without
  `ENABLE_MODEM`) after spending its one documented lever
  (`CONFIG_SPI_MASTER_ISR_IN_IRAM=n`); that entry states plainly there is
  no further lever available for this segment. `lolin-d32-pro` was not
  separately measured on August 25, so this is not a same-board delta —
  but both are WROVER boards with the same 131,072-byte budget, and
  `lolin-d32-pro` specifically has now spent roughly 2 KB of whatever
  margin it had by linking in the modem subsystem's `RAMFUNC` code. The
  next fastloader carrying a `RAMFUNC` codec, or an IDF bump that grows an
  IRAM ISR, is the failure this is warning about — on THIS board, headroom
  is measured in low thousands of bytes, not the ~4.8 KB a reader might
  extrapolate from the August 25 entry.

**Hardware-verified on both connected boards, 2026-09-18, each proving the
half the other cannot:**

- **`lolin-d32-pro` (COM13, CH340 bridge) — the rate genuinely changes and
  both apply paths work.** `baud` reports 2000000; `baud 50` and
  `baud 9600x` are refused with the range/not-a-number messages; `baud 9600`
  prints its notice **readable at 2000000** (captured before switching the
  listener), and reopening at 9600 reads a live prompt and `baud` reporting
  9600 — proving the shell path's inline apply. `AT` then `AT+IPR?` (9600),
  `AT+IPR=2400` (`OK`, captured readable at 9600 — the check the whole
  pending/apply design exists for), then reopening at 2400 still gets `OK`
  from `AT` and `NO CARRIER`/`OK` from a real dial-connect-hangup cycle
  against the board's own web server (`ATD"127.0.0.1:80"` → `CONNECT`, a
  real HTTP response read back, `+++`, `ATH`) — proving the modem path
  survives the switch and the pump's apply-on-write is correct. A full
  reboot cycle was captured with two continuous timed passes rather than
  short fixed-length drains (the first attempt's ~3.5s windows missed the
  actual reset entirely): listening at 2400 across a reboot shows the
  shutdown sequence readable, then ~2.1s of silence (the persisted-rate
  listener cannot decode the DEBUG_SPEED window at all — UART framing
  errors at a ~833:1 rate mismatch, not garbage bytes), then readable text
  resumes once restore switches the line back; listening at 2000000 across
  a second, independent reboot shows the mirror image — garbled/NUL bytes
  during the shutdown phase (transmitted at 2400, misread at 2000000), then
  a clean, fully readable boot banner (`MEATLOAF CBM ...`, `LittleFS
  mounted.`, `fnConfig::load read 811 bytes from FLASH config file`) for
  about 460ms, then NUL bytes again the instant `consoleBaudRestore()`
  switches back to 2400 — precisely pinning the restore point to
  immediately after config load, as designed. `baud` after that reboot still
  reports 2400 (persistence proven). The TCP console on port 23 was checked
  separately (`192.168.1.164:23`): `baud 9600` there answers exactly
  `serial console baud 2000000 -> 9600` with no "reconnect now" wording
  (`execOrigin() == ORIGIN_REMOTE`), confirming the documented recovery
  route reads correctly for a caller whose own link is not the one being
  retuned. Board left at 2000000 (`baud 2000000` over both the serial and,
  redundantly, the TCP console) and reconfirmed reachable at that rate
  before finishing.
- **`freenove-esp32-s3-wroom-1` (COM12, native USB-Serial-JTAG,
  `303A:1001`) — the refusal is real and nothing else regresses.** Opened
  with `dtr = rts = False` per the native-USB entry above (asserting either
  resets the chip and orphans the handle). `baud` answers `this console is
  USB-Serial-JTAG, it has no baud rate`, and esp_console's own
  `Command returned non-zero error code: 0x1 (ERROR)` line confirms the
  handler's `EXIT_FAILURE`. `AT+IPR=9600` and, checked as a bonus, bare
  `AT+IPR?` both answer `ERROR` (`consoleBaudSupported()` gates both the
  same way). Modem mode itself and `AT+SHELL` still work normally on this
  board (`AT` → `OK`, `AT+SHELL` → back to the shell prompt) — the refusal
  is scoped to the two baud commands only, nothing else in modem mode is
  affected by `ENABLE_MODEM` already being on for this board.
- **The two things named as risks in the plan were then checked as literal
  hardware inputs, not just by source inspection.** On COM12: `AT+SHELL?`
  and `AT+SHELL=1` both answer `ERROR` and leave modem mode attached (a
  following bare `AT` still answers `OK`), and a plain `AT+SHELL`
  afterwards still exits correctly — six checks, all pass. On COM13: a
  single BATCHED line `AT+IPR=2400+SHELL` (the exact shape `df4e3d17`
  fixes) produces one `OK` readable at 2000000, the old rate; the switch to
  2400 and the SHELL detach have both already happened by the time the
  next bytes go out — this is consistent with either of `df4e3d17`'s two
  apply sites (the per-pass apply at `Console.cpp:189`, or the post-loop
  drain-then-apply at `:239` that is the actual fix under test) and the
  hardware evidence here does not distinguish which one fired, only that
  one of them did. The "Modem mode exited." text and the next prompt are
  already on the wire at 2400 by the time they are sent — a naive capture
  at 2000000 sees only NUL bytes for that part, which is **correct
  behaviour, not a failure**: reopening at 2400 immediately afterward gets
  a live `baud` response of `console baud 2400`, and `baud` is a
  shell-only command unreachable from inside modem mode, so its very
  presence proves both the rate change and the mode exit landed from one
  line. This is stronger evidence than two separate commands would have
  been, precisely because the readable-old-rate window is bounded by the
  switch itself.
- **Not verified**: `esp32-s3-devkitc-1` (also `ENABLE_MODEM`, also
  USB-Serial-JTAG) was not physically connected for this task and the
  refusal was exercised only on `freenove-esp32-s3-wroom-1`; the four other
  USB-Serial-JTAG boards and `esp32-s3-super-mini` (USB-CDC) are covered
  only by the `consoleBaudSupported()` compile-time gate and the sdkconfig
  survey above, not by hardware. `console_baud` itself has no native test —
  `lib/console` is not compiled in the native environment and the apply path
  needs a real UART — so this feature is hardware-verified only, the same
  limitation the console file-channel work carries. The upper bound of the
  range (`baud 9000000` / `AT+IPR=9000000`, above `BAUD_MAX`) was not
  tested on hardware — only the lower bound (`baud 50`, `AT+IPR=50`) was —
  though it is the same branch and comparison in `console_baud.cpp` either
  way.
- **The biggest untested thing here is not the UART half, it is
  `Modem::executeLine()`'s staging.** Four behaviours landed there with no
  executable coverage of any kind: a rate is STAGED by the handler and
  promoted only after `sendResult()`, a staged rate is DISCARDED on the
  `ERROR` path, there is a second promote on the ONLINE early return, and
  `AT+SHELL` promotes inside `executeCommand()` before the detach. Every one
  is pinned by hardware anecdote and by comments, and comments in this file's
  own history have twice been wrong about code they sat next to — the
  `broadcast()`/`attached()` claim in this very wave was one. At the time of
  writing the native suite could not reach `executeLine()` at all — `Modem`
  needs FreeRTOS, `MFSOwner` and `mlConfig` — so closing it was not "add a
  test" but "build a seam first". **That seam now exists and three of the
  four behaviours are covered; see the 2026-09-19 residuals entry below.**
- **One stray byte occasionally shows up at the very start of a fresh
  `pyserial.Serial()` session to COM13, merging with the next line typed
  (`"<glitch>AT"` fails to parse as `AT`).** Found while writing the
  hardware harness (`state_probe3.py`/`state_probe4.py`). **The exact
  source is not pinned down** — the probe that hit it had just written a
  bare `\r` at three DIFFERENT, mostly-mismatched baud rates immediately
  before, so the stray byte could equally be a genuine CH340 open-time
  glitch or a leftover partial line sitting in the FIRMWARE's own AT-line
  buffer from one of those earlier mismatched writes; the confound was not
  isolated. The remedy is unaffected either way: send a throwaway `\r`
  immediately after every reopen to flush whatever is pending, before
  sending a real command — every script for this task does so. Confirmed
  separately that a plain reopen on COM13 (CH340) does **not** reset the
  board (no boot banner reappears), unlike the DTR/RTS hazard on COM12 —
  the two ports fail in different, unrelated ways and neither assumption
  transfers to the other.

### Final-review fixes to the baud work (2026-09-19)

Four findings from the whole-branch review, plus two limitations recorded
rather than engineered.

- **The pending rate was published BEFORE the reply it exists to wait for.**
  `Modem::executeCommand()` called `consoleBaudSetPending()` and returned;
  `sendResult(AtResult::OK)` only runs afterwards, back in `executeLine()`
  after the command loop. The pump acts the instant it sees a pending rate,
  so if its `popTx(..., 20)` timed out in that gap it switched the line on an
  empty buffer and the `OK` went out at the new rate as garbage — defeating
  the entire two-path design. The gap spans a `std::string` allocation in
  `at_format_result()` and a mutex acquisition in `broadcast()`, with the
  modem task and both pumps at priority 5 on core 0, so it is not one
  instruction. `AT+IPR` now stages on `Modem::staged_ipr_` and `executeLine()`
  promotes after `sendResult()`. **A line that then FAILS discards the stage**,
  which deliberately departs from the left-to-right convention this codebase
  otherwise follows (`ATE1X9` answers `ERROR` with `E1` applied): every other
  setting is observable in band via `ATI1`, while a baud change retunes the
  channel the `ERROR` was just reported on, so applying it leaves the user
  reading `ERROR` at the old rate and then silence — indistinguishable from a
  hung board. `staged_ipr_` is deliberately **not** guarded by `mutex_`: both
  writers are the modem task, and `mutex_` is non-recursive, so taking it
  would deadlock against the `Lock` in the `AT+SHELL` branch.
- **`AT+SHELL` is the one place that promotes BEFORE the reply, and knowing
  why matters more than the rule.** Detaching is a DEADLINE: the pump leaves
  its loop only once `attached_` is false, then drains once, calls
  `consoleBaudApplyPending()` once and returns, so a promotion landing after
  that is stranded in the process-global `s_pending` and retunes whichever
  session next runs the pump. Promoting before the detach makes that
  impossible by construction. **`broadcast()` gates on `isOpen()`, NOT on
  `attached()`** — only `toAttached()` checks `attached_`, exactly as
  `modem_port.h` says ("command-mode responses go to every open port; stream
  data goes only to the attached one") — so the batched line's `OK` IS still
  queued after the detach, and this one line therefore gives up the
  reply-ordering guarantee. What keeps it readable is that every `drainTx()`
  ends in a `popTx(..., 20)` which returns 0 only after waiting, so at least
  one 20 ms window separates the detach from `applyPending()`. **Shortening
  that timeout would erode it.** Measured: `AT+IPR=2400+SHELL` at 2000000
  yields `OK` readable at the old rate and then `Modem mode exited.` as a run
  of framing-error NULs, being clocked at 2400. Stranding is the worse
  failure of the two — it silently retunes an unrelated later session — so
  the deterministic guarantee goes there and the bounded, cosmetic one is
  accepted here.
- **`consoleBaudSet()` had no mutual exclusion, and the config file was the
  thing at risk.** `s_pending.exchange()` decides which pump WINS a rate; it
  says nothing about two tasks being inside the apply. `baud 9600` from the
  TCP console runs on `console_exec` while a serial pump can concurrently
  apply a pending rate, and both reach `json_object_at(mlConfig.data(),
  "preferences")["baud"]` and `mlConfig.save()`. **`mlConfig` has no locking
  of any kind**, so that is a concurrent mutate-and-serialize of one nlohmann
  tree — a corrupted `config.json`, worse than the racing
  `uart_set_baudrate()`. Now a function-local `std::mutex` (the pattern
  `PWDHelpers.cpp` already uses) held across the WHOLE body including the
  multi-second drain; narrowing it to the persist half would leave the two
  `uart_set_baudrate()` calls racing, the same defect one layer down. The
  header called this module "the one owner of the console UART rate" — it is
  the one *place*, not the one *caller at a time*.
- **The 200 ms `uart_wait_tx_done()` was far too short at the rates this
  feature exists for, and its result was thrown away.**
  `console_settings.c:63` installs the driver with **tx_buffer_size 0**, so
  writes go straight into the 128-byte hardware FIFO and this wait is the
  only thing that empties it. At 8N1 a full FIFO takes **4.27 s at 300 baud,
  1.07 s at 1200, 533 ms at 2400, 133 ms at 9600** — the modem's advertised
  range is 300-19200, precisely where 200 ms fails — so `baud 115200` typed
  at 300 baud lost most of its own notice and clocked the tail out at the new
  rate. Now `(UART_HW_FIFO_LEN * 10 * 1000) / previous + 100` ms, guarded
  against a `previous` of 0. **Derived rather than a generous flat constant
  on purpose**: the wait returns as soon as the FIFO is empty either way, but
  derived a *timeout* means something specific — a full FIFO failed to drain
  in the time a full FIFO takes — where a flat value makes it
  uninterpretable. At BOOT the wait is harmless in the other direction, since
  the old rate is always `DEBUG_SPEED`, where a full FIFO drains in 0.64 ms.
- **`-D ENABLE_MODEM` for `lolin-d32-pro` now lives in
  `platformio.ini.sample`**, scoped to that env. It was only in the gitignored
  `platformio.ini`, so anyone copying the sample got `baud` with no `AT+IPR`
  and no `modem_shell_pump()` — half a feature, no build error, nothing to
  warn them. **Never add it to the shared `[env]` block**: 22 boards have
  never been built with it and the `iram0_0_seg` headroom on this board class
  is ~2.8 KB.
- **`tcp_session` went from 4096 to 6144 bytes** (`lib/server/tcpsvr.cpp`).
  `Console::execute()` intercepts `at` before submitting to the executor, so
  `modem_shell_pump(ORIGIN_REMOTE)` runs on that task — and an `AT+IPR` from a
  TCP modem session therefore drives a full JSON serialize, MD5 and
  LittleFS/SD write there, on a stack whose comment said 4 KB sufficed because
  "commands themselves run on the console executor task's 16 KB stack". That
  is no longer true of every command. Measured 2026-09-19: **`console_repl`,
  which runs that exact pump path for a serial modem session, peaked at 2836
  bytes of its 6144** after `at` + `AT+IPR=2400` + `AT+SHELL`, against 1488
  idle; **`tcp_session` idles at 756 of 4096**. 2836 against 4096 leaves
  ~1.2 KB, and `mlConfig.save()` is proven at 8 KB (the modem task, `AT&W`)
  and 6 KB (`console_repl`) but never at 4 KB. The `SessionBroker` precedent
  is that too little stack here corrupts the FreeRTOS heap silently and
  surfaces in unrelated tasks. **The TCP-origin path was projected when this
  was written and has since been measured directly — see the 2026-09-19
  residuals entry below. The projection was accurate to 32 bytes.**
- **The `DEBUG_SPEED` boot window was re-measured after these fixes, and the
  number is worth keeping because it is small.** With `preferences.baud = 2400`
  persisted, listening at 2000000 across a `reboot` gives **999 bytes / 26
  readable lines** — from the `MEATLOAF CBM` banner through RAM/HIMEM, the SD
  mount attempts and `fnConfig::load read 811 bytes from FLASH config file` —
  and then the line switches and everything after is framing-error NULs at
  2000000. That last readable line is exactly where `consoleBaudRestore()` runs
  (immediately after `mlConfig.load()`), so the window is as designed. **Two
  traps when measuring this**: a `reboot` typed at 2400 leaves the ROM
  bootloader talking at the inherited rate, so the capture opens with ~1.8 KB of
  garbage BEFORE the readable app log — splitting the capture at the first run
  of NULs hides the readable middle entirely and reads as "the boot log is not
  at DEBUG_SPEED", which is wrong. Scan for readable RUNS instead. And the
  restore only runs at all when the persisted rate differs from the current one
  (`consoleBaudRestore()` returns early on `baud == consoleBaudGet()`), so a
  test that ends at 2000000 never exercises it.
- **The ONLINE promote branch is hardware-verified, and it is the one path
  where the rate changes underneath a live session.** `AT+IPR=<n>DT"host"` is a
  single line: `+IPR` stages a rate, the dial succeeds and returns early from
  `executeLine()`, and a second `promoteStagedBaud()` on that path publishes
  the rate after `CONNECT` has been queued. Dialled three times against
  `bbs.fozztexx.com:23` from 2000000 with `AT+IPR=2400DT`: **`CONNECT` is
  readable at the OLD rate on every trial** — which is the ordering guarantee
  the whole staging design exists for — and the session then runs at 2400,
  confirmed in band by `AT+IPR?` answering `2400` after a `+++` escape, with
  `ATI1`, `ATO` and `ATH` all behaving at the new rate and the shell usable
  afterwards. The native suite still cannot reach `executeLine()`, so this
  branch is hardware-verified only.
  One consequence worth knowing: in ONLINE state the pump applies the rate
  mid-session, so `consoleBaudSet()` blocks that task for the drain plus a
  flash write while it is not draining `tx_`, and at a low rate
  `toAttached()`'s 500 ms `pushTx` can therefore drop stream bytes into
  `tx_dropped_`. The drain budget derives from the rate being left, so dialling
  DOWN from 2000000 costs ~100 ms and is what was measured; dialling UP from a
  slow rate is the expensive direction and was not.
  **Driving this by hand has its own trap, unrelated to the feature: any AT
  text typed while `state_` is ONLINE is forwarded to the remote as session
  data**, which is correct Hayes behaviour and is exactly what it looks like
  when a harness forgets `+++` first — the commands land in the BBS's login
  prompt instead of the modem.
- **Known limitation, deliberately not engineered: two modem sessions at once
  can retune the line under each other.** `Modem::broadcast()` pushes a reply
  to every OPEN port and `MAX_PORTS` is 2, so with a serial modem session and
  a TCP modem session attached simultaneously, whichever pump drains first
  calls `consoleBaudApplyPending()` and can switch the UART while the other
  port's copy of the same reply is still in its own StreamBuffer. A
  cross-port barrier is real design work for a configuration that **has never
  been attached on hardware at all**, so it is recorded rather than fixed.
- **`Serial.begin(115200)` in the bus code is a latent clobber of the restored
  rate.** `lib/bus/iec/IECFileDevice.cpp:131` and
  `lib/bus/gpib/GPIBFileDevice.cpp:94` both call it. It is dead today because
  `IECFileDevice.cpp:32` has a file-local `#define DEBUG 0` and the call sits
  under `#if DEBUG>0` — but on an `ENABLE_CONSOLE` build `include/debug.h:27`
  maps `Serial` to `console`, and `Console::begin(int baud, ...)` exists
  (`Console.h:181`), so **flipping that flag for IEC debugging would call
  `console.begin(115200)` from `IECFileDevice::begin()`**, which runs via
  `SYSTEM_BUS.setup()` — AFTER `consoleBaudRestore()` — and would silently
  reset the restored rate to 115200. This does not contradict the design's
  "nothing else configures UART0 on a console build" audit, which correctly
  covered `main.cpp:208`; it is a second, conditional owner that audit missed.
  The IEC code is deliberately left unchanged.
- **The network could not carry the TCP half of this verification, and the
  board was not at fault.** Port 23 was unreachable from the host, and so was
  ICMP — but the board pinged its gateway 5/5 at 1-7 ms, and ARP resolved the
  board's MAC from the host, so L2 worked and the stack was healthy.
  `netsh wlan show interfaces` gave the host BSSID `14:91:82:a5:b3:87` against
  the board's `14:91:82:a5:b9:9d`: **two different APs of one mesh SSID, with
  client isolation between them.** The ESP32 is 2.4 GHz only, so this will
  recur whenever the host associates to the 5 GHz radio. The diagnostic that
  separates it from a firmware fault in one step is `ping <gateway>` at the
  board's own console: gateway up + host unreachable is the network, not the
  board. This supersedes nothing in the September 16 entry's firewall note —
  that was inbound to the host; this is blocked in both directions.
  **Re-measured 2026-09-19 and no longer true: TCP 23 now reaches the board
  (ICMP is still blocked, which is what made the original check read as
  "unreachable" — `Test-NetConnection` gives `Ping: False, TCP23: True`). A
  host that cannot reach port 23 should therefore be re-tested with TCP
  rather than with `ping`, which answers a different question.**

### Both residuals closed (2026-09-19)

The baud work was merged with two items parked: `Modem::executeLine()`'s
staging had no executable coverage, and the TCP-origin `AT+IPR` stack cost was
known only by projection. Both are now closed.

**Residual 2 — the TCP-origin cost, measured.** Board `lolin-d32-pro` at
192.168.1.164, `tcp_session` stack 6144 bytes, driven over port 23 in one
socket because `modem_shell_pump()` runs on the `tcp_session` task serving
that connection. The control matters more than the reading: a modem session
with no `AT+IPR` leaves the high-water mark exactly where a fresh connection
does, so the delta is attributable to `AT+IPR` and not to entering modem mode.

| reading | bytes free | bytes used |
|---|---|---|
| fresh connection after a reboot | 4348 | 1796 |
| a modem session with **no** `AT+IPR` (control) | 4348 — unchanged | 1796 |
| after `AT+IPR=9600`, including `Saved config.json` | 3276 | 2868 |

So `AT+IPR` itself costs **1072 bytes** on `tcp_session`, peaking at 2868 of
6144. A separate non-rebooted run carrying more AT traffic peaked at 3160 used
/ 2984 free, which is the conservative figure to plan against. The projection
recorded above was 2836 used, derived from `console_repl` — accurate to **32
bytes**, so the 4096 → 6144 raise is confirmed, and 4096 would have left
roughly 900 bytes of margin on a path that writes config to flash.

**Residual 1 — the seam, and what it does and does not cover.** The suite now
compiles `lib/modem/modem.cpp` and `modem_port.cpp` natively and drives
`executeLine()` directly. The one production change is a
`friend struct ModemTestAccess` under `#ifdef TEST_NATIVE` in `modem.h`:
`executeLine()` stays private, because nothing in the firmware may call it off
the modem task and widening it to public to be testable would invite exactly
that.

- **`modem.cpp` is reachable natively because its dependencies are stubs, not
  because it was refactored.** `test/native/test_archive_extract/host` is on
  every native suite's include path, so the FreeRTOS StreamBuffer API,
  `esp_timer`, `esp_err`, `fnWiFi` and `fnSystem` land there as small host
  headers; `modem_host_stubs.cpp` supplies bodies only. The DECLARATIONS come
  from the real `mlConfig.h` and `console_baud.h` — `mlConfig.h` is
  header-only apart from three out-of-line functions, and `console_baud.h`
  depends on nothing but `esp_err.h` while `modem.cpp` calls exactly four
  things from it. That is what makes the code under test the shipped code
  rather than a transcription of it.
- **The assertion has to fire from INSIDE `consoleBaudSetPending()`, and this
  is the whole point of the exercise.** The staging invariant is about ORDER,
  not end state: a test asserting "after `executeLine`, pending == 2400"
  passes against the pre-fix code that promoted inside the handler — the
  exact defect the staging replaced. So the fake exposes an `on_promote`
  callback that snapshots the world at the moment of the promote, and the
  test asserts the port's TX buffer already holds `OK` at that instant.
- **Five cases**, all in `test/native/test_modem_at`: the promote happens only
  after the reply is queued; a line that fails after staging publishes nothing
  (`AT+IPR=2400X9`, where `X9` fails its own 0..4 range check); `AT+SHELL`
  promotes while the ports are still attached; a console with no UART stages
  nothing; and `AT+IPR?` reports without staging. The failing-line case
  follows up with a bare `AT` and re-asserts `promote_count == 0` — that
  second half is the discriminating one, since a stage left behind would
  surface on the next line rather than on its own.
- **Mutation-checked, each mutation killing exactly its own case and nothing
  else.** Moving `consoleBaudSetPending()` back into the `AT+IPR` handler
  fails two (the ordering case and the discard case — publishing in the
  handler also defeats the discard); deleting `staged_ipr_ = -1` from the
  ERROR path fails the discard case; moving `promoteStagedBaud()` after the
  `AT+SHELL` detach loop fails the detach case. A mutation that kills nothing
  would mean the test cannot reach the defect it exists for.
- **The ONLINE promote branch remains hardware-verified only.** Reaching it
  needs `doDial()` to succeed, which needs a socket; the native suite has
  none. Its evidence is the three dials recorded in the 2026-09-19 entry
  above, where `CONNECT` was readable at the old rate on every trial.

Native suite after the seam: 413 cases, 398 succeeded, 10 skipped, the same
five pre-existing errored suites (`test_arc_read`, `test_EdUrlParser`,
`test_hdd_read`, `test_ps2_keys`, `test_strings`). `test_modem_at` went 88 to
93; nothing else moved, which is the check that matters given the new host
shims sit on every native suite's include path.

## Recent Changes (September 17, 2026)

### An IPv6-only name was dialled as a garbage IPv4 address

`MeatSocket::open()` resolved with `gethostbyname()` and **never read
`h_addrtype`**, casting whatever came back to an `ip4_addr`. `CONFIG_LWIP_IPV6`
is enabled on these boards and lwIP's resolution order falls through to AAAA
when a host has no A record, so an IPv6-only name had the **first four bytes of
a sixteen-byte address** used as an IPv4 address. For
`2607:f8b0:4002:c02::66` that is `38.7.248.176` - a real, routable address
belonging to somebody else.

- **Nothing reported it, and that is the whole defect.** The dial either reached
  an unrelated host or failed with EHOSTUNREACH, which the modem renders as
  `NO ANSWER` - **indistinguishable from a host that is simply down**. Confirmed
  by capturing a control on the pre-fix firmware: `ATDT"ipv6.google.com:80"`
  produced `errno 113` and `NO ANSWER`, byte for byte the same shape as the
  failure a user had reported against a completely different host.
- **`getaddrinfo()` with an `AF_INET` hint, not a bare `h_addrtype` check.** The
  hint is strictly better: a **dual-stack** host still resolves, because the
  answer carries its A record rather than failing on the AAAA, while an
  IPv6-only host fails cleanly and names itself. This socket is `AF_INET`
  throughout - `sockaddr_in`, `AF_INET` socket, `sin_addr` - so it could never
  have reached an IPv6 host however the address was obtained.
- **The resolver now logs `resolved <name> to <addr>`, and that line is the
  point.** A wrong answer here is otherwise invisible until it surfaces four
  layers up as `NO ANSWER`, which is where this bug hid. It is also what makes
  an intermittent dial failure diagnosable in one line from now on: **no resolve
  line means resolution failed and TCP was never attempted; a resolve line
  followed by an errno means the address was right and the connect failed.**
  Those are different faults with different fixes and the log could not tell
  them apart before.
- **Shared code - `tcp://`, `telnet://` and `irc.h` all reach it** - so it was
  hardware-verified in its own right rather than riding along with other work.
  On a freenove-esp32-s3-wroom-1: `ipv6.google.com` and `ipv6.test-ipv6.com`
  (both AAAA-only, independently operated) now fail by name in 0.07 s and
  0.16 s where they previously answered `errno 113`; `commodoreserver.com`
  connects over both `ATD` and `ATDT` logging the correct `50.112.163.22`; that
  same address dialled literally connects; `bbs.fozztexx.com` connects with its
  567-byte banner; a name that does not exist still fails cleanly; and **30
  consecutive dials, 15 by name and 15 by literal IP, connected 30/30 at a
  0.14 s median**. Native suite `test_modem_at` 83/83. Build RAM 31.0% /
  Flash 40.7%.
- **This does NOT explain the `commodoreserver.com` failure that prompted it.**
  That host has no AAAA record, so it never took the broken path. It was a
  genuine transient, and one **reproduced during this very verification**: a
  single `ATD` to it failed at 6.37 s while an `ATDT` to the same host connected
  0.18 s later, and 30 subsequent dials all succeeded. Two practical notes for
  that host: `ping commodoreserver.com` always fails because it drops ICMP, and
  port 1541 **sends no banner at all** (confirmed from a PC as well), so a blank
  screen after `CONNECT` is normal V-1541 behaviour and not a hung connection.
- **Two other pre-existing `MeatSocket` defects remain, deliberately** -
  `close()` calling `closesocket()` before `shutdown()`, and `connect()` passing
  `sizeof(struct sockaddr_in6)` as the addrlen for a `sockaddr_in`. Both change
  teardown behaviour across all three consumers and want their own decision.

### Driving this board over serial: it is NATIVE USB, not a UART bridge

The freenove-esp32-s3-wroom-1 enumerates as `VID:PID 303A:1001` - Espressif's
own USB peripheral. **Asserting DTR/RTS resets the chip, which tears down the
USB device and re-enumerates it, leaving an already-open handle attached to a
device that no longer exists.** pyserial asserts both by default, so
`serial.Serial(PORT, BAUD)` reads **zero bytes forever** and the board looks
dead or hung. It is not: the USB peripheral keeps enumerating even while the
CPU is wedged, so the port being present proves nothing either.

Open with both lines deasserted and the running firmware keeps its connection:

```python
ser = serial.Serial()
ser.port, ser.baudrate, ser.timeout = "COM12", 2000000, 0.1
ser.dtr = False
ser.rts = False
ser.open()
```

This **supersedes** the earlier note that closing the port reboots the board -
that is a USB-UART bridge behaviour. Here the reset is a liability, not a
convenience, and a whole measurement must still live inside one open port.

**Wait for WiFi before believing any dial result.** Association is asynchronous
and a dial before it completes answers `NO DIALTONE` in about 30 ms, which a
test harness will happily record as a failure of code the dial never reached -
an entire verification run was thrown away to this. Poll with
`ATD"127.0.0.1:4131"`: it needs no external network, answers `NO DIALTONE`
while WiFi is down and `errno 104` the moment it is up. `ifconfig` at the shell
is the direct check, and it reports SSID, IP, gateway and DNS.


### Modem mode: S7 bounds the dial

S7 is the Hayes "wait for carrier" register. It was settable, readable and
printed by `ATI`, and bounded nothing - referenced exactly once in all of
`lib/modem`, by the line that prints it. That mattered more than a cosmetic
gap: a dial blocks the modem task completely, so until the network chose to
answer there was no way to get the modem back.

`MeatSocket::open()` now takes a timeout in milliseconds. Non-zero switches the
connect to non-blocking and bounds it with `select()`; **zero is unbounded**,
which is exactly what every caller got before, and is what `irc.h` and every
other consumer still gets - only the modem passes anything else.

- **Four things in the bounded connect are load-bearing and each fails
  quietly on its own.** (1) The deadline is ABSOLUTE and `select()` is
  **re-armed with the time that is left**; `select()` can return early, so
  treating one call as the bound silently shortens it to whenever the first
  wake happened. (2) `nfds` is `sock + 1` - passing `sock` alone never reports
  ready, which presents as the bound always firing rather than as an error.
  (3) The descriptor is restored to BLOCKING on every exit, success included:
  `write()` calls `send()` with no flags, so one left `O_NONBLOCK` answers
  EAGAIN, and *only on dials that set a bound* - the worst shape of divergence,
  because the default path stays correct and nobody notices. (4) A `connect()`
  returning non-zero with errno other than `EINPROGRESS` has already failed and
  is NOT waited on - a refused port answers immediately (loopback, errno 104),
  and waiting out the bound would turn a 0.05 s failure into a slow one and
  replace its errno with whatever `SO_ERROR` reports.
- **`SessionBroker::obtain()` both CREATES and CONNECTS, so a timeout set on
  the session it hands back is applied after the connect it was meant to
  bound.** This is the trap in the whole change and it cost a hardware round
  trip: the plumbing looked right and did nothing, because `TCPMStream::open()`
  sets the value on `_session` *after* `obtain()` returns. The bound is
  therefore a parameter on `obtain()` itself, applied between construction and
  `connect()`. Both it and `MSession::connect_timeout_ms` are defaulted to 0,
  so no other call site changes. **The probe that settled it printed at each
  hop**: `TCPMStream::setConnectTimeout(3000)` ran, `TCPMStream::open applying`
  never did, and `TCPMSession::connect timeout=0` did - which says the connect
  happened somewhere `open()` never reached.
- **`MSession::connect_timeout_ms` is a member, not a parameter on
  `connect()`.** That virtual is implemented by every protocol here (FTP, HTTP,
  SMB, NFS, AFP, ...) and widening its signature to serve one of them would
  touch all of them.
- **`MStream::setConnectTimeout()` is a no-op virtual**, not a cast at the call
  site: the dial path holds a `shared_ptr<MStream>` and this build has no RTTI,
  so it cannot narrow to the concrete stream to ask. `TELNETMStream` forwards
  it to its inner stream; streams that connect to nothing ignore it correctly.
  It must be called BEFORE `open()`, since that is where the session is
  obtained and connected.
- **Hardware-verified** on a freenove-esp32-s3-wroom-1 against `192.0.2.1:23`
  (TEST-NET-1), 11 checks, 0 failed, reproduced across two runs.
  **`ATS7=3` ends the dial at 3.07 s with errno 116 (ETIMEDOUT)** - the bound
  firing - while **`ATS7=10` ends at 9.22 s with errno 113 (EHOSTUNREACH)**,
  the network answering inside the bound. Differing in BOTH the time and the
  errno is what makes this evidence: it shows a real ceiling rather than a
  fixed timeout elsewhere, and that a generous S7 leaves the ordinary failure
  path untouched. A reachable host under `ATS7=3` still connects in 0.05 s and
  carries 4567 bytes with `+++` / `ATO` / `ATH` intact - the check that catches
  a descriptor left non-blocking, which no native test can reach. A refused
  port still answers at 0.05 s with errno 104, and 41 bounded dials produced
  no errno 23, so the socket-leak fix holds through the new early returns.
- **`ATDT` is bounded too, and was checked separately.** Every other leg above
  used `ATD`, which builds `tcp://`; `ATDT` builds `telnet://` and reaches the
  socket only through `TELNETMStream`'s forward to its inner stream - the one
  part of this with no evidence behind it until it was dialled. `ATS7=3` against
  the same black hole ends at 3.06 s with errno 116 on BOTH `ATDT` and `ATD`.
  Worth the extra dial: `ATDT` and `S62` are what terminal software actually
  sends, so an unbounded telnet path would have left the common case broken.
- **S7 only governs a dial that actually opens a socket.** `obtain()` applies it
  on the create path, so redialling the same host:port inside the SessionBroker
  window reuses the session, `connect()` returns early on `connected`, and a new
  S7 governs nothing - correct, since there is no connect to bound, but it means
  a changed S7 does not necessarily take effect on the very next dial.
- **Still not done: a dial cannot be INTERRUPTED from the keyboard.** Nothing
  services the ports while it blocks, so S7 ends a dial by itself and the
  keyboard still cannot. `drainRx()` continues to discard what was typed.

**The native baseline is now FIVE erroring suites, not the three recorded
earlier**: `test_arc_read` and `test_ps2_keys` join `test_EdUrlParser`,
`test_hdd_read` and `test_strings`. Both were confirmed pre-existing by
stashing and re-running, and neither is related to any modem work -
`test_arc_read` has a test-source bug (`Known` has no member `data`, `media`
not declared at `test_arc_read.cpp:178`) and `test_ps2_keys` is missing the
header `scan_codes_set_2.h`. Full suite: 403 cases, 388 succeeded, 10 skipped.

### Modem mode: a terminal's init string no longer answers ERROR

A terminal program configures the modem before it dials, and what it sends
describes HARDWARE - carrier detect, DTR, flow control, speaker volume. None of
that can exist over a socket, and every one of those verbs failed the whole line
with `ERROR`. Some terminal software reads that as "there is no modem here" and
gives up, so a perfectly good connection was unreachable for a reason that had
nothing to do with the connection.

Thirteen verbs are now accepted and ignored - `B` `L` `M` `N` `W` `Y` and `&C`
`&D` `&K` `&G` `&Q` `&R` `&T` - `ATDP` (pulse) is accepted as a dial modifier,
and `AT&V` is aliased to the `ATI1` settings report.

- **The accept list is EXPLICIT, never "anything unrecognised is OK".** A typo
  must still be reported, or a mistyped command silently answers OK and the user
  is left wondering why nothing happened. `ATG` and `AT&Z1` both answer `ERROR`.
  `verb_is_accepted_and_ignored()` in `at_parser.cpp` is the list, and
  `executeCommand()` carries the matching no-op cases in both switches.
  **The native suite pins this with a mutation check**: making that function
  return true unconditionally fails
  `test_parse_still_rejects_a_verb_that_means_nothing` and NOTHING else - the
  pre-existing unknown-verb test uses `ATE0@`, a non-alpha character, so it
  cannot reach a widened letter list. That is exactly the "a suite that cannot
  reach the defect it exists for" trap the g64 and nib entries document.
- **`ATDP`'s `P` is accepted and DROPPED, not stored in `mods`.** `doDial()`
  falls back to a phonebook entry's own modifiers only when the dial line
  carried none (`modem.cpp:548`), so a retained `P` would have suppressed a
  stored `T` and dialled a telnet entry as raw `tcp://`. The parser skips it in
  the modifier loop, which keeps `cmd.mods` meaning "modifiers that do
  something" and leaves the phonebook fallback intact.
- **The ignored verbs do NOT range-check their numeric suffix** - `AT&D9` is
  accepted - because nothing reads the number. `ATX` still range-checks its
  `0..4`, since there the value selects behaviour. The asymmetry is deliberate;
  `ATE`/`ATQ`/`ATV` accept any number and coerce to bool, which is pre-existing
  and was left alone.
- **`AT&V` reports only the settings that exist.** The ignored verbs are
  deliberately NOT echoed back as though they had been stored - a register that
  accepts a value and reports it back while doing nothing is worse than one that
  refuses, which is the rule the S7 finding already established.
- **A line that fails to PARSE is rejected whole and applies nothing**, which is
  stricter than a real Hayes modem and is the documented intent ("stops a line
  like `AT&S62=1DT"bad"` from half-applying silently"). The left-to-right stop
  is a different layer: it applies to commands that parse and then fail at
  EXECUTION. Both were checked separately on hardware, because a test that
  conflates them reads as a regression when it is not - `ATE1&C1J&D2` answers
  `parse error at 7` and leaves `E0` in force, while `ATE1X9` answers `ERROR`
  with `E1` applied and `X` still 4.
- **Hardware-verified on a freenove-esp32-s3-wroom-1** over serial, driven with
  pyserial directly (the capture daemon strips the CR the modem needs): the init
  string `ATE0V1&C1&D2&K3S0=0` answers `OK` as ONE line with `ATI1` afterwards
  confirming `E0 Q0 V1 X4` and `S0=0`; each of the thirteen verbs answers `OK`
  alone; `ATG` and `AT&Z1` answer `ERROR`; `AT&V` prints the settings;
  `ATDP"127.0.0.1:4131"` dials, is refused with errno 104 and answers
  `NO ANSWER`; and `AT+SHELL` returns to a usable shell. Native suite
  `test_modem_at` 83/83. Build unchanged at RAM 31.0% / Flash 40.6%.
- **Still not done, and each is its own decision**: `ATA` stays stubbed (phase 3
  owns it); the dial modifiers `;` `,` `W` `@` `!` `$` are still refused, and
  `;` in particular is NOT a no-op - it means "return to command mode after
  dialling", which is real behaviour and not something to accept and ignore;
  `CONNECT` still carries no speed; `ATDL` (redial) does not exist; and `S41` is
  still declared and referenced nowhere.

## Recent Changes (September 16, 2026)

### Modem mode tasks 9-12: independent review and hardware verification

Tasks 1-8 each had an independent reviewer; tasks 9-12 (phonebook, telnet
negotiation, `waitReadable()`, and the plan's final integration work) were written
and self-reviewed by the same author, so they were reviewed again from scratch and
then driven on hardware. Board: `freenove-s3-wroom` at 192.168.1.187, dialling
`bbs.fozztexx.com`, console over both serial and TCP (port 23).

**What the hardware run closed.** Eight of the ten prioritised tests passed
outright, and two of the three "Not verified" items in the 2026-09-13 entry above
are now verified:

- **The TCP console path (`ORIGIN_REMOTE`) works end to end** - `at`, a dial, the
  BBS banner, `+++`, `ATI`, `ATH` and `AT+SHELL` all over port 23, and the shell
  is still usable afterwards. This was the most important unverified fix.
- **`AT&W` survives a reboot.** Settings and phonebook entries written with `AT&W`
  came back after a power cycle.
- **A malformed `config.json` no longer aborts the boot.** A file carrying seven
  distinct malformed phonebook shapes plus two malformed settings was written over
  WebDAV, and the board booted clean with exactly the three well-formed entries
  surviving. ESP-IDF is `-fno-exceptions`, so a nlohmann `get<>` type mismatch is
  an `abort()`, not a throw - the `is_object()`/`is_string()`/`is_number_integer()`
  guards in `Modem::loadConfig()` are what make a hand-edited config safe.
- **No starvation at the current task priorities.** The reviewer recommended
  dropping the modem task below `console_repl`; the measurement supersedes it.
  With `modem` at priority 5 and `console_repl` at 4 on core 0, a 4000-byte
  transfer arrived 4000/4000 bytes intact with `modem` Blocked, `console_repl`
  Running and the heap flat. Leave the priorities alone.

**`mlConfig` writes to SD when `fnSDFAT.running()`**, so on a board with a card the
config is at `/sd/.sys/config.json`, not `/.sys/config.json` - the boot log prints
the latter and `cat` of it answers ENOENT. WebDAV is registered at `/`, so a PUT to
`http://<ip>/sd/.sys/config.json` is the way to install a test config.

**Fixed here: `tcp://` never reported a peer hangup, while `telnet://` did.**
`ATDT` builds a `telnet://` URL, whose `TELNETMStream` records the peer's FIN in
its own `eof_` flag from `pump()`, so a remote hangup fired `NO CARRIER`
correctly. `ATD` builds `tcp://`, and `TCPMStream::isOpen()` was
`_session && _session->isConnected() && _session->socket()->isOpen()` - the local
descriptor stays valid after a remote FIN, so nothing anywhere recorded the
hangup and the modem's two carrier-loss checks (`modem.cpp:246` and `:305`, both
keyed on `conn_->isOpen()`) never fired.

- **The hangup is only observable in `read()`.** `MeatSocket::read()` returns
  exactly 0 for an orderly remote shutdown, `_MEAT_NO_DATA_AVAIL` (0xFFFFFFFE)
  for a would-block and -100 for not-open, so a 0 is the one unambiguous proof
  the peer is gone. `TCPMStream` now carries `eof_`, set there and cleared only
  by `open()`/`close()`, and `isOpen()` answers false once it is set - the same
  shape `TELNETMStream` already had.
- **`read()`/`write()` must guard on a separate `open_` flag, not on `isOpen()`.**
  Once `eof_` makes `isOpen()` false, the old `if (!isOpen() && !open(...))` guard
  would re-obtain the session and re-connect on every later call: an endless
  redial on a connection the peer has finished with. `TELNETMStream::read()`
  documents the identical trap.
- **There was a second symptom, worse than the missing `NO CARRIER`: `ATO`
  answered `CONNECT` on a dead socket.** `serviceCommandMode`'s `ONLINE_COMMAND`
  branch gates on `conn_->isOpen()` too, so a resumed connection reported success
  and then went silent. Measured before the fix (peer closed 12 s earlier, `ATO`
  → `CONNECT`); after it, the unsolicited `NO CARRIER` arrives ~80 ms after the
  peer's FIN, the session is torn down to `Active sessions: 0` on its own, and
  `ATO` answers `ERROR`.
- **Verified on hardware after the fix**, all three on the freenove S3: a killed
  `tcp://` peer produces `NO CARRIER` unprompted; a live `tcp://` connection still
  reads, writes, suspends on `+++`, resumes on `ATO` with `CONNECT` and carries
  data afterwards; and `ATDT bbs.fozztexx.com` still connects, shows the banner
  with negotiation stripped, and hangs up cleanly. Native suite `test_modem_at`
  77/77. **`irc.h` is the only other `TCPMStream` consumer** (`tcpFS`/`telnetFS`
  are registered only under `ENABLE_MODEM`); its `isOpen()` now also reports a
  peer hangup, which is correct there too, but that path was not exercised.
- **A redial inside the SessionBroker window reuses the session OBJECT and
  reconnects it - it does not resurrect a corpse.** This was the one hazard the
  fix could have introduced, and it is the reason to check: `obtain<TCPMSession>()`
  keys on host:port, `TCPMSession::connect()` is `if (connected) return true;`,
  and `keep_alive()` clears `connected` only when the socket object reports
  closed - which a post-FIN descriptor does not. So a second `ATD` landing
  before `service()` disposes the first dial's session could in principle get a
  no-op `connect()` on a dead socket. It cannot, because `conn_.reset()` on
  carrier loss destroys the stream, `~TCPMStream()` calls `close()`, and that
  calls `_session->disconnect()` - `connected` is already false by the time any
  redial asks. **Measured**: the redial has to be fired ON the `NO CARRIER`,
  since the 1 Hz sweep disposed the session 0.1 s after it in one run and 0.7 s
  in another; a blind delay misses. Firing 12 ms after `NO CARRIER` produced no
  `TCPMSession created` line and no `Removing session` line - the existing
  object was reused - followed by `After connect for socket`, `CONNECT`, and a
  second real HTTP response. The absence of the `created` line is what proves
  the window was hit; `After connect for socket` is what proves the socket is
  new.
- **Hardened while confirming that: `TELNETMStream::isOpen()` tests `rx_` before
  the inner stream.** Its drain grace ("keep answering true until rx_ has
  drained") was written against a `TCPMStream` that never reported a hangup, so
  the `!inner_->isOpen()` test in front of it short-circuited the grace the
  moment the fix above made the inner stream honest. Nothing is stranded through
  the modem - `pump()` only runs when `rx_` is empty, and the modem reads 512
  bytes against `CHUNK` 512, so `rx_` is always fully drained - but any caller
  reading in smaller pieces than the chunk that carried the FIN loses the tail.
- **The test double had stopped modelling the thing it doubles, and that is what
  hid this.** `FakeMStream::isOpen()` was `opened && !closed`, faithful to
  `TCPMStream` before the fix above and wrong after it, so all four assertions
  the suite makes *at* drained EOF were being made against an inner stream that
  behaves as no real one does - and the reordered line was unreachable from the
  suite entirely. The fake now closes when a `read()` returns 0, exactly as
  `TCPMStream` does; all 77 existing cases still pass, so those four were sound.
  `test_telnet_stream_buffered_bytes_outlive_a_closed_inner_stream` is the case
  that was missing: `rx_` non-empty while the inner stream reports closed. It
  fails against the old ordering and passes against the new one, which is the
  mutation check that makes it worth keeping. **Whenever a real class's
  observable behaviour changes, re-check the double before trusting the green.**

**A local Python listener is no longer reachable from the board.** Windows
Firewall answers the board's SYN with an ICMP administratively-prohibited, which
lwIP reports as **EHOSTUNREACH (errno 113) after ~9 s** - indistinguishable in
the log from a genuinely absent host, and it worked earlier the same day, so it
is a firewall-state change rather than anything in the code. ICMP echo still
succeeds (`ping 192.168.1.165` from the console: 5/5, 17-30 ms), which is what
separates the two. An HTTP/1.0 request to a public server is the substitute that
needs no inbound rule: it answers and then CLOSES, which is a peer-initiated FIN
on demand.

**Findings still open**, none of them fixed by this review:
- **S7 was settable, readable and reported by `ATI`, and did nothing. FIXED
  2026-09-17 - see the September 17 entry above.** It was referenced exactly once
  in all of `lib/modem`, by the line that prints it. No dial was bounded by it,
  and a dial in progress still cannot be interrupted: commands typed during one
  are queued, not serviced. The "wedge on an unreachable host"
  half of this could not be reproduced here - every unreachable destination on this
  network answers EHOSTUNREACH (errno 113) in about 9 s - so it is a network fact,
  not evidence the code is safe. **What the queued commands then do is worse than
  being ignored: they are executed as command lines after the dial returns.**
  Measured during the redial runs, across two ~9 s dials - `PING two`, `+++` and
  `ATH` typed while a dial was in flight came back afterwards as
  `executeLine(): modem: parse error at 0 in [PING two]` and
  `... in [+++ATH]`, each answering `ERROR`. So a user who tries to abort a long
  dial gets their abort attempt replayed as garbage once the dial finishes. That
  is the argument for bounding the dial with S7 rather than having `ATS7=` merely
  warn. A register that accepts a value and reports it back while doing nothing is
  worse than one that refuses. **The replay half is FIXED and hardware-verified**
  (2026-09-17): `doDial()` calls `drainRx()` once the connect has settled, on both
  the `CONNECT` and `NO ANSWER` paths, so those bytes are discarded instead of
  being re-read as command lines. It is a DISCARD, not an abort - the dial still
  runs to completion and still cannot be interrupted. **The control is what makes
  that evidence**: the same `PING two` / `+++ATH` typed at the modem prompt with no
  dial in flight still produces 2 `parse error at 0 in [...]` lines and 2 `ERROR`s,
  while typed during a dial it now produces zero of each - same firmware, same
  input, same mode, the only difference being whether a dial was in flight. Without
  that control a clean run proves nothing, since it is equally consistent with the
  input never arriving. **Only ATTACHED ports are drained**, matching the two read
  loops: an unattached port's buffer is not being consumed by anyone, so what sits
  in it did not arrive during this dial. The `BUSY`/`NO_DIALTONE`/phonebook-miss/
  bad-host:port early returns all precede the blocking work and need no drain.
  **Bounding the dial with S7 is now DONE** (2026-09-17): a non-blocking connect
  in `MeatSocket::open()` plus a timeout threaded through
  `MStream`/`MSession`/`SessionBroker::obtain()`, defaulted to 0 so `irc.h` and
  every other consumer are unchanged. The claim here that it "cannot be
  reproduced on this network" was wrong and worth correcting: the ~9 s
  EHOSTUNREACH is a CEILING to measure against, not an obstacle - `ATS7=3`
  against a host that takes 9 s is a perfectly clean test, and it is the one
  that proved the fix.
- **`MeatSocket::open()` leaked the descriptor on every failed connect. FIXED, and
  the leak was worse than a slow drip - eleven failed dials bricked the board's
  networking.** `open()` returned false with `sock` still >= 0 and never closed, and
  nothing downstream closed it either: `TCPMSession::disconnect()` returns early
  unless `connected` is set, which a failed `connect()` never sets, so
  `~TCPMSession()` did not clean it up. **Measured** on a freenove-esp32-s3-wroom-1
  dialling a refused port on loopback - `ATD"127.0.0.1:4131"`, which answers errno
  104 immediately and so costs about a second per dial rather than the ~9 s an
  unreachable host on this network takes: the **12th** dial could not create a socket
  at all (`errno 23`), all 16 of `CONFIG_LWIP_MAX_SOCKETS` having gone, leaving the
  device unable to open any connection until rebooted. It failed at exactly that
  dial on both runs. After the fix, **40** consecutive failed dials were all errno
  104 with no errno 23. **Resetting `sock` to -1 matters as much as closing it**:
  `isOpen()` is `sock != -1`, so the object otherwise reported itself OPEN on a dead
  descriptor - and with it back to -1, `disconnect()`'s early return is merely
  redundant rather than a leak, which is why that function needs no change.
  `closesocket()` is called directly rather than through the member `close()`,
  because `shutdown()` is meaningless on a connection that was never established.
  Note the loopback target is what makes this measurable at all; a firewall-refused
  LAN host takes ~9 s per dial and would turn the same run into six minutes.
- **Two OTHER pre-existing `MeatSocket` defects remain, deliberately.** `close()`
  calls `closesocket(sock)` and only then `shutdown(sock, 0)`, which is a shutdown
  on an already-closed descriptor - correcting the order would start sending a FIN
  where today it is a no-op, a real change to teardown across `tcp://`, `telnet://`
  and `irc.h`, so it wants its own decision. And `connect()` passes
  `sizeof(struct sockaddr_in6)` as the addrlen for a `sockaddr_in`.
- **`ATZ` and `ATH` emit `NO CARRIER` *and* `OK`.** Confirmed on hardware. A real
  Hayes `ATH` answers `OK` alone and uses `NO CARRIER` as the unsolicited
  loss report - but scripts key off `NO CARRIER` to learn a call ended, so emitting
  both is defensible and removing it could hang a caller. Left as it is,
  deliberately.
- **`+++` typed in COMMAND mode is buffered into the command line**, so the next
  command is prefixed with it and answers `ERROR`. Noticed during this run and
  deliberately left alone: a real Hayes modem accumulates the same characters and
  errors on the line for the same reason. The negative case that does matter is
  covered - `+++` embedded mid-burst with no guard silence is forwarded to the
  remote as data. Measured: 120 bytes of filler, `+++`, then `ZZZ` arrived at the
  far end as exactly 126 bytes in order, with no `OK` emitted.
- **F8, the `attached` doc/behaviour mismatch, was not tested.** None of the ten
  hardware tests reaches it; it needs two consoles attached at once.

**A `Debug_printv` line can interleave mid-line with modem output** on the serial
console, which makes a transfer look like it dropped a line when every byte is
present. An integrity check over a captured log must re-join lines before counting,
or it will report a loss that did not happen.

**Modem mode cannot be driven through the debug skill's capture daemon, and the
reason is one line of Python.** `serial_capture.py` does
`cmd_text = cmd_data.decode(...).strip()` and then writes `cmd_text + "\n"`, so a
trailing CR can never reach the board - and the modem's command terminator is S3,
which is CR. The shell is unaffected because the console driver translates RX CR to
LF for it, but modem mode installs `ConsoleRawIOGuard`, which turns that translation
off. The symptom is precise and easy to misread: the modem ECHOES `AT` and then
answers nothing at all, because it is still waiting for the end of the line. Drive
modem mode with pyserial directly instead, writing `b"AT\r"`.

**Closing the port from pyserial REBOOTS the board**, via the DTR/RTS auto-reset
circuit. That is convenient for a measurement wanting a clean slate each run - it is
why the socket-exhaustion figure above reproduced exactly - but it means a script
cannot close the port and re-open it to check that some state PERSISTED: the state
is gone either way, and a "recovered" reading proves nothing. Do the whole of such a
measurement inside one open port.

## Recent Changes (September 13, 2026)

### Console modem mode: `at` turns either console into a Hayes modem

Typing `at` on the serial or TCP console enters modem mode; `AT+SHELL` leaves it.
Phase 1 is the AT engine, a single dialled connection, telnet negotiation, a
phonebook and S-register settings. Design is in
`docs/superpowers/specs/2026-09-08-console-modem-mode-design.md`, the 12-task
plan in `docs/superpowers/plans/2026-09-08-console-modem-mode-phase-1.md`.

**Hardware-verified on an esp32-s3-devkitc-1 against bbs.fozztexx.com**: `CONNECT`
and the full BBS banner with telnet negotiation stripped, `+++` returning `OK`
with the carrier still up, `ATI` answering while suspended, `ATO` returning
`CONNECT`, the BBS's own login prompt arriving after the resume - which is what
proves the connection survived the escape rather than being re-dialled - then
`ATH` giving `NO CARRIER` with the session torn down to `Active sessions: 0`, and
`AT+SHELL` returning to the shell. Internal heap 64,203 bytes free with a session
up. Flash 4,249,905 = 81.1%, RAM 101,492 = 31.0%.

- **The modem task never touches a console fd.** Two tasks on one socket is the
  condition behind the NFS `0x6400` heap corruption. The shell task stays the
  sole reader and writer of its own fd and pumps bytes through a `ModemPort`
  pair of FreeRTOS StreamBuffers, which are single-writer/single-reader by
  design, so with exactly one task on each end no mutex is needed.
- **`ONLINE` and `ONLINE_COMMAND` are deliberately different states.** `+++`
  leaves the connection UP; that is what makes `ATO` meaningful and is the
  distinction Zimodem blurs.
- **`pdMS_TO_TICKS()` truncates, and `CONFIG_FREERTOS_HZ` is 100 on every board
  here - so `pdMS_TO_TICKS(5)` is ZERO ticks and `vTaskDelay(0)` yields only to
  tasks of equal or higher priority, never to a lower one.** The modem task is
  priority 5 and the console shells are priority 4 on the same core, so a
  five-millisecond idle delay made the modem task spin and starve the very task
  that feeds it. The symptom is the trap: the session looks hung with the
  connection still up and the remote still live, output keeps working (a burst
  fills the port's TX buffer, blocking the modem task in `pushTx` long enough for
  the shell to run) while **nothing typed ever arrives**. Command mode was
  unaffected only by luck - its idle path asks for 20 ms, which is 2 real ticks.
  Any idle delay under 10 ms anywhere in this codebase is a no-op; floor it at
  one tick.
- **A lazily-opened stream cannot be probed with `isOpen()`.** `TELNETMStream` is
  constructed CLOSED and opens on its first `read()`/`write()`, so a freshly
  created one always answers `isOpen() == false` however well the transport
  underneath it connected. `doDial()` tested that and reported `NO ANSWER` for
  every telnet dial with the socket already established. A dial has to settle
  `CONNECT` versus `NO ANSWER` immediately, so it opens eagerly; `eos()` and
  `waitReadable()` lazy-open for the same reason, which means calling either on a
  never-read stream DIALS. Do not call them from a status or hang-up path.
- **`tcp://` is now a registered filesystem.** It was declared but commented out
  of every registration site, and `MFSOwner::findParentFS()` ends
  `auto fs = *availableFS.begin(); return fs;` - it returns `defaultFS`, never
  `nullptr`, so an unregistered scheme silently resolves to a flash path instead
  of failing.
- **`lib/modem` must stay in `src/CMakeLists.txt`'s hand-maintained INCLUDES and
  SOURCES lists.** `lib_ldf_mode = off`, so nothing else compiles that directory;
  removing the line gives `undefined reference to TelnetFilter::transmit`.
- **`ConsoleRawIOGuard` moved to `lib/console/console_rawio.h`.** It was
  file-local to `Commands/XFERCommands.cpp` and unreachable from modem mode, which
  needs the same raw byte mode - the driver's CR/LF translation corrupts a BBS
  stream and the modem emits its own S3/S4 terminators.
- **Gated behind `ENABLE_MODEM`**, set only for `esp32-s3-devkitc-1`. On a board
  without it every modem object compiles to nothing: `modem.cpp.o` is 1,548 bytes
  on `lolin-d32-pro` against 3.33 MB on the S3.
- **Native coverage is the pure units only** - AT parser, S-registers, result
  codes, the `+++` escape detector, phonebook, the telnet filter, and
  `TELNETMStream` itself through a `FakeMStream`: 77 cases in
  `test/native/test_modem_at`. **The dial path, `ModemPort`, the modem task and
  both `at` intercepts have NO regression test** and are hardware-verified only -
  they need FreeRTOS, `MFSOwner`, `mlConfig` and a real socket. Both bugs above
  were found only on hardware.
- **Not verified**: nothing has been driven from a real C64 - this is a console
  feature by design; no SSH dialling, no file transfer, no incoming connections
  (those are later phases). The TCP console path (`ORIGIN_REMOTE`) and `AT&W`
  persistence across a reboot were closed on 2026-09-16 - see that entry.

## Recent Changes (September 5-6, 2026)

### G64 over a network filesystem: 61 s to list, now 2.2 s

`ls` inside a `.g64` on an AFP volume took 61 seconds before the first entry appeared. The GCR scan
read the track a byte (and five bytes) at a time — thousands of container reads, each a network round
trip. `G64MStream` now reads the half-track into RAM once and scans it there; see the Important Notes
rule above.

| | before | after |
|---|---|---|
| `ls` in `smashtv.g64` over AFP | 61 s | **2.18 s**, 1.88 s on a repeat |
| same image on SD | — | 1.54 s, unchanged behaviour |

- **Verified**: 10 entries with correct names (`smash tv, loader, m1, i1, i2, s1, m2, m3, f, fc`) over
  both AFP and SD, `hex loader` returns its 254 bytes, zero read errors.
- **`.g71` gets this for free** — `G71MStream` derives from `G64MStream` and overrides only geometry.
  Not separately tested; there is no `.g71` anywhere in the corpus (see the 2026-08-17 entry).

### AFP: reading a disk image failed part-way through

`ls` inside a `.g64` on an AFP volume produced `ml_read error -5` every ~10 s, forever. Two fixes,
both in `ll_read()`'s surroundings; durable rules above.

- **Cause: per-read byte-range locking.** A failed unlock is reported as `-EIO` even when the read
  succeeded. Disabled per volume — Meatloaf is a single reader, and it also removes two DSI round
  trips per read.
- **Also fixed: `ll_read()` requested `size` while its reply buffer was clamped to `rx_quantum`.**
  Unrelated to this failure (5-byte read, 131072 quantum) but wrong, and latent for any read larger
  than the quantum.
- **The diagnosis turned entirely on one log line.** `ml_read error -5` had been reproduced twice with
  no progress; adding `size`/`pos`/`fsize`/`quantum` to it eliminated the two leading theories (read
  too large, EOF) in a single run and left only the lock path.
- **Verified**: `smashtv.g64` over AFP lists 10 entries (`smash tv, loader, m1, i1, i2, s1, m2, m3,
  f, fc`), 811 bytes, zero errors; AFP directory listing and a plain 96-byte file read unchanged;
  internal heap 17 KB. **Not verified**: writes over AFP, and nothing driven from a real C64.

### D64/D81 over HTTP: a listing truncated at one directory sector

`open`ing a D81 over HTTP listed 8 entries and stopped; the same path on a D64 asserted inside
`esp_http_client`. Four fixes, three of them in the range-paging arithmetic. Durable rules above.

| | before | after |
|---|---|---|
| `mars saga.d81` over HTTP | 536 bytes, 8 entries, `FF FF` link | **3132 bytes, 96 entries** |
| `m.u.l.e.d64` over HTTP | assert / reboot | 380 bytes, 8 entries |
| `goonies.d64` on SD | 573 bytes, 16 entries | unchanged |

- **The measurement that redirected the search**: the D64 also returned "only" 8 entries, which looked
  like the same truncation and was not — its walk always ended cleanly (`Invalid Track: 0`, no `FF`
  entry). That disk simply has 8 files. Two symptoms that look identical are worth separating by their
  FAILURE MODE, not by their size.
- **What the entry hex gave away**: `FF FF FF FF 28 FF FF FF FF FF 28 …` is not corruption, it is the
  D81 BAM. Recognising it turned "the read is broken" into "the read is at the wrong offset", which is
  a different bug with a different fix.
- **Verified**: all three cases above, no asserts, no short container reads, on a clean build with the
  diagnostic probes removed. **Not verified**: nothing driven from a real C64 over IEC, and no native
  regression test — `MeatHttpClient` needs `esp_http_client`, so this whole area remains
  hardware-verified only, exactly as the 2026-08-12 HTTP entries note.

### Console executor: 16 KB only for what actually needs it

`console_exec` was a fixed 16 KB task, freed after 3 minutes idle and re-created on the next
command. That re-creation was a real failure point: with an AFP session mounted the largest free
internal block is ~15 KB, so re-creation could only succeed by reusing the executor's own freed
hole, and anything that took even 12 bytes of it during the idle window bricked the console until
reboot — observed as `Could not start console exec task! free_internal=38404
largest_internal_block=16372`. Fragmentation, not exhaustion.

Now two-tier, sized per command from the measurements in the Important Notes above.

| | before | after |
|---|---|---|
| internal free, local work | 25384 | **33488** |
| largest free block, local work | 23540 | **32756** |
| internal free, AFP mounted | 16876 | 16876 (unchanged, correctly) |
| DEEP allocation fails | console dead until reboot | that one command refused |

- **Verified on hardware**: local commands run on 8 KB (`stack_free` 6460 → 5692 of 8192); `cd afp://…`
  grows the task to 16384 in place and AFP work then peaks at 9328 used; the idle-free → re-create
  cycle with an AFP session mounted completes with a fresh 16384 task; zero creation failures and
  zero refusals across the run.
- **`execAcquire()` no longer creates the task** — attaching a console is not a reason to claim a big
  internal-DRAM stack. It counts the session; the first command creates the executor at the size that
  command needs. `runOnExecutor()` always asks for DEEP (its callers are the boot-time network-drive
  restore, already known to need the full stack) and keeps its original `exec_users_ > 0` gate, so a
  board with no console attached still never creates it.
- **Not done**: a shallow-command allowlist, which would let `meminfo`/`help`/`reboot` run on 8 KB
  even while standing in a network path. It needs the command registry enumerated to be safe — a
  misclassified filesystem command would overflow an 8 KB stack, and a stack overflow here is a
  reboot, not an error.

### AFP brought up end to end: six defects, five of them memory or lifetime

Reported as `cd afp://…` failing to authenticate. The auth bug was real and one line of data; everything
after it was found by testing the path the fix opened up. Durable rules are in the Important Notes above.

- **Authentication: the CAST5 S-boxes were fabricated.** Four of eight. See the Important Notes entry
  for why a round-trip test cannot see this and why RFC 2144 B.2 is the gate rather than B.1. All eight
  tables were regenerated from the RFC rather than patching the four bad ones, on the principle that a
  partially-correct table is the expected failure mode of the way they were produced.
  New `test/native/test_cast5/` (3 cases: B.1 encrypt, B.1 decrypt, B.2 maintenance).
- **`ROL32(x, 0)` was a shift by 32.** `Kr` is masked to five bits so a rotate of zero is reachable; it
  happens to compute the identity on xtensa and need not anywhere else.
- **Every `isDirectory()` and `exists()` failed with `-EIO`** while directory listing worked perfectly —
  `cd` into any subdirectory answered `not a directory`. `afp_connect_volume()` never called
  `afp_detect_mapping()`, so `volume->mapping` stayed `AFP_MAPPING_UNKNOWN` and
  `translate_uidgid_to_client()` refused every path. Upstream does that call from its fuse mount path,
  which this library-only build does not have. Listing never translates uid/gid, which is exactly why it
  was unaffected and why the symptom looked like a path bug.
- **~11 KB of internal DRAM leaked per AFP login**: `dsi_send()` creates a `pthread_cond_t` and
  `pthread_mutex_t` per request and nothing destroyed them. Harmless on glibc, permanent here. Fixed in
  `dsi_remove_from_request_queue()` and in `afp_free_server()`'s queue drain. Login cost 11 KB → 8 KB and
  is now fully returned on teardown.
- **Heap corruption at session teardown**, **~9 KB per attention packet**, and **a ~60 s connect** —
  all three in the Important Notes above.
- **`dsi_send()`'s EPIPE path returned while still holding `send_mutex`**, deadlocking every later
  request, and leaked its queued request. Found by reading around the fix, not by the failure.
- **Measured, all on lolin-d32-pro against a real AFP server:**

  | | before | after |
  |---|---|---|
  | connect | ~60-80 s | 1.3 s |
  | login cost (internal DRAM) | 11 KB | 8 KB, fully returned |
  | idle with a session held | −9128 B on the first attention | flat |
  | teardown | intermittent `CORRUPT HEAP` | 8 clean cycles |

- **What is verified**: auth, volume enumeration, volume listing, subdirectory navigation two levels
  deep, file reads byte-exact against the source, eight connect/browse/read/teardown cycles with no
  corruption or hang, and a 4-minute idle with an attention packet arriving and the heap flat.
  **What is not**: nothing has been driven from a real C64 over IEC — every check here is the device
  console. Writes are untested. `lib/console` and `components/afpfs-ng` are not compiled in the native
  environment, so only the CAST5 fix has a regression test; the rest is hardware-verified only.
- **The diagnostic that paid for itself twice was a control run.** "AFP leaks memory" and "AFP is slow"
  were both stated as AFP facts, and neither was safe to act on until an identical idle run at `/` with
  no AFP session showed a perfectly flat heap. Same for the ~18.6 s that preceded a connect in one
  trace — it did not reproduce, and was the console executor being re-created, not AFP.

## Recent Changes (August 25, 2026)

### Feature gates, and all fastloaders enabled on every board

`EXTRA_FASTLOADERS` is now set in every `[env:...]` in `platformio.ini`. It did not fit on an
ESP32-WROVER board before this: `fujiloaf-rev0` had **1,871 bytes** of `iram0_2_seg` left. Ten
`DISABLE_*` gates were added to make room; the durable rules and the per-gate figures are in the
Important Notes above.

**Flash text (`.flash.text`, capacity 3,342,304 on ESP32):**

| board | before | after | free after |
|---|---|---|---|
| fujiloaf-rev0 | 3,340,433 | 2,965,801 | 376,503 |
| lolin-d32-pro | 3,340,541* | 2,964,477 | 377,827 |
| iec-nugget | 3,339,813* | 2,964,209 | 378,095 |
| esp32-s3-devkitc-1 | 3,253,514* | 3,252,230 | (S3 window is larger) |

\* pre-existing figures; only `fujiloaf-rev0` was re-measured baseline-to-final in one sitting.

**The shipped default is now global, not per-board** (changed 2026-08-25 after the per-board
scheme above was measured). `platformio.ini.sample`'s `[env]` block sets `EXTRA_FASTLOADERS`,
`EXTRA_DISK_FORMATS`, `DISABLE_RETROPIXELS` and `DISABLE_ISCSI` for every board, and no board
carries a per-board gate (**superseded 2026-12-04**: `fujiloaf-rev0` now sets `DISABLE_LOCATEDB` and
`DISABLE_TAPE`, and `lolin-d32-pro` sets `DISABLE_CAST`, to fit the cast filesystem - see the December 2026
entry). `DISABLE_RETROPIXELS` is the load-bearing one: it is the only gate
outside both `#ifdef SD_CARD` and `#ifndef MIN_CONFIG`, so it is the only one that pays on every
board. Verified: `fujiloaf-rev0` links at 3,255,033 (**87,271** free, IRAM 5,021 free), and
`esp32-wroom32` — the first `MIN_CONFIG` board ever built with fastloaders — at 2,166,238
(1,176,066 free, IRAM 28,533 free). `DISABLE_LOCATEDB` was not set anywhere at that time; since 2026-12-04 it is set on `fujiloaf-rev0`, which therefore has
no `locate`/`updatedb`.

`DISABLE_ARCHIVE_XAR` is set globally too (a xar is an Apple installer container, so nothing a
Commodore meets); `DISABLE_ARCHIVE_7Z` is listed but off. With XAR on, `fujiloaf-rev0` links at
3,242,541 — **99,763** free, IRAM 5,021 free. Those two gates drop libarchive's own reader objects
and nothing else: they do NOT free libzstd or liblzma, for the reason in the Important Notes above.

- **All ten gates together free 1,067,152 bytes**, measured by diffing the linker map of an
  all-gates build against the baseline, per archive and per object — not by summing archive sizes,
  which would miss the gated caller code (`tap.cpp.o` 10,613, `retropixels.cpp.o` 9,898,
  `afp.cpp.o` 9,595, `VFSCommands.cpp.o` 8,767, and so on) and would over-count anything a
  non-gated caller keeps alive.
- **Two of the ten do far less than the archive sizes suggested, and the reason is worth keeping.**
  `libzstd` and `liblzma` never leave the image because libarchive's ZIP reader references both.
  See the Important Notes entry; the first version of these gates claimed 62 KB and 18 KB and
  actually freed 0 and 61 bytes.
- **`lib/` sources are plain objects and are never dropped by the linker.** Found via
  `retropixels.cpp`, which nothing in the tree calls and which was still pulling 65 KB of
  `libretropixels.a` into every image. That is why each gate wraps the whole `.cpp` rather than
  just its call sites.
- **A second, independent limit then bit: `iram0_0_seg` overflowed by 2,164 bytes** once
  `EXTRA_FASTLOADERS` was on. The ~30 new `RAMFUNC` byte codecs are IRAM, and freeing flash text
  does nothing for that. Resolved with `CONFIG_SPI_MASTER_ISR_IN_IRAM=n` on the three WROVER
  sdkconfigs (3,542 bytes); every larger IRAM block was checked and is unavailable — see the
  Important Notes entry. IRAM after: fujiloaf 4,777 free, lolin 4,869, nugget 4,837, S3 24,393.
- **Builds verified**: `fujiloaf-rev0`, `lolin-d32-pro`, `iec-nugget`, `esp32-s3-devkitc-1` all
  link with all fastloaders enabled. `fujiloaf-rev0` and `iec-nugget` build again now that
  `IECConfig.h`'s preprocessor chain is balanced. The other 22 environments have
  `-D EXTRA_FASTLOADERS` added but were **not** built; `fujiapple-rev0` and `freenove-esp32-cam`
  were already broken for unrelated reasons documented under August 22.
- **IRAM is now the binding constraint on WROVER boards, at ~4.8 KB free, and the only lever has
  been spent.** The next loader carrying a `RAMFUNC` codec, or an IDF bump that grows an IRAM ISR,
  overflows `iram0_0_seg` again with nothing left to trade — the remaining large block is the
  mandatory PSRAM cache workaround (ring buffer and stdio code moved out later, see Important Notes). The next
  option would be demoting fastloader functions out of IRAM, which is a timing decision.
- **NOT hardware-tested.** No fastloader has been driven from a real C64, and
  `CONFIG_SPI_MASTER_ISR_IN_IRAM=n` has not been exercised against SD or display traffic. That
  config is hit by SD and display SPI on every boot, so it — not the fastloaders — is the first
  suspect if a WROVER board shows SD errors or display glitches after this change.
- **Of the 22 unbuilt environments, six are the ones likely to fail.** `esp32-wroom32`,
  `esp32-wroom32-pi1541`, `ttgo-t1`, `petdiskmaxv2` and `wic64` are `MIN_CONFIG` — several gates
  are no-ops there, and their IRAM budget is untested with ~30 new `RAMFUNC` codecs — and
  `lolin-s2-mini` (ESP32-S2) and `esp32-c3-super-mini` (ESP32-C3, RISC-V) have different IRAM
  layouts entirely. The other S3 and P4 boards share the S3's large window and should be fine.
- **What each gate costs when set**: `DISABLE_LOCATEDB` removes the `updatedb` and `locate`
  commands (the shells' `updatedb stop` intercept becomes an inline no-op returning false);
  `DISABLE_SSH` removes `sftp://`, the `N:` SSH protocol and mDNS `_sftp-ssh` discovery;
  `DISABLE_TAPE` removes `.tap`/`.dmp`/`.htap` and the `T-C`/`T-I` drive commands; `DISABLE_NFS`,
  `DISABLE_AFP` and `DISABLE_ISCSI` remove their URL schemes; `DISABLE_WEBDAV_CLIENT` stubs the
  `WebDAV` class so an `N:` PROPFIND listing yields no entries — **the WebDAV server in `lib/www/`
  is untouched**; `DISABLE_RETROPIXELS` removes the `retropixels:` encoder;

## Recent Changes (August 23, 2026)

### Fast loader framework: detection, one file per loader, Turbodisk

Groundwork for supporting the loaders sd2iec supports. Design and the full reasoning are in
`docs/superpowers/specs/2026-08-23-fastloader-framework-design.md`; durable rules are in the
Important Notes above.

- **`IECConfig.h`'s include guard closed early and that is why `iec-nugget` and `fujiloaf-rev0` did
  not build.** The `#endif` after the XRA1405 block closed `#ifndef IECCONFIG_H`, so everything
  below it — `IEC_DEFAULT_FASTLOAD_BUFFER_SIZE` and `IEC_SUPPORT_PARALLEL` among them — fell outside
  the guard, and there was no closing `#endif` at end of file. `iec-nugget` reported it directly; on
  `fujiloaf-rev0` it surfaced one level on, as `IEC_SUPPORT_FASTLOAD` never being defined and
  `m_buffer`/`m_bufferSize` being undeclared throughout `IECBusHandler.cpp`. Both boards build now.
- **The loader enable mask is 32 bits.** `getSupportedFastLoaders()` returned `uint8_t`,
  `isFastLoaderSupported()` tested `loader<=7`, and `IECDevice::m_flEnabled` was a byte, so any
  loader id past 7 failed the guard silently. All three are `uint32_t` and the bound is 31.
  `m_flProtocol` still packs `loader<<3 | protocol` in a byte, which survives to loader 31 unchanged.
- **Software loader detection is ported from sd2iec** (`lib/bus/iec/fastload.h`/`.cpp`): a CRC-16
  over every `M-W` data byte, a table mapping known CRCs to a loader variant, and a second table
  mapping (variant, `M-E` address) to the handler. 57 CRC entries and 26 handler entries transcribed
  from `doscmd.c`, gated per loader family. Re-derived from the sd2iec tree the user refreshed on
  2026-08-24, which adds FC3 old-freezed (PAL and NTSC), Maniac Mansion / Zak McKracken, N0SD0S file
  read and Sam's Journey, adds `0x1802` to the excluded addresses, gives GI Joe a CRC entry
  (`0x0C92`) alongside its mid-stream rule, and splits `FL_GEOS_S1` into 64 and 128 variants with a
  general `fl_capture_table` in place of the hard-coded key grab. **The capture table is not ported**
  — it is GEOS-only and belongs with that phase.
- **Two detection mechanisms now coexist and they do different jobs.** dhansel's `m_uploadCtr`
  signature matcher still owns Epyx, AR6, FC3, Hypra-Load and SpeedDOS — it is hardware-proven and
  it also sets up `m_channel`/`m_eoi`, which detection alone does not. The CRC path owns everything
  sd2iec knows that the matcher does not.
- **`IECFileDevice::startFastLoader()` is the single switch point** where a detected loader is
  handed over, and `IECBusHandler::runFastLoader()` is where it is served. `iecDrive` overrides
  `startFastLoader()` to log every `M-E` that reaches the dispatch — including the ones that matched
  nothing, with their CRC, which is exactly what is needed to add a loader that is not in the table.
- **Detection covers everything sd2iec knows (120 CRC entries, 102 handler entries, 65 variants,
  20 rx/tx timings); the transfer code covers the classic set.** The tables are GENERATED from
  `doscmd.c` by a throwaway script rather than transcribed, because at this size hand-copying is
  where the errors would be. The 2026-08-24 sd2iec refresh added seven modern demoscene families --
  Ultraboot, Krill (r58 to r192), Booze, Spindle, Bitfire, Sparkle and Transwarp -- which are
  DETECTED, named, and implemented -- Ultraboot, Krill, Booze, Spindle 2.x and 3.x, Bitfire and
  Sparkle all have transfer code. Hypra-Load is now CRC-detected upstream too and is routed to the
  implementation the bus handler already has.
- **Each of the modern loaders taught something worth keeping.** Booze picks
  between two addressing schemes by whether track 18 holds a directory sector, and carries a table
  of per-release block delays keyed on the CRC of the PREVIOUS file -- some titles cannot take a
  block as fast as the drive can send it. Bitfire is thirteen revisions of one loader where what
  changes is the LAYOUT, not the bit protocol: which line carries data and whether it is inverted,
  how a directory entry is shaped, and which fields precede a block -- all three table-driven here,
  and its payload goes out in REVERSE order within a block. Ultraboot is identified from the M-E
  COMMAND rather than from a CRC of its upload, lives on an extended D41, and stores its extra
  tracks in one of four "speedzones" whose sector counts must be remapped onto the image's flat 17
  -- getting that wrong reads plausible wrong blocks, not errors. Spindle sends a three-byte BITMAP
  of the sectors it wants and carries the next command inside the data, in the checksum byte and the
  first two bytes of a block. Spindle 3.x shares only that bitmap with 2.x: it cuts a sector into
  length-prefixed UNITS walked BACKWARDS from the end of the buffer, postpones some of them to the
  end of a job via a "continuation record", and is asynchronous -- the computer can interrupt a
  transfer to ask for a job by number, seven bits clocked on ATN, looked up in a table in sector 6
  whose track entries are HALF-tracks. Sparkle sends bundles whose length is carried inside the
  first block, obfuscates every byte from 2.x on with three different encodings, stores its
  directory partially REVERSED, and needs four productions recognised by a production id in the BAM
  because the format cannot express what they do. Krill is nine revisions where the differences are
  not confined to a table -- which line requests, which carries data, what the two metadata bytes
  mean and even which line means "ready" all move between them.
- **Three things in Krill are deliberately unsupported, all needing 6502 code on a real drive**:
  custom drive-code upload (r186 and r192, the latter announcing itself by sending a name longer
  than 17 bytes), the save plugin, and fast serial burst on r184 and later, which needs a C128's
  shift register -- those revisions fall back to the two-bit protocol they also speak. Its uploaded
  drive code is consumed and discarded, because the CRC of that same upload has already decided the
  revision.
- **`clocked_write_byte` is shared by Booze, Bitfire and Spindle** (`protocol/clocked.cpp`): two bits
  per ATN transition with the waits alternating high/low, least significant pair first, and it
  deliberately returns with the last pair unacknowledged because its callers do different things
  next. Spindle needs the same routine with the bits shuffled and the byte inverted, which is why it
  has its own copy rather than a flag.
- **Loaders that arrive through a CATCH-ALL row identify themselves from the M-E command.**
  Ultraboot and Spindle both do, so the dispatch tries each in turn and the first that claims the
  command wins. That is why `memExec()` reports whether a table ROW matched separately from which
  variant it resolved -- those rows carry `IEC_FLV_NONE` on purpose.
- **Bus-exclusive mode: one device holds the bus alone until RESET** (`IECBusHandler::setBusExclusive()`,
  console `iec exclusive <id>`). Several loaders will not work while anything else can answer -- they
  install an ATN responder, or time a transfer tightly enough that a second device acknowledging is
  fatal. sd2iec handles this by putting the WHOLE drive to sleep when it sees a "bus silence" request
  meant for another drive; one board here hosts multiple devices, so the equivalent is to
  deactivate every device except the one being addressed. **The `*_SLEEP` CRC variants are exactly
  that request** -- `FL_KRILL_SLEEP`, `FL_SPINDLE_SLEEP`, `FL_BITFIRE_SLEEP`, `FL_TRANSWARP_SLEEP`
  are uploaded to every drive on the bus, and deactivate the drive that receives the upload
  (`dev->setActive(false)`); they do not give that sleeping drive the bus. The drive that detects
  the actual loader gives the bus to itself on the fly with `claimBusExclusive(this, variant, rxtx)` when
  `iecFastLoadRequiresExclusiveBus()` says the loader needs the bus alone (ATN-clocked/ATN-protocol
  loaders, Sam's Journey, DreamLoad, and Hypra-Load 1.0; not Hypra-Load 2.1). It is cleared ONLY by
  a RESET, and cleared BEFORE the per-device `reset()` calls -- those are what reload each device's
  persisted enabled flag, so clearing afterwards would leave the slept ones off.
- **Disk changes are reported by a COUNTER, not a flag** (`IECDevice::mediaGeneration()`). sd2iec
  sets a `dir_changed` flag wherever the mounted directory moves and every multi-disk loader zeroes
  it and then spins on it; a counter needs no clearing and two waiters cannot steal the event from
  each other. `iecDrive` bumps it in `releaseSectorStream()`, which every path that can change the
  medium already calls -- `set_cwd()` (`mount()` goes through it) and `unmount()` -- and it does so LAST,
  once the new medium is in place: a waiter reads the disk at once, and would find the old one and
  then wait for a second change that never comes. `IECBusHandler::waitForDiskChange()`
  samples it and waits, yielding with `delay()` rather than spinning, because the swap arrives from
  another task entirely (console, web UI, SD card). **This is what makes the disk-flip paths work**:
  Booze, Bitfire, Spindle 2.x and 3.x and Sparkle all used to end the session on a wrong disk.
- **Block access falls back to the working directory's own container when there is no VDrive.**
  VDrive is not always what holds the disk: an image reached through the MFile chain -- mounted over
  the network, nested inside an archive, or in a format VDrive does not know -- has none, and a fast
  loader asking for a block would otherwise get nothing. `iecDrive::sectorStream()` opens the
  container once and every sector hook falls through to it. Three things about it are load-bearing:
  it uses `m_cwd->url` and NOT `fullUrl()`, because for anything inside a container the url IS the
  container and the position within it must not come along or `getSourceStream()` selects a FILE
  instead of the whole medium; it is CACHED, because a loader reads hundreds of blocks and rebuilding
  the MFile per sector is a path resolution -- a network round trip -- each time; and it is opened
  `in|out`, never plain `out`, which would truncate the image. The cache is dropped in `set_cwd()`
  and `unmount()`, since the container may have changed under it.
- **`imageType()` has no field to read on that path, so it comes from the geometry** -- track count
  plus sectors on track 1. Only the three shapes a loader branches on are reported; anything else
  answers `IEC_IMG_NONE`, which is what makes Ultraboot decline a disk rather than address it wrongly.
- **Those seven all need image GEOMETRY, which is why they were blocked and are not any more.** Each
  walks the disk itself instead of asking for a file, so it needs to know where a track ends
  (`d64_sectors_per_track` in sd2iec) and which drive type the image is -- Ultraboot refuses
  anything but a D41, Krill and Bitfire branch on 1541/1571/1581. `IECDevice::sectorsPerTrack()` and
  `IECDevice::imageType()` are the new hooks, answered by `iecDrive` from `VDrive::sectorsPerTrack()`
  / `VDrive::imageFormat()`, which wrap VICE's `vdrive_get_max_sectors()` and `image_format`. The
  `IEC_IMG_*` values match `VDRIVE_IMAGE_FORMAT_*` so no translation is needed. With those in place
  the remaining ports are protocol work only.
- **`IEC_FLV_NONE` is a VALID loadertype in the handler table.** sd2iec's newer `run_loader()` uses
  such rows as catch-alls matched on the M-E address alone, and terminates on a NULL handler rather
  than on FL_NONE. So the table here carries its length instead of a sentinel row, and `memExec()`
  matches in two passes -- once for the loader the CRC identified, then again as IEC_FLV_NONE.
  Terminating that table on FL_NONE silently truncates it at the first catch-all.
- **The classic loaders are implemented, none hardware verified**: Turbodisk, GI Joe,
  Nippon, ULoad Model 3, ELoad1, Maniac Mansion / Zak McKracken, N0SD0S file read, Sam's Journey,
  the FC3 older-freezed loader, DreamLoad, and the GEOS and Wheels families -- each in its own file
  under `lib/bus/iec/protocol/`. EpyxCart and the AR6 1581 pair are routed to protocols the bus
  handler already speaks, see below. Turbodisk streams through
  `handleFastLoadProtocols()`; the other four are session owners that keep the bus after their `M-E`
  and return when the computer is done. GI Joe and Nippon are fully handshake-clocked and contain no
  absolute timing at all; ULoad3's and ELoad1's shared bit timing came from sd2iec's AVR assembly
  (`uload3_get_byte`/`uload3_send_byte`), where a `delay_cycles` unit of 8 at 8 MHz is 1 µs.
- **The session loaders are gated on `EXTRA_FASTLOADERS`, and DETECTION is not.** Together they put
  a plain ESP32 about 600 bytes over its `iram0_2_seg` flash-text window — the same budget that
  gates `EXTRA_DISK_FORMATS`. A board without the flag still recognises every one of them, logs it,
  and returns false from `startFastLoader()`, so the computer falls back to the standard protocol
  instead of hanging. The flag is set for `esp32-s3-devkitc-1`. **`#pragma GCC optimize("Os")` makes
  this WORSE, not better** — it took the overflow from 629 to 977 bytes, the same inversion the ARC
  and `-lh1-` work hit; do not retry it.
- **`IEC_SUPPORT_SECTOROPS` replaces the old Epyx-only guard on `epyxReadSector`/`epyxWriteSector`.**
  Nippon and ULoad3 address the disk by block rather than by file and need the same hooks; the names
  stay because Epyx was merely the first caller. The guard follows the IMPLEMENTATIONS, not the
  detection, so a board without `EXTRA_FASTLOADERS` does not compile the hooks it cannot reach.
- **A session loader must disable the ATN interrupt while it holds the bus** (`setATNInterruptEnabled`,
  restored on exit) and call `atnRequest()` itself on the way out if ATN is asserted. For Nippon this
  is not an optimisation but a correctness requirement: ATN is part of its bit protocol — the
  computer asserts it to mean "resync" — so an `atnRequest()` would consume the very signal the
  loader is reading. That also means **ATN cannot be Nippon's abort condition**; only RESET can.
- **Every unbounded wait in a loader feeds the watchdog** with the `interrupts(); noInterrupts();`
  pattern `transmitHypraLoadByte()` established. With interrupts disabled those loops are the one
  place a computer that has been switched off mid-transfer can hold the IEC task forever.
- **ULoad3's `$` (directory) command is deliberately refused with `0xFF`.** It asks for the chain
  starting at the current directory's first block, which is only a fixed track and sector on a D64;
  nothing here can supply it for the media Meatloaf mounts. A directory read under ULoad3 therefore
  fails cleanly rather than serving the wrong blocks.
- **Turbodisk is implemented but NOT hardware verified**
  (`lib/bus/iec/protocol/turbodisk.cpp`). Bit timings are sd2iec's, converted from its 100 ns units:
  pairs at 31/60/89/118 µs for the single-byte form, 43 µs to the first pair and 29/51 µs steps for
  the block form. It serves one block per `handleFastLoadProtocols()` pass rather than blocking for
  the whole file the way sd2iec does. **Its first block is a judgement call** — see the entry in
  Important Notes and the comment on `transmitTurbodiskBlock()`.
- **Every loader has its own source file now** under `lib/bus/iec/protocol/`, holding
  `IECBusHandler` member definitions, with the shared machinery in the new
  `lib/bus/iec/IECBusHandlerInternal.h`. `IECBusHandler.cpp` went from ~4500 lines to ~1900.
  The eight legacy files that were in that directory (the pre-dhansel protocol layer, compiled but
  included by nothing) were deleted.
- **Builds**: `esp32-s3-devkitc-1` Flash 82.9% (every loader compiled), `lolin-d32-pro`,
  `iec-nugget` and `fujiloaf-rev0` all 42.6% (detection only). The ~430 bytes of RAM against the
  pre-split build is the inline pin accessors being emitted per translation unit.
- **`fujiloaf-rev0`'s flash window is the constraint that shaped the whole layout, and it bit five
  times.** In order, the things that recovered space, all of which are still in place and should not
  be undone: `EXTRA_FASTLOADERS` gating the loader implementations; the GEOS key-capture window
  gated on `IEC_IMPL_SOFTLOAD`; the 28-case loader-name switch and later the 54-case family switch
  both replaced by tables; the handler table gated on `IEC_IMPL_SOFTLOAD`; and finally the dispatch
  routing itself -- `runFastLoader()` and `startFastLoader()`'s switch -- compiled only where an
  implementation exists. **`#pragma GCC optimize("Os")` makes this segment BIGGER**, measured at
  629 -> 977 bytes over; that is now the third independent time this repository has seen it.
- **What is in the CRC and name tables is NOT what costs flash text here.** `fastload.cpp.o` is
  1818 bytes in total including every table; gating its 120 CRC rows saved exactly zero, because
  they are rodata in a different segment. Measure with `xtensa-esp-elf-size -A` before trading a
  feature away -- two rounds were spent gating the wrong thing on the assumption that the big
  tables were the problem.
- **Nothing here is hardware-tested.** No C64 has been attached. Detection has never seen a real
  upload, so no table entry is confirmed, and no transfer has ever run. The next step is to load
  something with a real loader and read the `M-E address[…] crc[…]` lines the drive logs.
- **EpyxCart and the AR6 1581 pair are NOT separate loaders — they are protocols `IECBusHandler`
  already speaks, at the very same `M-E` addresses the signature matchers watch.** sd2iec's
  `load_epyxcart` receives a 256-byte stage 2 and then a file name, which is exactly what
  `receiveEpyxHeader()` does; `load_ar6_1581`/`save_ar6_1581` sit at `0x0500`/`0x05F4`, which is
  where the AR6 matcher already fires. `IECFileDevice::startFastLoader()` routes all three CRC
  variants into the existing `fastLoadRequest()` path, so the CRC now acts as a BACKSTOP catching an
  upload variation whose byte sequence the matcher does not recognise. They are handled there rather
  than in `runFastLoader()` because they need `m_channel`/`m_eoi`, which the bus handler cannot reach.
- **The GEOS/Wheels BYTE LAYER is ported; the session loops are not** (`protocol/geos.cpp`). All
  seven `IEC_FLRX_*` variants are implemented from the AVR assembly as one table-driven pair of
  routines. Two conventions differ between variants and both are in the original: whether a set bit
  leaves its line asserted or released (GEOS 1 MHz and 2 MHz send their first four bits one way and
  the last four the other; 1581-2.1 and Wheels 4.4 invert up front; plain Wheels never inverts), and
  which bit rides CLK versus DATA at each of the four sample points. What remains is sd2iec's
  `fl-geos.c` — stage 1 with its chain tables and decryption key, the stage 2/3 sector server,
  Wheels native partitions and disk-change handling — plus porting the `fl_capture_table` key grab
  into detection. Until that lands GEOS and Wheels still fall back cleanly.
- **Dreamload is deliberately NOT implemented.** sd2iec refuses to build it without a CLK interrupt
  (`#error "Sorry, DreamLoad is only supported on platforms with a CLK interrupt"`): the computer
  sends job codes asynchronously and the drive must latch them while it is busy with disk I/O. This
  layer has an ATN interrupt but no CLK one, and Dreamload also wants the first block of the current
  directory, which is only a fixed track and sector on a D64. A polled approximation would compile
  and could not work, so it stays detection-only and falls back.
- **The rx/tx timing variant is plumbed from the CRC table to the loader**, because for FC3
  old-freezed it is the ONLY thing that distinguishes PAL from NTSC: two separate uploads with two
  CRCs (`0x0281` and `0xC196`), the same handler, and cadences of 14/22/30/38 with the busy signal
  restored at 46 µs against 14/24/34/44 with 52. `startFastLoader()` and `runFastLoader()` both
  carry it. GEOS and Wheels will need it for their seven variants too.
- **FC3 old-freezed is NOT the FC3 loader the signature matcher handles.** It is what an older
  cartridge uses to read a freezed file back, its file is already open on channel 0 when the `M-E`
  arrives, and DATA doubles as its busy signal — asserted means "not ready", so it is released
  before each byte and re-asserted after. Its byte is not inverted, so a set bit ASSERTS a line;
  ULoad3's is inverted and does the opposite. Getting that backwards produces a clean-looking
  transfer of complemented data.
- **Three loaders clock on something other than CLK, and getting that wrong is silent.** Nippon reads
  ATN as a protocol signal (assert = "resync"); Sam's Journey clocks its SEND on ATN transitions,
  four of them per byte; MMZak and GI Joe clock on CLK like everything else. Every one of them needs
  the ATN interrupt disabled for the duration, and ATN can only be the abort condition for the
  loaders that do not use it.
- **Sam's Journey reads the directory through `$`, not through disk structures.** sd2iec walks its
  own directory entries; nothing at the bus-handler layer can, so the loader opens `"$"`, parses the
  BASIC lines for a quoted name followed by `PRG`, and hex-decodes the two-character names the game
  uses. Entries go out one behind — each new one with marker 0, the last with marker 1 — and an
  empty directory still sends one placeholder entry, because the protocol has no way to say
  "nothing here".
- **N0SD0S never sends an end marker and must not stop on its own.** It streams 254-byte blocks and
  re-sends the last block at end of file until the computer raises CLK; the computer is the side
  that knows when the file is complete. A loop that stops at EOF hangs the load.

## Recent Changes (August 22, 2026)

### SPY and WRA/WR3 filesystems

Two new read-only filesystems, `spyFS` (`.spy`) and `wraFS` (`.wra` + `.wr3`), both registered
behind `EXTRA_DISK_FORMATS` alongside arc/g71/g81/p81. Durable rules are in the Important Notes
above; format detail is in `lib/meatloaf/AGENTS.md`.

- **Both formats were decoded from their specifications and then validated against the real corpus
  before any firmware code was written.** That is what made the implementation cheap: the layouts
  were already known-good, and both native suites went green on their first run bar one wrong
  assertion of mine (see the SPY tiling note above).
- **SPY's oracle is the checksum every directory entry carries** — a 16-bit sum without carry over
  the file's own bytes. All **67 entries across the five corpus containers** read through the stream
  and match, and they match over exactly the derived size rather than over the padded block, which
  is what pins the `(blocks - 1) * 254 + (lsu - 1)` size formula as well as the offsets.
- **WRA has no usable checksum** — the format document gives no CRC algorithm — so the suite uses
  two other oracles: clean termination inside the span the container frames, and the fact that
  Wraptor's nine-byte GEOS header duplicates two fields into the info sector 254 bytes further on
  and states a block count that reconciles with the decoded length. All **28 entries across seven
  archives** satisfy both. A third check decodes the same entry out of three independently built
  archives and compares byte for byte.
- **Termination alone is NOT sufficient, and the suite says so because it was measured.** Reversing
  the bit reader to LSB-first still terminates cleanly on every entry in the corpus — it just
  produces 176 bytes where 511 belong. Only the reconciliation catches it. The header comment in
  `test_wra_read.cpp` originally claimed termination would catch a wrong bit order; the mutation run
  disproved that and the comment was corrected rather than left flattering.
- **Both suites were mutation-checked.** Changing SPY's block size 254 → 256 fails 6 of its 9 cases;
  reversing WRA's bit order fails 5 of its 12. Worth repeating after any change to either decoder —
  a suite that cannot reach the defect it exists for is the trap the g64 and nib entries document.
- **An off-by-one over-read in WRA's name scan was found by re-reading the code, not by the tests**:
  the type byte is read out of the same buffer as the name, so a window sized to the name alone
  over-reads it by one when the terminator lands on the last byte. The corpus never reaches it
  (names are ≤ 13 bytes against a 32-byte window), which is exactly why no test caught it.
- **Builds**: `lolin-d32-pro` (feature compiled but not registered) Flash 42.4%, RAM 32.4%;
  `esp32-s3-devkitc-1` (feature registered) Flash 82.0%, RAM 30.8%. Neither overflows
  `iram0_2_seg`, and `lolin-d32-pro` is an ESP32-WROVER PSRAM board — the same small-window
  exposure class as `fujiloaf-rev0` — so the flash-window question is answered for that class.
  Native suites `test_spy_read` 9/9 and `test_wra_read` 14/14, **no skips**; full suite 308 cases,
  295 succeeded, 10 skipped (all pre-existing), 3 errored (`test_EdUrlParser`, `test_hdd_read`,
  `test_strings` — the documented baseline trio). 274 + 21 new = 295, so nothing regressed.
- **`fujiloaf-rev0` and `iec-nugget` do NOT build, for a reason unrelated to this work.**
  `lib/bus/iec/IECConfig.h` has an unbalanced preprocessor chain — line 67 closes the
  `#ifndef IECCONFIG_H` include guard early, so line 106 is `#endif without #if` and everything
  from line 83 down falls outside the guard. `iec-nugget` reports that directly; on
  `fujiloaf-rev0` it surfaces one level on, as `IEC_SUPPORT_FASTLOAD` never being defined and
  `m_buffer`/`m_bufferSize` therefore being undeclared across `IECBusHandler.cpp`. That whole
  subsystem is mid-edit (304 uncommitted lines adding AR6/Hypraload fast loaders) and was not
  touched here. Re-check both boards once it balances.
- **NOT hardware-tested, and currently not reachable on the board this repo is usually tested with.**
  `EXTRA_DISK_FORMATS` is set only for `esp32-s3-devkitc-1`, while every hardware verification in
  this file was done on `lolin-d32-pro` — so exercising either format on real hardware means using
  the S3, or adding the flag to another board and checking it still links. Nothing has been driven
  from a real C64 or from the device console; the whole of the evidence above is the native suites
  plus the corpus. The `MFile` half (`rewindDirectory`/`getNextFileInDir`) is not natively testable
  at all, since `MFSOwner::File()` aborts under the stubs — the same limitation the M2I, HDD and
  CSM suites carry.
- **The one non-GEOS Wraptor sample that exists anywhere is the format document's own worked
  example, and it is now a fixture.** The corpus is 100% GEOS, so nothing in it exercises a plain
  file — and "a plain file carries no nine-byte header", which is what the serve-verbatim decision
  rests on, had no test behind it. That 128-byte dump decodes to 80 bytes of real C64 BASIC
  (`$0801`, link to `$0823`, `LOAD "POOYAN.LOADER",8,1`) with the load address at offset 0 and no
  header, terminating exactly at its CRC. It also re-establishes the bit order independently of the
  GEOS corpus: a BASIC link pointer that walks correctly cannot come out of a decoder reading its
  bits the other way round.
- **The buffered signature scan's chunk-boundary carry has its own fixture**, because no corpus
  archive happens to put a signature across a 1024-byte boundary and the carry would otherwise be
  untested.
- **GEOS files are not reconstructed, deliberately.** A `.wr3` entry reads back as Wraptor's nine
  bytes plus the GEOS info sector plus the file's data, which is the honest content and consistent
  with how a VLIR file already reads out of a D64. Emitting CVT would make `wra.cpp` the only place
  in the tree that understands GEOS file structure, and there is no known-good CVT for these entries
  to verify it against.

## Recent Changes (August 19-20, 2026)

### Console file channels, ESC cancel, and the block/direct-access commands

`open`/`read`/`write`/`close`/`channels` drive the selected device's FILE channels the way a C64
does, so a read or a write inside any mounted media can be exercised without a Commodore attached —
the channel number IS the secondary address. That then made the block commands reachable and worth
finishing: `B-R`/`B-W`, `U1`/`U2`, `B-P`, the new `F-P`, and `"#"` direct access. Durable rules are
in the Important Notes above; design spec for the console half in
`docs/superpowers/specs/2026-08-19-console-file-io-design.md`.

**The command set, since three of these changed meaning during the work:** `F-P` is the absolute
seek (any offset in a file or container). `B-P` is the pointer within the block `B-R`/`U1` selected.
`"#"` opens a one-block window that `F-P` widens to the whole container and `B-R`/`U1` narrow again.

- **Hardware-verified on lolin-d32-pro**, console over serial and over TCP:
  - `open 0 $` + `read 0` inside `zetawingii.d64` returns the directory as a PRG — `01 08`, disk
    header `"MEGA ZETA WING 2" -LXT-`, 1007 bytes, exactly what `LOAD"$",8` gets.
  - `open 0 zw2set.dat` + `read 0` returns 94 bytes **byte-for-byte identical to `hex zw2set.dat`**,
    so the channel path and the MFile path agree. Note the directory says 1 block and `seekPath()`
    reports 254; the chain end fires at 94 — the documented over-estimate, not a truncation.
  - `open 2 consolewrite.seq,s,w` + `write` + `close` + `hex` round-trips 42 bytes including an
    embedded `0x0D0x00`.
  - **Writing INSIDE a disk image**, which is the capability the feature exists for:
    `open 2 scratch,s,w` + `write` + `close` in `blueangels-xiphoid.d64` logs
    `beginFileWrite(): Creating [scratch] first block track[10] sector[0]` and
    `finalizeFileWrite(): Created [scratch] start[10/0] blocks[1] entry at [18/7] slot[6]`;
    reopening `,s,r` reads the 24 bytes back exactly. `write 15 s0:scratch` then answers
    `01,FILES SCRATCHED,01,00` and **the container is still 174848 bytes on SD** — the check that
    matters, because `getSourceStream()` opening the container `out` instead of `in|out` would
    truncate the image rather than fail.
  - Channel 15: `read 15` answers `00, OK,00,00` and `write 15 i0:` answers
    `73,MEATLOAF CBM 20260819.22` — the status and the DOS banner a C64 gets.
  - **Direct access, cross-validated against the image's own structures rather than against itself.**
    On a `"#"` channel over `goonies.d64`, seeking to 91392 (17 tracks x 21 sectors x 256) reads
    `12 01 41 00 15 FF FF 1F` — the D64 BAM — and 91648 reads track 18 sector 1,
    `12 04 82 11 00 "THE GOONIES+"` ending `9B 00` = 155 blocks; 155 x 254 = 39370, the size
    `seekPath()` reports for that same file opened normally. Two independent paths agreeing.
  - **Block windows**: `open 2 "#"` gives SIZE 256 POS 0 and `read` returns exactly 256 bytes;
    `U1 2 0 18 1` SIZE 256 POS 0 reads the whole directory sector; `B-R 2 0 18 1` SIZE **18** POS 1
    reads exactly 18 bytes — the count byte `$12` — starting `04 82 11 00 "THE GOONIES+"`;
    `B-P 2 5` POS 5 reads `"THE GOON"`, block byte 5, counted from the block base and not from
    B-R's byte-1 start.
  - **The mode switch, both ways**: `F-P 2 91648` leaves block mode (SIZE 174848, POS 91648
    absolute) and `read 2 300` returns 300 bytes ACROSS the block boundary, where the same read in
    block mode is capped at 18; `B-R` then puts it straight back to SIZE 18 POS 1.
  - **On a FILE channel**: `B-P` answers `31,INVALID COMMAND`, while `F-P 3 254` seeks absolutely
    and reads `59 1A 4A 16 09 BF 90 A9` — matching the linear dump at that offset. Seeking to 0
    repeats the first bytes exactly, and 254 and 508 match byte for byte at both block boundaries,
    which is where a wrong `data_per_block` or a re-read link would show.
  - Block-command errors: bad track and bad sector both answer `66,ILLEGAL TRACK OR SECTOR`
    carrying the offending track/sector; an unopened channel `61,FILE NOT OPEN`; a write command on
    a read-only channel `26,WRITE PROTECT`.
  - **`U2` writes**, verified non-destructively: `DE AD BE EF 01 02 ... 0D` written to track 1
    sector 0 of `blueangels-xiphoid.d64`, read back byte-exact, then the saved original written
    back and re-verified.
  - `channels` tracks the reader: `read 2 256` then `read 2 100` inside `goonies.d64` gives
    POS 0 → 256 → 356 against SIZE 39370; a write channel gives 10 → 20 as the bytes go in; a
    directory channel gives 0 → 64 with SIZE `-`. Two channels list side by side.
  - Error paths: a missing name answers `62,FILE NOT FOUND` on open and the command exits non-zero;
    reading an unopened channel answers `61,FILE NOT OPEN`.
  - ESC cancel on both transports: serial `read` stopped at 5120 bytes of 149486 (20 x 256, on the
    poll boundary) and `read 0 16` afterwards resumed at `pos[5120]`, so a cancelled read leaves its
    channel open and positioned; `cat` stopped at 21307 of 153701. Over TCP the same `cat` cancelled
    and returned to a prompt, and a **control run with no ESC did not cancel** — which is what makes
    it evidence rather than a coincidence.
  - **Double-opening a channel does not leak**: `iecDrive::open()` closes an occupied channel first
    (`drive.cpp:947`), so 20 opens with one close left internal free and largest-block bit-identical
    at 24 KB / 15860. Worth knowing because the console reaches this in a way the bus never did.
  - Noted, not fixed: every `open` calls `set_cwd()`, which persists `devices.json` — a LittleFS
    write per open. Pre-existing to `open()`, but it makes scripting hundreds of them expensive.
  - Also noted at the time (fixed 2026-11-25): `cp` refused to copy a `.d64` (it resolves as a directory), so there is
    no way to make a scratch image from the console.
- **`CONSOLE_MAX_CMDLINE_ARGS` was 8 and silently truncated every command line** — see the Important
  Notes entry. Found by `write` losing the tail of a sentence with an OK status.
- **`dos_read_loop`/`dos_write_loop` take FORWARDING references.** Taking the callables by value
  compiles and runs, and silently accumulates into a copy the caller never sees — the sink reported
  zero bytes while the return value was right. The native suite caught it on the first run; nothing
  about the firmware behaviour would have.
- **A `case` without a `break` in `executeData()`'s switch reaches `I` and resets the drive.** `case
  'F'` was added without one, so any unmatched `F-*` reinitialised the device. The switch is long
  enough that the fall-through is invisible at the point of editing.
- **The `_size` cap added to `MMediaStream::read()`'s raw-container branch reaches every reader of
  that path**, not just direct access — image copying included. It is the correct bound (the file
  branch already had it, and `_size` is now set for that view), but it is the one change here that
  is not confined to the new commands. The full native suite passing is the evidence.
- **Native suite**: `test/native/test_console_dos/` (21 cases) covers `encodeDosCommand` and both
  transfer loops. Full suite 274 passed, 10 skipped; `test_EdUrlParser`, `test_hdd_read` and
  `test_strings` error identically at baseline.
- **Not covered.** The C64-side path: every one of these commands reaches the same `iecDrive` entry
  points the bus does, but nothing here was driven from a real Commodore. And nothing below the
  console — channels, block commands, `B-P`/`F-P`, direct access, `D64MStream::seek()` — has a
  native regression test, because `lib/console` and `lib/device` are not compiled in that
  environment; all of it is hardware-verified only, so a refactor has no net under it.

### Debug-loop note

- **The serial capture daemon dies on a binary `cat`.** `cat` of a `.prg` writes raw bytes to the
  daemon's stdout, which on Windows is cp1252 and raises `UnicodeEncodeError`; the daemon logs
  "Unexpected error ... Retrying" and reconnects, losing the tail of the run. Use `hex` for binary,
  or a text file, when testing through the skill. Tooling bug, not firmware.

## Recent Changes (August 18, 2026)

### FTP over a board with no PSRAM: listings, file reads, and four memory defects

Reported as `cd` into an FTP directory rebooting the board, then `ls` taking 11-13 s, then a file
read failing outright. All on `esp32-wroom32` — 4 MB flash, **no PSRAM**, `MIN_CONFIG` plus console,
now also carrying FTP/FSP/TNFS. The durable rules are in the Important Notes above; what follows is
what the work touched and how each conclusion was reached, because several of the obvious readings
were wrong.

- **`is_dir()` downloaded the whole directory to answer a yes/no.** It ran `LIST` and compared the
  first entry's name against the path. Now one `CWD`: the server accepts it only for a directory and
  answers 550 for a file or a missing path, which are both "not a directory" here. That also
  replaced a fragile basename-matching heuristic. Every path `fnFTP` is given is absolute (checked
  across `fnFsFTP.cpp` and `lib/meatloaf/network/ftp.cpp`), so leaving the server's working
  directory where `CWD` put it changes nothing.
- **The listing streams.** `open_directory()` now returns after the 150 and `next_directory_line()`
  pulls bytes on demand, holding only a partial-line remainder; `close_directory()` ends a listing a
  caller abandons. `exists()` reads one entry and stops, so it must call it, and `ensure_connected()`
  closes any stray listing before anything else runs — without that a later `RETR` reads the wrong
  response off the control channel.
- **The 11-13 s `ls` was measured, not guessed, and the measurement is what found it.** Temporary
  probes gave `data port 95 ms, LIST+150 51 ms, end of listing 1 ms, closing response 10396 ms` —
  identical to the millisecond across runs, which is a timeout rather than server jitter, and
  pointed straight at the unclosed socket. Every other phase was already fast, which ruled out DNS,
  EPSV and the streaming loop in one line. After the fix: 95-101 ms typical, one run at 1945 ms
  (genuine server variance now — it varies, where the bug was constant).
- **The file-read failure took four attempts to reach, and the first three were the wrong layer.**
  A 4 KB copy buffer in `cache_file()` failed to allocate, so it now halves until something fits;
  that changed nothing. `updateFIFO()`'s unbounded slurp was aborting in `operator new`; bounding it
  changed nothing on its own. Capping `TCP_WND` stopped the board resetting but the read still
  failed. Only then did the diagnostic print the number that mattered —
  `want 2048, had 0, free8 5960 largest8 1972` — and the fix that actually worked was removing the
  whole-file cache from the path.
- **Both the `heap_caps_realloc` fallback and the streaming handler were needed.** The PSRAM-only
  allocation made `FileHandlerMem` fail on every non-PSRAM board unconditionally; fixing it let the
  transfer start, at which point the 8 KB it wanted was simply not there. The cache had to go.
- **Verified on hardware**: `hex Zauberland.prg` (7298 bytes) returns exactly 7298 bytes ending at
  `0x1C82`, starting `01 08 10 08 C4 07 9E 32 30 36 36` — load address `$0801`, `SYS 2066`, a valid
  PRG — with the `226` consumed cleanly and heap steady at 21 KB free / 8180 largest across repeated
  reads. `hex Tomb.readme` (492 bytes) likewise, and its trailing ~10 s stall is what produced the
  third instance of the close-our-end rule.
- **Two defects found by reading code around the ones being fixed**: `dir_open`'s hidden-file skip
  was `if (filename[0] == '.') continue;` with the `read_directory()` call at the BOTTOM of the
  loop, so any dotfile re-tested the same entry forever — it hangs the board on any FTP directory
  containing one, and zimmers has `.message` files. And `readEntry()`'s inverted `dir_open` test,
  above. Neither was part of the reported problem.
- **Not done, deliberately**: `FileCache` still spills only to SD, so a `#cache=sd` request on a
  board without an SD card still has nowhere to go. Streaming made that moot for reads; a write path
  would need it.

### Debug-loop notes (`.claude/skills/commodore64-debugging`)

- **Stop the serial capture when a session ends** — it holds the port, and on Windows that is
  exclusive, so it blocks both the user's own monitor and the next `esptool` run
  (`Could not open COM7, the port is busy`). The Windows flash sequence is therefore **stop capture,
  flash, start capture**. Documented in `SKILL.md` as its own step.
- **`pio` is not on PATH** — the skill's `build --flash` fails with `FileNotFoundError`; use
  `~/.platformio/penv/Scripts/pio.exe` directly. Already noted for builds generally; it applies to
  the skill's scripts too.
- **The console REPL eats the first byte after boot** (it is dormant in `fgetc()` until then), so a
  throwaway `send ""` is needed before the first real command or it arrives with its first character
  missing — `cd ftp://...` becomes `d ftp://...`, "Unrecognized command".
- **Decode a backtrace against the ELF that produced it, immediately.** Two crashes here were
  decoded a build too late and pointed at the wrong line; the second had to be reproduced just to
  read it. `xtensa-esp32-elf-addr2line -pfiaC -e .pio/build/<env>/firmware.elf <addrs>`.
- **A build-flag or sdkconfig change invalidates the whole tree** — ~9.5 minutes for this board
  against ~2 for a source-only change. Adding a new source file does the same, per the CMake source
  glob. On Windows the invalidation can also leave the tree wedged with
  `CMake Error: Permission denied` writing `CMakeCXXCompiler.cmake.tmp`; `rm -rf .pio/build/<env>`
  and rebuild.

## Recent Changes (August 17, 2026)

### -lh1- (LHarc 1.x) support in libarchive's lha reader

`hex menu` inside `/sd/content/archive/lzh/games.lzh` answered
`Unsupported lzh compression method -lh1-` while the listing was perfect — sizes and names come
out of the entry headers, so only reading was affected. libarchive supports `-lh0-` (stored),
`-lh5-`, `-lh6-` and `-lh7-`; `-lh1-` is LHarc 1.x's method and shares nothing with them above the
LZSS layer. All three `.lzh` samples in `.data/media/archive/lzh/` are `-lh1-`; the six `.lha` ones are
`-lh5-`/`-lh0-`.

What `-lh1-` is, and what that cost: a 4 KiB LZSS window whose literal/length alphabet (314 symbols:
256 literals plus lengths 3-60) is coded with an **adaptive** Huffman tree that both sides mutate
after every symbol, and whose match positions come from a **fixed** table rather than one sent in
the stream. So there are no blocks, no transmitted code lengths and no end marker. Ported from
`dhuf.c`/`shuf.c` of *LHa for UNIX* (`start_c_dyn`, `swap_inc`, `reconst`, `update_c`, `ready_made`)
as a resumable state machine — the existing decoder is fed input in chunks, and an adaptive code has
no length bound the way a table-driven one does, so the tree walk consumes **one bit at a time** and
suspends on the node it reached (`ST_LH1_TREE`, `dyn->walk`) instead of asking for a fixed number of
bits up front. Everything from the match copy onward is the shared `ST_COPY_DATA` path, reached by
making the state a finished match returns to a variable (`ds->literal_state`).

- **`ready_made(0)`'s code lengths are 3-8 with a Kraft sum of exactly 1**, so one 8-bit lookahead
  always resolves a position symbol and no tree walk is needed for positions. It is expanded into
  the 256-entry lookahead table it is only ever used through.
- **The tree state is ~8 KB and is allocated only for `-lh1-`** (`struct lzh_dyn`, heap, so PSRAM on
  a PSRAM board). `struct lzh_dec` is allocated per stream and every other method leaves `dyn` NULL.
  The position-tree arrays are deliberately absent: only `-lh2-` (still unsupported) codes positions
  adaptively.
- **Verified by the archives' own CRCs.** Every entry carries a CRC-16 of its *decompressed* bytes,
  written by the original compressor, and the reader checks it at end of entry — so decoding a real
  archive is a bit-exactness test. `test_archive_extract` gained 5 cases: 100 entries across
  `games.lzh` (25), `Taboo.lzh` (4) and `Tomb.lzh` (71) all decode to exactly their declared size
  with no CRC error, a listing walk and a decoding walk agree entry for entry, a forged short
  `origsize` still leaves the walk aligned, and a forged `-lh2-` is still refused. Full native suite
  262 cases, 243 pass, 16 skip; `test_EdUrlParser`, `test_strings` and `test_hdd_read` error
  identically at baseline.
- **`-lh5-` decode coverage was added at the same time, and is not optional.** The edits above touch
  code every method runs through — the window pre-fill, `ds->literal_state`, the EOF accounting —
  and nothing in the suite decoded through the lha reader at all (the zip cases skip without their
  sample; the gz cases go through gzip). `test_lh5_entries_still_decode_and_pass_their_crc` walks
  the `.lha` samples twice, listing then decoding, and checks every entry against its CRC.
  `rasm.lha` is the one that matters: 135 entries including one of 851804 bytes, which flushes the
  128 KiB window six times.
- **`reconst()` is NOT exercised by the corpus** — verified with a temporary probe: it never fires.
  It runs when the tree root's frequency reaches `0x8000`, i.e. after ~32450 symbols in ONE entry,
  and the largest `-lh1-` entry available is 41343 bytes (the tree resets per entry, so many small
  entries never accumulate). A mis-port there would surface as a CRC failure, not a crash — every
  index in it is structurally bounded. Finding a large `-lh1-` entry, or diffing the port against
  `dhuf.c` step by step over a synthetic symbol stream, is what would close it.
- **The window flush/suspend paths were covered by shrinking the window, not by a big sample.**
  `ds->w_size` is expanded to 128 KiB purely for decode speed, so setting it to twice the real
  window (8 KiB for `-lh1-`) makes every entry over 8 KiB cross the boundary repeatedly. The whole
  corpus still decodes CRC-clean that way, which is what exercises `-lh1-`'s literal flush, the
  mid-copy suspension returning through `ds->literal_state`, and an EOF with a partial window. Worth
  repeating as a one-off after any change to that path.
- **`mce.lha` exposed a second, older defect — see the Amiga bidder entry below.** It could not be
  read at all, and that predated `-lh1-` support.
- **Hardware-verified on lolin-d32-pro** (console over serial; the C64 LOAD path is still untested).
  The method: dump an entry with `hex`, parse the dump back out of the serial log, CRC-16 it and
  compare against the CRC the compressor stored in that entry's header — the same oracle the native
  suite uses, run end to end through the device.
  - `games.lzh/menu` 895 bytes CRC `0xc193`, `Taboo.lzh/readme` 377 bytes CRC `0x573d`,
    `Tomb.lzh/tiamat's tomb` 17214 bytes CRC `0x2120` — all three `-lh1-` archives, all exact.
  - `unzipx /sd/content/archive/lzh/games.lzh` walked all 25 entries and wrote 24 (163312 bytes)
    with no decode or CRC error. The one that did not write is a **filename** failure, not a decode
    one: its name holds PETSCII graphics characters the filesystem cannot represent.
  - This is the run the alignment rule above protects, and it is why it is worth doing over
    `hex menu`: it reads each entry to its end and then continues to the next header.

**The feature cost 2071 bytes of flash text and `lolin-d32-pro` had 1086 bytes of `iram0_2_seg`
headroom**, so it overflowed by 985. Two levers made it *worse*, both worth not retrying:
`#pragma GCC optimize("Oz")` on the file (985 → 1013, the same inversion the ARC work saw with
`-Os`) and `__attribute__((noinline))` on the tree helpers (985 → 1001; everything in the decode
path is inlined into `archive_read_format_lha_read_data`, 5472 bytes at baseline). The space came
from narrowing the `format_all` fallback instead — see the Important Notes entry. Both boards build
*smaller* than before: `lolin-d32-pro` Flash 42.5% → 42.2%, `esp32-s3-devkitc-1` 82.0% → 81.5%.
Note PlatformIO's `build_flags` do **not** reach `components/` compiles (checked in `build.ninja`:
no `EXTRA_DISK_FORMATS`, no `PINMAP_*`), so a per-board gate inside libarchive would need CMake or
sdkconfig plumbing — which is why the budget was solved rather than the feature gated.

### Amiga level-1 headers are no longer rejected by the lha bidder

Found while adding the `-lh5-` coverage above: `mce.lha` could not be read at all — libarchive
declined it outright, "Unrecognized archive format", zero entries listed, and this predated `-lh1-`
support. `lha_check_header_format()` required `H_ATTR_OFFSET == 0x20` for header levels 1-3. That
byte is the **MS-DOS** attribute; Amiga LhA writes AmigaOS protection bits there (`0x02` in this
archive), so every Amiga level-1 archive failed the bid before a single entry was read. Level 0 was
already accepted with no such check at all.

The test is now `0x20` **or** a self-consistent level-1 header
(`lha_level1_header_is_plausible()`): the header must be long enough for its own fixed part plus its
name, with a name length `lha_read_file_header_1()` would accept. Only the first `H_SIZE` (22) bytes
may be read there — that is all the bidder and the SFX scan guarantee — which is why the check is
structural rather than a checksum over the whole header. Two things make relaxing it safe: nothing
downstream reads the attribute byte (`lha->dos_attr` comes from extended headers only), and
`lha_read_file_header_1()` verifies the header checksum, so a false positive fails the read instead
of fabricating entries. **Levels 2 and 3 keep the `0x20` requirement** — their first 22 bytes carry
no name length to check against, and no failing sample exists.

Verified: `mce.lha` now lists and decodes all **997** entries, each to its declared size with its
CRC-16 accepted — 3.4 MB, level-1 headers with extended headers, `-lh5-`. The entry count is
asserted in the test, so it cannot pass by finding the first few and stopping.

**Hardware-verified too, and doing so found a second defect this fix exposed.** On the device,
`hex mce.lha/MCE.info` re-opened the archive about once a second and never returned. Cause: entry 66
of the 997 is an empty file, and `seekEntry()`'s size probe re-reads from the first entry, which
restarts the name walk — see the Important Notes entry on the probe. That bug is older than any of
this work; it was simply unreachable while no Amiga archive could be opened, and every `.lzh`
sample happens to have no empty entry. With the probe gated, `MCE.info` decodes in ONE archive open
(4886 bytes, CRC `0xb122`) and `game1` — entry 67, immediately past the empty one — decodes too
(1564 bytes, CRC `0x9e25`).

### ArcDecoder overflowed the console_exec stack

`hex boot` on `/sd/content/archive/arc/WARGAMES.ARC` rebooted the board (`7aa47c20`).
`ARCMStream::extractEntry()` declared `ArcDecoder d;` as a local — ~14.4 KB of LZW and Huffman
tables in a 16 KB task stack, under `mfilebuf` / `getSourceStream` / `fread`. Now heap-allocated.
The durable rule is in Important Notes above; two things worth keeping here:

- **The first dump pointed hard at the wrong subsystem.** It was a `LoadProhibited` inside newlib's
  `memcpy` from `_fread_r`, `EXCVADDR` exactly 0 and the length equal to the full request — i.e. the
  `FILE` claimed the bytes buffered while its buffer pointer was NULL, which newlib's own code
  cannot produce. That is a genuinely compelling case for heap corruption, and it was wrong. What
  settled it was reproducing on hardware and reading the panic line, which says
  `A stack overflow in task console_exec has been detected` in as many words. A probe was added to
  `FlashMStream::read` to catch the "corrupt FILE" and **never fired** — that negative result is
  what redirected the search.
- **`ls` was never implicated.** The listing reads sizes out of the entry headers and constructs no
  decoder, which is why listing worked and the first read crashed; and the crash reproduces with no
  `ls` at all. The native suite passes because a host stack is megabytes.

Hardware-verified on lolin-d32-pro across three archives and every compression mode present
(`WARGAMES.ARC` boot/guerilla warfare/war games/sam, `zos.arc`, `pcpfonts.arc`), each extracting to
exactly the size its directory entry declares with no checksum errors; `console_exec` high-water
went from overflow to 12684 bytes free. `test_arc_read` still 6/6.

### Names are UTF-8 internally; PETSCII only at the IEC boundary

Meatloaf stored container entry names as raw PETSCII and left each consumer to convert. The flag
declaring that, `isPETSCII`, is a property of the CONTAINER — but `ls` read it off the ENTRY, and
entries are built by `MFSOwner::File(entryUrl)`, so their class is chosen by extension-sniffing
their own name. `GAME` inside a D64 resolved to a `D64MFile` (flag set) while `GAME.PRG` resolved to
a `PRGMFile` (flag clear), so half of one listing came out converted and half raw. The comment at
`ark.cpp:207` documents the same bug patched by accident in a different format.

Inverted rather than patching the read, in four commits (`aaea3c30`, `5ac4b3e1`, `728eec91`,
`8184006f`). The durable rules are in the Important Notes above; what follows is what the work
touched and what it is worth.

- **The lookup side already assumed UTF-8 in.** d64, ark, lbr, lnx, arc, t64, m2i and tap all
  `toUTF8()` the stored name before comparing; hdd does the mirror with `toPETSCII2()` on the
  incoming one. The LISTING side was the outlier. That is what made the inversion the cheap
  direction — 14 producers gained one conversion each, in the right place.
- **`isPETSCII` is renamed `isCBM`** across 15 files. It no longer describes an encoding.
- **Every `media_header`/`media_id` producer** now yields UTF-8, and the literals are lowercase.
  This part is inherently global — `drive.cpp` converts the header line in one place — so it all
  landed in the first commit even for formats whose entry names came later.
- **`MFile::getSourceStream()`'s browsable branch also converted** the name `seekNextEntry()`
  returned; with the tape formats converting at source that became a double conversion. **The CSM
  suite is the only reason this was not shipped** — its `loadByName()` helper mirrors that branch
  deliberately rather than taking a shortcut, so it failed the moment the producer changed. Test
  helpers that duplicate a production path earn their keep exactly here.
- **`test_csm_read`'s expectations pinned the old internal representation** and were updated: the
  synthesized images still hold uppercase PETSCII, which now decodes to lowercase UTF-8. Its `q()`
  query helper already converted the way the drive does and needed no change.
- **Not converted, deliberately**: the status channel, `exec`, fuji and network paths, which convert
  at their own edges; and `EFCRTMFile::getNextFileInDir()`, which is declared in `easyfs.h` with no
  definition anywhere, so EasyFS has no working listing to convert.
- **(Since 2026-11-29 all NFO lines, `[DIR]` included, appear only with `settings.directory.nfo_header` on.) The `[DIR]` extra-INFO line is FIXED as a side effect, and a hardware comparison will show it
  changing.** `iecChannelHandlerDir`'s constructor already ran `toPETSCII2` over all six values it
  composes those lines from (`drive.cpp:446-451`), `inImage = m_dir->pathInStream` among them. That
  was a DOUBLE conversion while `pathInStream` held raw PETSCII — raw PETSCII read as UTF-8 maps
  into the shifted `$C1-$DA` range, i.e. graphics characters — so a subdirectory listing inside a
  container announced itself in garbage. Now `pathInStream` is UTF-8 and the conversion is the only
  one. The line's TITLES (`"NFO ["`, `"PATH"`, `"IMAGE"`, `"DIR"`) are raw uppercase ASCII and stay
  that way: they are never converted, and raw uppercase ASCII already IS unshifted PETSCII capitals.
  Every one of those six values is UTF-8 by construction — `media_archive`/`media_image` are only
  ever assigned from an MFile `name` or propagated from `sourceFile`, never from raw media bytes.

Builds on `lolin-d32-pro` (Flash 42.5%) and `esp32-s3-devkitc-1` (Flash 82.0%). Full native suite
17 pass; `test_EdUrlParser`, `test_strings` and `test_hdd_read` error identically at baseline
(verified by stashing). **None of it is hardware-tested** — the console `ls` path and the whole C64
listing path need a real device, and `lib/console` is not compiled natively.

### ARC/SDA archives, NIB/NB2/NBZ, G71, G81, P81 and G64 read fixes

New read-only filesystem `arcFS` (`lib/meatloaf/media/archive/arc.h/.cpp`) for `.arc` and `.sda`,
ported from cbmconvert 2.1.2's `unarc.c`. ARC is six formats in one — stored, run-length packed,
Huffman squeezed, LZW crunched, squeezed+packed, and crunched-in-one-pass with its size and
checksum at the END of the stream — and run-length decoding layers on top of the byte producer for
all but two of them. The directory walk never touches compressed data (the next header is exactly
`blocks * 254` bytes on), and only `seekPath()` decompresses, doing the whole entry at once into
RAM. `test/native/test_arc_read/` verifies 84 entries across 9 real archives plus an SDA against
the checksum each entry carries over its DECOMPRESSED bytes; two entries in one archive are
genuinely damaged and are named in the test rather than waved through.

**`EXTRA_DISK_FORMATS` gates the newer formats.** `.arc`, `.g71`, `.g81` and `.p81` together put a
plain ESP32 about 5 KB over its ~3.3 MB `iram0_2_seg` flash-text window, so they are compiled but
only registered when that flag is defined — set for `esp32-s3-devkitc-1`, not for `lolin-d32-pro`.
`.p64`, `.nib`/`.nb2`/`.nbz` and `.g64` are always registered. Note `#pragma GCC optimize("Os")`
made the segment BIGGER here and is not the lever it is for the C components; see
`lib/meatloaf/AGENTS.md`.

### NIB/NB2/NBZ, G71, G81, P81 and G64 read fixes

`nib.cpp` was a near-copy of the old `g64.cpp` and had every defect that one did — including
`readContainer()` indexing its sector buffer by `_position` — plus an unbounded track-table search
and a sector scan that read a header before finding any sync. All fixed, the per-sector `printf`s
removed, and the sync scan moved off the container (it read ONE BYTE AT A TIME, which over a network
is thousands of range requests per sector) into a cached track buffer. `.nb2` and `.nbz` were
already routed to it by `handles()` but read as plain `.nib`; both are now supported, identified by
CONTENT rather than extension — a `.nb2`'s per-track stride is derived from the file length so no
format knowledge is needed, and a real `.nbz` (signature one byte in, behind a leading `$05`, with variable-length
compressed tracks) is recognised and refused, since its per-track compression is not
implemented; a gzip-compressed `.nib` is inflated and read. `test/native/test_nib_read/` covers it in 11 cases; reverting the
`readContainer()` fix fails 6 of the 12.

### G71, G81, P81 (1581 flux images) and G64 read fixes

Three new read-only filesystems. `g71FS` (`lib/meatloaf/media/disk/g71.h`) is a `.g64` with a
different signature and a 1571's geometry — nothing else differs, because a 1571 in double-sided
mode is two 1541 surfaces written by the same logic, and track numbering is flat (track N at half
track N*2 for all 70 tracks, confirmed from VICE's own reader rather than assumed).

`g81FS` (`media/disk/g81.h/.cpp`) and `p81FS` (`media/disk/p81.h/.cpp`) are both 1581 images and
both MFM, arriving at the same cell bitstream by different routes — `.g81` reads it out of the
container, `.p81` decodes it from flux pulses inherited from `P64MStream`. The shared half is
`media/disk/mfm.h/.cpp` (sync search, clock/data de-interleave, address marks, CRC-16); the 1581
logical-to-physical mapping is deliberately kept out of it, since each container has its own head
order.

**Verification differs sharply between them, and the difference matters.** `test_p81_read` (10
cases) runs against a REAL 1581 flux image, `.data/media/disk/p81/td1581.p81` — exact disk header and
name, both heads of the directory track, a sweep of all 80 cylinders x 40 blocks with the CRC
checked on every one, and every file's block chain walked to exactly the block count its directory
entry claims. `test_g71_read` (6) and `test_g81_read` (8) run against generated fixtures, since no
`.g71` or `.g81` exists anywhere. **G81's container layout is therefore unverified**: no real image,
no VICE support, no reference implementation - only a four-line note in the header comment, which
the fixture generator and the decoder both encode the same reading of. See `lib/meatloaf/AGENTS.md`
for exactly which claims that does and does not cover. The MFM layer underneath is not in that
caveat, being validated by the P81 suite against real media.

All five suites pass — `test_g64_read` 6, `test_g71_read` 6, `test_g81_read` 8, `test_p64_read` 13,
`test_p81_read` 10 — and the firmware builds on `lolin-d32-pro` (Flash 42.5%) and
`esp32-s3-devkitc-1`. **None of the three new filesystems has been hardware-tested.**

Also fixed in `g64.cpp`/`g64.h`, which `.g71` inherits: `readContainer()` returned memory past the
end of its
sector buffer for any file longer than one block (it indexed by `_position`, the position in the
FILE, instead of an offset within the decoded sector); `seekSector()` spun forever on a sector that
is not on the track, on the IEC task; and `readSector()` returned success when the data block id was
wrong, serving the previous sector's bytes. The unconditional `printf`/`util_dump_bytes` on every
sector read are gone, and the header checksum — computed and discarded before — is now checked.
New `test/native/test_g64_read/` (6 cases) covers all of it against a fixture generated from a real
`.d64` by its `host/make_g64.py`, since no `.g64` exists in `.data/media`; reverting the first fix
fails 4 of the 6. See `lib/meatloaf/AGENTS.md` for which test reaches which defect — most of them
cannot reach the first one. `readHeader()` also read the container header from wherever the stream
was left AFTER delegating to `D64MStream::readHeader()` rather than from offset 0, so the values it
logged were never the header's; it now reads and validates the signature first, which is what lets
`.g71` be told from `.g64`.

## Recent Changes (August 16, 2026)

### P64 flux-level disk images

New read-only filesystem `p64FS` (`lib/meatloaf/media/disk/p64.h/.cpp`) for `.p64`, built on
`D64MStream` the way `g64` is. A P64 stores magnetic flux transitions rather than sectors, so a
CBM block costs three decodes — range-coded chunk → pulses → GCR bitstream → sector — and the
GCR it produces is not byte-aligned, which is the one substantial difference from G64. Durable
rules are in the Important Notes entry below and, in full, in `lib/meatloaf/AGENTS.md`.

Verified by `test/native/test_p64_read/` (13 cases, all passing) against the real images in
`.data/media/p64`: a blank disk's BAM free count and bitmap for all 35 tracks across all four speed
zones, Wheels 4.4a's exact disk name, id, eight directory entries and two file block chains, and a
sweep of all 683 sectors of a full disk with header and data checksum checked on every one.
Builds clean on `lolin-d32-pro` (Flash 42.4%) and `esp32-s3-devkitc-1` (Flash 81.6%).

**Hardware-verified on a lolin-d32-pro** (console `ls` and `cp` against images on SD): directory
listing and file extraction both work through the `P64MFile` / ImageBroker path, and a listing
completes in well under two seconds. Not yet driven from a real C64 over IEC.

**The rotation seam was found by that hardware run.** Three sectors of an 87-block file came back
with bad data checksums — reproduced natively afterwards, root-caused to sectors straddling the
image's single-rotation boundary, and fixed by decoding an overlap of the next revolution. See the
Important Notes entry below. The regression test that pins it (`test_every_sector_of_every_track_decodes`)
is the sweep mentioned above; every earlier test passed with those sectors already wrong.

Two IDE64 CFS (`.hdd`) read bugs, both found from one report — `LOAD"*"` returning
a directory listing — and both hardware-verified on a fujiloaf-rev0 against real
images on SD.

- **Every byte of every file inside a `.hdd` was transposed** (`media/hd/hdd.h/.cpp`): CFS stores file data as four interleaved 128-byte columns per sector and `readFile()` read it linearly. New `loadDataSector()` reads and caches the whole sector (a sector must be read entire even for a few bytes) and `readFile()` de-interleaves out of it. See the Important Notes entry above for the layout, why only file data is affected, and the three independent confirmations — do not undo it. Symptom to recognise: correct file SIZE and correct transfer, content garbage; a PRG that LOADs and LISTs empty, a text file that comes back as readable fragments at stride 4.
- **The tree walk was NOT at fault and should not be suspected first.** Instrumenting `dataSectorForPos()`/`readFile()` showed a 939-byte file resolving to exactly two data pointers with consecutive LBAs and contiguous 512-byte reads at the right offsets — right sectors, right offsets, wrong byte order. That trace is what turned a wide search into a one-line permutation; add it back temporarily if a CFS read ever looks wrong again.
- **The `S`cratch command threw away its PATH** (`iecDrive::executeData()`): it kept only `command.substr(colon_position + 1)`, so `S/TEMPORARY/:*` matched the pattern against the CURRENT directory — C64 OS clearing its temp directory instead matched `os/BOOTER`. Nothing was lost only because `MFile::remove()` refuses an entry with a non-empty `pathInStream`; on a writable image it would have deleted the wrong files. Now the part between the command letter and the colon is resolved as a directory (`m_cwd->cd(dirPath)`), with the same CBM conventions as `open()`: a `0` drive prefix is dropped, one leading `/` descends from the current directory, `//` starts at the image root. Note `S` IS a command and this is not a truncated filename: `IFD_EXEC` is set only when `m_channel == 15` (`IECFileDevice.cpp:510`), and the logged length matches the string exactly.
- **CFS free blocks come from the usage bitmaps** (`HDDMStream::countFreeBlocks()`): a partition is laid out in repeating groups of 4096 sectors — a bitmap sector, its backup, then 4094 data sectors — and one bitmap sector describes its whole group (byte 0 carries 6 bits, bytes 1-511 carry 8 each). **A SET bit means FREE.** The spec does not give the bit order within a byte, and it does not matter: unused and out-of-partition bits must be recorded as used (0), so a plain popcount of all 512 bytes is correct either way. Two things keep this affordable: the result is cached per partition (CFS is read-only here), and the walk **stops once the count passes 65535**, because the CBM "BLOCKS FREE" line is 16-bit — without it a 1 GB partition costs ~500 seek+read round trips on SD, about 25 s on the first listing. Verified against the 8 MB `ide20201227.hdd`: 4 groups covering exactly 16,384 sectors, 13,332 free.
- **A subdirectory listing announced the wrong directory**: `dir_label` was only ever written when the directory WALK found a label entry, so a subdirectory without one — an empty directory never has one — kept the parent's or the partition's label, and a listing of `os/temporary` claimed to be `os`. `enterDirectory()` now names the directory it just entered; a real label entry found during the walk still wins.
- **The directory listing shows `pathInStream` as a `[DIR]` NFO line** after `[IMAGE]` (`iecChannelHandlerDir`): `path` is the CONTAINER's path and never showed where inside the image the listing came from, so every subdirectory looked like the image root.
- **An empty command channel write crashed the drive** (`iecDrive::executeData()`): the C64 sends a lone `0x00` on the command channel — C64 OS does it on every boot — which arrives as an empty string, and `util_tokenize("", ':')` returns NO tokens, so the `pt[0] == "auth"` test read a `std::string` at address 0 (`LoadProhibited`, EXCVADDR 4). Guarded with `if (pt.empty()) return;`, which leaves the status the command dispatch already set rather than answering `31 SYNTAX ERROR` to what is effectively a no-op. **Four more instances of the same defect** were in the same function — `util_tokenize_uint8()` results indexed `pti[0..3]` unguarded in `B-P`, `B-R`, `B-W`/`U1` and the position command — all reachable from any C64 program that sends a truncated command; they now check `size()` and answer `30 SYNTAX ERROR`.
- **`listen()`/`unlisten()`/`talk()`/`untalk()` must not print** (`iecClock::set_timestamp_format()`, reached from `unlisten()`): `IECDevice.h` requires them to return within 1 ms and the bus handler calls them with interrupts disabled. **With `ENABLE_CONSOLE`, `Debug_printf` AND `Debug_printv` both expand to `console.printf`**, whose `fwrite` takes a newlib lock — and `lock_acquire_generic()` calls `abort()` outright when it cannot yield, rebooting the ESP32 every time the C64 addressed the clock device. Note this makes the "use `Debug_printv` in hot paths" advice elsewhere in this file WRONG for interrupt-disabled context: neither macro is safe there, only no print at all. `iecClock::task()` keeps its prints because `task()` runs in normal task context, which is exactly why `talk()` defers its work to it.
- **CBM DOS path syntax `dir/:file` is normalised in TWO places, and both are needed.** `PeoplesUrlParser::processPath()` drops the colon from `path` (keeping the name as the last component, the shape the no-colon case already had), and `MFSOwner::File()` strips `/:` from the incoming string BEFORE it splits it — because `pathInStream` is built by joining those raw components and never passes through the parser, so a colon left there survives into the in-image path and matches no entry. Only the portion before `?`/`#` is touched. Related: **not every colon is a scheme** — `PeoplesUrlParser::hasScheme()` (new, public static) applies RFC 3986's `ALPHA *( ALPHA / DIGIT / "+" / "-" / "." )`, which a path can never satisfy since `/` is excluded. `resetURL()` and `MFile::cd()` both use it; before, `/settings/:components.t` parsed as scheme `/settings/` and rebuilt as `/settings/:/components.t`, and `cd()` treated it as "cd into another url scheme" and discarded the current directory.
- **A leading `/` on a name from the C64 is RELATIVE to the current directory** (CMD DOS: `/DIR/:FILE` descends from here, `//DIR/:FILE` starts at the image root). `iecDrive::open()` strips that single leading slash alongside the existing `@`, `:`, `0:` and `CD` handling — **keyed on the presence of `/:`**, because Meatloaf also accepts real host paths from the C64 and `LOAD"/sd/games/x.d64",8` must still resolve at the SD root. A bare `CD/DIR/` with no filename carries no `/:` and is therefore still read as host-absolute (open).
- **`iecDrive::read()` must not back out of a container on FILE NOT FOUND**: it called `set_cwd(m_cwd->base())` when a read followed a failed open ("Subdir Change Directory Here!"), and `base()` knows nothing of `pathInStream`, so it returned the image's PARENT DIRECTORY. C64 OS probes for an optional `/TEMPORARY/:UPDATER`; that miss silently moved the drive from inside `ide64CF1GB.hdd` to `/sd/content/hd/hdd/` and every subsequent open failed. Now skipped when the cwd is container-hosted; plain paths keep the old behaviour.
- **`mount <id> <path>` appended an absolute argument to the cwd** (`VFSCommands.cpp`), building `"/" + "/sd/x.hdd"` = `"///sd/x.hdd"`. It only resolved by accident when the drive was not already in an image; once it was, `cd()`'s `//` branch appended the whole absolute path to the image. `mount` now uses an argument that is already absolute as-is, and `cdLocalRoot()` resolves an absolute `plus` directly rather than appending it to anything.
- **`CD//DIR` inside a container image resolved against the image's PARENT directory** (`MFile::cdLocalRoot()`, `meatloaf.cpp`): `//` means "the root of the stream", which for a container-hosted file is the IMAGE — but the code used `sourceFile->path`, and for a container the source file is the image's *containing directory* (source url `/sd/content/hd/hdd` + pathInStream `ide64CF1GB.hdd`). So `CD//OS` in `ide64CF1GB.hdd` produced `/sd/content/hd/hdd/os` and answered `62,FILE NOT FOUND` — which is what stopped C64 OS booting (its boot sequence is `CP1` then `CD//OS` then `LOAD"BOOTER"`). Now: when `sourceFile->pathInStream` is non-empty the file is container-hosted, and `path` (which excludes `pathInStream`) already names the image, so the new component is appended to it. **`sourceFile->pathInStream` non-empty is the test for "hosted by a container"** — `MFSOwner::File()` sets it only on that branch; a plain VFS path takes the `isRootFS` branch and never sets it. Plain and network paths keep the old behaviour exactly.
- **`LOAD"*"` inside a `.hdd` or `.dhd` listed a partition instead of loading a file** (`media/hd/hdd.cpp`, `media/hd/dhd.cpp`): a wildcard-only path component was resolved as a partition NAME. Fixed in both resolvers, plus an all-wildcard file filter in `HDDMStream::seekEntry()`. See the Important Notes entry for the rule and for the D64-family gap that is still open.
- **Not covered by the native suite**: `pio test -e native -f native/test_hdd_read` does not build on macOS (`unity.h` and `include/utils.h` are off the include path, pre-existing). Both fixes are compile-verified plus hardware-verified; neither has a regression test.

### `use` / `exec` console commands

New: `use [device id]` selects the device the console drives (0 clears it, no argument reports it), and `exec {DOS command}` sends a command channel string to it and prints the resulting status. See the Important Notes entries above for the durable rules — device resolution, the cwd-follow hook, PETSCII encoding, `0xNN` binary escapes, and hex rendering of binary status.

- **The device follows the console cwd from `setCurrentPath()`, not from `cd`.** Putting the hook in the `cd` command would have missed `partition` and everything else that moves the working directory. The url is captured BEFORE the new path is published, since once `currentPath` owns it another task could replace and delete it; the sync itself runs outside `s_path_mutex` because it can do network work.
- **`exec` refuses while the drive has channels open.** The IEC task owns the drive then, and `executeData()` from the console task would race it. This is a guard, not a fix — no other console command that mutates drive state (`mount`, `partition`) has one.
- **New public wrappers on `iecDrive`**: `consoleSetCwd()` and `consoleExecDos()`. `set_cwd()`, `executeData()` and `getStatus()` are all protected and stay that way; these are the only console-facing surface. `consoleExecDos()` calls `executeData()` VIRTUALLY so device 30 still reaches `iecMeatloaf`'s FujiNet handling, and samples `hasError()` BEFORE consuming the status — `getStatusData()` resets the code to OK exactly as a channel-15 read does, so sampling afterwards always reads false.
- **Registered in `registerIECCommands()`**, and the getters live in `namespace ESP32Console::Commands` while the two helpers the console core calls (`iecSelectedDeviceId()`, `iecSyncSelectedDeviceCwd()`) live in `namespace ESP32Console`. `IECCommands.h` declares both namespaces; putting a getter in the wrong one links cleanly against nothing and fails only at final link.
- **Verified**: builds on `lolin-d32-pro` and `esp32-s3-devkitc-1`. NOT hardware-tested against a C64. The GPIB copy of `peekStatus()` is compile-unverified.

### A network session was disposed mid-transfer

`wget` of a large file over HTTPS had its session disconnected while the request was still in flight. Root cause and the durable rules are in `lib/meatloaf/AGENTS.md`; in short, `HTTPMStream::open()` acquired the session's I/O refcount only AFTER `client.GET()` returned, leaving the longest I/O in the operation (TLS handshake + redirect chain) unprotected against `SessionBroker::service()`'s 1 Hz sweep. Fixed by holding it across the request. Separately, `HTTPMSession`'s own `key` member was spelled `https://host:443` while the repo filed it under `http://host:443`, which made every log line about the session name a key no lookup could find; now aligned. Neither is hardware-verified — this path cannot be tested on the host (`MeatHttpClient` needs `esp_http_client`, and `lib/console` is not compiled natively).

## Recent Changes (August 12, 2026)

Every archive failure over HTTPS reported this day — and several that had been
tolerated for a while — came from ONE upstream defect. It is described first
because recognising its signature is what saves the next investigation; the
genuine Meatloaf bugs found while chasing it follow.

### Root cause: esp-idf#18359

- **`esp_http_client_prepare()` did not reset the response buffer**, so `raw_data` stayed wherever the PREVIOUS response stopped and any re-request on the same handle parsed the previous response's leftovers as its own. Fixed by **esp-idf PR #18359 / IDFGH-17389**: `esp_http_client_cached_buf_cleanup(client->response->buffer)` + `raw_len = 0` in `esp_http_client_prepare()`. **Hardware-verified 2026-08-12** on lolin-d32-pro: `unzipx` of both a multi-entry `.zip` and a single-file `.gz` over HTTPS now succeed on the first attempt with correct sizes and names.
- **Its signature, so it is recognised faster next time.** All of these were the same bug:
  - read buffers handed back **unwritten** — ESP-IDF heap canaries (`0xBAAD5678`) or stray ASCII (`.com`, `core`) where file content belonged;
  - libarchive finding **no format** and falling through to its `raw` reader;
  - a **compression filter lost on re-open** (`filter count: 1 / none`), so a byte count measured the compressed stream — a 174848-byte D64 reported as its 52223-byte compressed length;
  - `LoadProhibited` / **NULL-pointer `memcpy` inside `esp_http_client_read()`**;
  - **"fails the first time, works the second"** — the second attempt only recovered because its re-request failed and the error path called `init()`, which rebuilds the handle.
- **Applied by `patch_framework.py`** (new; wired into `[esp32_base]` as `pre:`). The framework lives in `~/.platformio/packages/`, OUTSIDE this repo — a hand-edit there is invisible to git, lost on package reinstall or update, and absent for every other checkout. The script is idempotent (marker `MEATLOAF-PATCH esp-idf#18359`) and refuses to patch a file that does not match the expected shape rather than guessing. **DELETE it once the framework package ships the fix.**
- **Two build traps it exposes.** Touching a framework file makes PlatformIO invalidate every environment's build tree; on Windows that cleanup can fail half-way and leave CMake reporting *"the C compiler is not able to compile a simple test program"* — `rm -rf .pio/build` and rebuild. The first build after that wipe can also fail to link with `cannot find .../libtapclean.a`, the archive still being written when `ld` runs; simply build again.

### Archive-layer bugs (independent of the above)

- **libarchive's `raw` reader must never compete with a real container format** (`media/archive/archive.cpp`): it bids 1 on ANY byte stream and synthesises one entry named `data` spanning the whole input, so every format-detection failure became a silent success with fabricated content — `unzipx` of a `.zip` reported "extracted 1 entries, 303509 bytes" and wrote a copy of the archive named `data`. It is now registered only for unknown/ambiguous extensions, where a single compressed file legitimately has no directory. A container that cannot be read now FAILS the open, which is what made every bug above visible.
- **`Archive::open()` reports the first bytes it was handed** when no format bids, with the source's size and position. That line identified the root cause twice and disproved a theory twice; keep it. `cb_read()` captures them at no extra I/O cost.
- **The gzip FNAME header is preferred over the URL** (`Archive::gzipNameFromHeader()`): a `.gz` stores the ORIGINAL filename, which the URL cannot reproduce — zimmers' `ordeal%2b2100p.d64.gz` is `ordeal +2 100% (ntsc pal) wanderer.d64` inside. libarchive exposes FNAME as the entry pathname but ONLY when a format reader yields an entry; a compressed-only file returns `ARCHIVE_EOF`, so it is parsed straight from the header (RFC 1952) out of the bytes `cb_read` already captured — no extra read, no extra seek. A name running past the captured bytes is rejected rather than truncated, and any directory part is stripped.
- **URL percent-encoding must not reach a filename** (`compressedEntryNameFromUrl()`): `ordeal%2b2100p.d64.gz` extracted as a file literally called `ordeal%2b2100p.d64`. Decoded **only when the path contains `://`** — a LOCAL file genuinely named with a `%` keeps it — and with `alter_pluses = false`, because `+` in a path is a literal plus rather than the form-encoded space it means in a query string (the same call `fnFsHTTP.cpp` makes for HTTP directory listings).
- **An MFile's identity does not survive `getSourceStream()`.** For a single-file compression `ArchiveMFile::getDecodedStream()` ends with `resetURL(base())` — it repoints the MFile at its containing directory so the CWD is right after a `LOAD` — which leaves `name` EMPTY. Two bugs came from reading `name` afterwards: `unzipx` wrote to `<dest>/` (a directory, `fopen` → EACCES), then later wrote the file under the raw URL basename. Either capture the name BEFORE opening, or ask `getDownloadFilename()` after — `ArchiveMFile` now answers that with the entry it resolved (FNAME or decoded URL basename), the same hook `wget` uses for `Content-Disposition`.
- **The size fallback refuses to measure a stream that lost its compression filter** (`seekEntry()`): counting bytes off an archive that re-opened WITHOUT its gzip filter measures the compressed stream and reports it as the decompressed size, so the caller extracts exactly that many bytes — a silently truncated file. Gated on whether the archive HAD a filter before the probe re-opened it, which is NOT the same question as `isRawCompressedEntry`: a gzip stream carrying an FNAME header yields a real pathname, so that flag is false and only the `entry.size == 0` arm reaches the size determination. Gating on it meant the first version of this guard never fired. **Keep this** — it turns a recurrence into a loud failure instead of a truncated file.
- **`MeatHttpClient::seek()` guards, kept as belt-and-braces**: it returns early when already positioned exactly where the caller wants on a live response (`_is_open && pos == _position && !complete()`) instead of draining and re-requesting the same bytes for nothing; and it rebuilds the handle via `init()` when a response cannot be drained (`flush(0)` now returns `esp_http_client_flush_response()`'s result instead of discarding it). `init()` is the right hammer because it RECREATES the handle for a GET — ESP-IDF leaves `first_line_prepared` set after one, so re-opening does not regenerate the request line, which its own comment documents. Both guards are cheap and neither is load-bearing now.
- **The gzip ISIZE trailer probe is enabled for all sources.** It was briefly disabled for network sources on the theory that its seek to EOF-4 corrupted them; it did not — esp-idf#18359 did. Without it a `.gz` served over HTTP has no known size until its content is read, so a listing shows 0.

### Stream contract

- **`MStream::seek(pos, mode)` no longer leaves `_position` lying after a refused seek.** It assigned the target before delegating and never took it back on failure, so every later read was attributed to an offset the stream was not at. Implementations that override only `seek(uint32_t)` set `_position` themselves on success. Note that a subclass declaring only `seek(uint32_t)` HIDES the inherited two-argument form from anything holding a derived pointer; add `using MStream::seek;` if a derived-typed caller needs it.
- **One `MeatHttpClient` is shared per host:port — its `_position` is not yours.** Its `seek()` compares the target against that counter and returns "already there" when they match, so a stale counter turns a rewind into a silent no-op. `HTTPMStream::seek()` hands the client its own offset first, and overrides the two-argument seek so the base class cannot clobber `_position` before the one-argument seek runs.

### Memory and build size

- **`CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL` is 128 on all 21 PSRAM boards** (was 512; `esp32-s3-rgb` was on the IDF default 1024; `freenove-esp32-cam` was already 128). At 512 it captured exactly what a file-heavy workload is made of — the FATFS per-file sector cache (512 B), the LFN working buffer (~512 B at `CONFIG_FATFS_MAX_LFN=255`), newlib `FILE`s and most `MFile`/`std::string` traffic, roughly 1.5 KB of internal DRAM per open file. Free internal fell below 2 KB, SD DMA allocations failed (`sdmmc_read_sectors: not enough mem` — that bounce buffer has no PSRAM fallback) and `fopen()` aborted in `lock_init_generic`. Measured during `unzipx`: 1.5 KB → 11.3 KB free internal, SD errors gone. mbedtls was NOT the culprit; `CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC=y` already puts TLS buffers in PSRAM. **Hardware-verified on lolin-d32-pro only**; the other 20 are propagated by inference — 512 is the one-line revert. The 7 non-PSRAM configs do not have the key and must not get it. `CONFIG_FATFS_MAX_LFN` 255 → 128 is the next lever if more is needed.
- **libarchive compiles `-Os`** (`components/libarchive/config.h`, `#pragma GCC optimize` guarded by `ESP_PLATFORM && __GNUC__`) — the third use of this pattern after `sqlite3` and `tapclean`, and for the same reason: the PlatformIO ESP-IDF builder silently strips per-component `-O` compile options. Every libarchive source includes `archive_platform.h`, which includes `config.h` first, so one pragma reaches all of them. It was the largest component still at the project's global `-Og` (523 KB of text). **Recovered 63 KB of flash text** plus ~4 KB static RAM, which took `fujiloaf-rev0` from 241 bytes over the `iram0_2_seg` limit to linking with real headroom, and made every board ~33-35 KB smaller.
- **`unzipx` no longer re-walks every path prefix per entry.** Each `MFSOwner::File()` probes for a `.config` at every level above it, and that cache holds 64 entries and CLEARS WHOLESALE on overflow — which a deep archive triggers, so the probes fell through to real `fopen()`s on SD. Remembering the previous entry's directory cut ~450 config probes to ~50 for a 30-entry archive. (A `std::set` of every created segment would save marginally more but costs ~1 KB of flash text — enough to push `fujiloaf-rev0` over its limit.)
- **Board build survey.** ESP32-family PSRAM boards carry the small ~3.3 MB `iram0_2_seg` window and are the exposed set; the S3s have room (`esp32-s3-devkitc-1` links at Flash 81.7%). Building: `lolin-d32-pro`, `iec-nugget`, `fujiloaf-rev0`, `esp32-s3-devkitc-1`. Broken **before** this work and untouched: `fujiapple-rev0` (does not define `ENABLE_CONSOLE`, but `CoreCommands.cpp` calls `console.requestExit()` outside the `#ifdef`) and `freenove-esp32-cam` (4,351,704-byte app against a 2,949,120-byte partition). `build_type = debug` in `platformio.ini` defines `DEBUG` for every board, so all `Debug_printv` text is compiled in — a large part of why these images have no margin.

### Tests

- **`test/native/test_archive_extract/`** (new) makes the archive layer testable off-device: `host/build_libarchive.py` builds libarchive + zlib + bzip2 + lz4 + the `lib/compat` pieces mingw lacks for the host and links them, and `host/config.h` defers to the real `components/libarchive/config.h` while switching off only what the host cannot provide, so the registered format and filter set matches the firmware. Covers format selection, the raw fallback, gzip FNAME parsing, URL decoding (both directions), the trailer probe, and the resolved download filename. `meat_session.h`/`.cpp` gained `#ifndef TEST_NATIVE` guards on their `device/iec` and `fnFsSD.h` includes, the same pattern `meat_media.h` already used. See that directory's README.
- **`test/native/test_mstream_seek/`** (new) pins the `MStream::seek(pos, mode)` contract.
- **Artifacts are removed in `tearDown()`, never inline.** On Windows `remove()` fails while the stream still holds the file open — and test locals live until the body returns — and a failed assertion skips any cleanup below it. `test_container_entries` already did this; copy it.
- **`SessionBroker` state outlives a single test.** `seekPath()` caches the resolved entry in an `ArchiveMSession` keyed on the container URL, so two tests sharing a URL have the second read the first's cached entry. Give them distinct URLs.
- **What the native suite cannot reach**: `lib/console` is not compiled there (so `unzipx` itself is untested), and `MeatHttpClient` needs `esp_http_client` (so every HTTP fix in this section is reasoned and hardware-checked, not unit-tested).

## Recent Changes (August 11, 2026)

- **`unzipx` over HTTP "extracted" one file called `data` that was a copy of the archive** (`lib/meatloaf/media/archive/archive.cpp/.h`): `Archive::open()` registered `archive_read_support_format_raw()` alongside the format chosen by extension. raw bids 1 on ANY byte stream and synthesizes a single entry named `data` spanning the whole input, so whenever the real format's bidder declined, raw won and the caller SUCCEEDED with fabricated content — `unzipx https://…/Donnie_Russell_II_d64.zip` reported "extracted 1 entries, 303509 bytes" (the size of the .zip). raw is now registered only in the unknown/ambiguous-extension branch, where it is the right answer for a single compressed file (`.gz`/`.bz2`) that has no directory. A container that cannot be read now fails the open, and `unzipx` reports `cannot read archive`.
- **Root cause is NOT in the archive layer and is still open.** The same zip walks correctly from a local file (30 entries); reproduced on the host only by making the source stream serve bytes from a non-zero offset, which yields exactly the one-`data`-entry symptom. So the HTTP source hands libarchive bytes that are not the archive's first bytes at format-bid time — while extraction afterwards reads from 0 (the observed byte count is the file's exact size). `MeatHttpClient::seek()`/`read()`/`openAndFetchHeaders()` were traced end to end without pinning it. `cb_read()` now records the first 16 bytes it hands over and the failing open logs them with the source size/position, so the next occurrence names the offset instead of implying it.
- **`lib/meatloaf` archive code is now testable on the host** (`test/native/test_archive_extract/`, new): `pio test -e native -f native/test_archive_extract`. Needed libarchive built for the host — `host/build_libarchive.py`, wired into `[env:native]` as an `extra_script`, builds libarchive + zlib + bzip2 + lz4 + the `lib/compat` pieces mingw lacks and links them; `host/config.h` defers to the real `components/libarchive/config.h` and switches off only what the host cannot provide, so the registered format/filter set matches the firmware. `meat_session.h`/`.cpp` gained `#ifndef TEST_NATIVE` guards on their `device/iec` and `fnFsSD.h` includes, the same pattern `meat_media.h` already used. See that directory's README.
- **Pre-existing, untouched**: `pio test -e native` also errors in `test_EdUrlParser` and `test_strings` — repo-root-relative includes (`"lib/utils/U8Char.h"`) with no matching `-I`. Verified present before this work.

## Recent Changes (August 10, 2026)

- **`rm` deleted the whole disk image instead of the file inside it** (`lib/console/Commands/VFSCommands.cpp`) — `rm fb` inside `hdbackup.dhd` unlinked `hdbackup.dhd` from the SD card. `rm` resolved its argument to an `MFile` and then passed `target->url` to `rm_path()`; for anything inside a container that is the CONTAINER's path, so the string handed on named the image, not the file, and `rm_path()` (which re-resolves from a string) can only act on what the string carries. Not a regression from the new `D64MFile::remove()` — the base `MFile::remove()` would have unlinked the container identically; in-image deletion only made the surrounding bug reachable. Three more sites had the same mistake and are fixed the same way: `rm`'s wildcard branch (`cwd->url + name`), `resolve_path()` (so `cp`/`mv`/`unzipx`/`wget`/`gzip` resolved relative names against the container root instead of the current subdirectory inside it), and `wget`'s destination / `mount`'s default filename. See the `fullUrl()` note under Important Notes. NOT covered by the native suite — `lib/console` is not compiled there.
- **File/directory commands work inside disk images** (`VFSCommands.cpp`): `cp` and `mv` were POSIX (`fopen`/`rename`) and could only see real files on flash and SD; both now go through `MFile`, as `rm`/`mkdir`/`rmdir` already did. `cp` and `mv` share `copy_via_mfile()`, which takes the destination basename from the SOURCE PATH — `srcFile->name` is the CONTAINER's name for an in-image path, so `cp bible/read.me .` wrote a file called `hdbackup.dhd`. `mv` is `rename()` within one directory and copy-then-delete across directories, unlinking the source only after the copy fully succeeds.
- **`ls` hides nameless and hidden entries** (`VFSCommands.cpp`): entries with an empty name are never listed (deleted D64 slots surface as blank rows), and `is_hidden` entries are listed only with the new `-a` flag. The type column shows `d`/`h`/`-`.
- **Delete and unscratch inside D64-family images** (`lib/meatloaf/media/disk/d64.h/cpp`): `removeFile()`/`unremoveFile()` on the stream, `D64MFile::remove()` routing an in-image path to them and disposing the ImageBroker entry afterwards so later listings re-read the directory. Scratch/unscratch follow CBM DOS — see the Important Notes entry. The native suite grew 30 cases (5 scenarios × 6 formats) covering BAM restoration, directory-entry state, recovery of file CONTENTS byte-for-byte, and refusal when the blocks have been reused.

## Recent Changes (August 9, 2026)

- **`updatedb` could not build its index on SD; three separate causes, all internal-DRAM pressure.** The SDMMC driver needs a 512-byte `MALLOC_CAP_DMA` bounce buffer for **every sector** it transfers (`sdmmc_cmd.c`, `sdmmc_write_sectors` — one sector at a time, not the whole write), and that allocation has no PSRAM fallback. Anything that drains internal DRAM therefore breaks SD I/O. (1) **`CONFIG_WL_SECTOR_SIZE` was 4096** — FatFs sizes its buffers by `FF_MAX_SS = MAX(FF_SS_SDCARD, FF_SS_WL)`, `FF_SS_SDCARD` is hardcoded 512, and this project never uses wear levelling (LittleFS on flash, no FAT partition anywhere), so a setting with no effect on storage was making every FatFs buffer 8x larger than an SD card needs — and with `CONFIG_FATFS_PER_FILE_CACHE=y` that is a per-OPEN-FILE cost. Now 512 on all boards. Note this compiles out `FATFS::ssize`, so read the sector size through `fatfs_sector_size()` in `fnFsSD.h`, never the member. (2) **The scan did not use SQLite's PSRAM allocator.** FTS5's token hash is thousands of sub-512-byte allocations and `CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL=512` puts every one in internal DRAM; `updatedb_fts_rebuild()` already guarded against this with `sqlite3_esp32_psram_malloc_enter()` but the scan task did not. (3) **`CONFIG_SPIRAM_MALLOC_RESERVE_INTERNAL` was 0 or 512**, now 32768 — see the Important Note above for the measurement.
- **`updatedb` runs on the console executor, not its own task** (`lib/console/Commands/VFSCommands.cpp`, `lib/console/Console.cpp`): console commands already execute on `console_exec`'s 16 KB internal stack, so spawning a second 8 KB task claimed another big internal-DRAM block ON DEMAND — and that is what left the lazily-started web server unable to find a contiguous stack (`ESP_ERR_HTTPD_TASK`, `free_internal=17116` but `largest_internal_block=8180`: fragmentation, not exhaustion). The console now blocks for the scan's duration, so **`updatedb stop` is intercepted shell-side** in both `repl_task()` and `execute()` via `updatedb_request_stop()`, the same pattern `exit`/`reboot` use — otherwise the cancel would queue behind the scan it cancels. `format_sd` keeps its own task.
- **`ls` in a non-existent directory crashed** (`lib/meatloaf/device/flash.h/.cpp`): `FlashMFile::dir` was uninitialised and `openDir()` returns early without assigning it when the path is not a directory, so `rewindDirectory()`'s NULL guard passed on garbage and `rewinddir()` faulted. Separately `MFile::cdLocalRoot()` mutated `this`, so a `cd` the console REJECTED still moved the working directory — which is how a shell reached a non-existent directory in the first place.
- **`unzipx` recreates the archive's directory structure; `-j` flattens it** (`lib/meatloaf/media/archive/archive.h/.cpp`, `lib/console/Commands/VFSCommands.cpp`): `unzip_write_entry()` already created parent directories, but the code was dead because `nextEntrySimple()` assigned `basename(pathname)`. `Entry` now carries both `filename` (basename, for flat CBM listings) and `pathname` (as stored). Entry paths are sanitised against zip-slip — `unzipx` extracts from `http://` and `smb://` as readily as from local files.

## Recent Changes (August 8, 2026)

- **Partitions can be referenced by path again — without changing the selection** (`lib/meatloaf/media/hd/dhd.h/.cpp`, `lib/meatloaf/media/disk/d64.h/.cpp`): the 2026-08-07 work removed path-based partition references entirely, which fixed a mid-listing partition switch but also removed any way to LOAD/SAVE across partitions. A leading in-image path component naming a partition now binds only that path, via the shared `DHDResolvePartition()`; it never calls `select()`. `D64MFile` gained two overridable virtuals a container subclass needs — `entryUrlFor()` (emitted entry URLs, so a listing of a non-selected partition names its own partition) and `brokerUrl()` (the URL `ImageBroker::obtain()` rebuilds from) — and `DHDImageRegistry::Image::cached_part` records which partition the cached stream decodes so `normalizePath()` can dispose it on a mismatch. **Both mechanisms are required**; an earlier attempt put the partition on the MFile alone, where only `getDecodedStream()` saw it, and listing a non-selected partition silently showed the selected one. `D64MStream::partition` is NOT the CMD partition — it is the sub-partition within a decoded disk, and geometry now reads through `curPartition()`.
- **`ls` in a non-existent directory crashed; a failed `cd` moved the cwd** (`lib/meatloaf/device/flash.h/.cpp`, `lib/meatloaf/meatloaf.cpp`): `FlashMFile::dir` was uninitialised and `openDir()` returns early without assigning it when the path is not a directory, so `rewindDirectory()`'s NULL guard passed on garbage and `rewinddir()` faulted. `openDir()`/`closeDir()` now clear the handle as well as the flag. Separately `MFile::cdLocalRoot()` mutated `this` — it assigned the member `path` and called `rebuildUrl()` — so a `cd` the console *rejected* still moved the working directory, which is how a shell ended up in a directory that then crashed `ls`.

## Recent Changes (August 7, 2026)

- **`partition` console command; path-based partition selection removed** (`lib/console/Commands/VFSCommands.cpp/.h`, `lib/console/Console.cpp`, `lib/meatloaf/media/hd/dhd.h/.cpp`, `lib/device/iec/drive.cpp`): `partition` lists a CMD HD/FD image's partitions (selected one marked) and switches by number or name/wildcard, resetting the console cwd to the image root. `DHDPartitionMFile::normalizePath()` no longer treats a leading path component as a partition reference — the real CMD HD requires `CP<n>`, and the implicit form switched partitions part-way through a directory listing because selecting strips the partition from the path, leaving listing-generated entry URLs ambiguous with partition references. A CMD HD holds a **maximum of 254 partitions** (1-254); table entry 0 is the system partition. `maxpart` was briefly raised to 255 during this work on the belief that entry 255 was an unreachable user partition — that was wrong and has been reverted: `vdrive.c:1180` caps at 254 and `vdrive.c:1201` remaps physical entry 0 onto *logical* 255, so there is no 255th user slot and reading one goes past the table. Both `maxpart` and the parse loop counter must still stay `uint16_t` — as `uint8_t`, an `i <= 255` bound would never be false. The system partition IS shown in both listings (`sys` / `SYS`) but `select()` refuses it.
- **Endless directory listing fixed** (`lib/meatloaf/media/disk/d64.cpp`, `lib/meatloaf/media/hd/hdd.cpp`): `getNextFileInDir()` discarded `rewindDirectory()`'s return value. Reported as `ls sett*` hanging inside a D64/DNP: `cd("sett*")` wildcard-resolves to a FILE, so `seekDirectory(pathInStream)` fails — but only after `resetEntryCounter()` has already run, and with `dirIsOpen` left false. Every subsequent call therefore re-rewound, reset the counter, and returned entry 0 again, forever. Both now guard with `if (!dirIsOpen && !rewindDirectory()) return nullptr;`. See the Important Note above for which formats can and cannot hit this.
- **`ls` filters on wildcards instead of descending** (`lib/console/Commands/VFSCommands.cpp`): a wildcard in the LAST path component is now a filter over the listing (`ls fb*`, `ls /sd/games/*.d64`); previously the pattern reached `cd()`, which resolved it to the FIRST matching entry and then listed that single file as though it were a directory (`ls fb*` at root silently listed nothing but `/fb128`). Matching reuses `mstr::compare(name, pattern, false)` — the same case-insensitive call `rm`'s wildcard branch uses, so both commands glob identically — and runs on the raw entry name before the PETSCII→UTF-8 rewrite. Root's synthetic `sd`/`network` entries honor the filter too. A wildcard in a MIDDLE component still goes through `cd()` as before. Note this is filter semantics, not Unix's: `ls fb*` matching a directory prints that directory's ENTRY, not its contents.
- **SD card reliability** (`lib/FileSystem/fnFsSD.cpp/.h`, `src/main.cpp`): three independent fixes, see the Important Note above for the durable rules. (1) `mount_config` zero-initialized and `disk_status_check_enable` explicitly set true (turned off again 2026-12-28) — three of its five fields were reading stack garbage, so behaviour differed boot to boot. (2) New `FileSystemSDFAT::stop()` calling `esp_vfs_fat_sdcard_unmount()`, wired into `main_shutdown_handler()` after `SessionBroker::shutdown()`/`SYSTEM_BUS.shutdown()`; nothing had EVER unmounted the card, which was thought to leave FATFS's cached FAT/directory sectors unwritten (corrected 2026-12-28: unmounting writes nothing, so this was not the source of the reported "SD card corruption"). `do_reboot()` needed no change since `esp_restart()` runs shutdown handlers. (3) SDSPI mount retried 3× with a 100 ms gap, halving the clock after the first failure; IDF's `esp_vfs_fat_sdspi_mount()` fully unwinds its own allocations on the failure path, so retrying starts clean. Still open (not implemented): raising `CONFIG_ESP_BROWNOUT_DET_LVL` from 0 (the most permissive setting — the ESP32 keeps clocking the card well below the card's ~2.7 V minimum) and adding `fsync` to the write paths; those two are what would cover crash and power-cut, which the unmount cannot.

## Recent Changes (July 29, 2026)

- **Config-save WebSocket notifications** (`lib/config-ml/mlConfig.cpp`): `mlConfig.save()` fires `notify_activity("config", "save", "config.json")` / `"devices.json"` (from `lib/www/ws/activity.h`) after each file that actually changed is written — reuses the existing any-task-safe fire-and-forget WS broadcast path, no-op in `MIN_CONFIG` builds. Only the file(s) whose hash changed are written and notified (auto-dirty-detection, see the July 20 entry).
- **`config.firmware` / `config.hardware` auto-sync** (`lib/hardware/Esp.h/.cpp`, `lib/config-ml/mlConfig.cpp`): new `EspClass::getFirmwareVersion()` / `getHardwareVersion()` split `esp_app_get_description()->version` at the LAST `.` — everything before is firmware, the suffix after is hardware. `mlConfig.load()` compares `config.firmware`/`config.hardware` against those and, on any mismatch, updates `_data` and calls `save()` (which then also emits the config-save WS notification). App version format is thus `<firmware>.<hardware>`; the version string is set by the ESP-IDF app descriptor.
- **Timezone: IANA→POSIX resolution** (`lib/config-ml/mlConfig.h/.cpp`, `lib/device/iec/drive.cpp`): newlib on ESP32 has NO IANA tzdata database — `setenv("TZ", "America/New_York")` + `tzset()` silently fails to parse and leaves the clock at UTC with no DST (symptom: `date` shows unadjusted time and an empty `%Z`). New free function `iana_to_posix_tz()` (declared in `mlConfig.h`, ~60-entry table in `mlConfig.cpp`) maps common IANA zone names to POSIX TZ strings (e.g. `EST5EDT,M3.2.0,M11.1.0/2`); unrecognized input passes through unchanged (may already be POSIX). `mlConfig.load()` and drive.cpp's `T-Z` command both resolve via it then call `setenv`/`tzset` DIRECTLY (they intentionally do NOT go through `fnSystem.update_timezone()`, which now just applies whatever POSIX string it's handed). `T-Z` also persists the raw IANA name into `preferences.timezone` + `mlConfig.save()` so it survives reboot and re-resolves identically.
- **LED brightness double-scaling fix** (`lib/display/led_strip.cpp`): `update()` computes `effective = scale_channel(pixel_brightness[i], brightness)` — a product of per-pixel and global brightness. `pixel_brightness[]` was initialized to the GLOBAL brightness (config default 50) in `init()`/`resize()`, so the global control was permanently capped by the stale per-pixel value and `led brightness 255` could never reach max (looked ~half). Per-pixel brightness must default to `255` (a NEUTRAL multiplier); now `effective = 255 * global/255 = global`. Per-pixel remains a true per-pixel modifier for dimming individual LEDs relative to global.
- **LED `persistConfig()` / `reloadConfig()`** (`lib/display/led_strip.h/.cpp`, `lib/console/Commands/DisplayCommands.cpp`, `lib/device/iec/meatloaf.h`): mirror `iecDrive`. `persistConfig()` writes `devices.led_strip.{enabled,count,brightness}` (preserves an existing `enabled`, prefers a pending `set_count()` value over the not-yet-applied live `n_of_leds`); caller invokes `mlConfig.save()`. `reloadConfig()` applies `brightness`/`count` to the live strip (via `set_brightness`/`set_count`, so the buffer resize still happens on the display task's next pass); `enabled` is honored only at `start()` since there's no clean runtime task teardown. `led count`/`led brightness` console commands now call `LEDS.persistConfig()` (replacing the old `persist_led_setting()` helper), and `iecMeatloaf::reloadAllConfig()` calls `LEDS.reloadConfig()` under `#ifdef ENABLE_DISPLAY` so `config load` / boot apply LED settings to the live strip.
- **`cat` trailing newline** (`lib/console/Commands/VFSCommands.cpp`): `cat` now prints `\r\n` after a file's contents. Files with no trailing newline (e.g. `update.php`) previously left the next shell prompt glued onto the last output line, which read as a hang — the read/EOF loop was always correct (`hex` "worked" only because it always ends with its own `\r\n` + summary).
- **`rx`/`tx` transport-agnostic + raw binary** (`lib/console/Commands/XFERCommands.cpp`): replaced the hardcoded `uart_read_bytes(UART_NUM_0, ...)` (which reads a peripheral the console isn't even using on USB-Serial-JTAG / USB-CDC boards — `CONFIG_ESP_CONSOLE_UART_NUM=-1`) with a `console_read_byte()` helper that reads from `stdin` (same `fcntl(O_NONBLOCK)`+`fgetc` idiom as the REPL), so transfers work on every console transport. A `ConsoleRawIOGuard` (RAII) sets BOTH RX and TX line endings to `ESP_LINE_ENDINGS_LF` for the transfer duration and restores the interactive `CR`/`CRLF` defaults on every exit path — the console driver's interactive translation (RX `\r`→`\n`, TX `\n`→`\r\n`, set in `console_settings.c`) otherwise silently corrupts any `\r`/`\n` byte in a binary payload. `tx()` also now waits for the receiver's per-chunk `+` ack (matching `rx()`'s flow control) instead of blasting the whole file.
- **`wget` saves as the real filename** (`lib/console/Commands/VFSCommands.cpp`, `lib/meatloaf/meatloaf.h`, `lib/meatloaf/network/http.cpp`): new virtual `MFile::getDownloadFilename()` (defaults to `name`); `HTTPMFile` overrides it to return the server's `Content-Disposition` filename when present. `wget` resolves the save name via it AFTER `getSourceStream()` has run the request (so the header is parsed) — a URL like `update.php?freenove` that responds with `Content-Disposition: filename=update.txt` now saves as `update.txt`. `name` itself is intentionally NOT changed (it must stay in sync with `path`).

## Recent Changes (July 22, 2026)

- **Boot-time internal-RAM investigation**: added labeled heap checkpoints (`log_heap_checkpoint()` in `src/main.cpp`, `log_wifi_heap_checkpoint()` inside `WiFiManager::start()` in `lib/hardware/fnWiFi.cpp`) at every major stage of `main_setup()` and every sub-step of WiFi init — debug-build-only (compiles to nothing in release, like the existing `Debug_memory()` macro), currently commented out but left in place for reuse. Findings: IEC bus setup costs ~22 KB (task stack, required for real-time timing), display/LEDs ~10.5 KB, but **`esp_wifi_init()` alone accounted for ~66-80 KB and roughly halved the largest contiguous free internal block** — the dominant cost by far, and the direct cause of later task-stack creation failures (httpd, console executor) under `ESP_ERR_HTTPD_TASK`/"Could not start console exec task" once heap got fragmented.
- **WiFi driver buffer tuning** (all `sdkconfig.*` board files + `sdkconfig.defaults`/`sdkconfig.defaults.esp32s3`, both modern `CONFIG_ESP_WIFI_*` and legacy `CONFIG_ESP32_WIFI_*` keys): `STATIC_RX_BUFFER_NUM=10`, `DYNAMIC_RX_BUFFER_NUM=32`, `STATIC_TX_BUFFER_NUM=10`, `CACHE_TX_BUFFER_NUM=16` (PSRAM boards only — that Kconfig option doesn't exist otherwise), `TX_BA_WIN=6`, `RX_BA_WIN=16` on PSRAM boards / `6` on non-PSRAM (matches ESP-IDF's own PSRAM-conditional default exactly), `MGMT_SBUF_NUM=16`. Verified on hardware (lolin-d32-pro): ~24 KB internal RAM recovered at end of boot with no observed WiFi throughput regression (WebDAV transfer tested). `wt9932p4-tiny` (ESP32-P4) has no WiFi component and was left untouched. Three boards (`esp32-s3-dev-kit-n8r8`, `esp32-s3-rgb`, `freenove-esp32-cam`) already had partial tuning from earlier work; they now match the rest. Only `lolin-d32-pro` is hardware-verified — the other 26 boards are compile-verified only (plus one cross-chip-family build check on `esp32-s3-devkitc-1`).
- **`web_server.cpp` / `Console.cpp` failure diagnostics**: `HttpServer::start_server()`'s `httpd_start()` failure path and all three `console_exec` task-creation failure sites (`Console::execAcquire()`, and the late-creation retries in `runCommand()`/`runOnExecutor()`) now log the `esp_err_t` plus `heap_caps_get_free_size()`/`heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)` — this is what revealed the fragmentation (not exhaustion) pattern above. `Console.cpp` centralizes the latter in `log_exec_task_create_failure()`.
- **Boot-time FSP/network-drive mount race fixed** (`lib/device/iec/drive.cpp`, `src/main.cpp`): `iecDrive::reloadConfig()` was attempting network-scheme URL restores (`fsp://`, `http://`, ...) via `set_cwd()` immediately after `fnWiFi.start()`, but that call only *initiates* the WiFi connection asynchronously — no route/DNS exists yet, so the attempt failed fast every boot, and the resulting alloc/free churn (session create/destroy) at a heap-pristine moment was a contributing fragmentation source. `reloadConfig()` now returns `bool` (true = deferred because WiFi isn't connected) and skips the `set_cwd()` call in that case; `main_setup()` spawns a one-shot polling task (`reload_network_drives_task`) that waits for `fnWiFi.connected()` then retries. The deep-stack MFile/JSON work (confirmed via crash trace to need ~16 KB, the same class of stack depth `console_exec` needs) runs via the new `Console::runOnExecutor(std::function<void()>)` — a sibling to `runCommand()` that runs an arbitrary function on the executor task instead of a parsed command line — so the retry doesn't pay for a second dedicated big-stack task. The polling task itself only needs ~3 KB.
- **`iecMeatloaf::reloadAllConfig()`** (`lib/device/iec/meatloaf.h`): single source of truth for "apply mlConfig to the live devices" — loops every disk device's `reloadConfig()` plus device 30's own, returns true if any restore was deferred. Used by `main_setup()`'s boot-time call, the WiFi-retry task, and the new `config load` console command, replacing three copies of the same loop.
- **`config load` console command** (`lib/console/Commands/SystemCommands.cpp`): `config load` calls `mlConfig.load()` (re-reads `config.json`/`devices.json` from disk) then `Meatloaf.reloadAllConfig()` so the reload actually reaches the live devices (enabled flag, mounted URL), not just the in-memory JSON. Runs inline — console commands already execute on the 16 KB executor stack, so no separate executor dance is needed here.
- **`exit`/`reboot` moved to CoreCommands, `reboot` now executes directly** (`lib/console/Commands/CoreCommands.h/cpp`, `Commands/SystemCommands.h/cpp`, `Commands/NetworkCommands.h/cpp`, `Console.cpp`): both commands are registered via `registerCoreCommands()` now (previously `registerSystemCommands()`/`registerNetworkCommands()`), matching how they were already effectively always-available. `Console.cpp` gained a shared `do_reboot()` (save config, print, `ESP.restart()`) intercepted as a raw line in both shell entry points (`repl_task()` for serial, `execute()` for TCP/WS) — the same pattern `"exit"` already used — so typing `reboot` bypasses `runCommand()`/the `console_exec` executor entirely and works even when the executor can't be created (memory pressure) or is busy. The registered command versions still exist for `help` visibility and any indirect invocation path.
- **Per-device `iec sleep`/`iec wake <id>`** (`lib/console/Commands/IECCommands.cpp`): extends the existing whole-bus `iec sleep`/`iec wake` (unchanged when no ID is given) to target one device via `IEC.findDevice(id, true)->setActive(false/true)`. A C64-side RESET now also restores a slept device to its persisted enabled state, mirroring the existing bus-level behavior where RESET already undoes a whole-bus `sleep` (`IECBusHandler::task()`'s RESET-pin handling calling `m_enabled = true`). New `iecDrive::restoreActiveFromConfig()` (`drive.h/cpp`) is the cheap counterpart to `reloadConfig()` — JSON lookup only, never touches `m_cwd`/`set_cwd()` — safe to call from `iecDrive::reset()` on the real-time IEC bus task; a drive persistently disabled via config (`enabled: 0`) correctly stays disabled across a RESET rather than springing back. Currently only wired up for `iecDrive`-family devices (drives 8-15, Meatloaf/30) — printer/network/clock devices can still be slept/woken by ID but aren't restored on RESET.
- **`run <script.sh>`** (`lib/console/Commands/CoreCommands.cpp`): the existing `run` command now recognizes a `.sh` argument as a script of console commands (one per line, blank lines and `#` comments skipped), executed via `esp_console_run()` directly rather than `console.runCommand()` — since `run` is already executing on the executor task, submitting back to itself would deadlock. Reports the first failing line. `run test` (the test suite) is unchanged.

## Recent Changes (July 20, 2026)

- **`mlConfig` auto-dirty-detection** (`lib/config-ml/mlConfig.h/cpp`): Removed `mark_config_dirty()`/`mark_devices_dirty()` and the stored dirty-flag fields. `is_config_dirty()`/`is_devices_dirty()` now hash the current `_extract_config()`/`_extract_devices()` output and compare against the hash captured at the last load/save, computed on demand rather than cached in a bool. `save()` hashes both sections up front and returns immediately (no filesystem access at all) if neither changed; a section that did change is written and its stored hash updated. Every call site that used to pair a `mark_*_dirty()` call with `save()` (the `config` console command, `led count`/`led brightness` persistence, `iecDrive::persistConfig()`) now just mutates `mlConfig.data()` and calls `save()` — a hand-forgotten `mark_*_dirty()` can no longer cause a silently-dropped write. Tradeoff: `is_dirty()`/`is_config_dirty()`/`is_devices_dirty()` each now cost a full `dump()` + MD5 of their section per call (the same cost `save()` already paid), so they're fine to check occasionally but not in a tight loop.
- **LED strip runtime pixel count** (`lib/display/led_strip.h/cpp`, `lib/console/Commands/DisplayCommands.cpp`): New console command `led count {0-255}`. `DisplayLEDs::set_count()` records a pending count; the actual buffer resize (`DisplayLEDs::resize()`) runs on the display task's next `service()` pass, since the pixel/DMA buffers are otherwise only ever touched from that task — resizing directly from the console task would race `rotate()`/`fill_all()`. `resize()` allocates the new pixel + DMA buffers first (leaves the old strip intact on allocation failure), swaps them under the SPI mutex, and repaints the idle pattern at the new size. `init()` now sizes the SPI bus `max_transfer_sz` for the 255-LED maximum up front, since the bus can't be reconfigured later. Fixed two latent out-of-bounds bugs this made reachable: `blink()` looped over the compile-time `RGB_LED_COUNT` instead of live `n_of_leds`, and `rotate()` did an UB `memmove` of size -1 at 0 LEDs (now returns early for `n_of_leds <= 1`).
- **LED strip settings persisted + loaded from mlConfig**: `led count`/`led brightness` (the global 3-arg form) now write `devices.led_strip.count`/`brightness` in `devices.json` via a small `persist_led_setting()` helper in `DisplayCommands.cpp`. `DisplayLEDs::start()` reads `devices.led_strip.enabled`/`count`/`brightness` from mlConfig before calling `init()` — `enabled: 0` skips the strip and its display task entirely; a missing `led_strip` key falls back to the compile-time `RGB_LED_COUNT` default (existing installs unaffected). Nothing else reads these settings at runtime — the per-pixel brightness console forms (`led brightness * {v}` / `led brightness {index} {v}`) intentionally aren't persisted, since the config key represents only the single global brightness.
- **`iecDrive::persistConfig()` / `reloadConfig()`** (`lib/device/iec/drive.h/cpp`): Helpers for a drive's `devices.iec.<devnr>` entry. `persistConfig()` writes `enabled` (from `isActive()`) and `url` (from `m_cwd->url`), and sets `type` only if absent so it doesn't clobber `iecMeatloaf`'s `"meatloaf"` type or a hand-edited value; other keys in the entry (`mode`, `media_stack`, `name`) are left untouched. `reloadConfig()` applies `enabled` via `setActive()` and `url` via `set_cwd()` (skipped if empty or already current) — a missing `devices.iec` section or per-drive entry leaves current state unchanged. `persistConfig()` is not yet called anywhere (deliberate follow-up: after a successful mount, or from a console command). `media_stack` isn't touched since no code implements the autoswap stack yet.
- **`reloadConfig()` boot-time crash fix — must run after `fnWiFi.start()`** (`src/main.cpp`, `lib/device/iec/drive.cpp`): `reloadConfig()` was first wired into `iecDrive::begin()`, called synchronously during `Meatloaf.setup(&SYSTEM_BUS)` → `IECBusHandler::attachDevice()`. On real hardware a drive with a persisted network URL (e.g. `fsp://meatloaf.cc/...`) hit `set_cwd()` → `MFSOwner::File()` → `getaddrinfo()` → `netconn_gethostbyname_addrtype()`, which asserts `tcpip_send_msg_wait_sem ... Invalid mbox` and hard-crashes — the LWIP tcpip task doesn't exist yet because `esp_netif_init()` (called inside `fnWiFi.start()`, itself called well after `SYSTEM_BUS.setup()` in `main_setup()`) hasn't run. `begin()` no longer calls `reloadConfig()`; instead `main_setup()` calls it explicitly right after `fnWiFi.start()`/`SessionBroker::setup()`, looping `Meatloaf.get_disks(i)->disk_dev.reloadConfig()` for `i` in `[0, MAX_DISK_DEVICES)` plus `Meatloaf.reloadConfig()` itself (device 30). **General rule**: any code path that can reach a network-scheme `MFile` (`fsp://`, `http://`, `smb://`, ...) — via `set_cwd()`, `MFSOwner::File()`, or a fresh session `connect()` — must not run before `fnWiFi.start()` in the boot sequence, even if it's only reachable for some device configs (local-only configs won't crash, masking the bug until a network URL is persisted).
- **`IECBusHandler::end()` + `sleep`/`wake` console commands** (`lib/bus/iec/IECBusHandler.h/cpp`, `lib/console/Commands/IECCommands.cpp`): `end()` is the counterpart to `begin()` — releases CLK/DATA to high-Z, disables the CTRL ATN→DATA hardware coupling if present, and detaches the ATN interrupt (clearing the static `s_bushandler` ownership pointer so a later `begin()` re-attaches it). `sleep`/`wake` console commands call `IEC.end()`/`IEC.begin()`. **`m_flags==0xFF` is NOT safe as a "bus disabled" sentinel** even though the constructor originally used it that way and a comment claimed `task()` checked it first: `task()` does many `m_flags|=`/`&=~` updates throughout its body (ATN/transaction state), so a `task()` call already in flight when `end()` writes `m_flags=0xFF` can clobber the sentinel back to a non-`0xFF` value via its own unrelated bitwise ops, silently un-disabling the bus on the next call — this is exactly what caused `sleep` to trigger a device-reset cascade and reconnect a persisted network mount immediately after "IEC bus disabled." printed. Fix: a dedicated `volatile bool m_enabled`, written ONLY by `begin()` (`true`, as its last statement) and `end()` (`false`, as its first statement) — nothing else in the class ever touches it, so it can't be corrupted by task()'s normal flag bookkeeping. `task()`'s very first line is now `if (!m_enabled) return;`, gating the RESET-pin check too (previously that block ran unconditionally on every call regardless of sleep state, calling every device's `reset()` whenever the RESET pin transitioned — the immediate, deterministic trigger behind the reported bug, not just a rare race).

## Recent Changes (July 19, 2026)

- **Class diagram docs (`docs/classes/`)**: complete coverage of ALL 364 project classes, one def file per class, organized into 13 aspect diagrams + 2 inheritance views + an overview. Pipeline: `gen_defs.js` parses every `lib/**/*.h` header into `defs/<Class>.mmd` (marker `%%gen` on generated files — edit a def and remove the marker to make it curated/never-overwritten; 46 curated defs carry ` - description` suffixes on non-obvious publics) plus `defs/_manifest.json` (class → header/bases/area); `gen_templates.js` regenerates `src/<area>.mmd` templates (auto `%%include` per class, inheritance edges, cross-area base stubs, hand content appended from `src/extra/<area>.mmd`) and ASSERTS every class appears in a diagram; `build.js` assembles the committed top-level `.mmd`; `build.js check` for staleness. All 16 diagrams render-validated with mermaid-cli (via Edge + PUPPETEER_EXECUTABLE_PATH, no Chromium download). See docs/classes/README.md.

## Recent Changes (July 18, 2026)

- **M2I support** (`lib/meatloaf/media/disk/m2i.h/cpp`, new; registered as `m2iFS` in meatloaf.cpp): MMC2IEC/sd2iec text index format — line 1 = 16-char disk title, then `T:DOSNAME.EXT :CBMNAME` lines (T = P/S/U file; D = DEL separator line — blank dosname, listed with size 0 but never loadable; '-' free slots dropped). Entry data lives in host files NEXT TO the .m2i; `M2IMStream::seekPath()` resolves the sibling URL (lowercase-filename fallback for case-sensitive filesystems — M2I comes from FAT) and `readFile()` delegates to that file's stream. The whole index is parsed once in `readHeader()` (files are a few hundred bytes): parsing is line-based at the ':' separators, NOT fixed-width — real-world files have unpadded CBM names, a UTF-8 BOM before the title, extension-less dosnames, and '/' inside CBM names (escaped as '\\' in listings like T64). Read-only. All 314 archive samples parse. `resolveEntry()` locates each entry's host file once (exact dosname, then lowercase — the case fallback applies to LISTING and load alike) and caches its URL + size in the entry; listings show real sizes and `seekPath()` reuses the cached URL. Candidates are validated with `MFile::exists()` (the filesystem's REAL check), NOT by opening a stream — network opens can be lazy (`fsp_fopen` succeeds for any name and only `fsp_stat` fails), which silently accepted wrong-case names.
- **`FSPMFile::exists()` fix** (`lib/meatloaf/network/fsp.cpp`): it stat'd `pathInStream` — which is EMPTY for a plain FSP file (only set for paths inside containers) — so existence was never actually checked over FSP. Now stats `path`, matching `isDirectory()`. Affected anything relying on `exists()` over FSP (drive open checks, M2I sibling resolution, WebDAV).

- **Tape engine replaced: wav2prg → TAPClean** (`components/tapclean/` new, `components/wav2prg/` removed, `lib/meatloaf/media/tape/tape_decoder.h/cpp` rewritten): TAPClean 0.39 (Final TAP 2.76 lineage, GPL v2+) vendored from `C:/Users/jjohn/source/tapclean` as an in-memory analysis library. Motivation: corpus test over `.data/media/tap/` (35 real tapes) — TAPClean fully recognized ~20 commercial tapes (Cyberload, Visiload, US Gold, Novaload, Freeload, ...) where wav2prg only got the Kernal boot chunk or garbage; wav2prg was better only on the 6 Turbotape-64-fast tapes, so that loader was ported as a new TAPClean scanner (`src/scanners/turbotape_fast.c`, ft entries `TTFAST_HEAD/TTFAST_DATA`, tp/sp/lp = $0E/$0B/$12, accepts header type $61) — extraction verified byte-identical (md5) to wav2prg's.
- **Vendoring diffs** (all under `#ifdef TAPCLEAN_EMBEDDED`): CLI/report/clean/persistence/tap2audio code compiled out of `main.c`; 1.36 MB of static BSS heap-ified (`info` 1 MB→64 KB heap since it is reset per block in `describe_blocks()`, `lin`/`tmp`, `cbm_program`, `prg[]` all allocated PSRAM-first by `tapclean_init()`); `database_make_prg_db()`'s 8 KB stack array heap-ified; `prg_t` gained `blkidend` so the API can report where a united program ends on tape. Public API: `components/tapclean/include/tapclean_api.h` (`tapclean_load_buffer` takes ownership of a malloc'd image, DC2N auto-converted; `tapclean_analyze_tap(unite)`; block/prg accessors; `tapclean_duration_ms`/`offset_at_ms`). Engine is global-state — NOT thread-safe; `TapeDecoder` serializes with a static mutex.
- **`TapeDecoder` rewrite**: whole image → PSRAM buffer (DMP/HTAP/TAP-v2 stream-converted to TAP v1 first, using the old proven pulse-walk; halfwave pairs summed), one TAPClean scan at `open()`, entries copied out (headers folded in for names — a `_DATA` name suffix is stripped; CBM/turbo repeat copies deduped by identical content), then `tapclean_unload()` frees the image before `open()` returns. `nextProgram(from_offset)` serves from the entry list; `offsetAtTime()` snaps to the program grid. Tape decode now effectively requires PSRAM. Corpus result: 27/33 real tapes produce checksum-verified programs (identical CRCs to wav2prg where both worked); failures are tapes neither engine handles (Defender of the Crown, 720 Degrees) or truncated/header-only images (Crystal Castles). NOT hardware-tested yet: the whole scan cost lands on the first directory request (PC times suggest roughly 5–60 s on ESP32 for 0.2–3 MB tapes, one-time per tape open).
- **Payload-only tape listing**: a CBM (Kernal-loaded) entry that a non-CBM entry follows is a turbo-loader boot stub — dropped from the listing, its name (the game's name) transferred to the following payload (e.g. atari collection lists 12 named game payloads instead of 24 boot+payload pairs). Pure Kernal tapes (all entries CBM, e.g. Defender 64) keep every entry. Filter lives in `TapeDecoder::harvestEntries()`; `tapclean_prg_t.is_cbm_data` was added to the API for it. Unnamed entries list under the media file's name with NO load-address suffix (duplicates resolve positionally — loads search forward from the current tape position).
- **Shared tape state (`TapeState`, tap.h/tap.cpp)**: `MFile::getSourceStream()` creates a FRESH decoded stream per open while directory listings use the ImageBroker instance — so the decoder + datasette position (`tape_pos`/`current`) moved into a `TapeState` shared via a weak_ptr registry keyed by container URL; `TAPMStream` members are references aliasing into it (declaration order matters for the ctor init list). This makes `LOAD"*",8` and console `cat *`/`hex *` serve the program at the current tape position after a listing, and prevents a full TAPClean re-scan on every file open.
- **`_MEAT_NO_DATA_AVAIL` sentinel fix (meatloaf.h / meat_buffer.h)**: the "no data available" sentinel for non-blocking stream reads was `std::ios_base::eofbit` (== 2), so ANY read legitimately returning 2 bytes was misread as NDA by `mfilebuf::underflow()` — the bytes were dropped, no `setg()` ran, and the sentinel leaked to `std::istream::uflow()` which dereferenced past `egptr` and pushed `gptr` beyond it; the `gptr() == egptr()` refill guard then never fired again and reads streamed unbounded heap memory (symptom: `hex *` on a tape entry dumped the entry then endless heap contents incl. `BAAD5678`/`ABBA1234` heap canaries). Sentinel is now `0xFFFFFFFEu` (int -2; distinct from EOF -1 and every byte count), `ndabit` stays `eofbit` (stream-state semantics unchanged — `iec_pipe.h` `nda()` checks still work), and both underflow guards are `>=` so a pointer slip can never serve past the buffer.
- **Progressive tape scanning**: no tape format is fully downloaded before listing. `TapeDecoder::open()` only parses the header; `nextProgram()`/`offsetAtTime()`/`totalMs()` fetch and scan a growing prefix window (512 KB of CONTAINER bytes, then doubling, tail merged under 128 KB) on demand via `extendScan()`/`fetchTo()`/`scanWindow()`. DMP/HTAP/TAP-v2 sources are converted to TAP v1 ON THE FLY as they stream in (`fetchTo` pulls values via `nextValue` through a 16 KB stream window and appends v1 pulses via `appendValue`; the synthesized v1 header's size field is patched per window; growable buffer since long pauses expand; entry offsets refer to the converted image). The engine BORROWS the image buffer (`tapclean_load_buffer_ref` + `tapclean_tmem_borrowed` flag in main.c — unload skips the free), so each window re-scan needs no copy; `entries` is rebuilt per window and the LAST entry of a partial window is withheld until a later entry or the tape end confirms it complete (a window-truncated block can never be served wrong — corpus-verified identical results to the full scan, and a synthesized pacman DMP decodes byte-identical through the streamed conversion). Fetch/convert failures well short of EOF leave state intact: the next directory request resumes where the transfer stopped. Once fully scanned the image buffer is freed (same transient memory model).
- **Scan speed + progress**: four mechanisms keep tape listing fast and visibly alive: (1) `idloader()` gained a code-signature match for the Turbo Tape 64 fast stub (`LID_TTFAST`) — identified tapes scan with just pause+CBM+that loader instead of ~90 scanners; (2) early scan exit (embedded-only, in `database_add_blk_def_ex`): when found data blocks + pauses account for ≥97% of the tape, `aborted` is set and `search_tap()` skips the remaining scanners (cleared in `tapclean_analyze_tap`; corpus-verified zero losses); (3) `readttbit()`/`find_pilot()` call `tapclean_scan_yield()` every ~262K reads — `vTaskDelay(1)` feeds the task watchdog (a minutes-long CPU-bound scan otherwise looks locked up) and prints a progress dot; (4) the image is bulk-read straight into the buffer (no 4 KB window hops) with KB progress via `Debug_printv`, and the per-scanner `msgout()` names print as scan progress (`quiet` stays FALSE). For network tapes, `#cache=sd` remains the way to avoid re-fetching the image.
- **Engine memory model (lazy, PSRAM-only, transient)**: nothing is allocated at boot. `tapclean_init()` (called from the first `tapclean_load_buffer`) heap-allocates every engine structure PSRAM-first — `info`/`lin`/`tmp`/`cbm_program`, both databases (`blk` pointer array + `prg`), the `tap` struct (macro `tap` → `(*tapclean_tap)` in mydefs.h) and the writable `ft[]` format table (copied from a const flash `ft_defaults`). mydefs.h also redirects the engine's `malloc()` to `tapclean_psram_malloc()` (tapclean_alloc.c) so the thousands of small scan allocations (2000 blk_t structs ≈ 176 KB, every scanner's `dd` buffer) go to PSRAM instead of exhausting internal DRAM (≤512 B allocations are internal by default). After each scan `TapeDecoder::analyzeImage()` calls `tapclean_shutdown()` — the engine holds ZERO memory between scans; only the decoded programs (in the shared `TapeState`) stay resident while a tape is mounted. This dropped tapclean's static internal-RAM cost from ~21.5 KB to ~4.2 KB (firmware static RAM 123,280 → 105,968 B) — the original static footprint had eaten the boot margin and `execAcquire()` could no longer create the 16 KB console exec task.
- **Flash-text budget + PIO -O gotcha**: adding the engine overflowed `iram0_2_seg` (the ESP32's ~3.3 MB flash-text window) by ~8 KB and DRAM by ~3 KB. Fixes: tapclean globals `tmp`/`debug` renamed via mydefs.h macros (collided with lib/utils and lib/sam), `ldrswt[]` made const in the embedded build (~4.4 KB DRAM → flash), and tapclean + sqlite3 compiled `-Os` — **via `#pragma GCC optimize("Os")`** in `components/tapclean/src/mydefs.h` and `components/sqlite3/private_include/config_ext.h`. The PlatformIO ESP-IDF builder honors `target_compile_definitions` but silently strips per-component `-O` from `target_compile_options` (build.ninja shows the flag; the compile doesn't use it — verified by identical object sizes after a full clean). Pragma savings: sqlite3 622→560 KB, tapclean 161→146 KB text. Result: firmware links with Flash 41.9%, RAM 37.6% on lolin-d32-pro.

## Recent Changes (July 13-15, 2026)

- **Streamed D64-family file writing** (`lib/meatloaf/media/disk/d64.h/cpp`): `seekPath()` in write mode creates files; blocks are claimed one at a time (`beginFileWrite`/`writeFileNew`/`finalizeFileWrite`), each written with its T/S link once the next block is known; the directory entry (first free slot, or a new directory block honoring the directory interleave) is committed at `close()` when the block count is known. `SAVE"@:file"` scratches and reuses the slot. Failures deallocate every claimed block. BAM helpers rewritten generically over `block_allocation_map` (fixes a double-offset bug that pointed all BAM access one track off; supports count-byte and bitmap-only records). `getNextFreeBlock()` implements the physical-disk algorithm (near directory track first, same-track interleave, move outward, other side, full sweep). `blocksFree()` uses `getTrackFreeCount()`. Fixes: D81 side-2 BAM sector 0 → 2 (was the header sector!), DNP BAM byte_count 8 → 32, name lookup skips scratched entries, removed UB `seekFreeEntry()`.
- **Subdirectory navigation core** (`d64.h/cpp`): `seekDirectory()`/`resolvePath()`/`enterDirectory()` walk '/'-separated in-image paths. CMD native `DIR` entries and 1581 `CBM` sub-partitions both enter via their header block (bytes 0/1 = directory chain). Listing entry URLs now include the in-image path. `exists()`/`isDirectory()`/`rewindDirectory()` use the walk.
- **DHD — CMD HD images** (`media/hd/dhd.h/cpp`, new): see Important Notes above. Partition table read from the system partition (64 KiB-boundary scan for the CMD HD boot magic at +$5F0; entries: type +$02, 16-byte name +$05, 3-byte BE start/size LBA +$15/+$1D). `iecDrive::changePartition()` implements `CP`.
- **HDD — IDE64 CFS rewrite** (`media/hd/hdd.h/cpp`): structs corrected against the real CFS 0.11 spec (16-byte names; LBA = `(b0&0x0F)<<24|b1<<16|b2<<8|b3`; file size at $10, data tree at $14, 3-char type at $19; partition root-directory pointer at +$1C). Partitions listed at image root (default partition fallback for bare paths), subdirectories, multi-sector directories via the sliced NEXTS pointer (2-bit slices across the 16 entry pointers), and full balanced data-tree traversal (depth from file size, SLICE-assembled next-tree pointers, holes read as $00, one-sector tree cache). Read-only.
- **Tape support — wav2prg port** (`components/wav2prg/`, `lib/meatloaf/media/tape/`): WAV-PRG 4.2.1 core + all 41 loader plugins + 29 observer modules vendored with static registration (`WAV2PRG_OBSERVER` gained a name argument; 64 KB `program_block` moved off the stack; incremental `wav2prg_continuation` mode added: analysis stops after each kept block and the loader/observer chain resumes on the next call). `TapeDecoder` streams pulses from the container through a 1 KB window — TAP v0/v1/v2, DC2N DMP (16-bit samples, 0xFFFF overflow, counter-rate downsample), HTAP per the Manosoft V0/2.0 spec (signed 16-bit halfwaves in 0.5 µs ticks; pauses `0000 0000` + 32-bit µs). `TAPMStream`/`TAPMFile` implement the sequential listing, `.idx` sidecar (with new optional `:<length>` field — old files still parse), `buildIndex()`, and the settable tape counter. `tapFS` handles `.tap/.dmp/.htap`; the old bespoke `media/tape/loaders/` stubs were removed.
- **Drive status additions** (`drive.cpp`): `ST_DISK_FULL` (72), `ST_DIR_ERROR` (71), `ST_PARTITION_SELECTED` (02), `ST_PARTITION_ILLEGAL` (77) messages; `T-C`/`T-I` tape commands beside the RTC `T-R`/`T-W`.

## Recent Changes (July 4, 2026) — final verified state

All items below were re-landed **one at a time with a hardware test between each** after a full revert to the pre-optimization baseline; the July 2–3 iterations that led here (lazy REPL watcher, 16 KB per-connect session task, 307-redirect handover, TCP window caps, 32 KB SPIRAM reserve, 16 KB httpd stack) are superseded and their sdkconfig experiments reverted (`TCP_WND`/`TCP_SND_BUF` back to 65534, `SPIRAM_MALLOC_RESERVE_INTERNAL` back to 512). **The reserve was reinstated at 32768 on 2026-08-09** after it was measured to be the difference between a working and a failing SD write path — see the August 9 entry; that part of this revert no longer holds.

- **Console executor architecture** (`Console.h/cpp`, `tcpsvr.h/cpp`, `NetworkCommands.cpp`, `main.cpp`): see the "Console/task-stack architecture" Important Note. Key facts: task stacks are internal-DRAM only (no PSRAM fallback, proven empirically); all commands run on a refcounted 16 KB `console_exec` task; I/O shells are small persistent boot-created tasks; `exit` is intercepted shell-side so it works without the executor; the executor adopts the TCP stdout tee for remote-origin commands; `runCommand` retries executor creation so consoles self-heal when memory frees.
- **TCP console listener resilience** (`tcpsvr.cpp`): the listener never exits on errors — socket/bind/listen/accept failures close the fd (close-before-rebind prevents a leaked fd holding the port in LISTEN with nobody accepting → `EADDRINUSE` forever), delay 1 s, retry. `start()` is idempotent; `stop()` (WiFi drop) closes sockets but leaves the task alive to rebind. Session hand-off via task notifications to the persistent 4 KB `tcp_session` worker.
- **Internal-RAM budget** (`iec.cpp`, `sdkconfig.lolin-d32-pro`): `bus_iec` stack 32768 → 20480 (ps HWM showed <800 B used; the 32 KB was an unmeasured safety bump from the dhansel-driver switch); `CONFIG_ESP_WIFI_STATIC_RX_BUFFER_NUM` 16 → 10 + `RX_BA_WIN` 32 → 16 (~10 KB internal freed; dynamic RX buffers live in PSRAM via `TRY_ALLOCATE_WIFI_LWIP`). Result: ~24 KB internal free at idle with web + both consoles + IEC coexisting — previously httpd and the console executor could not run simultaneously.
- **WebDAV transfer speed** (each step tested individually):
  1. `TCP_NODELAY` on every accepted httpd socket (`httpd_open_fn`) — Nagle held httpd's separate status/header/chunk writes for the client's delayed ACK, taxing every round trip.
  2. `config.lru_purge_enable = true` — with the pool full of idle keep-alive connections (a browser alone holds ~6), new clients were refused; LRU purge closes the oldest idle session instead. This is what makes browser + WebDAV client coexist.
  3. WebDAV 404 fast path (`webdav_handler`): non-GET errors return the bare status line — the HTML error page cost 3–4 LittleFS opens per PROPFIND miss, and bulk uploads PROPFIND every file before its PUT. Browser GETs keep the HTML page.
  4. `doGet`/`doPut` chunk size 8192 → 16384 (PSRAM buffer).
  5. Persistent connections: removed `Connection: close` from `Response::setDavHeaders()` — no TCP handshake + slow-start per request. Safe now because of (2) and the internal-RAM budget above; when this was first tried on the old memory baseline it exhausted internal heap (lwip queues TCP windows in internal RAM) and newlib aborted in `lock_init_generic` on a failed FILE-lock mutex allocation.
  - Flash (LittleFS) program speed is the remaining bottleneck for uploads to `/`; uploads to `/sd` are faster.
- **Web server lazy start** (unchanged from July 2, still current): `www_lazy` bare listener holds port 80 until first access, then starts httpd and transparently proxies the already-accepted connections to it over loopback (`CONFIG_LWIP_NETIF_LOOPBACK=y`; a 307-redirect handover failed for browsers' parallel connections and redirect-blind WebDAV clients). Requires `SO_REUSEADDR` on the lazy socket + `CONFIG_LWIP_SO_REUSE=y`.

## Recent Changes (June 22, 2026)

- **`gzip` console command** (`lib/console/Commands/VFSCommands.cpp`): New command `gzip <source> [dest.gz]` compresses any file to gzip level 9 using a 32 KB PSRAM-backed buffer. Prints progress every 512 KB. Available on flash and SD; not guarded by `SD_CARD`. Uses `<zlib.h>` (component `components/zlib/`).
- **`unzip` console command** (`lib/console/Commands/VFSCommands.cpp`): New command `unzip <archive> [dest_folder]` extracts any libarchive-supported format (zip, tar, gz, bz2, 7z, rar, etc.) to a destination directory. Prints each entry with its uncompressed size; shows byte-level progress every 256 KB for entries ≥ 512 KB. Reports total entries and total bytes on completion. Uses `archive_read_open_filename` + `archive_write_disk`. Guarded by `#ifndef MIN_CONFIG` (libarchive excluded from slim builds).
- **`updatedb` auto-compress** (`lib/console/Commands/VFSCommands.cpp`): `updatedb_compress_gz()` is now called at the end of `updatedb_fts_rebuild()` so `/sd/.locate.gz` is always regenerated after both `updatedb start` (full scan) and `updatedb fts` (standalone FTS rebuild). Upgraded to a 32 KB PSRAM buffer with 512 KB progress intervals. Forward declaration added so `updatedb_fts_rebuild()` can call it before the definition.
- **Proxy Referer fallback** (`lib/www/proxy/proxy.cpp`): When no `X-Referer` header is supplied, `Referer` is set to the stored proxy base URL if one is active, otherwise falls back to `target_url` itself. `#base=1` URL fragment signals `proxy_handler` to store the origin as the active proxy base; fragment is always stripped before the upstream request is made.

## Recent Changes (June 18, 2026)

- **`lib/www/` restructure**: Renamed `cHttpdServer` → `HttpServer`, `oHttpdServer` → `httpServer`. Deleted all `httpd_*.h/cpp` files. Created `web_server.h/cpp` for the lifecycle class; `proxy/proxy.h/cpp`, `ws/ws.h/cpp`, and `webdav/handler.h/cpp` for sub-modules as free functions. Moved `ws_command.h/cpp` into `lib/www/ws/`. Updated `lib/hardware/fnWiFi.cpp` and `lib/console/Commands/NetworkCommands.cpp` to use the new names and headers.
- **HTTP proxy** (`lib/www/proxy/proxy.cpp`): Added `/proxy?<url>` GET/POST handler. Probes a known set of request headers (preferring `X-<Name>` over `<Name>` to support CORS-restricted clients), forwards them stripped of the `X-` prefix, streams the upstream response body back. Uses `esp_http_client` streaming API: `open()` → optional `write()` for POST body → `fetch_headers()` → `read()` loop.
- **SQLite scan DB fix** (`lib/console/Commands/VFSCommands.cpp`): `sqlite3_close(db)` moved above the `updatedb_fts_rebuild()` call so `sqlite3_shutdown()` inside the rebuild succeeds and the PSRAM allocator swap takes effect.
- **`locate` wildcard fix** (`lib/console/Commands/VFSCommands.cpp`): Patterns with a leading wildcard or `?` skip FTS (FTS5 only supports trailing `*`) and go directly to LIKE. FTS is still tried first for plain terms; LIKE fallback runs when FTS returns 0 results.
- **FTS progress output fix** (`lib/console/Commands/VFSCommands.cpp`): Progress lines changed from `\r` to `\r\n` so serial buffers flush on each line.

## Recent Changes (June 13, 2026)

- **`MFile::exists()` base class fix** (`lib/meatloaf/meatloaf.cpp`): Changed default `exists()` to use `stat()` for local paths (empty `scheme`) so media-extension filesystems (D64, archive, etc.) that set `_exists = true` in their constructors no longer falsely report existence for non-existent files. Network paths (non-empty `scheme`) continue to use `_exists`.
- **WebDAV media file false-existence fix** (`lib/www/webdav/webdav_server.cpp`): Added `webdav_mfile()` helper replacing all `MFSOwner::File()` calls for local paths in WebDAV operations. Helper logic: for paths with `://` use `MFSOwner::File()` directly; for bare paths call `MFSOwner::File()` first — if result has a non-empty `scheme` (i.e. a `.config` base_url redirect resolved to a network URL), return that; otherwise fall back to `FlashMFile` so `.d64`, `.gz`, `.zip`, etc. check real on-disk existence via `stat()`. Applied to `doPropfind`, `doProppatch`, `doGet`, `doCopy`, `doMove`, `doMkcol`, `mfile_copy_recursive`. (`doPut` and `doHead` were fixed earlier with an inline `://` guard.)
- **Config/devices JSON structure change** (`lib/config-ml/mlConfig.cpp`): Split changed — `config.json` stores everything except the `"devices"` key; `devices.json` stores `{"devices": {"iec": {...}, "ps2": 0, ...}}`. Previously the outer key was `"iec"` wrapping `"devices"`. Updated `_extract_config()`, `_extract_devices()`, `load()`, and dirty-flag selection in `SystemCommands.cpp`.
- **HTTP `send_http_error()` status code fix** (`lib/www/web_server.cpp`): Function was never calling `httpd_resp_set_status()`, so all error responses were sent with HTTP 200 OK status. Added switch/set at the top of the function for 404, 500, and generic errors.
- **HTTP server `.config` redirect fallback** (`lib/www/web_server.cpp`, `send_file()`): After a flash open fails, falls back to `MFSOwner::File(uri)` so paths under `.config`-configured mount points (e.g. `/zimmers.net/pub/00INDEX` with `base_url=ftp://zimmers.net`) are fetched from the network URL rather than returning 404.
- **`FlashMFile::isDirectory()` fix** (`lib/meatloaf/device/flash.cpp`): Was ignoring the `stat()` return value; uninitialized `info.st_mode` on failure could be misread as a directory. Fixed to return false when `stat()` fails.
- **`cat` EOF fix** (`lib/console/Commands/VFSCommands.cpp`): Classic C++ `get()`/`eof()` ordering bug — `get()` on the last valid byte does not set eofbit until the next empty read, so the EOF sentinel was printed. Fixed with an `if(!istream.eof())` guard after each `get()`.

## Recent Changes (June 10, 2026)

- **Boot loop fix** (`lib/display/lcd.h`, `lib/display/lcd.cpp`): Added `#ifdef PIN_TFT_MOSI` guard so HAGL is only included and `hagl_init()` only called on boards that define display pins. A no-op stub `DisplayLCD` class is compiled for all other boards, preserving call-site compatibility. Root cause: IDF 5.5→5.4 sdkconfig regeneration injected HAGL Kconfig defaults (CS=14) conflicting with `PIN_ETHERNET_RESET=14` on the freenove board.
- **Systematic console baudrate fix** (all `sdkconfig.*` files, `sdkconfig.defaults`, `sdkconfig.defaults.esp32s3`): All boards were using `CONFIG_ESP_CONSOLE_UART_DEFAULT` at 115200 baud; monitor is configured at 2 Mbps. Fixed all boards to `CONFIG_ESP_CONSOLE_UART_CUSTOM=y` at 2000000 in both the modern and legacy compat blocks. Both defaults files now include the complete four-line console block.
- **UART clock source fix** (`lib/console/console_settings.c`): Changed clock source from `UART_SCLK_REF_TICK` (1 MHz, max ~250 kbps) to `UART_SCLK_DEFAULT` (APB 80 MHz on ESP32, XTAL 40 MHz on S3). `UART_SCLK_REF_TICK` physically cannot generate 2 Mbps — the divider would be 0.5. Root cause of garbage console output on lolin-d32-pro after the baudrate fix.
- **HAGL pin defaults** (`sdkconfig.defaults`, `sdkconfig.defaults.esp32s3`, all non-display board sdkconfigs): All six `CONFIG_MIPI_DISPLAY_PIN_*` defaults set to -1. Prevents GPIO conflicts when IDF regenerates a sdkconfig for a board without a display.
- **`CONFIG_FREERTOS_TASK_CREATE_ALLOW_EXT_MEM=y`** (all PSRAM board sdkconfigs, `sdkconfig.defaults`): ⚠️ **SUPERSEDED — this option does not do what this entry claimed.** It was added believing it enables PSRAM fallback for FreeRTOS task stack allocation. It does not: it is not an effective option on this IDF, and `xTaskCreate`/`xTaskCreatePinnedToCore` still allocate stacks from internal DRAM only and still fail with `ESP_ERR_NO_MEM` under fragmentation (proven empirically July 3 2026 — 16 KB *and* 6 KB task creations failed with 3.7 MB PSRAM free). The key is left in the sdkconfigs but must not be relied on. See "Task stacks are internal-DRAM only — there is NO PSRAM fallback" under *Internal Heap and PSRAM Allocation*, and the July 22 2026 console/task-stack entry. The `esp_ping_start(NULL)` hard fault was really fixed by the `esp_err_t` return check in the same June 10 entry below, not by this key.
- **Ping command hardening** (`lib/console/Commands/NetworkCommands.cpp`): Added `esp_err_t` check on `esp_ping_new_session()` with a clean error message on failure. Fixed inverted `esp_ping_delete_session` / `esp_ping_stop` call order (delete before stop caused use-after-free). Removed the 4096-byte task stack override (restores the 2048-byte IDF default).
- **`mlConfig` PSRAM allocator** (`lib/config-ml/mlConfig.h`, `mlConfig.cpp`, `lib/console/Commands/SystemCommands.cpp`): Added `PsramAllocator<T>` and `psram_json` (`nlohmann::basic_json` with PSRAM allocator). `MeatloafConfig::_data` changed from `nlohmann::json` to `psram_json` so all JSON node allocations (map entries, array slots, string objects) land in PSRAM instead of internal DRAM. Falls back to internal heap on boards without SPIRAM.
