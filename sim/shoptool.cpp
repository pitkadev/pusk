// PC test bench for the shop's catalog code (shop/src/catalog.cpp).
//   shoptool build burner.json catalog.tsv   the M5Burner list -> catalog file, fed in small pieces
//   shoptool stats catalog.tsv [query]        load it as the device does, show numbers and a search
//   shoptool names catalog.tsv                file names the shop would give
//   shoptool image file.bin out.bin [chunk]   what a download does: find the app in the file, follow and check it
#include <stdio.h>
#include <string.h>

#include <fstream>
#include <iostream>
#include <sstream>

#include "catalog.h"
#include "image.h"

static std::string slurp(const char *path) {
  std::ifstream f(path, std::ios::binary);
  std::stringstream ss;
  ss << f.rdbuf();
  return ss.str();
}

int main(int argc, char **argv) {
  if (argc < 3) return fprintf(stderr, "usage: shoptool build|stats|names|image FILE ...\n"), 2;
  std::string op = argv[1];
  if (op == "build" && argc > 3) {
    std::string json = slurp(argv[2]);
    FILE *out = fopen(argv[3], "wb");
    size_t bytes = 0;
    cat::BurnerReader r("cardputer", [&](const std::string &line) {
      fwrite(line.data(), 1, line.size(), out);
      fputc('\n', out);
      bytes += line.size() + 1;
    });
    for (size_t i = 0; i < json.size(); i += 1337) r.feed(json.data() + i, std::min<size_t>(1337, json.size() - i));
    fclose(out);
    printf("%u firmware in the list, %u kept, %zu bytes written\n", r.seen, r.kept, bytes);
  } else if (op == "stats" || op == "names") {
    std::ifstream f(argv[2], std::ios::binary);
    cat::Catalog c;
    std::string line;
    std::vector<std::string> lines;
    uint32_t off = 0;
    int bad = 0;
    while (std::getline(f, line)) {
      if (c.add(line, off) < 0) bad++;
      else lines.push_back(line);
      off += line.size() + 1;
    }
    if (op == "names") {
      c.query("", cat::Catalog::POPULAR, false);
      for (size_t i = 0; i < c.count(); i++) printf("%-34s <- %s\n", cat::shortName(c.name(c.at(i))).c_str(), c.name(c.at(i)));
      return 0;
    }
    printf("%zu rows, %d broken lines, %zu bytes of RAM\n", c.size(), bad, c.memory());
    std::string q = argc > 3 ? argv[3] : "";
    for (int sort = 0; sort < 3; sort++) {
      c.query(q, (cat::Catalog::Sort)sort, false);
      printf("-- query '%s' sort %d: %zu found\n", q.c_str(), sort, c.count());
      for (size_t i = 0; i < c.count() && i < 8; i++) {
        size_t r = c.at(i);
        printf("   %-44s %-16s %9s %s\n", c.name(r), c.author(r), cat::countText(c.downloads(r)).c_str(), c.flags(r) & cat::Catalog::ADV ? "ADV" : "");
      }
    }
    c.query(q, cat::Catalog::POPULAR, true);
    printf("-- ADV only: %zu found\n", c.count());
    cat::Item it;
    if (c.count() && cat::fromLine(lines[c.at(0)], it))
      printf("first: %s | %s | %s %s | %s | older %zu\n%s\n", it.name.c_str(), it.author.c_str(), it.latest.version.c_str(), it.latest.date.c_str(),
             it.latest.file.c_str(), it.older.size(), it.desc.c_str());
  } else if (op == "image" && argc > 3) {
    std::string file = slurp(argv[2]);
    size_t chunk = argc > 4 ? atoi(argv[4]) : 1460;
    img::AppPlace place;
    const uint8_t *f = (const uint8_t *)file.data();
    if (file.size() < img::FIRST_BYTES) return printf("findApp: too short\n"), 1;
    size_t tableLen = file.size() >= img::TABLE_AT + img::TABLE_BYTES ? img::TABLE_BYTES : 0;
    const char *err = img::findApp(f, f + (tableLen ? img::TABLE_AT : 0), tableLen, file.size(), place);
    if (err) return printf("findApp: %s\n", err), 1;
    printf("app at 0x%X, at most %u bytes, data partition in the file: %s\n", place.offset, place.limit, place.hasData ? "yes" : "no");
    img::ImageStream st;
    FILE *out = fopen(argv[3], "wb");
    size_t p = place.offset;
    uint32_t knownAt = 0;
    uint32_t rnd = 12345;
    while (!st.done() && p < file.size()) {
      rnd = rnd * 1103515245 + 12345;
      size_t n = std::min(chunk ? chunk : 1 + (rnd >> 16) % 3000, file.size() - p);  // chunk 0: random sizes
      size_t used = st.feed((const uint8_t *)file.data() + p, n);
      fwrite(file.data() + p, 1, used, out);
      p += used;
      if (st.length() && !knownAt) knownAt = st.taken();
      if (used < n) break;
    }
    fclose(out);
    printf("%s: took %u bytes, length %u (known after %u bytes), chip %u%s%s\n", st.ok() ? "OK" : "FAILED", st.taken(), st.length(), knownAt,
           st.chip(), st.error() ? ", " : "", st.error() ? st.error() : "");
    return st.ok() ? 0 : 1;
  }
  return 0;
}
