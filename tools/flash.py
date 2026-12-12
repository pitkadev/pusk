#!/usr/bin/env python3
"""Development: writes a freshly built Pusk launcher to a Cardputer that already runs Pusk.

  tools/flash.py [firmware.bin]     default: firmware/.pio/build/cardputer/firmware.bin

The image goes to the launcher partition at 0x10000 and nowhere else; the boot record (otadata)
is cleared, so after the reset Pusk's bootloader starts the new launcher by itself. Cached apps
and settings stay. For a first install use the full image instead (see the README).
Needs esptool (pip install esptool) or PlatformIO's copy of it.
"""
import glob
import os
import struct
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
APP_ADDR, OTADATA_ADDR, TABLE_ADDR = 0x10000, 0xE000, 0x8000


def esptool_cmd():
    try:
        import esptool  # noqa: F401
        return [sys.executable, "-m", "esptool"]
    except ImportError:
        pio = os.path.expanduser("~/.platformio/packages/tool-esptoolpy/esptool.py")
        if os.path.exists(pio):
            return [sys.executable, pio]
        sys.exit("esptool not found: pip install esptool")


def esptool(port, *args):
    # --no-stub: the stub loader does not work over this chip's USB port.
    r = subprocess.run(esptool_cmd() + ["--chip", "esp32s3", "-p", port, "--no-stub", *args], capture_output=True, text=True)
    if r.returncode:
        sys.exit(f"esptool failed:\n{r.stdout[-2000:]}\n{r.stderr[-2000:]}")


def main():
    image = sys.argv[1] if len(sys.argv) > 1 else os.path.join(HERE, "..", "firmware", ".pio", "build", "cardputer", "firmware.bin")
    data = open(image, "rb").read()
    ports = sorted(glob.glob("/dev/ttyACM*")) + sorted(glob.glob("/dev/cu.usbmodem*"))
    if not ports:
        sys.exit("Cardputer not found on USB")
    tmp = tempfile.mkdtemp()

    esptool(ports[0], "--after", "no_reset", "read_flash", hex(TABLE_ADDR), "0xC00", f"{tmp}/table.bin")
    table = open(f"{tmp}/table.bin", "rb").read()
    app0 = None
    for i in range(0, len(table), 32):
        e = table[i:i + 32]
        if e[:2] != b"\xaa\x50":
            break
        kind, sub, off, size = e[2], e[3], *struct.unpack("<II", e[4:12])
        if kind == 0 and off == APP_ADDR:
            app0 = (sub, size)
    if not app0 or app0[0] != 0x20:
        sys.exit(f"no launcher (test) partition at {APP_ADDR:#x}: install the full image first")
    if len(data) > app0[1]:
        sys.exit(f"{image} is {len(data)} bytes, the launcher partition holds {app0[1]}")

    open(f"{tmp}/otadata.bin", "wb").write(b"\xff" * 0x2000)
    esptool(ports[0], "--after", "hard_reset", "write_flash", "-fs", "8MB", hex(APP_ADDR), image, hex(OTADATA_ADDR), f"{tmp}/otadata.bin")
    print(f"wrote {len(data)} bytes to {APP_ADDR:#x}; Pusk is starting")


if __name__ == "__main__":
    main()
