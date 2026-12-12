// A small push parser for JSON: bytes go in as they arrive from the network, values come out
// one by one, and nothing but the current string is kept in memory. That is what lets a device
// with 300 KB of RAM read a 3 MB catalog. It expects valid JSON and does not check its grammar.
#pragma once
#include <stdint.h>

#include <string>

class JsonSax {
 public:
  struct Handler {
    virtual ~Handler() {}
    // A '{' or '[' was entered; p.depth() already counts it.
    virtual void open(JsonSax &p, char kind) {}
    // It is about to be left; p.depth() still counts it. kind is '{' or '[' as in open().
    virtual void close(JsonSax &p, char kind) {}
    // A string, number, true, false or null. Inside an object p.key() is its key.
    virtual void value(JsonSax &p, const std::string &v, bool isString) {}
  };

  // Strings longer than maxString bytes are cut (the rest is read and dropped).
  explicit JsonSax(Handler &h, size_t maxString = 2048) : h(h), maxString(maxString) {}

  void feed(const char *data, size_t n) {
    for (size_t i = 0; i < n; i++) put(data[i]);
  }

  int depth() const { return level; }
  // The key being filled in the object at depth d (1 = outermost container).
  const std::string &keyAt(int d) const { return keys[d > 0 && d < MAX ? d : 0]; }
  const std::string &key() const { return keyAt(level); }
  // The key under which the innermost container itself sits ("" at the top or in an array).
  const std::string &parentKey() const { return level > 1 && kinds[level - 1] == '{' ? keys[level - 1] : keys[0]; }

 private:
  enum { MAX = 12 };
  enum State : uint8_t { BETWEEN, IN_STRING, IN_ESCAPE, IN_HEX, IN_BARE };
  Handler &h;
  size_t maxString;
  State state = BETWEEN;
  int level = 0;
  char kinds[MAX] = {0};
  std::string keys[MAX];
  std::string buf;
  bool isKey = false, wantKey = false;
  int hexLeft = 0, over = 0;
  uint32_t hex = 0, highSurrogate = 0;

  void append(char c) {
    if (buf.size() < maxString) buf += c;
  }

  void appendCodepoint(uint32_t cp) {
    if (buf.size() + 4 > maxString) return;
    if (cp < 0x80) {
      buf += (char)cp;
    } else if (cp < 0x800) {
      buf += (char)(0xC0 | (cp >> 6));
      buf += (char)(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
      buf += (char)(0xE0 | (cp >> 12));
      buf += (char)(0x80 | ((cp >> 6) & 0x3F));
      buf += (char)(0x80 | (cp & 0x3F));
    } else {
      buf += (char)(0xF0 | (cp >> 18));
      buf += (char)(0x80 | ((cp >> 12) & 0x3F));
      buf += (char)(0x80 | ((cp >> 6) & 0x3F));
      buf += (char)(0x80 | (cp & 0x3F));
    }
  }

  void endString() {
    // A cut may have fallen inside a UTF-8 sequence: drop its head.
    size_t n = buf.size();
    while (n > 0 && ((uint8_t)buf[n - 1] & 0xC0) == 0x80) n--;
    if (n > 0 && (uint8_t)buf[n - 1] >= 0xC0) {
      uint8_t lead = buf[n - 1];
      size_t need = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : 2;
      if (buf.size() - (n - 1) < need) buf.erase(n - 1);
    }
    if (isKey) {
      if (level < MAX) keys[level] = buf;
    } else {
      h.value(*this, buf, true);
    }
    state = BETWEEN;
  }

  void put(char c) {
    switch (state) {
      case IN_STRING:
        if (c == '"') endString();
        else if (c == '\\') state = IN_ESCAPE;
        else append(c);
        return;
      case IN_ESCAPE:
        state = IN_STRING;
        switch (c) {
          case 'n': append('\n'); break;
          case 't': append('\t'); break;
          case 'r': append('\r'); break;
          case 'b': append('\b'); break;
          case 'f': append('\f'); break;
          case 'u': state = IN_HEX, hexLeft = 4, hex = 0; break;
          default: append(c);
        }
        return;
      case IN_HEX: {
        uint32_t d = c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : 0;
        hex = hex << 4 | d;
        if (--hexLeft) return;
        state = IN_STRING;
        if (hex >= 0xD800 && hex < 0xDC00) {
          highSurrogate = hex;
        } else if (hex >= 0xDC00 && hex < 0xE000 && highSurrogate) {
          appendCodepoint(0x10000 + ((highSurrogate - 0xD800) << 10) + (hex - 0xDC00));
          highSurrogate = 0;
        } else {
          appendCodepoint(hex);
          highSurrogate = 0;
        }
        return;
      }
      case IN_BARE:
        if (c != ',' && c != '}' && c != ']' && c != ' ' && c != '\n' && c != '\r' && c != '\t') {
          append(c);
          return;
        }
        h.value(*this, buf, false);
        state = BETWEEN;
        break;  // and handle the delimiter below
      case BETWEEN:
        break;
    }
    switch (c) {
      case '{':
      case '[':
        if (level + 1 >= MAX) {  // deeper than anything we read: only count it
          over++;
          break;
        }
        kinds[++level] = c;
        keys[level].clear();
        wantKey = c == '{';
        h.open(*this, c);
        break;
      case '}':
      case ']':
        if (over) {
          over--;
        } else if (level > 0) {
          h.close(*this, kinds[level]);
          level--;
        }
        wantKey = false;
        break;
      case ',':
        wantKey = level > 0 && kinds[level] == '{';
        break;
      case ':':
        wantKey = false;
        break;
      case '"':
        state = IN_STRING;
        isKey = wantKey;
        buf.clear();
        break;
      case ' ':
      case '\n':
      case '\r':
      case '\t':
        break;
      default:
        state = IN_BARE;
        buf.assign(1, c);
    }
  }
};
