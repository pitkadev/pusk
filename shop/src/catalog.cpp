#include "catalog.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>

namespace cat {

// ---------------------------------------------------------------- text

static void putUtf8(std::string &s, uint32_t cp) {
  if (cp < 0x80) {
    s += (char)cp;
  } else if (cp < 0x800) {
    s += (char)(0xC0 | (cp >> 6));
    s += (char)(0x80 | (cp & 0x3F));
  } else {
    s += (char)(0xE0 | (cp >> 12));
    s += (char)(0x80 | ((cp >> 6) & 0x3F));
    s += (char)(0x80 | (cp & 0x3F));
  }
}

// What a character becomes on the screen: itself, a plain stand-in, or nothing (0).
static uint32_t shown(uint32_t cp) {
  static const char LATIN1[] = "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty";
  static const char LATIN_A[] =
      "AaAaAaCcCcCcCcDdDdEeEeEeEeEeGgGgGgGgHhHhIiIiIiIiIiJjJjKkkLlLlLlLlLlNnNnNnnNnOoOoOoOoRrRrRrSsSsSsSsTtTtTtUuUuUuUuUuUuWwYyYZzZzZzs";
  if (cp == '\n') return '\n';
  if (cp < 0x20 || cp == 0x7F) return ' ';
  if (cp < 0x7F) return cp;
  if (cp == 0xA0 || cp == 0x3000 || (cp >= 0x2000 && cp <= 0x200A)) return ' ';
  if (cp == 0xAB || cp == 0xBB || cp == 0xB7 || cp == 0xD7) return cp;
  if (cp >= 0xC0 && cp <= 0xFF) return LATIN1[cp - 0xC0];
  if (cp >= 0x100 && cp <= 0x17F) return LATIN_A[cp - 0x100];
  if ((cp >= 0x410 && cp <= 0x44F) || cp == 0x401 || cp == 0x451) return cp;
  if (cp == 0x2013 || cp == 0x2014 || cp == 0x2026 || cp == 0x2022 || cp == 0x2116) return cp;
  if (cp == 0x2010 || cp == 0x2011 || cp == 0x2012 || cp == 0x2015 || cp == 0x2212) return '-';
  if (cp == 0x2018 || cp == 0x2019 || cp == 0x201A || cp == 0x2032) return '\'';
  if (cp == 0x201C || cp == 0x201D || cp == 0x201E || cp == 0x2033) return '"';
  if (cp >= 0xFF01 && cp <= 0xFF5E) return cp - 0xFEE0;  // full-width forms of ASCII
  return 0;
}

std::string clean(const std::string &in, bool keepLines) {
  std::string out;
  out.reserve(in.size());
  bool space = false, line = false;
  for (size_t i = 0; i < in.size();) {
    uint8_t c = in[i];
    uint32_t cp;
    size_t n;
    if (c < 0x80) cp = c, n = 1;
    else if ((c >> 5) == 6) cp = c & 0x1F, n = 2;
    else if ((c >> 4) == 14) cp = c & 0x0F, n = 3;
    else if ((c >> 3) == 30) cp = c & 0x07, n = 4;
    else cp = 0, n = 1;
    if (i + n > in.size()) break;
    for (size_t k = 1; k < n; k++) cp = cp << 6 | ((uint8_t)in[i + k] & 0x3F);
    i += n;

    uint32_t s = shown(cp);
    if (s == '\n' && !keepLines) s = ' ';
    if (!s) continue;
    if (s == ' ') {
      space = true;
    } else if (s == '\n') {
      line = true;
    } else {
      if (!out.empty()) {
        if (line) out += '\n';
        else if (space) out += ' ';
      }
      space = line = false;
      putUtf8(out, s);
    }
  }
  return out;
}

// Cuts s to at most max bytes, at a word if there is one near, and marks the cut.
static std::string shorten(const std::string &s, size_t max) {
  if (s.size() <= max) return s;
  size_t n = max;
  while (n > 0 && ((uint8_t)s[n] & 0xC0) == 0x80) n--;
  size_t sp = s.find_last_of(" \n", n);
  if (sp != std::string::npos && sp > max * 3 / 4) n = sp;
  return s.substr(0, n) + "…";
}

static std::string lower(const std::string &s) {
  std::string t = s;
  for (auto &c : t) c = (char)tolower((unsigned char)c);
  return t;
}

// "adv" as a word of its own: "Cardputer-Adv", "& ADV", but not "advanced".
static bool saysAdv(const std::string &text) {
  std::string t = lower(text);
  for (size_t p = t.find("adv"); p != std::string::npos; p = t.find("adv", p + 1)) {
    bool before = p == 0 || !isalpha((unsigned char)t[p - 1]);
    bool after = p + 3 >= t.size() || !isalpha((unsigned char)t[p + 3]);
    if (before && after) return true;
  }
  return false;
}

std::string countText(uint32_t n) {
  char b[32];
  if (n >= 1000000) snprintf(b, sizeof b, "%.1fM", n / 1000000.0);
  else if (n >= 10000) snprintf(b, sizeof b, "%uk", (unsigned)((n + 500) / 1000));
  else if (n >= 1000) snprintf(b, sizeof b, "%.1fk", n / 1000.0);
  else snprintf(b, sizeof b, "%u", (unsigned)n);
  return b;
}

// ---------------------------------------------------------------- the catalog file

static std::string field(const std::string &s) {
  std::string t;
  for (char c : s) {
    if (c == '\\') t += "\\\\";
    else if (c == '\n') t += "\\n";
    else if (c == '\t') t += ' ';
    else t += c;
  }
  return t;
}

static std::string unfield(const std::string &s) {
  std::string t;
  for (size_t i = 0; i < s.size(); i++) {
    if (s[i] == '\\' && i + 1 < s.size()) {
      i++;
      t += s[i] == 'n' ? '\n' : s[i];
    } else {
      t += s[i];
    }
  }
  return t;
}

static std::string plain(std::string s) {  // for the parts of the versions list
  for (auto &c : s)
    if (c == '|' || c == ';' || c == '\t' || c == '\n') c = ' ';
  return s;
}

std::string toLine(const Item &it) {
  char num[16];
  snprintf(num, sizeof num, "%u", (unsigned)it.downloads);
  std::string l = it.fid + "\t" + num + "\t" + it.latest.date + "\t" + (it.adv ? "A" : "-") + "\t" + field(it.name) + "\t" +
                  field(it.author) + "\t" + field(it.latest.version) + "\t" + it.latest.file + "\t" + field(it.desc) + "\t";
  for (size_t i = 0; i < it.older.size(); i++) {
    if (i) l += ';';
    l += plain(it.older[i].version) + "|" + it.older[i].date + "|" + it.older[i].file;
  }
  return l;
}

static std::vector<std::string> split(const std::string &s, char sep) {
  std::vector<std::string> v;
  size_t a = 0;
  for (;;) {
    size_t b = s.find(sep, a);
    if (b == std::string::npos) {
      v.push_back(s.substr(a));
      return v;
    }
    v.push_back(s.substr(a, b - a));
    a = b + 1;
  }
}

bool fromLine(const std::string &line, Item &out) {
  std::string l = line;
  while (!l.empty() && (l.back() == '\n' || l.back() == '\r')) l.pop_back();
  auto f = split(l, '\t');
  if (f.size() < 10 || f[0].empty() || f[4].empty() || f[7].empty()) return false;
  out = Item();
  out.fid = f[0];
  out.downloads = strtoul(f[1].c_str(), nullptr, 10);
  out.latest.date = f[2];
  out.adv = f[3] == "A";
  out.name = unfield(f[4]);
  out.author = unfield(f[5]);
  out.latest.version = unfield(f[6]);
  out.latest.file = f[7];
  out.desc = unfield(f[8]);
  if (!f[9].empty())
    for (auto &v : split(f[9], ';')) {
      auto p = split(v, '|');
      if (p.size() == 3 && !p[2].empty()) out.older.push_back({p[0], p[1], p[2]});
    }
  return true;
}

// ---------------------------------------------------------------- reading the M5Burner list

std::string tidyName(const std::string &name);

BurnerReader::BurnerReader(const char *category, std::function<void(const std::string &)> emit)
    : sax(*this, 2048), category(category), emit(emit) {}

// The list is [ {firmware, "versions": [ {version}, ... ]}, ... ]: a firmware is a container
// at depth 2, one of its versions at depth 4.
void BurnerReader::open(JsonSax &p, char kind) {
  if (kind != '{') return;
  if (p.depth() == 2) {
    item = Item();
    versions.clear();
    itemCategory.clear();
  } else if (p.depth() == 4 && p.keyAt(2) == "versions") {
    ver = Version();
    verPublished = true;
  }
}

void BurnerReader::value(JsonSax &p, const std::string &v, bool isString) {
  const std::string &k = p.key();
  if (p.depth() == 2) {
    if (k == "fid") item.fid = v;
    else if (k == "name") item.name = v;
    else if (k == "author") item.author = v;
    else if (k == "description") item.desc = v;
    else if (k == "category") itemCategory = v;
    else if (k == "download") item.downloads = strtoul(v.c_str(), nullptr, 10);
  } else if (p.depth() == 4 && p.keyAt(2) == "versions") {
    if (k == "version") ver.version = v;
    else if (k == "published_at") ver.date = v;
    else if (k == "file") ver.file = v;
    else if (k == "published") verPublished = v != "false";
  }
}

// A file name the CDN serves and Pusk can use: no path tricks, not a source file.
static bool usableFile(const std::string &f) {
  if (f.empty() || f.size() > 120) return false;
  for (char c : f)
    if (!(isalnum((unsigned char)c) || c == '.' || c == '_' || c == '-')) return false;
  size_t dot = f.rfind('.');
  if (dot == std::string::npos) return true;
  std::string ext = lower(f.substr(dot + 1));
  return ext == "bin" || ext.size() > 4;  // some are stored as "<hash>file"
}

void BurnerReader::close(JsonSax &p, char kind) {
  if (kind != '{') return;
  if (p.depth() == 4 && p.keyAt(2) == "versions") {
    if (verPublished && usableFile(ver.file)) versions.push_back(ver);
    return;
  }
  if (p.depth() != 2) return;
  seen++;
  if (itemCategory != category || versions.empty() || item.fid.empty()) return;

  // The newest version by date; of equal dates the one listed last.
  std::stable_sort(versions.begin(), versions.end(), [](const Version &a, const Version &b) { return a.date < b.date; });
  item.latest = versions.back();
  for (int i = (int)versions.size() - 2; i >= 0 && item.older.size() < 8; i--) item.older.push_back(versions[i]);

  item.adv = saysAdv(item.name) || saysAdv(item.desc);
  item.name = shorten(tidyName(clean(item.name)), 60);
  item.author = shorten(clean(item.author), 24);
  item.desc = shorten(clean(item.desc, true), 520);
  item.latest.version = shorten(clean(item.latest.version), 24);
  for (auto &v : item.older) v.version = shorten(clean(v.version), 24);
  if (item.name.size() < 2) return;
  for (char c : item.fid)
    if (!isalnum((unsigned char)c)) return;
  kept++;
  emit(toLine(item));
}

// ---------------------------------------------------------------- names for files

// Words that only say what the firmware is for.
static bool noiseWord(const std::string &w) {
  static const char *words[] = {"cardputer", "m5cardputer", "cardputers", "m5stack", "m5", "adv", "advanced", "stamps3", "v1",
                                "v1.1",      "for",         "the",        "and",     "with", "by", "on",       "firmware", nullptr};
  for (int i = 0; words[i]; i++)
    if (w == words[i]) return true;
  return false;
}

// A token like "Cardputer-Adv" or "(ADV)": nothing in it but noise words.
static bool noiseToken(const std::string &token) {
  std::string t = lower(token), part;
  bool any = false;
  for (size_t i = 0; i <= t.size(); i++) {
    char c = i < t.size() ? t[i] : '-';
    if (isalnum((unsigned char)c) || c == '.') {
      part += c;
      continue;
    }
    while (!part.empty() && part.back() == '.') part.pop_back();
    if (!part.empty()) {
      if (!noiseWord(part)) return false;
      any = true;
    }
    part.clear();
  }
  return any;
}

static bool versionToken(const std::string &t) {
  size_t i = t[0] == 'v' || t[0] == 'V' ? 1 : 0;
  int dots = 0, digits = 0;
  for (; i < t.size(); i++) {
    if (isdigit((unsigned char)t[i])) digits++;
    else if (t[i] == '.') dots++;
    else return false;
  }
  return digits > 0 && dots > 0;
}

static bool separatorToken(const std::string &t) {
  return t == "-" || t == "|" || t == "+" || t == ":" || t == "–" || t == "—" || t == "·" || t == "/" || t == "&";
}

std::string tidyName(const std::string &name) {
  std::vector<std::string> tokens;
  for (auto &t : split(name, ' '))
    if (!t.empty()) tokens.push_back(t);
  size_t a = 0, b = tokens.size();
  while (a < b && (noiseToken(tokens[a]) || separatorToken(tokens[a]))) a++;
  while (b > a && (noiseToken(tokens[b - 1]) || separatorToken(tokens[b - 1]))) b--;
  std::string out;
  for (size_t i = a; i < b; i++) out += (out.empty() ? "" : " ") + tokens[i];
  return out.size() >= 2 ? out : name;
}

std::string shortName(const std::string &name) {
  // Without what stands in brackets.
  std::string flat;
  int depth = 0;
  for (char c : clean(name)) {
    if (c == '(' || c == '[') depth++;
    else if (c == ')' || c == ']') depth = std::max(0, depth - 1);
    else if (!depth) flat += c;
  }
  std::vector<std::string> tokens;
  for (auto &t : split(flat, ' '))
    if (!t.empty()) tokens.push_back(t);

  std::string out;
  bool started = false;
  for (size_t i = 0; i < tokens.size(); i++) {
    const std::string &t = tokens[i];
    bool sep = t == "-" || t == "|" || t == "+" || t == ":" || t == "–" || t == "—" || t == "·" || t == "/";
    bool amp = t == "&";
    bool noise = sep || noiseToken(t) || (started && versionToken(t)) ||
                 (amp && (i + 1 >= tokens.size() || noiseToken(tokens[i + 1])));
    if (!started) {
      if (noise || amp) continue;  // "Cardputer ADV Doom" starts at "Doom"
      started = true;
    } else if (noise) {
      break;
    }
    if (!out.empty()) out += ' ';
    out += t;
    while (!out.empty() && (out.back() == ':' || out.back() == ',')) out.pop_back();
  }
  if (out.size() < 2) out = flat;

  // Only what every file system takes, and not too long.
  std::string safe;
  for (char c : out) {
    if (isalnum((unsigned char)c) || c == '.' || c == '_' || c == '-' || c == '+') safe += c;
    else if ((c == ' ' || c == '/' || c == '&') && !safe.empty() && safe.back() != ' ') safe += c == '/' ? '-' : ' ';
  }
  if (safe.size() > 32) {
    size_t sp = safe.rfind(' ', 32);
    safe.erase(sp != std::string::npos && sp >= 12 ? sp : 32);
  }
  while (!safe.empty() && (safe.back() == ' ' || safe.back() == '.' || safe.back() == '-')) safe.pop_back();
  return safe.empty() ? "firmware" : safe;
}

// ---------------------------------------------------------------- the catalog in memory

void Catalog::clear() {
  std::vector<Row>().swap(rows);
  std::vector<char>().swap(pool);
  std::vector<uint16_t>().swap(view);
}

void Catalog::shrink() {
  std::vector<Row>(rows).swap(rows);
  std::vector<char>(pool).swap(pool);
}

const char *Catalog::author(size_t i) const {
  const char *n = name(i);
  return n + strlen(n) + 1;
}

int Catalog::add(const std::string &line, uint32_t fileOffset) {
  // fid, downloads, date, flags, name, author: the first six fields.
  size_t pos[7];
  size_t p = 0;
  for (int i = 0; i < 6; i++) {
    pos[i] = p;
    p = line.find('\t', p);
    if (p == std::string::npos) return -1;
    p++;
  }
  pos[6] = p;
  auto get = [&](int i) { return line.substr(pos[i], pos[i + 1] - pos[i] - 1); };
  std::string name = unfield(get(4)), author = unfield(get(5)), date = get(2);
  if (name.empty() || rows.size() >= 65535) return -1;

  Row r;
  r.off = fileOffset;
  r.downloads = strtoul(get(1).c_str(), nullptr, 10);
  int y = 0, m = 0, d = 0;
  sscanf(date.c_str(), "%d-%d-%d", &y, &m, &d);
  r.days = y >= 2020 ? (uint16_t)std::min(65535, (y - 2020) * 372 + (m - 1) * 31 + d) : 0;
  r.flags = get(3) == "A" ? ADV : 0;
  r.name = pool.size();
  pool.insert(pool.end(), name.begin(), name.end());
  pool.push_back(0);
  pool.insert(pool.end(), author.begin(), author.end());
  pool.push_back(0);
  rows.push_back(r);
  return rows.size() - 1;
}

static bool containsNoCase(const char *hay, const std::string &needle) {
  size_t n = needle.size();
  for (const char *h = hay; *h; h++) {
    size_t k = 0;
    while (k < n && h[k] && tolower((unsigned char)h[k]) == needle[k]) k++;
    if (k == n) return true;
  }
  return false;
}

// 0: the name starts with the word, 1: a word of the name does, 2: neither.
static int rank(const char *name, const std::string &word) {
  bool start = true;
  for (const char *h = name; *h; h++) {
    if (start) {
      size_t k = 0;
      while (k < word.size() && h[k] && tolower((unsigned char)h[k]) == word[k]) k++;
      if (k == word.size()) return h == name ? 0 : 1;
    }
    start = !isalnum((unsigned char)*h);
  }
  return 2;
}

void Catalog::query(const std::string &text, Sort sort, bool advOnly) {
  std::vector<std::string> words;
  for (auto &w : split(lower(text), ' '))
    if (!w.empty()) words.push_back(w);

  std::vector<uint8_t> ranks(rows.size(), 0);
  view.clear();
  for (size_t i = 0; i < rows.size(); i++) {
    if (advOnly && !(rows[i].flags & ADV)) continue;
    bool ok = true;
    for (auto &w : words)
      if (!containsNoCase(name(i), w) && !containsNoCase(author(i), w)) {
        ok = false;
        break;
      }
    if (!ok) continue;
    if (!words.empty()) ranks[i] = rank(name(i), words[0]);
    view.push_back(i);
  }
  std::sort(view.begin(), view.end(), [&](uint16_t a, uint16_t b) {
    if (ranks[a] != ranks[b]) return ranks[a] < ranks[b];
    const Row &x = rows[a], &y = rows[b];
    if (sort == NEWEST && x.days != y.days) return x.days > y.days;
    if (sort == BY_NAME) {
      int c = strcasecmp(name(a), name(b));
      if (c) return c < 0;
    }
    if (x.downloads != y.downloads) return x.downloads > y.downloads;
    return a < b;
  });
}

}  // namespace cat
