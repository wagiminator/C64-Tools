#include "media.h"
#include "zipio.h"
#include <stdexcept>
#include <algorithm>
#include <cstring>
#include <cmath>
#include <set>
#include <utility>

namespace media {

int SPT(int t) { return t <= 17 ? 21 : t <= 24 ? 19 : t <= 30 ? 18 : 17; }
int TRACK_BYTES(int t) { return t <= 17 ? 7692 : t <= 24 ? 7142 : t <= 30 ? 6666 : 6250; }
int SPEED(int t) { return t <= 17 ? 3 : t <= 24 ? 2 : t <= 30 ? 1 : 0; }
static const uint8_t GCR[16] = { 0x0A, 0x0B, 0x12, 0x13, 0x0E, 0x0F, 0x16, 0x17, 0x09, 0x19, 0x1A, 0x1B, 0x0D, 0x1D, 0x1E, 0x15 };
static int8_t UNGCR[32];
static struct UngcrInit { UngcrInit() { memset(UNGCR, -1, sizeof UNGCR); for (int i = 0; i < 16; i++) UNGCR[GCR[i]] = (int8_t)i; } } ungcrInit;
const char* TYPES[5] = { "DEL", "SEQ", "PRG", "USR", "REL" };

std::string ext(const std::string& name) {
  size_t d = name.find_last_of('.');
  if (d == std::string::npos) return "";
  std::string e = name.substr(d + 1);
  for (char c : e) if (!isalnum((unsigned char)c)) return "";
  for (auto& c : e) c = (char)tolower((unsigned char)c);
  return e;
}
static std::string ascii(const Bytes& b, size_t from, size_t len) {
  std::string s;
  for (size_t i = 0; i < len && from + i < b.size(); i++) { uint8_t c = b[from + i]; if (!c) break; s += (char)c; }
  return s;
}
static Bytes trimName(const uint8_t* b, size_t n) {
  Bytes o;
  for (size_t i = 0; i < n && i < 16; i++) { if (b[i] == 0xA0) break; o.push_back(b[i]); }
  return o;
}
std::string petsciiToText(const Bytes& bytes) {
  std::string s;
  for (uint8_t b : bytes) {
    if (b >= 0x20 && b < 0x5B) s += (char)b;
    else if (b >= 0xC1 && b <= 0xDA) s += (char)(b - 0x80);
    else if (b == 0xA0) s += ' ';
    else s += "\xE2\x96\x92";
  }
  return s;
}
static std::runtime_error err(const std::string& s) { return std::runtime_error(s); }

// ------------------------------------------------------------------ D64
static bool d64Geometry(size_t len, int& tracks, bool& errs) {
  switch (len) {
    case 174848: tracks = 35; errs = false; return true;
    case 175531: tracks = 35; errs = true; return true;
    case 196608: tracks = 40; errs = false; return true;
    case 197376: tracks = 40; errs = true; return true;
    case 205312: tracks = 42; errs = false; return true;
    case 206114: tracks = 42; errs = true; return true;
  }
  return false;
}

int Disk::offset(int t, int s) const { int o = 0; for (int i = 1; i < t; i++) o += SPT(i); return (o + s) * 256; }
uint8_t* Disk::sector(int t, int s) {
  if (sectors.empty() || t < 1 || t > tracks || s < 0 || s >= SPT(t)) return nullptr;
  size_t o = offset(t, s);
  if (o + 256 > sectors.size()) return nullptr;
  return sectors.data() + o;
}

void Disk::readFiles() {
  files.clear();
  std::set<int> seen;
  uint8_t* bam = sector(18, 0);
  if (bam) diskName.assign(bam + 0x90, bam + 0xA0); else diskName.clear();
  if (bam) diskId.assign(bam + 0xA2, bam + 0xA7); else diskId = { 0x30, 0x30, 0xA0, 0x32, 0x41 };
  free = 0;
  if (bam) for (int t = 1; t <= 35; t++) if (t != 18) free += bam[4 * t];
  int tr = 18, se = 1, guard = 0;
  while (tr && guard++ < 40) {
    uint8_t* sec = sector(tr, se);
    if (!sec || seen.count(tr * 64 + se)) break;
    seen.insert(tr * 64 + se);
    for (int e = 0; e < 8; e++) {
      int b = e * 32, type = sec[b + 2];
      if (!(type & 0x07) && !(type & 0x80)) continue;
      if (type == 0) continue;
      FileEntry f;
      f.name = trimName(sec + b + 5, 16); f.type = type; f.blocks = sec[b + 30] | (sec[b + 31] << 8);
      f.t = sec[b + 3]; f.s = sec[b + 4]; f.disk = this; f.dirT = tr; f.dirS = se; f.dirOff = b;
      files.push_back(f);
    }
    int nt = sec[0], ns = sec[1];
    tr = nt; se = ns;
  }
}

Bytes Disk::fileData(const FileEntry& f) {
  Bytes out;
  int tr = f.t, se = f.s, guard = 0;
  std::set<int> seen;
  while (tr && guard++ < 800) {
    uint8_t* sec = sector(tr, se);
    if (!sec || seen.count(tr * 64 + se)) break;
    seen.insert(tr * 64 + se);
    if (sec[0] == 0) { for (int i = 2; i <= sec[1] && i < 256; i++) out.push_back(sec[i]); break; }
    out.insert(out.end(), sec + 2, sec + 256);
    int nt = sec[0], ns = sec[1];
    tr = nt; se = ns;
  }
  return out;
}

// Write a PRG file into the image (SAVE without the real drive). "@0:NAME" or an existing name replaces the old file.
bool Disk::saveFile(const Bytes& nameBytes, const Bytes& data) {
  if (writeProtect || sectors.empty()) return false;
  Bytes name = nameBytes;
  auto colonIt = std::find(name.begin(), name.end(), 0x3A);
  if (colonIt != name.end() && colonIt - name.begin() <= 2) name.erase(name.begin(), colonIt + 1);
  if (name.size() > 16) name.resize(16);
  if (name.empty()) return false;
  uint8_t* bam = sector(18, 0);
  auto isFree = [&](int t, int s) { return (bam[4 * t + 1 + (s >> 3)] >> (s & 7)) & 1; };
  auto setUsed = [&](int t, int s, bool used) {
    int o = 4 * t + 1 + (s >> 3), m = 1 << (s & 7);
    if (used && (bam[o] & m)) { bam[o] &= ~m; bam[4 * t]--; }
    if (!used && !(bam[o] & m)) { bam[o] |= m; bam[4 * t]++; }
  };
  readFiles();
  for (auto& f : files) {
    if (f.name == name) {
      int tr = f.t, se = f.s, guard = 0;
      while (tr && guard++ < 800) { uint8_t* sec = sector(tr, se); if (!sec) break; setUsed(tr, se, false); int nt = sec[0], ns = sec[1]; tr = nt; se = ns; }
      uint8_t* ds = sector(f.dirT, f.dirS);
      if (ds) ds[f.dirOff + 2] = 0;
    }
  }
  // allocate the data sectors: tracks closest to the directory first, interleave 10
  int need = std::max(1, (int)std::ceil(data.size() / 254.0));
  std::vector<std::pair<int, int>> chain;
  std::vector<int> order;
  for (int d = 1; d < 18; d++) { order.push_back(18 - d); if (18 + d <= 35) order.push_back(18 + d); }
  int s0 = 0;
  for (size_t k = 0; k < order.size() && (int)chain.size() < need; k++) {
    int t = order[k], n = SPT(t), s = s0 % n;
    for (int tries = 0; tries < n && (int)chain.size() < need; tries++) {
      if (isFree(t, s)) { setUsed(t, s, true); chain.push_back({ t, s }); s = (s + 10) % n; tries = -1; if ((int)chain.size() >= need) break; }
      else s = (s + 1) % n;
      if (bam[4 * t] == 0) break;
    }
    s0 = 0;
  }
  if ((int)chain.size() < need) { readFiles(); return false; }
  for (size_t j = 0; j < chain.size(); j++) {
    uint8_t* sec2 = sector(chain[j].first, chain[j].second);
    memset(sec2, 0, 256);
    size_t from = j * 254, cnt = std::min<size_t>(254, data.size() > from ? data.size() - from : 0);
    if (cnt) memcpy(sec2 + 2, data.data() + from, cnt);
    if (j + 1 < chain.size()) { sec2[0] = chain[j + 1].first; sec2[1] = chain[j + 1].second; }
    else { sec2[0] = 0; sec2[1] = (uint8_t)(cnt + 1); }
  }
  // directory entry
  int dt = 18, ds = 1, guard2 = 0;
  uint8_t* es = nullptr; int eo = 0;
  while (!es && guard2++ < 20) {
    uint8_t* dsec = sector(dt, ds);
    if (!dsec) break;
    for (int e = 0; e < 8; e++) if (dsec[e * 32 + 2] == 0) { es = dsec; eo = e * 32; break; }
    if (es) break;
    if (dsec[0]) { int nt = dsec[0], ns = dsec[1]; dt = nt; ds = ns; continue; }
    int ns2 = -1;
    for (int q = 1; q < SPT(18); q++) if (isFree(18, q)) { ns2 = q; break; }
    if (ns2 < 0) { readFiles(); return false; }
    setUsed(18, ns2, true);
    dsec[0] = 18; dsec[1] = ns2;
    uint8_t* nsec = sector(18, ns2); memset(nsec, 0, 256); nsec[1] = 0xFF;
    dt = 18; ds = ns2;
  }
  if (!es) { readFiles(); return false; }
  for (int z = 2; z < 32; z++) es[eo + z] = 0;
  es[eo + 2] = 0x82; es[eo + 3] = chain[0].first; es[eo + 4] = chain[0].second;
  for (int c = 0; c < 16; c++) es[eo + 5 + c] = c < (int)name.size() ? name[c] : 0xA0;
  es[eo + 30] = need & 0xFF; es[eo + 31] = need >> 8;
  dirty = true;
  readFiles();
  buildGcr();
  return true;
}

std::shared_ptr<Disk> parseD64(const std::string& name, const Bytes& bytes) {
  int tracks; bool errs;
  if (!d64Geometry(bytes.size(), tracks, errs))
    throw err("This is not a valid D64 image (unexpected size of " + std::to_string(bytes.size()) + " bytes).");
  auto d = std::make_shared<Disk>();
  d->name = name; d->format = "d64"; d->tracks = tracks;
  int n = 0; for (int t = 1; t <= tracks; t++) n += SPT(t);
  d->sectors.assign(bytes.begin(), bytes.begin() + n * 256);
  if (errs) d->errors.assign(bytes.begin() + n * 256, bytes.begin() + n * 256 + n);
  d->readFiles();
  d->buildGcr();
  return d;
}

// ------------------------------------------------------------------ GCR
static int gcrEncode(const uint8_t* src, uint8_t* dst, int dstOff, int nBytes) {
  for (int i = 0; i < nBytes; i += 4) {
    int b0 = src[i], b1 = src[i + 1], b2 = src[i + 2], b3 = src[i + 3];
    int g[8] = { GCR[b0 >> 4], GCR[b0 & 15], GCR[b1 >> 4], GCR[b1 & 15], GCR[b2 >> 4], GCR[b2 & 15], GCR[b3 >> 4], GCR[b3 & 15] };
    int hi = (g[0] << 15) | (g[1] << 10) | (g[2] << 5) | g[3];
    int lo = (g[4] << 15) | (g[5] << 10) | (g[6] << 5) | g[7];
    dst[dstOff++] = (hi >> 12) & 0xFF;
    dst[dstOff++] = (hi >> 4) & 0xFF;
    dst[dstOff++] = ((hi & 0x0F) << 4) | ((lo >> 16) & 0x0F);
    dst[dstOff++] = (lo >> 8) & 0xFF;
    dst[dstOff++] = lo & 0xFF;
  }
  return dstOff;
}

void Disk::buildGcr() {
  uint8_t* bam = sector(18, 0);
  int id1 = bam ? bam[0xA2] : 0x30, id2 = bam ? bam[0xA3] : 0x30;
  size_t eIndex = 0;
  for (int t = 1; t <= 42; t++) {
    int ht = t * 2;
    if (t > tracks) { gcr[ht].clear(); hasGcr[ht] = false; continue; }
    int len = TRACK_BYTES(t);
    Bytes buf(len + 16, 0x55);    // a little slack for the last gap computation
    int p = 0;
    int spt = SPT(t), gap = (int)std::floor((len - spt * (5 + 10 + 9 + 5 + 325)) / (double)spt);
    for (int s = 0; s < spt; s++) {
      int e = !errors.empty() && eIndex < errors.size() ? errors[eIndex] : 1;
      eIndex++;
      uint8_t* data = sector(t, s);
      int hid1 = id1, hid2 = id2;
      if (e == 29) hid1 ^= 0xFF;
      uint8_t hdr[8] = { 0x08, (uint8_t)((s ^ t ^ hid2 ^ hid1) & 0xFF), (uint8_t)s, (uint8_t)t, (uint8_t)hid2, (uint8_t)hid1, 0x0F, 0x0F };
      if (e == 27) hdr[1] ^= 0xFF;
      if (e == 20) hdr[0] = 0x00;
      if (e != 21) for (int k = 0; k < 5; k++) buf[p++] = 0xFF; else p += 5;
      p = gcrEncode(hdr, buf.data(), p, 8);
      p += 9;
      for (int k = 0; k < 5; k++) buf[p++] = 0xFF;
      uint8_t blk[260] = {};
      blk[0] = e == 22 ? 0x00 : 0x07;
      int cs = 0;
      for (int i = 0; i < 256; i++) { blk[1 + i] = data ? data[i] : 0; cs ^= blk[1 + i]; }
      blk[257] = (uint8_t)(e == 23 ? cs ^ 0xFF : cs);
      p = gcrEncode(blk, buf.data(), p, 260);
      p += gap;
    }
    buf.resize(len);
    gcr[ht] = buf; hasGcr[ht] = true;
    speed[ht] = SPEED(t);
  }
}

std::map<int, Bytes> decodeTrack(const Bytes& g, int track) {
  std::map<int, Bytes> out;
  long bits = (long)g.size() * 8;
  if (!bits) return out;
  auto bit = [&](long i) { i %= bits; return (g[i >> 3] >> (7 - (i & 7))) & 1; };
  auto readBytes = [&](long pos, int n) {
    Bytes res(n);
    for (int i = 0; i < n; i++) { int v = 0; for (int b = 0; b < 8; b++) v = (v << 1) | bit(pos + i * 8 + b); res[i] = (uint8_t)v; }
    return res;
  };
  auto ungcr = [&](const Bytes& gg, int n, Bytes& res) {
    res.assign(n, 0);
    long bi = 0;
    for (int i = 0; i < n * 2; i++) {
      int v = 0; for (int b = 0; b < 5; b++) { v = (v << 1) | ((gg[bi >> 3] >> (7 - (bi & 7))) & 1); bi++; }
      int nib = UNGCR[v]; if (nib < 0) return false;
      if (i & 1) res[i >> 1] |= nib; else res[i >> 1] = (uint8_t)(nib << 4);
    }
    return true;
  };
  long ones = 0, i = 0; int pendingSector = -1;
  while (i < bits && bit(i)) i++;
  for (long n = 0; n < bits + 400; n++, i++) {
    if (bit(i)) { ones++; continue; }
    if (ones >= 10) {
      Bytes hdr;
      if (ungcr(readBytes(i, 10), 8, hdr) && hdr[0] == 0x08) {
        if (hdr[3] == track) pendingSector = hdr[2];
      } else if (pendingSector >= 0) {
        Bytes blk;
        if (ungcr(readBytes(i, 325), 260, blk) && blk[0] == 0x07 && !out.count(pendingSector)) out[pendingSector] = Bytes(blk.begin() + 1, blk.begin() + 257);
        pendingSector = -1;
      }
    }
    ones = 0;
  }
  return out;
}

Bytes Disk::toD64() {
  Bytes res = sectors;
  for (int t = 1; t <= tracks; t++) {
    if (!hasGcr[t * 2]) continue;
    auto dec = decodeTrack(gcr[t * 2], t);
    for (int s = 0; s < SPT(t); s++) {
      auto it = dec.find(s);
      if (it != dec.end() && offset(t, s) + 256 <= (int)res.size()) memcpy(res.data() + offset(t, s), it->second.data(), 256);
    }
  }
  return res;
}
void Disk::syncFromGcr() {
  if (sectors.empty()) return;
  sectors = toD64();
  readFiles();
}

static uint32_t rd32(const Bytes& b, size_t o) { return o + 4 <= b.size() ? b[o] | (b[o + 1] << 8) | (b[o + 2] << 16) | ((uint32_t)b[o + 3] << 24) : 0; }
static int rd16(const Bytes& b, size_t o) { return o + 2 <= b.size() ? b[o] | (b[o + 1] << 8) : 0; }
static uint32_t be32(const Bytes& b, size_t o) { return o + 4 <= b.size() ? ((uint32_t)b[o] << 24) | (b[o + 1] << 16) | (b[o + 2] << 8) | b[o + 3] : 0; }
static int be16(const Bytes& b, size_t o) { return o + 2 <= b.size() ? (b[o] << 8) | b[o + 1] : 0; }

static std::shared_ptr<Disk> parseG64(const std::string& name, const Bytes& bytes) {
  if (ascii(bytes, 0, 8) != "GCR-1541") throw err("This is not a valid G64 image.");
  auto d = std::make_shared<Disk>();
  d->name = name; d->format = "g64";
  int n = bytes.size() > 9 ? bytes[9] : 0, maxTrack = 0;
  for (int i = 0; i < n && i + 2 < 86; i++) {
    uint32_t off = rd32(bytes, 12 + i * 4);
    uint32_t spd = rd32(bytes, 12 + n * 4 + i * 4);
    int ht = i + 2;
    if (!off || off + 2 > bytes.size()) { d->hasGcr[ht] = false; continue; }
    int len = rd16(bytes, off);
    size_t end = std::min<size_t>(bytes.size(), off + 2 + len);
    d->gcr[ht].assign(bytes.begin() + off + 2, bytes.begin() + end);
    d->hasGcr[ht] = !d->gcr[ht].empty();
    d->speed[ht] = spd < 4 ? (int)spd : 3;
    if (!(i & 1)) maxTrack = std::max(maxTrack, ht >> 1);
  }
  d->tracks = std::min(std::max(35, maxTrack), 42);
  int total = 0; for (int t = 1; t <= d->tracks; t++) total += SPT(t);
  d->sectors.assign(total * 256, 0);
  d->syncFromGcr();
  return d;
}

Bytes Disk::toG64() {
  const int n = 84, maxLen = 7928, tableLen = 12 + n * 8;
  uint32_t offsets[n] = {}, speeds[n] = {};
  int pos = tableLen;
  for (int i = 0; i < n; i++) {
    if (!hasGcr[i + 2]) continue;
    offsets[i] = pos; speeds[i] = speed[i + 2];
    pos += 2 + maxLen;
  }
  Bytes out(pos, 0);
  const uint8_t sig[10] = { 71, 67, 82, 45, 49, 53, 52, 49, 0, n };
  memcpy(out.data(), sig, 10);
  out[10] = maxLen & 0xFF; out[11] = maxLen >> 8;
  auto w32 = [&](size_t o, uint32_t v) { out[o] = v & 0xFF; out[o + 1] = (v >> 8) & 0xFF; out[o + 2] = (v >> 16) & 0xFF; out[o + 3] = v >> 24; };
  for (int j = 0; j < n; j++) {
    w32(12 + j * 4, offsets[j]);
    w32(12 + n * 4 + j * 4, speeds[j]);
    if (offsets[j]) {
      const Bytes& g2 = gcr[j + 2];
      out[offsets[j]] = g2.size() & 0xFF; out[offsets[j] + 1] = (g2.size() >> 8) & 0xFF;
      memcpy(out.data() + offsets[j] + 2, g2.data(), std::min<size_t>(g2.size(), maxLen));
    }
  }
  return out;
}

std::shared_ptr<Disk> blankDisk(const std::string& label) {
  auto d = std::make_shared<Disk>();
  d->name = label.empty() ? "blank.d64" : label; d->format = "d64"; d->tracks = 35;
  d->sectors.assign(174848, 0);
  uint8_t* bam = d->sector(18, 0);
  bam[0] = 18; bam[1] = 1; bam[2] = 0x41;
  for (int t = 1; t <= 35; t++) {
    int n = SPT(t), o = 4 * t, fr = t == 18 ? n - 2 : n;
    bam[o] = fr;
    int mask = 0; for (int s = 0; s < n; s++) if (!(t == 18 && s < 2)) mask |= 1 << s;
    bam[o + 1] = mask & 0xFF; bam[o + 2] = (mask >> 8) & 0xFF; bam[o + 3] = (mask >> 16) & 0xFF;
  }
  std::string nm = label.empty() ? "BLANK" : label;
  for (auto& c : nm) c = (char)toupper((unsigned char)c);
  if (nm.size() > 16) nm.resize(16);
  for (int i = 0; i < 16; i++) bam[0x90 + i] = i < (int)nm.size() ? (uint8_t)nm[i] : 0xA0;
  bam[0xA0] = bam[0xA1] = 0xA0; bam[0xA2] = 0x30; bam[0xA3] = 0x30; bam[0xA4] = 0xA0; bam[0xA5] = 0x32; bam[0xA6] = 0x41;
  for (int k = 0xA7; k <= 0xAA; k++) bam[k] = 0xA0;
  uint8_t* dir = d->sector(18, 1); dir[0] = 0; dir[1] = 0xFF;
  d->readFiles(); d->buildGcr();
  return d;
}

// ------------------------------------------------------------------ T64
static std::shared_ptr<Source> parseT64(const std::string& name, const Bytes& bytes) {
  std::string sig = ascii(bytes, 0, 32), up = sig;
  for (auto& c : up) c = (char)toupper((unsigned char)c);
  if (up.find("C64") == std::string::npos) throw err("This is not a valid T64 image.");
  int mx = rd16(bytes, 0x22), used = rd16(bytes, 0x24);
  struct E { int start, end; uint32_t off; Bytes name; };
  std::vector<E> entries;
  for (int i = 0; i < std::max(mx, 1) && (size_t)(0x40 + i * 32 + 32) <= bytes.size(); i++) {
    int b = 0x40 + i * 32;
    if (bytes[b] == 0) continue;
    entries.push_back({ rd16(bytes, b + 2), rd16(bytes, b + 4), rd32(bytes, b + 8), trimName(bytes.data() + b + 0x10, 16) });
  }
  if (entries.empty() && used) throw err("The T64 image contains no files.");
  std::vector<int> idx(entries.size());
  for (size_t i = 0; i < idx.size(); i++) idx[i] = (int)i;
  std::stable_sort(idx.begin(), idx.end(), [&](int a, int b) { return entries[a].off < entries[b].off; });
  auto src = std::make_shared<Source>();
  src->kind = "t64"; src->name = name;
  for (size_t ei = 0; ei < entries.size(); ei++) {
    E& e = entries[ei];
    size_t pos = std::find(idx.begin(), idx.end(), (int)ei) - idx.begin();
    long nextOff = pos + 1 < idx.size() ? (long)entries[idx[pos + 1]].off : (long)bytes.size();
    long len = e.end > e.start ? e.end - e.start : 0;
    if (!len || (long)e.off + len > (long)bytes.size() || len > nextOff - (long)e.off) len = std::min<long>(nextOff, bytes.size()) - e.off;
    if (len < 0) len = 0;
    FileEntry f;
    f.name = e.name; f.type = 0x82; f.blocks = (int)std::ceil(len / 254.0);
    f.data.assign(len + 2, 0);
    f.data[0] = e.start & 0xFF; f.data[1] = e.start >> 8;
    if (len) memcpy(f.data.data() + 2, bytes.data() + e.off, len);
    f.hasData = true;
    src->files.push_back(f);
  }
  src->diskName = trimName(bytes.data() + 0x28, 0x18);
  src->diskId = { 0x54, 0x36, 0x34 };
  return src;
}

// ------------------------------------------------------------------ TAP
static std::shared_ptr<Tap> parseTap(const std::string& name, const Bytes& bytes) {
  if (ascii(bytes, 0, 12) != "C64-TAPE-RAW") throw err("This is not a valid TAP image.");
  auto t = std::make_shared<Tap>();
  t->name = name; t->version = bytes.size() > 12 ? bytes[12] : 0;
  size_t i = 20;
  while (i < bytes.size()) {
    uint8_t b = bytes[i++];
    if (b) t->pulses.push_back(b * 8);
    else if (t->version >= 1) {
      uint32_t v = (i < bytes.size() ? bytes[i] : 0) | ((i + 1 < bytes.size() ? bytes[i + 1] : 0) << 8) | ((i + 2 < bytes.size() ? bytes[i + 2] : 0) << 16);
      t->pulses.push_back(v); i += 3;
    } else t->pulses.push_back(256 * 8);
  }
  for (auto p : t->pulses) t->cycles += p;
  return t;
}

static int cls(uint32_t v) { return v < 456 ? 0 : v < 608 ? 1 : v < 1100 ? 2 : 3; }
bool readTapeBlock(const std::vector<uint32_t>& p, int start, TapeBlock& out) {
  int n = (int)p.size(), i = start;
  for (;;) {
    int run = 0;
    while (i < n && cls(p[i]) == 0) { run++; i++; }
    if (i + 1 >= n) return false;
    if (run >= 32 && cls(p[i]) == 2 && cls(p[i + 1]) == 1) break;
    i++;
  }
  int first = i;
  Bytes bytes;
  while (i + 19 < n && cls(p[i]) == 2 && cls(p[i + 1]) == 1) {
    int j = i + 2, v = 0; bool ok = true;
    for (int b = 0; b < 9; b++, j += 2) {
      int a = cls(p[j]), c = cls(p[j + 1]), bit;
      if (a == 0 && c == 1) bit = 0; else if (a == 1 && c == 0) bit = 1; else { ok = false; break; }
      if (b < 8) v |= bit << b;
    }
    if (!ok) break;
    bytes.push_back((uint8_t)v);
    i = j;
  }
  out.start = first; out.bytes = bytes;
  if (bytes.size() < 10) { out.end = i + 1; out.bad = true; return true; }
  out.end = i + 2; out.bad = false;
  return true;
}

bool findTapeFile(const Tap& tap, int from, const Bytes& nameBytes, TapeFile& out) {
  const auto& p = tap.pulses;
  int pos = from;
  for (int guard = 0; guard < 400; guard++) {
    TapeBlock h;
    if (!readTapeBlock(p, pos, h)) return false;
    pos = h.end;
    if (h.bad || h.bytes[0] != 0x89 || h.bytes.size() < 9 + 21) continue;
    Bytes hd(h.bytes.begin() + 9, h.bytes.end() - 1);
    int type = hd[0];
    if (type == 5) return false;                   // end of tape marker
    if (type != 1 && type != 3) continue;
    Bytes nm(hd.begin() + 5, hd.begin() + 21);
    bool match = true;
    for (size_t k = 0; k < nameBytes.size(); k++) {
      if (nameBytes[k] == 0x2A) break;
      if (nameBytes[k] != 0x3F && (k >= nm.size() || nameBytes[k] != nm[k])) { match = false; break; }
    }
    if (!match) continue;
    Bytes data; bool have = false;
    int q = pos;
    for (int t = 0; t < 4; t++) {
      TapeBlock d;
      if (!readTapeBlock(p, q, d)) break;
      q = d.end;
      if (!d.bad && d.bytes[0] == 0x89) {
        Bytes payload(d.bytes.begin() + 9, d.bytes.end() - 1);
        int cs = 0; for (uint8_t x : payload) cs ^= x;
        data = payload; have = true;
        TapeBlock r;
        if (readTapeBlock(p, q, r) && !r.bad && r.bytes[0] == 0x09) {
          q = r.end;
          if (cs != d.bytes.back()) data.assign(r.bytes.begin() + 9, r.bytes.end() - 1);
        }
        break;
      }
    }
    if (!have) return false;
    out.header = hd; out.type = type; out.name = nm; out.start = hd[1] | (hd[2] << 8); out.data = data; out.end = q;
    return true;
  }
  return false;
}

// ------------------------------------------------------------------ CRT
static std::shared_ptr<Crt> parseCrt(const std::string& name, const Bytes& bytes) {
  if (ascii(bytes, 0, 16) != "C64 CARTRIDGE   ") throw err("This is not a valid CRT cartridge image.");
  auto c = std::make_shared<Crt>();
  uint32_t hlen = be32(bytes, 0x10);
  c->name = name; c->type = be16(bytes, 0x16);
  c->exrom = bytes.size() > 0x18 && bytes[0x18] ? 1 : 0; c->game = bytes.size() > 0x19 && bytes[0x19] ? 1 : 0;
  c->title = ascii(bytes, 0x20, 32);
  size_t p = hlen;
  while (p + 16 <= bytes.size()) {
    if (ascii(bytes, p, 4) != "CHIP") break;
    uint32_t plen = be32(bytes, p + 4);
    CrtChip ch;
    ch.type = be16(bytes, p + 8); ch.bank = be16(bytes, p + 10); ch.addr = be16(bytes, p + 12); ch.size = be16(bytes, p + 14);
    size_t end = std::min<size_t>(bytes.size(), p + 16 + ch.size);
    ch.data.assign(bytes.begin() + p + 16, bytes.begin() + end);
    c->chips.push_back(ch);
    if (!plen) break;
    p += plen;
  }
  return c;
}

Image parse(const std::string& name, const Bytes& bytes) {
  std::string e = ext(name);
  Image im; im.name = name;
  auto asDisk = [&](std::shared_ptr<Disk> d) { im.kind = "disk"; im.disk = d; return im; };
  auto asPrg = [&](const Bytes& b, const std::string& n) {
    if (b.size() < 3) throw err("The program file is too short.");
    im.kind = "prg"; im.prg = b; im.name = n; return im;
  };
  auto p00 = [&]() {
    if (ascii(bytes, 0, 7) != "C64File") throw err("This is not a valid P00 file.");
    std::string n = ascii(bytes, 8, 16);
    return asPrg(Bytes(bytes.begin() + std::min<size_t>(26, bytes.size()), bytes.end()), n.empty() ? name : n);
  };
  if (e == "d64") return asDisk(parseD64(name, bytes));
  if (e == "g64") return asDisk(parseG64(name, bytes));
  if (e == "t64") { im.kind = "t64"; im.t64 = parseT64(name, bytes); return im; }
  if (e == "tap") { im.kind = "tap"; im.tap = parseTap(name, bytes); return im; }
  if (e == "crt") { im.kind = "crt"; im.crt = parseCrt(name, bytes); return im; }
  if (e == "p00") return p00();
  if (e == "prg") return asPrg(bytes, name);
  if (ascii(bytes, 0, 16) == "C64 CARTRIDGE   ") { im.kind = "crt"; im.crt = parseCrt(name, bytes); return im; }
  if (ascii(bytes, 0, 12) == "C64-TAPE-RAW") { im.kind = "tap"; im.tap = parseTap(name, bytes); return im; }
  if (ascii(bytes, 0, 8) == "GCR-1541") return asDisk(parseG64(name, bytes));
  if (ascii(bytes, 0, 7) == "C64File") return p00();
  int tr; bool er;
  if (d64Geometry(bytes.size(), tr, er)) return asDisk(parseD64(name, bytes));
  if (ascii(bytes, 0, 3) == "C64") { im.kind = "t64"; im.t64 = parseT64(name, bytes); return im; }
  if (e.empty() || e == "bin" || e == "64c") return asPrg(bytes, name);
  throw err("Unsupported file type ." + e + ". Use PRG, P00, D64, G64, T64, TAP, CRT or ZIP.");
}

static int natCompare(const std::string& a, const std::string& b) {
  size_t i = 0, j = 0;
  while (i < a.size() && j < b.size()) {
    if (isdigit((unsigned char)a[i]) && isdigit((unsigned char)b[j])) {
      size_t i2 = i, j2 = j;
      while (i2 < a.size() && isdigit((unsigned char)a[i2])) i2++;
      while (j2 < b.size() && isdigit((unsigned char)b[j2])) j2++;
      long x = atol(a.substr(i, i2 - i).c_str()), y = atol(b.substr(j, j2 - j).c_str());
      if (x != y) return x < y ? -1 : 1;
      i = i2; j = j2;
    } else {
      int ca = tolower((unsigned char)a[i]), cb = tolower((unsigned char)b[j]);
      if (ca != cb) return ca < cb ? -1 : 1;
      i++; j++;
    }
  }
  return (int)(a.size() - i) - (int)(b.size() - j);
}

std::vector<Image> load(const std::string& name, const Bytes& bytes) {
  if (ext(name) == "zip" || (bytes.size() > 4 && bytes[0] == 0x50 && bytes[1] == 0x4B && bytes[2] == 3 && bytes[3] == 4)) {
    std::vector<zipio::Entry> entries;
    if (!zipio::read(bytes, entries)) throw err("This ZIP archive is damaged.");
    std::vector<Image> res;
    static const std::set<std::string> SUP = { "prg", "p00", "d64", "g64", "t64", "tap", "crt" };
    for (auto& en : entries) {
      std::string n = en.name;
      size_t sl = n.find_last_of('/');
      if (sl != std::string::npos) n = n.substr(sl + 1);
      if (!SUP.count(ext(n))) continue;
      try { res.push_back(parse(n, en.data)); } catch (...) {}
    }
    if (res.empty()) throw err("The ZIP archive contains no C64 image (PRG, D64, G64, T64, TAP or CRT).");
    std::sort(res.begin(), res.end(), [](const Image& a, const Image& b) { return natCompare(a.name, b.name) < 0; });
    return res;
  }
  return { parse(name, bytes) };
}

// ------------------------------------------------------------------ directory and lookup
static bool matchName(const Bytes& pattern, const Bytes& name) {
  for (size_t i = 0; i < pattern.size(); i++) {
    int p = pattern[i];
    if (p == 0x2A) return true;
    if (i >= name.size()) return false;
    if (p != 0x3F && p != name[i]) return false;
  }
  return pattern.size() == name.size();
}

Bytes directoryProgram(Source& src, const Bytes& pattern) {
  struct L { int num; Bytes text; };
  std::vector<L> lines;
  Bytes head = { 0x12, 0x22 };
  for (int i = 0; i < 16; i++) head.push_back(i < (int)src.diskName.size() ? src.diskName[i] : 0x20);
  head.push_back(0x22); head.push_back(0x20);
  Bytes id = src.diskId.empty() ? Bytes{ 0x30, 0x30, 0xA0, 0x32, 0x41 } : src.diskId;
  for (int k = 0; k < 5; k++) head.push_back(k < (int)id.size() ? (id[k] == 0xA0 ? 0x20 : id[k]) : 0x20);
  lines.push_back({ 0, head });
  for (auto& f : src.files) {
    if (!pattern.empty() && !matchName(pattern, f.name)) continue;
    Bytes t; int blocks = f.blocks;
    int pad = blocks < 10 ? 3 : blocks < 100 ? 2 : 1;
    for (int a = 0; a < pad; a++) t.push_back(0x20);
    t.push_back(0x22);
    t.insert(t.end(), f.name.begin(), f.name.end());
    t.push_back(0x22);
    for (size_t j = f.name.size(); j < 16; j++) t.push_back(0x20);
    t.push_back((f.type & 0x80) ? 0x20 : 0x2A);
    const char* tn = (f.type & 7) < 5 ? TYPES[f.type & 7] : "???";
    for (int c = 0; c < 3; c++) t.push_back((uint8_t)tn[c]);
    t.push_back((f.type & 0x40) ? 0x3C : 0x20);
    lines.push_back({ blocks, t });
  }
  std::string fr = "BLOCKS FREE.             ";
  lines.push_back({ src.free, Bytes(fr.begin(), fr.end()) });
  Bytes prg = { 0x01, 0x08 };
  int addr = 0x0801;
  for (auto& l : lines) {
    int next = addr + 4 + (int)l.text.size() + 1;
    prg.push_back(next & 0xFF); prg.push_back(next >> 8); prg.push_back(l.num & 0xFF); prg.push_back(l.num >> 8);
    prg.insert(prg.end(), l.text.begin(), l.text.end());
    prg.push_back(0);
    addr = next;
  }
  prg.push_back(0); prg.push_back(0);
  return prg;
}

static FileEntry& withData(FileEntry& f) {
  if (!f.hasData && f.disk) { f.data = f.disk->fileData(f); f.hasData = true; }
  return f;
}

FileEntry* findFile(Source& src, const Bytes& nameBytes) {
  static FileEntry dirEntry;
  Bytes name = nameBytes;
  auto colon = std::find(name.begin(), name.end(), 0x3A);
  if (colon != name.end() && colon - name.begin() <= 2 && (name.empty() || name[0] != 0x24)) name.erase(name.begin(), colon + 1);
  if (!name.empty() && name[0] == 0x24) {
    Bytes pat;
    auto c2 = std::find(name.begin(), name.end(), 0x3A);
    if (c2 != name.end()) pat.assign(c2 + 1, name.end());
    dirEntry = FileEntry();
    dirEntry.name = { 0x24 }; dirEntry.isDirectory = true; dirEntry.data = directoryProgram(src, pat); dirEntry.hasData = true;
    return &dirEntry;
  }
  std::vector<FileEntry*> files;
  for (auto& f : src.files) if ((f.type & 7) == 2 || (f.type & 7) == 1 || src.kind == "t64") files.push_back(&f);
  if (files.empty()) return nullptr;
  if (name.empty()) return src.kind == "t64" ? &withData(*files[0]) : nullptr;
  for (auto* f : files) if (matchName(name, f->name)) return &withData(*f);
  return nullptr;
}

}  // namespace media
