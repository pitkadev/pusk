#!/bin/bash
# Development: puts the freshly built shop onto the card and starts it.
# The Cardputer must be on USB, showing either the launcher's menu or the shop itself.
cd "$(dirname "$0")/.."
PY=${PYTHON:-python3}  # needs pyserial
if timeout 15 $PY tools/pusk.py info 2>/dev/null | grep -q "Pusk shop"; then
  # The shop is running: ask it to leave, the launcher comes up by itself.
  $PY - <<'PYEOF'
import glob
import serial
s = serial.Serial(sorted(glob.glob("/dev/ttyACM*"))[0], 115200, timeout=1)
s.write(b"quit\n")
s.flush()
s.readline()
s.close()
PYEOF
  sleep 4
fi
timeout 30 $PY tools/pusk.py info | tail -1
timeout 90 $PY tools/pusk.py put shop/.pio/build/cardputer/firmware.bin /pusk/shop.bin | tail -c 60
N=$(timeout 20 $PY tools/pusk.py ls | awk -F'\t' '$6=="/pusk/shop.bin"{print $1}')
timeout 90 $PY tools/pusk.py run "$N" | tail -2
