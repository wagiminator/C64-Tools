#include "engine.h"
#include "app.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>

namespace trk {

static const int TRAP = sidplay::Player::TRAP;
// variables of the player that make up the sound of a voice, kept when the song changes
static const char* SOUND[] = { "ins", "base", "gate", "wave", "wval", "wabs", "arp", "arpc", "slo", "shi", "pwlo", "pwhi", "pdir",
                               "vdel", "vspd", "vdep", "vph", "vsp2", "voffl", "voffh", "vstl", "vsth", "ad", "sr", "cmd", "par" };
static const char* GLOBAL[] = { "mvol", "fcut", "fswp", "fres", "ftyp", "froute" };

sidplay::Tune tuneOf(const Build& b, const Song& s) {
  sidplay::Tune t;
  t.format = "PSID"; t.version = 2;
  t.data = b.bytes; t.load = b.load; t.init = b.init; t.play = b.play;
  t.songs = 1; t.startSong = 1; t.speed = s.multi > 1 ? 1 : 0;
  t.clock = 1; t.models = { s.model == 8580 ? 2 : 1 }; t.sidAddr = { 0xD400 };
  t.rsid = false; t.basic = false; t.end = b.end;
  t.name = s.name; t.author = s.author; t.released = s.released;
  return t;
}

Engine::~Engine() { wavFinish(); }

void Engine::setRoms(const Roms& r) {
  roms = r;
  bool was = mode != OFF;
  if (was) stop();
  player.reset();
}

void Engine::ensure() {
  if (!audioTried) {
    audioTried = true;
    if (out.open(RATE)) out.setGain(volume);
  }
  if (!player) {
    player = std::make_unique<sidplay::Player>(roms, RATE);
    player->setModel(std::to_string(model));
    player->maxHistory = 800;
    // each tick remembers where the song is, for the pattern view
    player->onTick = [this](sidplay::Tick& h) {
      if (!hasBuild) return;
      const uint8_t* ram = player->c64->ram;
      auto& L = build.labels;
      auto it = build.byteToPos[0].find(ram[L["vpos"]]);
      h.pos = it == build.byteToPos[0].end() ? -1 : it->second;
      h.row = ram[L["vrow"]];
      h.on = ram[L["songon"]];
    };
    for (auto& r : rings) r.assign(RING, 0.0f);
  }
}

void Engine::clearAudio() {
  out.clear();
  ringPos = 0;
  virtStart = app::now();
  for (auto& r : rings) std::fill(r.begin(), r.end(), 0.0f);
}

int64_t Engine::playedNow() const {
  if (out.ok) return std::max<int64_t>(0, ringPos - out.queued());
  if (mode == OFF) return ringPos;
  return std::min<int64_t>(ringPos, (int64_t)((app::now() - virtStart) * RATE));
}

void Engine::feed() {
  if (mode == OFF || !player) return;
  int target = out.ok ? (int)std::lround(RATE * 0.09) : RATE / 10;
  int64_t ahead = ringPos - playedNow();
  int guard = 0;
  std::vector<float> mix;
  std::vector<std::array<std::vector<float>, 3>> voices;
  while (ahead < target && guard++ < 12) {
    doJobs();
    if (mode == OFF) return;
    player->render(256, mix, &voices);
    int n = (int)mix.size();
    if (!n) break;
    for (int v = 0; v < 3; v++) {
      auto& ring = rings[v];
      const auto& src = voices[0][v];
      for (int i = 0; i < n && i < (int)src.size(); i++) ring[(ringPos + i) & RMASK] = src[i];
    }
    if (out.ok) out.push(mix);
    ringPos += n; ahead += n;
  }
  // notes played by key: stop after a while without notes
  if (mode == JAM && app::now() - lastJam > 12.0) stop();
}

void Engine::skip(double secs) {
  if (mode == OFF || !player) return;
  int64_t want = (int64_t)(secs * RATE);
  std::vector<float> mix;
  std::vector<std::array<std::vector<float>, 3>> voices;
  while (ringPos < want) {
    player->render(1024, mix, &voices);
    int n = (int)mix.size();
    if (!n) break;
    for (int v = 0; v < 3; v++) for (int i = 0; i < n && i < (int)voices[0][v].size(); i++) rings[v][(ringPos + i) & RMASK] = voices[0][v][i];
    ringPos += n;
  }
  out.clear();
  virtStart = app::now() - (double)ringPos / RATE;
}

void Engine::runToTrap() {
  int n = 0;
  while (player->c64->cpu.pc != TRAP && n++ < 4000) player->runCycles(16);
}
// call a routine of the player from the idle loop, with A, X and Y
void Engine::exec(int addr, int a, int x, int y) {
  runToTrap();
  player->call(addr, a);
  player->c64->cpu.x = x; player->c64->cpu.y = y;
  runToTrap();
}

void Engine::begin(const Song& s, const BuildOpts& o, Mode m) {
  ensure();
  Build b;
  try { b = trk::build(s, o); }
  catch (Error& e) { if (onError) onError(e.what()); return; }
  build = std::move(b); hasBuild = true;
  song = s; opts = o; mode = m;
  clearAudio();
  player->setModel(std::to_string(model));
  player->start(tuneOf(build, s), 1);
  player->setMute(0, muteMask);
  ringBase = ringPos;
  reloadWanted = false; jamDirty = false;
  out.pause(false);
  feed();
}

void Engine::stop() {
  if (mode == OFF) return;
  mode = OFF; jobs.clear();
  clearAudio();
  out.pause(true);
  if (onStop) onStop();
}

void Engine::doJobs() {
  if (reloadWanted && mode != JAM) reload();
  while (!jobs.empty() && mode != OFF) {
    auto j = jobs.front();
    jobs.erase(jobs.begin());
    exec(build.jam, j[0], j[1], j[2]);
  }
}

// the song changed while it plays: at the start of the next row, put in the new song and carry on with the
// sound of the voices
void Engine::reload() {
  uint8_t* ram = player->c64->ram;
  auto& L = build.labels;
  if (player->c64->cpu.pc != TRAP || ram[L["tick"]] != 0 || !ram[L["songon"]]) return;
  reloadWanted = false;
  auto it = build.byteToPos[0].find(ram[L["vpos"]]);
  int pos = it == build.byteToPos[0].end() ? -1 : it->second, row = ram[L["vrow"]] + 1;
  bool pattern = opts.pattern >= 0;
  if (pattern) pos = opts.pattern;
  if (pos < 0 || pos >= (int)song.order.size()) { pos = 0; row = 0; }
  if (row >= song.rows) {
    row = 0;
    if (!pattern) pos = pos + 1 < (int)song.order.size() ? pos + 1 : song.loop;
  }
  std::map<std::string, std::array<int, 3>> keep;
  for (const char* n : SOUND) keep[n] = { ram[L[n]], ram[L[n] + 1], ram[L[n] + 2] };
  for (const char* n : GLOBAL) keep[n] = { ram[L[n]], ram[L[n] + 1], ram[L[n] + 2] };
  int wpos[3] = { ram[L["wpos"]], ram[L["wpos"] + 1], ram[L["wpos"] + 2] };
  BuildOpts o;
  o.start = pos; o.row = row; o.speed = speedAt(song, pos, 0); o.keep = true;
  if (pattern) { o.pattern = pos; o.start = 0; }
  Build nb;
  try { nb = trk::build(song, o); }
  catch (Error& e) { if (onError) onError(e.what()); return; }
  if (nb.load != build.load) { begin(song, o, mode); return; }
  memcpy(ram + nb.load, nb.bytes.data(), nb.bytes.size());
  Build old = std::move(build);
  build = std::move(nb);
  exec(build.init, 0);
  auto& NL = build.labels;
  for (const char* n : SOUND) for (int v = 0; v < 3; v++) ram[NL[n] + v] = (uint8_t)keep[n][v];
  for (const char* n : GLOBAL) ram[NL[n]] = (uint8_t)keep[n][0];
  // the wave program goes on at the same step, if the instrument still has it
  for (int v = 0; v < 3; v++) {
    int w = wpos[v], ins = keep["ins"][v], nw = 0xFF;
    if (w != 0xFF && ins > 0 && ins < (int)old.waveStart.size() && ins < (int)build.waveStart.size()) {
      int rel = w - old.waveStart[ins];
      int next = ins + 1 < (int)build.waveStart.size() && build.waveStart[ins + 1] ? build.waveStart[ins + 1] : build.waveLen;
      int len = next - build.waveStart[ins];
      if (rel >= 0 && rel < len) nw = build.waveStart[ins] + rel;
    }
    ram[NL["wpos"] + v] = (uint8_t)nw;
  }
}

void Engine::play(const Song& s, int pos, int row, bool pattern) {
  BuildOpts o;
  pos = std::max(0, std::min((int)s.order.size() - 1, pos));
  o.start = pos; o.row = row; o.speed = speedAt(s, pos, 0);
  if (pattern) { o.pattern = pos; o.start = 0; }
  begin(s, o, pattern ? PATTERN : SONG);
}

void Engine::changed(const Song& s) {
  song = s;
  jamDirty = true;
  if (playing()) reloadWanted = true;
}

void Engine::jam(const Song& s, int voice, int note, int ins) {
  lastJam = app::now();
  if (mode == OFF || (mode == JAM && jamDirty)) {
    BuildOpts o; o.autoplay = false;
    begin(s, o, JAM);
    if (mode != JAM) return;
  }
  jobs.push_back({ voice, note, ins });
  feed();
}

void Engine::release(int voice) {
  if (mode == OFF) return;
  lastJam = app::now();
  jobs.push_back({ voice, 0, 0 });
}

void Engine::setMute(int mask) { muteMask = mask; if (player) player->setMute(0, mask); }
void Engine::setModel(int m) { model = m; if (player) player->setModel(std::to_string(m)); }
void Engine::setVolume(float v) { volume = v; out.setGain(v); }

bool Engine::position(int& pos, int& row) {
  if (!playing() || !player) return false;
  auto& h = player->history;
  int64_t s = playedNow() - ringBase;
  int lo = 0, hi = (int)h.size() - 1, best = -1;
  while (lo <= hi) {
    int mid = (lo + hi) >> 1;
    if (h[mid].sample <= s) { best = mid; lo = mid + 1; } else hi = mid - 1;
  }
  if (best < 0 || h[best].pos < 0) return false;
  pos = h[best].pos; row = h[best].row;
  return true;
}

bool Engine::scope(int v, std::vector<float>& o) {
  if (rings[v].empty()) { std::fill(o.begin(), o.end(), 0.0f); return false; }
  int64_t end = playedNow();
  int n = (int)o.size();
  for (int i = 0; i < n; i++) o[i] = rings[v][(end - n + i) & RMASK];
  return mode != OFF;
}

// ---------------------------------------------------------------- WAV file
void Engine::renderWav(const Song& s, int loops) {
  if (wavThread.joinable()) return;
  wavSeconds = 0; wavDone = false; wavError.clear(); wavData.clear();
  Song sc = s; Roms r = roms;
  wavThread = std::thread([this, sc, loops, r]() {
    const int rate = 44100;
    std::vector<float> pcm;
    try {
      Build b = trk::build(sc);
      sidplay::Player p(r, rate);
      p.setModel(std::to_string(sc.model));
      p.start(tuneOf(b, sc), 1);
      int looped = b.labels.at("looped");
      size_t max = (size_t)rate * 600;
      std::vector<float> mix;
      while (true) {
        p.render(2205, mix);
        pcm.insert(pcm.end(), mix.begin(), mix.end());
        if (p.c64->ram[looped] >= loops || pcm.size() >= max) break;
        if (pcm.size() % (rate / 2) < 2205) { wavSeconds = (float)pcm.size() / rate; app::wake(); }
      }
    } catch (std::exception& e) {
      wavError = e.what();
      wavDone = true; app::wake();
      return;
    }
    size_t total = pcm.size();
    size_t fade = std::min(total, loops > 1 ? (size_t)rate * 6 : (size_t)std::lround(rate * 0.03));
    for (size_t i = 0; i < fade; i++) pcm[total - fade + i] = (float)(pcm[total - fade + i] * (1.0 - (double)i / fade));
    std::vector<uint8_t> w(44 + total * 2);
    auto u32 = [&](int o, uint32_t v) { for (int i = 0; i < 4; i++) w[o + i] = (v >> (8 * i)) & 255; };
    auto u16 = [&](int o, int v) { w[o] = v & 255; w[o + 1] = (v >> 8) & 255; };
    memcpy(&w[0], "RIFF", 4); u32(4, 36 + (uint32_t)total * 2); memcpy(&w[8], "WAVEfmt ", 8);
    u32(16, 16); u16(20, 1); u16(22, 1); u32(24, rate); u32(28, rate * 2); u16(32, 2); u16(34, 16);
    memcpy(&w[36], "data", 4); u32(40, (uint32_t)total * 2);
    for (size_t i = 0; i < total; i++) {
      double x = std::max(-1.0, std::min(1.0, pcm[i] * 1.1));
      int16_t v = (int16_t)(x * 32767);
      w[44 + i * 2] = v & 255; w[45 + i * 2] = (v >> 8) & 255;
    }
    wavData = std::move(w);
    wavDone = true;
    app::wake();
  });
}

}  // namespace trk
