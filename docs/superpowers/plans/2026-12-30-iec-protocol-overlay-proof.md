# IEC Protocol Overlay Proof Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Run the timed code of standard serial, JiffyDOS and host mode from one shared IRAM region, on the original ESP32 and the ESP32-S3, and measure whether switching is fast and safe enough to move the other protocols.

**Architecture:** A small linker script puts the three images in an overlay right after the interrupt vectors, and a script after the link stores their bytes in a flash table. `IECBusHandler` owns an `IECRegion` that copies an image in when it is needed, and an `IECRegionGate` that keeps the bus task and the host task from using the region at the same time. Timed code does not change, only the section it is placed in.

**Tech Stack:** C++17, ESP-IDF 5.5.3 through PlatformIO, GNU ld, Python 3 standard library, Unity native tests.

**Spec:** `docs/superpowers/specs/2026-12-30-iec-protocol-swapping-design.md`. This plan covers step 1 of its "Order of work" and nothing else. The protocol interface, the per-protocol headers and Fast Serial get their own plans after the proof.

## Global Constraints

- Pass mark, for each chip on its own: over 10,000 switches with Wi-Fi traffic, the slowest copy takes at most 500 us, no transfer fails, and a standard and a JiffyDOS load each take at most 1% longer.
- If the mark is missed: standard and JiffyDOS stay resident together, and only other protocols swap. If the region cannot be written on a real S3: S3 boards keep all images resident. If the overlay cannot be built reliably: stop and report. Never switch to copying ordinary functions.
- Timed code moves unchanged. Only addresses may differ in its disassembly.
- A switch happens only between bytes, never in timed code. The ATN interrupt, `atnRequest()`, `receiveIECByteATN()`, `waitTimeout`, `waitPinDATA`, `waitPinCLK`, `delayMicrosecondsISafe`, `isResetPinIdle`, `isATNIdleFiltered` and `parallel.cpp` stay resident.
- IRAM is written only as aligned 32-bit words, followed by `memw` and `isync`.
- The build fails if an image does not fit, if an image refers to another image, or if resident IRAM code refers to an image.
- No `#if` on a board or platform macro in shared code, except around a whole file for one platform.
- New source files start with the GPL v3 header from `AGENTS.md` (year 2026). Test files need none.
- After adding a file under `lib/bus/iec/`, delete `.pio/build/<env>/CMakeCache.txt`.
- `platformio.ini` is not in git. Build settings go in `platformio.ini.sample`; copy it again after a change.
- Nothing in the repository, a commit or a pull request names an AI tool or its vendor.

## Review Focus

1. **A host command typed while the computer is loading.** Expected: it waits until the bus task is out of the region, at most 2 s, then runs or fails with a message. Never a crash. (Task 5, Steps 1 and 6)
2. **A host command that fails, for example with no drive attached.** Expected: standard serial is loaded again and the next load works. (Task 5, Step 6)
3. **`iec sleep` and `iec wake` during a transfer.** Expected: `begin()` does not copy over code that is running. (Task 4, Step 3)
4. **A build whose post-link step did not run.** Expected: the firmware says so at start-up and stops, instead of running a region full of zeros. (Task 3, Steps 1 and 5)
5. **RESET during a JiffyDOS transfer.** Expected: standard serial is loaded and the next standard load works. (Task 4, Step 3, and Task 7)

## Files

| File | Responsibility |
|---|---|
| `lib/bus/iec/iec_image.h` | image names, which image a transfer needs, and the gate. No ESP-IDF headers, so it is natively testable |
| `lib/bus/iec/iec_region.h/.cpp` | copies images, checks them, keeps copy times |
| `lib/bus/iec/iec_region_store.cpp` | the flash table that the post-link step fills |
| `lib/bus/iec/iec_region_s3.cpp` | makes the region writable on the S3 and locks protection. Whole file for one chip |
| `lib/bus/iec/iec_overlay.ld` | the overlay |
| `iec_overlay.py` | PlatformIO hook: linker script and post-link step |
| `tools/iec_image_store.py` | moves image bytes inside the ELF. Standard library only |
| `tools/compare_functions.py` | compares a function's disassembly in two ELFs |

---

### Task 1: Store the images in the ELF

**Files:**
- Create: `tools/iec_image_store.py`
- Test: `test/build/test_iec_image_store.py`

**Interfaces:**
- Produces: `store_images(elf: bytearray, sections: list[str], symbol: str, slot: int) -> list[tuple[str, int, int]]`. Changes `elf` in place and returns `(section, address, size)` for each. Raises `ValueError` with the section's name in the message.
- Produces: command line `iec_image_store.py <elf> <symbol> <slot> <section>...`; writes the file only if every section succeeded; prints one line for each image; exit code 1 and the message on `ValueError`.
- Produces: `PLACEHOLDER = 0x1ECCA5E5`, the first word of every slot before it is filled.

- [ ] **Step 1: Write the failing tests** with `unittest`. A helper `make_elf(images, slots)` builds a small ELF32 little-endian file with `struct`: `.symtab`, `.strtab`, `.shstrtab`, one PROGBITS section for each image, and a `.flash.rodata` that holds `iec_image_store` at an offset of 16 bytes, each slot starting with `PLACEHOLDER`.

```python
def test_copies_bytes_and_empties_the_section(self):
    elf = make_elf({".iec_img.a": b"\x01\x02\x03\x04" * 3, ".iec_img.b": b"\xaa" * 8}, slots=2)
    out = store_images(elf, [".iec_img.a", ".iec_img.b"], "iec_image_store", 64)
    self.assertEqual([(n, s) for n, _, s in out], [(".iec_img.a", 12), (".iec_img.b", 8)])
    self.assertEqual(slot_bytes(elf, 0, 12), b"\x01\x02\x03\x04" * 3)
    self.assertEqual(slot_bytes(elf, 1, 8), b"\xaa" * 8)
    self.assertEqual(section_type(elf, ".iec_img.a"), 8)   # SHT_NOBITS

def test_refuses_bad_input(self):
    for elf, why in ((make_elf({".iec_img.a": b"\1" * 68}, 1), "does not fit"),
                     (make_elf({}, 1), "not found"),
                     (already_stored(), "already stored")):
        before = bytes(elf)
        with self.assertRaisesRegex(ValueError, f"\\.iec_img\\.a.*{why}"):
            store_images(elf, [".iec_img.a"], "iec_image_store", 64)
        self.assertEqual(bytes(elf), before)
```

Also `test_missing_symbol` (message contains `iec_image_store`), and `test_section_must_be_whole_words` (a 10-byte image raises "not a multiple of 4"), and `test_first_word_must_not_look_empty` (an image whose first word is 0 or `PLACEHOLDER` raises "first word", because Task 3 takes such a slot for unfilled).

- [ ] **Step 2: Run** `python3 -m unittest discover -s test/build -v`. Expected: FAIL, `No module named iec_image_store` (add `tools/` to `sys.path` in the test).
- [ ] **Step 3: Implement `store_images` and the command line.** Check everything before changing a byte. A section that is already NOBITS, or a slot whose first word is not `PLACEHOLDER`, is "already stored".
- [ ] **Step 4: Run the same command.** Expected: PASS.
- [ ] **Step 5: Commit** `git add tools/iec_image_store.py test/build && git commit -m "Add the post-link step that stores IEC images in flash"`

---

### Task 2: Link the three images as an overlay

**Files:**
- Create: `lib/bus/iec/iec_overlay.ld`, `lib/bus/iec/iec_region_store.cpp`, `iec_overlay.py`, `tools/compare_functions.py`
- Modify: `lib/bus/iec/IECBusHandlerInternal.h` (after `RAMFUNC`, :263-276)
- Modify: `lib/bus/iec/IECBusHandler.cpp` (:611, :684, :870, :1827, :1891), `lib/bus/iec/protocol/jiffydos.cpp` (:86, :194, :324, :483, :679)
- Modify: `platformio.ini.sample` (`[esp32_base]` `extra_scripts`, after `pre:os_optimize.py`)
- Test: `test/build/test_iec_image_calls.py`

**Interfaces:**
- Consumes: `store_images` from Task 1.
- Produces: `IEC_IMAGE_CODE(image, name)`, used where `RAMFUNC(name)` was, with `image` one of `std`, `jiffy`, `host`.
- Produces: `extern const uint32_t iec_image_store[3][1024]` in the order std, jiffy, host. Linker symbols `_iec_region_start`, `_iec_std_size`, `_iec_jiffy_size`, `_iec_host_size`. They do not exist in a build without the overlay.
- Produces: `firmware.elf.pre`, a copy of the ELF from before the post-link step, for disassembly.

- [ ] **Step 1: Keep the baseline.** On the unchanged branch, build `lolin-d32-pro` and `esp32-s3-devkitc-1`. Copy each `firmware.elf` outside the repository and note `.iram0.vectors` + `.iram0.text` from `xtensa-esp32-elf-size -A`.
- [ ] **Step 2: Write the failing test** `test_iec_image_calls.py`. It searches `lib/` and `src/` (comments removed) for the ten function names below, and asserts that calls appear only in `IECBusHandler.cpp` inside `task()`'s body and in `IECHost.cpp`, and that each definition uses `IEC_IMAGE_CODE` with the right image.

| Image | Functions |
|---|---|
| std | `receiveIECByte`, `transmitIECByte` |
| jiffy | `receiveJiffyByte`, `transmitJiffyByte`, `transmitJiffyBlock` |
| host | `endATNSequenceReceiveHost`, `transmitIECByteHost`, `receiveIECByteHost`, `transmitJiffyByteHost`, `receiveJiffyByteHost` |

- [ ] **Step 3: Run** the unittest command. Expected: FAIL, the definitions still use `RAMFUNC`.
- [ ] **Step 4: Add the macro and use it on the ten definitions.** In the `ESP_PLATFORM` branch:

```cpp
// Timed code that is copied into the shared IRAM region when it is needed (iec_region.h).
// ESP-IDF's own linker script puts .iram1.* in IRAM, so a build without
// iec_overlay.ld keeps this code resident.
#define IEC_IMAGE_CODE(image, name) __attribute__((section(".iram1.iec_img_" #image), noinline)) name
```

In the other branches `IEC_IMAGE_CODE(image, name)` is `RAMFUNC(name)`.

- [ ] **Step 5: Add `iec_overlay.ld`.**

```ld
SECTIONS
{
  OVERLAY ALIGN(ABSOLUTE(.), 16) : NOCROSSREFS
  {
    .iec_img.std   { *(.iram1.iec_img_std.literal   .iram1.iec_img_std)   . = ALIGN(4); }
    .iec_img.jiffy { *(.iram1.iec_img_jiffy.literal .iram1.iec_img_jiffy) . = ALIGN(4); }
    .iec_img.host  { *(.iram1.iec_img_host.literal  .iram1.iec_img_host)  . = ALIGN(4); }
  } > iram0_0_seg
  _iec_region_start = ABSOLUTE(ADDR(.iec_img.std));
  _iec_std_size     = SIZEOF(.iec_img.std);
  _iec_jiffy_size   = SIZEOF(.iec_img.jiffy);
  _iec_host_size    = SIZEOF(.iec_img.host);
} INSERT AFTER .iram0.vectors;

NOCROSSREFS_TO(.iec_img.std   .iram0.text)
NOCROSSREFS_TO(.iec_img.jiffy .iram0.text)
NOCROSSREFS_TO(.iec_img.host  .iram0.text)
ASSERT(SIZEOF(.iec_img.std)   <= 4096, "IEC image std does not fit its slot")
ASSERT(SIZEOF(.iec_img.jiffy) <= 4096, "IEC image jiffy does not fit its slot")
ASSERT(SIZEOF(.iec_img.host)  <= 4096, "IEC image host does not fit its slot")
```

- [ ] **Step 6: Add `iec_region_store.cpp`** with only the table, `used`, every slot's first word `0x1ECCA5E5`. It is a file of its own so that the compiler cannot use the placeholder's value elsewhere. On a build without the overlay it costs 12 KB of flash, which is accepted for the proof.
- [ ] **Step 7: Add `iec_overlay.py`** and `post:iec_overlay.py` in the sample. It must be `post:`; as `pre:` its link flags come too late in the command line. It does nothing unless `env.BoardConfig().get("build.mcu")` is `esp32` or `esp32s3`. Otherwise: `env.Prepend(LINKFLAGS=["-T", <iec_overlay.ld>])`, `env.Depends` of `$BUILD_DIR/${PROGNAME}.elf` on the linker script, and `env.AddPostAction` on that ELF, which copies it to `firmware.elf.pre` and calls `tools/iec_image_store.py`. A failure must fail the build.
- [ ] **Step 8: Build both environments.** Expected: SUCCESS, three "stored" lines, `esptool.py image_info firmware.bin` valid. `_iec_region_start` is the same in every ESP32 build and in every S3 build (0x40080410 and 0x40374410 in the trial). Record the IRAM difference from Step 1. The firmware would not run its bus yet: Task 4 loads the images.
- [ ] **Step 9: Show each check failing**, one at a time, then undo: 1,100 `nop.n`/`nop` instructions in `receiveIECByteHost` ("does not fit its slot"); a call from `receiveJiffyByte` to `receiveIECByte` ("prohibited cross reference"); a call from `waitPinDATA` to `receiveIECByte` ("prohibited cross reference"). Record the messages in the commit text.
- [ ] **Step 10: Build `lolin-d32-pro` with the `post:` line removed.** Expected: SUCCESS, no `_iec_region_start` symbol, the ten functions in `.iram0.text`. This is how C3, S2 and P4 boards build. Restore the line.
- [ ] **Step 11: Add `tools/compare_functions.py <objdump> <old.elf> <new.elf> <name>...`** and run it on the baseline ELF and `firmware.elf.pre`, on both chips. It prints a diff for each function after replacing branch targets with offsets in the function, call targets with symbol names, and `l32r` addresses with the loaded value (or its symbol). Expected: no difference in all ten. Explain any that remains before going on.
- [ ] **Step 12: Run** the unittest command. Expected: PASS.
- [ ] **Step 13: Commit** the files listed above, message `Link standard, JiffyDOS and host IEC code as an overlay`.

---

### Task 3: The region

**Files:**
- Create: `lib/bus/iec/iec_image.h`, `lib/bus/iec/iec_region.h`, `lib/bus/iec/iec_region.cpp`, `lib/bus/iec/iec_region_s3.cpp`
- Modify: the 19 sdkconfigs of S3 boards that have `CONFIG_ESP_SYSTEM_MEMPROT_FEATURE_LOCK=y` (all that have it except `sdkconfig.esp32-c3-super-mini`), and `sdkconfig.defaults.esp32s3`
- Test: `test/native/test_iec_image/test_iec_image.cpp`

**Interfaces:**
- Produces, in `iec_image.h`:

```cpp
enum class IECImage : uint8_t { None, Standard, JiffyDOS, Host };
// parallel: DolphinDOS or SpeedDOS, whose code is resident. None means: leave the region as it is.
constexpr IECImage iecTransferImage(bool jiffy, bool parallel);
// Is this slot of the flash table filled?
constexpr bool iecImageStored(const uint32_t *slot);
```

- Produces, in `iec_region.h`:

```cpp
struct IECRegionStats { uint32_t loads, lastUs, worstUs; };
class IECRegion {
public:
  bool begin();                      // once, before the first load(); loads Standard
  void load(IECImage image);         // no-op for None, or if it is current
  IECImage current() const;
  bool verify(IECImage image) const; // the region holds exactly this image
  static bool swaps();               // false in a build without the overlay
  const IECRegionStats &stats() const;
  void resetStats();
};
bool iecRegionUnlock();              // weak default returns true; iec_region_s3.cpp overrides it
```

- [ ] **Step 1: Write the failing native tests:**

```cpp
void test_image_for_transfer() {
    TEST_ASSERT_TRUE(iecTransferImage(false, false) == IECImage::Standard);
    TEST_ASSERT_TRUE(iecTransferImage(true,  false) == IECImage::JiffyDOS);
    TEST_ASSERT_TRUE(iecTransferImage(false, true)  == IECImage::None);
    TEST_ASSERT_TRUE(iecTransferImage(true,  true)  == IECImage::JiffyDOS); // task() tests JiffyDOS first
}
void test_unfilled_slot_is_not_stored() {
    const uint32_t empty[2] = {0x1ECCA5E5, 0}, zero[2] = {0, 0}, code[2] = {0x3ff44004, 1};
    TEST_ASSERT_FALSE(iecImageStored(empty));
    TEST_ASSERT_FALSE(iecImageStored(zero));
    TEST_ASSERT_TRUE(iecImageStored(code));
}
```

- [ ] **Step 2: Run** `pio test -e native -f native/test_iec_image`. Expected: FAIL, `iec_image.h` not found.
- [ ] **Step 3: Implement `iec_image.h`.** Run again. Expected: PASS.
- [ ] **Step 4: Implement `IECRegion`.** Declare the four linker symbols `weak`; `swaps()` is `_iec_region_start != nullptr`. `load()` is `RAMFUNC`, sets `current` to `None` before the copy and to the new image after it, copies through a `volatile uint32_t *`, ends with `memw` and `isync`, and measures with `esp_timer_get_time()`. Without the overlay `load()` only sets `current`, and `verify()` returns true.
- [ ] **Step 5: `begin()`** calls `iecRegionUnlock()`, then checks every slot with `iecImageStored()`, then loads Standard. On a failure it prints `IEC region: images are not in this build` or `IEC region: memory is locked` and calls `abort()`, because no bus code could run.
- [ ] **Step 6: Implement `iec_region_s3.cpp`**, whole file inside `#if CONFIG_IDF_TARGET_ESP32S3`. It needs `esp_memprot.h` and `esp_private/esp_memprot_internal.h`.
  - `static_assert` that the instruction cache is 16 KB and that the region ends below 0x40378000 (the second at run time, from the linker symbols).
  - `esp_mprot_set_pms_area(MEMPROT_PMS_AREA_ICACHE_1, MEMPROT_OP_READ | MEMPROT_OP_WRITE | MEMPROT_OP_EXEC, DEFAULT_CPU_NUM)`, read back with `esp_mprot_get_pms_area`.
  - Then the locks exactly as ESP-IDF's `esp_mprot_set_prot()` sets them (`esp_memprot.c`, `if (memp_config->lock_feature)`): split address and PMS lock for `IRAM0_SRAM` and `DRAM0_SRAM`, their monitor locks on both cores, and PMS and monitor lock for `IRAM0_RTCFAST` on both cores.
  - Returns false if any call fails or the read-back differs.
- [ ] **Step 7: In the 20 config files** replace `CONFIG_ESP_SYSTEM_MEMPROT_FEATURE_LOCK=y` with `# CONFIG_ESP_SYSTEM_MEMPROT_FEATURE_LOCK is not set` (add it to the defaults file). Check with `grep -l "MEMPROT_FEATURE_LOCK=y" sdkconfig.*`. Expected: only `sdkconfig.esp32-c3-super-mini`. `CONFIG_ESP_SYSTEM_MEMPROT_FEATURE=y` stays everywhere.
- [ ] **Step 8: Build both environments.** Expected: SUCCESS.
- [ ] **Step 9: Commit**, message `Add the shared IEC code region`.

---

### Task 4: Switch in the bus task

**Files:**
- Modify: `lib/bus/iec/IECBusHandler.h`, `lib/bus/iec/IECBusHandler.cpp` (`begin()` :1179, `task()` :2566-2905)
- Modify: `lib/console/Commands/IECCommands.cpp` (`iec state`, :911)

**Interfaces:**
- Consumes: `IECRegion`, `iecTransferImage` from Task 3.
- Produces: `IECRegion m_region` in `IECBusHandler`, and public `IECRegion &region()`.

- [ ] **Step 1: `begin()`** calls `m_region.begin()` only while `m_region.current() == IECImage::None`, before the ATN interrupt is attached. `end()` followed by `begin()` must not load anything: a bus pass may still be running.
- [ ] **Step 2: Load before the data phase.** In both places in `task()` where `m_inTask` is false just before the device is asked for data, load the image for the current device's flags:
  - receiving: right before `canWrite()` (:2712)
  - sending, block mode: right before `m_currentDevice->read()` (:2790)
  - sending, byte mode: right before `canRead()`, after the missed-ATN check (:2828)

  `jiffy` is `S_JIFFY_DETECTED` or `S_JIFFY_BLOCK`; `parallel` is `S_DOLPHIN_DETECTED` or `S_SPEEDDOS_DETECTED`. These points are safe because `canWrite()`, `canRead()` and `read()` may already take milliseconds there: the computer waits, ATN is still answered by the interrupt, and `task()` checks `P_ATN` again before any byte. Say so in one comment.
- [ ] **Step 3: RESET.** In the RESET branch of `task()`, after `m_flags = 0`, load Standard. Then check on paper, and write in the commit text, that the ATN interrupt path calls nothing that is in an image.
- [ ] **Step 4: Show it.** `iec state` adds one line, and `iec state reset` clears the counters:

```
region[standard, 1234 loads, last 41 us, worst 212 us]
```

  Names: `none`, `standard`, `jiffydos`, `host`. In a build without the overlay the line is `region[resident]`.
- [ ] **Step 5: Boot both environments in the emulator** (`emulate.py`, see `docs/building-firmware.md`), then `iec state`. Expected: "IEC Bus Initialized", no crash, `region[standard, 1 loads, ...]`. Emulator times mean nothing.
- [ ] **Step 6: Run the Task 1, 2 and 3 tests.** Expected: PASS. Host commands are not safe until Task 5.
- [ ] **Step 7: Commit**, message `Load the IEC image a transfer needs`.

---

### Task 5: Hand the region to host mode and back

**Files:**
- Modify: `lib/bus/iec/iec_image.h`, `lib/bus/iec/IECBusHandler.h/.cpp`, `lib/bus/iec/IECHost.h/.cpp`
- Test: `test/native/test_iec_image/test_iec_image.cpp`

**Interfaces:**
- Produces, in `iec_image.h`:

```cpp
// Which task may use the region. Both flags are std::atomic<bool>, sequentially consistent:
// each side sets its own flag before it reads the other's, so they can never both go in.
class IECRegionGate {
public:
  bool enterBus();              // bus task: false while the host has or wants the region
  void leaveBus();
  void requestHost();           // host task: then wait until busIsOut()
  bool busIsOut() const;
  void releaseHost();
  bool hostActive() const;      // replaces IECBusHandler::m_hostMode; always_inline
};
```

- Produces: `bool IECHost::enterHostMode()`, false if the bus task did not leave within 2 s.

- [ ] **Step 1: Write the failing native tests:**

```cpp
void test_gate_keeps_the_bus_out_while_host_waits_or_runs() {
    IECRegionGate g;
    TEST_ASSERT_TRUE(g.enterBus());
    g.requestHost();
    TEST_ASSERT_FALSE(g.busIsOut());   // a pass is under way: the host must wait
    g.leaveBus();
    TEST_ASSERT_TRUE(g.busIsOut());
    TEST_ASSERT_FALSE(g.enterBus());
    TEST_ASSERT_TRUE(g.busIsOut());    // a refused enterBus() leaves nothing set
    g.releaseHost();
    TEST_ASSERT_TRUE(g.enterBus());
}
```

  And `test_gate_never_lets_both_in`: two `std::thread`s, 200,000 rounds each, a shared non-atomic owner checked with an `std::atomic<int>` that must never exceed 1.

- [ ] **Step 2: Run** `pio test -e native -f native/test_iec_image`. Expected: FAIL to build.
- [ ] **Step 3: Implement the gate.** Run again. Expected: PASS.
- [ ] **Step 4: Use it in the bus task.** Move the body of `task()`, from the RESET check to the last missed-ATN check, unchanged into a private `void busPass()`. `task()` becomes: return if `!m_gate.enterBus()`; `busPass()`; `m_gate.leaveBus()`; then, only if the bus is enabled, the loop that calls each device's `task()`, as today. The device loop is outside the gate because a DOS command there can run for minutes and uses no image. Remove `m_hostMode`; `isHostMode()` and `waitPinDATA()` (:297) read `m_gate.hostActive()`. Update the Task 2 test to accept calls in `busPass()`.
- [ ] **Step 5: Use it in `IECHost`.** `enterHostMode()` keeps its idle wait, turns the ATN interrupt off, calls `requestHost()`, and waits for `busIsOut()` in `vTaskDelay(1)` steps for at most 2 s. It must block, not spin: the host task has a higher priority than the bus task and may be on the same core. Then it sets `m_startedUs`, loads `IECImage::Host` and returns true. On a timeout it calls `releaseHost()`, restores the ATN interrupt, calls `m_bus.fail("the bus is busy with a transfer")` and returns false. `exitHostMode()` releases the lines, loads Standard, then calls `releaseHost()`, then restores the ATN interrupt.

  All eleven callers return their failure value when it is false, without calling `exitHostMode()`: `atnTest` (all levels false), `probeDevice`, `sendCommand`, `resetStatusChannel` (just returns), `readStatus` (0), `readJiffyBlock`, `cmdOpen`, `cmdClose`, `writeChannel`, `readChannel` (0), `readFileToPsram` (frees its buffer, `nullptr`). Mark the function `[[nodiscard]]` so that a missed caller is a warning.
- [ ] **Step 6: Emulator, both chips.** `iec state reset`, `iec scan 8 9` with no drive, `iec atn`, `iec state`. Expected: the usual "no device" answers, no crash, `region[standard, ...]` afterwards with an even number of loads. Then check that nothing on the bus task calls `IECHost`, which would wait for itself: list the callers and write the result in the commit text.
- [ ] **Step 7: Commit**, message `Hand the IEC code region over to host mode`.

---

### Task 6: A switching test on the console

**Files:**
- Modify: `lib/bus/iec/IECHost.h/.cpp`, `lib/console/Commands/IECCommands.cpp` (command and usage text), `docs/iec-host.md` (command table)

**Interfaces:**
- Produces: `bool IECHost::regionTest(uint32_t count, uint32_t &bad)`. Enters host mode, loads Standard, JiffyDOS and Host in turn `count` times in all, checks each with `verify()`, leaves host mode every 100 loads for one tick so the bus stays alive, and ends with Standard. False if host mode was refused.
- Produces: console command `iec region [count]`, default 10000, at most 1000000.

- [ ] **Step 1: Implement `regionTest` and the command.** It clears the counters first and prints:

```
region: 10000 loads, 0 bad, worst 212 us, mark 500 us: pass
```

  `pass` needs 0 bad and a worst copy of at most 500 us. Otherwise `FAIL` and a non-zero return code. A build without the overlay prints `region: this board keeps all protocols resident`. A `count` that is not a whole number in range prints the usage.
- [ ] **Step 2: Emulator, both chips:** `iec region 3000`. Expected: `0 bad`. The time and `FAIL` for it may appear there and mean nothing. Then `iec region 0`, `iec region x`. Expected: usage.
- [ ] **Step 3: Commit**, message `Add iec region, a test for the shared IEC code region`.

---

### Task 7: Measure on boards, and decide

**Files:**
- Create: `docs/superpowers/findings/<date>-iec-overlay-proof-findings.md`
- Modify: `AGENTS.md` (IRAM notes), `docs/iec-host.md` (:745, IRAM figures), the spec's status line

Needs one original ESP32 board and one S3 board, a C64 with JiffyDOS and standard ROMs, and a 1541, 1571 or 1581. Run everything on both boards.

- [ ] **Step 1: Baseline.** With the firmware from before Task 2: time five loads of the same file of about 150 blocks with the standard ROM and five with JiffyDOS, and one `iec dump` of a disk image. Record the times and the dump's MD5.
- [ ] **Step 2: S3 only:** flash and boot. Expected: no memory protection panic. This is the first time the write permission is really tested. If it panics, apply the S3 fallback from Global Constraints and go on with the original ESP32.
- [ ] **Step 3: `iec region 10000`** while a computer copies a file of 20 MB or more to the board over WebDAV. Expected: `0 bad`, `pass`.
- [ ] **Step 4: Repeat Step 1's loads and dump** with the new firmware, and a SAVE with each ROM. Expected: each average at most 1% longer, the files and MD5 identical.
- [ ] **Step 5: Mixed use**, 20 rounds: a JiffyDOS load, a standard load (switch JiffyDOS off, or use the second machine), `iec dir 9`. During three of the loads, press RESET. During three others, run `iec scan` on the console. Expected: every load that was not interrupted is correct, every load after an interruption is correct, no crash, `iec state` shows `standard` at the end.
- [ ] **Step 6: Write the findings:** both chips, every number, IRAM before and after, what was not tested. State pass or fallback for each chip by the rules in Global Constraints. If a fallback applies, stop here and bring it to the owner before the next plan.
- [ ] **Step 7: Update `AGENTS.md`**: the region, the rule for new timed code (`IEC_IMAGE_CODE`, no calls between images), the S3's writable 16 KB, and that a crash address inside the region is only meaningful with the image name, so decode it against the right section of `firmware.elf.pre`.
- [ ] **Step 8: Commit**, message `Record the IEC overlay proof on hardware`.
