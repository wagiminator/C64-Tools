#include "tapelib.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>

namespace tap {

static const char* SIGNATURE = "C64-TAPE-RAW";
static const int RANGE_S0 = 0x24, RANGE_S1 = 0x36, RANGE_M1 = 0x49, RANGE_L1 = 0x64;

File parse(const std::vector<uint8_t>& b) {
  if (b.size() < 20 || memcmp(b.data(), SIGNATURE, 12) != 0) throw std::runtime_error("signature");
  File f;
  f.version = b[12];
  if (f.version > 1) throw std::runtime_error("version");
  f.machine = b[13]; f.video = b[14];
  uint64_t size = (uint64_t)b[16] | ((uint64_t)b[17] << 8) | ((uint64_t)b[18] << 16) | ((uint64_t)b[19] << 24);
  size_t end = (size_t)std::min<uint64_t>(b.size(), 20 + size);
  f.pulses.reserve(end - 20);
  for (size_t i = 20; i < end; i++) {
    uint8_t v = b[i];
    if (v) { f.pulses.push_back(v * UNIT); continue; }
    if (f.version == 1 && i + 3 < end) {
      uint32_t c = b[i + 1] | (b[i + 2] << 8) | (b[i + 3] << 16);
      f.pulses.push_back(c ? c : LONG);
      i += 3;
    } else f.pulses.push_back(V0_PAUSE);
  }
  f.sizeOk = size == b.size() - 20;
  return f;
}

std::vector<uint8_t> build(const std::vector<uint32_t>& pulses) {
  std::vector<uint8_t> out(20, 0);
  memcpy(out.data(), SIGNATURE, 12);
  out[12] = 1;
  for (uint32_t c : pulses) {
    long u = std::lround(c / (double)UNIT);
    if (u >= 1 && u <= 0xFF) { out.push_back((uint8_t)u); continue; }
    long rest = std::max<long>(c, 1);
    while (rest > 0) {
      long part = std::min<long>(rest, 0xFFFFFF);
      out.push_back(0); out.push_back(part & 0xFF); out.push_back((part >> 8) & 0xFF); out.push_back((part >> 16) & 0xFF);
      rest -= part;
    }
  }
  size_t n = out.size() - 20;
  out[16] = n & 0xFF; out[17] = (n >> 8) & 0xFF; out[18] = (n >> 16) & 0xFF; out[19] = (n >> 24) & 0xFF;
  return out;
}

static std::vector<uint32_t> histogram(const std::vector<uint32_t>& p, size_t from, size_t to) {
  std::vector<uint32_t> h(256, 0);
  for (size_t i = from; i < to; i++) { long u = std::lround(p[i] / (double)UNIT); if (u < 256) h[u]++; }
  return h;
}

// pulse class at speed factor k: 'S', 'M', 'L' or 0
static char cls(uint32_t c, double k) {
  double u = c / (double)UNIT / k;
  if (u >= RANGE_S0 && u <= RANGE_S1 + 0.5) return 'S';
  if (u > RANGE_S1 + 0.5 && u <= RANGE_M1 + 0.5) return 'M';
  if (u > RANGE_M1 + 0.5 && u <= RANGE_L1) return 'L';
  return 0;
}
struct ByteR { bool null = true, end = false, ok = false; int value = 0; };
static ByteR readByte(const std::vector<uint32_t>& p, size_t i, double k) {
  ByteR r;
  if (i + 1 >= p.size() || cls(p[i], k) != 'L') return r;
  char second = cls(p[i + 1], k);
  if (second == 'S') { r.null = false; r.end = true; return r; }
  if (second != 'M') return r;
  if (i + 20 > p.size()) return r;
  int value = 0, parity = 1;
  bool ok = true;
  for (int b = 0; b < 9; b++) {
    // the JS reads past the array end as undefined (class ""); the 20 pulses are checked above except the last
    char a = cls(p[i + 2 + 2 * b], k);
    char c = i + 3 + 2 * b < p.size() ? cls(p[i + 3 + 2 * b], k) : 0;
    int bit;
    if (a == 'S' && (c == 'M' || c == 'L')) bit = 0;
    else if ((a == 'M' || a == 'L') && c == 'S') bit = 1;
    else { ok = false; bit = 0; }
    if (b < 8) { value |= bit << b; parity ^= bit; }
    else if (bit != parity) ok = false;
  }
  r.null = false; r.value = value; r.ok = ok;
  return r;
}

std::vector<Block> decodeCBM(const std::vector<uint32_t>& p) {
  std::vector<Block> blocks;
  size_t n = p.size();
  // decode the block whose first byte starts at pulse sync; fail > 0 = where to go on searching
  auto blockAt = [&](size_t pilot, size_t sync, double k, size_t& fail) -> Block {
    Block b;
    size_t j = sync;
    long end = -1;
    while (j < n) {
      ByteR r = readByte(p, j, k);
      if (r.null) break;
      if (r.end) { end = (long)j + 2; break; }
      b.byteAt.push_back(j);
      b.bytes.push_back(r.value);
      if (!r.ok) b.bad.push_back((int)b.bytes.size() - 1);
      j += 20;
    }
    fail = 0;
    if (b.bytes.size() < 10) { fail = std::max(j, sync) + 1; return b; }
    int first = b.bytes[0];
    int copy = first == 0x89 ? 1 : first == 0x09 ? 2 : 0;
    bool syncOk = copy != 0;
    for (int x = 0; x < 9 && syncOk; x++) syncOk = b.bytes[x] == first - x;
    b.payload.assign(b.bytes.begin() + 9, b.bytes.end() - 1);
    int x = 0;
    for (uint8_t v : b.payload) x ^= v;
    b.checksumOk = b.bad.empty() && x == b.bytes.back() && syncOk;
    size_t t = end > 0 ? (size_t)end : j;
    while (t < n && cls(p[t], k) == 'S') t++;
    b.copy = copy ? copy : 1; b.syncOk = syncOk; b.pilot = pilot; b.sync = sync;
    b.end = end > 0 ? (size_t)end : j; b.complete = end > 0; b.trailerEnd = t; b.k = k;
    if (b.payload.size() == 192 && b.payload[0] >= 1 && b.payload[0] <= 5) {
      b.kind = "header";
      b.type = b.payload[0];
      b.start = b.payload[1] | (b.payload[2] << 8);
      b.endAddr = b.payload[3] | (b.payload[4] << 8);
      b.name.assign(b.payload.begin() + 5, b.payload.begin() + 21);
    } else b.kind = "data";
    return b;
  };
  size_t i = 0;
  while (i < n) {
    // pilot: at least 64 pulses close to their mean, in S range
    size_t start = i; double sum = 0; int count = 0;
    while (i < n) {
      double u = p[i] / (double)UNIT;
      double mean = count ? sum / count : u;
      if (u >= 0x20 && u <= 0x40 && std::fabs(u - mean) <= mean * 0.15) { sum += u; count++; i++; }
      else if (count >= 64) break;
      else { i++; start = i; sum = 0; count = 0; }
    }
    if (count < 64) break;
    double k = std::min(1.2, std::max(0.8, sum / count / Ideal::S));
    size_t fail;
    Block b = blockAt(start, i, k, fail);
    if (fail) { i = fail; continue; }
    blocks.push_back(b);
    // the trailer of a first copy (79 short pulses) is the pilot of the second
    while (blocks.back().complete && blocks.back().trailerEnd - blocks.back().end >= 32 && blocks.back().trailerEnd < n) {
      Block& cur = blocks.back();
      Block next = blockAt(cur.end, cur.trailerEnd, k, fail);
      if (fail) break;
      cur.trailerEnd = cur.end;
      blocks.push_back(next);
    }
    const Block& last = blocks.back();
    i = last.trailerEnd > i ? last.trailerEnd : i + 1;
  }
  for (size_t b = 0; b + 1 < blocks.size(); b++) {
    Block& a = blocks[b]; Block& c = blocks[b + 1];
    if (a.copy == 1 && c.copy == 2 && a.payload.size() == c.payload.size()) { a.twin = (int)b + 1; c.twin = (int)b; }
  }
  return blocks;
}

static std::vector<int> bytePattern(int v) {
  std::vector<int> out = { Ideal::L, Ideal::M };
  int parity = 1;
  for (int b = 0; b < 9; b++) {
    int bit = b < 8 ? (v >> b) & 1 : parity;
    if (b < 8) parity ^= bit;
    out.push_back(bit ? Ideal::M : Ideal::S);
    out.push_back(bit ? Ideal::S : Ideal::M);
  }
  return out;
}

std::vector<uint32_t> encodeCBM(const std::string& name, int startAddr, const std::vector<uint8_t>& data, int type) {
  std::vector<uint32_t> out;
  auto shorts = [&](int n) { for (int i = 0; i < n; i++) out.push_back(Ideal::S * UNIT); };
  auto block = [&](const std::vector<uint8_t>& payload, int copy) {
    std::vector<int> bytes;
    for (int x = 0; x < 9; x++) bytes.push_back((copy == 1 ? 0x89 : 0x09) - x);
    int sum = 0;
    for (uint8_t b : payload) { bytes.push_back(b); sum ^= b; }
    bytes.push_back(sum);
    for (int b : bytes) for (int u : bytePattern(b)) out.push_back(u * UNIT);
    out.push_back(Ideal::L * UNIT); out.push_back(Ideal::S * UNIT);
  };
  std::vector<uint8_t> header(192, 0x20);
  int endAddr = startAddr + (int)data.size();
  header[0] = (uint8_t)(type ? type : 3);
  header[1] = startAddr & 0xFF; header[2] = (startAddr >> 8) & 0xFF;
  header[3] = endAddr & 0xFF; header[4] = (endAddr >> 8) & 0xFF;
  for (int x = 0; x < 16; x++) header[5 + x] = x < (int)name.size() ? (uint8_t)name[x] : 0x20;
  shorts(0x6A00); block(header, 1); shorts(0x4F); block(header, 2); shorts(0x4E);
  out.push_back(2000000);
  shorts(0x1A00); block(data, 1); shorts(0x4F); block(data, 2); shorts(0x4E);
  return out;
}

std::vector<Block> analyze(const std::vector<uint32_t>& p) {
  std::vector<uint32_t> merged;
  std::vector<size_t> map;
  for (size_t i = 0; i < p.size(); i++) {
    if (p[i] < 8 * UNIT && !merged.empty()) { merged.back() += p[i]; continue; }
    merged.push_back(p[i]);
    map.push_back(i);
  }
  map.push_back(p.size());
  auto blocks = decodeCBM(merged);
  auto back = [&](size_t x) { return map[std::min(x, map.size() - 1)]; };
  for (auto& b : blocks) {
    b.pilot = back(b.pilot); b.sync = back(b.sync); b.end = back(b.end); b.trailerEnd = back(b.trailerEnd);
    for (auto& a : b.byteAt) a = back(a);
  }
  return blocks;
}

// find 2-4 well separated peaks in the pulse lengths of a segment and move pulses close to a peak onto it;
// returns pulses changed or -1
static int snapSegment(std::vector<uint32_t>& p, size_t from, size_t to) {
  auto h = histogram(p, from, to);
  double total = (double)(to - from);
  std::vector<double> sm(256, 0);
  for (int u = 1; u < 255; u++) sm[u] = (h[u - 1] + 2.0 * h[u] + h[u + 1]) / 4;
  std::vector<int> peaks;
  for (int u = 2; u < 254; u++) {
    if (sm[u] >= total * 0.03 && sm[u] >= sm[u - 1] && sm[u] > sm[u + 1]) {
      if (!peaks.empty() && u - peaks.back() < 5) { if (sm[u] > sm[peaks.back()]) peaks.back() = u; }
      else peaks.push_back(u);
    }
  }
  if (peaks.size() < 2 || peaks.size() > 4) return -1;
  for (size_t x = 0; x + 1 < peaks.size(); x++) {
    double low = 1e300;
    for (int u = peaks[x]; u <= peaks[x + 1]; u++) low = std::min(low, sm[u]);
    if (low > 0.1 * std::min(sm[peaks[x]], sm[peaks[x + 1]])) return -1;
  }
  std::vector<int> centers;
  for (size_t x = 0; x < peaks.size(); x++) {
    double lo = x ? (peaks[x - 1] + peaks[x]) / 2.0 : peaks[x] - 8.0, hi = x + 1 < peaks.size() ? (peaks[x] + peaks[x + 1]) / 2.0 : peaks[x] + 8.0;
    double s = 0, w = 0;
    for (int u = (int)std::ceil(lo); u <= (int)std::floor(hi); u++) { s += u * (double)h[u]; w += h[u]; }
    centers.push_back((int)std::floor(s / w + 0.5));     // Math.round
  }
  int changed = 0;
  for (size_t i = from; i < to; i++) {
    double u = p[i] / (double)UNIT;
    for (size_t x = 0; x < centers.size(); x++) {
      int c = centers[x];
      int left = x ? c - centers[x - 1] : centers[1] - centers[0];
      int right = x + 1 < centers.size() ? centers[x + 1] - c : left;
      if (u >= c - 0.35 * left && u <= c + 0.35 * right) {
        if (p[i] != (uint32_t)(c * UNIT)) { p[i] = c * UNIT; changed++; }
        break;
      }
    }
  }
  return changed;
}

std::vector<uint32_t> optimize(const std::vector<uint32_t>& input, const Options& o, Report& rep) {
  rep = Report();
  std::vector<uint32_t> p = input;
  if (o.glitches) {
    std::vector<uint32_t> q;
    for (uint32_t c : p) { if (c < 8 * UNIT && !q.empty()) { q.back() += c; rep.glitches++; } else q.push_back(c); }
    p.swap(q);
  }
  if (o.pauses) {
    std::vector<uint32_t> q;
    for (size_t i = 0; i < p.size(); i++) {
      uint32_t c = p[i], last = q.empty() ? 0 : q.back();
      if (c >= (uint32_t)LONG && last >= (uint32_t)LONG) { q.back() += c; rep.pauses++; continue; }
      if (c < 0x20 * UNIT && last >= (uint32_t)LONG && i + 1 < p.size() && p[i + 1] >= (uint32_t)LONG) { q.back() += c; rep.pauses++; continue; }
      q.push_back(c);
    }
    p.swap(q);
  }
  std::vector<uint32_t> out = p;
  std::vector<uint8_t> covered(out.size(), 0);
  if (o.cbm) {
    auto blocks = decodeCBM(out);
    rep.cbmBlocks = (int)blocks.size();
    if (o.repair) {
      for (auto& b : blocks) {
        if (b.checksumOk || b.twin < 0 || !b.complete) continue;
        const Block& t = blocks[b.twin];
        if (!t.complete || t.bytes.size() != b.bytes.size()) continue;
        std::vector<int> merged(b.bytes.size());
        bool missing = false;
        for (size_t x = 0; x < b.bytes.size(); x++) {
          bool badB = std::find(b.bad.begin(), b.bad.end(), (int)x) != b.bad.end();
          bool badT = std::find(t.bad.begin(), t.bad.end(), (int)x) != t.bad.end();
          if (!badB) merged[x] = b.bytes[x];
          else if (!badT) merged[x] = t.bytes[x];
          else missing = true;
        }
        if (missing) continue;
        for (int x = 0; x < 9; x++) merged[x] = (b.copy == 1 ? 0x89 : 0x09) - x;
        int sum = 0;
        for (size_t x = 9; x + 1 < merged.size(); x++) sum ^= merged[x];
        if (sum != merged.back()) continue;
        b.bytes = merged; b.bad.clear(); b.checksumOk = true; b.repaired = true;
        b.payload.assign(merged.begin() + 9, merged.end() - 1);
        rep.repaired++;
      }
    }
    for (auto& b : blocks) {
      if (!b.checksumOk || !b.complete) { rep.stillBad++; continue; }
      auto set = [&](size_t i, int u) { if (out[i] != (uint32_t)(u * UNIT)) rep.cbmIdeal++; out[i] = u * UNIT; covered[i] = 1; };
      for (size_t i = b.pilot; i < b.sync; i++) set(i, Ideal::S);
      for (size_t x = 0; x < b.bytes.size(); x++) {
        auto pat = bytePattern(b.bytes[x]);
        for (size_t y = 0; y < pat.size(); y++) set(b.byteAt[x] + y, pat[y]);
      }
      set(b.end - 2, Ideal::L); set(b.end - 1, Ideal::S);
      for (size_t i = b.end; i < b.trailerEnd; i++) set(i, Ideal::S);
    }
  }
  if (o.generic) {
    size_t i = 0;
    while (i < out.size()) {
      while (i < out.size() && (covered[i] || out[i] >= (uint32_t)LONG)) i++;
      size_t from = i;
      while (i < out.size() && !covered[i] && out[i] < (uint32_t)LONG) i++;
      if (i - from >= 400) {
        int n = snapSegment(out, from, i);
        if (n >= 0) { rep.snapped += n; rep.clusterSegments++; }
      }
    }
  }
  return out;
}

}  // namespace tap
