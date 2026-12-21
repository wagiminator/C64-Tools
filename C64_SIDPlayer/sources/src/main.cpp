// SID Player: plays C64 music (PSID and RSID files) on an emulated C64 and shows the SID chip at work:
// a live oscilloscope for every voice, notes, envelopes, filter, registers and a tracker log of every tick.
#include "app.h"
#include "audioout.h"
#include "demotune.h"
#include "romui.h"
#include "roms.h"
#include "sidplay.h"
#include "ui.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <complex>
#include <cstring>
#include <mutex>
#include <thread>
#include <cstdio>
#include <cstdlib>

namespace {

using S = std::string;
using sidplay::Tune;
static const int RATE = 44100;
static const int RING = 1 << 17, RMASK = RING - 1;
static const ImU32 VCOL[3] = { IM_COL32(255, 122, 92, 255), IM_COL32(79, 214, 138, 255), IM_COL32(90, 174, 255, 255) };
static const char* NOTE[12] = { "C-", "C#", "D-", "D#", "E-", "F-", "F#", "G-", "G#", "A-", "A#", "B-" };
static const char* REG_NAMES[7] = { "FREQ LO", "FREQ HI", "PW LO", "PW HI", "CONTROL", "ATK/DEC", "SUS/REL" };
static const ImU32 PANEL = IM_COL32(13, 18, 32, 255);

S hexs(int v, int n) { char b[16]; snprintf(b, sizeof b, "%0*X", n, v); return b; }
S fmtTime(double s) { int t = (int)std::floor(s); char b[16]; snprintf(b, sizeof b, "%d:%02d", t / 60, t % 60); return b; }

struct Note { S name; int midi; };
bool noteOf(int freq, double clock, Note& n) {
  if (!freq) return false;
  double hz = freq * clock / 16777216.0;
  double m = 12 * std::log2(hz / 440) + 69;
  int r = (int)std::lround(m);
  if (r < 0 || r > 127) return false;
  n.name = S(NOTE[r % 12]) + std::to_string(r / 12 - 1);
  n.midi = r;
  return true;
}

struct Entry { Tune tune; bool demo = false; S path; };

struct SidPlayerTool : app::Tool {
  roms::Set romset;
  std::unique_ptr<sidplay::Player> player;
  audio::Out out;
  bool audioTried = false;
  std::vector<Entry> list;
  int cur = -1, song = 1;
  bool playing = false;
  // what was rendered: the rings of the single voices and of the mix
  std::vector<std::array<std::vector<float>, 3>> rings;
  std::vector<float> mixRing = std::vector<float>(RING, 0.0f);
  int64_t ringPos = 0;
  double virtStart = 0; int64_t virtBase = 0;      // without a sound device: the time decides
  int mute[3] = { 0, 0, 0 };
  int soloK = -1, soloV = -1;
  int chipView = 0;
  // options
  int modelIdx = 0, nextIdx = 3, volume = 80, wavIdx = 1;
  // spectrum
  std::vector<float> specSmooth = std::vector<float>(2048, 0.0f);
  // WAV export
  std::thread wavThread;
  std::atomic<float> wavProgress{ -1 };
  std::atomic<bool> wavDone{ false };
  std::vector<int16_t> wavPcm;
  S wavName;
  romui::Window romWin;
  std::vector<S> dropped;
  bool argDemo = false; double argSecs = 0; bool argsDone = false;

  void init() override {
    romset = roms::find();
    modelIdx = std::clamp((int)app::store::getNum("model", 0), 0, 2);
    nextIdx = std::clamp((int)app::store::getNum("next", 3), 0, 4);
    volume = std::clamp((int)app::store::getNum("volume", 80), 0, 100);
    wavIdx = std::clamp((int)app::store::getNum("wavLen", 1), 0, 4);
    romWin.drive = false;
    romWin.onChange = [this]() {
      romset = roms::find();
      player.reset();
      if (cur >= 0) startSong(song);
      app::toast(romset.summary());
    };
  }
  void shutdown() override { if (wavThread.joinable()) wavThread.join(); }
  bool arg(const S& a, const S& v) override {
    if (a == "--demo") { argDemo = v != "0"; return true; }
    if (a == "--secs") { argSecs = atof(v.c_str()); return true; }
    return false;
  }
  void drop(const S& f) override { dropped.push_back(f); app::wake(); }
  static const char* modelName(int i) { static const char* M[3] = { "auto", "6581", "8580" }; return M[i]; }
  int nextSecs() const { static const int N[5] = { 0, 60, 120, 180, 300 }; return N[nextIdx]; }

  // ---------------------------------------------------------------- sound
  void ensurePlayer() {
    if (player) return;
    player = std::make_unique<sidplay::Player>(romset.c64, RATE);
    player->setModel(modelName(modelIdx));
  }
  void ensureAudio() {
    if (audioTried) return;
    audioTried = true;
    if (out.open(RATE)) out.setGain(volume / 100.0f);
  }
  int64_t playedNow() const {
    if (out.ok) return std::max<int64_t>(0, ringPos - out.queued());
    if (!playing) return virtBase;
    return std::min<int64_t>(ringPos, virtBase + (int64_t)((app::now() - virtStart) * RATE));
  }
  void clearAudio() {
    out.clear();
    ringPos = 0; virtBase = 0; virtStart = app::now();
    std::fill(mixRing.begin(), mixRing.end(), 0.0f);
  }
  // keep about a quarter of a second ahead of the speakers
  void feed() {
    if (!playing || !player || cur < 0) return;
    int target = RATE / 4, guard = 0;
    int64_t ahead = ringPos - playedNow();
    std::vector<float> mix;
    std::vector<std::array<std::vector<float>, 3>> voices;
    while (ahead < target && guard++ < 16) {
      player->render(1024, mix, &voices);
      int n = (int)mix.size();
      if (!n) break;
      for (size_t k = 0; k < voices.size() && k < rings.size(); k++)
        for (int v = 0; v < 3; v++) {
          auto& ring = rings[k][v];
          auto& src = voices[k][v];
          for (int i = 0; i < n && i < (int)src.size(); i++) ring[(ringPos + i) & RMASK] = src[i];
        }
      for (int i = 0; i < n; i++) mixRing[(ringPos + i) & RMASK] = mix[i];
      if (out.ok) out.push(mix);
      ringPos += n; ahead += n;
    }
  }
  void tick() override { feed(); }

  // ---------------------------------------------------------------- tunes
  void startSong(int n) {
    if (cur < 0 || cur >= (int)list.size()) return;
    const Tune& t = list[cur].tune;
    song = std::clamp(n, 1, t.songs);
    ensureAudio();
    ensurePlayer();
    clearAudio();
    for (int k = 0; k < 3; k++) player->mute[k] = mute[k];
    player->start(t, song);
    rings.assign(t.sidAddr.size(), {});
    for (auto& r : rings) for (auto& v : r) v.assign(RING, 0.0f);
    if (chipView >= (int)t.sidAddr.size()) chipView = 0;
    applyMutes();
    playing = true;
    out.pause(false);
    feed();
    app::setTitleSuffix(t.name.empty() ? t.fileName : t.name);
  }
  void play(int i, int s = 0) {
    if (i < 0 || i >= (int)list.size()) return;
    cur = i;
    startSong(s ? s : list[i].tune.startSong);
  }
  void togglePlay() {
    if (cur < 0) { if (!list.empty()) play(0); else playDemo(); return; }
    if (playing) { virtBase = playedNow(); playing = false; out.pause(true); }
    else { playing = true; virtStart = app::now(); out.pause(false); feed(); }
  }
  void nextSong(int d) {
    if (cur < 0) return;
    int n = song + d;
    if (n < 1 || n > list[cur].tune.songs) return;
    startSong(n);
  }
  void nextTune(int d) {
    if (list.empty()) return;
    int i = cur + d;
    if (i < 0) i = (int)list.size() - 1;
    if (i >= (int)list.size()) i = 0;
    play(i);
  }
  void autoNext() {
    int lim = nextSecs();
    if (!lim || !playing || cur < 0) return;
    if (playedNow() / (double)RATE < lim) return;
    const Tune& t = list[cur].tune;
    if (song < t.songs) startSong(song + 1);
    else if (list.size() > 1) nextTune(1);
    else startSong(1);
  }
  void addFiles(const std::vector<S>& files) {
    int first = -1;
    S errs;
    for (auto& f : files) {
      sidplay::Bytes b;
      Entry e; S err;
      if (!app::readFile(f, b)) { errs += (errs.empty() ? "" : " \xC2\xB7 ") + app::baseName(f) + ": the file could not be read."; continue; }
      if (!sidplay::parse(b, app::baseName(f), e.tune, err)) { errs += (errs.empty() ? "" : " \xC2\xB7 ") + app::baseName(f) + ": " + err; continue; }
      e.path = f;
      list.push_back(e);
      if (first < 0) first = (int)list.size() - 1;
    }
    if (!errs.empty()) app::message("SID files", errs);
    if (first >= 0 && (!playing || cur < 0)) play(first);
  }
  void openDialog() {
    app::openFile({ { "SID tunes", "sid;psid;rsid" }, { "All files", "*" } }, [this](std::vector<S> f) { if (!f.empty()) addFiles(f); }, true, "sid");
  }
  void playDemo() {
    int idx = -1;
    for (size_t i = 0; i < list.size(); i++) if (list[i].demo) idx = (int)i;
    if (idx < 0) {
      Entry e; S err;
      sidplay::parse(sidplay::Bytes(SID_DEMO, SID_DEMO + sizeof SID_DEMO), "blue-circuit.sid", e.tune, err);
      e.demo = true;
      list.push_back(e);
      idx = (int)list.size() - 1;
    }
    play(idx);
  }

  // ---------------------------------------------------------------- mute and solo
  void toggleMute(int k, int v) { soloK = soloV = -1; mute[k] ^= 1 << v; applyMutes(); }
  void toggleSolo(int k, int v) {
    if (soloK == k && soloV == v) { soloK = soloV = -1; mute[0] = mute[1] = mute[2] = 0; }
    else { soloK = k; soloV = v; mute[0] = mute[1] = mute[2] = 7; mute[k] = 7 & ~(1 << v); }
    applyMutes();
  }
  void applyMutes() { if (player) for (int k = 0; k < (int)player->sids.size() && k < 3; k++) player->setMute(k, mute[k]); }

  // ---------------------------------------------------------------- WAV
  void saveWav() {
    if (cur < 0) { app::toast("Play a tune first.", true); return; }
    if (wavThread.joinable()) return;
    static const int L[5] = { 30, 60, 120, 180, 300 };
    int secs = L[wavIdx];
    const Tune t = list[cur].tune;
    S base;
    S nm = t.name.empty() ? t.fileName : t.name;
    for (unsigned char c : nm) if (isalnum(c) || c == ' ' || c == '-' || c == '_') base += (char)c;
    while (!base.empty() && base.back() == ' ') base.pop_back();
    if (base.empty()) base = "tune";
    if (t.songs > 1) base += " - song " + std::to_string(song);
    wavName = base + ".wav";
    wavProgress = 0; wavDone = false;
    int sng = song; S model = modelName(modelIdx);
    int m[3] = { mute[0], mute[1], mute[2] };
    Roms r = romset.c64;
    wavThread = std::thread([this, secs, t, sng, model, m, r]() {
      sidplay::Player pl(r, RATE);
      pl.setModel(model);
      for (int k = 0; k < 3; k++) pl.mute[k] = m[k];
      pl.start(t, sng);
      int total = secs * RATE, done = 0;
      std::vector<int16_t> pcm((size_t)total);
      std::vector<float> mix;
      while (done < total) {
        pl.render(std::min(4096, total - done), mix);
        for (size_t i = 0; i < mix.size() && done < total; i++) pcm[done++] = (int16_t)std::clamp((int)std::lround(mix[i] * 32000.0), -32767, 32767);
        wavProgress = (float)done / total;
        app::wake();
      }
      wavPcm = std::move(pcm);
      wavDone = true;
      app::wake();
    });
  }
  void checkWav() {
    if (!wavDone) return;
    wavDone = false;
    if (wavThread.joinable()) wavThread.join();
    wavProgress = -1;
    std::vector<uint8_t> w(44 + wavPcm.size() * 2);
    auto u32 = [&](int o, uint32_t v) { for (int i = 0; i < 4; i++) w[o + i] = (v >> (8 * i)) & 255; };
    auto u16 = [&](int o, int v) { w[o] = v & 255; w[o + 1] = (v >> 8) & 255; };
    memcpy(&w[0], "RIFF", 4); u32(4, 36 + (uint32_t)wavPcm.size() * 2); memcpy(&w[8], "WAVEfmt ", 8);
    u32(16, 16); u16(20, 1); u16(22, 1); u32(24, RATE); u32(28, RATE * 2); u16(32, 2); u16(34, 16);
    memcpy(&w[36], "data", 4); u32(40, (uint32_t)wavPcm.size() * 2);
    memcpy(&w[44], wavPcm.data(), wavPcm.size() * 2);
    wavPcm.clear();
    app::saveFile({ { "WAV sound", "wav" } }, wavName, [w](S f) {
      if (f.empty()) return;
      if (app::extLower(f) != "wav") f += ".wav";
      if (app::writeFile(f, w.data(), w.size())) app::toast("Saved " + app::baseName(f) + ".");
      else app::toast(app::baseName(f) + " could not be saved.", true);
    }, "wav");
  }

  // ---------------------------------------------------------------- sidebar
  void sidebar() {
    const auto& th = app::theme();
    ui::beginSidebar(320);
    float w = ImGui::GetContentRegionAvail().x;
    ui::section("Tunes", true);
    if (ui::button("Open files\xE2\x80\xA6", true, w)) openDialog();
    if (ui::button("Play the demo tune", false, w)) playDemo();
    ImGui::Dummy(ImVec2(0, ui::s(4)));
    if (list.empty()) ui::note("Drop .sid files on the window or open them.");
    int remove = -1;
    for (size_t i = 0; i < list.size(); i++) {
      const Tune& t = list[i].tune;
      ImGui::PushID((int)i);
      ImVec2 a = ImGui::GetCursorScreenPos();
      float lh = ImGui::GetTextLineHeight(), h = lh * 2 + ui::s(10);
      ImGui::InvisibleButton("##t", ImVec2(w - ui::s(28), h));
      bool click = ImGui::IsItemClicked(), hov = ImGui::IsItemHovered(), on = (int)i == cur;
      if (hov) ui::tooltip(list[i].path.empty() ? t.fileName.c_str() : list[i].path.c_str());
      ImDrawList* dl = ImGui::GetWindowDrawList();
      dl->AddRectFilled(a, ImVec2(a.x + w, a.y + h), on ? th.sel : hov ? th.surface2 : th.surface, ui::s(4));
      if (on) dl->AddRect(a, ImVec2(a.x + w, a.y + h), th.accent, ui::s(4));
      S name = t.name.empty() ? t.fileName : t.name;
      S sub = (t.author.empty() ? S("unknown") : t.author) + (t.songs > 1 ? " \xC2\xB7 " + std::to_string(t.songs) + " songs" : S()) + (t.rsid ? " \xC2\xB7 RSID" : "") +
              (t.sidAddr.size() > 1 ? " \xC2\xB7 " + std::to_string(t.sidAddr.size()) + " SIDs" : S());
      dl->PushClipRect(a, ImVec2(a.x + w - ui::s(30), a.y + h), true);
      ImGui::PushFont(app::fontBold, 0);
      dl->AddText(ImVec2(a.x + ui::s(8), a.y + ui::s(4)), th.ink, name.c_str());
      ImGui::PopFont();
      dl->AddText(ImVec2(a.x + ui::s(8), a.y + ui::s(4) + lh), th.inkSoft, sub.c_str());
      dl->PopClipRect();
      ImGui::SameLine(0, 0);
      ImGui::SetCursorScreenPos(ImVec2(a.x + w - ui::s(26), a.y + (h - ImGui::GetFrameHeight()) / 2));
      if (ImGui::SmallButton("\xE2\x9C\x95")) remove = (int)i;
      if (ImGui::IsItemHovered()) ui::tooltip("Remove from the list");
      ImGui::SetCursorScreenPos(ImVec2(a.x, a.y + h + ui::s(3)));
      ImGui::Dummy(ImVec2(0, 0));
      if (click) play((int)i);
      ImGui::PopID();
    }
    if (remove >= 0) {
      list.erase(list.begin() + remove);
      if (remove == cur) { cur = -1; playing = false; clearAudio(); out.pause(true); }
      else if (remove < cur) cur--;
    }
    ImGui::Dummy(ImVec2(0, ui::s(2)));
    ui::note("Music collections: more than 60,000 tunes are in the");
    if (ui::link("High Voltage SID Collection")) app::openUrl("https://www.hvsc.c64.org/");

    ui::section("Playback");
    ui::label("SID model");
    if (ui::combo("##model", modelIdx, { "From the file", "6581 (old)", "8580 (new)" })) { app::store::setNum("model", modelIdx); if (player) player->setModel(modelName(modelIdx)); }
    ui::label("Next tune after");
    if (ui::combo("##next", nextIdx, { "never (loop)", "1 minute", "2 minutes", "3 minutes", "5 minutes" })) app::store::setNum("next", nextIdx);
    ui::label("Volume");
    ImGui::SetNextItemWidth(-1);
    if (ImGui::SliderInt("##vol", &volume, 0, 100, "%d %%")) { out.setGain(volume / 100.0f); app::store::setNum("volume", volume); }

    ui::section("Save as WAV");
    float hw = (w - ui::s(6)) / 2;
    ImGui::SetNextItemWidth(hw);
    ImGui::PushID("wl");
    if (ui::combo("##wl", wavIdx, { "30 s", "1 min", "2 min", "3 min", "5 min" }, hw)) app::store::setNum("wavLen", wavIdx);
    ImGui::PopID();
    ImGui::SameLine(0, ui::s(6));
    ImGui::BeginDisabled(cur < 0 || wavProgress >= 0);
    if (ui::button("Save\xE2\x80\xA6", false, hw)) saveWav();
    ImGui::EndDisabled();
    if (wavProgress >= 0) { ImGui::ProgressBar(wavProgress, ImVec2(-1, 0), "Rendering\xE2\x80\xA6"); app::wakeAfter(0.1); }
    ui::note("The song from its start, with the SID model and the voices as they are set now.");

    ui::section("C64");
    ui::note(romset.summary().substr(0, romset.summary().find(',')) + ". Tunes that need the original KERNAL routines may not play on the Open ROMs.");
    if (ui::button("ROMs\xE2\x80\xA6", false, w)) romWin.open = true;
    ui::endSidebar();
  }

  // ---------------------------------------------------------------- the views
  int currentTick(int64_t pos) const {
    if (!player) return -1;
    auto& h = player->history;
    int lo = 0, hi = (int)h.size() - 1, best = -1;
    while (lo <= hi) { int mid = (lo + hi) >> 1; if (h[mid].sample <= pos) { best = mid; lo = mid + 1; } else hi = mid - 1; }
    return best;
  }
  void card(const char* id, float w, float h, const std::function<void()>& body) {
    const auto& th = app::theme();
    ImGui::PushStyleColor(ImGuiCol_ChildBg, th.surface);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, ui::s(6));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(ui::s(12), ui::s(10)));
    ImGui::BeginChild(id, ImVec2(w, h), ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    body();
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();
  }
  void heading(const char* t) {
    ImGui::PushFont(app::fontBold, 0);
    ImGui::PushStyleColor(ImGuiCol_Text, app::col4(app::theme().brand));
    ImGui::TextUnformatted(t);
    ImGui::PopStyleColor();
    ImGui::PopFont();
  }
  void deck(float w) {
    const auto& th = app::theme();
    float h = ui::s(150);
    card("##deck", w, h, [&]() {
      const Tune* t = cur >= 0 ? &list[cur].tune : nullptr;
      ImGui::PushFont(app::fontBold, app::fontSize * 1.45f);
      ImGui::TextUnformatted(t ? (t->name.empty() ? t->fileName.c_str() : t->name.c_str()) : "No tune loaded");
      ImGui::PopFont();
      if (t) ui::rich(escape(t->author.empty() ? S("Unknown author") : t->author) + (t->released.empty() ? S() : "  <soft>\xC2\xB7 " + escape(t->released) + "</soft>"));
      else ui::rich("<soft>Open a SID file or play the demo tune.</soft>");
      // clock
      int64_t pos = playedNow();
      S tm = fmtTime(pos / (double)RATE);
      ImGui::PushFont(app::fontMono, app::fontSize * 2.0f);
      ImVec2 ts = ImGui::CalcTextSize(tm.c_str());
      ImVec2 wp = ImGui::GetWindowPos();
      float W = ImGui::GetWindowWidth();
      ImGui::GetWindowDrawList()->AddText(ImVec2(wp.x + W - ts.x - ui::s(16), wp.y + ui::s(8)), th.ink, tm.c_str());
      ImGui::PopFont();
      S sg = t ? "Song " + std::to_string(song) + " of " + std::to_string(t->songs) : S("\xE2\x80\x93");
      ImVec2 ss = ImGui::CalcTextSize(sg.c_str());
      ImGui::GetWindowDrawList()->AddText(ImVec2(wp.x + W - ss.x - ui::s(16), wp.y + ui::s(14) + ts.y), th.inkSoft, sg.c_str());
      // details
      if (t) {
        static const char* MODELS[4] = { "unknown", "6581", "8580", "6581/8580" };
        static const char* CLOCKS[4] = { "unknown", "PAL", "NTSC", "PAL/NTSC" };
        S sidS;
        for (size_t k = 0; k < t->models.size(); k++) sidS += (k ? " + " : "") + S(MODELS[t->models[k] & 3]);
        if (t->sidAddr.size() > 1) { sidS += " ("; for (size_t k = 0; k < t->sidAddr.size(); k++) sidS += (k ? ", $" : "$") + hexs(t->sidAddr[k], 4); sidS += ")"; }
        std::vector<std::pair<S, S>> items = {
          { "Format", t->format + " v" + std::to_string(t->version) }, { "Clock", CLOCKS[t->clock & 3] }, { "SID", sidS },
          { "Data", "$" + hexs(t->load, 4) + "\xE2\x80\x93$" + hexs(t->end, 4) }, { "Init", "$" + hexs(t->init, 4) },
          { "Play", t->play ? "$" + hexs(t->play, 4) : t->basic ? S("BASIC") : S("own IRQ") },
          { "Speed", sidplay::songUsesCia(*t, song) ? (t->rsid ? S("own timing") : S("CIA timer")) : S("screen (") + (t->clock == 2 ? "60" : "50") + " Hz)" } };
        ImGui::Dummy(ImVec2(0, ui::s(2)));
        ImDrawList* dl = ImGui::GetWindowDrawList();
        float x0 = ImGui::GetCursorScreenPos().x, x = x0, y = ImGui::GetCursorScreenPos().y, lh = ImGui::GetTextLineHeight() + ui::s(6);
        for (auto& it : items) {
          ImGui::PushFont(app::fontBold, 0);
          float kw = ImGui::CalcTextSize(it.first.c_str()).x;
          ImGui::PopFont();
          float vw = ImGui::CalcTextSize(it.second.c_str()).x, cw = kw + vw + ui::s(20);
          dl->AddRectFilled(ImVec2(x, y), ImVec2(x + cw, y + lh), th.surface2, lh / 2);
          dl->AddText(app::fontBold, ImGui::GetFontSize(), ImVec2(x + ui::s(8), y + ui::s(3)), th.inkSoft, it.first.c_str());
          dl->AddText(ImVec2(x + ui::s(12) + kw, y + ui::s(3)), th.ink, it.second.c_str());
          x += cw + ui::s(6);
        }
        ImGui::Dummy(ImVec2(x - x0, lh));
      } else ImGui::Dummy(ImVec2(0, ImGui::GetTextLineHeight() + ui::s(6)));
      // transport
      ImGui::Dummy(ImVec2(0, ui::s(2)));
      float bh = ImGui::GetFrameHeight() * 1.15f;
      struct B { const char* l; const char* tip; bool en; int act; };
      bool have = cur >= 0;
      B bs[6] = { { "\xE2\x8F\xAE", "Previous tune (\xE2\x86\x91)", !list.empty(), 0 }, { "\xE2\x97\x80", "Previous song (\xE2\x86\x90)", have && song > 1, 1 },
                  { playing ? "\xE2\x9D\x9A\xE2\x9D\x9A" : "\xE2\x96\xB6", "Play / pause (Space)", true, 2 },
                  { "\xE2\x96\xB6\xE2\x96\xB6", "Next song (\xE2\x86\x92)", have && song < list[cur].tune.songs, 3 }, { "\xE2\x8F\xAD", "Next tune (\xE2\x86\x93)", !list.empty(), 4 },
                  { "\xE2\x86\xBA", "Start the song again", have, 5 } };
      for (int i = 0; i < 6; i++) {
        if (i) ImGui::SameLine(0, ui::s(6));
        ImGui::BeginDisabled(!bs[i].en);
        ImGui::PushID(i);
        bool primary = i == 2;
        if (primary) { ImGui::PushStyleColor(ImGuiCol_Button, app::col4(th.accent)); ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1)); }
        float bw = primary ? bh * 1.8f : bh * 1.4f;
        bool hit = ImGui::Button("##tb", ImVec2(bw, bh));
        {
          ImVec2 r0 = ImGui::GetItemRectMin();
          ImDrawList* dl = ImGui::GetWindowDrawList();
          ImU32 c = primary ? IM_COL32(255, 255, 255, 255) : (bs[i].en ? th.ink : th.inkSoft);
          float cx = r0.x + bw / 2, cy = r0.y + bh / 2, s = bh * 0.22f;
          auto tri = [&](float x, float dir) { dl->AddTriangleFilled(ImVec2(x - dir * s * 0.9f, cy - s), ImVec2(x - dir * s * 0.9f, cy + s), ImVec2(x + dir * s * 0.9f, cy), c); };
          auto barv = [&](float x) { dl->AddRectFilled(ImVec2(x - s * 0.22f, cy - s), ImVec2(x + s * 0.22f, cy + s), c); };
          switch (bs[i].act) {
            case 0: barv(cx - s * 1.2f); tri(cx - s * 0.15f, -1); tri(cx + s * 0.95f, -1); break;
            case 1: tri(cx, -1); break;
            case 2: if (playing) { barv(cx - s * 0.45f); barv(cx + s * 0.45f); } else tri(cx + s * 0.15f, 1); break;
            case 3: tri(cx - s * 0.6f, 1); tri(cx + s * 0.6f, 1); break;
            case 4: tri(cx - s * 0.95f, 1); tri(cx + s * 0.15f, 1); barv(cx + s * 1.2f); break;
            default: dl->PathArcTo(ImVec2(cx, cy), s, 0.6f, 2 * 3.14159f - 0.2f, 16); dl->PathStroke(c, 0, ui::s(2));
                     dl->AddTriangleFilled(ImVec2(cx + s * 0.55f, cy - s * 0.9f), ImVec2(cx + s * 1.25f, cy - s * 0.1f), ImVec2(cx + s * 1.3f, cy - s * 1.05f), c); break;
          }
        }
        if (hit) {
          switch (bs[i].act) {
            case 0: nextTune(-1); break; case 1: nextSong(-1); break; case 2: togglePlay(); break;
            case 3: nextSong(1); break; case 4: nextTune(1); break; default: if (cur >= 0) startSong(song); break;
          }
        }
        if (primary) ImGui::PopStyleColor(2);
        ImGui::PopID();
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ui::tooltip(bs[i].tip);
      }
    });
  }
  static S escape(const S& s) { S o; for (char c : s) { if (c == '<') o += "&lt;"; else if (c == '>') o += "&gt;"; else if (c == '&') o += "&amp;"; else o += c; } return o; }

  void scope(ImDrawList* dl, ImVec2 a, ImVec2 b, const std::vector<float>& ring, int64_t pos, double freqHz, ImU32 colour) {
    float w = b.x - a.x, h = b.y - a.y;
    dl->AddRectFilled(a, b, PANEL, ui::s(4));
    ImU32 grid = IM_COL32(28, 36, 56, 255);
    for (int gx = 1; gx < 8; gx++) { float x = std::round(a.x + gx * w / 8) + 0.5f; dl->AddLine(ImVec2(x, a.y), ImVec2(x, b.y), grid); }
    for (int gy = 1; gy < 4; gy++) { float y = std::round(a.y + gy * h / 4) + 0.5f; dl->AddLine(ImVec2(a.x, y), ImVec2(b.x, y), grid); }
    if (ring.empty()) return;
    double per = freqHz > 15 ? RATE / freqHz : 512;
    int win = (int)std::max(220.0, std::min(2400.0, std::round(per * 3)));
    int64_t end = pos - 2, start = end - win;
    int look = (int)std::min((double)RING / 4, std::round(std::max(per * 2, 256.0)));
    int64_t trig = -1;
    for (int64_t s = start; s > start - look; s--) {
      float x = ring[(s - 1) & RMASK], y = ring[s & RMASK];
      if (x < 0 && y >= 0) { trig = s; break; }
    }
    if (trig < 0) trig = start;
    if (trig < 0) return;
    float mid = a.y + h / 2, amp = h * 0.44f;
    int npx = std::max(2, (int)w);
    std::vector<ImVec2> pts((size_t)npx + 1);
    double step = (double)win / npx;
    for (int px = 0; px <= npx; px++) {
      float v = ring[(trig + (int64_t)std::floor(px * step)) & RMASK];
      pts[px] = ImVec2(a.x + px * w / npx, mid - v * amp);
    }
    dl->PushClipRect(a, b, true);
    dl->AddPolyline(pts.data(), (int)pts.size(), (colour & 0x00FFFFFF) | (46u << 24), 0, ui::s(6));
    dl->AddPolyline(pts.data(), (int)pts.size(), colour, 0, ui::s(1.6f));
    dl->PopClipRect();
  }
  void tag(ImDrawList* dl, float& x, float y, const char* t, bool on, ImU32 onCol) {
    const auto& th = app::theme();
    ImGui::PushFont(app::fontMono, app::fontSize * 0.78f);
    ImVec2 ts = ImGui::CalcTextSize(t);
    ImVec2 p0(x, y), p1(x + ts.x + ui::s(8), y + ts.y + ui::s(4));
    dl->AddRectFilled(p0, p1, on ? onCol : th.surface2, ui::s(3));
    dl->AddText(ImVec2(x + ui::s(4), y + ui::s(2)), on ? IM_COL32(10, 14, 24, 255) : th.inkSoft, t);
    x = p1.x + ui::s(3);
    ImGui::PopFont();
  }
  void bar(ImDrawList* dl, ImVec2 a, float w, float h, float frac, ImU32 col) {
    dl->AddRectFilled(a, ImVec2(a.x + w, a.y + h), app::theme().surface2, h / 2);
    if (frac > 0) dl->AddRectFilled(a, ImVec2(a.x + w * std::clamp(frac, 0.0f, 1.0f), a.y + h), col, h / 2);
  }
  void voices(float w, int64_t pos, const sidplay::Tick* tk) {
    const auto& th = app::theme();
    const Tune& t = list[cur].tune;
    size_t nchip = t.sidAddr.size();
    float gap = ui::s(10), vw = (w - 2 * gap) / 3, scopeH = ui::s(96);
    for (size_t k = 0; k < nchip; k++) {
      if (nchip > 1) { ImGui::TextDisabled("SID %d at $%s", (int)k + 1, hexs(t.sidAddr[k], 4).c_str()); }
      const uint8_t* r = tk && k < tk->regs.size() ? tk->regs[k].data() : nullptr;
      for (int v = 0; v < 3; v++) {
        if (v) ImGui::SameLine(0, gap);
        ImGui::PushID((int)(k * 3 + v));
        float ph = scopeH + ImGui::GetTextLineHeight() * 3.6f + ui::s(34);
        card("##voice", vw, ph, [&]() {
          ImDrawList* dl = ImGui::GetWindowDrawList();
          bool muted = mute[k] & (1 << v);
          ImVec2 p = ImGui::GetCursorScreenPos();
          float lh = ImGui::GetTextLineHeight();
          dl->AddCircleFilled(ImVec2(p.x + ui::s(5), p.y + lh / 2), ui::s(4.5f), VCOL[v]);
          ImGui::SetCursorScreenPos(ImVec2(p.x + ui::s(14), p.y));
          ImGui::PushFont(app::fontBold, 0);
          ImGui::Text("Voice %d", (int)(k * 3 + v + 1));
          ImGui::PopFont();
          ImGui::SameLine(0, ui::s(10));
          bool mOn = muted && soloK < 0, sOn = soloK == (int)k && soloV == v;
          if (mOn) ImGui::PushStyleColor(ImGuiCol_Button, app::col4(th.bad));
          if (ImGui::SmallButton("M")) toggleMute((int)k, v);
          if (mOn) ImGui::PopStyleColor();
          if (ImGui::IsItemHovered()) ui::tooltip("Mute");
          ImGui::SameLine(0, ui::s(3));
          if (sOn) ImGui::PushStyleColor(ImGuiCol_Button, app::col4(th.accent));
          if (ImGui::SmallButton("S")) toggleSolo((int)k, v);
          if (sOn) ImGui::PopStyleColor();
          if (ImGui::IsItemHovered()) ui::tooltip("Solo");
          int fr = r ? r[v * 7] | (r[v * 7 + 1] << 8) : 0, ctrl = r ? r[v * 7 + 4] : 0, env = r ? r[25 + v] : 0;
          Note nt;
          S note = r && noteOf(fr, player->clock, nt) && (ctrl & 0xF0) && env > 0 ? nt.name : S("---");
          ImGui::PushFont(app::fontMono, app::fontSize * 1.15f);
          ImVec2 ns = ImGui::CalcTextSize(note.c_str());
          float W = ImGui::GetWindowWidth();
          dl->AddText(ImVec2(ImGui::GetWindowPos().x + W - ns.x - ui::s(14), p.y - ui::s(1)), muted ? th.inkSoft : th.ink, note.c_str());
          ImGui::PopFont();
          // the oscilloscope
          ImVec2 a = ImGui::GetCursorScreenPos();
          float sw = ImGui::GetContentRegionAvail().x;
          double hz = fr * (player ? player->clock : 985248.0) / 16777216.0;
          scope(dl, a, ImVec2(a.x + sw, a.y + scopeH), k < rings.size() ? rings[k][v] : std::vector<float>(), pos, hz, muted ? IM_COL32(110, 120, 140, 255) : VCOL[v]);
          ImGui::Dummy(ImVec2(sw, scopeH + ui::s(4)));
          // flags
          float x = ImGui::GetCursorScreenPos().x, y = ImGui::GetCursorScreenPos().y;
          static const char* F[9] = { "TRI", "SAW", "PUL", "NOI", "GATE", "SYNC", "RING", "TEST", "FILT" };
          bool on[9] = { (ctrl & 0x10) != 0, (ctrl & 0x20) != 0, (ctrl & 0x40) != 0, (ctrl & 0x80) != 0, (ctrl & 1) != 0, (ctrl & 2) != 0, (ctrl & 4) != 0, (ctrl & 8) != 0,
                         r && (r[23] & (1 << v)) };
          for (int i = 0; i < 9; i++) tag(dl, x, y, F[i], on[i], VCOL[v]);
          ImGui::Dummy(ImVec2(0, lh + ui::s(6)));
          // pulse width and envelope
          int pw = r ? r[v * 7 + 2] | ((r[v * 7 + 3] & 15) << 8) : 0;
          S adsr = r ? hexs(r[v * 7 + 5], 2) + hexs(r[v * 7 + 6], 2) : S("0000");
          ImVec2 m = ImGui::GetCursorScreenPos();
          float colW = (sw - ui::s(10)) / 2;
          ImGui::PushFont(app::fontMono, app::fontSize * 0.85f);
          dl->AddText(app::fontBold, ImGui::GetFontSize(), m, th.inkSoft, "PW");
          bar(dl, ImVec2(m.x + ui::s(26), m.y + lh * 0.3f), colW - ui::s(66), lh * 0.4f, pw / 4095.0f, VCOL[v]);
          dl->AddText(ImVec2(m.x + colW - ui::s(34), m.y), th.ink, hexs(pw, 3).c_str());
          float x2 = m.x + colW + ui::s(10);
          dl->AddText(app::fontBold, ImGui::GetFontSize(), ImVec2(x2, m.y), th.inkSoft, "ENV");
          bar(dl, ImVec2(x2 + ui::s(32), m.y + lh * 0.3f), colW - ui::s(80), lh * 0.4f, env / 255.0f, VCOL[v]);
          dl->AddText(ImVec2(x2 + colW - ui::s(42), m.y), th.ink, adsr.c_str());
          ImGui::PopFont();
          ImGui::Dummy(ImVec2(sw, lh));
        });
        ImGui::PopID();
      }
      // filter row
      ImGui::PushID((int)k + 100);
      card("##filter", w, ImGui::GetTextLineHeight() + ui::s(22), [&]() {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 p = ImGui::GetCursorScreenPos();
        float lh = ImGui::GetTextLineHeight();
        int fc = r ? (r[21] & 7) | (r[22] << 3) : 0, res = r ? r[23] >> 4 : 0, mv = r ? r[24] : 0;
        float x = p.x;
        dl->AddText(app::fontBold, ImGui::GetFontSize(), ImVec2(x, p.y), th.inkSoft, "FILTER"); x += ui::s(58);
        bar(dl, ImVec2(x, p.y + lh * 0.3f), ui::s(150), lh * 0.4f, fc / 2047.0f, th.accent); x += ui::s(158);
        ImGui::PushFont(app::fontMono, 0); dl->AddText(ImVec2(x, p.y), th.ink, hexs(fc, 3).c_str()); ImGui::PopFont(); x += ui::s(48);
        dl->AddText(app::fontBold, ImGui::GetFontSize(), ImVec2(x, p.y), th.inkSoft, "RES"); x += ui::s(34);
        ImGui::PushFont(app::fontMono, 0); dl->AddText(ImVec2(x, p.y), th.ink, hexs(res, 1).c_str()); ImGui::PopFont(); x += ui::s(30);
        tag(dl, x, p.y, "LP", mv & 0x10, th.accent); tag(dl, x, p.y, "BP", mv & 0x20, th.accent); tag(dl, x, p.y, "HP", mv & 0x40, th.accent); tag(dl, x, p.y, "3OFF", mv & 0x80, th.accent);
        x += ui::s(18);
        dl->AddText(app::fontBold, ImGui::GetFontSize(), ImVec2(x, p.y), th.inkSoft, "VOL"); x += ui::s(36);
        bar(dl, ImVec2(x, p.y + lh * 0.3f), ui::s(120), lh * 0.4f, (mv & 15) / 15.0f, th.accent); x += ui::s(128);
        ImGui::PushFont(app::fontMono, 0); dl->AddText(ImVec2(x, p.y), th.ink, std::to_string(mv & 15).c_str()); ImGui::PopFont();
        ImGui::Dummy(ImVec2(0, lh));
      });
      ImGui::PopID();
    }
  }
  void keys(float w, const sidplay::Tick* tk) {
    float h = std::round(w * 0.06f);
    card("##keys", w, h + ImGui::GetTextLineHeight() + ui::s(26), [&]() {
      heading("Notes");
      ImDrawList* dl = ImGui::GetWindowDrawList();
      ImVec2 a = ImGui::GetCursorScreenPos();
      float W = ImGui::GetContentRegionAvail().x;
      static const int BLACK[12] = { 0, 1, 0, 1, 0, 0, 1, 0, 1, 0, 1, 0 };
      int lo = 12, hi = 107, whites = 0;
      for (int m = lo; m <= hi; m++) if (!BLACK[m % 12]) whites++;
      float ww = W / whites;
      struct On { ImU32 c; float a; bool on = false; };
      std::vector<On> on(128);
      if (tk && player)
        for (size_t k = 0; k < tk->regs.size(); k++)
          for (int v = 0; v < 3; v++) {
            const uint8_t* r = tk->regs[k].data();
            int env = r[25 + v];
            if (!(r[v * 7 + 4] & 0xF0) || env < 4) continue;
            Note nt;
            if (noteOf(r[v * 7] | (r[v * 7 + 1] << 8), player->clock, nt) && nt.midi >= lo && nt.midi <= hi && !(k < 3 && (mute[k] & (1 << v)))) on[nt.midi] = { VCOL[v], 0.35f + 0.65f * env / 255.0f, true };
          }
      dl->AddRectFilled(a, ImVec2(a.x + W, a.y + h), PANEL);
      float x = a.x;
      std::vector<float> bx(128, 0);
      for (int m = lo; m <= hi; m++) {
        if (BLACK[m % 12]) { bx[m] = x - ww * 0.3f; continue; }
        dl->AddRectFilled(ImVec2(x + 1, a.y), ImVec2(x + ww - 1, a.y + h), IM_COL32(233, 237, 246, 255));
        if (on[m].on) dl->AddRectFilled(ImVec2(x + 1, a.y), ImVec2(x + ww - 1, a.y + h), (on[m].c & 0x00FFFFFF) | ((ImU32)(on[m].a * 255) << 24));
        if (m % 12 == 0) {
          S c = "C" + std::to_string(m / 12 - 1);
          ImGui::PushFont(nullptr, std::max(9.0f, h * 0.18f));
          ImVec2 ts = ImGui::CalcTextSize(c.c_str());
          dl->AddText(ImVec2(x + (ww - ts.x) / 2, a.y + h * 0.95f - ts.y), IM_COL32(133, 144, 173, 255), c.c_str());
          ImGui::PopFont();
        }
        x += ww;
      }
      for (int m = lo; m <= hi; m++) {
        if (!BLACK[m % 12]) continue;
        dl->AddRectFilled(ImVec2(bx[m], a.y), ImVec2(bx[m] + ww * 0.6f, a.y + h * 0.6f), IM_COL32(21, 27, 43, 255));
        if (on[m].on) dl->AddRectFilled(ImVec2(bx[m], a.y), ImVec2(bx[m] + ww * 0.6f, a.y + h * 0.6f), (on[m].c & 0x00FFFFFF) | ((ImU32)(on[m].a * 255) << 24));
      }
      ImGui::Dummy(ImVec2(W, h));
    });
  }
  void tracker(float w, float h, int ti) {
    const auto& th = app::theme();
    card("##tracker", w, h, [&]() {
      heading("Tracker log");
      const Tune& t = list[cur].tune;
      if (t.sidAddr.size() > 1) {
        ImGui::SameLine(0, ui::s(16));
        std::vector<S> chips;
        for (size_t k = 0; k < t.sidAddr.size(); k++) chips.push_back("SID " + std::to_string(k + 1));
        ui::segmented("chip", chipView, chips, ui::s(80) * chips.size());
      }
      ImGui::PushFont(app::fontMono, 0);
      ImDrawList* dl = ImGui::GetWindowDrawList();
      float lh = ImGui::GetTextLineHeight() + ui::s(1), cw = ImGui::CalcTextSize("M").x;
      ImVec2 o = ImGui::GetCursorScreenPos();
      ImU32 ink = th.ink, dim = th.dark ? IM_COL32(80, 90, 110, 255) : IM_COL32(180, 186, 200, 255), sep = th.inkSoft;
      int rows = std::max(5, (int)((ImGui::GetContentRegionAvail().y - lh) / lh));
      int before = rows / 2;
      auto put = [&](float& x, float y, const S& s, ImU32 c) { dl->AddText(ImVec2(x, y), c, s.c_str()); int n = 0; for (unsigned char ch : s) if ((ch & 0xC0) != 0x80) n++; x += n * cw; };
      float x = o.x, y = o.y;
      put(x, y, " TICK \xE2\x94\x82 NOTE WF ADSR  PW \xE2\x94\x82 NOTE WF ADSR  PW \xE2\x94\x82 NOTE WF ADSR  PW \xE2\x94\x82 CUT RT MV", sep);
      y += lh;
      if (player && ti >= 0) {
        auto& hist = player->history;
        int k = std::min(chipView, (int)t.sidAddr.size() - 1);
        for (int i = ti - before; i < ti - before + rows; i++, y += lh) {
          if (i < 0 || i >= (int)hist.size()) continue;
          if (i == ti) dl->AddRectFilled(ImVec2(o.x - ui::s(4), y), ImVec2(o.x + ImGui::GetContentRegionAvail().x, y + lh), th.sel);
          const uint8_t* c = hist[i].regs[k].data();
          const uint8_t* p = i > 0 ? hist[i - 1].regs[k].data() : nullptr;
          x = o.x;
          char nb[16]; snprintf(nb, sizeof nb, "%5d ", hist[i].n);
          put(x, y, nb, ink); put(x, y, "\xE2\x94\x82", sep);
          for (int v = 0; v < 3; v++) {
            int b = v * 7, ctrl = c[b + 4];
            bool rose = hist[i].gates[k] & (1 << v);
            int fr = c[b] | (c[b + 1] << 8);
            put(x, y, " ", ink);
            if (rose) { Note nt; S n = noteOf(fr, player->clock, nt) ? nt.name : S("????"); while (n.size() < 4) n += " "; put(x, y, n, VCOL[v]); }
            else if (p && (p[b + 4] & 1) && !(ctrl & 1)) put(x, y, "=== ", ink);
            else put(x, y, "... ", dim);
            put(x, y, " ", ink);
            if (!p || p[b + 4] != ctrl) put(x, y, hexs(ctrl, 2), ink); else put(x, y, "..", dim);
            put(x, y, " ", ink);
            if (!p || p[b + 5] != c[b + 5] || p[b + 6] != c[b + 6]) put(x, y, hexs(c[b + 5], 2) + hexs(c[b + 6], 2), ink); else put(x, y, "....", dim);
            put(x, y, " ", ink);
            int pw = c[b + 2] | ((c[b + 3] & 15) << 8), ppw = p ? p[b + 2] | ((p[b + 3] & 15) << 8) : -1;
            if (pw != ppw) put(x, y, hexs(pw, 3), ink); else put(x, y, "...", dim);
            put(x, y, " ", ink); put(x, y, "\xE2\x94\x82", sep);
          }
          int fc = (c[21] & 7) | (c[22] << 3), pfc = p ? (p[21] & 7) | (p[22] << 3) : -1;
          put(x, y, " ", ink);
          if (fc != pfc) put(x, y, hexs(fc, 3), ink); else put(x, y, "...", dim);
          put(x, y, " ", ink);
          if (!p || p[23] != c[23]) put(x, y, hexs(c[23], 2), ink); else put(x, y, "..", dim);
          put(x, y, " ", ink);
          if (!p || p[24] != c[24]) put(x, y, hexs(c[24], 2), ink); else put(x, y, "..", dim);
        }
      }
      ImGui::PopFont();
    });
  }
  std::vector<std::array<uint8_t, 25>> lastRegs;
  std::vector<std::array<double, 25>> changedAt;
  void registers(float w, float h, const sidplay::Tick* tk) {
    const auto& th = app::theme();
    card("##regs", w, h, [&]() {
      heading("Registers");
      const Tune& t = list[cur].tune;
      size_t n = t.sidAddr.size();
      if (lastRegs.size() != n) { lastRegs.assign(n, {}); changedAt.assign(n, {}); }
      ImGui::PushFont(app::fontMono, app::fontSize * 0.9f);
      float lh = ImGui::GetTextLineHeight() + ui::s(1), cw = ImGui::CalcTextSize("M").x;
      ImDrawList* dl = ImGui::GetWindowDrawList();
      ImVec2 o = ImGui::GetCursorScreenPos();
      int cols = n == 1 ? 2 : (int)n;
      float colW = (ImGui::GetContentRegionAvail().x) / (float)cols;
      double now = app::now();
      for (size_t k = 0; k < n; k++) {
        float x = o.x + k * colW, y = o.y;
        if (n > 1) { S hd = "SID " + std::to_string(k + 1) + " $" + hexs(t.sidAddr[k], 4); dl->AddText(ImVec2(x, y), th.inkSoft, hd.c_str()); y += lh; }
        for (int r = 0; r < 25; r++, y += lh) {
          if (n == 1 && r == 13) { x = o.x + colW; y = o.y; }
          int v = tk && k < tk->regs.size() ? tk->regs[k][r] : 0;
          if (tk && v != lastRegs[k][r]) { lastRegs[k][r] = (uint8_t)v; changedAt[k][r] = now; }
          S name = r < 21 ? "V" + std::to_string(r / 7 + 1) + " " + REG_NAMES[r % 7] : S(r == 21 ? "FC LO" : r == 22 ? "FC HI" : r == 23 ? "RES/FILT" : "MODE/VOL");
          dl->AddText(ImVec2(x, y), th.inkSoft, hexs(t.sidAddr[k] + r, 4).c_str());
          bool fresh = now - changedAt[k][r] < 0.25;
          if (fresh) dl->AddRectFilled(ImVec2(x + 5 * cw - 2, y), ImVec2(x + 7 * cw + 2, y + lh - 1), th.accent, 2);
          dl->AddText(ImVec2(x + 5 * cw, y), fresh ? IM_COL32(255, 255, 255, 255) : th.ink, hexs(v, 2).c_str());
          if (n < 3) dl->AddText(ImVec2(x + 8 * cw, y), th.inkSoft, n == 1 ? name.c_str() : (r < 21 ? REG_NAMES[r % 7] : name.c_str()));
        }
      }
      ImGui::PopFont();
    });
  }
  void spectrum(float w, float h, int64_t pos) {
    card("##spec", w, h, [&]() {
      heading("Spectrum");
      ImDrawList* dl = ImGui::GetWindowDrawList();
      ImVec2 a = ImGui::GetCursorScreenPos(), av = ImGui::GetContentRegionAvail();
      float W = av.x, H = av.y;
      dl->AddRectFilled(a, ImVec2(a.x + W, a.y + H), PANEL, ui::s(4));
      // FFT of the last 4096 samples (Blackman window), smoothed like an AnalyserNode
      const int N = 4096;
      std::vector<std::complex<double>> x(N);
      for (int i = 0; i < N; i++) {
        double wv = 0.42 - 0.5 * std::cos(2 * M_PI * i / N) + 0.08 * std::cos(4 * M_PI * i / N);
        x[i] = mixRing[(pos - N + i) & RMASK] * wv;
      }
      for (int i = 1, j = 0; i < N; i++) { int bit = N >> 1; for (; j & bit; bit >>= 1) j ^= bit; j ^= bit; if (i < j) std::swap(x[i], x[j]); }
      for (int len = 2; len <= N; len <<= 1) {
        double ang = -2 * M_PI / len;
        std::complex<double> wl(std::cos(ang), std::sin(ang));
        for (int i = 0; i < N; i += len) {
          std::complex<double> wk(1);
          for (int j = 0; j < len / 2; j++) { auto u = x[i + j], v = x[i + j + len / 2] * wk; x[i + j] = u + v; x[i + j + len / 2] = u - v; wk *= wl; }
        }
      }
      std::vector<float> bytes(N / 2);
      for (int k = 0; k < N / 2; k++) {
        double mag = std::abs(x[k]) / N;
        specSmooth[k] = (float)(0.7 * specSmooth[k] + 0.3 * mag);
        double db = specSmooth[k] > 0 ? 20 * std::log10(specSmooth[k]) : -1000;
        bytes[k] = (float)std::clamp(255 * (db + 100) / 70, 0.0, 255.0);
      }
      int bars = 96;
      double fmin = 30, fmax = std::min(16000.0, RATE / 2.0), binHz = (double)RATE / N, bw = W / bars;
      for (int i = 0; i < bars; i++) {
        double f0 = fmin * std::pow(fmax / fmin, (double)i / bars), f1 = fmin * std::pow(fmax / fmin, (double)(i + 1) / bars);
        int b0 = (int)std::floor(f0 / binHz), b1 = std::max(b0 + 1, (int)std::floor(f1 / binHz));
        float m = 0;
        for (int b = b0; b < b1 && b < N / 2; b++) m = std::max(m, bytes[b]);
        float bh = m / 255 * H;
        if (bh < 1) continue;
        float x0 = a.x + (float)(i * bw) + 1, x1 = a.x + (float)((i + 1) * bw) - 1;
        // gradient: blue at the bottom, green, red at the top
        float t = bh / H;
        ImU32 top = t > 0.6f ? IM_COL32(255, 122, 92, 255) : IM_COL32(79, 214, 138, 255);
        dl->AddRectFilledMultiColor(ImVec2(x0, a.y + H - bh), ImVec2(x1, a.y + H), top, top, IM_COL32(90, 174, 255, 255), IM_COL32(90, 174, 255, 255));
      }
      const double F[3] = { 100, 1000, 10000 };
      for (double f : F) {
        float xx = a.x + (float)(std::log(f / fmin) / std::log(fmax / fmin) * W);
        dl->AddRectFilled(ImVec2(xx, a.y), ImVec2(xx + 1, a.y + H), IM_COL32(133, 144, 173, 120));
        S l = f >= 1000 ? std::to_string((int)(f / 1000)) + " kHz" : std::to_string((int)f) + " Hz";
        dl->AddText(ImVec2(xx + 5, a.y + 3), IM_COL32(133, 144, 173, 255), l.c_str());
      }
      ImGui::Dummy(av);
    });
  }

  // ---------------------------------------------------------------- the window
  void keysInput() {
    ImGuiIO& io = ImGui::GetIO();
    if (io.WantTextInput || io.KeyCtrl || io.KeyAlt || io.KeySuper) return;
    if (ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) return;
    auto pressed = [](ImGuiKey k) { return ImGui::IsKeyPressed(k, false); };
    if (pressed(ImGuiKey_Space)) togglePlay();
    if (pressed(ImGuiKey_LeftArrow)) nextSong(-1);
    if (pressed(ImGuiKey_RightArrow)) nextSong(1);
    if (pressed(ImGuiKey_UpArrow)) nextTune(-1);
    if (pressed(ImGuiKey_DownArrow)) nextTune(1);
    if (pressed(ImGuiKey_0) || pressed(ImGuiKey_Keypad0)) { soloK = soloV = -1; mute[0] = mute[1] = mute[2] = 0; applyMutes(); }
    for (int d = 1; d <= 9; d++)
      if (pressed((ImGuiKey)(ImGuiKey_0 + d)) || pressed((ImGuiKey)(ImGuiKey_Keypad0 + d))) {
        int n = d - 1;
        if (cur >= 0 && n < (int)list[cur].tune.sidAddr.size() * 3) toggleMute(n / 3, n % 3);
      }
  }
  void applyArgs() {
    if (argsDone) return;
    argsDone = true;
    if (argDemo) playDemo();
    if (argSecs > 0 && player) {
      // jump ahead: render the given time at once (for the test pictures)
      int64_t total = (int64_t)(argSecs * RATE);
      std::vector<float> mix;
      std::vector<std::array<std::vector<float>, 3>> vs;
      while (ringPos < total) {
        player->render(1024, mix, &vs);
        int n = (int)mix.size();
        for (size_t k = 0; k < vs.size() && k < rings.size(); k++) for (int v = 0; v < 3; v++) for (int i = 0; i < n && i < (int)vs[k][v].size(); i++) rings[k][v][(ringPos + i) & RMASK] = vs[k][v][i];
        for (int i = 0; i < n; i++) mixRing[(ringPos + i) & RMASK] = mix[i];
        ringPos += n;
      }
      out.clear();
      virtBase = ringPos - RATE / 8; virtStart = app::now();
      playing = true;
    }
  }
  void frame() override {
    applyArgs();
    if (!dropped.empty()) { auto d = std::move(dropped); dropped.clear(); addFiles(d); }
    checkWav();
    feed();
    autoNext();
    if (playing) app::animate();
    sidebar();
    ui::beginView(true, false);
    float pad = ui::s(16);
    ImGui::SetCursorPos(ImVec2(ImGui::GetCursorPosX() + pad, ImGui::GetCursorPosY() + pad * 0.8f));
    float w = ImGui::GetContentRegionAvail().x - pad - ImGui::GetStyle().ScrollbarSize;
    ImGui::BeginGroup();
    deck(w);
    ImGui::Dummy(ImVec2(0, ui::s(6)));
    if (cur < 0) {
      bool c = false;
      ui::emptyState("Play C64 music", "Drop .sid files (PSID and RSID) on this window or open them, and watch the SID chip at work: a live oscilloscope for "
                     "every voice, notes, envelopes, filter, registers and a tracker log of every tick.", "Play the demo tune", &c);
      if (c) playDemo();
    } else {
      int64_t pos = playedNow();
      int ti = currentTick(pos);
      const sidplay::Tick* tk = ti >= 0 ? &player->history[ti] : nullptr;
      voices(w, pos, tk);
      ImGui::Dummy(ImVec2(0, ui::s(2)));
      keys(w, tk);
      ImGui::Dummy(ImVec2(0, ui::s(2)));
      float bh = ui::s(380), rw = std::clamp(w * 0.34f, ui::s(300), ui::s(440));
      tracker(w - rw - ui::s(10), bh, ti);
      ImGui::SameLine(0, ui::s(10));
      ImGui::BeginGroup();
      float regH = ImGui::GetTextLineHeight() * 0.9f * (list[cur].tune.sidAddr.size() > 1 ? 26 : 13) * 1.08f + ui::s(46);
      registers(rw, std::min(regH, bh - ui::s(130)), tk);
      ImGui::Dummy(ImVec2(0, ui::s(2)));
      spectrum(rw, bh - std::min(regH, bh - ui::s(130)) - ui::s(10) - ImGui::GetStyle().ItemSpacing.y, pos);
      ImGui::EndGroup();
    }
    ImGui::Dummy(ImVec2(0, pad));
    ImGui::EndGroup();
    ui::endView();
    romWin.draw(romset);
    keysInput();
  }
  void status() override {
    if (cur < 0) { ImGui::TextUnformatted(list.empty() ? "Drop .sid files on the window" : "Choose a tune in the list"); return; }
    const Tune& t = list[cur].tune;
    S s = (t.name.empty() ? t.fileName : t.name) + "  \xC2\xB7  song " + std::to_string(song) + " of " + std::to_string(t.songs) + "  \xC2\xB7  " +
          (player ? std::to_string(player->models[0]) : S("6581")) + (player && player->jammed ? "  \xC2\xB7  the processor got stuck (JAM)" : "") + "  \xC2\xB7  " + romset.summary().substr(0, romset.summary().find(','));
    if (!out.ok && audioTried) s += "  \xC2\xB7  no sound device";
    ImGui::TextUnformatted(s.c_str());
  }
  void help() override {
    ui::rich("<b>SID Player</b> plays C64 music (PSID and RSID files) on an emulated C64 and shows the SID chip at work: a live oscilloscope for every "
             "voice, notes, envelopes, filter, registers and a tracker log of every tick.<br><br>"
             "<b>PSID</b> tunes are run like SIDPLAY does: the player calls their init and play routines. <b>RSID</b> tunes run in a full C64 environment "
             "with their own interrupts (also digi tunes and BASIC programs). Tunes for two or three SIDs are supported.<br><br>"
             "The oscilloscopes show each voice before volume and filter, so muted voices stay visible. Click <b>M</b> to mute a voice and <b>S</b> to hear it alone.<br><br>"
             "The tracker log shows one row per call of the play routine (or per frame for RSID tunes): new notes, waveform (control register), envelope, "
             "pulse width and filter.<br><br>"
             "<b>Keys:</b> Space play/pause, \xE2\x86\x90 \xE2\x86\x92 song, \xE2\x86\x91 \xE2\x86\x93 tune, 1\xE2\x80\x93" "9 mute a voice, 0 all voices on.<br><br>"
             "The C64 runs on the original ROMs when they are found (ROMs\xE2\x80\xA6), otherwise on the free MEGA65 Open ROMs; tunes that need the original "
             "KERNAL routines may not play on those. Music collections: the High Voltage SID Collection has more than 60,000 tunes.");
  }
};

}  // namespace

int main(int argc, char** argv) {
  static app::Config cfg;
  cfg.id = "sid-player"; cfg.exe = "sidplayer"; cfg.title = "SID Player"; cfg.bin = "SIDPlayer"; cfg.version = PT_VERSION;
  cfg.suite = "C64-Tools";
  cfg.about = "Plays C64 music (PSID and RSID files) on an emulated C64 and shows the SID chip at work: oscilloscopes, notes, filter, registers and a tracker log.";
  cfg.w = 1500; cfg.h = 980; cfg.minW = 1150; cfg.minH = 720;
  static SidPlayerTool t;
  return app::run(cfg, t, argc, argv);
}
