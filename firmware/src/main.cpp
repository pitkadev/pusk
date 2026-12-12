// Pusk: firmware launcher for the M5Stack Cardputer and Cardputer ADV.
//
// Firmware files (.bin) live on the SD card, in /apps or in the root. Picking one copies it into
// the flash cache and boots it; recently used firmware stays cached, so it starts at once next
// time. The device's bootloader runs Pusk after power-on, so switching the power off and on
// always comes back here.
//
// This file is the device side: screen, keyboard, SD card, what the keys do, the USB console.
// What the screens look like is in ui.cpp, the flash cache in store.cpp.
#include <Arduino.h>
#include <Preferences.h>
#include <SD.h>
#include <SPI.h>
#include <USB.h>
#include <USBMSC.h>
#include <esp_flash.h>
#include <esp_ota_ops.h>
#include <esp_sleep.h>
#include <soc/rtc_cntl_struct.h>
#include <soc/usb_serial_jtag_struct.h>

#include <algorithm>

#include "board.h"
#include "store.h"
#include "ui.h"

static const char *FW_VERSION = PUSK_VERSION;
static const int BAT_PIN = 10;
// The shop (shop/ in the sources) is a firmware of its own that downloads other firmware over
// Wi-Fi. It lives apart from /apps and is listed last, under its own name.
static const char *SHOP_PATH = "/pusk/shop.bin";
static const char *SHOP_NAME = "Shop";  // also the label of its partition in the cache

// ---------------------------------------------------------------- state

struct Entry {
  String name;
  int sd = -1;    // index in apps, -1: the firmware is only in flash
  int part = -1;  // index in L.pool, -1: not cached
  bool shop = false;
};

static LGFX lcd;
static LGFX_Sprite canvas(&lcd);
static Keyboard kbd;
static Preferences prefs;
static SPIClass sdSPI(FSPI);

static bool sdOk = false;
static Layout L;
static String layoutErr;
static std::vector<SdApp> apps;
static int shopApp = -1;  // index of the shop in apps
static String bootSel;    // the entry to select after start, if not the last launched one
static std::vector<Entry> entries;  // the list on the screen; S.apps is its picture
static std::vector<String> lru, pins;
static ui::State S;
static bool dirty = true, moving = false, dimmed = false;
static uint32_t lastKey = 0, lastBat = 0, lastSdPoll = 0, sdHoldUntil = 0, frameMs = 0;
static int sdFails = 0;
static String injected;  // keys sent over USB (key command), not handled yet

// Milliseconds since the moment t. A moment noted later than "now" was read (a console command
// does that) counts as 0, not as 49 days.
static uint32_t since(uint32_t t) {
  int32_t d = (int32_t)(millis() - t);
  return d > 0 ? d : 0;
}

// ---------------------------------------------------------------- lists and settings in NVS

static std::vector<String> splitLines(const String &s) {
  std::vector<String> v;
  int a = 0;
  while (a < (int)s.length()) {
    int b = s.indexOf('\n', a);
    if (b < 0) b = s.length();
    if (b > a) v.push_back(s.substring(a, b));
    a = b + 1;
  }
  return v;
}

static String joinLines(const std::vector<String> &v) {
  String s;
  for (auto &x : v) s += x + "\n";
  return s;
}

static void loadPrefs() {
  lru = splitLines(prefs.getString("lru", ""));
  if (prefs.isKey("pins"))
    pins = splitLines(prefs.getString("pins", ""));
  else
    pins = {};
  ui::Settings d;
  S.set.brightness = std::min<uint8_t>(4, prefs.getUChar("bright", d.brightness));
  S.set.accent = prefs.getUChar("accent", d.accent);
  S.set.sort = prefs.getUChar("sort", d.sort) ? 1 : 0;
  S.set.autostart = prefs.getUChar("auto", d.autostart) & 3;
  S.set.sleep = prefs.getUChar("sleep", d.sleep) & 3;
}

static void saveSettings() {
  prefs.putUChar("bright", S.set.brightness);
  prefs.putUChar("accent", S.set.accent);
  prefs.putUChar("sort", S.set.sort);
  prefs.putUChar("auto", S.set.autostart);
  prefs.putUChar("sleep", S.set.sleep);
}

static void touchLru(const String &label) {
  lru.erase(std::remove(lru.begin(), lru.end(), label), lru.end());
  lru.insert(lru.begin(), label);
  if (lru.size() > 32) lru.resize(32);
  prefs.putString("lru", joinLines(lru));
}

static bool isPinned(const String &label) { return std::find(pins.begin(), pins.end(), label) != pins.end(); }

static void togglePin(const String &label) {
  if (isPinned(label))
    pins.erase(std::remove(pins.begin(), pins.end(), label), pins.end());
  else
    pins.push_back(label);
  prefs.putString("pins", joinLines(pins));
}

// Larger = used more recently, 0 = never.
static int recencyOfLabel(const String &label) {
  for (size_t i = 0; i < lru.size(); i++)
    if (lru[i] == label) return lru.size() - i;
  return 0;
}

static int recencyOf(const Part &p) { return recencyOfLabel(p.label); }

static String shown(const Entry &e) { return e.shop ? String("Shop") : e.name; }

static String entryLabel(const Entry &e) { return e.part >= 0 ? String(L.pool[e.part].label) : makeLabel(e.name); }

// ---------------------------------------------------------------- SD and the list

static bool mountSd(bool patient) {
  // On the ADV the Cap LoRa-1262 shares SCK/MISO/MOSI (40/39/14) with the card: with its chip
  // select (GPIO5) floating the SX1262 answers too and the card never mounts. Keep the radio
  // deselected. (On the original Cardputer GPIO5 is a keyboard line: leave it alone.)
  if (kbd.isAdv()) {
    pinMode(5, OUTPUT);
    digitalWrite(5, HIGH);
  }
  sdSPI.begin(40, 39, 14, 12);
  sdOk = SD.begin(12, sdSPI, 40000000);
  if (!sdOk && patient) sdOk = SD.begin(12, sdSPI, 20000000) || SD.begin(12, sdSPI, 4000000);
  if (sdOk && !SD.exists("/apps")) SD.mkdir("/apps");
  if (sdOk && !SD.exists("/pusk")) SD.mkdir("/pusk");
  sdFails = 0;
  return sdOk;
}

static bool hasBinExt(const String &n) {
  String l = n;
  l.toLowerCase();
  return l.endsWith(".bin") && !n.startsWith(".");
}

static void scanDir(const char *dir) {
  File d = SD.open(dir);
  if (!d || !d.isDirectory()) return;
  std::vector<String> paths;
  for (File f = d.openNextFile(); f; f = d.openNextFile()) {
    if (!f.isDirectory() && hasBinExt(f.name())) paths.push_back(f.path());
    f.close();
  }
  d.close();
  for (auto &p : paths) {
    SdApp a;
    if (probeSdFile(SD, p, a)) apps.push_back(a);
  }
}

// A version string worth showing: the default ones only name the SDK the firmware was built with.
static std::string niceVersion(const ImgInfo &img) {
  const char *v = img.version;
  if (v[0] == 'v' || v[0] == 'V') v++;
  return isdigit((unsigned char)v[0]) ? std::string(img.version) : std::string();
}

static ui::App picture(const Entry &e) {
  ui::App a;
  const ImgInfo &img = e.sd >= 0 ? apps[e.sd].img : L.pool[e.part].img;
  a.name = e.name.c_str();
  a.version = niceVersion(img);
  a.size = img.len;
  a.onSd = e.sd >= 0;
  if (a.onSd) a.path = apps[e.sd].path.c_str();
  a.cached = e.part >= 0;
  if (a.cached) a.flashOff = L.pool[e.part].off;
  a.pinned = isPinned(entryLabel(e));
  a.shop = e.shop;
  return a;
}

// Rebuilds the list from apps (SD) and L.pool (flash), keeping the selection on the same app.
static void rebuild() {
  String keep = (S.sel >= 0 && S.sel < (int)entries.size()) ? entries[S.sel].name
                : bootSel.length() ? bootSel : prefs.getString("last", "");
  int oldSel = S.sel;
  entries.clear();
  std::vector<bool> matched(L.pool.size(), false);
  for (size_t i = 0; i < apps.size(); i++) {
    Entry e;
    e.name = apps[i].name;
    e.sd = i;
    e.shop = (int)i == shopApp;
    for (size_t j = 0; j < L.pool.size(); j++)
      if (sameImage(apps[i].img, L.pool[j].img)) {
        if (e.part < 0) e.part = j;
        matched[j] = true;
      }
    entries.push_back(e);
  }
  for (size_t j = 0; j < L.pool.size(); j++)
    if (!matched[j]) {
      Entry e;
      e.name = L.pool[j].label;
      e.part = j;
      e.shop = e.name == SHOP_NAME;
      if (e.shop && shopApp >= 0) continue;  // an older copy of the shop: the next start replaces it
      entries.push_back(e);
    }
  bool byUse = S.set.sort == 1;
  std::sort(entries.begin(), entries.end(), [byUse](const Entry &a, const Entry &b) {
    if (a.shop != b.shop) return b.shop;  // the shop closes the list
    if (byUse) {
      int ra = recencyOfLabel(entryLabel(a)), rb = recencyOfLabel(entryLabel(b));
      if (ra != rb) return ra > rb;
    } else if (sdOk && (a.sd < 0) != (b.sd < 0)) {
      return a.sd >= 0;  // firmware missing from the card goes last
    }
    return strcasecmp(a.name.c_str(), b.name.c_str()) < 0;
  });

  // If the selected app is gone, the selection stays where it was in the list.
  S.sel = std::max(0, std::min((int)entries.size() - 1, oldSel));
  S.apps.clear();
  for (size_t i = 0; i < entries.size(); i++) {
    if (entries[i].name == keep) S.sel = i;
    S.apps.push_back(picture(entries[i]));
  }
  S.sdOk = sdOk;
  S.layoutOk = L.ok;
  S.layoutErr = layoutErr.c_str();
  S.cacheUsed = L.ok ? L.used() : 0;
  S.cacheTotal = L.ok ? L.total() : 0;
  dirty = true;
}

static void rescan() {
  apps.clear();
  shopApp = -1;
  if (sdOk) {
    scanDir("/apps");
    scanDir("/");
    SdApp shop;
    if (probeSdFile(SD, SHOP_PATH, shop)) {
      shop.name = SHOP_NAME;
      apps.push_back(shop);
      shopApp = apps.size() - 1;
    }
  }
  rebuild();
}

// Pusk owns the flash only as the launcher: from the "test" partition at 0x10000, where its full
// image puts it. Started from a slot of another launcher, it would rewrite that launcher's
// partition table under its own feet, so then it only shows how to install it.
static bool isLauncher() {
  const esp_partition_t *p = esp_ota_get_running_partition();
  return p && p->subtype == ESP_PARTITION_SUBTYPE_APP_TEST;
}

static void reloadLayout() {
  if (!isLauncher()) {
    L = Layout();
    layoutErr = "Flash the full image of Pusk (Pusk-" PUSK_VERSION "-full.bin at 0x0)";
    return;
  }
  if (!loadLayout(L, layoutErr)) return;
  if (normalizeLayout(L)) {
    String e;
    if (!saveLayout(L, layoutErr) || !clearBoot(L, e)) L.ok = false;
  }
}

static void saveShopToSd();

// Notices the card being put in or taken out while the menu is idle.
static void pollSd(uint32_t now) {
  if (since(lastSdPoll) < 2000 || (int32_t)(sdHoldUntil - now) > 0) return;
  lastSdPoll = now;
  if (!sdOk) {
    if (mountSd(false)) {
      rescan();
      saveShopToSd();
      ui::toast(S, ui::IC_SD, "SD card inserted", now);
    }
    return;
  }
  static uint8_t sector[512];
  if (SD.readRAW(sector, 0)) {
    sdFails = 0;
  } else if (++sdFails >= 2) {
    SD.end();
    sdOk = false;
    rescan();
    ui::toast(S, ui::IC_NO_SD, "SD card removed", now);
  }
}

// ---------------------------------------------------------------- screen

static void show() {
  uint32_t t = millis();
  moving = ui::draw(S, t);
  canvas.pushSprite(0, 0);
  frameMs = millis() - t;
  dirty = false;
}

static void applyBacklight() { lcd.setBrightness(dimmed ? std::max(4, ui::backlight(S.set) / 10) : ui::backlight(S.set)); }

static void showMsg(const String &title, const String &body, ui::Tone tone = ui::T_ERROR) {
  S.dlg = ui::Dialog();
  S.dlg.icon = tone == ui::T_ERROR ? ui::IC_ERROR : tone == ui::T_WARN ? ui::IC_WARN : ui::IC_INFO;
  S.dlg.tone = tone;
  S.dlg.title = title.c_str();
  S.dlg.body = body.c_str();
  S.dlg.yes = "OK";
  S.screen = ui::DIALOG;
  dirty = true;
}

static void ask(char icon, ui::Tone tone, const String &title, const String &body, const char *yes, ui::Action action,
                bool focusYes) {
  S.dlg = ui::Dialog();
  S.dlg.icon = icon;
  S.dlg.tone = tone;
  S.dlg.title = title.c_str();
  S.dlg.body = body.c_str();
  S.dlg.yes = yes;
  S.dlg.no = "Cancel";
  S.dlg.focusYes = focusYes;
  S.dlg.action = action;
  S.screen = ui::DIALOG;
  dirty = true;
}

static uint32_t progT0 = 0, progLast = 0;
static int progIdx = -1;

static void drawProgress(const char *stage, uint32_t done, uint32_t total) {
  uint32_t now = millis();
  if (done < total && now - progLast < 100) return;
  progLast = now;
  if (progIdx < 0 || progIdx >= (int)S.apps.size()) return;
  ui::drawProgress(S, S.apps[progIdx], stage, done, total, now - progT0);
  canvas.pushSprite(0, 0);
}

// ---------------------------------------------------------------- actions

static void bootSlot(int slot, int idx) {
  String err, name = entries[idx].name;
  touchLru(L.pool[slot].label);
  // The shop comes back here by itself: it is not "the last app" that autostart would repeat,
  // but the selection returns to it.
  prefs.putString(entries[idx].shop ? "sel" : "last", name);
  ui::drawLaunch(S, S.apps[idx]);
  canvas.pushSprite(0, 0);
  Serial.printf("BOOT %s slot %d at 0x%06X\n", name.c_str(), slot, (unsigned)L.pool[slot].off);
  if (!setBootSlot(L, slot, err)) return showMsg("Could not start", err);
  Serial.flush();
  delay(150);
  esp_restart();
}

// Starts entry idx, copying it into flash first if it is not there. With boot = false it only
// copies.
static void launch(int idx, bool boot = true) {
  if (!L.ok || idx < 0 || idx >= (int)entries.size()) return;
  S.screen = ui::LIST;
  S.autoMs = 0;
  Entry e = entries[idx];
  if (e.part >= 0) {
    if (boot) bootSlot(e.part, idx);
    return;
  }

  const SdApp a = apps[e.sd];
  String label = makeLabel(a.name);
  auto pinned = [](const Part &q) { return isPinned(q.label); };
  Plan p = makePlan(L, a.img.len, label, recencyOf, pinned);
  progIdx = idx;
  progT0 = millis();
  progLast = 0;
  String err;
  InstallStats st;

  // Something would be pushed out of the cache: if the free space is only split into holes,
  // move the cached apps together instead.
  uint32_t freeBytes = L.total() - L.used();
  bool evicts = false;
  for (int v : p.victims)
    if (label != L.pool[v].label) evicts = true;
  for (auto &q : L.pool)
    if (label == q.label) freeBytes += q.size;
  if ((!p.ok || evicts) && freeBytes >= align64k(a.img.len) && compactCost(L) > 0) {
    bool ok = compactPool(L, drawProgress, err, st);
    Serial.printf("COMPACT %s in %u ms (erased %u, skipped %u blocks)\n", ok ? "ok" : err.c_str(), (unsigned)st.ms,
                  (unsigned)st.blocksErased, (unsigned)st.blocksSkipped);
    if (!ok) {
      reloadLayout();
      rebuild();
      return showMsg("Could not compact", err);
    }
    p = makePlan(L, a.img.len, label, recencyOf, pinned);
    progT0 = millis();
  }
  if (!p.ok) return showMsg("Does not fit", p.err + ". Unpin something or remove it from memory.");
  for (int v : p.victims) Serial.printf("EVICT %s\n", L.pool[v].label);

  int slot = -1;
  bool ok = installApp(L, SD, a, p, label, drawProgress, err, slot, st);
  if (!ok) {
    reloadLayout();
    rebuild();
    return showMsg("Could not install", err);
  }
  Serial.printf("INSTALLED %s %u bytes in %u ms (read %u, erase %u, write %u, verify %u; erased %u, skipped %u blocks)\n",
                a.name.c_str(), (unsigned)a.img.len, (unsigned)st.ms, (unsigned)st.readMs, (unsigned)st.eraseMs,
                (unsigned)st.writeMs, (unsigned)st.verifyMs, (unsigned)st.blocksErased, (unsigned)st.blocksSkipped);
  prefs.putUInt("lastMs", st.ms);
  rebuild();  // the pool changed: idx may point elsewhere now
  for (size_t i = 0; i < entries.size(); i++)
    if (entries[i].name == a.name) S.sel = idx = i;
  if (boot && entries[idx].part >= 0) return bootSlot(entries[idx].part, idx);
  ui::toast(S, ui::IC_CHECK, "Loaded into memory", millis());
  lastKey = millis();
}

static void uncache(int idx) {
  if (idx < 0 || idx >= (int)entries.size() || entries[idx].part < 0) return;
  String err, label = L.pool[entries[idx].part].label;
  L.pool.erase(L.pool.begin() + entries[idx].part);
  if (!saveLayout(L, err) || !clearBoot(L, err)) {
    reloadLayout();
    rebuild();
    return showMsg("Error", err);
  }
  lru.erase(std::remove(lru.begin(), lru.end(), label), lru.end());
  prefs.putString("lru", joinLines(lru));
  rebuild();
  ui::toast(S, ui::IC_CHECK, "Unloaded from memory", millis());
}

static void deleteFile(int idx) {
  if (idx < 0 || idx >= (int)entries.size() || entries[idx].sd < 0) return;
  String path = apps[entries[idx].sd].path;
  if (!SD.remove(path)) return showMsg("Could not delete", "The file " + path + " cannot be deleted from the card.");
  rescan();
  ui::toast(S, ui::IC_CHECK, "Deleted from the card", millis());
}

static void pinSelected() {
  if (S.sel < 0 || S.sel >= (int)entries.size()) return;
  togglePin(entryLabel(entries[S.sel]));
  S.apps[S.sel].pinned = isPinned(entryLabel(entries[S.sel]));
  ui::toast(S, S.apps[S.sel].pinned ? ui::IC_PIN : ui::IC_UNPIN, S.apps[S.sel].pinned ? "Pinned in memory" : "Unpinned",
            millis());
}

// The full image brings the shop already in flash. A copy on the card keeps it around after it
// is pushed out of memory, so it is made once, on the first start with a card.
static void saveShopToSd() {
  if (!sdOk || !L.ok || shopApp >= 0) return;
  int idx = -1;
  for (size_t i = 0; i < entries.size(); i++)
    if (entries[i].shop && entries[i].part >= 0 && L.pool[entries[i].part].img.ok) idx = i;
  if (idx < 0) return;
  const Part &p = L.pool[entries[idx].part];
  String tmp = String(SHOP_PATH) + ".part";
  SD.remove(tmp);
  File f = SD.open(tmp, FILE_WRITE);
  if (!f) return;
  static uint8_t buf[4096];
  progIdx = idx;
  progT0 = millis();
  progLast = 0;
  bool ok = true;
  for (uint32_t o = 0; o < p.img.len && ok; o += sizeof buf) {
    drawProgress("Saving to the SD card", o, p.img.len);
    uint32_t n = std::min<uint32_t>(sizeof buf, p.img.len - o);
    ok = esp_flash_read(NULL, buf, p.off + o, n) == ESP_OK && f.write(buf, n) == n;
  }
  f.close();
  if (ok) {
    SD.remove(SHOP_PATH);
    ok = SD.rename(tmp, SHOP_PATH);
  }
  if (!ok) SD.remove(tmp);
  Serial.printf("SHOP to SD: %s\n", ok ? "ok" : "failed");
  rescan();
}

// ---------------------------------------------------------------- the SD card as a USB drive
//
// The computer gets the card's sectors directly; Pusk does not touch the file system
// meanwhile, and restarts afterwards to read the card afresh. The USB port turns from the
// serial console into a disk, so the PC tool cannot talk to Pusk in this mode.

// The chip has two USB controllers behind one port: the serial console and the one a program
// drives itself (the drive mode below, or an app that acts as a keyboard). Which of them has the
// port is remembered through every restart except a power-on, so after the drive mode, or after
// such an app, the console would stay cut off. This hands the port back to the console.
static void usbToSerial() {
  if (!(RTCCNTL.usb_conf.sw_hw_usb_phy_sel && RTCCNTL.usb_conf.sw_usb_phy_sel)) return;
  // The same steps as usb_phy_ll_int_jtag_enable() of the SDK, whose header does not compile as C++.
  USB_SERIAL_JTAG.conf0.phy_sel = 0;
  USB_SERIAL_JTAG.conf0.pad_pull_override = 0;
  USB_SERIAL_JTAG.conf0.dp_pullup = 1;
  USB_SERIAL_JTAG.conf0.usb_pad_enable = 1;
  RTCCNTL.usb_conf.sw_hw_usb_phy_sel = 1;
  RTCCNTL.usb_conf.sw_usb_phy_sel = 0;
}

static USBMSC usbDisk;
static volatile bool usbEjected = false;
static volatile uint32_t usbWrittenKb = 0, usbLastIo = 0;

static int32_t usbRead(uint32_t lba, uint32_t offset, void *buf, uint32_t size) {
  for (uint32_t i = 0; i < size / 512; i++)
    if (!SD.readRAW((uint8_t *)buf + i * 512, lba + i)) return -1;
  usbLastIo = millis();
  return size;
}

static int32_t usbWrite(uint32_t lba, uint32_t offset, uint8_t *buf, uint32_t size) {
  for (uint32_t i = 0; i < size / 512; i++)
    if (!SD.writeRAW(buf + i * 512, lba + i)) return -1;
  usbWrittenKb += size / 1024;
  usbLastIo = millis();
  return size;
}

// "Eject" and "safely remove" on the computer both end with a stop command.
static bool usbStartStop(uint8_t power, bool start, bool eject) {
  if (!start) usbEjected = true;
  return true;
}

// limitMs > 0 ends the mode by itself (for tests over the console).
static void usbDrive(uint32_t limitMs) {
  if (!sdOk) {
    ui::toast(S, ui::IC_NO_SD, "No SD card", millis());
    return;
  }
  ui::drawUsb(S, 0, false, ui::USB_ON);
  canvas.pushSprite(0, 0);
  Serial.flush();
  usbDisk.vendorID("Pusk");
  usbDisk.productID("Cardputer SD");
  usbDisk.productRevision(PUSK_VERSION);
  usbDisk.onRead(usbRead);
  usbDisk.onWrite(usbWrite);
  usbDisk.onStartStop(usbStartStop);
  usbDisk.mediaPresent(true);
  usbDisk.begin(SD.numSectors(), 512);
  USB.productName("Pusk");
  USB.begin();

  uint32_t t0 = millis(), shown = 0, asked = 0;
  uint8_t k;
  for (;;) {
    bool quit = kbd.poll(k) && (k == KEY_ESC || k == KEY_ENTER || k == KEY_BACKSPACE);
    // Leaving in the middle of a write would cut the file short: wait for the computer to finish.
    bool busy = usbLastIo && millis() - usbLastIo < 1500;
    if (quit && !busy && usbWrittenKb && !asked) {
      // Written but not ejected: the computer may still hold a part of the files. Ask once more.
      asked = millis();
      quit = false;
      shown = 0;
    }
    if (asked && millis() - asked > 6000) asked = 0;
    if (limitMs && millis() - t0 > limitMs) quit = true;
    if (usbEjected || (quit && !busy)) break;
    if (millis() - shown > 250) {
      shown = millis();
      ui::drawUsb(S, usbWrittenKb, busy, asked ? ui::USB_ASK : ui::USB_ON);
      canvas.pushSprite(0, 0);
    }
    delay(10);
  }
  usbDisk.mediaPresent(false);
  ui::drawUsb(S, usbWrittenKb, false, ui::USB_LEAVING);
  canvas.pushSprite(0, 0);
  delay(400);
  esp_sleep_enable_timer_wakeup(20000);  // the bootloader starts Pusk again after this short sleep
  esp_deep_sleep_start();
}

static void doRescan() {
  if (!sdOk) mountSd(true);
  if (!L.ok) reloadLayout();
  rescan();
  ui::toast(S, sdOk ? ui::IC_REFRESH : ui::IC_NO_SD, sdOk ? "List refreshed" : "No SD card", millis());
}

static void doAction(ui::Action a) {
  bool has = S.sel >= 0 && S.sel < (int)entries.size();
  S.screen = ui::LIST;
  switch (a) {
    case ui::A_RUN:
      launch(S.sel);
      break;
    case ui::A_CACHE:
      launch(S.sel, false);
      break;
    case ui::A_PIN:
      pinSelected();
      break;
    case ui::A_UNCACHE:
      if (!has || entries[S.sel].part < 0) {
        ui::toast(S, ui::IC_INFO, "Not in memory", millis());
      } else if (entries[S.sel].sd >= 0) {
        ask(ui::IC_REMOVE, ui::T_ACCENT, "Unload it?",
            shown(entries[S.sel]) + " stays on the card and can be started again.", "Unload", ui::A_UNCACHE, true);
      } else {
        ask(ui::IC_WARN, ui::T_ERROR, "Unload for good?",
            shown(entries[S.sel]) + " is not on the card: the app will be gone for good.", "Unload", ui::A_UNCACHE, false);
      }
      break;
    case ui::A_DELETE:
      if (!has || entries[S.sel].sd < 0) {
        ui::toast(S, ui::IC_INFO, "This file is not on the card", millis());
      } else {
        String body = "The file " + apps[entries[S.sel].sd].path + " will be deleted from the SD card";
        body += entries[S.sel].part >= 0 ? ". The app stays in memory." : " for good.";
        ask(ui::IC_DELETE, ui::T_ERROR, "Delete the file?", body, "Delete", ui::A_DELETE, false);
      }
      break;
    case ui::A_INFO:
      if (has) S.screen = ui::INFO;
      break;
    case ui::A_RESCAN:
      doRescan();
      break;
    case ui::A_SETTINGS:
      S.screen = ui::SETTINGS;
      S.setSel = 0;
      ui::snap();
      break;
    case ui::A_HELP:
      S.screen = ui::HELP;
      break;
    case ui::A_USB:
      usbDrive(0);
      break;
    default:
      break;
  }
}

// ---------------------------------------------------------------- keys

static void handleKey(uint8_t k) {
  char c = tolower(k);
  bool back = k == KEY_ESC || k == KEY_BACKSPACE || k == KEY_LEFT;
  dirty = true;
  switch (S.screen) {
    case ui::LIST: {
      int n = entries.size();
      if (k == KEY_TAB || k == KEY_RIGHT || k == ' ' || c == 'm') {
        S.menu = ui::appMenu(S);
        S.menuSel = 0;
        S.screen = ui::MENU;
      } else if (c == 'r') {
        doRescan();
      } else if (c == 's') {
        doAction(ui::A_SETTINGS);
      } else if (c == 'h') {
        doAction(ui::A_HELP);
      } else if (c == 'u') {
        doAction(ui::A_USB);
      } else if (n && L.ok) {
        if (k == KEY_UP) S.sel = (S.sel - 1 + n) % n;
        if (k == KEY_DOWN) S.sel = (S.sel + 1) % n;
        if (k == KEY_ENTER) launch(S.sel);
        if (c == 'i') doAction(ui::A_INFO);
        if (c == 'p') doAction(ui::A_PIN);
        if (c == 'd') doAction(ui::A_UNCACHE);
      }
      break;
    }
    case ui::MENU: {
      int n = S.menu.size();
      if (k == KEY_UP) S.menuSel = (S.menuSel - 1 + n) % n;
      if (k == KEY_DOWN) S.menuSel = (S.menuSel + 1) % n;
      if (back || k == KEY_TAB) S.screen = ui::LIST;
      if (k == KEY_ENTER && n) doAction((ui::Action)S.menu[S.menuSel].action);
      break;
    }
    case ui::DIALOG: {
      bool two = !S.dlg.no.empty();
      if (two && (k == KEY_LEFT || k == KEY_RIGHT || k == KEY_TAB)) {
        S.dlg.focusYes = !S.dlg.focusYes;
      } else if (k == KEY_ENTER) {
        bool yes = !two || S.dlg.focusYes;
        int a = S.dlg.action;
        S.screen = ui::LIST;
        if (yes && a == ui::A_UNCACHE) uncache(S.sel);
        if (yes && a == ui::A_DELETE) deleteFile(S.sel);
      } else if (k == KEY_ESC || k == KEY_BACKSPACE) {
        S.screen = ui::LIST;
      }
      break;
    }
    case ui::SETTINGS:
      if (k == KEY_UP) S.setSel = (S.setSel - 1 + ui::SET_COUNT) % ui::SET_COUNT;
      if (k == KEY_DOWN) S.setSel = (S.setSel + 1) % ui::SET_COUNT;
      if (k == KEY_LEFT || k == KEY_RIGHT || k == KEY_ENTER) {
        uint8_t sort = S.set.sort;
        ui::settingStep(S.setSel, S.set, k == KEY_LEFT ? -1 : 1);
        saveSettings();
        applyBacklight();
        if (S.set.sort != sort) rebuild();
      }
      if (k == KEY_ESC || k == KEY_BACKSPACE) S.screen = ui::LIST;
      break;
    case ui::INFO:
    case ui::HELP:
      S.screen = ui::LIST;
      break;
  }
}

// A key went down: typed on the keyboard, or sent over USB (key command).
static void press(uint8_t code, bool typed) {
  lastKey = millis();
  bool wake = dimmed;
  if (dimmed) {
    dimmed = false;
    applyBacklight();
  }
  if (wake && typed) {
    // The key that lights the screen up does nothing else.
  } else if (S.autoMs) {
    S.autoMs = 0;  // any key stops the countdown
    dirty = true;
  } else {
    handleKey(code);
  }
}

static bool pressInjected() {
  if (!injected.length()) return false;
  uint8_t code = injected[0];
  injected.remove(0, 1);
  press(code, false);
  return true;
}

// ---------------------------------------------------------------- USB console
//
// Line commands for the PC tool (tools/pusk.py): ls, table, run <n>, install <n>, pin <n>,
// uncache <n>, put <path> <size>, rm <path>, sel <n>, key <keys>, shot, menu, info, rescan, and for tests
// auto (start the autostart countdown), sdoff (act as if the card was taken out) and demo (show
// the progress or the launch screen).

static String line;

static void cmdPut(const String &path, uint32_t size) {
  int slash = path.lastIndexOf('/');
  if (slash > 0 && !SD.exists(path.substring(0, slash))) SD.mkdir(path.substring(0, slash));
  String tmp = path + ".part";
  SD.remove(tmp);
  File f = SD.open(tmp, FILE_WRITE);
  if (!f) {
    Serial.println("ERR cannot create file");
    return;
  }
  static uint8_t buf[4096];
  Serial.println("READY");
  uint32_t got = 0, chunk = 0, last = millis();
  bool ok = true;
  while (got < size) {
    int a = Serial.available();
    if (a <= 0) {
      if (millis() - last > 5000) {
        ok = false;
        break;
      }
      delay(1);
      continue;
    }
    last = millis();
    int n = Serial.read(buf, std::min<uint32_t>(std::min<int>(a, sizeof buf), size - got));
    if (n <= 0) continue;
    if (f.write(buf, n) != (size_t)n) {
      ok = false;
      break;
    }
    got += n;
    chunk += n;
    if (chunk >= 4096 || got == size) {
      chunk = 0;
      Serial.printf("ACK %u\n", (unsigned)got);
    }
  }
  f.close();
  if (!ok) {
    SD.remove(tmp);
    Serial.println("ERR transfer failed");
    return;
  }
  SD.remove(path);
  if (!SD.rename(tmp, path)) {
    Serial.println("ERR rename failed");
    return;
  }
  Serial.printf("OK %u\n", (unsigned)got);
  rescan();
}

static void cmdLs() {
  for (size_t i = 0; i < entries.size(); i++) {
    const Entry &e = entries[i];
    const char *st = e.part >= 0 ? (e.sd >= 0 ? "cached" : "flash-only") : "sd";
    uint32_t len = e.sd >= 0 ? apps[e.sd].img.len : L.pool[e.part].img.len;
    Serial.printf("%u\t%s\t%s\t%u\t%s\t%s\n", (unsigned)i, e.name.c_str(), st, (unsigned)len,
                  isPinned(entryLabel(e)) ? "pinned" : "-", e.sd >= 0 ? apps[e.sd].path.c_str() : "");
  }
  Serial.println("END");
}

static void cmdTable() {
  for (auto &p : L.fixed)
    Serial.printf("fixed\t%s\t%u/%02x\t0x%06X\t0x%06X\n", p.label, p.type, p.sub, (unsigned)p.off, (unsigned)p.size);
  for (auto &p : L.pool)
    Serial.printf("pool\t%s\tota_%d\t0x%06X\t0x%06X\t%s\t%u\n", p.label, p.sub - 0x10, (unsigned)p.off,
                  (unsigned)p.size, p.img.ok ? p.img.version : "BROKEN", (unsigned)p.img.len);
  Serial.printf("range\t0x%06X\t0x%06X\tused %u\n", (unsigned)L.poolStart, (unsigned)L.poolEnd, (unsigned)L.used());
  Serial.println("END");
}

static void cmdKey(const String &args) {
  int p = 0;
  while (p < (int)args.length()) {
    int sp = args.indexOf(' ', p);
    if (sp < 0) sp = args.length();
    String t = args.substring(p, sp);
    if (t == "enter") injected += (char)KEY_ENTER;
    else if (t == "esc") injected += (char)KEY_ESC;
    else if (t == "up") injected += (char)KEY_UP;
    else if (t == "down") injected += (char)KEY_DOWN;
    else if (t == "left") injected += (char)KEY_LEFT;
    else if (t == "right") injected += (char)KEY_RIGHT;
    else if (t == "tab") injected += (char)KEY_TAB;
    else if (t == "space") injected += ' ';
    else if (t == "bs") injected += (char)KEY_BACKSPACE;
    else injected += t;
    p = sp + 1;
  }
  Serial.println("OK");
}

// The screen as it is now: big-endian RGB565, row by row. "shot" settles animations first,
// "shot now" sends the frame of this moment.
static void cmdShot(bool settle) {
  while (settle && pressInjected()) {  // keys sent just before the shot come first
  }
  for (int i = 0; settle && i < 60 && (dirty || moving) && S.toast.empty() && !S.autoMs; i++) {
    show();
    delay(10);
  }
  while (settle && !S.toast.empty() && millis() - S.toastStart < 300) delay(10);  // let the note slide in
  if (dirty || moving) show();
  size_t n = (size_t)ui::W * ui::H * 2;
  Serial.printf("SHOT %d %d %u 565\n", ui::W, ui::H, (unsigned)n);
  const uint8_t *b = (const uint8_t *)canvas.getBuffer();
  for (size_t o = 0; o < n; o += 512) Serial.write(b + o, std::min<size_t>(512, n - o));
  Serial.flush();
}

static void startAutostart(uint32_t ms) {
  if (!ms || entries.empty() || !L.ok) return;
  S.autoMs = ms;
  S.autoStart = millis();
  dirty = true;
}

static void runCommand(String c) {
  c.trim();
  int sp = c.indexOf(' ');
  String cmd = sp < 0 ? c : c.substring(0, sp);
  String arg = sp < 0 ? "" : c.substring(sp + 1);
  lastKey = millis();
  if (cmd == "ls") cmdLs();
  else if (cmd == "table") cmdTable();
  else if (cmd == "run" || cmd == "install") {
    int i = arg.toInt();
    if (i < 0 || i >= (int)entries.size() || !L.ok) {
      Serial.println("ERR no such entry");
    } else {
      S.sel = i;
      launch(i, cmd == "run");
      Serial.println(S.screen == ui::DIALOG ? ("ERR " + String(S.dlg.title.c_str())) : String("OK"));
    }
  } else if (cmd == "pin") {
    int i = arg.toInt();
    if (i >= 0 && i < (int)entries.size()) togglePin(entryLabel(entries[i]));
    rebuild();
    Serial.println("OK");
  } else if (cmd == "uncache") {
    uncache(arg.toInt());
    Serial.println("OK");
  } else if (cmd == "put") {
    int s2 = arg.lastIndexOf(' ');
    if (s2 < 0) Serial.println("ERR usage: put <path> <size>");
    else cmdPut(arg.substring(0, s2), arg.substring(s2 + 1).toInt());
  } else if (cmd == "rm") {
    Serial.println(SD.remove(arg) ? "OK" : "ERR");
    rescan();
  } else if (cmd == "savetable") {  // rewrites the same table: a self-test of table writes
    String err;
    Serial.println(saveLayout(L, err) ? "OK" : "ERR " + err);
  } else if (cmd == "rescan") {
    rescan();
    Serial.println("OK");
  } else if (cmd == "sel") {
    S.sel = std::max(0, std::min((int)entries.size() - 1, (int)arg.toInt()));
    dirty = true;
    Serial.println("OK");
  } else if (cmd == "key") cmdKey(arg);
  else if (cmd == "shot") cmdShot(arg != "now");
  else if (cmd == "auto") {
    startAutostart(arg.toInt() > 0 ? arg.toInt() : 3000);
    Serial.println("OK");
  } else if (cmd == "demo" && S.sel >= 0 && S.sel < (int)S.apps.size()) {
    // Shows a screen that otherwise only appears while the console is busy; "shot now" reads it.
    if (arg == "launch") ui::drawLaunch(S, S.apps[S.sel]);
    else ui::drawProgress(S, S.apps[S.sel], "Writing", S.apps[S.sel].size * 2 / 5, S.apps[S.sel].size, 4000);
    canvas.pushSprite(0, 0);
    dirty = moving = false;
    Serial.println("OK");
  } else if (cmd == "usb") {  // the port disappears: no answer after this one
    Serial.println("OK");
    usbDrive(arg.toInt() > 0 ? arg.toInt() : 30000);
  } else if (cmd == "sdoff") {
    SD.end();
    sdOk = false;
    sdHoldUntil = millis() + (uint32_t)arg.toInt();  // the card "comes back" after this many ms
    rescan();
    Serial.println("OK");
  } else if (cmd == "menu") {  // restart into Pusk: the bootloader runs it after a deep-sleep wake
    Serial.println("OK");
    Serial.flush();
    esp_sleep_enable_timer_wakeup(20000);
    esp_deep_sleep_start();
  } else if (cmd == "info") {
    Serial.printf("Pusk %s, heap %u (block %u), sd %s, frame %u ms, last install %u ms\n", FW_VERSION,
                  (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMaxAllocHeap(), sdOk ? "ok" : "none", (unsigned)frameMs,
                  (unsigned)prefs.getUInt("lastMs", 0));
  } else if (cmd.length()) Serial.println("ERR unknown command");
}

static void serialLoop() {
  while (Serial.available()) {
    char ch = Serial.read();
    if (ch == '\n' || ch == '\r') {
      if (line.length()) {
        String c = line;
        line = "";
        runCommand(c);
      }
    } else if (line.length() < 300) {
      line += ch;
    }
  }
}

// ---------------------------------------------------------------- main

static void readBattery() {
  uint32_t mv = 0;
  for (int i = 0; i < 8; i++) mv += analogReadMilliVolts(BAT_PIN);
  mv = mv / 8 * 2;  // 1:2 divider
  int pct = (mv < 2500 || mv > 4500) ? -1 : constrain(((int)mv - 3300) * 100 / 850, 0, 100);
  if (pct != S.battery) dirty = true;
  S.battery = pct;
}

void setup() {
  usbToSerial();
  Serial.setRxBufferSize(16384);
  Serial.begin(115200);
  prefs.begin("pusk", false);
  loadPrefs();
  S.version = FW_VERSION;

  lcd.init();
  lcd.setRotation(1);
  canvas.setColorDepth(16);
  canvas.createSprite(ui::W, ui::H);
  canvas.fillSprite(0);
  canvas.pushSprite(0, 0);
  ui::begin(&canvas);
  applyBacklight();

  kbd.begin();
  readBattery();
  reloadLayout();
  mountSd(true);
  bootSel = prefs.getString("sel", "");
  if (bootSel.length()) prefs.remove("sel");
  rescan();
  saveShopToSd();
  ui::snap();
  lastKey = lastSdPoll = millis();

  // The shop has downloaded a firmware and asks to start it.
  String next = prefs.getString("next", "");
  if (next.length()) {
    prefs.remove("next");
    for (size_t i = 0; i < entries.size(); i++)
      if (entries[i].sd >= 0 && apps[entries[i].sd].path == next) {
        S.sel = i;
        launch(i);
        return;
      }
    ui::toast(S, ui::IC_WARN, "Downloaded file not found", millis());
  }
  // Only a real power-on starts the countdown, not the "menu" command.
  if (esp_reset_reason() == ESP_RST_POWERON && !entries.empty() && entries[S.sel].name == prefs.getString("last", ""))
    startAutostart(ui::autostartMs(S.set));
}

void loop() {
  uint32_t now = millis();
  serialLoop();

  uint8_t code;
  if (!pressInjected() && kbd.poll(code)) press(code, true);
  if (S.autoMs && since(S.autoStart) >= S.autoMs) {
    S.autoMs = 0;
    launch(S.sel);
    dirty = true;
  }

  uint32_t sleep = ui::sleepMs(S.set);
  if (!dimmed && sleep && since(lastKey) > sleep) {
    dimmed = true;
    applyBacklight();
  }
  if (since(lastBat) > 15000) {
    lastBat = now;
    readBattery();
  }
  if (S.screen == ui::LIST && !S.autoMs) pollSd(now);
  if (dirty || moving) show();
  delay(moving ? 1 : 5);
}
