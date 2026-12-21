#include "packlib.h"
#include "sfxdata.h"
#include "cpu6502.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <map>
#include <memory>
#include <regex>
#include <unordered_map>
#include <cstdio>
#include <cstdlib>
#include <utility>

namespace pack {

std::string hex(int v, int n) { char b[16]; snprintf(b, sizeof b, "$%0*X", n, v); return b; }

// ================================================================ TSCrunch
namespace tscrunch {
namespace {
const int LONGESTRLE = 64, LONGESTLONGLZ = 64, LONGESTLZ = 32, LONGESTLITERAL = 31;
const int MINRLE = 2, MINLZ = 3, MINLZOFFSET = 2, LZOFFSET = 256, LONGLZOFFSET = 32767, LZ2OFFSET = 94;
const int TERMINATOR = LONGESTLITERAL + 1;
enum { LIT, RLE, LZ, LZ2, ZERO, NONE };
const double MDIV = 4294967296.0;     // 2^32: bytes first, decoding time breaks ties
struct Tok { int type = NONE, pos = 0, size = 0, offset = 0, rlebyte = 0; };

int optimalZero(const Bytes& src) {
  int len = (int)src.size();
  std::vector<int> counts(257, 0), first(257, -1);
  int order = 0, i = 0;
  while (i < len - 1) {
    if (src[i] == 0) {
      int j = i + 1;
      while (j < len && src[j] == 0 && j - i < 256) j++;
      int run = j - i;
      if (run >= MINRLE && run <= 256) { if (first[run] < 0) first[run] = order++; counts[run]++; }
      i = j;
    } else i++;
  }
  int best = LONGESTRLE;
  double bestScore = 0, bestFirst = 1e300;
  for (int r = MINRLE; r <= 256; r++) {
    if (!counts[r]) continue;
    double score = r * std::pow((double)counts[r], 1.1);
    if (score > bestScore || (score == bestScore && first[r] >= 0 && first[r] < bestFirst)) { bestScore = score; best = r; bestFirst = first[r]; }
  }
  return best;
}
bool isLong(const Tok& t) { return t.offset >= LZOFFSET || t.size > LONGESTLZ; }
double cost(const Tok& t) {
  double s = t.size;
  int o = t.size & 1;
  switch (t.type) {
    case LZ: return isLong(t) ? MDIV * 3 + 196 + 31 * s - 7 * o : MDIV * 2 + 156 + 31 * s - 7 * o;
    case RLE: return MDIV * 2 + 112 + 19 * s - o;
    case ZERO: return MDIV + 112 + 19 * s;
    case LZ2: return MDIV + 148;
    case LIT: return MDIV * (s + 1) + 78 + 29 * s + 5 * o;
  }
  return MDIV * 10;
}
}  // namespace

Result pack(const Bytes& src, bool header) {
  int len = (int)src.size(), zeroRun = optimalZero(src);
  // the nearest earlier position with the same three bytes
  std::vector<int> chains(len, -1);
  {
    std::unordered_map<int, int> heads;
    for (int i = 0; i + MINLZ <= len; i++) {
      int key = (src[i] << 16) | (src[i + 1] << 8) | src[i + 2];
      auto it = heads.find(key);
      chains[i] = it == heads.end() ? -1 : it->second;
      heads[key] = i;
    }
  }
  std::vector<double> dist(len + 1, INFINITY);
  std::vector<int> prev(len + 1, -1);
  std::vector<Tok> tok(len + 1);
  dist[0] = 0;
  auto relax = [&](int u, int v, const Tok& t) {
    double alt = dist[u] + cost(t);
    bool better = alt < dist[v];
    if (alt == dist[v] && prev[v] >= 0) better = dist[u] < dist[prev[v]];
    if (better) { dist[v] = alt; prev[v] = u; tok[v] = t; }
  };
  std::vector<Tok> edges(257);
  for (int u = 0; u < len; u++) {
    if (std::isinf(dist[u])) continue;
    for (auto& e : edges) e.type = NONE;
    int rle = 0;
    while (u + rle < len && rle < LONGESTRLE + 1 && src[u + rle] == src[u]) rle++;
    int rleCap = std::min(rle, LONGESTRLE);
    int smSize = 0, smOff = 0, lmSize = 0, lmOff = 0;
    if (rleCap < LONGESTLONGLZ - 1) {
      int minlz = std::max(rleCap + 1, MINLZ);
      if (len - u >= minlz) {
        int x0 = std::max(0, u - LONGLZOFFSET), j = chains[u];
        while (j >= x0) {
          bool ok = true;
          for (int k = 0; k < minlz; k++) if (src[j + k] != src[u + k]) { ok = false; break; }
          if (ok) {
            int off = u - j;
            if (off >= MINLZOFFSET) {
              int l = minlz;
              while (u + l < len && l < LONGESTLONGLZ && src[j + l] == src[u + l]) l++;
              if (off < LZOFFSET) {
                int sl = std::min(l, LONGESTLZ);
                if (sl > smSize || (sl == smSize && off < smOff)) { smSize = sl; smOff = off; }
              }
              if (l > lmSize || (l == lmSize && off < lmOff)) { lmSize = l; lmOff = off; }
            }
          }
          j = chains[j];
        }
      }
    }
    for (int k = smSize; k >= MINLZ && k > rleCap; k--) edges[k] = { LZ, u, k, smOff, 0 };
    int longMin = std::max({ MINLZ, rleCap + 1, smSize + 1 });
    for (int k = lmSize; k >= longMin; k--) edges[k] = { LZ, u, k, lmOff, 0 };
    if (rle > LONGESTRLE) edges[LONGESTRLE] = { RLE, u, LONGESTRLE, 0, src[u] };
    else for (int k = rle; k >= MINRLE; k--) edges[k] = { RLE, u, k, 0, src[u] };
    if (u + 2 <= len) {
      for (int j = u - 1; j >= std::max(0, u - LZ2OFFSET); j--)
        if (src[j] == src[u] && src[j + 1] == src[u + 1]) { edges[2] = { LZ2, u, 2, u - j, 0 }; break; }
    }
    if (u + zeroRun <= len) {
      bool zr = true;
      for (int k = 0; k < zeroRun; k++) if (src[u + k] != 0) { zr = false; break; }
      if (zr) edges[zeroRun] = { ZERO, u, zeroRun, 0, 0 };
    }
    uint64_t lits = 0;
    for (int k = 1; k <= 256; k++) {
      const Tok& t = edges[k];
      if (t.type == NONE || u + k > len) continue;
      relax(u, u + k, t);
      if (k <= LONGESTLITERAL) lits |= 1ull << k;
    }
    int litMax = std::min(LONGESTLITERAL, len - u);
    for (int k = 1; k <= litMax; k++) {
      if (lits & (1ull << k)) continue;
      relax(u, u + k, { LIT, u, k, 0, 0 });
    }
  }
  std::vector<Tok> list;
  for (int v = len; v > 0; v = prev[v]) list.push_back(tok[v]);
  std::reverse(list.begin(), list.end());
  Bytes out;
  if (header) out.push_back((uint8_t)(zeroRun - 1));
  for (auto& t : list) {
    switch (t.type) {
      case LIT: out.push_back(t.size & 0x1F); for (int i = 0; i < t.size; i++) out.push_back(src[t.pos + i]); break;
      case RLE: out.push_back((uint8_t)(0x81 | (((t.size - 1) << 1) & 0x7F))); out.push_back((uint8_t)t.rlebyte); break;
      case ZERO: out.push_back(0x81); break;
      case LZ2: out.push_back((uint8_t)(127 - t.offset)); break;
      case LZ:
        if (isLong(t)) {
          int neg = (0x10000 - t.offset) & 0xFFFF;
          out.push_back((uint8_t)(0x80 | ((((t.size - 1) >> 1) << 2) & 0x7F)));
          out.push_back((uint8_t)(neg & 0xFF));
          out.push_back((uint8_t)(((neg >> 8) & 0x7F) | (((t.size - 1) & 1) << 7)));
        } else { out.push_back((uint8_t)(0x80 | (((t.size - 1) << 2) & 0x7F) | 2)); out.push_back((uint8_t)(t.offset & 0xFF)); }
        break;
    }
  }
  out.push_back(TERMINATOR);
  return { out, zeroRun };
}

Bytes unpack(const Bytes& p, int zeroRun) {
  size_t i = 0;
  Bytes out;
  auto get = [&]() -> int { if (i >= p.size()) throw Error("The packed data ends too early."); return p[i++]; };
  if (zeroRun < 0) zeroRun = get() + 1;
  for (;;) {
    int b = get();
    if (b < 0x80) {
      if (b < 0x20) { for (int k = 0; k < b; k++) out.push_back((uint8_t)get()); }
      else if (b == 0x20) break;
      else { int o = 127 - b; long s = (long)out.size() - o; if (s < 0) throw Error("The packed data is broken."); out.push_back(out[s]); out.push_back(out[s + 1]); }
    } else if (b & 1) {
      if (b == 0x81) out.insert(out.end(), zeroRun, 0);
      else { int n = ((b >> 1) & 0x3F) + 1, v = get(); out.insert(out.end(), n, (uint8_t)v); }
    } else {
      int len, off;
      if (b & 2) { len = ((b >> 2) & 0x1F) + 1; off = get(); }
      else {
        int lo = get(), hi = get();
        len = ((((b >> 2) & 0x1F) << 1) | (hi >> 7)) + 1;
        off = 0x10000 - (lo | (((hi & 0x7F) | 0x80) << 8));
      }
      long s = (long)out.size() - off;
      if (s < 0) throw Error("The packed data is broken.");
      for (int k = 0; k < len; k++) out.push_back(out[s + k]);
    }
  }
  return out;
}
}  // namespace tscrunch

// ================================================================ Exomizer
namespace exomizer {
namespace {
const int BE = 1, GT7 = 2, IMPL1 = 4, ALIGN = 8, FOUR = 16, REUSE = 32;
const double INF = 1e15;

struct Writer {
  int flags; Bytes out; long slot = -1; int n = 0, cap = 8; long init = -1;
  explicit Writer(int f) : flags(f) { if (!(f & ALIGN)) { out.push_back(0); slot = 0; cap = 7; init = 0; } }
  void close() {
    if (slot == init && init >= 0) { out[init] |= (flags & BE) ? 0x80 >> n : 1 << n; init = -1; }
  }
  void bit(int b) {
    if (slot < 0 || n >= cap) { close(); out.push_back(0); slot = (long)out.size() - 1; n = 0; cap = 8; }
    if (b) out[slot] |= (flags & BE) ? 0x80 >> n : 1 << n;
    n++;
  }
  void bits(int count, int val) {
    int copy = 0;
    if ((flags & GT7) && count > 7) { copy = count >> 3; count &= 7; }
    for (int i = count - 1; i >= 0; i--) bit((val >> (i + 8 * copy)) & 1);
    for (int i = copy - 1; i >= 0; i--) out.push_back((uint8_t)((val >> (8 * i)) & 0xFF));
  }
  void gamma(int g) { for (int i = 0; i < g; i++) bit(0); bit(1); }
  void byte(int b) { out.push_back((uint8_t)(b & 0xFF)); }
  Bytes done() { close(); return out; }
};

struct Table { std::vector<int> bits, base; long end; };
Table makeTable(const std::vector<int>& bl) {
  Table t; t.bits = bl;
  long a = 1;
  for (int b : bl) { t.base.push_back((int)a); a += 1L << b; }
  t.end = a;
  return t;
}
double costTable(const Table& t, int v, bool gammaPrefix, int prefixBits) {
  if (v < 1 || v >= t.end) return INF;
  int i = (int)t.base.size() - 1;
  while (t.base[i] > v) i--;
  return (gammaPrefix ? i + 1 : prefixBits) + t.bits[i];
}
// the best bit counts for a histogram of values
std::vector<int> optimiseTable(const std::vector<double>& counts, int size, const std::function<double(int)>& prefix) {
  int nc = (int)counts.size();
  int max = nc - 1;
  while (max > 0 && !counts[max]) max--;
  std::vector<double> P(nc + 1, 0);
  for (int v = 0; v < nc; v++) P[v + 1] = P[v] + counts[v];
  auto sum = [&](long a, long b) { a = std::min<long>(a, nc); b = std::min<long>(b, nc); return a >= b ? 0.0 : P[b] - P[a]; };
  int lim = std::min(65536, max + 1) + 1;
  std::vector<std::vector<double>> f(size + 1, std::vector<double>(lim + 1, 0));
  std::vector<std::vector<int8_t>> ch(size + 1, std::vector<int8_t>(lim + 1, 0));
  for (int s = 0; s <= lim; s++) f[size][s] = s > max ? 0 : INF;
  for (int i = size - 1; i >= 0; i--) {
    double pre = prefix(i);
    for (int s = 1; s <= lim; s++) {
      if (s > max) { f[i][s] = 0; ch[i][s] = 0; continue; }
      double best = INF; int bb = 0;
      for (int b = 0; b < 16; b++) {
        long e = s + (1L << b);
        double c = sum(s, e) * (pre + b) + f[i + 1][std::min<long>(e, lim)];
        if (c < best) { best = c; bb = b; }
        if (e > max) break;
      }
      f[i][s] = best; ch[i][s] = (int8_t)bb;
    }
  }
  std::vector<int> res;
  long st = 1;
  for (int i = 0; i < size; i++) { int bi = st <= lim ? ch[i][std::min<long>(st, lim)] : 0; res.push_back(bi); st += 1L << bi; }
  return res;
}

struct Match { int len, off; bool reuse; };
std::vector<std::vector<Match>> findMatches(const Bytes& src, int maxChain) {
  int n = (int)src.size();
  std::vector<int> head(65536, -1), prev(n, -1), lastByte(256, -1);
  std::vector<std::vector<Match>> res(n);
  for (int i = 0; i < n; i++) {
    auto& list = res[i];
    if (lastByte[src[i]] >= 0) list.push_back({ 1, i - lastByte[src[i]], false });
    lastByte[src[i]] = i;
    if (i + 1 < n) {
      int key = src[i] | (src[i + 1] << 8), j = head[key], steps = 0, bestLen = 1;
      int maxLen = std::min(65535, n - i);
      while (j >= 0 && i - j <= 65535 && steps++ < maxChain) {
        if (bestLen == 1 || src[j + bestLen] == src[i + bestLen]) {
          int l = 2;
          while (l < maxLen && src[j + l] == src[i + l]) l++;
          if (l > bestLen) { list.push_back({ l, i - j, false }); bestLen = l; if (l >= maxLen) break; }
        }
        j = prev[j];
      }
      prev[i] = head[key]; head[key] = i;
    }
  }
  return res;
}

struct Tables {
  Table len; std::vector<Table> offs; bool four;
  Tables(int flags, const std::vector<int>& l, const std::vector<std::vector<int>>& o) : len(makeTable(l)), four(flags & FOUR) { for (auto& x : o) offs.push_back(makeTable(x)); }
  double lenCost(int l) const { return costTable(len, l, true, 0); }
  double offCost(int l, int o) const { int j = std::min(l, four ? 4 : 3) - 1; return costTable(offs[j], o, false, j == 0 ? 2 : 4); }
};
struct What { int lit = 0, len = 0, off = 0; };
struct PItem { int pos; What w; };

std::vector<PItem> parse(const Bytes& src, const std::vector<std::vector<Match>>& matches, const Tables& T, int flags, double& total) {
  int n = (int)src.size();
  std::vector<double> cost(n + 1, INF);
  std::vector<int> from(n + 1, -1), last(n + 1, 0);
  std::vector<What> what(n + 1);
  std::vector<int8_t> kind(n + 1, 0), pkind(n + 1, 0);
  bool reuse = flags & REUSE;
  int start = 0;
  if (flags & IMPL1) { cost[1] = 8; from[1] = 0; what[1] = { 1, 0, 0 }; kind[1] = 1; pkind[1] = 1; start = 1; }
  else { cost[0] = 0; kind[0] = 1; pkind[0] = 1; }
  int seqBest = -1;
  double seqVal = INF;
  auto set = [&](int u, int v, double c, What w, int k, int lo) {
    if (c < cost[v]) { cost[v] = c; from[v] = u; what[v] = w; kind[v] = (int8_t)k; pkind[v] = kind[u]; last[v] = lo; }
  };
  std::vector<int> lenSteps;
  for (int i = 0; i < 16; i++) { lenSteps.push_back(T.len.base[i]); lenSteps.push_back(T.len.base[i] + (1 << T.len.bits[i]) - 1); }
  std::vector<Match> list;
  for (int u = start; u < n; u++) {
    if (cost[u] >= INF) continue;
    double sv = cost[u] - 8.0 * u;
    if (sv < seqVal) { seqVal = sv; seqBest = u; }
    set(u, u + 1, cost[u] + 9, { 1, 0, 0 }, 1, last[u]);
    bool canReuse = reuse && kind[u] == 1 && pkind[u] == 0;
    list = matches[u];
    if (canReuse && last[u] > 0 && last[u] <= u) {
      int ro = last[u], rl = 0, rmax = std::min(65535, n - u);
      while (rl < rmax && src[u + rl] == src[u + rl - ro]) rl++;
      if (rl > 0) list.push_back({ rl, ro, true });
    }
    for (size_t m = 0; m < list.size(); m++) {
      int L = list[m].len, o = list[m].off;
      if (o > u) continue;
      int lo = list[m].reuse ? 1 : m > 0 ? list[m - 1].len + 1 : 1;
      auto tryLen = [&](int l) {
        if (l < 1 || l > L || l < lo) return;
        double lc = T.lenCost(l);
        if (lc >= INF) return;
        double oc;
        if (canReuse && o == last[u]) oc = 1;
        else { oc = T.offCost(l, o); if (oc >= INF) return; if (canReuse) oc += 1; }
        set(u, u + l, cost[u] + 1 + lc + oc, { 0, l, o }, 0, o);
      };
      if (L <= 32) { for (int l = lo; l <= L; l++) tryLen(l); }
      else {
        for (int l = lo; l <= std::min(L, 32); l++) tryLen(l);
        for (int s : lenSteps) if (s > 32) tryLen(s);
        tryLen(L);
      }
    }
    int v = u + 1;
    if (seqBest >= 0 && v - seqBest >= 2 && v - seqBest <= 65535) {
      double cs = seqVal + 35 + 8.0 * v;
      if (cs < cost[v]) { cost[v] = cs; from[v] = seqBest; what[v] = { v - seqBest, 0, 0 }; kind[v] = 1; pkind[v] = kind[seqBest]; last[v] = last[seqBest]; }
    }
  }
  std::vector<PItem> items;
  int v = n;
  for (; v > 0 && from[v] >= 0; v = from[v]) items.push_back({ from[v], what[v] });
  if (v != 0) throw Error("The packer found no way through the data.");
  std::reverse(items.begin(), items.end());
  total = cost[n];
  return items;
}

Bytes write(const Bytes& src, const std::vector<PItem>& items, const Tables& T, int flags) {
  Writer w(flags);
  bool four = flags & FOUR;
  std::vector<const Table*> order = { &T.len };
  for (int k = (int)T.offs.size() - 1; k >= 0; k--) order.push_back(&T.offs[k]);
  for (size_t k = 0; k < order.size(); k++) {
    int size = k == order.size() - 1 ? 4 : 16;
    for (int i = 0; i < size; i++) {
      int b = i < (int)order[k]->bits.size() ? order[k]->bits[i] : 0;
      if (flags & GT7) { w.bits(3, b & 7); w.bits(1, b >> 3); } else w.bits(4, b);
    }
  }
  int kindPrev = 1, kindPrev2 = 1, lastOff = 0;
  bool first = flags & IMPL1;
  for (auto& it : items) {
    const What& x = it.w;
    if (x.lit) {
      if (first) { first = false; w.byte(src[it.pos]); kindPrev2 = kindPrev; kindPrev = 1; continue; }
      if (x.lit == 1) { w.bit(1); w.byte(src[it.pos]); }
      else { w.bit(0); w.gamma(17); w.bits(16, x.lit); for (int k = 0; k < x.lit; k++) w.byte(src[it.pos + k]); }
      kindPrev2 = kindPrev; kindPrev = 1;
      continue;
    }
    int l = x.len, o = x.off, g = 15;
    while (T.len.base[g] > l) g--;
    w.bit(0); w.gamma(g); w.bits(T.len.bits[g], l - T.len.base[g]);
    bool canReuse = (flags & REUSE) && kindPrev == 1 && kindPrev2 == 0;
    bool reused = canReuse && o == lastOff;
    if (canReuse) w.bit(reused ? 1 : 0);
    if (!reused) {
      int j = std::min(l, four ? 4 : 3) - 1;
      const Table& ot = T.offs[j];
      int nn = (int)ot.bits.size() - 1;
      while (ot.base[nn] > o) nn--;
      w.bits(j == 0 ? 2 : 4, nn);
      w.bits(ot.bits[nn], o - ot.base[nn]);
    }
    lastOff = o; kindPrev2 = kindPrev; kindPrev = 0;
  }
  w.bit(0); w.gamma(16);
  return w.done();
}
}  // namespace

Bytes unpack(const Bytes& inp, int flags, const Hook& hook) {
  size_t pos = 0;
  int bitbuf = 0;
  Bytes out;
  auto byte = [&]() -> int { if (pos >= inp.size()) throw Error("The packed data ends too early."); return inp[pos++]; };
  auto rotate = [&](int carry) {
    int c;
    if (flags & BE) { c = (bitbuf >> 7) & 1; bitbuf = ((bitbuf << 1) | carry) & 0xFF; }
    else { c = bitbuf & 1; bitbuf = (bitbuf >> 1) | (carry << 7); }
    return c;
  };
  auto bits = [&](int count) {
    int copy = 0, val = 0;
    if ((flags & GT7) && count > 7) { copy = count >> 3; count &= 7; }
    while (count-- > 0) {
      int c = rotate(0);
      if (bitbuf == 0) { bitbuf = byte(); c = rotate(1); }
      val = (val << 1) | c;
    }
    while (copy-- > 0) val = (val << 8) | byte();
    return val;
  };
  auto gamma = [&]() { int g = 0; while (bits(1) == 0) g++; return g; };
  bitbuf = (flags & ALIGN) ? 0 : byte();
  bool four = flags & FOUR;
  int end = four ? 68 : 52;
  std::vector<int> tbit = four ? std::vector<int>{ 2, 4, 4, 4 } : std::vector<int>{ 2, 4, 4 };
  std::vector<int> toff = four ? std::vector<int>{ 64, 48, 32, 16 } : std::vector<int>{ 48, 32, 16 };
  std::vector<int> bi(end), base(end);
  int a = 0, b = 0;
  for (int i = 0; i < end; i++) {
    a = (i & 15) ? a + (1 << b) : 1;
    base[i] = a;
    b = (flags & GT7) ? bits(3) | (bits(1) << 3) : bits(4);
    bi[i] = b;
  }
  int thr = four ? 4 : 3, state = 1, literal = 1, offset = 0;
  bool first = flags & IMPL1;
  for (;;) {
    int len;
    long src = -1;
    bool isLit = false;
    int c0 = (int)pos;
    if (first) { first = false; isLit = true; len = 1; }
    else {
      state = ((state << 1) | literal) & 0xFF;
      if (bits(1)) { isLit = true; len = 1; }
      else {
        int g = gamma();
        if (g == 16) break;
        if (g == 17) { len = bits(16); isLit = true; }
        else {
          if (g >= end) throw Error("The packed data is broken.");
          len = base[g] + bits(bi[g]);
          int reuse = 0;
          if ((flags & REUSE) && (state & 3) == 1) reuse = bits(1);
          if (!reuse) {
            int j = std::min(len, thr) - 1, idx = toff[j] + bits(tbit[j]);
            offset = base[idx] + bits(bi[idx]);
          }
          src = (long)out.size() - offset;
          if (src < 0) throw Error("The packed data is broken.");
        }
      }
    }
    literal = isLit ? 1 : 0;
    if (hook) hook(isLit, len, c0);
    for (int k = 0; k < len; k++) out.push_back(isLit ? (uint8_t)byte() : out[src + k]);
  }
  return out;
}

Bytes pack(const Bytes& src, int flags, int maxChain, int passes) {
  if (src.empty()) throw Error("There is nothing to pack.");
  bool four = flags & FOUR;
  std::vector<int> full = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 };
  std::vector<std::vector<int>> offs = four ? std::vector<std::vector<int>>{ { 0, 1, 2, 3 }, full, full, full } : std::vector<std::vector<int>>{ { 0, 1, 2, 3 }, full, full };
  auto T = std::make_unique<Tables>(flags, full, offs);
  auto matches = findMatches(src, maxChain);
  std::vector<PItem> bestItems;
  std::unique_ptr<Tables> bestT;
  double bestCost = INF;
  for (int pass = 0; pass < passes; pass++) {
    double c;
    auto items = parse(src, matches, *T, flags, c);
    if (c >= bestCost - 0.5) break;
    bestItems = items; bestCost = c;
    // histograms of the parse
    std::vector<double> lens(65537, 0);
    std::vector<std::vector<double>> oh(four ? 4 : 3, std::vector<double>(65537, 0));
    int kindPrev = 1, kindPrev2 = 1, lastOff = 0;
    for (auto& it : items) {
      if (it.w.lit) { kindPrev2 = kindPrev; kindPrev = 1; continue; }
      lens[it.w.len]++;
      bool reused = (flags & REUSE) && kindPrev == 1 && kindPrev2 == 0 && it.w.off == lastOff;
      if (!reused) oh[std::min(it.w.len, four ? 4 : 3) - 1][it.w.off]++;
      lastOff = it.w.off; kindPrev2 = kindPrev; kindPrev = 0;
    }
    auto nlen = optimiseTable(lens, 16, [](int i) { return (double)(i + 1); });
    std::vector<std::vector<int>> noffs;
    for (size_t j = 0; j < oh.size(); j++) noffs.push_back(optimiseTable(oh[j], j == 0 ? 4 : 16, [j](int) { return j == 0 ? 2.0 : 4.0; }));
    bestT = std::move(T);
    T = std::make_unique<Tables>(flags, nlen, noffs);
  }
  return write(src, bestItems, *bestT, flags);
}
}  // namespace exomizer

// ================================================================ programs
Info analyse(const Bytes& prg, const std::string& name) {
  if (prg.size() < 3) throw Error("This file is too short for a C64 program.");
  Info info;
  info.name = name;
  info.load = prg[0] | (prg[1] << 8);
  info.data.assign(prg.begin() + 2, prg.end());
  info.end = info.load + (int)info.data.size();
  if (info.end > 0x10000) throw Error("The program runs past the end of the C64 memory.");
  const Bytes& d = info.data;
  if (info.load == 0x0801 && d.size() > 6) {
    size_t p = 0;
    bool ok = true;
    int lines = 0;
    std::string text;
    while (p + 4 <= d.size()) {
      int next = d[p] | (d[p + 1] << 8);
      if (next == 0) break;
      if (next <= info.load + (int)p || next > info.end) { ok = false; break; }
      size_t q = p + 4;
      std::string t;
      while (q < d.size() && d[q]) { t += (char)d[q]; q++; }
      if (!lines) text = t;
      lines++;
      p = next - info.load;
    }
    if (ok && lines) {
      info.basic = true; info.lines = lines; info.basicEnd = info.load + (int)p + 2;
      // 10 SYS 2061 (token $9E), perhaps with spaces or brackets
      size_t k = 0;
      if (lines == 1 && !text.empty() && (uint8_t)text[0] == 0x9E) {
        k = 1;
        while (k < text.size() && isspace((unsigned char)text[k])) k++;
        if (k < text.size() && text[k] == '(') k++;
        while (k < text.size() && isspace((unsigned char)text[k])) k++;
        size_t s = k;
        while (k < text.size() && k - s < 5 && isdigit((unsigned char)text[k])) k++;
        if (k > s) { int a = atoi(text.substr(s, k - s).c_str()); if (a >= info.load && a < info.end) info.sys = a; }
      }
    }
  }
  return info;
}

// forward unpacking with the packed data at pk and the output at dst: an output byte must never land on
// packed data that is still to be read; returns the lowest pk that is safe
static int safePlace(const std::vector<Item>& items, int dst) {
  long need = 0;
  for (auto& it : items) {
    long last = it.lit ? it.o : it.o + it.len - 1;
    need = std::max(need, dst + last - it.c0 + 1);
  }
  return (int)need + 2;
}
static std::vector<Item> traceTS(const Bytes& p, int zeroRun) {
  size_t i = 0;
  int o = 0;
  std::vector<Item> items;
  for (;;) {
    int c0 = (int)i, b = p[i++];
    if (b < 0x80) {
      if (b < 0x20) { items.push_back({ o, b, c0, true }); o += b; i += b; }
      else if (b == 0x20) break;
      else { items.push_back({ o, 2, c0, false }); o += 2; }
    } else if (b & 1) {
      int n = b == 0x81 ? zeroRun : ((b >> 1) & 0x3F) + 1;
      if (b != 0x81) i++;
      items.push_back({ o, n, c0, false }); o += n;
    } else {
      int len;
      if (b & 2) { len = ((b >> 2) & 0x1F) + 1; i++; }
      else { len = ((((b >> 2) & 0x1F) << 1) | (p[i + 1] >> 7)) + 1; i += 2; }
      items.push_back({ o, len, c0, false }); o += len;
    }
  }
  return items;
}

Packed packOnly(const Info& info, const std::string& fmt, int effort) {
  Packed r;
  try {
    if (fmt == "tscrunch") {
      auto t = tscrunch::pack(info.data, false);
      r.data = t.data; r.zeroRun = t.zeroRun;
      if (tscrunch::unpack(r.data, r.zeroRun) != info.data) throw Error("Check failed: the packed data does not unpack right.");
      r.items = traceTS(r.data, r.zeroRun);
    } else {
      r.data = exomizer::pack(info.data, 39, effort);
      int out = 0;
      auto dec = exomizer::unpack(r.data, 39, [&](bool lit, int len, int read) { r.items.push_back({ out, len, read, lit }); out += len; });
      if (dec != info.data) throw Error("Check failed: the packed data does not unpack right.");
    }
  } catch (const std::exception& e) { r.error = e.what(); }
  return r;
}

Sfx sfx(const Info& info, const SfxOptions& o, const Packed& p) {
  bool ts = o.format == "tscrunch";
  Bytes code = ts ? Bytes(sfxdata::TSCRUNCH_CODE, sfxdata::TSCRUNCH_CODE + sizeof sfxdata::TSCRUNCH_CODE)
                  : Bytes(sfxdata::EXOMIZER_CODE, sfxdata::EXOMIZER_CODE + sizeof sfxdata::EXOMIZER_CODE);
  int top = ts ? sfxdata::TSCRUNCH_TOP : sfxdata::EXOMIZER_TOP, iend = ts ? sfxdata::TSCRUNCH_IEND : sfxdata::EXOMIZER_IEND;
  int F = 0x0801 + (int)code.size() - 2;
  int dst = info.load, end = info.end;
  if (dst < 0x0200) throw Error("Programs that load below $0200 cannot be packed (the unpacker needs the stack).");
  if (end > top) throw Error("The program reaches " + hex(end - 1) + ": the unpacker needs " + hex(top) + "\xE2\x80\x93" + hex(iend - 1) + ".");
  if (!p.error.empty()) throw Error(p.error);
  int len = (int)p.data.size(), pk = top - len, minPk = safePlace(p.items, dst);
  if (pk < minPk) throw Error("The packed program does not fit below the unpacker: " + std::to_string(minPk - pk) + " bytes too many.");
  if (pk < F) throw Error("The packed program is too long to be moved up in the memory.");
  int pages = (len + 255) >> 8;
  if (pages > 255) throw Error("The packed program is too long.");
  Bytes out = code;
  out.insert(out.end(), p.data.begin(), p.data.end());
  auto w = [&](int field, int v) { out[field] = (uint8_t)(v & 0xFF); };
  int srcLast = F + len - 256, dstLast = pk + len - 256;
#define FLD(n) (ts ? sfxdata::TSCRUNCH_##n : sfxdata::EXOMIZER_##n)
  w(FLD(SL), srcLast); w(FLD(SH), srcLast >> 8); w(FLD(TL), dstLast); w(FLD(TH), dstLast >> 8);
  w(FLD(PAGES), pages);
  w(FLD(SRCL), pk); w(FLD(SRCH), pk >> 8); w(FLD(DSTL), dst); w(FLD(DSTH), dst >> 8);
  w(FLD(BLANK), o.blank ? 0x0B : 0x1B);
  w(FLD(MODE), o.run ? 1 : 0);
  int start = o.start >= 0 ? o.start : dst;
  w(FLD(STARTL), start); w(FLD(STARTH), start >> 8);
  w(FLD(ENDL), end); w(FLD(ENDH), end >> 8);
#undef FLD
  if (ts) w(sfxdata::TSCRUNCH_ZERO, p.zeroRun - 1);
  return { out, o.blank, (int)out.size(), len, pk, minPk, top, iend };
}

namespace {
struct Ram : Bus6502 {
  uint8_t m[0x10000] = {};
  bool done = false;
  uint8_t read(uint16_t a) override { return m[a]; }
  void write(uint16_t a, uint8_t v) override { m[a] = v; if (a == 1 && v == 0x35) done = true; }
};
}
double measure(const Sfx& res, const Info& info) {
  auto ram = std::make_unique<Ram>();
  std::copy(res.prg.begin() + 2, res.prg.end(), ram->m + 0x0801);
  CPU6502 cpu(ram.get());
  cpu.pc = 0x080D; cpu.s = 0xF0; cpu.i = 1;
  long cycles = 0, limit = 60L * 985248;
  while (!ram->done && cycles < limit) cycles += cpu.step();
  if (!ram->done) throw Error("Check failed: the unpacker did not finish.");
  for (size_t i = 0; i < info.data.size(); i++)
    if (ram->m[info.load + i] != info.data[i]) throw Error("Check failed: the unpacker gives a different program (at " + hex(info.load + (int)i) + ").");
  // with the screen on, the VIC takes about 6 % of the cycles
  return cycles / 985248.0 * (res.blank ? 1 : 1.06);
}

Bytes raw(const Info& info, const std::string& kind) {
  if (kind == "tscrunch") return tscrunch::pack(info.data, true).data;       // tscrunch -p
  if (kind == "exo-forward") return exomizer::pack(info.data, 39);          // exomizer raw
  // exomizer raw -b: unpacked from the end backwards
  Bytes rev(info.data.rbegin(), info.data.rend());
  Bytes p = exomizer::pack(rev, 39);
  return Bytes(p.rbegin(), p.rend());
}

// ================================================================ tape with a turbo loader
namespace {
const int S = 0x30, M = 0x42, L = 0x56, T0 = 0x1C, T1 = 0x30;
struct Pulses {
  Bytes p;
  void n(int v, int count) { p.insert(p.end(), count, (uint8_t)v); }
  void pause(int c) { p.push_back(0); p.push_back(c & 0xFF); p.push_back((c >> 8) & 0xFF); p.push_back((c >> 16) & 0xFF); }
  void kbyte(int v) {
    int par = 1;
    p.push_back(L); p.push_back(M);
    for (int i = 0; i < 8; i++) {
      int bit = (v >> i) & 1;
      par ^= bit;
      if (bit) { p.push_back(M); p.push_back(S); } else { p.push_back(S); p.push_back(M); }
    }
    if (par) { p.push_back(M); p.push_back(S); } else { p.push_back(S); p.push_back(M); }
  }
  void kblock(const Bytes& payload, bool repeat) {
    int cs = 0;
    for (int i = 9; i >= 1; i--) kbyte((repeat ? 0 : 0x80) | i);
    for (uint8_t b : payload) { kbyte(b); cs ^= b; }
    kbyte(cs);
    p.push_back(L); p.push_back(S);
  }
  void kfile(const Bytes& header, const Bytes& data) {
    n(S, 0x6A00); kblock(header, false);
    n(S, 0x4F); kblock(header, true);
    n(S, 0x4E);
    pause(330000);
    n(S, 0x1500); kblock(data, false);
    n(S, 0x4F); kblock(data, true);
    n(S, 0x4E);
  }
  void tbyte(int v) { for (int i = 7; i >= 0; i--) p.push_back((v >> i) & 1 ? T1 : T0); }
  void tblock(const Bytes& data, int load, int pilot) {
    int end = load + (int)data.size(), cs = 0;
    n(T0, 64);
    for (int i = 0; i < pilot; i++) tbyte(0x40);
    tbyte(0x5A);
    tbyte(end >> 8); tbyte(end & 0xFF); tbyte(load >> 8); tbyte(load & 0xFF);
    for (uint8_t b : data) { tbyte(b); cs ^= b; }
    tbyte(cs);
  }
};
}

Tape buildTap(const Bytes& prg, const std::string& name, bool run, int start) {
  int load = prg[0] | (prg[1] << 8);
  Bytes data(prg.begin() + 2, prg.end());
  int end = load + (int)data.size();
  if (load < 0x0400) throw Error("A program for the tape loader must load at $0400 or higher.");
  if (end > 0xD000) throw Error("A program for the tape loader must end below $D000 (it reaches " + hex(end - 1) + ").");
  Bytes header(192, 0);
  Bytes file(sfxdata::TURBO_FILE, sfxdata::TURBO_FILE + sizeof sfxdata::TURBO_FILE);
  int fs = sfxdata::TURBO_FILE_START, fe = fs + (int)file.size();
  header[0] = 3;
  header[1] = fs & 0xFF; header[2] = fs >> 8; header[3] = fe & 0xFF; header[4] = fe >> 8;
  std::vector<uint8_t> nm;
  for (char c : name) { int k = toupper((unsigned char)c); if (k >= 0x20 && k <= 0x5F && nm.size() < 16) nm.push_back((uint8_t)k); }
  for (int i = 0; i < 16; i++) header[5 + i] = i < (int)nm.size() ? nm[i] : 0x20;
  std::copy(sfxdata::TURBO_HEADER, sfxdata::TURBO_HEADER + std::min<size_t>(sizeof sfxdata::TURBO_HEADER, 192 - 21), header.begin() + 21);
  Bytes stage2(sfxdata::TURBO_STAGE2, sfxdata::TURBO_STAGE2 + sizeof sfxdata::TURBO_STAGE2);
  stage2[sfxdata::TURBO_MODE] = run ? 1 : 0;
  if (start < 0) start = load;
  stage2[sfxdata::TURBO_START] = start & 0xFF; stage2[sfxdata::TURBO_START + 1] = (start >> 8) & 0xFF;
  Pulses P;
  P.pause(20000);
  P.kfile(header, file);
  P.pause(100000);
  P.tblock(stage2, sfxdata::TURBO_STAGE2_START, 1500);
  P.tblock(data, load, 400);
  P.n(T0, 256);
  P.pause(200000);
  size_t n = P.p.size();
  Bytes out(20, 0);
  memcpy(out.data(), "C64-TAPE-RAW", 12);
  out[12] = 1;
  out[16] = n & 0xFF; out[17] = (n >> 8) & 0xFF; out[18] = (n >> 16) & 0xFF; out[19] = (n >> 24) & 0xFF;
  out.insert(out.end(), P.p.begin(), P.p.end());
  double cyc = 0;
  for (size_t i = 0; i < n; i++) {
    if (P.p[i]) cyc += P.p[i] * 8;
    else { cyc += P.p[i + 1] | (P.p[i + 2] << 8) | (P.p[i + 3] << 16); i += 3; }
  }
  return { out, cyc / 985248 };
}

}  // namespace pack
