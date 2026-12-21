// C64 Assembler: an editor for 6502 assembly language, an assembler with macros, loops and conditions,
// and a C64 next to it that runs the program at once, with breakpoints and single steps.
#include "app.h"
#include "asm.h"
#include "c64host.h"
#include "codeedit.h"
#include "disasm.h"
#include "examples.h"
#include "http.h"
#include "refwin.h"
#include "romui.h"
#include "roms.h"
#include "ui.h"
#include "imgui_stdlib.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <memory>
#include <regex>
#include <set>
#include <cstdio>
#include <cstdlib>

namespace {

using S = std::string;
using Bytes = std::vector<uint8_t>;

S hexs(int v, int n = 4) { char b[16]; snprintf(b, sizeof b, "%0*X", n, v & (n == 2 ? 0xFF : 0xFFFF)); return b; }
S thousands(long v) { S s = std::to_string(v), o; int n = 0; for (int i = (int)s.size() - 1; i >= 0; i--) { o.insert(o.begin(), s[i]); if (++n % 3 == 0 && i > 0) o.insert(o.begin(), ','); } return o; }

// ---------------------------------------------------------------- project
struct PFile { S name; bool binary = false; S text; Bytes data; };
struct Project { S name; std::vector<PFile> files; };

static const char* B64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
S b64(const Bytes& d) {
  S o;
  for (size_t i = 0; i < d.size(); i += 3) {
    uint32_t v = d[i] << 16 | (i + 1 < d.size() ? d[i + 1] << 8 : 0) | (i + 2 < d.size() ? d[i + 2] : 0);
    o += B64[(v >> 18) & 63]; o += B64[(v >> 12) & 63];
    o += i + 1 < d.size() ? B64[(v >> 6) & 63] : '=';
    o += i + 2 < d.size() ? B64[v & 63] : '=';
  }
  return o;
}
Bytes unb64(const S& s) {
  Bytes o; uint32_t v = 0; int bits = 0;
  for (char c : s) { const char* p = strchr(B64, c); if (!p || !c) continue; v = (v << 6) | (uint32_t)(p - B64); bits += 6; if (bits >= 8) { bits -= 8; o.push_back((uint8_t)((v >> bits) & 0xFF)); } }
  return o;
}
S jsonStr(const S& s) {
  S o = "\"";
  for (unsigned char c : s) {
    if (c == '"') o += "\\\""; else if (c == '\\') o += "\\\\"; else if (c == '\n') o += "\\n"; else if (c == '\r') o += "\\r"; else if (c == '\t') o += "\\t";
    else if (c < 0x20) { char b[8]; snprintf(b, sizeof b, "\\u%04x", c); o += b; } else o += (char)c;
  }
  return o + "\"";
}
S toJSON(const Project& p) {
  S o = "{\"format\":\"c64-assembler\",\"version\":1,\"name\":" + jsonStr(p.name) + ",\"files\":[";
  for (size_t i = 0; i < p.files.size(); i++) {
    const PFile& f = p.files[i];
    o += (i ? "," : "") + S("{\"name\":") + jsonStr(f.name) + (f.binary ? ",\"data\":\"" + b64(f.data) + "\"}" : ",\"text\":" + jsonStr(f.text) + "}");
  }
  return o + "]}";
}
bool fromJSON(const S& t, Project& p, S& err) {
  bool ok = false;
  json::Value d = json::parse(t, &ok);
  if (!ok || d.type != json::Value::Object || d["format"].str() != "c64-assembler" || d["files"].type != json::Value::Array) { err = "This is not a project of the C64 Assembler."; return false; }
  p = Project();
  p.name = d["name"].str("Project");
  if (p.name.empty()) p.name = "Project";
  if (p.name.size() > 40) p.name.resize(40);
  for (auto& f : d["files"].a) {
    if (f.type != json::Value::Object || f["name"].str().empty()) continue;
    PFile pf; pf.name = f["name"].str();
    if (f["data"].type == json::Value::String) { pf.binary = true; pf.data = unb64(f["data"].s); }
    else pf.text = f["text"].str();
    p.files.push_back(pf);
  }
  bool anyText = false;
  for (auto& f : p.files) if (!f.binary) anyText = true;
  if (!anyText) p.files.insert(p.files.begin(), PFile{ "main.asm", false, "", {} });
  return true;
}

// ---------------------------------------------------------------- the C64 (port of machine.js)
struct Machine {
  roms::Set romset;
  std::unique_ptr<C64> c64;
  std::vector<uint8_t> boot;
  bool running = false, stopped = false;
  C64::Reason why;
  std::set<int> breaks;
  std::unique_ptr<C64::Debug> D;             // the debug state while it is not attached to the C64
  c64h::Keyboard kb;
  c64h::Sound sound;
  c64h::Pacer pacer;
  c64h::Screen screen;
  int joyPort = 2;
  std::function<void()> onStop, onState;
  std::vector<float> samples;

  C64::Debug& dbg() { return c64->dbg ? *c64->dbg : *D; }
  void attach(bool on) {
    if (on && !c64->dbg) c64->dbg = std::move(D);
    else if (!on && c64->dbg) D = std::move(c64->dbg);
  }
  void init() {
    romset = roms::find();
    c64 = std::make_unique<C64>(romset.c64);
    for (int i = 0; i < 180; i++) c64->runFrame();
    c64->sid.takeSamples(samples);
    boot = c64->saveState();
    D = std::make_unique<C64::Debug>();
    D->stopJam = true;
    screen.update(c64->vic);
  }
  void reloadRoms() {
    bool hadDbg = (bool)c64->dbg;
    if (hadDbg) attach(false);
    init();
    running = false; stopped = false;
  }
  void applyBreaks() {
    C64::Debug& d = dbg();
    memset(d.exec, 0, sizeof d.exec);
    for (int a : breaks) d.exec[a & 0xFFFF] = 1;
    attach(!breaks.empty() || stopped);
  }
  void setBreaks(const std::vector<int>& a) { breaks = std::set<int>(a.begin(), a.end()); applyBreaks(); }
  void frame(bool fast) {
    kb.process(*c64);
    int bits = kb.joyBits();
    c64->joy[0] = joyPort == 1 ? bits : 0;
    c64->joy[1] = joyPort == 2 ? bits : 0;
    bool ok = c64->runFrame();
    if (!ok) {
      C64::Debug& d = dbg();
      if (d.hasReason) why = d.reason; else { why = C64::Reason(); why.kind = "step"; why.addr = c64->cpu.pc; }
      stopped = true; running = false;
      if (onStop) onStop();
      if (onState) onState();
    }
    c64->sid.takeSamples(samples);
    if (!fast) sound.feed(c64->sid, samples);
  }
  void run(const Bytes& prg, bool basic, int addr) {
    c64->loadState(boot);
    c64->releaseAllKeys(); kb.clear(nullptr);
    c64->typeQueue.clear();
    c64->injectPrg(prg);
    c64->type(basic ? "RUN\r" : "SYS" + std::to_string(addr) + "\r");
    stopped = false; running = true;
    applyBreaks();
    C64::Debug& d = dbg();
    d.mode = "run"; d.skip = -1; d.hasReason = false;
    sound.clear();
    for (int i = 0; i < 120 && !c64->typeQueue.empty(); i++) frame(true);
    sound.start(c64->sid);
    pacer.reset();
    screen.update(c64->vic);
    if (onState) onState();
  }
  void reset() {
    c64->loadState(boot);
    c64->releaseAllKeys(); kb.clear(nullptr); c64->typeQueue.clear();
    stopped = false; running = true;
    applyBreaks();
    sound.clear();
    pacer.reset();
    if (onState) onState();
  }
  void pause() {
    if (!running || stopped) return;
    attach(true);
    dbg().mode = "step"; dbg().skip = -1;
  }
  void cont(const char* mode = "run", int tempAt = -1, int tempS = 0, int outS = -1) {
    if (!stopped) return;
    attach(true);
    C64::Debug& d = dbg();
    d.hasReason = false; d.skip = c64->cpu.pc; d.mode = mode; d.lastLine = c64->vic.raster;
    if (tempAt >= 0) { d.tempAt = tempAt; d.tempS = tempS; }
    if (outS >= 0) d.outS = outS;
    stopped = false;
    if (S(mode) == "step") { frame(false); screen.update(c64->vic); return; }
    running = true;
    pacer.reset();
    if (onState) onState();
  }
  void step() { cont("step"); }
  void stepOver() {
    int pc = c64->cpu.pc;
    if (c64->peek(pc) == 0x20) cont("over", (pc + 3) & 0xFFFF, c64->cpu.s);
    else cont("step");
  }
  void stepOut() { cont("out", -1, 0, c64->cpu.s); }
  int peek(int a) { return c64->peek(a & 0xFFFF); }
  // every UI frame
  void tick() {
    if (!running || stopped) { pacer.reset(); return; }
    int n = pacer.due(app::now());
    for (int i = 0; i < n && running && !stopped; i++) frame(false);
    if (n) screen.update(c64->vic);
    app::animate();
  }
};

static const std::map<S, S> REASON = { { "break", "at a breakpoint" }, { "step", "after a step" }, { "brk", "at BRK" }, { "jam", "the processor is stuck (JAM)" },
                                       { "out", "after the subroutine" }, { "irq", "in an interrupt" }, { "nmi", "in an NMI" } };

// ---------------------------------------------------------------- the tool
struct Assembler : app::Tool {
  Project p;
  int active = 0;
  int edFile = -1;                      // the file the editor shows
  CodeEditor ed;
  asm6502::Result result;
  bool haveResult = false, asmDirty = true;
  std::map<S, std::map<int, int>> lineAddr;           // file -> line -> address
  std::map<int, std::pair<S, int>> addrLine;          // address -> file, line
  std::map<int, S> symAt;
  std::map<S, std::vector<int>> breaks;               // file -> lines
  Machine M;
  RefWindow ref;
  romui::Window romWin;
  int outTab = 0;                                     // 0 messages, 1 CPU, 2 memory, 3 labels, 4 listing
  S memAddr = "0801";
  S runState = "The C64 is ready.";
  bool runStop = false;
  bool screenFocus = false;
  double saveAt = -1;
  S path;                                             // project file
  Project backup; bool hasBackup = false; double backupUntil = 0;
  S backupWhat;
  int renameIdx = -1; S renameBuf; bool renameOpen = false;
  int closeAsk = -1;
  std::vector<S> dropped;
  bool argRun = false; int argTab = -1, argBreak = -1; S argOpen, argLookup; bool argsDone = false;
  int caretLine = 1, caretCol = 1;

  // ---------------------------------------------------------------- start
  void init() override {
    M.init();
    M.sound.on = app::store::flag("sound", true);
    M.joyPort = (int)app::store::getNum("joyPort", 2) == 1 ? 1 : 2;
    M.onStop = [this]() { onStop(); };
    M.onState = [this]() { updateState(); };
    ref.init();
    ref.insert = [this](const S& name, int addr, const S& desc) { return insertDefine(name, addr, desc); };
    ref.insertBlock = [this](const S& t) -> S {
      if (active >= (int)p.files.size() || p.files[active].binary) return "Open a source file first.";
      ed.insertAboveCaret(t); return S();
    };
    ref.resolve = [this](const S& w) -> std::optional<int> {
      if (!haveResult) return std::nullopt;
      S lw = w; for (auto& c : lw) c = (char)tolower((unsigned char)c);
      for (auto& s : result.symbols) { S ln = s.name; for (auto& c : ln) c = (char)tolower((unsigned char)c); if (s.name == w || ln == lw) return (int)s.value; }
      return std::nullopt;
    };
    ref.focusEditor = [this]() { ed.focus(); };
    ed.onChange = [this]() { changed(); asmDirty = true; };
    ed.onGutter = [this](int l) { toggleBreak(l); };
    romWin.drive = false;
    romWin.onChange = [this]() { M.reloadRoms(); runState = "The C64 is ready."; app::toast(M.romset.summary()); };
    S t;
    bool ok = false;
    if (app::readText(app::prefDir() + "/project.json", t)) { S err; ok = fromJSON(t, p, err); }
    if (!ok) p = example(0);
    path = app::store::get("projectPath", "");
    showProject();
  }
  bool arg(const S& a, const S& v) override {
    if (a == "--open") { argOpen = v; return true; }
    if (a == "--run") { argRun = v != "0"; return true; }
    if (a == "--example") { int i = atoi(v.c_str()); p = example(i); showProject(); return true; }
    if (a == "--tab") { argTab = atoi(v.c_str()); return true; }
    if (a == "--ref") { argLookup = v; return true; }
    if (a == "--break") { argBreak = atoi(v.c_str()); return true; }
    return false;
  }
  void applyArgs() {
    if (argsDone) return;
    argsDone = true;
    if (!argOpen.empty()) openFiles({ argOpen });
    if (argBreak > 0) toggleBreak(argBreak);
    if (argRun) run();
    if (argTab >= 0) outTab = argTab;
    if (!argLookup.empty()) ref.lookup(argLookup);
  }
  Project example(int i) {
    int n = 0; while (EXAMPLES[n].name) n++;
    i = std::clamp(i, 0, n - 1);
    Project e; e.name = EXAMPLES[i].name; e.files.push_back({ "main.asm", false, EXAMPLES[i].text, {} });
    return e;
  }
  void drop(const S& f) override { dropped.push_back(f); app::wake(); }
  void shutdown() override { save(); }
  bool canClose() override { save(); return true; }

  // ---------------------------------------------------------------- project
  void changed() { saveAt = app::now() + 0.8; app::wakeAfter(0.85); }
  void save() {
    syncEditor();
    app::writeText(app::prefDir() + "/project.json", toJSON(p));
    app::store::set("projectPath", path);
    saveAt = -1;
  }
  void tick() override {
    if (saveAt >= 0 && app::now() >= saveAt) save();
  }
  int mainFile() const { for (size_t i = 0; i < p.files.size(); i++) if (!p.files[i].binary) return (int)i; return -1; }
  void syncEditor() { if (edFile >= 0 && edFile < (int)p.files.size() && !p.files[edFile].binary) p.files[edFile].text = ed.text(); }
  void replaceProject(const Project& np, const S& what) {
    syncEditor();
    backup = p; hasBackup = true; backupUntil = app::now() + 15; backupWhat = what;
    p = np; active = 0; edFile = -1; breaks.clear(); haveResult = false;
    showProject();
    save();
    app::wakeAfter(15.1);
  }
  void showProject() {
    edFile = -1;
    openFile(std::min(active, (int)p.files.size() - 1), true);
    clearOutput();
    app::setTitleSuffix(p.name);
  }
  void clearOutput() { haveResult = false; asmDirty = true; lineAddr.clear(); addrLine.clear(); symAt.clear(); }
  void openFile(int i, bool force = false) {
    if (i == active && !force && edFile == i) return;
    syncEditor();
    active = i;
    PFile& f = p.files[i];
    if (f.binary) edFile = -1;
    else { ed.setText(f.text); edFile = i; markEditor(); }
  }
  void addFile() {
    int n = 1; S name;
    auto exists = [&](const S& nm) { for (auto& f : p.files) if (f.name == nm) return true; return false; };
    do { name = "file" + std::to_string(n++) + ".asm"; } while (exists(name));
    syncEditor();
    p.files.push_back({ name, false, "; " + name + ": put it into the main file with  .include \"" + name + "\"\n", {} });
    openFile((int)p.files.size() - 1, true);
    changed();
  }
  void closeFile(int i) {
    if (p.files.size() < 2) return;
    syncEditor();
    S name = p.files[i].name;
    p.files.erase(p.files.begin() + i);
    breaks.erase(name);
    if (mainFile() < 0) p.files.insert(p.files.begin(), PFile{ "main.asm", false, "", {} });
    active = std::min(active >= i ? std::max(0, active - 1) : active, (int)p.files.size() - 1);
    edFile = -1;
    openFile(active, true);
    changed();
  }
  void openDialog() {
    app::openFile({ { "Sources, projects and binary files", "asm;s;a65;a;inc;txt;src;tas;json;bin;prg;*" }, { "All files", "*" } },
                  [this](std::vector<S> f) { openFiles(f); }, true, "source");
  }
  void openFiles(const std::vector<S>& list) {
    for (auto& fn : list) {
      Bytes b;
      S name = app::baseName(fn), ext = app::extLower(fn);
      if (!app::readFile(fn, b)) { app::toast(name + " could not be read.", true); continue; }
      if (ext == "json") {
        Project np; S err;
        if (fromJSON(S(b.begin(), b.end()), np, err)) { replaceProject(np, "Opened " + name + "."); path = fn; }
        else app::toast(err, true);
        continue;
      }
      syncEditor();
      static const std::set<S> TEXT = { "asm", "s", "a65", "a", "inc", "txt", "src", "tas" };
      bool text = TEXT.count(ext) > 0;
      PFile e; e.name = name;
      if (text) { S t(b.begin(), b.end()), o; for (size_t i = 0; i < t.size(); i++) { if (t[i] == '\r') { o += '\n'; if (i + 1 < t.size() && t[i + 1] == '\n') i++; } else o += t[i]; } e.text = o; }
      else { e.binary = true; e.data = b; }
      int old = -1;
      for (size_t i = 0; i < p.files.size(); i++) if (p.files[i].name == name) old = (int)i;
      if (old >= 0) p.files[old] = e; else p.files.push_back(e);
      edFile = -1;
      openFile(old >= 0 ? old : (int)p.files.size() - 1, true);
      changed();
      app::toast(text ? "Opened " + name : name + " added: put it into the program with .binary");
    }
  }
  S fileBase() const {
    S n = p.name, o; bool sp = false;
    for (unsigned char c : n) {
      if (isalnum(c) || c == '_' || c == '-') { if (sp && !o.empty()) o += '-'; sp = false; o += (char)tolower(c); }
      else if (c == ' ') sp = true;
    }
    return o.empty() ? "program" : o;
  }
  void saveProject(bool as) {
    syncEditor();
    auto write = [this](S f) {
      if (app::writeText(f, toJSON(p))) { path = f; app::toast("Project saved as " + app::baseName(f) + "."); save(); }
      else app::toast(app::baseName(f) + " could not be saved.", true);
    };
    if (!as && !path.empty()) { write(path); return; }
    app::saveFile({ { "C64 Assembler project", "json" } }, fileBase() + ".c64asm.json", [write](S f) {
      if (f.empty()) return;
      if (app::extLower(f) != "json") f += ".json";
      write(f);
    }, "project");
  }
  void exportOut(int kind) {
    assemble();
    if (!result.errors.empty()) { outTab = 0; app::toast("The program has errors.", true); return; }
    if (result.empty) return;
    if (kind == 0) saveBin(fileBase() + ".prg", result.prg, "C64 program", "prg");
    else if (kind == 1) saveBin(fileBase() + ".bin", result.bin, "Raw bytes", "bin");
    else {
      S out;
      for (auto& s : result.symbols) if (s.kind == "label") {
        S n = s.name; for (auto& c : n) if (c == '.') c = '_';
        S h = hexs((int)s.value); for (auto& c : h) c = (char)tolower((unsigned char)c);
        out += "al C:" + h + " ." + n + "\n";
      }
      Bytes b(out.begin(), out.end());
      saveBin(fileBase() + ".lbl", b, "Labels for the VICE monitor", "lbl");
    }
  }
  void saveBin(const S& name, const Bytes& data, const char* what, const char* ext) {
    app::saveFile({ { what, ext } }, name, [data, ext](S f) {
      if (f.empty()) return;
      if (app::extLower(f) != ext) f += S(".") + ext;
      if (app::writeFile(f, data.data(), data.size())) app::toast("Saved " + app::baseName(f) + " (" + thousands((long)data.size()) + " bytes).");
      else app::toast(app::baseName(f) + " could not be saved.", true);
    }, "program");
  }
  S insertDefine(const S& name, int addr, const S& desc) {
    if (active >= (int)p.files.size() || p.files[active].binary) return "Open a source file to insert " + name + ".";
    S v = ed.text();
    try {
      std::regex re("^[ \\t]*" + name + "[ \\t]*(=|\\.equ\\b)", std::regex::icase | std::regex::multiline);
      if (std::regex_search(v, re)) return name + " is already in the code.";
    } catch (...) {}
    ed.insertAboveCaret(RefWindow::defineLine(name, addr, desc) + "\n");
    return S();
  }

  // ---------------------------------------------------------------- assembling
  const asm6502::Result& assemble() {
    syncEditor();
    std::vector<asm6502::File> files;
    for (auto& f : p.files) files.push_back({ f.name, f.binary, f.text, f.data });
    int m = mainFile();
    result = asm6502::assemble(files, m >= 0 ? p.files[m].name : S("main.asm"));
    haveResult = true; asmDirty = false;
    lineAddr.clear(); addrLine.clear(); symAt.clear();
    for (auto& l : result.listing) {
      if (l.pc < 0 || l.bytes.empty()) continue;
      auto& mm = lineAddr[l.file];
      if (!mm.count(l.line)) mm[l.line] = l.pc;
      if (!addrLine.count(l.pc)) addrLine[l.pc] = { l.file, l.line };
    }
    for (auto& s : result.symbols) if (s.kind == "label" && !symAt.count((int)s.value) && s.name.find('.') == S::npos) symAt[(int)s.value] = s.name;
    markEditor();
    applyBreaks();
    return result;
  }
  void gotoSource(const S& file, int line, bool focus = true) {
    for (size_t i = 0; i < p.files.size(); i++)
      if (p.files[i].name == file) { openFile((int)i); ed.gotoLine(line, focus); return; }
  }
  void markEditor() {
    if (active >= (int)p.files.size() || p.files[active].binary) return;
    const S& name = p.files[active].name;
    std::map<int, S> errs, warns;
    std::set<int> bps;
    if (haveResult) {
      for (auto& e : result.errors) if (e.file == name && !errs.count(e.line)) errs[e.line] = e.msg;
      for (auto& e : result.warnings) if (e.file == name && !warns.count(e.line)) warns[e.line] = e.msg;
    }
    if (breaks.count(name)) for (int l : breaks[name]) bps.insert(l);
    int cur = -1;
    if (M.stopped) { auto it = addrLine.find(M.c64->cpu.pc); if (it != addrLine.end() && it->second.first == name) cur = it->second.second; }
    ed.setMarks(errs, warns, bps, cur);
  }
  void run() {
    assemble();
    if (!result.errors.empty()) { outTab = 0; app::toast("The program has errors.", true); return; }
    if (result.empty) return;
    M.run(result.prg, result.runBasic, result.runAddr);
    screenFocus = true;
    updateState();
  }
  void toggleBreak(int line) {
    if (active >= (int)p.files.size() || p.files[active].binary) return;
    const S& name = p.files[active].name;
    auto& list = breaks[name];
    auto it = std::find(list.begin(), list.end(), line);
    bool adding = it == list.end();
    if (!adding) list.erase(it); else list.push_back(line);
    if (asmDirty || !haveResult) assemble();
    if (adding && !lineAddr[name].count(line)) app::toast("Line " + std::to_string(line) + " has no code: the breakpoint waits for code there.");
    applyBreaks();
    markEditor();
  }
  void applyBreaks() {
    std::vector<int> addrs;
    for (auto& [file, lines] : breaks) {
      auto& mm = lineAddr[file];
      for (int l : lines) { auto it = mm.find(l); if (it != mm.end()) addrs.push_back(it->second); }
    }
    M.setBreaks(addrs);
  }
  void onStop() {
    auto it = addrLine.find(M.c64->cpu.pc);
    if (it != addrLine.end()) gotoSource(it->second.first, it->second.second, false);
    markEditor();
    if (outTab != 2) outTab = 1;
  }
  void updateState() {
    if (M.stopped) {
      int pc = M.c64->cpu.pc;
      auto it = symAt.find(pc);
      auto r = REASON.find(M.why.kind);
      runState = "Stopped " + (r != REASON.end() ? r->second : S()) + " at $" + hexs(pc) + (it != symAt.end() ? " (" + it->second + ")" : S()) + ".";
      runStop = true;
    } else {
      runState = M.running ? "Running." : "The C64 is ready.";
      runStop = false;
      markEditor();
    }
  }
  void afterStep() { markEditor(); updateState(); }

  // ---------------------------------------------------------------- menus and keys
  void menuFile() override {
    if (ImGui::MenuItem("New project")) newProject();
    if (ImGui::MenuItem("Open\xE2\x80\xA6", "Ctrl+O")) openDialog();
    if (ImGui::MenuItem("Save project", "Ctrl+S")) saveProject(false);
    if (ImGui::MenuItem("Save project as\xE2\x80\xA6")) saveProject(true);
    if (ImGui::BeginMenu("Examples")) {
      for (int i = 0; EXAMPLES[i].name; i++) if (ImGui::MenuItem(EXAMPLES[i].name)) replaceProject(example(i), S("The example ") + EXAMPLES[i].name + ".");
      ImGui::EndMenu();
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Save .prg\xE2\x80\xA6")) exportOut(0);
    if (ImGui::MenuItem("Save .bin\xE2\x80\xA6")) exportOut(1);
    if (ImGui::MenuItem("Save labels for VICE\xE2\x80\xA6")) exportOut(2);
    ImGui::Separator();
  }
  void menus() override {
    if (ImGui::BeginMenu("Program")) {
      if (ImGui::MenuItem("Assemble and run", "Ctrl+Enter")) run();
      if (ImGui::MenuItem("Assemble", "Ctrl+B")) { assemble(); outTab = 0; }
      if (ImGui::MenuItem("Reset the C64")) { M.reset(); markEditor(); updateState(); }
      ImGui::Separator();
      if (ImGui::MenuItem(M.stopped ? "Continue" : "Pause", "F9", false, M.running || M.stopped)) { if (M.stopped) { M.cont(); markEditor(); updateState(); } else M.pause(); }
      if (ImGui::MenuItem("Step", "F11", false, M.stopped)) { M.step(); afterStep(); }
      if (ImGui::MenuItem("Step over", "F10", false, M.stopped)) { M.stepOver(); afterStep(); }
      if (ImGui::MenuItem("Step out", "Shift+F11", false, M.stopped)) { M.stepOut(); afterStep(); }
      ImGui::Separator();
      if (ImGui::MenuItem("Sound", nullptr, M.sound.on)) { M.sound.setOn(!M.sound.on); app::store::setFlag("sound", M.sound.on); }
      if (ImGui::BeginMenu("Joystick (number pad)")) {
        if (ImGui::MenuItem("Port 1", nullptr, M.joyPort == 1)) { M.joyPort = 1; app::store::setNum("joyPort", 1); }
        if (ImGui::MenuItem("Port 2", nullptr, M.joyPort == 2)) { M.joyPort = 2; app::store::setNum("joyPort", 2); }
        ImGui::EndMenu();
      }
      if (ImGui::MenuItem("ROMs\xE2\x80\xA6")) romWin.open = true;
      ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Reference")) {
      for (int t = 0; t < RefWindow::TABS; t++) if (ImGui::MenuItem(RefWindow::tabLabel(t), nullptr, ref.open && ref.tab == t)) ref.toggle(t);
      ImGui::Separator();
      if (ImGui::MenuItem("Look up the word at the cursor", "F1")) ref.lookup(ed.focused() ? ed.wordAtCaret() : S());
      ImGui::EndMenu();
    }
  }
  void newProject() {
    Project np; np.name = "New project";
    np.files.push_back({ "main.asm", false, "; a new program\n\n        * = $0801\n        .basic\n\n        inc $d020\n        rts\n", {} });
    replaceProject(np, "A new project.");
    path.clear();
  }
  void keys() {
    ImGuiIO& io = ImGui::GetIO();
    if (ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) return;
    bool ctrl = io.KeyCtrl || io.KeySuper;
    auto pressed = [](ImGuiKey k) { return ImGui::IsKeyPressed(k, false); };
    if (pressed(ImGuiKey_F1)) { ref.lookup(ed.focused() ? ed.wordAtCaret() : S()); return; }
    if (ctrl && (pressed(ImGuiKey_Enter) || pressed(ImGuiKey_KeypadEnter))) { run(); return; }
    if (pressed(ImGuiKey_F5)) { run(); return; }
    if (ctrl && pressed(ImGuiKey_S)) { saveProject(false); return; }
    if (ctrl && pressed(ImGuiKey_O)) { openDialog(); return; }
    if (ctrl && pressed(ImGuiKey_B)) { assemble(); outTab = 0; return; }
    if (pressed(ImGuiKey_F9)) { if (M.stopped) { M.cont(); markEditor(); updateState(); } else M.pause(); return; }
    if (pressed(ImGuiKey_F10) && M.stopped) { M.stepOver(); afterStep(); return; }
    if (pressed(ImGuiKey_F11) && M.stopped) { if (io.KeyShift) M.stepOut(); else M.step(); afterStep(); return; }
  }

  // ---------------------------------------------------------------- sidebar
  void sidebar() {
    const auto& th = app::theme();
    ui::beginSidebar(280);
    float w = ImGui::GetContentRegionAvail().x;
    ui::section("Project", true);
    ui::label("Name");
    ImGui::SetNextItemWidth(-1);
    if (ImGui::InputText("##pname", &p.name)) { if (p.name.size() > 40) p.name.resize(40); changed(); app::setTitleSuffix(p.name); }
    float hw = (w - ui::s(6)) / 2;
    if (ui::button("New", false, hw)) newProject();
    ImGui::SameLine(0, ui::s(6));
    if (ui::button("Open\xE2\x80\xA6", false, hw)) openDialog();
    if (ui::button("Save project", false, w)) saveProject(false);
    if (ImGui::IsItemHovered()) ui::tooltip("All files of the project in one file (Ctrl+S)");
    ui::label("Examples");
    std::vector<S> ex = { "Choose\xE2\x80\xA6" };
    for (int i = 0; EXAMPLES[i].name; i++) ex.push_back(EXAMPLES[i].name);
    int sel = 0;
    if (ui::combo("##ex", sel, ex) && sel > 0) replaceProject(example(sel - 1), S("The example ") + EXAMPLES[sel - 1].name + ".");
    if (hasBackup && app::now() < backupUntil) {
      ImGui::Dummy(ImVec2(0, ui::s(4)));
      ui::note(backupWhat);
      if (ui::button("Bring back the project before", false, w)) {
        Project old = backup; hasBackup = false;
        p = old; active = 0; edFile = -1; breaks.clear();
        showProject(); save();
      }
    }

    ui::section("Program");
    if (haveResult && result.errors.empty() && !result.empty) {
      ui::rich("<b>$" + hexs(result.start) + "\xE2\x80\x93$" + hexs(result.end - 1) + "</b>  <soft>" + thousands(result.end - result.start) + " bytes</soft>");
      ui::rich(result.runBasic ? S("<soft>Starts with RUN</soft>") : "<soft>Starts with SYS " + std::to_string(result.runAddr) + " ($" + hexs(result.runAddr) + ")</soft>");
    } else if (haveResult && !result.errors.empty()) ui::rich("<bad>" + std::to_string(result.errors.size()) + (result.errors.size() == 1 ? " error" : " errors") + "</bad>");
    else ui::note("Assemble the program to see its size.");
    ImGui::Dummy(ImVec2(0, ui::s(2)));
    float tw = (w - ui::s(12)) / 3;
    if (ui::button("Save .prg", false, tw)) exportOut(0);
    if (ImGui::IsItemHovered()) ui::tooltip("The program with its load address");
    ImGui::SameLine(0, ui::s(6));
    if (ui::button(".bin", false, tw)) exportOut(1);
    if (ImGui::IsItemHovered()) ui::tooltip("The bytes without load address");
    ImGui::SameLine(0, ui::s(6));
    if (ui::button("Labels", false, tw)) exportOut(2);
    if (ImGui::IsItemHovered()) ui::tooltip("Labels for the VICE monitor");

    ui::section("C64");
    bool snd = M.sound.on;
    if (ui::check("Sound", snd)) { M.sound.setOn(snd); app::store::setFlag("sound", snd); if (snd && M.running) M.sound.start(M.c64->sid); }
    ui::label("Joystick on the number pad");
    int jp = M.joyPort - 1;
    if (ui::segmented("joy", jp, { "Port 1", "Port 2" }, w)) { M.joyPort = jp + 1; app::store::setNum("joyPort", M.joyPort); }
    ImGui::Dummy(ImVec2(0, ui::s(4)));
    ui::note(M.romset.summary());
    if (ui::button("ROMs\xE2\x80\xA6", false, w)) romWin.open = true;

    ui::section("Reference");
    for (int t = 0; t < RefWindow::TABS; t++) {
      bool on = ref.open && ref.tab == t;
      if (on) ImGui::PushStyleColor(ImGuiCol_Button, app::col4(th.sel));
      if (ui::button(RefWindow::tabLabel(t), false, w)) ref.toggle(t);
      if (on) ImGui::PopStyleColor();
    }
    ui::note("F1 looks up the instruction, address or name at the cursor.");
    ui::endSidebar();
  }

  // ---------------------------------------------------------------- view
  void fileTabs() {
    const auto& th = app::theme();
    int mainI = mainFile();
    if (ImGui::BeginTabBar("##files", ImGuiTabBarFlags_AutoSelectNewTabs | ImGuiTabBarFlags_FittingPolicyScroll)) {
      for (size_t i = 0; i < p.files.size(); i++) {
        PFile& f = p.files[i];
        S label = (i == (size_t)mainI ? "\xE2\x98\x85 " : f.binary ? "\xE2\x96\xA3 " : "") + f.name + "###f" + std::to_string(i);
        bool openFlag = true;
        ImGuiTabItemFlags fl = (int)i == active && forceTab ? ImGuiTabItemFlags_SetSelected : 0;
        bool* closable = p.files.size() > 1 ? &openFlag : nullptr;
        if (ImGui::BeginTabItem(label.c_str(), closable, fl)) {
          if ((int)i != active && !forceTab) openFile((int)i);
          ImGui::EndTabItem();
        }
        if (ImGui::IsItemHovered()) ui::tooltip((int)i == mainI ? "Main file: assembling starts here. Double click to rename." : f.binary ? "Binary file (.binary)" : "Double click to rename");
        if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0)) { renameIdx = (int)i; renameBuf = f.name; renameOpen = true; }
        if (!openFlag) {
          syncEditor();
          bool hasText = !f.binary && f.text.find_first_not_of(" \t\r\n") != S::npos;
          if (hasText) closeAsk = (int)i; else closeFile((int)i);
        }
      }
      if (ImGui::TabItemButton("+", ImGuiTabItemFlags_Trailing | ImGuiTabItemFlags_NoTooltip)) addFile();
      if (ImGui::IsItemHovered()) ui::tooltip("A new source file");
      ImGui::EndTabBar();
    }
    forceTab = false;
    (void)th;
  }
  bool forceTab = true;

  void editorArea(float w, float h) {
    ImGui::BeginChild("##edcol", ImVec2(w, h));
    fileTabs();
    PFile* f = active < (int)p.files.size() ? &p.files[active] : nullptr;
    float sh = ImGui::GetFrameHeight();
    if (f && f->binary) {
      ImGui::BeginChild("##bin", ImVec2(0, ImGui::GetContentRegionAvail().y - sh), ImGuiChildFlags_Borders);
      ui::rich("A binary file of " + thousands((long)f->data.size()) + " bytes. Put it into the program with <code>.binary \"" + f->name + "\"</code> (optionally with an offset and a length).");
      ImGui::PushFont(app::fontMono, 0);
      for (size_t k = 0; k < std::min<size_t>(f->data.size(), 512); k += 16) {
        S row = hexs((int)k) + " ";
        for (size_t j = k; j < std::min(f->data.size(), k + 16); j++) row += " " + hexs(f->data[j], 2);
        ImGui::TextUnformatted(row.c_str());
      }
      ImGui::PopFont();
      ImGui::EndChild();
    } else {
      ed.draw("##code", ImVec2(0, ImGui::GetContentRegionAvail().y - sh));
      auto c = ed.caret();
      caretLine = c.line + 1; caretCol = c.col + 1;
    }
    // status of the editor
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("Line %d, column %d", caretLine, caretCol);
    if (haveResult) {
      ImGui::SameLine(0, ui::s(18));
      if (!result.errors.empty()) ui::rich("<bad>" + std::to_string(result.errors.size()) + (result.errors.size() == 1 ? " error" : " errors") + "</bad>");
      else if (!result.empty) ImGui::TextDisabled("$%s\xE2\x80\x93$%s \xC2\xB7 %s bytes", hexs(result.start).c_str(), hexs(result.end - 1).c_str(), thousands(result.end - result.start).c_str());
    }
    ImGui::EndChild();
  }

  void c64Panel(float w, float h) {
    const auto& th = app::theme();
    ImGui::BeginChild("##c64col", ImVec2(w, h));
    // screen
    float sw = w, shh = std::floor(w * M.screen.h() / M.screen.w());
    ImVec2 a = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##screen", ImVec2(sw, shh));
    bool clicked = ImGui::IsItemClicked();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(a, ImVec2(a.x + sw, a.y + shh), IM_COL32(0, 0, 0, 255));
    M.screen.draw(dl, a, ImVec2(a.x + sw, a.y + shh), false);
    if (screenFocus) dl->AddRect(ImVec2(a.x - 1, a.y - 1), ImVec2(a.x + sw + 1, a.y + shh + 1), th.accent, 0.0f, 0, 2.0f);
    else if (M.running) {
      const char* hint = "Click here to type on the C64";
      ImVec2 ts = ImGui::CalcTextSize(hint);
      ImVec2 hp(a.x + (sw - ts.x) / 2, a.y + shh - ts.y - ui::s(12));
      dl->AddRectFilled(ImVec2(hp.x - ui::s(8), hp.y - ui::s(4)), ImVec2(hp.x + ts.x + ui::s(8), hp.y + ts.y + ui::s(4)), IM_COL32(0, 0, 0, 170), ui::s(4));
      dl->AddText(hp, IM_COL32(255, 255, 255, 230), hint);
    }
    if (clicked) { screenFocus = true; M.sound.start(M.c64->sid); }
    else if (ImGui::IsMouseClicked(0) && !ImGui::IsItemHovered()) { if (screenFocus) M.kb.clear(M.c64.get()); screenFocus = false; }
    // run and debug buttons
    ImGui::Dummy(ImVec2(0, ui::s(4)));
    if (ui::button("\xE2\x96\xB6 Assemble & run", true)) run();
    if (ImGui::IsItemHovered()) ui::tooltip("Assemble and run (Ctrl+Enter or F5)");
    ImGui::SameLine(0, ui::s(6));
    if (ui::button("Assemble")) { assemble(); outTab = 0; }
    if (ImGui::IsItemHovered()) ui::tooltip("Assemble only (Ctrl+B)");
    ImGui::SameLine(0, ui::s(6));
    if (ui::button("Reset")) { M.reset(); markEditor(); updateState(); }
    if (ImGui::IsItemHovered()) ui::tooltip("Reset the C64");
    struct B { const char* l; const char* tip; bool en; int act; };
    B bs[5] = { { "Pause", "Stop the program (F9)", M.running && !M.stopped, 0 }, { "Continue", "Go on (F9)", M.stopped, 1 }, { "Step", "One instruction (F11)", M.stopped, 2 },
                { "Step over", "One instruction, a subroutine as a whole (F10)", M.stopped, 3 }, { "Step out", "Until the subroutine returns (Shift+F11)", M.stopped, 4 } };
    for (int i = 0; i < 5; i++) {
      if (i) ImGui::SameLine(0, ui::s(4));
      ImGui::BeginDisabled(!bs[i].en);
      ImGui::PushID(i);
      if (ui::button(bs[i].l)) {
        switch (bs[i].act) {
          case 0: M.pause(); break;
          case 1: M.cont(); markEditor(); updateState(); break;
          case 2: M.step(); afterStep(); break;
          case 3: M.stepOver(); afterStep(); break;
          default: M.stepOut(); afterStep(); break;
        }
      }
      ImGui::PopID();
      ImGui::EndDisabled();
      if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ui::tooltip(bs[i].tip);
    }
    ImGui::AlignTextToFramePadding();
    ui::rich(runStop ? "<warn><b>" + runState + "</b></warn>" : "<soft>" + runState + "</soft>");
    // output tabs
    int n = haveResult ? (int)(result.errors.size() ? result.errors.size() : result.warnings.size()) : 0;
    S msgLabel = n ? "Messages (" + std::to_string(n) + ")" : S("Messages");
    if (ui::segmented("otab", outTab, { msgLabel, "CPU", "Memory", "Labels", "Listing" }, w)) {}
    ImGui::BeginChild("##out", ImVec2(0, 0), ImGuiChildFlags_Borders);
    switch (outTab) {
      case 0: messages(); break;
      case 1: cpuTab(); break;
      case 2: memTab(); break;
      case 3: labelsTab(); break;
      default: listingTab(); break;
    }
    ImGui::EndChild();
    ImGui::EndChild();
  }

  void messages() {
    if (!haveResult) { ui::rich("Press <b>Ctrl</b>+<b>Enter</b> to assemble and run the program."); return; }
    auto item = [this](const asm6502::Msg& e, const char* tag) {
      S loc = e.file.empty() ? S() : e.file + ":" + std::to_string(e.line) + "  ";
      ImGui::PushID(&e);
      ImVec2 a = ImGui::GetCursorScreenPos();
      ui::rich(S("<") + tag + ">" + "\xE2\x97\x8F</" + tag + "> <soft>" + loc + "</soft>" + e.msg);
      ImVec2 b = ImGui::GetItemRectMax();
      if (!e.file.empty()) {
        ImGui::SetCursorScreenPos(a);
        if (ImGui::InvisibleButton("##m", ImVec2(std::max(1.0f, ImGui::GetContentRegionAvail().x), std::max(1.0f, b.y - a.y)))) gotoSource(e.file, e.line);
        if (ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
      }
      ImGui::PopID();
    };
    for (auto& e : result.errors) item(e, "bad");
    for (auto& e : result.warnings) item(e, "warn");
    if (result.errors.empty()) {
      if (result.empty) ui::rich("<soft>The program has no bytes yet.</soft>");
      else {
        S segs;
        for (size_t i = 0; i < result.segments.size(); i++) segs += (i ? ", $" : "$") + hexs(result.segments[i].first) + "\xE2\x80\x93$" + hexs(result.segments[i].second - 1);
        ui::rich("<ok>Assembled: " + thousands(result.end - result.start) + " bytes at " + segs + "</ok>");
        ui::rich("<soft>Starts with " + (result.runBasic ? S("RUN") : "SYS " + std::to_string(result.runAddr) + " ($" + hexs(result.runAddr) + ")") + ". " +
                 std::to_string(result.passes) + " passes, " + std::to_string(std::max(1, (int)std::lround(result.ms))) + " ms.</soft>");
      }
    }
  }
  void cpuTab() {
    const auto& th = app::theme();
    CPU6502& c = M.c64->cpu;
    int pval = c.getP(false);
    ImGui::PushFont(app::fontMono, 0);
    auto reg = [&](const char* n, const S& v) { ImGui::TextDisabled("%s", n); ImGui::SameLine(0, ui::s(4)); ImGui::TextUnformatted(v.c_str()); ImGui::SameLine(0, ui::s(16)); };
    reg("PC", "$" + hexs(c.pc)); reg("A", "$" + hexs(c.a, 2)); reg("X", "$" + hexs(c.x, 2)); reg("Y", "$" + hexs(c.y, 2)); reg("SP", "$" + hexs(c.s, 2));
    reg("Line", std::to_string(M.c64->vic.raster));
    ImGui::NewLine();
    ImGui::TextDisabled("P");
    const char* F = "NV-BDIZC";
    for (int i = 0; i < 8; i++) {
      ImGui::SameLine(0, ui::s(i ? 3 : 8));
      bool on = pval & (0x80 >> i);
      char t[2] = { F[i], 0 };
      if (on) ImGui::TextColored(app::col4(th.accent), "%s", t); else ImGui::TextDisabled("%s", t);
    }
    ImGui::Separator();
    int a = c.pc;
    for (int k = 0; k < 10; k++) {
      dis::Line d = dis::disassemble([this](int x) { return M.peek(x); }, a);
      int len = d.len ? d.len : dis::LENGTHS[M.peek(a)];
      S bytes;
      for (int j = 0; j < len; j++) bytes += hexs(M.peek(a + j), 2) + " ";
      while (bytes.size() < 9) bytes += " ";
      S lbl = symAt.count(a) ? "   ; " + symAt[a] : S();
      S line = hexs(a) + "  " + bytes.substr(0, 9) + " " + d.text + lbl;
      if (a == c.pc) { ImVec2 p0 = ImGui::GetCursorScreenPos(); ImGui::GetWindowDrawList()->AddRectFilled(p0, ImVec2(p0.x + ImGui::GetContentRegionAvail().x, p0.y + ImGui::GetTextLineHeight()), th.sel); }
      ImGui::TextUnformatted(line.c_str());
      a = (a + len) & 0xFFFF;
    }
    ImGui::PopFont();
    if (M.running && !M.stopped) app::wakeAfter(0.3);
  }
  void memTab() {
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Address $");
    ImGui::SameLine(0, ui::s(2));
    ImGui::SetNextItemWidth(ui::s(70));
    ImGui::InputText("##maddr", &memAddr, ImGuiInputTextFlags_CharsHexadecimal | ImGuiInputTextFlags_CharsUppercase);
    if (memAddr.size() > 4) memAddr.resize(4);
    int a = memAddr.empty() ? -1 : (int)strtol(memAddr.c_str(), nullptr, 16);
    if (a < 0) return;
    ImGui::PushFont(app::fontMono, 0);
    for (int r = 0; r < 16; r++) {
      int row = (a + r * 8) & 0xFFFF;
      S h, t;
      for (int k = 0; k < 8; k++) {
        int v = M.peek(row + k);
        h += hexs(v, 2) + " ";
        int c = v & 0x7F;
        t += c >= 32 && c < 96 ? (char)c : c >= 96 && c < 123 ? (char)(c - 32) : '.';
      }
      S line = "$" + hexs(row) + "  " + h + " " + t;
      ImGui::TextUnformatted(line.c_str());
    }
    ImGui::PopFont();
    if (M.running && !M.stopped) app::wakeAfter(0.3);
  }
  void labelsTab() {
    if (!haveResult) return;
    int shown = 0;
    if (ImGui::BeginTable("##lbls", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
      for (auto& s : result.symbols) {
        if (s.kind == "var") continue;
        shown++;
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        ImGui::PushID(shown);
        S name = s.name + (s.kind == "label" ? S() : "  (constant)");
        if (ImGui::Selectable(name.c_str(), false, ImGuiSelectableFlags_SpanAllColumns) && !s.file.empty()) gotoSource(s.file, s.line);
        ImGui::PopID();
        ImGui::TableSetColumnIndex(1);
        ImGui::PushFont(app::fontMono, 0);
        ImGui::Text("$%s", hexs((int)(s.value & 0xFFFF), s.value > 255 || s.kind == "label" ? 4 : 2).c_str());
        ImGui::PopFont();
        ImGui::TableSetColumnIndex(2);
        if (!s.file.empty()) ImGui::TextDisabled("%s:%d", s.file.c_str(), s.line);
      }
      ImGui::EndTable();
    }
    if (!shown) ImGui::TextDisabled("No labels.");
  }
  void listingTab() {
    if (!haveResult) return;
    ImGui::PushFont(app::fontMono, 0);
    int n = std::min<int>((int)result.listing.size(), 4000);
    ImGuiListClipper clip;
    clip.Begin(n);
    while (clip.Step())
      for (int i = clip.DisplayStart; i < clip.DisplayEnd; i++) {
        auto& l = result.listing[i];
        S bytes;
        for (size_t k = 0; k < l.bytes.size() && k < 4; k++) bytes += (k ? " " : "") + hexs(l.bytes[k], 2);
        if (l.bytes.size() > 4) bytes += "\xE2\x80\xA6";
        size_t vis = 0; for (unsigned char ch : bytes) if ((ch & 0xC0) != 0x80) vis++;
        while (vis < 13) { bytes += " "; vis++; }
        S text;
        for (char ch : l.text) { if (ch == '\t') text += "        "; else text += ch; }
        S line = (l.pc >= 0 ? hexs(l.pc) : S("    ")) + "  " + bytes + " " + text;
        ImGui::PushID(i);
        if (ImGui::Selectable(line.c_str())) gotoSource(l.file, l.line);
        ImGui::PopID();
      }
    ImGui::PopFont();
  }

  // ---------------------------------------------------------------- dialogs
  void dialogs() {
    if (renameOpen) { ImGui::OpenPopup("Rename file"); renameOpen = false; }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("Rename file", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
      if (renameIdx >= 0 && renameIdx < (int)p.files.size()) {
        ImGui::Text("New name for %s", p.files[renameIdx].name.c_str());
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        ImGui::SetNextItemWidth(ui::s(300));
        bool enter = ImGui::InputText("##rn", &renameBuf, ImGuiInputTextFlags_EnterReturnsTrue);
        if (ui::button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
        ImGui::SameLine();
        if (ui::button("Rename", true) || enter) {
          S n = renameBuf;
          while (!n.empty() && n.back() == ' ') n.pop_back();
          while (!n.empty() && n.front() == ' ') n.erase(n.begin());
          bool exists = false;
          for (size_t i = 0; i < p.files.size(); i++) if ((int)i != renameIdx && p.files[i].name == n) exists = true;
          if (exists) app::toast("There is already a file " + n, true);
          else if (!n.empty() && n != p.files[renameIdx].name) {
            S old = p.files[renameIdx].name;
            p.files[renameIdx].name = n;
            if (breaks.count(old)) { breaks[n] = breaks[old]; breaks.erase(old); }
            changed();
          }
          ImGui::CloseCurrentPopup();
        }
      } else ImGui::CloseCurrentPopup();
      ImGui::EndPopup();
    }
    if (closeAsk >= 0) {
      int i = closeAsk; closeAsk = -1;
      S name = p.files[i].name;
      app::confirm("Remove file", "Remove " + name + " from the project?", "Remove", [this, name]() {
        for (size_t k = 0; k < p.files.size(); k++) if (p.files[k].name == name) { closeFile((int)k); break; }
      });
    }
  }

  // ---------------------------------------------------------------- the window
  void frame() override {
    applyArgs();
    if (!dropped.empty()) { auto d = std::move(dropped); dropped.clear(); openFiles(d); }
    M.tick();
    if (screenFocus) {
      M.kb.feed(*M.c64, { ImGuiKey_F1, ImGuiKey_F5, ImGuiKey_F9, ImGuiKey_F10, ImGuiKey_F11 });
      c64h::captureKeyboard(true);
    } else c64h::captureKeyboard(ed.focused());
    sidebar();
    ui::beginView();
    ImVec2 av = ImGui::GetContentRegionAvail();
    float pad = ui::s(12);
    ImGui::SetCursorPos(ImVec2(ImGui::GetCursorPosX() + pad, ImGui::GetCursorPosY() + pad));
    av.x -= 2 * pad; av.y -= 2 * pad;
    float right = std::clamp(av.x * 0.42f, ui::s(420), ui::s(720));
    editorArea(av.x - right - pad, av.y);
    ImGui::SameLine(0, pad);
    c64Panel(right, av.y);
    ui::endView();
    ref.draw();
    romWin.draw(M.romset);
    dialogs();
    if (!screenFocus || ImGui::GetIO().KeyCtrl) keys();
    else {
      // keys the program keeps while the C64 has the keyboard
      ImGuiIO& io = ImGui::GetIO();
      if (ImGui::IsKeyPressed(ImGuiKey_F1, false)) ref.lookup("");
      if (ImGui::IsKeyPressed(ImGuiKey_F5, false)) run();
      if (ImGui::IsKeyPressed(ImGuiKey_F9, false)) { if (M.stopped) { M.cont(); markEditor(); updateState(); } else M.pause(); }
      if (ImGui::IsKeyPressed(ImGuiKey_F10, false) && M.stopped) { M.stepOver(); afterStep(); }
      if (ImGui::IsKeyPressed(ImGuiKey_F11, false) && M.stopped) { if (io.KeyShift) M.stepOut(); else M.step(); afterStep(); }
    }
  }
  void status() override {
    S s = p.name + "  \xC2\xB7  " + std::to_string(p.files.size()) + (p.files.size() == 1 ? " file" : " files");
    if (!path.empty()) s += "  \xC2\xB7  " + app::baseName(path);
    s += "  \xC2\xB7  " + M.romset.summary();
    ImGui::TextUnformatted(s.c_str());
  }
  // F1 looks up the word at the cursor (the guide is in the Help menu), F11 steps while the program is stopped
  bool ownsKey(int key) override { return key == ImGuiKey_F1 || (key == ImGuiKey_F11 && M.stopped); }
  void help() override {
    ui::rich("<b>C64 Assembler</b>: write machine code for the C64. An editor for 6502 assembly language, an assembler with macros, loops and conditions, "
             "and a C64 next to it that runs the program at once. Breakpoints and single steps show what the processor does.<br><br>"
             "<b>Writing:</b> a label starts at the beginning of a line (a colon after it is allowed); instructions are indented. Labels starting with "
             "<code>_</code> or <code>@</code> belong to the label before them; <code>-</code> and <code>+</code> are labels without a name. "
             "Numbers: <code>$c000</code> hexadecimal, <code>%1010</code> binary, <code>49152</code> decimal, <code>'a'</code> a character. "
             "<code>&lt;</code> and <code>&gt;</code> give the low and high byte, <code>*</code> the current address.<br><br>"
             "<b>Keys:</b> Tab and Shift+Tab indent, Ctrl+/ comments lines out, Ctrl+Enter or F5 runs, Ctrl+B assembles, F9 pauses and continues, "
             "F10 steps over, F11 steps, Shift+F11 steps out, F1 looks up the word at the cursor. A click on a line number sets a breakpoint.<br><br>"
             "<b>Directives:</b> <code>* = $1000</code> where the next bytes go \xC2\xB7 <code>name = 5</code> a constant \xC2\xB7 <code>.basic</code> a BASIC line 10 SYS "
             "to the code after it (at $0801) \xC2\xB7 <code>.byte .word</code> \xC2\xB7 <code>.text .null</code> PETSCII (.null adds a 0) \xC2\xB7 <code>.screen .ascii</code> "
             "\xC2\xB7 <code>.fill n, v</code> <code>.align n</code> \xC2\xB7 <code>.include .binary</code> another file of the project \xC2\xB7 "
             "<code>.if .elif .else .endif</code> \xC2\xB7 <code>name .macro a, b</code> with <code>\\a</code> as the argument, up to <code>.endm</code> \xC2\xB7 "
             "<code>.rept n</code> ... <code>.endr</code> \xC2\xB7 <code>.for i = 0 to 7</code> ... <code>.endfor</code> \xC2\xB7 <code>.logical $c000</code> ... "
             "<code>.endlogical</code> \xC2\xB7 <code>.cpu \"6502\"</code> no undocumented opcodes \xC2\xB7 <code>.assert .error .warn</code>.<br><br>"
             "<b>Running:</b> the program starts with RUN when it begins with <code>.basic</code>, otherwise with SYS at the label <code>start</code> or at its "
             "first byte. Click the C64 screen to type on it; the number pad is a joystick. The project is kept while you edit; save it as a file to keep it for good.<br><br>"
             "The C64 runs on the original ROMs when they are found (Program \xE2\x80\xBA ROMs), otherwise on the free MEGA65 Open ROMs.");
  }
};

}  // namespace

int main(int argc, char** argv) {
  static app::Config cfg;
  cfg.id = "c64-assembler"; cfg.exe = "c64assembler"; cfg.title = "C64 Assembler"; cfg.bin = "C64Assembler"; cfg.version = PT_VERSION;
  cfg.suite = "C64-Tools";
  cfg.about = "Writes machine code for the C64: an editor for 6502 assembly language, an assembler with macros, loops and conditions, and a C64 that runs and debugs the program.";
  cfg.w = 1560; cfg.h = 960; cfg.minW = 1180; cfg.minH = 700;
  static Assembler a;
  return app::run(cfg, a, argc, argv);
}
