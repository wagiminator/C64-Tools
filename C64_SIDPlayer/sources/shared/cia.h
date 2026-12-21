// MOS 6526 CIA: two 16-bit timers, time-of-day clock, serial port, I/O ports.
// tick() advances one phi2 cycle. Port pins are provided by callbacks of the machine.
#pragma once
#include <cstdint>
#include <functional>

struct CIA6526 {
  std::function<int()> readPA = [] { return 0xFF; };   // external pin levels
  std::function<int()> readPB = [] { return 0xFF; };
  std::function<void()> onWritePort = [] {};          // called after PRA/PRB/DDR writes
  std::function<void(int)> onIrq = [](int) {};

  struct State {
    int pra, prb, ddra, ddrb, ta, tb, latchA, latchB, cra, crb, delayA, delayB, icr, mask, irqOut;
    int sdr, sdrBits; bool sdrPending;
    int tod[4], alarm[4], todLatch[4]; bool hasLatch, todStopped; int todDiv; bool cntHigh;
  } s;

  int& pra = s.pra; int& prb = s.prb; int& ddra = s.ddra; int& ddrb = s.ddrb;
  int& irqOut = s.irqOut;

  CIA6526() { reset(); }
  CIA6526(const CIA6526&) = delete;
  void reset();
  void flag() { setFlag(0x10); }      // FLAG pin: negative edge (cassette read / serial ATN on CIA2)
  void tick();
  void todTick();
  int read(int r);
  int peek(int r);
  void write(int r, int v);
  int timerA() const { return s.ta; }
  int timerB() const { return s.tb; }

 private:
  void updateIrq();
  void setFlag(int bit) { s.icr |= bit; updateIrq(); }
  void underflowA();
  void countB();
};
