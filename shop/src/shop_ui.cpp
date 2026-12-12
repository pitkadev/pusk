#include "shop_ui.h"

#include <math.h>
#include <stdio.h>

#include <algorithm>

#include "fonts_shop.h"

namespace shop {
namespace {

struct Anim {
  ListAnim list;
  SheetAnim sheet;
  float dialog = 0;
  float netHl = 0, netScroll = 0;
  int netTop = 0;
  uint32_t last = 0;
  bool fresh = true;
} an;

const int DESC_LINES = 4, NET_ROWS = 5, NET_ROW = 19;

char linkIcon(const State &s, uint32_t now) {
  if (s.link == OFFLINE) return IC_WIFI_OFF;
  if (s.link == CONNECTING) return (now / 300) % 3 == 0 ? IC_WIFI1 : (now / 300) % 3 == 1 ? IC_WIFI2 : IC_WIFI;
  return s.rssi > -62 ? IC_WIFI : s.rssi > -76 ? IC_WIFI2 : IC_WIFI1;
}

void header(const State &s, const char *title, uint32_t now) {
  kit::header(title, s.battery, linkIcon(s, now), s.link == ONLINE ? TEXT2 : TEXT3);
}

// A small outlined label.
int chip(const char *label, int right, int y, Color c, Color inside = BG) {
  int w = textW(label, F_SMALL) + 8;
  rrect(right - w, y, w, 13, 4, c);
  rrect(right - w + 1, y + 1, w - 2, 11, 3, inside);
  text(label, right - w / 2, y + 11, c, F_SMALL, CENTER);
  return w;
}

std::string dateText(const std::string &iso) { return iso; }  // 2026-09-04: read the same everywhere

// ---------------------------------------------------------------- catalog

void drawRow(void *ctx, int i, int y, int h, float f) {
  const State &s = *(const State *)ctx;
  size_t r = s.cat->at(i);
  uint8_t flags = s.cat->flags(r);
  Color card = selCard();
  if (f > 0.01f) rrect(4, y + 1, W - 12, h - 2, 9, mix(BG, card, f));
  bool big = f > 0.5f;
  const char *name = s.cat->name(r);

  int ts = 16 + (int)lroundf(10 * f);
  tile(name, 8 + (int)lroundf(4 * f), y + (h - ts) / 2, ts, big ? F_TITLE : F_SMALL);

  int right = W - 14;
  int iy = y + (h - 16) / 2;
  if (flags & cat::Catalog::UPDATE) {
    icon(IC_UPDATE, right - 16, iy, accent());
    right -= 20;
  } else if (flags & cat::Catalog::INSTALLED) {
    icon(IC_CHECK, right - 16, iy, GOOD);
    right -= 20;
  }
  // "ADV": plain at the right of a row, a label in the second line of the selected one.
  bool adv = flags & cat::Catalog::ADV;
  int nameRight = right;
  if (adv && !big) {
    text("ADV", right, y + 14, TEXT3, F_SMALL, RIGHT);
    nameRight -= textW("ADV", F_SMALL) + 6;
  }

  int nx = 30 + (int)lroundf(16 * f);
  Font nf = big ? F_TITLE : F_BODY;
  text(fit(name, nameRight - 2 - nx, nf), nx, y + 15 + (int)lroundf(f), mix(TEXT2, TEXT, f), nf);
  if (f < 0.7f) return;
  Color subColor = mix(card, mix(TEXT2, accent(), 0.25f), (f - 0.7f) / 0.3f);
  if (adv) right -= chip("ADV", right, y + h - 17, subColor, mix(BG, card, f)) + 4;
  std::string sub = std::string(s.cat->author(r)) + " · " + cat::countText(s.cat->downloads(r));
  if (textW(sub + " downloads", F_SMALL) <= right - 2 - nx) sub += " downloads";
  text(fit(sub, right - 2 - nx, F_SMALL), nx, y + h - 6, subColor, F_SMALL);
}

bool drawCatalog(State &s, float k, uint32_t now) {
  bool searching = !s.query.empty();
  header(s, searching ? "" : "Shop", now);
  if (searching) {
    // The search field takes the place of the title.
    int w = 102;
    rrect(20, 2, w, 18, 9, SURFACE2);
    icon(IC_SEARCH, 23, 3, TEXT3);
    std::string q = s.query;
    while (q.size() > 1 && textW(q, F_BODY) > w - 34) q.erase(0, 1);
    text(q, 41, 16, TEXT, F_BODY);
    if ((now / 500) % 2 == 0) g->fillRect(42 + textW(q, F_BODY), 5, 1, 12, accent());
    char n[16];
    snprintf(n, sizeof n, "%u", (unsigned)(s.cat ? s.cat->count() : 0));
    text(n, 20 + w + 6, 16, TEXT3, F_SMALL);
  }
  if (!s.cat || !s.cat->size()) {
    emptyState(IC_STORE, TEXT3, "No catalog yet", s.link == ONLINE ? "Enter: download the firmware list" : "Enter: connect to Wi-Fi");
    return false;
  }
  int n = s.cat->count();
  if (!n) {
    emptyState(IC_SEARCH, TEXT3, "Nothing found", s.advOnly ? "The \"ADV only\" filter is on" : "Try another word");
    footer({{"Esc", "Clear"}, {"Tab", "Menu"}});
    return searching;
  }
  bool moving = kit::drawList(an.list, n, s.sel, k, an.fresh, drawRow, &s);
  if (searching)
    footer({{"Esc", "Clear"}, {"Enter", "Open"}});
  else
    footer({{"A-Z", "Search"}, {"Tab", "Menu"}});
  return moving || searching;  // the cursor blinks
}

// ---------------------------------------------------------------- a firmware's page

std::vector<std::string> descLines(const State &s) {
  return wrap(s.item.desc.empty() ? "The author left no description." : s.item.desc, W - 24, F_SMALL);
}

void drawDetails(State &s, uint32_t now) {
  const cat::Item &it = s.item;
  header(s, fit(it.name, 150, F_TITLE).c_str(), now);
  tile(it.name, 8, 26, 30, F_TITLE);

  int right = W - 8;
  if (it.adv) right -= chip("ADV", right, 27, TEXT2) + 4;
  text(fit(it.author, right - 48, F_SMALL), 46, 37, TEXT2, F_SMALL);
  if (s.itemFlags & cat::Catalog::UPDATE)
    text(fit("Update: " + s.haveVersion + " → " + it.latest.version, W - 54, F_SMALL), 46, 51, accent(), F_SMALL);
  else if (s.itemFlags & cat::Catalog::INSTALLED)
    text(fit("On card · version " + s.haveVersion, W - 54, F_SMALL), 46, 51, GOOD, F_SMALL);
  else
    text(fit(it.latest.version + " · " + dateText(it.latest.date) + " · " + cat::countText(it.downloads), W - 54, F_SMALL), 46, 51, TEXT3, F_SMALL);

  auto lines = descLines(s);
  int maxS = std::max(0, (int)lines.size() - DESC_LINES);
  s.scroll = std::max(0, std::min(maxS, s.scroll));
  for (int i = 0; i < DESC_LINES && s.scroll + i < (int)lines.size(); i++) text(lines[s.scroll + i], 10, 73 + i * 13, TEXT2, F_SMALL);
  scrollbar(W - 5, 62, DESC_LINES * 13, s.scroll, DESC_LINES, lines.size());
  footer({{"Enter", getLabel(s)}, {"Tab", "More"}});
}

// ---------------------------------------------------------------- Wi-Fi

bool drawWifi(State &s, float k, uint32_t now) {
  header(s, "Wi-Fi", now);
  int n = s.nets.size();
  if (!n) {
    if (s.scanning)
      emptyState(IC_WIFI, TEXT3, "Looking for networks…", "");
    else
      emptyState(IC_WIFI_OFF, TEXT3, "No networks found", "R: search again");
    return false;
  }
  s.netSel = std::max(0, std::min(n - 1, s.netSel));
  if (s.netSel < an.netTop) an.netTop = s.netSel;
  if (s.netSel > an.netTop + NET_ROWS - 1) an.netTop = s.netSel - NET_ROWS + 1;
  an.netTop = std::max(0, std::min(std::max(0, n - NET_ROWS), an.netTop));
  bool moving = approach(an.netScroll, an.netTop, an.fresh ? 1 : k);
  moving |= approach(an.netHl, s.netSel, an.fresh ? 1 : k);

  const int top = 23;
  g->setClipRect(0, top, W, NET_ROW * NET_ROWS);
  rrect(4, top + (int)lroundf((an.netHl - an.netScroll) * NET_ROW), W - 8 - (n > NET_ROWS ? 6 : 0), NET_ROW, 7, selCard());
  for (int i = 0; i < n; i++) {
    int y = top + (int)lroundf((i - an.netScroll) * NET_ROW);
    if (y + NET_ROW <= top || y >= top + NET_ROW * NET_ROWS) continue;
    const Net &net = s.nets[i];
    bool on = i == s.netSel, used = s.link == ONLINE && net.ssid == s.ssid;
    // The whole fan dimmed, the bars that the signal fills on top of it.
    icon(IC_WIFI, 10, y + 1, OUTLINE);
    icon(net.rssi > -62 ? IC_WIFI : net.rssi > -76 ? IC_WIFI2 : IC_WIFI1, 10, y + 1, used ? GOOD : on ? accent() : TEXT2);
    int right = W - 12 - (n > NET_ROWS ? 6 : 0);
    if (used) {
      text("connected", right, y + 13, GOOD, F_SMALL, RIGHT);
      right -= textW("connected", F_SMALL) + 6;
    } else if (net.known) {
      icon(IC_DONE, right - 16, y + 1, TEXT2);
      right -= 20;
    } else if (net.secured) {
      icon(IC_LOCK, right - 16, y + 1, TEXT3);
      right -= 20;
    }
    text(fit(net.ssid, right - 34, F_BODY), 32, y + 14, on ? TEXT : TEXT2, F_BODY);
  }
  g->clearClipRect();
  if (n > NET_ROWS) scrollbar(W - 6, top + 3, NET_ROW * NET_ROWS - 6, an.netScroll, NET_ROWS, n);
  if (s.scanning)
    footer({{"Enter", "Connect"}, {"Tab", "Menu"}});
  else
    footer({{"Enter", "Connect"}, {"R", "Rescan"}});
  return moving;
}

void drawPassword(State &s, uint32_t now) {
  header(s, "Password", now);
  text(fit("Network " + s.ssid, W - 20, F_SMALL), 10, 37, TEXT2, F_SMALL);

  rrect(8, 44, W - 16, 28, 9, accent());
  rrect(9, 45, W - 18, 26, 8, SURFACE);
  icon(IC_KEY, 15, 50, TEXT3);
  std::string shown = s.pass;
  if (!s.passShown) {
    shown.clear();
    for (size_t i = 0; i < s.pass.size(); i++) shown += "•";
  }
  const int room = W - 16 - 36 - 10;
  while (shown.size() > 1 && textW(shown, F_BODY) > room) shown.erase(0, (uint8_t)shown[0] >= 0xC0 ? 3 : 1);  // show the end
  text(shown, 37, 63, TEXT, F_BODY);
  if ((now / 500) % 2 == 0) g->fillRect(38 + textW(shown, F_BODY), 50, 1, 16, accent());

  if (s.shift) {
    icon(s.shift == 2 ? IC_CAPS : IC_SHIFT, 9, 76, accent());
    text(s.shift == 2 ? "CAPS LOCK" : "capital", 28, 89, accent(), F_SMALL);
  } else {
    text("Aa: capitals and symbols", 10, 89, TEXT3, F_SMALL);
  }
  char n[24];
  snprintf(n, sizeof n, "%u chars", (unsigned)s.pass.size());
  text(n, W - 10, 89, TEXT3, F_SMALL, RIGHT);
  if (!s.passNote.empty()) text(fit(s.passNote, W - 20, F_SMALL), 10, 106, BAD, F_SMALL);
  footer({{"Enter", "Connect"}, {"Tab", s.passShown ? "Hide" : "Show"}});
}

// ---------------------------------------------------------------- waiting

void drawBusy(const State &s, uint32_t now) {
  const Busy &b = s.busy;
  if (!b.tile.empty()) {
    tile(b.tile, 14, 12, 26, F_TITLE);
  } else {
    rrect(14, 12, 26, 26, 8, selCard());
    icon(b.icon ? b.icon : IC_SYNC, 19, 17, accent());
  }
  text(fit(b.title, W - 62, F_TITLE), 48, 25, TEXT, F_TITLE);
  text(fit(b.detail, W - 62, F_SMALL), 48, 38, TEXT2, F_SMALL);

  const int bx = 14, bw = W - 28, by = 95;
  rrect(bx, by, bw, 8, 4, SURFACE2);
  if (b.total) {
    uint32_t done = std::min(b.done, b.total);
    char t[48];
    snprintf(t, sizeof t, "%d%%", (int)((uint64_t)done * 100 / b.total));
    text(t, 13, 86, TEXT, F_BIG);
    text(sizeText(done) + " of " + sizeText(b.total), W - 14, 71, TEXT2, F_SMALL, RIGHT);
    text(b.note, W - 14, 85, TEXT3, F_SMALL, RIGHT);
    int fw = (int)((uint64_t)bw * done / b.total);
    if (fw > 0) rrect(bx, by, std::max(8, fw), 8, 4, accent());
  } else {
    // No telling how long: a piece of the bar runs from side to side.
    if (b.done) text(sizeText(b.done), 14, 85, TEXT2, F_BODY);
    text(b.note, W - 14, 85, TEXT3, F_SMALL, RIGHT);
    float p = (now % 1400) / 1400.0f;
    p = p < 0.5f ? p * 2 : 2 - p * 2;
    rrect(bx + (int)((bw - 56) * p), by, 56, 8, 4, accent());
  }
  footer({{"Esc", "Cancel"}});
}

}  // namespace

// ---------------------------------------------------------------- public

void begin(LGFX_Sprite *canvas) {
  kit::begin(canvas);
  kit::extraIcons(font_icon2, sizeof font_icon2, font_iconbig2, sizeof font_iconbig2);
}

void snap() { an.fresh = true; }

void toast(State &s, char ic, const std::string &t, uint32_t now) {
  s.toastIcon = ic;
  s.toast = t;
  s.toastStart = now;
}

bool draw(State &s, uint32_t now) {
  float dt = now - an.last;
  an.last = now;
  float k = an.fresh ? 1 : 1 - expf(-std::min(dt, 200.0f) / 50.0f);
  bool moving = false;

  setAccent(s.accent);
  g->clearClipRect();
  g->fillSprite(BG);
  switch (s.screen) {
    case CATALOG:
      moving |= drawCatalog(s, k, now);
      break;
    case DETAILS:
      drawDetails(s, now);
      break;
    case WIFI:
      moving |= drawWifi(s, k, now) || s.scanning;
      break;
    case PASSWORD:
      drawPassword(s, now);
      moving = true;  // the cursor blinks
      break;
    case BUSY:
      drawBusy(s, now);
      moving = true;
      break;
  }
  if (s.link == CONNECTING) moving = true;  // its icon is animated

  moving |= approach(an.sheet.shown, s.overlay == SHEET ? 1 : 0, an.fresh ? 1 : k, 0.004f);
  moving |= approach(an.dialog, s.overlay == DIALOG ? 1 : 0, an.fresh ? 1 : k, 0.004f);
  if (an.sheet.shown > 0) {
    bool app = s.screen == DETAILS;
    moving |= drawSheet(an.sheet, s.overlay == SHEET, k, s.menuTitle, app ? s.item.name : "", "", s.menu, s.menuSel);
  }
  if (an.dialog > 0) drawDialog(s.dlg, an.dialog);
  if (s.overlay != NONE) s.toast.clear();
  moving |= kit::drawToast(s.toastIcon, s.toast, s.toastStart, now);
  an.fresh = false;
  return moving;
}

const char *getLabel(const State &s) {
  if (s.itemFlags & cat::Catalog::UPDATE) return "Update";
  if (s.itemFlags & cat::Catalog::INSTALLED) return "Start";
  return "Download";
}

int maxScroll(const State &s) { return std::max(0, (int)descLines(s).size() - DESC_LINES); }

std::vector<MenuItem> catalogMenu(const State &s) {
  static const char *sorts[] = {"Popular first", "Newest first", "A to Z"};
  std::vector<MenuItem> m;
  m.push_back({IC_SORT, sorts[s.sort % 3], A_SORT, false});
  m.push_back({IC_FILTER, s.advOnly ? "ADV only: yes" : "ADV only: no", A_ADV, false});
  m.push_back({IC_SYNC, "Refresh catalog", A_REFRESH, false});
  m.push_back({IC_WIFI, "Wi-Fi", A_WIFI, false});
  m.push_back({IC_EXIT, "Back to Pusk", A_EXIT, false});
  return m;
}

std::vector<MenuItem> detailsMenu(const State &s) {
  std::vector<MenuItem> m;
  bool have = s.itemFlags & cat::Catalog::INSTALLED, update = s.itemFlags & cat::Catalog::UPDATE;
  if (have) m.push_back({IC_PLAY, "Start", A_RUN, false});
  m.push_back({update ? IC_UPDATE : IC_DOWNLOAD, update ? "Update" : have ? "Download again" : "Download", A_GET, false});
  if (!s.item.older.empty()) m.push_back({IC_HISTORY, "Other versions", A_VERSIONS, false});
  if (have) m.push_back({IC_DELETE, "Delete from card", A_DELETE, true});
  return m;
}

std::vector<MenuItem> versionsMenu(const State &s) {
  std::vector<MenuItem> m;
  for (size_t i = 0; i < s.item.older.size(); i++) {
    const cat::Version &v = s.item.older[i];
    m.push_back({IC_DOWNLOAD, v.version + " · " + dateText(v.date), (int)(A_VERSION + i), false});
  }
  return m;
}

std::vector<MenuItem> wifiMenu(const State &s) {
  std::vector<MenuItem> m;
  bool has = s.netSel >= 0 && s.netSel < (int)s.nets.size();
  m.push_back({IC_REFRESH, "Scan for networks", A_SCAN, false});
  if (has && s.nets[s.netSel].known) m.push_back({IC_DELETE, "Forget this network", A_FORGET, true});
  if (s.link != OFFLINE) m.push_back({IC_WIFI_OFF, "Disconnect", A_DISCONNECT, false});
  return m;
}

std::string sizeText(uint32_t bytes) {
  char b[24];
  if (bytes < 1000 * 1024)
    snprintf(b, sizeof b, "%u KB", (unsigned)((bytes + 512) / 1024));
  else
    snprintf(b, sizeof b, "%.1f MB", bytes / 1048576.0);
  return b;
}

}  // namespace shop
