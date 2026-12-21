#include "cia.h"
#include <cstring>

void CIA6526::reset() {
  s.pra = 0; s.prb = 0; s.ddra = 0; s.ddrb = 0;
  s.ta = 0xFFFF; s.tb = 0xFFFF; s.latchA = 0xFFFF; s.latchB = 0xFFFF;
  s.cra = 0; s.crb = 0; s.delayA = 0; s.delayB = 0;
  s.icr = 0; s.mask = 0; s.irqOut = 0;
  s.sdr = 0; s.sdrBits = 0; s.sdrPending = false;
  // time of day (BCD): tenths, seconds, minutes, hours (12h, bit 7 = PM)
  s.tod[0] = 0; s.tod[1] = 0; s.tod[2] = 0; s.tod[3] = 1;
  memset(s.alarm, 0, sizeof s.alarm); memset(s.todLatch, 0, sizeof s.todLatch);
  s.hasLatch = false; s.todStopped = true; s.todDiv = 0; s.cntHigh = true;
}

void CIA6526::updateIrq() {
  int lvl = (s.icr & s.mask & 0x1F) ? 1 : 0;
  if (lvl != s.irqOut) { s.irqOut = lvl; onIrq(lvl); }
}

void CIA6526::underflowA() {
  setFlag(0x01);
  if (s.cra & 0x08) s.cra &= ~0x01;            // one-shot: stop
  s.ta = s.latchA;
  // serial port output: shift one bit every second underflow
  if ((s.cra & 0x40) && s.sdrPending) {
    if (++s.sdrBits >= 16) { s.sdrBits = 0; s.sdrPending = false; setFlag(0x08); }
  }
  int m = s.crb & 0x61;
  if (m == 0x41 || (m == 0x61 && s.cntHigh)) countB();
}

void CIA6526::countB() {
  if (s.delayB) return;
  if (s.tb == 0) {
    setFlag(0x02);
    if (s.crb & 0x08) s.crb &= ~0x01;
    s.tb = s.latchB;
  } else s.tb--;
}

void CIA6526::tick() {
  if (s.cra & 0x01) {
    if (s.delayA) s.delayA--;
    else if (!(s.cra & 0x20)) {
      if (s.ta == 0) underflowA(); else s.ta--;
    }
  }
  if (s.crb & 0x01) {
    if (s.delayB) s.delayB--;
    else if (!(s.crb & 0x60)) {
      if (s.tb == 0) {
        setFlag(0x02);
        if (s.crb & 0x08) s.crb &= ~0x01;
        s.tb = s.latchB;
      } else s.tb--;
    }
  }
}

static int bcdInc(int v) { v++; if ((v & 0x0F) > 9) v = (v & 0xF0) + 0x10; return v; }

// 50 Hz mains tick for the TOD clock
void CIA6526::todTick() {
  if (s.todStopped) return;
  int div = (s.cra & 0x80) ? 5 : 6;
  if (++s.todDiv < div) return;
  s.todDiv = 0;
  int* t = s.tod;
  t[0] = (t[0] + 1) & 0x0F;
  if (t[0] > 9) {
    t[0] = 0;
    t[1] = bcdInc(t[1]);
    if (t[1] > 0x59) {
      t[1] = 0;
      t[2] = bcdInc(t[2]);
      if (t[2] > 0x59) {
        t[2] = 0;
        int pm = t[3] & 0x80, h = t[3] & 0x1F;
        if (h == 0x11) { pm ^= 0x80; h = 0x12; }
        else if (h == 0x12) h = 0x01;
        else h = bcdInc(h);
        t[3] = pm | h;
      }
    }
  }
  if (t[0] == s.alarm[0] && t[1] == s.alarm[1] && t[2] == s.alarm[2] && t[3] == s.alarm[3]) setFlag(0x04);
}

int CIA6526::read(int r) {
  int v;
  const int* tl = s.hasLatch ? s.todLatch : s.tod;
  switch (r & 0x0F) {
    case 0x0: return (s.pra | ~s.ddra) & readPA() & 0xFF;
    case 0x1: return (s.prb | ~s.ddrb) & readPB() & 0xFF;
    case 0x2: return s.ddra;
    case 0x3: return s.ddrb;
    case 0x4: return s.ta & 0xFF;
    case 0x5: return s.ta >> 8;
    case 0x6: return s.tb & 0xFF;
    case 0x7: return s.tb >> 8;
    case 0x8: v = tl[0]; s.hasLatch = false; return v;
    case 0x9: return tl[1];
    case 0xA: return tl[2];
    case 0xB: memcpy(s.todLatch, s.tod, sizeof s.tod); s.hasLatch = true; return s.todLatch[3];
    case 0xC: return s.sdr;
    case 0xD:
      v = s.icr | (s.irqOut ? 0x80 : 0);
      s.icr = 0;
      updateIrq();
      return v;
    case 0xE: return s.cra & ~0x10;
    case 0xF: return s.crb & ~0x10;
  }
  return 0xFF;
}

// Read without side effects (debugger / snapshot)
int CIA6526::peek(int r) {
  r &= 0x0F;
  if (r == 0xD) return s.icr;
  if (r == 0x8 || r == 0xB) return s.tod[r == 0x8 ? 0 : 3];
  return read(r);
}

void CIA6526::write(int r, int v) {
  switch (r & 0x0F) {
    case 0x0: s.pra = v; onWritePort(); break;
    case 0x1: s.prb = v; onWritePort(); break;
    case 0x2: s.ddra = v; onWritePort(); break;
    case 0x3: s.ddrb = v; onWritePort(); break;
    case 0x4: s.latchA = (s.latchA & 0xFF00) | v; break;
    case 0x5:
      s.latchA = (s.latchA & 0x00FF) | (v << 8);
      if (!(s.cra & 0x01)) {
        s.ta = s.latchA;
        if (s.cra & 0x08) { s.cra |= 0x01; s.delayA = 2; }   // one-shot: start
      }
      break;
    case 0x6: s.latchB = (s.latchB & 0xFF00) | v; break;
    case 0x7:
      s.latchB = (s.latchB & 0x00FF) | (v << 8);
      if (!(s.crb & 0x01)) {
        s.tb = s.latchB;
        if (s.crb & 0x08) { s.crb |= 0x01; s.delayB = 2; }
      }
      break;
    case 0x8:
      v &= 0x0F;
      if (s.crb & 0x80) s.alarm[0] = v;
      else { s.tod[0] = v; s.todStopped = false; }
      break;
    case 0x9: v &= 0x7F; if (s.crb & 0x80) s.alarm[1] = v; else s.tod[1] = v; break;
    case 0xA: v &= 0x7F; if (s.crb & 0x80) s.alarm[2] = v; else s.tod[2] = v; break;
    case 0xB:
      v &= 0x9F;
      if (s.crb & 0x80) s.alarm[3] = v;
      else {
        if ((v & 0x1F) == 0x12) v ^= 0x80;        // hardware quirk: writing 12 flips AM/PM
        s.tod[3] = v; s.todStopped = true;
      }
      break;
    case 0xC:
      s.sdr = v;
      if (s.cra & 0x40) { s.sdrPending = true; s.sdrBits = 0; }
      break;
    case 0xD:
      if (v & 0x80) s.mask |= v & 0x1F; else s.mask &= ~v & 0x1F;
      updateIrq();
      break;
    case 0xE:
      if ((v & 0x01) && !(s.cra & 0x01)) s.delayA = 2;
      if (v & 0x10) s.ta = s.latchA;
      s.cra = v & ~0x10;
      break;
    case 0xF:
      if ((v & 0x01) && !(s.crb & 0x01)) s.delayB = 2;
      if (v & 0x10) s.tb = s.latchB;
      s.crb = v & ~0x10;
      break;
  }
}
