# Meatloaf in VICE, stage 2a: drives, files and web pages. Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** In VICE, the C64 loads, saves and lists files and disk images from two PC folders through Meatloaf's own drives (8 to 15), printer (4), clock (29) and device 30. Meatloaf's own consoles answer during a transfer, and its web pages and WebDAV open in a browser.

**Architecture:** The firmware's drive, file, console and web code is compiled unchanged into the library from stage 1. Underneath it, the library gets a second core, file functions that map Meatloaf's paths to two PC folders, and ESP-IDF's own web server on PC sockets. Each start of Meatloaf loads the library afresh, because the firmware expects its variables to be as after power-on.

**Tech Stack:** As in stage 1 (C for VICE, CMake, minicoro, Python tests with headless VICE), now C++20, plus `esp_http_server`, `http_parser` and a few mbedTLS files copied from ESP-IDF 5.5, and the libraries in Meatloaf's `components/` (libarchive, zlib, bzip2, lz4, lzma, zstd, tapclean, nlohmann).

**Spec:** `docs/superpowers/specs/2027-01-01-meatloaf-in-vice-design.md`

## Stage 2 in three plans

The spec's stage 2 holds three parts that work on their own. Each gets its own plan and pull request **[proposed]**:

| Plan | Content |
|---|---|
| **2a, this one** | Drives, disk images, printer, clock, device 30, fast loaders on the serial bus, settings, second core, real console, web server and WebDAV |
| 2b | Settings page, serial console window, "Open in browser", downloads for Windows, Linux and macOS, help. The first release for ordinary users |
| 2c | Parallel cable (DolphinDOS, SpeedDOS), user port as a modem, `iec fast` once pull request 245 is merged |

Until 2b, Meatloaf is switched on and set with VICE's command line options or resources, as in stage 1.

## Global Constraints

- `V:` is `/home/user/vice-emu`, `M:` is `/home/user/meatloaf`. Paths without either are under `V:vice/src/meatloaf/`. Branch in both: `claude/project-thread-r76cer`. `M:` is pushed before the submodule in `V:` is moved to it.
- VICE code stays C. Meatloaf's files change only where a seam is needed, inside `#ifdef MEATLOAF_VICE`, and firmware behaviour must not change. A real bug found in shared code is fixed for boards too, in a commit of its own.
- With Meatloaf off, VICE's bus results stay identical (`tests/test_off.py`).
- Only waiting, and touching a pin, takes emulated time: 100 ns per access, 2 us from ATN falling to the handler. Files on the PC are read at once.
- Nothing waits for the operating system on VICE's thread. A task that waits for a socket gives up its turn.
- Paths cannot leave the two folders, and names ignore case.
- Web server on with Meatloaf, port 8064, `127.0.0.1` only. "Allow remote access" (`MeatloafRemoteAccess`, off at first) opens web, WebDAV and TCP console. Port 0 picks a free one, and VICE's log names it.
- In VICE, a request from another site is refused, with remote access on or off. Boards stay as they are.
- Only the `ml_*` functions are visible outside the library.
- New Meatloaf-authored source files start with the GPL v3 header. Tests need none. Copied third-party files keep theirs and are listed in `third_party/README.md` with origin and version.
- No AI attribution in code, commits, branch text or pull requests. Author and committer: Jaime Idolpx <jaime@idolpx.com>.
- After every task: library tests, the named VICE tests, and a commit. After a change in `M:`: `lolin-d32-pro` and `esp32-s3-devkitc-1` still build.

## Review Focus

1. Meatloaf is switched off and on, or a PAL game restarts it, while a file is being saved: what was written so far is closed properly, and the next start works (Task 1, Task 4).
2. The user edits, adds or deletes files in the SD folder with Explorer or Finder while Meatloaf runs: the next listing and load show it, without a restart (Task 4).
3. A disk image is write-protected on the PC, or the disk is full, during a `SAVE`: the drive reports it, the image is not damaged, VICE goes on (Task 4).
4. File names that only one of the three systems allows (`a?b`, `CON`, `name.`, umlauts, two names that differ only in case): no crash, no file outside the folder, and the same answer everywhere (Task 3).
5. A browser tab stays open, or goes to sleep, while VICE is paused or in warp: the C64 keeps its timing, and the page works again afterwards (Task 7).

## Files

| File | Responsibility |
|---|---|
| `ml_vice_api.h` | Version 2: restart asked by the library, folder with the shipped files, web port, server changes while running |
| `V:vice/src/iecbus/meatloaf-bridge.{c,h}` | Loads the library afresh for each start; new resources |
| `port/core.h`, `port/clock.{h,cpp}`, `port/tasks.{h,cpp}` | Two cores; the FreeRTOS calls still missing |
| `port/files.{h,cpp}` | Meatloaf's paths on two PC folders |
| `port/flash_fill.{h,cpp}` | Fills the flash folder from the shipped files |
| `port/stdio.{h,cpp}` | `stdin`, `stdout` and `printf` per task |
| `port/system.cpp` | Chip, heap, restart, Wi-Fi state, time zone, NVS: what the firmware asks the ESP32 |
| `port/firmware.{h,cpp}` | Start-up in the order of `M:src/main.cpp`; replaces `port/devices.*` and `port/shell.*` |
| `port/sockets.{h,cpp}` | Sockets that give up the turn; replaces the socket half of `port/tcp_console.*` |
| `port/web.cpp` | Who may reach the web server, and on which port |
| `port/include/**` | ESP-IDF headers the firmware includes |
| `firmware.cmake` | The list of firmware files and components, and their options |
| `third_party/esp_http_server/`, `http_parser/`, `mbedtls/` | Copied from ESP-IDF |
| `tests/test_{files,drives,disks,fastload,web,restart}.py`, `tests/native/*.cpp` | Tests |
| `M:data/BUILD_IEC.16m/.www/assets/index-*.js.gz` | The two addresses without a port |
| `M:test/native/test_web_pages/` | Checks those two addresses |

**What the trials showed (2027-01-02):** 159 of the 189 firmware files needed here compile for the PC unchanged. The other 30 fail on small missing definitions, or belong to parts left out. ESP-IDF's web server compiles, links and answers GETs on the PC; a PUT was not tried. Own file functions inside the library take the place of the system's on Linux, and link that way for Windows. On macOS that is untried. A library built with `-fno-gnu-unique` really is unloaded on Linux. Not tried: linking all of the firmware code, and running a drive.

**Calls made here [proposed]:**

- **The library is loaded afresh for each start**, also after `reboot` and a switch between PAL and NTSC. The firmware's variables are set up once, at power-on, and dozens of files would otherwise need a reset function.
- **VICE's list (`MeatloafDevices`) decides which devices are on.** It replaces the `enabled` entries of `devices.json` at each start, so the two cannot disagree. Numbers without a Meatloaf device (5 to 7, 17 to 28) are named in VICE's log. 16 is in the list already and stays silent until stage 3.
- **The time zone is the PC's.** The firmware's `setenv("TZ")` would change VICE itself.
- **New Meatloaf versions bring new web pages:** `/.www` in the flash folder is replaced when the shipped version differs. Other shipped files are only added when missing. Own pages go in `.www` on the SD folder, which wins, as on a board.
- **A link (symlink, junction) inside a folder is followed**, because only the user can have put it there.
- **The network parts stay out until stage 3:** device 16, `http://` and the other network paths, `/proxy` and the console's network commands. They answer that they are not available.

---

### Task 1: Up to date, and a fresh library for each start

**Files:**
- Modify: `ml_vice_api.h`, `CMakeLists.txt`, `port/library.cpp`, `V:vice/src/iecbus/meatloaf-bridge.c`, `tests/fakelib.c`, `tests/vice.py`, `tests/test_loader.py`
- Create: `tests/test_restart.py`, `tests/native/reload.cpp`

**Interfaces:**
- Produces, in `ml_vice_api.h`, `ML_VICE_API_VERSION 2`:
  - `ml_host_t` gets `void (*request_restart)(void *ctx);` (the bridge restarts once `ml_run_until()` has returned).
  - `ml_config_t` gets `const char *shipped_dir;` (files for the first use; NULL = none) and `int web_port;` (-1 off, 0 any free).
  - `int ml_set_servers(int tcp_port, int web_port, int remote_access);` starts, stops or moves the two servers while Meatloaf runs. 0 = ok.
  - `int ml_server_port(int which);` with `ML_SERVER_TCP 0`, `ML_SERVER_WEB 1`: the port in use, or -1.
  - `ml_restart()` is removed. The bridge calls `ml_stop()`, unloads, loads and calls `ml_start()`.
- Produces, in `port/tasks.h`: `[[noreturn]] void esp_restart(void);` asks for the restart and never returns to its task.
- A port that VICE was told to pick (0) stays the same over a restart.

- [ ] **Step 1: Compare VICE with its SVN.** Read the newest revision at `https://sourceforge.net/p/vice-emu/code/`. If trunk is past r46552, merge the newer `V:` upstream as in stage 1 and run `test_off.py`. If the page cannot be read, write that in the report and go on with r46552.
- [ ] **Step 2: Merge `origin/main` into the branch in `M:`, push it, and move the submodule.** Run all stage 1 tests. Expected: PASS. Merge again before Task 6 if pull request 268 (a crash in the TCP console) is in by then, and before Task 7 if 249 (protected folder for keys) is.
- [ ] **Step 3: Write the tests**

```cpp
TEST(reload) // opens, starts, stops and closes the library twice; ml_test_counter, a plain static
             // that ml_start() counts up, is 1 both times. Runs on Linux, Windows and macOS.
```
```python
def test_off_and_on(self):           # 20 times: Meatloaf off, on; LOAD"TEST",9,1 is correct after the last
def test_restart_keeps_ports(self):  # port 0; x64sc changes to NTSC: console_port() is the same and answers
def test_library_asks(self):         # fakelib calls request_restart: ml_stop, then ml_start, in this order
def test_restart_while_loading(self) # NTSC switch during a LOAD: the C64 gets an error, the next LOAD is correct
def test_old_library_refused(self):  # version 1: VICE's log names both versions
```

- [ ] **Step 4: Run.** Expected: FAIL, `request_restart` unknown.
- [ ] **Step 5: Implement.** C++20 (`gnu++20` in GCC and Clang). `-fno-gnu-unique` with GCC. Firmware files are compiled with `thread_local` defined as nothing: it would tie the library to VICE's thread, and Meatloaf's tasks share one thread anyway. If one system keeps the library loaded, the bridge opens a copy of the file in VICE's temporary folder there, and the report says so.
- [ ] **Step 6: Run** the library tests and all VICE tests. Expected: PASS.
- [ ] **Step 7: Commit** in `V:`: "Meatloaf: load the library afresh for each start".

---

### Task 2: The second core

**Files:**
- Modify: `port/core.h`, `port/clock.{h,cpp}`, `port/tasks.{h,cpp}`, `port/include/freertos/*.h`, `port/include/esp_timer.h`
- Create: `port/include/freertos/{event_groups,stream_buffer}.h`, `tests/native/cores.cpp`

**Interfaces:**
- Produces: `xTaskCreatePinnedToCore()` honours the core. `tskNO_AFFINITY` and `xTaskCreate()` mean core 0. `BaseType_t xPortGetCoreID(void)`.
- Produces: event groups, stream buffers, task notifications, `vTaskDelete()` of another task, `xTaskCreatePinnedToCoreWithCaps()`, `vTaskDeleteWithCaps()`, `esp_timer_create/start_once/start_periodic/stop/delete`, and a condition variable for `mlMutex` in place of `std::condition_variable` (`ml_std_mutex.h`). Names, types and results as in ESP-IDF 5.5.
- **Rule for both cores:** each core has its own time. The core that is behind runs next, at equal times core 1. A task that spends time runs on while the other core has nothing to do before that time. Interrupts off, and a critical section, hold back only the core they are called on. The ATN handler runs on core 1.
- All tasks still run on VICE's thread.

- [ ] **Step 1: Write `cores.cpp`**

```cpp
TEST(both_cores_advance)        // core 1 busy-waits 10 ms with delayMicroseconds(1); a core 0 task that
                                // sleeps 1 ms each time has run 10 times (+-1) at the end
TEST(order_of_line_changes)     // both cores pull lines at known times: the host sees them in time order
TEST(interrupts_off_is_per_core)// core 1: interrupts off for 5 ms; core 0 goes on; ATN waits until they are on
TEST(lock_between_cores)        // core 0 holds a mutex 2 ms; core 1 gets it at that time, not before
TEST(delete_from_other_core)    // a task deleted while it waits never runs again; its stack is freed
TEST(stream_buffer_blocks)      // writer and reader on different cores: 64 KB arrive in order
TEST(timer_periods)             // periodic 1 ms: 100 calls in 100 ms; none after stop
TEST(same_twice)                // the same program twice: identical line changes at identical times
TEST(core_that_never_waits)     // core 0 spins without a clock or pin: the watchdog names task and core
```

- [ ] **Step 2: Run** `ctest --test-dir /tmp/build-ml -R cores`. Expected: FAIL.
- [ ] **Step 3: Implement** the scheduler by the rule above.
- [ ] **Step 4: Add `test_command_during_load`** to `test_console.py`: a 20-block `LOAD` runs, `iec state` answers before it ends, and the loaded bytes are correct.
- [ ] **Step 5: Run** all tests, then `measure_speed.py` before and after this task. Expected: PASS, idle at most 2 points of one core, and a `LOAD` at most 10 points more than before.
- [ ] **Step 6: Commit** in `V:`: "Meatloaf: second core".

---

### Task 3: Two folders as flash and SD card

**Files:**
- Create: `port/files.{h,cpp}`, `port/flash_fill.{h,cpp}`, `tests/native/files.cpp`, `tests/test_files.py`
- Modify: `CMakeLists.txt`, `port/library.cpp`, `V:vice/src/iecbus/meatloaf-bridge.c`, `V:vice/data/Makefile.am`, `V:vice/configure.ac`
- Create: `V:vice/data/MEATLOAF/Makefile.am` (copies from the submodule, or installs nothing without it)

**Interfaces:**
- Produces, in `files.h`:
  - `void mlFilesStart(const char *flashDir, const char *sdDir);` Both are created if missing.
  - `FILE *mlHostOpen(const char *utf8Path, const char *mode);` for VICE's own paths (the console log).
  - `bool mlFilesMap(const char *path, std::string &hostPath);` false when the path is refused. `/sd` and below go to the SD folder, everything else to flash. `..` is worked out first and never goes above `/`.
  - Hidden functions with the system's names, which the firmware's calls bind to: `fopen freopen open stat access opendir readdir closedir rewinddir telldir seekdir mkdir rmdir unlink remove rename truncate utime statvfs`.
- Names: a name is looked for as written, then ignoring case. Two that differ only in case: the exact one wins. New files get the name as written. `mkdir` and exclusive create answer `EEXIST` for a name that differs only in case.
- Refused with `EINVAL` on all systems: `\ : * ? " < > |`, control characters, a trailing dot or space, and Windows device names (`CON`, `NUL`, `COM1`, `LPT1.txt`...). A file on the PC with such a name is left out of listings **[proposed]**.
- Files are opened in binary. On Windows they are opened so that other programs can rename or delete them.
- Produces, in `flash_fill.h`: `std::string mlFlashFill(const char *shippedDir);` returns text for VICE's log, empty when nothing was copied. It reads `VERSION` (the Meatloaf commit, written at build time) and follows the rule under "Calls made here". A fill that was broken off is completed at the next start.
- The shipped files are `M:data/BUILD_IEC.16m`, installed as `MEATLOAF` in VICE's data folder. The bridge finds them there and passes `shipped_dir`.

- [ ] **Step 1: Write the tests**

```cpp
TEST(maps)              // "/sd/a" "/SD/a" "sd" "/" "//x" "/sd/../.sys" "/../../etc/passwd" -> table of results
TEST(ignores_case)      // file "Game.PRG": opened as "game.prg"; stat, rename and remove find it too
TEST(case_twins)        // Linux: "A" and "a" exist: each opens its own, "/sd/a" lists both
TEST(refused_names)     // each name above: fopen("w") fails with EINVAL, and the folder stays empty
TEST(utf8_names)        // "Größe/日本.prg": create, list, rename, remove
TEST(utf8_folder)       // the SD folder itself has such a name
TEST(tell_and_seek)     // 300 entries: telldir/seekdir continue at the right entry
TEST(rename_over)       // rename onto an existing file replaces it, as on a board
TEST(read_only)         // write to a read-only file: EACCES; its contents are unchanged
TEST(big_file)          // a hole at 3 GB: size and a read past it are correct
TEST(fill)              // first use copies all; second copies nothing; a changed fb64 is kept;
                        // a new VERSION replaces .www and keeps .sys/config.json; half a copy is completed
```
```python
def test_first_use(self):       # no folders yet: both exist, flash holds .www/index.html.gz, the log says so
def test_no_shipped_files(self) # data folder without MEATLOAF: VICE's log says it, Meatloaf starts
def test_folder_not_writable(self)  # MeatloafFlashDir in a read-only place: the log names the folder; off
def test_vice_files_unchanged(self) # with Meatloaf on, VICE itself still opens its ROMs and a D64 on drive 8
```

- [ ] **Step 2: Run.** Expected: FAIL.
- [ ] **Step 3: Implement.** Compiled with `-U_FORTIFY_SOURCE`, because fortified builds call other names. On Windows the functions use `_wfopen`, `_wstat64` and `_wopendir`. On macOS, check with `nm` that the firmware's calls bind to these; if they do not, the firmware files are compiled with the names redefined.
- [ ] **Step 4: Run** on Linux, and on Windows and macOS through the pull request's checks. Expected: PASS. `nm -D` still shows only `ml_*`.
- [ ] **Step 5: Commit** in `V:`: "Meatloaf: flash and SD card as two folders".

---

### Task 4: The real drives, printer, clock and device 30

**Files:**
- Create: `firmware.cmake`, `port/firmware.{h,cpp}`, `port/system.cpp`, `port/include/` (the missing ESP-IDF headers and `pinmap/vice.h`), `tests/native/images.cpp`, `tests/test_drives.py`, `tests/test_disks.py`
- Modify: `M:lib/bus/iec/IECDevice.h`, `M:include/pinmap.h`, `M:lib/device/iec/fuji.cpp`, and others in `M:` only if a seam is unavoidable
- Delete: `port/devices.{h,cpp}`; `tests/test_devices.py` moves to real files

**Interfaces:**
- Consumes: `mlFilesStart()`, `mlFlashFill()`, `esp_restart()`, cores.
- Produces, in `firmware.h`: `void mlFirmwareStart(uint64_t devicesOn, uint64_t devicesTaken);`, `void mlFirmwareSetTaken(uint64_t taken);`, `void mlFirmwareStop();` (closes every open channel, so that files are written, then ends the tasks).
- Start-up order, as in `M:src/main.cpp`: console commands, flash, SD, `Config.load()`, `mlConfig.load()`, VICE's device list into `mlConfig`, `SYSTEM_BUS.setup()`, `Meatloaf.setup()`, `SessionBroker::setup()`, `Meatloaf.reloadAllConfig()`.
- Seam in `IECDevice.h`: `virtual bool isActive() { return m_isActive && !mlNumberTaken(m_devnr); }` in VICE. So a number that VICE uses stays silent whatever the firmware does, and comes back by itself.
- Built with `EXTRA_FASTLOADERS`, `EXTRA_DISK_FORMATS`, `SD_CARD`, `FLASH_LITTLEFS`, `BUILD_IEC`, `ENABLE_CONSOLE`, `ENABLE_CONSOLE_TCP`. Left out: `DISABLE_{RETROPIXELS,ISCSI,AFP,NFS,SSH,WEBDAV_CLIENT,CAST,WS,LOCATEDB}`, device 16, and all paths with `://` (they answer 74).

- [ ] **Step 1: Write `images.cpp`**, without VICE and without a bus: for each of D64, D71, D81, D80, D82, DNP (by Meatloaf itself), G64, NIB, P64, T64, TAP, CRT, ZIP with a D64 in it, and GZ: open, list, and read one file, compared with the file made by `c1541()` or the sample in `M:test`. Name each format that has no sample in the report.
- [ ] **Step 2: Run.** Expected: FAIL, nothing links.
- [ ] **Step 3: Make the file half link and pass.** `firmware.cmake` lists the files; each file left out has a reason beside it. Commit in `V:`: "Meatloaf: file and disk image code on the PC".
- [ ] **Step 4: Write `test_drives.py` and `test_disks.py`**

```python
# test_drives.py: files in the SD folder, device 9, VICE's 1541 on 8
def test_load_save_list(self):      # LOAD 1, 254, 255 and 50000 bytes; SAVE; every byte compared on the PC;
                                    # LOAD"$",9 then LIST shows the names and types
def test_all_numbers(self):         # 9 to 15 on at once, each in its own folder: each loads its own file
def test_seq_write_append(self):    # OPEN 2,9,2,"A,S,W" / PRINT# / CLOSE; ",S,A"; read back
def test_rel(self):                 # 20 records written, 3 read back in another order
def test_dos_commands(self):        # S: R: N: C: I: UI, CD, MD, RD, M-R: status text as on a board
def test_printer(self):             # OPEN 4,4: PRINT#4,"HELLO": CLOSE 4 -> a file in .print holds HELLO
def test_clock(self):               # device 29: date and time are the PC's, within 2 s and its time zone
def test_device_30(self):           # OPEN 15,30,15: status line; listing of 30 as on a board
def test_numbers_change_sides(self) # as test_number_changes_sides in stage 1, with real files; also during
                                    # RESET, after which the firmware turns its devices on by itself
def test_settings_are_kept(self):   # CD in device 9, VICE ended and started: the same folder; devices.json
                                    # has it; VICE's own TZ variable is unchanged
def test_folder_changes_while_running(self) # a file added, replaced and deleted on the PC shows at once
def test_reset_and_off_while_saving(self)   # reset, and Meatloaf off, in mid-SAVE: the next start lists and
                                            # loads other files; the PC file is closed and can be deleted
# test_disks.py
def test_load_from_images(self):    # CD"DISK.D64", LOAD"$", LOAD: D64, D71, D81, DNP, ZIP with a D64
def test_save_into_images(self):    # SAVE into D64, D71, D81: c1541 -validate clean, every byte compared
def test_block_commands(self):      # U1, U2, B-P on a D64: blocks compared with c1541's
def test_full_image(self):          # SAVE into a full D64: 72, and the image is byte-identical to before
def test_read_only_image(self):     # 26 on SAVE, image unchanged; the same for a full PC disk (small tmpfs)
def test_disk_with_vice(self):      # Meatloaf and VICE's 1541 with the same D64, one after the other: same data
```

- [ ] **Step 5: Run.** Expected: FAIL.
- [ ] **Step 6: Make the devices link and run.** Remove the `MEATLOAF_VICE` parts of `M:lib/bus/iec/protocol/n0sd0s.cpp`, which stand in for the real drive. Fix in `M:`, for boards too: `U8Char.cpp` reads one byte past a lone `$E0`.
- [ ] **Step 7: Run** all tests, also `test_drives.py` with x64, and `test_scan.py`. Build both boards. Expected: PASS, both build.
- [ ] **Step 8: Commit** in `M:`: "IEC: a device number can be taken by another device", and in `V:`: "Meatloaf: real drives, printer, clock and device 30".

---

### Task 5: Fast loaders, `iec dump` and repeatable runs

**Files:**
- Create: `tests/test_fastload.py`, `tests/c64/jiffyload.s`, `tests/c64/turbo.s`
- Modify: `tests/test_repeat.py`, `tests/measure_speed.py`; `port/` where the tests show a fault

**Interfaces:**
- Consumes: real drives (Task 4).
- `jiffyload.s`: our own C64 code for JiffyDOS reading, since its ROM may not be shipped. `turbo.s`: uploads and uses one loader that Meatloaf knows by its checksum and whose code is free. If none is free, this test uses a loader the developer has, is skipped on GitHub, and the report says so.

- [ ] **Step 1: Write the tests**

```python
def test_jiffydos_bytes(self):      # 50000 bytes on PAL and NTSC, compared; at least 5 times as fast as LOAD
def test_uploaded_loader(self):     # the console log names the loader; file compared
def test_loader_takes_the_bus(self) # the other Meatloaf devices are silent until reset, then answer again
def test_dump_equals_image(self):   # iec dump of VICE's 1541, 1571 and 1581: identical to the mounted image
def test_write_and_copy(self):      # iec write to a 1541, iec copy 8 9: identical; c1541 -validate clean
def test_repeat_with_files(self):   # two runs, same folders: identical line logs for a LOAD and a SAVE
```

- [ ] **Step 2: Run.** Expected: some FAIL. Find each fault with the line log and compare with `M:docs/iec-host.md`. Loader and host code is changed only if a board would fail in the same way.
- [ ] **Step 3: Measure** with `measure_speed.py`: idle, `LOAD`, JiffyDOS, `iec dump`. Expected: full speed for all, idle under 5 points of one core. If a load is not at full speed, have fewer task switches per cycle, and measure again. Write the figures into the spec.
- [ ] **Step 4: List for Jaime** which loaders ran and which only compile. Put it in `README.md`.
- [ ] **Step 5: Commit** in `V:`: "Meatloaf: fast loaders and disk copies tested"; in `M:` the figures.

---

### Task 6: The board's own console

**Files:**
- Create: `port/stdio.{h,cpp}`, `port/sockets.{h,cpp}`, `tests/native/stdio.cpp`
- Modify: `firmware.cmake`, `port/firmware.cpp`, `tests/test_console.py`, `M:lib/server/tcpsvr.cpp` (port, address and socket calls, as a seam)
- Delete: `port/shell.{h,cpp}`, `port/tcp_console.{h,cpp}`

**Interfaces:**
- Produces, in `stdio.h`: `FILE *&mlStdout();`, `FILE *&mlStdin();` of the running task; `stdout`, `stdin` and `stderr` are defined as these in firmware files, and the library has its own hidden `printf vprintf puts putchar fwrite fputs fputc fprintf vfprintf fflush fgetc fileno`. Output of tasks without a console goes to the serial console, whose text goes to the log file. It has no input until 2b.
- Produces, in `sockets.h`: `mlAccept mlConnect mlRecv mlSend mlSelect mlShutdown mlClose` with the system's parameters and results, which give up the turn instead of blocking. A timeout set with `SO_RCVTIMEO` or `SO_SNDTIMEO` counts in real time. Closing a socket from another task wakes the one that waits for it.
- Commands: all of a board's except those of the network, GPIO, display, PS/2 and modem. `help` lists only what is there. `reboot` restarts Meatloaf (Task 1), `baud` answers as in stage 1, `exit` closes the connection.
- **What a web page can send to the TCP console [proposed]:** a browser can send web requests, encrypted hellos, and call setup data (TURN), whose text the page chooses. So a connection closes without running anything when its first byte is `$00`, `$01` or `$16`, or its first line ends in ` HTTP/1.0` or ` HTTP/1.1`.

- [ ] **Step 1: Write the tests.** All of `test_console.py` stays, and gets:

```python
def test_board_commands(self):      # ls, cd, cat, hex, cp, mv, rm, mkdir on /sd and inside a D64
def test_two_commands_at_once(self) # serial output and TCP: each text goes only to its own console
def test_answers_during_transfer(self)  # "ls /sd" during LOAD and during iec dump, each within 1 s emulated
def test_reboot(self):              # the C64's program goes on; the same port answers again; drives work
def test_big_output(self):          # hex of 1 MB: complete, and the C64's cycle counter goes on
def test_binary_first_bytes(self):  # $16..., $00 $03..., $01 $01... with "\nrm /sd/a\n" in them: closed, a is there
def test_typed_ahead(self):         # two lines sent at once: both run, also over a C64 reset
def test_client_vanishes(self):     # Linux: packets dropped: the next client gets a prompt within 15 s
```
```cpp
TEST(stdout_per_task)   // two tasks print at the same time: each stream holds only its own text
TEST(formats)           // %s %5d %-8s %lu %llu %zu %.2f %%, 100 KB string: as the system's printf
TEST(close_wakes)       // mlRecv() in one task, mlClose() in another: returns -1 at once
```

- [ ] **Step 2: Run.** Expected: FAIL.
- [ ] **Step 3: Implement,** using `Console.cpp` and `tcpsvr.cpp` as they are.
- [ ] **Step 4: Run** all tests, and build both boards. Expected: PASS.
- [ ] **Step 5: Commit** in `M:`: "TCP console: port and address can be set", and in `V:`: "Meatloaf: the board's own console".

---

### Task 7: Web pages and WebDAV

**Files:**
- Create: `third_party/{esp_http_server,http_parser,mbedtls}/`, `port/web.cpp`, `tests/test_web.py`, `M:test/native/test_web_pages/test_web_pages.cpp`
- Modify: `firmware.cmake`, `port/firmware.cpp`, `M:data/BUILD_IEC.16m/.www/assets/index-*.js.gz`, `M:lib/www/web_server.cpp` (only if a seam is unavoidable)

**Interfaces:**
- Consumes: `sockets.h`, `mlFilesMap()`, cores.
- The server starts with `httpServer.start()`, without the lazy listener. `HTTPD_DEFAULT_CONFIG()` in the copied header takes the port from `uint16_t mlWebPort();`. Its control socket gets a free port, since a fixed one clashes between two VICEs. Its time limits count in real time.
- From mbedTLS only MD5, SHA-1, SHA-256, SHA-512, HMAC and Base64.
- Resource `MeatloafWebPort` (`-meatloafwebport`, 8064; 0 = free; -1 = off). VICE's log: `Meatloaf: web pages on http://127.0.0.1:<port>/`, or `Meatloaf: web port 8064 is in use`.
- In `index-*.js.gz`: `${window.location.hostname}` becomes `${window.location.host}` in the WebDAV address and in `ws://.../ws`. Nothing else in the file changes.
- Produces, in `vice.py`: `.web(method, path, body=b"", headers={}) -> (status, headers, body)`, `.web_port() -> int`.

- [ ] **Step 1: Write `test_web_pages.cpp`** in `M:`: no shipped `.js.gz` holds `location.hostname}/ws` or a WebDAV address without the port. Run it. Expected: FAIL. Change the two places, run again. Expected: PASS. On a board nothing changes: at port 80, `location.host` is the name alone.
- [ ] **Step 2: Write `test_web.py`**

```python
def test_pages(self):               # /, every file under .www: status 200, right type; gz ones unpack to the original
def test_sd_pages_win(self):        # .www/index.html in the SD folder is served instead
def test_put_then_load(self):       # PUT /sd/a.prg of 50000 bytes over WebDAV; the C64 loads it, compared
def test_save_then_get(self):       # the C64 saves; GET gives the same bytes; Range gives the middle part
def test_webdav(self):              # PROPFIND, MKCOL, COPY, MOVE, DELETE, LOCK; runs M:test/hardware/webdav_check.sh
def test_chunked_and_expect(self):  # PUT as Finder (chunked) and as curl (Expect: 100-continue): under 1 s
def test_big_file(self):            # 100 MB up and down, compared; the C64 keeps its timing during it
def test_while_loading(self):       # a page with 20 files during a LOAD: all arrive, loaded bytes correct
def test_console_page(self):        # headless Chromium: the console page runs "iec scan" and shows its answer
def test_live_update(self):         # two browsers on /ws: a change in one shows in the other
def test_private_files(self):       # /.sys/adbkey and /.sys/airplay.json: 403
def test_two_vices(self):           # port 0 twice: different ports, both answer
def test_paused_and_warp(self):     # paused 30 s with /ws open: works after it; warp: a slow PUT (20 s) completes
def test_client_disappears(self):   # the client breaks off a PUT and a GET: server goes on, no partial file left
def test_vice_ends_during_transfer(self)   # VICE ends within 2 s
```

- [ ] **Step 3: Run.** Expected: FAIL.
- [ ] **Step 4: Implement.** If WebDAV needs something of `esp_http_server` that cannot work on the PC, write a replacement with the same calls, as the spec allows.
- [ ] **Step 5: Run** all tests. Expected: PASS. Build both boards.
- [ ] **Step 6: Commit** in `M:`: "Web pages: use the page's own port", and in `V:`: "Meatloaf: web pages and WebDAV".

---

### Task 8: Who may reach the servers

**Files:**
- Modify: `port/web.cpp`, `port/sockets.cpp`, `port/library.cpp`, `V:vice/src/iecbus/meatloaf-bridge.c`, `tests/test_web.py`, `tests/test_console.py`

**Interfaces:**
- Consumes: `ml_set_servers()`, `ml_server_port()` (Task 1).
- Produces, in `web.cpp`, called for every request before any Meatloaf code: `bool mlWebAllowed(const char *host, const char *origin, const char *referer, const char *fetchSite, bool remote);` Refused requests get 403 and the text `Meatloaf does not accept requests from other web sites.`
- Rules:
  - `Host` must be `127.0.0.1` or `localhost`, with remote access also one of this computer's IPv4 addresses, its name, or its name with `.local`. A missing or doubled `Host` is refused. The port must be the server's.
  - `Origin` and `Referer`, if present, must have the same host and port as `Host`. `Origin: null` is refused.
  - `Sec-Fetch-Site`, if present, must be `same-origin` or `none`.
  - No answer allows other sites to read it: `Access-Control-Allow-Origin` is left out.
- Changing `MeatloafTCPPort`, `MeatloafWebPort` or `MeatloafRemoteAccess` restarts only the two servers and closes their connections. With remote access on, VICE's log lists every address to type.

- [ ] **Step 1: Write the tests**

```cpp
TEST(web_allowed)   // table: each rule above, upper case, trailing dot, IPv6 "[::1]", "127.0.0.1.evil.com",
                    // "localhost:1", empty values; with remote access on and off
```
```python
def test_other_sites(self):         # Chromium on a page at another port: fetch, form, image, script and
                                    # WebSocket to Meatloaf: all refused, no file changed, no command run,
                                    # no Access-Control-Allow-Origin in any answer;
                                    # with remote access on and off
def test_other_host_name(self):     # Host: evil.example, answering at 127.0.0.1: 403
def test_programs_without_origin(self)  # curl and a WebDAV client: accepted
def test_remote_access(self):       # off: the LAN address refuses the connection for web and TCP;
                                    # on: page, WebDAV PUT and console work there; off again: refused,
                                    # open connections closed; a LOAD running all the time is correct
def test_port_changes(self):        # new port while running: old one closed, new one answers
```

- [ ] **Step 2: Run.** Expected: FAIL.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** all tests. Expected: PASS.
- [ ] **Step 5: Commit** in `V:`: "Meatloaf: refuse other web sites, remote access for all servers".

---

### Task 9: Whole-stage checks

**Files:**
- Modify: `V:.github/workflows/meatloaf-tests.yml`, `README.md`, `tests/README.md`, `V:vice/doc/vice.texi`, the spec, `M:docs/` (one page on Meatloaf in VICE)

- [ ] **Step 1: Run everything** on Linux with x64sc, and `test_drives`, `test_disks`, `test_scan` with x64. Expected: PASS. VICE builds and runs without the submodule, as before.
- [ ] **Step 2: Extend the GitHub checks:** library tests on Windows and macOS include files, images, sockets and the web server. Tests that need Chromium or a tmpfs run on Linux only. Expected: all three green. If GitHub gives no macOS machine, the report says that macOS is unproven.
- [ ] **Step 3: Check every open point of stage 1** in `/mnt/project-files/notes/meatloaf-in-vice-stage1-open-points.md`: done here (with its test), moved to 2b or 2c, or left open with the reason.
- [ ] **Step 4: Run the speed measurements again** and compare with Task 5. Expected: idle under 5 points of one core with the web server on, and full speed during a `LOAD`.
- [ ] **Step 5: Write the help:** how to switch it on, the two folders, what `MeatloafDevices` does, WebDAV from Explorer and Finder, remote access and its risk, what waits for stage 3.
- [ ] **Step 6: Commit** in both, push, and open the two pull requests: first `M:`, then `V:` with the submodule on `M:`'s merge commit.

**Done when:** the C64 in VICE loads, saves and lists from both folders and from disk images with every byte compared; the console answers during a transfer; a file put over WebDAV loads on the C64; other sites are refused; and both boards build. Not proven by this plan: wire timing against a real board (the captures are still missing), and real programs for most fast loaders (by hand, when Jaime is at the PC).
