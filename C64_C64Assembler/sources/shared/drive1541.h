// Commodore 1541 floppy drive, emulated down to the disk surface: 6502 with 2 KB RAM and the 16 KB DOS
// ROM, two 6522 VIAs (serial bus and disk controller), stepper motor with half tracks, and a bit-level
// GCR read head with SYNC detection and BYTE READY on the CPU's SO pin. Writes go back into the GCR
// track data. Without a DOS ROM it runs as a virtual drive: the serial bus protocol, the command
// channel, file channels and the DOS job queue are done here, and code uploaded with M-W/M-E runs on
// the emulated hardware, so drive-based fast loaders work.
#pragma once
#include "cpu6502.h"
#include "media.h"
#include <functional>
#include <map>

struct C64;

struct VIA6522 {
  std::function<int()> readPA = [] { return 0xFF; };
  std::function<int()> readPB = [] { return 0xFF; };
  std::function<void()> onWrite = [] {};
  std::function<void(int)> onIrq = [](int) {};
  struct State { int ora, orb, ddra, ddrb, t1, t1latch; bool t1armed; int t2, t2latchLo; bool t2armed; int sr, acr, pcr, ifr, ier, ca1, irqOut, pa; } s;
  VIA6522() { reset(); }
  void reset();
  void setCA1(int level);
  void tick(int n);
  int read(int r);
  void write(int r, int v);
 private:
  void updateIrq();
};

struct Drive1541 : Bus6502 {
  C64* c64;
  bool hle;
  media::Bytes rom;
  uint8_t ram[0x800];
  CPU6502 cpu;
  VIA6522 via1, via2;
  std::shared_ptr<media::Disk> disk;
  double ratio;
  std::function<void(bool)> onLed;
  int halfTrack = 36; long bitPos = 0; double bitAcc = 0;
  int shift = 0, ones = 0, bitCount = 0, readLatch = 0;
  bool sync = false, motor = false, led = false;
  int phase = 0, zone = 0;
  bool writeMode = false, soe = true;
  double clk = 0; int64_t base = 0;

  Drive1541(C64* c, const media::Bytes* romData);   // romData == nullptr: virtual drive
  uint8_t read(uint16_t a) override;
  void write(uint16_t a, uint8_t v) override;
  void reset();
  void syncBase(int64_t c64clk) { base = c64clk; clk = 0; }
  void insert(std::shared_ptr<media::Disk> d) { disk = d; bitPos = 0; }
  void eject() { disk.reset(); }
  void busOut(int& clkLow, int& dataLow);
  void busChanged();
  void runTo(int64_t c64clk);

 private:
  int via1PB();
  int via2PB();
  void via2Changed();
  void trackChanged(int old);
  media::Bytes* track(int ht);
  void bit(media::Bytes& tr);
  void byteReady();
  // virtual drive
  bool idle() const { return cpu.pc >= 0xFF00 && cpu.pc < 0xFF03; }
  void hleReset();
  void setStatus(int code, const std::string& text, int t = 0, int s = 0);
  void codeDone(int64_t now);
  void execute(int addr);
  void checkJobs();
  int doJob(int n, int job);
  void hleBus(int64_t now);
  void step(int64_t now);
  void atnDone(int64_t now);
  void received(int b, bool eoi, bool atn);
  void unlisten();
  void openChannel(int sa, const media::Bytes& nameBytes);
  void closeChannel(int sa);
  bool nextByte(int& v, bool& eoi);
  void byteSent();
  void command(const media::Bytes& bytes);

  int oClk = 0, oData = 0;
  std::string st = "idle";
  bool atnSeen = false, underAtn = false, listening = false, talking = false, eoiFlag = false;
  int sa = 0, saCmd = 0;
  struct Chan { bool isWrite = false; media::Bytes write, name, data; size_t pos = 0; };
  std::map<int, Chan> chan;
  media::Bytes cmd, openName; bool hasOpenName = false;
  media::Bytes status, statusBytes; bool hasStatusBytes = false; size_t statusPos = 0;
  int pendingExec = -1;
  double jobT[6] = {};
  bool hleRunning = false;
  int jobsDone = 0, headTrack = 18;
  int64_t t = 0; int bits = 0, byteV = 0, bitIdx = 0;
  int curV = 0; bool curEoi = false;
};
