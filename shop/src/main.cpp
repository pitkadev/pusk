// The shop of Pusk: a firmware catalog for the M5Stack Cardputer and Cardputer ADV with search, and
// downloads over Wi-Fi straight onto the SD card.
//
// Pusk starts it from /pusk/shop.bin like any other firmware. The catalog is the public
// list of M5Burner (M5Stack's flashing tool); a copy of it lives on the card, so browsing and
// searching need no network. A downloaded firmware lands in /apps, where Pusk finds it.
//
// This file is the device side: Wi-Fi, HTTPS, files, keys, the USB console. The screens are in
// shop_ui.cpp, the catalog in catalog.cpp, the check of downloaded images in image.h.
#include <Arduino.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <SD.h>
#include <SPI.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <esp_sleep.h>

#include <algorithm>

#include "board.h"
#include "catalog.h"
#include "certs.h"
#include "image.h"
#include "shop_ui.h"

static const char *SHOP_VERSION = PUSK_VERSION;
static const char *API_URL = "https://m5burner-api.m5stack.com/api/firmware";
static const char *CDN_URL = "https://m5burner-cdn.m5stack.com/firmware/";
static const char *SHOP_DIR = "/pusk/shop";
static const char *CATALOG_FILE = "/pusk/shop/catalog.tsv";
static const char *HAVE_FILE = "/pusk/shop/installed.tsv";
static const char *APPS_DIR = "/apps";
static const int BAT_PIN = 10;

// The HTTPS handshake runs deep inside the key handlers: give the main task room for it.
SET_LOOP_TASK_STACK_SIZE(16 * 1024);

static LGFX lcd;
static LGFX_Sprite canvas(&lcd);
static Keyboard kbd;
static Preferences prefs;  // the shop's own: saved networks, sort order
static SPIClass sdSPI(FSPI);

static shop::State S;
static cat::Catalog C;
static bool dirty = true, moving = false;
static uint32_t lastDraw = 0, lastBat = 0, frameMs = 0;

// ---------------------------------------------------------------- screen and keys

static void show() {
  uint32_t t = millis();
  moving = shop::draw(S, t);
  canvas.pushSprite(0, 0);
  frameMs = millis() - t;
  lastDraw = t;
  dirty = false;
}

struct Key {
  uint8_t code;  // the key
  uint8_t ch;    // the character it types
};
static std::vector<Key> injected;  // keys sent over USB, not handled yet

static void serialLoop();

static bool nextKey(Key &k) {
  if (!injected.empty()) {
    k = injected.front();
    injected.erase(injected.begin());
    return true;
  }
  bool got = kbd.poll(k.code, k.ch);
  if (S.shift != kbd.shiftState()) {
    S.shift = kbd.shiftState();
    dirty = true;
  }
  return got;
}

static void readBattery() {
  uint32_t mv = 0;
  for (int i = 0; i < 8; i++) mv += analogReadMilliVolts(BAT_PIN);
  mv = mv / 8 * 2;  // 1:2 divider
  int pct = (mv < 2500 || mv > 4500) ? -1 : constrain(((int)mv - 3300) * 100 / 850, 0, 100);
  if (pct != S.battery) dirty = true;
  S.battery = pct;
}

// Keeps the screen and the console alive inside a long job. True if Esc was pressed.
static bool pump() {
  serialLoop();
  bool cancel = false;
  Key k;
  while (nextKey(k))
    if (k.code == KEY_ESC) cancel = true;
  if (millis() - lastDraw > 70) show();
  return cancel;
}

// Shows a question and waits for the answer. True for "yes".
static bool ask(const kit::Dialog &d) {
  S.dlg = d;
  S.overlay = shop::DIALOG;
  bool two = !d.no.empty();
  dirty = true;
  for (;;) {
    serialLoop();
    Key k;
    if (nextKey(k)) {
      dirty = true;
      if (two && (k.code == KEY_LEFT || k.code == KEY_RIGHT || k.code == KEY_TAB)) {
        S.dlg.focusYes = !S.dlg.focusYes;
      } else if (k.code == KEY_ENTER || k.code == KEY_ESC || k.code == KEY_BACKSPACE) {
        bool yes = k.code == KEY_ENTER && (!two || S.dlg.focusYes);
        S.overlay = shop::NONE;
        return yes;
      }
    }
    if (dirty || moving) show();
    delay(5);
  }
}

static void message(kit::Tone tone, const std::string &title, const std::string &body) {
  kit::Dialog d;
  d.icon = tone == kit::T_ERROR ? kit::IC_ERROR : tone == kit::T_WARN ? kit::IC_WARN : kit::IC_INFO;
  d.tone = tone;
  d.title = title;
  d.body = body;
  d.yes = "OK";
  ask(d);
}

static void busy(char icon, const std::string &tile, const std::string &title, const std::string &detail) {
  S.busy = shop::Busy();
  S.busy.icon = icon;
  S.busy.tile = tile;
  S.busy.title = title;
  S.busy.detail = detail;
  S.screen = shop::BUSY;
  show();
}

// Back to Pusk: its boot loader starts the launcher after a wake from deep sleep.
static void exitToLauncher() {
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
  Serial.println("BYE");
  Serial.flush();
  esp_sleep_enable_timer_wakeup(20000);
  esp_deep_sleep_start();
}

// ---------------------------------------------------------------- what is on the card

struct Have {
  std::string fid, file, version, path;  // which firmware, which of its files, where it is
};
static std::vector<Have> have;

static void saveHave() {
  File f = SD.open(HAVE_FILE, FILE_WRITE);
  if (!f) return;
  for (auto &h : have) f.printf("%s\t%s\t%s\t%s\n", h.fid.c_str(), h.file.c_str(), h.version.c_str(), h.path.c_str());
  f.close();
}

static void loadHave() {
  have.clear();
  File f = SD.open(HAVE_FILE, "r");
  if (!f) return;
  bool dropped = false;
  while (f.available()) {
    String l = f.readStringUntil('\n');
    int a = l.indexOf('\t'), b = l.indexOf('\t', a + 1), c = l.indexOf('\t', b + 1);
    if (a < 0 || b < 0 || c < 0) continue;
    Have h{l.substring(0, a).c_str(), l.substring(a + 1, b).c_str(), l.substring(b + 1, c).c_str(), l.substring(c + 1).c_str()};
    while (!h.path.empty() && (h.path.back() == '\r' || h.path.back() == '\n')) h.path.pop_back();
    if (SD.exists(h.path.c_str())) have.push_back(h);
    else dropped = true;  // the file was deleted elsewhere
  }
  f.close();
  if (dropped) saveHave();
}

static Have *findHave(const std::string &fid) {
  for (auto &h : have)
    if (h.fid == fid) return &h;
  return nullptr;
}

static uint8_t haveFlags(const std::string &fid, const std::string &latestFile) {
  Have *h = findHave(fid);
  if (!h) return 0;
  return cat::Catalog::INSTALLED | (h->file != latestFile ? cat::Catalog::UPDATE : 0);
}

// ---------------------------------------------------------------- the catalog on the card

static void requery() {
  C.query(S.query, S.sort, S.advOnly);
  S.sel = 0;
  shop::snap();
  dirty = true;
}

static bool loadCatalog() {
  C.clear();
  File f = SD.open(CATALOG_FILE, "r");
  if (!f) return false;
  static char buf[2048];
  std::string line;
  uint32_t off = 0, lineOff = 0;
  int n;
  while ((n = f.read((uint8_t *)buf, sizeof buf)) > 0) {
    for (int i = 0; i < n; i++, off++) {
      if (buf[i] != '\n') {
        line += buf[i];
        continue;
      }
      int row = C.add(line, lineOff);
      if (row >= 0 && !have.empty()) {
        // fid is the first field, the latest file the eighth.
        size_t t = line.find('\t');
        std::string fid = line.substr(0, t);
        if (findHave(fid)) {
          cat::Item it;
          if (cat::fromLine(line, it)) C.setFlags(row, C.flags(row) | haveFlags(fid, it.latest.file));
        }
      }
      line.clear();
      lineOff = off + 1;
    }
  }
  f.close();
  C.shrink();
  C.query(S.query, S.sort, S.advOnly);
  return C.size() > 0;
}

// Reads the whole record of the firmware in row (a row of the catalog, not of the list).
static bool loadItem(size_t row, cat::Item &it) {
  File f = SD.open(CATALOG_FILE, "r");
  if (!f || !f.seek(C.offset(row))) return false;
  std::string line;
  for (int c = f.read(); c >= 0 && c != '\n' && line.size() < 4096; c = f.read()) line += (char)c;
  f.close();
  return cat::fromLine(line, it);
}

static void refreshFlags() {
  S.itemFlags = haveFlags(S.item.fid, S.item.latest.file);
  Have *h = findHave(S.item.fid);
  S.haveVersion = h ? h->version : "";
  if (S.sel >= 0 && S.sel < (int)C.count()) C.setFlags(C.at(S.sel), (C.flags(C.at(S.sel)) & cat::Catalog::ADV) | S.itemFlags);
}

// ---------------------------------------------------------------- Wi-Fi

struct Cred {
  std::string ssid, pass;
};
static std::vector<Cred> known;          // networks that worked, the last used first
static volatile uint8_t wifiReason = 0;  // why the last attempt broke off
static volatile uint8_t wifiRefused = 0; // how many times the network turned the password down
static uint32_t linkSince = 0, lastRssi = 0, scanSince = 0, scanTook = 0;
static uint32_t tRadio = 0, tSetup = 0, tCatalog = 0;  // how long the start took, for "diag"
static std::string tryPass;
static bool wantScan = false, autoTried = false;

enum Pending : uint8_t { P_NONE, P_REFRESH, P_GET };
static Pending pending = P_NONE;  // what to go on with once there is a network
static cat::Version pendingVersion;

static void saveKnown() {
  String s;
  for (auto &c : known) s += String(c.ssid.c_str()) + "\t" + c.pass.c_str() + "\n";
  prefs.putString("wifi", s);
}

static void loadKnown() {
  known.clear();
  String s = prefs.getString("wifi", "");
  int a = 0;
  while (a < (int)s.length()) {
    int b = s.indexOf('\n', a);
    if (b < 0) b = s.length();
    int t = s.indexOf('\t', a);
    if (t > a && t < b) known.push_back({s.substring(a, t).c_str(), s.substring(t + 1, b).c_str()});
    a = b + 1;
  }
}

static const Cred *findCred(const std::string &ssid) {
  for (auto &c : known)
    if (c.ssid == ssid) return &c;
  return nullptr;
}

static void wifiEvent(WiFiEvent_t e, WiFiEventInfo_t info) {
  if (e != ARDUINO_EVENT_WIFI_STA_DISCONNECTED) return;
  uint8_t r = info.wifi_sta_disconnected.reason;
  wifiReason = r;
  // A wrong password shows as a handshake that never completes.
  if (r == WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT || r == WIFI_REASON_HANDSHAKE_TIMEOUT || r == WIFI_REASON_AUTH_FAIL) wifiRefused++;
}

static void wifiStart(const std::string &ssid, const std::string &pass) {
  uint32_t t = millis();
  WiFi.mode(WIFI_STA);
  if (!tRadio) tRadio = millis() - t;
  WiFi.setAutoReconnect(false);
  WiFi.disconnect();
  wifiReason = 0;
  wifiRefused = 0;
  WiFi.begin(ssid.c_str(), pass.empty() ? nullptr : pass.c_str());
  S.ssid = ssid;
  tryPass = pass;
  linkSince = millis();
  S.link = shop::CONNECTING;
  dirty = true;
}

// Starts looking for networks; scanPoll() picks the result up.
static void scanBegin() {
  wantScan = false;
  uint32_t t = millis();
  WiFi.mode(WIFI_STA);
  if (!tRadio) tRadio = millis() - t;
  WiFi.scanDelete();
  WiFi.scanNetworks(true, false, false, 200);
  scanSince = millis();
  S.scanning = true;
  dirty = true;
}

static void scanStart() {
  S.scanning = true;
  dirty = true;
  if (S.link == shop::CONNECTING) wantScan = true;  // the radio cannot do both: scan when the attempt is over
  else scanBegin();
}

static void scanPoll() {
  if (!S.scanning || wantScan) return;
  int n = WiFi.scanComplete();
  // The library calls a scan failed when it takes longer than it expects, yet the result still
  // comes: wait for it ourselves.
  if (n < 0 && millis() - scanSince < 12000) return;
  scanTook = millis() - scanSince;
  S.scanning = false;
  dirty = true;
  std::string keep = S.netSel < (int)S.nets.size() ? S.nets[S.netSel].ssid : "";
  S.nets.clear();
  for (int i = 0; i < n; i++) {
    std::string ssid = WiFi.SSID(i).c_str();
    if (ssid.empty()) continue;
    shop::Net net;
    net.ssid = ssid;
    net.rssi = WiFi.RSSI(i);
    net.secured = WiFi.encryptionType(i) != WIFI_AUTH_OPEN;
    net.known = findCred(ssid) != nullptr;
    auto same = std::find_if(S.nets.begin(), S.nets.end(), [&](const shop::Net &x) { return x.ssid == ssid; });
    if (same == S.nets.end()) S.nets.push_back(net);
    else if (net.rssi > same->rssi) *same = net;  // several access points of one network
  }
  WiFi.scanDelete();
  std::sort(S.nets.begin(), S.nets.end(), [](const shop::Net &a, const shop::Net &b) {
    bool ua = S.link == shop::ONLINE && a.ssid == S.ssid, ub = S.link == shop::ONLINE && b.ssid == S.ssid;
    if (ua != ub) return ua;
    if (a.known != b.known) return a.known;
    return a.rssi > b.rssi;
  });
  S.netSel = 0;
  for (size_t i = 0; i < S.nets.size(); i++)
    if (S.nets[i].ssid == keep) S.netSel = i;
}

enum Conn : uint8_t { C_WAIT, C_OK, C_BADPASS, C_NOTFOUND, C_FAIL };

// How the attempt started by wifiStart is going.
static Conn connState() {
  if (WiFi.status() == WL_CONNECTED) return C_OK;
  uint32_t t = millis() - linkSince;
  if (wifiRefused && t > 4000) return C_BADPASS;
  if (wifiReason == WIFI_REASON_NO_AP_FOUND && t > 4000) return C_NOTFOUND;
  if (t > 16000) return C_FAIL;
  return C_WAIT;
}

static void connected() {
  S.link = shop::ONLINE;
  S.rssi = WiFi.RSSI();
  // It worked: remember the network (first in the list: it is tried first next time).
  Cred c{S.ssid, tryPass};
  known.erase(std::remove_if(known.begin(), known.end(), [&](const Cred &k) { return k.ssid == c.ssid; }), known.end());
  known.insert(known.begin(), c);
  if (known.size() > 8) known.resize(8);
  saveKnown();
  for (auto &n : S.nets)
    if (n.ssid == S.ssid) n.known = true;
  dirty = true;
}

static void dropLink() {
  WiFi.disconnect();
  S.link = shop::OFFLINE;
  dirty = true;
}

// Connects while showing it; Esc gives up. Returns how it ended (C_WAIT: the user gave up).
static Conn connectNow(const std::string &ssid, const std::string &pass) {
  shop::Screen back = S.screen;
  wifiStart(ssid, pass);
  busy(kit::IC_WIFI, "", "Connecting", ssid);
  Conn c;
  while ((c = connState()) == C_WAIT) {
    if (pump()) {
      dropLink();
      S.screen = back;
      return C_WAIT;
    }
    delay(10);
  }
  S.screen = back;
  if (c == C_OK) connected();
  else dropLink();
  if (wantScan) scanStart();
  return c;
}

// Tries the network used last, without holding the screen.
static void autoConnect() {
  if (S.link == shop::OFFLINE && !known.empty()) wifiStart(known[0].ssid, known[0].pass);
}

// The look-around after that network failed is over: take the strongest other network we know.
// If there is none and something is waiting for the network, the user has to choose.
static void autoPick() {
  for (auto &n : S.nets)
    if (const Cred *c = findCred(n.ssid)) {
      if (c->ssid == S.ssid) continue;
      wifiStart(c->ssid, c->pass);
      return;
    }
  if (pending != P_NONE) {
    S.screen = shop::WIFI;
    shop::snap();
    dirty = true;
  }
}

static void wifiPoll() {
  if (S.link == shop::CONNECTING) {
    Conn c = connState();
    if (c == C_WAIT) return;
    if (c == C_OK) {
      connected();
      shop::toast(S, kit::IC_WIFI, "Wi-Fi: " + S.ssid, millis());
    } else {
      dropLink();
      if (!autoTried) {
        // The usual network is not there: look around once for another one we know.
        autoTried = true;
        scanBegin();
      } else if (pending != P_NONE && S.screen == shop::CATALOG && S.overlay == shop::NONE) {
        // Nothing we know works, and something waits for the network: the user has to choose.
        S.screen = shop::WIFI;
        shop::snap();
        shop::toast(S, kit::IC_WIFI_OFF, c == C_BADPASS ? "The saved password did not work" : "Wi-Fi: network not found", millis());
      }
    }
    if (wantScan) scanStart();
  } else if (S.link == shop::ONLINE) {
    if (WiFi.status() != WL_CONNECTED) {
      S.link = shop::OFFLINE;
      shop::toast(S, kit::IC_WIFI_OFF, "Wi-Fi disconnected", millis());
      dirty = true;
    } else if (millis() - lastRssi > 5000) {
      lastRssi = millis();
      int r = WiFi.RSSI();
      if ((r > -62) != (S.rssi > -62) || (r > -76) != (S.rssi > -76)) dirty = true;
      S.rssi = r;
    }
  }
}

static void openWifi() {
  S.screen = shop::WIFI;
  S.overlay = shop::NONE;
  shop::snap();
  scanStart();
}

// ---------------------------------------------------------------- HTTPS

static WiFiClientSecure *tls = nullptr;

static String httpError(int code) {
  if (code > 0) return "The server answered " + String(code);
  return "Cannot reach the server (" + HTTPClient::errorToString(code) + ")";
}

// Opens url, from byte `from` on if it is not 0 (or with to: only that range). Returns the HTTP
// code; the body is then read from the stream of http.
static int httpGet(HTTPClient &http, const String &url, uint32_t from = 0, uint32_t to = 0) {
  if (!tls) tls = new WiFiClientSecure();
  tls->setCACertBundle(ca_bundle);
  tls->setHandshakeTimeout(15);
  http.setReuse(false);
  http.setConnectTimeout(12000);
  http.setTimeout(15000);
  if (!http.begin(*tls, url)) return -1;
  http.setUserAgent("Pusk-Shop/" PUSK_VERSION);
  if (from || to) http.addHeader("Range", "bytes=" + String(from) + "-" + (to ? String(to) : String("")));
  static const char *keep[] = {"Content-Range"};
  http.collectHeaders(keep, 1);
  return http.GET();
}

// Reads what has arrived, up to max bytes. Returns the count, 0 if nothing yet, -1 at the end
// of the connection.
static int httpRead(HTTPClient &http, uint8_t *buf, size_t max) {
  WiFiClient *st = http.getStreamPtr();
  int a = st->available();
  if (a > 0) return st->read(buf, std::min<size_t>(a, max));
  return http.connected() ? 0 : -1;
}

static std::string speedText(uint32_t bytes, uint32_t ms, uint32_t left) {
  if (ms < 700 || !bytes) return "";
  uint32_t bps = (uint64_t)bytes * 1000 / ms;
  char b[48];
  if (left && bps) snprintf(b, sizeof b, "%u KB/s · ~%u s", (unsigned)(bps / 1024), (unsigned)(left / bps + 1));
  else snprintf(b, sizeof b, "%u KB/s", (unsigned)(bps / 1024));
  return b;
}

// ---------------------------------------------------------------- loading the catalog

static bool needNetwork(Pending what);

static void refreshCatalog() {
  if (!needNetwork(P_REFRESH)) return;
  shop::Screen back = S.screen == shop::BUSY ? shop::CATALOG : S.screen;
  S.overlay = shop::NONE;
  busy(kit::IC_SYNC, "", "Catalog", "Downloading the firmware list");
  C.clear();  // its memory is needed for the connection; it is read again afterwards

  String tmp = String(CATALOG_FILE) + ".part";
  String err;
  uint32_t kept = 0;
  {
    HTTPClient http;
    int code = httpGet(http, API_URL);
    if (code != 200) {
      err = httpError(code);
    } else {
      int total = http.getSize();
      S.busy.total = total > 0 ? total : 0;
      SD.remove(tmp);
      File out = SD.open(tmp, FILE_WRITE);
      if (!out) err = "Cannot create the file on the card";
      cat::BurnerReader reader("cardputer", [&](const std::string &line) {
        out.write((const uint8_t *)line.data(), line.size());
        out.write('\n');
      });
      static uint8_t buf[2048];
      uint32_t got = 0, t0 = millis(), last = millis();
      while (err.isEmpty() && (total < 0 || got < (uint32_t)total)) {
        int n = httpRead(http, buf, sizeof buf);
        if (n > 0) {
          reader.feed((const char *)buf, n);
          got += n;
          last = millis();
          S.busy.done = got;
          S.busy.note = speedText(got, millis() - t0, total > 0 ? total - got : 0);
        } else if (n < 0) {
          if (total > 0) err = "The connection broke";
          break;
        } else if (millis() - last > 15000) {
          err = "The server stopped answering";
        } else {
          delay(2);
        }
        if (pump()) err = "-";
      }
      out.close();
      kept = reader.kept;
      if (err.isEmpty() && kept < 20) err = "The list came empty";
    }
    http.end();
  }
  tls->stop();
  if (err.isEmpty()) {
    SD.remove(CATALOG_FILE);
    if (!SD.rename(tmp, CATALOG_FILE)) err = "Cannot save the file on the card";
  } else {
    SD.remove(tmp);
  }
  loadCatalog();
  S.screen = back == shop::DETAILS ? shop::CATALOG : back;
  S.sel = 0;
  shop::snap();
  if (err.isEmpty()) {
    char b[64];
    snprintf(b, sizeof b, "Catalog updated: %u", (unsigned)kept);
    shop::toast(S, kit::IC_CHECK, b, millis());
  } else if (err != "-") {
    message(kit::T_ERROR, "Catalog not loaded", err.c_str());
  }
  dirty = true;
}

// ---------------------------------------------------------------- downloading a firmware

// The file the firmware gets on the card: a short name, unless another firmware has it.
static std::string targetPath(const cat::Item &it) {
  if (Have *h = findHave(it.fid)) return h->path;
  std::string base = cat::shortName(it.name);
  for (int n = 1; n < 20; n++) {
    std::string path = std::string(APPS_DIR) + "/" + base + (n > 1 ? " " + std::to_string(n) : "") + ".bin";
    if (!SD.exists(path.c_str())) return path;
  }
  return std::string(APPS_DIR) + "/" + base + " " + it.fid.substr(0, 6) + ".bin";
}

static void handOver(const std::string &path) {
  Preferences launcher;
  launcher.begin("pusk", false);
  launcher.putString("next", path.c_str());  // Pusk starts this file when it comes up
  launcher.end();
  exitToLauncher();
}

static void getVersion(const cat::Version &v) {
  pendingVersion = v;
  if (!needNetwork(P_GET)) return;
  const cat::Item it = S.item;
  S.overlay = shop::NONE;
  busy(0, it.name, it.name, "Checking the file");

  String url = String(CDN_URL) + v.file.c_str();
  String err;
  std::string path = targetPath(it), tmp = path + ".part";
  uint32_t size = 0;
  img::AppPlace place;

  // The list leaves the memory for the connection; it is read again at the end.
  int sel = S.sel;
  C.clear();

  // 1. The head of the file: is it an app, or a whole flash image with the app inside?
  {
    static uint8_t first[img::FIRST_BYTES], table[img::TABLE_BYTES], skip[1024];
    HTTPClient http;
    int code = httpGet(http, url, 0, img::HEAD_BYTES - 1);
    if (code != 206 && code != 200) {
      err = httpError(code);
    } else {
      uint32_t fileSize = http.getSize() > 0 ? http.getSize() : 0;
      String range = http.header("Content-Range");  // bytes 0-35839/4166960
      if (code == 206 && range.indexOf('/') > 0) fileSize = strtoul(range.c_str() + range.indexOf('/') + 1, nullptr, 10);
      uint32_t want = std::min<uint32_t>(img::HEAD_BYTES, fileSize ? fileSize : img::HEAD_BYTES), got = 0, last = millis();
      while (got < want && err.isEmpty()) {
        // Only the first bytes and the partition table are kept; what lies between is dropped.
        uint8_t *to = skip;
        size_t room = sizeof skip;
        if (got < img::FIRST_BYTES) to = first + got, room = img::FIRST_BYTES - got;
        else if (got < img::TABLE_AT) room = std::min<size_t>(room, img::TABLE_AT - got);
        else to = table + (got - img::TABLE_AT), room = img::HEAD_BYTES - got;
        int n = httpRead(http, to, std::min<size_t>(room, want - got));
        if (n > 0) got += n, last = millis();
        else if (n < 0) break;
        else if (millis() - last > 15000) err = "The server stopped answering";
        else delay(2);
        if (pump()) err = "-";
      }
      if (err.isEmpty() && got < want) err = "The connection broke";
      if (err.isEmpty()) {
        const char *bad = got < img::FIRST_BYTES ? "The file is too small" : img::findApp(first, table, got >= img::HEAD_BYTES ? img::TABLE_BYTES : 0, fileSize ? fileSize : got, place);
        if (bad) err = bad;
      }
    }
    http.end();
  }
  if (tls) tls->stop();

  if (err.isEmpty() && place.hasData) {
    kit::Dialog d;
    d.icon = kit::IC_WARN;
    d.tone = kit::T_WARN;
    d.title = "Has its own files";
    d.body = "This firmware carries a partition with its own files. Pusk installs only the program: some features may not work.";
    d.yes = "Download";
    d.no = "Cancel";
    S.screen = shop::DETAILS;
    if (!ask(d)) err = "-";
    busy(0, it.name, it.name, "Downloading · " + v.version);
  }

  // 2. The app itself, checked as it arrives.
  if (err.isEmpty()) {
    S.busy.detail = "Downloading · " + v.version;
    S.busy.total = place.limit;
    HTTPClient http;
    int code = httpGet(http, url, place.offset, 0);
    if (code != 200 && code != 206) {
      err = httpError(code);
    } else if (place.offset && code != 206) {
      err = "The server does not send the file in parts";
    } else {
      SD.remove(tmp.c_str());
      File out = SD.open(tmp.c_str(), FILE_WRITE);
      if (!out) err = "Cannot create the file on the card";
      img::ImageStream image;
      static uint8_t buf[4096];
      uint32_t t0 = millis(), last = millis();
      while (err.isEmpty() && !image.done()) {
        int n = httpRead(http, buf, sizeof buf);
        if (n > 0) {
          size_t used = image.feed(buf, n);
          if (out.write(buf, used) != used) err = "The card refuses to write: full?";
          last = millis();
          uint32_t total = image.length() ? image.length() : place.limit;
          S.busy.total = total;
          S.busy.done = image.taken();
          S.busy.note = speedText(image.taken(), millis() - t0, total - std::min(total, image.taken()));
        } else if (n < 0) {
          err = "The connection broke";
        } else if (millis() - last > 15000) {
          err = "The server stopped answering";
        } else {
          delay(2);
        }
        if (pump()) err = "-";
      }
      out.close();
      if (err.isEmpty() && !image.ok()) err = image.error() ? image.error() : "The file is damaged";
      size = image.taken();
    }
    http.end();
    tls->stop();
  }

  S.screen = shop::DETAILS;
  dirty = true;
  if (err.isEmpty()) {
    SD.remove(path.c_str());
    if (!SD.rename(tmp.c_str(), path.c_str())) err = "Cannot save the file on the card";
  }
  if (err.isEmpty()) {
    have.erase(std::remove_if(have.begin(), have.end(), [&](const Have &h) { return h.fid == it.fid; }), have.end());
    have.push_back({it.fid, v.file, v.version, path});
    saveHave();
  } else {
    SD.remove(tmp.c_str());
  }
  loadCatalog();
  S.sel = sel;
  refreshFlags();
  if (!err.isEmpty()) {
    if (err != "-") message(kit::T_ERROR, "Download failed", err.c_str());
    return;
  }

  kit::Dialog d;
  d.icon = kit::IC_CHECK;
  d.tone = kit::T_OK;
  d.title = "Downloaded";
  d.body = path.substr(path.rfind('/') + 1) + " (" + shop::sizeText(size) + ") is on the card now. Start it?";
  d.yes = "Start";
  d.no = "Later";
  if (ask(d)) handOver(path);
}

static void deleteDownloaded() {
  Have *h = findHave(S.item.fid);
  if (!h) return;
  kit::Dialog d;
  d.icon = kit::IC_DELETE;
  d.tone = kit::T_ERROR;
  d.title = "Delete the file?";
  d.body = "The file " + h->path + " will be deleted. You can download it again.";
  d.yes = "Delete";
  d.no = "Cancel";
  d.focusYes = false;
  if (!ask(d)) return;
  SD.remove(h->path.c_str());
  std::string fid = S.item.fid;
  have.erase(std::remove_if(have.begin(), have.end(), [&](const Have &x) { return x.fid == fid; }), have.end());
  saveHave();
  refreshFlags();
  shop::toast(S, kit::IC_CHECK, "Deleted from the card", millis());
}

// ---------------------------------------------------------------- doing things

// True if there is a network. If not, remembers what was wanted and leads the user to Wi-Fi.
static bool needNetwork(Pending what) {
  if (S.link == shop::CONNECTING) {  // the attempt in the background: wait for it
    shop::Screen back = S.screen;
    busy(kit::IC_WIFI, "", "Connecting", S.ssid);
    Conn c;
    while ((c = connState()) == C_WAIT && !pump()) delay(10);
    S.screen = back;
    if (c == C_OK) connected();
    else dropLink();
  }
  if (S.link == shop::ONLINE) {
    pending = P_NONE;
    return true;
  }
  pending = what;
  openWifi();
  shop::toast(S, kit::IC_WIFI_OFF, "Wi-Fi needed: pick a network", millis());
  return false;
}

static void runPending() {
  Pending p = pending;
  pending = P_NONE;
  if (p == P_REFRESH) {
    S.screen = shop::CATALOG;
    refreshCatalog();
  } else if (p == P_GET) {
    S.screen = shop::DETAILS;
    getVersion(pendingVersion);
  } else {
    S.screen = shop::CATALOG;
  }
}

// The user chose a network on the Wi-Fi screen (or typed its password).
static void joinNetwork(const std::string &ssid, const std::string &pass, bool typed) {
  Conn c = connectNow(ssid, pass);
  if (c == C_OK) {
    shop::toast(S, kit::IC_WIFI, "Connected: " + ssid, millis());
    runPending();
  } else if (c == C_BADPASS || (typed && c == C_FAIL)) {
    S.ssid = ssid;
    if (!typed) S.pass = "";
    S.passNote = c == C_BADPASS ? "Wrong password" : "Could not connect";
    S.screen = shop::PASSWORD;
  } else if (c != C_WAIT) {
    S.screen = shop::WIFI;
    shop::toast(S, kit::IC_WIFI_OFF, c == C_NOTFOUND ? "The network is gone" : "Could not connect", millis());
  } else {
    S.screen = typed ? shop::PASSWORD : shop::WIFI;
  }
  dirty = true;
}

static void openDetails() {
  if (!C.count()) return;
  if (!loadItem(C.at(S.sel), S.item)) return message(kit::T_ERROR, "Catalog damaged", "Refresh it: Tab, Refresh catalog.");
  S.scroll = 0;
  refreshFlags();
  S.screen = shop::DETAILS;
}

static void act(int action) {
  S.overlay = shop::NONE;
  if (action >= shop::A_VERSION) {
    size_t i = action - shop::A_VERSION;
    if (i < S.item.older.size()) getVersion(S.item.older[i]);
    return;
  }
  switch (action) {
    case shop::A_GET:
      getVersion(S.item.latest);
      break;
    case shop::A_RUN:
      if (Have *h = findHave(S.item.fid)) handOver(h->path);
      break;
    case shop::A_DELETE:
      deleteDownloaded();
      break;
    case shop::A_VERSIONS:
      S.menuTitle = "Versions";
      S.menu = shop::versionsMenu(S);
      S.menuSel = 0;
      S.overlay = shop::SHEET;
      break;
    case shop::A_SORT:
      S.sort = (cat::Catalog::Sort)((S.sort + 1) % 3);
      prefs.putUChar("sort", S.sort);
      requery();
      S.menu = shop::catalogMenu(S);
      S.overlay = shop::SHEET;  // stays open: the row shows the new order
      break;
    case shop::A_ADV:
      S.advOnly = !S.advOnly;
      prefs.putBool("adv", S.advOnly);
      requery();
      S.menu = shop::catalogMenu(S);
      S.overlay = shop::SHEET;
      break;
    case shop::A_REFRESH:
      refreshCatalog();
      break;
    case shop::A_WIFI:
      openWifi();
      break;
    case shop::A_SCAN:
      scanStart();
      break;
    case shop::A_FORGET:
      if (S.netSel < (int)S.nets.size()) {
        std::string ssid = S.nets[S.netSel].ssid;
        known.erase(std::remove_if(known.begin(), known.end(), [&](const Cred &k) { return k.ssid == ssid; }), known.end());
        saveKnown();
        S.nets[S.netSel].known = false;
        if (S.link != shop::OFFLINE && S.ssid == ssid) dropLink();
        shop::toast(S, kit::IC_CHECK, "Network forgotten", millis());
      }
      break;
    case shop::A_DISCONNECT:
      dropLink();
      break;
    case shop::A_EXIT:
      exitToLauncher();
      break;
  }
}

static void openMenu(const std::string &title, std::vector<kit::MenuItem> items) {
  S.menuTitle = title;
  S.menu = items;
  S.menuSel = 0;
  S.overlay = shop::SHEET;
}

static bool printable(uint8_t ch) { return ch >= 0x20 && ch < 0x7F; }

static void handleKey(const Key &k) {
  dirty = true;
  if (S.overlay == shop::SHEET) {
    int n = S.menu.size();
    if (k.code == KEY_UP) S.menuSel = (S.menuSel - 1 + n) % n;
    else if (k.code == KEY_DOWN) S.menuSel = (S.menuSel + 1) % n;
    else if (k.code == KEY_ENTER && n) act(S.menu[S.menuSel].action);
    else if (k.code == KEY_ESC || k.code == KEY_TAB || k.code == KEY_LEFT || k.code == KEY_BACKSPACE) S.overlay = shop::NONE;
    return;
  }
  switch (S.screen) {
    case shop::CATALOG: {
      int n = C.count();
      if (k.code == KEY_UP && n) S.sel = (S.sel - 1 + n) % n;
      else if (k.code == KEY_DOWN && n) S.sel = (S.sel + 1) % n;
      else if (k.code == KEY_LEFT && n) S.sel = std::max(0, S.sel - 4);
      else if (k.code == KEY_RIGHT && n) S.sel = std::min(n - 1, S.sel + 4);
      else if (k.code == KEY_TAB) openMenu("Shop", shop::catalogMenu(S));
      else if (k.code == KEY_ENTER) {
        if (!C.size()) refreshCatalog();
        else openDetails();
      } else if (k.code == KEY_ESC) {
        if (S.query.empty()) exitToLauncher();
        S.query.clear();
        requery();
      } else if (k.code == KEY_BACKSPACE) {
        if (!S.query.empty()) {
          S.query.pop_back();
          requery();
        }
      } else if (printable(k.ch) && S.query.size() < 24 && C.size()) {
        bool arrow = k.code == KEY_UP || k.code == KEY_DOWN || k.code == KEY_LEFT || k.code == KEY_RIGHT;
        if (arrow || (k.ch == ' ' && S.query.empty())) break;
        S.query += (char)tolower(k.ch);
        requery();
      }
      break;
    }
    case shop::DETAILS:
      if (k.code == KEY_UP) S.scroll = std::max(0, S.scroll - 1);
      else if (k.code == KEY_DOWN) S.scroll = std::min(shop::maxScroll(S), S.scroll + 1);
      else if (k.code == KEY_TAB) openMenu(S.item.name, shop::detailsMenu(S));
      else if (k.code == KEY_ENTER) act(S.itemFlags & cat::Catalog::UPDATE ? shop::A_GET : S.itemFlags & cat::Catalog::INSTALLED ? shop::A_RUN : shop::A_GET);
      else if (k.code == KEY_ESC || k.code == KEY_BACKSPACE || k.code == KEY_LEFT) S.screen = shop::CATALOG;
      break;
    case shop::WIFI: {
      int n = S.nets.size();
      if (k.code == KEY_UP && n) S.netSel = (S.netSel - 1 + n) % n;
      else if (k.code == KEY_DOWN && n) S.netSel = (S.netSel + 1) % n;
      else if (k.code == KEY_TAB) openMenu("Wi-Fi", shop::wifiMenu(S));
      else if (tolower(k.code) == 'r') scanStart();
      else if (k.code == KEY_ESC || k.code == KEY_BACKSPACE || k.code == KEY_LEFT) {
        pending = P_NONE;
        S.screen = shop::CATALOG;
      } else if (k.code == KEY_ENTER && n) {
        const shop::Net &net = S.nets[S.netSel];
        if (S.link == shop::ONLINE && net.ssid == S.ssid) {
          runPending();
        } else if (const Cred *c = findCred(net.ssid)) {
          joinNetwork(c->ssid, c->pass, false);
        } else if (!net.secured) {
          joinNetwork(net.ssid, "", false);
        } else {
          S.ssid = net.ssid;
          S.pass.clear();
          S.passNote.clear();
          S.screen = shop::PASSWORD;
        }
      }
      break;
    }
    case shop::PASSWORD:
      if (k.code == KEY_ENTER) {
        if (S.pass.size() < 8) S.passNote = "A Wi-Fi password has at least 8 characters";
        else joinNetwork(S.ssid, S.pass, true);
      } else if (k.code == KEY_TAB) {
        S.passShown = !S.passShown;
      } else if (k.code == KEY_BACKSPACE) {
        if (!S.pass.empty()) S.pass.pop_back();
      } else if (k.code == KEY_ESC && k.ch == KEY_ESC) {  // Shift with it types "~"
        S.screen = shop::WIFI;
      } else if (printable(k.ch) && S.pass.size() < 63) {
        S.pass += (char)k.ch;
        S.passNote.clear();
      }
      break;
    case shop::BUSY:
      break;
  }
}

// ---------------------------------------------------------------- USB console
//
// For tests from a PC: info, key <keys>, text <characters>, sel <n>, shot, nets, diag, have <path>, quit.

static String line;

static void cmdKey(const String &args) {
  int p = 0;
  while (p < (int)args.length()) {
    int sp = args.indexOf(' ', p);
    if (sp < 0) sp = args.length();
    String t = args.substring(p, sp);
    uint8_t c = 0;
    if (t == "enter") c = KEY_ENTER;
    else if (t == "esc") c = KEY_ESC;
    else if (t == "up") c = KEY_UP;
    else if (t == "down") c = KEY_DOWN;
    else if (t == "left") c = KEY_LEFT;
    else if (t == "right") c = KEY_RIGHT;
    else if (t == "tab") c = KEY_TAB;
    else if (t == "space") c = ' ';
    else if (t == "bs") c = KEY_BACKSPACE;
    if (c) injected.push_back({c, c});
    else
      for (size_t i = 0; i < t.length(); i++) injected.push_back({(uint8_t)tolower(t[i]), (uint8_t)t[i]});
    p = sp + 1;
  }
  Serial.println("OK");
}

static void cmdShot() {
  show();
  size_t n = (size_t)kit::W * kit::H * 2;
  Serial.printf("SHOT %d %d %u 565\n", kit::W, kit::H, (unsigned)n);
  const uint8_t *b = (const uint8_t *)canvas.getBuffer();
  for (size_t o = 0; o < n; o += 512) Serial.write(b + o, std::min<size_t>(512, n - o));
  Serial.flush();
}

static void runCommand(String c) {
  c.trim();
  int sp = c.indexOf(' ');
  String cmd = sp < 0 ? c : c.substring(0, sp);
  String arg = sp < 0 ? "" : c.substring(sp + 1);
  if (cmd == "info") {
    static const char *links[] = {"offline", "connecting", "online"};
    Serial.printf("Pusk shop %s, heap %u (block %u, lowest %u), stack left %u, wifi %s %s %d dBm, catalog %u rows %u bytes, screen %d, frame %u ms\n",
                  SHOP_VERSION, (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMaxAllocHeap(), (unsigned)ESP.getMinFreeHeap(),
                  (unsigned)uxTaskGetStackHighWaterMark(NULL), links[S.link], S.ssid.c_str(), S.rssi, (unsigned)C.size(), (unsigned)C.memory(),
                  (int)S.screen, (unsigned)frameMs);
  } else if (cmd == "key") {
    cmdKey(arg);
  } else if (cmd == "text") {  // characters exactly as given, as if typed into a field
    for (size_t i = 0; i < arg.length(); i++) injected.push_back({(uint8_t)tolower(arg[i]), (uint8_t)arg[i]});
    Serial.println("OK");
  } else if (cmd == "sel") {
    S.sel = arg.toInt();
    dirty = true;
    Serial.println("OK");
  } else if (cmd == "shot") {
    cmdShot();
  } else if (cmd == "nets") {
    for (auto &n : S.nets) Serial.printf("%d\t%s\t%s\t%s\n", n.rssi, n.secured ? "lock" : "open", n.known ? "known" : "-", n.ssid.c_str());
    Serial.println("END");
  } else if (cmd == "diag") {  // what the radio says
    Serial.printf("mode %d status %d scan %d (%u ms) reason %d known %u pending %d heap %u; start: radio %u, catalog %u, all %u ms\n",
                  (int)WiFi.getMode(), (int)WiFi.status(), (int)WiFi.scanComplete(), (unsigned)scanTook, (int)wifiReason,
                  (unsigned)known.size(), (int)pending, (unsigned)ESP.getFreeHeap(), (unsigned)tRadio, (unsigned)tCatalog,
                  (unsigned)tSetup);
  } else if (cmd == "have" && S.screen == shop::DETAILS) {  // test: as if the opened firmware were downloaded to this file
    have.erase(std::remove_if(have.begin(), have.end(), [&](const Have &h) { return h.fid == S.item.fid; }), have.end());
    have.push_back({S.item.fid, S.item.latest.file, S.item.latest.version, arg.c_str()});
    saveHave();
    refreshFlags();
    dirty = true;
    Serial.println("OK");
  } else if (cmd == "quit") {
    exitToLauncher();
  } else if (cmd.length()) {
    Serial.println("ERR unknown command");
  }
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

void setup() {
  Serial.setRxBufferSize(4096);
  Serial.begin(115200);

  // The look follows the launcher's settings.
  Preferences launcher;
  launcher.begin("pusk", true);
  S.accent = launcher.getUChar("accent", 0);
  uint8_t bright = std::min<uint8_t>(4, launcher.getUChar("bright", 3));
  launcher.end();
  prefs.begin("puskshop", false);
  S.sort = (cat::Catalog::Sort)(prefs.getUChar("sort", 0) % 3);

  lcd.init();
  lcd.setRotation(1);
  canvas.setColorDepth(16);
  canvas.createSprite(kit::W, kit::H);
  shop::begin(&canvas);
  S.cat = &C;
  busy(kit::IC_SHOP, "", "Shop", "Opening the catalog");
  lcd.setBrightness(kit::backlightLevel(bright));
  bool adv = kbd.begin();
  // On the ADV most catalog firmware does not understand the keyboard: show what says it does,
  // unless asked otherwise. The original Cardputer runs nearly all of it.
  S.advOnly = prefs.getBool("adv", adv);
  readBattery();

  if (adv) {  // the Cap LoRa-1262 shares the card's bus: keep its radio deselected (GPIO5)
    pinMode(5, OUTPUT);
    digitalWrite(5, HIGH);
  }
  sdSPI.begin(40, 39, 14, 12);
  if (!(SD.begin(12, sdSPI, 40000000) || SD.begin(12, sdSPI, 20000000) || SD.begin(12, sdSPI, 4000000))) {
    S.screen = shop::CATALOG;
    message(kit::T_ERROR, "No SD card", "The shop saves firmware to the card. Insert one and open the shop again.");
    exitToLauncher();
  }
  if (!SD.exists("/pusk")) SD.mkdir("/pusk");
  if (!SD.exists(SHOP_DIR)) SD.mkdir(SHOP_DIR);
  if (!SD.exists(APPS_DIR)) SD.mkdir(APPS_DIR);
  loadHave();
  uint32_t t = millis();
  bool haveCatalog = loadCatalog();
  tCatalog = millis() - t;
  S.screen = shop::CATALOG;
  shop::snap();

  WiFi.onEvent(wifiEvent);
  loadKnown();
  autoConnect();
  if (!haveCatalog) {
    // Nothing to show yet: the first thing to do is to get the list.
    pending = P_REFRESH;
    if (S.link == shop::OFFLINE && !S.scanning) openWifi();
  }
  tSetup = millis();
}

void loop() {
  serialLoop();
  Key k;
  if (nextKey(k)) handleKey(k);

  wifiPoll();
  bool wasScanning = S.scanning;
  scanPoll();
  if (wasScanning && !S.scanning && S.link == shop::OFFLINE && S.screen != shop::WIFI && S.screen != shop::PASSWORD) autoPick();
  if (S.link == shop::ONLINE && pending == P_REFRESH && S.screen == shop::CATALOG && S.overlay == shop::NONE) runPending();

  if (millis() - lastBat > 15000) {
    lastBat = millis();
    readBattery();
  }
  if (dirty || moving) show();
  delay(moving ? 1 : 5);
}
