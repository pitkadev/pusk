// Flash side of Pusk: app images, the partition table and the app pool (the flash cache).
//
// The pool is the free gap of flash between the fixed partitions (nvs, otadata, the launcher,
// coredump, the shared data partition). Every cached firmware gets an OTA app partition sized
// to its image; they are renumbered ota_0..ota_N in offset order on every table write, and
// otadata is pointed at the one to start. A cached app is recognised by its image (length and
// appended SHA-256), not by its name.
#pragma once
#include <Arduino.h>
#include <FS.h>
#include <functional>
#include <vector>

static const int MAX_OTA = 16;
static const uint32_t BLK = 0x10000;

struct ImgInfo {
  bool ok = false;
  uint32_t base = 0;  // where the app image starts in its file (merged images) or partition
  uint32_t len = 0;   // image length including checksum and appended hash
  bool hashed = false;
  uint8_t hash[32] = {0};
  uint8_t csum = 0;
  uint32_t headCrc = 0;  // crc32 of the first 4 KB, to compare images without a hash
  char version[33] = {0};
  char project[33] = {0};
  const char *err = nullptr;
};

using Reader = std::function<bool(uint32_t off, void *buf, size_t n)>;

bool parseImage(const Reader &rd, uint32_t base, uint32_t limit, ImgInfo &out);
bool sameImage(const ImgInfo &a, const ImgInfo &b);

struct Part {
  uint8_t type = 0, sub = 0;
  uint32_t off = 0, size = 0, flags = 0;
  char label[17] = {0};
  ImgInfo img;  // pool partitions only
  uint32_t end() const { return off + size; }
};

struct Layout {
  bool ok = false;
  std::vector<Part> fixed;
  std::vector<Part> pool;  // sorted by offset; index = OTA slot number
  uint32_t poolStart = 0, poolEnd = 0;
  uint32_t otaOff = 0, otaSize = 0;
  uint32_t flashSize = 0;
  uint32_t used() const;
  uint32_t total() const { return poolEnd - poolStart; }
};

bool loadLayout(Layout &L, String &err);
bool saveLayout(Layout &L, String &err);
// Drops pool partitions without a valid image and shrinks oversized ones. Returns true if L changed.
bool normalizeLayout(Layout &L);
bool setBootSlot(const Layout &L, int slot, String &err);
bool clearBoot(const Layout &L, String &err);

struct SdApp {
  String name, path;
  uint32_t fileSize = 0;
  ImgInfo img;
};
bool probeSdFile(fs::FS &fs, const String &path, SdApp &out);

struct Plan {
  bool ok = false;
  uint32_t off = 0, size = 0;
  std::vector<int> victims;  // pool indexes that the install removes
  String err;
};
// recency: larger = used more recently (0 = never). Pinned partitions are never evicted.
Plan makePlan(const Layout &L, uint32_t imgLen, const String &label,
              const std::function<int(const Part &)> &recency, const std::function<bool(const Part &)> &pinned);

using Progress = std::function<void(const char *stage, uint32_t done, uint32_t total)>;
struct InstallStats {
  uint32_t ms = 0, readMs = 0, eraseMs = 0, writeMs = 0, verifyMs = 0;
  uint32_t blocksSkipped = 0, blocksErased = 0;
};
// Copies app from SD into the planned range, verifies it, rewrites the table. slot = new OTA slot.
bool installApp(Layout &L, fs::FS &fs, const SdApp &app, const Plan &plan, const String &label,
                const Progress &cb, String &err, int &slot, InstallStats &st);

// Moves the pool partitions down so all free space is one block at the end.
uint32_t compactCost(const Layout &L);  // bytes that would move
bool compactPool(Layout &L, const Progress &cb, String &err, InstallStats &st);

String makeLabel(const String &name);
uint32_t crc32z(uint32_t init, const uint8_t *d, size_t n);
uint32_t align64k(uint32_t v);
