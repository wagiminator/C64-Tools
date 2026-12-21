#include "debugger.h"
#include "disasm.h"
#include "imgui_stdlib.h"
#include "ui.h"
#include <algorithm>
#include <cstring>
#include <regex>
#include <sstream>
#include <cstdio>

namespace {
using S = std::string;
const int DIS_ROWS = 24, MEM_ROWS = 16, HIST_ROWS = 60;
S h2(int v) { return dis::hex(v & 0xFF, 2); }
S h4(int v) { return dis::hex(v & 0xFFFF, 4); }
S lower(S s) { for (auto& c : s) c = (char)tolower((unsigned char)c); return s; }
S trim(const S& s) { size_t a = s.find_first_not_of(" \t"), b = s.find_last_not_of(" \t"); return a == S::npos ? S() : s.substr(a, b - a + 1); }
S padEnd(S s, size_t n) { if (s.size() < n) s.append(n - s.size(), ' '); return s; }
S padStart(S s, size_t n) { if (s.size() < n) s.insert(0, n - s.size(), ' '); return s; }
int petsciiToScreen(int p) {
  if (p < 0x20) return p + 0x80;
  if (p < 0x40) return p;
  if (p < 0x60) return p - 0x40;
  if (p < 0x80) return p - 0x20;
  if (p < 0xA0) return p + 0x40;
  if (p < 0xC0) return p - 0x40;
  if (p == 0xFF) return 0x5E;
  return p - 0x80;
}
char screenToText(int sc) {
  sc &= 0x7F;
  if (sc == 0) return '@';
  if (sc < 0x1B) return (char)(0x40 + sc);
  if (sc >= 0x20 && sc < 0x40) return (char)sc;
  if (sc == 0x1B) return '[';
  if (sc == 0x1D) return ']';
  return '.';
}
int parseAddr(const S& s) { dis::Num n; return dis::parseNum(s, n) && n.v <= 0xFFFF ? n.v : -1; }
bool parseRange(const S& in, int& lo, int& hi) {
  S s = trim(in);
  std::smatch m;
  static const std::regex re("^(\\S+?)\\s*(?:[-\\s]\\s*(\\S+))?$");
  if (!std::regex_match(s, m, re)) return false;
  lo = parseAddr(m[1]);
  if (lo < 0) return false;
  hi = m[2].matched && m[2].length() ? parseAddr(m[2]) : lo;
  if (hi < 0) return false;
  if (hi < lo) std::swap(lo, hi);
  return true;
}
S decimalPlus(const S& s) { return std::regex_replace(s, std::regex("\\b(\\d+)\\b"), "+$1"); }
S flagStr(int p) {
  const char* s = "NV-BDIZC";
  S o;
  for (int i = 0; i < 8; i++) o += (p & (0x80 >> i)) ? s[i] : (char)tolower(s[i]);
  return o;
}
const char* COLOURS[16] = { "black", "white", "red", "cyan", "purple", "green", "blue", "yellow", "orange", "brown", "light red", "dark grey", "grey", "light green", "light blue", "light grey" };
const char* HELP[] = {
  "Numbers are hex ($ optional); +12 is decimal, %1010 binary.",
  "r [A=01 X=02 Y=03 SP=F0 PC=C000]   show or change registers",
  "m [from [to]]          memory as hex and screen codes",
  "i [from [to]]          memory as PETSCII text",
  "d [from [to]]          disassemble",
  "a addr [instruction]   assemble (without an instruction: line by line, empty line ends)",
  "> addr bytes\xE2\x80\xA6          write bytes",
  "f from to bytes\xE2\x80\xA6       fill memory",
  "h from to bytes|\"text\" hunt (search) memory",
  "c from to dest         compare memory",
  "t from to dest         copy memory",
  "g [addr]               go on (from addr)        x  go on",
  "z [n]                  step n instructions",
  "n [n]                  step over JSR calls      ret  step out",
  "break [addr[-to]]      list or add execute breakpoints",
  "watch [load|store] addr[-to]   stop on reads and/or writes",
  "raster line            stop when the beam reaches this line (decimal)",
  "del [n] \xC2\xB7 enable n \xC2\xB7 disable n   delete (all) / switch breakpoints",
  "bank cpu|ram           memory as the CPU sees it or plain RAM",
  "io                     VIC, CIA and SID summary",
  "history [n]            the last n instructions",
  "save \"name\" from to    save memory as a PRG file",
  "reset \xC2\xB7 cls            reset the C64 \xC2\xB7 clear this window",
};
ImU32 col32(uint32_t rgb) { return IM_COL32((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255, 255); }
}  // namespace

Debugger::Debugger() { held = std::make_unique<C64::Debug>(); load(); }

C64::Debug& Debugger::D() { return c64 && c64->dbg && open ? *c64->dbg : *held; }
int Debugger::peek(int a) const { a &= 0xFFFF; return memRam && a >= 2 ? c64->ram[a] : c64->peek(a); }
int Debugger::peekCpu(int a) const { return c64->peek(a & 0xFFFF); }
void Debugger::poke(int a, int v, int src) {
  a &= 0xFFFF; v &= 0xFF;
  bool ram = src < 0 ? memRam : src == 1;
  if (ram && a >= 2) c64->ram[a] = (uint8_t)v;
  else c64->write((uint16_t)a, (uint8_t)v);
}

// ---------------------------------------------------------------- settings
void Debugger::persist() {
  S s;
  for (auto& b : bps) s += std::to_string(b.id) + "," + b.type + "," + std::to_string(b.lo) + "," + std::to_string(b.hi) + "," + (b.on ? "1" : "0") + ";";
  app::store::set("dbg.bps", s);
  app::store::set("dbg.opts", S(optIrq ? "1" : "0") + (optNmi ? "1" : "0") + (optBrk ? "1" : "0") + (optJam ? "1" : "0"));
  app::store::setNum("dbg.mem", memTop);
  app::store::setNum("dbg.memRam", memRam);
  app::store::setNum("dbg.charset", charset);
  app::store::setNum("dbg.tab", tab);
}
void Debugger::load() {
  std::stringstream ss(app::store::get("dbg.bps", ""));
  S item;
  while (std::getline(ss, item, ';')) {
    Bp b; char type[16] = {}; int on = 1;
    if (sscanf(item.c_str(), "%d,%15[a-z],%d,%d,%d", &b.id, type, &b.lo, &b.hi, &on) == 5) {
      b.type = type; b.on = on != 0;
      bps.push_back(b); nextId = std::max(nextId, b.id + 1);
    }
  }
  S o = app::store::get("dbg.opts", "0001");
  if (o.size() == 4) { optIrq = o[0] == '1'; optNmi = o[1] == '1'; optBrk = o[2] == '1'; optJam = o[3] == '1'; }
  memTop = (int)app::store::getNum("dbg.mem", 0x0400) & 0xFFFF;
  memRam = app::store::getNum("dbg.memRam", 0) != 0;
  charset = std::clamp((int)app::store::getNum("dbg.charset", 0), 0, 2);
  tab = std::clamp((int)app::store::getNum("dbg.tab", 0), 0, 2);
}

// ---------------------------------------------------------------- machine
void Debugger::attach(C64* m, C64* old) {
  if (old && old->dbg) held = std::move(old->dbg);
  if (!held) held = std::make_unique<C64::Debug>();
  c64 = m;
  stopped = false;
  if (open && c64) { c64->dbg = std::move(held); applyBps(); takeBase(); }
}

void Debugger::setOpen(bool on) {
  if (on == open) return;
  if (!c64) { open = on; return; }
  if (on) {
    if (!held) held = std::make_unique<C64::Debug>();
    c64->dbg = std::move(held);
    open = true;
    C64::Debug& d = D();
    d.mode = "run"; d.skip = -1; d.lastLine = c64->vic.raster; d.hasReason = false;
    applyBps();
    takeBase();
    stopped = false;
    if (out.empty()) conPrint("Monitor ready. Type help for the commands.", 2);
  } else {
    c64->setWatching(false);
    if (c64->dbg) held = std::move(c64->dbg);
    open = false;
    focus = F_NONE;
    if (stopped) { stopped = false; if (host.resume) host.resume(); }
  }
}

void Debugger::applyBps() {
  C64::Debug& d = D();
  memset(d.exec, 0, sizeof d.exec); memset(d.watch, 0, sizeof d.watch); memset(d.raster, 0, sizeof d.raster);
  bool watching = false;
  for (auto& b : bps) {
    if (!b.on) continue;
    for (int a = b.lo; a <= b.hi; a++) {
      if (b.type == "exec") d.exec[a] = 1;
      else if (b.type == "raster") { if (a < 312) d.raster[a] = 1; }
      else { d.watch[a] |= b.type == "load" ? 1 : b.type == "store" ? 2 : 3; watching = true; }
    }
  }
  d.stopIrq = optIrq; d.stopNmi = optNmi; d.stopBrk = optBrk; d.stopJam = optJam;
  if (c64) c64->setWatching(open && watching);
  persist();
}
Debugger::Bp& Debugger::addBp(const S& type, int lo, int hi) {
  Bp b; b.id = nextId++; b.type = type; b.lo = lo; b.hi = hi; b.on = true;
  bps.push_back(b); applyBps();
  return bps.back();
}
S Debugger::bpText(const Bp& b) const {
  S r = b.type == "raster" ? "line " + std::to_string(b.lo) + (b.hi != b.lo ? "\xE2\x80\x93" + std::to_string(b.hi) : S())
                           : "$" + h4(b.lo) + (b.hi != b.lo ? "\xE2\x80\x93$" + h4(b.hi) : S());
  S k = b.type == "exec" ? "Execute " : b.type == "store" ? "Write " : b.type == "load" ? "Read " : b.type == "access" ? "Read/write " : "Raster ";
  return k + r;
}
Debugger::Bp* Debugger::findBp(const S& kind, int a) {
  std::vector<S> types;
  if (kind == "break") types = { "exec" }; else if (kind == "load") types = { "load", "access" };
  else if (kind == "store") types = { "store", "access" }; else if (kind == "raster") types = { "raster" };
  else return nullptr;
  for (auto& b : bps) if (b.on && std::find(types.begin(), types.end(), b.type) != types.end() && a >= b.lo && a <= b.hi) return &b;
  return nullptr;
}
void Debugger::toggleExecBp(int a) {
  auto it = std::find_if(bps.begin(), bps.end(), [a](const Bp& x) { return x.type == "exec" && x.lo == a && x.hi == a; });
  if (it != bps.end()) bps.erase(it);
  else { Bp b; b.id = nextId++; b.type = "exec"; b.lo = b.hi = a; b.on = true; bps.push_back(b); }
  applyBps();
}

// ---------------------------------------------------------------- running and stopping
void Debugger::takeBase() {
  if (!c64) return;
  base.mem.resize(0x10000);
  for (int a = 0; a < 0x10000; a++) base.mem[a] = (uint8_t)c64->peek(a);
  base.ram.assign(c64->ram, c64->ram + 0x10000);
  auto& p = c64->cpu;
  base.pc = p.pc; base.a = p.a; base.x = p.x; base.y = p.y; base.s = p.s; base.p = p.getP(false);
  base.clk = c64->clk; base.has = true;
}
void Debugger::prepareRun(const S& mode) {
  takeBase();
  C64::Debug& d = D();
  d.hasReason = false;
  d.skip = c64->cpu.pc;          // do not stop again at the breakpoint we stand on
  d.mode = mode.empty() ? S("run") : mode;
  d.lastLine = c64->vic.raster;
  stopped = false;
}
// run until the machine stops; a short run stays synchronous, a long one goes on in the main loop
void Debugger::runFor(int maxFrames) {
  std::vector<float> s;
  for (int f = 0; f < maxFrames; f++) {
    if (!c64->runFrame()) { c64->sid.takeSamples(s); onStop(); return; }
  }
  c64->sid.takeSamples(s);
  if (host.resume) host.resume();
}
void Debugger::onStop() {
  C64::Debug& d = D();
  C64::Reason why;
  if (d.hasReason) why = d.reason; else { why.kind = "pause"; why.addr = c64->cpu.pc; }
  if (pauseReq) { pauseReq = false; if (why.kind == "step") { why = C64::Reason(); why.kind = "pause"; why.addr = c64->cpu.pc; } }
  d.hasReason = false;
  stopped = true;
  stopClk = c64->clk;
  int key = why.kind == "load" || why.kind == "store" ? why.mem : why.kind == "raster" ? why.line : why.addr;
  Bp* b = findBp(why.kind, key);
  lastBp = -1;
  if (b) { b->hits++; lastBp = b->id; }
  lastWhy = why; hasWhy = true;
  if (follow) showPc();
  if (host.stop) host.stop();
  if (why.kind != "step" && why.kind != "pause") conPrint(stateText(why, lastBp), 2);
}
S Debugger::stateText(const C64::Reason& why, int bpId) const {
  S at = " at $" + h4(c64->cpu.pc);
  S id = bpId >= 0 ? " #" + std::to_string(bpId) : S();
  const S& k = why.kind;
  if (k == "break") return "Breakpoint" + id + at;
  if (k == "brk") return "BRK instruction" + at;
  if (k == "jam") return "The CPU jammed (JAM instruction)" + at;
  if (k == "irq") return "IRQ taken, now" + at;
  if (k == "nmi") return "NMI taken, now" + at;
  if (k == "out") return "Returned from the subroutine, now" + at;
  if (k == "line") return "Raster line " + std::to_string(why.line) + at;
  if (k == "raster") return "Raster breakpoint" + id + ": line " + std::to_string(why.line) + at;
  if (k == "frame") return "End of the frame" + at;
  if (k == "cursor") return "Reached the selected line" + at;
  if (k == "load") return "Read of $" + h4(why.mem) + " (value $" + h2(why.value) + ") by the instruction at $" + h4(why.addr);
  if (k == "store") return "Write to $" + h4(why.mem) + ": $" + h2(why.value) + " (was $" + h2(why.old) + ") by the instruction at $" + h4(why.addr);
  if (k == "step") return "Next instruction" + at;
  return "Paused" + at;
}
void Debugger::breakNow() {
  if (stopped || !open) return;
  pauseReq = true;
  D().mode = "step";              // the next instruction stops; the main loop reports it
}
void Debugger::cont() {
  if (!stopped) return;
  prepareRun("run");
  if (host.resume) host.resume();
}
void Debugger::step(int n) {
  if (!stopped) return;
  if (n < 1) n = 1;
  prepareRun("step");
  std::vector<float> s;
  C64::Debug& d = D();
  for (int i = 0; i < n; i++) {
    if (i > 0) { d.hasReason = false; d.skip = c64->cpu.pc; d.mode = "step"; d.lastLine = c64->vic.raster; }
    bool done = false;
    for (int f = 0; f < 4 && !done; f++) done = !c64->runFrame();
    if (!done || (d.hasReason && d.reason.kind != "step")) break;   // something else stopped it
  }
  c64->sid.takeSamples(s);
  onStop();
}
void Debugger::stepOver() {
  if (!stopped) return;
  auto& p = c64->cpu;
  if (peekCpu(p.pc) == 0x20) {
    prepareRun("over");
    D().tempAt = (p.pc + 3) & 0xFFFF; D().tempS = p.s;
    runFor(50);
  } else step(1);
}
void Debugger::stepOut() {
  if (!stopped) return;
  prepareRun("out");
  D().outS = c64->cpu.s;
  runFor(50);
}
void Debugger::runMode(const S& mode) {
  if (!stopped) return;
  prepareRun(mode);
  runFor(mode == "frame" ? 1 : 50);
}
void Debugger::runToSel() {
  if (!stopped || sel < 0) return;
  prepareRun("run");
  D().tempAt = sel; D().tempS = 0;
  runFor(50);
}
void Debugger::afterReset() {
  stopped = false;
  C64::Debug& d = D();
  d.mode = "run"; d.skip = -1;
  if (open) takeBase();
}
void Debugger::refresh() { if (open && stopped && follow) showPc(); }

bool Debugger::beam(int& x, int& y) const {
  if (!open || !stopped || !c64) return false;
  y = c64->vic.raster - 16;
  x = (0x194 + (c64->vic.cyc - 1) * 8) % 504 + 8;
  return true;
}

// scroll the disassembly to the PC, unless it is already well inside the view
void Debugger::showPc() {
  int pc = c64->cpu.pc;
  auto it = std::find(disLines.begin(), disLines.end(), pc);
  int at = it == disLines.end() ? -1 : (int)(it - disLines.begin());
  if (at >= 0 && at < DIS_ROWS - 5 && !disLines.empty() && disLines[0] == disTop) return;
  int top = pc;
  auto pk = [this](int a) { return peekCpu(a); };
  for (int i = 0; i < 6; i++) top = dis::previous(pk, top);
  disTop = top;
  disLines.clear();
}
void Debugger::scrollDis(int n) {
  int a = disTop;
  auto pk = [this](int x) { return peekCpu(x); };
  if (n > 0) for (int i = 0; i < n; i++) a = (a + dis::LENGTHS[peekCpu(a)]) & 0xFFFF;
  else for (int j = 0; j < -n; j++) a = dis::previous(pk, a);
  disTop = a; follow = false;
}
void Debugger::selectMem(int a) {
  memSel = a; nib = -1;
  if (((a - memTop) & 0xFFFF) >= MEM_ROWS * 16) memTop = ((a & 0xFFF0) - (a < memTop ? 0 : (MEM_ROWS - 1) * 16)) & 0xFFFF;
}

// ---------------------------------------------------------------- drawing
static void paneHead(const char* t) {
  ImGui::PushFont(app::fontBold, 0);
  ImGui::TextUnformatted(t);
  ImGui::PopFont();
}
static bool smallBtn(const char* l, const char* tip, bool enabled = true) {
  ImGui::BeginDisabled(!enabled);
  bool r = ImGui::Button(l);
  ImGui::EndDisabled();
  if (tip && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ui::tooltip(tip);
  return r;
}

void Debugger::draw(float w, float h) {
  if (!c64) return;
  const auto& th = app::theme();
  if (ImGui::IsMouseClicked(0) && ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows)) focus = F_NONE;
  head(w);
  ImGui::Dummy(ImVec2(0, ui::s(4)));
  float gap = ui::s(12), rw = ui::s(330), lw = std::max(ui::s(380), w - rw - gap);
  float lh = ImGui::GetTextLineHeight();
  // left: disassembly and memory
  ImGui::BeginGroup();
  ImGui::PushID("left");
  drawDis(lw, lh * DIS_ROWS * 1.12f);
  ImGui::Dummy(ImVec2(0, ui::s(6)));
  drawMem(lw);
  ImGui::PopID();
  ImGui::EndGroup();
  ImGui::SameLine(0, gap);
  ImGui::BeginGroup();
  ImGui::PushID("right");
  ImGui::PushItemWidth(rw);
  drawCpu(rw);
  ImGui::Dummy(ImVec2(0, ui::s(6)));
  drawBps(rw);
  ImGui::PopItemWidth();
  ImGui::PopID();
  ImGui::EndGroup();
  ImGui::Dummy(ImVec2(0, ui::s(6)));
  // bottom: monitor, I/O, history
  int t = tab;
  if (ui::segmented("##dbgtab", t, { "Monitor", "I/O", "History" }, ui::s(300))) { tab = t; persist(); }
  float rest = std::max(ui::s(260), h - ImGui::GetCursorPosY() - ui::s(8));
  if (tab == 0) drawConsole(w, rest);
  else {
    ImGui::BeginChild("##iohist", ImVec2(w, rest), ImGuiChildFlags_Borders, 0);
    if (tab == 1) drawIo(w - ui::s(20)); else drawHist(w - ui::s(20));
    ImGui::EndChild();
  }
  (void)th;
}

void Debugger::head(float w) {
  const auto& th = app::theme();
  ImVec2 p = ImGui::GetCursorScreenPos();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const char* pill = stopped ? "Stopped" : "Running";
  ImVec2 ps = ImGui::CalcTextSize(pill);
  ImU32 pc = stopped ? th.bad : th.ok;
  float ph = ImGui::GetFrameHeight();
  dl->AddRectFilled(p, ImVec2(p.x + ps.x + ui::s(16), p.y + ph), ui::alpha(pc, 0.2f), ph / 2);
  dl->AddText(app::fontBold, ImGui::GetFontSize(), ImVec2(p.x + ui::s(8), p.y + (ph - ps.y) / 2), pc, pill);
  ImGui::Dummy(ImVec2(ps.x + ui::s(16), ph));
  if (stopped) {
    ImGui::SameLine(0, ui::s(10));
    ImGui::AlignTextToFramePadding();
    S st = stateText(hasWhy ? lastWhy : C64::Reason(), lastBp);
    ImGui::TextUnformatted(st.c_str());
    if (base.has) {
      int64_t d = c64->clk - base.clk;
      ImGui::SameLine(0, ui::s(10));
      ImGui::TextColored(app::col4(th.inkSoft), "%lld %s since the last run", (long long)d, d == 1 ? "cycle" : "cycles");
    }
  }
  // controls
  if (ui::button(stopped ? "Continue" : "Break", true)) { if (stopped) cont(); else breakNow(); }
  if (ImGui::IsItemHovered()) ui::tooltip(stopped ? "Continue (g)" : "Stop the C64 now");
  ImGui::SameLine();
  if (smallBtn("Step", "Run one instruction (z)", stopped)) step(1);
  ImGui::SameLine();
  if (smallBtn("Step over", "Run a JSR call as one step (n)", stopped)) stepOver();
  ImGui::SameLine();
  if (smallBtn("Step out", "Run until the current subroutine returns (ret)", stopped)) stepOut();
  ImGui::SameLine();
  if (smallBtn("Next line", "Run until the beam reaches the next raster line", stopped)) runMode("line");
  ImGui::SameLine();
  if (smallBtn("Next frame", "Run until the end of the frame", stopped)) runMode("frame");
  ImGui::SameLine();
  if (smallBtn("Run to selected", "Run until the selected line in the disassembly", stopped && sel >= 0)) runToSel();
  (void)w;
}

void Debugger::drawDis(float w, float h) {
  const auto& th = app::theme();
  paneHead("Disassembly");
  ImGui::SameLine(0, ui::s(12));
  ImGui::SetNextItemWidth(ui::s(90));
  if (ImGui::InputTextWithHint("##disgo", "Go to", &disGo, ImGuiInputTextFlags_EnterReturnsTrue)) {
    int a = parseAddr(disGo);
    if (a >= 0) { disTop = a; sel = a; follow = false; disLines.clear(); }
  }
  ImGui::SameLine(0, ui::s(10));
  bool f = follow;
  if (ui::check("Follow PC", f)) { follow = f; if (follow && stopped) showPc(); }
  ImGui::PushStyleColor(ImGuiCol_ChildBg, app::col4(th.bg));
  ImGui::BeginChild("##dis", ImVec2(w, h), ImGuiChildFlags_Borders, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
  ImGui::PushFont(app::fontMono, 0);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  bool hov = ImGui::IsWindowHovered();
  if (hov && ImGui::GetIO().MouseWheel != 0) scrollDis(ImGui::GetIO().MouseWheel < 0 ? 3 : -3);
  float lh = ImGui::GetTextLineHeight() + ui::s(2), cw = ImGui::CalcTextSize("0").x;
  int a = disTop, pc = c64->cpu.pc;
  disLines.clear();
  auto pk = [this](int x) { return peekCpu(x); };
  C64::Debug& d = D();
  for (int i = 0; i < DIS_ROWS; i++) {
    dis::Line ln = dis::disassemble(pk, a);
    disLines.push_back(a);
    ImVec2 p = ImGui::GetCursorScreenPos();
    float rw = ImGui::GetContentRegionAvail().x;
    ImGui::PushID(i);
    ImGui::InvisibleButton("##l", ImVec2(rw, lh));
    bool lineHov = ImGui::IsItemHovered();
    if (ImGui::IsItemClicked()) {
      focus = F_DIS;
      float mx = ImGui::GetMousePos().x - p.x;
      S argT = ln.arg;
      float argX = ui::s(20) + cw * 20;
      if (mx < ui::s(18)) toggleExecBp(a);
      else if (ln.target >= 0 && mx >= argX && mx < argX + cw * argT.size()) { disTop = ln.target; sel = ln.target; follow = false; ImGui::PopID(); break; }
      else sel = a;
    }
    if (lineHov && ImGui::IsMouseDoubleClicked(0) && ImGui::GetMousePos().x - p.x >= ui::s(18)) toggleExecBp(a);
    ImGui::PopID();
    bool isPc = a == pc, isSel = a == sel, bp = d.exec[a] != 0;
    if (isPc) dl->AddRectFilled(p, ImVec2(p.x + rw, p.y + lh), ui::alpha(th.warn, stopped ? 0.30f : 0.12f));
    else if (isSel) dl->AddRectFilled(p, ImVec2(p.x + rw, p.y + lh), ui::alpha(th.accent, 0.25f));
    else if (lineHov) dl->AddRectFilled(p, ImVec2(p.x + rw, p.y + lh), ui::alpha(th.ink, 0.05f));
    float cy = p.y + lh / 2;
    if (bp) dl->AddCircleFilled(ImVec2(p.x + ui::s(9), cy), ui::s(4.5f), th.bad);
    else if (lineHov && ImGui::GetMousePos().x - p.x < ui::s(18)) dl->AddCircle(ImVec2(p.x + ui::s(9), cy), ui::s(4.5f), ui::alpha(th.bad, 0.6f));
    float x = p.x + ui::s(20), ty = p.y + ui::s(1);
    ImU32 soft = th.inkSoft;
    dl->AddText(ImVec2(x, ty), isPc ? th.ink : soft, h4(a).c_str());
    x += cw * 6;
    S bytes;
    for (size_t k = 0; k < ln.bytes.size(); k++) bytes += (k ? " " : "") + h2(ln.bytes[k]);
    dl->AddText(ImVec2(x, ty), soft, bytes.c_str());
    x += cw * 10;
    dl->AddText(app::fontMono, ImGui::GetFontSize(), ImVec2(x, ty), ln.doc ? th.brand : th.warn, ln.mnem.c_str());
    x += cw * 4;
    dl->AddText(ImVec2(x, ty), ln.target >= 0 ? th.accent : th.ink, ln.arg.c_str());
    if (!ln.label.empty()) dl->AddText(ImVec2(x + cw * std::max<size_t>(12, ln.arg.size() + 2), ty), th.ok, ln.label.c_str());
    a = (a + ln.len) & 0xFFFF;
  }
  ImGui::PopFont();
  ImGui::EndChild();
  ImGui::PopStyleColor();
  // keys
  if (focus == F_DIS) {
    auto pressed = [](ImGuiKey k) { return ImGui::IsKeyPressed(k); };
    int i = -1;
    for (size_t k = 0; k < disLines.size(); k++) if (disLines[k] == sel) i = (int)k;
    if (pressed(ImGuiKey_DownArrow)) {
      if (i < 0) sel = disLines[0];
      else if (i >= DIS_ROWS - 2) { scrollDis(1); sel = (sel + dis::LENGTHS[peekCpu(sel)]) & 0xFFFF; }
      else sel = disLines[i + 1];
    } else if (pressed(ImGuiKey_UpArrow)) {
      if (i < 0) sel = disLines[0];
      else if (i <= 1) { scrollDis(-1); sel = dis::previous(pk, sel); }
      else sel = disLines[i - 1];
    } else if (pressed(ImGuiKey_PageDown)) scrollDis(DIS_ROWS - 2);
    else if (pressed(ImGuiKey_PageUp)) scrollDis(-(DIS_ROWS - 2));
    else if (ImGui::IsKeyPressed(ImGuiKey_B, false) && sel >= 0) toggleExecBp(sel);
  }
  ImGui::TextColored(app::col4(th.inkSoft), "Click the dot or press B for a breakpoint. Scroll with the mouse wheel or the arrow keys.");
}

void Debugger::drawCpu(float w) {
  const auto& th = app::theme();
  paneHead("CPU");
  auto& p = c64->cpu;
  int P = p.getP(false);
  static const char* RN[5] = { "PC", "A", "X", "Y", "SP" };
  int* RV[5] = { &p.pc, &p.a, &p.x, &p.y, &p.s };
  int bv[5] = { base.pc, base.a, base.x, base.y, base.s };
  ImGui::PushFont(app::fontMono, 0);
  for (int k = 0; k < 5; k++) {
    if (k) ImGui::SameLine(0, ui::s(8));
    ImGui::BeginGroup();
    ImGui::TextColored(app::col4(th.inkSoft), "%s", RN[k]);
    ImGui::SetNextItemWidth(ImGui::CalcTextSize(k ? "000" : "00000").x + ui::s(12));
    ImGui::PushID(k);
    if (!regActive[k]) regEdit[k] = k ? h2(*RV[k]) : h4(*RV[k]);
    bool chg = base.has && stopped && bv[k] != *RV[k];
    if (chg) ImGui::PushStyleColor(ImGuiCol_Text, app::col4(th.warn));
    ImGui::InputText("##r", &regEdit[k], (stopped ? 0 : ImGuiInputTextFlags_ReadOnly) | ImGuiInputTextFlags_CharsHexadecimal | ImGuiInputTextFlags_AutoSelectAll);
    regActive[k] = ImGui::IsItemActive();
    if (chg) ImGui::PopStyleColor();
    if (ImGui::IsItemDeactivatedAfterEdit() && stopped) {
      dis::Num n;
      if (dis::parseNum(regEdit[k], n) && n.v <= (k ? 0xFF : 0xFFFF)) { *RV[k] = n.v; if (k == 0 && follow) showPc(); }
    }
    ImGui::PopID();
    ImGui::EndGroup();
  }
  ImGui::PopFont();
  // flags
  static const struct { char f; const char* name; int bit; } FL[8] = { { 'N', "negative", 0x80 }, { 'V', "overflow", 0x40 }, { '-', "always 1", 0x20 },
    { 'B', "B exists only on the stack", 0x10 }, { 'D', "decimal", 0x08 }, { 'I', "interrupts off", 0x04 }, { 'Z', "zero", 0x02 }, { 'C', "carry", 0x01 } };
  for (int k = 0; k < 8; k++) {
    if (k) ImGui::SameLine(0, ui::s(3));
    bool on = (P & FL[k].bit) != 0, fixed = FL[k].f == '-' || FL[k].f == 'B';
    bool chg = base.has && stopped && ((base.p ^ P) & FL[k].bit) && !fixed;
    char lab[8] = { FL[k].f, '#', '#', (char)('0' + k), 0 };
    ImGui::PushStyleColor(ImGuiCol_Button, app::col4(on && !fixed ? (chg ? th.warn : th.accent) : th.surface2));
    ImGui::PushStyleColor(ImGuiCol_Text, app::col4(on && !fixed ? IM_COL32(255, 255, 255, 255) : th.inkSoft));
    ImGui::BeginDisabled(fixed || !stopped);
    ImGui::PushFont(app::fontMono, 0);
    if (ImGui::Button(lab, ImVec2(ImGui::GetFrameHeight(), 0))) {
      int* fp = FL[k].f == 'N' ? &p.n : FL[k].f == 'V' ? &p.v : FL[k].f == 'D' ? &p.d : FL[k].f == 'I' ? &p.i : FL[k].f == 'Z' ? &p.z : &p.c;
      *fp = *fp ? 0 : (FL[k].f == 'N' ? 0x80 : FL[k].f == 'V' ? 0x40 : 1);
    }
    ImGui::PopFont();
    ImGui::EndDisabled();
    ImGui::PopStyleColor(2);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ui::tooltip(FL[k].name);
  }
  // facts
  auto& vic = c64->vic;
  int port = c64->peek(1);
  std::vector<S> maps;
  if (c64->rmap[0xA] == c64->basic) maps.push_back("BASIC");
  if (c64->rmap[0xE] == c64->kernal) maps.push_back("KERNAL");
  if (c64->io[0xD] == 1) maps.push_back("I/O"); else if (c64->rmap[0xD] == c64->charRom) maps.push_back("CHAR ROM");
  if (c64->cart) maps.push_back("cartridge");
  S mp;
  for (size_t i = 0; i < maps.size(); i++) mp += (i ? ", " : "") + maps[i];
  std::pair<S, S> facts[4] = {
    { "Raster", "line " + std::to_string(vic.raster) + ", cycle " + std::to_string(vic.cyc) },
    { "Cycles", std::to_string(c64->clk) },
    { "IRQ / NMI", S(p.irq ? "IRQ line low" : "IRQ line high") + " \xC2\xB7 " + (p.nmiLine ? "NMI low" : "NMI high") },
    { "$01 port", "$" + h2(port) + " \xC2\xB7 " + (mp.empty() ? S("all RAM") : mp) } };
  for (auto& f : facts) {
    ImGui::TextColored(app::col4(th.inkSoft), "%s", f.first.c_str());
    ImGui::SameLine(ui::s(80));
    ImGui::TextUnformatted(f.second.c_str());
  }
  // stack
  ImGui::PushFont(app::fontBold, 0);
  ImGui::TextUnformatted("Stack");
  ImGui::PopFont();
  ImGui::PushFont(app::fontMono, 0);
  bool any = false;
  for (int i = 1; i <= 8 && p.s + i <= 0xFF; i++) {
    any = true;
    int sa = 0x100 + p.s + i, v = c64->ram[sa];
    ImGui::TextColored(app::col4(th.inkSoft), "%s", h4(sa).c_str());
    ImGui::SameLine(0, ui::s(8));
    ImGui::TextUnformatted(h2(v).c_str());
    if (p.s + i + 1 <= 0xFF) {
      int ret = v | (c64->ram[sa + 1] << 8), call = (ret - 2) & 0xFFFF;
      if (peekCpu(call) == 0x20) {
        ImGui::SameLine(0, ui::s(8));
        ImGui::PushID(i);
        S l = "returns to $" + h4(ret + 1);
        if (ui::link(l.c_str())) { disTop = (ret + 1) & 0xFFFF; sel = disTop; follow = false; }
        ImGui::PopID();
        ImGui::SameLine(0, ui::s(6));
        ImGui::TextColored(app::col4(th.inkSoft), "(JSR at $%s)", h4(call).c_str());
      }
    }
  }
  if (!any) ImGui::TextColored(app::col4(th.inkSoft), "Empty");
  ImGui::PopFont();
  (void)w;
}

void Debugger::drawBps(float w) {
  const auto& th = app::theme();
  paneHead("Breakpoints");
  ImGui::SetNextItemWidth(ui::s(120));
  ImGui::Combo("##bptype", &bpType, "Execute\0Write\0Read\0Read or write\0Raster line\0");
  ImGui::SameLine(0, ui::s(4));
  ImGui::SetNextItemWidth(std::max(ui::s(80), w - ui::s(120) - ui::s(56) - ui::s(8)));
  bool enter = ImGui::InputTextWithHint("##bpaddr", bpType == 4 ? "Line, e.g. 100" : "C000 or D020-D02E", &bpAddr, ImGuiInputTextFlags_EnterReturnsTrue);
  ImGui::SameLine(0, ui::s(4));
  if (ImGui::Button("Add", ImVec2(ui::s(56), 0)) || enter) {
    static const char* T[5] = { "exec", "store", "load", "access", "raster" };
    int lo, hi;
    bool ok = bpType == 4 ? parseRange(decimalPlus(bpAddr), lo, hi) && hi <= 311 : parseRange(bpAddr, lo, hi);
    if (!ok) bpErr = bpType == 4 ? "Enter a raster line from 0 to 311 (or a range like 50-60)." : "Enter an address in hex, like C000, or a range like D020-D02E.";
    else { bpErr.clear(); addBp(T[bpType], lo, hi); bpAddr.clear(); }
  }
  if (!bpErr.empty()) ImGui::TextColored(app::col4(th.bad), "%s", bpErr.c_str());
  if (bps.empty()) ui::note("None yet. Add one above, click a dot in the disassembly, or use <b>break</b> in the monitor.");
  int del = -1;
  for (size_t i = 0; i < bps.size(); i++) {
    Bp& b = bps[i];
    ImGui::PushID((int)b.id);
    bool on = b.on;
    S lab = "#" + std::to_string(b.id) + "  " + bpText(b);
    if (ImGui::Checkbox(lab.c_str(), &on)) { b.on = on; applyBps(); }
    if (b.hits) { ImGui::SameLine(); ImGui::TextColored(app::col4(th.inkSoft), "%d\xC3\x97", b.hits); }
    ImGui::SameLine(std::max(ImGui::GetCursorPosX(), ImGui::GetCursorPosX() + w - ImGui::GetCursorPosX() - ui::s(30)));
    ImGui::PushStyleColor(ImGuiCol_Text, app::col4(th.bad));
    if (ImGui::SmallButton("x")) del = (int)i;
    ImGui::PopStyleColor();
    if (ImGui::IsItemHovered()) ui::tooltip("Delete the breakpoint");
    ImGui::PopID();
  }
  if (del >= 0) { bps.erase(bps.begin() + del); applyBps(); }
  ImGui::TextColored(app::col4(th.inkSoft), "Also stop on");
  bool ch = false;
  ch |= ui::check("IRQ", optIrq); ImGui::SameLine(0, ui::s(16));
  ch |= ui::check("NMI", optNmi); ImGui::SameLine(0, ui::s(16));
  ch |= ui::check("BRK", optBrk);
  ch |= ui::check("CPU jam", optJam);
  if (ch) applyBps();
}

void Debugger::drawMem(float w) {
  const auto& th = app::theme();
  paneHead("Memory");
  ImGui::SameLine(0, ui::s(12));
  ImGui::SetNextItemWidth(ui::s(90));
  if (ImGui::InputTextWithHint("##memgo", "Go to", &memGo, ImGuiInputTextFlags_EnterReturnsTrue)) {
    int a = parseAddr(memGo);
    if (a >= 0) { memTop = a & 0xFFF0; memSel = a; persist(); }
  }
  ImGui::SameLine(0, ui::s(6));
  int src = memRam ? 1 : 0;
  ImGui::SetNextItemWidth(ui::s(170));
  if (ImGui::Combo("##memsrc", &src, "As the CPU sees it\0RAM only\0")) { memRam = src == 1; persist(); }
  ImGui::SameLine(0, ui::s(6));
  ImGui::SetNextItemWidth(ui::s(190));
  if (ImGui::Combo("##memcs", &charset, "Screen codes\0Screen codes, lower case\0PETSCII\0")) persist();
  // the character pictures of the 16 x 16 bytes
  memPix.assign(128 * 8 * MEM_ROWS, 0);
  const uint8_t* rom = c64->charRom;
  int glyphBase = charset == 1 ? 0x800 : 0;
  uint32_t ink = th.dark ? 0xFFFFD3D8u : 0xFF7C3446u;   // ABGR
  for (int r = 0; r < MEM_ROWS; r++)
    for (int c = 0; c < 16; c++) {
      int v = peek(memTop + r * 16 + c);
      int sc = charset == 2 ? petsciiToScreen(v) : v;
      int gl = (charset == 2 ? 0x800 : glyphBase) + sc * 8;
      for (int y = 0; y < 8; y++) {
        int bits = rom[(gl + y) & 0x0FFF];
        for (int x = 0; x < 8; x++) if (bits & (0x80 >> x)) memPix[(r * 8 + y) * 128 + c * 8 + x] = ink;
      }
    }
  memTex.update(memPix.data(), 128, 8 * MEM_ROWS, 128 * 4, false, true);
  ImGui::PushStyleColor(ImGuiCol_ChildBg, app::col4(th.bg));
  ImGui::PushFont(app::fontMono, 0);
  float lh = ImGui::GetTextLineHeight() + ui::s(2), cw = ImGui::CalcTextSize("0").x;
  ImGui::BeginChild("##mem", ImVec2(w, lh * MEM_ROWS + ui::s(12)), ImGuiChildFlags_Borders, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  if (ImGui::IsWindowHovered() && ImGui::GetIO().MouseWheel != 0) memTop = (memTop + (ImGui::GetIO().MouseWheel < 0 ? 48 : -48)) & 0xFFFF;
  ImVec2 o = ImGui::GetCursorScreenPos();
  float hexX = o.x + cw * 6, cellW = cw * 3, charX = hexX + cellW * 16 + cw;
  float gh = std::clamp((w - (charX - o.x) - ui::s(14)) / 16, ui::s(5), lh - ui::s(2)), gw = gh;   // glyph size
  for (int r = 0; r < MEM_ROWS; r++) {
    int ra = (memTop + r * 16) & 0xFFFF;
    float y = o.y + r * lh;
    dl->AddText(ImVec2(o.x, y), th.inkSoft, h4(ra).c_str());
    for (int c = 0; c < 16; c++) {
      int ad = (ra + c) & 0xFFFF, v = peek(ad);
      float x = hexX + c * cellW + (c >= 8 ? cw * 0.5f : 0);
      int was = memRam ? (base.ram.empty() ? v : base.ram[ad]) : (base.mem.empty() ? v : base.mem[ad]);
      bool chg = stopped && base.has && was != v;
      if (ad == memSel) dl->AddRectFilled(ImVec2(x - ui::s(2), y), ImVec2(x + cw * 2 + ui::s(2), y + lh), ui::alpha(th.accent, focus == F_MEM ? 0.45f : 0.25f), ui::s(2));
      dl->AddText(ImVec2(x, y + ui::s(1)), chg ? th.warn : th.ink, h2(v).c_str());
    }
    app::addImage(dl, memTex, ImVec2(charX, y + ui::s(1)), ImVec2(charX + gw * 16, y + ui::s(1) + gh), ImVec2(0, (float)r / MEM_ROWS), ImVec2(1, (float)(r + 1) / MEM_ROWS));
  }
  ImGui::InvisibleButton("##memhit", ImVec2(charX - o.x, lh * MEM_ROWS));
  if (ImGui::IsItemClicked()) {
    ImVec2 m = ImGui::GetMousePos();
    int r = (int)((m.y - o.y) / lh), c = (int)((m.x - hexX + cw * 0.5f) / cellW);
    if (m.x >= hexX + cellW * 8) c = (int)((m.x - hexX - cw * 0.5f + cw * 0.5f) / cellW);
    if (r >= 0 && r < MEM_ROWS && c >= 0 && c < 16 && m.x >= hexX - cw * 0.5f) { memSel = (memTop + r * 16 + c) & 0xFFFF; nib = -1; focus = F_MEM; }
  }
  ImGui::EndChild();
  ImGui::PopFont();
  ImGui::PopStyleColor();
  if (focus == F_MEM) {
    ImGuiIO& io = ImGui::GetIO();
    auto pressed = [](ImGuiKey k) { return ImGui::IsKeyPressed(k); };
    if (pressed(ImGuiKey_PageDown)) memTop = (memTop + 256) & 0xFFFF;
    else if (pressed(ImGuiKey_PageUp)) memTop = (memTop - 256) & 0xFFFF;
    else if (memSel >= 0) {
      if (pressed(ImGuiKey_RightArrow)) selectMem((memSel + 1) & 0xFFFF);
      else if (pressed(ImGuiKey_LeftArrow)) selectMem((memSel - 1) & 0xFFFF);
      else if (pressed(ImGuiKey_DownArrow)) selectMem((memSel + 16) & 0xFFFF);
      else if (pressed(ImGuiKey_UpArrow)) selectMem((memSel - 16) & 0xFFFF);
      for (ImWchar ch : io.InputQueueCharacters) {
        int d = ch >= '0' && ch <= '9' ? ch - '0' : ch >= 'a' && ch <= 'f' ? ch - 'a' + 10 : ch >= 'A' && ch <= 'F' ? ch - 'A' + 10 : -1;
        if (d < 0) continue;
        int curv = peek(memSel);
        if (nib < 0) { poke(memSel, (d << 4) | (curv & 0x0F)); nib = d; }
        else { poke(memSel, (nib << 4) | d); nib = -1; selectMem((memSel + 1) & 0xFFFF); }
      }
      io.InputQueueCharacters.resize(0);
    }
  }
  ImGui::TextColored(app::col4(th.inkSoft), "Click a byte and type to change it. Changed since the last run: highlighted.");
}

std::vector<std::pair<S, S>> Debugger::ioLines() const {
  std::vector<std::pair<S, S>> L;
  auto R = [this](int r) { return c64->peek(0xD000 + r); };
  auto& v = c64->vic;
  int d011 = R(0x11), d016 = R(0x16), d018 = R(0x18), bank = c64->vicBank;
  int ecm = d011 & 0x40, bmm = d011 & 0x20, mcm = d016 & 0x10;
  S mode = S(ecm ? "extended colour " : "") + (bmm ? "bitmap" : "text") + (mcm ? ", multicolour" : "");
  int screen = bank + ((d018 >> 4) << 10), charAt = bank + ((d018 & 0x0E) << 10), bitmap = bank + ((d018 & 0x08) << 10);
  auto sw = [](int c) { c &= 15; return std::to_string(c) + " " + COLOURS[c]; };
  L.push_back({ "#", "VIC-II" });
  L.push_back({ "Raster", "line " + std::to_string(v.raster) + ", cycle " + std::to_string(v.cyc) + " \xC2\xB7 IRQ at line " + std::to_string(v.rasterIrqLine) });
  L.push_back({ "Mode", mode + ((d011 & 0x10) ? "" : " \xC2\xB7 screen off") + " \xC2\xB7 " + ((d011 & 8) ? "25" : "24") + " rows, " + ((d016 & 8) ? "40" : "38") + " columns" });
  L.push_back({ "Scroll", "X " + std::to_string(d016 & 7) + ", Y " + std::to_string(d011 & 7) });
  L.push_back({ "Memory", "bank $" + h4(bank) + " \xC2\xB7 screen $" + h4(screen) + " \xC2\xB7 " +
                          (bmm ? "bitmap $" + h4(bitmap) : "characters $" + h4(charAt) + (c64->vicCharRom && (charAt & 0x3000) == 0x1000 ? " (ROM)" : "")) });
  L.push_back({ "IRQ", "flags $" + h2(R(0x19)) + " \xC2\xB7 mask $" + h2(R(0x1A)) });
  L.push_back({ "Border", sw(R(0x20)) });
  L.push_back({ "Background", sw(R(0x21)) });
  int en = R(0x15); bool anyS = false;
  for (int n = 0; n < 8; n++) {
    if (!(en & (1 << n))) continue;
    anyS = true;
    int x = R(n * 2) | (((R(0x10) >> n) & 1) << 8), y = R(n * 2 + 1), ptr = c64->ram[(screen + 0x3F8 + n) & 0xFFFF];
    L.push_back({ "Sprite " + std::to_string(n), "X " + std::to_string(x) + ", Y " + std::to_string(y) + " \xC2\xB7 data $" + h4(bank + ptr * 64) + " \xC2\xB7 " + sw(R(0x27 + n)) });
  }
  if (!anyS) L.push_back({ "Sprites", "none on" });
  const CIA6526* cias[2] = { &c64->cia1, &c64->cia2 };
  for (int k = 0; k < 2; k++) {
    auto& c = *cias[k];
    L.push_back({ "#", S("CIA ") + (k ? "2 ($DD00)" : "1 ($DC00)") });
    L.push_back({ "Timer A", "$" + h4(c.s.ta) + " / latch $" + h4(c.s.latchA) + " \xC2\xB7 " + ((c.s.cra & 1) ? ((c.s.cra & 8) ? "one-shot" : "running") : "stopped") });
    L.push_back({ "Timer B", "$" + h4(c.s.tb) + " / latch $" + h4(c.s.latchB) + " \xC2\xB7 " + ((c.s.crb & 1) ? ((c.s.crb & 8) ? "one-shot" : "running") : "stopped") });
    L.push_back({ "Interrupts", "flags $" + h2(c.s.icr) + " \xC2\xB7 mask $" + h2(c.s.mask) + (c.s.irqOut ? " \xC2\xB7 active" : "") });
    CIA6526& cc = const_cast<CIA6526&>(c);
    L.push_back({ "Ports", "A $" + h2(cc.peek(0)) + " (DDR $" + h2(c.s.ddra) + ") \xC2\xB7 B $" + h2(cc.peek(1)) + " (DDR $" + h2(c.s.ddrb) + ")" });
  }
  auto& sd = c64->sid;
  const uint8_t* sr = sd.regs;
  L.push_back({ "#", "SID ($D400)" });
  for (int k = 0; k < 3; k++) {
    int o = k * 7, ctl = sr[o + 4], f = sr[o] | (sr[o + 1] << 8);
    S wave;
    static const char* WN[4] = { "tri", "saw", "pulse", "noise" };
    for (int i = 0; i < 4; i++) if (ctl & (0x10 << i)) wave += (wave.empty() ? "" : "+") + S(WN[i]);
    if (wave.empty()) wave = "\xE2\x80\x93";
    L.push_back({ "Voice " + std::to_string(k + 1), "freq $" + h4(f) + " \xC2\xB7 " + wave + (ctl & 1 ? " \xC2\xB7 gate" : "") + " \xC2\xB7 pulse $" + h4((sr[o + 2] | (sr[o + 3] << 8)) & 0xFFF) +
                                                    " \xC2\xB7 ADSR " + h2(sr[o + 5]) + " " + h2(sr[o + 6]) + " \xC2\xB7 env " + std::to_string(sd.v[k].env) });
  }
  S vs;
  if (sr[23] & 7) { for (int b = 2; b >= 0; b--) vs += (sr[23] >> b) & 1 ? '1' : '0'; } else vs = "none";
  L.push_back({ "Filter", "cutoff $" + h4((sr[21] & 7) | (sr[22] << 3)) + " \xC2\xB7 resonance " + std::to_string(sr[23] >> 4) + " \xC2\xB7 voices " + vs });
  S ft;
  static const char* FN[3] = { "low", "band", "high" };
  for (int i = 0; i < 3; i++) if (sr[24] & (0x10 << i)) ft += (ft.empty() ? "" : "+") + S(FN[i]);
  L.push_back({ "Volume", std::to_string(sr[24] & 15) + " \xC2\xB7 " + (ft.empty() ? S("no filter") : ft) });
  return L;
}

void Debugger::drawIo(float w) {
  const auto& th = app::theme();
  for (auto& l : ioLines()) {
    if (l.first == "#") { ImGui::Dummy(ImVec2(0, ui::s(2))); ImGui::PushFont(app::fontBold, 0); ImGui::TextUnformatted(l.second.c_str()); ImGui::PopFont(); continue; }
    ImGui::TextColored(app::col4(th.inkSoft), "%s", l.first.c_str());
    ImGui::SameLine(ui::s(96));
    ImGui::TextUnformatted(l.second.c_str());
  }
  (void)w;
}

void Debugger::drawHist(float w) {
  const auto& th = app::theme();
  C64::Debug& d = D();
  int n = std::min(d.histCount, HIST_ROWS);
  ImGui::PushFont(app::fontMono, 0);
  ImGui::TextColored(app::col4(th.inkSoft), "PC    Instruction      A  X  Y  SP NV-BDIZC  Line Cycles");
  auto pk = [this](int x) { return peekCpu(x); };
  for (int i = 0; i < n; i++) {
    int k = (d.histPos - 1 - i + C64::Debug::HIST) % C64::Debug::HIST;
    auto& h = d.hist[k];
    int64_t cyc = i < d.histCount - 1 ? d.hist[(k + 1) % C64::Debug::HIST].clk - h.clk : 0;
    if (i == 0) cyc = c64->clk - h.clk;
    S text = h.kind ? S(h.kind == 2 ? "NMI" : "IRQ") : dis::disassemble(pk, h.pc).text;
    ImGui::PushID(i);
    if (ui::link(h4(h.pc).c_str())) { disTop = h.pc; sel = h.pc; follow = false; }
    ImGui::PopID();
    ImGui::SameLine(0, ui::s(10));
    S rest = padEnd(text, 16) + " " + h2(h.a) + " " + h2(h.x) + " " + h2(h.y) + " " + h2(h.s) + " " + flagStr(h.p) + " " + padStart(std::to_string(h.line), 5) + " " + padStart(std::to_string(cyc), 6);
    if (h.kind) ImGui::TextColored(app::col4(th.warn), "%s", rest.c_str()); else ImGui::TextUnformatted(rest.c_str());
  }
  if (!n) { ImGui::PopFont(); ui::note("The history fills while the debugger is open: the last 4096 instructions, newest first."); return; }
  ImGui::PopFont();
  (void)w;
}

void Debugger::drawConsole(float w, float h) {
  const auto& th = app::theme();
  float ih = ImGui::GetFrameHeight() + ui::s(8);
  ImGui::PushStyleColor(ImGuiCol_ChildBg, app::col4(th.bg));
  ImGui::BeginChild("##con", ImVec2(w, h - ih), ImGuiChildFlags_Borders, 0);
  ImGui::PushFont(app::fontMono, 0);
  ImGuiListClipper clip;
  clip.Begin((int)out.size());
  while (clip.Step())
    for (int i = clip.DisplayStart; i < clip.DisplayEnd; i++) {
      auto& l = out[i];
      ImU32 c = l.cls == 1 ? th.brand : l.cls == 2 ? th.ok : l.cls == 3 ? th.bad : th.ink;
      ImGui::PushStyleColor(ImGuiCol_Text, app::col4(c));
      ImGui::TextUnformatted(l.text.c_str());
      ImGui::PopStyleColor();
    }
  if (conScroll) { ImGui::SetScrollHereY(1.0f); conScroll = false; }
  ImGui::PopFont();
  ImGui::EndChild();
  ImGui::PopStyleColor();
  ImGui::AlignTextToFramePadding();
  ImGui::PushFont(app::fontMono, 0);
  S prompt = asmAt >= 0 ? "A " + h4(asmAt) : ">";
  ImGui::TextUnformatted(prompt.c_str());
  ImGui::SameLine();
  ImGui::SetNextItemWidth(-1);
  if (conFocus) { ImGui::SetKeyboardFocusHere(); conFocus = false; }
  struct CB {
    static int fn(ImGuiInputTextCallbackData* d) {
      Debugger* self = (Debugger*)d->UserData;
      if (d->EventFlag == ImGuiInputTextFlags_CallbackHistory) {
        if (d->EventKey == ImGuiKey_UpArrow && self->hpos > 0) { self->hpos--; d->DeleteChars(0, d->BufTextLen); d->InsertChars(0, self->history[self->hpos].c_str()); }
        else if (d->EventKey == ImGuiKey_DownArrow) {
          self->hpos = std::min((int)self->history.size(), self->hpos + 1);
          d->DeleteChars(0, d->BufTextLen);
          if (self->hpos < (int)self->history.size()) d->InsertChars(0, self->history[self->hpos].c_str());
        }
      }
      return 0;
    }
  };
  if (ImGui::InputText("##conin", &input, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CallbackHistory, CB::fn, this)) {
    S line = input;
    input.clear();
    if (!trim(line).empty()) { history.push_back(line); if (history.size() > 100) history.erase(history.begin()); }
    hpos = (int)history.size();
    run(line);
    conFocus = true;
  }
  if (ImGui::IsItemActive() && ImGui::IsKeyPressed(ImGuiKey_Escape) && asmAt >= 0) asmAt = -1;
  ImGui::PopFont();
}

// ---------------------------------------------------------------- monitor console
void Debugger::conPrint(const S& t, int cls) {
  out.push_back({ t, cls });
  if (out.size() > 600) out.erase(out.begin(), out.begin() + (out.size() - 600));
  conScroll = true;
}
bool Debugger::needStop() { if (!stopped) { conPrint("Stop the C64 first (Break or the command z).", 3); return false; } return true; }

void Debugger::run(const S& line) {
  S raw = trim(line);
  if (asmAt >= 0) {
    if (raw.empty()) { asmAt = -1; return; }
    conPrint("A " + h4(asmAt) + "  " + raw, 1);
    std::vector<int> bytes; S err;
    if (!dis::assemble(asmAt, raw, bytes, err)) { conPrint(err, 3); return; }
    for (size_t i = 0; i < bytes.size(); i++) poke(asmAt + (int)i, bytes[i], 0);
    asmAt = (asmAt + (int)bytes.size()) & 0xFFFF;
    return;
  }
  if (raw.empty()) {
    static const std::regex rep("^(z|n|m|d|i)\\b", std::regex::icase);
    if (std::regex_search(lastCmd, rep)) raw = lastCmd.substr(0, lastCmd.find_first_of(" \t"));
    else return;
  }
  conPrint("> " + raw, 1);
  lastCmd = raw;
  size_t sp = raw.find_first_of(" \t");
  S cmd = lower(raw.substr(0, sp)), rest = sp == S::npos ? S() : trim(raw.substr(sp));
  std::vector<std::pair<bool, S>> a;   // (is string, text)
  static const std::regex re("\"([^\"]*)\"|(\\S+)");
  for (auto it = std::sregex_iterator(rest.begin(), rest.end(), re); it != std::sregex_iterator(); ++it) {
    if ((*it)[1].matched) a.push_back({ true, (*it)[1] }); else a.push_back({ false, (*it)[2] });
  }
  if (cmd[0] == '>' && cmd.size() > 1) { a.insert(a.begin(), { false, cmd.substr(1) }); cmd = ">"; }
  command(cmd, a, rest);
}

static bool numArg(const std::vector<std::pair<bool, S>>& a, size_t i, int& out, int def, bool hasDef) {
  if (i >= a.size()) { if (!hasDef) return false; out = def; return true; }
  if (a[i].first) return false;
  dis::Num n;
  if (!dis::parseNum(a[i].second, n)) return false;
  out = n.v; return true;
}

void Debugger::command(S cmd, std::vector<std::pair<bool, S>> a, const S& rest) {
  auto& p = c64->cpu;
  auto bad = [this](const S& m) { conPrint(m, 3); };
  int from, to;
  if (cmd == "help" || cmd == "?") { for (auto* l : HELP) conPrint(l); return; }
  if (cmd == "cls") { out.clear(); return; }
  if (cmd == "r") {
    if (!a.empty()) {
      if (!needStop()) return;
      static const std::regex kv("^(a|x|y|sp|pc)=(.+)$", std::regex::icase);
      for (auto& x : a) {
        std::smatch m;
        if (x.first || !std::regex_match(x.second, m, kv)) return bad("Write registers like A=01 or PC=C000.");
        dis::Num n;
        S key = lower(m[1]);
        if (!dis::parseNum(m[2], n) || n.v > (key == "pc" ? 0xFFFF : 0xFF)) return bad("Value out of range: " + S(m[2]));
        if (key == "a") p.a = n.v; else if (key == "x") p.x = n.v; else if (key == "y") p.y = n.v; else if (key == "sp") p.s = n.v; else p.pc = n.v;
      }
      if (follow) showPc();
    }
    conPrint("PC   A  X  Y  SP NV-BDIZC  line cycle");
    conPrint(h4(p.pc) + " " + h2(p.a) + " " + h2(p.x) + " " + h2(p.y) + " " + h2(p.s) + " " + flagStr(p.getP(false)) + "  " +
             padStart(std::to_string(c64->vic.raster), 4) + " " + padStart(std::to_string(c64->vic.cyc), 5));
    return;
  }
  if (cmd == "m" || cmd == "i") {
    if (!numArg(a, 0, from, nextM >= 0 ? nextM : memTop, true)) return bad("Usage: " + cmd + " [from [to]]");
    if (!numArg(a, 1, to, (from + (cmd == "m" ? 0x7F : 0xFF)) & 0xFFFF, true)) return bad("Usage: " + cmd + " [from [to]]");
    int per = cmd == "m" ? 16 : 32, at = from;
    for (int guard = 0; guard < 256; guard++) {
      S hexs, txt;
      for (int j = 0; j < per; j++) {
        int v = peek((at + j) & 0xFFFF);
        if (cmd == "m") { hexs += h2(v) + (j == 7 ? "  " : " "); txt += screenToText(v); }
        else txt += screenToText(petsciiToScreen(v));
      }
      conPrint(">" + h4(at) + "  " + (cmd == "m" ? hexs + " " : S()) + txt);
      at = (at + per) & 0xFFFF;
      if (((to - from) & 0xFFFF) < ((at - from) & 0xFFFF) || at == from) break;
    }
    nextM = at;
    if (!a.empty()) { memTop = from & 0xFFF0; }
    return;
  }
  if (cmd == "d") {
    if (!numArg(a, 0, from, nextD >= 0 ? nextD : p.pc, true)) return bad("Usage: d [from [to]]");
    to = -1;
    if (a.size() > 1 && !numArg(a, 1, to, 0, false)) to = -1;
    int addr = from;
    auto pk = [this](int x) { return peekCpu(x); };
    for (int i = 0; i < (to >= 0 ? 4096 : 20); i++) {
      dis::Line d = dis::disassemble(pk, addr);
      S bytes;
      for (size_t k = 0; k < d.bytes.size(); k++) bytes += (k ? " " : "") + h2(d.bytes[k]);
      conPrint(S(addr == p.pc ? "*" : " ") + h4(addr) + "  " + padEnd(bytes, 9) + " " + (d.doc ? " " : "*") + padEnd(d.text, 14) + (d.label.empty() ? S() : "; " + d.label));
      int nextA = (addr + d.len) & 0xFFFF;
      if (to >= 0 && ((to - from) & 0xFFFF) < ((nextA - from) & 0xFFFF)) { addr = nextA; break; }
      addr = nextA;
    }
    nextD = addr;
    return;
  }
  if (cmd == "a") {
    if (!numArg(a, 0, from, 0, false)) return bad("Usage: a addr [instruction]");
    S instr = rest.substr(std::min(rest.size(), rest.find_first_of(" \t") == S::npos ? rest.size() : rest.find_first_of(" \t")));
    instr = trim(instr);
    if (instr.empty()) { asmAt = from; conPrint("Assembling at $" + h4(from) + ". An empty line ends.", 2); return; }
    std::vector<int> bytes; S err;
    if (!dis::assemble(from, instr, bytes, err)) return bad(err);
    S bs;
    for (size_t k = 0; k < bytes.size(); k++) { poke(from + (int)k, bytes[k], 0); bs += (k ? " " : "") + h2(bytes[k]); }
    conPrint(h4(from) + "  " + bs);
    asmAt = (from + (int)bytes.size()) & 0xFFFF;
    return;
  }
  if (cmd == ">") {
    if (!numArg(a, 0, from, 0, false) || a.size() < 2) return bad("Usage: > addr bytes\xE2\x80\xA6");
    std::vector<int> bytes;
    if (!byteList({ a.begin() + 1, a.end() }, bytes)) return;
    for (size_t k = 0; k < bytes.size(); k++) poke(from + (int)k, bytes[k]);
    return;
  }
  if (cmd == "f") {
    if (!numArg(a, 0, from, 0, false) || !numArg(a, 1, to, 0, false) || a.size() < 3) return bad("Usage: f from to bytes\xE2\x80\xA6");
    std::vector<int> fill;
    if (!byteList({ a.begin() + 2, a.end() }, fill)) return;
    for (int i = 0; i <= ((to - from) & 0xFFFF); i++) poke(from + i, fill[i % fill.size()]);
    conPrint("Filled $" + h4(from) + "\xE2\x80\x93$" + h4(to) + ".");
    return;
  }
  if (cmd == "h") {
    if (!numArg(a, 0, from, 0, false) || !numArg(a, 1, to, 0, false) || a.size() < 3) return bad("Usage: h from to bytes or \"text\"");
    std::vector<int> pat;
    if (!byteList({ a.begin() + 2, a.end() }, pat)) return;
    std::vector<S> found;
    for (int i = 0; i <= ((to - from) & 0xFFFF) && found.size() < 64; i++) {
      size_t j = 0;
      while (j < pat.size() && peek(from + i + (int)j) == pat[j]) j++;
      if (j == pat.size()) found.push_back(h4(from + i));
    }
    S o;
    for (size_t k = 0; k < found.size(); k++) o += (k ? " " : "") + found[k];
    conPrint(found.empty() ? S("Not found.") : o + (found.size() == 64 ? " \xE2\x80\xA6" : ""));
    return;
  }
  if (cmd == "c" || cmd == "t") {
    int dest;
    if (!numArg(a, 0, from, 0, false) || !numArg(a, 1, to, 0, false) || !numArg(a, 2, dest, 0, false)) return bad("Usage: " + cmd + " from to dest");
    if (cmd == "c") {
      std::vector<S> diff;
      for (int i = 0; i <= ((to - from) & 0xFFFF) && diff.size() < 64; i++) if (peek(from + i) != peek(dest + i)) diff.push_back(h4(from + i));
      S o;
      for (size_t k = 0; k < diff.size(); k++) o += (k ? " " : "") + diff[k];
      conPrint(diff.empty() ? S("The same.") : "Different: " + o + (diff.size() == 64 ? " \xE2\x80\xA6" : ""));
    } else {
      int len = ((to - from) & 0xFFFF) + 1;
      std::vector<int> copy;
      for (int i = 0; i < len; i++) copy.push_back(peek(from + i));
      for (int k = 0; k < len; k++) poke(dest + k, copy[k]);
      conPrint("Copied " + std::to_string(len) + " bytes to $" + h4(dest) + ".");
    }
    return;
  }
  if (cmd == "g" || cmd == "x") {
    if (!stopped) { conPrint("The C64 is running."); return; }
    if (!a.empty() && cmd == "g") { int v; if (!numArg(a, 0, v, 0, false)) return bad("Usage: g [addr]"); p.pc = v; }
    cont();
    return;
  }
  if (cmd == "z" || cmd == "step") {
    int nz;
    if (!numArg(a, 0, nz, 1, true) || nz < 1) return bad("Usage: z [count]");
    if (!stopped) { breakNow(); conPrint("Stopping\xE2\x80\xA6", 2); return; }
    step(std::min(nz, 100000));
    echoPc();
    return;
  }
  if (cmd == "n" || cmd == "next") {
    if (!needStop()) return;
    int nn;
    if (!numArg(a, 0, nn, 1, true)) nn = 1;
    for (int i = 0; i < nn && stopped; i++) stepOver();
    if (stopped) echoPc();
    return;
  }
  if (cmd == "ret") { if (!needStop()) return; stepOut(); if (stopped) echoPc(); return; }
  if (cmd == "break" || cmd == "bk") {
    if (a.empty()) { listBps(); return; }
    int lo, hi;
    if (!parseRange(rest, lo, hi)) return bad("Usage: break addr or break from-to");
    Bp& b = addBp("exec", lo, hi);
    conPrint("Breakpoint #" + std::to_string(b.id) + ": " + bpText(b));
    return;
  }
  if (cmd == "watch" || cmd == "w") {
    S kind = "access";
    std::vector<std::pair<bool, S>> list = a;
    static const std::regex kre("^(load|store|read|write)$", std::regex::icase);
    if (!list.empty() && std::regex_match(list[0].second, kre)) {
      S k = lower(list[0].second);
      kind = k == "load" || k == "read" ? "load" : "store";
      list.erase(list.begin());
    }
    S joined;
    for (size_t i = 0; i < list.size(); i++) joined += (i ? " " : "") + list[i].second;
    int lo, hi;
    if (!parseRange(joined, lo, hi)) return bad("Usage: watch [load|store] addr or range");
    Bp& b = addBp(kind, lo, hi);
    conPrint("Watchpoint #" + std::to_string(b.id) + ": " + bpText(b));
    return;
  }
  if (cmd == "raster") {
    int lo, hi;
    if (!parseRange(decimalPlus(rest), lo, hi) || hi > 311) return bad("Usage: raster line (0\xE2\x80\x93" "311, decimal)");
    Bp& b = addBp("raster", lo, hi);
    conPrint("Breakpoint #" + std::to_string(b.id) + ": " + bpText(b));
    return;
  }
  if (cmd == "del" || cmd == "delete") {
    if (a.empty()) { bps.clear(); conPrint("All breakpoints deleted."); }
    else {
      dis::Num n; int id = dis::parseNum("+" + a[0].second, n) ? n.v : -1;
      bps.erase(std::remove_if(bps.begin(), bps.end(), [id](const Bp& b) { return b.id == id; }), bps.end());
      conPrint("Deleted #" + std::to_string(id) + ".");
    }
    applyBps();
    return;
  }
  if (cmd == "enable" || cmd == "disable") {
    dis::Num n; int id = !a.empty() && dis::parseNum("+" + a[0].second, n) ? n.v : -1;
    auto it = std::find_if(bps.begin(), bps.end(), [id](const Bp& b) { return b.id == id; });
    if (it == bps.end()) return bad("No breakpoint #" + (a.empty() ? S() : a[0].second) + ".");
    it->on = cmd == "enable"; applyBps();
    conPrint(S(it->on ? "Enabled" : "Disabled") + " #" + std::to_string(id) + ".");
    return;
  }
  if (cmd == "bank") {
    S b = a.empty() ? S() : lower(a[0].second);
    if (b != "cpu" && b != "ram") { conPrint(S("Memory view: ") + (memRam ? "RAM only" : "as the CPU sees it") + ". Use bank cpu or bank ram."); return; }
    memRam = b == "ram"; persist();
    conPrint(S("Memory view: ") + (memRam ? "RAM only." : "as the CPU sees it."));
    return;
  }
  if (cmd == "io") {
    for (auto& l : ioLines()) conPrint(l.first == "#" ? "\xE2\x80\x94 " + l.second + " \xE2\x80\x94" : padEnd(l.first, 12) + l.second);
    return;
  }
  if (cmd == "history" || cmd == "hist") {
    C64::Debug& d = D();
    dis::Num n; int nh = dis::parseNum("+" + (a.empty() ? S("20") : a[0].second), n) ? n.v : 20;
    nh = std::min(nh, d.histCount);
    auto pk = [this](int x) { return peekCpu(x); };
    for (int i = nh - 1; i >= 0; i--) {
      int k = (d.histPos - 1 - i + C64::Debug::HIST) % C64::Debug::HIST;
      auto& h = d.hist[k];
      S dt = h.kind ? S("-- ") + (h.kind == 2 ? "NMI" : "IRQ") + " --" : dis::disassemble(pk, h.pc).text;
      conPrint(h4(h.pc) + "  " + padEnd(dt, 14) + " A:" + h2(h.a) + " X:" + h2(h.x) + " Y:" + h2(h.y) + " SP:" + h2(h.s) + " line " + std::to_string(h.line));
    }
    if (!nh) conPrint("No history yet.");
    return;
  }
  if (cmd == "save" || cmd == "s") {
    if (a.empty() || !a[0].first) return bad("Usage: save \"name\" from to");
    if (!numArg(a, 1, from, 0, false) || !numArg(a, 2, to, 0, false) || to < from) return bad("Usage: save \"name\" from to");
    std::vector<uint8_t> o((size_t)(to - from + 3));
    o[0] = from & 0xFF; o[1] = from >> 8;
    for (int i = from; i <= to; i++) o[i - from + 2] = (uint8_t)peek(i);
    if (host.save) host.save((a[0].second.empty() ? S("memory") : a[0].second) + ".prg", o);
    conPrint("Saved $" + h4(from) + "\xE2\x80\x93$" + h4(to) + " (" + std::to_string(to - from + 1) + " bytes).");
    return;
  }
  if (cmd == "reset") { if (host.reset) host.reset(); conPrint("The C64 was reset."); return; }
  bad("Unknown command " + cmd + ". Type help for the list.");
}

bool Debugger::byteList(const std::vector<std::pair<bool, S>>& l, std::vector<int>& o) {
  for (auto& x : l) {
    if (x.first) { for (char ch : x.second) o.push_back(toupper((unsigned char)ch) & 0xFF); continue; }
    dis::Num n;
    if (!dis::parseNum(x.second, n) || n.v > 0xFF) { conPrint("Not a byte: " + x.second, 3); return false; }
    o.push_back(n.v);
  }
  return true;
}
void Debugger::listBps() {
  if (bps.empty()) { conPrint("No breakpoints."); return; }
  for (auto& b : bps) conPrint("#" + std::to_string(b.id) + "  " + bpText(b) + (b.on ? "" : "  (off)") + (b.hits ? "  " + std::to_string(b.hits) + " hits" : ""));
}
void Debugger::echoPc() {
  auto& p = c64->cpu;
  auto pk = [this](int x) { return peekCpu(x); };
  dis::Line d = dis::disassemble(pk, p.pc);
  conPrint("." + h4(p.pc) + "  " + padEnd(d.text, 14) + " A:" + h2(p.a) + " X:" + h2(p.x) + " Y:" + h2(p.y) + " SP:" + h2(p.s) + " " + flagStr(p.getP(false)) + " line " + std::to_string(c64->vic.raster));
}
