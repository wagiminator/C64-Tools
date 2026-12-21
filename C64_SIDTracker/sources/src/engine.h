// C64 SID Tracker: the song plays as C64 machine code (the player of driver.asm with the song data) on the
// emulated C64 of the SID Player. Changes made while it plays are put in at the start of the next row, and the
// voices keep their sound. Notes played on the keyboard go through the jam routine of the player.
#pragma once
#include "audioout.h"
#include "roms.h"
#include "sidplay.h"
#include "song.h"
#include <array>
#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace trk {

struct Engine {
  enum Mode { OFF, SONG, PATTERN, JAM };
  static const int RATE = 44100;
  static const int RING = 1 << 16, RMASK = RING - 1;

  Mode mode = OFF;
  Roms roms;
  std::unique_ptr<sidplay::Player> player;
  audio::Out out;
  bool audioTried = false;
  int model = 6581, muteMask = 0;
  float volume = 0.8f;
  std::function<void(const std::string&)> onError;
  std::function<void()> onStop;

  ~Engine();
  void setRoms(const Roms& r);
  bool playing() const { return mode == SONG || mode == PATTERN; }
  void play(const Song& s, int pos, int row, bool pattern);
  void stop();
  void changed(const Song& s);                         // the song changed (heard from the next row on)
  void jam(const Song& s, int voice, int note, int ins);
  void release(int voice);
  void setMute(int mask);
  void setModel(int m);
  void setVolume(float v);
  void feed();
  void skip(double secs);                              // play the first seconds at once (test pictures)                                         // call often: keeps a little sound ahead of the speakers
  bool position(int& pos, int& row);                  // where the song is at the sound heard now
  bool scope(int v, std::vector<float>& out);         // the last samples of a voice heard now
  bool soundOk() const { return out.ok; }

  // WAV file in a thread: loops 1 (once) or 2 (twice, fading out)
  void renderWav(const Song& s, int loops);
  std::atomic<float> wavSeconds{ -1 };
  std::atomic<bool> wavDone{ false };
  std::vector<uint8_t> wavData;
  std::string wavError;
  bool wavBusy() const { return wavThread.joinable(); }
  void wavFinish() { if (wavThread.joinable()) wavThread.join(); }

 private:
  Song song;
  BuildOpts opts;
  Build build;
  bool hasBuild = false, reloadWanted = false, jamDirty = true;
  double lastJam = 0;
  std::vector<std::array<int, 3>> jobs;
  std::array<std::vector<float>, 3> rings;
  int64_t ringPos = 0, ringBase = 0;
  double virtStart = 0;
  std::thread wavThread;

  void ensure();
  void clearAudio();
  int64_t playedNow() const;
  void begin(const Song& s, const BuildOpts& o, Mode m);
  void runToTrap();
  void exec(int addr, int a, int x = 0, int y = 0);
  void doJobs();
  void reload();
};

sidplay::Tune tuneOf(const Build& b, const Song& s);

}  // namespace trk
