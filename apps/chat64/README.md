# Chat64 client for Meatloaf

Official Chat64 3.81 C64 client, modified to talk through Meatloaf instead of
the Chat64 cartridge. The screens, menus, and chat keys are the official
client. Cartridge I/O at `$DE00`/`$DF00` and the ESP32 firmware are replaced
by `meatloaf.asm`, which answers the same command bytes with Meatloaf HTTP.

The separate C example is `apps/chat64-c`.

## Requirements

- Commodore 64 (or compatible)
- Meatloaf with full-mode HTTP (`OPEN` secondary address 2)
- Meatloaf already on WiFi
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

The backend looks for Meatloaf on IEC devices 8–11.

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

Meatloaf has no cartridge MAC, so the account screen lets you type the
10-character MAC id from your Chat64 registration. The official client only
displayed that value.

Settings are stored on Meatloaf as sequential file `chat64cfg`.

## What changed from chat64_3.81.asm

- Every `sta $DE00` is `jsr ml_out`, and the cartridge detect read is `jsr ml_in`.
- Variables moved from `$3000` to `$7000` so the Meatloaf backend can follow the official code.
- WiFi save keeps the time offset. SSID and password stay on Meatloaf.
- Factory reset restarts the client. The cartridge used to wait for the ESP32 to reset the C64.
- Firmware update returns instead of waiting for a cartridge flash.
- Admin text is printed by the Meatloaf backend. The official 3.81 admin screen still starts with `rts`.

## Hardware check still needed

Kick assembled the client. This build was not run on a real C64 or Meatloaf,
and VICE has no C64 KERNAL ROM here. On hardware, confirm:

- Meatloaf detection and HTTP POST to `www.chat64.nl`
- Registration, public chat, private chat, user list, and colour codes
- Config save/load on the Meatloaf filesystem
- Account MAC entry and the official menu flow
