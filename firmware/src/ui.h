// Everything Pusk shows on the screen: the app list, the action menu, dialogs, settings, help
// and the install progress. This part knows nothing about the hardware, so it also builds on a PC
// (see sim/), where every screen can be rendered to a picture without the device.
#pragma once
#include <stdint.h>

#include <string>
#include <vector>

#include "kit.h"

namespace ui {

using namespace kit;

struct App {
  std::string name, version;
  std::string path;       // file on the SD card; empty when the firmware is only in flash
  uint32_t size = 0;      // image bytes
  uint32_t flashOff = 0;  // where it is cached
  bool cached = false;    // in flash: starts at once
  bool onSd = false;
  bool pinned = false;
  bool shop = false;      // the shop of Pusk: it has a name and an icon of its own
};

enum Screen : uint8_t { LIST, MENU, INFO, DIALOG, SETTINGS, HELP };

enum Action : uint8_t {
  A_NONE,
  A_RUN,
  A_PIN,       // pin or unpin
  A_CACHE,     // copy into flash without starting
  A_UNCACHE,   // remove from flash
  A_DELETE,    // delete the file from the SD card
  A_INFO,
  A_RESCAN,
  A_SETTINGS,
  A_HELP,
  A_USB,       // hand the SD card to the computer as a USB drive
};

struct Settings {
  uint8_t brightness = 3;  // 0..4
  uint8_t accent = 0;      // colour theme
  uint8_t sort = 0;        // 0: by name, 1: recently used first
  uint8_t autostart = 0;   // 0: off, 1..3: start the last app after 3 / 5 / 10 s
  uint8_t sleep = 1;       // dim the screen after 30 s / 1 min / 5 min / never
};
enum { SET_BRIGHTNESS, SET_ACCENT, SET_SORT, SET_AUTOSTART, SET_SLEEP, SET_COUNT };

const char *settingName(int i);
std::string settingValue(int i, const Settings &s);
void settingStep(int i, Settings &s, int dir);  // dir: -1 / +1, wraps (brightness stops at the ends)
uint8_t backlight(const Settings &s);           // 0..255
uint32_t sleepMs(const Settings &s);            // 0: never
uint32_t autostartMs(const Settings &s);        // 0: off

struct State {
  // What there is.
  std::vector<App> apps;
  bool sdOk = true;
  bool layoutOk = true;
  std::string layoutErr;
  uint32_t cacheUsed = 0, cacheTotal = 0;
  int battery = -1;  // percent, -1: unknown
  Settings set;
  std::string version;

  // Where the user is.
  Screen screen = LIST;
  int sel = 0;  // selected app
  std::vector<MenuItem> menu;
  int menuSel = 0;
  int setSel = 0;
  Dialog dlg;

  // A short note at the bottom of the screen.
  char toastIcon = 0;
  std::string toast;
  uint32_t toastStart = 0;

  // Countdown to starting the selected app by itself; 0: none.
  uint32_t autoStart = 0, autoMs = 0;
};

void begin(LGFX_Sprite *canvas);

// Draws the current screen into the canvas. Returns true while something is still moving, so
// the caller should draw again soon.
bool draw(State &s, uint32_t now);
// Jumps every animation to its end (after the list was rebuilt).
void snap();

void drawProgress(const State &s, const App &a, const char *stage, uint32_t done, uint32_t total, uint32_t ms);
void drawLaunch(const State &s, const App &a);
// The card is a USB drive of the computer. USB_ASK: Esc was pressed with files written but the
// drive not ejected on the computer.
enum UsbStage : uint8_t { USB_ON, USB_ASK, USB_LEAVING };
void drawUsb(const State &s, uint32_t writtenKb, bool busy, UsbStage stage);

void toast(State &s, char icon, const std::string &text, uint32_t now);
std::vector<MenuItem> appMenu(const State &s);
std::string sizeText(uint32_t bytes);
uint32_t installMs(uint32_t bytes);  // rough time to copy an image of this size from SD


}  // namespace ui
