#!/usr/bin/env python3
"""Checks a full Pusk image: the partition table is valid, the launcher sits in the "test"
partition, every app partition holds an ESP32-S3 app image that fits it, otadata is empty.

  tools/checkimage.py dist/Pusk-X-full.bin
"""
import hashlib
import struct
import sys

img = open(sys.argv[1], "rb").read()
ok = True


def fail(msg):
    global ok
    ok = False
    print("FAIL", msg)


if img[0] != 0xE9:
    fail("no bootloader at 0x0")
table = img[0x8000:0x8C00]
parts = []
for i in range(0, len(table), 32):
    e = table[i:i + 32]
    if e[:2] == b"\xaa\x50":
        parts.append((e[2], e[3], *struct.unpack("<II", e[4:12]), e[12:28].rstrip(b"\0").decode()))
    elif e[:2] == b"\xeb\xeb":
        if hashlib.md5(table[:i]).digest() != e[16:32]:
            fail("partition table MD5")
        break
    else:
        fail("partition table has no MD5 entry")
        break

for kind, sub, off, size, label in parts:
    print(f"{label:10} {kind}/{sub:02x} {off:#08x} {size:#08x}")
    if kind != 0:
        continue
    head = img[off:off + 24]
    if len(head) < 24 or head[0] != 0xE9:
        fail(f"{label}: no app image")
        continue
    if struct.unpack("<H", head[12:14])[0] != 9:
        fail(f"{label}: not for ESP32-S3")
    # walk the segments to the end of the image
    p, n = off + 24, head[1]
    for _ in range(n):
        p += 8 + struct.unpack("<I", img[p + 4:p + 8])[0]
    end = ((p - off + 16) & ~15) + (32 if head[23] == 1 else 0)
    if end > size:
        fail(f"{label}: image of {end} bytes does not fit {size}")
    print(f"           app image {end} bytes")
if not any(k == 0 and s == 0x20 and o == 0x10000 for k, s, o, *_ in parts):
    fail("no launcher (test partition) at 0x10000")
if img[0xE000:0x10000].strip(b"\xff"):
    fail("otadata is not empty")
print("OK" if ok else "BROKEN")
sys.exit(0 if ok else 1)
