# Fast loaders in the shared IRAM Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Every fast loader's timed code runs from the shared IRAM region, so it takes IRAM only while that loader is in use.

**Architecture:** One image for each loader, or for each group of loaders that share a byte routine, in the overlay that the proof made (`iec_overlay.ld`). A session function loads its image once it holds the bus, before the first timed call; `task()` puts standard serial back when no loader is active. The flash copies are packed behind a small directory instead of 4 KB slots.

**Tech Stack:** ESP-IDF through PlatformIO, GNU ld overlays, Python 3 (`unittest`), Unity, the ESP32 emulator.

**Spec:** `docs/superpowers/specs/2026-12-30-iec-protocol-swapping-design.md` (step 3 of its order of work)

## Global Constraints

- Only code that is in IRAM today moves. Its instructions stay the same; only addresses differ.
- The ATN response, the wait functions, `parallel.cpp` and the copy function stay resident.
- Host-mode code is not touched here; Fast Serial host mode is built on another branch.
- Standard serial is in the region at boot, after RESET and when a session ends.
- An ATN that cancels a loader does not run that loader's own clean-up, as today.
- The region ends below 0x40378000 on the ESP32-S3, and an image is at most 4096 bytes.
- The build fails if an image is too big, or if resident code or another image refers to it.
- No board is available: everything here is checked by tests, by comparing machine code and in the emulator.

## Review Focus

- A loader with a second entry (Transwarp's trampoline and boot, Spindle 2 to 3, GEOS stage 1 to 2): each entry finds its image loaded.
- A build without `EXTRA_FASTLOADERS`: the loader images are empty, and boot and `iec region` still work.
- Host mode that takes the bus during a loader transfer: the image is loaded again before the next block.
- ATN in the middle of an Epyx, FC3 or AR6 transfer: standard serial is back before the next byte outside ATN.
- "Not ready" signals (AR6 CLK low, FC3 and Hypra-Load DATA low) are given before the copy, not after it.

---

### Task 1: Packed flash table

**Files:** `lib/bus/iec/iec_image.h`, `iec_region.cpp`, `iec_region_store.cpp`, `iec_region_s3.cpp`, `tools/iec_image_store.py`, `iec_overlay.py`; tests `test/tools/test_iec_image_store.py`, `test/tools/test_iec_region_s3.py`, `test/native/test_iec_image`

**Interfaces:** Produces `iecImageStart(uint32_t)`, `iecImageWords(uint32_t)`, `iecImageStored(uint32_t)`, `IEC_IMAGES(X)`, `IEC_IMAGE_COUNT`, `iecImageName(IECImage)`, `iecIsLoaderImage(IECImage)`, `iecTransferImage(bool jiffy, bool dolphin, bool speeddos)`; `store_images(elf, sections, symbol)`; `image_sections(linker_script)`.

- [x] Tests first: directory entries `start << 16 | words`, packed images, an image without code has length 0, full table, second run, no code at all, the section list read from the linker script.
- [x] Implement; run `python3 -m unittest discover -s test/tools` and `pio test -e native -f native/test_iec_image`: pass.

### Task 2: Loader images

**Files:** `lib/bus/iec/iec_overlay.ld`, every file with timed code in `lib/bus/iec/protocol/`, `lib/bus/iec/IECBusHandler.cpp`, `lib/bus/iec/IECHost.cpp` (`regionTest()` only), `lib/console/Commands/IECCommands.cpp`; test `test/tools/test_iec_image_calls.py`

**Interfaces:** Consumes Task 1. `IEC_IMAGE_CODE(<section>, name)` marks timed code.

- [x] Test first: the linker script and `IEC_IMAGES` list the same images; every way from outside to timed code passes `m_region.load()` of its image, or one of the two functions that load by protocol (`busPass()`, `handleFastLoadProtocols()`).
- [x] Mark the code. Shared images: `clocked` (`clocked.cpp`, Krill, Booze, Bitfire, Spindle, Sparkle), `geos` (GEOS and Wheels), `n0sd0s` (file read, IFFL, Snapload), `uload3` (ULoad3, ELoad1).
- [x] Load: at the end of `fastLoadRequest()`, at the start of `handleFastLoadProtocols()`, and in each session function after the ATN interrupt is off and the busy signal is given, before the first timed call.
- [x] Back to standard: at the end of `task()`, when a loader image is loaded and no loader is active.
- [x] `iec region` copies and compares every image; `iec state` names every image.
- [x] Show that the test fails when any one of the session loads is removed.

### Task 3: Builds and the emulator

- [x] Build `lolin-d32-pro` and `esp32-s3-devkitc-1` before and after; compare every moved function with `tools/compare_functions.py`; record IRAM, flash and image sizes.
- [x] Set the table size from the real sum, with about 1 KB spare.
- [x] Break it on purpose: an image over 4096 bytes, and a call from resident code. Both must stop the build.
- [x] Emulator, both chips: boot, `iec state`, `iec region` over all images with 0 bad.
- [x] A build without `EXTRA_FASTLOADERS` links.

### Task 4: Documentation

- [x] `AGENTS.md` (IRAM notes), `docs/loaders/README.md`: how a loader gets its image, new numbers.
- [x] The board retests go in the pull request: one real load with each loader family.
