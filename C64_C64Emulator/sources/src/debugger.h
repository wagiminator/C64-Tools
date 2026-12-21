// C64 Emulator: monitor and debugger (port of debugger.js). Disassembly, registers, stack, breakpoints and
// watchpoints, memory with the C64 character set, I/O registers, instruction history and a VICE-style command
// line. The checks around every instruction live in C64::runFrameDebug (shared/c64.cpp).
#pragma once
#include "app.h"
#include "c64.h"
#include <functional>
#include <memory>
#include <string>
#include <vector>
#include <utility>

struct Debugger {
  struct Host {
    std::function<void()> stop, resume, reset;
    std::function<void(const std::string& name, const std::vector<uint8_t>& data)> save;
  } host;
  C64* c64 = nullptr;
  bool open = false, stopped = false;

  Debugger();
  void attach(C64* m, C64* old);        // a new machine (old: the one it replaces, nullptr at the start)
  void setOpen(bool on);
  void onStop();                        // C64::runFrame returned false
  void breakNow();
  void cont();
  void afterReset();
  void refresh();
  void draw(float w, float h);
  // the beam position on the screen while stopped: x, y in VIC pixels (crop applied by the caller)
  bool beam(int& x, int& y) const;
  bool wantsKeyboard() const { return focus != F_NONE; }
  void addExecBreak(int a) { addBp("exec", a & 0xFFFF, a & 0xFFFF); }

 private:
  enum Focus { F_NONE, F_DIS, F_MEM };
  struct Bp { int id; std::string type; int lo, hi; bool on; int hits = 0; };
  struct Base { std::vector<uint8_t> mem, ram; bool has = false; int pc, a, x, y, s, p; int64_t clk = 0; };
  struct ConLine { std::string text; int cls; };   // 0 plain, 1 cmd, 2 note, 3 err
  std::unique_ptr<C64::Debug> held;
  std::vector<Bp> bps;
  int nextId = 1;
  bool optIrq = false, optNmi = false, optBrk = false, optJam = true;
  Base base;
  int64_t stopClk = 0;
  bool pauseReq = false;
  C64::Reason lastWhy; bool hasWhy = false; int lastBp = -1;
  // view
  int disTop = 0, sel = -1, memTop = 0x0400, memSel = -1, nib = -1;
  bool follow = true, memRam = false;
  int charset = 0;            // 0 screen codes, 1 lower case, 2 PETSCII
  int tab = 0;                // 0 monitor, 1 I/O, 2 history
  std::vector<int> disLines;
  Focus focus = F_NONE;
  // forms
  int bpType = 0; std::string bpAddr, bpErr, disGo, memGo;
  std::string regEdit[5]; bool regActive[5] = {};
  // console
  std::vector<ConLine> out;
  std::string input, lastCmd;
  int nextD = -1, nextM = -1, asmAt = -1;
  std::vector<std::string> history; int hpos = 0;
  bool conScroll = false, conFocus = false;
  app::Texture memTex;
  std::vector<uint32_t> memPix;

  C64::Debug& D();
  int peek(int a) const;
  int peekCpu(int a) const;
  void poke(int a, int v, int src = -1);
  void persist();
  void load();
  void applyBps();
  Bp& addBp(const std::string& type, int lo, int hi);
  std::string bpText(const Bp& b) const;
  Bp* findBp(const std::string& kind, int a);
  void toggleExecBp(int a);
  void takeBase();
  void prepareRun(const std::string& mode);
  void runFor(int frames);
  std::string stateText(const C64::Reason& why, int bpId) const;
  void step(int n);
  void stepOver();
  void stepOut();
  void runMode(const std::string& mode);
  void runToSel();
  void showPc();
  void scrollDis(int n);
  void selectMem(int a);
  // drawing
  void head(float w);
  void drawDis(float w, float h);
  void drawCpu(float w);
  void drawBps(float w);
  void drawMem(float w);
  void drawIo(float w);
  void drawHist(float w);
  void drawConsole(float w, float h);
  std::vector<std::pair<std::string, std::string>> ioLines() const;
  // console
  void conPrint(const std::string& t, int cls = 0);
  void run(const std::string& line);
  void command(std::string cmd, std::vector<std::pair<bool, std::string>> a, const std::string& rest);
  bool byteList(const std::vector<std::pair<bool, std::string>>& l, std::vector<int>& out);
  void listBps();
  void echoPc();
  bool needStop();
};
