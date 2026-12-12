// The firmware catalog of the shop: built from the M5Burner list (the public catalog M5Stack's
// own flashing tool uses), kept on the SD card as one text line per firmware, searched in RAM.
// Portable: no Arduino types, so the same code is tested on a PC against the real catalog.
#pragma once
#include <stdint.h>

#include <functional>
#include <string>
#include <vector>

#include "jsonsax.h"

namespace cat {

struct Version {
  std::string version, date, file;  // file: name on the M5Burner CDN
};

// One firmware with everything the catalog file holds about it.
struct Item {
  std::string fid;  // stable id of the firmware in M5Burner
  std::string name, author, desc;
  uint32_t downloads = 0;
  bool adv = false;             // says it is for the Cardputer ADV
  Version latest;
  std::vector<Version> older;   // newest first
};

// Text as the screen can show it: Latin, Cyrillic and common punctuation; accents are dropped,
// everything else (emoji, hieroglyphs) is removed. Line breaks survive only if keepLines.
std::string clean(const std::string &in, bool keepLines = false);

// Reads the M5Burner list (JSON) piece by piece and calls emit for every firmware of the wanted
// device category, as a catalog line (see toLine).
class BurnerReader : public JsonSax::Handler {
 public:
  BurnerReader(const char *category, std::function<void(const std::string &line)> emit);
  void feed(const char *data, size_t n) { sax.feed(data, n); }
  uint32_t seen = 0, kept = 0;

 private:
  void open(JsonSax &p, char kind) override;
  void close(JsonSax &p, char kind) override;
  void value(JsonSax &p, const std::string &v, bool isString) override;

  JsonSax sax;
  std::string category, itemCategory;
  std::function<void(const std::string &)> emit;
  Item item;
  std::vector<Version> versions;
  Version ver;
  bool verPublished = true;
};

// The catalog file: one line per firmware, fields separated by tabs.
std::string toLine(const Item &it);
bool fromLine(const std::string &line, Item &out);

// A name without the words that only repeat the device: "Bruce for Cardputer & ADV" is "Bruce",
// "Cardputer ADV Doom with multiplayer" is "Doom with multiplayer". The catalog keeps names so.
std::string tidyName(const std::string &name);
// A short name for the file on the card: "Bruce for Cardputer & ADV" becomes "Bruce".
std::string shortName(const std::string &name);

// The catalog in memory: only what the list and the search need (name, author, numbers). The
// rest of a firmware's line is read from the card when it is opened, by its offset in the file.
class Catalog {
 public:
  enum Sort : uint8_t { POPULAR, NEWEST, BY_NAME };
  enum : uint8_t { ADV = 1, INSTALLED = 2, UPDATE = 4 };

  void clear();
  // Adds one line of the catalog file found at fileOffset. Returns its index, -1 if it is broken.
  int add(const std::string &line, uint32_t fileOffset);
  void shrink();  // call when all lines are added: gives back the spare memory
  size_t size() const { return rows.size(); }
  const char *name(size_t i) const { return &pool[rows[i].name]; }
  const char *author(size_t i) const;
  uint32_t downloads(size_t i) const { return rows[i].downloads; }
  uint32_t offset(size_t i) const { return rows[i].off; }
  uint8_t flags(size_t i) const { return rows[i].flags; }
  void setFlags(size_t i, uint8_t f) { rows[i].flags = f; }
  size_t memory() const { return pool.capacity() + rows.capacity() * sizeof(Row) + view.capacity() * 2; }

  // Chooses and orders what the list shows: every word of text must occur in the name or the
  // author; names that begin with the first word come first.
  void query(const std::string &text, Sort sort, bool advOnly);
  size_t count() const { return view.size(); }
  size_t at(size_t pos) const { return view[pos]; }

 private:
  struct Row {
    uint32_t off, name, downloads;
    uint16_t days;  // date of the latest version, days since 2020-01-01
    uint8_t flags;
  };
  std::vector<Row> rows;
  std::vector<char> pool;  // name \0 author \0 for every row
  std::vector<uint16_t> view;
};

std::string countText(uint32_t n);  // 127942 -> "128k"

}  // namespace cat
