#include "audioout.h"
#include <SDL3/SDL.h>
#include <vector>

namespace audio {

bool Out::open(int sampleRate) {
  if (stream) return ok;
  if (!SDL_WasInit(SDL_INIT_AUDIO) && !SDL_InitSubSystem(SDL_INIT_AUDIO)) { ok = false; return false; }
  SDL_AudioSpec spec{};
  spec.format = SDL_AUDIO_F32;
  spec.channels = 1;
  spec.freq = sampleRate;
  SDL_AudioStream* s = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
  if (!s) { ok = false; return false; }
  stream = s;
  rate = sampleRate;
  SDL_ResumeAudioStreamDevice(s);
  ok = true;
  return true;
}
void Out::close() {
  if (stream) SDL_DestroyAudioStream((SDL_AudioStream*)stream);
  stream = nullptr; ok = false;
}
void Out::push(const float* s, int n) {
  if (stream && n > 0) SDL_PutAudioStreamData((SDL_AudioStream*)stream, s, n * (int)sizeof(float));
}
void Out::silence(int n) {
  if (n <= 0) return;
  std::vector<float> z((size_t)n, 0.0f);
  push(z.data(), n);
}
int Out::queued() const { return stream ? SDL_GetAudioStreamQueued((SDL_AudioStream*)stream) / (int)sizeof(float) : 0; }
void Out::clear() { if (stream) SDL_ClearAudioStream((SDL_AudioStream*)stream); }
void Out::pause(bool on) {
  if (!stream) return;
  if (on) SDL_PauseAudioStreamDevice((SDL_AudioStream*)stream);
  else SDL_ResumeAudioStreamDevice((SDL_AudioStream*)stream);
}
void Out::setGain(float g) { if (stream) SDL_SetAudioStreamGain((SDL_AudioStream*)stream, g); }

}  // namespace audio
