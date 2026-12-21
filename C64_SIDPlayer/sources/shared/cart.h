// Cartridges from CRT images. Supported hardware types:
// 0 normal 8K/16K/Ultimax, 4 Simons' BASIC, 5 Ocean, 7 Fun Play/Power Play, 8 Super Games,
// 10 Epyx FastLoad, 15 C64 Game System/System 3, 17 Dinamic, 19 Magic Desk/Domark/HES,
// 32 EasyFlash (flash is read-only, RAM at $DF00).
// Also the Datasette, which plays TAP images into the FLAG input of CIA1.
#pragma once
#include "media.h"
#include <map>
#include <algorithm>

struct C64;
struct CIA6526;

struct Cartridge {
  static const std::map<int, const char*> NAMES;
  std::shared_ptr<media::Crt> crt;
  C64* m;
  int type; std::string name;
  std::map<int, media::Bytes> lo, hi;   // 8K banks at $8000 and $A000/$E000
  uint8_t ram[256] = {};
  int bank = 0, exrom = 1, game = 1, irq = 0, ef = 0;
  bool locked = false;
  const uint8_t* roml = nullptr;
  const uint8_t* romh = nullptr;

  Cartridge(std::shared_ptr<media::Crt> c, C64* machine);   // throws if unsupported
  void reset();
  int readIO1(int a);
  int readIO2(int a);
  void writeIO1(int a, int v);
  void writeIO2(int a, int v);

  struct State { int bank, exrom, game; uint8_t ram[256]; bool locked; };
  void saveState(State& o) const;
  void loadState(const State& o);

 private:
  void select();
  void setLines(int ex, int gm);
};

struct Datasette {
  std::shared_ptr<media::Tap> image;
  size_t pos = 0; double rem = 0;
  bool playing = false, motor = false, running = false;
  double elapsed = 0;   // cycles played so far

  void insert(std::shared_ptr<media::Tap> tap) { image = tap; rewind(); }
  void eject() { image.reset(); stop(); }
  void rewind() { pos = 0; elapsed = 0; rem = image && !image->pulses.empty() ? image->pulses[0] : 0; }
  void play() { if (image) { playing = true; update(); } }
  void stop() { playing = false; update(); }
  void setMotor(bool on) { motor = on; update(); }
  void update() { running = image && playing && motor; }
  void advance(int n, CIA6526& cia);
  double progress() const { return !image || !image->cycles ? 0 : std::min(1.0, elapsed / image->cycles); }
};
