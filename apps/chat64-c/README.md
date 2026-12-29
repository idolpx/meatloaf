# Chat64 C example for Meatloaf

Separate C example of a Chat64 client. The official Chat64 3.81 client, ported
to Meatloaf, is `apps/chat64`.

C64 chat client for the [Chat64](https://chat64.nl/) service. It uses Meatloaf's
full-mode HTTP client on the IEC bus instead of the Chat64 cartridge.

The original Chat64 cartridge is an ESP32 that the C64 talks to through
cartridge I/O at `$DE00`/`$DF00`. That firmware then POSTs to the Chat64 PHP
server. This program keeps the same server protocol and does those POSTs
through Meatloaf.

## Requirements

- Commodore 64 (or compatible)
- Meatloaf with full-mode HTTP (`OPEN` secondary address 2)
- Meatloaf already on WiFi
- A Chat64 registration from https://www.chat64.nl/

## Build

```
make          # chat64.prg
make test     # host-side protocol checks
make -C ../chat64   # official assembly client
```

Needs `cl65` (cc65) for the PRG and a host C compiler for `make test`.

## Load

Copy `chat64.prg` to Meatloaf, then:

```
LOAD"CHAT64",8
RUN
```

The client looks for Meatloaf on IEC devices 8–11. Change the device from F1
if yours is elsewhere.

## Use

1. F4 — confirm the chat server (`www.chat64.nl` by default) and time offset.
2. F2 — enter the 10-character MAC id, 16-character registration id, and nickname
   from your Chat64 registration. The original cartridge derived the MAC id from
   the ESP32 MAC; type the value you registered with.
3. F7 — enter chat.

| Key | Action |
|---|---|
| RETURN | Send the typed message |
| `@name message` | Private message |
| F5 | Switch public / private screens |
| F3 | User list |
| F7 | Main menu |
| CTRL+1 … CTRL+8 | Text colour |

Settings are stored on Meatloaf as sequential file `chat64cfg`.

## Server calls

Same endpoints the cartridge firmware uses:

- `POST /connectivity.php`
- `POST /getRegistration.php`
- `POST /insertMessage.php` (send and heartbeat)
- `POST /readAllMessages.php`
- `POST /listUsers.php`

Meatloaf receives PETSCII from the C64 and converts it to ASCII before the
HTTP request. Paths on the Chat64 server are case-sensitive, so this client
sends PETSCII that Meatloaf maps back to the original lowercase URLs.

## Hardware check still needed

`make` and `make test` do not talk to a real C64 or Meatloaf. On hardware,
confirm:

- Meatloaf detection and HTTP POST to `www.chat64.nl`
- Registration, public chat, private chat, user list
- Colour codes round-trip through the server
- Config save/load on the Meatloaf filesystem
