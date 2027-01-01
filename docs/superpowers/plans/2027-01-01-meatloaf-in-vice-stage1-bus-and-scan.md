# Meatloaf in VICE, stage 1 (bus and scan) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** x64sc loads Meatloaf as a library that sits on the emulated serial bus, so that `iec scan` finds VICE's drives and the C64 finds every Meatloaf device that is on.

**Architecture:** VICE gets one new C file, the bridge, which loads the library, runs it up to a given cycle and puts its pulls on the five bus lines. The library is Meatloaf's own bus code compiled for the PC, with a clock in nanoseconds and tasks that take turns on VICE's emulation thread. The bridge is built and proven first, against a small fake library that plays a script, so bus errors and Meatloaf errors cannot hide each other.

**Tech Stack:** C99 (VICE, autotools), C++17 (library, CMake), minicoro for task switching, Python 3 `unittest` (standard library only) against headless x64sc, cc65 for the C64 test programs.

**Spec:** `docs/superpowers/specs/2027-01-01-meatloaf-in-vice-design.md`

## Global Constraints

- Two repositories. `V:` below means `idolpx/vice-emu`, `M:` means `idolpx/meatloaf`. Branch in both: `claude/project-thread-r76cer`. VICE base: trunk r46552 (`6dab92f`); compare with SVN again before Task 1.
- VICE code stays C. Everything that exists only for VICE is in `V:`; the PC port and library build are in `V:vice/src/meatloaf/`.
- `M:` files change only where a seam is needed, and firmware behaviour must not change. Seams use `#ifdef MEATLOAF_VICE`, which only the library build defines.
- Meatloaf off: same function pointers as today, identical bus results.
- Time: 100 ns per pin access or clock read (`ML_PIN_COST_NS`), 2 us from ATN falling to the handler (`ML_ATN_RESPONSE_NS`). All other code takes no time.
- Nothing waits for the operating system on the emulation thread. Only the watchdog uses real time: 2 seconds without the clock moving.
- TCP console: 127.0.0.1 only, or all IPv4 addresses with `MeatloafRemoteAccess` on (off at first), default port 2323, 0 = a free port, off at first, opens only when Meatloaf is ready for commands.
- No device list or limit in VICE. A number VICE uses is kept off in Meatloaf; every other number is Meatloaf's.
- Scan right after power-on answers `the bus is not idle (CLK is held low)`.
- New Meatloaf source files (library included) start with the GPL v3 header from `M:AGENTS.md`. The bridge, as a VICE file, uses VICE's header. Vendored code keeps its own.
- No AI attribution anywhere, commit messages and pull requests included. Author: `Jaime Idolpx <jaime@idolpx.com>`; set it in both clones first.
- Stage 1 covers x64sc, then a check of x64. Other machines must still build and behave as today.

## Review Focus

Likely to bite, and not named in the spec's own tests. Each has a test in the task shown.

1. **VICE's cycle counter jumps back to 6 on every reset**, and to any value when a snapshot loads. Meatloaf's clock must go on forwards, and the bus must work afterwards. (Task 3)
2. **SRQ pulses closer together than one bridge run** would reach CIA 1 as one edge. Every falling edge must arrive at its own cycle. (Task 3 with the fake, Task 6 with Meatloaf)
3. **Turning Meatloaf off, or resetting, in the middle of a transfer** must leave no line pulled. VICE's own drive must load straight afterwards. (Task 3)
4. **A TCP client that disconnects, or stops reading, during a command** must not stop VICE or block the next client. (Task 7)
5. **A drive switched on in VICE while Meatloaf has the same number on** must take the number at once, and give it back when removed. (Task 8)

## Files

| File | Responsibility |
|---|---|
| `V:vice/src/meatloaf/ml_vice_api.h` | The C API both sides include. Nothing else is shared. |
| `V:vice/src/iecbus/meatloaf-bridge.{c,h}` | Load and unload, resources and options, clock offset, alarm, pulls, line log. In `iecbus/` because every machine already links that library. |
| `V:vice/src/iecbus/iecbus.c` | One ATN function, one automatic-answer function, the `conf3` variant with Meatloaf. |
| `V:vice/src/drive/drive.c` | Calls the bridge before drives move. |
| `V:vice/src/meatloaf/CMakeLists.txt` | Builds the library. |
| `V:vice/src/meatloaf/firmware` | Git submodule of `M:`. |
| `V:vice/src/meatloaf/port/clock.{h,cpp}` | Meatloaf time, interrupts, pins. |
| `V:vice/src/meatloaf/port/tasks.{h,cpp}` | Tasks, and the FreeRTOS calls Meatloaf uses. |
| `V:vice/src/meatloaf/port/include/` | Replacement headers (`freertos/*`, `esp_timer.h`, `esp_cpu.h`, `driver/gpio.h` and so on). |
| `V:vice/src/meatloaf/port/devices.{h,cpp}` | Bus object, bus task and the minimal devices. |
| `V:vice/src/meatloaf/port/shell.{h,cpp}`, `tcp_console.{h,cpp}` | The stage 1 consoles. |
| `V:vice/src/meatloaf/port/library.cpp` | The API functions. |
| `V:vice/src/meatloaf/third_party/minicoro.h` | Vendored, pinned, licence kept. |
| `V:vice/src/meatloaf/tests/` | `fakelib.c`, C64 programs, `vice.py` (starts x64sc, talks to the binary monitor), tests. |
| `M:lib/console/Commands/IECBusCommands.{h,cpp}` | `iec scan`, `iec state` and `iec send`, moved out of `IECCommands.cpp` so that they need no drive code. |

**Calls made here, all [proposed]:**

- **The stage 1 console is a small shell**, not `Console.cpp`. That file pulls in every command, the drives, Wi-Fi and settings. The shell runs the real `iec scan`, `iec state` and `iec send`. Stage 2, which brings the drives, replaces it with `Console.cpp`.
- **The minimal devices** use the firmware's own `IECFileDevice` and answer a status and one fixed file. So real Kernal transfers already run on the real bus code.
- **The library is built by its own CMake command.** VICE's build does not need it. Packaging both together is part of stage 2's downloads.

---

### Task 1: Test harness and "before" recordings

Must be finished before any VICE source changes.

**Files:**
- Create: `V:vice/src/meatloaf/tests/build-vice.sh`, `tests/vice.py`, `tests/test_off.py`, `tests/baseline/*.log`, `tests/README.md`

**Interfaces:**
- Produces: `build-vice.sh <build-dir>` (out-of-tree, `--enable-headlessui`, no sound drivers; leaves `<build-dir>/src/x64sc`, `x64`, `c1541`).
- Produces, in `vice.py`:
  - `class Vice(args: list[str], exe="x64sc")`, a context manager; picks a free binary monitor port, points at `vice/data`, warp on, sound off; `.log` is VICE's log text.
  - `.run_until_screen(text: str, max_cycles: int) -> str`, `.screen() -> str`, `.type(text: str)`, `.load_prg(path, run=True)`, `.mem(addr, length) -> bytes`, `.reset()`, `.set_resource(name, value)`, `.save_snapshot(path)`, `.load_snapshot(path)`, `.cycles() -> int`
  - `x64sc_path()`, `c1541(*args)`
- Produces, in `test_off.py`: `record_bus(vice_args, program) -> list[str]`, the monitor's trace of every access to `$DD00` with its cycle and value.

- [ ] **Step 1: Install the build tools** (`flex xa65 byacc dos2unix cc65`, from Ubuntu) and write `build-vice.sh`. Run it. Expected: `x64sc -version` prints 3.11.
- [ ] **Step 2: Write `vice.py` and a smoke test** `test_boots_to_ready`: `assertIn("READY.", v.run_until_screen("READY.", 5_000_000))`. Run `python3 -m unittest discover -s vice/src/meatloaf/tests -k boots`. Expected: PASS.
- [ ] **Step 3: Write `test_off.py`** with four cases, each loading the same 20-block file made by `c1541`: a 1541 on 8; a 1571 on 8 with a 1581 on 9; an IEC device on 10 (a folder); and virtual devices only.

```python
def test_bus_is_unchanged(self):
    for name, args, program in CASES:
        with self.subTest(name):
            self.assertEqual(read_baseline(name), record_bus(args, program))
```

- [ ] **Step 4: Record the baselines** from the unchanged VICE, run the test twice. Expected: PASS twice (a difference means the recording is not repeatable; fix that first, for example the drive's starting position or the real-time clock).
- [ ] **Step 5: Commit** in `V:`: "Meatloaf: test harness and bus recordings of unchanged VICE".

---

### Task 2: The API, the loader and the switch

**Files:**
- Create: `V:vice/src/meatloaf/ml_vice_api.h`, `V:vice/src/iecbus/meatloaf-bridge.{c,h}`, `V:vice/src/meatloaf/tests/fakelib.c`, `tests/test_loader.py`
- Modify: `V:vice/src/iecbus/Makefile.am`, `V:vice/src/c64/c64.c` (resources, options, init, shutdown; x64 and x64sc only)

**Interfaces:**
- Produces `ml_vice_api.h`, complete:

```c
#define ML_VICE_API_VERSION 1
/* A set bit means the line is low, or pulled low. */
#define ML_LINE_ATN   0x01
#define ML_LINE_CLK   0x02
#define ML_LINE_DATA  0x04
#define ML_LINE_SRQ   0x08
#define ML_LINE_RESET 0x10

typedef struct ml_host_s {
    void *ctx;
    /* Lines at cycle clk. VICE's drives are first run up to clk. */
    uint8_t (*read_lines)(void *ctx, uint64_t clk);
    /* Meatloaf's pulls from cycle clk on. VICE's drives are first run up to clk. */
    void (*set_pulls)(void *ctx, uint64_t clk, uint8_t pulls);
    void (*log)(void *ctx, const char *text);
} ml_host_t;

typedef struct ml_config_s {
    uint64_t start_clk;
    double   clock_hz;          /* C64 cycles per second */
    const char *flash_dir;      /* UTF-8 */
    const char *sd_dir;
    const char *console_log;    /* NULL = none */
    int      tcp_port;          /* -1 = off, 0 = any free port */
    uint64_t devices_on;        /* bit n = device n */
    uint64_t devices_taken;     /* bit n = VICE uses number n */
} ml_config_t;

int      ml_vice_api_version(void);
int      ml_start(const ml_host_t *host, const ml_config_t *config, char *error, size_t error_size); /* 0 = ok */
uint64_t ml_run_until(uint64_t clk);           /* returns the cycle it next needs to run at */
void     ml_lines_changed(uint64_t clk, uint8_t lines);  /* the computer changed ATN, or RESET changed */
void     ml_set_devices_taken(uint64_t taken);
void     ml_restart(uint64_t clk);             /* drop all pulls and start again, as after power-on */
void     ml_stop(void);
```

  `clk` always counts forwards; the bridge adds an offset to VICE's counter.
- Produces, in `meatloaf-bridge.h`: `int meatloaf_resources_init(void)`, `int meatloaf_cmdline_options_init(void)`, `void meatloaf_init(void)`, `void meatloaf_shutdown(void)`, `int meatloaf_enabled(void)`.
- Resources and options: `Meatloaf` (`-meatloaf`, `+meatloaf`, 0), `MeatloafLibrary` (`-meatloaflib`; empty = `libmeatloaf` with the platform's ending, next to the program, then in VICE's data folder), `MeatloafFlashDir` (`-meatloafflash`; empty = `meatloaf/flash` in VICE's user data folder), `MeatloafSDDir` (`-meatloafsd`; empty = `meatloaf/sd` there), `MeatloafTCPPort` (`-meatloaftcp`, -1), `MeatloafConsoleLog` (`-meatloafconsolelog`), `MeatloafLineLog` (`-meatloaflinelog`), `MeatloafDevices` (`-meatloafdevices`, numbers and ranges such as `4,9-15,29,30`; default `4,8,9,16,30`).
- Produces `fakelib.c`: reads a script from the file named by `ML_FAKE_SCRIPT`, one action per line: `<cycle> pull <LINES|->`, `<cycle> read`, `<cycle> say <text>`. `read` writes the lines it saw through `log`. Cycles count from `ml_start`. Built with `-DFAKE_VERSION=n` for the version test.

- [ ] **Step 1: Write `test_loader.py`**

```python
def test_missing_library(self):      # switch stays off, VICE runs on
    with Vice(["-meatloaflib", "/nowhere/libmeatloaf.so", "-meatloaf"]) as v:
        v.run_until_screen("READY.", 5_000_000)
        self.assertEqual(0, v.get_resource("Meatloaf"))
        self.assertIn("Meatloaf: cannot load /nowhere/libmeatloaf.so", v.log)
def test_wrong_version(self):
    ...  # fake built with version 2
        self.assertIn("Meatloaf: the library has interface version 2, this VICE needs 1", v.log)
def test_on_off_on(self):            # "fake: start" twice, "fake: stop" once before the second
def test_device_list(self):          # "4,9-15,29,30" -> mask 0x6000FE10; "3-", "31" and "x" are refused
```

  Add `get_resource(name)` to `vice.py`.
- [ ] **Step 2: Run.** Expected: FAIL, unknown option `-meatloaf`.
- [ ] **Step 3: Implement the loader** with `vice_dynlib_open/symbol/error/close`. All API functions are looked up before `ml_start`; one missing is an error that names it. Valid device numbers are 4 to 30, the IEC range; that is the bus's limit and not a list of devices. Turning off calls `ml_stop()` and closes the library.
- [ ] **Step 4: Run** the loader tests and `test_off.py`. Expected: PASS.
- [ ] **Step 5: Commit** in `V:`: "Meatloaf: load the library and its settings".

---

### Task 3: Meatloaf on the bus (the spec's first risk)

**Files:**
- Modify: `V:vice/src/iecbus/iecbus.c`, `V:vice/src/iecbus.h`, `V:vice/src/drive/drive.{c,h}`, `V:vice/src/c64/c64.c`, `V:vice/src/c64/c64-snapshot.c`, `V:vice/src/c64/vsid-stubs.c`, `meatloaf-bridge.{c,h}`
- Create: `tests/test_bus.py`, `tests/c64/srqcount.s` (counts CIA 1 FLAG interrupts and stores the timer B value of each at `$C100`)

**Interfaces:**
- Consumes: Task 2's API and `fakelib.c`.
- Produces, in `iecbus.c`: `static void iecbus_atn_changed(void)` (signals each drive's chip), `static void iecbus_recompute_drives(void)` (automatic ATN answer), both used by `conf1` to `conf3` too; `void iecbus_meatloaf_enable(int on)`; `void iecbus_meatloaf_pulls(uint8_t pulls)`; `uint8_t iecbus_lines(void)` (`ML_LINE_*`); `uint64_t iecbus_numbers_in_use(void)` (bit n set when `iecbus_status_set()` was told of a drive type, an IEC device or a virtual device on n, or a printer is on it; the True Drive switch alone does not count, because it is on for empty numbers too).
- Produces, in `drive.h`: `extern void (*drive_before_catch_up)(CLOCK clk)` (NULL when off), `void drive_run_to(CLOCK clk)` (runs the drives, never calls back).
- Produces, in the bridge: `void meatloaf_run_to(CLOCK clk)`, `void meatloaf_clock_jump(CLOCK new_clk)`.

**How it fits together:**

- `iecbus.c` keeps the computer's own value apart (`computer_bus`) and sets `iecbus.cpu_bus = computer_bus & ~meatloaf pulls`. All four drive port files start from `cpu_bus`, so they need no change, and ATN from Meatloaf reaches them the same way.
- `drive_before_catch_up` is called first in `drive_catch_up_hook`, `drive_catch_up_one_hook`, `drive_cpu_execute_all`, `drive_cycle_hook` and `drive_vsync_hook`. The bridge ignores the call while Meatloaf or a drive is already running (one flag, the re-entry guard).
- `read_lines` and `set_pulls` call `drive_run_to(clk)` and `serial_iec_device_exec(clk)` first. A pull that changes ATN then calls `iecbus_atn_changed()`.
- An alarm in `maincpu_alarm_context` runs Meatloaf at the cycle `ml_run_until()` returned, and no later than 1000 cycles after the last run.
- SRQ falling calls `ciacore_set_flag(machine_context.cia1)`. Meatloaf pulling RESET calls `machine_trigger_reset(MACHINE_RESET_MODE_RESET_CPU)` once per falling edge; the restart this causes must not call `ml_restart`, or Meatloaf could never release the line by itself. Any other machine reset gives Meatloaf a RESET pulse of 20 000 cycles through `ml_lines_changed`.
- Line log format, one line per change: `<cycle> A<0|1> C<0|1> D<0|1> S<0|1> R<0|1> m<pulls in hex>`, 1 = high.

- [ ] **Step 1: Write `test_bus.py`** with the fake library:

```python
def test_fake_listen_reaches_1541(self):      # pull ATN+CLK, wait 1000 cycles, read: the 1541 holds DATA
    self.assertEqual(["ATN CLK DATA"], reads(v.log))
def test_each_drive_type_answers_atn(self):   # the same for 1571, 1581, 2000, 4000, CMDHD
def test_iec_device_answers_atn(self):        # a folder on 10, no drive
def test_four_drives_in_step(self):           # 8-11 on, 200 reads 50 cycles apart: no hang, no re-entry warning
def test_fake_data_reaches_c64(self):         # pull DATA: bit 7 of $DD00 reads 0; release: 1
def test_srq_edges_keep_their_cycle(self):    # 9 pulses 200 cycles apart: srqcount sees 9, each gap 200 +/- 8
def test_reset_by_meatloaf(self):             # the C64 restarts once and reaches READY.
def test_reset_during_pull(self):             # pull CLK, reset VICE: line released, LOAD"$",8 works
def test_off_during_pull(self):               # the same, with Meatloaf=0
def test_clock_goes_forward(self):            # say at 1M and 5M cycles, reset at 3M: both lines appear, in order
def test_snapshot(self):                      # save at 2M, go on, pull DATA, load: released, "fake: restart" logged
def test_idle_drive_modes(self):              # drives set to "no idle", "trap idle", "skip cycles": LOAD works
```

  The automatic tests cannot use CMD ROMs, so `CMDHD`, `2000` and `4000` are skipped with a message when VICE has no ROM for them.
- [ ] **Step 2: Run.** Expected: FAIL (the fake's pulls change nothing).
- [ ] **Step 3: Pull the repeated ATN and answer code in `iecbus.c` into the two functions,** with no other change. Run `test_off.py`. Expected: PASS.
- [ ] **Step 4: Commit** in `V:`: "iecbus: one function for an ATN change".
- [ ] **Step 5: Add the Meatloaf variant, the hooks, the clock offset and the alarm.** `calculate_callback_index()` chooses the variant whenever Meatloaf is on, whatever drives there are. `meatloaf_clock_jump()` is called where `maincpu_clk` is set back: the machine reset and the snapshot load.
- [ ] **Step 6: Run `test_bus.py` and `test_off.py`.** Expected: PASS.
- [ ] **Step 7: Build x128, xvic, xplus4, xpet and vsid.** Expected: they link, and each starts for 2 000 000 cycles.
- [ ] **Step 8: Commit** in `V:`: "Meatloaf: on the serial bus with ATN, CLK, DATA, SRQ and RESET".

If Step 6 cannot be made to pass because running drives from a Meatloaf read re-enters drive code, stop and bring it to Jaime: the design depends on it.

---

### Task 4: Meatloaf's clock and tasks

**Files:**
- Create: `V:vice/src/meatloaf/CMakeLists.txt`, `port/clock.{h,cpp}`, `port/tasks.{h,cpp}`, `port/include/…`, `third_party/minicoro.h`, `tests/native/test_clock_tasks.cpp` (run by `ctest`)

**Interfaces:**
- Produces, in `clock.h`:

```cpp
constexpr uint64_t ML_PIN_COST_NS = 100;
constexpr uint64_t ML_ATN_RESPONSE_NS = 2000;
constexpr uint32_t ML_CPU_MHZ = 240;               // what esp_cpu_get_cycle_count() counts
uint64_t mlNowNs();
void     mlSpendNs(uint64_t ns);                   // moves time; may switch task or run the ATN handler
void     mlWaitUntilNs(uint64_t t);
uint32_t mlCycleCount();                           // costs ML_PIN_COST_NS, as mlReadLines and mlSetPull do
uint8_t  mlReadLines();
void     mlSetPull(uint8_t line, bool low);
void     mlInterrupts(bool on);
void     mlAttachAtn(void (*handler)(void *), void *arg, bool falling);
void     mlPrecise(bool on);                       // see below
```

- Produces, in `tasks.h`: `uint64_t mlTasksRunUntilNs(uint64_t end)` (returns when a task next wants to run), `void mlTasksStop()`, `void mlIdleUntilLineChange(uint64_t maxNs)`, `void mlWaitSocket(int fd, bool write)`; and the FreeRTOS calls that the files compiled in Task 6 use, under their own names: task create, delete, delay and yield, semaphores, mutexes, queues, notifications.
- Rules: the highest priority ready task runs; equal priorities take turns; time passes only inside `mlSpendNs` and the waits; a run ends exactly at `end`, in the middle of a wait if need be. Stacks are the size asked for or 256 KB, whichever is larger.
- `mlPrecise(true)` gives up the rest of the current run, and until `mlPrecise(false)` `mlTasksRunUntilNs` asks to run again in the next C64 cycle. Without it, SRQ edges made while catching up would all reach the C64 at once.

- [ ] **Step 1: Write the native tests**

```cpp
TEST(wait_ends_at_exact_time)        // wait until 5000: mlNowNs() == 5000
TEST(pin_poll_moves_time)            // 10 reads: 1000 ns
TEST(run_stops_at_end_and_resumes)   // wait 10000, run to 4000, then 12000: woken at 10000, next-run value was 10000
TEST(higher_priority_first)          // order "bus", "console" at the same time
TEST(delay_counts_meatloaf_time)     // vTaskDelay(10 ms) ends at 10 000 000 ns
TEST(atn_handler_after_2us)          // ATN falls at 7000: handler at 9000
TEST(atn_held_back)                  // interrupts off 5000-20000: handler at 20000, once
TEST(mutex_between_tasks)            // also std::mutex in shared code: never held across a switch, asserted
TEST(precise_runs_every_cycle)       // mlPrecise: next-run value is at most one C64 cycle away
TEST(stop_with_tasks_waiting)        // mlTasksStop() with three waiting tasks, then start again: clean under ASan
TEST(watchdog)                       // a task that loops for 2 s of real time without time: reported by name
```

- [ ] **Step 2: Run** `cmake -S vice/src/meatloaf -B build-ml && cmake --build build-ml && ctest --test-dir build-ml`. Expected: FAIL to build, `clock.h` missing.
- [ ] **Step 3: Implement.** The watchdog is a real thread that only watches a counter. It cannot unwind a stuck task, so it logs `Meatloaf: task <name> is stuck` and sets a flag; if the task ever yields, Meatloaf is turned off. If it never does, VICE stays stuck with the reason in its log.
- [ ] **Step 4: Run.** Expected: PASS, and PASS with `-fsanitize=address,undefined`.
- [ ] **Step 5: Commit** in `V:`: "Meatloaf: clock and tasks for the PC".

---

### Task 5: Seams in the firmware

**Files:**
- Modify: `M:lib/bus/iec/IECBusHandlerInternal.h`, `IECBusHandler.{h,cpp}`, `IECDevice.cpp`, `IECFileDevice.cpp`, `IECHost.cpp`, `IECSrqTx.cpp`, `M:lib/console/Commands/IECCommands.cpp`, `M:src/CMakeLists.txt` if its source lists need the new file
- Create: `M:lib/console/Commands/IECBusCommands.{h,cpp}`, `M:test/native/test_iec_bus_commands/test_main.cpp`

**Interfaces:**
- Produces, in `IECBusCommands.h`:

```cpp
// What "iec scan" keeps. The firmware keeps it in devices.json.
struct IecScanStore {
    virtual ~IecScanStore() {}
    virtual void forgetPhysical(uint8_t devnr) = 0;
    virtual void recordPhysical(uint8_t devnr, const char *kind, const char *type) = 0;
    virtual void recordVirtualDisabled(uint8_t devnr) = 0;
    virtual const char *virtualTypeLabel(uint8_t devnr) = 0;
    virtual void save() = 0;
};
using IecPrint = void (*)(const char *format, ...);
bool iecParseScanRange(int argc, char **argv, uint8_t &first, uint8_t &last, const char *&error);
int  iecScan(IECBusHandler &bus, IecScanStore &store, IecPrint print, int argc, char **argv);
int  iecState(IECBusHandler &bus, IecPrint print, int argc, char **argv);
int  iecSend(IECBusHandler &bus, IecPrint print, int argc, char **argv);
```

- Seams, each under `#ifdef MEATLOAF_VICE`: `esp-idf-arduino.h` and `debug.h` are not included, `ml_arduino.h` (Task 6, `port/include`) is; the timer macros keep the ESP32's half-microsecond arithmetic on `mlCycleCount()`, with `timer_wait_until` as a real wait; the pin functions call `mlReadLines` and `mlSetPull`; `IECSrqTx.cpp` calls `mlPrecise(true)` before a byte or a `sendSRQ()` pulse and `mlPrecise(false)` after it, and its counting loops become waits.

- [ ] **Step 1: Write `test_iec_bus_commands`** for the part without a bus: `iecParseScanRange` gives 4 and 30 with no arguments, 8 and 11 for `scan 8 11`, `Invalid start device ID. Must be 0-30.` for `scan 31`, and `Invalid range: start device ID must be <= end device ID.` for `scan 9 8`.
- [ ] **Step 2: Run** `pio test -e native -f native/test_iec_bus_commands`. Expected: FAIL, header missing.
- [ ] **Step 3: Move the three commands,** texts unchanged, and let `IECCommands.cpp` call them with a store that wraps its existing functions. `notify_activity` for a disabled device moves into that store's `recordVirtualDisabled`, so the order of its message and the printed line must stay as it is.
- [ ] **Step 4: Run** that test again, then `test_fastload_detect`, `test_bitfire_disk_change` and `test_device_identity`. Expected: PASS.
- [ ] **Step 5: Add the seams. Build `lolin-d32-pro`, `fujiloaf-rev0` and `esp32-s3-devkitc-1`** before and after. Expected: all link, and a disassembly of `IECBusHandler.cpp.o`, `IECHost.cpp.o` and `IECSrqTx.cpp.o` is identical before and after, line numbers aside. That is the proof that bus timing on a board did not change.
- [ ] **Step 6: Run `iec scan` and `iec state` in the ESP32 emulator** (skill `esp32-emulator`). Expected: the same text as before the change.
- [ ] **Step 7: Commit** in `M:`: "IEC: scan, state and send without the drive code" and "IEC: allow the bus code to run on another clock". Push.

---

### Task 6: The library, and the C64 finds its devices

**Files:**
- Create: `V:vice/src/meatloaf/firmware` (submodule at Task 5's commit), `port/devices.{h,cpp}`, `port/library.cpp`, `port/include/ml_arduino.h`, `tests/c64/finddev.s`, `tests/test_devices.py`
- Modify: `V:vice/src/meatloaf/CMakeLists.txt`

**Interfaces:**
- Consumes: Tasks 2, 4 and 5.
- Produces, in `devices.h`: `extern IECBusHandler IEC;`, `void mlDevicesStart(uint64_t on, uint64_t taken);`, `void mlDevicesSetTaken(uint64_t taken);` A device is active when it is on and not taken.
- Each minimal device answers status `73,MEATLOAF <n>,00,00`, serves the PRG `TEST` (load address `$C000`, 1024 bytes, byte i = `(i * 7 + n) & 255`) and answers `62,FILE NOT FOUND,00,00` for any other name.
- The bus task is called `bus_iec`, priority 17, as on a board; when no transfer is under way it calls `mlIdleUntilLineChange()`.
- All of `M:lib/bus/iec` except `iec.cpp` is compiled, the fast loaders included (`EXTRA_FASTLOADERS`). Only the `ml_*` API functions are visible.

- [ ] **Step 1: Write `finddev.s`:** for each number 4 to 30, Kernal LISTEN, UNLISTEN, then READST; a 1 at `$C400 + n` when present. Then `test_devices.py`:

```python
def test_c64_finds_all(self):      # -meatloafdevices 4,9-15,29,30 with VICE's 1541 on 8
    self.assertEqual([4, 8, 9, 10, 11, 12, 13, 14, 15, 29, 30], found(v))
def test_load_from_each(self):     # LOAD"TEST",n,1 for 4, 9-15, 29, 30: 1024 bytes compared
def test_load_from_1541_still_works(self)   # with Meatloaf on: the 20-block file, compared
def test_status_and_missing_file(self)
def test_srq_bytes(self):          # apps/srq/srqrecv.s shows "HELLO 123" sent with sendSRQByte()
def test_datasette(self):          # Meatloaf on and quiet: LOAD from a TAP file works
def test_bit_edges(self):          # line log of a LOAD: the sender's data set-up and CLK times lie within 2 us
                                   # of the values in IECBusHandler.cpp's standard byte routine
def test_reset_during_load(self):  # reset halfway, then LOAD again: 1024 bytes correct
def test_symbols(self):            # nm -D: only the seven ml_* functions are defined
```

  `test_srq_bytes` needs something to start the sending before the console exists: the library sends the text in `ML_TEST_SRQ` once, 1 second after the first ATN. Task 7 replaces this with `iec send` and removes it.
- [ ] **Step 2: Run.** Expected: FAIL, no library.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** the tests of Tasks 1 to 6. Expected: PASS. Run `test_devices.py` with x64 too.
- [ ] **Step 5: Check that VICE builds from a clone without the submodule.** Expected: it builds; `-meatloaf` says the library cannot be loaded.
- [ ] **Step 6: Commit** in `V:`: "Meatloaf: the library with minimal devices".

---

### Task 7: The consoles

**Files:**
- Create: `port/shell.{h,cpp}`, `port/tcp_console.{h,cpp}`, `tests/test_console.py`
- Modify: `port/library.cpp`, `ml_vice_api.h`, `V:vice/src/iecbus/meatloaf-bridge.c`, `V:vice/doc/vice.texi`, `tests/fakelib.c`, `tests/vice.py`, `tests/test_devices.py`, `tests/test_loader.py`

**Interfaces:**
- Remote access (Jaime, 2027-01-01: "Allow remote access" covers web, WebDAV and TCP console): resource `MeatloafRemoteAccess` (`-meatloafremote`, `+meatloafremote`, 0), new field `int remote_access` after `tcp_port` in `ml_config_t`. Applies at the next switch-on, like the port. The web server uses it from stage 2.
- A connection whose first line is a web request (ends in ` HTTP/1.0` or ` HTTP/1.1`) is closed and nothing of it runs, because any web page can send one to a local port.
- Produces, in `shell.h`: `void shellStart(const char *logPath);`, `void shellRun(const char *line, IecPrint print);`, `void serialPrintf(const char *format, ...);` (boot messages and debug log, to the log file, written out after every line).
- Commands: `help`, `iec scan [from [to]]`, `iec state [reset]`, `iec send <text or 0xXX bytes>`, `baud` (answers `this console is VICE, it has no baud rate`, as boards with native USB word it), `exit` (TCP: closes the connection). Anything else: `Unrecognized command`. Commands run one at a time on one task, whichever console they come from.
- TCP: one client at a time, as on a board; a second waits. Prompt `meatloaf[/]# `. After the port is open, VICE's log gets `Meatloaf: TCP console on 127.0.0.1:<port>`, with remote access `Meatloaf: TCP console on 0.0.0.0:<port>, open to other computers`.
- Produces, in `vice.py`: `.console(line: str, timeout=30) -> str` (finds the port in the log, returns the text up to the next prompt).

- [ ] **Step 1: Write `test_console.py`**

```python
def test_port_zero_twice(self):           # two VICEs: two different ports, both answer "help"
def test_port_in_use(self):               # log: "Meatloaf: TCP port 2323 is in use"; VICE and Meatloaf run on
def test_only_this_computer(self):        # connecting to the machine's own LAN address is refused
def test_remote_access(self):             # -meatloafremote: the machine's own LAN address answers too
def test_web_request_is_refused(self):    # "POST / HTTP/1.1\r\n\r\niec state": closed, no command runs
def test_ready_when_connected(self):      # connect as soon as the port opens, "iec state": answer, no retry
def test_client_leaves_during_command(self):  # close during "iec scan": the next client gets a prompt
def test_client_does_not_read(self):      # client stops reading: the C64's cycle counter goes on
def test_split_and_long_lines(self):      # a command in 3 packets works; 5000 characters: "line too long"
def test_telnet_options_ignored(self):    # IAC bytes sent first do not end up in the command
def test_console_log(self):               # -meatloafconsolelog holds the boot text and serial output, UTF-8 path
def test_waits_while_paused(self):        # stopped in the monitor: no answer; continued: the answer
```

- [ ] **Step 2: Run.** Expected: FAIL, nothing listens.
- [ ] **Step 3: Implement.** Sockets never block: `mlWaitSocket()` is checked when Meatloaf next runs. Output for a client that does not read is kept up to 64 KB, then the client is disconnected.
- [ ] **Step 4: Change `test_srq_bytes` to use `iec send` and remove `ML_TEST_SRQ`.**
- [ ] **Step 5: Run** all tests. Expected: PASS.
- [ ] **Step 6: Commit** in `V:`: "Meatloaf: TCP console, remote access and console log".

---

### Task 8: `iec scan` finds VICE's drives

**Files:**
- Create: `tests/test_scan.py`
- Modify: `meatloaf-bridge.c`, `V:vice/src/iecbus/iecbus.c` (`iecbus_status_set` tells the bridge), `port/devices.cpp`

**Interfaces:**
- Consumes: `iecbus_numbers_in_use()` (Task 3), `mlDevicesSetTaken()` (Task 6), `.console()` (Task 7).

- [ ] **Step 1: Write `test_scan.py`**

```python
def test_scan_finds_vice_devices(self):   # 1541 on 8, 1571 on 9, 1581 on 10, IEC device on 11
    v.type('LOAD"$",8\r'); v.run_until_screen("READY.", ...)
    found = parse_scan(v.console("iec scan"))
    self.assertEqual({8: "1541", 9: "1571", 10: "1581"}, {n: found[n].type for n in (8, 9, 10)})
    self.assertEqual({8, 9, 10, 11}, set(found))
def test_scan_after_power_on(self):
    self.assertIn("the bus is not idle (CLK is held low)", v.console("iec scan"))
def test_scan_nothing(self):              # no VICE devices, after one access: "No physical IEC devices discovered."
def test_scan_ten_times(self):            # the same answer each time; LOAD from 8 works after it
def test_scan_during_c64_load(self):      # started in the middle: both end, the loaded file is correct
def test_number_changes_sides(self):      # Meatloaf has 9 on; Drive9Type=1581: LOAD from 9 gets VICE's disk;
                                          # Drive9Type=0: LOAD"TEST",9,1 gets Meatloaf's file again
def test_taken_from_the_start(self):      # devices 8,9 on, VICE's 1541 on 8: VICE answers on 8, no conflict message
def test_default_vice_uses_only_8(self):  # started without options: numbers in use are {8}
def test_virtual_device_on_another_number(self):  # virtual device on 10, Meatloaf on 9: both load
```

- [ ] **Step 2: Run.** Expected: FAIL in the number tests; the scan tests may already pass.
- [ ] **Step 3: Implement the number rule.** A change during a transfer on that number takes effect when the transfer ends or at the next ATN, whichever is first.
- [ ] **Step 4: Correct what the scan tests show.** A wrong drive type or a missed device is found with the line log, and compared with `docs/iec-host.md` in `M:`. Fix the bridge or the clock, not `IECHost.cpp`, unless a board would fail in the same way.
- [ ] **Step 5: Run** all tests. Expected: PASS.
- [ ] **Step 6: Commit** in `V:`: "Meatloaf: iec scan finds VICE's drives".

---

### Task 9: Repeatable, fast enough, documented, built by GitHub

**Files:**
- Create: `tests/test_repeat.py`, `tests/measure_speed.py`, `V:vice/src/meatloaf/README.md`, `V:.github/workflows/meatloaf-tests.yml`
- Modify: the spec (measured figures, and anything that turned out differently)

- [ ] **Step 1: Write `test_repeat.py`:** two runs of the same script (a LOAD from 8, from 9, `SYS` to `finddev`) give byte-identical line logs. The TCP console is off, because connections arrive at real-time moments. Run. Expected: PASS; a difference points at real time or an address reaching the emulation.
- [ ] **Step 2: Write `measure_speed.py`:** warp speed with Meatloaf off, on and idle, and during a LOAD from 9, and the CPU share at normal speed. Record the figures and the computer in the README. Target from the spec: idle adds under 5% of one core, and a load stays at full speed. If a target is missed, report the figure to Jaime before stage 2.
- [ ] **Step 3: Write the README:** building the library, the options, a scripted example with `-meatloaftcp 0`, scan right after power-on, consoles waiting while VICE is paused, snapshots without Meatloaf, and what stage 1 leaves out.
- [ ] **Step 4: Write the workflow:** build headless VICE and the library on Linux and run all tests; build the library and run its native tests on Windows and macOS. Expected: green on the pull request.
- [ ] **Step 5: Run everything once more,** including `test_off.py`. Expected: PASS.
- [ ] **Step 6: Commit, push, and open a pull request in each repository.** The one in `M:` is merged first. The submodule is then moved to the merged commit, because the branch commit can disappear.

---

## Not in this plan

From the spec's stage 1: nothing is left out. Not proven here: the comparison with a logic analyzer recording of a board, which needs recordings from Jaime. Until then `test_bit_edges` checks against the times in the source. Fast loaders are compiled in but cannot be tried before stage 2 brings the drives.
