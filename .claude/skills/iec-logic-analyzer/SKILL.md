---
name: iec-logic-analyzer
description: Capture and decode the Commodore IEC serial bus with the attached fx2lafw logic analyzer (Saleae Logic clone, USB 0925:3881). Use whenever an IEC transaction hangs, stops part way, returns a short block or wrong status, when a line seems stuck, when JiffyDOS or fast-loader timing is in question, when comparing Meatloaf's host mode with a real C64, or when the user says "capture the bus", "logic analyzer", "scope it". Gives a repeatable capture → decode → read loop; pairs with commodore64-debugging (which drives the board console and the C64U).
---

# IEC logic analyzer

A capture answers the one question logs cannot: what was actually on the
wire, and which side stopped. Use it as soon as an IEC failure is not
explained by the Meatloaf log, before changing any timing.

## Hardware

- Analyzer: Saleae Logic clone, USB `0925:3881`, sigrok **fx2lafw** firmware
  (fw 1.4 measured).
- Channel map, fixed by the wiring:

  | Channel | Signal | Bit in capture |
  |---|---|---|
  | D0 | ATN | 0 |
  | D1 | CLK | 1 |
  | D2 | DATA | 2 |
  | D3 | SRQ | 3 |
  | D4 | RESET | 4 |

  All lines are open collector and active LOW. `1` = released (HIGH).

## Tools (in `scripts/`)

| Tool | Purpose |
|---|---|
| `build.sh` | builds `iec_cap` into `<repo>/.captures/bin/` (needs `brew install libusb`) |
| `iec_cap <seconds> <out.raw> [rate]` | capture raw samples; default 2 MHz; `kill -INT` ends early and keeps the data |
| `iec_cap --load-fw <fx2lafw-saleae-logic.fw>` | load firmware after a replug |
| `iec_decode.py <raw> [--rate HZ] [--from S] [--to S] [--vcd out.vcd] [--stuck-ms MS]` | decode to annotated events (stdlib Python 3) |
| `test_iec_decode.py` | decoder unit tests: `python3 scripts/test_iec_decode.py` |

Captures go in `<repo>/.captures/` (gitignored). Never commit raw captures.
Put decoded excerpts and findings into `docs/iec-host.md` instead.

## The capture loop

Run from the repo root. The board console is driven with the
commodore64-debugging skill's `meatloaf_debug.py`. On this machine only the
PlatformIO Python has `pyserial`/`requests`:

```sh
PY=~/.platformio/penv/bin/python
D=.claude/skills/commodore64-debugging/scripts/meatloaf_debug.py
.claude/skills/iec-logic-analyzer/scripts/build.sh          # once
$PY $D capture start                                          # serial log daemon
$PY $D send "" --wait 0.5                                     # wake the REPL
(.captures/bin/iec_cap 6 .captures/scan.raw > .captures/scan.log 2>&1 &)
sleep 1                                                       # analyzer armed
$PY $D send "iec scan 8 8" --wait 4
sleep 2                                                       # capture ends
python3 .claude/skills/iec-logic-analyzer/scripts/iec_decode.py .captures/scan.raw
```

For a long operation (a whole dump), start a longer capture in the background
(`run_in_background`, e.g. `iec_cap 900 .captures/dump.raw`). Run the
command, then `pkill -INT iec_cap` once the failure is seen. Decode only the
window that matters with `--from/--to` (seconds from capture start).

To capture the **real C64** as a reference, drive the C64U through
commodore64-debugging (type/inject BASIC) instead of the board console.

## Reading the output

```
t=1.276039 ATN   0x28 LISTEN 8 [jiffy-ans 96us]
t=1.283000 ATN   0x6F REOPEN 15 [jiffy-marker, no answer seen]
t=1.299478 ATN   0x48 TALK 8
t=1.317605 DATA  0x37 '7'
t=2.346030 STUCK -    CLK low 3810.3ms (to end)
```

| Kind | Meaning |
|---|---|
| `ATN` | a byte under ATN, named (LISTEN/TALK/UNLISTEN/UNTALK/OPEN/CLOSE/REOPEN n) |
| `DATA` | a standard-protocol data byte; `EOI` on the last byte |
| `[jiffy-ans Nus]` | the device answered the JiffyDOS detection (~96 µs on a 1541) |
| `[jiffy-marker, no answer seen]` | the controller asked (CLK held low >300 µs before bit 7). The answer can be hidden when the data bit is 0, so this does not prove "no Jiffy" |
| `JIFFY` | a Jiffy data phase after an answered ATN window. It is timed only, not decoded: edge count and duration show where it stopped |
| `STUCK` | a line held LOW longer than `--stuck-ms` (100). DATA held under ATN during LOAD is a normal busy drive; **DATA or CLK held after the controller let go is the "wedged drive" signature** |

A byte time is ready-to-send (talker releases CLK). The last event before
silence or a `STUCK` names who stopped: the side that holds the line.

The example above is a real failure: `iec scan 8 8` on 2026-12-14. The
standard status read after `TALK 8` delivered one byte, then the drive held
CLK low for 3.8 s.

For waveform detail, export `--vcd` and open it in PulseView or GTKWave.

## Sample rate

- 1 MHz is enough for standard IEC (bit cells are 60 µs or more).
- **2 MHz (default) for JiffyDOS**: its pairs are about 10 µs apart.
- Higher rates fill memory fast (2 MHz = 2 MB/s of capture). A 15-minute
  dump at 2 MHz is about 1.8 GB.

## Pitfalls

- **One capture per question.** Decide what you are looking for (which
  transaction, which byte) before capturing, and decode only that window.
- **After a replug the firmware is gone.** `iec_cap` exits with code 2 and
  prints the load command. The firmware file is `fx2lafw-saleae-logic.fw`
  from sigrok's `sigrok-firmware-fx2lafw` package
  (https://sigrok.org/download/binary/sigrok-firmware-fx2lafw/). Keep a copy in
  `.captures/fw/`. After loading, wait ~1 s for re-enumeration.
- **`claim failed`** means another `iec_cap` (or PulseView) holds the device.
  `pkill iec_cap`.
- **Old captures** in `/tmp/ml_*.raw` were taken at **1 MHz**. Decode them with
  `--rate 1000000`, or every time reads double.
- The analyzer only observes. It cannot cause a hang, so a capture that
  "fixes" a failure means timing is marginal.
- A wedged 1541 (DATA low with nobody talking) is cleared only by the
  drive's own power cycle. Ask the user; the board cannot reset it.
