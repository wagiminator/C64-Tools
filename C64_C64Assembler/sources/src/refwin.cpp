#include "refwin.h"
#include "app.h"
#include "asm.h"
#include "codeedit.h"
#include "refdata.h"
#include "ui.h"
#include "imgui_stdlib.h"
#include <algorithm>
#include <cstring>
#include <map>
#include <vector>
#include <cstdio>
#include <cstdlib>

using S = std::string;

static S lower(S s) { for (auto& c : s) if (c >= 'A' && c <= 'Z') c = (char)(c + 32); return s; }
static S upperS(S s) { for (auto& c : s) if (c >= 'a' && c <= 'z') c = (char)(c - 32); return s; }
static S h2(int v) { char b[8]; snprintf(b, sizeof b, "%02X", v & 0xFF); return b; }
static S h4(int v) { char b[8]; snprintf(b, sizeof b, "%04X", v & 0xFFFF); return b; }
static S stripTags(const S& s) {
  S o; bool in = false;
  for (char c : s) { if (c == '<') in = true; else if (c == '>') in = false; else if (!in) o += c; }
  return o;
}
static S unescapeHtml(S s) {
  const std::pair<const char*, const char*> E[] = { { "&lt;", "<" }, { "&gt;", ">" }, { "&amp;", "&" }, { "&quot;", "\"" } };
  for (auto& e : E) { size_t p; while ((p = s.find(e.first)) != S::npos) s.replace(p, strlen(e.first), e.second); }
  return s;
}
static S escRich(const S& s) {   // plain text for ui::rich
  S o;
  for (char c : s) { if (c == '<') o += "&lt;"; else if (c == '>') o += "&gt;"; else if (c == '&') o += "&amp;"; else o += c; }
  return o;
}
static S trimS(const S& s) { size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n"); return a == S::npos ? S() : s.substr(a, b - a + 1); }

const char* RefWindow::tabLabel(int t) {
  static const char* L[TABS] = { "Instructions", "Memory", "KERNAL", "I/O registers", "Colours & codes", "Snippets" };
  return L[t];
}
static const char* TAB_KEYS[RefWindow::TABS] = { "ins", "mem", "kernal", "io", "codes", "snip" };

void RefWindow::init() {
  S t = app::store::get("ref.tab", "ins");
  for (int i = 0; i < TABS; i++) if (t == TAB_KEYS[i]) tab = i;
}
void RefWindow::show(int t) {
  if (t != tab) scrollTop = true;
  tab = t;
  if (!open) place = true;
  open = true;
  note.clear();
  app::store::set("ref.tab", TAB_KEYS[t]);
}

S RefWindow::defineLine(const S& name, int addr, const S& desc) {
  S l = name + " ";
  while (l.size() < 8) l += " ";
  l += "= $" + lower(addr < 256 ? h2(addr) : h4(addr));
  // the column counts characters (UTF-8 bytes of the name are ASCII)
  while (l.size() < 32) l += " ";
  S d = desc;
  if (!d.empty() && d[0] >= 'A' && d[0] <= 'Z') d[0] = (char)(d[0] + 32);
  return l + "; " + d;
}

void RefWindow::insertNamed(const S& name) {
  for (const ref::Named* n = ref::NAMED; n->name; n++)
    if (upperS(name) == n->name) {
      if (!insert) return;
      S r = insert(name, n->addr, n->desc);
      note = !r.empty() ? r : name + " = $" + lower(h4(n->addr)) + " is in the code now.";
      return;
    }
}

// ---------------------------------------------------------------- filter
static S curQ;
bool RefWindow::match(const S& dataq) {
  bool on = curQ.empty() || dataq.find(curQ) != S::npos || (curQ[0] == '$' && dataq.find(curQ.substr(1)) != S::npos);
  if (on) hits++;
  return on;
}
static bool anyMatch(const std::vector<S>& qs) {
  if (curQ.empty()) return true;
  for (auto& d : qs) if (d.find(curQ) != S::npos || (curQ[0] == '$' && d.find(curQ.substr(1)) != S::npos)) return true;
  return false;
}
static void heading(const char* t) {
  ImGui::Dummy(ImVec2(0, ui::s(6)));
  ImGui::PushFont(app::fontBold, 0);
  ImGui::PushStyleColor(ImGuiCol_Text, app::col4(app::theme().brand));
  ImGui::TextUnformatted(t);
  ImGui::PopStyleColor();
  ImGui::PopFont();
  ImGui::Dummy(ImVec2(0, ui::s(1)));
}
static void para(const S& rich) { ui::note(rich); ImGui::Dummy(ImVec2(0, ui::s(2))); }
static void lead(const S& rich) { if (curQ.empty()) { ui::rich(rich); ImGui::Dummy(ImVec2(0, ui::s(4))); } }
static void mono(const S& t, ImU32 col = 0) {
  ImGui::PushFont(app::fontMono, 0);
  if (col) ImGui::PushStyleColor(ImGuiCol_Text, app::col4(col));
  ImGui::TextUnformatted(t.c_str());
  if (col) ImGui::PopStyleColor();
  ImGui::PopFont();
}
static void markRow(bool on) {
  if (!on) return;
  ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, app::theme().dark ? IM_COL32(120, 90, 0, 140) : IM_COL32(255, 230, 140, 255));
}
static bool beginRefTable(const char* id, int cols) {
  return ImGui::BeginTable(id, cols, ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_PadOuterX);
}
static void headerRow(const std::vector<const char*>& h) {
  ImGui::TableNextRow(ImGuiTableRowFlags_Headers);
  for (size_t i = 0; i < h.size(); i++) { ImGui::TableSetColumnIndex((int)i); ImGui::PushFont(app::fontBold, 0); ImGui::TextUnformatted(h[i]); ImGui::PopFont(); }
}
static S rowQ(const ref::Row& r) {
  S ad = "$" + h4(r.addr) + (r.end ? "–$" + h4(r.end) : S());
  S q = ad + " " + h4(r.addr) + " " + std::to_string(r.addr) + " " + r.name + " " + stripTags(r.desc);
  if (r.bits) for (int i = 0; i < r.nbits; i++) q += S(i ? " " : " ") + r.bits[i].meaning;
  return lower(q);
}

// address tables: address, name, description (with bits), insert button
static RefWindow* self = nullptr;
static void addrTable(RefWindow& w, const char* id, const ref::Row* rows, const S& hit, bool& scrollHit, const std::function<bool(const S&)>& match,
                      const std::function<void(const S&)>& put) {
  if (!beginRefTable(id, 4)) return;
  ImGui::TableSetupColumn("a", ImGuiTableColumnFlags_WidthFixed, ui::s(108));
  ImGui::TableSetupColumn("n", ImGuiTableColumnFlags_WidthFixed, ui::s(78));
  ImGui::TableSetupColumn("d", ImGuiTableColumnFlags_WidthStretch);
  ImGui::TableSetupColumn("p", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFrameHeight());
  for (int i = 0; rows[i].desc; i++) {
    const ref::Row& r = rows[i];
    if (!match(rowQ(r))) continue;
    ImGui::TableNextRow();
    S key = "row:" + std::to_string(r.addr) + ":" + r.name;
    markRow(hit == key);
    if (hit == key && scrollHit) { ImGui::SetScrollHereY(0.35f); scrollHit = false; }
    ImGui::TableSetColumnIndex(0);
    mono("$" + h4(r.addr) + (r.end ? "–$" + h4(r.end) : S()), app::theme().inkSoft);
    ImGui::TableSetColumnIndex(1);
    if (*r.name) mono(r.name, app::theme().brand);
    ImGui::TableSetColumnIndex(2);
    ui::rich(r.desc);
    if (r.bits) {
      for (int k = 0; k < r.nbits; k++) {
        ImGui::PushFont(app::fontMono, 0);
        ImGui::TextDisabled("%-4s", r.bits[k].bits);
        ImGui::PopFont();
        ImGui::SameLine(ui::s(44));
        ui::rich(r.bits[k].meaning);
      }
    }
    ImGui::TableSetColumnIndex(3);
    bool ins = !r.noInsert && *r.name && !strchr(r.name, ' ') && !strstr(r.name, "–");
    if (ins) {
      ImGui::PushID(i);
      if (ImGui::SmallButton("+")) put(r.name);
      if (ImGui::IsItemHovered()) { S t = S("Insert ") + r.name + " = $" + lower(h4(r.addr)) + " into the code"; ui::tooltip(t.c_str()); }
      ImGui::PopID();
    }
  }
  ImGui::EndTable();
  (void)w;
}

// ---------------------------------------------------------------- instructions
static S cyclesText(const S& mn, int m, int op) {
  int c = ref::CYC[op];
  if (m == asm6502::REL) return std::to_string(c) + " <soft>+1 taken, +2 to another page</soft>";
  bool reads = false;
  for (const char** r = ref::READS; *r; r++) if (mn == *r) reads = true;
  if (reads && (m == asm6502::ABSX || m == asm6502::ABSY || m == asm6502::INDY)) return std::to_string(c) + " <soft>+1 page</soft>";
  return std::to_string(c);
}
static void flagCells(const char* f) {
  const auto& th = app::theme();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  ImGui::PushFont(app::fontMono, app::fontSize * 0.85f);
  float cw = ImGui::CalcTextSize("M").x + ui::s(4), h = ImGui::GetTextLineHeight() + ui::s(2);
  ImVec2 a = ImGui::GetCursorScreenPos();
  const char* F = "NVDIZC";
  for (int i = 0; i < 6; i++) {
    bool on = strchr(f, F[i]) != nullptr;
    ImVec2 p(a.x + i * (cw + 1), a.y);
    dl->AddRectFilled(p, ImVec2(p.x + cw, p.y + h), on ? th.accent : th.surface2, ui::s(2));
    char t[2] = { F[i], 0 };
    dl->AddText(ImVec2(p.x + ui::s(2), p.y + ui::s(1)), on ? IM_COL32(255, 255, 255, 255) : th.inkSoft, t);
  }
  ImGui::Dummy(ImVec2(6 * (cw + 1), h));
  ImGui::PopFont();
}
static void insEntry(RefWindow& w, const ref::Ins& e, bool ill, std::set<S>& expanded, const S& hit, bool& scrollHit, const std::function<bool(const S&)>& match) {
  S mn = e.mn;
  if (!match(lower(mn + " " + e.name + " " + e.op))) return;
  if (!curQ.empty() && curQ == mn) expanded.insert(mn);
  const auto& th = app::theme();
  bool open = expanded.count(mn) > 0;
  ImGui::PushID(e.mn);
  ImVec2 a = ImGui::GetCursorScreenPos();
  float wdt = ImGui::GetContentRegionAvail().x, h = ImGui::GetTextLineHeight() + ui::s(10);
  bool isHit = hit == "ins:" + mn;
  if (isHit && scrollHit) { ImGui::SetScrollHereY(0.1f); scrollHit = false; }
  if (ImGui::InvisibleButton("##h", ImVec2(wdt, h))) { if (open) expanded.erase(mn); else expanded.insert(mn); open = !open; }
  bool hov = ImGui::IsItemHovered();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  dl->AddRectFilled(a, ImVec2(a.x + wdt, a.y + h), isHit ? (th.dark ? IM_COL32(120, 90, 0, 140) : IM_COL32(255, 230, 140, 255)) : hov ? th.surface2 : th.surface, ui::s(4));
  float ty = a.y + ui::s(5);
  // arrow
  float r = ui::s(4), cx = a.x + ui::s(10), cy = a.y + h / 2;
  if (open) dl->AddTriangleFilled(ImVec2(cx - r, cy - r * 0.5f), ImVec2(cx + r, cy - r * 0.5f), ImVec2(cx, cy + r * 0.7f), th.inkSoft);
  else dl->AddTriangleFilled(ImVec2(cx - r * 0.5f, cy - r), ImVec2(cx + r * 0.7f, cy), ImVec2(cx - r * 0.5f, cy + r), th.inkSoft);
  ImGui::PushFont(app::fontMono, 0);
  S up = upperS(mn);
  dl->AddText(app::fontBold, ImGui::GetFontSize(), ImVec2(a.x + ui::s(22), ty), ill ? th.bad : th.brand, up.c_str());
  ImGui::PopFont();
  dl->AddText(ImVec2(a.x + ui::s(70), ty), th.ink, e.name);
  ImGui::SetCursorScreenPos(ImVec2(a.x + wdt - ui::s(120), a.y + ui::s(4)));
  flagCells(e.flags);
  if (ImGui::IsItemHovered()) ui::tooltip("Flags it changes");
  ImGui::SetCursorScreenPos(ImVec2(a.x, a.y + h + ui::s(2)));
  if (open) {
    ImGui::Indent(ui::s(12));
    if (*e.op) mono(e.op);
    if (*e.desc) ui::rich(e.desc);
    bool illT = false;
    const int* ops = asm6502::opcodes(mn, &illT);
    if (ops && beginRefTable("##modes", 5)) {
      ImGui::TableSetupColumn("s", ImGuiTableColumnFlags_WidthFixed, ui::s(120));
      ImGui::TableSetupColumn("m", ImGuiTableColumnFlags_WidthFixed, ui::s(150));
      ImGui::TableSetupColumn("o", ImGuiTableColumnFlags_WidthFixed, ui::s(58));
      ImGui::TableSetupColumn("b", ImGuiTableColumnFlags_WidthFixed, ui::s(44));
      ImGui::TableSetupColumn("c", ImGuiTableColumnFlags_WidthStretch);
      headerRow({ "Syntax", "Mode", "Opcode", "Bytes", "Cycles" });
      struct M { int m, op; bool undoc; };
      std::vector<M> list;
      for (int m = 0; m < asm6502::MODES; m++) {
        if (ops[m] < 0) continue;
        if (m == asm6502::IMP && ops[asm6502::ACC] >= 0) continue;
        list.push_back({ m, ops[m], false });
      }
      if (mn == "nop") { const int X[5][2] = { { 0x80, asm6502::IMM }, { 0x04, asm6502::ZP }, { 0x14, asm6502::ZPX }, { 0x0C, asm6502::ABS }, { 0x1C, asm6502::ABSX } }; for (auto& x : X) list.push_back({ x[1], x[0], true }); }
      for (auto& x : list) {
        const ref::ModeInfo& mo = ref::MODES[x.m];
        ImGui::TableNextRow();
        if (x.undoc) ImGui::PushStyleVar(ImGuiStyleVar_Alpha, 0.6f);
        ImGui::TableSetColumnIndex(0); mono(trimS(mn + " " + mo.syntax));
        ImGui::TableSetColumnIndex(1); ui::rich(S(mo.name) + (x.undoc ? " <soft>undoc.</soft>" : ""));
        ImGui::TableSetColumnIndex(2); mono("$" + h2(x.op));
        ImGui::TableSetColumnIndex(3); ImGui::Text("%d", mo.bytes);
        ImGui::TableSetColumnIndex(4); ui::rich(cyclesText(mn, x.m, x.op));
        if (x.undoc) ImGui::PopStyleVar();
      }
      ImGui::EndTable();
    }
    ImGui::Unindent(ui::s(12));
    ImGui::Dummy(ImVec2(0, ui::s(4)));
  }
  ImGui::PopID();
  (void)w;
}

void RefWindow::tabInstructions() {
  auto m = [this](const S& q) { return match(q); };
  lead("Click an instruction for its addressing modes, opcodes and cycles. The flags it changes are marked: "
       "<b>N</b> negative (bit 7), <b>V</b> overflow, <b>D</b> decimal, <b>I</b> interrupts blocked, <b>Z</b> zero, <b>C</b> carry.");
  for (int g = 0; ref::GROUPS[g]; g++) {
    std::vector<S> qs;
    for (const ref::Ins* e = ref::INS; e->mn; e++) if (e->group == g) qs.push_back(lower(S(e->mn) + " " + e->name + " " + e->op));
    if (!anyMatch(qs)) continue;
    heading(ref::GROUPS[g]);
    for (const ref::Ins* e = ref::INS; e->mn; e++) if (e->group == g) insEntry(*this, *e, false, expanded, hit, scrollHit, m);
  }
  std::vector<S> mq;
  for (int k = 1; k < 13; k++) mq.push_back(lower(S(ref::MODES[k].name) + " " + ref::MODES[k].syntax));
  if (anyMatch(mq)) {
    heading("Addressing modes");
    if (beginRefTable("##am", 3)) {
      ImGui::TableSetupColumn("s", ImGuiTableColumnFlags_WidthFixed, ui::s(90));
      ImGui::TableSetupColumn("n", ImGuiTableColumnFlags_WidthFixed, ui::s(130));
      ImGui::TableSetupColumn("h", ImGuiTableColumnFlags_WidthStretch);
      for (int k = 1; k < 13; k++) {
        if (!match(mq[k - 1])) continue;
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0); mono(ref::MODES[k].syntax);
        ImGui::TableSetColumnIndex(1); ImGui::TextUnformatted(ref::MODES[k].name);
        ImGui::TableSetColumnIndex(2); ui::rich(ref::MODES[k].help);
      }
      ImGui::EndTable();
    }
  }
  std::vector<S> iq;
  for (const ref::Ins* e = ref::ILL; e->mn; e++) iq.push_back(lower(S(e->mn) + " " + e->name + " " + e->op));
  if (anyMatch(iq)) {
    heading("Undocumented opcodes");
    para("The 6510 also runs these opcodes. The assembler knows them unless the source says <code>.cpu \"6502\"</code>. The unstable ones behave differently from one C64 to another.");
    for (const ref::Ins* e = ref::ILL; e->mn; e++) insEntry(*this, *e, true, expanded, hit, scrollHit, m);
  }
}

static std::vector<S> rowQs(const ref::Row* rows) { std::vector<S> v; for (int i = 0; rows[i].desc; i++) v.push_back(rowQ(rows[i])); return v; }

void RefWindow::tabMemory() {
  auto m = [this](const S& q) { return match(q); };
  auto put = [this](const S& n) { insertNamed(n); };
  if (anyMatch(rowQs(ref::MEMMAP))) { heading("Memory map"); addrTable(*this, "##mm", ref::MEMMAP, hit, scrollHit, m, put); }
  std::vector<S> bq;
  for (auto& b : ref::BANKS) bq.push_back(lower(S(b[0]) + " " + b[1] + " " + b[2] + " " + b[3] + " " + b[4]));
  if (anyMatch(bq)) {
    heading("Banking with $01");
    para("Bit 0 switches BASIC, bit 1 the KERNAL (and BASIC), bit 2 chooses I/O or the character ROM. Writes always go to the RAM below a ROM.");
    if (beginRefTable("##banks", 5)) {
      headerRow({ "$01", "$A000", "$D000", "$E000", "" });
      for (size_t i = 0; i < bq.size(); i++) {
        if (!match(bq[i])) continue;
        ImGui::TableNextRow();
        for (int c = 0; c < 5; c++) { ImGui::TableSetColumnIndex(c); if (c == 0) mono(ref::BANKS[i][c]); else ImGui::TextUnformatted(ref::BANKS[i][c]); }
      }
      ImGui::EndTable();
    }
  }
  const char* VB[4][2] = { { "%11", "$0000–$3FFF (after power on)" }, { "%10", "$4000–$7FFF" }, { "%01", "$8000–$BFFF" }, { "%00", "$C000–$FFFF" } };
  std::vector<S> vq;
  for (auto& b : VB) vq.push_back("vic bank dd00 " + lower(b[1]));
  if (anyMatch(vq)) {
    heading("What the VIC-II sees");
    para("The VIC-II sees one 16 KB bank, chosen with bits 0 and 1 of $DD00. In banks 0 and 2 it sees the character ROM at $1000–$1FFF (or $9000–$9FFF) instead of RAM.");
    if (beginRefTable("##vb", 2)) {
      headerRow({ "$DD00 bits 1–0", "Bank" });
      for (int i = 0; i < 4; i++) { if (!match(vq[i])) continue; ImGui::TableNextRow(); ImGui::TableSetColumnIndex(0); mono(VB[i][0]); ImGui::TableSetColumnIndex(1); ImGui::TextUnformatted(VB[i][1]); }
      ImGui::EndTable();
    }
    para("$D018 places the data in the bank: bits 7–4 × $0400 is the screen, bits 3–1 × $0800 the character set (in bitmap mode bit 3 chooses $0000 or $2000 for the bitmap). "
         "After power on $D018 is $15: screen at $0400, characters from the ROM at $1000.");
  }
  if (anyMatch(rowQs(ref::ZP))) { heading("Zero page and work area"); addrTable(*this, "##zp", ref::ZP, hit, scrollHit, m, put); }
  if (anyMatch(rowQs(ref::VECTORS))) {
    heading("Vectors");
    para("Change a vector with SEI before and CLI after, so that no interrupt uses half of it.");
    addrTable(*this, "##vec", ref::VECTORS, hit, scrollHit, m, put);
  }
}

static S kernalQ(const ref::Kernal& k) { return lower("$" + h4(k.addr) + " " + std::to_string(k.addr) + " " + k.name + " " + k.desc + " " + k.in + " " + k.out); }

void RefWindow::tabKernal() {
  auto m = [this](const S& q) { return match(q); };
  auto put = [this](const S& n) { insertNamed(n); };
  lead("The KERNAL jump table: these addresses stay the same in every C64 ROM. Call them with <code>jsr</code>; they may change A, X and Y.");
  std::vector<S> kq;
  for (const ref::Kernal* k = ref::KERNAL; k->name; k++) kq.push_back(kernalQ(*k));
  if (anyMatch(kq)) {
    heading("Jump table");
    if (beginRefTable("##kern", 4)) {
      ImGui::TableSetupColumn("a", ImGuiTableColumnFlags_WidthFixed, ui::s(60));
      ImGui::TableSetupColumn("n", ImGuiTableColumnFlags_WidthFixed, ui::s(70));
      ImGui::TableSetupColumn("d", ImGuiTableColumnFlags_WidthStretch);
      ImGui::TableSetupColumn("p", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFrameHeight());
      int i = 0;
      for (const ref::Kernal* k = ref::KERNAL; k->name; k++, i++) {
        if (!match(kq[i])) continue;
        ImGui::TableNextRow();
        S key = "row:" + std::to_string(k->addr) + ":" + k->name;
        markRow(hit == key);
        if (hit == key && scrollHit) { ImGui::SetScrollHereY(0.35f); scrollHit = false; }
        ImGui::TableSetColumnIndex(0); mono("$" + h4(k->addr), app::theme().inkSoft);
        ImGui::TableSetColumnIndex(1); mono(k->name, app::theme().brand);
        ImGui::TableSetColumnIndex(2);
        ui::rich(k->desc);
        if (*k->in) ui::rich("<soft><b>In</b> " + escRich(k->in) + "</soft>");
        if (*k->out) ui::rich("<soft><b>Out</b> " + escRich(k->out) + "</soft>");
        ImGui::TableSetColumnIndex(3);
        ImGui::PushID(i);
        if (ImGui::SmallButton("+")) insertNamed(k->name);
        if (ImGui::IsItemHovered()) { S t = S("Insert ") + k->name + " = $" + lower(h4(k->addr)) + " into the code"; ui::tooltip(t.c_str()); }
        ImGui::PopID();
      }
      ImGui::EndTable();
    }
  }
  if (anyMatch(rowQs(ref::ROMEXTRA))) {
    heading("Other ROM addresses");
    para("Not part of the jump table, but used by many programs; they work in the original ROM and in the Open ROMs of this C64.");
    addrTable(*this, "##rx", ref::ROMEXTRA, hit, scrollHit, m, put);
  }
  if (curQ.empty()) {
    heading("Example");
    const char* ex = "CHROUT  = $ffd2\n        lda #\"a\"\n        jsr CHROUT      ; prints A\n\nPLOT    = $fff0\n        ldx #10         ; row\n        ldy #5          ; column\n        clc\n        jsr PLOT        ; cursor to row 10, column 5";
    ImGui::PushFont(app::fontMono, 0);
    S code = ex; size_t p = 0;
    while (true) {
      size_t e = code.find('\n', p);
      S l = code.substr(p, e == S::npos ? S::npos : e - p);
      CodeEditor::Line w = CodeEditor::u32(l);
      auto spans = CodeEditor::highlight(w);
      ImVec2 a = ImGui::GetCursorScreenPos();
      float cw = ImGui::CalcTextSize("M").x;
      int pos = 0;
      auto part = [&](int x, int y, ImU32 c) { if (y > x) ImGui::GetWindowDrawList()->AddText(ImVec2(a.x + x * cw, a.y), c, CodeEditor::utf8(w.substr(x, y - x)).c_str()); };
      for (auto& sp : spans) { part(pos, sp.start, CodeEditor::colour(CodeEditor::PLAIN)); part(sp.start, sp.end, CodeEditor::colour(sp.kind)); pos = sp.end; }
      part(pos, (int)w.size(), CodeEditor::colour(CodeEditor::PLAIN));
      ImGui::Dummy(ImVec2(w.size() * cw, ImGui::GetTextLineHeight()));
      if (e == S::npos) break;
      p = e + 1;
    }
    ImGui::PopFont();
  }
}

void RefWindow::tabIO() {
  auto m = [this](const S& q) { return match(q); };
  auto put = [this](const S& n) { insertNamed(n); };
  lead("Every register of the chips, with the meaning of its bits. <b>+</b> puts the name into the code; the Snippets tab has code that uses them.");
  if (anyMatch(rowQs(ref::VIC))) {
    heading("VIC-II: video ($D000)");
    para("The registers repeat every 64 bytes up to $D3FF.");
    addrTable(*this, "##vic", ref::VIC, hit, scrollHit, m, put);
  }
  std::vector<S> gq;
  for (auto& g : ref::GFX) gq.push_back(lower(S("graphics mode d011 d016 ") + g[0] + " " + g[1] + " " + g[2] + " " + g[3] + " " + g[4]));
  if (anyMatch(gq)) {
    heading("Graphics modes");
    if (beginRefTable("##gfx", 5)) {
      ImGui::TableSetupColumn("m", ImGuiTableColumnFlags_WidthFixed, ui::s(130));
      ImGui::TableSetupColumn("e", ImGuiTableColumnFlags_WidthFixed, ui::s(40));
      ImGui::TableSetupColumn("b", ImGuiTableColumnFlags_WidthFixed, ui::s(40));
      ImGui::TableSetupColumn("c", ImGuiTableColumnFlags_WidthFixed, ui::s(40));
      ImGui::TableSetupColumn("d", ImGuiTableColumnFlags_WidthStretch);
      headerRow({ "Mode", "ECM", "BMM", "MCM", "" });
      for (size_t i = 0; i < gq.size(); i++) {
        if (!match(gq[i])) continue;
        ImGui::TableNextRow();
        for (int c = 0; c < 5; c++) { ImGui::TableSetColumnIndex(c); if (c >= 1 && c <= 3) mono(ref::GFX[i][c]); else ui::rich(ref::GFX[i][c]); }
      }
      ImGui::EndTable();
    }
    para("ECM and BMM are bits 6 and 5 of $D011, MCM is bit 4 of $D016. A sprite is 24 × 21 pixels in 63 bytes; its data lies at pointer × 64 in the VIC-II bank, "
         "the pointers are the last 8 bytes of the screen memory ($07F8).");
  }
  std::vector<S> sq = rowQs(ref::SID), aq;
  for (int i = 0; i < 16; i++) aq.push_back("adsr attack decay release envelope " + std::to_string(i));
  std::vector<S> all = sq; all.insert(all.end(), aq.begin(), aq.end());
  if (anyMatch(all)) {
    heading("SID: sound ($D400)");
    para("Most registers can only be written; reading them gives nothing useful. Keep a copy in RAM when you need to change single bits.");
    addrTable(*this, "##sid", ref::SID, hit, scrollHit, m, put);
    if (anyMatch(aq) && beginRefTable("##adsr", 3)) {
      headerRow({ "Value", "Attack", "Decay, release" });
      for (int i = 0; i < 16; i++) {
        if (!match(aq[i])) continue;
        ImGui::TableNextRow();
        char v[8]; snprintf(v, sizeof v, "$%X", i);
        ImGui::TableSetColumnIndex(0); mono(v);
        ImGui::TableSetColumnIndex(1); ImGui::TextUnformatted(ref::ADSR_A[i]);
        ImGui::TableSetColumnIndex(2); ImGui::TextUnformatted(ref::ADSR_D[i]);
      }
      ImGui::EndTable();
    }
  }
  if (anyMatch(rowQs(ref::CIA1))) { heading("CIA 1: keyboard, joysticks, IRQ ($DC00)"); addrTable(*this, "##cia1", ref::CIA1, hit, scrollHit, m, put); }
  if (anyMatch(rowQs(ref::CIA2))) { heading("CIA 2: VIC-II bank, serial bus, NMI ($DD00)"); addrTable(*this, "##cia2", ref::CIA2, hit, scrollHit, m, put); }
  if (anyMatch(rowQs(ref::PORT))) { heading("Processor port"); addrTable(*this, "##port", ref::PORT, hit, scrollHit, m, put); }
}

void RefWindow::tabCodes() {
  const auto& th = app::theme();
  std::vector<S> cq;
  static const uint32_t PAL[16] = { 0x000000, 0xFFFFFF, 0x813338, 0x75CEC8, 0x8E3C97, 0x56AC4D, 0x2E2C9B, 0xEDF171, 0x8E5029, 0x553800, 0xC46C71, 0x4A4A4A, 0x7B7B7B, 0xA9FF9F, 0x706DEB, 0xB2B2B2 };
  for (int i = 0; i < 16; i++) { char hx[8]; snprintf(hx, sizeof hx, "%x", i); cq.push_back(lower(std::to_string(i) + " $" + hx + " " + ref::COLOURS[i].name + " " + std::to_string(ref::COLOURS[i].petscii) + " " + ref::COLOURS[i].keys)); }
  if (anyMatch(cq)) {
    heading("Colours");
    if (beginRefTable("##cols", 5)) {
      headerRow({ "", "Value", "Colour", "PETSCII", "Keys" });
      for (int i = 0; i < 16; i++) {
        if (!match(cq[i])) continue;
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        ImVec2 a = ImGui::GetCursorScreenPos();
        float h = ImGui::GetTextLineHeight();
        uint32_t c = PAL[i];
        ImGui::GetWindowDrawList()->AddRectFilled(a, ImVec2(a.x + h * 1.6f, a.y + h), IM_COL32((c >> 16) & 255, (c >> 8) & 255, c & 255, 255), ui::s(3));
        ImGui::GetWindowDrawList()->AddRect(a, ImVec2(a.x + h * 1.6f, a.y + h), th.line, ui::s(3));
        ImGui::Dummy(ImVec2(h * 1.6f, h));
        char v[24]; snprintf(v, sizeof v, "%d \xC2\xB7 $%X", i, i);
        ImGui::TableSetColumnIndex(1); mono(v);
        ImGui::TableSetColumnIndex(2); ImGui::TextUnformatted(ref::COLOURS[i].name);
        ImGui::TableSetColumnIndex(3); ImGui::Text("%d", ref::COLOURS[i].petscii);
        ImGui::TableSetColumnIndex(4); ImGui::TextUnformatted(ref::COLOURS[i].keys);
      }
      ImGui::EndTable();
    }
  }
  std::vector<S> tq;
  for (const ref::Ctrl* c = ref::CTRL; c->what; c++) { char hx[8]; snprintf(hx, sizeof hx, "%x", c->code); tq.push_back(lower(std::to_string(c->code) + " $" + hx + " " + c->what)); }
  if (anyMatch(tq)) {
    heading("PETSCII control codes");
    para("Print them with CHROUT, or put them in <code>.text</code>: <code>.text 147, \"hello\"</code>.");
    if (beginRefTable("##ctrl", 3)) {
      int i = 0;
      for (const ref::Ctrl* c = ref::CTRL; c->what; c++, i++) {
        if (!match(tq[i])) continue;
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0); mono(std::to_string(c->code));
        ImGui::TableSetColumnIndex(1); mono("$" + h2(c->code));
        ImGui::TableSetColumnIndex(2); ImGui::TextUnformatted(c->what);
      }
      ImGui::EndTable();
    }
  }
  const char* PS[5][3] = { { "$20–$3F", "$20–$3F", "space, digits, punctuation" }, { "$40–$5F", "$00–$1F", "@, letters, [ £ ] ↑ ←" }, { "$60–$7F", "$40–$5F", "graphics" },
                           { "$A0–$BF", "$60–$7F", "graphics" }, { "$C0–$DF", "$40–$5F", "graphics (capitals in the lower-case set)" } };
  std::vector<S> pq;
  for (auto& r : PS) pq.push_back("petscii screen code " + lower(S(r[0]) + " " + r[1] + " " + r[2]));
  if (anyMatch(pq)) {
    heading("PETSCII and screen codes");
    para("CHROUT takes PETSCII; the screen memory holds screen codes. <code>.text</code> gives PETSCII, <code>.screen</code> screen codes. Letters typed in the source become "
         "$41–$5A, the capitals of the normal character set. A screen code + 128 is the same character in reverse.");
    if (beginRefTable("##ps", 3)) {
      headerRow({ "PETSCII", "Screen code", "" });
      for (int i = 0; i < 5; i++) {
        if (!match(pq[i])) continue;
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0); mono(PS[i][0]);
        ImGui::TableSetColumnIndex(1); mono(PS[i][1]);
        ImGui::TableSetColumnIndex(2); ImGui::TextUnformatted(PS[i][2]);
      }
      ImGui::EndTable();
    }
  }
  std::vector<S> kq;
  for (auto& r : ref::KEYS) { S q = "keyboard matrix"; for (int c = 0; c < 8; c++) q += S(" ") + r[c]; kq.push_back(lower(q)); }
  if (anyMatch(kq)) {
    heading("Keyboard matrix");
    para("Write a column with one 0 bit to $DC00, read the rows from $DC01: a 0 bit is a key held down. The matrix code in $CB is column × 8 + row (64: no key). "
         "Turn the IRQ off with SEI while you scan.");
    if (ImGui::BeginTable("##kb", 9, ImGuiTableFlags_Borders | ImGuiTableFlags_SizingStretchSame)) {
      ImGui::TableNextRow(ImGuiTableRowFlags_Headers);
      ImGui::TableSetColumnIndex(0);
      for (int b = 0; b < 8; b++) { ImGui::TableSetColumnIndex(b + 1); ImGui::PushFont(app::fontBold, 0); ImGui::Text("row %d", b); ImGui::PopFont(); }
      for (int i = 0; i < 8; i++) {
        if (!match(kq[i])) continue;
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        ImGui::PushFont(app::fontBold, 0); ImGui::Text("col %d", i); ImGui::PopFont();
        ImGui::TextDisabled("$%s", h2(0xFF ^ (1 << i)).c_str());
        for (int c = 0; c < 8; c++) { ImGui::TableSetColumnIndex(c + 1); ImGui::TextUnformatted(ref::KEYS[i][c]); }
      }
      ImGui::EndTable();
    }
  }
}

void RefWindow::tabSnippets() {
  const auto& th = app::theme();
  lead("Short pieces of code for common jobs. <b>Insert</b> puts one into the code above the line with the cursor. Labels like <code>xpos</code> or "
       "<code>score</code> stand for your own variables.");
  int i = 0;
  for (const ref::Snip* s = ref::SNIPS; s->title; s++, i++) {
    S q = lower(S(s->title) + " " + stripTags(s->desc) + " " + s->code);
    if (!match(q)) continue;
    ImGui::PushID(i);
    ImGui::Dummy(ImVec2(0, ui::s(6)));
    ImGui::PushFont(app::fontBold, 0);
    ImGui::PushStyleColor(ImGuiCol_Text, app::col4(th.brand));
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(s->title);
    ImGui::PopStyleColor();
    ImGui::PopFont();
    ImGui::SameLine();
    float bw = ImGui::CalcTextSize("Insert").x + ImGui::GetStyle().FramePadding.x * 2 + ui::s(8);
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, ImGui::GetContentRegionAvail().x - bw));
    if (ui::button("Insert")) {
      if (insertBlock) { S r = insertBlock(S(s->code) + "\n"); note = !r.empty() ? r : S("\xE2\x80\x9C") + s->title + "\xE2\x80\x9D is in the code now."; }
    }
    para(s->desc);
    // the code, coloured like the editor
    ImGui::PushFont(app::fontMono, 0);
    float cw = ImGui::CalcTextSize("M").x, lh = ImGui::GetTextLineHeight();
    S code = s->code;
    int nl = 1; for (char c : code) if (c == '\n') nl++;
    ImVec2 a = ImGui::GetCursorScreenPos();
    float wdt = ImGui::GetContentRegionAvail().x;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(a, ImVec2(a.x + wdt, a.y + nl * lh + ui::s(12)), th.dark ? IM_COL32(26, 28, 33, 255) : IM_COL32(248, 248, 251, 255), ui::s(4));
    dl->AddRect(a, ImVec2(a.x + wdt, a.y + nl * lh + ui::s(12)), th.line, ui::s(4));
    dl->PushClipRect(a, ImVec2(a.x + wdt, a.y + nl * lh + ui::s(12)), true);
    size_t p = 0; int row = 0;
    while (true) {
      size_t e = code.find('\n', p);
      CodeEditor::Line w = CodeEditor::u32(code.substr(p, e == S::npos ? S::npos : e - p));
      auto spans = CodeEditor::highlight(w);
      ImVec2 o(a.x + ui::s(8), a.y + ui::s(6) + row * lh);
      int pos = 0;
      auto part = [&](int x, int y, ImU32 c) { if (y > x) dl->AddText(ImVec2(o.x + x * cw, o.y), c, CodeEditor::utf8(w.substr(x, y - x)).c_str()); };
      for (auto& sp : spans) { part(pos, sp.start, CodeEditor::colour(CodeEditor::PLAIN)); part(sp.start, sp.end, CodeEditor::colour(sp.kind)); pos = sp.end; }
      part(pos, (int)w.size(), CodeEditor::colour(CodeEditor::PLAIN));
      row++;
      if (e == S::npos) break;
      p = e + 1;
    }
    dl->PopClipRect();
    ImGui::Dummy(ImVec2(wdt, nl * lh + ui::s(12)));
    ImGui::PopFont();
    ImGui::PopID();
  }
}

// ---------------------------------------------------------------- F1
struct AddrRow { int tab; int a, e; S key; };
static std::vector<AddrRow> addrRows() {
  std::vector<AddrRow> v;
  auto add = [&](int tab, const ref::Row* rows) { for (int i = 0; rows[i].desc; i++) v.push_back({ tab, rows[i].addr, rows[i].end ? rows[i].end : rows[i].addr, "row:" + std::to_string(rows[i].addr) + ":" + rows[i].name }); };
  add(RefWindow::IO, ref::VIC); add(RefWindow::IO, ref::SID); add(RefWindow::IO, ref::CIA1); add(RefWindow::IO, ref::CIA2); add(RefWindow::IO, ref::PORT);
  for (const ref::Kernal* k = ref::KERNAL; k->name; k++) v.push_back({ RefWindow::KERNAL, k->addr, k->addr + 2, "row:" + std::to_string(k->addr) + ":" + k->name });
  add(RefWindow::KERNAL, ref::ROMEXTRA);
  add(RefWindow::MEM, ref::MEMMAP); add(RefWindow::MEM, ref::ZP); add(RefWindow::MEM, ref::VECTORS);
  return v;
}

bool RefWindow::lookup(const S& word) {
  S w = trimS(word), lw = lower(w);
  filter.clear();
  hit.clear();
  if (w.empty()) { show(tab); return false; }
  bool isIns = false;
  for (const ref::Ins* e = ref::INS; e->mn; e++) if (lw == e->mn) isIns = true;
  for (const ref::Ins* e = ref::ILL; e->mn; e++) if (lw == e->mn) isIns = true;
  if (isIns || asm6502::isIllegal(lw)) {
    static const std::map<S, S> alias = { { "lxa", "lax" }, { "isb", "isc" }, { "asr", "alr" }, { "axs", "sbx" }, { "xaa", "ane" } };
    S key = lw;
    if (!isIns) { auto it = alias.find(lw); if (it != alias.end()) key = it->second; }
    show(INS);
    bool found = false;
    for (const ref::Ins* e = ref::INS; e->mn; e++) if (key == e->mn) found = true;
    for (const ref::Ins* e = ref::ILL; e->mn; e++) if (key == e->mn) found = true;
    if (found) { expanded.insert(key); hit = "ins:" + key; scrollHit = true; note.clear(); }
    else note = "Nothing found for " + w;
    return found;
  }
  std::optional<int> v;
  auto hexOnly = [](const S& s) { if (s.empty() || s.size() > 4) return false; for (char c : s) if (!isxdigit((unsigned char)c)) return false; return true; };
  bool numeric = false;
  if (w.size() > 1 && w[0] == '$' && hexOnly(w.substr(1))) { v = (int)strtol(w.c_str() + 1, nullptr, 16); numeric = true; }
  else if (w.size() > 2 && w[0] == '0' && (w[1] == 'x' || w[1] == 'X') && hexOnly(w.substr(2))) { v = (int)strtol(w.c_str() + 2, nullptr, 16); numeric = true; }
  else if (!w.empty() && w.size() <= 5 && w.find_first_not_of("0123456789") == S::npos && atoi(w.c_str()) < 65536) { v = atoi(w.c_str()); numeric = true; }
  bool named = false;
  if (!v) for (const ref::Named* n = ref::NAMED; n->name; n++) if (upperS(w) == n->name) { v = n->addr; named = true; }
  if (!v && resolve) v = resolve(w);
  if (v) {
    auto rows = addrRows();
    static const int ORDER[3] = { IO, KERNAL, MEM };
    const AddrRow* best = nullptr;
    for (int o = 0; o < 3 && !best; o++) {
      const AddrRow* inside = nullptr;
      for (auto& r : rows) {
        if (r.tab != ORDER[o]) continue;
        if (r.a == *v) { best = &r; break; }
        if (!inside && *v > r.a && *v <= r.e && r.e - r.a < 0x1000) inside = &r;
      }
      if (!best && inside) best = inside;
    }
    if (best) {
      show(best->tab);
      hit = best->key; scrollHit = true;
      note = named || numeric ? S() : w + " = $" + h4(*v);
      return true;
    }
  }
  show(tab);
  note = v ? w + " = $" + h4(*v) + ": no entry for this address" : "Nothing found for " + w;
  return false;
}

// ---------------------------------------------------------------- the window
void RefWindow::draw() {
  if (!open) return;
  ImGuiViewport* vp = ImGui::GetMainViewport();
  if (place) {
    ImGui::SetNextWindowSize(ImVec2(ui::s(620), std::min(vp->WorkSize.y - ui::s(80), ui::s(720))), ImGuiCond_Always);
    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x - ui::s(640), vp->WorkPos.y + ui::s(60)), ImGuiCond_Always);
    place = false;
  }
  ImGui::SetNextWindowSizeConstraints(ImVec2(ui::s(420), ui::s(300)), ImVec2(FLT_MAX, FLT_MAX));
  if (!ImGui::Begin("Quick reference", &open, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings)) { ImGui::End(); return; }
  if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && ImGui::IsKeyPressed(ImGuiKey_Escape)) { open = false; if (focusEditor) focusEditor(); }
  if (ImGui::BeginTabBar("##reftabs")) {
    for (int t = 0; t < TABS; t++) {
      ImGuiTabItemFlags f = 0;
      if (t == tab && scrollTop) f |= ImGuiTabItemFlags_SetSelected;
      if (ImGui::BeginTabItem(tabLabel(t), nullptr, f)) {
        if (tab != t && !scrollTop) { tab = t; app::store::set("ref.tab", TAB_KEYS[t]); hit.clear(); }
        ImGui::EndTabItem();
      }
    }
    ImGui::EndTabBar();
  }
  if (hit.size() && scrollHit) scrollTop = false;
  ImGui::SetNextItemWidth(ui::s(260));
  ImGui::InputTextWithHint("##filter", "Filter: name, address or word", &filter);
  S q = lower(trimS(filter));
  if (q.size() > 1 && q[0] == '0' && q[1] == 'x') q = "$" + q.substr(2);
  curQ = q;
  ImGui::SameLine();
  ImGui::AlignTextToFramePadding();
  ImGui::TextDisabled("%s", noteShown.c_str());
  S shown = note;
  ImGui::BeginChild("##refbody", ImVec2(0, 0), ImGuiChildFlags_None);
  if (scrollTop) { ImGui::SetScrollY(0); scrollTop = false; }
  hits = 0;
  switch (tab) {
    case INS: tabInstructions(); break;
    case MEM: tabMemory(); break;
    case KERNAL: tabKernal(); break;
    case IO: tabIO(); break;
    case CODES: tabCodes(); break;
    default: tabSnippets(); break;
  }
  ImGui::Dummy(ImVec2(0, ui::s(8)));
  ImGui::EndChild();
  // the note next to the filter (drawn after the counting)
  if (!q.empty()) shown = hits ? std::to_string(hits) + (hits == 1 ? " match" : " matches") : "Nothing found";
  ImGui::End();
  if (shown != noteShown) { noteShown = shown; app::wake(); }
}
