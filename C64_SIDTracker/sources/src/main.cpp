// SID Tracker: compose music for the SID chip of the C64. Notes go into patterns for the three voices, the order
// list lines the patterns up and instruments shape the sound. The song plays on an emulated C64 and is saved as a
// SID file, as a C64 program or as a WAV file.
#include "app.h"
#include "c64host.h"
#include "demosongs.h"
#include "engine.h"
#include "romui.h"
#include "roms.h"
#include "song.h"
#include "ui.h"
#include "imgui_stdlib.h"
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstring>
#include <map>
#include <cstdio>
#include <cstdlib>

namespace {

using S = std::string;
using namespace trk;
static const ImU32 VCOL[3] = { IM_COL32(255, 122, 92, 255), IM_COL32(79, 214, 138, 255), IM_COL32(90, 174, 255, 255) };
static const ImU32 PANEL = IM_COL32(13, 18, 32, 255);
static const char* HEX = "0123456789ABCDEF";

S hexs(int v, int n) { char b[16]; snprintf(b, sizeof b, "%0*X", n, v & ((1 << (4 * n)) - 1)); return b; }
S thousands(int v) { S s = std::to_string(v); for (int i = (int)s.size() - 3; i > 0; i -= 3) s.insert((size_t)i, ","); return s; }

// note keys like on a piano: the bottom row from Z, the row above from Q (semitones above the octave)
struct NoteKey { ImGuiKey key; int semi; };
static const NoteKey NOTE_KEYS[] = {
  { ImGuiKey_Z, 0 }, { ImGuiKey_S, 1 }, { ImGuiKey_X, 2 }, { ImGuiKey_D, 3 }, { ImGuiKey_C, 4 }, { ImGuiKey_V, 5 }, { ImGuiKey_G, 6 },
  { ImGuiKey_B, 7 }, { ImGuiKey_H, 8 }, { ImGuiKey_N, 9 }, { ImGuiKey_J, 10 }, { ImGuiKey_M, 11 }, { ImGuiKey_Comma, 12 }, { ImGuiKey_L, 13 },
  { ImGuiKey_Period, 14 }, { ImGuiKey_Semicolon, 15 }, { ImGuiKey_Slash, 16 },
  { ImGuiKey_Q, 12 }, { ImGuiKey_2, 13 }, { ImGuiKey_W, 14 }, { ImGuiKey_3, 15 }, { ImGuiKey_E, 16 }, { ImGuiKey_R, 17 }, { ImGuiKey_5, 18 },
  { ImGuiKey_T, 19 }, { ImGuiKey_6, 20 }, { ImGuiKey_Y, 21 }, { ImGuiKey_7, 22 }, { ImGuiKey_U, 23 }, { ImGuiKey_I, 24 }, { ImGuiKey_9, 25 },
  { ImGuiKey_O, 26 }, { ImGuiKey_0, 27 }, { ImGuiKey_P, 28 },
};
static const char* CMD_TEXT[16] = {
  "", "slide up by $xx per frame", "slide down by $xx per frame", "slide to the note, speed $xx", "vibrato: speed x, depth y",
  "attack x, decay y", "sustain x, release y", "waveform $xx", "arpeggio: +x and +y semitones", "pulse width $xx \xC3\x97 16",
  "filter cutoff $xx", "filter resonance x, type y", "volume", "filter sweep", "", "speed: $xx frames per row"
};
struct WaveName { int v; const char* name; };
static const WaveName WAVES[] = { { 0, "keep" }, { 1, "Triangle" }, { 2, "Sawtooth" }, { 4, "Pulse" }, { 8, "Noise" }, { 3, "Tri + saw" },
                                  { 5, "Tri + pulse" }, { 6, "Saw + pulse" }, { 7, "Tri + saw + pulse" }, { 16, "none" } };
static const int ADS_MS[16] = { 2, 8, 16, 24, 38, 56, 68, 80, 100, 250, 500, 800, 1000, 3000, 5000, 8000 };

struct Cursor { int v = 0, f = 0, r = 0; };
struct Sel { int r0 = 0, r1 = 0, v0 = 0, v1 = 0; };
enum Focus { F_NONE, F_PATTERN, F_ORDER };

struct TrackerTool : app::Tool {
  roms::Set romset;
  romui::Window romWin;
  Engine E;
  Song song;
  S path;                                   // the file the song was opened from or saved to
  // history
  struct Snap { Song s; };
  std::vector<Song> undoStack, redoStack;
  double lastCp = 0; S lastLabel;
  // editing
  int pos = 0, ins = 1, oct = 3, step = 1;
  Cursor cur;
  bool hasSel = false, hasAnchor = false; Sel sel; Cursor anchor;
  bool follow = true, writeKeys = false;
  std::vector<std::vector<Row>> clip;
  bool mute[3] = { false, false, false }; int solo = -1;
  std::map<int, int> held;                 // ImGuiKey -> voice of the notes that sound while a key is held
  std::map<int, int> heldNote;             // ImGuiKey -> note (for the piano)
  Focus focus = F_PATTERN;
  bool dragSel = false, scrollToCursor = true, scrollCenter = false;
  int playPos = -1, playRow = -1, lastPos = -1, lastRow = -1;
  int pianoDown = 0;
  int volume = 80;
  // size of the music, built when the song changed
  S sizeInfo; bool sizeBad = false; int buildGen = -1, gen = 0;
  double saveAt = -1;
  bool exportOpen = false; int wavLoops = 0; S exMsg; bool exBad = false;
  std::vector<float> scopeBuf = std::vector<float>(2048, 0.0f);
  // test arguments
  S argOpen, argPlay; bool argDemo = false, argsDone = false; double argSecs = 0; int argPos = -1, argRow = -1, argIns = -1, argField = -1, argVoice = -1;
  bool argExport = false, argSel = false;
  std::vector<S> dropped;

  // ---------------------------------------------------------------- start
  void init() override {
    romset = roms::find();
    E.setRoms(romset.c64);
    oct = std::clamp((int)app::store::getNum("octave", 3), 0, 7);
    step = std::clamp((int)app::store::getNum("step", 1), 0, 16);
    follow = app::store::getNum("follow", 1) != 0;
    writeKeys = app::store::getNum("writeKeys", 0) != 0;
    volume = std::clamp((int)app::store::getNum("volume", 80), 0, 100);
    E.volume = volume / 100.0f;
    romWin.drive = false;
    romWin.onChange = [this]() { romset = roms::find(); E.setRoms(romset.c64); app::toast(romset.summary()); };
    E.onError = [](const S& m) { app::toast(m, true); };
    E.onStop = [this]() { playPos = playRow = -1; };
    S text;
    bool ok = false;
    if (app::readText(app::prefDir() + "/autosave.json", text)) {
      try { song = fromJSON(text); ok = true; } catch (Error&) {}
    }
    if (!ok) song = fromJSON(SONG_DEMO);
    path = app::store::get("songPath", "");
    afterLoad();
  }
  void shutdown() override { autosave(); E.stop(); E.wavFinish(); }
  bool canClose() override { autosave(); return true; }
  bool arg(const S& a, const S& v) override {
    if (a == "--open") { argOpen = v; return true; }
    if (a == "--demo") { argDemo = v != "0"; return true; }
    if (a == "--play") { argPlay = v; return true; }
    if (a == "--secs") { argSecs = atof(v.c_str()); return true; }
    if (a == "--pos") { argPos = atoi(v.c_str()); return true; }
    if (a == "--row") { argRow = atoi(v.c_str()); return true; }
    if (a == "--ins") { argIns = atoi(v.c_str()); return true; }
    if (a == "--voice") { argVoice = atoi(v.c_str()); return true; }
    if (a == "--field") { argField = atoi(v.c_str()); return true; }
    if (a == "--export") { argExport = v != "0"; return true; }
    if (a == "--select") { argSel = v != "0"; return true; }
    return false;
  }
  void drop(const S& f) override { dropped.push_back(f); app::wake(); }
  void applyArgs() {
    if (argsDone) return;
    argsDone = true;
    if (argDemo) { song = fromJSON(SONG_DEMO); afterLoad(); }
    if (!argOpen.empty()) openPath(argOpen);
    if (argPos >= 0) selectPos(argPos);
    if (argIns > 0) selectIns(argIns);
    if (argVoice >= 0) cur.v = std::clamp(argVoice, 0, 2);
    if (argField >= 0) cur.f = std::clamp(argField, 0, 5);
    if (argRow >= 0) cur.r = std::clamp(argRow, 0, song.rows - 1);
    if (argSel) { hasSel = true; sel = { cur.r, std::min(song.rows - 1, cur.r + 7), 0, 1 }; }
    if (argExport) exportOpen = true;
    if (!argPlay.empty()) {
      if (argPlay == "pattern") playHow(pos, 0, true);
      else if (argPlay == "here") playHow(pos, cur.r, false);
      else playHow(0, 0, false);
      if (argSecs > 0) E.skip(argSecs);   // jump ahead at once (for the test pictures)
    }
  }

  // ---------------------------------------------------------------- history and saving
  void checkpoint(const S& label, bool merge = false) {
    double now = app::now();
    if (merge && label == lastLabel && now - lastCp < 1.2) { lastCp = now; return; }
    undoStack.push_back(song);
    if (undoStack.size() > 150) undoStack.erase(undoStack.begin());
    redoStack.clear(); lastCp = now; lastLabel = label;
  }
  void undo() {
    if (undoStack.empty()) return;
    redoStack.push_back(song); song = undoStack.back(); undoStack.pop_back(); lastLabel.clear();
    afterLoad();
  }
  void redo() {
    if (redoStack.empty()) return;
    undoStack.push_back(song); song = redoStack.back(); redoStack.pop_back(); lastLabel.clear();
    afterLoad();
  }
  void changed() {
    E.changed(song);
    gen++;
    clampState();
    saveAt = app::now() + 0.7;
    app::wakeAfter(0.75);
  }
  void autosave() {
    app::writeText(app::prefDir() + "/autosave.json", toJSON(song));
    saveAt = -1;
  }
  void clampState() {
    pos = std::clamp(pos, 0, (int)song.order.size() - 1);
    ins = std::clamp(ins, 1, (int)song.instruments.size());
    cur.r = std::clamp(cur.r, 0, song.rows - 1);
    if (hasSel) { sel.r1 = std::min(sel.r1, song.rows - 1); sel.r0 = std::min(sel.r0, sel.r1); }
  }
  void afterLoad() {
    hasSel = false;
    E.setModel(song.model);
    changed();
    app::setTitleSuffix(song.name.empty() ? S("Untitled") : song.name);
  }
  void updateSize() {
    if (buildGen == gen) return;
    buildGen = gen;
    try {
      Build b = build(song);
      sizeInfo = "Player " + thousands((int)b.bytes.size() - b.dataSize) + " + song " + thousands(b.dataSize) + " bytes  \xC2\xB7  $" + hexs(b.load, 4) + "\xE2\x80\x93$" + hexs(b.end, 4);
      sizeBad = false;
    } catch (Error& e) { sizeInfo = e.what(); sizeBad = true; }
  }

  // ---------------------------------------------------------------- files
  S fileBase() const {
    S b, n = song.name;
    for (unsigned char c : n) {
      if (isalnum(c) || c == '-' || c == '_') b += (char)tolower(c);
      else if (c == ' ' && !b.empty() && b.back() != '-') b += '-';
    }
    while (!b.empty() && b.back() == '-') b.pop_back();
    return b.empty() ? S("song") : b;
  }
  void openPath(const S& f) {
    S t;
    if (!app::readText(f, t)) { app::toast(app::baseName(f) + " could not be read.", true); return; }
    try {
      Song s = fromJSON(t);
      E.stop();
      checkpoint("Open");
      song = s; path = f; app::store::set("songPath", path);
      afterLoad();
      app::toast("Opened " + app::baseName(f));
    } catch (Error& e) { app::toast(e.what(), true); }
  }
  void openDialog() {
    app::openFile({ { "SID Tracker songs", "json;c64trk" } }, [this](std::vector<S> f) { if (!f.empty()) openPath(f[0]); }, false, "song");
  }
  void saveTo(const S& f) {
    if (app::writeText(f, toJSON(song))) { path = f; app::store::set("songPath", path); app::toast("Saved " + app::baseName(f)); }
    else app::toast(app::baseName(f) + " could not be saved.", true);
  }
  void saveSong(bool as) {
    if (!as && !path.empty()) { saveTo(path); return; }
    app::saveFile({ { "SID Tracker song", "json" } }, fileBase() + ".json", [this](S f) {
      if (f.empty()) return;
      if (app::extLower(f) != "json" && app::extLower(f) != "c64trk") f += ".json";
      saveTo(f);
    }, "song");
  }
  void newSong(bool demo) {
    E.stop();
    checkpoint(demo ? "Demo song" : "New song");
    song = fromJSON(demo ? SONG_DEMO : SONG_FRESH);
    path.clear(); app::store::set("songPath", "");
    afterLoad();
    app::toast(demo ? "The demo song. Undo brings your song back." : "A new song. Undo brings the old one back.");
  }
  void exportFile(const char* what) {
    Bytes data;
    S ext = what[0] == 's' ? ".sid" : what[0] == 'p' ? "-music.prg" : ".prg";
    try { data = what[0] == 's' ? psid(song) : what[0] == 'p' ? prg(song) : runnable(song); }
    catch (Error& e) { exMsg = e.what(); exBad = true; app::toast(e.what(), true); return; }
    exMsg.clear();
    const char* fname = what[0] == 's' ? "SID files" : "C64 programs";
    const char* fext = what[0] == 's' ? "sid" : "prg";
    app::saveFile({ { fname, fext } }, fileBase() + ext, [data, fext](S f) {
      if (f.empty()) return;
      if (app::extLower(f) != fext) f += S(".") + fext;
      if (app::writeFile(f, data.data(), data.size())) app::toast("Saved " + app::baseName(f));
      else app::toast(app::baseName(f) + " could not be saved.", true);
    }, "export");
  }
  void exportWav(int loops) {
    if (E.wavBusy()) return;
    E.renderWav(song, loops);
    exMsg = "Making the sound file \xE2\x80\xA6"; exBad = false;
  }
  void checkWav() {
    if (E.wavBusy() && !E.wavDone) { exMsg = "Making the sound file \xE2\x80\xA6 " + std::to_string((int)std::max(0.0f, E.wavSeconds.load())) + " s"; return; }
    if (!E.wavDone) return;
    E.wavDone = false;
    E.wavFinish();
    if (!E.wavError.empty()) { exMsg = E.wavError; exBad = true; return; }
    exMsg.clear();
    auto data = std::make_shared<std::vector<uint8_t>>(std::move(E.wavData));
    app::saveFile({ { "WAV sound", "wav" } }, fileBase() + ".wav", [data](S f) {
      if (f.empty()) return;
      if (app::extLower(f) != "wav") f += ".wav";
      if (app::writeFile(f, data->data(), data->size())) app::toast("Saved " + app::baseName(f));
      else app::toast(app::baseName(f) + " could not be saved.", true);
    }, "wav");
  }

  // ---------------------------------------------------------------- song helpers
  Pattern& patOf(int v, int p = -1) { return song.patterns[song.order[p < 0 ? pos : p].p[v]]; }
  Instrument& curIns() { return song.instruments[ins - 1]; }
  int usage(int p) const { int n = 0; for (auto& o : song.order) for (int q : o.p) if (q == p) n++; return n; }
  static bool isEmpty(const Pattern& p) { for (auto& r : p) if (r[0] || r[1] || r[2] || r[3]) return false; return true; }
  int freePattern(bool test) {
    for (int i = 0; i < (int)song.patterns.size(); i++) if (!usage(i) && isEmpty(song.patterns[i])) return i;
    if ((int)song.patterns.size() >= MAXPAT) return -1;
    if (test) return (int)song.patterns.size();
    song.patterns.push_back(emptyRows());
    return (int)song.patterns.size() - 1;
  }
  void selectPos(int p) {
    p = std::clamp(p, 0, (int)song.order.size() - 1);
    if (p == pos) return;
    pos = p; hasSel = false; scrollToCursor = true;
  }
  void selectIns(int n) { ins = std::clamp(n, 1, (int)song.instruments.size()); }
  void setOctave(int o) { oct = std::clamp(o, 0, 7); app::store::setNum("octave", oct); }

  // ---------------------------------------------------------------- order list
  void ordRepeat() {
    if ((int)song.order.size() >= MAXPOS) return;
    checkpoint("Add position");
    Pos o = song.order[pos];
    song.order.insert(song.order.begin() + pos + 1, o);
    if (song.loop > pos) song.loop++;
    pos++; changed();
  }
  void ordNew() {
    if ((int)song.order.size() >= MAXPOS) return;
    std::vector<int> free;
    for (int i = 0; i < (int)song.patterns.size() && free.size() < 3; i++) if (!usage(i) && isEmpty(song.patterns[i])) free.push_back(i);
    if ((int)free.size() + (MAXPAT - (int)song.patterns.size()) < 3) { app::toast("There is no room for more patterns (128 at most).", true); return; }
    checkpoint("Add position");
    while (free.size() < 3) { song.patterns.push_back(emptyRows()); free.push_back((int)song.patterns.size() - 1); }
    Pos o; o.p = { free[0], free[1], free[2] };
    song.order.insert(song.order.begin() + pos + 1, o);
    if (song.loop > pos) song.loop++;
    pos++; changed();
  }
  void ordDel() {
    if (song.order.size() < 2) return;
    checkpoint("Remove position");
    song.order.erase(song.order.begin() + pos);
    if (song.loop > pos || song.loop >= (int)song.order.size()) song.loop = std::max(0, song.loop - 1);
    pos = std::min(pos, (int)song.order.size() - 1); changed();
  }
  void movePos(int d) {
    int j = pos + d;
    if (j < 0 || j >= (int)song.order.size()) return;
    checkpoint("Move position");
    std::swap(song.order[pos], song.order[j]);
    if (song.loop == pos) song.loop = j; else if (song.loop == j) song.loop = pos;
    pos = j; changed();
  }

  // ---------------------------------------------------------------- pattern editing
  bool samePatternTwice() { auto& p = song.order[pos].p; return p[0] == p[1] || p[1] == p[2] || p[0] == p[2]; }
  void setCell(int v, int r, const std::function<void(Row&)>& fn, const S& label) {
    checkpoint(label, label == "Type");
    fn(patOf(v)[r]);
    changed();
  }
  void moveCur(int dr, int dv, int df, bool extend) {
    int rows = song.rows;
    if (extend) { if (!hasAnchor) { hasAnchor = true; anchor = cur; } }
    else { hasAnchor = false; hasSel = false; }
    if (df) {
      cur.f += df;
      if (cur.f > 5) { cur.f = 0; cur.v = (cur.v + 1) % 3; }
      if (cur.f < 0) { cur.f = 5; cur.v = (cur.v + 2) % 3; }
    }
    if (dv) cur.v = (cur.v + dv + 3) % 3;
    if (dr) cur.r = ((cur.r + dr) % rows + rows) % rows;
    if (extend) { hasSel = true; sel = { std::min(anchor.r, cur.r), std::max(anchor.r, cur.r), std::min(anchor.v, cur.v), std::max(anchor.v, cur.v) }; }
    scrollToCursor = true;
  }
  void enterNote(int n) {
    int v = cur.v, r = cur.r, i = ins;
    setCell(v, r, [n, i](Row& row) { row[0] = n; if (n != NOTE_OFF && n) row[1] = i; }, "Note");
    if (step) moveCur(step, 0, 0, false);
  }
  void enterHex(int d) {
    int f = cur.f;
    setCell(cur.v, cur.r, [f, d](Row& row) {
      if (f == 1) row[1] = std::min(MAXINS, (d << 4) | (row[1] & 15));
      else if (f == 2) row[1] = std::min(MAXINS, (row[1] & 0xF0) | d);
      else if (f == 3) row[2] = d;
      else if (f == 4) row[3] = (d << 4) | (row[3] & 15);
      else if (f == 5) row[3] = (row[3] & 0xF0) | d;
    }, "Type");
    if (f == 1 || f == 4 || f == 3) { cur.f++; scrollToCursor = true; }
    else { cur.f--; moveCur(step, 0, 0, false); }
  }
  void clearField() {
    if (hasSel) { clearSel(); return; }
    int f = cur.f;
    setCell(cur.v, cur.r, [f](Row& row) {
      if (f == 0) { row[0] = 0; row[1] = 0; }
      else if (f <= 2) row[1] = 0;
      else { row[2] = 0; row[3] = 0; }
    }, "Clear");
    moveCur(step, 0, 0, false);
  }
  void shiftRows(bool insRow) {
    checkpoint(insRow ? "Insert row" : "Remove row");
    Pattern& p = patOf(cur.v);
    int rows = song.rows;
    if (insRow) { p.erase(p.begin() + rows - 1); p.insert(p.begin() + cur.r, Row{ 0, 0, 0, 0 }); }
    else { p.erase(p.begin() + cur.r); p.insert(p.begin() + rows - 1, Row{ 0, 0, 0, 0 }); }
    changed();
  }
  Sel area() const { return hasSel ? sel : Sel{ 0, song.rows - 1, cur.v, cur.v }; }
  void copySel() {
    Sel a = area();
    clip.clear();
    for (int v = a.v0; v <= a.v1; v++) clip.emplace_back(patOf(v).begin() + a.r0, patOf(v).begin() + a.r1 + 1);
    app::toast("Copied " + std::to_string(a.r1 - a.r0 + 1) + " rows of " + std::to_string(clip.size()) + (clip.size() > 1 ? " voices" : " voice"));
  }
  void clearSel() {
    Sel a = area();
    checkpoint("Clear");
    for (int v = a.v0; v <= a.v1; v++) for (int r = a.r0; r <= a.r1; r++) patOf(v)[r] = Row{ 0, 0, 0, 0 };
    changed();
  }
  void paste() {
    if (clip.empty()) { app::toast("Copy something first."); return; }
    checkpoint("Paste");
    for (size_t k = 0; k < clip.size(); k++) {
      int v = cur.v + (int)k; if (v > 2) break;
      for (size_t i = 0; i < clip[k].size(); i++) if (cur.r + (int)i < song.rows) patOf(v)[cur.r + i] = clip[k][i];
    }
    changed();
  }
  void transpose(int d) {
    Sel a = area();
    std::map<int, bool> seen;
    checkpoint("Transpose");
    for (int v = a.v0; v <= a.v1; v++) {
      int pn = song.order[pos].p[v];
      if (seen[pn] && !hasSel) continue;
      seen[pn] = true;
      for (int r = a.r0; r <= a.r1; r++) {
        Row& row = patOf(v)[r];
        if (row[0] >= 1 && row[0] <= 95) row[0] = std::clamp(row[0] + d, 1, 95);
      }
    }
    changed();
  }

  // notes that sound while a key is held (when the song does not play)
  void noteOn(int key, int v, int n) {
    if (E.playing()) return;
    held[key] = v; heldNote[key] = n;
    E.jam(song, v, n, ins);
  }
  void noteOff(int key) {
    auto it = held.find(key);
    if (it == held.end()) return;
    int v = it->second;
    held.erase(it); heldNote.erase(key);
    for (auto& h : held) if (h.second == v) return;
    E.release(v);
  }
  void releaseAll() { auto h = held; for (auto& k : h) noteOff(k.first); }

  // ---------------------------------------------------------------- playing
  void playHow(int p, int r, bool pattern) {
    releaseAll();
    E.setModel(song.model);
    E.play(song, p, r, pattern);
    lastPos = lastRow = -1;
  }
  void stop() { E.stop(); playPos = playRow = -1; }
  void togglePlayHere() { if (E.playing()) stop(); else playHow(pos, cur.r, false); }
  void applyMute() {
    int mask = 0;
    for (int v = 0; v < 3; v++) if (solo >= 0 ? v != solo : mute[v]) mask |= 1 << v;
    E.setMute(mask);
  }
  void followSong() {
    int p, r;
    if (!E.position(p, r)) { if (!E.playing()) playPos = playRow = -1; return; }
    playPos = p; playRow = r;
    if (p == lastPos && r == lastRow) return;
    lastPos = p; lastRow = r;
    if (follow && p != pos && p < (int)song.order.size()) { pos = p; hasSel = false; }
    if (p == pos && follow) { cur.r = std::min(r, song.rows - 1); scrollToCursor = true; scrollCenter = true; }
  }

  // ---------------------------------------------------------------- menus
  void menuFile() override {
    if (ImGui::MenuItem("New song")) newSong(false);
    if (ImGui::MenuItem("Open\xE2\x80\xA6", "Ctrl+O")) openDialog();
    if (ImGui::MenuItem("Save song", "Ctrl+S")) saveSong(false);
    if (ImGui::MenuItem("Save song as\xE2\x80\xA6")) saveSong(true);
    if (ImGui::MenuItem("Demo song")) newSong(true);
    ImGui::Separator();
    if (ImGui::MenuItem("Export\xE2\x80\xA6")) exportOpen = true;
    if (ImGui::MenuItem("Export SID file\xE2\x80\xA6")) exportFile("sid");
    if (ImGui::MenuItem("Export music for own programs (.prg)\xE2\x80\xA6")) exportFile("prg");
    if (ImGui::MenuItem("Export program to RUN (.prg)\xE2\x80\xA6")) exportFile("run");
    if (ImGui::MenuItem("Export WAV (the song once)\xE2\x80\xA6", nullptr, false, !E.wavBusy())) exportWav(1);
    if (ImGui::MenuItem("Export WAV (twice, fading out)\xE2\x80\xA6", nullptr, false, !E.wavBusy())) exportWav(2);
    ImGui::Separator();
    if (ImGui::MenuItem("C64 ROMs\xE2\x80\xA6")) romWin.open = true;
    ImGui::Separator();
  }
  void menus() override {
    if (ImGui::BeginMenu("Edit")) {
      if (ImGui::MenuItem("Undo", "Ctrl+Z", false, !undoStack.empty())) undo();
      if (ImGui::MenuItem("Redo", "Ctrl+Y", false, !redoStack.empty())) redo();
      ImGui::Separator();
      if (ImGui::MenuItem("Copy", "Ctrl+C")) copySel();
      if (ImGui::MenuItem("Cut", "Ctrl+X")) { copySel(); clearSel(); }
      if (ImGui::MenuItem("Paste", "Ctrl+V")) paste();
      if (ImGui::MenuItem("Select the voice", "Ctrl+A")) selectVoice();
      ImGui::Separator();
      if (ImGui::MenuItem("Transpose a semitone up", "Ctrl+F2")) transpose(1);
      if (ImGui::MenuItem("Transpose a semitone down", "Ctrl+F1")) transpose(-1);
      if (ImGui::MenuItem("Transpose an octave up")) transpose(12);
      if (ImGui::MenuItem("Transpose an octave down")) transpose(-12);
      ImGui::Separator();
      if (ImGui::MenuItem("Insert row", "Insert")) shiftRows(true);
      if (ImGui::MenuItem("Remove row", "Backspace")) shiftRows(false);
      if (ImGui::MenuItem("Clear", "Delete")) clearSel();
      ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Play")) {
      if (ImGui::MenuItem("Play song", "F5")) playHow(0, 0, false);
      if (ImGui::MenuItem("Play from the cursor", "F6")) playHow(pos, cur.r, false);
      if (ImGui::MenuItem("Loop position", "F7")) playHow(pos, 0, true);
      if (ImGui::MenuItem("Stop", "F8", false, E.mode != Engine::OFF)) stop();
      ImGui::Separator();
      if (ImGui::MenuItem("Follow the song", nullptr, follow)) { follow = !follow; app::store::setNum("follow", follow); }
      ImGui::EndMenu();
    }
  }
  void selectVoice() { hasAnchor = true; anchor = { cur.v, 0, 0 }; hasSel = true; sel = { 0, song.rows - 1, cur.v, cur.v }; }

  // ---------------------------------------------------------------- frame
  void tick() override { E.feed(); }
  void frame() override {
    applyArgs();
    if (!dropped.empty()) { auto d = std::move(dropped); dropped.clear(); openPath(d[0]); }
    if (saveAt > 0 && app::now() >= saveAt) autosave();
    checkWav();
    E.feed();
    followSong();
    if (E.mode != Engine::OFF || E.wavBusy()) app::animate();
    updateSize();
    bool clickedSomewhere = ImGui::IsMouseClicked(0);
    focusHit = false;
    sidebar();
    ui::beginView(false, false);
    toolbar();
    float W = ImGui::GetContentRegionAvail().x, H = ImGui::GetContentRegionAvail().y;
    float rw = std::clamp(W * 0.3f, ui::s(320), ui::s(380));
    ImGui::BeginChild("##patcol", ImVec2(W - rw, H), 0, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    patternColumn();
    ImGui::EndChild();
    ImGui::SameLine(0, 0);
    instrumentPanel(rw, H);
    ui::endView();
    exportDialog();
    romWin.draw(romset);
    if (clickedSomewhere && !focusHit) focus = F_NONE;
    bool typing = ImGui::GetIO().WantTextInput && !(focus == F_PATTERN);
    c64h::captureKeyboard(focus == F_PATTERN && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel) && !ImGui::IsAnyItemActive());
    keys(typing);
  }
  bool focusHit = false;

  // ---------------------------------------------------------------- toolbar
  bool modeButton(const char* label, bool on, bool primary, const char* tip) {
    if (on) ImGui::PushStyleColor(ImGuiCol_Button, app::col4(app::theme().accent));
    bool r = ui::button(label, primary && !on);
    if (on) ImGui::PopStyleColor();
    if (ImGui::IsItemHovered()) ui::tooltip(tip);
    return r;
  }
  void toolbar() {
    const auto& th = app::theme();
    ui::beginToolbar();
    if (modeButton("Play song", false, true, "Play the song from the start (F5)")) playHow(0, 0, false);
    ImGui::SameLine();
    if (modeButton("From the cursor", E.mode == Engine::SONG, false, "Play the song from the cursor (F6, or Space)")) playHow(pos, cur.r, false);
    ImGui::SameLine();
    if (modeButton("Loop position", E.mode == Engine::PATTERN, false, "Play the patterns of this position again and again (F7)")) playHow(pos, 0, true);
    ImGui::SameLine();
    if (modeButton("Stop", false, false, "Stop (F8 or Esc)")) stop();
    ImGui::SameLine(0, ui::s(16));
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(app::col4(th.inkSoft), "Pos");
    ImGui::SameLine(0, ui::s(4));
    ImGui::PushFont(app::fontMono, 0);
    ImGui::TextUnformatted(playPos >= 0 ? hexs(playPos, 2).c_str() : "--");
    ImGui::PopFont();
    ImGui::SameLine(0, ui::s(10));
    ImGui::TextColored(app::col4(th.inkSoft), "Row");
    ImGui::SameLine(0, ui::s(4));
    ImGui::PushFont(app::fontMono, 0);
    ImGui::TextUnformatted(playRow >= 0 ? hexs(playRow, 2).c_str() : "--");
    ImGui::PopFont();
    ImGui::SameLine(0, ui::s(20));
    ImGui::TextColored(app::col4(th.inkSoft), "Octave");
    ImGui::SameLine(0, ui::s(6));
    ImGui::SetNextItemWidth(ui::s(56));
    int o = oct;
    if (ImGui::Combo("##oct", &o, "0\0" "1\0" "2\0" "3\0" "4\0" "5\0" "6\0" "7\0")) setOctave(o);
    if (ImGui::IsItemHovered()) ui::tooltip("Octave of the note keys (* and / on the number pad)");
    ImGui::SameLine(0, ui::s(12));
    ImGui::TextColored(app::col4(th.inkSoft), "Step");
    ImGui::SameLine(0, ui::s(6));
    ImGui::SetNextItemWidth(ui::s(40));
    int st = step;
    if (ImGui::InputInt("##step", &st, 0, 0)) { step = std::clamp(st, 0, 16); app::store::setNum("step", step); }
    if (ImGui::IsItemHovered()) ui::tooltip("Rows the cursor moves after a note");
    ImGui::SameLine(0, ui::s(12));
    if (ui::check("Follow", follow)) app::store::setNum("follow", follow);
    if (ImGui::IsItemHovered()) ui::tooltip("The pattern follows the song while it plays");
    ImGui::SameLine(0, ui::s(12));
    ImGui::SetNextItemWidth(ui::s(110));
    if (ImGui::SliderInt("##vol", &volume, 0, 100, "Volume %d %%")) { E.setVolume(volume / 100.0f); app::store::setNum("volume", volume); }
    float bw = ImGui::CalcTextSize("Export\xE2\x80\xA6").x + ImGui::GetStyle().FramePadding.x * 2 + ui::s(8);
    float right = ImGui::GetWindowContentRegionMax().x - bw;
    ImGui::SameLine();
    if (ImGui::GetCursorPosX() <= right) {
      ImGui::SetCursorPosX(right);
      if (ui::button("Export\xE2\x80\xA6", true)) exportOpen = true;
    }
    ui::endToolbar();
  }

  // ---------------------------------------------------------------- sidebar: song and order list
  bool textField(const char* label, S& value, const char* id) {
    S v = value;
    if (ui::field(label, v)) {
      checkpoint(id, true);
      value = v.size() > 32 ? cutUtf8(v, 32) : v;
      changed();
      return true;
    }
    return false;
  }
  static S cutUtf8(const S& s, size_t n) {
    size_t i = 0, k = 0;
    while (i < s.size() && k < n) { unsigned char c = s[i]; i += c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4; k++; }
    return s.substr(0, std::min(i, s.size()));
  }
  void sidebar() {
    const auto& th = app::theme();
    ui::beginSidebar(300);
    if (ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows)) {}
    float w = ImGui::GetContentRegionAvail().x;
    ui::section("Song", true);
    if (textField("Title", song.name, "s-name")) app::setTitleSuffix(song.name.empty() ? S("Untitled") : song.name);
    textField("Author", song.author, "s-author");
    textField("Released", song.released, "s-released");
    ui::beginFields(ui::s(120));
    ui::nextField();
    int v = song.speed;
    if (ui::integer("Speed", v, 1, 31, song.speed)) { checkpoint("s-speed"); song.speed = v; changed(); }
    if (ImGui::IsItemHovered()) ui::tooltip("Frames per row at the start of the song (command F changes it)");
    ui::nextField();
    v = song.rows;
    if (ui::integer("Rows", v, 1, 64, song.rows)) { checkpoint("s-rows"); song.rows = v; cur.r = std::min(cur.r, v - 1); hasSel = false; changed(); }
    if (ImGui::IsItemHovered()) ui::tooltip("Rows in every pattern");
    ui::nextField();
    int mi = song.multi - 1;
    if (ui::combo("Calls per frame", mi, { "1", "2", "3", "4" })) { checkpoint("multi"); song.multi = mi + 1; changed(); }
    if (ImGui::IsItemHovered()) ui::tooltip("How often the music is played in a frame (CIA timer)");
    ui::nextField();
    int md = song.model == 8580 ? 1 : 0;
    if (ui::combo("SID chip", md, { "6581 (old)", "8580 (new)" })) { checkpoint("model"); song.model = md ? 8580 : 6581; E.setModel(song.model); changed(); }
    ui::endFields();
    S la = hexs(song.load, 4);
    ImGui::PushID("load");
    bool badLoad = false;
    if (ui::field("Load address (hex)", la, nullptr, 0, false, "Where the player and the song go in the C64 memory ($0800\xE2\x80\x93$F000)")) {}
    if (ImGui::IsItemDeactivatedAfterEdit()) {
      S t = la; if (!t.empty() && t[0] == '$') t = t.substr(1);
      char* end = nullptr;
      long a = strtol(t.c_str(), &end, 16);
      if (t.empty() || *end || a < 0x0800 || a > 0xF000) { app::toast("The load address goes from $0800 to $F000.", true); badLoad = true; }
      else if ((a & 0xFF00) != song.load) { checkpoint("load"); song.load = (int)a & 0xFF00; changed(); }
    }
    (void)badLoad;
    ImGui::PopID();
    ImGui::PushStyleColor(ImGuiCol_Text, app::col4(sizeBad ? th.bad : th.inkSoft));
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + w);
    ImGui::TextUnformatted(sizeInfo.c_str());
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();

    ui::section("Order list");
    orderList(w);
    float bh = ImGui::GetFrameHeight(), gap = ui::s(4);
    float bw2 = (w - 3 * bh - 4 * gap) / 2;
    ImGui::BeginDisabled((int)song.order.size() >= MAXPOS);
    if (ui::button("Repeat", false, bw2)) ordRepeat();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ui::tooltip("New position after this one, with the same patterns");
    ImGui::SameLine(0, gap);
    if (ui::button("New", false, bw2)) ordNew();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ui::tooltip("New position after this one, with new empty patterns");
    ImGui::EndDisabled();
    ImGui::SameLine(0, gap);
    ImGui::BeginDisabled(pos == 0);
    if (arrowButton("##up", 0)) movePos(-1);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ui::tooltip("Move the position up");
    ImGui::EndDisabled();
    ImGui::SameLine(0, gap);
    ImGui::BeginDisabled(pos >= (int)song.order.size() - 1);
    if (arrowButton("##down", 1)) movePos(1);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ui::tooltip("Move the position down");
    ImGui::EndDisabled();
    ImGui::SameLine(0, gap);
    ImGui::BeginDisabled(song.order.size() < 2);
    if (arrowButton("##del", 2)) ordDel();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ui::tooltip("Remove the position");
    ImGui::EndDisabled();

    ui::section(("Position " + hexs(pos, 2)).c_str());
    positionEditor(w);
    ui::endSidebar();
  }
  // small square buttons with drawn symbols: 0 up, 1 down, 2 remove, 3 minus, 4 plus
  bool arrowButton(const char* id, int kind) {
    float b = ImGui::GetFrameHeight();
    bool r = ImGui::Button(id, ImVec2(b, b));
    ImVec2 a = ImGui::GetItemRectMin(), z = ImGui::GetItemRectMax();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImU32 c = ImGui::GetColorU32(ImGuiCol_Text);
    if (kind == 2 && !ImGui::GetItemFlags()) c = app::theme().bad;
    float cx = (a.x + z.x) / 2, cy = (a.y + z.y) / 2, k = b * 0.2f, t = ui::s(1.6f);
    if (kind == 0) dl->AddTriangleFilled(ImVec2(cx - k, cy + k * 0.6f), ImVec2(cx + k, cy + k * 0.6f), ImVec2(cx, cy - k * 0.7f), c);
    else if (kind == 1) dl->AddTriangleFilled(ImVec2(cx - k, cy - k * 0.6f), ImVec2(cx + k, cy - k * 0.6f), ImVec2(cx, cy + k * 0.7f), c);
    else if (kind == 2) { dl->AddLine(ImVec2(cx - k * 0.8f, cy - k * 0.8f), ImVec2(cx + k * 0.8f, cy + k * 0.8f), c, t); dl->AddLine(ImVec2(cx - k * 0.8f, cy + k * 0.8f), ImVec2(cx + k * 0.8f, cy - k * 0.8f), c, t); }
    else { dl->AddLine(ImVec2(cx - k, cy), ImVec2(cx + k, cy), c, t); if (kind == 4) dl->AddLine(ImVec2(cx, cy - k), ImVec2(cx, cy + k), c, t); }
    return r;
  }
  void orderList(float w) {
    const auto& th = app::theme();
    float lh = ImGui::GetTextLineHeight() + ui::s(6);
    int n = (int)song.order.size();
    float h = std::min(ui::s(260), std::max(lh * 6, lh * (float)n + ui::s(30)));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, app::col4(th.bg));
    ImGui::BeginChild("##order", ImVec2(w, h), ImGuiChildFlags_Borders, 0);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImGui::PushFont(app::fontMono, 0);
    float cw = (ImGui::GetContentRegionAvail().x) / 4;
    ImVec2 p0 = ImGui::GetCursorScreenPos();
    static const char* HEAD[4] = { "Pos", "V1", "V2", "V3" };
    for (int c = 0; c < 4; c++) dl->AddText(app::fontBold, ImGui::GetFontSize() * 0.85f, ImVec2(p0.x + c * cw + ui::s(4), p0.y), c ? VCOL[c - 1] : th.inkSoft, HEAD[c]);
    ImGui::Dummy(ImVec2(0, ImGui::GetTextLineHeight() + ui::s(2)));
    for (int i = 0; i < n; i++) {
      ImGui::PushID(i);
      ImVec2 a = ImGui::GetCursorScreenPos();
      bool on = i == pos;
      if (ImGui::InvisibleButton("##r", ImVec2(cw * 4, lh))) { selectPos(i); }
      if (ImGui::IsItemClicked()) { focus = F_ORDER; focusHit = true; }
      ImVec2 z(a.x + cw * 4, a.y + lh);
      if (on) dl->AddRectFilled(a, z, ui::alpha(th.accent, 0.28f), ui::s(3));
      else if (ImGui::IsItemHovered()) dl->AddRectFilled(a, z, th.surface2, ui::s(3));
      if (i == playPos && E.playing()) dl->AddRectFilled(a, ImVec2(a.x + ui::s(3), z.y), th.ok);
      float ty = a.y + (lh - ImGui::GetTextLineHeight()) / 2;
      S pn = hexs(i, 2) + (i == song.loop ? " \xE2\x86\xBA" : "");
      dl->AddText(ImVec2(a.x + ui::s(6), ty), on ? th.ink : th.inkSoft, pn.c_str());
      for (int v = 0; v < 3; v++) {
        float x = a.x + (v + 1) * cw + ui::s(4);
        S ps = hexs(song.order[i].p[v], 2);
        dl->AddText(ImVec2(x, ty), th.ink, ps.c_str());
        int t = song.order[i].t[v];
        if (t) {
          S ts = (t > 0 ? "+" : "") + std::to_string(t);
          dl->AddText(app::fontMono, ImGui::GetFontSize() * 0.75f, ImVec2(x + ImGui::CalcTextSize("00").x + ui::s(2), ty + ui::s(3)), th.warn, ts.c_str());
        }
      }
      if (on && scrollOrder) { ImGui::SetScrollHereY(0.5f); scrollOrder = false; }
      ImGui::PopID();
    }
    ImGui::PopFont();
    ImGui::EndChild();
    ImGui::PopStyleColor();
    ImGui::TextDisabled("%d %s", n, n == 1 ? "position" : "positions");
  }
  bool scrollOrder = false;
  void positionEditor(float w) {
    const auto& th = app::theme();
    Pos& o = song.order[pos];
    float bh = ImGui::GetFrameHeight(), gap = ui::s(4);
    for (int v = 0; v < 3; v++) {
      ImGui::PushID(v);
      ImVec2 p = ImGui::GetCursorScreenPos();
      ImDrawList* dl = ImGui::GetWindowDrawList();
      dl->AddCircleFilled(ImVec2(p.x + ui::s(5), p.y + bh / 2), ui::s(4.5f), VCOL[v]);
      ImGui::SetCursorScreenPos(ImVec2(p.x + ui::s(14), p.y));
      ImGui::AlignTextToFramePadding();
      ImGui::PushFont(app::fontBold, 0);
      ImGui::Text("V%d", v + 1);
      ImGui::PopFont();
      ImGui::SameLine(ui::s(52));
      if (arrowButton("##dec", 3) && o.p[v] > 0) { checkpoint("Pattern"); o.p[v]--; changed(); }
      if (ImGui::IsItemHovered()) ui::tooltip("Pattern before");
      ImGui::SameLine(0, gap);
      S ph = hexs(o.p[v], 2);
      ImGui::SetNextItemWidth(ui::s(40));
      ImGui::PushFont(app::fontMono, 0);
      ImGui::InputText("##pat", &ph, ImGuiInputTextFlags_CharsHexadecimal | ImGuiInputTextFlags_AutoSelectAll);
      ImGui::PopFont();
      if (ImGui::IsItemHovered()) ui::tooltip("Pattern of this voice (hexadecimal)");
      if (ImGui::IsItemDeactivatedAfterEdit() && !ph.empty()) {
        int val = std::clamp((int)strtol(ph.c_str(), nullptr, 16), 0, MAXPAT - 1);
        checkpoint("Pattern");
        while ((int)song.patterns.size() <= val) song.patterns.push_back(emptyRows());
        song.order[pos].p[v] = val; changed();
      }
      ImGui::SameLine(0, gap);
      if (arrowButton("##inc", 4)) {
        int nn = o.p[v] + 1;
        if (nn < MAXPAT) {
          checkpoint("Pattern");
          if (nn >= (int)song.patterns.size()) song.patterns.push_back(emptyRows());
          song.order[pos].p[v] = nn; changed();
        }
      }
      if (ImGui::IsItemHovered()) ui::tooltip("Next pattern");
      int u = usage(song.order[pos].p[v]);
      ImGui::SameLine(0, ui::s(6));
      ImGui::AlignTextToFramePadding();
      ImGui::TextColored(app::col4(th.inkSoft), u > 1 ? "%d\xC3\x97" : "  ", u);
      if (u > 1 && ImGui::IsItemHovered()) ui::tooltip("Positions that use this pattern");
      bool can = freePattern(true) >= 0;
      float nbw = ImGui::CalcTextSize("New").x + ImGui::CalcTextSize("Copy").x + ImGui::GetStyle().FramePadding.x * 4 + gap;
      ImGui::SameLine(std::max(ImGui::GetCursorPosX(), ImGui::GetWindowContentRegionMax().x - nbw));
      ImGui::BeginDisabled(!can);
      if (ImGui::Button("New")) {
        checkpoint("New pattern");
        int f = freePattern(false);
        if (f >= 0) { song.order[pos].p[v] = f; changed(); }
      }
      if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ui::tooltip("A new empty pattern for this voice");
      ImGui::SameLine(0, gap);
      if (ImGui::Button("Copy")) {
        checkpoint("Copy pattern");
        Pattern src = song.patterns[song.order[pos].p[v]];
        int c = freePattern(false);
        if (c >= 0) {
          song.patterns[c] = src; song.order[pos].p[v] = c; changed();
          app::toast("Pattern " + hexs(c, 2) + " is a copy: changes to it stay at this position.");
        }
      }
      if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ui::tooltip("Copy to a new pattern (changes stay at this position)");
      ImGui::EndDisabled();
      // transpose
      ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ui::s(52));
      ImGui::AlignTextToFramePadding();
      ImGui::TextColored(app::col4(th.inkSoft), "Transpose");
      ImGui::SameLine(0, ui::s(8));
      ImGui::SetNextItemWidth(ui::s(110));
      int t = song.order[pos].t[v];
      if (ImGui::InputInt("##tr", &t, 1, 12)) { checkpoint("Transpose", true); song.order[pos].t[v] = std::clamp(t, -32, 31); changed(); }
      if (ImGui::IsItemHovered()) ui::tooltip("Semitones up or down for this voice at this position");
      ImGui::Dummy(ImVec2(0, ui::s(4)));
      ImGui::PopID();
    }
    bool lp = song.loop == pos;
    if (ui::check("The song loops back to here", lp)) { checkpoint("Loop"); song.loop = lp ? pos : 0; changed(); }
    (void)w;
  }

  // ---------------------------------------------------------------- pattern column
  float charW = 8, rowH = 16, cellW = 100, rnW = 30;
  void patternColumn() {
    const auto& th = app::theme();
    ImVec2 avail = ImGui::GetContentRegionAvail();
    float pad = ui::s(12);
    ImGui::SetCursorPos(ImVec2(pad, pad * 0.7f));
    float w = avail.x - pad * 2;
    if (ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) && ImGui::IsMouseClicked(0)) {
      focusHit = true;
      if (!ImGui::IsAnyItemHovered() || patternHovered) focus = F_PATTERN;
    }
    ImGui::PushFont(app::fontMono, app::fontSize * 1.12f);
    charW = ImGui::CalcTextSize("0").x;
    rowH = ImGui::GetTextLineHeight() + ui::s(3);
    rnW = charW * 2 + ui::s(16);
    ImGui::PopFont();
    float cw = (w - rnW - ui::s(14)) / 3;
    cellW = cw;
    // voice headers
    float hh = ui::s(86);
    voiceHeaders(w, hh, cw);
    float sp = ImGui::GetStyle().ItemSpacing.y;
    float pianoH = ui::s(78), bottom = ImGui::GetFrameHeight() * 2 + pianoH + ui::s(6) + sp * 5 + pad;
    float gridH = avail.y - ImGui::GetCursorPosY() - bottom;
    patternGrid(w, std::max(ui::s(120), gridH));
    patternTools(w);
    piano(w, pianoH);
    (void)th;
  }
  void voiceHeaders(float w, float h, float cw) {
    const auto& th = app::theme();
    ImVec2 p0 = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    for (int v = 0; v < 3; v++) {
      float x = p0.x + rnW + v * (cw + ui::s(7));
      ImVec2 a(x, p0.y), z(x + cw, p0.y + h);
      bool off = solo >= 0 ? v != solo : mute[v];
      dl->AddRectFilled(a, z, th.surface, ui::s(6));
      dl->AddRect(a, z, th.line, ui::s(6));
      dl->AddRectFilled(ImVec2(a.x, a.y), ImVec2(z.x, a.y + ui::s(3)), off ? ui::alpha(VCOL[v], 0.3f) : VCOL[v], ui::s(6), ImDrawFlags_RoundCornersTop);
      float lh = ImGui::GetTextLineHeight();
      float ty = a.y + ui::s(7);
      dl->AddCircleFilled(ImVec2(a.x + ui::s(12), ty + lh / 2), ui::s(4.5f), off ? th.inkSoft : VCOL[v]);
      dl->AddText(app::fontBold, ImGui::GetFontSize(), ImVec2(a.x + ui::s(22), ty), off ? th.inkSoft : th.ink, ("Voice " + std::to_string(v + 1)).c_str());
      int t = song.order[pos].t[v];
      S pt = "Pattern " + hexs(song.order[pos].p[v], 2) + (t ? (t > 0 ? " +" : " ") + std::to_string(t) : S());
      float ptw = ImGui::CalcTextSize(pt.c_str()).x;
      // mute and solo
      ImGui::SetCursorScreenPos(ImVec2(z.x - ui::s(8) - ui::s(58), ty - ui::s(1)));
      ImGui::PushID(v);
      bool mOn = mute[v] && solo < 0, sOn = solo == v;
      if (mOn) ImGui::PushStyleColor(ImGuiCol_Button, app::col4(th.bad));
      if (ImGui::SmallButton("M")) { mute[v] = !mute[v]; solo = -1; applyMute(); }
      if (mOn) ImGui::PopStyleColor();
      if (ImGui::IsItemHovered()) ui::tooltip("Mute");
      ImGui::SameLine(0, ui::s(3));
      if (sOn) ImGui::PushStyleColor(ImGuiCol_Button, app::col4(th.accent));
      if (ImGui::SmallButton("S")) { solo = solo == v ? -1 : v; applyMute(); }
      if (sOn) ImGui::PopStyleColor();
      if (ImGui::IsItemHovered()) ui::tooltip("Only this voice (solo)");
      ImGui::PopID();
      // oscilloscope, with the pattern of the voice in its corner
      ImVec2 sa(a.x + ui::s(8), ty + lh + ui::s(6)), sz(z.x - ui::s(8), z.y - ui::s(8));
      drawScope(dl, sa, sz, v, off);
      float fs = ImGui::GetFontSize() * 0.8f;
      ImVec2 pts = app::fontMono->CalcTextSizeA(fs, FLT_MAX, 0, pt.c_str());
      dl->AddText(app::fontMono, fs, ImVec2(sz.x - pts.x - ui::s(5), sa.y + ui::s(3)), IM_COL32(150, 160, 185, 255), pt.c_str());
      (void)ptw;
    }
    ImGui::SetCursorScreenPos(ImVec2(p0.x, p0.y + h + ui::s(6)));
    ImGui::Dummy(ImVec2(w, 0));
  }
  void drawScope(ImDrawList* dl, ImVec2 a, ImVec2 b, int v, bool off) {
    float w = b.x - a.x, h = b.y - a.y;
    dl->AddRectFilled(a, b, PANEL, ui::s(4));
    dl->AddLine(ImVec2(a.x, a.y + h / 2), ImVec2(b.x, a.y + h / 2), IM_COL32(28, 36, 56, 255));
    if (!E.scope(v, scopeBuf)) return;
    const int SPAN = 960;
    float lo = 1, hi = -1;
    for (float s : scopeBuf) { lo = std::min(lo, s); hi = std::max(hi, s); }
    float mid = (lo + hi) / 2;
    int start = 0, last = (int)scopeBuf.size() - SPAN;
    for (int i = 1; i < last; i++) if (scopeBuf[i - 1] < mid && scopeBuf[i] >= mid) { start = i; break; }
    int npx = std::max(2, (int)w);
    std::vector<ImVec2> pts((size_t)npx);
    for (int x = 0; x < npx; x++) {
      float s = scopeBuf[start + (int)std::floor((double)x * SPAN / npx)] - mid;
      pts[x] = ImVec2(a.x + x * w / (npx - 1), a.y + h / 2 - s * h * 0.45f);
    }
    ImU32 c = off ? IM_COL32(110, 120, 140, 255) : VCOL[v];
    dl->PushClipRect(a, b, true);
    dl->AddPolyline(pts.data(), npx, (c & 0x00FFFFFF) | (46u << 24), 0, ui::s(5));
    dl->AddPolyline(pts.data(), npx, c, 0, ui::s(1.5f));
    dl->PopClipRect();
  }
  bool patternHovered = false;
  // the x of a field in a cell: note 0-2, instrument 4-5, command 7, parameter 8-9
  static int fieldChar(int f) { static const int X[6] = { 0, 4, 5, 7, 8, 9 }; return X[f]; }
  static int fieldWidth(int f) { return f == 0 ? 3 : 1; }
  void patternGrid(float w, float h) {
    const auto& th = app::theme();
    ImGui::PushStyleColor(ImGuiCol_ChildBg, app::col4(th.dark ? IM_COL32(16, 21, 34, 255) : th.bg));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, ui::s(4)));
    ImGui::BeginChild("##pattern", ImVec2(w, h), ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding, 0);
    ImGui::PushFont(app::fontMono, app::fontSize * 1.12f);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    int rows = song.rows;
    ImVec2 origin = ImGui::GetCursorScreenPos();
    float totalH = rows * rowH;
    float cw = cellW, gap = ui::s(7);
    float textOff = (cw - charW * 10) / 2;
    // background stripes, selection, play row
    ImGui::InvisibleButton("##grid", ImVec2(w - ImGui::GetStyle().ScrollbarSize, totalH));
    patternHovered = ImGui::IsItemHovered();
    bool focused = focus == F_PATTERN;
    float scrollY = ImGui::GetScrollY(), viewH = ImGui::GetWindowHeight();
    int r0 = std::max(0, (int)((scrollY - ui::s(4)) / rowH) - 1), r1 = std::min(rows - 1, (int)((scrollY + viewH) / rowH) + 1);
    auto cellX = [&](int v) { return origin.x + rnW + v * (cw + gap); };
    // mouse
    auto hit = [&](ImVec2 m, int& r, int& v, int& f) {
      r = std::clamp((int)std::floor((m.y - origin.y) / rowH), 0, rows - 1);
      v = 0;
      for (int k = 0; k < 3; k++) if (m.x >= cellX(k) - gap / 2) v = k;
      float cx = (m.x - cellX(v) - textOff) / charW;
      f = cx < 3.5f ? 0 : cx < 5 ? (cx < 4.5f ? 1 : 2) : cx < 7.5f ? 3 : cx < 8.5f ? 4 : 5;
    };
    if (patternHovered && ImGui::IsMouseClicked(0)) {
      int r, v, f; hit(ImGui::GetMousePos(), r, v, f);
      if (E.playing() && follow) { follow = false; app::store::setNum("follow", 0); app::toast("Follow the song is off, so the cursor stays where you edit."); }
      if (ImGui::GetIO().KeyShift) { if (!hasAnchor) { hasAnchor = true; anchor = cur; } }
      else { hasAnchor = true; anchor = { v, f, r }; hasSel = false; }
      cur = { v, f, r };
      if (ImGui::GetIO().KeyShift) { hasSel = true; sel = { std::min(anchor.r, r), std::max(anchor.r, r), std::min(anchor.v, v), std::max(anchor.v, v) }; }
      dragSel = true; focus = F_PATTERN; focusHit = true;
    }
    if (dragSel && ImGui::IsMouseDown(0) && hasAnchor) {
      int r, v, f; hit(ImGui::GetMousePos(), r, v, f);
      if (r != cur.r || v != cur.v) {
        cur = { v, f, r };
        sel = { std::min(anchor.r, r), std::max(anchor.r, r), std::min(anchor.v, v), std::max(anchor.v, v) };
        hasSel = !(sel.r0 == sel.r1 && sel.v0 == sel.v1);
        // scroll while dragging at the edges
        float my = ImGui::GetMousePos().y, top = ImGui::GetWindowPos().y;
        if (my < top + rowH) ImGui::SetScrollY(scrollY - rowH);
        if (my > top + viewH - rowH) ImGui::SetScrollY(scrollY + rowH);
      }
    }
    if (!ImGui::IsMouseDown(0)) dragSel = false;
    for (int r = r0; r <= r1; r++) {
      float y = origin.y + r * rowH;
      ImVec2 ra(origin.x, y), rz(origin.x + w, y + rowH);
      if (r % 16 == 0) dl->AddRectFilled(ra, rz, ui::alpha(th.accent, 0.10f));
      else if (r % 4 == 0) dl->AddRectFilled(ra, rz, ui::alpha(th.ink, 0.045f));
      if (r == playRow && playPos == pos && E.playing()) dl->AddRectFilled(ra, rz, ui::alpha(th.ok, 0.22f));
      if (r == cur.r) dl->AddRectFilled(ra, rz, ui::alpha(th.ink, focused ? 0.07f : 0.04f));
      S rn = hexs(r, 2);
      dl->AddText(ImVec2(origin.x + ui::s(8), y + ui::s(1.5f)), r % 4 == 0 ? th.ink : th.inkSoft, rn.c_str());
      for (int v = 0; v < 3; v++) {
        float x = cellX(v);
        if (hasSel && r >= sel.r0 && r <= sel.r1 && v >= sel.v0 && v <= sel.v1)
          dl->AddRectFilled(ImVec2(x, y), ImVec2(x + cw, y + rowH), ui::alpha(VCOL[v], 0.25f));
        const Row& c = patOf(v)[r];
        float tx = x + textOff, ty = y + ui::s(1.5f);
        ImU32 dim = ui::alpha(th.inkSoft, 0.55f);
        S nt = c[0] ? noteName(c[0]) : S("\xC2\xB7\xC2\xB7\xC2\xB7");
        dl->AddText(ImVec2(tx, ty), c[0] == NOTE_OFF ? th.inkSoft : c[0] ? th.ink : dim, nt.c_str());
        char ib[3] = { c[1] ? HEX[c[1] >> 4] : '.', c[1] ? HEX[c[1] & 15] : '.', 0 };
        dl->AddText(ImVec2(tx + charW * 4, ty), c[1] ? th.accent : dim, c[1] ? ib : "\xC2\xB7\xC2\xB7");
        bool hasCmd = c[2] || c[3];
        char cb[2] = { HEX[c[2]], 0 };
        dl->AddText(ImVec2(tx + charW * 7, ty), hasCmd ? th.warn : dim, hasCmd ? cb : "\xC2\xB7");
        char pb[3] = { HEX[c[3] >> 4], HEX[c[3] & 15], 0 };
        dl->AddText(ImVec2(tx + charW * 8, ty), hasCmd ? th.ink : dim, hasCmd ? pb : "\xC2\xB7\xC2\xB7");
      }
    }
    // separators between the voices
    for (int v = 0; v < 3; v++) {
      float x = cellX(v) - gap / 2;
      dl->AddLine(ImVec2(x, origin.y - ui::s(4)), ImVec2(x, origin.y + std::max(totalH, scrollY + viewH)), th.line);
    }
    // the cursor
    {
      float x = cellX(cur.v) + textOff + fieldChar(cur.f) * charW, y = origin.y + cur.r * rowH;
      ImVec2 a(x - ui::s(2), y), z(x + fieldWidth(cur.f) * charW + ui::s(2), y + rowH);
      dl->AddRectFilled(a, z, ui::alpha(th.accent, focused ? 0.35f : 0.15f), ui::s(2));
      dl->AddRect(a, z, focused ? th.accent : ui::alpha(th.accent, 0.5f), ui::s(2), ui::s(1.5f));
    }
    if (scrollToCursor) {
      float y = cur.r * rowH;
      if (scrollCenter) ImGui::SetScrollY(std::max(0.0f, y - viewH / 2 + rowH / 2));
      else if (y < scrollY + rowH * 2) ImGui::SetScrollY(std::max(0.0f, y - rowH * 2));
      else if (y + rowH > scrollY + viewH - rowH * 2) ImGui::SetScrollY(y + rowH * 3 - viewH);
      scrollToCursor = scrollCenter = false;
    }
    ImGui::PopFont();
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
  }
  void patternTools(float w) {
    ImGui::Dummy(ImVec2(0, ui::s(2)));
    auto sb = [](const char* l, const char* tip) { bool r = ImGui::Button(l); if (ImGui::IsItemHovered()) ui::tooltip(tip); ImGui::SameLine(0, ui::s(4)); return r; };
    auto sep = []() { ImGui::SameLine(0, ui::s(10)); };
    if (sb("Copy", "Copy the selection, or the whole pattern of the voice (Ctrl+C)")) copySel();
    if (sb("Cut", "Cut the selection (Ctrl+X)")) { copySel(); clearSel(); }
    if (sb("Paste", "Paste at the cursor (Ctrl+V)")) paste();
    sep();
    if (sb("\xE2\x88\x92" "12", "Transpose an octave down")) transpose(-12);
    if (sb("\xE2\x88\x92" "1", "Transpose a semitone down (Ctrl+F1)")) transpose(-1);
    if (sb("+1", "Transpose a semitone up (Ctrl+F2)")) transpose(1);
    if (sb("+12", "Transpose an octave up")) transpose(12);
    sep();
    if (sb("Insert row", "Insert an empty row at the cursor (Insert)")) shiftRows(true);
    if (sb("Remove row", "Remove the row at the cursor (Backspace)")) shiftRows(false);
    sep();
    ImGui::PushStyleColor(ImGuiCol_Text, app::col4(app::theme().bad));
    if (ImGui::Button("Clear")) clearSel();
    ImGui::PopStyleColor();
    if (ImGui::IsItemHovered()) ui::tooltip("Clear the selection, or the whole pattern of the voice");
    (void)w;
  }
  void piano(float w, float h) {
    const auto& th = app::theme();
    ImGui::Dummy(ImVec2(0, ui::s(4)));
    ImGui::AlignTextToFramePadding();
    ImGui::PushFont(app::fontBold, 0);
    ImGui::TextUnformatted("Keyboard");
    ImGui::PopFont();
    ImGui::SameLine(0, ui::s(14));
    if (ui::check("Write notes into the pattern", writeKeys)) app::store::setNum("writeKeys", writeKeys);
    ImGui::SameLine(0, ui::s(14));
    ImGui::TextColored(app::col4(th.inkSoft), "Plays instrument %s on voice %d.", hexs(ins, 2).c_str(), cur.v + 1);
    static const bool BLACK[12] = { false, true, false, true, false, false, true, false, true, false, true, false };
    int total = 25, whites = 0;
    for (int k = 0; k < total; k++) if (!BLACK[k % 12]) whites++;
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##piano", ImVec2(w, h));
    bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    float ww = w / whites;
    // which notes sound
    std::vector<bool> on(96, false);
    for (auto& k : heldNote) if (k.second < 96) on[k.second] = true;
    if (pianoDown) on[pianoDown] = true;
    struct K { int n; ImVec2 a, z; bool black; };
    std::vector<K> keys;
    int wi = 0;
    for (int k = 0; k < total; k++) {
      int n = oct * 12 + k + 1;
      if (n > 95) break;
      if (BLACK[k % 12]) {
        float x = p.x + wi * ww - ww * 0.32f;
        keys.push_back({ n, ImVec2(x, p.y), ImVec2(x + ww * 0.64f, p.y + h * 0.6f), true });
      } else {
        keys.push_back({ n, ImVec2(p.x + wi * ww, p.y), ImVec2(p.x + (wi + 1) * ww - ui::s(2), p.y + h), false });
        wi++;
      }
    }
    for (auto& k : keys) if (!k.black) {
      dl->AddRectFilled(k.a, k.z, on[k.n] ? VCOL[cur.v] : (th.dark ? IM_COL32(222, 226, 236, 255) : IM_COL32(252, 252, 255, 255)), ui::s(4), ImDrawFlags_RoundCornersBottom);
      dl->AddRect(k.a, k.z, th.dark ? IM_COL32(120, 126, 140, 255) : th.line, ui::s(4), ui::s(1), ImDrawFlags_RoundCornersBottom);
      int s = (k.n - 1) % 12;
      if (s == 0) {
        S l = "C" + std::to_string((k.n - 1) / 12);
        ImVec2 ts = ImGui::CalcTextSize(l.c_str());
        dl->AddText(ImVec2((k.a.x + k.z.x - ts.x) / 2, k.z.y - ts.y - ui::s(4)), IM_COL32(90, 100, 120, 255), l.c_str());
      }
    }
    for (auto& k : keys) if (k.black) dl->AddRectFilled(k.a, k.z, on[k.n] ? VCOL[cur.v] : IM_COL32(26, 30, 42, 255), ui::s(3), ImDrawFlags_RoundCornersBottom);
    int under = 0;
    if (hov || act) {
      ImVec2 m = ImGui::GetMousePos();
      for (auto& k : keys) if (k.black && m.x >= k.a.x && m.x < k.z.x && m.y >= k.a.y && m.y < k.z.y) under = k.n;
      if (!under) for (auto& k : keys) if (!k.black && m.x >= k.a.x && m.x < k.z.x + ui::s(2) && m.y >= k.a.y && m.y < k.z.y) under = k.n;
    }
    if (act && under && under != pianoDown) {
      pianoDown = under;
      if (!E.playing()) E.jam(song, cur.v, under, ins);
      if (writeKeys) enterNote(under);
    }
    if (!act && pianoDown) { pianoDown = 0; if (!E.playing()) E.release(cur.v); }
  }

  // ---------------------------------------------------------------- instruments
  bool insSlider(const char* label, int& v, int lo, int hi, const char* fmt) {
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(label);
    ImGui::SameLine(ui::s(86));
    ImGui::SetNextItemWidth(-1);
    ImGui::PushID(label);
    bool r = ImGui::SliderInt("##s", &v, lo, hi, fmt);
    ImGui::PopID();
    return r;
  }
  template <class F> void insEdit(const S& label, F fn, bool merge = true) {
    checkpoint(label + std::to_string(ins), merge);
    fn(curIns());
    changed();
  }
  void instrumentPanel(float w, float h) {
    const auto& th = app::theme();
    ImGui::PushStyleColor(ImGuiCol_ChildBg, app::col4(th.surface));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(ui::s(14), ui::s(10)));
    ImGui::BeginChild("##ins", ImVec2(w, h), ImGuiChildFlags_AlwaysUseWindowPadding, 0);
    if (ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) && ImGui::IsMouseClicked(0)) { focusHit = true; focus = F_NONE; }
    {
      ImVec2 a = ImGui::GetWindowPos();
      ImGui::GetWindowDrawList()->AddLine(ImVec2(a.x + 0.5f, a.y), ImVec2(a.x + 0.5f, a.y + h), th.line);
    }
    float cw = ImGui::GetContentRegionAvail().x;
    ImGui::PushItemWidth(-1);
    ui::section("Instruments", true);
    // the list
    float lh = ImGui::GetTextLineHeight() + ui::s(6);
    int n = (int)song.instruments.size();
    float lsH = std::min(ui::s(170), lh * n + ui::s(10));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, app::col4(th.bg));
    ImGui::BeginChild("##inslist", ImVec2(cw, lsH), ImGuiChildFlags_Borders, 0);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    for (int i = 0; i < n; i++) {
      ImGui::PushID(i);
      ImVec2 a = ImGui::GetCursorScreenPos();
      float iw = ImGui::GetContentRegionAvail().x;
      if (ImGui::InvisibleButton("##i", ImVec2(iw, lh))) selectIns(i + 1);
      bool on = i + 1 == ins;
      ImVec2 z(a.x + iw, a.y + lh);
      if (on) dl->AddRectFilled(a, z, ui::alpha(th.accent, 0.28f), ui::s(3));
      else if (ImGui::IsItemHovered()) dl->AddRectFilled(a, z, th.surface2, ui::s(3));
      float ty = a.y + (lh - ImGui::GetTextLineHeight()) / 2;
      dl->AddText(app::fontMono, ImGui::GetFontSize(), ImVec2(a.x + ui::s(6), ty), th.accent, hexs(i + 1, 2).c_str());
      dl->AddText(ImVec2(a.x + ui::s(34), ty), on ? th.ink : th.inkSoft, song.instruments[i].name.c_str());
      if (on && scrollIns) { ImGui::SetScrollHereY(0.5f); scrollIns = false; }
      ImGui::PopID();
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();
    float bw = (cw - ImGui::GetFrameHeight() - ui::s(8)) / 2;
    ImGui::BeginDisabled(n >= MAXINS);
    if (ui::button("New", false, bw)) {
      checkpoint("New instrument");
      song.instruments.push_back(newInstrument("Instrument " + hexs(n + 1, 2)));
      ins = (int)song.instruments.size(); scrollIns = true; changed();
    }
    ImGui::SameLine(0, ui::s(4));
    if (ui::button("Copy", false, bw)) {
      checkpoint("Copy instrument");
      Instrument c = curIns();
      c.name = cutUtf8(c.name + " copy", 24);
      song.instruments.push_back(c);
      ins = (int)song.instruments.size(); scrollIns = true; changed();
    }
    ImGui::EndDisabled();
    ImGui::SameLine(0, ui::s(4));
    ImGui::BeginDisabled(n < 2);
    if (arrowButton("##idel", 2)) {
      checkpoint("Delete instrument");
      int k = ins;
      song.instruments.erase(song.instruments.begin() + k - 1);
      for (auto& p : song.patterns) for (auto& r : p) { if (r[1] == k) r[1] = 0; else if (r[1] > k) r[1]--; }
      ins = std::min(k, (int)song.instruments.size());
      app::toast("Instrument deleted. The rows that used it play without an instrument.");
      changed();
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ui::tooltip("Delete the instrument");
    ImGui::EndDisabled();
    instrumentEditor(cw);
    ImGui::PopItemWidth();
    ImGui::Dummy(ImVec2(0, ui::s(8)));
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
  }
  bool scrollIns = false;
  void drawEnvelope(const Instrument& in, float w, float h) {
    const auto& th = app::theme();
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(w, h));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), PANEL, ui::s(4));
    int a = in.ad >> 4, d = in.ad & 15, s = in.sr >> 4, r = in.sr & 15;
    double ta = std::sqrt(ADS_MS[a]), td = std::sqrt(ADS_MS[d] * 3.0), tr = std::sqrt(ADS_MS[r] * 3.0), hold = 40;
    double k = (w - ui::s(12)) / (ta + td + tr + hold);
    float top = p.y + ui::s(6), bot = p.y + h - ui::s(6), lv = bot - (bot - top) * s / 15.0f;
    float x0 = p.x + ui::s(6), x1 = x0 + (float)(ta * k), x2 = x1 + (float)(td * k), x3 = x2 + (float)(hold * k), x4 = x3 + (float)(tr * k);
    ImVec2 pts[5] = { ImVec2(x0, bot), ImVec2(x1, top), ImVec2(x2, lv), ImVec2(x3, lv), ImVec2(x4, bot) };
    dl->AddConvexPolyFilled(pts, 5, IM_COL32(120, 105, 196, 90));
    dl->AddPolyline(pts, 5, IM_COL32(169, 156, 240, 255), 0, ui::s(2));
    dl->AddLine(ImVec2(x3, p.y), ImVec2(x3, p.y + h), IM_COL32(61, 71, 99, 255));
    dl->AddText(app::fontReg, ImGui::GetFontSize() * 0.75f, ImVec2(std::min(x3 + ui::s(4), p.x + w - ui::s(48)), p.y + ui::s(3)), IM_COL32(133, 144, 173, 255), "gate off");
    (void)th;
  }
  void subhead(const char* t, const char* small = nullptr) {
    ImGui::Dummy(ImVec2(0, ui::s(4)));
    ImGui::PushFont(app::fontBold, 0);
    ImGui::TextUnformatted(t);
    ImGui::PopFont();
    if (small) { ImGui::SameLine(0, ui::s(8)); ImGui::TextColored(app::col4(app::theme().inkSoft), "%s", small); }
  }
  void instrumentEditor(float cw) {
    const auto& th = app::theme();
    Instrument& in = curIns();
    ui::section(("Instrument " + hexs(ins, 2)).c_str());
    S nm = in.name;
    ImGui::SetNextItemWidth(-1);
    if (ImGui::InputText("##iname", &nm)) insEdit("name", [&](Instrument& i) { i.name = cutUtf8(nm, 24); });
    subhead("Envelope");
    drawEnvelope(in, cw, ui::s(66));
    int adsr[4] = { in.ad >> 4, in.ad & 15, in.sr >> 4, in.sr & 15 };
    static const char* AL[4] = { "Attack", "Decay", "Sustain", "Release" };
    for (int k = 0; k < 4; k++) {
      int v = adsr[k];
      char fmt[8]; snprintf(fmt, sizeof fmt, "%c", HEX[v]);
      if (insSlider(AL[k], v, 0, 15, fmt)) insEdit("adsr", [&](Instrument& i) {
          if (k == 0) i.ad = (i.ad & 15) | (v << 4); else if (k == 1) i.ad = (i.ad & 0xF0) | v;
          else if (k == 2) i.sr = (i.sr & 15) | (v << 4); else i.sr = (i.sr & 0xF0) | v;
        });
    }
    bool hr = in.hr;
    if (ui::check("Hard restart", hr)) insEdit("hr", [&](Instrument& i) { i.hr = hr; }, false);
    if (ImGui::IsItemHovered()) ui::tooltip("Gate off and a short envelope two frames before each note: the notes start the same every time");
    subhead("Wave program", "one step per frame");
    waveProgram(in, cw);
    subhead("Pulse width", "for the pulse wave");
    ui::beginFields(ui::s(120));
    struct NF { const char* l; int Instrument::*m; int lo, hi; const char* tip; };
    static const NF PF[4] = { { "Start", &Instrument::pw, 0, 4095, "0 keeps the width of the note before" }, { "Sweep", &Instrument::pspeed, 0, 255, "Change per frame, 0: no sweep" },
                              { "From", &Instrument::pmin, 0, 4095, nullptr }, { "To", &Instrument::pmax, 0, 4095, nullptr } };
    for (auto& f : PF) {
      ui::nextField();
      int v = in.*(f.m);
      if (ui::integer(f.l, v, f.lo, f.hi, in.*(f.m))) { auto m = f.m; insEdit(f.l, [&](Instrument& i) { i.*m = v; }, false); }
      if (f.tip && ImGui::IsItemHovered()) ui::tooltip(f.tip);
    }
    ui::endFields();
    subhead("Vibrato");
    ui::beginFields(ui::s(80));
    static const NF VF[3] = { { "Delay", &Instrument::vdel, 0, 255, "Frames before the vibrato starts" }, { "Speed", &Instrument::vspd, 0, 31, "Frames for half a swing" },
                              { "Depth", &Instrument::vdep, 0, 15, nullptr } };
    for (auto& f : VF) {
      ui::nextField();
      int v = in.*(f.m);
      if (ui::integer(f.l, v, f.lo, f.hi, in.*(f.m))) { auto m = f.m; insEdit(f.l, [&](Instrument& i) { i.*m = v; }, false); }
      if (f.tip && ImGui::IsItemHovered()) ui::tooltip(f.tip);
    }
    ui::endFields();
    ImGui::Dummy(ImVec2(0, ui::s(4)));
    bool fl = in.filter;
    ImGui::PushFont(app::fontBold, 0);
    bool fch = ui::check("Filter", fl);
    ImGui::PopFont();
    if (fch) insEdit("filter", [&](Instrument& i) { i.filter = fl; }, false);
    if (in.filter) {
      static const char* FT[3] = { "Low pass", "Band pass", "High pass" };
      for (int k = 0; k < 3; k++) {
        if (k) ImGui::SameLine(0, ui::s(10));
        bool b = (in.ftype >> k) & 1;
        if (ui::check(FT[k], b)) insEdit("ftype", [&](Instrument& i) { i.ftype = b ? i.ftype | (1 << k) : i.ftype & ~(1 << k); }, false);
      }
      int v = in.fcut;
      if (insSlider("Cutoff", v, 0, 255, "%d")) insEdit("fcut", [&](Instrument& i) { i.fcut = v; });
      v = in.fres;
      char fmt[8]; snprintf(fmt, sizeof fmt, "%c", HEX[in.fres]);
      if (insSlider("Resonance", v, 0, 15, fmt)) insEdit("fres", [&](Instrument& i) { i.fres = v; });
      v = std::clamp(in.fsweep, -32, 32);
      if (insSlider("Sweep", v, -32, 32, "%d")) insEdit("fsweep", [&](Instrument& i) { i.fsweep = v; });
      if (ImGui::IsItemHovered()) ui::tooltip("Change of the cutoff per frame");
      ui::note("The SID has one filter: the last note that starts with a filter instrument sets it for all voices that use the filter.");
    }
    (void)th;
  }
  void waveProgram(Instrument& in, float cw) {
    const auto& th = app::theme();
    int del = -1;
    for (int k = 0; k < (int)in.wave.size(); k++) {
      ImGui::PushID(k);
      WaveStep w = in.wave[k];
      ImGui::AlignTextToFramePadding();
      ImGui::PushFont(app::fontMono, 0);
      ImGui::TextColored(app::col4(th.inkSoft), "%2d", k + 1);
      ImGui::PopFont();
      ImGui::SameLine(0, ui::s(6));
      int base = w.w == 0 ? 0 : (w.w >> 4) ? (w.w >> 4) : 16;
      int wi = 0;
      for (int i = 0; i < 10; i++) if (WAVES[i].v == base) wi = i;
      float rest = cw - ui::s(26);
      ImGui::SetNextItemWidth(rest - ImGui::GetFrameHeight() * 3.4f - ui::s(16));
      if (ImGui::BeginCombo("##w", WAVES[wi].name)) {
        for (int i = 0; i < 10; i++) if (ImGui::Selectable(WAVES[i].name, i == wi)) {
          int b = WAVES[i].v;
          insEdit("wave" + std::to_string(k) + "w", [&](Instrument& x) { int& ww = x.wave[k].w; ww = b == 0 ? 0 : b == 16 ? ((ww & 0x0E) ? (ww & 0x0E) : 0x08) : (b << 4) | (ww & 0x0E); }, false);
        }
        ImGui::EndCombo();
      }
      static const struct { int b; const char* l; const char* tip; } BITS[3] = { { 2, "S", "Sync" }, { 4, "R", "Ring modulation" }, { 8, "T", "Test bit" } };
      for (auto& bt : BITS) {
        ImGui::SameLine(0, ui::s(2));
        bool onb = (w.w & bt.b) != 0;
        ImGui::BeginDisabled(w.w == 0);
        if (onb) ImGui::PushStyleColor(ImGuiCol_Button, app::col4(th.accent));
        if (ImGui::Button(bt.l, ImVec2(ImGui::GetFrameHeight() * 0.8f, 0)))
          insEdit("wbit", [&](Instrument& x) { int& ww = x.wave[k].w; ww ^= bt.b; if (!ww) ww = 0x08; }, false);
        if (onb) ImGui::PopStyleColor();
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ui::tooltip(bt.tip);
      }
      ImGui::SameLine(0, ui::s(4));
      ImGui::BeginDisabled(in.wave.size() < 2);
      ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - ImGui::GetFrameHeight());
      if (arrowButton("##wdel", 2)) del = k;
      if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ui::tooltip("Remove the step");
      ImGui::EndDisabled();
      // second line: the note
      ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ui::s(26));
      float rx = ImGui::GetContentRegionAvail().x - ImGui::GetFrameHeight() - ui::s(4);
      int mode = w.abs ? 1 : 0;
      ImGui::SetNextItemWidth(rx * 0.45f);
      if (ImGui::Combo("##m", &mode, "note +\0fixed\0")) insEdit("wave" + std::to_string(k) + "mode", [&](Instrument& x) { x.wave[k].abs = mode == 1; x.wave[k].n = mode ? 48 : 0; }, false);
      ImGui::SameLine(0, ui::s(2));
      ImGui::SetNextItemWidth(rx * 0.55f + ImGui::GetFrameHeight() + ui::s(2));
      if (w.abs) {
        S cn = noteName(w.n + 1);
        if (ImGui::BeginCombo("##n", cn.c_str(), ImGuiComboFlags_HeightLarge)) {
          for (int nn = 0; nn < 95; nn++) {
            bool selb = nn == w.n;
            if (ImGui::Selectable(noteName(nn + 1).c_str(), selb)) insEdit("wave" + std::to_string(k) + "abs", [&](Instrument& x) { x.wave[k].n = nn; }, false);
            if (selb) ImGui::SetItemDefaultFocus();
          }
          ImGui::EndCombo();
        }
      } else {
        int nv = w.n;
        if (ImGui::InputInt("##r", &nv, 0, 0)) insEdit("wave" + std::to_string(k) + "rel", [&](Instrument& x) { x.wave[k].n = std::clamp(nv, -64, 63); });
        if (ImGui::IsItemHovered()) ui::tooltip("Semitones above the note");
      }
      ImGui::Dummy(ImVec2(0, ui::s(2)));
      ImGui::PopID();
    }
    if (del >= 0) insEdit("wdel", [&](Instrument& x) {
        x.wave.erase(x.wave.begin() + del);
        if (x.loop >= (int)x.wave.size()) x.loop = (int)x.wave.size() - 1;
        else if (x.loop > del) x.loop--;
      }, false);
    ImGui::BeginDisabled(in.wave.size() >= 32);
    if (ui::button("Add step")) insEdit("wadd", [&](Instrument& x) { int lw = x.wave.back().w; WaveStep s; s.w = lw ? lw : 0x41; x.wave.push_back(s); }, false);
    ImGui::EndDisabled();
    ImGui::SameLine(0, ui::s(12));
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Then");
    ImGui::SameLine(0, ui::s(6));
    ImGui::SetNextItemWidth(-1);
    S cur = in.loop < 0 ? S("stop") : "go to step " + std::to_string(in.loop + 1);
    if (ImGui::BeginCombo("##loop", cur.c_str())) {
      if (ImGui::Selectable("stop", in.loop < 0)) insEdit("loop", [&](Instrument& x) { x.loop = -1; }, false);
      for (int k = 0; k < (int)in.wave.size(); k++)
        if (ImGui::Selectable(("go to step " + std::to_string(k + 1)).c_str(), in.loop == k)) insEdit("loop", [&](Instrument& x) { x.loop = k; }, false);
      ImGui::EndCombo();
    }
  }

  // ---------------------------------------------------------------- export dialog
  void exportDialog() {
    if (exportOpen) { ImGui::OpenPopup("Export"); exportOpen = false; exMsg.clear(); }
    ImGui::SetNextWindowSize(ImVec2(ui::s(520), 0));
    if (!ImGui::BeginPopupModal("Export", nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_AlwaysAutoResize)) return;
    const auto& th = app::theme();
    S hint;
    try {
      Build b = build(song);
      hint = "Loads at $" + hexs(b.load, 4) + ". JSR $" + hexs(b.init, 4) + " once to start the song, then JSR $" + hexs(b.play, 4) +
             (song.multi > 1 ? " " + std::to_string(song.multi) + " times a frame (with a CIA timer)." : S(" once a frame.")) + " The player uses no zero page.";
    } catch (Error& e) { hint = e.what(); }
    auto part = [&](const char* title, const char* small, const S& text) {
      ImGui::Dummy(ImVec2(0, ui::s(4)));
      ImGui::PushFont(app::fontBold, 0);
      ImGui::TextUnformatted(title);
      ImGui::PopFont();
      ImGui::SameLine(0, ui::s(8));
      ImGui::TextColored(app::col4(th.inkSoft), "%s", small);
      if (!text.empty()) ui::note(text);
    };
    part("SID file", ".sid, for SID players and music collections", "");
    if (ui::button("Save .sid", true)) exportFile("sid");
    part("Music for your own program", ".prg", hint);
    if (ui::button("Save .prg##music")) exportFile("prg");
    part("Program to RUN on a C64", ".prg, for emulators and real machines", "Load it and type RUN: the music plays in the background, BASIC stays usable.");
    if (ui::button("Save .prg##run")) exportFile("run");
    part("Sound file", ".wav", "");
    ImGui::SetNextItemWidth(ui::s(200));
    ImGui::Combo("##wavlen", &wavLoops, "The song once\0Twice, fading out\0");
    ImGui::SameLine();
    ImGui::BeginDisabled(E.wavBusy());
    if (ui::button("Save .wav")) exportWav(wavLoops + 1);
    ImGui::EndDisabled();
    if (E.wavBusy()) { ImGui::SameLine(); ui::spinner(ui::s(8)); }
    if (!exMsg.empty()) { ImGui::Dummy(ImVec2(0, ui::s(4))); ImGui::TextColored(app::col4(exBad ? th.bad : th.inkSoft), "%s", exMsg.c_str()); }
    ImGui::Dummy(ImVec2(0, ui::s(8)));
    ImGui::Separator();
    ImGui::Dummy(ImVec2(0, ui::s(4)));
    float bw = ImGui::CalcTextSize("Close").x + ImGui::GetStyle().FramePadding.x * 2 + ui::s(16);
    ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - bw);
    if (ui::button("Close", false, bw) || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
  }

  // ---------------------------------------------------------------- keys
  void keys(bool typing) {
    ImGuiIO& io = ImGui::GetIO();
    bool popup = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
    auto pressed = [](ImGuiKey k, bool rep = true) { return ImGui::IsKeyPressed(k, rep); };
    bool ctrl = io.KeyCtrl || io.KeySuper;
    if (popup) return;
    if (ctrl && pressed(ImGuiKey_S, false)) { saveSong(false); return; }
    if (ctrl && pressed(ImGuiKey_O, false)) { openDialog(); return; }
    if (typing) return;
    if (ctrl && pressed(ImGuiKey_Z)) { if (io.KeyShift) redo(); else undo(); return; }
    if (ctrl && pressed(ImGuiKey_Y)) { redo(); return; }
    if (pressed(ImGuiKey_F5, false)) { playHow(0, 0, false); return; }
    if (pressed(ImGuiKey_F6, false)) { playHow(pos, cur.r, false); return; }
    if (pressed(ImGuiKey_F7, false)) { playHow(pos, 0, true); return; }
    if (pressed(ImGuiKey_F8, false) || pressed(ImGuiKey_Escape, false)) { if (E.mode != Engine::OFF) stop(); return; }
    if (pressed(ImGuiKey_Space, false) && !ctrl && focus != F_NONE) { togglePlayHere(); io.InputQueueCharacters.resize(0); return; }
    if (focus == F_ORDER) {
      if (pressed(ImGuiKey_UpArrow)) { selectPos(pos - 1); scrollOrder = true; }
      if (pressed(ImGuiKey_DownArrow)) { selectPos(pos + 1); scrollOrder = true; }
      if (pressed(ImGuiKey_Enter, false)) focus = F_PATTERN;
      return;
    }
    if (focus == F_PATTERN) patternKeys();
    else {
      // releases of held notes even when the focus moved away
      for (auto& h : std::map<int, int>(held)) if (!ImGui::IsKeyDown((ImGuiKey)h.first)) noteOff(h.first);
    }
  }
  void patternKeys() {
    ImGuiIO& io = ImGui::GetIO();
    auto pressed = [](ImGuiKey k, bool rep = true) { return ImGui::IsKeyPressed(k, rep); };
    bool ctrl = io.KeyCtrl || io.KeySuper, shift = io.KeyShift;
    // typed characters (hex digits, [ and ]) in the layout of the keyboard
    std::u32string typed;
    for (ImWchar w : io.InputQueueCharacters) if (w >= 32 && w != 127) typed += (char32_t)w;
    io.InputQueueCharacters.resize(0);
    // released note keys
    for (auto& h : std::map<int, int>(held)) if (!ImGui::IsKeyDown((ImGuiKey)h.first)) noteOff(h.first);
    if (ctrl) {
      if (pressed(ImGuiKey_C, false)) copySel();
      else if (pressed(ImGuiKey_X, false)) { copySel(); clearSel(); }
      else if (pressed(ImGuiKey_V, false)) paste();
      else if (pressed(ImGuiKey_A, false)) selectVoice();
      else if (pressed(ImGuiKey_LeftArrow)) selectPos(pos - 1);
      else if (pressed(ImGuiKey_RightArrow)) selectPos(pos + 1);
      else if (pressed(ImGuiKey_F1)) transpose(-1);
      else if (pressed(ImGuiKey_F2)) transpose(1);
      return;
    }
    if (io.KeyAlt) return;
    if (pressed(ImGuiKey_UpArrow)) { moveCur(-1, 0, 0, shift); return; }
    if (pressed(ImGuiKey_DownArrow)) { moveCur(1, 0, 0, shift); return; }
    if (pressed(ImGuiKey_LeftArrow)) { moveCur(0, shift ? -1 : 0, shift ? 0 : -1, shift); return; }
    if (pressed(ImGuiKey_RightArrow)) { moveCur(0, shift ? 1 : 0, shift ? 0 : 1, shift); return; }
    if (pressed(ImGuiKey_PageUp)) { moveCur(-std::min(16, cur.r ? cur.r : song.rows), 0, 0, shift); return; }
    if (pressed(ImGuiKey_PageDown)) { int d = song.rows - 1 - cur.r; moveCur(std::min(16, d ? d : 1), 0, 0, shift); return; }
    if (pressed(ImGuiKey_Home)) { moveCur(-cur.r, 0, 0, shift); return; }
    if (pressed(ImGuiKey_End)) { moveCur(song.rows - 1 - cur.r, 0, 0, shift); return; }
    if (pressed(ImGuiKey_Tab)) { cur.f = 0; moveCur(0, shift ? -1 : 1, 0, false); return; }
    if (pressed(ImGuiKey_Delete)) { clearField(); return; }
    if (pressed(ImGuiKey_Insert)) { shiftRows(true); return; }
    if (pressed(ImGuiKey_Backspace)) { shiftRows(false); return; }
    if (pressed(ImGuiKey_KeypadMultiply)) { setOctave(oct + 1); return; }
    if (pressed(ImGuiKey_KeypadDivide)) { setOctave(oct - 1); return; }
    for (char32_t c : typed) {
      if (c == '[' || c == ']') { selectIns(ins + (c == '[' ? -1 : 1)); scrollIns = true; continue; }
      if (cur.f > 0) {
        char32_t u = c >= 'a' && c <= 'f' ? c - 32 : c;
        const char* p = u < 128 ? strchr(HEX, (int)u) : nullptr;
        if (p && u) enterHex((int)(p - HEX));
      }
    }
    if (cur.f == 0) {
      if (pressed(ImGuiKey_A, false) || pressed(ImGuiKey_1, false) || pressed(ImGuiKey_GraveAccent, false)) { enterNote(NOTE_OFF); return; }
      for (auto& nk : NOTE_KEYS) {
        if (!pressed(nk.key, false)) continue;
        int n = oct * 12 + nk.semi + 1;
        if (n < 1 || n > 95) continue;
        noteOn(nk.key, cur.v, n);
        enterNote(n);
      }
    }
  }

  // ---------------------------------------------------------------- status and help
  void status() override {
    const Pos& o = song.order[pos];
    const Row& row = song.patterns[o.p[cur.v]][cur.r];
    S t = "Voice " + std::to_string(cur.v + 1) + "  \xC2\xB7  row " + hexs(cur.r, 2) + "  \xC2\xB7  pattern " + hexs(o.p[cur.v], 2);
    if (row[1]) t += "  \xC2\xB7  instrument " + hexs(row[1], 2) + (row[1] <= (int)song.instruments.size() ? " " + song.instruments[row[1] - 1].name : S(" (none)"));
    if (row[2]) { S ct = CMD_TEXT[row[2]]; t += "  \xC2\xB7  " + S(1, HEX[row[2]]) + hexs(row[3], 2) + ": " + (ct.empty() ? S("no command") : ct); }
    else if (cur.f >= 3) t += "  \xC2\xB7  command: 1\xE2\x80\x93" "F, see Help";
    S rs = romset.summary();
    t += "  \xC2\xB7  " + rs.substr(0, rs.find(','));
    if (E.audioTried && !E.soundOk()) t += "  \xC2\xB7  no sound device";
    ImGui::TextUnformatted(t.c_str());
  }
  void help() override {
    ui::rich("<b>SID Tracker</b> composes music for the SID chip of the C64. Write notes into patterns for the three voices, line the patterns up in the "
             "order list and shape the sound with instruments. The song plays on an emulated C64 and is saved as a SID file, as a C64 program or as a sound file.<br><br>"
             "<b>Writing notes:</b> click into the pattern and play notes on the computer keyboard like on a piano: <code>Z S X D C</code> \xE2\x80\xA6 for one octave, "
             "<code>Q 2 W 3 E</code> \xE2\x80\xA6 for the next. <code>A</code> or <code>1</code> writes a key off (===). In the other columns type hexadecimal digits: "
             "the instrument, the command and its parameter. <code>Delete</code> clears, <code>Insert</code> and <code>Backspace</code> move the rows below.<br><br>"
             "<b>Moving:</b> arrow keys, <code>Tab</code> to the next voice, <code>Page Up</code> / <code>Page Down</code>, <code>Ctrl+\xE2\x86\x90 \xE2\x86\x92</code> to the "
             "position before or after. <code>Shift</code> with the arrows selects; <code>Ctrl+C X V</code> copy, cut and paste.<br><br>"
             "<b>Playing:</b> <code>Space</code> plays from the cursor or stops, <code>F5</code> plays the song, <code>F7</code> loops the position, <code>Esc</code> stops. "
             "<code>[</code> and <code>]</code> choose the instrument, <code>*</code> and <code>/</code> on the number pad the octave. Changes made while the song plays "
             "are heard from the next row on.<br><br>"
             "<b>Commands</b><br>"
             "<code>1xx</code> slide up by xx per frame, in its rows<br>"
             "<code>2xx</code> slide down by xx per frame, in its rows<br>"
             "<code>3xx</code> slide to the note of the row, speed xx<br>"
             "<code>4xy</code> vibrato: speed x, depth y, until the next note<br>"
             "<code>5xy</code> attack x, decay y<br>"
             "<code>6xy</code> sustain x, release y<br>"
             "<code>7xx</code> waveform (control register), stops the wave program<br>"
             "<code>8xy</code> arpeggio: note, +x, +y semitones, until the next note<br>"
             "<code>9xx</code> pulse width xx \xC3\x97 16<br>"
             "<code>Axx</code> filter cutoff<br>"
             "<code>Bxy</code> filter resonance x, type y (1 low, 2 band, 4 high pass)<br>"
             "<code>Cxx</code> volume (0\xE2\x80\x93" "F)<br>"
             "<code>Dxx</code> filter sweep per frame (80\xE2\x80\x93" "FF go down)<br>"
             "<code>Fxx</code> speed: frames per row<br><br>"
             "The song is kept between sessions. Save it as a file to keep it for good. The C64 runs on its original ROMs when they are found "
             "(File \xE2\x86\x92 C64 ROMs), otherwise on the free Open ROMs.");
  }
};

}  // namespace

int main(int argc, char** argv) {
  static app::Config cfg;
  cfg.id = "sid-tracker"; cfg.exe = "sidtracker"; cfg.title = "SID Tracker"; cfg.bin = "SIDTracker"; cfg.version = PT_VERSION;
  cfg.suite = "C64-Tools";
  cfg.about = "Compose music for the SID chip of the C64: patterns, order list and instruments, played on an emulated C64 and saved as SID file, C64 program or WAV.";
  cfg.w = 1560; cfg.h = 980; cfg.minW = 1200; cfg.minH = 720;
  static TrackerTool t;
  return app::run(cfg, t, argc, argv);
}
