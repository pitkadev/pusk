// The M5Stack Cardputer (original and ADV): the screen and the keyboard. Included once by each
// firmware's main.cpp (the launcher and the shop).
#pragma once
#define LGFX_USE_V1
#include <Arduino.h>
#include <LovyanGFX.hpp>
#include <Wire.h>

// ---------------------------------------------------------------- display

class LGFX : public lgfx::LGFX_Device {
  lgfx::Panel_ST7789 _panel;
  lgfx::Bus_SPI _bus;
  lgfx::Light_PWM _light;

 public:
  LGFX() {
    auto b = _bus.config();
    b.spi_host = SPI3_HOST;
    b.spi_mode = 0;
    b.freq_write = 40000000;
    b.pin_sclk = 36;
    b.pin_mosi = 35;
    b.pin_miso = -1;
    b.pin_dc = 34;
    _bus.config(b);
    _panel.setBus(&_bus);

    auto p = _panel.config();
    p.pin_cs = 37;
    p.pin_rst = 33;
    p.memory_width = 240;
    p.memory_height = 320;
    p.panel_width = 135;
    p.panel_height = 240;
    p.offset_x = 52;
    p.offset_y = 40;
    p.invert = true;
    p.readable = false;
    _panel.config(p);

    auto l = _light.config();
    l.pin_bl = 38;
    l.freq = 256;
    l.pwm_channel = 7;
    _light.config(l);
    _panel.setLight(&_light);

    setPanel(&_panel);
  }
};

// ---------------------------------------------------------------- keyboard

#define KEY_BACKSPACE 0x08
#define KEY_TAB 0x09
#define KEY_ENTER 0x0d
#define KEY_ESC '`'
#define KEY_FN 0xff
#define KEY_SHIFT 0x81
#define KEY_CTRL 0x80
#define KEY_ALT 0x82
#define KEY_OPT 0x01
// The arrows are printed on these keys.
#define KEY_UP ';'
#define KEY_DOWN '.'
#define KEY_LEFT ','
#define KEY_RIGHT '/'

static const uint8_t KEYMAP[4][14][2] = {
    {{'`', '~'}, {'1', '!'}, {'2', '@'}, {'3', '#'}, {'4', '$'}, {'5', '%'}, {'6', '^'},
     {'7', '&'}, {'8', '*'}, {'9', '('}, {'0', ')'}, {'-', '_'}, {'=', '+'}, {KEY_BACKSPACE, KEY_BACKSPACE}},
    {{KEY_TAB, KEY_TAB}, {'q', 'Q'}, {'w', 'W'}, {'e', 'E'}, {'r', 'R'}, {'t', 'T'}, {'y', 'Y'},
     {'u', 'U'}, {'i', 'I'}, {'o', 'O'}, {'p', 'P'}, {'[', '{'}, {']', '}'}, {'\\', '|'}},
    {{KEY_FN, KEY_FN}, {KEY_SHIFT, KEY_SHIFT}, {'a', 'A'}, {'s', 'S'}, {'d', 'D'}, {'f', 'F'}, {'g', 'G'},
     {'h', 'H'}, {'j', 'J'}, {'k', 'K'}, {'l', 'L'}, {';', ':'}, {'\'', '"'}, {KEY_ENTER, KEY_ENTER}},
    {{KEY_CTRL, KEY_CTRL}, {KEY_OPT, KEY_OPT}, {KEY_ALT, KEY_ALT}, {'z', 'Z'}, {'x', 'X'}, {'c', 'C'}, {'v', 'V'},
     {'b', 'B'}, {'n', 'N'}, {'m', 'M'}, {',', '<'}, {'.', '>'}, {'/', '?'}, {' ', ' '}}};

// Both Cardputers share the layout: 4 rows of 14 keys. The ADV reads it through a TCA8418 on I2C
// (SDA 8, SCL 9); the original Cardputer (v1.0, v1.1) scans a matrix itself: GPIO 8, 9, 11 pick
// one of 8 lines through a 74HC138, GPIO 13, 15, 3, 4, 5, 6, 7 read 7 columns (low = pressed).
// begin() tells them apart by asking for the TCA8418. The matrix part follows M5Stack's
// M5Cardputer library (IOMatrix.cpp, MIT).
class Keyboard {
  static const uint8_t ADDR = 0x34;
  bool adv = false;
  uint8_t held = 0, heldCh = 0;
  uint32_t heldSince = 0, lastRepeat = 0;
  // Shift works held down, and also tapped: one tap shifts the next character, two taps lock
  // capital letters, a third tap unlocks.
  bool shiftHeld = false, shiftUsed = false, shiftNext = false, caps = false;
  // matrix: keys down (bit y * 14 + x), the last scan, when it was
  uint64_t down = 0, seen = 0;
  uint32_t lastScan = 0;

  void wr(uint8_t reg, uint8_t v) {
    Wire.beginTransmission(ADDR);
    Wire.write(reg);
    Wire.write(v);
    Wire.endTransmission();
  }
  uint8_t rd(uint8_t reg) {
    Wire.beginTransmission(ADDR);
    Wire.write(reg);
    Wire.endTransmission(false);
    Wire.requestFrom(ADDR, (uint8_t)1);
    return Wire.available() ? Wire.read() : 0;
  }

  // One key at (x, y) went down or up. True (with code and ch) for a key press to report.
  bool event(uint8_t x, uint8_t y, bool isDown, uint8_t &code, uint8_t &ch) {
    if (x >= 14 || y >= 4) return false;
    uint8_t base = KEYMAP[y][x][0];
    if (base == KEY_SHIFT) {
      if (isDown) {
        shiftHeld = true;
        shiftUsed = false;
      } else {
        shiftHeld = false;
        if (!shiftUsed) {
          if (caps) caps = false;
          else if (shiftNext) shiftNext = false, caps = true;
          else shiftNext = true;
        }
      }
      return false;
    }
    if (base == KEY_FN || base == KEY_CTRL || base == KEY_ALT || base == KEY_OPT) return false;
    if (!isDown) {
      if (held == base) held = 0;
      return false;
    }
    bool shifted = shiftHeld || shiftNext || (caps && isalpha(base));
    if (shiftHeld) shiftUsed = true;
    shiftNext = false;
    held = base;
    heldCh = KEYMAP[y][x][shifted ? 1 : 0];
    heldSince = lastRepeat = millis();
    code = base;
    ch = heldCh;
    return true;
  }

  static const uint8_t OUT_PINS[3], IN_PINS[7];

  uint64_t scanMatrix() {
    uint64_t keys = 0;
    for (int line = 0; line < 8; line++) {
      for (int b = 0; b < 3; b++) digitalWrite(OUT_PINS[b], (line >> b) & 1);
      delayMicroseconds(2);
      for (int j = 0; j < 7; j++) {
        if (digitalRead(IN_PINS[j])) continue;
        int x = line > 3 ? j * 2 : j * 2 + 1;
        int y = 3 - (line > 3 ? line - 4 : line);
        keys |= 1ULL << (y * 14 + x);
      }
    }
    return keys;
  }

  bool pollMatrix(uint8_t &code, uint8_t &ch) {
    uint32_t now = millis();
    if (now - lastScan < 8) return false;
    lastScan = now;
    uint64_t keys = scanMatrix();
    // A key counts once two scans in a row agree (debounce).
    uint64_t stable = ~(keys ^ seen);
    seen = keys;
    uint64_t changed = (keys ^ down) & stable;
    while (changed) {
      int i = __builtin_ctzll(changed);
      changed &= changed - 1;
      bool isDown = (keys >> i) & 1;
      down ^= 1ULL << i;
      if (event(i % 14, i / 14, isDown, code, ch)) return true;
    }
    return false;
  }

  bool pollTca(uint8_t &code, uint8_t &ch) {
    while (rd(0x03) & 0x0F) {
      uint8_t raw = rd(0x04);
      if (!raw) break;
      uint8_t n = (raw & 0x7F) - 1;
      uint8_t r = n / 10, c = n % 10;
      if (event(r * 2 + (c > 3 ? 1 : 0), c % 4, raw & 0x80, code, ch)) {
        wr(0x02, 0x01);
        return true;
      }
    }
    wr(0x02, 0x01);
    return false;
  }

 public:
  // Starts the keyboard. True on a Cardputer ADV.
  bool begin() {
    Wire.begin(8, 9, 400000);
    Wire.beginTransmission(ADDR);
    adv = Wire.endTransmission() == 0;
    if (!adv) {
      Wire.end();
      for (uint8_t p : OUT_PINS) {
        pinMode(p, OUTPUT);
        digitalWrite(p, 0);
      }
      for (uint8_t p : IN_PINS) pinMode(p, INPUT_PULLUP);
      return false;
    }
    for (uint8_t r = 0x23; r <= 0x25; r++) wr(r, 0x00);  // GPIO_DIR: inputs
    for (uint8_t r = 0x20; r <= 0x22; r++) wr(r, 0xFF);  // GPI_EM
    for (uint8_t r = 0x26; r <= 0x28; r++) wr(r, 0x00);  // GPIO_INT_LVL
    for (uint8_t r = 0x1A; r <= 0x1C; r++) wr(r, 0xFF);  // GPIO_INT_EN
    wr(0x1D, 0x7F);                                      // 7 rows
    wr(0x1E, 0xFF);                                      // 8 columns
    for (int i = 0; i < 32 && rd(0x04) != 0; i++) {      // drain stale events
    }
    wr(0x02, 0x03);
    wr(0x01, rd(0x01) | 0x03);
    return true;
  }

  bool isAdv() const { return adv; }

  // The key held down now (its code), 0 if none. Up to date after poll().
  uint8_t heldKey() const { return held; }

  // 0: off, 1: the next character is shifted, 2: capital letters are locked.
  uint8_t shiftState() const { return caps ? 2 : (shiftNext || shiftHeld) ? 1 : 0; }

  // Returns true when a key goes down. code is the key (what is printed on it without Shift),
  // ch the character it types with Shift taken into account. The arrow keys and Backspace
  // auto-repeat.
  bool poll(uint8_t &code, uint8_t &ch) {
    if (adv ? pollTca(code, ch) : pollMatrix(code, ch)) return true;
    bool repeats = held == KEY_UP || held == KEY_DOWN || held == KEY_LEFT || held == KEY_RIGHT || held == KEY_BACKSPACE;
    if (repeats && millis() - heldSince > 400 && millis() - lastRepeat > 90) {
      lastRepeat = millis();
      code = held;
      ch = heldCh;
      return true;
    }
    return false;
  }

  bool poll(uint8_t &code) {
    uint8_t ch;
    return poll(code, ch);
  }
};
const uint8_t Keyboard::OUT_PINS[3] = {8, 9, 11};
const uint8_t Keyboard::IN_PINS[7] = {13, 15, 3, 4, 5, 6, 7};
