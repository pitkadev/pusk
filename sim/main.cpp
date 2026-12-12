// Renders the Pusk screens on a PC: sim <out dir> writes one .ppm per scene.
#include <stdio.h>
#include <string>

#include "ui.h"

static LGFX_Sprite canvas;
static std::string outDir;

static void save(const std::string &name) {
  std::string p = outDir + "/" + name + ".ppm";
  FILE *f = fopen(p.c_str(), "wb");
  fprintf(f, "P6\n%d %d\n255\n", ui::W, ui::H);
  for (int y = 0; y < ui::H; y++)
    for (int x = 0; x < ui::W; x++) {
      auto c = canvas.readPixelValue(x, y);  // swapped RGB565
      uint16_t v = (uint16_t)((c >> 8) | (c << 8));
      uint8_t rgb[3] = {(uint8_t)(((v >> 11) & 31) * 255 / 31), (uint8_t)(((v >> 5) & 63) * 255 / 63), (uint8_t)((v & 31) * 255 / 31)};
      fwrite(rgb, 1, 3, f);
    }
  fclose(f);
}

static uint32_t now = 1000;

// Draws until nothing moves, then saves.
static void settle(ui::State &s, const std::string &name) {
  for (int i = 0; i < 200; i++) {
    now += 16;
    if (!ui::draw(s, now) && i > 2) break;
    if (!s.toast.empty() && now - s.toastStart > 600) break;
    if (s.autoMs && i > 20) break;
  }
  save(name);
}

static ui::App app(const char *name, const char *ver, uint32_t size, bool cached, bool onSd, bool pinned = false) {
  ui::App a;
  a.name = name;
  a.version = ver;
  a.size = size;
  a.cached = cached;
  a.onSd = onSd;
  a.pinned = pinned;
  a.path = onSd ? std::string("/apps/") + name + ".bin" : "";
  a.flashOff = 0x160000;
  return a;
}

static ui::State base() {
  ui::State s;
  s.version = "2.0";
  s.battery = 86;
  s.cacheUsed = 7208960;
  s.cacheTotal = 7274496;
  s.apps = {app("Pult", "1.0.0", 976640, true, true),
            app("Bruce-1.16.1", "idf-master-104-g43a8f6d-dirty", 4101424, true, true),
            app("GPSMap", "1.1", 611600, true, true, true),
            app("MeshCore", "esp-idf: v4.4.7 38eeba213a", 1421008, false, true)};
  s.sel = 1;
  return s;
}

static ui::State many() {
  ui::State s = base();
  s.apps.push_back(app("Marauder-ESP32-v1.4.2-cardputer-adv", "v1.4.2", 2101424, false, true));
  s.apps.push_back(app("NEMO", "2.7.0", 1301424, true, false));
  s.apps.push_back(app("Doom", "", 3301424, false, true, true));
  s.apps.push_back(app("evil-portal", "0.3", 901424, false, true));
  s.apps.push_back(app("UserDemo", "1.0", 81424, true, true));
  return s;
}

int main(int argc, char **argv) {
  outDir = argc > 1 ? argv[1] : "out";
  canvas.setColorDepth(16);
  canvas.createSprite(ui::W, ui::H);
  ui::begin(&canvas);

  {
    ui::State s = base();
    ui::snap();
    settle(s, "01-list");
    s.sel = 3;
    settle(s, "02-list-sd");
    // a frame in the middle of the move
    s.sel = 2;
    now += 16; ui::draw(s, now);
    now += 16; ui::draw(s, now);
    now += 16; ui::draw(s, now);
    save("03-list-moving");
    settle(s, "04-list-pinned");
  }
  {
    ui::State s = many();
    ui::snap();
    s.sel = 4;
    settle(s, "05-many");
    s.sel = 8;
    settle(s, "06-many-end");
    s.sel = 5;
    settle(s, "07-many-flashonly");
    s.sel = 6;
    settle(s, "08-many-cyr");
  }
  {
    ui::State s = base();
    ui::snap();
    settle(s, "x");
    s.menu = ui::appMenu(s);
    s.screen = ui::MENU;
    now += 16; ui::draw(s, now);
    now += 16; ui::draw(s, now);
    now += 16; ui::draw(s, now);
    save("10-menu-opening");
    settle(s, "11-menu");
    s.menuSel = 4;
    settle(s, "12-menu-danger");
    s.menuSel = 7;
    settle(s, "13-menu-end");
    s.sel = 3;
    s.menu = ui::appMenu(s);
    s.menuSel = 2;
    settle(s, "14-menu-sd");
  }
  {
    ui::State s = base();
    ui::snap();
    settle(s, "x");
    s.screen = ui::DIALOG;
    s.dlg = ui::Dialog();
    s.dlg.icon = ui::IC_REMOVE;
    s.dlg.title = "Unload it?";
    s.dlg.body = "Bruce-1.16.1 stays on the card and can be started again.";
    s.dlg.yes = "Unload";
    s.dlg.no = "Cancel";
    settle(s, "20-dialog-uncache");
    s.dlg.icon = ui::IC_DELETE;
    s.dlg.tone = ui::T_ERROR;
    s.dlg.title = "Delete the file?";
    s.dlg.body = "The file /apps/Bruce-1.16.1.bin will be deleted from the SD card for good.";
    s.dlg.yes = "Delete";
    s.dlg.focusYes = false;
    settle(s, "21-dialog-delete");
    s.dlg = ui::Dialog();
    s.dlg.icon = ui::IC_ERROR;
    s.dlg.tone = ui::T_ERROR;
    s.dlg.title = "Does not fit";
    s.dlg.body = "Not enough room: pinned apps are in the way. Unpin something or remove it from memory.";
    s.dlg.yes = "OK";
    settle(s, "22-dialog-error");
    s.dlg.body = "";
    s.dlg.title = "A short message";
    s.dlg.tone = ui::T_OK;
    s.dlg.icon = ui::IC_CHECK;
    settle(s, "23-dialog-short");
  }
  {
    ui::State s = base();
    ui::snap();
    s.screen = ui::INFO;
    settle(s, "30-info");
    s.sel = 3;
    settle(s, "31-info-sd");
    s.screen = ui::SETTINGS;
    settle(s, "32-settings");
    s.setSel = 1;
    s.set.accent = 1;
    settle(s, "33-settings-blue");
    s.setSel = 3;
    s.set.autostart = 1;
    settle(s, "34-settings-auto");
    s.screen = ui::HELP;
    settle(s, "35-help");
    s.screen = ui::LIST;
    ui::snap();
    settle(s, "36-list-blue");
    s.set.accent = 2;
    settle(s, "37-list-green");
    s.set.accent = 3;
    settle(s, "38-list-pink");
    s.set.accent = 4;
    settle(s, "39-list-lilac");
  }
  {
    ui::State s = base();
    ui::drawProgress(s, s.apps[1], "Writing", 0, 4101424, 0);
    save("40-progress-0");
    ui::drawProgress(s, s.apps[1], "Writing", 1701424, 4101424, 8200);
    save("41-progress");
    ui::drawProgress(s, s.apps[1], "Verifying", 4101424, 4101424, 19800);
    save("42-progress-done");
    ui::drawProgress(s, s.apps[1], "Compacting memory", 2101424, 5505024, 9800);
    save("43-compact");
    ui::drawLaunch(s, s.apps[1]);
    save("44-launch");
    ui::drawLaunch(s, s.apps[2]);
    save("45-launch2");
    ui::drawUsb(s, 0, false, ui::USB_ON);
    save("46-usb");
    ui::drawUsb(s, 4300, true, ui::USB_ON);
    save("47-usb-busy");
    ui::drawUsb(s, 4300, false, ui::USB_ASK);
    save("49-usb-ask");
    ui::drawUsb(s, 4300, false, ui::USB_LEAVING);
    save("48-usb-done");
  }
  {
    ui::State s = base();
    ui::snap();
    s.apps.clear();
    s.sdOk = false;
    settle(s, "50-nosd");
    s.sdOk = true;
    settle(s, "51-empty");
    s.layoutOk = false;
    s.layoutErr = "The partition table is damaged";
    settle(s, "52-layout");
  }
  {
    ui::State s = base();
    ui::snap();
    settle(s, "x");
    ui::toast(s, ui::IC_PIN, "Pinned: Bruce-1.16.1", now);
    settle(s, "60-toast");
    s.toast.clear();
    s.autoMs = 5000;
    s.autoStart = now;
    settle(s, "61-autostart");
    s.autoMs = 0;
    s.battery = 9;
    settle(s, "62-lowbat");
  }
  {
    ui::State s = base();
    ui::App shop = app("Shop", "", 1235680, true, true);
    shop.shop = true;
    shop.path = "/pusk/shop.bin";
    s.apps.push_back(shop);
    ui::snap();
    s.sel = 3;
    settle(s, "70-shop-row");
    s.sel = 4;
    settle(s, "71-shop-selected");
    s.apps[4].cached = false;
    settle(s, "72-shop-not-cached");
    s.menu = ui::appMenu(s);
    s.screen = ui::MENU;
    settle(s, "73-shop-menu");
    s.screen = ui::INFO;
    settle(s, "74-shop-info");
    ui::drawProgress(s, s.apps[4], "Writing", 500000, 1235680, 2500);
    save("75-shop-progress");
    ui::drawLaunch(s, s.apps[4]);
    save("76-shop-launch");
  }
  remove((outDir + "/x.ppm").c_str());
  return 0;
}
