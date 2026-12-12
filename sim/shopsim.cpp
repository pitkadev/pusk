// Renders the shop's screens on a PC: shopsim <catalog.tsv> <out dir> writes shop-*.ppm.
#include <stdio.h>

#include <fstream>
#include <string>

#include "shop_ui.h"

static LGFX_Sprite canvas;
static std::string outDir;
static uint32_t now = 1000;

static void save(const std::string &name) {
  FILE *f = fopen((outDir + "/shop-" + name + ".ppm").c_str(), "wb");
  fprintf(f, "P6\n%d %d\n255\n", kit::W, kit::H);
  for (int y = 0; y < kit::H; y++)
    for (int x = 0; x < kit::W; x++) {
      auto c = canvas.readPixelValue(x, y);
      uint16_t v = (uint16_t)((c >> 8) | (c << 8));
      uint8_t rgb[3] = {(uint8_t)(((v >> 11) & 31) * 255 / 31), (uint8_t)(((v >> 5) & 63) * 255 / 63), (uint8_t)((v & 31) * 255 / 31)};
      fwrite(rgb, 1, 3, f);
    }
  fclose(f);
}

// Draws for a while (some screens never stop moving), then saves.
static void settle(shop::State &s, const std::string &name, int frames = 30) {
  for (int i = 0; i < frames; i++) {
    now += 16;
    shop::draw(s, now);
  }
  save(name);
}

int main(int argc, char **argv) {
  if (argc < 3) return fprintf(stderr, "usage: shopsim catalog.tsv outdir\n"), 2;
  outDir = argv[2];
  canvas.setColorDepth(16);
  canvas.createSprite(kit::W, kit::H);
  shop::begin(&canvas);

  cat::Catalog c;
  std::vector<std::string> lines;
  {
    std::ifstream f(argv[1], std::ios::binary);
    std::string line;
    uint32_t off = 0;
    while (std::getline(f, line)) {
      if (c.add(line, off) >= 0) lines.push_back(line);
      off += line.size() + 1;
    }
  }
  c.setFlags(1, c.flags(1) | cat::Catalog::INSTALLED);                          // Bruce
  c.setFlags(3, c.flags(3) | cat::Catalog::INSTALLED | cat::Catalog::UPDATE);   // NEMO

  shop::State s;
  s.battery = 86;
  s.cat = &c;
  s.link = shop::ONLINE;
  s.rssi = -55;
  s.ssid = "HomeNet";
  auto open = [&](int pos) {
    s.sel = pos;
    size_t r = c.at(pos);
    cat::fromLine(lines[r], s.item);
    s.itemFlags = c.flags(r);
    s.haveVersion = s.itemFlags & cat::Catalog::UPDATE ? "3.1.0" : s.item.latest.version;
    s.scroll = 0;
    s.screen = shop::DETAILS;
  };

  c.query("", s.sort, false);
  shop::snap();
  settle(s, "01-catalog");
  s.sel = 3;
  settle(s, "02-catalog-update");
  s.sel = 9;
  settle(s, "03-catalog-scrolled");
  s.query = "mesh";
  c.query(s.query, s.sort, false);
  s.sel = 0;
  settle(s, "04-search");
  s.query = "zzzz";
  c.query(s.query, s.sort, false);
  settle(s, "05-search-none");
  s.query = "";
  c.query("", s.sort, false);
  s.sel = 0;
  s.overlay = shop::SHEET;
  s.menuTitle = "Shop";
  s.menu = shop::catalogMenu(s);
  settle(s, "06-catalog-menu");
  s.overlay = shop::NONE;

  open(0);
  shop::snap();
  settle(s, "10-details");
  s.scroll = 2;
  settle(s, "11-details-scrolled");
  open(1);
  settle(s, "12-details-installed");
  open(3);
  settle(s, "13-details-update");
  s.overlay = shop::SHEET;
  s.menuTitle = s.item.name;
  s.menu = shop::detailsMenu(s);
  settle(s, "14-details-menu");
  s.menu = shop::versionsMenu(s);
  s.menuTitle = "Versions";
  settle(s, "15-versions");
  s.overlay = shop::DIALOG;
  s.dlg = kit::Dialog();
  s.dlg.icon = kit::IC_CHECK;
  s.dlg.tone = kit::T_OK;
  s.dlg.title = "Downloaded";
  s.dlg.body = "NEMO.bin (1.2 MB) is on the card now. Start it?";
  s.dlg.yes = "Start";
  s.dlg.no = "Later";
  settle(s, "16-done-dialog");
  s.dlg = kit::Dialog();
  s.dlg.icon = kit::IC_WARN;
  s.dlg.tone = kit::T_WARN;
  s.dlg.title = "Has its own files";
  s.dlg.body = "This firmware carries a partition with its own files. Pusk installs only the program: some features may not work.";
  s.dlg.yes = "Download";
  s.dlg.no = "Cancel";
  settle(s, "17-data-dialog");
  s.overlay = shop::NONE;

  s.screen = shop::WIFI;
  s.nets.clear();
  s.scanning = true;
  shop::snap();
  settle(s, "20-wifi-scanning");
  s.scanning = false;
  settle(s, "21-wifi-none");
  s.nets = {{"HomeNet", -48, true, true},     {"Keenetic-4821", -63, true, false}, {"TP-Link_Guest", -70, false, false},
            {"Very long name of the network next door 5G", -74, true, false}, {"HomeNet_1F3A", -80, true, true},
            {"dlink", -86, true, false},      {"AndroidAP", -88, true, false}};
  s.netSel = 1;
  settle(s, "22-wifi");
  s.netSel = 6;
  s.link = shop::OFFLINE;
  settle(s, "23-wifi-offline-end");
  s.overlay = shop::SHEET;
  s.netSel = 0;
  s.menuTitle = "Wi-Fi";
  s.menu = shop::wifiMenu(s);
  settle(s, "24-wifi-menu");
  s.overlay = shop::NONE;

  s.screen = shop::PASSWORD;
  s.ssid = "Keenetic-4821";
  s.pass = "";
  settle(s, "30-password-empty");
  s.pass = "correct horse";
  s.shift = 1;
  settle(s, "31-password");
  s.pass = "a-very-long-password-that-does-not-fit-in-the-box-1234567890";
  s.shift = 2;
  s.passNote = "Wrong password";
  settle(s, "32-password-long-error");
  s.passShown = false;
  s.pass = "secret123";
  s.shift = 0;
  s.passNote = "";
  settle(s, "33-password-hidden");

  s.screen = shop::BUSY;
  s.link = shop::CONNECTING;
  s.busy = shop::Busy();
  s.busy.icon = kit::IC_WIFI;
  s.busy.title = "Connecting";
  s.busy.detail = "Keenetic-4821";
  settle(s, "40-busy-connect", 20);
  s.link = shop::ONLINE;
  s.busy = shop::Busy();
  s.busy.icon = kit::IC_SYNC;
  s.busy.title = "Catalog";
  s.busy.detail = "Downloading the firmware list";
  s.busy.done = 1250000;
  s.busy.total = 2994436;
  s.busy.note = "310 KB/s";
  settle(s, "41-busy-sync");
  s.busy = shop::Busy();
  s.busy.tile = "Bruce";
  s.busy.title = "Bruce";
  s.busy.detail = "Downloading · 1.16.1";
  s.busy.done = 1650000;
  s.busy.total = 4101424;
  s.busy.note = "420 KB/s · ~6 s";
  settle(s, "42-busy-download");

  s.screen = shop::CATALOG;
  s.cat = nullptr;
  s.link = shop::OFFLINE;
  shop::snap();
  settle(s, "50-no-catalog");
  s.cat = &c;
  c.query("", s.sort, true);
  s.sel = 4;
  s.link = shop::ONLINE;
  shop::toast(s, kit::IC_CHECK, "Catalog updated: 710", now);
  settle(s, "51-adv-only-toast");
  return 0;
}
