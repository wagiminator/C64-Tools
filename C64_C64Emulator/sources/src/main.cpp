// C64 Emulator: a Commodore 64 with 1541 drive, datasette and cartridges. Programs, disks, tapes and cartridges
// start by themselves. With a debugger and monitor, sprite and character set viewers and music tools.
#include "app.h"
#include "c64host.h"
#include "debugger.h"
#include "imgui_stdlib.h"
#include "petscii.h"
#include "romui.h"
#include "roms.h"
#include "sidrip.h"
#include "ui.h"
#include "viewers.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <stdexcept>
#include <cstdio>
#include <cstdlib>

namespace {

using S = std::string;
using media::Bytes;
const double PIXEL_ASPECT = 0.936;   // PAL pixels are a little narrower than tall
S hexs(int v, int n) { char b[16]; snprintf(b, sizeof b, "%0*X", n, v); return b; }
S timeStr(double s) { int t = (int)std::floor(s); char b[16]; snprintf(b, sizeof b, "%d:%02d", t / 60, t % 60); return b; }
S kb(double n) { char b[32]; if (n < 1024 * 1024) snprintf(b, sizeof b, "%.1f KB", n / 1024); else snprintf(b, sizeof b, "%.1f MB", n / 1048576); return b; }

struct Pad { SDL_Gamepad* g = nullptr; S name; };

struct EmulatorTool : app::Tool {
  roms::Set romset;
  romui::Window romWin;
  std::unique_ptr<C64> c64;
  c64h::Keyboard keys;
  c64h::Sound sound;
  c64h::Pacer pacer;
  app::Texture screenTex;
  std::vector<float> samples;
  // media
  std::vector<std::shared_ptr<media::Disk>> disks;
  int diskIndex = -1;
  std::shared_ptr<media::Tap> tape; S tapeName;
  std::shared_ptr<media::Source> t64;
  std::shared_ptr<media::Crt> cart;
  S lastFileName;
  // state
  bool running = true, warp = false;
  std::vector<uint8_t> snapshot; bool snapDrive = false, snapOriginal = false;
  // settings
  int port = 2, keyjoy = 0, sidModel = 6581;
  bool smallBorder = false, smooth = false, awake = true, truedrive = true, autostart = true, soundOn = true;
  // panels: 0 none, 1 debugger, 2 sprites, 3 characters, 4 music
  int panel = 0;
  Debugger dbg;
  SpriteView spr;
  CharView chr;
  // music
  struct Rec { std::vector<int16_t> pcm; int rate = 44100; float peak = 0; };
  std::unique_ptr<Rec> rec;
  S recNote;
  std::unique_ptr<rip::Ripper> ripper;
  bool hasRip = false; rip::Result ripRes; S ripErr;
  S ripName, ripAuthor, ripReleased;
  // screen and input
  bool screenFocus = false;
  std::map<S, int> screenKeyDown;          // on-screen C64 keys: frames left to hold
  bool padsOk = false;
  std::vector<Pad> pads;
  bool padSpace = false;
  int frameCount = 0; double speedT = 0; int speed = 100;
  double barUntil = 0;
  S error, notice; double noticeUntil = 0;
  // test arguments
  S testFull; int testStep = 0; ImVec2 leaveA, leaveB;   // --fullscreen leave: enters full screen and clicks Leave
  S argOpen, argPanel, argType; int argFrames = 0, argBreak = -1; bool argsDone = false, argStop = false, argRip = false;
  std::vector<S> dropped;

  // ---------------------------------------------------------------- start
  void init() override {
    port = (int)app::store::getNum("emu.port", 2) == 1 ? 1 : 2;
    keyjoy = std::clamp((int)app::store::getNum("emu.keyjoy", 0), 0, 3);
    sidModel = (int)app::store::getNum("emu.sid", 6581) == 8580 ? 8580 : 6581;
    smallBorder = app::store::getNum("emu.smallBorder", 0) != 0;
    smooth = app::store::getNum("emu.smooth", 0) != 0;
    awake = app::store::getNum("emu.awake", 1) != 0;
    truedrive = app::store::getNum("emu.truedrive", 1) != 0;
    autostart = app::store::getNum("emu.autostart", 1) != 0;
    soundOn = app::store::getNum("emu.sound", 1) != 0;
    panel = std::clamp((int)app::store::getNum("emu.panel", 0), 0, 4);
    sound.on = soundOn;
    keys.joyMode = keyjoy;
    romset = roms::find();
    romWin.drive = true;
    romWin.onChange = [this]() {
      romset = roms::find();
      buildMachine();
      app::toast(romset.summary() + ". The C64 was reset.");
    };
    dbg.host.stop = [this]() { running = false; sound.clear(); };
    dbg.host.resume = [this]() { running = true; pacer.reset(); sound.clear(); };
    dbg.host.reset = [this]() { hardReset(); };
    dbg.host.save = [](const S& name, const std::vector<uint8_t>& d) { saveBytes(name, d, "C64 programs", "prg"); };
    padsOk = SDL_InitSubSystem(SDL_INIT_GAMEPAD);
    std::vector<uint8_t> st;
    if (app::readFile(app::prefDir() + "/state.c64s", st) && st.size() > 2) {
      snapDrive = st[0] != 0; snapOriginal = st[1] != 0;
      snapshot.assign(st.begin() + 2, st.end());
    }
    buildMachine();
    setPanel(panel);
    if (awake) SDL_DisableScreenSaver();
  }
  void shutdown() override {
    if (ripper) ripper->stop();
    SDL_EnableScreenSaver();
    for (auto& p : pads) if (p.g) SDL_CloseGamepad(p.g);
  }
  bool ownsKey(int key) override { return key == ImGuiKey_F1 && screenFocus; }
  bool arg(const S& a, const S& v) override {
    if (a == "--open") { argOpen = v; return true; }
    if (a == "--panel") { argPanel = v; return true; }
    if (a == "--frames") { argFrames = atoi(v.c_str()); return true; }
    if (a == "--fullscreen") { testFull = v; return true; }
    if (a == "--type") { argType = v; return true; }
    if (a == "--break") { argBreak = (int)strtol(v.c_str(), nullptr, 16); return true; }
    if (a == "--stop") { argStop = v != "0"; return true; }
    if (a == "--rip") { argRip = v != "0"; return true; }
    if (a == "--border") { smallBorder = v == "small"; return true; }
    return false;
  }
  void drop(const S& f) override { dropped.push_back(f); app::wake(); }
  void applyArgs() {
    if (argsDone) return;
    argsDone = true;
    if (!argPanel.empty()) setPanel(argPanel == "debugger" ? 1 : argPanel == "sprites" ? 2 : argPanel == "chars" ? 3 : argPanel == "music" ? 4 : 0);
    if (!argOpen.empty()) openPath(argOpen);
    if (!argType.empty()) { S t; for (char ch : argType) t += ch == '|' ? '\r' : (char)toupper((unsigned char)ch); c64->type(t); }
    if (argBreak >= 0 && panel == 1) dbg.addExecBreak(argBreak);
    // run the first frames at once (test pictures)
    for (int i = 0; i < argFrames && running; i++) {
      if (argRip && i == argFrames / 3 && !ripper) startRip();
      runOne();
      c64->sid.takeSamples(samples);
      musicSamples();
    }
    if (argStop && panel == 1 && running) { dbg.breakNow(); for (int i = 0; i < 3 && running; i++) runOne(); }
    updateScreen();
  }

  // ---------------------------------------------------------------- machine
  void buildMachine() {
    if (ripper) { ripper->stop(); ripper.reset(); ripErr = "The C64 was replaced; search again."; }
    auto m = std::make_unique<C64>(romset.c64);
    m->sid.setModel(sidModel);
    if (sound.out.ok) m->sid.setSampleRate(sound.out.rate);
    m->tape = std::make_unique<Datasette>();
    // real 1541 with its DOS ROM, otherwise the virtual drive (fast loader + drive code)
    m->enableDrive(truedrive && !romset.dos.empty() ? &romset.dos : nullptr);
    C64* old = c64.get();
    dbg.attach(m.get(), old);
    c64 = std::move(m);
    remount();
    c64->reset(true);
    spr.attach(c64.get());
    chr.attach(c64.get());
    keys.clear(c64.get());
    running = true;
    sound.start(c64->sid);
  }
  void remount() {
    std::shared_ptr<media::Disk> d = diskIndex >= 0 && diskIndex < (int)disks.size() ? disks[diskIndex] : nullptr;
    c64->disk = d ? std::static_pointer_cast<media::Source>(d) : nullptr;
    if (c64->drive) { if (d) c64->drive->insert(d); else c64->drive->eject(); }
    c64->tapeImage = t64;
    if (tape) c64->tape->insert(tape); else c64->tape->eject();
    try { c64->insertCart(cart); }
    catch (std::exception& e) { error = e.what(); cart.reset(); c64->insertCart(nullptr); }
    c64->updateMap();
  }
  void hardReset() {
    c64->reset(true);
    c64->releaseAllKeys();
    keys.clear(c64.get());
    running = true;
    dbg.afterReset();
  }

  // ---------------------------------------------------------------- media
  void openDialog() {
    app::openFile({ { "C64 files", "prg;p00;d64;g64;t64;tap;crt;zip;bin" } }, [this](std::vector<S> f) { if (!f.empty()) openPath(f[0]); }, false, "media");
  }
  void openPath(const S& path) {
    error.clear();
    Bytes bytes;
    if (!app::readFile(path, bytes)) { error = app::baseName(path) + " could not be read."; return; }
    try {
      lastFileName = app::baseName(path);
      auto items = media::load(lastFileName, bytes);
      if (items.empty()) throw std::runtime_error("The file holds nothing the C64 can load.");
      attach(items, autostart);
    } catch (std::exception& e) { error = e.what(); }
    screenFocus = true;
  }
  void say(const S& t, double secs) { notice = t; noticeUntil = app::now() + secs; }
  void attach(std::vector<media::Image>& items, bool start) {
    std::vector<std::shared_ptr<media::Disk>> found;
    for (auto& i : items) if (i.kind == "disk") found.push_back(i.disk);
    media::Image* first = &items[0];
    if (!found.empty()) {
      disks = found; diskIndex = 0;
      for (auto& i : items) if (i.kind == "disk") { first = &i; break; }
    }
    for (auto& i : items) {
      if (i.kind == "tap") { tape = i.tap; tapeName = i.name; t64.reset(); }
      if (i.kind == "t64") { t64 = i.t64; tape.reset(); }
      if (i.kind == "crt") cart = i.crt;
    }
    const S& k = first->kind;
    if (k == "prg" && !start) {
      c64->injectPrg(first->prg);
      say("Program loaded into memory. Type RUN to start it.", 4);
    } else if (k == "crt") {
      remount();
      if (!cart) return;
      hardReset();
      say("Cartridge: " + (c64->cart ? c64->cart->name : S()) + " \xE2\x80\x93 " + (first->crt->title.empty() ? first->name : first->crt->title), 4);
    } else if (k == "prg") {
      startPrg(first->prg);
    } else if (k == "disk") {
      remount();
      if (start) startDisk({});
      if (c64->drive && c64->drive->hle && first->disk->format == "g64")
        say("Without the 1541 ROM, G64 images are read through the fast loader; copy-protected disks need the real drive.", 7);
    } else if (k == "t64") {
      remount();
      if (start && !first->t64->files.empty()) {
        auto& f = first->t64->files[0];
        startPrg(f.data);
      }
    } else if (k == "tap") {
      remount();
      if (start) {
        hardReset();
        // press PLAY together with LOAD; device 1 is given because the Open ROMs default to 8
        C64::TypeItem it; it.fn = [this]() { c64->tape->rewind(); c64->tape->play(); };
        c64->typeQueue.push_back(it);
        c64->type("LOAD\"\",1,1\rRUN\r");
        say("The tape is playing. Turbo loaders read the tape in real time \xE2\x80\x93 Warp speeds it up.", 6);
      } else c64->tape->play();
    }
    app::setTitleSuffix(lastFileName);
  }
  void startPrg(const Bytes& data) {
    if (cart) { cart.reset(); remount(); }
    hardReset();
    Bytes d = data;
    C64::TypeItem it;
    it.fn = [this, d]() {
      auto r = c64->injectPrg(d);
      c64->type(r.start == 0x0801 ? "RUN\r" : "SYS" + std::to_string(r.start) + "\r");
    };
    c64->typeQueue.push_back(it);
  }
  void startDisk(const Bytes& nameBytes) {
    if (cart) { cart.reset(); remount(); }
    hardReset();
    S name = nameBytes.empty() ? S("*") : media::petsciiToText(nameBytes);
    name.erase(std::remove(name.begin(), name.end(), '"'), name.end());
    c64->type("LOAD\"" + name + "\",8,1\rRUN\r");
  }
  void ejectDisk() { disks.clear(); diskIndex = -1; remount(); }
  void saveDisk() {
    if (diskIndex < 0) return;
    auto d = disks[diskIndex];
    S base = d->name;
    size_t dot = base.find_last_of('.');
    if (dot != S::npos) base = base.substr(0, dot);
    if (d->format == "g64") saveBytes(base + ".g64", d->toG64(), "G64 disk images", "g64");
    else {
      if (d->dirty) d->syncFromGcr();
      saveBytes(base + ".d64", d->dirty ? d->toD64() : d->sectors, "D64 disk images", "d64");
    }
  }

  // ---------------------------------------------------------------- running
  void runOne() {
    keys.process(*c64);
    applyJoystick();
    // false: the debugger stopped the C64 in the middle of the frame
    if (!c64->runFrame() && dbg.open) dbg.onStop();
    for (auto it = screenKeyDown.begin(); it != screenKeyDown.end();) {
      if (it->second > 0 && --it->second == 0 && !ImGui::IsMouseDown(0)) {
        keys.screenKeys.erase(it->first);
        if (it->first == "RESTORE") c64->restoreKey(false); else keys.apply(*c64);
        it = screenKeyDown.erase(it);
      } else ++it;
    }
  }
  void applyJoystick() {
    int p = port == 1 ? 0 : 1;
    int bits[2] = { 0, 0 };
    bits[p] |= keys.joyBits();
    bool space = false;
    for (size_t i = 0; i < pads.size() && i < 2; i++) {
      SDL_Gamepad* g = pads[i].g;
      if (!g) continue;
      int b = 0;
      int ax = SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_LEFTX), ay = SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_LEFTY);
      if (ay < -16000 || SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_DPAD_UP)) b |= 1;
      if (ay > 16000 || SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_DPAD_DOWN)) b |= 2;
      if (ax < -16000 || SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_DPAD_LEFT)) b |= 4;
      if (ax > 16000 || SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_DPAD_RIGHT)) b |= 8;
      if (SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_SOUTH) || SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_EAST) ||
          SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_WEST) || SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > 16000 ||
          SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > 16000) b |= 16;
      if (SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_NORTH)) space = true;
      bits[i == 0 ? p : 1 - p] |= b;
    }
    c64->setJoystick(0, bits[0]);
    c64->setJoystick(1, bits[1]);
    if (space != padSpace) { padSpace = space; c64->key("SPACE", space); }
  }
  void pollPads() {
    if (!padsOk) return;
    int n = 0;
    SDL_JoystickID* ids = SDL_GetGamepads(&n);
    std::vector<Pad> now;
    for (int i = 0; i < n; i++) {
      Pad p;
      p.g = SDL_GetGamepadFromID(ids[i]);
      if (!p.g) p.g = SDL_OpenGamepad(ids[i]);
      if (!p.g) continue;
      const char* nm = SDL_GetGamepadName(p.g);
      p.name = nm ? nm : "Gamepad";
      if (p.name.size() > 32) p.name.resize(32);
      now.push_back(p);
    }
    SDL_free(ids);
    pads = now;
  }
  void musicSamples() {
    if (!rec || samples.empty()) return;
    float peak = rec->peak;
    for (float s : samples) {
      float v = std::clamp(s * 0.9f, -1.0f, 1.0f);
      rec->pcm.push_back((int16_t)(v * 32767));
      peak = std::max(peak, std::fabs(v));
    }
    rec->peak = peak;
    if (rec->pcm.size() >= (size_t)rec->rate * 600) stopRec("The recording reached 10 minutes and was saved.");
  }
  void tick() override {}
  void step() {
    if (!c64 || !running) { pacer.reset(); return; }
    int frames = 0;
    if (warp) {
      double t0 = app::now();
      do { runOne(); frames++; } while (running && app::now() - t0 < 0.014);
      c64->sid.takeSamples(samples);
      musicSamples();
    } else {
      int n = pacer.due(app::now(), 4);
      for (int i = 0; i < n && running; i++) {
        runOne();
        c64->sid.takeSamples(samples);
        musicSamples();
        if (soundOn) sound.feed(c64->sid, samples);
        frames++;
      }
    }
    frameCount += frames;
    if (frames) updateScreen();
    double now = app::now();
    if (now - speedT >= 1) { speed = (int)std::lround(frameCount / (now - speedT) / 50.125 * 100); frameCount = 0; speedT = now; }
  }
  void updateScreen() {
    int cx = smallBorder ? 16 : 0, cy = smallBorder ? 20 : 0;
    int w = VIC6569::W - 2 * cx, h = VIC6569::H - 2 * cy;
    screenTex.update(c64->vic.fb + cy * VIC6569::W + cx, w, h, VIC6569::W * 4, false, !smooth);
  }
  void setPaused(bool p) {
    // with the debugger open, Pause stops at the next instruction and Resume goes on from there
    if (dbg.open) {
      if (p && running) dbg.breakNow();
      else if (!p && dbg.stopped) dbg.cont();
      return;
    }
    running = !p;
    if (!running) sound.clear(); else pacer.reset();
  }
  void setPanel(int p) {
    if (p == panel && dbg.open == (p == 1)) { /* already */ }
    panel = p;
    app::store::setNum("emu.panel", panel);
    // the ripper needs a debug state: it uses the one of the debugger while that is open
    if (ripper && panel == 1) ripper->releaseDbg();
    dbg.setOpen(panel == 1);
    if (ripper && panel != 1) ripper->needDbg();
    spr.setOpen(panel == 2);
    chr.setOpen(panel == 3);
  }

  // ---------------------------------------------------------------- snapshots
  void saveState() {
    snapshot = c64->saveState();
    snapDrive = c64->drive && !c64->drive->hle; snapOriginal = romset.allOriginal();
    std::vector<uint8_t> f = { (uint8_t)snapDrive, (uint8_t)snapOriginal };
    f.insert(f.end(), snapshot.begin(), snapshot.end());
    app::writeFile(app::prefDir() + "/state.c64s", f.data(), f.size());
    say("State saved (also kept for the next start).", 3);
  }
  void loadState() {
    if (snapshot.empty()) return;
    if (snapOriginal != romset.allOriginal()) {
      error = S("This state was saved with ") + (snapOriginal ? "the original" : "the free Open") + " ROMs and cannot be restored now.";
      return;
    }
    bool driveNow = c64->drive && !c64->drive->hle;
    if (driveNow != snapDrive) { error = "This state was saved with the " + S(snapDrive ? "real 1541 drive" : "virtual drive") + " and cannot be restored now."; return; }
    if (!c64->loadState(snapshot)) { error = "The state could not be restored."; return; }
    if (sound.out.ok) c64->sid.setSampleRate(sound.out.rate);
    sound.clear();
    running = true;
    dbg.afterReset();
    updateScreen();
    say("State loaded.", 2);
  }

  // ---------------------------------------------------------------- paste
  void pasteText() {
    const char* t = SDL_GetClipboardText();
    S text = t ? t : "";
    SDL_free((void*)t);
    if (text.empty()) { say("The clipboard holds no text.", 3); return; }
    S out;
    for (size_t i = 0; i < text.size(); i++) {
      unsigned char ch = text[i];
      if (ch == '\r') continue;
      if (ch == '\n') { out += '\r'; continue; }
      if (ch >= 0x80) { while (i + 1 < text.size() && ((unsigned char)text[i + 1] & 0xC0) == 0x80) i++; continue; }
      int u = toupper(ch);
      if (u >= 0x20 && u <= 0x5D) out += (char)u;
    }
    c64->type(out);
    screenFocus = true;
  }

  // ---------------------------------------------------------------- music
  void startRec() {
    rec = std::make_unique<Rec>();
    rec->rate = (int)std::lround(c64->sid.sampleRate ? c64->sid.sampleRate : 44100);
    recNote = running ? "" : "The C64 is paused: the recording starts when it runs again.";
  }
  S musicBase() const {
    S n = lastFileName;
    size_t dot = n.find_last_of('.');
    if (dot != S::npos) n = n.substr(0, dot);
    S o;
    for (unsigned char c : n) {
      if (isalnum(c) || c == '_' || c == '-') o += (char)c;
      else if (c == ' ' && !o.empty() && o.back() != '-') o += '-';
    }
    while (!o.empty() && o.back() == '-') o.pop_back();
    return o.empty() ? S("c64-music") : o;
  }
  void stopRec(const S& msg = "") {
    std::unique_ptr<Rec> r = std::move(rec);
    if (!r || r->pcm.empty()) { recNote = "Nothing was recorded."; return; }
    size_t n = r->pcm.size(), bytes = 44 + n * 2;
    std::vector<uint8_t> w(bytes);
    auto u32 = [&](int o, uint32_t v) { for (int i = 0; i < 4; i++) w[o + i] = (v >> (8 * i)) & 255; };
    auto u16 = [&](int o, int v) { w[o] = v & 255; w[o + 1] = (v >> 8) & 255; };
    memcpy(&w[0], "RIFF", 4); u32(4, (uint32_t)bytes - 8); memcpy(&w[8], "WAVEfmt ", 8);
    u32(16, 16); u16(20, 1); u16(22, 1); u32(24, r->rate); u32(28, r->rate * 2); u16(32, 2); u16(34, 16);
    memcpy(&w[36], "data", 4); u32(40, (uint32_t)n * 2);
    memcpy(&w[44], r->pcm.data(), n * 2);
    saveBytes(musicBase() + ".wav", w, "WAV sound", "wav");
    recNote = msg.empty() ? "Recorded " + timeStr((double)n / r->rate) + " (" + kb((double)bytes) + ")." : msg;
  }
  void startRip() {
    if (ripper) return;
    hasRip = false; ripErr.clear();
    ripper = std::make_unique<rip::Ripper>(*c64, [this](const rip::Result& r) {
      if (!r.error.empty()) ripErr = r.error;
      else {
        ripRes = r; hasRip = true;
        S n = lastFileName;
        size_t dot = n.find_last_of('.');
        if (dot != S::npos) n = n.substr(0, dot);
        for (auto& c : n) if (c == '_' || c == '-') c = ' ';
        ripName = n.substr(0, 32); ripAuthor.clear(); ripReleased.clear();
      }
      ripDone = true;
    });
  }
  bool ripDone = false;
  void saveSid() {
    if (!hasRip) return;
    auto latin = [](const S& s) {
      S o;
      for (size_t i = 0; i < s.size(); i++) {
        unsigned char c = s[i];
        if (c < 0x80) { o += c >= 0x20 ? (char)c : '?'; continue; }
        int cp = 0, len = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : 2;
        cp = c & (0x3F >> (len - 1));
        for (int k = 1; k < len && i + 1 < s.size(); k++) cp = (cp << 6) | (s[++i] & 0x3F);
        o += cp >= 0xA0 && cp <= 0xFF ? (char)cp : '?';
      }
      return o;
    };
    rip::Info info{ latin(ripName), latin(ripAuthor), latin(ripReleased) };
    saveBytes(musicBase() + ".sid", rip::psid(ripRes, info), "SID files", "sid");
  }

  // ---------------------------------------------------------------- menus
  void menuFile() override {
    if (ImGui::MenuItem("Open\xE2\x80\xA6", "Ctrl+O")) openDialog();
    ImGui::Separator();
    if (ImGui::MenuItem("New blank disk")) newDisk();
    if (ImGui::MenuItem("Save disk\xE2\x80\xA6", nullptr, false, diskIndex >= 0)) saveDisk();
    if (ImGui::MenuItem("Eject disk", nullptr, false, diskIndex >= 0)) ejectDisk();
    if (ImGui::MenuItem("Eject tape", nullptr, false, tape || t64)) { tape.reset(); t64.reset(); remount(); }
    if (ImGui::MenuItem("Remove cartridge", nullptr, false, (bool)cart)) { cart.reset(); remount(); hardReset(); }
    ImGui::Separator();
    if (ImGui::MenuItem("Save state")) saveState();
    if (ImGui::MenuItem("Load state", nullptr, false, !snapshot.empty())) loadState();
    ImGui::Separator();
    if (ImGui::MenuItem("C64 ROMs\xE2\x80\xA6")) romWin.open = true;
    ImGui::Separator();
  }
  void menus() override {
    if (ImGui::BeginMenu("Machine")) {
      if (ImGui::MenuItem(running ? "Pause" : "Resume", "Pause")) setPaused(running);
      if (ImGui::MenuItem("Reset", "Ctrl+F12")) hardReset();
      if (ImGui::MenuItem("Warp", nullptr, warp)) { warp = !warp; sound.clear(); }
      if (ImGui::MenuItem("Sound", nullptr, soundOn)) toggleSound();
      if (ImGui::MenuItem("Paste text", "Ctrl+V")) pasteText();
      if (ImGui::MenuItem("Swap joystick port")) swapJoy();
      ImGui::Separator();
      if (ImGui::MenuItem("Debugger", nullptr, panel == 1)) setPanel(panel == 1 ? 0 : 1);
      if (ImGui::MenuItem("Sprites", nullptr, panel == 2)) setPanel(panel == 2 ? 0 : 2);
      if (ImGui::MenuItem("Characters", nullptr, panel == 3)) setPanel(panel == 3 ? 0 : 3);
      if (ImGui::MenuItem("Music", nullptr, panel == 4)) setPanel(panel == 4 ? 0 : 4);
      ImGui::EndMenu();
    }
  }
  void newDisk() {
    auto d = media::blankDisk("NEW DISK");
    d->name = "new-disk.d64";
    disks.push_back(d); diskIndex = (int)disks.size() - 1;
    remount();
    say("Blank disk inserted. Save with SAVE\"NAME\",8 and save the disk afterwards (File menu).", 5);
  }
  void toggleSound() {
    soundOn = !soundOn; app::store::setNum("emu.sound", soundOn);
    sound.setOn(soundOn);
    if (soundOn) sound.start(c64->sid);
  }
  void swapJoy() { port = port == 1 ? 2 : 1; app::store::setNum("emu.port", port); say("Joystick now in port " + std::to_string(port) + ".", 2); }

  // ---------------------------------------------------------------- frame
  void frame() override {
    if (!dropped.empty()) { auto d = std::move(dropped); dropped.clear(); openPath(d[0]); }
    applyArgs();
    pollPads();
    if (ripDone) { ripDone = false; ripper.reset(); }
    step();
    if (running || rec || ripper) app::animate();
    else app::wakeAfter(0.25);
    if (!testFull.empty()) testFullscreen();
    bool full = app::isFullscreen();
    app::setChrome(!full);
    if (full && ImGui::IsKeyPressed(ImGuiKey_Escape, false) && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) {
      app::toggleFullscreen();       // Escape leaves the full screen (there it is not RUN/STOP)
      keys.clear(c64.get());
      return;
    }
    if (full) { fullscreenView(); globalKeys(); return; }
    bool clicked = ImGui::IsMouseClicked(0);
    screenHit = false;
    sidebar();
    ui::beginView(false, false);
    toolbar();
    float W = ImGui::GetContentRegionAvail().x, H = ImGui::GetContentRegionAvail().y;
    float pad = ui::s(14);
    if (panel) {
      float lw = panel == 1 ? std::clamp(W * 0.3f, ui::s(340), ui::s(520)) : std::clamp(W * 0.36f, ui::s(380), ui::s(560));
      ImGui::SetCursorPos(ImVec2(ImGui::GetCursorPosX() + pad, ImGui::GetCursorPosY() + pad * 0.6f));
      ImGui::BeginChild("##scr", ImVec2(lw - pad, H - pad), 0, ImGuiWindowFlags_NoScrollbar);
      screenColumn(lw - pad, H - pad);
      ImGui::EndChild();
      ImGui::SameLine(0, pad);
      ImGui::BeginChild("##panel", ImVec2(W - lw - pad, H - pad * 0.6f), 0, 0);
      drawPanel(W - lw - pad * 2, H - pad);
      ImGui::EndChild();
    } else {
      ImGui::SetCursorPos(ImVec2(ImGui::GetCursorPosX() + pad, ImGui::GetCursorPosY() + pad * 0.6f));
      ImGui::BeginChild("##scr", ImVec2(W - pad * 2, H - pad), 0, ImGuiWindowFlags_NoScrollbar);
      screenColumn(W - pad * 2, H - pad);
      ImGui::EndChild();
    }
    ui::endView();
    romWin.draw(romset);
    if (clicked && !screenHit) screenFocus = false;
    globalKeys();
  }
  bool screenHit = false;

  void toolbar() {
    ui::beginToolbar();
    if (ui::button("Open\xE2\x80\xA6", true)) openDialog();
    ImGui::SameLine();
    if (ui::button(running || (dbg.open && !dbg.stopped) ? "Pause" : "Resume")) setPaused(running && !(dbg.open && dbg.stopped));
    ImGui::SameLine();
    if (ui::button("Reset")) hardReset();
    if (ImGui::IsItemHovered()) ui::tooltip("Ctrl+F12");
    ImGui::SameLine();
    auto toggle = [](const char* l, bool on, const char* tip) {
      if (on) ImGui::PushStyleColor(ImGuiCol_Button, app::col4(ui::alpha(app::theme().accent, 0.35f)));
      bool r = ui::button(l);
      if (on) ImGui::PopStyleColor();
      if (tip && ImGui::IsItemHovered()) ui::tooltip(tip);
      return r;
    };
    if (toggle(soundOn ? "Sound on" : "Sound off", soundOn, nullptr)) toggleSound();
    ImGui::SameLine();
    if (toggle("Warp", warp, "Run as fast as possible (no sound)")) { warp = !warp; sound.clear(); }
    ImGui::SameLine();
    if (ui::button("Save state")) saveState();
    ImGui::SameLine();
    ImGui::BeginDisabled(snapshot.empty());
    if (ui::button("Load state")) loadState();
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ui::button("Paste text")) pasteText();
    if (ImGui::IsItemHovered()) ui::tooltip("Types the text of the clipboard on the C64 (Ctrl+V)");
    ImGui::SameLine();
    if (ui::button("Full screen")) app::toggleFullscreen();
    if (ImGui::IsItemHovered()) ui::tooltip("F11");
    // panels at the right
    static const char* P[4] = { "Debugger", "Sprites", "Characters", "Music" };
    float pw = 0;
    for (auto* l : P) pw += ImGui::CalcTextSize(l).x + ImGui::GetStyle().FramePadding.x * 2 + ImGui::GetStyle().ItemSpacing.x;
    float right = ImGui::GetWindowContentRegionMax().x - pw;
    ImGui::SameLine();
    if (ImGui::GetCursorPosX() < right) ImGui::SetCursorPosX(right);
    for (int i = 0; i < 4; i++) {
      if (i) ImGui::SameLine();
      if (toggle(P[i], panel == i + 1, nullptr)) setPanel(panel == i + 1 ? 0 : i + 1);
    }
    ui::endToolbar();
  }

  // the C64 picture at the largest size that fits, with the PAL pixel shape
  ImVec2 picA, picB;
  void drawScreen(ImVec2 a, ImVec2 b, bool clickable) {
    int cw = VIC6569::W - (smallBorder ? 32 : 0), chh = VIC6569::H - (smallBorder ? 40 : 0);
    float W = b.x - a.x, H = b.y - a.y;
    float ar = cw * (float)PIXEL_ASPECT / chh;
    float dw = W, dh = W / ar;
    if (dh > H) { dh = H; dw = H * ar; }
    ImVec2 p(std::floor(a.x + (W - dw) / 2), std::floor(a.y + (H - dh) / 2));
    picA = p; picB = ImVec2(p.x + dw, p.y + dh);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(a, b, IM_COL32(0, 0, 0, 255));
    app::addImage(dl, screenTex, picA, picB);
    // where the beam is while the debugger stops the C64
    int bx, by;
    if (dbg.beam(bx, by)) {
      int cx = smallBorder ? 16 : 0, cy = smallBorder ? 20 : 0;
      float sx = dw / cw, sy = dh / chh;
      float y = p.y + (by - cy) * sy, x = p.x + (bx - cx) * sx;
      if (by - cy >= 0 && by - cy < chh) {
        dl->AddRectFilled(ImVec2(p.x, y), ImVec2(p.x + dw, y + std::max(1.0f, sy)), IM_COL32(255, 92, 80, 140));
        if (bx - cx >= 0 && bx - cx < cw) dl->AddRectFilled(ImVec2(x, y - 3 * sy), ImVec2(x + 2 * sx, y + 4 * sy), IM_COL32(255, 255, 255, 255));
      }
    }
    if (clickable) {
      ImGui::SetCursorScreenPos(a);
      ImGui::SetNextItemAllowOverlap();     // buttons drawn later on top of the screen (full screen bar) get the mouse
      ImGui::InvisibleButton("##screen", ImVec2(W, H));
      if (ImGui::IsItemClicked()) { screenFocus = true; }
      if (ImGui::IsItemHovered() && ImGui::IsMouseClicked(0)) screenHit = true;
      if (screenFocus) dl->AddRect(ImVec2(picA.x - 2, picA.y - 2), ImVec2(picB.x + 2, picB.y + 2), ui::alpha(app::theme().accent, 0.8f), 3.0f, 2.0f);
    }
  }
  void screenColumn(float w, float h) {
    const auto& th = app::theme();
    float lh = ImGui::GetTextLineHeight();
    static const struct { const char* key; const char* label; } CK[13] = {
      { "RUN_STOP", "RUN/STOP" }, { "RESTORE", "RESTORE" }, { "CBM", "C=" }, { "CTRL", "CTRL" }, { "HOME", "CLR/HOME" }, { "F1", "F1" }, { "F3", "F3" },
      { "F5", "F5" }, { "F7", "F7" }, { "LEFT_ARROW", "\xE2\x86\x90" }, { "UP_ARROW", "\xE2\x86\x91" }, { "POUND", "\xC2\xA3" }, { "SPACE", "SPACE" } };
    int keyRows = 1;
    { float xr = 0; for (int i = 0; i < 13; i++) { float bw = ImGui::CalcTextSize(CK[i].label).x + ImGui::GetStyle().FramePadding.x * 2;
        if (i && xr + ui::s(4) + bw <= w) xr += ui::s(4) + bw; else { if (i) keyRows++; xr = bw; } } }
    float below = lh + ui::s(10) + (ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.y) * keyRows + ui::s(14) + (error.empty() ? 0 : lh * 2) + (notice.empty() ? 0 : lh * 2);
    ImVec2 a = ImGui::GetCursorScreenPos();
    float sh = std::max(ui::s(160), h - below);
    drawScreen(a, ImVec2(a.x + w, a.y + sh), true);
    ImGui::SetCursorScreenPos(ImVec2(a.x, a.y + sh + ui::s(6)));
    // status line
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 p = ImGui::GetCursorScreenPos();
    bool led = c64->drive && c64->drive->led;
    dl->AddCircleFilled(ImVec2(p.x + ui::s(6), p.y + lh / 2), ui::s(5), led ? IM_COL32(255, 70, 60, 255) : ui::alpha(th.inkSoft, 0.35f));
    ImGui::SetCursorScreenPos(ImVec2(p.x + ui::s(16), p.y));
    auto d = diskIndex >= 0 ? disks[diskIndex] : nullptr;
    S drive = "Drive 8: " + (d ? d->name : S("empty"));
    if (c64->drive && c64->drive->motor && !c64->drive->hle) {
      char b[32]; snprintf(b, sizeof b, "%g", c64->drive->halfTrack / 2.0);
      drive = "Drive 8: track " + S(b);
    }
    ImGui::TextUnformatted(drive.c_str());
    if (tape) {
      ImGui::SameLine(0, ui::s(14));
      double secs = c64->tape->elapsed / C64::CLOCK;
      S st = S("Tape ") + (c64->tape->running ? "\xE2\x96\xB6 " : c64->tape->playing ? "\xE2\x96\xB7 " : "\xE2\x96\xA0 ") + timeStr(secs);
      ImGui::TextUnformatted(st.c_str());
    }
    S right = "Joystick: port " + std::to_string(port) + "  \xC2\xB7  " + std::to_string(running ? speed : 0) + " %";
    float rw = ImGui::CalcTextSize(right.c_str()).x;
    ImGui::SameLine(std::max(ImGui::GetCursorPosX(), w - rw));
    ImGui::TextColored(app::col4(th.inkSoft), "%s", right.c_str());
    // C64 keys
    ImGui::Dummy(ImVec2(0, ui::s(2)));
    float x0 = ImGui::GetCursorPosX(), xr = x0;
    for (int i = 0; i < 13; i++) {
      float bw = ImGui::CalcTextSize(CK[i].label).x + ImGui::GetStyle().FramePadding.x * 2;
      if (i && xr + ui::s(4) + bw <= x0 + w) { ImGui::SameLine(0, ui::s(4)); xr += ui::s(4) + bw; }
      else xr = x0 + bw;
      bool down = keys.screenKeys.count(CK[i].key) > 0;
      if (down) ImGui::PushStyleColor(ImGuiCol_Button, app::col4(th.accent));
      ImGui::Button(CK[i].label);
      if (down) ImGui::PopStyleColor();
      if (ImGui::IsItemActivated()) {
        S k = CK[i].key;
        keys.screenKeys.insert(k);
        screenKeyDown[k] = 5;
        if (k == "RESTORE") c64->restoreKey(true); else keys.apply(*c64);
        screenFocus = true; screenHit = true;
      }
    }
    if (!error.empty()) { ImGui::PushTextWrapPos(x0 + w); ImGui::TextColored(app::col4(th.bad), "%s", error.c_str()); ImGui::PopTextWrapPos(); }
    if (!notice.empty() && app::now() < noticeUntil) { ImGui::PushTextWrapPos(x0 + w); ImGui::TextColored(app::col4(th.inkSoft), "%s", notice.c_str()); ImGui::PopTextWrapPos(); }
    else notice.clear();
  }
  // test: full screen on, then a mouse move and a click on Leave (synthetic events, as a user would do)
  void testFullscreen() {
    ImGuiIO& io = ImGui::GetIO();
    testStep++;
    if (testStep == 2) app::toggleFullscreen();
    if (testStep == 6) io.AddMousePosEvent(200, 200);          // the mouse moves: the bar appears
    if (testFull == "escape") {
      if (testStep == 10) io.AddKeyEvent(ImGuiKey_Escape, true);
      if (testStep == 12) io.AddKeyEvent(ImGuiKey_Escape, false);
      if (testStep == 20) fprintf(stderr, "full screen after Escape: %s\n", app::isFullscreen() ? "still on" : "off");
      return;
    }
    if (testFull != "leave" || testStep < 10 || leaveB.x <= 0) return;
    ImVec2 c((leaveA.x + leaveB.x) / 2, (leaveA.y + leaveB.y) / 2);
    if (testStep == 10) io.AddMousePosEvent(c.x, c.y);
    if (testStep == 12) io.AddMouseButtonEvent(0, true);
    if (testStep == 14) { io.AddMouseButtonEvent(0, false); fprintf(stderr, "clicked Leave at %.0f,%.0f\n", c.x, c.y); }
    if (testStep == 20) fprintf(stderr, "full screen after the click: %s\n", app::isFullscreen() ? "still on" : "off");
  }
  void fullscreenView() {
    ImVec2 a = ImGui::GetWindowPos(), sz = ImGui::GetWindowSize();
    bool clicked = ImGui::IsMouseClicked(0);
    screenHit = false;
    drawScreen(a, ImVec2(a.x + sz.x, a.y + sz.y), true);
    screenFocus = true;
    (void)clicked;
    // a bar with a few buttons while the mouse moves
    ImGuiIO& io = ImGui::GetIO();
    if (io.MouseDelta.x != 0 || io.MouseDelta.y != 0) barUntil = app::now() + 2;
    if (app::now() < barUntil) {
      ImGui::SetCursorScreenPos(ImVec2(a.x + sz.x - ui::s(400), a.y + ui::s(12)));
      ImGui::BeginGroup();
      // RUN/STOP: in full screen the Escape key leaves the full screen
      bool down = keys.screenKeys.count("RUN_STOP") > 0;
      if (down) ImGui::PushStyleColor(ImGuiCol_Button, app::col4(app::theme().accent));
      ImGui::Button("RUN/STOP");
      if (down) ImGui::PopStyleColor();
      if (ImGui::IsItemActivated()) { keys.screenKeys.insert("RUN_STOP"); screenKeyDown["RUN_STOP"] = 5; keys.apply(*c64); }
      ui::tooltip("The RUN/STOP key of the C64 (Escape leaves the full screen)");
      ImGui::SameLine();
      if (ui::button(running ? "Pause" : "Resume")) setPaused(running);
      ImGui::SameLine();
      if (ui::button("Reset")) hardReset();
      ImGui::SameLine();
      if (ui::button("Swap port")) swapJoy();
      ImGui::SameLine();
      if (ui::button("Leave")) app::toggleFullscreen();
      leaveA = ImGui::GetItemRectMin(); leaveB = ImGui::GetItemRectMax();
      ui::tooltip("Leave the full screen (Escape or F11)");
      ImGui::EndGroup();
      app::wakeAfter(0.5);
    } else ImGui::SetMouseCursor(ImGuiMouseCursor_None);
  }

  // ---------------------------------------------------------------- sidebar
  void sidebar() {
    const auto& th = app::theme();
    ui::beginSidebar(300);
    if (ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) && ImGui::IsMouseClicked(0)) screenFocus = false;
    float w = ImGui::GetContentRegionAvail().x;
    ui::section("Media", true);
    if (ui::button("Open a file\xE2\x80\xA6", true, w)) openDialog();
    ui::note("Or drop one on the window: PRG, P00, D64, G64, T64, TAP, CRT or ZIP.");
    if (ui::check("Start automatically", autostart)) app::store::setNum("emu.autostart", autostart);
    auto slot = [&](const char* label, const S& name) {
      ImGui::PushFont(app::fontBold, 0);
      ImGui::TextUnformatted(label);
      ImGui::PopFont();
      ImGui::SameLine(ui::s(80));
      ImGui::TextColored(app::col4(name.empty() ? th.inkSoft : th.ink), "%s", name.empty() ? "empty" : name.c_str());
    };
    ImGui::Dummy(ImVec2(0, ui::s(4)));
    auto d = diskIndex >= 0 ? disks[diskIndex] : nullptr;
    slot("Disk", d ? d->name + (d->dirty ? " (changed)" : "") : S());
    if (disks.size() > 1) {
      ImGui::SetNextItemWidth(w);
      if (ImGui::BeginCombo("##disksel", d ? d->name.c_str() : "")) {
        for (int i = 0; i < (int)disks.size(); i++) if (ImGui::Selectable((disks[i]->name + "##" + std::to_string(i)).c_str(), i == diskIndex)) {
          diskIndex = i; remount(); say("Disk changed: " + disks[i]->name, 2.5);
        }
        ImGui::EndCombo();
      }
    }
    float bw = (w - ui::s(8)) / 3;
    if (ui::button("New disk", false, bw)) newDisk();
    ImGui::SameLine(0, ui::s(4));
    ImGui::BeginDisabled(!d);
    if (ui::button("Save\xE2\x80\xA6", false, bw)) saveDisk();
    ImGui::SameLine(0, ui::s(4));
    if (ui::button("Eject##disk", false, bw)) ejectDisk();
    ImGui::EndDisabled();
    ImGui::Dummy(ImVec2(0, ui::s(4)));
    slot("Tape", tape ? tapeName : t64 ? t64->name : S());
    float bw4 = (w - ui::s(12)) / 4;
    ImGui::BeginDisabled(!tape);
    if (ui::button("Play", false, bw4)) c64->tape->play();
    ImGui::SameLine(0, ui::s(4));
    if (ui::button("Stop", false, bw4)) c64->tape->stop();
    ImGui::SameLine(0, ui::s(4));
    if (ui::button("Rewind", false, bw4)) c64->tape->rewind();
    ImGui::EndDisabled();
    ImGui::SameLine(0, ui::s(4));
    ImGui::BeginDisabled(!tape && !t64);
    if (ui::button("Eject##tape", false, bw4)) { tape.reset(); t64.reset(); remount(); }
    ImGui::EndDisabled();
    if (tape) {
      ImVec2 p = ImGui::GetCursorScreenPos();
      float pr = (float)c64->tape->progress();
      ImGui::GetWindowDrawList()->AddRectFilled(p, ImVec2(p.x + w, p.y + ui::s(4)), th.surface2, ui::s(2));
      ImGui::GetWindowDrawList()->AddRectFilled(p, ImVec2(p.x + w * pr, p.y + ui::s(4)), th.accent, ui::s(2));
      ImGui::Dummy(ImVec2(w, ui::s(6)));
    }
    ImGui::Dummy(ImVec2(0, ui::s(4)));
    slot("Cartridge", cart ? (cart->title.empty() ? cart->name : cart->title) : S());
    ImGui::BeginDisabled(!cart);
    if (ui::button("Remove", false, bw)) { cart.reset(); remount(); hardReset(); }
    ImGui::EndDisabled();
    // directory
    media::Source* src = d ? (media::Source*)d.get() : t64.get();
    if (src) {
      ui::section("Directory");
      ui::note("Select a program to load and start it.");
      directory(src, w);
    }
    ui::section("Joystick");
    int pi = port - 1;
    if (ui::combo("Joystick in", pi, { "Port 1", "Port 2 (most games)" })) { port = pi + 1; app::store::setNum("emu.port", port); }
    if (ui::combo("Keyboard as joystick", keyjoy, { "Numpad 8 4 6 2, fire 0 or 5", "Arrow keys, fire Space", "W A S D, fire Shift", "Off" })) {
      keys.joyMode = keyjoy; keys.joyKeys.clear(); app::store::setNum("emu.keyjoy", keyjoy);
    }
    S padInfo;
    if (!padsOk) padInfo = "Gamepads are not available on this system.";
    else if (pads.empty()) padInfo = "No gamepad found. Connect one.";
    else {
      padInfo = std::to_string(pads.size()) + (pads.size() > 1 ? " gamepads: " : " gamepad: ");
      for (size_t i = 0; i < pads.size() && i < 2; i++) padInfo += (i ? ", " : "") + pads[i].name;
      padInfo += ". Stick or D-pad steers, A/B/X fire, Y = Space." + S(pads.size() > 1 ? " The second one plays in the other port." : "");
    }
    ui::note(padInfo);
    ui::section("Settings");
    ui::label("System ROMs");
    S rs;
    if (romset.allOriginal()) rs = "Original C64 ROMs";
    else if (romset.original[0] || romset.original[1] || romset.original[2]) rs = "Original and free Open ROMs mixed";
    else rs = "Free Open ROMs (built in)";
    rs += romset.dos.empty() ? S(". No 1541 ROM: a virtual drive is used; it loads fast and runs uploaded drive code (most fast loaders).")
                             : truedrive ? S(", 1541 ROM found: real drive.") : S(", 1541 ROM found. Real drive switched off: virtual drive.");
    ui::note(rs);
    if (ui::button("C64 ROMs\xE2\x80\xA6", false, w)) romWin.open = true;
    if (ui::check("Real 1541 drive (needs its ROM)", truedrive)) {
      app::store::setNum("emu.truedrive", truedrive);
      buildMachine();
      say(truedrive && !romset.dos.empty() ? "Real 1541 drive on. The C64 was reset." : "Fast loader on. The C64 was reset.", 3);
    }
    int sm = sidModel == 8580 ? 1 : 0;
    if (ui::combo("Sound chip", sm, { "SID 6581 (original C64)", "SID 8580 (C64C)" })) { sidModel = sm ? 8580 : 6581; c64->sid.setModel(sidModel); app::store::setNum("emu.sid", sidModel); }
    int bi = smallBorder ? 1 : 0;
    if (ui::combo("Border", bi, { "Full", "Small" })) { smallBorder = bi == 1; app::store::setNum("emu.smallBorder", smallBorder); updateScreen(); }
    if (ui::check("Smooth pixels", smooth)) { app::store::setNum("emu.smooth", smooth); updateScreen(); }
    if (ui::check("Keep the screen awake while running", awake)) {
      app::store::setNum("emu.awake", awake);
      if (awake) SDL_DisableScreenSaver(); else SDL_EnableScreenSaver();
    }
    ui::endSidebar();
  }
  void directory(media::Source* src, float w) {
    const auto& f = petscii::font();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    float size = std::floor(std::min(ui::s(12), w / 28)), lh = size + ui::s(3);
    ImU32 bg = IM_COL32(64, 50, 133, 255), fg = IM_COL32(120, 106, 189, 255);
    int rows = (int)src->files.size() + 2;
    ImVec2 p = ImGui::GetCursorScreenPos();
    dl->AddRectFilled(p, ImVec2(p.x + w, p.y + rows * lh + ui::s(10)), bg, ui::s(4));
    float x = p.x + ui::s(6), y = p.y + ui::s(5);
    // header: 0 "NAME" ID, reversed
    std::vector<int> head;
    for (int c : petscii::fromAscii("0 \"")) head.push_back(c);
    std::vector<uint8_t> dn(src->diskName.begin(), src->diskName.end());
    dn.resize(16, 0x20);
    for (int i = 0; i < 16; i++) head.push_back(dn[i] == 0xA0 ? 0x20 : dn[i]);
    for (int c : petscii::fromAscii("\" ")) head.push_back(c);
    for (size_t i = 0; i < src->diskId.size() && i < 5; i++) head.push_back(src->diskId[i] == 0xA0 ? 0x20 : src->diskId[i]);
    f.text(dl, ImVec2(x, y), head, size, fg, 0, true);
    y += lh;
    for (size_t i = 0; i < src->files.size(); i++) {
      auto& fe = src->files[i];
      bool runnable = (fe.type & 7) == 2 || src->kind == "t64";
      ImGui::SetCursorScreenPos(ImVec2(p.x, y));
      ImGui::PushID((int)i);
      bool click = ImGui::InvisibleButton("##f", ImVec2(w, lh)) && runnable;
      bool hov = ImGui::IsItemHovered() && runnable;
      ImGui::PopID();
      if (hov) dl->AddRectFilled(ImVec2(p.x + ui::s(2), y), ImVec2(p.x + w - ui::s(2), y + lh), IM_COL32(255, 255, 255, 30));
      S blocks = std::to_string(fe.blocks);
      blocks.resize(std::max<size_t>(5, blocks.size()), ' ');
      std::vector<int> line = petscii::fromAscii(blocks + "\"");
      int nlen = 0;
      for (uint8_t c : fe.name) { if (c == 0xA0) break; line.push_back(c); nlen++; }
      line.push_back('"');
      for (int k = nlen; k < 17; k++) line.push_back(' ');
      for (int c : petscii::fromAscii((fe.type & 7) < 5 ? media::TYPES[fe.type & 7] : "???")) line.push_back(c);
      f.text(dl, ImVec2(x, y), line, size, runnable ? fg : ui::alpha(fg, 0.6f));
      if (click) { if (src->kind == "t64") startPrg(fe.data); else startDisk(fe.name); screenFocus = true; }
      y += lh;
    }
    f.text(dl, ImVec2(x, y), petscii::fromAscii(std::to_string(src->free) + " BLOCKS FREE."), size, fg);
    ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + rows * lh + ui::s(14)));
    ImGui::Dummy(ImVec2(w, 0));
  }

  // ---------------------------------------------------------------- panels
  void drawPanel(float w, float h) {
    if (panel == 1) dbg.draw(w, h);
    else if (panel == 2) spr.draw(w, h);
    else if (panel == 3) chr.draw(w, h);
    else if (panel == 4) music(w);
  }
  void music(float w) {
    const auto& th = app::theme();
    ImGui::PushFont(app::fontBold, app::fontSize * 1.15f);
    ImGui::TextUnformatted("Music");
    ImGui::PopFont();
    ImGui::TextColored(app::col4(th.inkSoft), "Save the SID music of the running program.");
    ImGui::Dummy(ImVec2(0, ui::s(6)));
    // WAV
    ImGui::PushFont(app::fontBold, 0); ImGui::TextUnformatted("Record as WAV"); ImGui::PopFont();
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + w);
    ImGui::TextUnformatted("Records what the SID plays, also with the sound switched off, and saves it as a WAV file when you stop. Up to 10 minutes.");
    ImGui::PopTextWrapPos();
    bool on = (bool)rec;
    if (on) ImGui::PushStyleColor(ImGuiCol_Button, app::col4(th.bad));
    if (ui::button(on ? "Stop and save" : "Record", !on)) { if (rec) stopRec(); else startRec(); }
    if (on) ImGui::PopStyleColor();
    ImGui::SameLine(0, ui::s(12));
    ImGui::AlignTextToFramePadding();
    double secs = rec ? (double)rec->pcm.size() / rec->rate : 0;
    ImGui::PushFont(app::fontMono, 0);
    ImGui::TextUnformatted(timeStr(secs).c_str());
    ImGui::PopFont();
    if (rec) {
      ImGui::SameLine(0, ui::s(10));
      ImGui::TextColored(app::col4(th.inkSoft), "%s", kb(44.0 + rec->pcm.size() * 2.0).c_str());
      ImGui::SameLine(0, ui::s(10));
      ImVec2 p = ImGui::GetCursorScreenPos();
      float mw = ui::s(120), mh = ui::s(6), yy = p.y + ImGui::GetFrameHeight() / 2 - mh / 2;
      ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(p.x, yy), ImVec2(p.x + mw, yy + mh), th.surface2, mh / 2);
      ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(p.x, yy), ImVec2(p.x + mw * std::min(1.0f, rec->peak), yy + mh), th.ok, mh / 2);
      ImGui::Dummy(ImVec2(mw, ImGui::GetFrameHeight()));
      rec->peak *= 0.9f;
    }
    if (!recNote.empty()) ImGui::TextColored(app::col4(th.inkSoft), "%s", recNote.c_str());
    ImGui::Dummy(ImVec2(0, ui::s(12)));
    // SID file
    ImGui::PushFont(app::fontBold, 0); ImGui::TextUnformatted("Save as SID file"); ImGui::PopFont();
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + w);
    ImGui::TextUnformatted("Finds the music routine of the running program and saves it with its data as a PSID file for SID players, such as the SID Player of the C64-Tools. "
                           "The tune goes on from the moment it was taken.");
    ImGui::PopTextWrapPos();
    bool busy = (bool)ripper;
    ImGui::BeginDisabled(busy);
    if (ui::button(busy ? "Listening\xE2\x80\xA6" : hasRip || !ripErr.empty() ? "Search again" : "Find the music", true)) startRip();
    ImGui::EndDisabled();
    ImGui::SameLine(0, ui::s(12));
    {
      ImVec2 p = ImGui::GetCursorScreenPos();
      float bw = std::min(ui::s(240), w - ImGui::GetCursorPosX()), bh = ui::s(6), yy = p.y + ImGui::GetFrameHeight() / 2 - bh / 2;
      float pr = busy ? (float)ripper->progress() : hasRip ? 1.0f : 0.0f;
      ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(p.x, yy), ImVec2(p.x + bw, yy + bh), th.surface2, bh / 2);
      ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(p.x, yy), ImVec2(p.x + bw * pr, yy + bh), th.accent, bh / 2);
      ImGui::Dummy(ImVec2(bw, ImGui::GetFrameHeight()));
    }
    if (busy) ImGui::TextColored(app::col4(th.inkSoft), "%s", running ? "Following the program while it plays (about 5 seconds)\xE2\x80\xA6" : "The C64 is paused. The search goes on when it runs.");
    else if (!ripErr.empty()) {
      ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + w);
      ImGui::TextColored(app::col4(th.bad), "%s", ripErr.c_str());
      ImGui::PopTextWrapPos();
      ImGui::TextColored(app::col4(th.inkSoft), "Recording as WAV works for any music.");
    } else if (hasRip) {
      auto& r = ripRes;
      int hz = (int)std::lround(r.rate * 50.125);
      S where = r.root == "irq" ? "the interrupt" : r.root == "nmi" ? "the NMI" : "the main program";
      char rb[32]; snprintf(rb, sizeof rb, "%.1f", r.rate);
      auto fact = [&](const char* k, const S& v) {
        ImGui::TextColored(app::col4(th.inkSoft), "%s", k);
        ImGui::SameLine(ui::s(130));
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + w - ui::s(130));
        ImGui::TextWrapped("%s", v.c_str());
        ImGui::PopTextWrapPos();
      };
      fact("Play routine", "$" + hexs(r.play, 4) + ", called by " + where + " " + (r.cia ? S(rb) + " times per frame (" + std::to_string(hz) + " Hz, CIA timer)" : S("once per frame (50 Hz)")));
      fact("Player and data", "$" + hexs(r.load, 4) + "\xE2\x80\x93$" + hexs(r.end, 4) + " (" + kb(r.size) + ")");
      fact("Init routine", "$" + hexs(r.init, 4) + ": restores " + std::to_string(r.zp) + " bytes of zero page and low memory, the SID registers" + (r.cia ? " and the CIA timer" : ""));
      if (r.share < 0.98) fact("Note", std::to_string((int)std::lround((1 - r.share) * 100)) + " % of the SID writes come from elsewhere (sound effects?) and are not in the file.");
      ImGui::Dummy(ImVec2(0, ui::s(4)));
      ui::beginFields(ui::s(160));
      ui::nextField(); ui::field("Name", ripName);
      ui::nextField(); ui::field("Author", ripAuthor);
      ui::nextField(); ui::field("Released", ripReleased, nullptr, 0, false, "e.g. 1987 Company");
      ui::endFields();
      if (ripName.size() > 32) ripName.resize(32);
      if (ripAuthor.size() > 32) ripAuthor.resize(32);
      if (ripReleased.size() > 32) ripReleased.resize(32);
      if (ui::button("Save .sid", true)) saveSid();
    }
  }

  // ---------------------------------------------------------------- keys
  void globalKeys() {
    ImGuiIO& io = ImGui::GetIO();
    bool popup = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
    bool typing = io.WantTextInput && !screenFocus;
    c64h::captureKeyboard((screenFocus || dbg.wantsKeyboard()) && !popup);
    if (popup) return;
    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_O, false) && !screenFocus) { openDialog(); return; }
    if (!screenFocus) {
      if (!typing && !dbg.wantsKeyboard()) keys.clear(c64.get());
      return;
    }
    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_F12, false)) { hardReset(); return; }
    if (ImGui::IsKeyPressed(ImGuiKey_Pause, false)) { setPaused(running); return; }
    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_V, false)) { pasteText(); io.InputQueueCharacters.resize(0); return; }
    if (app::isFullscreen()) keys.feed(*c64, { ImGuiKey_F11, ImGuiKey_F12, ImGuiKey_Pause, ImGuiKey_Escape });
    else keys.feed(*c64, { ImGuiKey_F11, ImGuiKey_F12, ImGuiKey_Pause });
  }

  // ---------------------------------------------------------------- status and help
  void status() override {
    S s = lastFileName.empty() ? S("No program loaded") : lastFileName;
    s += "  \xC2\xB7  " + romset.summary();
    if (soundOn && sound.tried && !sound.out.ok) s += "  \xC2\xB7  no sound device";
    if (!running) s += "  \xC2\xB7  paused";
    if (warp) s += "  \xC2\xB7  warp";
    if (screenFocus) s += "  \xC2\xB7  keyboard to the C64";
    ImGui::TextUnformatted(s.c_str());
  }
  void help() override {
    ui::rich("<b>C64 Emulator</b> is a Commodore 64 with 1541 drive, datasette and cartridges. Open or drop a program, disk, tape or cartridge image "
             "(PRG, P00, D64, G64, T64, TAP, CRT or ZIP) and it starts by itself.<br><br>"
             "<b>Keyboard:</b> click the screen, then type: letters, digits and symbols go to the C64 as you see them on your keyboard. "
             "<code>Esc</code> RUN/STOP, <code>Page Up</code> RESTORE, <code>Tab</code> CTRL, <code>Left Alt</code> C=, <code>Home</code> / <code>Shift+Home</code> HOME / CLR, "
             "<code>Backspace</code> / <code>Insert</code> DEL / INST, <code>F1</code>\xE2\x80\xA6<code>F8</code> the function keys, arrow keys the cursor keys (unless they steer the joystick), "
             "<code>`</code> or <code>_</code> \xE2\x86\x90, <code>^</code> \xE2\x86\x91. <code>Ctrl+F12</code> resets, <code>F11</code> full screen, <code>Ctrl+V</code> types the clipboard. In full screen <code>Esc</code> (or <code>F11</code>) leaves it; RUN/STOP is then a button in the bar at the top, which appears when the mouse moves.<br><br>"
             "<b>Debugger:</b> stop the C64 at any instruction, step through the code, set breakpoints on addresses, memory reads and writes or raster lines, and look at memory, "
             "the stack and the VIC, CIA and SID registers. The monitor below takes VICE-style commands (type help).<br><br>"
             "<b>Sprites</b> shows the sprites on the screen, also those a game reuses further down (multiplexing), collects every sprite image while you play, and browses all "
             "256 sprite slots of a VIC bank. <b>Characters</b> shows the character sets the screen uses and marks the characters in use. Both save PNG, raw data or assembler source.<br><br>"
             "<b>Music</b> records what the SID plays as a WAV file, or finds the music routine of the running program and saves the tune as a SID file.<br><br>"
             "<b>ROMs:</b> the C64 runs on the original Commodore ROMs when they are found (File \xE2\x86\x92 C64 ROMs: choose the files, or put them into the data/roms folder; "
             "a VICE installation is found too). Otherwise the free MEGA65 Open ROMs are used: they run most games, but their BASIC is incomplete. "
             "Without a 1541 ROM a virtual drive loads the disks; it also runs drive code that programs upload.");
  }
};

}  // namespace

int main(int argc, char** argv) {
  static app::Config cfg;
  cfg.id = "c64-emulator"; cfg.exe = "c64emulator"; cfg.title = "C64 Emulator"; cfg.bin = "C64Emulator"; cfg.version = PT_VERSION;
  cfg.suite = "C64-Tools";
  cfg.about = "A Commodore 64 with 1541 drive, datasette and cartridges, with debugger, sprite and character set viewers and music tools.";
  cfg.w = 1760; cfg.h = 1000; cfg.minW = 1100; cfg.minH = 700;
  static EmulatorTool t;
  return app::run(cfg, t, argc, argv);
}
