# ELoad version 1 (EasyProg)

**Status:** Implemented on `main`; **not hardware-tested** in the loader loop (skipped on 2026-12-25, deferred). No fix branch. `/sd/loaders/eload1` is empty; no test image is on the board.

| | |
|---|---|
| **Family** | Software session loader (file load; EasyProg) |
| **Family / variant ids** | `IEC_FP_ELOAD1` = 17 (`lib/bus/iec/IECConfig.h`), `IEC_FLV_ELOAD1` = 23 (`lib/bus/iec/fastload.h`); CRC `0x393e` (upload of the 6-byte ASCII signature `eload1`) -> handler `M-E 0x0300` |
| **Source** | `lib/bus/iec/protocol/eload1.cpp`; byte codec in `lib/bus/iec/protocol/uload3.cpp` (shared with ULoad3) |
| **Branch** | On `main`. No dedicated branch. |

## Detection

- ELoad1 is the EasyProg fast loader. The C64 uploads only the 6 ASCII bytes `eload1` (the sd2iec drive-code identifier) to `$0300` with `M-W`, then sends `M-E $0300`.
- CRC table row: `0x393e` -> `IEC_FLV_ELOAD1`, rx/tx `IEC_FLRX_NONE`.
- Handler row: `0x0300` -> `IEC_FLV_ELOAD1`.
- For a real 1541/1571/1581 the C64 uploads a full drive-code block; only the sd2iec-class path uses the 6-byte identifier.

## Protocol and implementation

Ported from sd2iec's `fl-eload.c` (`doc/eload.txt`, `src/fl-eload.c`); the bit-level timing comes from `uload3_get_byte` / `uload3_send_byte` in `avr/fastloader-ll.S` (see `uload3.md`). ELoad1 has no sector hooks: the file is already open on channel 0 before the `M-E`.

- **Byte transport** (shared with ULoad3, `uload3.cpp`):
  - 2 bits per step, LSB first, CLK carries even bits and DATA odd bits.
  - Receive handshake: pull CLK low, wait DATA low, release CLK, wait DATA high; ATN or RESET aborts. Sample points 14, 24, 38, 48 us; invert assembled byte.
  - Send handshake: assert DATA low, wait CLK low, release DATA, wait CLK high; send pairs at 14, 22, 30, 38 us, release at 48 us. sd2iec's `doc/eload.txt` says bits are sent **without inversion** (low for 0, high for 1).
  - `uload3Handshake`, `receiveULoad3Byte`, `transmitULoad3Byte` live in `uload3.cpp` under `#if (IEC_FP_ULOAD3 || IEC_FP_ELOAD1)`.
- **Session loop** (`runELoad1Loader()`):
  1. Receive command byte. ATN ends the session.
  2. Command `1` = load. The file on channel 0 is read in blocks of up to 254 bytes through the normal device interface (`talk(0)` + `read(m_buffer, 254)`), not through `epyxReadSector()`.
  3. Each block goes out as a count byte `n`, then `n` data bytes. A partial block (`n < 254`) is followed by a `0` byte in the next count slot (EOF). After EOF the loader closes channel 0 itself (`listen(0xE0)` / `unlisten()`); ELoad sends no CLOSE of its own.
  4. Any other command is answered with `0xFF`.
  5. On exit release CLK/DATA, restore the ATN interrupt and call `atnRequest()` if ATN is low.
- `sd2iec`'s `load_eload1()` sends `0xff` and returns when channel 0 has no open file, and `0xff` on read errors mid-file.

## Known issues found by inspection (not yet tested or fixed)

1. **Shared transmit polarity is inverted on `main`.** `transmitULoad3Byte()` does `uint8_t v = ~value;` then `writePinCLK(v & 1)` / `writePinDATA(v & 2)`, where writing 1 releases a line and 0 asserts it. That makes value bit 1 an asserted line (low), the opposite of sd2iec's `eload.txt` (low for 0, high for 1) and contrary to sd2iec's `uload3_send_byte` (`com r0` then `send_bits_to_clk_data`, where a set bit pulls the line down, so the two inversions cancel). The unmerged `fix/uload3-loader` commit `b2d7e1fc` changed this line to `v = value` and was hardware-tested with Ultima III Gold; that fix is not on `main`. ELoad1 shares the routine, so **ELoad1 has the same send-polarity bug on `main`** until that line (and the misleading header comment in `uload3.cpp`) is fixed.
2. **Exact-multiple files may send an extra zero.** After a full 254-byte block, if the next read returns 0 the code treats `n == 0` as a normal block: it sends count `0`, then also sends the EOF `0` (`last` is true because `0 < 254`). sd2iec sends just one EOF `0` in that slot. The second transmit waits for CLK/ATN and can stall until CLOSE pulls ATN low. An empty file initially *does* need count `0` plus EOF `0` (because the C64 reads the first count during open and only treats a 0 in the next slot as EOF), so the fix needs a "sent at least one block" flag.
3. **Missing channel 0 behavior differs from sd2iec.** When `talk(0); read(...)` returns 0 because no file is open (or the open failed), Meatloaf sends count `0` + EOF `0` and loops; sd2iec sends `0xff` and ends the loader immediately. A `bool channelOpen(0)` check is not currently exposed by `IECFileDevice`/`IECDevice`.
4. **Early transmit failure path leaves the bus state unclean.** If `transmitULoad3Byte()` returns false in the data loop, the function restores the ATN interrupt and returns without releasing CLK/DATA and without `atnRequest()`. It should go through the common exit.
5. **Possible one-byte stream offset.** `eload_open_read()` in EasyProg reads the first file byte via standard TALK/ACP before starting the fast loader (`eload_buffered_byte`), and sd2iec's fast loader still sends the whole file from buffer byte 0 (`buf->data[2]`, its `pos` starts at 2). Meatloaf's standard read path fills a 2-byte read buffer, so one byte is left over after that ACPTR; when ELoad1 later calls `talk(0)` + `read(254)`, the stream may start at file byte 1 instead of byte 0. This would shift every block by one byte and needs a hardware verify test to confirm and fix.
6. **Drive detection in the EasyProg test program does not recognize Meatloaf.** `eload_test`'s `drive_detect` looks for `sd2i` or `uiec` in the drive's `UI` response; Meatloaf's status replies use `PRODUCT_ID "MEATLOAF CBM"`, so the test reported `Drive type found: 0x01` (unknown) and fell back to Kernal. The test program or detection string must be adapted to force the SD2IEC path before it can exercise ELoad1. This is a test-tool issue, not necessarily a Meatloaf defect.

## Test tooling discovered (for resuming)

- EasyProg source mirror: `https://github.com/easyflash-mirror/easyprog` (official repo: `https://gitlab.com/easyflash/easyprog`). It has a standalone `eload/` library and test program:
  - `make -C eload test` builds `eload/eload_test.prg` with `cl65` (local `cl65` is installed at `/usr/local/bin/cl65`).
  - The test program writes an 8192-byte `eload-test-file` over the standard protocol (`W`, drive number `8`), then loops reading and verifying it with ELoad (`R`, drive number `8`). It is started with `POST http://192.168.1.64/v1/runners:run_prg` and a binary PRG body (returns 200). Keys can be injected through `POST /v1/machine:input`; screen memory at `$0400` can be read between transfers (do not poll RAM during a transfer).
- Board drive 8 can be pointed at a writable host directory with the TCP console (`use 8`, `cd /sd/loaders/eload1`) so the write test creates `eload-test-file` there. `/sd/loaders/eload1` was empty on 2026-12-25.
- Before trusting the EasyProg test, force `loader_drivetype = drivetype_sd2iec` (8) in a test build or patch `drive_detect`.

## Next steps when ELoad1 is resumed

1. Apply the shared `transmitULoad3Byte` polarity fix (`v = value`) and update the `uload3.cpp` header comment; note that this also supersedes the first hunk of `fix/uload3-loader` and fixes ULoad3 send.
2. Fix the exact-multiple EOF double-zero and the early-return cleanup; consider adding an open-channel check for the missing-file error path.
3. Confirm the stream offset with the EasyProg `eload_test` read/write test, after forcing the sd2iec drive type.
4. Test at least the full 8192-byte read/verify and a non-multiple file size (e.g. 255, 508, 509 bytes) plus a missing file.
5. Merge/rebase with `fix/uload3-loader` work so the shared codec has one consistent fix.

## References

- sd2iec: `doc/eload.txt`, `src/fl-eload.c`, `src/avr/fastloader-ll.S` (`uload3_get_byte` / `uload3_send_byte`), `src/doscmd.c` (`0x393e` -> FL_ELOAD1, `0x0300` handler).
- EasyProg: `eload/src/eload_test.c`, `eload/src/eload.s`, `eload/src/eload_read_byte.s`, `eload/src/send_code.s`, `eload/src/drive_detect.s`, `eload/src/drive_sd2iec.s`.
- Related doc: [uload3.md](uload3.md).
