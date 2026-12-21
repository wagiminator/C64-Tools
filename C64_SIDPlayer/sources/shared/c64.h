// Commodore 64 (PAL): memory map / PLA, I/O, keyboard, joysticks and the cycle scheduler that ties CPU,
// VIC-II, CIAs, SID, datasette and 1541 together.
// Timing: the CPU runs whole instructions; before every I/O access the other chips are clocked up to the
// cycle of that access (instruction start + base cycles - 1), so register writes land on the right cycle
// within a few cycles.
#pragma once
#include "cpu6502.h"
#include "vic.h"
#include "cia.h"
#include "sid.h"
#include "cart.h"
#include "drive1541.h"
#include "media.h"
#include <deque>
#include <memory>
#include <cstring>
#include <functional>

struct Roms { media::Bytes basic, kernal, chargen; };
bool loadOpenRoms(const std::string& dir, Roms& out);   // data/roms/open-{basic,kernal,chargen}.bin

struct C64 : Bus6502 {
  static constexpr double CLOCK = 985248;   // PAL phi2
  static const int CYCLES_PER_FRAME = 63 * 312;
  static const int keyIndex(const std::string& name);   // -1 if unknown

  uint8_t ram[0x10000];
  uint8_t colorRam[0x400];
  Roms roms;
  const uint8_t *basic, *kernal, *charRom;
  CPU6502 cpu;
  VIC6569 vic;
  SID6581 sid;
  CIA6526 cia1, cia2;
  uint8_t cols[8] = {};       // pressed keys: per column a mask of rows
  int joy[2] = { 0, 0 };      // joystick port 1 and 2: bit 0 up, 1 down, 2 left, 3 right, 4 fire
  int nmiSrc = 0;
  std::unique_ptr<Cartridge> cart;
  std::unique_ptr<Datasette> tape;
  std::unique_ptr<Drive1541> drive;
  struct { int atn = 0, clk = 0, data = 0; } iec;   // C64 side outputs (1 = pulling the line low)
  std::shared_ptr<media::Source> disk;               // mounted disk for the fast loader trap
  std::shared_ptr<media::Source> tapeImage;          // T64 for trap loading from device 1
  int trapLoad = 0, trapSave = 0;
  struct TypeItem { int ch = -1; int pause = 0; std::function<void()> fn; };
  std::deque<TypeItem> typeQueue;
  int typeDelay = 0;
  const uint8_t* rmap[16];
  int roff[16];
  uint8_t io[16];
  int ddr = 0x2F, port = 0x37;
  int vicBank = 0; bool vicCharRom = true; bool ultimax = false;
  int64_t clk = 0, cycNow = 0, irqAt = 0, pollAt = -1, instrStart = 0;
  std::function<void(const media::FileEntry*, const std::string&)> onLoad;   // file loaded by the trap (name)
  std::function<void()> onSave;
  // more chips in the I/O area (SID Player: up to three SIDs): called for $D400-$D7FF and $DE00-$DFFF,
  // return true when the access was handled (the read value in v)
  std::function<bool(int a, int v)> ioWriteHook;
  std::function<bool(int a, int& v)> ioReadHook;

  // ---- debugger
  struct Reason { std::string kind; int addr = -1, line = -1, mem = -1, value = -1, old = -1; };
  struct Hist { int pc; uint8_t a, x, y, s, p, kind; uint16_t line; int64_t clk; };
  struct Debug {
    uint8_t exec[0x10000] = {};   // 1 = stop before the instruction at this address
    uint8_t watch[0x10000] = {};  // bit 0 = stop after a read, bit 1 = after a write
    uint8_t raster[312] = {};     // 1 = stop when the beam reaches this line
    bool stopIrq = false, stopNmi = false, stopBrk = false, stopJam = true;
    std::string mode = "run";     // run | step | over | out | line | frame
    int skip = -1, tempAt = -1, tempS = 0, outS = 0;
    int lastLine = -1, fetchLo = 0, fetchHi = 0;
    bool hasHit = false; Reason hit;
    bool hasReason = false; Reason reason;
    static const int HIST = 4096;
    std::vector<Hist> hist = std::vector<Hist>(HIST);
    int histPos = 0, histCount = 0;
  };
  std::unique_ptr<Debug> dbg;
  bool watching = false;
  struct Tracer {
    virtual void before(CPU6502& cpu, bool intr, bool nmi, int op) = 0;
    virtual void after(CPU6502& cpu) = 0;
    virtual ~Tracer() {}
  };
  Tracer* tracer = nullptr;
  // sees every memory access of the CPU (the SID ripper of the emulator)
  struct MemSpy {
    virtual void onRead(int a) = 0;
    virtual void onWrite(int a) = 0;
    virtual ~MemSpy() {}
  };
  MemSpy* spy = nullptr;
  bool tracerDone = false;    // the tracer sets this when it is finished (debug state is then dropped if it was its own)

  explicit C64(const Roms& r);
  void reset(bool hard);
  void updateMap();
  uint8_t read(uint16_t a) override;
  void write(uint16_t a, uint8_t v) override;
  int vicRead(int a) {
    if (vicCharRom && (a & 0x3000) == 0x1000) return charRom[a & 0x0FFF];
    if (ultimax && (a & 0x3000) == 0x3000) return cart->romh[a & 0x1FFF];
    return ram[vicBank | a];
  }
  int peek(int a);
  void setIrq(int bit, int level);
  void setNmi(int bit, int level);
  void restoreKey(bool down) { setNmi(2, down); }
  void syncTo(int64_t t);
  void syncIO() { int64_t t = instrStart + cpu.cyc - 1; if (t > clk) syncTo(t); }
  void frameTasks();          // once per frame: KERNAL load trap, typed text
  bool runFrame();             // false: the debugger stopped (dbg->reason)
  void key(const std::string& name, bool down);
  void releaseAllKeys() { memset(cols, 0, sizeof cols); }
  void setJoystick(int p, int bits) { joy[p] = bits & 0x1F; }
  void type(const std::string& text, int pauseFrames = 0);
  void typeCall(std::function<void()> fn, int pauseFrames = 0);
  struct Range { int start, end; };
  Range injectPrg(const media::Bytes& data);
  void insertCart(std::shared_ptr<media::Crt> crt);   // throws if unsupported; nullptr removes
  void enableDrive(const media::Bytes* dosRom);       // nullptr: virtual drive
  void disableDrive();
  void setWatching(bool on) { watching = on; }
  int instrPc() const { return dbg && dbg->fetchLo >= 0 ? dbg->fetchLo : cpu.pc; }

  // snapshots
  std::vector<uint8_t> saveState() const;
  bool loadState(const std::vector<uint8_t>& s);

 private:
  uint8_t readRaw(uint16_t a);
  void writeRaw(uint16_t a, uint8_t v);
  int ioRead(int a);
  void ioWrite(int a, int v);
  int cia1PA();
  int cia1PB();
  void cia2Changed();
  int cia2PA();
  void endFrame();
  bool runFrameDebug();
  bool lineCheck();
  bool dbgStop(const Reason& why);
  bool handleLoadTrap();
  bool tapeLoadTrap();
  bool handleSaveTrap();
  void rts();
};
