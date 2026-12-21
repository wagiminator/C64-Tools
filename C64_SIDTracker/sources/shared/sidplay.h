// SID Player: PSID/RSID files (versions 1 to 4) and the playback machine (port of psid.js and player.js).
// A complete C64 (CPU, VIC-II, CIAs, ROMs) runs the tune; up to three SIDs are mapped into the I/O area.
// PSID tunes get their init and play routines called like SIDPLAY does; RSID tunes run in a real C64
// environment with their own interrupts. Besides the sound, the player records the SID registers of
// every tick for the analysis views.
#pragma once
#include "c64.h"
#include <array>
#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace sidplay {

using Bytes = std::vector<uint8_t>;

struct Tune {
  std::string fileName, format, name, author, released;
  int version = 0; bool rsid = false;
  int dataOffset = 0, load = 0, init = 0, play = 0, songs = 1, startSong = 1;
  uint32_t speed = 0;
  int flags = 0, clock = 0;               // clock: 0 unknown, 1 PAL, 2 NTSC, 3 both
  std::vector<int> models{ 0 };           // 0 unknown, 1 6581, 2 8580, 3 both
  std::vector<int> sidAddr{ 0xD400 };
  bool basic = false;
  Bytes data;
  int end = 0;
};
bool parse(const Bytes& d, const std::string& fileName, Tune& t, std::string& err);
bool songUsesCia(const Tune& t, int n);

struct Tick {
  int64_t sample = 0;
  std::vector<std::array<uint8_t, 29>> regs;   // per SID: 25 registers, 3 envelopes, writes
  std::array<int, 3> gates{};                  // per SID: voices whose gate rose
  int n = 0;
  int pos = -1, row = -1, on = 0;              // SID Tracker: where the song is
};

struct Player {
  static constexpr double PAL = 985248, NTSC = 1022727;
  static const int TRAP = 0xFFF0;
  double rate;
  std::unique_ptr<C64> c64;
  std::vector<uint8_t> boot;
  std::vector<std::unique_ptr<SID6581>> sids;
  Tune tune; bool hasTune = false;
  int song = 1;
  std::vector<int> models{ 6581 };
  std::deque<Tick> history;
  size_t maxHistory = 6000;
  int64_t produced = 0;
  double cycDebt = 0;
  int mute[3] = { 0, 0, 0 };
  bool jammed = false;
  std::string modelPref = "auto";
  double clock = PAL;
  std::vector<int> addrs{ 0xD400 };
  std::string mode;
  int bank = 0x37; bool cia = false, initDone = false;
  int64_t nextTick = 0, period = 0, frameCycles = 312 * 63, started = 0;
  int ticks = 0;
  int gateRise[3] = { 0, 0, 0 }, writes[3] = { 0, 0, 0 };

  Player(const Roms& roms, double sampleRate);
  int sidIndex(int a) const;
  void setRate(double r);
  void setModel(const std::string& model);            // "auto", "6581" or "8580"
  void setMute(int chip, int mask);
  void start(const Tune& t, int n);
  // produces about n samples: the mix and the single voices of every SID (before volume and filter)
  void render(int n, std::vector<float>& mix, std::vector<std::array<std::vector<float>, 3>>* voices = nullptr);
  double seconds() const { return produced / rate; }
  std::function<void(Tick&)> onTick;                  // after a tick was recorded (SID Tracker)
  void call(int addr, int a);                          // a routine as a subroutine of the player (returns to TRAP)
  void runCycles(int64_t n);

 private:
  void frameTasks();
  void afterInit();
  void tick();
};

}  // namespace sidplay
