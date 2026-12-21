#include "d64edit.h"
#include <map>
#include <set>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cctype>
#include <array>
#include <cstdlib>

namespace d64e {

const int DIR_TRACK = 18;
static const int DIR_ORDER[18] = { 1, 4, 7, 10, 13, 16, 2, 5, 8, 11, 14, 17, 3, 6, 9, 12, 15, 18 };
const int MAX_ENTRIES = 18 * 8;
const char* TYPES[5] = { "DEL", "SEQ", "PRG", "USR", "REL" };

int sectorsPerTrack(int t) { return t <= 17 ? 21 : t <= 24 ? 19 : t <= 30 ? 18 : 17; }

// ---------------------------------------------------------------- PETSCII <-> text
static const char* GFX_A1 = "▌▄▔▁▏▒▕░◤▐├▗└┐▂┌┴┬┤▎▍▋▀▃▅⌟▖▝┘▘▞";
static const char* GFX_C0 = "─♠│⎺⎻⎼⎽⎸⎹╮╰╯⌞╲╱⌜⌝●_♥⎢╭╳○♣⎥♦┼▧┃π◥";
const char* GRAPHICS = "─♠│⎺⎻⎼⎽⎸⎹╮╰╯⌞╲╱⌜⌝●_♥⎢╭╳○♣⎥♦┼▧┃π◥▌▄▔▁▏▒▕░◤▐├▗└┐▂┌┴┬┤▎▍▋▀▃▅⌟▖▝┘▘▞";

std::vector<std::string> utf8Chars(const std::string& s) {
  std::vector<std::string> o;
  for (size_t i = 0; i < s.size();) {
    unsigned char c = s[i]; int n = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
    o.push_back(s.substr(i, n)); i += n;
  }
  return o;
}

static std::string toTextTab[256];
static std::map<std::string, int> fromTextTab;
static struct TextInit {
  TextInit() {
    for (int b = 0x20; b <= 0x5F; b++) toTextTab[b] = std::string(1, (char)b);
    toTextTab[0x5C] = "£"; toTextTab[0x5E] = "↑"; toTextTab[0x5F] = "←";
    auto a = utf8Chars(GFX_A1), c = utf8Chars(GFX_C0);
    for (size_t i = 0; i < a.size(); i++) toTextTab[0xA1 + i] = a[i];
    for (size_t i = 0; i < c.size(); i++) { toTextTab[0xC0 + i] = c[i]; toTextTab[0x60 + i] = c[i]; }
    for (int b = 0xFF; b >= 0x20; b--) if (!toTextTab[b].empty() && !(b >= 0x60 && b <= 0x7F)) fromTextTab[toTextTab[b]] = b;
  }
} textInit;

std::string petsciiToText(const Bytes& bytes, bool full) {
  std::string s;
  for (uint8_t b : bytes) {
    if (b == 0xA0 && !full) break;
    s += b == 0xA0 ? std::string(" ") : (!toTextTab[b].empty() ? toTextTab[b] : std::string("▓"));
  }
  return s;
}

static std::string upper(const std::string& ch) {
  if (ch.size() == 1) return std::string(1, (char)toupper((unsigned char)ch[0]));
  return ch;
}
int petsciiOf(const std::string& ch) {
  auto it = fromTextTab.find(ch);
  if (it == fromTextTab.end()) it = fromTextTab.find(upper(ch));
  return it == fromTextTab.end() ? -1 : it->second;
}
bool isPetsciiChar(const std::string& ch) { return petsciiOf(ch) >= 0; }

Bytes textToPetscii(const std::string& text, size_t length) {
  Bytes out(length, 0xA0);
  size_t i = 0;
  for (auto& ch : utf8Chars(text)) {
    if (i >= length) break;
    int b = petsciiOf(ch);
    if (b >= 0) out[i++] = (uint8_t)b;
  }
  return out;
}

// ---------------------------------------------------------------- disk
Disk::Disk(Bytes b, int t) : bytes(std::move(b)), tracks(t) {
  first.assign(t + 1, 0);
  int n = 0;
  for (int tr = 1; tr <= t; tr++) { first[tr] = n; n += sectorsPerTrack(tr); }
  totalSectors = n;
}

static Entry newEntry(int type, const std::string& name) {
  Entry e; e.raw.assign(32, 0); e.type = type; e.name = textToPetscii(name, 16);
  return e;
}
static Entry entryFromRaw(const Bytes& raw) {
  Entry e; e.raw = raw; e.type = raw[2]; e.track = raw[3]; e.sector = raw[4];
  e.name.assign(raw.begin() + 5, raw.begin() + 21); e.blocks = raw[30] | (raw[31] << 8);
  return e;
}
static Bytes entryToRaw(const Entry& e) {
  Bytes raw = e.raw;
  raw.resize(32, 0);
  raw[0] = raw[1] = 0;
  raw[2] = (uint8_t)e.type; raw[3] = (uint8_t)e.track; raw[4] = (uint8_t)e.sector;
  for (int i = 0; i < 16; i++) raw[5 + i] = i < (int)e.name.size() ? e.name[i] : 0xA0;
  raw[30] = e.blocks & 0xFF; raw[31] = (e.blocks >> 8) & 0xFF;
  return raw;
}

Disk Disk::create(int tracks, const std::string& name, const std::string& id) {
  tracks = tracks == 40 ? 40 : 35;
  Disk d(Bytes(tracks == 40 ? 196608 : 174848, 0), tracks);
  int h = d.offset(DIR_TRACK, 0);
  Bytes& b = d.bytes;
  b[h] = DIR_TRACK; b[h + 1] = 1; b[h + 2] = 0x41;
  std::fill(b.begin() + h + 0x90, b.begin() + h + 0xAB, 0xA0);
  Bytes n = textToPetscii(name.empty() ? "NEW DISK" : name, 16), i = textToPetscii(id.empty() ? "00" : id, 2);
  std::copy(n.begin(), n.end(), b.begin() + h + 0x90);
  std::copy(i.begin(), i.end(), b.begin() + h + 0xA2);
  b[h + 0xA5] = 0x32; b[h + 0xA6] = 0x41;      // DOS type "2A"
  if (tracks == 40) d.bamExt = h + 0xC0;       // SpeedDOS layout
  for (int t = 1; t <= d.allocTracks(); t++) for (int s = 0; s < sectorsPerTrack(t); s++) d.setFree(t, s, true);
  d.setFree(DIR_TRACK, 0, false);
  d.saveDirectory();
  return d;
}

Disk Disk::open(const Bytes& data, std::vector<std::string>& notes) {
  int tracks = 0; bool err = false;
  switch (data.size()) {
    case 174848: tracks = 35; break; case 175531: tracks = 35; err = true; break;
    case 196608: tracks = 40; break; case 197376: tracks = 40; err = true; break;
    case 205312: tracks = 42; break; case 206114: tracks = 42; err = true; break;
    default: throw Error("size");
  }
  int n = tracks == 35 ? 683 : tracks == 40 ? 768 : 802;
  Disk d(Bytes(data.begin(), data.begin() + n * 256), tracks);
  notes.clear();
  if (err) notes.push_back("The image contained error info. It is not kept when you save.");
  d.loadDirectory();
  if (d.tracks > 35) {
    d.detectExtendedBam();
    if (d.bamExt < 0) notes.push_back("Tracks 36 to " + std::to_string(d.tracks) + " have no SpeedDOS or DolphinDOS BAM; they are left untouched.");
  }
  if (d.tracks > 40) notes.push_back("Tracks 41 and 42 are left untouched.");
  int fixed = d.repairBam();
  if (fixed) notes.push_back(std::to_string(fixed) + " sectors used by files were marked free in the BAM; they are now marked used.");
  return d;
}

Bytes Disk::name() const { int h = offset(DIR_TRACK, 0); return Bytes(bytes.begin() + h + 0x90, bytes.begin() + h + 0xA0); }
void Disk::setName(const Bytes& b) { int h = offset(DIR_TRACK, 0); for (size_t i = 0; i < b.size() && i < 16; i++) bytes[h + 0x90 + i] = b[i]; }
Bytes Disk::id() const { int h = offset(DIR_TRACK, 0); return Bytes(bytes.begin() + h + 0xA2, bytes.begin() + h + 0xA4); }
void Disk::setId(const Bytes& b) { int h = offset(DIR_TRACK, 0); for (size_t i = 0; i < b.size() && i < 2; i++) bytes[h + 0xA2 + i] = b[i]; }
Bytes Disk::dosType() const { int h = offset(DIR_TRACK, 0); return Bytes(bytes.begin() + h + 0xA5, bytes.begin() + h + 0xA7); }

// Tracks 36-40: SpeedDOS keeps the BAM at 0xC0, DolphinDOS at 0xAC. A layout counts if every free counter
// matches its bitmap. If both fit, prefer the one that does not mark file sectors as free, then the one
// with more free sectors.
void Disk::detectExtendedBam() {
  int h = offset(DIR_TRACK, 0);
  std::set<int> fs;
  for (auto& e : entries) for (auto& p : fileSectors(e)) if (p.first > 35) fs.insert(p.first * 32 + p.second);
  int bestBase = -1, bestFree = 0, bestConf = 0;
  for (int base : { 0xC0, 0xAC }) {
    bool ok = true; int fr = 0, conflicts = 0;
    for (int t = 36; t <= 40; t++) {
      int p = h + base + 4 * (t - 36), bits = 0;
      for (int s = 0; s < sectorsPerTrack(t); s++)
        if (bytes[p + 1 + (s >> 3)] & (1 << (s & 7))) { bits++; if (fs.count(t * 32 + s)) conflicts++; }
      if (bytes[p] != bits) ok = false;
      fr += bits;
    }
    if (!ok || !fr) continue;
    if (bestBase < 0 || conflicts < bestConf || (conflicts == bestConf && fr > bestFree)) { bestBase = base; bestFree = fr; bestConf = conflicts; }
  }
  if (bestBase >= 0) bamExt = h + bestBase;
}

int Disk::bamPos(int t) const {
  if (t <= 35) return offset(DIR_TRACK, 0) + 4 * t;
  if (t <= 40 && bamExt >= 0) return bamExt + 4 * (t - 36);
  return -1;
}
bool Disk::isFree(int t, int s) const { int p = bamPos(t); return p >= 0 && (bytes[p + 1 + (s >> 3)] & (1 << (s & 7))); }
void Disk::setFree(int t, int s, bool fr) {
  int p = bamPos(t);
  if (p < 0 || isFree(t, s) == fr) return;
  bytes[p + 1 + (s >> 3)] ^= 1 << (s & 7);
  bytes[p] = (uint8_t)(bytes[p] + (fr ? 1 : -1));
}
int Disk::freeOnTrack(int t) const { int p = bamPos(t); return p < 0 ? 0 : bytes[p]; }
int Disk::blocksFree() const { int n = 0; for (int t = 1; t <= allocTracks(); t++) if (t != DIR_TRACK) n += freeOnTrack(t); return n; }
int Disk::blocksTotal() const { int n = 0; for (int t = 1; t <= allocTracks(); t++) if (t != DIR_TRACK) n += sectorsPerTrack(t); return n; }

int Disk::repairBam() {
  int fixed = 0;
  auto mark = [&](int t, int s) { if (isFree(t, s)) { setFree(t, s, false); fixed++; } };
  mark(DIR_TRACK, 0);
  for (auto& p : dirSectors) mark(p.first, p.second);
  for (auto& e : entries) for (auto& p : fileSectors(e)) mark(p.first, p.second);
  return fixed;
}

Disk::Chain Disk::chain(int t, int s) const {
  Chain c; c.ok = true;
  std::set<int> seen;
  while (t != 0) {
    if (!valid(t, s) || seen.count(index(t, s))) { c.ok = false; break; }
    seen.insert(index(t, s));
    c.sectors.push_back({ t, s });
    int o = offset(t, s);
    int nt = bytes[o], ns = bytes[o + 1];
    t = nt; s = ns;
  }
  return c;
}

std::vector<TS> Disk::fileSectors(const Entry& e) const {
  if (!e.track) return {};
  auto c = chain(e.track, e.sector);
  std::set<int> dir = { index(DIR_TRACK, 0) };
  for (auto& p : dirSectors) dir.insert(index(p.first, p.second));
  for (auto& p : c.sectors) if (dir.count(index(p.first, p.second))) return {};
  return c.sectors;
}

void Disk::loadDirectory() {
  entries.clear(); dirSectors.clear();
  int h = offset(DIR_TRACK, 0);
  auto c = chain(bytes[h], bytes[h + 1]);
  for (auto& p : c.sectors) {
    dirSectors.push_back(p);
    int o = offset(p.first, p.second);
    for (int i = 0; i < 8; i++) {
      Bytes raw(bytes.begin() + o + i * 32, bytes.begin() + o + i * 32 + 32);
      raw[0] = raw[1] = 0;
      if (raw[2] == 0) continue;
      entries.push_back(entryFromRaw(raw));
    }
  }
}

void Disk::saveDirectory() {
  int need = std::max(1, (int)std::ceil(entries.size() / 8.0));
  if (need > 18) throw Error("dirfull");
  for (auto& p : dirSectors) if (p.first == DIR_TRACK) setFree(p.first, p.second, true);
  std::vector<int> use;
  for (int s : DIR_ORDER) {
    if ((int)use.size() == need) break;
    if (isFree(DIR_TRACK, s)) use.push_back(s);
  }
  if ((int)use.size() < need) throw Error("dirfull");
  dirSectors.clear();
  for (int s : use) dirSectors.push_back({ DIR_TRACK, s });
  int h = offset(DIR_TRACK, 0);
  bytes[h] = DIR_TRACK; bytes[h + 1] = (uint8_t)use[0];
  for (size_t k = 0; k < use.size(); k++) {
    int s = use[k];
    setFree(DIR_TRACK, s, false);
    int o = offset(DIR_TRACK, s);
    std::fill(bytes.begin() + o, bytes.begin() + o + 256, 0);
    for (int i = 0; i < 8; i++) {
      size_t ei = k * 8 + i;
      if (ei < entries.size()) { Bytes raw = entryToRaw(entries[ei]); std::copy(raw.begin(), raw.end(), bytes.begin() + o + i * 32); }
    }
    bool last = k == use.size() - 1;
    bytes[o] = last ? 0 : DIR_TRACK;
    bytes[o + 1] = last ? 0xFF : (uint8_t)use[k + 1];
  }
}

Bytes Disk::readFile(const Entry& e) const {
  Bytes out;
  for (auto& p : fileSectors(e)) {
    int o = offset(p.first, p.second);
    int end = bytes[o] == 0 ? std::max(1, (int)bytes[o + 1]) + 1 : 256;
    for (int i = o + 2; i < o + end; i++) out.push_back(bytes[i]);
  }
  return out;
}

std::vector<int> Disk::trackOrder() const {
  std::vector<int> list;
  for (int t = 1; t <= allocTracks(); t++) if (t != DIR_TRACK) list.push_back(t);
  std::stable_sort(list.begin(), list.end(), [](int a, int b) {
    int da = std::abs(a - DIR_TRACK), db = std::abs(b - DIR_TRACK);
    return da != db ? da < db : a < b;
  });
  return list;
}

// Allocate n sectors like the 1541 DOS: start on the free track nearest to track 18, step through a track
// with the interleave, then continue on the next track away from the directory.
std::vector<TS> Disk::allocate(int n, int interleave) {
  if (n > blocksFree()) throw Error("full");
  auto order = trackOrder();
  auto nearest = [&]() { for (int t : order) if (freeOnTrack(t) > 0) return t; return 0; };
  auto freeFrom = [&](int t, int start) {
    int spt = sectorsPerTrack(t);
    for (int i = 0; i < spt; i++) { int s = (start + i) % spt; if (isFree(t, s)) return s; }
    return -1;
  };
  auto room = [&](int t) {
    int dir = t < DIR_TRACK ? -1 : 1, sum = 0;
    for (int u = t; u >= 1 && u <= allocTracks() && freeOnTrack(u) > 0; u += dir) sum += freeOnTrack(u);
    return sum;
  };
  auto start = [&]() { for (int t : order) if (freeOnTrack(t) > 0 && room(t) >= n) return t; return nearest(); };
  std::vector<TS> result;
  int t = 0, s = 0;
  for (int k = 0; k < n; k++) {
    if (k == 0) { t = start(); s = freeFrom(t, 0); }
    else if (freeOnTrack(t) > 0) { s = freeFrom(t, (s + interleave) % sectorsPerTrack(t)); }
    else {
      int dir = t < DIR_TRACK ? -1 : 1;
      int next = t + dir;
      while (next >= 1 && next <= allocTracks() && freeOnTrack(next) == 0) next += dir;
      if (next < 1 || next > allocTracks()) next = nearest();
      s = freeFrom(next, (s + interleave) % sectorsPerTrack(next));
      t = next;
    }
    if (t <= 0 || s < 0) throw Error("full");
    setFree(t, s, false);
    result.push_back({ t, s });
  }
  return result;
}

std::vector<TS> Disk::writeData(const Bytes& data, int interleave) {
  int n = std::max(1, (int)std::ceil(data.size() / 254.0));
  auto sectors = allocate(n, interleave);
  for (int k = 0; k < n; k++) {
    int o = offset(sectors[k].first, sectors[k].second);
    size_t from = (size_t)k * 254, cnt = data.size() > from ? std::min<size_t>(254, data.size() - from) : 0;
    std::fill(bytes.begin() + o, bytes.begin() + o + 256, 0);
    if (cnt) std::copy(data.begin() + from, data.begin() + from + cnt, bytes.begin() + o + 2);
    if (k < n - 1) { bytes[o] = (uint8_t)sectors[k + 1].first; bytes[o + 1] = (uint8_t)sectors[k + 1].second; }
    else { bytes[o] = 0; bytes[o + 1] = (uint8_t)(cnt + 1); }
  }
  return sectors;
}

void Disk::addFile(const std::string& nm, int type, const Bytes& data, int interleave, int at) {
  if ((int)entries.size() >= MAX_ENTRIES) throw Error("dirfull");
  Bytes backup = bytes;
  try {
    auto sectors = writeData(data, interleave ? interleave : 10);
    Entry e = newEntry(0x80 | type, nm);
    e.track = sectors[0].first; e.sector = sectors[0].second; e.blocks = (int)sectors.size();
    entries.insert(entries.begin() + (at < 0 ? (int)entries.size() : at), e);
    saveDirectory();
  } catch (...) {
    bytes = backup;
    throw;
  }
}

void Disk::addSeparator(const std::string& nm, int at) {
  if ((int)entries.size() >= MAX_ENTRIES) throw Error("dirfull");
  Entry e = newEntry(0x80, nm);
  entries.insert(entries.begin() + (at < 0 ? (int)entries.size() : at), e);
  saveDirectory();
}

void Disk::removeEntry(int i) {
  Entry e = entries[i];
  entries.erase(entries.begin() + i);
  auto own = fileSectors(e);
  if (!own.empty()) {
    std::set<int> keep;
    for (auto& o : entries) for (auto& p : fileSectors(o)) keep.insert(index(p.first, p.second));
    for (auto& p : own) if (!keep.count(index(p.first, p.second))) setFree(p.first, p.second, true);
    if ((e.type & 7) == 4 && e.raw[21]) for (auto& p : chain(e.raw[21], e.raw[22]).sectors) setFree(p.first, p.second, true);
  }
  saveDirectory();
}

void Disk::moveEntry(int from, int to) {
  Entry e = entries[from];
  entries.erase(entries.begin() + from);
  entries.insert(entries.begin() + to, e);
  saveDirectory();
}

std::vector<int> Disk::sectorMap() const {
  std::vector<int> map(totalSectors, -1);
  for (int t = 1; t <= tracks; t++)
    for (int s = 0; s < sectorsPerTrack(t); s++)
      if (bamPos(t) < 0 || !isFree(t, s)) map[index(t, s)] = -3;
  map[index(DIR_TRACK, 0)] = -2;
  for (auto& p : dirSectors) map[index(p.first, p.second)] = -2;
  auto claim = [&](int t, int s, int i) { int k = index(t, s); if (map[k] == -1 || map[k] == -3) map[k] = i; };
  for (size_t i = 0; i < entries.size(); i++) {
    const Entry& e = entries[i];
    for (auto& p : fileSectors(e)) claim(p.first, p.second, (int)i);
    if ((e.type & 7) == 4 && e.raw[21]) for (auto& p : chain(e.raw[21], e.raw[22]).sectors) claim(p.first, p.second, (int)i);
  }
  return map;
}

bool Disk::isFragmented(const Entry& e) const {
  auto sectors = fileSectors(e);
  std::set<int> visited = { sectors.empty() ? 0 : sectors[0].first };
  for (size_t k = 1; k < sectors.size(); k++) {
    int a = sectors[k - 1].first, b = sectors[k].first;
    if (a == b) continue;
    bool step = std::abs(a - b) == 1 || (std::min(a, b) == 17 && std::max(a, b) == 19);
    if (!step || visited.count(b)) return true;
    visited.insert(b);
  }
  return false;
}

bool Disk::movable(const Entry& e) const {
  int type = e.type & 7;
  if (type < 1 || type > 3 || fileSectors(e).empty()) return false;
  return chain(e.track, e.sector).ok;
}

Disk::DefragResult Disk::defragment(int interleave, bool eraseFree) {
  auto map = sectorMap();
  std::set<int> shared;
  std::map<int, int> owners;
  for (size_t i = 0; i < entries.size(); i++)
    for (auto& p : fileSectors(entries[i])) {
      int k = index(p.first, p.second);
      auto it = owners.find(k);
      if (it != owners.end() && it->second != (int)i) { shared.insert(it->second); shared.insert((int)i); }
      owners[k] = (int)i;
    }
  struct M { int idx; Bytes data; std::vector<TS> sectors; };
  std::vector<M> moving;
  for (size_t i = 0; i < entries.size(); i++)
    if (movable(entries[i]) && !shared.count((int)i)) moving.push_back({ (int)i, readFile(entries[i]), fileSectors(entries[i]) });
  Bytes backup = bytes;
  std::vector<std::array<int, 3>> original;
  for (auto& m : moving) original.push_back({ entries[m.idx].track, entries[m.idx].sector, entries[m.idx].blocks });
  auto restore = [&]() {
    bytes = backup;
    for (size_t k = 0; k < moving.size(); k++) { Entry& e = entries[moving[k].idx]; e.track = original[k][0]; e.sector = original[k][1]; e.blocks = original[k][2]; }
  };
  auto pass = [&](const std::vector<int>& order) {
    for (auto& m : moving) for (auto& p : m.sectors) setFree(p.first, p.second, true);
    if (eraseFree)
      for (int t = 1; t <= allocTracks(); t++) {
        if (t == DIR_TRACK) continue;
        for (int s = 0; s < sectorsPerTrack(t); s++) if (isFree(t, s)) std::fill(bytes.begin() + offset(t, s), bytes.begin() + offset(t, s) + 256, 0);
      }
    for (int k : order) {
      auto sectors = writeData(moving[k].data, interleave ? interleave : 10);
      Entry& e = entries[moving[k].idx];
      e.track = sectors[0].first; e.sector = sectors[0].second; e.blocks = (int)sectors.size();
    }
    saveDirectory();
    int n = 0; for (auto& m : moving) if (isFragmented(entries[m.idx])) n++;
    return n;
  };
  int stillSplit = 0;
  try {
    std::vector<int> dirOrder(moving.size());
    for (size_t i = 0; i < moving.size(); i++) dirOrder[i] = (int)i;
    int split = pass(dirOrder);
    if (split) {
      Bytes firstBytes = bytes;
      std::vector<std::array<int, 3>> firstPos;
      for (auto& m : moving) firstPos.push_back({ entries[m.idx].track, entries[m.idx].sector, entries[m.idx].blocks });
      restore();
      std::vector<int> bySize = dirOrder;
      std::stable_sort(bySize.begin(), bySize.end(), [&](int x, int y) { return moving[x].data.size() > moving[y].data.size(); });
      int split2 = pass(bySize);
      if (split2 >= split) {
        bytes = firstBytes;
        for (size_t k = 0; k < moving.size(); k++) { Entry& e = entries[moving[k].idx]; e.track = firstPos[k][0]; e.sector = firstPos[k][1]; e.blocks = firstPos[k][2]; }
        saveDirectory();
      } else split = split2;
    }
    stillSplit = split;
  } catch (...) {
    restore();
    saveDirectory();
    throw;
  }
  int kept = 0;
  for (int v : map) if (v == -3) kept++;
  int skipped = 0;
  for (size_t i = 0; i < entries.size(); i++) {
    if (fileSectors(entries[i]).empty()) continue;
    bool mv = false;
    for (auto& m : moving) if (m.idx == (int)i) mv = true;
    if (!mv) skipped++;
  }
  return { (int)moving.size(), kept, skipped, stillSplit };
}

static std::string padEnd(std::string s, size_t n) {
  size_t len = utf8Chars(s).size();
  while (len < n) { s += ' '; len++; }
  return s;
}

std::string listingLine(const Entry& e) {
  Bytes name = e.name;
  auto end = std::find(name.begin(), name.end(), 0xA0);
  std::string inside = petsciiToText(Bytes(name.begin(), end), true);
  std::string after = end == name.end() ? "" : petsciiToText(Bytes(end + 1, name.end()), true);
  std::string type = std::string(e.type & 0x80 ? " " : "*") + ((e.type & 7) < 5 ? TYPES[e.type & 7] : "???") + (e.type & 0x40 ? "<" : "");
  return padEnd(std::to_string(e.blocks), 5) + padEnd("\"" + inside + "\"" + after, 18) + type;
}

Import importFile(const std::string& fileName, const Bytes& bytes) {
  size_t dot = fileName.find_last_of('.');
  std::string ext = dot == std::string::npos ? "" : fileName.substr(dot + 1);
  for (auto& c : ext) c = (char)tolower((unsigned char)c);
  int type = ext == "seq" ? 1 : ext == "usr" ? 3 : 2;
  std::string name = dot == std::string::npos ? fileName : fileName.substr(0, dot);
  Bytes data = bytes;
  bool pc64 = ext.size() == 3 && (ext[0] == 'p' || ext[0] == 's' || ext[0] == 'u') && isdigit((unsigned char)ext[1]) && isdigit((unsigned char)ext[2]) &&
              bytes.size() >= 26 && memcmp(bytes.data(), "C64File", 7) == 0;
  if (pc64) {
    Bytes n(bytes.begin() + 8, bytes.begin() + 24);
    auto z = std::find(n.begin(), n.end(), 0);
    name = petsciiToText(Bytes(n.begin(), z), true);
    type = ext[0] == 'p' ? 2 : ext[0] == 's' ? 1 : 3;
    data.assign(bytes.begin() + 26, bytes.end());
  }
  std::string clean;
  int count = 0;
  for (auto& ch : utf8Chars(name)) {
    std::string u = upper(ch);
    if (!isPetsciiChar(u)) continue;
    if (count++ >= 16) break;
    clean += u;
  }
  return { clean.empty() ? "FILE" : clean, type, data };
}

}  // namespace d64e
