// MOS 6502/6510 CPU core (NMOS), used by the C64 and by the 1541 drive.
// Instruction-stepped: step() runs one instruction (or interrupt) and returns its cycle count.
// All documented and undocumented opcodes. Read-modify-write instructions write the old value
// first, like the real chip (matters for "INC $D019" and similar).
#pragma once
#include <cstdint>
#include <cstdlib>

struct Bus6502 {
  virtual uint8_t read(uint16_t a) = 0;
  virtual void write(uint16_t a, uint8_t v) = 0;
  virtual ~Bus6502() {}
};

struct CPU6502 {
  static const uint8_t CYC[256];
  Bus6502* bus;
  int a = 0, x = 0, y = 0, s = 0xFD, pc = 0;
  int n = 0, v = 0, d = 0, i = 1, z = 0, c = 0;   // flags: non-zero = set
  int irq = 0;              // level: bit mask of active IRQ sources
  int nmiLine = 0;          // level of the NMI line (edge triggered)
  bool nmiPending = false;
  bool jammed = false;
  int extra = 0;            // page-cross cycles of the current instruction
  int op = 0;               // current opcode
  int cyc = 2;              // base cycles of the current instruction
  int pollI = 1;            // I flag as seen by the interrupt poll of the last instruction
  bool irqHold = false;     // set by the machine: the IRQ came too late for this poll

  explicit CPU6502(Bus6502* b) : bus(b) {}
  void reset();
  void setNMI(int level) { if (level && !nmiLine) nmiPending = true; nmiLine = level ? 1 : 0; }
  int getP(bool b) const {
    return (n ? 0x80 : 0) | (v ? 0x40 : 0) | 0x20 | (b ? 0x10 : 0) | (d ? 0x08 : 0) | (i ? 0x04 : 0) | (z ? 0x02 : 0) | (c ? 0x01 : 0);
  }
  void setP(int p) { n = p & 0x80; v = p & 0x40; d = p & 0x08; i = p & 0x04; z = p & 0x02; c = p & 0x01; }
  int step();
  void pushByte(int v) { push(v); }    // for players that call a routine as a subroutine

  struct State { int a, x, y, s, pc, p, irq, nmiLine; bool nmiPending, jammed; };
  State saveState() const { return { a, x, y, s, pc, getP(false), irq, nmiLine, nmiPending, jammed }; }
  void loadState(const State& o) {
    a = o.a; x = o.x; y = o.y; s = o.s; pc = o.pc; setP(o.p);
    irq = o.irq; nmiLine = o.nmiLine; nmiPending = o.nmiPending; jammed = o.jammed;
    pollI = i ? 1 : 0; irqHold = false;
  }

 private:
  uint8_t rd(int a) { return bus->read((uint16_t)(a & 0xFFFF)); }
  void wr(int a, int v) { bus->write((uint16_t)(a & 0xFFFF), (uint8_t)v); }
  void push(int v) { wr(0x100 | s, v); s = (s - 1) & 0xFF; }
  int pull() { s = (s + 1) & 0xFF; return rd(0x100 | s); }
  void interrupt(int vector, bool brk);
  int imm() { int v = rd(pc); pc = (pc + 1) & 0xFFFF; return v; }
  int zp() { return imm(); }
  int zpx() { return (zp() + x) & 0xFF; }
  int zpy() { return (zp() + y) & 0xFF; }
  int abs();
  int absI(int r, int penalty);
  int izx();
  int izy(int penalty);
  int nz(int v) { n = v & 0x80; z = (v & 0xFF) == 0 ? 1 : 0; return v; }
  void adc(int v);
  void sbc(int v);
  void cmp(int r, int v) { int t = r - v; c = t >= 0 ? 1 : 0; nz(t & 0xFF); }
  int asl(int v) { c = v & 0x80; return nz((v << 1) & 0xFF); }
  int lsr(int v) { c = v & 1; return nz(v >> 1); }
  int rol(int v) { int r = ((v << 1) | (c ? 1 : 0)) & 0xFF; c = v & 0x80; return nz(r); }
  int ror(int v) { int r = (v >> 1) | (c ? 0x80 : 0); c = v & 1; return nz(r); }
  int inc(int v) { return nz((v + 1) & 0xFF); }
  int dec(int v) { return nz((v - 1) & 0xFF); }
  void branch(bool cond);
  template <class F> int rmw(int ea, F fn) { int v = rd(ea); wr(ea, v); int r = fn(v); wr(ea, r); return r; }
  void shx(int base, int idx, int val);
};
