// Sound output for the emulators: mono float samples into an SDL audio stream. The stream converts to the
// device format; queued() tells how much is waiting, so the emulator can keep the latency small.
#pragma once
#include <vector>

namespace audio {

struct Out {
  int rate = 44100;
  bool ok = false;
  bool open(int sampleRate = 44100);   // false: no sound device (the program goes on without sound)
  void close();
  void push(const float* s, int n);
  void push(const std::vector<float>& s) { if (!s.empty()) push(s.data(), (int)s.size()); }
  void silence(int n);
  int queued() const;                   // samples waiting
  void clear();
  void pause(bool on);
  void setGain(float g);
  ~Out() { close(); }
 private:
  void* stream = nullptr;
};

}  // namespace audio
