---
name: c64-meatloaf-debug
description: |
  Debug Commodore 64 BASIC programs, cc65-compiled C PRGs, and Meatloaf
  ESP32 firmware in tandem, using the Ultimate 64's REST API and
  Meatloaf's UART serial debug output. Automates the full unattended
  cycle: write/modify BASIC, C, or C++ → deploy (inject BASIC, write
  PRG to native load address, or pio build+flash) → run on real
  hardware → read screen + serial logs → diagnose → fix → repeat. Use
  whenever the user mentions debugging C64/Meatloaf interactions,
  Meatloaf firmware issues, C64 BASIC or cc65 C networking, POST/PUT
  body problems, PETSCII encoding, U64 remote control, cc65 symbol
  table / map file / VICE label file debugging, or any "unattended
  debug cycle" for the C64 → Meatloaf → API pipeline. Also trigger
  when the user talks about the Ultimate 64 REST API, serial capture
  from an ESP32, automated C64 program testing, uploading compiled
  .prg files, taking a C64 screenshot (text, bitmap, GEOS/Wheels), or
  changing Ultimate 64 settings (REU/GeoRAM, cartridges, drives,
  reboot). This is the primary skill for anyone doing C64 HTTP
  debugging with Meatloaf — do not defer to other skills for these
  scenarios.
---

# C64 / Meatloaf Unattended Debug Cycle

This skill guides the full iterative loop for debugging C64 BASIC programs
that use Meatloaf's Full-Mode HTTP Client:

```
┌──────────────────┐    IEC serial   ┌──────────────┐   HTTP   ┌─────────────┐
│  Ultimate 64     │ ◄──────────────►│  Meatloaf    │◄────────►│  API /      │
│  (BASIC program) │                 │  (ESP32)     │          │  Test Svr   │
└──────────────────┘                 └──────┬───────┘          └─────────────┘
                                            │ USB serial (monitor_speed)
                                            ▼
                                     ┌──────────────┐
                                     │  Serial      │
                                     │  capture     │
                                     │  (this PC)   │
                                     └──────────────┘
```

**Two codebases are debugged in the same loop:**
- **BASIC** — runs on the C64, talks to Meatloaf via IEC bus
- **Meatloaf C++** — the ESP32 firmware in this repo (the directory holding
  `platformio.ini`; `MEATLOAF_DIR` overrides it)

**Which one to fix?** Claude decides based on evidence from the screen and
serial log. The skill provides tools to gather evidence and deploy fixes to
either side.

---

## Architecture

### Ultimate 64 REST API

The Ultimate 64 exposes a REST API on port 80. Key endpoints:

| Endpoint | Method | Purpose |
|----------|--------|---------|
| `/v1/machine:reset` | PUT | Hardware reset |
| `/v1/machine:poweroff` | PUT | Power the machine off (U64 / C64 Ultimate only) |
| `/v1/machine:writemem` | PUT | Write hex bytes (≤128 bytes) |
| `/v1/machine:writemem` | POST | Write binary (unlimited, for BASIC programs) |
| `/v1/machine:readmem` | GET | Read binary from memory |
| `/v1/info` | GET | System info |
| `/v1/machine:menu_button` | PUT | Toggle menu |
| `/v1/machine:input` | GET/POST | Read or inject keyboard matrix and joystick input (U64 firmware that has it) |
| `/v1/machine:debugreg` | GET/PUT | Read/write debug register ($D7FF) |
| `/v1/machine:reboot` | PUT | Full reboot — re-applies REU/cartridge settings (`reset` does not) |
| `/v1/configs` | GET | List configuration categories |
| `/v1/configs/<cat>[/<item>]` | GET | Settings; with an item: `current`, `values`, `default`. `*` wildcards work (`c64*/reu*`) |
| `/v1/configs/<cat>/<item>?value=` | PUT | Change one setting (value spelled exactly as listed) |
| `/v1/configs` | POST | Change several: `{"<cat>": {"<item>": "<value>"}}` |
| `/v1/configs:save_to_flash` / `:load_from_flash` / `:reset_to_default` | PUT | Persist / discard / factory-reset the configuration |

Memory locations used:
- **$0277** — Keyboard buffer (10-byte FIFO). Key codes go here.
- **$00C6** — Keyboard buffer count. Set after writing to $0277.
- **$0400** — Screen memory. 40×25 = 1000 bytes. READ that.
- **$0801** — BASIC program start. POST tokenized BASIC here. C
  PRGs use this address too by default (cc65 EXEHDR at $0801).
- **$002D-002E** — Variable pointer. BASIC-only — set to end of BASIC
  program after injection. **Do NOT touch for C PRGs** (clobbers the
  zero-page globals cc65 set up).
- **$D7FF** — U64 debug register. Single free byte in the cartridge
  expansion area. Useful as a runtime checkpoint signal from C code
  (see "cc65 Debug Options" below).
- **$DD00-$DD03** — CIA#2. `$DD00` is the IEC serial bus (ATN/CLK/DATA),
  `$DD01`/`$DD03` the user port data and direction used by parallel speeders
  (DolphinDOS, SpeedDOS), `$DD02` the Port A direction. Decoded by the `bus`
  command — see "F. IEC bus and user port signals".
- **$DC0D** — CIA#1 interrupt control/status. Bit 4 is the /FLAG pin, where
  the IEC **SRQ** line arrives (shared with the datasette input). **Reading it
  is destructive** on a 6526 — it clears latched interrupt flags.

Full register reference: <https://csdb.idolpx.com/tools/mem64>

### Meatloaf Source Structure

| File | Purpose |
|------|---------|
| `platformio.ini` | Build config, verbose flags |
| `lib/network/http.cpp` | Full-mode HTTP client implementation |
| `lib/network/http.h` | HTTP class declarations |
| `lib/device/iec/drive.cpp` | IEC routing to MStreams (bug location: `m_len`) |
| `test/http/test_server.py` | Echo server on port 8080 |
| `test/http/openai_chat_client.bas` | Example BASIC chat client |
| `test/http/http_full_client_test.bas` | Test suite |

### Build Configuration

**All build settings are read from the project's `platformio.ini`** — never
hardcode them, and never assume the values below. The board, serial port and
baud rate change per machine and per user; `platformio.ini` is where the
project documents them, so it is the single source of truth.

Ask for the resolved settings before doing anything that touches the device:

```bash
python3 scripts/meatloaf_debug.py config
```

```json
{
  "project_root": "/Users/you/src/meatloaf",
  "ini_path": "/Users/you/src/meatloaf/platformio.ini",
  "environment": "fujiloaf-rev0",
  "board": "esp32-wrover-16m",
  "mcu": "esp32",
  "flash_size": "16m",
  "u64_ip_address": "192.168.1.176",
  "u64_mac_address": "",
  "upload_port": "/dev/cu.usbserial-14520",
  "serial_port": "/dev/cu.usbserial-14520",
  "monitor_speed": "2000000",
  "verbose_flags": [],
  "defines": ["BUILD_IEC", "ENABLE_CONSOLE", "SD_CARD", "..."],
  "overrides": {}
}
```

| Setting | Where it comes from |
|---------|--------------------|
| Active env | `[meatloaf] environment` (falls back to `[platformio] default_envs`) |
| Board / MCU / flash size | `[env:<environment>] board`, then `boards/<board>.json` |
| Upload port | `[env:<environment>] upload_port`, else `[env] upload_port` |
| Serial capture port | `monitor_port` if set, else `upload_port` |
| Serial debug baud | `monitor_speed` |
| Verbose flags | active `-D` flags in the env's `build_flags` (commented-out flags are correctly ignored) |
| Ultimate 64 address | `[meatloaf] u64_ip_address` (debug tooling only — not compiled into firmware) |
| Ultimate 64 WiFi MAC (magic packet) | `[meatloaf] u64_mac_address`, optional (debug tooling only) |

`scripts/pio_config.py` does the parsing (`${section.key}` interpolation and
`;` comments included) and is imported by both `meatloaf_debug.py` and
`serial_capture.py`. The project root is found by walking up from the script,
so the skill works from any working directory.

**Checking `verbose_flags` matters.** If the serial log is missing the HTTP
diagnostics this skill's tables refer to, `VERBOSE_HTTP` is probably not
enabled — it ships commented out. Uncomment it in `platformio.ini` under
`[env] build_flags` and reflash, rather than concluding the code path was
never reached.

To target a different board or port for one run without editing
`platformio.ini`, set the `MEATLOAF_*` env vars (see "Environment Variables").

---

## TeensyROM bench: Meatloaf on the TR's USB host port

When the work is in the TeensyROM repo, the Meatloaf is wired through the
TeensyROM, and most of this skill's serial tooling cannot reach it:

```
C64 Ultimate ── cartridge port ── TeensyROM ── USB host port ── Meatloaf (ESP32)
     │ REST (u64_ip_address)          │ USB serial                  │ Wi-Fi
     ▼                                ▼                             ▼
                          this computer
```

- **The Meatloaf's serial port is not on this computer.** It is connected to the
  TR's USB host port, and the TR opens it at 2,000,000 baud for `<Shift-M>`
  (`Source/Teensy/MeatloafComm.ino` in the TeensyROM repo). The commands
  `capture`, `send`, `serial_xfer.py` and `build --flash` all need that port, so
  none of them work on this bench. The only USB serial port on this computer is
  the TR's own (`/dev/cu.usbmodem*`).
- **Control the Meatloaf through its TCP console instead:** host
  `meatloaf.local`, port 23 (`TCP_SERVER_PORT`, `lib/server/tcpsvr.h`).
  - It takes one client at a time.
  - It shows the same commands, prompt (`hh:mm:ssa meatloaf[/path]# `) and
    `Debug_printv` lines as the serial console.
  - The TeensyROM repo's **teensyrom-bench** skill includes
    `scripts/mlconsole.py`, which runs commands and prints each answer up to the
    next prompt:

    ```bash
    MEATLOAF_HOST=meatloaf.local python3 .claude/skills/teensyrom-bench/scripts/mlconsole.py 'cd /sd' 'ls'
    ```

  - `nc meatloaf.local 23` works for poking around by hand.
- **No byte-exact check is possible from here.**
  - The console has no checksum command.
  - An HTTP GET of `http://meatloaf.local/sd/<file>` returned 115,200 of 174,848
    bytes (2026-12-16; see the GET stalls under "File Transfer").
  - The TR's `rx` sends a CRC32, and the Meatloaf checks it before answering
    `0 OK`. So after a transfer the TR reports as complete, all that is left to
    check is the size, with `ls`.
- **The C64 is a C64 Ultimate.** `diag` shows the product as `C64 Ultimate`.
  - Its address is `[meatloaf] u64_ip_address` in the Meatloaf checkout's
    `platformio.ini`.
  - The TeensyROM repo has no `platformio.ini`, so `config` cannot find one.
    Run `meatloaf_debug.py` from there with `MEATLOAF_DIR` set to the Meatloaf
    checkout.
- **The C64 runs the TR's menu.**
  - On a TR (Fab 0.2/0.3) the TR has no DMA, so this skill's `screen`, `type`
    and `write-mem 0277` / `write-mem 00C6` are the way to read and drive it.
  - On a TR+, the TeensyROM repo's `tools/bench/` can do the same over the TR's
    own serial link.
  - The menu's key codes are in the teensyrom-bench skill: F3 for the SD card,
    CRSR, RETURN, and `CD` for Shift-M.
- **Make a fresh venv in the session's scratch folder.** A `/tmp/c64dbg` left
  from an earlier session had a `python` but no `pip`. Create it with
  `python3 -m venv <dir> && <dir>/bin/pip install requests pyserial`.

---

## Skill Components

```
commodore64debugging/
├── SKILL.md                            ← This file: workflow + reference
├── scripts/
│   ├── meatloaf_debug.py               ← Python automation + CLI
│   ├── pio_config.py                   ← Reads build settings from platformio.ini
│   ├── serial_capture.py               ← Robust serial capture daemon
│   └── serial_xfer.py                  ← File transfer over the console (tx/rx)
└── evals/
    └── evals.json                      ← Test cases

### BASIC Compilation

**Only bc64 is supported** for BASIC compilation. The built-in BASIC V2
tokenizer has been removed — all `.bas` files go through the `bc64` CLI:

```bash
bc64 -a -o /tmp/output.prg source.bas
```

The 2-byte PRG load address header (`01 08`) is stripped automatically by
`inject_basic()`, which POSTs the raw tokenized body directly to $0801.

bc64 features used across all test programs:
- `@alias` variables for unlimited-length names (via `-a` flag)
- Labels for control flow (`Start:`, `ShowMenu:`, `HttpFetch`)
- Auto-numbering (no manual line numbers needed)
- Case-insensitive keywords

### C Compilation (cc65)

C programs use the **cc65** toolchain (`cl65`, `ca65`, `ld65`). Deploying
a .prg requires: **reset → upload body-only to $0801 → type RUN**. The
full protocol is in the "C-PRG / cc65 Programs" section below.

Recommended build flags:
```bash
cl65 -t c64 -O -I. --mapfile foo.map -o foo.prg foo.c
# Debug build: add --listing foo.lst and -g (skip -O)
```

The `--mapfile` is essential — see "cc65 Debug Options" below.

### Python Modules

**`scripts/meatloaf_debug.py`** — The main automation module. Use it for
every operation. Run commands via CLI or import as a Python module.

**`scripts/serial_capture.py`** — A self-contained daemon for reading
Meatloaf's UART debug output. **Does not require `meatloaf_debug.py`**
to run — it's a standalone script.

### Python dependencies

Both scripts need `requests` (U64 REST API) and `pyserial` (capture daemon).

A modern system Python is usually PEP 668 "externally managed", so
`pip install --user requests pyserial` fails outright. Use a venv and call
its interpreter explicitly rather than `python3`:

```bash
python3 -m venv /tmp/c64dbg && /tmp/c64dbg/bin/pip install requests pyserial
/tmp/c64dbg/bin/python scripts/meatloaf_debug.py config
```

Symptom if you skip this: `Error: 'requests' library required. pip install
requests` from `meatloaf_debug.py`, or `ModuleNotFoundError: No module named
'serial'` from the capture daemon.

---

## Robust Serial Capture

The serial capture is the most important diagnostic tool. It reads the
ESP32's `Debug_printv()` output over USB UART, on the port and baud rate
resolved from `platformio.ini` (`monitor_port` / `monitor_speed` — run
`meatloaf_debug.py config` to see them).

### Why It's Robust

| Feature | What it does |
|---------|-------------|
| **Auto-reconnect** | If the port disappears (ESP reboot, USB unplug, flash cycle), it retries with exponential backoff (1s → 2s → 4s → ... → 30s max) |
| **Heartbeat** | Writes a timestamp every time data arrives. The health check uses this to detect a dead capture within 30 seconds |
| **PID tracking** | Writes its PID to a file so the management script can find and kill it reliably |
| **Graceful shutdown** | Handles SIGTERM/SIGINT to close the log file cleanly |
| **Stale cleanup** | `start_capture()` always kills the previous instance first, then also runs `pkill -f serial_capture.py` as a backup |
| **Non-exclusive port** | Opens with `exclusive=False` so monitoring tools can coexist |
| **Strips ANSI/control chars** | Produces clean readable log output |
| **Timestamped markers** | Writes `=== CAPTURE STARTED/STOPPED <timestamp> ===` lines |

### What survives

- **ESP32 crash/reboot** — the capture detects the port error, enters backoff
  mode, and reconnects automatically when the port reappears.
- **USB cable disconnect** — reconnects with backoff when cable goes back in.

What does **not** survive:

- **Flashing firmware** — stop the capture first. esptool needs the port to
  itself on every platform, not just Windows (see "When to stop it").

### When to start it

**Start capture before running any tests:**
```bash
python3 scripts/meatloaf_debug.py capture start
```

**After flashing firmware**, wait for the ESP32 to boot and start logging:
```bash
python3 scripts/meatloaf_debug.py capture wait --timeout 20
```

This polls until new data appears in the serial log (up to 20s timeout).

### When to stop it

**Release the serial port when you are done using it — before you hand back to
the user at the end of every task, not only when the "session" ends.** It holds
the port open, and on Windows that port is exclusive, so nothing else can attach
until it lets go:

```bash
python3 scripts/meatloaf_debug.py capture stop
```

Do this even if the capture was **already running when you started**. Do not
"leave it as you found it": a capture left running is exactly what blocks the
user's own monitor and their next flash, and starting it again takes seconds
(`capture start`), so the next task loses nothing. Confirm it is gone with
`capture status` (exit code 1) - nothing else should hold the port afterwards.

Leaving it running blocks the two things a person reaches for next: their own
serial monitor (`pio device monitor`, PuTTY, the IDE terminal), and the next
flash.

**Flashing fails while the capture holds the port — on every platform.** The
error differs but the cause is the same:

| Platform | What esptool reports |
|---|---|
| Windows | `Could not open COM7, the port is busy` / `PermissionError(13, 'Access is denied.')` |
| macOS / Linux | `A serial exception error occurred: device reports readiness to read but returned no data (device disconnected or multiple access on port?)` |

The macOS/Linux message is misleading — it reads like a cable or driver fault,
and esptool's own note points you at the hardware. It is neither. The port is
shared there, so the capture keeps reading bytes out from under esptool's
`Connecting....` handshake and the sync never completes. Verified on macOS
2026-08-19: `build --flash` failed this way with the capture running, and the
identical `pio run -t upload` succeeded seconds later once it was stopped.

So the flash sequence is always: **stop capture, flash, start capture.**
`build --flash` now does that itself (stop, flash, restart - restart only if it
had been running, and also after a failed flash). A bare `pio run -t upload`
does not: stop the capture yourself first.
And the last thing any task does is stop it.

### Per-line timestamps

The device log carries no clock. Start the capture with `MEATLOAF_CAPTURE_TS=1`
in the environment and every line of device output is prefixed with its arrival
time (`HH:MM:SS.mmm`), which is what places a stall or a slow step in time:

```bash
MEATLOAF_CAPTURE_TS=1 python3 scripts/meatloaf_debug.py capture start
```

Lines arrive in USB bursts, so neighbours often share a stamp; read gaps, not
single lines.

### Health check

```bash
# Quick check (exit code 0 = running)
python3 scripts/meatloaf_debug.py capture status
# Or independently:
python3 scripts/serial_capture.py --check /tmp/serial_capture.pid
```

### Reading the log

```bash
# Last 50 lines
python3 scripts/meatloaf_debug.py capture tail

# Grep for specific patterns
python3 scripts/meatloaf_debug.py capture grep --pattern "perform OK"

# Read raw log
cat /tmp/meatloaf_serial.log
```

---

## File Transfer over the Serial Console (`tx` / `rx`)

The console's `tx <file>` and `rx <file>` commands
(`lib/console/Commands/XFERCommands.cpp`) move a file between the board's
flash or SD card and the host over the same serial port as the console. Use
them when HTTP/WebDAV cannot: Wi-Fi down, or GETs stalling (seen 2026-12-16:
every GET of a 175 KB image stopped at ~64 KB and timed out while RSSI read
-53 dBm), or when a file must come off the board byte-exact for an md5.

```bash
X=.claude/skills/commodore64-debugging/scripts/serial_xfer.py
python3 $X get /sd/dump.d64 ./dump.d64      # board -> host
python3 $X put ./image.d64 /sd/image.d64    # host -> board
```

The script needs the port to itself: it stops the serial capture if it is
running and starts it again afterwards. It opens the port exactly as the
capture daemon does, DTR and RTS left at pyserial's defaults: that open does
not reset a board with a USB-UART bridge and auto-reset circuit
(lolin-d32-pro). Setting `dtr=False, rts=False` before `open()` DID reset it
on macOS - the lines change one after the other, the circuit pulls EN - and
the transfer then ran during boot, with the Wi-Fi services' `...Started!`
lines in the data; if the script still sees a boot banner it waits for the
board to settle. (A native-USB board is the opposite case: see the modem
notes in AGENTS.md.) It waits for a real `]# ` prompt before the first
command (the REPL can swallow the first byte after the port changes hands,
and a garbled `rx` line sends the data to the REPL as commands).

A file moves in segments (`--segment`, default 32 KB), each with its own
CRC; only a damaged segment is sent again (`--retries` per segment, default
5). **The link drops bytes**, which is why: on this Mac the board is on a
CH340 under Apple's driver (`/dev/cu.usbserial-*`), and at 2 Mbps it loses
runs of bytes whenever the board sends 8 or more back to back - a single
2 KB burst lost 40-100 bytes with the host sending nothing. Bursts of 4 never
did, so for `get` the board sends 4 bytes at a time at most `--rate`
bytes/s (default 98304; `0` = line rate). Measured at 2 Mbps (2026-12-16,
lolin-d32-pro, 800 KB random file): **put 79-90 KB/s**, clean; **get 35-55
KB/s**, about one short segment per 800 KB, re-sent automatically. A
segment that comes up short is noticed in 1.5 s (longer than one 16 KB SD
write, which took 0.8 s on the freenove S3's card); the board, on any error,
discards input until the line is quiet for 100 ms, so leftover data never
reaches the shell as command lines. Before 2026-12-16 the same transfers ran
at ~6 KB/s.

On a native-USB board (USB-Serial/JTAG, e.g. freenove-esp32-s3-wroom-1 on
`/dev/cu.usbmodem*`, pass `--port`) the board ignores `--rate`: USB has its
own flow control on send, and `tx`/`rx` use `usb_serial_jtag_read_bytes()`/
`write_bytes()` directly (through stdio it was 60-70 KB/s). Measured there
(2026-12-16, no retries): **get 141-149 KB/s from SD, 286 KB/s from flash;
put 18-19 KB/s to SD, 48-83 KB/s to flash** - uploads are bound by the
storage (that SD card takes ~0.8 s per 16 KB write; reads run 135+ KB/s).
Making the files unbuffered did not speed SD writes and broke SD reads into
the PSRAM buffer, so do not retry it. Its RX path drops what does not fit in the driver's ring (the ISR
copies each USB packet in, with no hold-off), so the ring is 4 KB on PSRAM
boards, as on a UART console (`CONSOLE_RING`, `console_settings.c`).

Protocol, for doing it by hand or from another tool:

- **`tx <file> [offset [length [rate]]]`** (board -> host): the board prints
  `<size>\r\n` for that range, then the raw bytes, keeping at most 4096
  unacknowledged: the host sends `+` per 64 bytes and one for a final partial
  chunk (`3 Error: Ack Timeout` after 2 s without). Once every ack is in,
  `\r\n<crc32 %08x>\r\n`, then it reads a line and expects `0 OK`. With
  `rate` it sends 4 bytes at a time, no faster than `rate` bytes/s.
- **`rx <file> [offset]`** (host -> board): send `<size> <crc32 hex>\n`,
  then the bytes; the board answers `+` per 64 (and the final partial chunk)
  as it takes them out of its console RX ring - 4 KB on a PSRAM board, 256
  bytes without, so keep fewer in flight (`--window`, default 3072; use 192
  without PSRAM) - then `0 OK` or `<n> Error: ...` (`2` checksum or open
  failure, `3` timeout). Offset 0 creates or truncates; any other offset
  writes into the existing file.
- On a UART console both read and write the driver directly
  (`uart_read_bytes`/`uart_write_bytes`); through stdio every byte was its
  own VFS and driver call, which held transfers to ~40 KB/s whatever the baud.
- The console UART's RX FIFO threshold is 64 (`console_settings.c`), not the
  driver's 120: with 8 bytes of slack an upload lost data whenever the ISR
  ran late, reliably while `rx` opened its file on the SD card (which is now
  done before the header is read).
- The CRC is `esp_rom_crc32_le` from 0, i.e. zlib/Python `zlib.crc32`.
- Both run in raw mode (`ConsoleRawIOGuard`), so CR/LF in the data survive.
- Paths go through the local VFS: flash and `/sd` only - not network URLs,
  not paths inside disk images.
- While `tx`/`rx` run, the console is quiet (`Console::setQuiet()`):
  `Debug_printv`/`Serial.printf` from every task and `ESP_LOG` output are
  dropped, and the commands write their protocol straight to stdout. A bare
  `printf()` from another task still lands in the data - every task shares
  the console FILE - so runtime messages must use `Serial.printf`. The CRC
  catches anything that gets through and the script retries.
- Do not drive them through the capture daemon's `send`: it strips the CR
  and cannot carry binary.

## Keystroke Injection

There are two ways to send keys to the C64. Use the right one:

| Method | How it reaches the C64 | Works with |
|--------|------------------------|------------|
| **Keyboard buffer** | REST writes to `$0277` / `$00C6` (`type_text()`, `type`) | BASIC and KERNAL `GETIN` input. Fast for text. |
| **Matrix-level input** | `POST /v1/machine:input` | Games, trainers, cracktros, fast loaders, menus, and BASIC. Supports held keys, chords, joystick and timing. |

### Matrix-level input (`/v1/machine:input`)

This injects keys into the **CIA #1 keyboard matrix** instead of the
keyboard buffer. Every program that scans the matrix sees the key,
including programs that do not run the KERNAL keyboard IRQ. It also drives
the joystick ports and supports multiple keys held together.

- **Firmware:** available on C64 Ultimate 1.2.0+ and Ultimate firmware 3.15+.
  Probe with `GET /v1/machine:input` before relying on it; older/unsupported
  firmware returns 404 or 501.
- **Endpoint:** `POST /v1/machine:input` with `Content-Type: application/json`.
  The body must be `{"events": [...]}` (1-64 events, body at most 4096 bytes).
  The whole batch is validated before any event applies.
- **Transitions:** `press` holds the listed inputs, `release` releases them,
  and `tap` presses and releases automatically. **Always pair `press` with
  `release`** - REST-injected state stays held until released, a
  `release_all`, or a machine reset/reboot.
- **Hold time:** hold a key for at least 50 ms (two 60 Hz scans) and leave a
  gap of at least 50 ms before pressing it again. Do not send repeated
  `tap` events back-to-back on firmware 1.2.1: taps overlapped and dropped
  characters. `press` -> sleep -> `release` -> sleep is reliable. For game
  menus, trainer prompts and `SPACE` to continue, 0.25-0.3 s holds worked
  reliably. Verified on Ultima III Gold: matrix input advanced the
  cracktro, answered seven trainer Y/N prompts, and continued to the title.
- **Reset clears REST input:** a successful `machine:reset` or
  `machine:reboot` releases all injected keys. Send
  `{"kind": "release_all"}` if a key may be stuck, or at the end of a
  script.

Python helper (U64 REST base):

```python
import requests, time
BASE = "http://192.168.1.64"

def key(name, hold=0.15, gap=0.08):
    requests.post(f"{BASE}/v1/machine:input", timeout=3, json={"events": [
        {"kind": "keyboard", "inputs": [name], "transition": "press"}
    ]})
    time.sleep(hold)
    requests.post(f"{BASE}/v1/machine:input", timeout=3, json={"events": [
        {"kind": "keyboard", "inputs": [name], "transition": "release"}
    ]})
    time.sleep(gap)

key("space", hold=0.3)
key("y")
```

Keyboard event:
```json
{"kind": "keyboard", "inputs": ["space"], "transition": "press"}
```
`inputs` has 1-8 unique names. Valid names:
`inst_del`, `return`, `cursor_left_right`, `f7`, `f1`, `f3`, `f5`,
`cursor_up_down`, digits `0`-`9`, letters `a`-`z`, `left_shift`,
`right_shift`, `plus`, `minus`, `period`, `colon`, `at`, `comma`, `pound`,
`star`, `semicolon`, `clr_home`, `equals`, `arrow_up`, `slash`, `arrow_left`,
`ctrl`, `space`, `commodore`, `run_stop`, and `restore`. `restore` is special:
it must appear alone and only with `"transition": "tap"`.

Joystick event (ports 1 and 2): `up`, `down`, `left`, `right`, `fire`,
`fire2`, `fire3`; same three transitions:
```json
{"kind": "joystick", "port": 2, "inputs": ["up", "fire"], "transition": "press"}
```

Release everything:
```json
{"kind": "release_all"}
```

### Keyboard buffer method

The keyboard buffer path writes PETSCII codes to the **keyboard buffer at
$0277**, a 10-byte hardware FIFO. This is the fast path for BASIC text and
works only when the KERNAL keyboard IRQ is running and draining the buffer.

**Why not write CIA registers directly?** The U64 API docs explicitly state
*"Writing to the I/O registers of the 6510 is not possible"*, so `writemem`
cannot poke `$DC00`/`$DC01` to fake keyboard matrix rows. Use
`/v1/machine:input` for matrix-level input instead.

#### How the keyboard buffer works

1. **Flush** stale keys from the buffer by zeroing $00C6 first
2. Write ≤8 PETSCII key codes to $0277 (leaving margin in the 10-byte FIFO)
3. Set the count at $00C6 — this triggers the KERNAL IRQ to read the buffer
4. Poll $00C6 until it returns to 0 (C64 has consumed the keystrokes)
5. Write the next chunk
6. **If drain times out:** flush stale keys, retry in 1-byte chunks

### Robustness features

| Feature | What it does |
|---------|-------------|
| **Flush before write** | Zeroes $00C6 before every new batch to discard stale keys from previous operations |
| **Write-then-set** | Writes key codes to $0277 *before* setting $00C6, so the IRQ never sees empty buffer slots |
| **Drain polling** | Polls $00C6 between chunks. The C64 processes keys at IRQ rate (~60Hz), so each chunk takes ~1/60s |
| **Bogus count guard** | If $00C6 reads ≥10 (buffer overflow indicator), force-flushes immediately |
| **1-byte fallback** | If a chunk fails to drain within 3s, switches to 1-byte-at-a-time mode to minimize per-write risk |
| **Panic STOP ×3** | press_stop() sends RUN/STOP 3 times + ENTER — the KERNAL checks for STOP during I/O at specific points |

### Do not poll the U64 while an IEC transfer is running

Every REST read of C64 memory (`screen`, `read-mem`, the `run` command's
screen read) is a DMA access that briefly stalls the 6510. The IEC bus
has 1 ms handshakes - the listener must acknowledge each byte within 1000 µs,
and a JiffyDOS receiver must pull DATA low within the same window - so a C64
frozen for a moment misses one, the drive abandons the transfer, and the C64
waits forever in `LOADING`. Measured 2026-11-25 on fujiloaf-rev0 with a
200-entry `LOAD"$"`: a loop polling `screen` until `READY.` hung 4 of 11 runs
on one build and 8 of 8 on another, at a different entry each time; the same
LOAD with a fixed `sleep` and one screen read afterwards passed 8 of 8 with
JiffyDOS on and off. It reads exactly like a drive-side protocol bug and is
not one. **Wait a fixed time, then read the screen once.**

### After a C64 reset the KERNAL holds CLK low

A C64 reset (the `reset` command, the U64 menu, or power-on) leaves CIA#2's
CLK OUT asserted: **CLK stays low until the KERNAL's first serial
operation.** A C64 at `READY.` after a reset therefore holds the bus, and
nothing on the C64 side looks wrong. It only matters when something else
wants to be the bus master, i.e. Meatloaf's host commands (`iec scan`,
`iec dump/write/copy`, `iec dir/load/save`), which fail in ways that look
exactly like a wedged drive:

- `iec state` shows `ATN[1] CLK[0] DATA[1]` with nothing addressed
- `iec scan`: `No physical IEC devices discovered.` /
  `the bus is not idle (CLK is held low)`
- `iec dump`: `cannot open the block channel: listener did not release DATA`,
  `unknown drive`, and the hint to power-cycle the drive

Power-cycling the drives does **not** fix it, and `iec sleep` (which floats
Meatloaf's own lines) leaves CLK low, which is how to tell it is the C64.
Measured 2026-12-16 (lolin-d32-pro, C64 Ultimate): CLK low with no edge
across a whole 8 s capture spanning a reset; the drives came back from the
1.5 ms RESET pulse normally.

**Resolve it from the C64 side**, before the host command:

- do any IEC operation, which ends with CLK released: e.g. type
  `open15,8,15:close15` (or `LOAD"$",8`), or
- release ATN/CLK/DATA OUT directly:
  `POKE56576,PEEK(56576)AND199` (`$DD00` bits 3-5; a 1 there pulls the line
  low). A program that runs while the host works should do this itself at
  start - `apps/srq/srqrecv.s` does, and with it the bus read idle
  (`ATN[1] CLK[1] DATA[1]`) and `iec dump` ran with the C64 listening.

Check with `iec state` before blaming a drive.

### Reading a drive's status from the C64: INPUT# needs a program

`INPUT#` is illegal in direct mode (`?ILLEGAL DIRECT ERROR`), so a status
read has to be a numbered program that is then `RUN`. Type each line
separately (`type` drops characters from one long line):

```
NEW
10 OPEN15,11,15,"UI"
20 INPUT#15,A,B$,C,D
30 ?A;B$;C;D
40 CLOSE15
RUN
```

A failed direct attempt can leave channel 15 open: the next `OPEN15` then
answers `?FILE OPEN ERROR`. Type `CLOSE15` first. With JiffyDOS, `@` alone
prints the status of the current device, which is a quick check that needs
no program.

### Known limitations

These apply to the **keyboard buffer** path. Matrix-level input does not use
`$0277` or the keyboard IRQ; it sets the matrix state directly, so programs
that scan it see held keys even when the KERNAL buffer path does nothing.

- **Blocking I/O blocks the IRQ** — if the C64 is stuck in KERNAL IEC
  transfer (LOAD/SAVE/OPEN), the keyboard IRQ won't fire and the buffer
  won't drain. press_stop() sends STOP repeatedly because the KERNAL
  checks for RUN/STOP at specific I/O polling points. On firmware with
  `/v1/machine:input`, send `run_stop` with `press`/`release` instead.
- **No feedback** — there's no way to confirm a specific key was processed
  beyond polling $00C6 (you can't tell *which* key was consumed).
- **10-byte FIFO is small** — long text strings require multiple chunks
  with drain waits between.
- **NMI/RESTORE not accessible** — the RESTORE key (CPU /NMI pin) could
  theoretically unstick even KERNAL-blocked I/O, but the U64 API has no
  mechanism to trigger it (no CIA or NMI endpoints).

### `type` already presses RETURN

`type "LOAD\"STARTER\",8"` types the line and presses RETURN. Do not add
`\r` — it is typed literally (the C64 shows ` r` and runs `LOAD"STARTER",8 R`).

### GEOS / Wheels and other matrix readers

GEOS and Wheels read the keyboard matrix and mouse themselves; the keyboard
buffer at $0277 does nothing there. On firmware that supports
`/v1/machine:input`, use matrix-level key events for keyboard input. This
skill has not yet verified GEOS/Wheels dialogs end to end; screenshots still
work — see below.

---

## Joystick and Matrix Input (Games)

The keyboard buffer at $0277 does nothing in most games: they scan CIA#1
directly, not the KERNAL buffer. Use the U64's matrix input endpoint for
joystick and keyboard input in games and other programs that read the matrix:

```
POST /v1/machine:input
```

JSON body: `{"events": [ ... ]}`. One event per entry:

| Event | Body | Effect |
|-------|------|--------|
| Joystick press | `{"kind":"joystick","port":2,"inputs":["fire"],"transition":"press"}` | Hold one or more joystick inputs |
| Joystick tap | `{"kind":"joystick","port":2,"inputs":["fire"],"transition":"tap"}` | Press and release quickly |
| Keyboard | `{"kind":"keyboard","inputs":["space"],"transition":"tap"}` | Tap or press a keyboard key by name |
| Release all | `{"kind":"release_all"}` | Release every held joystick and keyboard input |

- **Port 2 is the standard game port** ("port": 2). Port 1 works the same way.
- Joystick input names: `up`, `down`, `left`, `right`, `fire`. Put several in
  the `inputs` list to press them together (e.g. `["right","fire"]`).
- Keyboard key names are lowercase names like `space`, `return`, `f1`, `a`.
  This path works during games and menus where the keyboard buffer does not.
- **For games, use `press`, hold, then `release_all`.** A game polls the
  joystick once per frame; a `tap` can fall between polls and be missed.
  Measured on hardware 2026-12-23: a `tap` on port 2 fire did not start the
  game, while `press` held 0.5 s then `release_all` worked every time.
- `release_all` is its own body with one event: `{"events":[{"kind":"release_all"}]}`.
  Always send it after a `press`, or the input stays held.
- Same rule as with screenshots: do not send input while an IEC transfer is
  running (see "Do not poll the U64 while an IEC transfer is running").

### Command line

```bash
# Hold joystick port 2 fire for 0.5 s, then release all inputs
python3 scripts/meatloaf_debug.py joystick fire

# Hold right + fire on port 2 for 1 s
python3 scripts/meatloaf_debug.py joystick right fire --hold 1.0

# Quick tap (fire only) - use only when the game polls fast enough
python3 scripts/meatloaf_debug.py joystick fire --tap
```

In Python (`U64Remote`): `joystick(["fire"], port=2, hold=0.5)`,
`machine_input({"events": [...]})`, `release_inputs()`.

---

## Screen Capture (PNG)

`screen` returns text only. `screenshot` renders what the VIC shows to a PNG
(needs `pip install pillow`):

```bash
python3 scripts/meatloaf_debug.py screenshot /tmp/c64.png           # auto
python3 scripts/meatloaf_debug.py screenshot /tmp/c64.png --mode geos
python3 scripts/meatloaf_debug.py screenshot /tmp/c64.png --bank 4000 --scale 3
```

It prints JSON naming what it decoded (VIC registers, bank, screen address,
mode, charset). Then look at the PNG with the Read tool, or send it to the user.

- **auto** follows the VIC registers: text (ROM or RAM charset, ECM,
  multicolour) and hi-res or multicolour bitmap, with the border.
- **GEOS/Wheels is detected automatically** and rendered from its fixed
  screen (bitmap $A000, colours $8C00). GEOS banks I/O out, so over readmem
  `$D011`/`$D018`/`$DD00` read as RAM and are garbage. Detection needs both
  `"GEOS BOOT"` at $C006 and the KERNAL banked out (`$FFFC` ≠ `$FCE2`),
  because the signature survives a C64 reset back to BASIC. `--mode geos`
  forces it.
- **The ROM character set cannot be read over readmem.** Text mode with the
  ROM charset needs a chargen file: `$C64_CHARGEN`, else a VICE install
  (`/usr/local/share/vice/C64/chargen-901225-01.bin`, Homebrew and Linux paths
  are tried too). Without one, characters render as solid blocks and the JSON
  says so. A RAM charset (custom fonts) is read from the C64.
- A capture is 2-3 memory reads (~10 KB). Like any readmem it stalls the CPU
  briefly — do not take one while an IEC transfer is running (see above).

In Python: `U64Remote().screenshot(path, mode="auto")`, `U64Remote().in_geos()`.

---

## U64 Configuration (REU, cartridges, drives, …)

```bash
python3 scripts/meatloaf_debug.py u64-config list                       # categories
python3 scripts/meatloaf_debug.py u64-config get "C64 and Cartridge Settings"
python3 scripts/meatloaf_debug.py u64-config get "c64*" "reu*"          # wildcards
python3 scripts/meatloaf_debug.py u64-config set "Drive A Settings" "Drive" "Disabled"
python3 scripts/meatloaf_debug.py u64-config save                       # persist to flash
python3 scripts/meatloaf_debug.py u64-config load                       # discard unsaved
python3 scripts/meatloaf_debug.py u64-config defaults                   # factory (unsaved)

python3 scripts/meatloaf_debug.py reu                                   # show REU settings
python3 scripts/meatloaf_debug.py reu on --size "2 MB"                  # set + reboot
python3 scripts/meatloaf_debug.py reu georam --size "512 KB"
python3 scripts/meatloaf_debug.py reu off
python3 scripts/meatloaf_debug.py reboot                                # full machine reboot
```

- **Values must be spelled exactly as `get` lists them** (`"2 MB"`, not
  `2MB`). A bad value fails with the device's error and the allowed values.
- **`set` is live but not saved**; `save` writes flash. Leave the user's
  saved configuration alone unless they asked for a permanent change.
- **REU and cartridge changes need `reboot`, not `reset`.** Measured
  2026-11-28: with the REU enabled and only a C64 reset, Wheels still said
  "Wheels requires ram expansion"; after `machine:reboot` it booted. `reu`
  reboots for you. A reboot clears the C64, so re-mount/re-load afterwards.
- Wheels and other GEOS setups need an REU; check `reu` before chasing a
  "requires ram expansion" failure in the drive.
- Drives A/B in the U64 can answer on the same IEC device number as
  Meatloaf: check `get "Drive A Settings"` when a device number misbehaves.

In Python (`U64Remote`): `config_categories()`, `config_get(cat, item)`,
`config_set(cat, item, value)`, `config_set_many({cat: {item: value}})`,
`config_save()`, `config_load()`, `config_defaults()`, `set_reu(mode, size)`,
`reboot()`.

---

## C-PRG / cc65 Programs

A `.prg` file (cc65, KickAss, raw binary with a 2-byte LE header) is
uploaded very differently from a BASIC program. The existing
`inject_basic()` is BASIC-only — it always writes to `$0801` and pokes
the BASIC variable pointer at `$002D`. Both assumptions are wrong for
C.

### Why BASIC and C differ

| Aspect | BASIC (bc64) | C (cc65) |
|--------|--------------|----------|
| Load address | Always `$0801` | Whatever the linker chose (`$0801` for cc65 default, but `-S addr` can move it) |
| Variable pointer at `$002D` | Required (BASIC state) | Must NOT be touched (C uses zero page for its own globals) |
| Header size | 0 bytes (bc64 strips it) | 2 bytes (LE load address) |
| Program size | Small (<2 KB) | Often 10–40 KB (must use POST, not PUT) |
| Auxiliary data | None | Sprite patterns, lookup tables, char sets at fixed addresses |
| Entry mechanism | `RUN` | `SYS <addr>` (decimal or hex) |

### The cc65 PRG layout (default `cl65 -t c64`)

```
$0801  EXEHDR (8 bytes: jump to STARTUP at $080D)
$080D  STARTUP (zero page init, runtime init, call main)
$0840  CODE (cc65 runtime + your functions)
       ...
       RODATA (string literals, lookup tables, sin/cos)
       DATA (initialised globals)
       INIT (run once, then freed for BSS)
$5415  BSS (zeroed globals; ONCE constructors run, then this region)
$5A00  <-- your memory is free above here for sprites, bitmap, etc.
```

cc65's `--start-addr` (or `-S`) default for `-t c64` is `$0801`, so the
PRG header shows `01 08` (little-endian). That's why the first bytes
of `c64u_radar.prg` are `01 08 0B 08 ...` — load at `$0801`, EXEHDR
contains `0B 08` = `$080B` = jump to STARTUP at `$080D` (the `+2`
accounts for the JSR instruction's own size).

### Injecting a cc65 C PRG

The `inject-prg` command does **not** exist in this version of
`meatloaf_debug.py`. Use the **raw POST** to `writemem` instead.

The correct deploy sequence — always:

```bash
# 1. Reset the U64 (clears RAM)
python3 scripts/meatloaf_debug.py reset
sleep 4                      # wait for boot + READY prompt

# 2. Upload PRG body (strip the 2-byte load-address header)
U64_IP="${U64_IP_ADDRESS:-192.168.1.176}"
python3 -c "
import requests
with open('/path/to/your.prg', 'rb') as f:
    body = f.read()[2:]                    # strip LE load-address header
r = requests.post(f'http://${U64_IP}/v1/machine:writemem?address=0x0801',
                  data=body, timeout=10)
print(f'Upload {len(body)} B -> {r.status_code}')
"

# 3. RUN (type keystrokes via keyboard buffer)
python3 scripts/meatloaf_debug.py type "RUN"
sleep 3
python3 scripts/meatloaf_debug.py screen   # verify output
```

**Why reset first?** The POST writemem appends to existing RAM content,
it doesn't clear it. Stale BASIC program bytes from earlier runs corrupt
the linker's EXEHDR. A hardware reset gives a clean $0801-$7FFF space.

**Why strip the header?** The .prg file starts with a 2-byte little-endian
load address (`01 08` = `$0801`). The POST writemem writes bytes directly
into RAM starting at the given address — if you POST the header bytes too,
they end up as program data at $0801-$0802, corrupting the BASIC stub.

### How the upload works

1. Read the .prg file in binary mode.
2. Skip the first 2 bytes (LE load address).
3. POST the remaining bytes to `writemem?address=0x0801`.
4. The PRG's EXEHDR (BASIC SYS stub) at $0801-$080C handles `RUN` → `SYS2061`.
5. cc65's STARTUP runs at $080D, calls `main()`.

**Do NOT** touch the BASIC variable pointer at `$002D`. C programs use
the zero page for their own globals; clobbering it corrupts state.

### Auxiliary data uploads (sprites, tables, char sets)

Many C programs reference pre-built data at known addresses (sprite
patterns at `$5A00`, lookup tables generated by Python at `$7000`,
etc.). The PRG doesn't include them; you upload them separately:

```bash
# Upload sprite patterns to the standard sprite area
python3 scripts/meatloaf_debug.py write-mem 5A00 sprites.bin

# Upload a sin/cos table generated by a Python tool
python3 scripts/meatloaf_debug.py write-mem 7000 sincos.bin

# Read back what you wrote (to verify)
python3 scripts/meatloaf_debug.py read-mem 5A00 512 > /tmp/sprites_readback.bin
diff <(xxd -p sprites.bin) <(xxd -p /tmp/sprites_readback.bin)
```

`write-mem` and `read-mem` are arbitrary-address, arbitrary-length
wrappers around the same `writemem`/`readmem` REST endpoints used by
the BASIC path.

### Common pitfalls

| Symptom | Cause | Fix |
|---------|-------|-----|
| `?SYNTAX ERROR` after `RUN` | PRG header bytes (01 08) were POSTed as data instead of stripped | Strip the 2-byte header before POSTing the body to $0801 |
| Screen garbage, then `READY.` | PRG clobbered zero page / BASIC vectors | Don't poke `$002D-$002E` for C PRGs |
| `READY.` with no obvious effect after RUN | Program loaded but `main()` returned or fell through to `STOP`. Check your C source's startup code | Wrap infinite loop in `main()`, or verify with `/help` |
| Reset didn't fix garbage | Reset doesn't clear RAM — stale data remains at $0801 | Always do a hardware reset (`reset` endpoint, wait 4s) before uploading |

---

## cc65 Debug Options

The cc65 toolchain ships with several outputs that are pure gold for
debugging — far more useful than just the .prg.

| Option | What it produces | When to use it |
|--------|------------------|----------------|
| `--mapfile foo.map` | Full link map with all segment addresses, sizes, exports | **Always** — it tells you exactly where every symbol lives |
| `-Ln foo.lbl` | VICE label file (one label per line) | Load into VICE monitor: `source foo.lbl` |
| `-Wl --dbgfile,foo.dbg` | VICE/CCS64 debug info | Source-level stepping in VICE |
| `--listing foo.lst` | Assembler listing interleaved with C source | When you suspect compiler codegen bugs |
| `-O` vs `-Oir` | Optimisation level (none / inline-runtime / inline-known) | `-Oir` for final, no flags for debugging (preserves variables) |
| `-Wl -vm` | Verbose map with cross-reference | When `--mapfile` output isn't enough |

### The map file in practice

```text
$ grep -E "(__MAIN|__BSS|__STACK|HIMEM|EXEHDR|STARTUP)" foo.map
Exehdr                000801  00080C  00000C
Startup               00080D  00083F  000033
__MAIN_START__        00080D RLA    __MAIN_SIZE__     00C7F3 REA
__BSS_RUN__           005415 RLA    __BSS_SIZE__      000031 REA
__STACKSIZE__         000800 REA    __HIMEM__         00D000 REA
```

The columns: `Name`, `Start`, `End`, `Size`, `Align`. The suffixes
mean:

- `RLA` = relocatable address (resolved at link time) — absolute C64
  address after linking
- `REA` = relocatable expression (might be a constant, not an addr)
- `RLZ` = relocatable address in zero page
- `LL` = linker-generated local

### Debugging without VICE: the U64 debug register

The U64 exposes a `machine:debugreg` endpoint that reads/writes a
single byte at `$D7FF`. This is the cartridge expansion ROM/RAM area;
cc65 doesn't use it, so it's a free scratch byte for runtime
assertion logging:

```c
// In your C code:
#define DBG_REG (*(volatile unsigned char *)0xD7FF)

// At a checkpoint:
DBG_REG = 0x42;   // marks "I reached the JSON parser"

// On error:
DBG_REG = 0xEE;   // marks "fatal: out of memory"
```

Read it from the host:
```bash
python3 scripts/meatloaf_debug.py read-mem D7FF 1
# → 42 if the program reached your checkpoint
```

Combine with the U64 REST `debugreg` endpoint for an even faster
poll without going through readmem:
```bash
curl http://192.168.1.176/v1/machine:debugreg
```

### Building for debug vs release

| Stage | cl65 flags |
|-------|-----------|
| Development | (no `-O`), `--mapfile`, `--listing`, `-Wa -l` for asm listing |
| Profiling | `-Oir` (optimise + inline known funcs), `--mapfile` to confirm sizes |
| Release | `-Oir -Os`, strip assertions, set `__HIMEM__` carefully |

For the c64u-radar build (`/home/qus/dev/_c64/c64u-radar/c64u_radar/Makefile`):
```sh
# Debug:
cl65 -t c64 -g --mapfile foo.map --listing foo.lst -o foo.prg foo.c

# Release:
cl65 -t c64 -Oir -Os --mapfile foo.map -o foo.prg foo.c
```

---

## Screenshots: when `screen` shows nothing useful

`screen` reads text memory at `$0400` over REST. That is wrong in three common cases,
and a screenshot is the only way to see what the user sees:

- **The screen was moved.** C64 OS keeps its screen at `$DC00`, under the I/O area;
  a REST read there returns the CIA registers, not RAM. Read `$D018`/`$DD00` to find
  the screen, and if it is under `$D000-$DFFF`, use `screenshot`.
- **Bitmap or graphics modes** (C64 OS, games, demos, KoalaScope): there is no text.
- **Colour or layout matters** (a menu bar, a progress bar, a dialog).

`screenshot` asks the Ultimate to start its video stream to this host
(`PUT /v1/streams/video:start?ip=<host>:<port>`), keeps one full frame of the UDP
packets (12-byte header, then 4-bit pixels, low nibble first), maps them to the VIC-II
palette, writes a PNG and stops the stream - always, even on error. The host address
is found from the route to the U64; `--port 0` (the default) takes any free UDP port,
because a running Ultimate viewer app commonly holds 11000. If no frame arrives within
10 s it fails with that message: check the host firewall for inbound UDP. Open the PNG
with the Read tool to look at it.

## Quick Reference: All Commands

### C64 Control

```bash
# Read screen (40×25 PETSCII screen codes decoded to ASCII)
python3 scripts/meatloaf_debug.py screen

# Save what the C64 actually DISPLAYS as a PNG (U64 video stream; see below)
python3 scripts/meatloaf_debug.py screenshot /tmp/c64.png
python3 scripts/meatloaf_debug.py screenshot /tmp/c64.png --port 11002   # fixed UDP port

# Inject BASIC from file (- = stdin)
python3 scripts/meatloaf_debug.py inject test/http/my_test.bas

# Type a BASIC command and read screen
python3 scripts/meatloaf_debug.py run "RUN"
python3 scripts/meatloaf_debug.py run "LIST 100-200"
python3 scripts/meatloaf_debug.py run "PRINT PEEK(53280)" --wait 1

# Type text (no screen read, for interactive programs)
python3 scripts/meatloaf_debug.py type "hello"

# Decode IEC serial bus + user port ($DD00-$DD03)
python3 scripts/meatloaf_debug.py bus
python3 scripts/meatloaf_debug.py bus --samples 60 --interval 0.1  # is it moving?
python3 scripts/meatloaf_debug.py bus --srq      # also $DC0D.4 — DESTRUCTIVE

# STOP (interrupt running BASIC)
python3 scripts/meatloaf_debug.py stop

# Hardware reset
python3 scripts/meatloaf_debug.py reset

# Power: on = magic packet to the WiFi MAC, off = REST poweroff, status = does the API answer
python3 scripts/meatloaf_debug.py power status   # exit 0 = on; learns the MAC
python3 scripts/meatloaf_debug.py power off      # waits until the API goes quiet; refuses (exit 3) if Ethernet is connected
python3 scripts/meatloaf_debug.py power on       # waits up to 60 s for the API
python3 scripts/meatloaf_debug.py power on --mac 00:1e:..:..:..:.. --broadcast 192.168.1.255
# Full U64 reboot (re-applies REU/cartridge settings)
python3 scripts/meatloaf_debug.py reboot

# Screenshot to PNG (auto-detects GEOS/Wheels)
python3 scripts/meatloaf_debug.py screenshot /tmp/c64.png

# U64 configuration and REU
python3 scripts/meatloaf_debug.py u64-config get "c64*" "reu*"
python3 scripts/meatloaf_debug.py reu on --size "2 MB"

# Inject a compiled .prg (cc65, KickAss) — full cycle:
python3 scripts/meatloaf_debug.py reset
sleep 4
python3 -c "import requests
with open('path/to/foo.prg','rb') as f: body=f.read()[2:]
requests.post('http://192.168.1.176/v1/machine:writemem?address=0x0801', data=body, timeout=10)"
python3 scripts/meatloaf_debug.py type "RUN"
sleep 3
python3 scripts/meatloaf_debug.py screen

# Upload auxiliary data (sprite patterns, lookup tables, char sets)
python3 scripts/meatloaf_debug.py write-mem 5A00 sprites.bin
python3 scripts/meatloaf_debug.py write-mem 7000 sincos.bin

# Read back to verify
python3 scripts/meatloaf_debug.py read-mem 5A00 512
python3 scripts/meatloaf_debug.py read-mem 0801 19514 --raw > /tmp/prg_readback.bin

# Inject + RUN in one step
python3 scripts/meatloaf_debug.py test my_test.bas
python3 scripts/meatloaf_debug.py test --wait 5 < my_test.bas
```

### Serial Capture

```bash
# Start (auto-kills stale, auto-reconnects on port drops)
python3 scripts/meatloaf_debug.py capture start

# Stop
python3 scripts/meatloaf_debug.py capture stop

# Status + log size
python3 scripts/meatloaf_debug.py capture status

# Tail last N lines
python3 scripts/meatloaf_debug.py capture tail --lines 50

# Grep for diagnostics
python3 scripts/meatloaf_debug.py capture grep --pattern "Request URL"
python3 scripts/meatloaf_debug.py capture grep --pattern "perform OK"
python3 scripts/meatloaf_debug.py capture grep --pattern "sendRequest"

# Wait for data to appear (after flash)
python3 scripts/meatloaf_debug.py capture wait --timeout 20
```

### Meatloaf Console (via serial FIFO)

The serial capture daemon holds the serial port open and provides a
**command FIFO** at `/tmp/serial_capture_cmd`. Write a Meatloaf console
command to the FIFO, and the daemon relays it over serial and captures
the response in the log.

```bash
# Send a command and read the response
python3 scripts/meatloaf_debug.py send "sysinfo"
python3 scripts/meatloaf_debug.py send "ifconfig" --wait 1.5
python3 scripts/meatloaf_debug.py send "meminfo"
```

**Useful Meatloaf console commands:**

| Command | Purpose |
|---------|---------|
| `sysinfo` | Firmware version, chip, flash/PSRAM info |
| `meminfo` | Heap/PSRAM usage — check for memory leaks |
| `ifconfig` | WiFi status, IP address |
| `netstat` | Active TCP/UDP sockets — find stuck connections |
| `ping <host>` | Network reachability (isolate C64 vs network) |
| `iecdetect` | Scan IEC bus for C64 device presence |
| `config [key]` | Full or partial configuration JSON |
| `df` | Filesystem disk space |
| `ls <path>` | List files on SD/flash |
| `cat <file>` | View file content |
| `ps` | Running tasks |
| `reboot` | Reboot Meatloaf (ESP32) |
| `wget [-o <file>] <url>` | Download URL — test HTTP without the C64! |
| `help [command]` | List or describe commands |

**Using `wget` for isolated HTTP tests:** This is a powerful debugging
technique. Instead of running the full C64→Meatloaf cycle, test HTTP
directly from the Meatloaf console:

```bash
# Download a URL to Meatloaf's temp filesystem
python3 scripts/meatloaf_debug.py send "wget -o /tmp/test.txt http://192.168.1.131:8080/echo" --wait 3

# Read the downloaded content
python3 scripts/meatloaf_debug.py send "cat /tmp/test.txt" --wait 2
```

**Diagnostic logic:** If `wget` works but C64 BASIC fails → the issue is
in the BASIC code or IEC data path. If `wget` also fails → the issue is
in Meatloaf's HTTP client or network layer.

### Build & Flash

```bash
# Show build settings resolved from platformio.ini (no hardware needed)
python3 scripts/meatloaf_debug.py config

# Build only
python3 scripts/meatloaf_debug.py build

# Build + flash — STOP THE CAPTURE FIRST or the upload fails (see above).
# A full rebuild after a framework/build-flag change takes several minutes;
# a source-only change is much quicker.
python3 scripts/meatloaf_debug.py capture stop
python3 scripts/meatloaf_debug.py build --flash
python3 scripts/meatloaf_debug.py capture start
```

### Echo Test Server

```bash
# Start on port 8080
python3 scripts/meatloaf_debug.py echo start

# Stop
python3 scripts/meatloaf_debug.py echo stop
```

### Full Unattended Cycle

```bash
# One cycle: ensure capture → inject → RUN → read screen
python3 scripts/meatloaf_debug.py cycle --basic my_test.bas

# With firmware flash first
python3 scripts/meatloaf_debug.py cycle --basic my_test.bas --firmware
```

### Powering the Ultimate on and off

`power on` sends a magic packet to the WiFi MAC (UDP 9 and 7, to
`255.255.255.255` and the U64's /24 broadcast) and then polls `/v1/info`
until it answers; `power off` sends `PUT /v1/machine:poweroff` and polls until
the API stops answering. Both exit non-zero if the state never changes, so a
script can tell "still booting" from "worked".

- **A C64 Ultimate wakes on WiFi, not Ethernet.** The magic packet must
  carry `wifi_mac` from `/v1/info`. The Ethernet MAC (what ARP shows for
  `u64_ip_address`) never woke it.
- **The MAC comes from**, in order: `--mac`, `U64_MAC_ADDRESS`,
  `[meatloaf] u64_mac_address` in `platformio.ini`,
  `~/.cache/meatloaf-debug/u64_mac.json`, and the host's ARP cache. The cache
  file records `wifi_mac` whenever `power status`, `power on` or `power off`
  sees the machine ON, so after it has been reached once nothing needs
  configuring. A machine that is already off and was never seen on has no
  MAC anywhere - pass `--mac` or set the key.
- **Wake-on-WiFi is reliable only with the Ethernet cable UNPLUGGED.** The
  setting is `Wake On Wi-Fi` under "U64 Specific Settings" (readable via
  `GET /v1/configs/U64%20Specific%20Settings`). Measured on C64 Ultimate fw
  1.2.1, 2026-12-08:
  - Ethernet unplugged: 5 of 5 power cycles woke, in 6-7 s, to `READY.`
    The REST API is then on the WiFi address, so point `u64_ip_address` /
    `U64_IP_ADDRESS` there.
  - Ethernet plugged in: 4 of 8 woke (8-9 s when it worked). Each failure
    looked the same: after the REST poweroff the WiFi address stopped
    answering ping, so the WiFi had left the network and nothing could wake
    it until the power button was pressed. A cycle that worked was no
    guarantee for the next one.
  - Plugging Ethernet back in does not bring it up until the next boot.
  - **A failed cycle is a HANG, not just a missed wake**: the power switch
    does nothing either, and the only recovery is unplugging the C64
    Ultimate's power supply and plugging it back in. Firmware issue.
- **`power off` therefore refuses while the Ethernet is connected** (exit
  3), naming the address it answers at; `--force` overrides. It checks the
  address in use, every ARP entry carrying `ethernet_mac`, and the static IP
  in "Ethernet Settings", each confirmed by ping + ARP. A DHCP Ethernet
  address the host has never talked to can slip past it.
- The packet is a broadcast (plus unicast to the IP): it does not cross a
  router.
- **`poweroff` may cut the connection before replying**; a dropped
  connection after sending is expected and the poll is the real check. A 403
  means the U64 has a password and `U64_PASSWORD` is not set.
- **Power cycling is not a reset.** Use it to recover a hung Ultimate or to
  start a session from cold, not in the normal cycle - `reset` is far faster.
  Meatloaf stays powered either way; it is on its own supply.
- **Turning the machine off is outward-facing**: if someone else may be using
  the C64, ask before `power off` - and never pass `--force` unattended,
  since a hang needs someone at the power supply.

### Diagnostics

```bash
python3 scripts/meatloaf_debug.py diag
```

Example output:
```json
{
  "u64": "reachable",
  "screen_preview": "READY. | ... |",
  "u64_info": {
    "product": "Ultimate 64",
    "firmware": "3.12",
    "hostname": "ultimate-123456"
  },
  "serial_capture": {
    "running": true,
    "log_path": "/tmp/meatloaf_serial.log",
    "log_size": 18347
  },
  "echo_server": {
    "pid_file": false
  }
}
```

---

## The Unattended Debug Cycle (Full Protocol)

### Phase 1: Setup

Run once at the start of a session:

0. **`config`** — confirm the environment, port and baud resolved from
   `platformio.ini` match the hardware actually plugged in
1. **`diag`** — check U64 is reachable, serial capture status (its output
   includes `config` under `build_config`)
2. **`capture start`** — ensure serial capture is running
3. **Start echo server** if you'll do body verification: `echo start`
4. **`reset`** or **`stop` + clear** — ensure the C64 is at READY

### Phase 2: Identify what changed

| Change | Action | Wait time |
|--------|--------|-----------|
| BASIC code only | `inject` + `run "RUN"` | ~2-3s |
| C code (cc65) | `reset` → upload body → `type "RUN"` | ~8-10s |
| Meatloaf C++ | `capture stop` → `build --flash` → `capture start` → wait for serial | minutes |
| Any combination | Do the slowest (flash) first, then C, then BASIC | N/A |

### Phase 3: Run and observe

For self-contained BASIC test programs:
```python
screen = cycle.inject_and_run(basic_code, wait=wait_time)
```

For cc65 C programs (the correct deploy sequence):
```bash
# 1. Reset (clears RAM, ensures clean memory)
python3 scripts/meatloaf_debug.py reset
sleep 4

# 2. Upload PRG body (strip the 2-byte LE load-address header)
U64_IP="${U64_IP_ADDRESS:-192.168.1.176}"
python3 -c "
import requests
with open('/path/to/foo.prg', 'rb') as f:
    body = f.read()[2:]
r = requests.post(f'http://${U64_IP}/v1/machine:writemem?address=0x0801',
                  data=body, timeout=10)
print(f'Upload {len(body)} B -> {r.status_code}')
"

# 3. Launch via RUN (the BASIC EXEHDR stub at $0801 handles SYS2061)
python3 scripts/meatloaf_debug.py type "RUN"
sleep 3
python3 scripts/meatloaf_debug.py screen
```

For interactive programs (menus, chat clients):
```python
cycle.u64.type_text("What is the weather?")
time.sleep(5)  # Wait for HTTP round-trip
screen = cycle.u64.read_screen()
```

### Phase 4: Read two data sources (plus Meatloaf Console)

**Meatloaf Console** (via `send` command) — interact with the ESP32 directly.
Use `wget` to test HTTP without the C64 involved. See the "Meatloaf Console"
section above for full command reference.

**Screen** (via `screen` command) — what the C64 displays:
- BASIC errors like `?SYNTAX  ERROR IN 220`
- HTTP status: `STATUS: 200`
- Error messages: `?DEVICE NOT PRESENT  ERROR`
- Program output

**Serial log** (via `capture tail` or `capture grep`) — what Meatloaf logs:

| Log pattern | Meaning |
|-------------|---------|
| `"Request URL:"` or `"HTTPMSession created"` | OPEN reached HTTP code ✓ |
| `handleCommand` | PRINT# commands being parsed |
| `"GET url["` / `"POST url["` | HTTP method dispatched |
| `sendRequest: POST url=http://...` | POST body prepared |
| `perform OK, status=###` | HTTP response received |
| `BODY-CAPTURE: method=POST result=N` | Response body captured |
| `BUFFER: total=N (statusEnd=..., headersEnd=...)` | Response buffer built |
| `Content-Length: 0` | Known bug: POST body not sent |
| `opening stream failed, httpCode=###` | Server returned error |
| `m_len =` | Buffer size tracking |

### Phase 5: Diagnose

Common patterns from evidence:

| Screen | Serial log | Likely issue |
|--------|------------|--------------|
| `?DEVICE NOT PRESENT` | Nothing | Meatloaf not responding on IEC |
| Error with line # | (anything) | BASIC syntax bug |
| OK + status 200 | No `perform OK` | Status from cache (Q2 bug) |
| Status 200, no body | `perform OK` with body | Body capture order (read()) |
| Status 0 | Nothing | URL open failed |
| Garbage text | Content-Length: 0 | POST body not sent |
| Truncated text | `m_len` high | Duplicate `m_len += got` in drive.cpp |
| Works 1st call, hangs 2nd | No new `perform OK` | Q2 stale state (unknown root cause) |

### Phase 6: Fix

- **BASIC issue** → edit code, `inject`, `run`
- **Firmware issue** → edit C++, `build --flash`, wait, `inject`, `run`
- Loop until behavior matches expectations

### Phase 7: Release the hardware

When the session ends — fixed, or handing back for someone to look at —
release what the tooling is holding:

```bash
python3 scripts/meatloaf_debug.py capture stop   # frees the serial port
python3 scripts/meatloaf_debug.py echo stop      # if the echo server was started
```

Remove any temporary instrumentation (timing probes, checkpoint writes to
`$D7FF`) and reflash, so the device is left running the code the repo
describes rather than a debug build.

---

## Diagnostic Techniques

### A. The Byte Dump Test (asc/dump)

When you suspect PETSCII/ASCII encoding issues in the IEC read path,
inject a minimal program that prints raw byte values instead of characters:

```basic
10 open 1,8,2,"http://192.168.1.131:8080/echo"
20 print#1,"m get"
30 print#1,"s"
40 print#1,"status"
50 get#1,a$:if st<>0 then 80
55 rem *** dump raw byte value ***
60 print asc(a$);" ";
70 goto 50
80 close 1
```

This tells you exactly what bytes the C64 receives — no encoding ambiguity.
`asc(a$)` returns the raw byte from the server, NOT PETSCII-decoded.

### B. Echo Server + Response Size Sweep

When response data is truncated, swap the real API for the echo server
and test with varying body sizes:

```bash
python3 scripts/meatloaf_debug.py echo start
```

Point BASIC at `http://192.168.1.131:8080/echo`.

The echo server logs every request with hex dumps and echoes back method,
headers, and body — full round-trip visibility.

### C. Single-Query vs Multi-Query Testing

- **Single-query** (fresh inject per test) = proves firmware works for one request
- **Multi-query** (shared BASIC session, multiple round-trips) = reveals state machine bugs

If single-query passes but multi-query fails → the bug is in session/state reuse.

### D. Serial Recovery After Flash

Stop the capture before flashing (see "When to stop it"). Afterwards:
1. Build + flash (the capture must not be holding the port)
2. Wait 3s for ESP to reboot
3. Wait up to 20s for serial data to reappear
4. Proceed with inject + RUN

Manual recovery:
```bash
python3 scripts/meatloaf_debug.py capture wait --timeout 20
```

### E. Handle Stale BASIC Programs

If the C64 has a runaway program or one stuck in I/O:
```bash
python3 scripts/meatloaf_debug.py stop
# Press ENTER for READY prompt
python3 scripts/meatloaf_debug.py type ""
# Now read screen to verify READY
python3 scripts/meatloaf_debug.py screen
```

If STOP doesn't work (program in KERNAL I/O), use reset:
```bash
python3 scripts/meatloaf_debug.py reset
```

### F. IEC bus and user port signals ($DD00-$DD03)

`bus` decodes CIA#2 in one read — the IEC serial lines, the user port byte
used by parallel speeders, and both data direction registers.

```bash
python3 scripts/meatloaf_debug.py bus
```

**The polarity is not uniform, and this is the easiest thing to get wrong
reading `$DD00` by hand.** OUT bits are inverted; IN bits are not:

| Bit | Line | Sense |
|---|---|---|
| 3 | ATN **OUT** | `1` = Low (asserted), `0` = High |
| 4 | CLK **OUT** | `1` = Low (asserted), `0` = High |
| 5 | DATA **OUT** | `1` = Low (asserted), `0` = High |
| 6 | CLK **IN** | `1` = High, `0` = Low (asserted) |
| 7 | DATA **IN** | `1` = High, `0` = Low (asserted) |
| 0-1 | VIC-II bank (inverted) | bank = `3 - (bits 0-1)` |
| 2 | RS-232 TXD / user port pin M | also a handshake line for parallel cables |

**Known-good idle baseline** (C64 at READY, nothing on the bus) — compare
against this first, since a stuck line shows up immediately:

```
$DD00 = $C7   all five IEC lines released
$DD02 = $3F   Port A DDR: bits 0-5 output, 6-7 input  (KERNAL default)
$DD01 = $FF   user port idle
$DD03 = $00   user port all inputs
```

**SRQ is NOT in `$DD00`.** On the C64 the IEC SRQ line arrives at CIA#1
`/FLAG` and is latched in `$DC0D` bit 4, shared with the datasette input.
`bus --srq` samples it, but reading a 6526 ICR **clears its latched interrupt
flags** — never do it during a live transfer or while anything depends on
FLAG interrupts. That is why it is opt-in rather than part of the default read.

**Parallel speeders (DolphinDOS / SpeedDOS)** move the byte over the user
port: `$DD01` is the data, `$DD03` the direction (`$00` = all inputs, C64
receiving; `$FF` = all outputs, C64 sending). A parallel cable that is not
working usually shows as `$DD03` never leaving `$00`.

#### What it can and cannot see

Sampling goes over the U64 REST API at roughly 10 Hz, so it observes bus
**phases**, not individual bit edges — IEC bit timing is microseconds.

That is more useful than it sounds. Measured on hardware 2026-08-19, sampling
every 100 ms across a real `LOAD"ML:RCS",8`: **65 samples, zero timeouts, six
distinct `$DD00` values** (`$C7` idle, then `$07 $27 $47 $67 $87` as CLK/DATA
handshaked). So it answers the questions that actually matter:

- Is a line stuck asserted? (compare against the idle baseline)
- Is the bus doing anything at all? → `bus --samples 60 --interval 0.1`
  reports `bus active - N distinct states seen` or `bus idle or stuck`
- Is the DDR configured the way the protocol needs?

It will **not** give you a bit-level trace of a transfer. For that you need a
logic analyser on the port, or Meatloaf-side `VERBOSE_PROTOCOL` logging.

Note the C64 stays responsive to `readmem` during an IEC transfer — the
blocking-KERNAL-I/O caveat that affects *keyboard* injection does not stop
memory reads.

---

## Known Issues & Fix Patterns

### 1. POST Body Not Sent (Content-Length: 0)

**Symptom:** Server receives `Content-Length: 0`. Serial shows no
`sendRequest: POST` or shows CL:0.

**Root cause:** `openAndFetchHeaders()` calls `esp_http_client_open(_, 0)`
for POST/PUT before the body is set.

**Fix** in `lib/network/http.cpp`, function `openAndFetchHeaders()`:
```cpp
if (method == HTTP_METHOD_POST || method == HTTP_METHOD_PUT) {
    _is_open = true;
    return 200;  // provisional — real status from perform() in close()
}
```

### 2. Response Body Not Visible on C64

**Symptom:** `STATUS: 200` printed but no body appears.

**Root cause:** `read()` checks `_is_open` before checking
`postResponse`/`preservedPostResponse`. After `close()` destroys the HTTP
handle, `_is_open` is false and the body pointers are read too late.

**Fix** in `read()`: check `preservedPostResponse` BEFORE `_is_open`,
check `postResponse` BEFORE `_is_open`. Always transfer
`preservedPostResponse` even when empty.

### 3. Buffer Truncation (Duplicated `m_len += got`)

**Symptom:** Response truncated at ~256 bytes body. Only with real API
responses, not small echo server bodies.

**Root cause:** In `lib/device/iec/drive.cpp:359-360`, `m_len += got;`
appears twice. This doubles the buffer-fill count. For responses >256 bytes,
the doubled m_len exceeds `BUFFER_SIZE=512` and the fill loop exits before
`eos()` returns true.

**Fix:** Remove the duplicate `m_len += got;` (keeping the surrounding code).
Confirmed fix, commit `51116209`.

### 4. Q2: Second POST Uses Cached State

**Symptom:** First request works. Second request returns status 200 from
stale state without making a new HTTP request. Serial shows no new
`perform OK`.

**Status:** Root cause unknown. The `sendRequest()` → `client.POST()` path
may return cached status without calling `esp_http_client_perform()`.

**Workaround:** Close and reopen the channel between requests in BASIC:
```basic
close ch
open ch,8,2,ap$
```

Or: re-inject the BASIC program fresh for each query (single-query pattern).

---

## PETSCII Quick Guide

The C64 uses PETSCII, not ASCII. Here's what you actually need to know.

### Screen reading (covered — just use the script)

The `screen` command reads $0400 screen memory and decodes PETSCII screen
codes to ASCII. It always assumes **mixed-case mode** (the normal mode when
Meatloaf or BASIC programs are running), which means:
- Screen codes 1-26 → lowercase `a`-`z`
- Screen codes 65-90 → uppercase `A`-`Z`
- Everything else → punctuation, digits, or placeholder

No charset detection, no mode switching. Just works.

**Known cosmetic quirk:** What you see in the BASIC editor will have
inverted letter case for direct keyboard-typed commands (e.g. `RUN` appears
as `run`). This is normal PETSCII display behavior — BASIC parses the
commands correctly either way. It does NOT affect the screen output from
`PRINT` statements, which show the correct mixed case.

### Keyboard buffer injection (send unshifted PETSCII — do NOT case-swap)

The keyboard buffer at $0277 expects **PETSCII key codes**:

| Code range | Meaning | BASIC tokenises it? |
|---|---|---|
| `0x41`-`0x5A` | UNSHIFTED letters — same byte values as ASCII `A`-`Z` | **yes** |
| `0x61`-`0x7A` | SHIFTED letters — drawn as graphics characters | no |

So a BASIC command is injected as plain **ASCII uppercase**, byte for byte.
`type_text()` passes those through unchanged and upcases ASCII lowercase into
the same range, so `type "PRINT 6*7"` and `type "print 6*7"` both work.

**There is no keyboard case inversion — do not reintroduce a swap.** This
skill used to swap the case of every letter before sending, which put every
command in the `0x61`-`0x7A` shifted range: the text appears on screen but
BASIC answers `?SYNTAX ERROR`, so it looks like a BASIC bug rather than an
injection bug. Fixed and verified on hardware 2026-08-19 (`PRINT 6*7` → `42`).

The inversion is an artifact of reading the SCREEN back, not of the keyboard.
`_decode_screen()` renders screen codes 1-26 as lowercase (it assumes
mixed-case mode), so a command typed as uppercase reads back lowercase. That
is the cosmetic quirk described above — it is not a signal to swap on input.

Shifted/graphics characters have no ASCII spelling; pass their PETSCII byte
directly with `chr()` if you need one.

### A. String literals in BASIC (tokenizer uppercases them)

When you write `print#1,"b content"`, the C64 BASIC tokenizer converts
alphabetic characters to uppercase in memory → `"CONTENT"`.

**Use `chr$()` to preserve case:**
- `"` → `chr$(34)` → define `qu$=chr$(34)` at program top
- `{` → `chr$(123)` → define `ob$=chr$(123)`
- `}` → `chr$(125)` → define `cb$=chr$(125)`
- `_` → `chr$(95)` → for command params like `max_tokens`

```basic
10 qu$=chr$(34):ob$=chr$(123):cb$=chr$(125)
20 bd$=ob$+qu$+"name"+qu$+":"+qu$+"test"+qu$+cb$
```

### B. Reading data via GET# (raw bytes from server)

**`asc(a$)` returns the raw byte the server sent** — no PETSCII conversion.
If the server sends lowercase `"content":`, `asc(a$)=99` matches `chr$(99)`,
NOT `chr$(67)` (uppercase C). This is reliable for byte-level comparisons.

### C. Sending commands via PRINT# (firmware handles it)

The Meatloaf firmware calls `toUTF8()` on incoming command bytes to map
PETSCII uppercase back to ASCII lowercase for case-insensitive matching.
This is transparent to BASIC code.


---

## Environment Variables

Every build setting defaults to what `platformio.ini` says. These variables
exist to override it for a single run (a second board, a different port);
`config` reports which ones are in force under `overrides`.

| Variable | Default | Purpose |
|----------|---------|---------|
| `U64_IP_ADDRESS` | `[meatloaf] u64_ip_address`, else `192.168.1.176` | IP of the Ultimate 64 |
| `U64_MAC_ADDRESS` | `[meatloaf] u64_mac_address`, else the remembered wifi_mac, else ARP | MAC for the magic packet (`power on`) |
| `U64_PASSWORD` | (empty) | X-Password header if configured. Env var only — never put it in `platformio.ini`, which is shared with the sample file |
| `MEATLOAF_DIR` | auto-detected (nearest ancestor with a `platformio.ini`) | Path to meatloaf firmware source |
| `MEATLOAF_BUILD_ENV` | `[meatloaf] environment` | Build environment (e.g. fujiloaf-rev0); also selects which `[env:…]` section board/flags are read from |
| `MEATLOAF_UPLOAD_PORT` | `monitor_port` / `upload_port` | Upload and serial port |
| `MEATLOAF_MONITOR_SPEED` | `monitor_speed` | UART baud rate |
| `MEATLOAF_DEBUG_SKILL_DIR` | this skill's directory | Location of `scripts/` |

---

## Trigger Keywords

"commodore 64", "c64", "ultimate 64", "u64", "meatloaf", "esp32",
"iec", "petscii", "fujiloaf", "serial capture", "c64 remote",
"c64 debugging", "commodore networking", "commodore HTTP",
"1541u", "c64 basic", "$0801", "$0400", "keyboard buffer",
"screen memory", "dev/ttyUSB0", "ultimate 64 api",
"iec signals", "atn", "clk", "data", "srq", "$dd00", "$dd01", "$dd03",
"$dc0d", "cia2", "cia1", "user port", "parallel cable", "dolphindos",
"speeddos", "bus state", "stuck line", "data direction register",
"cc65", "cl65", "ld65", "ca65", ".prg", "load address",
"vice label", "vice monitor", "vice label file", "debugreg",
"$d7ff", "main start", "exe header", "exe hdr", "kickass"

---

## Cross-references

- For writing Commodore 64 BASIC v2 programs (bc64 compiler, POKEs,
  sprites, SID, hardware control), see the **c64-basic** skill.
- For the Meatloaf full-mode HTTP client protocol — the command
  language (`m`, `h`, `b`, `s`, `status`, `j`, `c`) and response
  reading patterns — see the **meatloaf-networking** skill.
- For JSON Pointer (RFC 6901) syntax used with the `j` command,
  see [json_pointer.md](../commodore64-networking/json_pointer.md)
  in the networking skill.
- For JiffyDOS disk shortcuts, wedge commands, and fast disk I/O
  while debugging, see the **c64-jiffydos** skill.
