#!/usr/bin/env python3
"""Copy files to and from Meatloaf over the serial console with "tx"/"rx".

usage:
  serial_xfer.py get <remote> [local]    board -> host  (console "tx")
  serial_xfer.py put <local> [remote]    host -> board  (console "rx")
  options: --port P --baud B --retries N (per segment, default 5)
           --segment BYTES (default 32768) --window BYTES (put, default 3072)
           --rate BYTES/S (get, default 98304; 0 = unpaced)

Use it when the network cannot be (Wi-Fi down, HTTP stalling) or when a file
must come off flash or SD byte-exact. It needs the port to itself: a running
serial capture is stopped first and started again afterwards.

The link can drop bytes. A CH340 on macOS (Apple's driver) at 2 Mbps loses
runs of bytes whenever the board sends 8 or more back to back, even with
nothing sent the other way, so for "get" the board sends 4 bytes at a time
at most --rate bytes/s. A file also moves in segments, each with its own
CRC, and only a damaged segment is sent again; a segment that comes up short
is noticed within STALL seconds and abandoned cleanly. On a USB console
(native USB-Serial/JTAG) the board ignores --rate: USB has flow control.

Protocol (lib/console/Commands/XFERCommands.cpp):
  tx <file> [offset [length]]: board prints "<size>\r\n" for that range,
      then the bytes, keeping at most 4096 unacknowledged; the host acks with
      '+' per 64 bytes and one for a final partial chunk. Once every ack is
      in, "\r\n<crc32 %08x>\r\n", and the board waits for a line starting
      "0 OK".
  rx <file> [offset]: host sends "<size> <crc32 hex>\n", then the bytes; the
      board acks '+' per 64 (and the final partial chunk) as it takes them out
      of its UART RX ring, then answers "0 OK" or "<n> Error: ...". Offset 0
      creates or truncates; others write into the file. --window must stay
      under the board's RX ring: 4096 with PSRAM, 256 without (use 192).
  The CRC is esp_rom_crc32_le from 0, which is zlib's crc32.
Paths are console paths ("/sd/x.d64", or relative to the console's cwd);
tx/rx use the local VFS, so flash and SD only, not network or image paths.
"""
import argparse
import os
import re
import sys
import time
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import meatloaf_debug as md  # noqa: E402

try:
    import serial
except ImportError:
    sys.exit("pyserial is required (use the skill's venv)")

CHUNK = 64
ACK = b"+"
GET_ACK_BATCH = 1024    # bytes received before the acks for them are sent
GET_RATE = 98304        # board send pacing, bytes/s; 0 sends at line rate (see --rate)
STALL = 1.5             # seconds without progress before a segment is abandoned:
                        # above an SD write of 16 KB (0.8 s seen), under the board's 2 s


def open_port(port, baud):
    # Open exactly as serial_capture.py does, leaving DTR and RTS at pyserial's
    # defaults: that open does not reset this board. Clearing them (dtr=False,
    # rts=False) did - on macOS the lines change one after the other at open,
    # the auto-reset circuit pulls EN, and the transfer then ran during boot
    # with the Wi-Fi services' "...Started!" lines landing in the data.
    kw = dict(port=port, baudrate=int(baud), timeout=0.1, write_timeout=1,
              rtscts=False, dsrdtr=False)
    if os.name != "nt":
        kw["exclusive"] = False
    return serial.Serial(**kw)


def settle(ser):
    """If the open did reset the board anyway, wait for it to finish booting:
    services print as Wi-Fi comes up, straight onto the console."""
    m, buf = read_until(ser, rb"MEATLOAF CBM", 1.5)
    if not m:
        return
    print("board rebooted on open; waiting for it to settle", file=sys.stderr)
    read_until(ser, rb"TCP Console Started", 30, buf)
    time.sleep(2)


def read_until(ser, pattern, timeout, buf=b""):
    """Read until regex 'pattern' matches; return (match, buffer)."""
    end = time.time() + timeout
    while time.time() < end:
        m = re.search(pattern, buf)
        if m:
            return m, buf
        buf += ser.read(ser.in_waiting or 1)
    return re.search(pattern, buf), buf


_at_prompt = False   # the last thing read was the console prompt


def ready(ser):
    """Be at a prompt before a command: skip the wake when the previous
    segment ended on one."""
    global _at_prompt
    if not _at_prompt:
        wake(ser)
    _at_prompt = False


def wake(ser):
    """Get a fresh prompt. The REPL can swallow the first byte after the
    port changes hands, so a command sent blind arrives garbled."""
    ser.reset_input_buffer()
    for _ in range(5):
        ser.write(b"\n")
        m, _buf = read_until(ser, rb"\]# ", 1.5)
        if m:
            time.sleep(0.2)
            ser.reset_input_buffer()
            return
    raise IOError("no console prompt")


def abandon(ser, reason, owed_acks=0):
    """Leave a broken segment, get back to the prompt, and raise reason.
    owed_acks lets a tx that is waiting for acks finish. The board answers
    anything unexpected with an error, discards input until the line is
    quiet, and prints its prompt; a board waiting for rx data gives up after
    2 s of silence."""
    try:
        if owed_acks:
            ser.write(ACK * owed_acks)
        time.sleep(0.2)
        ser.write(b"2 abort\n")
        read_until(ser, rb"\]# ", 4)
        wake(ser)
    except IOError as e:
        raise IOError(f"{reason} (recovering: {e})")
    raise IOError(reason)


def get_segment(ser, remote, offset, length, rate):
    global _at_prompt
    ready(ser)
    cmd = f"tx {remote} {offset} {length} {rate}".encode()
    ser.write(cmd + b"\n")
    m, buf = read_until(ser, re.escape(cmd) + rb"\r?\n(\d+)\r\n|(\d+ Error: [^\r\n]*)", 10)
    if not m:
        abandon(ser, "no tx header")
    if m.group(2):
        wake(ser)
        raise IOError(m.group(2).decode(errors="replace"))
    size = int(m.group(1))
    total_acks = (size + CHUNK - 1) // CHUNK
    data = bytearray(buf[m.end():])
    acked = 0
    last = time.time()
    while acked < size:
        have = min(len(data), size)
        if have - acked >= GET_ACK_BATCH or (have >= size and acked < size):
            n = (have - acked) // CHUNK if have < size else total_acks - acked // CHUNK
            ser.write(ACK * n)
            acked = min(acked + n * CHUNK, size)
            if acked >= size:
                break
        more = ser.read(ser.in_waiting or 1)   # never wait for more than is coming
        if more:
            data += more
            last = time.time()
        elif time.time() - last > STALL:
            # bytes went missing: let the board finish, then refuse the data
            abandon(ser, f"short by {size - len(data)} bytes at {offset + len(data)}",
                    owed_acks=total_acks - acked // CHUNK)
    payload = bytes(data[:size])
    # the board sends its CRC once every ack is in
    m, rest = read_until(ser, rb"^\r\n([0-9a-fA-F]{8})\r\n", STALL, bytes(data[size:]))
    if not m:
        abandon(ser, f"no CRC after the data at {offset}")
    crc = int(m.group(1), 16)
    ok = zlib.crc32(payload) == crc
    ser.write(b"0 OK\n" if ok else b"2 CRC mismatch\n")
    pm, tail = read_until(ser, rb"\]# ", 3, rest[m.end():])
    _at_prompt = bool(pm) and ok
    if os.environ.get("XFER_DEBUG"):
        print(tail.decode(errors="replace"), file=sys.stderr)
    if not ok:
        if os.environ.get("XFER_KEEP_BAD"):
            open(os.environ["XFER_KEEP_BAD"], "wb").write(payload)
        raise IOError(f"CRC mismatch at {offset} (got {zlib.crc32(payload):08x}, board {crc:08x})")
    return payload


def put_segment(ser, data, remote, offset, window):
    global _at_prompt
    ready(ser)
    cmd = f"rx {remote} {offset}".encode()
    ser.write(cmd + b"\n")
    m, _buf = read_until(ser, re.escape(cmd) + rb"\r?\n", 3)   # the echo
    if not m:
        abandon(ser, "rx command not echoed")
    ser.reset_input_buffer()
    ser.write(f"{len(data)} {zlib.crc32(data):x}\n".encode())
    # Each '+' is a credit for CHUNK bytes, sent as the board takes them out
    # of its UART RX ring; keep fewer than the ring holds in flight.
    size = len(data)
    total_acks = (size + CHUNK - 1) // CHUNK
    sent = acks = 0
    last = time.time()
    while acks < total_acks:
        room = window - (sent - acks * CHUNK)
        if sent < size and room >= CHUNK:
            n = min(room - room % CHUNK, size - sent)
            ser.write(data[sent:sent + n])
            sent += n
        got = ser.read(min(ser.in_waiting or 1, total_acks - acks))
        if got:
            if got.strip(ACK):
                m, _ = read_until(ser, rb"(\d+ Error: [^\r\n]*)", 2, got)
                wake(ser)
                raise IOError(m.group(1).decode(errors="replace") if m else f"bad ack {got!r}")
            acks += len(got)
            last = time.time()
        elif time.time() - last > STALL:
            # bytes went missing on the way: the board waits for them
            abandon(ser, f"no ack at {offset + acks * CHUNK}")
    m, buf = read_until(ser, rb"0 OK|(\d+ Error: [^\r\n]*)", 10)
    if not m or m.group(1):
        wake(ser)
        raise IOError(m.group(1).decode(errors="replace") if m else "no result line")
    pm, _ = read_until(ser, rb"\]# ", 3, buf[m.end():])
    _at_prompt = bool(pm)


def with_retries(what, retries, fn):
    for attempt in range(1, retries + 1):
        try:
            return fn()
        except IOError as e:
            print(f"{what} attempt {attempt}: {e}", file=sys.stderr)
    raise IOError(f"{what} failed {retries} times")


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("op", choices=["get", "put"])
    ap.add_argument("src")
    ap.add_argument("dst", nargs="?")
    ap.add_argument("--port", default=md.SERIAL_PORT)
    ap.add_argument("--baud", default=md.MONITOR_SPEED or 2000000)
    ap.add_argument("--retries", type=int, default=5, help="attempts per segment")
    ap.add_argument("--segment", type=int, default=32768)
    ap.add_argument("--window", type=int, default=3072, help="put: bytes in flight")
    ap.add_argument("--rate", type=int, default=GET_RATE, help="get: board send rate, bytes/s (0 = line rate)")
    a = ap.parse_args()

    capture = md.is_capture_running()
    if capture:
        md.stop_capture()
        time.sleep(0.5)
    rc = 1
    try:
        ser = open_port(a.port, a.baud)
        settle(ser)
        t = time.time()
        try:
            if a.op == "get":
                dst = a.dst or os.path.basename(a.src)
                out = bytearray()
                while True:
                    seg = with_retries(f"segment {len(out)}", a.retries,
                                       lambda: get_segment(ser, a.src, len(out), a.segment, a.rate))
                    out += seg
                    if len(seg) < a.segment:
                        break
                with open(dst, "wb") as f:
                    f.write(out)
                print(f"get {a.src} -> {dst}: {len(out)} bytes, crc32 {zlib.crc32(out):08x}, "
                      f"{len(out) / max(time.time() - t, 1e-3) / 1024:.1f} KB/s")
            else:
                data = open(a.src, "rb").read()
                dst = a.dst or os.path.basename(a.src)
                for off in range(0, max(len(data), 1), a.segment):
                    seg = data[off:off + a.segment]
                    with_retries(f"segment {off}", a.retries,
                                 lambda: put_segment(ser, seg, dst, off, a.window))
                print(f"put {a.src} -> {dst}: {len(data)} bytes, crc32 {zlib.crc32(data):08x}, "
                      f"{len(data) / max(time.time() - t, 1e-3) / 1024:.1f} KB/s")
            rc = 0
        except IOError as e:
            print(e, file=sys.stderr)
        finally:
            ser.close()
    finally:
        if capture:
            md.start_capture(a.port)
    return rc


if __name__ == "__main__":
    sys.exit(main())
