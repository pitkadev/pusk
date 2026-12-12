// Firmware files as the shop downloads them. A file from the catalog is either an app image or
// a whole flash image (boot loader, partition table, app, sometimes data). Pusk needs only
// the app, so the shop looks at the head of the file, finds where the app sits, and downloads
// just that part, checking it as the bytes go by. Portable, tested on a PC.
#pragma once
#include <stdint.h>
#include <string.h>

namespace img {

static const uint16_t CHIP_ESP32S3 = 9;
static const uint32_t HEAD_BYTES = 0x8C00;  // enough of a file to see its partition table

class Sha256 {
 public:
  Sha256() { reset(); }
  void reset() {
    static const uint32_t init[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    memcpy(h, init, sizeof h);
    len = 0;
    fill = 0;
  }
  void update(const uint8_t *d, size_t n) {
    len += n;
    while (n) {
      size_t k = 64 - fill < n ? 64 - fill : n;
      memcpy(block + fill, d, k);
      fill += k, d += k, n -= k;
      if (fill == 64) {
        compress();
        fill = 0;
      }
    }
  }
  void finish(uint8_t out[32]) {
    uint64_t bits = len * 8;
    uint8_t pad = 0x80;
    update(&pad, 1);
    pad = 0;
    while (fill != 56) update(&pad, 1);
    uint8_t b[8];
    for (int i = 0; i < 8; i++) b[i] = (uint8_t)(bits >> (56 - 8 * i));
    update(b, 8);
    for (int i = 0; i < 8; i++)
      for (int k = 0; k < 4; k++) out[i * 4 + k] = (uint8_t)(h[i] >> (24 - 8 * k));
  }

 private:
  uint32_t h[8];
  uint64_t len;
  uint8_t block[64];
  size_t fill;

  static uint32_t rotr(uint32_t x, int n) { return x >> n | x << (32 - n); }
  void compress() {
    static const uint32_t K[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be,
        0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa,
        0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85,
        0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3,
        0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f,
        0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
    uint32_t w[64];
    for (int i = 0; i < 16; i++) w[i] = (uint32_t)block[i * 4] << 24 | block[i * 4 + 1] << 16 | block[i * 4 + 2] << 8 | block[i * 4 + 3];
    for (int i = 16; i < 64; i++) {
      uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
      uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
      w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
    for (int i = 0; i < 64; i++) {
      uint32_t t1 = hh + (rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25)) + ((e & f) ^ (~e & g)) + K[i] + w[i];
      uint32_t t2 = (rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
      hh = g, g = f, f = e, e = d + t1, d = c, c = b, b = a, a = t1 + t2;
    }
    h[0] += a, h[1] += b, h[2] += c, h[3] += d, h[4] += e, h[5] += f, h[6] += g, h[7] += hh;
  }
};

static inline uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

struct AppPlace {
  uint32_t offset = 0;  // where the app image starts in the file
  uint32_t limit = 0;   // it cannot be longer than this
  bool hasData = false; // the file also carries a data partition (files, settings) of its own
};

// What decides it lies in two places of the file: its first FIRST_BYTES bytes and the partition
// table at TABLE_AT (TABLE_BYTES long; pass tableLen 0 if the file is too short to have one).
// Returns nullptr and fills out, or says what is wrong with the file.
static const uint32_t FIRST_BYTES = 0x40, TABLE_AT = 0x8000, TABLE_BYTES = 0xC00;

static inline const char *findApp(const uint8_t *first, const uint8_t *table, size_t tableLen, uint32_t fileSize, AppPlace &out) {
  out = AppPlace();
  if (first[0] != 0xE9) return "Not an ESP32 firmware";
  if (le32(first + 0x20) == 0xABCD5432) {  // an app image by itself
    out.limit = fileSize;
    return nullptr;
  }
  if (tableLen < 64 || table[0] != 0xAA || table[1] != 0x50) return "The file does not look like firmware";
  int best = -1;
  for (size_t i = 0; i + 32 <= tableLen; i += 32) {
    const uint8_t *e = table + i;
    if (e[0] != 0xAA || e[1] != 0x50) break;
    uint32_t off = le32(e + 4), size = le32(e + 8);
    if (e[2] == 0) {  // an app: the factory one, else ota_0, else any
      int rank = e[3] == 0x00 ? 0 : e[3] == 0x10 ? 1 : 2;
      if (off < fileSize && (best < 0 || rank < best)) {
        best = rank;
        out.offset = off;
        out.limit = size < fileSize - off ? size : fileSize - off;
      }
    } else if (e[2] == 1 && (e[3] == 0x81 || e[3] == 0x82 || e[3] == 0x83)) {  // fat, spiffs, littlefs
      if (off + 4096 < fileSize) out.hasData = true;
    }
  }
  return best < 0 ? "No app in the file" : nullptr;
}

// Follows an app image from its first byte: knows when it ends, and whether its checksum and
// hash hold.
class ImageStream {
 public:
  // Takes the next n bytes of the file. Returns how many of them belong to the image: less than
  // n means the image has ended (or is broken) and the rest is not part of it.
  size_t feed(const uint8_t *d, size_t n) {
    size_t used = 0;
    while (used < n && stage != DONE && stage != FAILED) {
      size_t k = n - used;
      const uint8_t *p = d + used;
      switch (stage) {
        case HEADER:
        case SEGMENT:
        case HASH: {
          size_t need = (stage == HEADER ? 24 : stage == SEGMENT ? 8 : 32) - fill;
          if (k > need) k = need;
          memcpy(buf + fill, p, k);
          fill += k;
          if (stage != HASH) sha.update(p, k);
          if (k < need) break;
          fill = 0;
          if (stage == HEADER) header();
          else if (stage == SEGMENT) segment(pos + k);
          else finish();
          break;
        }
        case DATA:
          if (k > left) k = left;
          for (size_t i = 0; i < k; i++) sum ^= p[i];
          sha.update(p, k);
          left -= k;
          if (!left) nextSegment();
          break;
        case TAIL:  // padding, then the checksum as the last byte of a 16-byte row
          if (k > left) k = left;
          sha.update(p, k);
          left -= k;
          if (!left) {
            if (p[k - 1] != sum) fail("Checksum mismatch");
            else if (hashed) stage = HASH;
            else stage = DONE;
          }
          break;
        default:
          break;
      }
      if (stage == FAILED) break;
      used += k;
      pos += k;
    }
    return used;
  }

  bool done() const { return stage == DONE || stage == FAILED; }
  bool ok() const { return stage == DONE; }
  const char *error() const { return stage == FAILED ? why : nullptr; }
  uint32_t taken() const { return pos; }
  uint32_t length() const { return total; }  // the whole length; 0 until the last segment is reached
  uint16_t chip() const { return chipId; }

 private:
  enum Stage : uint8_t { HEADER, SEGMENT, DATA, TAIL, HASH, DONE, FAILED };
  Stage stage = HEADER;
  Sha256 sha;
  uint8_t buf[32];
  size_t fill = 0;
  uint32_t pos = 0, left = 0, total = 0;
  uint8_t segments = 0, segment_ = 0, sum = 0xEF;
  bool hashed = false;
  uint16_t chipId = 0;
  const char *why = nullptr;

  void fail(const char *w) {
    why = w;
    stage = FAILED;
  }
  void header() {
    segments = buf[1];
    chipId = buf[12] | buf[13] << 8;
    hashed = buf[23] == 1;
    if (buf[0] != 0xE9 || segments == 0 || segments > 16) return fail("Not an ESP32 firmware");
    if (chipId != CHIP_ESP32S3) return fail("Firmware for another chip, not ESP32-S3");
    stage = SEGMENT;
  }
  // dataStart: position in the image right after this segment's header.
  void segment(uint32_t dataStart) {
    left = le32(buf + 4);
    if (left > 0x1000000) return fail("The firmware is damaged");
    segment_++;
    if (segment_ == segments) {
      uint32_t end = dataStart + left;
      uint32_t padded = (end + 16) & ~15u;
      tail = padded - end;
      total = padded + (hashed ? 32 : 0);
    }
    stage = DATA;
    if (!left) nextSegment();
  }
  void nextSegment() {
    if (segment_ < segments) {
      stage = SEGMENT;
    } else {
      stage = TAIL;
      left = tail;
    }
  }
  void finish() {
    uint8_t out[32];
    sha.finish(out);
    if (memcmp(out, buf, 32) != 0) fail("Firmware hash mismatch");
    else stage = DONE;
  }
  uint32_t tail = 0;
};

}  // namespace img
