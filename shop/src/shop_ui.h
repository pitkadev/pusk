// Every screen of the shop: the catalog with its search, a firmware's page, Wi-Fi networks, the
// password field, progress. Portable like the kit it is built from (see sim/).
#pragma once
#include <stdint.h>

#include <string>
#include <vector>

#include "catalog.h"
#include "kit.h"

namespace shop {

using namespace kit;

enum Screen : uint8_t { CATALOG, DETAILS, WIFI, PASSWORD, BUSY };
enum Overlay : uint8_t { NONE, SHEET, DIALOG };
enum Link : uint8_t { OFFLINE, CONNECTING, ONLINE };

enum Action : uint8_t {
  A_NONE,
  A_GET,       // download the newest version (or again)
  A_RUN,       // hand the downloaded firmware to Pusk to start
  A_DELETE,    // delete the downloaded file
  A_VERSIONS,  // list older versions
  A_SORT,      // next sort order
  A_ADV,       // toggle "only for the ADV"
  A_REFRESH,   // download the catalog again
  A_WIFI,      // open the networks
  A_SCAN,
  A_FORGET,
  A_DISCONNECT,
  A_EXIT,      // back to Pusk
  A_CANCEL,    // dialog: stop what is going on
  A_VERSION = 100,  // + index into Item::older
};

struct Net {
  std::string ssid;
  int rssi = -100;
  bool secured = true;
  bool known = false;  // its password is saved
};

// Something that takes a while: connecting, loading the catalog, a download.
struct Busy {
  char icon = 0;         // or tile, if set, shows that firmware's tile
  std::string tile;
  std::string title, detail;
  std::string note;      // the small second line at the right: speed
  uint32_t done = 0, total = 0;  // total 0: no telling how long
};

struct State {
  int battery = -1;
  uint8_t accent = 0;
  Link link = OFFLINE;
  int rssi = -100;
  std::string ssid;  // the network in use

  Screen screen = CATALOG;
  Overlay overlay = NONE;

  // The catalog and what the list shows of it.
  cat::Catalog *cat = nullptr;
  std::string query;
  int sel = 0;
  cat::Catalog::Sort sort = cat::Catalog::POPULAR;
  bool advOnly = true;

  // The opened firmware.
  cat::Item item;
  uint8_t itemFlags = 0;     // cat::Catalog::INSTALLED, UPDATE
  std::string haveVersion;   // the version on the card
  int scroll = 0;            // first description line shown

  std::vector<Net> nets;
  bool scanning = false;
  int netSel = 0;

  std::string pass;
  bool passShown = true;
  uint8_t shift = 0;      // 0 off, 1 next character, 2 caps lock
  std::string passNote;   // what went wrong last time

  Busy busy;

  std::string menuTitle;
  std::vector<MenuItem> menu;
  int menuSel = 0;
  Dialog dlg;

  char toastIcon = 0;
  std::string toast;
  uint32_t toastStart = 0;
};

void begin(LGFX_Sprite *canvas);
// Draws the screen. True while something is still moving.
bool draw(State &s, uint32_t now);
void snap();
void toast(State &s, char icon, const std::string &text, uint32_t now);

std::vector<MenuItem> catalogMenu(const State &s);
std::vector<MenuItem> detailsMenu(const State &s);
std::vector<MenuItem> versionsMenu(const State &s);
std::vector<MenuItem> wifiMenu(const State &s);
const char *getLabel(const State &s);  // what Enter does on the firmware's page
int maxScroll(const State &s);         // how far the description scrolls
std::string sizeText(uint32_t bytes);

}  // namespace shop
