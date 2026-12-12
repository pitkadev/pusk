#!/usr/bin/env python3
"""Talk to Pusk on a Cardputer over USB (the launcher menu must be on screen).

  pusk.py ls                     firmware on the SD card and in the flash cache
  pusk.py put FILE.bin [NAME]    copy a firmware file to /apps on the SD card (NAME with a leading /: that path)
  pusk.py rm NAME                delete /apps/NAME from the SD card
  pusk.py run N                  start entry N (number from ls)
  pusk.py install N              copy entry N into the flash cache without starting it
  pusk.py pin N | uncache N      pin / remove entry N from the flash cache
  pusk.py table | info           partition table / launcher status
  pusk.py sel N                  move the selection to entry N
  pusk.py key KEYS...            press keys (enter esc tab space up down left right bs or characters)
  pusk.py shot OUT.png [now]     screenshot of the launcher screen (now: do not wait for animations)
  pusk.py menu                   restart into the launcher (from the launcher itself)
"""
import glob
import os
import struct
import sys
import termios
import time
import zlib

import serial


def open_port(wait=10):
    """Opens the port once Pusk answers (it may still be booting or re-enumerating)."""
    end = time.time() + wait
    while True:
        ports = sorted(glob.glob("/dev/ttyACM*"))
        try:
            if not ports:
                raise serial.SerialException("Cardputer not found on USB")
            # Default DTR/RTS: opening this way does not reset the chip.
            s = serial.Serial(ports[0], 115200, timeout=0.5)
            time.sleep(0.1)
            s.reset_input_buffer()
            s.write(b"info\n")
            if read_line(s, 2).startswith("Pusk"):
                # A late answer to an earlier try must not be taken for the answer to the command.
                time.sleep(0.05)
                s.reset_input_buffer()
                s.timeout = 2
                return s
            s.close()
        except (serial.SerialException, TimeoutError, OSError, termios.error) as e:
            if time.time() > end:
                sys.exit(f"Pusk does not answer on USB ({e}): is its menu on screen?")
        time.sleep(0.5)


def cmd(s, line):
    s.write((line + "\n").encode())
    s.flush()


def read_line(s, timeout=10):
    end = time.time() + timeout
    buf = b""
    while time.time() < end:
        c = s.read(1)
        if not c:
            continue
        if c == b"\n":
            return buf.decode(errors="replace").rstrip("\r")
        buf += c
    raise TimeoutError("no answer from Pusk (is the launcher menu on screen?)")


def until_end(s, line, timeout=10):
    cmd(s, line)
    out = []
    while True:
        l = read_line(s, timeout)
        if l == "END":
            return out
        out.append(l)


def png(path, w, h, raw, fmt):
    """raw: one byte per pixel (RGB332) or two (big-endian RGB565)."""
    rows = bytearray()
    for y in range(h):
        rows.append(0)
        for x in range(w):
            if fmt == "565":
                v = raw[(y * w + x) * 2] << 8 | raw[(y * w + x) * 2 + 1]
                rows += bytes(((v >> 11) * 255 // 31, ((v >> 5) & 63) * 255 // 63, (v & 31) * 255 // 31))
            else:
                v = raw[y * w + x]
                rows += bytes((((v >> 5) & 7) * 255 // 7, ((v >> 2) & 7) * 255 // 7, (v & 3) * 255 // 3))
    rows = bytes(rows)
    chunk = lambda t, d: struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d))
    data = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
    data += chunk(b"IDAT", zlib.compress(rows, 9)) + chunk(b"IEND", b"")
    open(path, "wb").write(data)


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    op, args = sys.argv[1], sys.argv[2:]
    s = open_port()
    if op in ("ls", "table"):
        for l in until_end(s, op):
            print(l)
    elif op == "put":
        data = open(args[0], "rb").read()
        name = args[1] if len(args) > 1 else os.path.basename(args[0])
        path = name if name.startswith("/") else f"/apps/{name}"
        cmd(s, f"put {path} {len(data)}")
        l = read_line(s)
        if l != "READY":
            sys.exit(l)
        t0, sent, acked = time.time(), 0, 0
        while acked < len(data):
            while sent < len(data) and sent - acked < 8192:  # at most 8 KB in flight (device buffer is 16 KB)
                n = min(4096, len(data) - sent)
                s.write(data[sent:sent + n])
                sent += n
            l = read_line(s, 15)
            if l.startswith("ACK "):
                pct = int(l[4:]) * 100 // len(data)
                if pct != acked * 100 // len(data):
                    print(f"\r{pct}%", end="", flush=True)
                acked = int(l[4:])
            else:
                sys.exit("\n" + l)
        l = read_line(s, 15)
        dt = time.time() - t0
        print(f"\r{l}: {path}, {len(data) / 1048576:.1f} MB in {dt:.1f} s")
    elif op == "shot":
        cmd(s, "shot now" if "now" in args[1:] else "shot")
        hdr = read_line(s).split()
        if hdr[0] != "SHOT":
            sys.exit(" ".join(hdr))
        w, h, n = map(int, hdr[1:4])
        raw = b""
        while len(raw) < n:
            c = s.read(n - len(raw))
            if not c:
                sys.exit("screenshot cut short")
            raw += c
        png(args[0] if args else "shot.png", w, h, raw, hdr[4] if len(hdr) > 4 else "332")
    elif op in ("run", "install"):
        cmd(s, f"{op} {args[0]}")
        end = time.time() + 120
        while time.time() < end:
            try:
                l = read_line(s, 120)
            except (TimeoutError, serial.SerialException):
                break
            print(l)
            if l.startswith(("BOOT", "OK", "ERR")):
                break
    elif op == "rm":
        cmd(s, "rm " + (args[0] if args[0].startswith("/") else f"/apps/{args[0]}"))
        print(read_line(s))
    elif op == "key":
        cmd(s, "key " + " ".join(args))
        print(read_line(s))
    else:
        cmd(s, " ".join([op] + args))
        print(read_line(s, 30))


if __name__ == "__main__":
    main()
