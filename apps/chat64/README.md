# Chat64 client for Meatloaf

Official Chat64 3.81 C64 client, modified to talk through Meatloaf instead of
the Chat64 cartridge. The screens, menus, and chat keys are the official
client. Cartridge I/O at `$DE00`/`$DF00` and the ESP32 firmware are replaced
by `meatloaf.asm`, which answers the same command bytes with Meatloaf HTTP.

The separate C example is `apps/chat64-c`.

## Requirements

- Commodore 64 (or compatible)
- Meatloaf with full-mode HTTP (`OPEN` secondary address 2)
- Meatloaf device 30 available for `WIFI` commands
- A Chat64 registration from https://www.chat64.nl/

## Build

```
make
```

Needs Kick Assembler 5.9 (`KICKASS` defaults to `/tmp/kickass/KickAss.jar`)
and a Java runtime. The assembled `chat64.prg` is included so the client can
be loaded without Kick.

## Load

Copy `chat64.prg` to Meatloaf, then:

```
LOAD"CHAT64",8
RUN
```

The backend asks device 30 for `WIFI` status. A reply means Meatloaf is
present, including when it is not connected yet. After `WIFI` reports
connected, the backend looks for the HTTP device on IEC devices 8–11.

## Use

The official keys still apply:

| Key | Action |
|---|---|
| F1 | WiFi screen |
| F2 | Account |
| F3 | User list |
| F4 | Chat server |
| F5 | Private-message help, or public/private toggle |
| F6 | About |
| F7 | Menu, or chat |
| F8 | Output, or quit, depending on the screen |
| RETURN | Send the typed message |
| `@name message` | Private message |

The account screen shows the Chat64 MAC id. It is derived from the Meatloaf
MAC read with `WIFI:MAC` on device 30, the same way the cartridge derived it
from the ESP32 MAC. The WiFi screen reads status and the current SSID with
`WIFI`, and saves a network with `WIFI:ENABLE` and `WIFI:CONNECT`. Meatloaf
does not return the saved password, so that field starts empty. The time
offset stays in `chat64cfg`. If `WIFI` already reports connected, the
client fills those WiFi fields and sets the configuration status the same
way the official client does after a successful WiFi connection, which
unlocks Server Setup on the main menu. A later server or account status is
left unchanged.

The Version line shows Meatloaf's version string. The client asks device 30
for `X?`, which answers `09,MEATLOAF CBM <firmware>,00,00`, and displays the
text between the first two commas. There is no cartridge ROM or ESP version.
Device 30 commands are sent without a trailing carriage return. Meatloaf
matches `WIFI` only when the command is exactly `WIFI` or starts with
`WIFI:`, and a carriage return makes that match fail. The version string is
drawn in the same grey as the `Version` label.

Settings are stored on Meatloaf as sequential file `chat64cfg`.

## What changed from chat64_3.81.asm

- Every `sta $DE00` is `jsr ml_out`, and the cartridge detect read is `jsr ml_in`.
- Variables moved from `$3000` to `$7000` so the Meatloaf backend can follow the official code.
- WiFi status, SSID, connect, and the check for an existing connection use `WIFI` commands on device 30. The time offset stays in `chat64cfg`.
- Factory reset restarts the client. The cartridge used to wait for the ESP32 to reset the C64.
- Firmware update returns instead of waiting for a cartridge flash.
- Admin text is printed by the Meatloaf backend. The official 3.81 admin screen still starts with `rts`.

## Hardware check still needed

Kick assembled the client. This build was not run on a real C64 or Meatloaf,
and VICE has no C64 KERNAL ROM here. On hardware, confirm:

- Device 30 `WIFI` detection, including a board that is present but not connected
- An already connected board fills the WiFi fields and unlocks Server Setup
- HTTP POST to `www.chat64.nl` after WiFi is connected
- Registration, public chat, private chat, user list, and colour codes
- Config save/load on the Meatloaf filesystem
- `WIFI:MAC` on device 30 and the derived Chat64 MAC id
- WiFi screen status, SSID, and `WIFI:CONNECT`
- Official menu flow
- Version line shows the `X?` string from device 30
