# Third-party parts

| Part | Where | License |
|---|---|---|
| [ESP-IDF](https://github.com/espressif/esp-idf) bootloader | `bootloader/` builds it; `bootloader_start.c` is ESP-IDF's file with Pusk's change | Apache License 2.0 |
| [LovyanGFX](https://github.com/lovyan03/LovyanGFX) | display driver, fetched by PlatformIO | FreeBSD (BSD-2-Clause) |
| [Noto Sans](https://fonts.google.com/noto/specimen/Noto+Sans) | text, rendered into `common/fonts.h` | SIL Open Font License 1.1 |
| [Material Symbols Rounded](https://github.com/google/material-design-icons) | icons, rendered into `common/fonts.h` and `common/fonts_shop.h` | Apache License 2.0 |
| [Mozilla CA certificate list](https://wiki.mozilla.org/CA/Included_Certificates) | root certificates in `shop/src/certs.h` (made by `tools/mkcerts.py`) | Mozilla Public License 2.0 |
| [M5Cardputer](https://github.com/m5stack/M5Cardputer) | how the original Cardputer's keyboard matrix is scanned (`common/board.h`) | MIT |
| Arduino core for ESP32 / ESP-IDF | framework, fetched by PlatformIO | LGPL 2.1 / Apache 2.0 |

The shop reads the public catalog of M5Burner (`m5burner-api.m5stack.com`) and downloads firmware
from M5Stack's servers at the user's request. Nothing from that catalog is part of this
repository; each firmware belongs to its authors.

## M5Cardputer

```
SPDX-FileCopyrightText: 2025 M5Stack Technology CO LTD
SPDX-License-Identifier: MIT
```
