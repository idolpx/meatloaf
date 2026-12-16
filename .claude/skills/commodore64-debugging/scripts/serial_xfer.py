#!/usr/bin/env python3
"""Copy files to and from Meatloaf over the serial console with "tx"/"rx".

usage:
  serial_xfer.py get <remote> [local]    board -> host  (console "tx <remote>")
  serial_xfer.py put <local> [remote]    host -> board  (console "rx <remote>")
  options: --port P --baud B --retries N (default 3)

Use it when the network cannot be (Wi-Fi down, HTTP stalling) or when a file
must come off flash or SD byte-exact. It needs the port to itself: a running
serial capture is stopped first and started again afterwards.

Protocol (lib/console/Commands/XFERCommands.cpp):
  tx: board prints "<size> <crc32 %8x>\\r\\n", then the bytes; after every 64
      bytes and at the end it waits for '+'. Then "\\r\\n", then it waits for
      a line from the host starting "0 OK".
  rx: host sends "<size> <crc32 hex>\\n", then the bytes; the board answers
      '+' after every 64 and at the end, then "0 OK" or "<n> Error: ...".
  The CRC is esp_rom_crc32_le from 0, which is zlib's crc32.
Paths are console paths ("/sd/x.d64", or relative to the console's cwd);
tx/rx use the local VFS, so flash and SD only, not network or image paths.
A log line printed by another task in the middle of a "get" corrupts it;
the CRC catches that and the transfer is retried.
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


def get_once(ser, remote):
    wake(ser)
    ser.write(f"tx {remote}\n".encode())
    m, buf = read_until(ser, rb"\r?\n(\d+) +([0-9a-fA-F]+)\r\n|(\d+ Error: [^\r\n]*)", 10)
    if not m:
        raise IOError("no tx header (is the console at a prompt?)")
    if m.group(3):
        raise IOError(m.group(3).decode(errors="replace"))
    size, crc = int(m.group(1)), int(m.group(2), 16)
    data = bytearray(buf[m.end():])
    acked = 0
    deadline = time.time() + 10
    while acked < size:
        # ack every full chunk already in hand
        while len(data) - acked >= CHUNK or (len(data) >= size and acked < size):
            acked = min(acked + CHUNK, size)
            ser.write(ACK)
            deadline = time.time() + 10
        if acked >= size:
            break
        more = ser.read(ser.in_waiting or 1)   # never wait for more than is coming
        if more:
            data += more
        elif time.time() > deadline:
            raise IOError(f"stalled at {len(data)} of {size} bytes")
    payload = bytes(data[:size])
    ok = zlib.crc32(payload) == crc
    ser.write(b"0 OK\n" if ok else b"2 CRC mismatch\n")
    read_until(ser, rb"\]# ", 3, bytes(data[size:]))
    if not ok:
        if os.environ.get("XFER_KEEP_BAD"):
            open(os.environ["XFER_KEEP_BAD"], "wb").write(payload)
        raise IOError(f"CRC mismatch (got {zlib.crc32(payload):08x}, board {crc:08x})")
    return payload


def put_once(ser, data, remote):
    wake(ser)
    cmd = f"rx {remote}".encode()
    ser.write(cmd + b"\n")
    m, _buf = read_until(ser, re.escape(cmd) + rb"\r?\n", 3)   # the echo
    if not m:
        raise IOError("rx command not echoed")
    time.sleep(0.3)                       # let the command start reading
    ser.reset_input_buffer()
    ser.write(f"{len(data)} {zlib.crc32(data):x}\n".encode())
    sent = 0
    while sent < len(data):
        n = min(CHUNK, len(data) - sent)
        ser.write(data[sent:sent + n])
        sent += n
        m, rest = read_until(ser, rb"\+|(\d+ Error: [^\r\n]*)", 10)
        if not m:
            raise IOError(f"no ack at {sent} of {len(data)} bytes")
        if m.group(1):
            raise IOError(m.group(1).decode(errors="replace"))
    m, buf = read_until(ser, rb"0 OK|(\d+ Error: [^\r\n]*)", 10)
    if not m or m.group(1):
        raise IOError(m.group(1).decode(errors="replace") if m else "no result line")


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("op", choices=["get", "put"])
    ap.add_argument("src")
    ap.add_argument("dst", nargs="?")
    ap.add_argument("--port", default=md.SERIAL_PORT)
    ap.add_argument("--baud", default=md.MONITOR_SPEED or 2000000)
    ap.add_argument("--retries", type=int, default=3)
    a = ap.parse_args()

    capture = md.is_capture_running()
    if capture:
        md.stop_capture()
        time.sleep(0.5)
    rc = 1
    try:
        ser = open_port(a.port, a.baud)
        settle(ser)
        try:
            for attempt in range(1, a.retries + 1):
                try:
                    t = time.time()
                    if a.op == "get":
                        dst = a.dst or os.path.basename(a.src)
                        payload = get_once(ser, a.src)
                        with open(dst, "wb") as f:
                            f.write(payload)
                        n = len(payload)
                        print(f"get {a.src} -> {dst}: {n} bytes, crc32 {zlib.crc32(payload):08x}, "
                              f"{n / max(time.time() - t, 1e-3) / 1024:.1f} KB/s")
                    else:
                        data = open(a.src, "rb").read()
                        dst = a.dst or os.path.basename(a.src)
                        put_once(ser, data, dst)
                        print(f"put {a.src} -> {dst}: {len(data)} bytes, crc32 {zlib.crc32(data):08x}, "
                              f"{len(data) / max(time.time() - t, 1e-3) / 1024:.1f} KB/s")
                    rc = 0
                    break
                except IOError as e:
                    print(f"attempt {attempt}: {e}", file=sys.stderr)
                    time.sleep(1)
        finally:
            ser.close()
    finally:
        if capture:
            md.start_capture(a.port)
    return rc


if __name__ == "__main__":
    sys.exit(main())
