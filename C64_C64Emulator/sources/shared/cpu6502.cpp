#include "cpu6502.h"
#include <cstdlib>

const uint8_t CPU6502::CYC[256] = {
  7,6,2,8,3,3,5,5,3,2,2,2,4,4,6,6, 2,5,2,8,4,4,6,6,2,4,2,7,4,4,7,7,
  6,6,2,8,3,3,5,5,4,2,2,2,4,4,6,6, 2,5,2,8,4,4,6,6,2,4,2,7,4,4,7,7,
  6,6,2,8,3,3,5,5,3,2,2,2,3,4,6,6, 2,5,2,8,4,4,6,6,2,4,2,7,4,4,7,7,
  6,6,2,8,3,3,5,5,4,2,2,2,5,4,6,6, 2,5,2,8,4,4,6,6,2,4,2,7,4,4,7,7,
  2,6,2,6,3,3,3,3,2,2,2,2,4,4,4,4, 2,6,2,6,4,4,4,4,2,5,2,5,5,5,5,5,
  2,6,2,6,3,3,3,3,2,2,2,2,4,4,4,4, 2,5,2,5,4,4,4,4,2,4,2,4,4,4,4,4,
  2,6,2,8,3,3,5,5,2,2,2,2,4,4,6,6, 2,5,2,8,4,4,6,6,2,4,2,7,4,4,7,7,
  2,6,2,8,3,3,5,5,2,2,2,2,4,4,6,6, 2,5,2,8,4,4,6,6,2,4,2,7,4,4,7,7
};

void CPU6502::reset() {
  s = (s - 3) & 0xFF;
  i = 1;
  jammed = false;
  nmiPending = false;
  pollI = 1;
  pc = rd(0xFFFC) | (rd(0xFFFD) << 8);
}

void CPU6502::interrupt(int vector, bool brk) {
  push(pc >> 8);
  push(pc & 0xFF);
  push(getP(brk));
  i = 1;
  pc = rd(vector) | (rd(vector + 1) << 8);
}

int CPU6502::abs() {
  int lo = rd(pc), hi = rd(pc + 1);
  pc = (pc + 2) & 0xFFFF;
  return lo | (hi << 8);
}
int CPU6502::absI(int r, int penalty) {
  int base = abs(), ea = (base + r) & 0xFFFF;
  if (penalty && ((base ^ ea) & 0xFF00)) extra = 1;
  return ea;
}
int CPU6502::izx() {
  int p = (imm() + x) & 0xFF;
  return rd(p) | (rd((p + 1) & 0xFF) << 8);
}
int CPU6502::izy(int penalty) {
  int p = imm();
  int base = rd(p) | (rd((p + 1) & 0xFF) << 8);
  int ea = (base + y) & 0xFFFF;
  if (penalty && ((base ^ ea) & 0xFF00)) extra = 1;
  return ea;
}

void CPU6502::adc(int vv) {
  int A = a, C = c ? 1 : 0;
  if (d) {
    int lo = (A & 0x0F) + (vv & 0x0F) + C;
    int hi = (A >> 4) + (vv >> 4);
    if (lo > 9) lo += 6;
    if (lo > 0x0F) hi++;
    z = ((A + vv + C) & 0xFF) == 0 ? 1 : 0;
    n = hi & 0x08;
    v = ((((hi << 4) ^ A) & 0x80) && !((A ^ vv) & 0x80)) ? 1 : 0;
    if (hi > 9) hi += 6;
    c = hi > 0x0F ? 1 : 0;
    a = ((hi << 4) | (lo & 0x0F)) & 0xFF;
  } else {
    int t = A + vv + C;
    v = (~(A ^ vv) & (A ^ t) & 0x80) ? 1 : 0;
    c = t > 0xFF ? 1 : 0;
    a = nz(t & 0xFF);
  }
}
void CPU6502::sbc(int vv) {
  int A = a, b = c ? 0 : 1;
  int t = A - vv - b;
  v = ((A ^ vv) & (A ^ t) & 0x80) ? 1 : 0;
  c = t >= 0 ? 1 : 0;
  nz(t & 0xFF);
  if (d) {
    int lo = (A & 0x0F) - (vv & 0x0F) - b;
    int hi = (A >> 4) - (vv >> 4);
    if (lo & 0x10) { lo -= 6; hi--; }
    if (hi & 0x10) hi -= 6;
    a = ((hi << 4) | (lo & 0x0F)) & 0xFF;
  } else {
    a = t & 0xFF;
  }
}
void CPU6502::branch(bool cond) {
  int off = rd(pc);
  pc = (pc + 1) & 0xFFFF;
  if (cond) {
    int t = (pc + (off < 0x80 ? off : off - 256)) & 0xFFFF;
    extra = ((t ^ pc) & 0xFF00) ? 2 : 1;
    pc = t;
  }
}
void CPU6502::shx(int base, int idx, int val) {
  int ea = (base + idx) & 0xFFFF, hi = (base >> 8) + 1;
  int vv = val & hi;
  if ((base ^ ea) & 0xFF00) ea = (ea & 0xFF) | (vv << 8);
  wr(ea, vv & 0xFF);
}

int CPU6502::step() {
  if (nmiPending) {
    nmiPending = false;
    interrupt(0xFFFA, false);
    return 7;
  }
  // the 6502 polls IRQ in the second-to-last cycle of an instruction: an IRQ that comes later, or the
  // I flag changed by CLI/SEI/PLP in their last cycle, only counts one instruction later
  if (irq && !pollI && !irqHold) {
    interrupt(0xFFFE, false);
    pollI = 1;
    return 7;
  }
  int iBefore = i;
  if (jammed) return 2;
  int o = rd(pc);
  op = o;
  cyc = CYC[o];
  extra = 0;
  pc = (pc + 1) & 0xFFFF;
  int t, vv;
  auto ASL = [this](int q) { return asl(q); };
  auto LSR = [this](int q) { return lsr(q); };
  auto ROL = [this](int q) { return rol(q); };
  auto ROR = [this](int q) { return ror(q); };
  auto INC = [this](int q) { return inc(q); };
  auto DEC = [this](int q) { return dec(q); };
  auto plainInc = [](int q) { return (q + 1) & 0xFF; };
  auto plainDec = [](int q) { return (q - 1) & 0xFF; };
  auto slo = [&](int ea) { int r = rmw(ea, ASL); a = nz(a | r); };
  auto rla = [&](int ea) { int r = rmw(ea, ROL); a = nz(a & r); };
  auto sre = [&](int ea) { int r = rmw(ea, LSR); a = nz(a ^ r); };
  auto rra = [&](int ea) { int r = rmw(ea, ROR); adc(r); };
  auto dcp = [&](int ea) { int r = rmw(ea, plainDec); cmp(a, r); };
  auto isc = [&](int ea) { int r = rmw(ea, plainInc); sbc(r); };
  switch (o) {
    // ORA
    case 0x09: a = nz(a | imm()); break;
    case 0x05: a = nz(a | rd(zp())); break;
    case 0x15: a = nz(a | rd(zpx())); break;
    case 0x0D: a = nz(a | rd(abs())); break;
    case 0x1D: a = nz(a | rd(absI(x, 1))); break;
    case 0x19: a = nz(a | rd(absI(y, 1))); break;
    case 0x01: a = nz(a | rd(izx())); break;
    case 0x11: a = nz(a | rd(izy(1))); break;
    // AND
    case 0x29: a = nz(a & imm()); break;
    case 0x25: a = nz(a & rd(zp())); break;
    case 0x35: a = nz(a & rd(zpx())); break;
    case 0x2D: a = nz(a & rd(abs())); break;
    case 0x3D: a = nz(a & rd(absI(x, 1))); break;
    case 0x39: a = nz(a & rd(absI(y, 1))); break;
    case 0x21: a = nz(a & rd(izx())); break;
    case 0x31: a = nz(a & rd(izy(1))); break;
    // EOR
    case 0x49: a = nz(a ^ imm()); break;
    case 0x45: a = nz(a ^ rd(zp())); break;
    case 0x55: a = nz(a ^ rd(zpx())); break;
    case 0x4D: a = nz(a ^ rd(abs())); break;
    case 0x5D: a = nz(a ^ rd(absI(x, 1))); break;
    case 0x59: a = nz(a ^ rd(absI(y, 1))); break;
    case 0x41: a = nz(a ^ rd(izx())); break;
    case 0x51: a = nz(a ^ rd(izy(1))); break;
    // ADC
    case 0x69: adc(imm()); break;
    case 0x65: adc(rd(zp())); break;
    case 0x75: adc(rd(zpx())); break;
    case 0x6D: adc(rd(abs())); break;
    case 0x7D: adc(rd(absI(x, 1))); break;
    case 0x79: adc(rd(absI(y, 1))); break;
    case 0x61: adc(rd(izx())); break;
    case 0x71: adc(rd(izy(1))); break;
    // SBC (EB undocumented)
    case 0xE9: case 0xEB: sbc(imm()); break;
    case 0xE5: sbc(rd(zp())); break;
    case 0xF5: sbc(rd(zpx())); break;
    case 0xED: sbc(rd(abs())); break;
    case 0xFD: sbc(rd(absI(x, 1))); break;
    case 0xF9: sbc(rd(absI(y, 1))); break;
    case 0xE1: sbc(rd(izx())); break;
    case 0xF1: sbc(rd(izy(1))); break;
    // CMP / CPX / CPY
    case 0xC9: cmp(a, imm()); break;
    case 0xC5: cmp(a, rd(zp())); break;
    case 0xD5: cmp(a, rd(zpx())); break;
    case 0xCD: cmp(a, rd(abs())); break;
    case 0xDD: cmp(a, rd(absI(x, 1))); break;
    case 0xD9: cmp(a, rd(absI(y, 1))); break;
    case 0xC1: cmp(a, rd(izx())); break;
    case 0xD1: cmp(a, rd(izy(1))); break;
    case 0xE0: cmp(x, imm()); break;
    case 0xE4: cmp(x, rd(zp())); break;
    case 0xEC: cmp(x, rd(abs())); break;
    case 0xC0: cmp(y, imm()); break;
    case 0xC4: cmp(y, rd(zp())); break;
    case 0xCC: cmp(y, rd(abs())); break;
    // BIT
    case 0x24: vv = rd(zp()); z = (a & vv) ? 0 : 1; n = vv & 0x80; v = vv & 0x40; break;
    case 0x2C: vv = rd(abs()); z = (a & vv) ? 0 : 1; n = vv & 0x80; v = vv & 0x40; break;
    // LDA
    case 0xA9: a = nz(imm()); break;
    case 0xA5: a = nz(rd(zp())); break;
    case 0xB5: a = nz(rd(zpx())); break;
    case 0xAD: a = nz(rd(abs())); break;
    case 0xBD: a = nz(rd(absI(x, 1))); break;
    case 0xB9: a = nz(rd(absI(y, 1))); break;
    case 0xA1: a = nz(rd(izx())); break;
    case 0xB1: a = nz(rd(izy(1))); break;
    // LDX
    case 0xA2: x = nz(imm()); break;
    case 0xA6: x = nz(rd(zp())); break;
    case 0xB6: x = nz(rd(zpy())); break;
    case 0xAE: x = nz(rd(abs())); break;
    case 0xBE: x = nz(rd(absI(y, 1))); break;
    // LDY
    case 0xA0: y = nz(imm()); break;
    case 0xA4: y = nz(rd(zp())); break;
    case 0xB4: y = nz(rd(zpx())); break;
    case 0xAC: y = nz(rd(abs())); break;
    case 0xBC: y = nz(rd(absI(x, 1))); break;
    // STA / STX / STY
    case 0x85: wr(zp(), a); break;
    case 0x95: wr(zpx(), a); break;
    case 0x8D: wr(abs(), a); break;
    case 0x9D: wr(absI(x, 0), a); break;
    case 0x99: wr(absI(y, 0), a); break;
    case 0x81: wr(izx(), a); break;
    case 0x91: wr(izy(0), a); break;
    case 0x86: wr(zp(), x); break;
    case 0x96: wr(zpy(), x); break;
    case 0x8E: wr(abs(), x); break;
    case 0x84: wr(zp(), y); break;
    case 0x94: wr(zpx(), y); break;
    case 0x8C: wr(abs(), y); break;
    // shifts on A
    case 0x0A: a = asl(a); break;
    case 0x4A: a = lsr(a); break;
    case 0x2A: a = rol(a); break;
    case 0x6A: a = ror(a); break;
    // RMW memory
    case 0x06: rmw(zp(), ASL); break;
    case 0x16: rmw(zpx(), ASL); break;
    case 0x0E: rmw(abs(), ASL); break;
    case 0x1E: rmw(absI(x, 0), ASL); break;
    case 0x46: rmw(zp(), LSR); break;
    case 0x56: rmw(zpx(), LSR); break;
    case 0x4E: rmw(abs(), LSR); break;
    case 0x5E: rmw(absI(x, 0), LSR); break;
    case 0x26: rmw(zp(), ROL); break;
    case 0x36: rmw(zpx(), ROL); break;
    case 0x2E: rmw(abs(), ROL); break;
    case 0x3E: rmw(absI(x, 0), ROL); break;
    case 0x66: rmw(zp(), ROR); break;
    case 0x76: rmw(zpx(), ROR); break;
    case 0x6E: rmw(abs(), ROR); break;
    case 0x7E: rmw(absI(x, 0), ROR); break;
    case 0xE6: rmw(zp(), INC); break;
    case 0xF6: rmw(zpx(), INC); break;
    case 0xEE: rmw(abs(), INC); break;
    case 0xFE: rmw(absI(x, 0), INC); break;
    case 0xC6: rmw(zp(), DEC); break;
    case 0xD6: rmw(zpx(), DEC); break;
    case 0xCE: rmw(abs(), DEC); break;
    case 0xDE: rmw(absI(x, 0), DEC); break;
    // register ops
    case 0xE8: x = nz((x + 1) & 0xFF); break;
    case 0xC8: y = nz((y + 1) & 0xFF); break;
    case 0xCA: x = nz((x - 1) & 0xFF); break;
    case 0x88: y = nz((y - 1) & 0xFF); break;
    case 0xAA: x = nz(a); break;
    case 0xA8: y = nz(a); break;
    case 0x8A: a = nz(x); break;
    case 0x98: a = nz(y); break;
    case 0xBA: x = nz(s); break;
    case 0x9A: s = x; break;
    // flags
    case 0x18: c = 0; break;
    case 0x38: c = 1; break;
    case 0x58: i = 0; break;
    case 0x78: i = 1; break;
    case 0xB8: v = 0; break;
    case 0xD8: d = 0; break;
    case 0xF8: d = 1; break;
    // stack
    case 0x48: push(a); break;
    case 0x08: push(getP(true)); break;
    case 0x68: a = nz(pull()); break;
    case 0x28: setP(pull()); break;
    // jumps
    case 0x4C: pc = abs(); break;
    case 0x6C: t = abs(); pc = rd(t) | (rd((t & 0xFF00) | ((t + 1) & 0xFF)) << 8); break;
    case 0x20: t = abs(); vv = (pc - 1) & 0xFFFF; push(vv >> 8); push(vv & 0xFF); pc = t; break;
    case 0x60: t = pull(); t |= pull() << 8; pc = (t + 1) & 0xFFFF; break;
    case 0x40: setP(pull()); t = pull(); t |= pull() << 8; pc = t; break;
    case 0x00: pc = (pc + 1) & 0xFFFF; interrupt(0xFFFE, true); break;
    // branches
    case 0x10: branch(!n); break;
    case 0x30: branch(n); break;
    case 0x50: branch(!v); break;
    case 0x70: branch(v); break;
    case 0x90: branch(!c); break;
    case 0xB0: branch(c); break;
    case 0xD0: branch(!z); break;
    case 0xF0: branch(z); break;
    // NOPs
    case 0xEA: case 0x1A: case 0x3A: case 0x5A: case 0x7A: case 0xDA: case 0xFA: break;
    case 0x80: case 0x82: case 0x89: case 0xC2: case 0xE2: pc = (pc + 1) & 0xFFFF; break;
    case 0x04: case 0x44: case 0x64: rd(zp()); break;
    case 0x14: case 0x34: case 0x54: case 0x74: case 0xD4: case 0xF4: rd(zpx()); break;
    case 0x0C: rd(abs()); break;
    case 0x1C: case 0x3C: case 0x5C: case 0x7C: case 0xDC: case 0xFC: rd(absI(x, 1)); break;
    // JAM
    case 0x02: case 0x12: case 0x22: case 0x32: case 0x42: case 0x52:
    case 0x62: case 0x72: case 0x92: case 0xB2: case 0xD2: case 0xF2:
      jammed = true; pc = (pc - 1) & 0xFFFF; break;
    // SLO
    case 0x07: slo(zp()); break;
    case 0x17: slo(zpx()); break;
    case 0x0F: slo(abs()); break;
    case 0x1F: slo(absI(x, 0)); break;
    case 0x1B: slo(absI(y, 0)); break;
    case 0x03: slo(izx()); break;
    case 0x13: slo(izy(0)); break;
    // RLA
    case 0x27: rla(zp()); break;
    case 0x37: rla(zpx()); break;
    case 0x2F: rla(abs()); break;
    case 0x3F: rla(absI(x, 0)); break;
    case 0x3B: rla(absI(y, 0)); break;
    case 0x23: rla(izx()); break;
    case 0x33: rla(izy(0)); break;
    // SRE
    case 0x47: sre(zp()); break;
    case 0x57: sre(zpx()); break;
    case 0x4F: sre(abs()); break;
    case 0x5F: sre(absI(x, 0)); break;
    case 0x5B: sre(absI(y, 0)); break;
    case 0x43: sre(izx()); break;
    case 0x53: sre(izy(0)); break;
    // RRA
    case 0x67: rra(zp()); break;
    case 0x77: rra(zpx()); break;
    case 0x6F: rra(abs()); break;
    case 0x7F: rra(absI(x, 0)); break;
    case 0x7B: rra(absI(y, 0)); break;
    case 0x63: rra(izx()); break;
    case 0x73: rra(izy(0)); break;
    // SAX
    case 0x87: wr(zp(), a & x); break;
    case 0x97: wr(zpy(), a & x); break;
    case 0x8F: wr(abs(), a & x); break;
    case 0x83: wr(izx(), a & x); break;
    // LAX
    case 0xA7: a = x = nz(rd(zp())); break;
    case 0xB7: a = x = nz(rd(zpy())); break;
    case 0xAF: a = x = nz(rd(abs())); break;
    case 0xBF: a = x = nz(rd(absI(y, 1))); break;
    case 0xA3: a = x = nz(rd(izx())); break;
    case 0xB3: a = x = nz(rd(izy(1))); break;
    // DCP
    case 0xC7: dcp(zp()); break;
    case 0xD7: dcp(zpx()); break;
    case 0xCF: dcp(abs()); break;
    case 0xDF: dcp(absI(x, 0)); break;
    case 0xDB: dcp(absI(y, 0)); break;
    case 0xC3: dcp(izx()); break;
    case 0xD3: dcp(izy(0)); break;
    // ISC
    case 0xE7: isc(zp()); break;
    case 0xF7: isc(zpx()); break;
    case 0xEF: isc(abs()); break;
    case 0xFF: isc(absI(x, 0)); break;
    case 0xFB: isc(absI(y, 0)); break;
    case 0xE3: isc(izx()); break;
    case 0xF3: isc(izy(0)); break;
    // immediate oddballs
    case 0x0B: case 0x2B: a = nz(a & imm()); c = n; break;    // ANC
    case 0x4B: a = lsr(a & imm()); break;                      // ALR
    case 0x6B:                                                 // ARR
      t = a & imm();
      if (d) {
        vv = (t >> 1) | (c ? 0x80 : 0);
        n = c ? 0x80 : 0; z = vv == 0 ? 1 : 0;
        v = ((t ^ vv) & 0x40) ? 1 : 0;
        if (((t & 0x0F) + (t & 0x01)) > 5) vv = (vv & 0xF0) | ((vv + 6) & 0x0F);
        if (((t & 0xF0) + (t & 0x10)) > 0x50) { c = 1; vv = (vv + 0x60) & 0xFF; } else c = 0;
        a = vv;
      } else {
        a = nz((t >> 1) | (c ? 0x80 : 0));
        c = a & 0x40; v = ((a >> 6) ^ (a >> 5)) & 1;
      }
      break;
    case 0x8B: a = nz((a | 0xEE) & x & imm()); break;          // ANE
    case 0xAB: a = x = nz((a | 0xEE) & imm()); break;          // LXA
    case 0xCB: t = (a & x) - imm(); c = t >= 0 ? 1 : 0; x = nz(t & 0xFF); break;  // SBX
    case 0xBB: vv = rd(absI(y, 1)) & s; a = x = s = nz(vv); break;                // LAS
    case 0x9B: t = abs(); s = a & x; shx(t, y, s); break;      // TAS
    case 0x9F: t = abs(); shx(t, y, a & x); break;             // SHA abs,y
    case 0x93: vv = imm(); t = rd(vv) | (rd((vv + 1) & 0xFF) << 8); shx(t, y, a & x); break;  // SHA (zp),y
    case 0x9E: t = abs(); shx(t, y, x); break;                 // SHX
    case 0x9C: t = abs(); shx(t, x, y); break;                 // SHY
  }
  pc &= 0xFFFF;
  pollI = (o == 0x58 || o == 0x78 || o == 0x28) ? iBefore : i;
  return cyc + extra;
}
