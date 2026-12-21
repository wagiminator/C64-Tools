#include "sidrip.h"
#include "disasm.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <utility>

namespace rip {

static const int SEARCH_FRAMES = 100, FOOT_FRAMES = 150;
static std::string hx(int v, int n) { char b[16]; snprintf(b, sizeof b, "%0*X", n, v); return b; }

Ripper::Ripper(C64& c, std::function<void(const Result&)> done) : c64(c), onDone(std::move(done)) {
  frame0 = c64.vic.frame;
  if (!c64.dbg) { c64.dbg = std::make_unique<C64::Debug>(); c64.dbg->stopJam = false; ownDbg = true; }
  c64.tracer = this;
  c64.spy = this;
}
Ripper::~Ripper() { stop(); }
void Ripper::needDbg() {
  if (stopped || c64.dbg) return;
  c64.dbg = std::make_unique<C64::Debug>(); c64.dbg->stopJam = false; ownDbg = true;
}

void Ripper::stop() {
  if (stopped) return;
  stopped = true;
  if (c64.tracer == this) c64.tracer = nullptr;
  if (c64.spy == this) c64.spy = nullptr;
  if (ownDbg) { c64.dbg.reset(); ownDbg = false; }
}

double Ripper::progress() const {
  int f = c64.vic.frame - frame0;
  return std::min(1.0, f / (double)(SEARCH_FRAMES + FOOT_FRAMES));
}

// ---------------------------------------------------------------- call stack
void Ripper::before(CPU6502& cpu, bool in, bool nm, int o) {
  sBefore = cpu.s; intr = in; nmi = nm; op = o;
  if (inPlay && !in) {
    int len = dis::LENGTHS[o];
    for (int i = 0; i < len; i++) access[(cpu.pc + i) & 0xFFFF] |= 4;
  }
}
void Ripper::after(CPU6502& cpu) {
  if (intr) st.push_back({ nmi ? "nmi" : "irq", cpu.pc, sBefore });
  else if (op == 0x20) {
    st.push_back({ "jsr", cpu.pc, sBefore });
    calls[cpu.pc]++;
    if (cpu.pc == play) { inPlay++; if (phase == "foot") playCalls++; }
  } else if (op == 0x60 || op == 0x40 || op == 0x9A) {
    // RTS / RTI / TXS: drop the frames we have left
    while (!st.empty() && st.back().s <= cpu.s) {
      Frame f = st.back(); st.pop_back();
      if (f.kind == "jsr" && f.target == play) {
        inPlay--;
        if (phase == "capture" && !inPlay) { capture(); return; }
      }
    }
    if (st.size() > 64) st.erase(st.begin(), st.begin() + (st.size() - 64));
  }
  checkPhase();
}
void Ripper::checkPhase() {
  int f = c64.vic.frame - frame0;
  if (phase == "search" && f >= SEARCH_FRAMES) choosePlay();
  else if (phase == "foot" && f >= SEARCH_FRAMES + FOOT_FRAMES) phase = "capture";
  else if (phase == "capture" && f >= SEARCH_FRAMES + FOOT_FRAMES + 150) { Result r; r.error = "The play routine was not called any more (did the music stop?)."; finish(r); }
}
void Ripper::markDirty() { for (auto& f : st) if (f.kind == "jsr") dirty[f.target] = true; }

// ---------------------------------------------------------------- memory accesses
void Ripper::onWrite(int a) {
  if (stopped) return;
  bool io = a >= 0xD000 && a < 0xE000 && c64.io[0xD] == 1;
  if (io) {
    bool sid = a < 0xD800 && a >= 0xD400 && (a & 0x1F) < 25;
    if (sid) {
      if (phase == "search") notePath();
      sidWrites++;
    } else if (phase == "search") markDirty();
    return;
  }
  if (inPlay && (a < 0x100 || a >= 0x200)) access[a] |= 2;
}
void Ripper::onRead(int a) {
  if (stopped) return;
  if (!inPlay) {
    if ((a & 0xFF00) == 0xDC00 && (a & 0x0F) < 2 && c64.io[0xD] == 1) markDirty();   // keyboard / joystick
    return;
  }
  if (a >= 0x100 && a < 0x200) return;
  int p = a >> 12;
  if (c64.rmap[p] != c64.ram && a >= 2) return;          // ROM or I/O
  int f = access[a];
  if (!(f & 6)) access[a] = f | 9;                         // read before written (or executed)
  else access[a] = f | 1;
}
void Ripper::notePath() {
  std::string r = "main";
  size_t start = 0;
  for (size_t i = st.size(); i-- > 0;) if (st[i].kind != "jsr") { r = st[i].kind; start = i + 1; break; }
  std::string key = r;
  for (size_t j = start; j < st.size(); j++) key += ">" + std::to_string(st[j].target);
  auto it = pathIndex.find(key);
  if (it == pathIndex.end()) { pathIndex[key] = paths.size(); paths.push_back({ key, 1 }); }
  else paths[it->second].second++;
}

static std::vector<std::string> split(const std::string& k) {
  std::vector<std::string> out;
  size_t a = 0;
  while (true) {
    size_t b = k.find('>', a);
    out.push_back(k.substr(a, b == std::string::npos ? std::string::npos : b - a));
    if (b == std::string::npos) break;
    a = b + 1;
  }
  return out;
}

// ---------------------------------------------------------------- the play routine
void Ripper::choosePlay() {
  if (paths.empty()) { Result r; r.error = "The SID was not written while searching. Is music playing?"; finish(r); return; }
  // the context (IRQ, NMI or main program) with the most SID writes
  std::vector<std::pair<std::string, int>> byRoot;
  for (auto& p : paths) {
    std::string r = split(p.first)[0];
    auto it = std::find_if(byRoot.begin(), byRoot.end(), [&](auto& x) { return x.first == r; });
    if (it == byRoot.end()) byRoot.push_back({ r, p.second }); else it->second += p.second;
  }
  std::stable_sort(byRoot.begin(), byRoot.end(), [](auto& a, auto& b) { return a.second > b.second; });
  std::string rt = byRoot[0].first;
  int total = byRoot[0].second;
  std::vector<std::pair<std::vector<std::string>, int>> mine;
  for (auto& p : paths) { auto parts = split(p.first); if (parts[0] == rt) mine.push_back({ parts, p.second }); }
  // per depth: the target taking the most writes; walk down while it takes (almost) all of them
  std::vector<std::string> chain;
  double covered = total;
  for (size_t depth = 1; depth < 16; depth++) {
    std::map<long long, int> count;   // numeric keys come out in ascending order, like the keys of a JS object
    for (auto& m : mine) {
      auto& p = m.first;
      if (p.size() <= depth) continue;
      bool match = true;
      for (size_t i = 1; i < depth; i++) if (p[i] != chain[i - 1]) { match = false; break; }
      if (match) count[atoll(p[depth].c_str())] += m.second;
    }
    if (count.empty()) break;
    long long best = count.begin()->first; int bc = count.begin()->second;
    for (auto& c : count) if (c.second > bc) { best = c.first; bc = c.second; }
    if (bc < covered * 0.9) break;
    chain.push_back(std::to_string(best)); covered = bc;
  }
  if (chain.empty()) {
    Result r;
    r.error = std::string("The SID is written directly in the ") + (rt == "main" ? "main program" : "interrupt routine") +
              ", not in a subroutine that could be called as a play routine.";
    finish(r);
    return;
  }
  // the outermost routine of the chain that does nothing but music
  int pick = -1;
  for (auto& c : chain) if (!dirty[atoi(c.c_str())]) { pick = atoi(c.c_str()); break; }
  if (pick < 0) pick = atoi(chain.back().c_str());
  play = pick;
  root = rt;
  share = covered / std::max(1, sidWrites);
  phase = "foot";
  footFrame = c64.vic.frame;
  // already inside the play routine? count the frames on the stack
  inPlay = 0;
  for (auto& f : st) if (f.kind == "jsr" && f.target == play) inPlay++;
}

// ---------------------------------------------------------------- capture and build
void Ripper::capture() {
  int lo = 0x10000, hi = -1;
  std::vector<int> low;
  for (int a = 2; a < 0x10000; a++) {
    if (!access[a]) continue;
    if (a < 0x800) { if (a >= 0x200 || a < 0x100) low.push_back(a); continue; }
    if (a < lo) lo = a;
    if (a > hi) hi = a;
  }
  if (hi < 0) { Result r; r.error = "The play routine was found, but no memory it uses."; finish(r); return; }
  int frames = c64.vic.frame - footFrame;
  double rate = playCalls / (double)std::max(1, frames);
  const uint8_t* ram = c64.ram;
  // music data often reaches past what a few seconds of playing touch: go on to the end of the block
  // (until 512 equal bytes), at most 8 KB further and not into the I/O area
  int limit = std::min(hi + 0x2000, hi < 0xD000 ? 0xCFFF : 0xFFF0), end = hi;
  for (int e = hi + 1; e <= limit; e++) {
    bool same = true;
    for (int k = 1; k < 512 && e + k <= limit; k++) if (ram[e + k] != ram[e]) { same = false; break; }
    if (same) break;
    end = e;
  }
  int start = lo & 0xFF00;
  if (start < 0x800) start = 0x800;
  // init: restore the zero page and low-memory bytes, the SID registers and the timer
  std::vector<int> code;
  auto sta = [&](int addr) { if (addr < 0x100) { code.push_back(0x85); code.push_back(addr); } else { code.push_back(0x8D); code.push_back(addr & 0xFF); code.push_back(addr >> 8); } };
  for (int a2 : low) if (a2 != 0 && a2 != 1) { code.push_back(0xA9); code.push_back(ram[a2]); sta(a2); }
  for (int r = 0; r < 25; r++) { code.push_back(0xA9); code.push_back(c64.sid.regs[r]); sta(0xD400 + r); }
  bool cia = std::fabs(rate - 1) > 0.15 && rate > 0.3;
  int latch = cia ? (int)std::floor(C64::CYCLES_PER_FRAME / rate + 0.5) - 1 : 0;
  if (cia) { code.push_back(0xA9); code.push_back(latch & 0xFF); sta(0xDC04); code.push_back(0xA9); code.push_back(latch >> 8); sta(0xDC05); code.push_back(0xA9); code.push_back(0x11); sta(0xDC0E); }
  code.push_back(0x60);
  int initAt, dataStart = start, dataEnd = end, n = (int)code.size();
  if (end + n < (end < 0xD000 ? 0xD000 : 0xFFFA)) { initAt = end + 1; dataEnd = end + n; }
  else if (start - n >= 0x800) { initAt = start - n; dataStart = initAt; }
  else { Result r; r.error = "There is no free space around the music for the init routine."; finish(r); return; }
  Result res;
  res.data.resize(dataEnd - dataStart + 1);
  for (int b = dataStart; b <= dataEnd; b++) res.data[b - dataStart] = ram[b];
  for (int i = 0; i < n; i++) res.data[initAt - dataStart + i] = (uint8_t)code[i];
  res.play = play; res.init = initAt; res.load = dataStart; res.end = dataEnd; res.rate = rate; res.cia = cia; res.latch = latch;
  res.root = root; res.share = share; res.zp = (int)low.size(); res.usedLo = lo; res.usedHi = hi; res.size = (int)res.data.size();
  res.sidModel = c64.sid.model;
  finish(res);
}
void Ripper::finish(const Result& r) {
  phase = "done";
  stop();
  if (onDone) onDone(r);
}

// ---------------------------------------------------------------- PSID file (version 2)
std::vector<uint8_t> psid(const Result& res, const Info& info) {
  std::vector<uint8_t> head(0x7C, 0);
  auto w16 = [&](int o, int v) { head[o] = (v >> 8) & 0xFF; head[o + 1] = v & 0xFF; };
  auto str = [&](int o, const std::string& s) { for (size_t i = 0; i < 32 && i < s.size(); i++) head[o + i] = (uint8_t)s[i]; };
  head[0] = 'P'; head[1] = 'S'; head[2] = 'I'; head[3] = 'D';
  w16(4, 2); w16(6, 0x7C); w16(8, 0);
  w16(0x0A, res.init); w16(0x0C, res.play);
  w16(0x0E, 1); w16(0x10, 1);
  head[0x15] = res.cia ? 1 : 0;
  str(0x16, info.name); str(0x36, info.author); str(0x56, info.released);
  w16(0x76, 0x04 | (res.sidModel == 8580 ? 0x20 : 0x10));
  std::vector<uint8_t> out = head;
  out.push_back(res.load & 0xFF); out.push_back(res.load >> 8);
  out.insert(out.end(), res.data.begin(), res.data.end());
  return out;
}
std::string describe(const Result& r) {
  return "play $" + hx(r.play, 4) + ", init $" + hx(r.init, 4) + ", $" + hx(r.load, 4) + "\xE2\x80\x93$" + hx(r.end, 4);
}

}  // namespace rip
