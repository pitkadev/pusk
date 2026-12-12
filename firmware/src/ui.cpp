#include "ui.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include <algorithm>

namespace ui {
namespace {

struct Anim {
  ListAnim list;
  SheetAnim menu;
  float dialog = 0;
  float setHl = 0;
  uint32_t last = 0;
  bool fresh = true;
} an;

// ---------------------------------------------------------------- common parts

void header(const State &s, const char *title) { kit::header(title, s.battery, s.sdOk ? 0 : IC_NO_SD); }

// The shop is a firmware file like the others, but it is shown as a part of Pusk.
std::string shownName(const App &a) { return a.shop ? "Shop" : a.name; }

void appTile(const App &a, int x, int y, int size, Font f) {
  if (!a.shop) return tile(a.name, x, y, size, f);
  rrect(x, y, size, size, size * 3 / 10, accent());
  icon(IC_SHOP, x + (size - 16) / 2, y + (size - 16) / 2, BG);
}

std::string secondsText(uint32_t ms) {
  char b[24];
  snprintf(b, sizeof b, "~%u s", (unsigned)std::max<uint32_t>(1, (ms + 500) / 1000));
  return b;
}

// ---------------------------------------------------------------- the list

void drawRow(const State &s, const App &a, int y, int h, float f) {
  Color card = selCard();
  if (f > 0.01f) rrect(4, y + 1, W - 12, h - 2, 9, mix(BG, card, f));
  bool big = f > 0.5f;

  int ts = 16 + (int)lroundf(10 * f);
  appTile(a, 8 + (int)lroundf(4 * f), y + (h - ts) / 2, ts, big ? F_TITLE : F_SMALL);

  int ix = W - 14 - 16;
  int iy = y + (h - 16) / 2;
  bool orphan = a.cached && !a.onSd && s.sdOk;  // its file is gone from the card
  if (a.cached)
    icon(orphan ? IC_WARN : IC_BOLT, ix, iy, orphan ? WARN : GOOD);
  else
    icon(IC_SD, ix, iy, mix(TEXT3, TEXT2, f));
  if (a.pinned) {
    ix -= 17;
    icon(IC_PIN, ix, iy, mix(TEXT2, WHITE, f));
  }

  int nx = 30 + (int)lroundf(16 * f);
  Font nf = big ? F_TITLE : F_BODY;
  text(fit(shownName(a), ix - 4 - nx, nf), nx, y + 15 + (int)lroundf(f), mix(TEXT2, TEXT, f), nf);
  if (f < 0.7f) return;

  std::string sub = a.cached ? (orphan ? "Memory only" : "In memory") : "On card";
  sub += " · " + sizeText(a.size);
  if (!a.cached) sub += " · " + secondsText(installMs(a.size));
  if (a.shop) sub = a.cached ? "Firmware over Wi-Fi" : "Firmware over Wi-Fi · " + secondsText(installMs(a.size));
  text(fit(sub, ix - 4 - nx, F_SMALL), nx, y + h - 6, mix(card, mix(TEXT2, accent(), 0.25f), (f - 0.7f) / 0.3f), F_SMALL);
}

bool drawList(State &s, float k, uint32_t now) {
  header(s, nullptr);
  if (!s.layoutOk) {
    emptyState(IC_ERROR, BAD, "Flash layout error", s.layoutErr);
    return false;
  }
  int n = s.apps.size();
  if (!n) {
    if (s.sdOk)
      emptyState(IC_SD, TEXT3, "No firmware on the card", "Put .bin files into /apps");
    else
      emptyState(IC_NO_SD, WARN, "No SD card", "Insert a card with firmware");
    footer({{"S", "Settings"}, {"H", "Help"}});
    return false;
  }
  auto row = [](void *ctx, int i, int y, int h, float f) {
    const State &st = *(const State *)ctx;
    drawRow(st, st.apps[i], y, h, f);
  };
  bool moving = kit::drawList(an.list, n, s.sel, k, an.fresh, row, &s);

  if (s.autoMs && s.screen == LIST) {
    uint32_t gone = now - s.autoStart;
    uint32_t left = gone < s.autoMs ? s.autoMs - gone : 0;
    char b[64];
    snprintf(b, sizeof b, "Autostart in %u s", (unsigned)((left + 999) / 1000));
    int w = textW(b, F_SMALL) + 12 + keycapW("Esc") + 4 + textW("Cancel", F_SMALL);
    text(b, (W - w) / 2, H - 6, TEXT, F_SMALL);
    hints({{"Esc", "Cancel"}}, (W - w) / 2 + textW(b, F_SMALL) + 12, H - 17);
    g->fillRect(0, H - 2, W, 2, SURFACE2);
    g->fillRect(0, H - 2, (int)((uint64_t)W * left / s.autoMs), 2, accent());
    return true;
  }
  footer({{"Enter", "Start"}, {"Tab", "Menu"}});
  return moving;
}

// ---------------------------------------------------------------- the action menu (a sheet from below)

bool drawSheet(State &s, float k) {
  bool app = s.sel >= 0 && s.sel < (int)s.apps.size();
  bool shop = app && s.apps[s.sel].shop;
  return kit::drawSheet(an.menu, s.screen == MENU, k, app ? shownName(s.apps[s.sel]) : "Menu", app && !shop ? s.apps[s.sel].name : "",
                        app ? sizeText(s.apps[s.sel].size) : "", s.menu, s.menuSel);
}

// ---------------------------------------------------------------- dialogs

// ---------------------------------------------------------------- pages

void drawInfo(const State &s) {
  header(s, "Details");
  if (s.sel < 0 || s.sel >= (int)s.apps.size()) return;
  const App &a = s.apps[s.sel];
  appTile(a, 10, 26, 30, F_TITLE);
  text(fit(shownName(a), W - 58, F_TITLE), 48, 39, TEXT, F_TITLE);
  text(fit(a.version.empty() ? "ESP32-S3 firmware" : "Version " + a.version, W - 58, F_SMALL), 48, 53, TEXT3, F_SMALL);

  int y = 73;
  auto row = [&](const char *k, const std::string &v, Color c) {
    text(k, 10, y, TEXT3, F_SMALL);
    text(fit(v, W - 84 - 8, F_SMALL), 84, y, c, F_SMALL);
    y += 14;
  };
  row("Size", sizeText(a.size), TEXT);
  row("File", a.onSd ? a.path : s.sdOk ? "not on the card" : "no card inserted", a.onSd ? TEXT : WARN);
  if (a.cached) {
    row("Start", "instant, from memory", GOOD);
    row("Memory", a.pinned ? "loaded, pinned" : "loaded", TEXT);
  } else {
    row("Start", "from card, " + secondsText(installMs(a.size)), TEXT);
    row("Memory", a.pinned ? "not loaded, pinned" : "not loaded", TEXT2);
  }
  footer({{"Esc", "Back"}});
}

const char SET_ICONS[SET_COUNT] = {IC_BRIGHT, IC_PALETTE, IC_SORT, IC_TIMER, IC_SLEEP};
const int SET_ROW = 19, SET_Y = 24;

bool drawSettings(State &s, float k) {
  header(s, "Settings");
  s.setSel = std::max(0, std::min((int)SET_COUNT - 1, s.setSel));
  bool moving = approach(an.setHl, s.setSel, an.fresh ? 1 : k);
  rrect(4, SET_Y + (int)lroundf(an.setHl * SET_ROW), W - 8, SET_ROW, 7, selCard());
  for (int i = 0; i < SET_COUNT; i++) {
    int y = SET_Y + i * SET_ROW;
    bool on = i == s.setSel;
    icon(SET_ICONS[i], 10, y + 1, on ? accent() : TEXT3);
    text(settingName(i), 32, y + 14, on ? TEXT : TEXT2, F_BODY);
    int right = W - 10 - (on ? 14 : 0);
    int left;
    if (i == SET_BRIGHTNESS) {
      left = right - 5 * 9 + 2;
      for (int j = 0; j < 5; j++) rrect(left + j * 9, y + 6, 7, 7, 2, j <= s.set.brightness ? accent() : OUTLINE);
    } else {
      std::string v = settingValue(i, s.set);
      left = right - textW(v, F_BODY);
      text(v, right, y + 14, on ? TEXT : TEXT2, F_BODY, RIGHT);
      if (i == SET_ACCENT) {
        left -= 14;
        g->fillSmoothCircle(left + 5, y + 9, 4, accent());
      }
    }
    if (on) {
      icon(IC_RIGHT, W - 22, y + 1, TEXT2);
      icon(IC_LEFT, left - 16, y + 1, TEXT2);
    }
  }
  footer({{K_LEFT, ""}, {K_RIGHT, "Change"}, {"Esc", "Back"}});
  return moving;
}

void drawHelp(const State &s) {
  header(s, "Help");
  const int step = 15;
  int y = 26;
  hints({{K_UP, ""}, {K_DOWN, "Select"}}, 8, y);
  hints({{"Enter", "Start"}}, 8, y + step);
  hints({{"Tab", "Menu"}}, 8, y + step * 2);
  hints({{"Esc", "Back"}}, 8, y + step * 3);
  hints({{"S", "Settings"}}, 8, y + step * 4);
  hints({{"P", "Pin"}}, 100, y);
  hints({{"D", "Unload"}}, 100, y + step);
  hints({{"I", "Details"}}, 100, y + step * 2);
  hints({{"R", "Refresh list"}}, 100, y + step * 3);
  hints({{"U", "USB drive"}}, 100, y + step * 4);
  g->drawFastHLine(8, 104, W - 16, SURFACE2);
  text("Back here from any app:", 8, 118, TEXT2, F_SMALL);
  text("switch the power off and on.", 8, 131, TEXT2, F_SMALL);
  std::string v = "Pusk " + s.version;
  text(v, W - 8, 118, TEXT3, F_SMALL, RIGHT);
}

bool drawToast(State &s, uint32_t now) {
  if (s.screen == DIALOG || s.screen == MENU) s.toast.clear();  // it would sit on their buttons
  return kit::drawToast(s.toastIcon, s.toast, s.toastStart, now);
}

}  // namespace

// ---------------------------------------------------------------- public

void begin(LGFX_Sprite *canvas) { kit::begin(canvas); }

void snap() { an.fresh = true; }

bool draw(State &s, uint32_t now) {
  float dt = now - an.last;
  an.last = now;
  float k = an.fresh ? 1 : 1 - expf(-std::min(dt, 200.0f) / 50.0f);
  bool moving = false;

  setAccent(s.set.accent);
  g->clearClipRect();
  g->fillSprite(BG);
  switch (s.screen) {
    case INFO:
      drawInfo(s);
      break;
    case SETTINGS:
      moving |= drawSettings(s, k);
      break;
    case HELP:
      drawHelp(s);
      break;
    default:
      moving |= drawList(s, k, now);
      moving |= approach(an.menu.shown, s.screen == MENU ? 1 : 0, an.fresh ? 1 : k, 0.004f);
      moving |= approach(an.dialog, s.screen == DIALOG ? 1 : 0, an.fresh ? 1 : k, 0.004f);
      if (an.menu.shown > 0) moving |= drawSheet(s, k);
      if (an.dialog > 0) drawDialog(s.dlg, an.dialog);
      break;
  }
  if (s.screen != LIST && s.screen != MENU && s.screen != DIALOG) an.menu.shown = an.dialog = 0;
  moving |= drawToast(s, now);
  an.fresh = false;
  return moving;
}

void drawProgress(const State &s, const App &a, const char *stage, uint32_t done, uint32_t total, uint32_t ms) {
  setAccent(s.set.accent);
  g->clearClipRect();
  g->fillSprite(BG);
  appTile(a, 14, 12, 26, F_TITLE);
  text(fit(shownName(a), W - 62, F_TITLE), 48, 25, TEXT, F_TITLE);
  text(stage, 48, 38, TEXT2, F_SMALL);

  if (done > total) done = total;
  int pct = total ? (int)((uint64_t)done * 100 / total) : 0;
  char b[48];
  snprintf(b, sizeof b, "%d%%", pct);
  text(b, 13, 86, TEXT, F_BIG);

  snprintf(b, sizeof b, "%.1f of %.1f MB", done / 1048576.0, total / 1048576.0);
  text(b, W - 14, 71, TEXT2, F_SMALL, RIGHT);
  if (done < total) {
    // Early on the measured speed is noise: start from the usual speed for this size.
    uint32_t left = installMs(total) > ms ? installMs(total) - ms : 0;
    if (done > total / 8 && ms > 1000) left = (uint32_t)((uint64_t)ms * (total - done) / done);
    text(secondsText(left) + " left", W - 14, 85, TEXT3, F_SMALL, RIGHT);
  }

  const int bx = 14, bw = W - 28, by = 95;
  rrect(bx, by, bw, 8, 4, SURFACE2);
  int fw = total ? (int)((uint64_t)bw * done / total) : 0;
  if (fw > 0) rrect(bx, by, std::max(8, fw), 8, 4, accent());

  const char *warn = "Keep the power on";
  int w = 20 + textW(warn, F_SMALL);
  icon(IC_WARN, (W - w) / 2, 111, WARN);
  text(warn, (W - w) / 2 + 20, 124, TEXT2, F_SMALL);
}

void drawLaunch(const State &s, const App &a) {
  setAccent(s.set.accent);
  g->clearClipRect();
  g->fillSprite(BG);
  appTile(a, (W - 36) / 2, 12, 36, F_TITLE);
  text(fit(shownName(a), W - 24, F_TITLE), W / 2, 68, TEXT, F_TITLE, CENTER);
  text("Starting…", W / 2, 85, accent(), F_BODY, CENTER);
  text("Back to the menu:", W / 2, 112, TEXT3, F_SMALL, CENTER);
  text("switch the power off and on", W / 2, 126, TEXT3, F_SMALL, CENTER);
}

void drawUsb(const State &s, uint32_t writtenKb, bool busy, UsbStage stage) {
  setAccent(s.set.accent);
  g->clearClipRect();
  g->fillSprite(BG);
  header(s, "USB drive");
  icon(IC_USB, 12, 27, stage == USB_LEAVING ? TEXT3 : accent(), true);
  if (stage == USB_LEAVING) {
    text("Disconnecting…", 52, 41, TEXT, F_TITLE);
    text("The menu is coming back", 52, 55, TEXT2, F_SMALL);
    return;
  }
  text("Card connected", 52, 41, TEXT, F_TITLE);
  text("as a drive of the computer", 52, 55, TEXT2, F_SMALL);

  char b[64];
  snprintf(b, sizeof b, "%.1f MB written", writtenKb / 1024.0);
  rrect(12, 64, W - 24, 22, 8, SURFACE);
  g->fillSmoothCircle(25, 75, 4, busy ? GOOD : OUTLINE);
  text(busy ? "Transferring…" : "Idle", 37, 80, busy ? TEXT : TEXT2, F_SMALL);
  text(b, W - 22, 80, TEXT2, F_SMALL, RIGHT);

  if (stage == USB_ASK) {
    text("The drive was not ejected:", W / 2, 100, WARN, F_SMALL, CENTER);
    text("files may be incomplete.", W / 2, 113, WARN, F_SMALL, CENTER);
    footer({{"Esc", "Leave anyway"}});
    return;
  }
  text("Put .bin firmware into the apps folder,", W / 2, 100, TEXT3, F_SMALL, CENTER);
  text("then eject the drive.", W / 2, 113, TEXT3, F_SMALL, CENTER);
  footer({{"Esc", "Back to menu"}});
}

void toast(State &s, char ic, const std::string &t, uint32_t now) {
  s.toastIcon = ic;
  s.toast = t;
  s.toastStart = now;
}

std::vector<MenuItem> appMenu(const State &s) {
  std::vector<MenuItem> m;
  if (s.layoutOk && s.sel >= 0 && s.sel < (int)s.apps.size()) {
    const App &a = s.apps[s.sel];
    m.push_back({IC_PLAY, "Start", A_RUN, false});
    m.push_back({a.pinned ? IC_UNPIN : IC_PIN, a.pinned ? "Unpin" : "Pin in memory", A_PIN, false});
    if (a.cached)
      m.push_back({IC_REMOVE, "Unload from memory", A_UNCACHE, false});
    else if (a.onSd)
      m.push_back({IC_DOWNLOAD, "Load into memory", A_CACHE, false});
    m.push_back({IC_INFO, "Details", A_INFO, false});
    if (a.onSd && !a.shop) m.push_back({IC_DELETE, "Delete from card", A_DELETE, true});
  }
  if (s.sdOk) m.push_back({IC_USB, "USB drive", A_USB, false});
  m.push_back({IC_REFRESH, "Refresh list", A_RESCAN, false});
  m.push_back({IC_SETTINGS, "Settings", A_SETTINGS, false});
  m.push_back({IC_HELP, "Help", A_HELP, false});
  return m;
}

std::string sizeText(uint32_t bytes) {
  char b[24];
  if (bytes < 100 * 1024)
    snprintf(b, sizeof b, "%u KB", (unsigned)((bytes + 512) / 1024));
  else
    snprintf(b, sizeof b, "%.1f MB", bytes / 1048576.0);
  return b;
}

// Measured on the device: about 5 s per megabyte, nearly all of it flash erase and write.
uint32_t installMs(uint32_t bytes) { return 600 + (uint32_t)((uint64_t)bytes * 4900 / 1048576); }

// ---------------------------------------------------------------- settings

static const uint32_t SLEEP_MS[] = {30000, 60000, 300000, 0};
static const uint32_t AUTO_MS[] = {0, 3000, 5000, 10000};

const char *settingName(int i) {
  static const char *names[SET_COUNT] = {"Brightness", "Color", "Order", "Autostart", "Dim screen"};
  return i >= 0 && i < SET_COUNT ? names[i] : "";
}

std::string settingValue(int i, const Settings &s) {
  static const char *sleep[] = {"30 s", "1 min", "5 min", "never"};
  static const char *autos[] = {"off", "after 3 s", "after 5 s", "after 10 s"};
  switch (i) {
    case SET_ACCENT: return themeName(s.accent);
    case SET_SORT: return s.sort ? "recent first" : "by name";
    case SET_AUTOSTART: return autos[s.autostart & 3];
    case SET_SLEEP: return sleep[s.sleep & 3];
  }
  return "";
}

void settingStep(int i, Settings &s, int dir) {
  auto cycle = [dir](uint8_t &v, int count) { v = (uint8_t)((v + count + dir) % count); };
  switch (i) {
    case SET_BRIGHTNESS: s.brightness = (uint8_t)std::max(0, std::min(4, (int)s.brightness + dir)); break;
    case SET_ACCENT: cycle(s.accent, themeCount()); break;
    case SET_SORT: cycle(s.sort, 2); break;
    case SET_AUTOSTART: cycle(s.autostart, 4); break;
    case SET_SLEEP: cycle(s.sleep, 4); break;
  }
}

uint8_t backlight(const Settings &s) { return backlightLevel(s.brightness); }
uint32_t sleepMs(const Settings &s) { return SLEEP_MS[s.sleep & 3]; }
uint32_t autostartMs(const Settings &s) { return AUTO_MS[s.autostart & 3]; }

}  // namespace ui
