#include "c64.h"
#include "disasm.h"
#include <cstring>
#include <cstdio>
#include <map>
#include <algorithm>
#include <utility>

// C64 keyboard matrix: column (PA bit) * 8 + row (PB bit)
static const std::map<std::string, int> KEYS = {
  { "DEL", 0 }, { "RETURN", 1 }, { "CRSR_RIGHT", 2 }, { "F7", 3 }, { "F1", 4 }, { "F3", 5 }, { "F5", 6 }, { "CRSR_DOWN", 7 },
  { "3", 8 }, { "W", 9 }, { "A", 10 }, { "4", 11 }, { "Z", 12 }, { "S", 13 }, { "E", 14 }, { "LSHIFT", 15 },
  { "5", 16 }, { "R", 17 }, { "D", 18 }, { "6", 19 }, { "C", 20 }, { "F", 21 }, { "T", 22 }, { "X", 23 },
  { "7", 24 }, { "Y", 25 }, { "G", 26 }, { "8", 27 }, { "B", 28 }, { "H", 29 }, { "U", 30 }, { "V", 31 },
  { "9", 32 }, { "I", 33 }, { "J", 34 }, { "0", 35 }, { "M", 36 }, { "K", 37 }, { "O", 38 }, { "N", 39 },
  { "PLUS", 40 }, { "P", 41 }, { "L", 42 }, { "MINUS", 43 }, { "PERIOD", 44 }, { "COLON", 45 }, { "AT", 46 }, { "COMMA", 47 },
  { "POUND", 48 }, { "ASTERISK", 49 }, { "SEMICOLON", 50 }, { "HOME", 51 }, { "RSHIFT", 52 }, { "EQUALS", 53 }, { "UP_ARROW", 54 }, { "SLASH", 55 },
  { "1", 56 }, { "LEFT_ARROW", 57 }, { "CTRL", 58 }, { "2", 59 }, { "SPACE", 60 }, { "CBM", 61 }, { "Q", 62 }, { "RUN_STOP", 63 } };

const int C64::keyIndex(const std::string& name) { auto it = KEYS.find(name); return it == KEYS.end() ? -1 : it->second; }

static bool readBin(const std::string& path, media::Bytes& out, size_t size) {
  FILE* f = fopen(path.c_str(), "rb");
  if (!f) return false;
  out.assign(size, 0);
  size_t n = fread(out.data(), 1, size, f);
  fclose(f);
  return n == size;
}
bool loadOpenRoms(const std::string& dir, Roms& out) {
  return readBin(dir + "open-basic.bin", out.basic, 0x2000) && readBin(dir + "open-kernal.bin", out.kernal, 0x2000) &&
         readBin(dir + "open-chargen.bin", out.chargen, 0x1000);
}

C64::C64(const Roms& r) : roms(r), cpu(this), vic(this), sid(CLOCK, 44100) {
  roms.basic.resize(0x2000, 0xFF); roms.kernal.resize(0x2000, 0xFF); roms.chargen.resize(0x1000, 0);
  basic = roms.basic.data(); kernal = roms.kernal.data(); charRom = roms.chargen.data();
  cia1.onIrq = [this](int l) { setIrq(1, l); };
  cia2.onIrq = [this](int l) { setNmi(1, l); };
  cia1.readPA = [this] { return cia1PA(); };
  cia1.readPB = [this] { return cia1PB(); };
  cia2.readPA = [this] { return cia2PA(); };
  cia2.onWritePort = [this] { cia2Changed(); };
  reset(true);
}

void C64::reset(bool hard) {
  if (hard) {
    for (int i = 0; i < 0x10000; i++) ram[i] = (i & 0x40) ? 0xFF : 0x00;   // power-on RAM pattern
    for (int j = 0; j < 0x400; j++) colorRam[j] = (j * 7) & 15;
  }
  ddr = 0x2F; port = 0x37;
  vic.reset();
  sid.reset();
  cia1.reset();
  cia2.reset();
  cpu.irq = 0;
  nmiSrc = 0; cpu.setNMI(0);
  vicBank = 0; vicCharRom = true;
  typeQueue.clear(); typeDelay = 0;
  trapLoad = 0;
  iec.atn = iec.clk = iec.data = 0;
  if (cart) cart->reset();
  updateMap();
  cpu.reset();
  if (drive) drive->reset();
  clk = 0; cycNow = 0; irqAt = 0; pollAt = -1;
  sid.clk = 0;
  if (drive) drive->syncBase(0);
}

// ---------------------------------------------------------------- memory map
void C64::updateMap() {
  int p = (port & ddr) | (~ddr & 0x17);
  int lo = p & 1, hi = p & 2, ch = p & 4;
  int exrom = cart ? cart->exrom : 1, game = cart ? cart->game : 1;
  for (int i = 0; i < 16; i++) { rmap[i] = ram; roff[i] = 0; io[i] = 0; }
  ultimax = !game && exrom;
  if (ultimax) {
    for (int i = 1; i < 8; i++) { rmap[i] = nullptr; io[i] = 2; }
    rmap[0x8] = rmap[0x9] = cart->roml; roff[0x8] = roff[0x9] = 0x8000;
    for (int i = 0xA; i < 0xD; i++) { rmap[i] = nullptr; io[i] = 2; }
    rmap[0xD] = nullptr; io[0xD] = 1;
    rmap[0xE] = rmap[0xF] = cart->romh; roff[0xE] = roff[0xF] = 0xE000;
    return;
  }
  if (!exrom && lo && hi) { rmap[0x8] = rmap[0x9] = cart->roml; roff[0x8] = roff[0x9] = 0x8000; }
  if (!exrom && !game && hi) { rmap[0xA] = rmap[0xB] = cart->romh; roff[0xA] = roff[0xB] = 0xA000; }
  else if (lo && hi && (game || exrom)) { rmap[0xA] = rmap[0xB] = basic; roff[0xA] = roff[0xB] = 0xA000; }
  if (hi) { rmap[0xE] = rmap[0xF] = kernal; roff[0xE] = roff[0xF] = 0xE000; }
  if (lo || hi) {
    if (ch) { rmap[0xD] = nullptr; io[0xD] = 1; }
    else { rmap[0xD] = charRom; roff[0xD] = 0xD000; }
  }
}

uint8_t C64::readRaw(uint16_t a) {
  if (a < 2) {
    if (a == 0) return (uint8_t)ddr;
    int inp = 0x17 | (tape && tape->playing ? 0 : 0x10);
    if (tape && tape->playing) inp &= ~0x10;
    return (uint8_t)(((port & ddr) | (inp & ~ddr)) & 0xFF);
  }
  int p = a >> 12;
  const uint8_t* arr = rmap[p];
  if (arr) return arr[a - roff[p]];
  if (io[p] == 2) return 0xFF;
  return (uint8_t)ioRead(a);
}

void C64::writeRaw(uint16_t a, uint8_t v) {
  if (a < 2) {
    if (a == 0) ddr = v; else port = v;
    ram[a] = v;     // the RAM below the port also gets the value (VIC can see it)
    updateMap();
    if (tape) tape->setMotor(!((port | ~ddr) & 0x20));
    return;
  }
  int p = a >> 12;
  if (io[p] == 1) { ioWrite(a, v); return; }
  if (io[p] == 2) return;
  ram[a] = v;
}

uint8_t C64::read(uint16_t a) {
  uint8_t v = readRaw(a);
  if (spy) spy->onRead(a);
  if (watching && dbg && (dbg->watch[a] & 1) && !(a >= dbg->fetchLo && a < dbg->fetchHi) && !dbg->hasHit) {
    dbg->hasHit = true; dbg->hit = Reason(); dbg->hit.kind = "load"; dbg->hit.addr = instrPc(); dbg->hit.mem = a; dbg->hit.value = v;
  }
  return v;
}
void C64::write(uint16_t a, uint8_t v) {
  if (spy) spy->onWrite(a);
  if (watching && dbg && (dbg->watch[a] & 2) && !dbg->hasHit) {
    dbg->hasHit = true; dbg->hit = Reason(); dbg->hit.kind = "store"; dbg->hit.addr = instrPc(); dbg->hit.mem = a; dbg->hit.value = v;
    dbg->hit.old = peek(a);
  }
  writeRaw(a, v);
}

// ---------------------------------------------------------------- I/O
int C64::ioRead(int a) {
  syncIO();
  if (ioReadHook && ((a >= 0xD400 && a < 0xD800) || a >= 0xDE00)) { int v = 0xFF; if (ioReadHook(a, v)) return v; }
  switch ((a >> 8) & 0x0F) {
    case 0x0: case 0x1: case 0x2: case 0x3: return vic.read(a);
    case 0x4: case 0x5: case 0x6: case 0x7: sid.clockTo(clk); return sid.read(a);
    case 0x8: case 0x9: case 0xA: case 0xB: return (colorRam[a & 0x3FF] & 0x0F) | 0xF0;
    case 0xC: return cia1.read(a);
    case 0xD: return cia2.read(a);
    case 0xE: return cart ? cart->readIO1(a) : 0xFF;
    case 0xF: return cart ? cart->readIO2(a) : 0xFF;
  }
  return 0xFF;
}

void C64::ioWrite(int a, int v) {
  syncIO();
  if (ioWriteHook && ((a >= 0xD400 && a < 0xD800) || a >= 0xDE00) && ioWriteHook(a, v)) return;
  switch ((a >> 8) & 0x0F) {
    case 0x0: case 0x1: case 0x2: case 0x3: vic.write(a, v); break;
    case 0x4: case 0x5: case 0x6: case 0x7: sid.clockTo(clk); sid.write(a, v); break;
    case 0x8: case 0x9: case 0xA: case 0xB: colorRam[a & 0x3FF] = v & 0x0F; break;
    case 0xC: cia1.write(a, v); break;
    case 0xD: cia2.write(a, v); break;
    case 0xE: if (cart) cart->writeIO1(a, v); break;
    case 0xF: if (cart) cart->writeIO2(a, v); break;
  }
}

void C64::setIrq(int bit, int level) {
  if (level && !cpu.irq) irqAt = cycNow;   // when the IRQ line went low
  if (level) cpu.irq |= bit; else cpu.irq &= ~bit;
}
void C64::setNmi(int bit, int level) {
  if (level) nmiSrc |= bit; else nmiSrc &= ~bit;
  cpu.setNMI(nmiSrc ? 1 : 0);
}

// CIA1 ports: keyboard matrix and joysticks
int C64::cia1PA() {
  int pbOut = (cia1.prb | ~cia1.ddrb) & 0xFF & ~joy[0];
  int v = 0xFF;
  for (int col = 0; col < 8; col++) if (cols[col] & ~pbOut & 0xFF) v &= ~(1 << col);
  return v & ~joy[1] & 0xFF;
}
int C64::cia1PB() {
  int paOut = (cia1.pra | ~cia1.ddra) & 0xFF & ~joy[1];
  int v = 0xFF;
  for (int col = 0; col < 8; col++) if (!(paOut & (1 << col))) v &= ~cols[col];
  return v & ~joy[0] & 0xFF;
}

// CIA2 port A: VIC bank and serial bus
void C64::cia2Changed() {
  int out = (cia2.pra | ~cia2.ddra) & 0xFF;
  vicBank = (3 - (out & 3)) << 14;
  vicCharRom = (vicBank & 0x4000) == 0;
  int atn = (out >> 3) & 1, ck = (out >> 4) & 1, data = (out >> 5) & 1;
  if (atn != iec.atn || ck != iec.clk || data != iec.data) {
    iec.atn = atn; iec.clk = ck; iec.data = data;
    if (drive) drive->busChanged();
  }
}
int C64::cia2PA() {
  int clkLow = iec.clk, dataLow = iec.data;
  if (drive) { int c, d; drive->busOut(c, d); clkLow |= c; dataLow |= d; }
  return 0x3F | (clkLow ? 0 : 0x40) | (dataLow ? 0 : 0x80);
}

// ---------------------------------------------------------------- scheduler
void C64::syncTo(int64_t t) {
  int64_t n = t - clk;
  if (n <= 0) return;
  for (int64_t i = 0; i < n; i++) {
    cycNow = clk + i;
    vic.cycle();
    cia1.tick();
    cia2.tick();
  }
  if (tape && tape->running) tape->advance((int)n, cia1);
  clk = t;
  cycNow = t;
  if (drive) drive->runTo(t);
}

bool C64::runFrame() {
  if (dbg) return runFrameDebug();
  int kernalTrap = trapLoad;
  vic.frameDone = false;
  while (!vic.frameDone) {
    if (vic.baNow()) { syncTo(clk + 1); continue; }
    if (kernalTrap && (cpu.pc == kernalTrap || cpu.pc == trapSave) && rmap[0xF] == kernal) {
      if (cpu.pc == kernalTrap ? handleLoadTrap() : handleSaveTrap()) continue;
    }
    instrStart = clk;
    // an IRQ that arrived after the poll of the last instruction waits one more instruction
    cpu.irqHold = cpu.irq != 0 && irqAt > pollAt;
    int n = cpu.step();
    pollAt = instrStart + n - 2;
    syncTo(instrStart + n);
  }
  endFrame();
  return true;
}

void C64::endFrame() {
  sid.clockTo(clk);
  cia1.todTick();
  cia2.todTick();
  frameTasks();
}

// ---------------------------------------------------------------- debugger
bool C64::runFrameDebug() {
  Debug* D = dbg.get();
  vic.frameDone = false;
  while (!vic.frameDone) {
    if (vic.baNow()) {
      syncTo(clk + 1);
      if (vic.raster != D->lastLine && lineCheck()) return false;
      continue;
    }
    int kernalTrap = trapLoad;
    if (kernalTrap && (cpu.pc == kernalTrap || cpu.pc == trapSave) && rmap[0xF] == kernal) {
      if (cpu.pc == kernalTrap ? handleLoadTrap() : handleSaveTrap()) continue;
    }
    instrStart = clk;
    cpu.irqHold = cpu.irq != 0 && irqAt > pollAt;
    bool nmi = cpu.nmiPending, intr = nmi || (cpu.irq != 0 && !cpu.pollI && !cpu.irqHold);
    int pc = cpu.pc, op = 0;
    if (!intr) {
      op = peek(pc);
      Reason r; r.addr = pc;
      if (pc == D->skip) D->skip = -1;
      else if (D->exec[pc]) { r.kind = "break"; return dbgStop(r); }
      else if (op == 0x00 && D->stopBrk) { r.kind = "brk"; return dbgStop(r); }
      if (pc == D->tempAt && cpu.s >= D->tempS) { r.kind = D->mode == "over" ? "step" : "cursor"; return dbgStop(r); }
      D->skip = -1;
      D->fetchLo = pc; D->fetchHi = pc + dis::LENGTHS[op];
    } else D->fetchLo = D->fetchHi = -1;
    Hist& h = D->hist[D->histPos];
    h.pc = pc; h.a = cpu.a; h.x = cpu.x; h.y = cpu.y; h.s = cpu.s; h.p = cpu.getP(false);
    h.kind = intr ? (nmi ? 2 : 1) : 0; h.clk = clk; h.line = vic.raster;
    D->histPos = (D->histPos + 1) % Debug::HIST; if (D->histCount < Debug::HIST) D->histCount++;
    bool wasJammed = cpu.jammed;
    Tracer* T = tracer;
    D->hasHit = false;
    if (T) T->before(cpu, intr, nmi, op);
    int n = cpu.step();
    pollAt = instrStart + n - 2;
    syncTo(instrStart + n);
    if (T) {
      T->after(cpu);
      if (dbg.get() != D) {                        // the tracer is done and took its state away
        if (vic.frameDone) { endFrame(); return true; }
        return runFrame();
      }
    }
    Reason why; bool stop = false;
    if (D->hasHit) { why = D->hit; stop = true; }
    else if (cpu.jammed && !wasJammed && D->stopJam) { why.kind = "jam"; why.addr = pc; stop = true; }
    else if (intr && nmi && D->stopNmi) { why.kind = "nmi"; why.addr = cpu.pc; stop = true; }
    else if (intr && !nmi && D->stopIrq) { why.kind = "irq"; why.addr = cpu.pc; stop = true; }
    else if (D->mode == "step") { why.kind = "step"; why.addr = cpu.pc; stop = true; }
    else if (D->mode == "out" && !intr && (op == 0x60 || op == 0x40) && cpu.s > D->outS) { why.kind = "out"; why.addr = cpu.pc; stop = true; }
    if (stop) {
      if (vic.frameDone) endFrame();
      return dbgStop(why);
    }
    if (vic.raster != D->lastLine && lineCheck()) {
      if (vic.frameDone) endFrame();
      return false;
    }
  }
  endFrame();
  if (D->mode == "frame") { Reason r; r.kind = "frame"; r.addr = cpu.pc; return dbgStop(r); }
  return true;
}

bool C64::lineCheck() {
  Debug* D = dbg.get();
  int line = vic.raster;
  D->lastLine = line;
  Reason r; r.line = line; r.addr = cpu.pc;
  if (D->mode == "line") { r.kind = "line"; dbgStop(r); return true; }
  if (D->raster[line]) { r.kind = "raster"; dbgStop(r); return true; }
  return false;
}

bool C64::dbgStop(const Reason& why) {
  Debug* D = dbg.get();
  D->reason = why; D->hasReason = true;
  D->mode = "run"; D->tempAt = -1; D->hasHit = false;
  sid.clockTo(clk);
  return false;
}

// Read memory as the CPU sees it, without side effects (no I/O register is touched)
int C64::peek(int a) {
  a &= 0xFFFF;
  if (a < 2) return readRaw((uint16_t)a);
  int p = a >> 12;
  const uint8_t* arr = rmap[p];
  if (arr) return arr[a - roff[p]];
  if (io[p] == 2) return 0xFF;
  switch ((a >> 8) & 0x0F) {
    case 0x0: case 0x1: case 0x2: case 0x3: {
      int r = a & 0x3F;
      if (r == 0x1E) return vic.sprSpr;
      if (r == 0x1F) return vic.sprBg;
      return vic.read(r);
    }
    case 0x4: case 0x5: case 0x6: case 0x7: return sid.read(a);
    case 0x8: case 0x9: case 0xA: case 0xB: return (colorRam[a & 0x3FF] & 0x0F) | 0xF0;
    case 0xC: return cia1.peek(a);
    case 0xD: return cia2.peek(a);
  }
  return 0xFF;
}

void C64::frameTasks() {
  // remember the KERNAL load routine once the vectors are initialised
  if (!trapLoad && ram[0x0331] >= 0xE0 && rmap[0xF] == kernal && vic.frame > 20) {
    trapLoad = ram[0x0330] | (ram[0x0331] << 8);
    trapSave = ram[0x0332] | (ram[0x0333] << 8);
  }
  // feed queued text into the keyboard buffer
  if (!typeQueue.empty() && vic.frame > 140) {
    if (typeDelay > 0) { typeDelay--; return; }
    TypeItem& item = typeQueue.front();
    if (item.ch < 0) {
      TypeItem it = item;
      typeQueue.pop_front();
      if (it.pause) typeDelay = it.pause;
      if (it.fn) it.fn();
      return;
    }
    if (ram[0xC6] == 0) {
      int n = 0;
      while (!typeQueue.empty() && typeQueue.front().ch >= 0 && n < 10) { ram[0x0277 + n++] = (uint8_t)typeQueue.front().ch; typeQueue.pop_front(); }
      ram[0xC6] = n;
    }
  }
}

void C64::type(const std::string& text, int pauseFrames) {
  if (pauseFrames) { TypeItem t; t.pause = pauseFrames; typeQueue.push_back(t); }
  for (unsigned char ch : text) {
    int c = ch;
    if (c == 10) c = 13;
    if (c >= 0x61 && c <= 0x7A) c -= 0x20;
    TypeItem t; t.ch = c; typeQueue.push_back(t);
  }
}
void C64::typeCall(std::function<void()> fn, int pauseFrames) {
  TypeItem t; t.pause = pauseFrames; t.fn = fn; typeQueue.push_back(t);
}

void C64::key(const std::string& name, bool down) {
  int k = keyIndex(name);
  if (k < 0) return;
  if (down) cols[k >> 3] |= 1 << (k & 7); else cols[k >> 3] &= ~(1 << (k & 7));
}

void C64::rts() {
  cpu.s = (cpu.s + 1) & 0xFF; int lo = ram[0x100 | cpu.s];
  cpu.s = (cpu.s + 1) & 0xFF; int hi = ram[0x100 | cpu.s];
  cpu.pc = (((hi << 8) | lo) + 1) & 0xFFFF;
  syncTo(clk + 200);
}

// ---------------------------------------------------------------- fast loader trap
bool C64::handleLoadTrap() {
  int dev = ram[0xBA], sa = ram[0xB9];
  media::Source* src = nullptr;
  if (dev == 1 && tape && tape->image) return tapeLoadTrap();
  if (dev >= 8 && dev <= 11 && disk && (!drive || drive->hle)) src = disk.get();
  else if (dev == 1 && tapeImage && !(tape && tape->image)) src = tapeImage.get();
  if (!src) return false;
  int len = ram[0xB7], ptr = ram[0xBB] | (ram[0xBC] << 8);
  media::Bytes name;
  for (int i = 0; i < len; i++) name.push_back(readRaw((uint16_t)((ptr + i) & 0xFFFF)));
  bool verify = cpu.a != 0;
  media::FileEntry* file = media::findFile(*src, name);
  ram[0x90] = 0;
  if (!file) {
    ram[0x90] = 0x42;
    cpu.a = 4; cpu.c = 1;         // FILE NOT FOUND
  } else {
    const media::Bytes& data = file->data;
    int start = (sa == 0 || file->isDirectory) ? (ram[0xC3] | (ram[0xC4] << 8)) : (data[0] | (data[1] << 8));
    if (file->isDirectory && sa != 0) start = data[0] | (data[1] << 8);
    int end = start;
    if (!verify) { for (size_t j = 2; j < data.size(); j++) { ram[end & 0xFFFF] = data[j]; end++; } }
    else end = start + (int)data.size() - 2;
    end &= 0xFFFF;
    ram[0xAE] = end & 0xFF; ram[0xAF] = end >> 8;
    ram[0x90] = 0x40;
    cpu.x = end & 0xFF; cpu.y = end >> 8; cpu.c = 0; cpu.a = 0;
    if (onLoad) onLoad(file, media::petsciiToText(file->name));
  }
  rts();
  return true;
}

// LOAD from a TAP image: the standard KERNAL blocks are decoded directly from the pulses (works with any
// KERNAL and takes no time); the tape is then positioned behind the program, so a turbo loader in it can
// go on reading in real time.
bool C64::tapeLoadTrap() {
  int len = ram[0xB7], ptr = ram[0xBB] | (ram[0xBC] << 8);
  media::Bytes name;
  for (int i = 0; i < len; i++) name.push_back(readRaw((uint16_t)((ptr + i) & 0xFFFF)));
  media::TapeFile f;
  bool ok = media::findTapeFile(*tape->image, (int)tape->pos, name, f);
  if (!ok && tape->pos > 0) ok = media::findTapeFile(*tape->image, 0, name, f);
  if (!ok) return false;
  int buf = ram[0xB2] | (ram[0xB3] << 8);
  if (buf < 0x0200 || buf > 0xFF00) buf = 0x033C;
  for (size_t h = 0; h < f.header.size() && h < 192; h++) ram[buf + h] = f.header[h];
  int sa = ram[0xB9];
  int start = (f.type == 3 || sa != 0) ? f.start : (ram[0xC3] | (ram[0xC4] << 8));
  int end = start;
  if (cpu.a == 0) for (uint8_t b : f.data) { ram[end & 0xFFFF] = b; end++; }
  else end += (int)f.data.size();
  end &= 0xFFFF;
  ram[0xAE] = end & 0xFF; ram[0xAF] = end >> 8;
  ram[0x90] = 0;
  cpu.x = end & 0xFF; cpu.y = end >> 8; cpu.c = 0; cpu.a = 0;
  const auto& P2 = tape->image->pulses;
  double el = 0;
  for (int k = 0; k < f.end && k < (int)P2.size(); k++) el += P2[k];
  tape->pos = std::min<size_t>(f.end, P2.size() - 1);
  tape->rem = tape->pos < P2.size() ? P2[tape->pos] : 0;
  tape->elapsed = el;
  tape->playing = true; tape->update();
  if (onLoad) onLoad(nullptr, media::petsciiToText(f.name));
  rts();
  return true;
}

// SAVE to the mounted disk image (fast loader mode only)
bool C64::handleSaveTrap() {
  int dev = ram[0xBA];
  media::Disk* d = dynamic_cast<media::Disk*>(disk.get());
  if (!(dev >= 8 && dev <= 11 && d && (!drive || drive->hle))) return false;
  int len = ram[0xB7], ptr = ram[0xBB] | (ram[0xBC] << 8);
  media::Bytes name;
  for (int i = 0; i < len; i++) name.push_back(readRaw((uint16_t)((ptr + i) & 0xFFFF)));
  int start = ram[0xC1] | (ram[0xC2] << 8), end = ram[0xAE] | (ram[0xAF] << 8);
  media::Bytes data = { (uint8_t)(start & 0xFF), (uint8_t)(start >> 8) };
  for (int a = start; a < end; a++) data.push_back(readRaw((uint16_t)(a & 0xFFFF)));
  bool ok = d->saveFile(name, data);
  ram[0x90] = ok ? 0 : 0x83;
  cpu.c = ok ? 0 : 1;
  if (!ok) cpu.a = 0x1C;
  if (ok && onSave) onSave();
  rts();
  return true;
}

C64::Range C64::injectPrg(const media::Bytes& data) {
  int start = data[0] | (data[1] << 8);
  for (size_t i = 2; i < data.size(); i++) ram[(start + i - 2) & 0xFFFF] = data[i];
  int end = (start + (int)data.size() - 2) & 0xFFFF;
  if (start == 0x0801) {
    ram[0x2D] = ram[0x2F] = ram[0x31] = end & 0xFF;
    ram[0x2E] = ram[0x30] = ram[0x32] = end >> 8;
    ram[0xAE] = end & 0xFF; ram[0xAF] = end >> 8;
  }
  return { start, end };
}

void C64::insertCart(std::shared_ptr<media::Crt> crt) {
  if (!crt) { cart.reset(); updateMap(); return; }
  auto c = std::make_unique<Cartridge>(crt, this);
  cart = std::move(c);
  updateMap();
}

void C64::enableDrive(const media::Bytes* dosRom) {
  std::shared_ptr<media::Disk> d;
  if (drive) d = drive->disk;
  drive = std::make_unique<Drive1541>(this, dosRom);
  drive->syncBase(clk);
  if (d) drive->insert(d);
}
void C64::disableDrive() { drive.reset(); }

// ---------------------------------------------------------------- snapshots (binary)
namespace {
struct W {
  std::vector<uint8_t> b;
  template <class T> void put(const T& v) { const uint8_t* p = (const uint8_t*)&v; b.insert(b.end(), p, p + sizeof(T)); }
  void raw(const void* p, size_t n) { const uint8_t* q = (const uint8_t*)p; b.insert(b.end(), q, q + n); }
};
struct R {
  const std::vector<uint8_t>& b; size_t p = 0; bool ok = true;
  explicit R(const std::vector<uint8_t>& x) : b(x) {}
  template <class T> void get(T& v) { if (p + sizeof(T) > b.size()) { ok = false; return; } memcpy(&v, b.data() + p, sizeof(T)); p += sizeof(T); }
  void raw(void* q, size_t n) { if (p + n > b.size()) { ok = false; return; } memcpy(q, b.data() + p, n); p += n; }
};
}

std::vector<uint8_t> C64::saveState() const {
  W w;
  w.raw("C64SNAP1", 8);
  w.raw(ram, sizeof ram); w.raw(colorRam, sizeof colorRam);
  w.put(ddr); w.put(port);
  w.put(cpu.saveState());
  VIC6569::State vs; vic.saveState(vs); w.put(vs);
  SID6581::State ss; sid.saveState(ss); w.put(ss);
  w.put(cia1.s); w.put(cia2.s);
  w.put(clk); w.put(nmiSrc); w.put(iec.atn); w.put(iec.clk); w.put(iec.data); w.put(trapLoad); w.put(trapSave);
  uint8_t hasCart = cart ? 1 : 0; w.put(hasCart);
  if (cart) { Cartridge::State cs; cart->saveState(cs); w.put(cs); }
  uint8_t hasDrive = drive ? 1 : 0; w.put(hasDrive);
  if (drive) {
    w.raw(drive->ram, sizeof drive->ram); w.put(drive->cpu.saveState()); w.put(drive->via1.s); w.put(drive->via2.s);
    w.put(drive->halfTrack); w.put(drive->bitPos); w.put(drive->phase); w.put(drive->motor); w.put(drive->zone); w.put(drive->clk); w.put(drive->base);
  }
  uint8_t hasTape = tape ? 1 : 0; w.put(hasTape);
  if (tape) { w.put(tape->pos); w.put(tape->rem); w.put(tape->playing); w.put(tape->motor); w.put(tape->elapsed); }
  return w.b;
}

bool C64::loadState(const std::vector<uint8_t>& s) {
  R r(s);
  char sig[8]; r.raw(sig, 8);
  if (!r.ok || memcmp(sig, "C64SNAP1", 8)) return false;
  r.raw(ram, sizeof ram); r.raw(colorRam, sizeof colorRam);
  r.get(ddr); r.get(port);
  CPU6502::State cs; r.get(cs);
  VIC6569::State vs; r.get(vs);
  SID6581::State ss; r.get(ss);
  CIA6526::State c1, c2; r.get(c1); r.get(c2);
  int64_t ck; r.get(ck);
  r.get(nmiSrc); r.get(iec.atn); r.get(iec.clk); r.get(iec.data); r.get(trapLoad); r.get(trapSave);
  if (!r.ok) return false;
  cpu.loadState(cs); vic.loadState(vs); sid.loadState(ss); cia1.s = c1; cia2.s = c2;
  clk = ck; cycNow = ck; irqAt = 0; pollAt = ck;
  uint8_t hasCart = 0; r.get(hasCart);
  if (hasCart) { Cartridge::State st; r.get(st); if (cart) cart->loadState(st); }
  uint8_t hasDrive = 0; r.get(hasDrive);
  if (hasDrive) {
    uint8_t dram[0x800] = {}; CPU6502::State dc = {}; VIA6522::State v1 = {}, v2 = {}; int ht = 36, ph = 0, zn = 0; long bp = 0; bool mo = false; double dclk = 0; int64_t db = 0;
    r.raw(dram, sizeof dram); r.get(dc); r.get(v1); r.get(v2); r.get(ht); r.get(bp); r.get(ph); r.get(mo); r.get(zn); r.get(dclk); r.get(db);
    if (drive && r.ok) {
      memcpy(drive->ram, dram, sizeof dram); drive->cpu.loadState(dc); drive->via1.s = v1; drive->via2.s = v2;
      drive->halfTrack = ht; drive->bitPos = bp; drive->phase = ph; drive->motor = mo; drive->zone = zn; drive->clk = dclk; drive->base = db;
    }
  }
  uint8_t hasTape = 0; r.get(hasTape);
  if (hasTape) {
    size_t pos = 0; double rem = 0, el = 0; bool pl = false, mo = false;
    r.get(pos); r.get(rem); r.get(pl); r.get(mo); r.get(el);
    if (tape && r.ok) { tape->pos = pos; tape->rem = rem; tape->playing = pl; tape->motor = mo; tape->elapsed = el; tape->update(); }
  }
  cpu.irq = (cia1.irqOut ? 1 : 0) | (vic.irqOut ? 2 : 0) | (cart && cart->irq ? 4 : 0);
  cia2Changed();
  updateMap();
  typeQueue.clear();
  return true;
}
