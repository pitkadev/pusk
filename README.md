<p align="center">
  <img src="docs/banner.png" alt="Pusk: firmware launcher and shop for M5Stack Cardputer" width="100%">
</p>

<p align="center">
  <a href="https://github.com/pitkadev/pusk/releases/latest"><img src="https://img.shields.io/github/v/release/pitkadev/pusk?style=flat-square&color=5aa9ff" alt="Latest release"></a>
  <img src="https://img.shields.io/badge/device-Cardputer%20%7C%20Cardputer%20ADV-ff9a3d?style=flat-square" alt="Cardputer and Cardputer ADV">
  <img src="https://img.shields.io/badge/shop-700%2B%20firmware-3ddc97?style=flat-square" alt="700+ firmware in the shop">
  <a href="LICENSE"><img src="https://img.shields.io/github/license/pitkadev/pusk?style=flat-square&color=b197fc" alt="MIT license"></a>
</p>

<p align="center">
  <b>Keep all your Cardputer firmware on the SD card and start any of it in a second.<br>
  Download new firmware right on the device, over Wi-Fi.</b>
</p>

---

## ✨ How it works

<img src="docs/demo.gif" alt="Pusk demo" align="right" width="360">

1. Put firmware files (`.bin`) on the SD card, or download them in the built-in **Shop**.
2. Turn the Cardputer on: Pusk shows them as a list.
3. Pick one and press **Enter**. The first time, Pusk copies it into flash (a few seconds).
4. It stays there: **next time it starts in about a second**.
5. To come back to Pusk from any firmware, **switch the power off and on**.

Pusk keeps as many apps in flash as fit (about 6.9 MB). When space runs out, it makes room by
removing the one you used least recently. Nothing is ever deleted from the SD card.

<br clear="right">

## 🎛️ Features

|  |  |
|---|---|
| ⚡ **Fast** | Cached apps start in ~1 s. Installing from SD runs at the flash chip's limit (~5 s per MB) and skips blocks that are already right |
| 🛍️ **Shop** | 700+ Cardputer firmware from the M5Burner catalog. Search as you type, sort by popular / newest / name, see versions and descriptions |
| 📶 **Easy Wi-Fi** | Pick a network, type the password once: the shop remembers up to 8 networks and connects on its own |
| 🔒 **Checked downloads** | HTTPS with certificate checks. Every image is checked (checksum and SHA-256) while it downloads |
| 📌 **Pin** | Pinned apps are never pushed out of flash |
| 💾 **USB drive** | Press **U**: the SD card shows up on your computer as a disk. Copy firmware without a card reader |
| 🔁 **Autostart** | Optionally starts your last app a few seconds after power-on |
| 🖥️ **Both Cardputers** | Cardputer ADV and the original Cardputer (v1.0 / v1.1) |
| 🎨 **Polished UI** | Smooth animations, 5 colour themes, brightness, auto-dim |

<p align="center"><img src="docs/screens.png" alt="Pusk screens" width="100%"></p>

## 🚀 Install

You need an **M5Stack Cardputer** (any model) and a **microSD card** (FAT32).

> ⚠️ Installing Pusk writes the **whole flash**: it replaces your current launcher (M5Launcher,
> Bruce…) and erases the settings that other firmware saved on the device. Firmware files on the
> SD card are not touched.

Choose whichever way suits you:

<details open>
<summary><b>M5Burner</b> (easiest)</summary>

1. Open [M5Burner](https://docs.m5stack.com/en/download) and go to the **Cardputer** section.
2. Search for **Pusk** and click **Download**, then **Burn**.

   *The M5Burner listing is waiting for M5Stack's review. Until then, use one of the other ways.*

</details>

<details>
<summary><b>Web flasher</b> (Chrome or Edge, nothing to install)</summary>

1. Download `Pusk-x.y.z-full.bin` from the [latest release](https://github.com/pitkadev/pusk/releases/latest).
2. Open [ESP Tool](https://espressif.github.io/esptool-js/), click **Connect** and pick the Cardputer.
3. Set **Flash Address** to `0x0`, choose the file and click **Program**.
4. When it's done, switch the Cardputer off and on.

</details>

<details>
<summary><b>esptool</b> (command line)</summary>

Download `Pusk-x.y.z-full.bin` from the [latest release](https://github.com/pitkadev/pusk/releases/latest) and run:

```sh
esptool.py --chip esp32s3 write_flash 0x0 Pusk-x.y.z-full.bin
```

</details>

If the Cardputer doesn't show up on USB, hold the **G0** button while you plug the cable in.

On the first start with an SD card, Pusk saves a copy of the shop to the card
(`/pusk/shop.bin`), so the shop is never lost, even after it is pushed out of flash.

## 📖 Guide

### Adding firmware

Put `.bin` files into the `apps` folder of the SD card (files in the root of the card work too).
Four ways to get them there:

- **Shop**: the last entry in the list. See below.
- **USB drive**: press **U** in Pusk. The card appears on your computer as a disk. Copy the files
  into `apps`, then eject the disk on the computer: Pusk comes back by itself.
- **A card reader**.
- **From a terminal**: `tools/pusk.py put File.bin` (see [For developers](#-for-developers)).

Both kinds of firmware file work: the app alone, and a "merged" full-flash image (Pusk finds the
app inside it). Files for other chips are not listed.

### The list

The icon on the right of each entry tells where the firmware is:

| Icon | Meaning |
|---|---|
| ⚡ green bolt | in flash: starts in ~1 s |
| 💾 grey card | only on the SD card: the first start copies it (the list shows how long that takes) |
| ⚠️ yellow triangle | only in flash: its file is no longer on the card |
| 📌 pin | pinned: never pushed out of flash |

You can take the SD card out and put it back while the list is open: Pusk notices.

### Keys

| Key | What it does |
|---|---|
| `;` `.` (↑ ↓) | select |
| `Enter` | start |
| `Tab` (or `/`, `Space`) | menu with every action for the selected firmware |
| `` ` `` (Esc) or `Del` | back |
| `P` | pin / unpin |
| `D` | unload from flash (the file on the card stays) |
| `I` | details |
| `R` | read the SD card again |
| `S` | settings |
| `U` | SD card as a USB drive |
| `H` | help |

The menu (**Tab**) also has **Load into memory** (copy now, start later) and **Delete from
card**. Dangerous actions ask first, with **Cancel** selected.

### The shop

The shop is the last entry in the list.

- **Catalog**: the public catalog of [M5Burner](https://docs.m5stack.com/en/download), M5Stack's
  flashing tool, with about 700 firmware for the Cardputer. A copy is kept on the card, so you can
  browse and search without a network. **Tab → Refresh catalog** gets the latest one.
- **Search**: just start typing. It looks in names and authors; several words work too
  (`mesh adv`). **Esc** clears the search, **Del** deletes a letter.
- **ADV only**: on a Cardputer ADV the shop shows only firmware whose description says it supports
  the ADV (most others don't understand its keyboard). **Tab → ADV only** shows everything.
- **A firmware's page** (**Enter**): author, version, date, description (scroll with ↑ ↓).
  **Enter** downloads it. Once it is on the card, **Enter** starts it, or updates it when there is
  a newer version. **Tab** has older versions and **Delete from card**.
- **Wi-Fi**: when the shop needs the network and has none, it opens the list of networks. Pick
  yours, type the password, press **Enter**. On the password screen, **Aa** (Shift) gives one capital
  letter or symbol, twice turns caps lock on; **Tab** hides or shows the password. Other networks
  and **Forget network**: **Tab → Wi-Fi**.
- **Back to Pusk**: **Esc** in the catalog.

Good to know:

- The shop is a firmware of its own (1.2 MB): Wi-Fi and HTTPS do not fit into the launcher. Like
  any app it takes room in flash; if it was pushed out, opening it takes ~6 s.
- Pusk installs only the program. If a firmware also carries a partition with its own files (some
  big ones do), the shop warns you: such firmware may not work fully under Pusk.
- Pusk only shows the catalog: the firmware in it is made by its authors, not by Pusk.

### Settings (S)

| Setting | Values |
|---|---|
| Brightness | five steps |
| Color | blue, green, orange, pink, lilac |
| Order | by name, or recently used first |
| Autostart | off, or start the last app 3 / 5 / 10 s after power-on (any key cancels) |
| Dim screen | after 30 s / 1 min / 5 min / never |

## 🛠️ Troubleshooting

| Problem | Fix |
|---|---|
| **"No SD card"** | Insert a FAT32 card. Pusk notices it within two seconds. |
| **"Flash the full image of Pusk"** | Pusk was started from another launcher. It has to be installed as the launcher itself: flash `Pusk-x.y.z-full.bin` at `0x0`. |
| **A firmware starts, but misbehaves** | Firmware that needs its own big data partition (UIFlow, for example) may not work under any launcher. Firmware that updates itself over the air may write over another cached app: Pusk notices and installs it again from the card. |
| **Bruce and MeshCore share their files** | They keep data in the common `spiffs` partition. |
| **I want my old launcher back** | Flash it with M5Burner, as usual. |

## ⚙️ How it works inside

- Pusk comes with its own **bootloader**: the ESP-IDF one with a single change
  ([`bootloader_start.c`](bootloader/bootloader_components/main/bootloader_start.c)). After a
  power-on or a wake from deep sleep it starts the Pusk partition; after any other reset it starts
  the app that the boot record (otadata) points at. Starting an app is therefore: write otadata,
  restart. Coming back is: power off and on.
- Flash layout: Pusk at `0x10000` (640 KB), apps from `0xC0000` to `0x7B0000` (6.9 MB), a shared
  `spiffs` partition at the end. Every cached app gets an `ota_N` partition of its own size;
  Pusk rewrites the partition table as it installs and removes apps, and moves apps together
  when the free space is split into pieces.
- The shop goes back to Pusk with a 20 ms deep sleep. To start a downloaded file it leaves its
  path in Pusk's settings (NVS namespace `pusk`, key `next`).

## 🧑‍💻 For developers

<details>
<summary><b>Building</b></summary>

You need [PlatformIO](https://platformio.org/).

```sh
cd firmware && pio run      # the launcher
cd shop && pio run          # the shop
cd bootloader && pio run    # the bootloader (downloads ESP-IDF the first time)
tools/release.sh            # all of it, plus the full image, into dist/
```

On a device that already runs Pusk:

```sh
tools/flash.py              # write the launcher you just built (cached apps stay)
tools/shopdev.sh            # put the shop you just built on the card and start it
```

</details>

<details>
<summary><b>The USB console</b></summary>

While its list is on screen, Pusk answers line commands on the USB serial port.
`tools/pusk.py` speaks them (needs `pyserial`):

```
tools/pusk.py ls                 firmware on the card and in flash
tools/pusk.py put X.bin          copy a file to /apps on the card
tools/pusk.py rm X.bin           delete it
tools/pusk.py run N              start entry N of ls
tools/pusk.py install N          copy entry N into flash without starting it
tools/pusk.py table              the partition table
tools/pusk.py shot out.png       a screenshot
tools/pusk.py key tab down enter press keys
```

The shop has a console too: `info`, `key`, `text`, `shot`, `nets`, `diag`, `quit`.

</details>

<details>
<summary><b>The simulator</b></summary>

`sim/` renders every screen of the launcher and the shop on a PC, without the device:

```sh
cd sim && make && ./view.py      # pictures in sim/out/
```

The shop's screens need a copy of the catalog (not kept in the repository):

```sh
curl -o burner.json https://m5burner-api.m5stack.com/api/firmware
./build/shoptool build burner.json catalog.tsv && make
```
`tools/mkdocs.py` makes the pictures of this README from the renders.

</details>

<details>
<summary><b>Project layout</b></summary>

| Path | What |
|---|---|
| `firmware/src/main.cpp` | the launcher: keys, SD card, actions, USB drive, USB console |
| `firmware/src/ui.cpp` | the launcher's screens |
| `firmware/src/store.cpp` | app images, the partition table, the flash cache |
| `shop/src/main.cpp` | the shop: Wi-Fi, HTTPS, downloads, files |
| `shop/src/shop_ui.cpp` | the shop's screens |
| `shop/src/catalog.cpp` | reads the M5Burner catalog as it streams in, search |
| `shop/src/image.h` | finds the app inside a downloaded file and checks it |
| `shop/src/certs.h` | root certificates (made by `tools/mkcerts.py`) |
| `common/` | shared by both: UI kit (`kit.cpp`), screen and keyboard of both Cardputers (`board.h`), fonts and icons (made by `tools/mkfonts.py`) |
| `bootloader/` | Pusk's bootloader |
| `sim/` | PC simulator of all screens |

</details>

## 📋 Status

Pusk is tested on the **Cardputer ADV**: installing from scratch, the bootloader, starting and
caching apps, coming back from the shop and from other firmware, the USB drive, and every screen.
Support for the **original Cardputer** uses the same keyboard driver as
[Pult](https://github.com/pitkadev/pult), following M5Stack's own, but hasn't been tested on that
hardware yet. If something doesn't work, please
[open an issue](https://github.com/pitkadev/pusk/issues).

## 📄 License

[MIT](LICENSE) © Pitkadev OÜ. Third-party parts are listed in [THIRD_PARTY.md](THIRD_PARTY.md).
Pusk is not affiliated with M5Stack. The shop reads M5Stack's public M5Burner catalog and
downloads firmware from M5Stack's servers; each firmware belongs to its authors.

<p align="center">
  <sub>Made with ☕ in Tallinn by <a href="https://pitkadev.ee">PitkaDev</a></sub><br>
  <sub><i>Pusk</i> means "start" in Russian, like the Start button.</sub>
</p>
