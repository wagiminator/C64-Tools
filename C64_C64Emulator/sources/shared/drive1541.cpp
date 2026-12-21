#include "drive1541.h"
#include "c64.h"
#include <cstring>
#include <cmath>
#include <algorithm>
#include <cstdio>
#include <cstdlib>

static const double DRIVE_CLOCK = 1000000;
static const double BIT_TIME[4] = { 4, 3.75, 3.5, 3.25 };   // cycles per bit for speed zones 0..3
static const int IDLE = 0xFF00;

// ------------------------------------------------------------------ 6522 VIA
void VIA6522::reset() {
  s.ora = 0; s.orb = 0; s.ddra = 0; s.ddrb = 0;
  s.t1 = 0xFFFF; s.t1latch = 0xFFFF; s.t1armed = false;
  s.t2 = 0xFFFF; s.t2latchLo = 0xFF; s.t2armed = false;
  s.sr = 0; s.acr = 0; s.pcr = 0; s.ifr = 0; s.ier = 0;
  s.ca1 = 0; s.irqOut = 0; s.pa = 0xFF;
}
void VIA6522::updateIrq() {
  int l = (s.ifr & s.ier & 0x7F) ? 1 : 0;
  if (l != s.irqOut) { s.irqOut = l; onIrq(l); }
}
void VIA6522::setCA1(int level) {
  level = level ? 1 : 0;
  if (level == s.ca1) return;
  int pos = s.pcr & 0x01;
  if ((pos && level) || (!pos && !level)) { s.ifr |= 0x02; updateIrq(); }
  s.ca1 = level;
}
void VIA6522::tick(int n) {
  s.t1 -= n;
  if (s.t1 < 0) {
    if (s.t1armed) {
      s.ifr |= 0x40; updateIrq();
      if (!(s.acr & 0x40)) s.t1armed = false;
    }
    if (s.acr & 0x40) { int per = s.t1latch + 2; while (s.t1 < 0) s.t1 += per; }
    else s.t1 += 0x10000;
  }
  if (!(s.acr & 0x20)) {
    s.t2 -= n;
    if (s.t2 < 0) {
      if (s.t2armed) { s.ifr |= 0x20; updateIrq(); s.t2armed = false; }
      s.t2 += 0x10000;
    }
  }
}
int VIA6522::read(int r) {
  switch (r & 0x0F) {
    case 0x0: s.ifr &= ~0x18; updateIrq(); return ((s.orb & s.ddrb) | (readPB() & ~s.ddrb)) & 0xFF;
    case 0x1: s.ifr &= ~0x03; updateIrq(); return ((s.ora & s.ddra) | (readPA() & ~s.ddra)) & 0xFF;
    case 0xF: return ((s.ora & s.ddra) | (readPA() & ~s.ddra)) & 0xFF;
    case 0x2: return s.ddrb;
    case 0x3: return s.ddra;
    case 0x4: s.ifr &= ~0x40; updateIrq(); return s.t1 & 0xFF;
    case 0x5: return (s.t1 >> 8) & 0xFF;
    case 0x6: return s.t1latch & 0xFF;
    case 0x7: return s.t1latch >> 8;
    case 0x8: s.ifr &= ~0x20; updateIrq(); return s.t2 & 0xFF;
    case 0x9: return (s.t2 >> 8) & 0xFF;
    case 0xA: return s.sr;
    case 0xB: return s.acr;
    case 0xC: return s.pcr;
    case 0xD: return s.ifr | (s.irqOut ? 0x80 : 0);
    case 0xE: return s.ier | 0x80;
  }
  return 0xFF;
}
void VIA6522::write(int r, int v) {
  switch (r & 0x0F) {
    case 0x0: s.orb = v; s.ifr &= ~0x18; updateIrq(); onWrite(); break;
    case 0x1: s.ifr &= ~0x03; updateIrq(); s.ora = v; onWrite(); break;
    case 0xF: s.ora = v; onWrite(); break;
    case 0x2: s.ddrb = v; onWrite(); break;
    case 0x3: s.ddra = v; onWrite(); break;
    case 0x4: case 0x6: s.t1latch = (s.t1latch & 0xFF00) | v; break;
    case 0x5:
      s.t1latch = (s.t1latch & 0x00FF) | (v << 8);
      s.t1 = s.t1latch + 1; s.t1armed = true;
      s.ifr &= ~0x40; updateIrq();
      break;
    case 0x7: s.t1latch = (s.t1latch & 0x00FF) | (v << 8); s.ifr &= ~0x40; updateIrq(); break;
    case 0x8: s.t2latchLo = v; break;
    case 0x9:
      s.t2 = (s.t2latchLo | (v << 8)) + 1; s.t2armed = true;
      s.ifr &= ~0x20; updateIrq();
      break;
    case 0xA: s.sr = v; break;
    case 0xB: s.acr = v; break;
    case 0xC: s.pcr = v; onWrite(); break;
    case 0xD: s.ifr &= ~v & 0x7F; updateIrq(); break;
    case 0xE:
      if (v & 0x80) s.ier |= v & 0x7F; else s.ier &= ~v & 0x7F;
      updateIrq();
      break;
  }
}

// ------------------------------------------------------------------ drive
static media::Bytes stubRom() {
  media::Bytes r(0x4000, 0xEA);
  r[0x3F00] = 0x4C; r[0x3F01] = 0x00; r[0x3F02] = 0xFF;   // $FF00: JMP $FF00 (idle loop)
  r[0x3F10] = 0x40;                                       // $FF10: RTI
  const uint8_t vec[6] = { 0x10, 0xFF, 0x00, 0xFF, 0x10, 0xFF };
  memcpy(r.data() + 0x3FFA, vec, 6);
  return r;
}

Drive1541::Drive1541(C64* c, const media::Bytes* romData) : c64(c), hle(!romData), cpu(this) {
  rom = romData ? *romData : stubRom();
  rom.resize(0x4000, 0xFF);
  via1.onIrq = [this](int l) { if (l) cpu.irq |= 1; else cpu.irq &= ~1; };
  via2.onIrq = [this](int l) { if (l) cpu.irq |= 2; else cpu.irq &= ~2; };
  via1.readPB = [this] { return via1PB(); };
  via2.readPB = [this] { return via2PB(); };
  via2.readPA = [this] { return readLatch; };
  via2.onWrite = [this] { via2Changed(); };
  ratio = DRIVE_CLOCK / C64::CLOCK;
  reset();
}

void Drive1541::reset() {
  memset(ram, 0, sizeof ram);
  via1.reset(); via2.reset();
  cpu.irq = 0;
  cpu.reset();
  halfTrack = 36;
  bitPos = 0; bitAcc = 0;
  shift = 0; ones = 0; bitCount = 0; readLatch = 0;
  sync = false; motor = false; led = false;
  phase = 0; writeMode = false; soe = true; clk = 0;
  if (hle) {
    // what the DOS would have set up
    via1.s.ddrb = 0x1A; via1.s.orb = 0x00;
    via2.s.ddrb = 0x6F; via2.s.orb = 0x00;
    via2.s.pcr = 0xEE;
    via2Changed();
    hleReset();
  }
}

uint8_t Drive1541::read(uint16_t a) {
  if (a < 0x1800) return ram[a & 0x7FF];
  if (a < 0x1C00) return (uint8_t)via1.read(a);
  if (a < 0x2000) return (uint8_t)via2.read(a);
  if (a >= 0x8000) return rom[a & 0x3FFF];
  return (uint8_t)(a >> 8);
}
void Drive1541::write(uint16_t a, uint8_t v) {
  if (a < 0x1800) ram[a & 0x7FF] = v;
  else if (a < 0x1C00) via1.write(a, v);
  else if (a < 0x2000) via2.write(a, v);
}

// ---- serial bus
void Drive1541::busOut(int& clkLow, int& dataLow) {
  if (hle && idle()) { clkLow = oClk; dataLow = oData; return; }
  int out = (via1.s.orb | ~via1.s.ddrb) & 0xFF;
  int atna = (out >> 4) & 1;
  clkLow = (out >> 3) & 1;
  dataLow = ((out >> 1) & 1) | (atna ^ c64->iec.atn);
}
void Drive1541::busChanged() { via1.setCA1(c64->iec.atn); }
int Drive1541::via1PB() {
  int oc, od;
  busOut(oc, od);
  int dataLow = c64->iec.data | od, clkLow = c64->iec.clk | oc;
  // bit 0 DATA in, bit 2 CLK in, bit 7 ATN in (1 = line low); device 8: bits 5/6 = 0
  return (dataLow ? 0x01 : 0) | (clkLow ? 0x04 : 0) | (c64->iec.atn ? 0x80 : 0) | 0x1A;
}

// ---- disk controller (VIA2)
int Drive1541::via2PB() {
  int wp = disk && disk->writeProtect ? 0 : 0x10;
  return (sync ? 0 : 0x80) | wp | 0x6F;
}
void Drive1541::via2Changed() {
  int out = (via2.s.orb | ~via2.s.ddrb) & 0xFF;
  int ph = out & 3;
  if (ph != phase) {
    int old = halfTrack;
    if (ph == ((phase + 1) & 3) && halfTrack < 83) halfTrack++;
    else if (ph == ((phase - 1) & 3) && halfTrack > 2) halfTrack--;
    phase = ph;
    if (old != halfTrack) trackChanged(old);
  }
  motor = (out & 0x04) != 0;
  bool l = (out & 0x08) != 0;
  if (l != led) { led = l; if (onLed) onLed(l); }
  zone = (out >> 5) & 3;
  int pcr = via2.s.pcr;
  soe = (pcr & 0x0E) != 0x0C;
  writeMode = (pcr & 0xE0) == 0xC0;
}
void Drive1541::trackChanged(int old) {
  media::Bytes *a = track(old), *b = track(halfTrack);
  if (a && b && !a->empty()) bitPos = (long)std::floor(bitPos * (double)b->size() / a->size()) % (long)(b->size() * 8);
  else bitPos = 0;
}
media::Bytes* Drive1541::track(int ht) {
  if (!disk || ht < 0 || ht >= 86 || !disk->hasGcr[ht]) return nullptr;
  return &disk->gcr[ht];
}

void Drive1541::bit(media::Bytes& tr) {
  long len = (long)tr.size() * 8;
  long pos = bitPos;
  if (pos >= len) pos = 0;
  if (writeMode) {
    if (++bitCount >= 8) {
      bitCount = 0;
      int byte = (via2.s.ora | ~via2.s.ddra) & 0xFF;
      size_t bi = (pos >> 3) % tr.size();
      if (!disk->writeProtect) { tr[bi] = (uint8_t)byte; disk->dirty = true; }
      byteReady();
    }
    sync = false;
  } else {
    int b = (tr[pos >> 3] >> (7 - (pos & 7))) & 1;
    shift = ((shift << 1) | b) & 0x3FF;
    if (b) ones++; else ones = 0;
    if (ones >= 10) {
      sync = true;
      bitCount = 0;
    } else {
      if (sync && !b) { sync = false; bitCount = 0; }
      if (++bitCount >= 8) {
        bitCount = 0;
        readLatch = shift & 0xFF;
        byteReady();
      }
    }
  }
  pos++;
  if (pos >= len) pos = 0;
  bitPos = pos;
}
void Drive1541::byteReady() {
  if (soe) cpu.v = 1;
  via2.setCA1(0); via2.setCA1(1);
}

void Drive1541::runTo(int64_t c64clk) {
  double target = (double)(c64clk - base) * ratio;
  if (hle) {
    if (idle()) { hleBus(c64clk); clk = target; return; }
    hleRunning = true;
  }
  while (clk < target) {
    if (hle) {
      if (idle()) { codeDone(c64clk); clk = target; return; }
      checkJobs();
    }
    int n = cpu.step();
    clk += n;
    via1.tick(n); via2.tick(n);
    if (motor) {
      media::Bytes* tr = track(halfTrack);
      if (tr && !tr->empty()) {
        bitAcc += n;
        double bt = BIT_TIME[zone & 3];
        while (bitAcc >= bt) { bitAcc -= bt; bit(*tr); }
      } else sync = false;
    }
  }
}

// ================================================================== virtual drive
static media::Bytes str(const std::string& s) { return media::Bytes(s.begin(), s.end()); }

void Drive1541::hleReset() {
  oClk = 0; oData = 0;
  st = "idle"; atnSeen = false;
  listening = false; talking = false; sa = 0; saCmd = 0;
  chan.clear(); cmd.clear(); openName.clear(); hasOpenName = false;
  status = str("73,CBM DOS V2.6 1541,00,00\r");
  hasStatusBytes = false;
  pendingExec = -1;
  for (auto& j : jobT) j = 0;
  hleRunning = false; jobsDone = 0; headTrack = 18;
}

void Drive1541::setStatus(int code, const std::string& text, int tt, int ss) {
  char b[80];
  snprintf(b, sizeof b, "%02d,%s,%02d,%02d\r", code, text.c_str(), tt, ss);
  status = str(b);
  hasStatusBytes = false;
}

void Drive1541::codeDone(int64_t now) {
  hleRunning = false;
  oClk = 0; oData = 0;
  st = c64->iec.atn ? "atn" : "idle";
  if (led && onLed) { led = false; onLed(false); }
  hleBus(now);
}

void Drive1541::execute(int addr) {
  cpu.s = 0xFF;
  int r = IDLE - 1;
  write((uint16_t)(0x100 | cpu.s), (uint8_t)(r >> 8)); cpu.s = (cpu.s - 1) & 0xFF;
  write((uint16_t)(0x100 | cpu.s), (uint8_t)(r & 0xFF)); cpu.s = (cpu.s - 1) & 0xFF;
  cpu.pc = addr & 0xFFFF;
  cpu.i = 0;
  oClk = 0; oData = 0;
  st = "idle";
  hleRunning = true;
  jobsDone = 0;
}

static int errJob(int e) {
  switch (e) { case 20: return 2; case 21: return 3; case 22: return 4; case 23: return 5; case 27: return 9; case 29: return 11; }
  return 0;
}

void Drive1541::checkJobs() {
  for (int n = 0; n < 6; n++) {
    int j = ram[n];
    if (!(j & 0x80)) { jobT[n] = 0; continue; }
    if (!jobT[n]) {
      // realistic duration: half a revolution on average, more for the first job and head steps
      int tt = ram[6 + 2 * n]; double dt = jobsDone ? 20000 : 100000;
      if (tt && headTrack) dt += std::abs(tt - headTrack) * 12000;
      jobT[n] = clk + dt;
      if (onLed && !led) { led = true; onLed(true); }
      continue;
    }
    if (clk < jobT[n]) continue;
    jobT[n] = 0;
    ram[n] = (uint8_t)doJob(n, j & 0xF0);
    jobsDone++;
    if (ram[6 + 2 * n]) { headTrack = ram[6 + 2 * n]; halfTrack = headTrack * 2; }
  }
}

int Drive1541::doJob(int n, int job) {
  if (!disk || disk->sectors.empty()) return 0x0F;          // drive not ready
  int tt = ram[6 + 2 * n], ss = ram[7 + 2 * n], buf = 0x300 + 0x100 * n;
  if (job == 0xB0 || job == 0xC0) return 1;                 // seek, bump
  uint8_t* sec = disk->sector(tt, ss);
  if (!sec) return 2;                                        // header block not found
  if (!disk->errors.empty()) {
    size_t idx = disk->offset(tt, ss) >> 8;
    int e = idx < disk->errors.size() ? disk->errors[idx] : 1;
    if (errJob(e) && job != 0x90) return errJob(e);
  }
  if (job == 0x80 || job == 0xA0) {
    if (buf + 256 <= 0x800) memcpy(ram + buf, sec, 256);
    return 1;
  }
  if (job == 0x90) {
    if (disk->writeProtect) return 8;
    if (buf + 256 <= 0x800) memcpy(sec, ram + buf, 256);
    disk->dirty = true; disk->readFiles(); disk->gcrStale = true;
    return 1;
  }
  return 1;                                                   // execute jobs are not supported
}

// ---- serial bus protocol (times in C64 cycles)
void Drive1541::hleBus(int64_t now) {
  auto& iec = c64->iec;
  if (iec.atn && !atnSeen) {
    atnSeen = true;
    oData = 1; oClk = 0;
    underAtn = true;
    st = "rAtn";
  } else if (!iec.atn && atnSeen) {
    atnSeen = false;
    underAtn = false;
    atnDone(now);
  }
  for (int guard = 0; guard < 4; guard++) {
    std::string before = st;
    step(now);
    if (st == before) break;
  }
}

void Drive1541::step(int64_t now) {
  auto& iec = c64->iec;
  const std::string& s = st;
  // -------- listener
  if (s == "rAtn") { if (iec.clk) st = "rReady"; }
  else if (s == "rReady") { if (!iec.clk) { oData = 0; t = now; eoiFlag = false; st = "rWait"; } }
  else if (s == "rWait") {
    if (iec.clk) { bits = 0; byteV = 0; st = "rBitHi"; }
    else if (!eoiFlag && now - t > 200) { oData = 1; t = now; st = "rEoi"; }
  }
  else if (s == "rEoi") { if (now - t >= 60) { oData = 0; eoiFlag = true; st = "rWait"; } }
  else if (s == "rBitHi") {
    if (!iec.clk) {
      if (!iec.data) byteV |= 1 << bits;
      bits++;
      st = "rBitLo";
    }
  }
  else if (s == "rBitLo") {
    if (iec.clk) {
      if (bits >= 8) {
        oData = 1;                  // frame handshake
        st = "rReady";
        received(byteV, eoiFlag, underAtn);
      } else st = "rBitHi";
    }
  }
  // -------- talker
  else if (s == "tTurn") { if (!iec.clk) { oClk = 1; oData = 0; t = now; st = "tNext"; } }
  else if (s == "tNext") {
    if (now - t < 80) return;
    if (!nextByte(curV, curEoi)) { oClk = 0; oData = 0; st = "idle"; return; }
    oClk = 0; st = "tWaitL";
  }
  else if (s == "tWaitL") { if (!iec.data) { t = now; st = curEoi ? "tEoi1" : "tSend"; } }
  else if (s == "tEoi1") { if (iec.data) st = "tEoi2"; }
  else if (s == "tEoi2") { if (!iec.data) { t = now; st = "tSend"; } }
  else if (s == "tSend") {
    if (now - t < 20) return;
    oClk = 1; bitIdx = 0; t = now; st = "tBitSet";
  }
  else if (s == "tBitSet") {
    // CLK low phase and bit high phase are ~80 cycles each, long enough to survive a bad line on the C64;
    // the first bit comes later, as some KERNALs check that DATA is free again after their own release
    if (now - t < (bitIdx ? 40 : 70)) return;
    oData = (curV >> bitIdx) & 1 ? 0 : 1;
    t = now; st = "tBitHi";
  }
  else if (s == "tBitHi") { if (now - t < 40) return; oClk = 0; t = now; st = "tBitLo"; }
  else if (s == "tBitLo") {
    if (now - t < 80) return;
    oClk = 1; t = now;
    if (++bitIdx < 8) st = "tBitSet";
    else { oData = 0; st = "tAck"; }
  }
  else if (s == "tAck") {
    if (iec.data) { t = now; st = curEoi ? "tDone" : "tNext"; byteSent(); }
    else if (now - t > 1000) { oClk = 0; oData = 0; st = "idle"; }
  }
  else if (s == "tDone") { if (now - t > 60) { oClk = 0; st = "idle"; } }
}

void Drive1541::atnDone(int64_t) {
  if (pendingExec >= 0) { int a = pendingExec; pendingExec = -1; oData = 0; execute(a); return; }
  if (listening) { oData = 1; st = "rReady"; }
  else if (talking) { st = "tTurn"; }
  else { oData = 0; oClk = 0; st = "idle"; }
}

void Drive1541::received(int b, bool eoi, bool atn) {
  if (atn) {
    int c = b & 0xE0, s = b & 0x0F, hi = b & 0xF0;
    if (b == 0x3F) { if (listening) unlisten(); listening = false; }
    else if (b == 0x5F) { talking = false; }
    else if (c == 0x20) { listening = (b & 0x1F) == 8; talking = false; }
    else if (c == 0x40) { talking = (b & 0x1F) == 8; listening = false; }
    else if (hi == 0x60) { sa = s; saCmd = 0x60; }
    else if (hi == 0xE0) { if (listening) closeChannel(s); saCmd = 0xE0; }
    else if (hi == 0xF0) { sa = s; saCmd = 0xF0; openName.clear(); hasOpenName = true; }
    return;
  }
  if (!listening) return;
  if (saCmd == 0xF0) openName.push_back((uint8_t)b);
  else if (sa == 15) { cmd.push_back((uint8_t)b); if (eoi) { command(cmd); cmd.clear(); } }
  else {
    auto it = chan.find(sa);
    if (it == chan.end()) { Chan c; c.isWrite = true; c.name = { 0x40 }; it = chan.emplace(sa, c).first; }
    if (it->second.isWrite) it->second.write.push_back((uint8_t)b);
  }
}

void Drive1541::unlisten() {
  if (saCmd == 0xF0 && hasOpenName) {
    if (sa == 15) { if (!openName.empty()) command(openName); }
    else openChannel(sa, openName);
    openName.clear(); hasOpenName = false; saCmd = 0;
  } else if (sa == 15 && !cmd.empty()) { command(cmd); cmd.clear(); }
}

void Drive1541::openChannel(int s, const media::Bytes& nameBytes) {
  media::Bytes name = nameBytes;
  bool wr = s == 1;
  auto comma = std::find(name.begin(), name.end(), 0x2C);
  if (comma != name.end()) {
    std::string rest(comma, name.end());
    if (rest.find(",W") != std::string::npos) wr = true;
    name.erase(comma, name.end());
  }
  Chan c;
  if (wr) { c.isWrite = true; c.name = name; chan[s] = c; setStatus(0, " OK"); return; }
  if (!disk) { chan[s] = c; setStatus(74, "DRIVE NOT READY"); return; }
  media::FileEntry* f = media::findFile(*disk, name);
  if (!f) { chan[s] = c; setStatus(62, "FILE NOT FOUND"); return; }
  c.data = f->data;
  chan[s] = c;
  setStatus(0, " OK");
}

void Drive1541::closeChannel(int s) {
  auto it = chan.find(s);
  if (it == chan.end()) return;
  Chan c = it->second;
  chan.erase(it);
  if (!c.isWrite || c.write.empty() || !disk) return;
  bool ok = disk->saveFile(c.name, c.write);
  if (ok) { disk->gcrStale = false; setStatus(0, " OK"); } else setStatus(72, "DISK FULL");
}

bool Drive1541::nextByte(int& v, bool& eoi) {
  if (sa == 15) {
    if (!hasStatusBytes) { statusBytes = status; hasStatusBytes = true; statusPos = 0; }
    if (statusPos >= statusBytes.size()) return false;
    v = statusBytes[statusPos]; eoi = statusPos == statusBytes.size() - 1;
    return true;
  }
  auto it = chan.find(sa);
  if (it == chan.end() || it->second.isWrite || it->second.pos >= it->second.data.size()) return false;
  v = it->second.data[it->second.pos]; eoi = it->second.pos == it->second.data.size() - 1;
  return true;
}
void Drive1541::byteSent() {
  if (sa == 15) {
    if (++statusPos >= statusBytes.size()) { status = str("00, OK,00,00\r"); hasStatusBytes = false; }
    return;
  }
  auto it = chan.find(sa);
  if (it != chan.end()) it->second.pos++;
}

void Drive1541::command(const media::Bytes& bytes) {
  media::Bytes b = bytes;
  while (!b.empty() && b.back() == 13) b.pop_back();
  if (b.empty()) return;
  std::string txt(b.begin(), b.begin() + std::min<size_t>(3, b.size()));
  auto at = [&](size_t i) -> int { return i < b.size() ? b[i] : 0; };
  if (txt == "M-W") {
    int a = at(3) | (at(4) << 8), n = at(5);
    for (int i = 0; i < n && 6 + (size_t)i < b.size(); i++) write((uint16_t)((a + i) & 0xFFFF), b[6 + i]);
    setStatus(0, " OK"); return;
  }
  if (txt == "M-R") {
    int ar = at(3) | (at(4) << 8), nr = b.size() > 5 ? (at(5) ? at(5) : 256) : 1;
    media::Bytes out;
    for (int k = 0; k < nr; k++) out.push_back(read((uint16_t)((ar + k) & 0xFFFF)));
    status = out; hasStatusBytes = false; return;
  }
  if (txt == "M-E") { pendingExec = at(3) | (at(4) << 8); return; }
  if (b[0] == 0x55) {
    int u = at(1);
    if (u >= 0x33 && u <= 0x38) { pendingExec = 0x500 + (u - 0x33) * 3; return; }
    if (u >= 0x43 && u <= 0x48) { pendingExec = 0x500 + (u - 0x43) * 3; return; }
    if (u == 0x49 || u == 0x4A || u == 0x3A || u == 0x3B) { setStatus(73, "CBM DOS V2.6 1541"); return; }
  }
  if (b[0] == 0x49 || b[0] == 0x56) { setStatus(0, " OK"); return; }
  setStatus(31, "SYNTAX ERROR");
}
