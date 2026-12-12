#include "store.h"

#include <esp_flash.h>
#include <mbedtls/md5.h>
#include <mbedtls/sha256.h>

#include <algorithm>
#include <climits>

static const uint32_t PT_ADDR = 0x8000;
static const uint32_t PT_MAX = 0xC00;
static const uint32_t APP_DESC_MAGIC = 0xABCD5432;
static const uint16_t CHIP_ID_S3 = 9;

uint32_t align64k(uint32_t v) { return (v + BLK - 1) & ~(BLK - 1); }

uint32_t crc32z(uint32_t init, const uint8_t *d, size_t n) {
  uint32_t c = init ^ 0xFFFFFFFF;
  while (n--) {
    c ^= *d++;
    for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320 & (0 - (c & 1)));
  }
  return c ^ 0xFFFFFFFF;
}

static bool flashRead(uint32_t a, void *b, size_t n) { return esp_flash_read(NULL, b, a, n) == ESP_OK; }

// The default chip refuses writes to the partition table. esp_flash_app_disable_protect() would
// lift that, but it also switches to the no-OS flash functions, which do not stall the other
// core: it then runs from flash with the cache off and the chip crashes between the erase and
// the write. A copy of the chip whose OS functions only lack the region check avoids both.
static esp_flash_t *tableChip() {
  static esp_flash_t chip;
  static esp_flash_os_functions_t funcs;
  static bool ready = false;
  if (!ready) {
    funcs = *esp_flash_default_chip->os_func;
    funcs.region_protected = nullptr;
    chip = *esp_flash_default_chip;
    chip.os_func = &funcs;
    ready = true;
  }
  return &chip;
}

static uint32_t rd32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

// ---------------------------------------------------------------- images

bool parseImage(const Reader &rd, uint32_t base, uint32_t limit, ImgInfo &out) {
  out = ImgInfo();
  out.base = base;
  uint8_t h[24];
  if (limit < 24 + 8 + 256 || !rd(base, h, 24)) return out.err = "short", false;
  if (h[0] != 0xE9) return out.err = "not an image", false;
  uint8_t segs = h[1];
  if (segs == 0 || segs > 16) return out.err = "bad segments", false;
  if ((h[12] | h[13] << 8) != CHIP_ID_S3) return out.err = "not ESP32-S3", false;

  uint8_t d[8 + 80];
  if (!rd(base + 24, d, sizeof d)) return out.err = "read", false;
  if (rd32(d + 8) != APP_DESC_MAGIC) return out.err = "no app descriptor", false;
  memcpy(out.version, d + 8 + 16, 32);
  memcpy(out.project, d + 8 + 48, 32);

  uint32_t p = 24;
  for (int i = 0; i < segs; i++) {
    uint8_t s[8];
    if (p + 8 > limit || !rd(base + p, s, 8)) return out.err = "truncated", false;
    uint32_t len = rd32(s + 4);
    if (len > 0x800000) return out.err = "bad segment", false;
    p += 8 + len;
  }
  uint32_t total = (p + 16) & ~15u;  // checksum byte, padded to 16
  if (total > limit || !rd(base + total - 1, &out.csum, 1)) return out.err = "truncated", false;
  out.hashed = h[23] == 1;
  if (out.hashed) {
    if (total + 32 > limit || !rd(base + total, out.hash, 32)) return out.err = "truncated", false;
    total += 32;
  }
  out.len = total;

  uint8_t buf[256];
  uint32_t crc = 0;
  for (uint32_t o = 0; o < 4096 && o < total; o += sizeof buf) {
    size_t n = std::min<uint32_t>(sizeof buf, total - o);
    if (!rd(base + o, buf, n)) return out.err = "read", false;
    crc = crc32z(crc, buf, n);
  }
  out.headCrc = crc;
  out.ok = true;
  return true;
}

bool sameImage(const ImgInfo &a, const ImgInfo &b) {
  if (!a.ok || !b.ok || a.len != b.len) return false;
  if (a.hashed && b.hashed) return memcmp(a.hash, b.hash, 32) == 0;
  return a.hashed == b.hashed && a.csum == b.csum && a.headCrc == b.headCrc;
}

// ---------------------------------------------------------------- partition table

uint32_t Layout::used() const {
  uint32_t u = 0;
  for (auto &p : pool) u += p.size;
  return u;
}

static bool isPoolType(const Part &p) { return p.type == 0 && p.sub >= 0x10 && p.sub < 0x10 + MAX_OTA; }

bool loadLayout(Layout &L, String &err) {
  L = Layout();
  uint8_t buf[PT_MAX];
  if (!flashRead(PT_ADDR, buf, PT_MAX)) return err = "Cannot read the partition table", false;
  if (!esp_flash_default_chip || !esp_flash_default_chip->size) return err = "Unknown flash size", false;
  L.flashSize = esp_flash_default_chip->size;

  std::vector<Part> all;
  bool md5ok = false;
  for (uint32_t i = 0; i + 32 <= PT_MAX; i += 32) {
    const uint8_t *e = buf + i;
    if (e[0] == 0xAA && e[1] == 0x50) {
      Part p;
      p.type = e[2];
      p.sub = e[3];
      p.off = rd32(e + 4);
      p.size = rd32(e + 8);
      memcpy(p.label, e + 12, 16);
      p.flags = rd32(e + 28);
      all.push_back(p);
    } else if (e[0] == 0xEB && e[1] == 0xEB) {
      uint8_t md5[16];
      mbedtls_md5_ret(buf, i, md5);
      md5ok = memcmp(md5, e + 16, 16) == 0;
      break;
    } else {
      break;
    }
  }
  if (!md5ok) return err = "The partition table is damaged", false;

  std::vector<Part> ota;
  for (auto &p : all) {
    if (p.type == 1 && p.sub == 0) L.otaOff = p.off, L.otaSize = p.size;
    if (isPoolType(p))
      ota.push_back(p);
    else
      L.fixed.push_back(p);
  }
  if (!L.otaSize) return err = "No otadata partition", false;
  std::sort(L.fixed.begin(), L.fixed.end(), [](const Part &a, const Part &b) { return a.off < b.off; });

  // Gaps between fixed partitions; the pool is the one holding the cached apps (or the largest).
  struct Gap { uint32_t a, b; };
  std::vector<Gap> gaps;
  uint32_t cur = PT_ADDR + 0x1000;
  for (auto &f : L.fixed) {
    if (f.off > cur) gaps.push_back({cur, f.off});
    cur = std::max(cur, f.end());
  }
  if (L.flashSize > cur) gaps.push_back({cur, L.flashSize});
  for (auto &g : gaps) g.a = align64k(g.a), g.b &= ~(BLK - 1);

  int pick = -1;
  for (int i = 0; i < (int)gaps.size(); i++) {
    if (gaps[i].b <= gaps[i].a) continue;
    if (!ota.empty()) {
      if (ota[0].off >= gaps[i].a && ota[0].off < gaps[i].b) pick = i;
    } else if (pick < 0 || gaps[i].b - gaps[i].a > gaps[pick].b - gaps[pick].a) {
      pick = i;
    }
  }
  if (pick < 0) return err = "No room for apps", false;
  L.poolStart = gaps[pick].a;
  L.poolEnd = gaps[pick].b;
  for (auto &p : ota) {
    if (p.off < L.poolStart || p.end() > L.poolEnd || (p.off & (BLK - 1)))
      return err = String("Partition ") + p.label + " is outside the app area", false;
    Reader r = [](uint32_t a, void *b, size_t n) { return flashRead(a, b, n); };
    parseImage(r, p.off, p.size, p.img);
    L.pool.push_back(p);
  }
  std::sort(L.pool.begin(), L.pool.end(), [](const Part &a, const Part &b) { return a.off < b.off; });
  L.ok = true;
  return true;
}

static void putEntry(uint8_t *e, const Part &p) {
  e[0] = 0xAA;
  e[1] = 0x50;
  e[2] = p.type;
  e[3] = p.sub;
  memcpy(e + 4, &p.off, 4);
  memcpy(e + 8, &p.size, 4);
  memset(e + 12, 0, 16);
  strncpy((char *)e + 12, p.label, 16);
  memcpy(e + 28, &p.flags, 4);
}

bool saveLayout(Layout &L, String &err) {
  std::sort(L.pool.begin(), L.pool.end(), [](const Part &a, const Part &b) { return a.off < b.off; });
  for (size_t i = 0; i < L.pool.size(); i++) L.pool[i].sub = 0x10 + i;
  if (L.pool.size() > (size_t)MAX_OTA) return err = "Too many apps", false;

  std::vector<const Part *> all;
  for (auto &p : L.fixed) all.push_back(&p);
  for (auto &p : L.pool) all.push_back(&p);
  std::sort(all.begin(), all.end(), [](const Part *a, const Part *b) { return a->off < b->off; });
  for (size_t i = 1; i < all.size(); i++)
    if (all[i - 1]->end() > all[i]->off) return err = "Partitions overlap", false;
  if ((all.size() + 1) * 32 > PT_MAX) return err = "The table does not fit", false;

  static uint8_t buf[0x1000];
  memset(buf, 0xFF, sizeof buf);
  size_t n = 0;
  for (auto *p : all) putEntry(buf + 32 * n++, *p);
  uint8_t *m = buf + 32 * n;
  m[0] = m[1] = 0xEB;
  mbedtls_md5_ret(buf, 32 * n, m + 16);

  esp_err_t e = esp_flash_erase_region(tableChip(), PT_ADDR, 0x1000);
  if (e == ESP_OK) e = esp_flash_write(tableChip(), buf, PT_ADDR, 32 * (n + 1));
  if (e != ESP_OK) return err = String("Table write: ") + esp_err_to_name(e), false;

  static uint8_t chk[PT_MAX];
  if (!flashRead(PT_ADDR, chk, PT_MAX) || memcmp(chk, buf, PT_MAX) != 0) return err = "Table check failed", false;
  return true;
}

bool normalizeLayout(Layout &L) {
  bool changed = false;
  for (int i = (int)L.pool.size() - 1; i >= 0; i--) {
    Part &p = L.pool[i];
    if (!p.img.ok) {
      L.pool.erase(L.pool.begin() + i);
      changed = true;
    } else if (p.size > align64k(p.img.len)) {
      p.size = align64k(p.img.len);
      changed = true;
    }
  }
  return changed;
}

static bool writeOtadata(const Layout &L, const uint8_t *entry, String &err) {
  esp_err_t e = esp_flash_erase_region(NULL, L.otaOff, L.otaSize);
  if (e == ESP_OK && entry) e = esp_flash_write(NULL, entry, L.otaOff, 32);
  if (e != ESP_OK) return err = String("otadata: ") + esp_err_to_name(e), false;
  return true;
}

bool setBootSlot(const Layout &L, int slot, String &err) {
  // esp_ota_select_entry_t: seq, label[20], state, crc. The bootloader boots ota[(seq - 1) % count].
  uint8_t s[32];
  memset(s, 0xFF, sizeof s);
  uint32_t seq = slot + 1;
  memcpy(s, &seq, 4);
  uint32_t crc = crc32z(0xFFFFFFFF, s, 4);
  memcpy(s + 28, &crc, 4);
  return writeOtadata(L, s, err);
}

bool clearBoot(const Layout &L, String &err) { return writeOtadata(L, nullptr, err); }

// ---------------------------------------------------------------- SD files

bool probeSdFile(fs::FS &fs, const String &path, SdApp &out) {
  File f = fs.open(path, "r");
  if (!f) return false;
  out = SdApp();
  out.path = path;
  out.fileSize = f.size();
  String base = path.substring(path.lastIndexOf('/') + 1);
  int dot = base.lastIndexOf('.');
  out.name = dot > 0 ? base.substring(0, dot) : base;
  Reader rd = [&f](uint32_t off, void *b, size_t n) { return f.seek(off) && f.read((uint8_t *)b, n) == n; };

  bool ok = parseImage(rd, 0, out.fileSize, out.img);
  if (!ok && out.fileSize > PT_ADDR + PT_MAX) {
    // A merged flash image: bootloader at 0, partition table at 0x8000, app at its partition.
    uint8_t t[PT_MAX];
    if (rd(PT_ADDR, t, PT_MAX)) {
      int best = -1;
      uint32_t bestOff = 0, bestSize = 0;
      for (uint32_t i = 0; i + 32 <= PT_MAX; i += 32) {
        const uint8_t *e = t + i;
        if (e[0] != 0xAA || e[1] != 0x50) break;
        if (e[2] != 0) continue;
        int rank = e[3] == 0x00 ? 0 : e[3] == 0x10 ? 1 : 2;  // factory, ota_0, any other app
        if (best < 0 || rank < best) best = rank, bestOff = rd32(e + 4), bestSize = rd32(e + 8);
      }
      if (best >= 0 && bestOff < out.fileSize)
        ok = parseImage(rd, bestOff, std::min(bestSize, out.fileSize - bestOff), out.img);
    }
  }
  f.close();
  return ok;
}

// ---------------------------------------------------------------- planning

Plan makePlan(const Layout &L, uint32_t imgLen, const String &label,
              const std::function<int(const Part &)> &recency, const std::function<bool(const Part &)> &pinned) {
  Plan best;
  uint32_t need = align64k(imgLen);
  if (need > L.total()) {
    best.err = "The firmware is larger than all app memory";
    return best;
  }
  int n = L.pool.size();
  std::vector<bool> forced(n, false);  // an older copy under the same name is replaced anyway
  std::vector<uint32_t> starts{L.poolStart};
  for (int i = 0; i < n; i++) {
    forced[i] = label == L.pool[i].label;
    starts.push_back(L.pool[i].end());
    starts.push_back(L.pool[i].off);
  }
  long bestCost = LONG_MAX;
  uint32_t bestBytes = UINT32_MAX;
  bool blockedByPins = false;
  for (uint32_t s : starts) {
    if (s < L.poolStart || s + need > L.poolEnd) continue;
    std::vector<int> v;
    long cost = -1;
    uint32_t bytes = 0;
    int kept = 0;
    bool ok = true;
    for (int i = 0; i < n; i++) {
      const Part &p = L.pool[i];
      bool overlap = p.off < s + need && s < p.end();
      if (forced[i]) {
        v.push_back(i);
        continue;
      }
      if (!overlap) {
        kept++;
        continue;
      }
      if (pinned(p)) {
        ok = false;
        blockedByPins = true;
        break;
      }
      v.push_back(i);
      cost = std::max<long>(cost, recency(p));
      bytes += p.size;
    }
    if (!ok || kept + 1 > MAX_OTA) continue;
    if (cost < bestCost || (cost == bestCost && bytes < bestBytes)) {
      bestCost = cost;
      bestBytes = bytes;
      best.ok = true;
      best.off = s;
      best.size = need;
      best.victims = v;
    }
  }
  if (!best.ok)
    best.err = blockedByPins ? "Not enough room: pinned apps are in the way" : "Not enough room";
  return best;
}

// ---------------------------------------------------------------- install

// Writes n bytes at dst (64 KB aligned, inside one block). Skips blocks that already hold the
// data and the erase of blocks that are already blank.
static bool putBlock(uint32_t dst, const uint8_t *buf, uint32_t n, uint8_t *scratch, InstallStats &st, String &err) {
  if (!flashRead(dst, scratch, n)) return err = "Flash read error", false;
  if (memcmp(scratch, buf, n) == 0) {
    st.blocksSkipped++;
    return true;
  }
  bool blank = true;
  for (uint32_t i = 0; i < n && blank; i += 4) blank = *(const uint32_t *)(scratch + i) == 0xFFFFFFFF;
  uint32_t t = millis();
  if (!blank) {
    esp_err_t e = esp_flash_erase_region(NULL, dst, BLK);
    if (e != ESP_OK) return err = String("Erase: ") + esp_err_to_name(e), false;
    st.blocksErased++;
  }
  st.eraseMs += millis() - t;
  t = millis();
  esp_err_t e = esp_flash_write(NULL, buf, dst, n);
  st.writeMs += millis() - t;
  if (e != ESP_OK) return err = String("Write: ") + esp_err_to_name(e), false;
  return true;
}

static bool shaFlash(uint32_t off, uint32_t len, uint8_t *buf, uint8_t out[32]) {
  mbedtls_sha256_context sha;
  mbedtls_sha256_init(&sha);
  mbedtls_sha256_starts_ret(&sha, 0);
  bool ok = true;
  for (uint32_t o = 0; o < len && ok; o += BLK) {
    uint32_t n = std::min(BLK, len - o);
    ok = flashRead(off + o, buf, n);
    mbedtls_sha256_update_ret(&sha, buf, n);
  }
  mbedtls_sha256_finish_ret(&sha, out);
  mbedtls_sha256_free(&sha);
  return ok;
}

uint32_t compactCost(const Layout &L) {
  uint32_t cur = L.poolStart, bytes = 0;
  for (auto &p : L.pool) {
    if (p.off != cur) bytes += p.size;
    cur += p.size;
  }
  return bytes;
}

bool compactPool(Layout &L, const Progress &cb, String &err, InstallStats &st) {
  st = InstallStats();
  uint32_t t0 = millis(), total = compactCost(L), done = 0;
  uint8_t *buf = (uint8_t *)malloc(BLK);
  uint8_t *old = (uint8_t *)malloc(BLK);
  bool ok = buf && old;
  if (!ok) err = "Out of memory";
  uint32_t cur = L.poolStart;
  for (size_t i = 0; i < L.pool.size() && ok; i++) {
    Part &p = L.pool[i];
    if (p.off != cur) {
      // Copy upwards block by block: the target is lower, so it only overlaps source blocks
      // that were already copied.
      uint8_t want[32], got[32];
      ok = shaFlash(p.off, p.img.len, buf, want);
      for (uint32_t o = 0; o < p.size && ok; o += BLK) {
        if (cb) cb("Compacting memory", done, total);
        ok = flashRead(p.off + o, buf, BLK);
        if (!ok) err = "Flash read error";
        if (ok) ok = putBlock(cur + o, buf, BLK, old, st, err);
        done += BLK;
      }
      if (ok) ok = shaFlash(cur, p.img.len, buf, got);
      if (ok && memcmp(want, got, 32) != 0) {
        err = "Move check failed";
        ok = false;
      }
      if (ok) {
        p.off = cur;
        ok = saveLayout(L, err);
      }
    }
    cur += p.size;
  }
  free(buf);
  free(old);
  st.ms = millis() - t0;
  return ok;
}

bool installApp(Layout &L, fs::FS &fs, const SdApp &app, const Plan &plan, const String &label,
                const Progress &cb, String &err, int &slot, InstallStats &st) {
  st = InstallStats();
  uint32_t t0 = millis();
  const uint32_t len = app.img.len;
  if (!plan.ok || plan.size < len) return err = "Bad install plan", false;

  File f = fs.open(app.path, "r");
  if (!f || !f.seek(app.img.base)) return err = "Cannot open the file on SD", false;
  uint8_t *buf = (uint8_t *)malloc(BLK);
  uint8_t *old = (uint8_t *)malloc(BLK);
  if (!buf || !old) {
    free(buf);
    free(old);
    return err = "Out of memory", false;
  }

  mbedtls_sha256_context sha;
  mbedtls_sha256_init(&sha);
  mbedtls_sha256_starts_ret(&sha, 0);
  uint8_t want[32], got[32];
  bool ok = true;

  for (uint32_t off = 0; off < len && ok; off += BLK) {
    uint32_t n = std::min(BLK, len - off);
    uint32_t dst = plan.off + off;
    if (cb) cb("Writing", off, len);

    uint32_t t = millis();
    for (uint32_t got_ = 0; got_ < n;) {
      int r = f.read(buf + got_, n - got_);
      if (r <= 0) {
        err = "SD read error";
        ok = false;
        break;
      }
      got_ += r;
    }
    st.readMs += millis() - t;
    if (!ok) break;
    mbedtls_sha256_update_ret(&sha, buf, n);

    ok = putBlock(dst, buf, n, old, st, err);
  }
  f.close();
  mbedtls_sha256_finish_ret(&sha, want);
  mbedtls_sha256_free(&sha);

  if (ok) {
    if (cb) cb("Verifying", len, len);
    uint32_t t = millis();
    mbedtls_sha256_init(&sha);
    mbedtls_sha256_starts_ret(&sha, 0);
    for (uint32_t off = 0; off < len && ok; off += BLK) {
      uint32_t n = std::min(BLK, len - off);
      ok = flashRead(plan.off + off, buf, n);
      mbedtls_sha256_update_ret(&sha, buf, n);
    }
    mbedtls_sha256_finish_ret(&sha, got);
    mbedtls_sha256_free(&sha);
    st.verifyMs = millis() - t;
    if (!ok || memcmp(want, got, 32) != 0) {
      err = "Verify failed: wrong data written";
      ok = false;
    }
  }
  free(buf);
  free(old);
  if (!ok) return false;

  std::vector<int> v = plan.victims;
  std::sort(v.rbegin(), v.rend());
  for (int i : v) L.pool.erase(L.pool.begin() + i);
  Part p;
  p.type = 0;
  p.off = plan.off;
  p.size = plan.size;
  strncpy(p.label, label.c_str(), 15);
  p.img = app.img;
  p.img.base = 0;
  L.pool.push_back(p);
  if (!saveLayout(L, err)) return false;
  slot = -1;
  for (size_t i = 0; i < L.pool.size(); i++)
    if (L.pool[i].off == plan.off) slot = i;
  st.ms = millis() - t0;
  return slot >= 0;
}

// ---------------------------------------------------------------- names

String makeLabel(const String &name) {
  String s;
  for (size_t i = 0; i < name.length(); i++) {
    char c = name[i];
    s += (isalnum((unsigned char)c) || c == '-' || c == '_' || c == '.') ? c : '_';
  }
  if (s.length() > 15) {
    uint32_t h = crc32z(0, (const uint8_t *)name.c_str(), name.length());
    char tail[4];
    snprintf(tail, sizeof tail, "~%02x", (unsigned)(h & 0xFF));
    s = s.substring(0, 12) + tail;
  }
  return s;
}
