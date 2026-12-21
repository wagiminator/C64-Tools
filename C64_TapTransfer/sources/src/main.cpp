// C64 Tape Transfer: reads a cassette from the Datasette into a TAP file, writes a TAP file back to tape,
// shows every pulse and cleans up worn recordings. Works with the TapeBuddy64, TapeDump64 (read only) and
// DumpMaster64 of the C64 Collection.
#include "app.h"
#include "ui.h"
#include "tapelib.h"
#include "tapeadapter.h"
#include "fwpanel.h"
#include "serialport.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <ctime>
#include <memory>
#include <thread>
#include <cstdio>

namespace {

using S = std::string;
const int UNIT = tap::UNIT, CLOCK = tap::PAL_CLOCK, YMAX = 0x80;
const uint8_t COLORS[6][3] = { { 207, 216, 207 }, { 125, 154, 132 }, { 157, 146, 242 }, { 95, 211, 107 }, { 255, 90, 95 }, { 255, 200, 60 } };
const char* KIND_TEXT[5] = { "", "ROM loader pilot", "ROM loader header", "ROM loader data", "damaged ROM loader block" };
const S LQ = "\xE2\x80\x9C", RQ = "\xE2\x80\x9D";

S thousands(long long v) {
  S s = std::to_string(v < 0 ? -v : v), o;
  int n = 0;
  for (int i = (int)s.size() - 1; i >= 0; i--) { o.insert(o.begin(), s[i]); if (++n % 3 == 0 && i > 0) o.insert(o.begin(), ','); }
  return v < 0 ? "-" + o : o;
}
S mmss(double s) { char b[32]; snprintf(b, sizeof b, "%d:%02d", (int)(s / 60), (int)std::fmod(s, 60)); return b; }
S hex2(int v) { char b[16]; snprintf(b, sizeof b, "0x%02X", v); return b; }
S nowText() { time_t t = time(nullptr); char b[16]; strftime(b, sizeof b, "%H:%M:%S", localtime(&t)); return b; }
ImU32 rgb(const uint8_t* c, float f = 1) { return IM_COL32((int)(c[0] * f), (int)(c[1] * f), (int)(c[2] * f), 255); }

// ---------------------------------------------------------------- pulses (grow while reading)
struct PulseStore {
  std::vector<uint32_t> buf;
  std::vector<double> time = { 0 };      // cycles before pulse i
  uint32_t hist[256] = {};
  size_t n() const { return buf.size(); }
  void append(const std::vector<uint32_t>& arr) {
    for (uint32_t c : arr) {
      buf.push_back(c);
      time.push_back(time.back() + c);
      long u = std::lround(c / (double)UNIT);
      if (u < 256) hist[u]++;
    }
  }
  double seconds(size_t i) const { return time[std::min(i, buf.size())] / CLOCK; }
};

struct TapeData {
  S name, source;
  int version = -1;
  PulseStore store;
  std::vector<tap::Block> blocks;
  std::vector<uint8_t> classes;      // 0 other, 1 pilot, 2 header, 3 data, 4 damaged
  tap::Report report;
  int gen = 0;                       // changes when the pulses change (texture caches)
};

std::vector<uint8_t> classesFor(size_t n, const std::vector<tap::Block>& blocks) {
  std::vector<uint8_t> c(n, 0);
  auto fill = [&](size_t a, size_t b, uint8_t v) { for (size_t i = a; i < b && i < n; i++) c[i] = v; };
  for (auto& b : blocks) {
    fill(b.pilot, b.sync, 1);
    fill(b.sync, b.end, !b.checksumOk ? 4 : b.kind == "header" ? 2 : 3);
    fill(b.end, b.trailerEnd, 1);
  }
  return c;
}

struct LogLine { S time, text; bool err; };
struct Prompt { S main, sub; int kind = 0; };   // kind: 0 normal, 1 error, 2 done

struct Transfer : app::Tool {
  std::unique_ptr<TapeData> tape, optimized;
  int show = 0;                       // 0 original, 1 optimized
  // adapter
  std::unique_ptr<tape::Adapter> adapter;
  std::vector<sio::PortInfo> ports;
  int portIdx = 0, kindPref = 0;      // 0 automatic
  bool busy = false;
  std::atomic<bool> cancel{ false };
  double lastPoll = -10;
  std::vector<S> knownPorts;
  // ui
  std::vector<LogLine> logLines;
  bool logScroll = false;
  Prompt prompt;
  int writeWhich = 0;
  tap::Options opt;
  std::vector<S> report;
  FirmwarePanel fw;
  // scope
  double a = 0, b = 1000;
  bool follow = true;
  long long cursor = -1;
  bool dragging = false; double dragX = 0, dragA = 0, dragB = 0;
  S hoverText;
  app::Texture scopeTex, overTex;
  S scopeKey, overKey; double overAt = -10;
  // test options
  bool argOptimize = false; int argShow = -1; double argA = -1, argB = -1; bool argDone = false; S argLogDemo;

  TapeData* shown() { return show == 1 && optimized ? optimized.get() : tape.get(); }

  // ---------------------------------------------------------------- setup
  void init() override {
    kindPref = (int)app::store::getNum("adapterKind", 0);
    opt.glitches = app::store::flag("optGlitches", true);
    opt.pauses = app::store::flag("optPauses", true);
    opt.cbm = app::store::flag("optCbm", true);
    opt.generic = app::store::flag("optGeneric", true);
    fw.kinds = { "TapeBuddy64", "TapeDump64", "DumpMaster64" };
    fw.log = [this](const S& t, bool e) { log(t, e); };
    fw.setBusy = [this](bool on) { busy = on; };
    fw.currentKind = [this]() { return adapter ? adapter->kind : S(); };
    fw.port = [this]() { return portPath(); };
    fw.release = [this]() { disconnect("Adapter disconnected for the firmware update."); };
    fw.init();
    refreshPorts();
    if (!app::testMode()) autoConnect();
  }
  bool arg(const S& a_, const S& v) override {
    if (a_ == "--optimize") { argOptimize = v != "0"; return true; }
    if (a_ == "--show") { argShow = v == "optimized" ? 1 : 0; return true; }
    if (a_ == "--range") { sscanf(v.c_str(), "%lf,%lf", &argA, &argB); return true; }
    if (a_ == "--demo-log") { argLogDemo = v; return true; }
    return false;
  }
  void drop(const S& p) override { if (!busy) openTap(p); }
  bool canClose() override {
    if (!busy) return true;
    app::confirm("Quit during a transfer?", "The adapter is still reading or writing. Quit anyway?", "Quit", []() { app::quit(); });
    return false;
  }

  void log(const S& text, bool err = false) { logLines.push_back({ nowText(), text, err }); logScroll = true; app::wake(); }
  void setPrompt(const S& m, const S& s = "", int k = 0) { prompt = { m, s, k }; }

  // ---------------------------------------------------------------- tapes
  void setTape(const S& name, const std::vector<uint32_t>& pulses, const S& source, int version) {
    tape = std::make_unique<TapeData>();
    tape->name = name; tape->source = source; tape->version = version;
    tape->store.append(pulses);
    tape->blocks = tap::analyze(tape->store.buf);
    tape->classes = classesFor(tape->store.n(), tape->blocks);
    tape->gen++;
    optimized.reset();
    show = 0;
    report.clear();
    fit();
  }
  void openTap(const S& p) {
    std::vector<uint8_t> d;
    S name = app::baseName(p);
    if (!app::readFile(p, d)) { log(LQ + name + RQ + " could not be read.", true); return; }
    try {
      auto f = tap::parse(d);
      setTape(name, f.pulses, "file", f.version);
      log("Opened " + name + ": " + thousands((long long)f.pulses.size()) + " pulses.");
      if (!f.sizeOk) log("The size in the file header does not match the file; the data was read anyway.", true);
      if (f.machine != 0) log("This TAP file is not marked as a C64 tape; the pulses are shown anyway.", true);
      setPrompt("");
    } catch (const std::exception& e) {
      S w = e.what();
      S msg = w == "signature" ? LQ + name + RQ + " is not a TAP file (it does not start with C64-TAPE-RAW)."
            : w == "version" ? LQ + name + RQ + " is a TAP version 2 file (C16/Plus4 half waves), which is not supported."
            : LQ + name + RQ + " could not be opened: " + w;
      log(msg, true);
      setPrompt("Cannot open file", msg, 1);
    }
  }
  void openDialog() {
    if (busy) return;
    app::openFile({ { "TAP files", "tap" }, { "All files", "*" } }, [this](std::vector<S> p) { if (!p.empty()) openTap(p[0]); }, false, "tap");
  }
  S baseName() const {
    S n = tape ? tape->name : "tape.tap";
    if (n.size() > 4) { S e = n.substr(n.size() - 4); for (auto& c : e) c = (char)tolower((unsigned char)c); if (e == ".tap") n.resize(n.size() - 4); }
    return n.empty() ? S("tape") : n;
  }
  void save(bool opt_) {
    TapeData* t = opt_ ? optimized.get() : tape.get();
    if (!t || busy) return;
    auto bytes = tap::build(t->store.buf);
    app::saveFile({ { "TAP file", "tap" } }, baseName() + (opt_ ? "_optimized" : "") + ".tap", [this, bytes](S p) {
      if (p.empty()) return;
      if (app::extLower(p) != "tap") p += ".tap";
      if (app::writeFile(p, bytes.data(), bytes.size())) { log("Saved " + app::baseName(p) + " (" + thousands((long long)bytes.size()) + " bytes)."); app::toast("Saved " + app::baseName(p) + "."); }
      else log(app::baseName(p) + " could not be saved.", true);
    }, "tap");
  }
  void doOptimize() {
    if (!tape || busy) return;
    tap::Report rep;
    auto out = tap::optimize(tape->store.buf, opt, rep);
    optimized = std::make_unique<TapeData>();
    optimized->name = tape->name; optimized->source = tape->source + ", optimized";
    optimized->store.append(out);
    optimized->blocks = tap::analyze(optimized->store.buf);
    optimized->classes = classesFor(optimized->store.n(), optimized->blocks);
    optimized->report = rep;
    optimized->gen++;
    show = 1;
    int okBefore = 0, okAfter = 0;
    for (auto& x : tape->blocks) okBefore += x.checksumOk;
    for (auto& x : optimized->blocks) okAfter += x.checksumOk;
    report.clear();
    report.push_back(std::to_string(rep.glitches) + " glitches removed, " + std::to_string(rep.pauses) + " pause fragments joined.");
    report.push_back(rep.cbmBlocks ? "ROM loader: " + std::to_string(rep.cbmBlocks) + " blocks, " + thousands(rep.cbmIdeal) + " pulses set to ideal lengths, " +
                                       std::to_string(rep.repaired) + (rep.repaired == 1 ? " block" : " blocks") + " repaired from the second copy" +
                                       (rep.stillBad ? ", " + std::to_string(rep.stillBad) + " still damaged (left unchanged)" : S()) + "."
                                   : S("No ROM loader blocks found."));
    report.push_back(rep.clusterSegments ? "Other loaders: " + thousands(rep.snapped) + " pulses moved onto the center of their group in " +
                                             std::to_string(rep.clusterSegments) + (rep.clusterSegments == 1 ? " section." : " sections.")
                                         : S("Other loaders: no section with clearly separated pulse groups."));
    report.push_back("Readable ROM loader blocks: " + std::to_string(okBefore) + " before, " + std::to_string(okAfter) + " after.");
    log("Optimized: " + thousands(rep.cbmIdeal + rep.snapped) + " pulses adjusted, " + std::to_string(rep.repaired) + " blocks repaired.");
  }

  // ---------------------------------------------------------------- adapter
  void refreshPorts() {
    S cur = portPath();
    ports = sio::list(adapterfw::CH340_VID, adapterfw::CH340_PID);
    bool filtered = true;
    if (ports.empty()) { ports = sio::list(); filtered = false; }
    (void)filtered;
    portIdx = 0;
    for (int i = 0; i < (int)ports.size(); i++) if (ports[i].path == cur) portIdx = i;
  }
  S portPath() const { return portIdx >= 0 && portIdx < (int)ports.size() ? ports[portIdx].path : S(); }
  S portLabel(const sio::PortInfo& p) const {
    S d = p.description;
    if (p.vid == adapterfw::CH340_VID && p.pid == adapterfw::CH340_PID && d.empty()) d = "CH340";
    return d.empty() ? p.path : p.path + "  \xC2\xB7  " + d;
  }
  void connectPort(const S& path, bool quiet) {
    if (busy || adapter) return;
    busy = true;
    S pref = kindPref ? tape::ADAPTERS[kindPref - 1] : "";
    std::thread([this, path, pref, quiet]() {
      auto ad = std::make_unique<tape::Adapter>();
      S err;
      try { ad->connect(path, pref); } catch (const std::exception& e) { err = e.what(); }
      tape::Adapter* raw = err.empty() ? ad.release() : nullptr;
      app::runOnMain([this, raw, err, quiet]() {
        busy = false;
        if (raw) {
          adapter.reset(raw);
          log(adapter->ident == adapter->kind ? "Found " + adapter->kind + ", firmware " + (adapter->version.empty() ? S("?") : adapter->version) + "."
                                              : "Using the adapter as " + adapter->kind + " (it answered " + LQ + (adapter->ident.empty() ? S("nothing") : adapter->ident) + RQ + ").");
          fw.select(adapter->kind);
          setPrompt("");
        } else if (!quiet) {
          log(err, true);
          setPrompt("Adapter not ready", err, 1);
        }
      });
      app::wake();
    }).detach();
  }
  void autoConnect() {
    knownPorts.clear();
    for (auto& p : ports) knownPorts.push_back(p.path);
    for (auto& p : ports) if (p.vid == adapterfw::CH340_VID && p.pid == adapterfw::CH340_PID) { connectPort(p.path, true); break; }
  }
  void disconnect(const S& msg = "Adapter disconnected.") {
    if (!adapter) return;
    adapter->close();
    adapter.reset();
    log(msg);
  }
  // hot plug: a new adapter is connected automatically, an unplugged one is noticed
  void tick() override {
    if (app::testMode()) return;
    double t = app::now();
    if (t - lastPoll < 2.0) { app::wakeAfter(2.0 - (t - lastPoll) + 0.01); return; }
    lastPoll = t;
    app::wakeAfter(2.05);
    if (busy || fw.running()) return;
    auto now = sio::list();
    std::vector<S> paths;
    for (auto& p : now) paths.push_back(p.path);
    if (adapter && std::find(paths.begin(), paths.end(), adapter->port.path()) == paths.end()) {
      adapter->close();
      adapter.reset();
      log("The adapter was unplugged.", true);
    }
    bool changed = paths != knownPorts;
    if (changed) {
      std::vector<S> added;
      for (auto& p : now) if (std::find(knownPorts.begin(), knownPorts.end(), p.path) == knownPorts.end() && p.vid == adapterfw::CH340_VID && p.pid == adapterfw::CH340_PID) added.push_back(p.path);
      knownPorts = paths;
      refreshPorts();
      if (!adapter && !added.empty()) {
        for (int i = 0; i < (int)ports.size(); i++) if (ports[i].path == added[0]) portIdx = i;
        connectPort(added[0], true);
      }
    }
  }

  // ---------------------------------------------------------------- reading and writing
  void readTape() {
    if (busy || !adapter) return;
    busy = true;
    cancel = false;
    setTape("tape.tap", {}, "read with " + adapter->kind, adapter->wide() ? 1 : 0);
    follow = true;
    a = 0; b = 20000;
    log("Reading from tape.");
    setPrompt("PRESS PLAY ON TAPE", "Waiting for PLAY\xE2\x80\xA6");
    tape::Adapter* ad = adapter.get();
    std::thread([this, ad]() {
      double start = app::now();
      auto lastUi = std::make_shared<double>(0);
      tape::ReadResult r{};
      S err;
      try {
        r = ad->read([this]() { app::runOnMain([this]() { setPrompt("SEARCHING", "Waiting for the first pulses. Press STOP on the Datasette to finish."); }); app::wake(); },
                     [this, start, lastUi](const std::vector<uint32_t>& arr) {
                       app::runOnMain([this, arr, start, lastUi]() {
                         if (!tape) return;
                         tape->store.append(arr);
                         double t = app::now();
                         if (t - *lastUi > 0.25) {
                           *lastUi = t;
                           tape->gen++;
                           setPrompt("LOADING", thousands((long long)tape->store.n()) + " pulses, tape position " + mmss(tape->store.seconds(tape->store.n())) +
                                                    ", reading for " + mmss(t - start) + ". Press STOP on the Datasette to finish.");
                         }
                       });
                       app::wake();
                     },
                     [this](int s) { app::runOnMain([this, s]() { setPrompt("PRESS PLAY ON TAPE", std::to_string(s) + " seconds left"); }); app::wake(); }, &cancel);
      } catch (const std::exception& e) { err = tape::errorText(e); }
      app::runOnMain([this, r, err]() {
        busy = false;
        follow = false;
        if (!tape) return;
        tape->blocks = tap::analyze(tape->store.buf);
        tape->classes = classesFor(tape->store.n(), tape->blocks);
        tape->gen++;
        size_t n = tape->store.n();
        if (!err.empty()) {
          setPrompt("READING FAILED", err, 1);
          log(err, true);
          if (!n) tape.reset();
        } else {
          std::vector<S> problems;
          if (r.overflow) problems.push_back("the adapter's buffer overflowed (pulses were lost)");
          if (!r.checksumOk) problems.push_back("the transfer checksum does not match");
          if (!n) problems.push_back("no pulses were received");
          if (!problems.empty()) {
            S all;
            for (size_t i = 0; i < problems.size(); i++) all += (i ? " and " : "") + problems[i];
            S all2;
            for (size_t i = 0; i < problems.size(); i++) all2 += (i ? ", " : "") + problems[i];
            setPrompt("READ WITH PROBLEMS", thousands((long long)n) + " pulses, but " + all + ". You can still save and inspect the result.", 1);
            log("Reading finished with problems: " + all2 + ".", true);
          } else {
            setPrompt("PRESS STOP ON TAPE", "Done: " + thousands((long long)n) + " pulses, " + mmss(tape->store.seconds(n)) + " of tape, checksum OK. Optimize the result or save it.", 2);
            log("Read " + thousands((long long)n) + " pulses, checksum OK.");
          }
        }
        fit();
      });
      app::wake();
    }).detach();
  }
  void writeTape() {
    if (busy || !adapter || !tape || !adapter->canWrite()) return;
    TapeData* src = writeWhich == 1 && optimized ? optimized.get() : tape.get();
    show = src == optimized.get() ? 1 : 0;
    busy = true;
    a = 0; b = std::min<double>((double)src->store.n(), 20000);
    follow = false;
    double total = src->store.seconds(src->store.n());
    log("Writing " + tape->name + (src == optimized.get() ? " (optimized)" : "") + " to tape.");
    setPrompt("PRESS RECORD & PLAY ON TAPE", "Waiting for RECORD\xE2\x80\xA6");
    std::vector<uint32_t> pulses = src->store.buf;
    tape::Adapter* ad = adapter.get();
    std::thread([this, ad, pulses, total, src]() {
      tape::WriteResult r{};
      S err;
      auto lastUi = std::make_shared<double>(0);
      try {
        r = ad->write(pulses, [this]() { app::runOnMain([this]() { setPrompt("RECORDING", "Starting\xE2\x80\xA6"); }); app::wake(); },
                      [this, lastUi, total, src](size_t i, double) {
                        double t = app::now();
                        if (t - *lastUi < 0.2) return;
                        *lastUi = t;
                        app::runOnMain([this, i, total, src]() {
                          cursor = (long long)i;
                          double span = b - a;
                          if (i > a + span * 0.8 || i < a) { a = std::max(0.0, i - span * 0.2); b = a + span; }
                          setPrompt("RECORDING", mmss(src->store.seconds(i)) + " of " + mmss(total) + " written. Do not stop the tape.");
                        });
                        app::wake();
                      },
                      [this](int s) { app::runOnMain([this, s]() { setPrompt("PRESS RECORD & PLAY ON TAPE", std::to_string(s) + " seconds left"); }); app::wake(); });
      } catch (const std::exception& e) { err = tape::errorText(e); }
      app::runOnMain([this, r, err, total]() {
        busy = false;
        cursor = -1;
        if (!err.empty()) { setPrompt("RECORDING FAILED", err, 1); log(err, true); return; }
        if (!r.complete || r.stopped) { setPrompt("RECORDING STOPPED", "The tape was stopped before everything was written.", 1); log("Recording stopped before the end.", true); }
        else if (r.underrun) { setPrompt("RECORDING DAMAGED", "The computer did not send data fast enough (buffer underrun). Try again and keep other programs quiet.", 1); log("Buffer underrun while recording.", true); }
        else if (!r.checksumOk) { setPrompt("CHECKSUM ERROR", "The data arrived at the adapter with errors. Try again.", 1); log("Checksum mismatch while recording.", true); }
        else { setPrompt("PRESS STOP ON TAPE", "Done: " + mmss(total) + " recorded, checksum OK.", 2); log("Recording finished, checksum OK."); }
      });
      app::wake();
    }).detach();
  }

  void menuFile() override {
    if (ImGui::MenuItem("Open TAP file\xE2\x80\xA6", "Ctrl+O", false, !busy)) openDialog();
    if (ImGui::MenuItem("Save TAP\xE2\x80\xA6", "Ctrl+S", false, tape && !busy)) save(false);
    if (ImGui::MenuItem("Save optimized TAP\xE2\x80\xA6", nullptr, false, optimized && !busy)) save(true);
    ImGui::Separator();
  }

  // ---------------------------------------------------------------- sidebar
  void facts() {
    std::vector<std::pair<S, S>> rows;
    if (!tape) rows.push_back({ "File", "None yet" });
    else {
      int ok = 0;
      for (auto& x : tape->blocks) ok += x.checksumOk;
      rows.push_back({ "Name", tape->name });
      rows.push_back({ "Source", tape->source });
      if (tape->version >= 0) rows.push_back({ "TAP version", std::to_string(tape->version) });
      rows.push_back({ "Pulses", thousands((long long)tape->store.n()) });
      rows.push_back({ "Length", mmss(tape->store.seconds(tape->store.n())) });
      rows.push_back({ "ROM blocks", tape->blocks.empty() ? S("none") : std::to_string(tape->blocks.size()) + " found, " + std::to_string(ok) + " OK" });
    }
    if (ImGui::BeginTable("facts", 2, ImGuiTableFlags_SizingStretchProp)) {
      for (auto& r : rows) {
        ImGui::TableNextRow(); ImGui::TableNextColumn(); ImGui::TextDisabled("%s", r.first.c_str());
        ImGui::TableNextColumn(); ImGui::TextWrapped("%s", r.second.c_str());
      }
      ImGui::EndTable();
    }
  }
  void sidebar() {
    const auto& th = app::theme();
    ui::beginSidebar(330);
    float w = ImGui::GetContentRegionAvail().x;

    // ---- adapter
    ui::section("Adapter", true);
    {
      ImDrawList* dl = ImGui::GetWindowDrawList();
      ImVec2 p = ImGui::GetCursorScreenPos();
      float r = ui::s(5), lh = ImGui::GetTextLineHeight();
      ImU32 col = busy ? th.warn : adapter ? th.ok : th.inkSoft;
      dl->AddCircleFilled(ImVec2(p.x + r, p.y + lh * 0.5f), r, col);
      ImGui::Dummy(ImVec2(r * 2 + ui::s(4), lh));
      ImGui::SameLine();
      S st = adapter ? adapter->kind + " (firmware " + (adapter->version.empty() ? S("?") : adapter->version) + ")" : busy ? S("Busy\xE2\x80\xA6") : S("Not connected");
      ImGui::TextUnformatted(st.c_str());
    }
    ImGui::BeginDisabled(adapter != nullptr || busy);
    if (ui::combo("Adapter type", kindPref, { "Detect automatically", "TapeBuddy64", "TapeDump64", "DumpMaster64" }, -1)) app::store::setNum("adapterKind", kindPref);
    ui::label("Port");
    std::vector<S> pl;
    for (auto& p : ports) pl.push_back(portLabel(p));
    if (pl.empty()) pl.push_back("No serial port found");
    ImGui::SetNextItemWidth(w - ImGui::GetFrameHeight() - ImGui::GetStyle().ItemSpacing.x);
    if (ImGui::BeginCombo("##port", pl[std::min(portIdx, (int)pl.size() - 1)].c_str())) {
      for (int i = 0; i < (int)ports.size(); i++) if (ImGui::Selectable(pl[i].c_str(), i == portIdx)) portIdx = i;
      ImGui::EndCombo();
    }
    ImGui::SameLine();
    if (ImGui::Button("\xE2\x86\xBB", ImVec2(ImGui::GetFrameHeight(), 0))) refreshPorts();
    ui::tooltip("Look for ports again");
    ImGui::EndDisabled();
    ImGui::BeginDisabled(busy || (!adapter && ports.empty()));
    if (ui::button(adapter ? "Disconnect" : "Connect adapter", !adapter, -1)) {
      if (adapter) disconnect();
      else { setPrompt(""); connectPort(portPath(), false); }
    }
    ImGui::EndDisabled();
    ui::note("Set the switch on the adapter to UART. A plugged-in adapter is found automatically.");

    // ---- tape
    ui::section("Tape");
    ui::note("Rewind the cassette, choose Read tape, then press PLAY on the Datasette within 10 seconds. Reading ends when you press STOP, "
             "at the end of the tape or after 25 seconds without signal.");
    ImGui::BeginDisabled(!adapter || busy);
    if (ui::button("Read tape", true, -1)) readTape();
    ImGui::EndDisabled();
    ImGui::Spacing();
    if (!tape) ui::note("To write, open or read a TAP file first; it is written exactly as shown in the pulse view.");
    else if (adapter && !adapter->canWrite()) ui::note("The TapeDump64 can only read tapes. Connect a TapeBuddy64 or DumpMaster64 to write.");
    else ui::note("Writes " + LQ + tape->name + RQ + " (" + mmss(tape->store.seconds(tape->store.n())) + ") to the tape. Choose Write to tape, then press RECORD and PLAY within 10 seconds.");
    if (optimized) { ui::label("Version to write"); ui::segmented("which", writeWhich, { "Original", "Optimized" }, w); }
    ImGui::BeginDisabled(!adapter || busy || !tape || (adapter && !adapter->canWrite()));
    if (ui::button("Write to tape", false, -1)) writeTape();
    ImGui::EndDisabled();

    // ---- TAP file
    ui::section("TAP file");
    facts();
    ImGui::BeginDisabled(busy);
    if (ui::button("Open TAP file\xE2\x80\xA6", false, -1)) openDialog();
    ImGui::EndDisabled();
    ImGui::BeginDisabled(!tape || busy);
    if (ui::button("Save TAP\xE2\x80\xA6", false, -1)) save(false);
    ImGui::EndDisabled();
    if (optimized) { ImGui::BeginDisabled(busy); if (ui::button("Save optimized TAP\xE2\x80\xA6", false, -1)) save(true); ImGui::EndDisabled(); }

    // ---- optimize
    ui::section("Optimize");
    ui::note("Cleans up a recording, similar to TAPClean but limited to what works for any tape: ROM loader files are fully understood, "
             "other loaders are cleaned by pulse statistics.");
    if (ui::check("Remove glitches (pulses shorter than 64 \xC2\xB5s)", opt.glitches)) app::store::setFlag("optGlitches", opt.glitches);
    if (ui::check("Join pauses and remove noise inside them", opt.pauses)) app::store::setFlag("optPauses", opt.pauses);
    if (ui::check("ROM loader: set ideal pulse lengths and repair damaged blocks from the second copy", opt.cbm)) app::store::setFlag("optCbm", opt.cbm);
    if (ui::check("Other loaders: move pulses onto the center of their length group", opt.generic)) app::store::setFlag("optGeneric", opt.generic);
    opt.repair = opt.cbm;
    ImGui::BeginDisabled(!tape || busy);
    if (ui::button("Optimize", false, -1)) doOptimize();
    ImGui::EndDisabled();
    for (auto& r : report) ui::rich("\xE2\x80\xA2 " + r, w);

    // ---- firmware
    ui::section("Firmware update");
    fw.draw(busy);
    ui::endSidebar();
  }

  // ---------------------------------------------------------------- pulse scope
  void clampView() {
    TapeData* d = shown();
    double n = d ? (double)d->store.n() : 0;
    double span = std::max(40.0, b - a);
    if (follow && busy) { b = std::max(n, span); a = b - span; }
    else {
      if (a < 0) a = 0;
      b = a + span;
      if (n > 0 && b > n) { a = std::max(0.0, n - span); b = a + span; }
    }
  }
  void fit() { TapeData* d = shown(); a = 0; b = d ? std::max<double>(40, (double)d->store.n()) : 1000; }
  void zoom(double f, double at) {
    double span = b - a, ns = std::max(40.0, span * f), rel = (at - a) / span;
    a = at - ns * rel; b = a + ns;
    follow = false;
  }
  void showRange(double from, double to) { double pad = (to - from) * 0.05; a = std::max(0.0, from - pad); b = to + pad; follow = false; }

  // y of a TAP value in a plot of height h
  static float yOf(double u, float plotH) { return std::round(plotH - 2 - std::min(u, (double)YMAX) / YMAX * (plotH - 6)); }

  void renderScope(int w, int h) {
    TapeData* d = shown();
    S key = std::to_string((intptr_t)d) + "/" + std::to_string(d ? d->gen : 0) + "/" + std::to_string(d ? d->store.n() : 0) + "/" +
            std::to_string(w) + "x" + std::to_string(h) + "/" + std::to_string(a) + "/" + std::to_string(b);
    if (key == scopeKey && scopeTex.tex) return;
    scopeKey = key;
    std::vector<uint32_t> px((size_t)w * h, 0);
    if (d && d->store.n()) {
      const auto& p = d->store.buf;
      size_t ia = (size_t)std::max(0.0, std::floor(a)), ib = (size_t)std::ceil(std::min(b, (double)d->store.n()));
      double span = b - a;
      int dot = span < w / 3.0 ? std::max(2, (int)std::round(2 * (w / std::max(1.0f, ImGui::GetIO().DisplaySize.x)) )) : 1;
      dot = span < w / 3.0 ? 2 : 1;
      std::vector<uint16_t> hits((size_t)w * h, 0);
      std::vector<uint8_t> kind((size_t)w * h, 0);
      static const int PRIO[6] = { 0, 1, 2, 3, 5, 4 };
      for (size_t i = ia; i < ib; i++) {
        int x = (int)std::floor((i - a) / span * w);
        if (x < 0 || x >= w) continue;
        int y = (int)yOf(p[i] / (double)UNIT, (float)h);
        int k = p[i] / UNIT > YMAX ? 5 : i < d->classes.size() ? d->classes[i] : 0;
        for (int dx = 0; dx < dot; dx++)
          for (int dy = 0; dy < dot; dy++) {
            int xx = x + dx, yy = y - dy;
            if (xx >= w || yy < 0 || yy >= h) continue;
            size_t o = (size_t)yy * w + xx;
            if (hits[o] < 65535) hits[o]++;
            if (PRIO[k] > PRIO[kind[o]]) kind[o] = (uint8_t)k;
          }
      }
      for (size_t o = 0; o < hits.size(); o++) {
        if (!hits[o]) continue;
        const uint8_t* c = COLORS[kind[o]];
        float f = std::min(1.0f, 0.45f + 0.18f * std::log2((float)hits[o]));
        px[o] = (uint32_t)(c[0] * f) | ((uint32_t)(c[1] * f) << 8) | ((uint32_t)(c[2] * f) << 16) | 0xFF000000u;
      }
    }
    scopeTex.update(px.data(), w, h, w * 4, false, true);
  }
  void renderOverview(int w, int h) {
    TapeData* d = shown();
    S key = std::to_string((intptr_t)d) + "/" + std::to_string(d ? d->gen : 0) + "/" + std::to_string(w) + "x" + std::to_string(h);
    bool reading = busy && d == tape.get();
    if (key == overKey && overTex.tex && (!reading || app::now() - overAt < 1.0)) return;
    if (key == overKey && reading && app::now() - overAt < 1.0) return;
    overKey = key; overAt = app::now();
    std::vector<uint32_t> px((size_t)w * h, 0);
    if (d && d->store.n()) {
      size_t n = d->store.n();
      for (size_t i = 0; i < n; i++) {
        int x = (int)((double)i / n * w);
        int y = (int)std::round(h - 2 - std::min(d->store.buf[i] / (double)UNIT, (double)YMAX) / YMAX * (h - 4));
        if (x >= w || y < 0 || y >= h) continue;
        const uint8_t* c = COLORS[i < d->classes.size() ? d->classes[i] : 0];
        uint32_t& o = px[(size_t)y * w + x];
        uint32_t r = std::max<uint32_t>(o & 0xFF, (uint32_t)(c[0] * 0.85f)), g = std::max<uint32_t>((o >> 8) & 0xFF, (uint32_t)(c[1] * 0.85f)),
                 bl = std::max<uint32_t>((o >> 16) & 0xFF, (uint32_t)(c[2] * 0.85f));
        o = r | (g << 8) | (bl << 16) | 0xFF000000u;
      }
    }
    overTex.update(px.data(), w, h, w * 4, false, true);
  }

  void scopeView(ImVec2 size) {
    ImGuiIO& io = ImGui::GetIO();
    TapeData* d = shown();
    clampView();
    float overH = ui::s(34), axis = ui::s(18);
    ImVec2 p0 = ImGui::GetCursorScreenPos();
    ImVec2 ps(size.x, size.y - overH - ui::s(6));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    float plotH = ps.y - axis;
    dl->AddRectFilled(p0, ImVec2(p0.x + ps.x, p0.y + ps.y), IM_COL32(0x10, 0x15, 0x12, 255), ui::s(4));
    // grid
    ImGui::PushFont(nullptr, 11.0f);
    for (int u : { 0x20, 0x40, 0x60, 0x80 }) {
      float y = p0.y + yOf(u, plotH);
      dl->AddLine(ImVec2(p0.x, y), ImVec2(p0.x + ps.x, y), IM_COL32(0x23, 0x30, 0x28, 255));
      S l = hex2(u);
      ImVec2 ts = ImGui::CalcTextSize(l.c_str());
      dl->AddText(ImVec2(p0.x + ps.x - ts.x - ui::s(4), y + ui::s(1)), IM_COL32(0x62, 0x78, 0x6A, 255), l.c_str());
    }
    const std::pair<const char*, int> ideal[3] = { { "S", tap::Ideal::S }, { "M", tap::Ideal::M }, { "L", tap::Ideal::L } };
    for (auto& [k, u] : ideal) {
      float y = p0.y + yOf(u, plotH) + 0.5f;
      for (float x = p0.x; x < p0.x + ps.x; x += ui::s(10)) dl->AddLine(ImVec2(x, y), ImVec2(std::min(x + ui::s(4), p0.x + ps.x), y), IM_COL32(0x3E, 0x5A, 0x48, 255));
      dl->AddText(ImVec2(p0.x + ui::s(4), y - ui::s(14)), IM_COL32(0x62, 0x78, 0x6A, 255), k);
    }
    float fbs = io.DisplayFramebufferScale.x;
    int tw = std::max(64, (int)(ps.x * fbs)), thh = std::max(32, (int)(plotH * fbs));
    renderScope(tw, thh);
    if (scopeTex.tex) app::addImage(dl, scopeTex, p0, ImVec2(p0.x + ps.x, p0.y + plotH));
    // write position
    if (cursor >= 0 && cursor >= a && cursor <= b) {
      float x = p0.x + (float)((cursor - a) / (b - a) * ps.x);
      dl->AddRectFilled(ImVec2(x, p0.y), ImVec2(x + std::max(1.0f, ui::s(1)), p0.y + plotH), IM_COL32(0xED, 0xF1, 0x71, 255));
    }
    if (d && d->store.n()) {
      size_t ia = (size_t)std::max(0.0, std::floor(a)), ib = (size_t)std::ceil(std::min(b, (double)d->store.n()));
      ImU32 tc = IM_COL32(0x8A, 0xA0, 0x92, 255);
      float ty = p0.y + ps.y - ui::s(15);
      dl->AddText(ImVec2(p0.x + ui::s(4), ty), tc, mmss(d->store.seconds(ia)).c_str());
      S r = mmss(d->store.seconds(ib));
      dl->AddText(ImVec2(p0.x + ps.x - ImGui::CalcTextSize(r.c_str()).x - ui::s(4), ty), tc, r.c_str());
      S c = "pulses " + thousands((long long)ia) + " to " + thousands((long long)ib);
      dl->AddText(ImVec2(p0.x + (ps.x - ImGui::CalcTextSize(c.c_str()).x) * 0.5f, ty), tc, c.c_str());
    } else {
      const char* e = "Pulse lengths appear here while a tape is read or when a TAP file is opened.";
      ImVec2 ts = ImGui::CalcTextSize(e);
      dl->AddText(ImVec2(p0.x + (ps.x - ts.x) * 0.5f, p0.y + plotH * 0.5f - ts.y), IM_COL32(0x8A, 0xA0, 0x92, 255), e);
    }
    ImGui::PopFont();
    // interaction
    ImGui::InvisibleButton("##scope", ps);
    bool hov = ImGui::IsItemHovered();
    double span = b - a;
    if (hov && d && d->store.n()) {
      double at = a + (io.MousePos.x - p0.x) / ps.x * span;
      if (io.MouseWheel != 0) zoom(io.MouseWheel < 0 ? 1.25 : 0.8, at);
      long long i = (long long)std::floor(at);
      if (i >= 0 && i < (long long)d->store.n()) {
        uint32_t c = d->store.buf[i];
        double u = c / (double)UNIT;
        char len[64];
        if (u > 0xFF) snprintf(len, sizeof len, "pause of %.1f ms", c / (double)CLOCK * 1000);
        else snprintf(len, sizeof len, "%s (%d \xC2\xB5s)", hex2((int)std::lround(u)).c_str(), (int)std::lround(c / (double)CLOCK * 1e6));
        int k = i < (long long)d->classes.size() ? d->classes[i] : 0;
        hoverText = "Pulse " + thousands(i) + " at " + mmss(d->store.seconds((size_t)i)) + ": " + len + (k ? S(", ") + KIND_TEXT[k] : S());
      }
      if (ImGui::IsKeyPressed(ImGuiKey_Equal) || ImGui::IsKeyPressed(ImGuiKey_KeypadAdd)) zoom(0.8, a + span / 2);
      if (ImGui::IsKeyPressed(ImGuiKey_Minus) || ImGui::IsKeyPressed(ImGuiKey_KeypadSubtract)) zoom(1.25, a + span / 2);
      if (ImGui::IsKeyPressed(ImGuiKey_RightArrow)) { a += span * 0.2; b += span * 0.2; follow = false; }
      if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow)) { a -= span * 0.2; b -= span * 0.2; follow = false; }
      if (ImGui::IsMouseDoubleClicked(0)) fit();
    }
    if (ImGui::IsItemActivated()) { dragging = true; dragX = io.MousePos.x; dragA = a; dragB = b; }
    if (dragging) {
      if (!ImGui::IsMouseDown(0)) dragging = false;
      else {
        double shift = (io.MousePos.x - dragX) / ps.x * (dragB - dragA);
        a = dragA - shift; b = dragB - shift;
        if (std::fabs(io.MousePos.x - dragX) > 3) follow = false;
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
      }
    }
    // overview
    ImVec2 o0(p0.x, p0.y + ps.y + ui::s(6));
    ImVec2 os(size.x, overH);
    dl->AddRectFilled(o0, ImVec2(o0.x + os.x, o0.y + os.y), IM_COL32(0x0B, 0x0F, 0x0C, 255), ui::s(3));
    renderOverview(std::max(64, (int)(os.x * fbs)), std::max(16, (int)(os.y * fbs)));
    if (overTex.tex) app::addImage(dl, overTex, o0, ImVec2(o0.x + os.x, o0.y + os.y));
    ImGui::SetCursorScreenPos(o0);
    ImGui::InvisibleButton("##over", os);
    if (d && d->store.n()) {
      double n = (double)d->store.n();
      float x0 = o0.x + (float)(a / n * os.x), x1 = o0.x + (float)(std::min(b, n) / n * os.x);
      dl->AddRect(ImVec2(std::max(o0.x + 0.75f, x0), o0.y + 0.75f), ImVec2(std::max(x0 + 2, x1), o0.y + os.y - 0.75f), IM_COL32(0xED, 0xF1, 0x71, 255), 0, 0, 1.5f);
      if (ImGui::IsItemActive()) {
        double center = (io.MousePos.x - o0.x) / os.x * n;
        double sp = b - a;
        a = center - sp / 2; b = center + sp / 2;
        follow = false;
      }
    }
    if (busy && follow) app::animate();
  }

  void legend() {
    const char* names[6] = { "Other loaders", "ROM loader pilot", "ROM loader header", "ROM loader data", "Damaged block", "Pauses (drawn at the top)" };
    ImDrawList* dl = ImGui::GetWindowDrawList();
    float s = ImGui::GetTextLineHeight() * 0.7f;
    for (int i = 0; i < 6; i++) {
      if (i) ImGui::SameLine(0, ui::s(16));
      ImVec2 p = ImGui::GetCursorScreenPos();
      dl->AddRectFilled(ImVec2(p.x, p.y + (ImGui::GetTextLineHeight() - s) * 0.5f), ImVec2(p.x + s, p.y + (ImGui::GetTextLineHeight() + s) * 0.5f), rgb(COLORS[i]), 2);
      ImGui::Dummy(ImVec2(s + ui::s(4), s));
      ImGui::SameLine(0, 0);
      ImGui::TextDisabled("%s", names[i]);
    }
  }

  void histogram(ImVec2 size) {
    TapeData* d = shown();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 p0 = ImGui::GetCursorScreenPos();
    dl->AddRectFilled(p0, ImVec2(p0.x + size.x, p0.y + size.y), IM_COL32(0x10, 0x15, 0x12, 255), ui::s(4));
    ImGui::Dummy(size);
    if (!d || !d->store.n()) return;
    float axis = ui::s(16);
    uint32_t max = 1;
    for (int u = 1; u < YMAX; u++) max = std::max(max, d->store.hist[u]);
    double lmax = std::log10(max + 1.0);
    float bw = size.x / YMAX;
    for (int u = 1; u < YMAX; u++) {
      if (!d->store.hist[u]) continue;
      float bh = (float)(std::log10(d->store.hist[u] + 1.0) / lmax * (size.y - axis - ui::s(4)));
      bool ideal = u == tap::Ideal::S || u == tap::Ideal::M || u == tap::Ideal::L;
      dl->AddRectFilled(ImVec2(p0.x + u * bw, p0.y + size.y - axis - bh), ImVec2(p0.x + u * bw + std::max(1.0f, bw - 1), p0.y + size.y - axis),
                        ideal ? IM_COL32(0x9D, 0x92, 0xF2, 255) : IM_COL32(0x5F, 0xD3, 0x6B, 255));
    }
    ImGui::PushFont(nullptr, 10.5f);
    for (int u = 0x10; u < YMAX; u += 0x10) {
      S l = hex2(u);
      float tw = ImGui::CalcTextSize(l.c_str()).x;
      dl->AddText(ImVec2(p0.x + u * bw - tw / 2, p0.y + size.y - axis + ui::s(2)), IM_COL32(0x8A, 0xA0, 0x92, 255), l.c_str());
    }
    ImGui::PopFont();
    if (ImGui::IsItemHovered()) {
      int u = (int)((ImGui::GetIO().MousePos.x - p0.x) / bw);
      if (u >= 1 && u < YMAX) ImGui::SetTooltip("%s: %s pulses", hex2(u).c_str(), thousands(d->store.hist[u]).c_str());
    }
  }
  S histInfo() {
    TapeData* d = shown();
    if (!d || !d->store.n()) return "";
    uint32_t max = 1;
    for (int u = 1; u < YMAX; u++) max = std::max(max, d->store.hist[u]);
    std::vector<S> peaks;
    for (int u = 2; u < YMAX - 1 && peaks.size() < 6; u++) {
      auto& h = d->store.hist;
      if (h[u] >= max * 0.05 && h[u] >= h[u - 1] && h[u] > h[u + 1]) peaks.push_back(hex2(u));
    }
    long long pauses = 0;
    for (uint32_t c : d->store.buf) if (c >= (uint32_t)tap::LONG) pauses++;
    S pk;
    for (size_t i = 0; i < peaks.size(); i++) pk += (i ? ", " : "") + peaks[i];
    return thousands((long long)d->store.n()) + " pulses, " + thousands(pauses) + " pauses. Most common lengths: " + (pk.empty() ? S("none") : pk) +
           ". Log scale; purple bars mark the ideal ROM loader lengths.";
  }

  void contents() {
    TapeData* d = shown();
    if (!d || d->blocks.empty()) { ui::note("Files saved with the standard C64 ROM loader are listed here. Turbo loaders show up in the pulse view only."); return; }
    // one row per header with its data blocks; data without header gets its own row
    struct Row { const tap::Block* header = nullptr; std::vector<const tap::Block*> headers, data; };
    std::vector<Row> rows;
    Row* cur = nullptr;
    for (auto& bl : d->blocks) {
      if (bl.kind == "header") {
        if (cur && cur->header && cur->header->copy == 1 && bl.copy == 2 && cur->header->payload.size() == bl.payload.size()) { cur->headers.push_back(&bl); continue; }
        rows.push_back(Row()); cur = &rows.back();
        cur->header = &bl; cur->headers.push_back(&bl);
      } else {
        if (!cur || cur->data.size() >= 2) { rows.push_back(Row()); cur = &rows.back(); }
        cur->data.push_back(&bl);
      }
    }
    static const char* TYPES[6] = { "?", "BASIC program", "SEQ data", "Program", "SEQ file", "End of tape" };
    auto pet = [](const std::vector<uint8_t>& bytes) {
      S s;
      for (uint8_t c : bytes) s += c >= 0x20 && c < 0x5F && c != '<' ? (char)c : c == '<' ? '(' : c == 0xA0 ? ' ' : '?';
      while (!s.empty() && s.back() == ' ') s.pop_back();
      return s;
    };
    if (ui::beginTable("contents", 6, true)) {
      const float wgt[6] = { 0.8f, 1.7f, 1.3f, 1.6f, 0.7f, 1.6f };
      const char* nm[6] = { "Position", "Name", "Type", "Address", "Bytes", "Check" };
      for (int c = 0; c < 6; c++) ImGui::TableSetupColumn(nm[c], ImGuiTableColumnFlags_WidthStretch, wgt[c]);
      ui::header({ "Position", "Name", "Type", "Address", "Bytes", "Check" }, { false, false, false, false, true, false });
      for (size_t ri = 0; ri < rows.size(); ri++) {
        Row& r = rows[ri];
        size_t from = SIZE_MAX, to = 0;
        for (auto* x : r.headers) { from = std::min(from, x->pilot); to = std::max(to, x->trailerEnd); }
        for (auto* x : r.data) { from = std::min(from, x->pilot); to = std::max(to, x->trailerEnd); }
        const tap::Block* h = r.header;
        for (auto* x : r.headers) if (x->checksumOk) { h = x; break; }
        const tap::Block* okData = nullptr;
        for (auto* x : r.data) if (x->checksumOk) { okData = x; break; }
        if (ui::rowClicked((int)ri)) showRange((double)from, (double)to);
        ui::cell(mmss(d->store.seconds(from)));
        ui::cell(h ? pet(h->name) : S("(no header)"));
        ui::cell(h ? (h->type >= 1 && h->type <= 5 ? TYPES[h->type] : "?") : "Data");
        char ad[32] = "";
        if (h && h->type != 5) snprintf(ad, sizeof ad, "$%04X\xE2\x80\x93$%04X", h->start, h->endAddr);
        ui::cell(ad);
        ui::cell(r.data.empty() ? S() : std::to_string((okData ? okData : r.data[0])->payload.size()), true);
        auto copies = [](const std::vector<const tap::Block*>& l) { S s; for (auto* x : l) s += (s.empty() ? "" : " ") + S(x->checksumOk ? "\xE2\x9C\x93" : "\xE2\x9C\x97"); return s; };
        auto anyOk = [](const std::vector<const tap::Block*>& l) { if (l.empty()) return true; for (auto* x : l) if (x->checksumOk) return true; return false; };
        bool good = anyOk(r.headers) && anyOk(r.data);
        S st = S(good ? "OK" : "Damaged") + (r.headers.empty() ? S() : "  H " + copies(r.headers)) + (r.data.empty() ? S() : "  D " + copies(r.data));
        ui::cell(st, false, good ? app::theme().ok : app::theme().bad);
        if (ImGui::IsItemHovered()) ui::tooltip("\xE2\x9C\x93/\xE2\x9C\x97 per copy: H = header, D = data. One good copy is enough to load the file.");
      }
      ui::endTable();
    }
  }

  void logPanel(ImVec2 size) {
    const auto& th = app::theme();
    ImGui::PushStyleColor(ImGuiCol_ChildBg, app::col4(th.surface));
    ImGui::BeginChild("##log", size, ImGuiChildFlags_Borders);
    for (auto& l : logLines) {
      ImGui::TextDisabled("%s", l.time.c_str());
      ImGui::SameLine();
      if (l.err) ImGui::PushStyleColor(ImGuiCol_Text, app::col4(th.bad));
      ImGui::PushTextWrapPos(0);
      ImGui::TextUnformatted(l.text.c_str());
      ImGui::PopTextWrapPos();
      if (l.err) ImGui::PopStyleColor();
    }
    if (logLines.empty()) ImGui::TextDisabled("Messages about the adapter and the transfers appear here.");
    if (logScroll) { ImGui::SetScrollHereY(1.0f); logScroll = false; }
    ImGui::EndChild();
    ImGui::PopStyleColor();
  }

  // ---------------------------------------------------------------- frame
  void testArgs() {
    if (argDone) return;
    argDone = true;
    if (argOptimize) doOptimize();
    if (argShow >= 0) show = argShow;
    if (argA >= 0 && argB > argA) { a = argA; b = argB; follow = false; }
    if (!argLogDemo.empty()) { setPrompt("PRESS STOP ON TAPE", argLogDemo, 2); }
  }
  void frame() override {
    ImGuiIO& io = ImGui::GetIO();
    testArgs();
    hoverText.clear();
    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_O, false)) openDialog();
    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_S, false)) save(false);
    sidebar();
    ui::beginView();
    ui::beginToolbar();
    if (optimized) {
      ImGui::AlignTextToFramePadding();
      ImGui::TextUnformatted("Show");
      ImGui::SameLine();
      ui::segmented("show", show, { "Original", "Optimized" }, ui::s(200));
      ImGui::SameLine(0, ui::s(16));
    }
    ui::check("Follow", follow);
    ImGui::SameLine(0, ui::s(16));
    if (ui::button("\xE2\x88\x92")) zoom(2, a + (b - a) / 2);
    ui::tooltip("Zoom out");
    ImGui::SameLine();
    if (ui::button("+")) zoom(0.5, a + (b - a) / 2);
    ui::tooltip("Zoom in");
    ImGui::SameLine();
    if (ui::button("Whole tape")) { follow = false; fit(); }
    ui::toolbarHint("Wheel: zoom  \xC2\xB7  drag: move  \xC2\xB7  double click: whole tape");
    ui::endToolbar();

    ImVec2 avail = ImGui::GetContentRegionAvail();
    float pad = ui::s(14);
    ImGui::SetCursorPos(ImVec2(ImGui::GetCursorPosX() + pad, ImGui::GetCursorPosY() + pad * 0.6f));
    float w = avail.x - 2 * pad;
    ImGui::BeginGroup();
    // prompt (what the user has to do on the Datasette)
    if (!prompt.main.empty()) {
      const auto& th = app::theme();
      ImU32 col = prompt.kind == 1 ? th.bad : prompt.kind == 2 ? th.ok : th.accent;
      ImDrawList* dl = ImGui::GetWindowDrawList();
      ImVec2 p = ImGui::GetCursorScreenPos();
      float h = ui::s(54);
      dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), (col & 0x00FFFFFF) | (30u << 24), ui::s(6));
      dl->AddRectFilled(p, ImVec2(p.x + ui::s(4), p.y + h), col, ui::s(2));
      ImGui::SetCursorScreenPos(ImVec2(p.x + ui::s(16), p.y + ui::s(7)));
      ImGui::PushFont(app::fontBold, app::fontSize * 1.25f);
      ImGui::PushStyleColor(ImGuiCol_Text, app::col4(col));
      ImGui::TextUnformatted(prompt.main.c_str());
      ImGui::PopStyleColor();
      ImGui::PopFont();
      ImGui::SetCursorScreenPos(ImVec2(p.x + ui::s(16), ImGui::GetCursorScreenPos().y));
      ImGui::TextUnformatted(prompt.sub.c_str());
      if (busy && adapter) {
        ImGui::SetCursorScreenPos(ImVec2(p.x + w - ui::s(30), p.y + h / 2 - ui::s(8)));
        ui::spinner(ui::s(8));
      }
      ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + h + ui::s(10)));
    }
    float bottomH = std::max(ui::s(200), avail.y * 0.30f);
    float scopeH = std::max(ui::s(220), ImGui::GetContentRegionAvail().y - bottomH - ui::s(80));
    ui::subheading("Pulses");
    scopeView(ImVec2(w, scopeH));
    ImGui::Spacing();
    if (!hoverText.empty()) ImGui::TextUnformatted(hoverText.c_str());
    else ImGui::TextDisabled("Point at the pulses to see their length; click a file in the tape contents to jump to it.");
    legend();
    ImGui::Dummy(ImVec2(0, ui::s(8)));
    // bottom row: histogram, contents, log
    float gap = ui::s(16);
    float cw = (w - 2 * gap) * 0.27f, cw2 = (w - 2 * gap) * 0.46f;
    float bh = std::max(ui::s(150), ImGui::GetContentRegionAvail().y - pad);
    ImGui::BeginGroup();
    ui::subheading("Pulse lengths");
    histogram(ImVec2(cw, std::max(ui::s(90), bh - ui::s(100))));
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + cw);
    ImGui::TextDisabled("%s", histInfo().c_str());
    ImGui::PopTextWrapPos();
    ImGui::EndGroup();
    ImGui::SameLine(0, gap);
    ImGui::BeginGroup();
    ui::subheading("Tape contents");
    ImGui::BeginChild("##contents", ImVec2(cw2, bh - ImGui::GetTextLineHeightWithSpacing()));
    contents();
    ImGui::EndChild();
    ImGui::EndGroup();
    ImGui::SameLine(0, gap);
    ImGui::BeginGroup();
    ui::subheading("Log");
    logPanel(ImVec2(cw, bh - ImGui::GetTextLineHeightWithSpacing()));
    ImGui::EndGroup();
    ImGui::EndGroup();
    ui::endView();
  }
  void status() override {
    if (!hoverText.empty()) { ImGui::TextUnformatted(hoverText.c_str()); return; }
    S s = adapter ? adapter->kind + " on " + adapter->port.path() : S("No adapter connected");
    if (tape) s += "  \xC2\xB7  " + tape->name + ", " + thousands((long long)tape->store.n()) + " pulses";
    ImGui::TextUnformatted(s.c_str());
  }
  void help() override {
    ui::rich("<b>C64 Tape Transfer</b> reads a cassette from the Datasette into a TAP file, writes a TAP file back to tape, shows every pulse "
             "and cleans up worn recordings. It works with the TapeBuddy64, the TapeDump64 (read only) and the DumpMaster64 of the C64 Collection.<br><br>"
             "<b>Connecting:</b> set the switch on the adapter to UART and plug it in; it is found automatically. Otherwise choose its port and click "
             "Connect adapter. On Linux your user needs to be in the group \"dialout\" (or \"uucp\").<br><br>"
             "<b>Reading:</b> rewind the cassette, click Read tape and press PLAY within 10 seconds. The pulses appear while the tape plays. "
             "Reading ends when you press STOP, at the end of the tape or after 25 seconds without signal.<br><br>"
             "<b>Writing:</b> open or read a TAP file, click Write to tape and press RECORD and PLAY within 10 seconds.<br><br>"
             "<b>Pulse view:</b> every dot is one pulse, its height the pulse length. Colors show what the ROM loader decoder found. "
             "Wheel zooms, dragging moves, the strip below shows the whole tape.<br><br>"
             "<b>Optimize</b> removes glitches, joins pauses, sets ROM loader pulses to their ideal lengths, repairs damaged ROM loader blocks "
             "from their second copy and moves the pulses of other loaders onto the centers of their length groups. For full format-aware "
             "cleaning use TAPClean.<br><br>"
             "<b>Firmware update:</b> set the mode switch of the adapter to UPDI, choose its port and click Flash firmware.");
  }
};

}  // namespace

int main(int argc, char** argv) {
  static app::Config cfg;
  cfg.id = "tap-transfer"; cfg.exe = "taptransfer"; cfg.title = "C64 Tape Transfer"; cfg.bin = "TapTransfer"; cfg.version = PT_VERSION;
  cfg.suite = "C64-Tools";
  cfg.about = "Reads cassettes from the Datasette into TAP files, writes TAP files back to tape and cleans up worn recordings.";
  cfg.w = 1400; cfg.h = 900;
  static Transfer tool;
  return app::run(cfg, tool, argc, argv);
}
