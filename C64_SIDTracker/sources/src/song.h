// C64 SID Tracker: the song (instruments, patterns, order list), its file and the player data built from it
// (ports of song.js and build.js)
#pragma once
#include <array>
#include <cstdint>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

namespace trk {

static const int MAXPAT = 128, MAXROWS = 64, MAXINS = 31, MAXPOS = 100, NOTE_OFF = 96;
using Bytes = std::vector<uint8_t>;
struct Error : std::runtime_error { using std::runtime_error::runtime_error; };

struct WaveStep { int w = 0x41, n = 0; bool abs = false; };
struct Instrument {
  std::string name = "New instrument";
  int ad = 0x09, sr = 0x89; bool hr = true;
  std::vector<WaveStep> wave{ WaveStep() };
  int loop = -1;
  int pw = 0x800, pspeed = 0, pmin = 0x200, pmax = 0xE00;
  int vdel = 0, vspd = 0, vdep = 0;
  bool filter = false; int ftype = 1, fres = 8, fcut = 96, fsweep = 0;
};
using Row = std::array<int, 4>;                 // note (1-95, 96 off), instrument, command, parameter
using Pattern = std::vector<Row>;               // MAXROWS rows
struct Pos { std::array<int, 3> p{ 0, 0, 0 }, t{ 0, 0, 0 }; };
struct Song {
  std::string name = "Untitled", author, released;
  int speed = 6, rows = 32, multi = 1, model = 6581, load = 0x1000;
  std::vector<Instrument> instruments;
  std::vector<Pattern> patterns;
  std::vector<Pos> order;
  int loop = 0;
};

std::string noteName(int n);
Pattern emptyRows();
Instrument newInstrument(const std::string& name = "New instrument");
Song newSong();
std::string toJSON(const Song& s);
Song fromJSON(const std::string& text);           // throws Error

// ---------------------------------------------------------------- the player data
extern int FREQ[96];
Bytes packPattern(const Pattern& rows, int len, int insCount = 31);
struct BuildOpts { int load = -1, pattern = -1, start = 0, row = 0, speed = 0; bool autoplay = true, keep = false; };
struct Build {
  Bytes bytes;
  int load = 0, end = 0, init = 0, play = 0, jam = 0;
  std::map<std::string, int> labels;             // absolute addresses
  std::vector<int> positions;
  std::vector<std::map<int, int>> byteToPos;      // per voice: byte of the order list -> position
  std::vector<int> waveStart;
  int waveLen = 0, dataSize = 0, tableEnd = 0;
};
Build build(const Song& s, const BuildOpts& o = BuildOpts());   // throws Error
int speedAt(const Song& s, int pos, int row);
Bytes psid(const Song& s);
Bytes prg(const Song& s);
Bytes runnable(const Song& s);

}  // namespace trk
