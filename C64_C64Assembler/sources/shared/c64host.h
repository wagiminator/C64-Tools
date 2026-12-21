// What the C64 programs share around the emulator core: the PC keyboard as C64 keyboard and joystick,
// the frame pacing, the sound output and the screen texture.
#pragma once
#include "app.h"
#include "audioout.h"
#include "c64.h"
#include <deque>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace c64h {

struct KeyMap { std::string key; int shift = -1; };   // shift: 1 force on, 0 force off, -1 as typed

// PC keys -> C64 keys. Key events are applied frame by frame so that even very short key presses
// last long enough for the KERNAL keyboard scan (every 1/60 s).
struct Keyboard {
  enum Joy { NUMPAD, CURSOR, WASD, OFF };
  int joyMode = NUMPAD;
  std::map<int, KeyMap> state;              // ImGuiKey -> C64 key
  struct Ev { bool down; int code; KeyMap map; };
  std::deque<Ev> queue;
  int wait = 0;
  std::map<int, int> joyKeys;               // ImGuiKey -> joystick bits
  std::set<std::string> screenKeys;         // keys held on an on-screen keyboard
  void apply(C64& c);
  void process(C64& c);                     // once per emulated frame, before runFrame
  void clear(C64* c);                       // focus lost: everything up
  int joyBits() const;
  // while the C64 screen has the keyboard: PC keys and typed characters into the queue.
  // skip: keys the program keeps for itself (F9, ...); Ctrl+key and Alt+key combinations are skipped too
  void feed(C64& c, const std::vector<int>& skip = {});
  void typeText(C64& c, const std::string& text);   // paste: through the KERNAL keyboard buffer
};

// emulated frames for the time that has passed
struct Pacer {
  double acc = 0, last = -1, hz = 50.125;
  int due(double now, int maxFrames = 4);
  void reset() { acc = 0; last = -1; }
};

// SID samples to the sound device; a small rate correction keeps about 80 ms in the buffer
struct Sound {
  audio::Out out;
  bool on = true, tried = false;
  void start(SID6581& sid);                 // opens the device when sound is on
  void feed(SID6581& sid, const std::vector<float>& s);
  void clear() { out.clear(); }
  void setOn(bool v);
};

// the visible part of the VIC-II picture (the border trimmed like on a TV)
struct Screen {
  app::Texture tex;
  int cropX = 16, cropY = 20;
  int w() const { return VIC6569::W - 2 * cropX; }
  int h() const { return VIC6569::H - 2 * cropY; }
  void update(const VIC6569& vic);
  // draws it into the rectangle at the largest size that keeps the aspect (integer scale when it fits)
  void draw(ImDrawList* dl, ImVec2 a, ImVec2 b, bool sharp = true);
};

// while a screen widget has the keyboard: no ImGui keyboard navigation, and SDL text input on
void captureKeyboard(bool on);

}  // namespace c64h
