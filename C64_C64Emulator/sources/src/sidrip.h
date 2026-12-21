// SID ripper: finds the music routine of a running program and builds a PSID file (port of emu/sidrip.js).
//
// 1. Search (about 2 s): every SID register write is traced back through the call stack (JSR frames,
//    interrupts). The play routine is the outermost subroutine that leads to all SID writes and does nothing
//    else with the hardware (no VIC, CIA or colour RAM writes, no joystick reads), so the game is left out.
// 2. Footprint (about 3 s): every byte the play routine and its subroutines execute, read or write, and how
//    often it is called per frame.
// 3. Right after a call of the play routine returns, the memory of the player is taken as it is. The PSID file
//    gets this memory plus a small init routine that restores the zero-page bytes, the SID registers and, for
//    faster tunes, the CIA timer; the tune then goes on from that moment.
#pragma once
#include "c64.h"
#include <functional>
#include <map>
#include <string>
#include <vector>
#include <utility>

namespace rip {

struct Result {
  std::string error;
  int play = 0, init = 0, load = 0, end = 0;
  std::vector<uint8_t> data;
  double rate = 1; bool cia = false; int latch = 0;
  std::string root; double share = 1; int zp = 0, usedLo = 0, usedHi = 0, size = 0, sidModel = 6581;
};

struct Ripper : C64::Tracer, C64::MemSpy {
  Ripper(C64& c, std::function<void(const Result&)> done);
  ~Ripper() override;
  void stop();
  double progress() const;
  bool finished() const { return phase == "done"; }
  void releaseDbg() { ownDbg = false; }                      // the debugger takes over the debug state
  void needDbg();                                            // the debugger let it go: make one of its own
  void before(CPU6502& cpu, bool intr, bool nmi, int op) override;
  void after(CPU6502& cpu) override;
  void onRead(int a) override;
  void onWrite(int a) override;

 private:
  struct Frame { std::string kind; int target, s; };
  C64& c64;
  std::function<void(const Result&)> onDone;
  std::vector<Frame> st;
  std::string phase = "search";
  int frame0 = 0, footFrame = 0;
  std::vector<std::pair<std::string, int>> paths;   // in the order they were seen
  std::map<std::string, size_t> pathIndex;
  std::map<int, int> calls;
  std::map<int, bool> dirty;
  int sidWrites = 0, play = -1, inPlay = 0, playCalls = 0;
  std::vector<uint8_t> access = std::vector<uint8_t>(0x10000, 0);
  bool ownDbg = false, stopped = false;
  int sBefore = 0, op = 0; bool intr = false, nmi = false;
  std::string root; double share = 1;
  void checkPhase();
  void markDirty();
  void notePath();
  void choosePlay();
  void capture();
  void finish(const Result& r);
};

struct Info { std::string name, author, released; };
std::vector<uint8_t> psid(const Result& r, const Info& info);
std::string describe(const Result& r);

}  // namespace rip
