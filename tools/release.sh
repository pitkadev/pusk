#!/usr/bin/env bash
# Builds the files of a release into dist/:
#   Pusk-<version>-full.bin    the whole flash from 0x0: bootloader, partition table, the Pusk
#                              launcher and the shop. For M5Burner, esptool or a web flasher.
#   Pusk-<version>.bin         the launcher alone, to update an installed Pusk at 0x10000
#   Pusk-Shop-<version>.bin    the shop alone: /pusk/shop.bin on the SD card
#   SHA256SUMS.txt
#
#   tools/release.sh
#
# Needs PlatformIO (pio) and python3.
set -euo pipefail
cd "$(dirname "$0")/.."
ROOT=$PWD
PIO=${PIO:-pio}
command -v "$PIO" >/dev/null || PIO=$HOME/.local/bin/pio

VERSION=$(sed -n 's/.*-DPUSK_VERSION=\\"\(.*\)\\".*/\1/p' firmware/platformio.ini)
SHOP_VERSION=$(sed -n 's/.*-DPUSK_VERSION=\\"\(.*\)\\".*/\1/p' shop/platformio.ini)
[ -n "$VERSION" ] || { echo "no PUSK_VERSION in firmware/platformio.ini" >&2; exit 1; }
[ "$VERSION" = "$SHOP_VERSION" ] || { echo "firmware $VERSION and shop $SHOP_VERSION differ" >&2; exit 1; }

(cd bootloader && "$PIO" run)
(cd firmware && "$PIO" run)
(cd shop && "$PIO" run)
BOOT=bootloader/.pio/build/cardputer/bootloader.bin
FW=firmware/.pio/build/cardputer/firmware.bin
TABLE=firmware/.pio/build/cardputer/partitions.bin
SHOP=shop/.pio/build/cardputer/firmware.bin

# The launcher and the shop must fit their partitions (app0 and Shop in firmware/partitions.csv).
size() { stat -c %s "$1" 2>/dev/null || stat -f %z "$1"; }
[ "$(size "$FW")" -le $((0xA0000)) ] || { echo "the launcher does not fit 0xA0000" >&2; exit 1; }
[ "$(size "$SHOP")" -le $((0x140000)) ] || { echo "the shop does not fit 0x140000" >&2; exit 1; }
[ "$(size "$BOOT")" -le $((0x8000)) ] || { echo "the bootloader does not fit 0x8000" >&2; exit 1; }

mkdir -p dist
rm -f dist/Pusk-*.bin dist/SHA256SUMS.txt
cp "$FW" "dist/Pusk-$VERSION.bin"
cp "$SHOP" "dist/Pusk-Shop-$VERSION.bin"
# The gaps are filled with 0xFF: nvs and otadata start empty, so the first boot opens Pusk.
"$PIO" pkg exec --package platformio/tool-esptoolpy -- esptool.py --chip esp32s3 merge_bin \
  -o "$ROOT/dist/Pusk-$VERSION-full.bin" --flash_mode keep --flash_freq keep --flash_size 8MB \
  0x0 "$ROOT/$BOOT" 0x8000 "$ROOT/$TABLE" 0x10000 "$ROOT/$FW" 0xC0000 "$ROOT/$SHOP"

python3 tools/checkimage.py "dist/Pusk-$VERSION-full.bin"
(cd dist && sha256sum "Pusk-$VERSION-full.bin" "Pusk-$VERSION.bin" "Pusk-Shop-$VERSION.bin" > SHA256SUMS.txt)
ls -la dist
