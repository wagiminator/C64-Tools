// MOS 6569 VIC-II (PAL): 63 cycles per line, 312 lines per frame.
// Cycle-stepped model after Christian Bauer's "The MOS 6567/6569 video controller": video counters,
// bad lines, idle/display state, sprite DMA and Y expansion, border flip-flop, raster/collision
// interrupts. Graphics are drawn per cycle, sprites and border are composited at the end of each line.
// Output: 384 x 272 pixels (raster lines 16..287), 32-pixel left border.
#pragma once
#include <cstdint>
#include <vector>
#include <set>
#include <string>
#include <functional>

struct C64;

struct VIC6569 {
  static const int W = 384, H = 272, FIRST_LINE = 16, LINES = 312, CYCLES = 63;
  static const uint32_t PALETTE[16];

  struct SpriteTrace { int n, addr; uint8_t data[64]; int line, x, y, col, mc, mc0, mc1, xe, ye, behind; };
  struct CharTrace { int chr, scr, mode, cols; bool rom; int from, to, ys; };

  C64* m;
  uint32_t fb[W * H];
  uint32_t pal[16];
  uint8_t gfx[W + 32], fg[W + 32], brd[W + 32];
  uint8_t sprCol[W + 64], sprOcc[W + 64], sprBehind[W + 64];
  uint8_t vm[40], cm[40], cl[4];
  uint8_t regs[0x40];
  int raster, cyc, rasterIrqLine, irqFlags, irqOut;
  int vc, vcbase, rc, vmli;
  bool idle, denLatch, vff, bad;
  int ySeen, baStart;
  uint8_t mc[8], mcbase[8], expFF[8];
  int dmaMask, dispMask;
  uint32_t sNext[8], sCur[8];
  int showNext, showCur, sprSpr, sprBg;
  bool frameDone;
  int frame;
  bool rasterIrqDone;
  int vmBase, chBase, bmBase;
  bool noGfx = false;                 // SID Player: no picture, only the counters
  // viewers (C64 Emulator)
  bool sprTrace = false, chrTrace = false;
  std::vector<SpriteTrace> sprCur, sprFrame;
  std::set<std::string> sprSeen;
  std::vector<CharTrace> chrCur, chrFrame;
  std::function<void(const std::vector<SpriteTrace>&)> onSprites;

  explicit VIC6569(C64* machine);
  void setPalette(const uint32_t* rgb);
  void reset();
  void updatePointers();
  bool baNow() const;
  void cycle();
  int read(int a);
  void write(int a, int v);

  struct State {
    uint8_t regs[0x40]; int raster, cyc, rasterIrqLine, irqFlags, irqOut, vc, vcbase, rc, vmli;
    bool idle, denLatch, vff; uint8_t mc[8], mcbase[8], expFF[8]; int dmaMask, dispMask;
    uint32_t sNext[8], sCur[8]; int showNext, showCur, sprSpr, sprBg; uint8_t vm[40], cm[40]; bool rasterIrqDone; int ySeen, baStart;
  };
  void saveState(State& o) const;
  void loadState(const State& o);

 private:
  int rd(int a);
  void updateIrq();
  bool badlineCond() const {
    int r = raster;
    return r >= 0x30 && r <= 0xF7 && denLatch && (r & 7) == ySeen;
  }
  void checkRasterIrq();
  void gAccess(int c);
  void traceChars();
  void traceSprite(int n, int ptr);
  bool drawSprites();
  void endLine();
};
