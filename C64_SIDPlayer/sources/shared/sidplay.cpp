#include "sidplay.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdlib>
#include <utility>

namespace sidplay {

// ---------------------------------------------------------------- PSID / RSID
static int word(const Bytes& d, int o) { return (d[o] << 8) | d[o + 1]; }
static std::string text(const Bytes& d, int o, int n) {
  std::string s;
  for (int i = 0; i < n && d[o + i]; i++) {
    unsigned char c = d[o + i];
    if (c < 0x80) s += (char)c;
    else { s += (char)(0xC0 | (c >> 6)); s += (char)(0x80 | (c & 63)); }   // Latin-1
  }
  size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
  return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}
static bool validSid(int b) { return b && !(b & 1) && ((b >= 0x42 && b <= 0x7E) || (b >= 0xE0 && b <= 0xFE)); }

bool parse(const Bytes& d, const std::string& fileName, Tune& t, std::string& err) {
  if (d.size() < 0x76) { err = "This file is too short to be a SID tune."; return false; }
  std::string magic(d.begin(), d.begin() + 4);
  if (magic != "PSID" && magic != "RSID") { err = "This is not a PSID or RSID file."; return false; }
  t = Tune();
  t.fileName = fileName; t.format = magic; t.version = word(d, 4); t.rsid = magic == "RSID";
  t.dataOffset = word(d, 6); t.load = word(d, 8); t.init = word(d, 0x0A); t.play = word(d, 0x0C);
  t.songs = std::max(1, word(d, 0x0E)); t.startSong = word(d, 0x10);
  t.speed = ((uint32_t)d[0x12] << 24) | (d[0x13] << 16) | (d[0x14] << 8) | d[0x15];
  t.name = text(d, 0x16, 32); t.author = text(d, 0x36, 32); t.released = text(d, 0x56, 32);
  if (t.version >= 2 && d.size() >= 0x7C) {
    t.flags = word(d, 0x76);
    t.basic = t.rsid && (t.flags & 2);
    t.clock = (t.flags >> 2) & 3;
    t.models = { (t.flags >> 4) & 3 };
    int a2 = d[0x7A], a3 = d[0x7B];
    if (t.version >= 3 && validSid(a2)) { t.sidAddr.push_back(0xD000 | (a2 << 4)); int m = (t.flags >> 6) & 3; t.models.push_back(m ? m : t.models[0]); }
    if (t.version >= 4 && validSid(a3) && a3 != a2) { t.sidAddr.push_back(0xD000 | (a3 << 4)); int m = (t.flags >> 8) & 3; t.models.push_back(m ? m : t.models[0]); }
  }
  if (t.dataOffset >= (int)d.size()) { err = "The SID file has no music data."; return false; }
  Bytes data(d.begin() + t.dataOffset, d.end());
  if (t.load == 0) {
    if (data.size() < 2) { err = "The SID file has no music data."; return false; }
    t.load = data[0] | (data[1] << 8);
    data.erase(data.begin(), data.begin() + 2);
  }
  t.data = data;
  t.end = t.load + (int)t.data.size() - 1;
  if (t.end > 0xFFFF) { err = "The music data runs past the end of the C64 memory."; return false; }
  if (t.init == 0) t.init = t.load;
  if (t.startSong < 1 || t.startSong > t.songs) t.startSong = 1;
  if (t.flags & 1) { err = "Compute!'s Sidplayer (MUS) files are not supported."; return false; }
  return true;
}
bool songUsesCia(const Tune& t, int n) {
  if (t.rsid) return true;
  int bit = std::min(n, 32) - 1;
  return (t.speed >> bit) & 1;
}

// ---------------------------------------------------------------- the machine
Player::Player(const Roms& roms, double r) : rate(r) {
  c64 = std::make_unique<C64>(roms);
  for (int i = 0; i < 170; i++) c64->runFrame();
  std::vector<float> drop;
  c64->sid.takeSamples(drop);
  boot = c64->saveState();
  c64->vic.noGfx = true;
  sids.push_back(std::make_unique<SID6581>(PAL, rate));
  c64->ioWriteHook = [this](int a, int v) {
    int k = sidIndex(a);
    if (k < 0) return false;
    SID6581& s = *sids[k];
    s.clockTo(c64->clk);
    int r = a & 0x1F;
    if (r < 21 && r % 7 == 4 && (v & 1) && !(s.regs[r] & 1)) gateRise[k] |= 1 << (r / 7);
    writes[k]++;
    s.write(a, v);
    return true;
  };
  c64->ioReadHook = [this](int a, int& v) {
    int k = sidIndex(a);
    if (k < 0) return false;
    sids[k]->clockTo(c64->clk);
    v = sids[k]->read(a);
    return true;
  };
}
int Player::sidIndex(int a) const {
  if (a < 0xD400 || (a >= 0xD800 && a < 0xDE00)) return -1;
  for (int k = (int)addrs.size() - 1; k > 0; k--) if ((a & 0xFFE0) == addrs[k]) return k;
  return a < 0xD800 ? 0 : -1;
}
void Player::setRate(double r) { rate = r; for (auto& s : sids) s->setSampleRate(r); }
void Player::setModel(const std::string& model) {
  modelPref = model;
  models.resize(sids.size());
  for (size_t k = 0; k < sids.size(); k++) {
    int m = model == "auto" ? (hasTune && k < tune.models.size() && tune.models[k] == 2 ? 8580 : 6581) : atoi(model.c_str());
    sids[k]->setModel(m);
    models[k] = m;
  }
}
void Player::setMute(int chip, int mask) { if (chip < 3) mute[chip] = mask; if (chip < (int)sids.size()) sids[chip]->mute = mask; }

void Player::start(const Tune& t, int n) {
  C64& c = *c64;
  tune = t; hasTune = true;
  song = n ? n : t.startSong;
  c.loadState(boot);
  c.instrStart = c.clk; c.pollAt = c.clk; c.cpu.cyc = 0;
  clock = t.clock == 2 ? NTSC : PAL;
  addrs = t.sidAddr;
  sids.clear();
  for (size_t k = 0; k < addrs.size(); k++) {
    auto s = std::make_unique<SID6581>(clock, rate);
    s->clk = c.clk;
    s->mute = k < 3 ? mute[k] : 0;
    s->keepVoices = true;
    sids.push_back(std::move(s));
  }
  setModel(modelPref);
  history.clear();
  produced = 0; cycDebt = 0;
  for (int k = 0; k < 3; k++) gateRise[k] = writes[k] = 0;
  jammed = false;
  ticks = 0;
  uint8_t* ram = c.ram;
  memcpy(ram + t.load, t.data.data(), t.data.size());
  bool useCia = songUsesCia(t, song);
  frameCycles = t.clock == 2 ? 263 * 65 : 312 * 63;
  if (t.basic) {
    int end = t.load + (int)t.data.size();
    ram[0x2D] = ram[0x2F] = ram[0x31] = end & 0xFF;
    ram[0x2E] = ram[0x30] = ram[0x32] = (end >> 8) & 0xFF;
    ram[0x030C] = (uint8_t)(song - 1);
    c.type("RUN\r");
    mode = "basic";
  } else if (t.rsid) {
    call(t.init, song - 1);
    mode = "rsid";
  } else {
    bank = t.end < 0xA000 ? 0x37 : t.end < 0xD000 ? 0x36 : t.load >= 0xE000 ? 0x35 : 0x34;
    if (t.load < 0xD000 && t.end >= 0xD000 && t.end < 0xE000) bank = 0x34;
    if (t.play) {
      c.write(0xDC0D, 0x7F); c.read(0xDC0D);
      c.write(0xD01A, 0); c.write(0xD019, 0xFF);
      c.cpu.irq = 0;
    }
    c.write(1, (uint8_t)bank);
    call(t.init, song - 1);
    mode = t.play ? "psid" : "psid-irq";
    cia = useCia;
  }
  initDone = false;
  nextTick = c.clk + frameCycles;
  period = frameCycles;
  started = c.clk;
}

void Player::call(int addr, int a) {
  CPU6502& cpu = c64->cpu;
  int ret = TRAP - 1;
  cpu.pushByte(ret >> 8); cpu.pushByte(ret & 0xFF);
  cpu.pc = addr; cpu.a = a & 0xFF; cpu.x = 0; cpu.y = 0;
  cpu.i = 1; cpu.pollI = 1;
}

void Player::runCycles(int64_t n) {
  C64& c = *c64;
  CPU6502& cpu = c.cpu;
  int64_t end = c.clk + n;
  while (c.clk < end) {
    if (c.clk >= nextTick) tick();
    if (cpu.pc == TRAP) {
      if (!initDone) afterInit();
      bool take = cpu.nmiPending || (cpu.irq && !cpu.i && c.irqAt <= c.clk - 2);
      if (!take) {
        c.syncTo(std::min({ end, c.clk + (cpu.irq && !cpu.i ? 1 : 4), nextTick }));
        frameTasks();
        continue;
      }
      c.instrStart = c.clk;
      cpu.irqHold = false; cpu.pollI = 0;
      int ki = cpu.step();
      c.pollAt = c.instrStart + ki - 2;
      c.syncTo(c.instrStart + ki);
      frameTasks();
      continue;
    }
    if (c.vic.baNow()) { c.syncTo(c.clk + 1); frameTasks(); continue; }
    c.instrStart = c.clk;
    cpu.irqHold = cpu.irq != 0 && c.irqAt > c.pollAt;
    int k = cpu.step();
    c.pollAt = c.instrStart + k - 2;
    c.syncTo(c.instrStart + k);
    frameTasks();
    if (cpu.jammed) { jammed = true; cpu.jammed = false; cpu.pc = TRAP; cpu.i = 1; }
  }
  for (auto& s : sids) s->clockTo(c.clk);
}
void Player::frameTasks() {
  C64& c = *c64;
  if (!c.vic.frameDone) return;
  c.vic.frameDone = false;
  c.cia1.todTick(); c.cia2.todTick();
  c.frameTasks();
}
void Player::afterInit() {
  C64& c = *c64;
  initDone = true;
  if (mode == "psid") {
    if (cia) {
      int latch = c.cia1.s.latchA;
      period = latch > 0x100 ? latch + 1 : 0x4025 + 1;
    } else period = frameCycles;
    nextTick = c.clk;
  } else {
    c.cpu.i = 0; c.cpu.pollI = 0;
  }
}
void Player::tick() {
  C64& c = *c64;
  Tick tk;
  for (size_t k = 0; k < sids.size(); k++) {
    SID6581& s = *sids[k];
    s.clockTo(c.clk);
    std::array<uint8_t, 29> r{};
    memcpy(r.data(), s.regs, 25);
    r[25] = (uint8_t)s.v[0].env; r[26] = (uint8_t)s.v[1].env; r[27] = (uint8_t)s.v[2].env;
    r[28] = (uint8_t)std::min(writes[k < 3 ? k : 0], 255);
    tk.regs.push_back(r);
  }
  tk.sample = produced + (int64_t)sids[0]->out.size();
  for (int k = 0; k < 3; k++) tk.gates[k] = gateRise[k];
  tk.n = ticks++;
  history.push_back(std::move(tk));
  if (onTick) onTick(history.back());
  while (history.size() > maxHistory) history.pop_front();
  for (int k = 0; k < 3; k++) gateRise[k] = writes[k] = 0;
  if (mode == "psid" && initDone) {
    if (c.cpu.pc == TRAP) {
      c.write(1, (uint8_t)bank);
      call(tune.play, 0);
    }
    nextTick += period;
  } else nextTick += frameCycles;
  if (nextTick <= c.clk) nextTick = c.clk + 1;
}

void Player::render(int n, std::vector<float>& mix, std::vector<std::array<std::vector<float>, 3>>* voices) {
  double cps = clock / rate;
  double want = n * cps + cycDebt;
  int64_t cyc = (int64_t)std::floor(want);
  cycDebt = want - cyc;
  runCycles(cyc);
  std::vector<std::vector<float>> outs(sids.size());
  std::vector<std::array<std::vector<float>, 3>> vs(sids.size());
  for (size_t k = 0; k < sids.size(); k++) sids[k]->takeSamples(outs[k], vs[k].data());
  size_t len = outs[0].size();
  mix.assign(len, 0.0f);
  double g = sids.size() > 1 ? 0.7 / sids.size() : 0.8;
  for (size_t k = 0; k < outs.size(); k++) {
    size_t m = std::min(len, outs[k].size());
    for (size_t i = 0; i < m; i++) mix[i] = (float)((double)mix[i] + (double)outs[k][i] * g);
  }
  produced += (int64_t)len;
  if (voices) *voices = std::move(vs);
}

}  // namespace sidplay
