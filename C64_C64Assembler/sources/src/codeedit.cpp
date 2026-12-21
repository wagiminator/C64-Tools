#include "codeedit.h"
#include "app.h"
#include "asm.h"
#include "ui.h"
#include <algorithm>
#include <cmath>

static const int TAB = 8;

// ---------------------------------------------------------------- text helpers
CodeEditor::Line CodeEditor::u32(const std::string& s) {
  Line o;
  size_t n = s.size();
  for (size_t i = 0; i < n;) {
    unsigned char b = s[i];
    char32_t c = b; size_t k = 1;
    if (b >= 0xF0 && i + 3 < n) { c = ((b & 7u) << 18) | ((s[i + 1] & 63u) << 12) | ((s[i + 2] & 63u) << 6) | (s[i + 3] & 63u); k = 4; }
    else if (b >= 0xE0 && b < 0xF0 && i + 2 < n) { c = ((b & 15u) << 12) | ((s[i + 1] & 63u) << 6) | (s[i + 2] & 63u); k = 3; }
    else if (b >= 0xC0 && b < 0xE0 && i + 1 < n) { c = ((b & 31u) << 6) | (s[i + 1] & 63u); k = 2; }
    else if (b >= 0x80) c = 0xFFFD;
    o += c; i += k;
  }
  return o;
}
std::string CodeEditor::utf8(const Line& w) {
  std::string o;
  for (char32_t c : w) {
    if (c < 0x80) o += (char)c;
    else if (c < 0x800) { o += (char)(0xC0 | (c >> 6)); o += (char)(0x80 | (c & 63)); }
    else if (c < 0x10000) { o += (char)(0xE0 | (c >> 12)); o += (char)(0x80 | ((c >> 6) & 63)); o += (char)(0x80 | (c & 63)); }
    else { o += (char)(0xF0 | (c >> 18)); o += (char)(0x80 | ((c >> 12) & 63)); o += (char)(0x80 | ((c >> 6) & 63)); o += (char)(0x80 | (c & 63)); }
  }
  return o;
}
static bool word(char32_t c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'; }
static bool alpha(char32_t c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); }
static bool space(char32_t c) { return c == ' ' || c == '\t'; }
static bool hexc(char32_t c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
static std::string lowerA(const CodeEditor::Line& w) { std::string s; for (char32_t c : w) s += (char)(c < 128 ? tolower((int)c) : '?'); return s; }

// ---------------------------------------------------------------- highlighting (port of highlightLine)
std::vector<CodeEditor::Span> CodeEditor::highlight(const Line& line) {
  std::vector<Span> out;
  int i = 0, n = (int)line.size();
  bool start = true, first = true;
  auto add = [&](int a, int b, Kind k) { out.push_back({ a, b, k }); };
  while (i < n) {
    char32_t c = line[i];
    if (c == ';') { add(i, n, COMMENT); break; }
    if (c == '"') {
      int j = i + 1;
      while (j < n) {
        if (line[j] == '\\') { if (j + 1 < n) { j += 2; continue; } break; }
        if (line[j] == '"') { j++; break; }
        j++;
      }
      add(i, j, STRING); i = j; first = false; continue;
    }
    if (c == '\'') {
      int l = 0;
      if (i + 3 < n && line[i + 1] == '\\' && line[i + 3] == '\'') l = 4;
      else if (i + 2 < n && line[i + 1] != '\'' && line[i + 2] == '\'') l = 3;
      if (l) { add(i, i + l, STRING); i += l; first = false; continue; }
    }
    if (space(c)) { while (i < n && space(line[i])) i++; start = false; continue; }
    if (start && (c == '-' || c == '+') && (n == 1 || space(line[1]))) { add(i, i + 1, LABEL); i++; start = false; continue; }
    if (c == '.' && i + 1 < n && alpha(line[i + 1])) {
      int j = i + 1; while (j < n && alpha(line[j])) j++;
      add(i, j, DIRECTIVE); i = j; first = false; start = false; continue;
    }
    {
      int j = i;
      if (c == '$' && i + 1 < n && hexc(line[i + 1])) { j = i + 1; while (j < n && hexc(line[j])) j++; }
      else if (c == '%' && i + 1 < n && (line[i + 1] == '0' || line[i + 1] == '1')) { j = i + 1; while (j < n && (line[j] == '0' || line[j] == '1')) j++; }
      else if (c == '0' && i + 2 < n && line[i + 1] == 'x' && hexc(line[i + 2])) { j = i + 2; while (j < n && hexc(line[j])) j++; }
      else if (c >= '0' && c <= '9') { j = i; while (j < n && line[j] >= '0' && line[j] <= '9') j++; }
      if (j > i) { add(i, j, NUMBER); i = j; first = false; start = false; continue; }
    }
    if (alpha(c) || c == '_' || c == '@') {
      int j = i + 1;
      while (j < n && (word(line[j]) || line[j] == '.')) j++;
      bool colon = j < n && line[j] == ':';
      if (colon) j++;
      Line w = line.substr(i, j - i);
      std::string lw = lowerA(w);
      bool mn = asm6502::isOfficial(lw), il = asm6502::isIllegal(lw);
      Kind k;
      if (start) k = mn || (il && !colon) ? (mn ? OPCODE : ILLEGAL) : LABEL;
      else if (first && (mn || il)) k = mn ? OPCODE : ILLEGAL;
      else if (first && !line.empty() && (space(line[0]) || line[0] == '\r')) k = MACRO;
      else if (lw == "a" || lw == "x" || lw == "y") k = REG;
      else k = IDENT;
      if (start && colon) k = LABEL;
      add(i, j, k);
      i = j; start = false;
      if (k != LABEL) first = false;
      continue;
    }
    i++; start = false;
    if (c != '*' && c != '=') first = false;
  }
  return out;
}
ImU32 CodeEditor::colour(Kind k) {
  bool d = app::theme().dark;
  switch (k) {
    case COMMENT: return d ? IM_COL32(120, 140, 120, 255) : IM_COL32(110, 128, 110, 255);
    case STRING: return d ? IM_COL32(230, 170, 110, 255) : IM_COL32(176, 82, 20, 255);
    case LABEL: return d ? IM_COL32(120, 200, 255, 255) : IM_COL32(16, 100, 170, 255);
    case DIRECTIVE: return d ? IM_COL32(210, 150, 240, 255) : IM_COL32(136, 50, 170, 255);
    case NUMBER: return d ? IM_COL32(170, 220, 140, 255) : IM_COL32(40, 130, 40, 255);
    case OPCODE: return d ? IM_COL32(255, 205, 100, 255) : IM_COL32(170, 100, 0, 255);
    case ILLEGAL: return d ? IM_COL32(255, 140, 120, 255) : IM_COL32(190, 50, 40, 255);
    case MACRO: return d ? IM_COL32(110, 220, 210, 255) : IM_COL32(0, 130, 130, 255);
    case REG: return d ? IM_COL32(255, 160, 200, 255) : IM_COL32(180, 40, 110, 255);
    default: return app::theme().ink;
  }
}

// ---------------------------------------------------------------- state
void CodeEditor::setText(const std::string& s) {
  lines.clear();
  Line cur32;
  Line all = u32(s);
  for (size_t i = 0; i < all.size(); i++) {
    if (all[i] == '\r') { if (i + 1 < all.size() && all[i + 1] == '\n') continue; lines.push_back(cur32); cur32.clear(); continue; }
    if (all[i] == '\n') { lines.push_back(cur32); cur32.clear(); continue; }
    cur32 += all[i];
  }
  lines.push_back(cur32);
  cur = anchor = Pos();
  undos.clear(); redos.clear(); lastEdit = 0;
  scrollToLine = 0;
}
std::string CodeEditor::text() const {
  std::string o;
  for (size_t i = 0; i < lines.size(); i++) { if (i) o += '\n'; o += utf8(lines[i]); }
  return o;
}
std::string CodeEditor::lineText(int l) const { return l >= 1 && l <= (int)lines.size() ? utf8(lines[l - 1]) : std::string(); }
void CodeEditor::setMarks(const std::map<int, std::string>& e, const std::map<int, std::string>& w, const std::set<int>& b, int c) { errs = e; warns = w; bps = b; current = c; }
void CodeEditor::gotoLine(int l, bool f) {
  cur = anchor = clampPos({ l - 1, 0 });
  scrollToLine = cur.line;
  if (f) wantFocus = true;
}
CodeEditor::Pos CodeEditor::clampPos(Pos p) const {
  p.line = std::clamp(p.line, 0, (int)lines.size() - 1);
  p.col = std::clamp(p.col, 0, (int)lines[p.line].size());
  return p;
}
static bool before(CodeEditor::Pos a, CodeEditor::Pos b) { return a.line < b.line || (a.line == b.line && a.col < b.col); }
CodeEditor::Pos CodeEditor::selStart() const { return before(cur, anchor) ? cur : anchor; }
CodeEditor::Pos CodeEditor::selEnd() const { return before(cur, anchor) ? anchor : cur; }
std::string CodeEditor::selectedText() const {
  Pos a = selStart(), b = selEnd();
  Line o;
  for (int l = a.line; l <= b.line; l++) {
    int s = l == a.line ? a.col : 0, e = l == b.line ? b.col : (int)lines[l].size();
    o += lines[l].substr(s, e - s);
    if (l < b.line) o += '\n';
  }
  return utf8(o);
}
void CodeEditor::snapshot(int kind) {
  if (kind && kind == lastEdit && !undos.empty()) return;
  undos.push_back({ lines, cur, anchor });
  if (undos.size() > 300) undos.erase(undos.begin());
  redos.clear();
  lastEdit = kind;
}
void CodeEditor::changed() { scrollToCaret = true; blinkStart = ImGui::GetTime(); if (onChange) onChange(); }
void CodeEditor::undo() {
  if (undos.empty()) return;
  redos.push_back({ lines, cur, anchor });
  Snap s = undos.back(); undos.pop_back();
  lines = s.lines; cur = s.cur; anchor = s.anchor; lastEdit = 0;
  changed();
}
void CodeEditor::redo() {
  if (redos.empty()) return;
  undos.push_back({ lines, cur, anchor });
  Snap s = redos.back(); redos.pop_back();
  lines = s.lines; cur = s.cur; anchor = s.anchor; lastEdit = 0;
  changed();
}
void CodeEditor::replaceRange(Pos a, Pos b, const Line& t) {
  Line head = lines[a.line].substr(0, a.col), tail = lines[b.line].substr(b.col);
  lines.erase(lines.begin() + a.line + 1, lines.begin() + b.line + 1);
  std::vector<Line> ins;
  Line part;
  for (char32_t c : t) { if (c == '\n') { ins.push_back(part); part.clear(); } else if (c != '\r') part += c; }
  ins.push_back(part);
  Pos end;
  if (ins.size() == 1) { lines[a.line] = head + ins[0] + tail; end = { a.line, (int)(head.size() + ins[0].size()) }; }
  else {
    lines[a.line] = head + ins[0];
    for (size_t k = 1; k + 1 < ins.size(); k++) lines.insert(lines.begin() + a.line + k, ins[k]);
    lines.insert(lines.begin() + a.line + ins.size() - 1, ins.back() + tail);
    end = { a.line + (int)ins.size() - 1, (int)ins.back().size() };
  }
  cur = anchor = end;
}
void CodeEditor::deleteSel() { if (hasSel()) replaceRange(selStart(), selEnd(), Line()); }
void CodeEditor::insert(const Line& t) { Pos a = selStart(), b = selEnd(); replaceRange(a, b, t); }
void CodeEditor::insertAboveCaret(const std::string& t) {
  snapshot(0);
  Pos ls{ cur.line, 0 };
  replaceRange(ls, ls, u32(t));
  changed();
  wantFocus = true;
}
int CodeEditor::visCol(int l, int col) const {
  int v = 0;
  const Line& s = lines[l];
  for (int i = 0; i < col && i < (int)s.size(); i++) v = s[i] == '\t' ? (v / TAB + 1) * TAB : v + 1;
  return v;
}
int CodeEditor::colAtVis(int l, int vis) const {
  int v = 0;
  const Line& s = lines[l];
  for (int i = 0; i < (int)s.size(); i++) {
    if (vis <= v) return i;
    v = s[i] == '\t' ? (v / TAB + 1) * TAB : v + 1;
  }
  return (int)s.size();
}
void CodeEditor::moveTo(Pos p, bool select) {
  cur = clampPos(p);
  if (!select) anchor = cur;
  lastEdit = 0;
  scrollToCaret = true;
  blinkStart = ImGui::GetTime();
}

std::string CodeEditor::wordAtCaret() const {
  if (hasSel()) {
    Pos a = selStart(), b = selEnd();
    if (a.line == b.line && b.col - a.col < 40) {
      std::string s = selectedText();
      size_t x = s.find_first_not_of(" \t"), y = s.find_last_not_of(" \t");
      return x == std::string::npos ? std::string() : s.substr(x, y - x + 1);
    }
  }
  const Line& l = lines[cur.line];
  int c = cur.col, n = (int)l.size();
  for (int i = 0; i < n;) {
    int j = i;
    if (l[i] == '$' && i + 1 < n && hexc(l[i + 1])) { j = i + 1; while (j < n && hexc(l[j])) j++; }
    else if (alpha(l[i]) || l[i] == '_') { j = i + 1; while (j < n && word(l[j])) j++; }
    else if (l[i] >= '0' && l[i] <= '9') { j = i; while (j < n && l[j] >= '0' && l[j] <= '9') j++; }
    if (j == i) { i++; continue; }
    if (c >= i && c <= j) {
      for (int k = 0; k < i; k++) if (l[k] == ';') return std::string();
      return utf8(l.substr(i, j - i));
    }
    i = j;
  }
  return std::string();
}

// ---------------------------------------------------------------- editing keys of the web version
void CodeEditor::tabKey(bool shift) {
  Pos a = selStart(), b = selEnd();
  bool multi = a.line != b.line;
  if (!multi && !shift) {
    int pad = TAB - (a.col % TAB);
    snapshot(0);
    insert(Line(pad, ' '));
    changed();
    return;
  }
  int l0 = a.line, l1 = b.line;
  if (b.line > a.line && b.col == 0) l1--;
  snapshot(0);
  for (int l = l0; l <= l1; l++) {
    Line& s = lines[l];
    if (shift) {
      if (!s.empty() && s[0] == '\t') s.erase(0, 1);
      else { int k = 0; while (k < (int)s.size() && k < TAB && s[k] == ' ') k++; s.erase(0, k); }
    } else s = Line(TAB, ' ') + s;
  }
  anchor = { l0, 0 };
  cur = { l1, (int)lines[l1].size() };
  changed();
}
void CodeEditor::enterKey() {
  Pos a = selStart();
  Line before = lines[a.line].substr(0, a.col), ind;
  size_t k = 0;
  while (k < before.size() && space(before[k])) ind += before[k++];
  if (ind.empty() && !before.empty() && (alpha(before[0]) || before[0] == '_' || before[0] == '@')) {
    size_t j = 1;
    while (j < before.size() && word(before[j])) j++;
    if (j < before.size() && before[j] == ':') j++;
    size_t sp = j;
    while (sp < before.size() && isspace((int)(before[sp] < 128 ? before[sp] : 'x'))) sp++;
    if (sp == before.size()) ind = Line(TAB, ' ');                       // a label line
    else if (sp > j && sp < before.size()) ind = Line(TAB, ' ');         // label and instruction
  }
  snapshot(0);
  insert(U"\n" + ind);
  changed();
}
void CodeEditor::commentLines() {
  Pos a = selStart(), b = selEnd();
  int l0 = a.line, l1 = b.line;
  if (b.line > a.line && b.col == 0) l1--;
  bool allC = true;
  for (int l = l0; l <= l1; l++) {
    const Line& s = lines[l];
    size_t k = 0; while (k < s.size() && isspace((int)(s[k] < 128 ? s[k] : 'x'))) k++;
    if (k < s.size() && s[k] != ';') allC = false;
  }
  snapshot(0);
  for (int l = l0; l <= l1; l++) {
    Line& s = lines[l];
    size_t k = 0; while (k < s.size() && isspace((int)(s[k] < 128 ? s[k] : 'x'))) k++;
    if (allC) {
      if (k < s.size() && s[k] == ';') { size_t e = k + 1; if (e < s.size() && isspace((int)(s[e] < 128 ? s[e] : 'x'))) e++; s.erase(k, e - k); }
    } else if (k < s.size()) s = U"; " + s;
  }
  anchor = { l0, 0 };
  cur = { l1, (int)lines[l1].size() };
  changed();
}

void CodeEditor::keys() {
  ImGuiIO& io = ImGui::GetIO();
  bool ctrl = io.KeyCtrl || io.KeySuper, shift = io.KeyShift;
  auto pressed = [](ImGuiKey k) { return ImGui::IsKeyPressed(k, true); };
  int visible = std::max(1, (int)(ImGui::GetWindowHeight() / lineH) - 1);
  // movement
  auto wordLeft = [&](Pos p) {
    if (p.col == 0) return p.line > 0 ? Pos{ p.line - 1, (int)lines[p.line - 1].size() } : p;
    const Line& s = lines[p.line]; int c = p.col;
    while (c > 0 && !word(s[c - 1])) c--;
    while (c > 0 && word(s[c - 1])) c--;
    return Pos{ p.line, c };
  };
  auto wordRight = [&](Pos p) {
    const Line& s = lines[p.line];
    if (p.col >= (int)s.size()) return p.line + 1 < (int)lines.size() ? Pos{ p.line + 1, 0 } : p;
    int c = p.col, n = (int)s.size();
    while (c < n && !word(s[c])) c++;
    while (c < n && word(s[c])) c++;
    return Pos{ p.line, c };
  };
  auto vertical = [&](int d) {
    int vx = preferredX >= 0 ? preferredX : visCol(cur.line, cur.col);
    int l = std::clamp(cur.line + d, 0, (int)lines.size() - 1);
    moveTo({ l, colAtVis(l, vx) }, shift);
    preferredX = vx;
  };
  bool vert = false;
  if (pressed(ImGuiKey_LeftArrow)) {
    if (hasSel() && !shift) moveTo(selStart(), false);
    else moveTo(ctrl ? wordLeft(cur) : cur.col > 0 ? Pos{ cur.line, cur.col - 1 } : cur.line > 0 ? Pos{ cur.line - 1, (int)lines[cur.line - 1].size() } : cur, shift);
  }
  if (pressed(ImGuiKey_RightArrow)) {
    if (hasSel() && !shift) moveTo(selEnd(), false);
    else moveTo(ctrl ? wordRight(cur) : cur.col < (int)lines[cur.line].size() ? Pos{ cur.line, cur.col + 1 } : cur.line + 1 < (int)lines.size() ? Pos{ cur.line + 1, 0 } : cur, shift);
  }
  if (pressed(ImGuiKey_UpArrow)) { vertical(-1); vert = true; }
  if (pressed(ImGuiKey_DownArrow)) { vertical(1); vert = true; }
  if (pressed(ImGuiKey_PageUp)) { vertical(-visible); vert = true; }
  if (pressed(ImGuiKey_PageDown)) { vertical(visible); vert = true; }
  if (pressed(ImGuiKey_Home)) {
    if (ctrl) moveTo({ 0, 0 }, shift);
    else {
      const Line& s = lines[cur.line]; int k = 0; while (k < (int)s.size() && space(s[k])) k++;
      moveTo({ cur.line, cur.col == k ? 0 : k }, shift);
    }
  }
  if (pressed(ImGuiKey_End)) moveTo(ctrl ? Pos{ (int)lines.size() - 1, (int)lines.back().size() } : Pos{ cur.line, (int)lines[cur.line].size() }, shift);
  if (!vert && (ImGui::IsKeyPressed(ImGuiKey_LeftArrow) || ImGui::IsKeyPressed(ImGuiKey_RightArrow) || ImGui::IsKeyPressed(ImGuiKey_Home) || ImGui::IsKeyPressed(ImGuiKey_End))) preferredX = -1;
  if (ctrl && ImGui::IsKeyPressed(ImGuiKey_A, false)) { anchor = { 0, 0 }; cur = { (int)lines.size() - 1, (int)lines.back().size() }; }
  if (ctrl && ImGui::IsKeyPressed(ImGuiKey_C, false) && hasSel()) ImGui::SetClipboardText(selectedText().c_str());
  if (readOnly) return;
  if (ctrl && ImGui::IsKeyPressed(ImGuiKey_X, false) && hasSel()) { ImGui::SetClipboardText(selectedText().c_str()); snapshot(0); deleteSel(); changed(); }
  if (ctrl && ImGui::IsKeyPressed(ImGuiKey_V, false)) {
    const char* t = ImGui::GetClipboardText();
    if (t && *t) { snapshot(0); Line l = u32(t); Line c; for (char32_t ch : l) if (ch != '\r') c += ch; insert(c); changed(); }
  }
  if (ctrl && ImGui::IsKeyPressed(ImGuiKey_Z, false)) { if (shift) redo(); else undo(); }
  if (ctrl && ImGui::IsKeyPressed(ImGuiKey_Y, false)) redo();
  if (ctrl && (ImGui::IsKeyPressed(ImGuiKey_Slash, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadDivide, false))) commentLines();
  if (!ctrl && pressed(ImGuiKey_Tab)) tabKey(shift);
  if (!ctrl && !io.KeyAlt && (pressed(ImGuiKey_Enter) || pressed(ImGuiKey_KeypadEnter))) enterKey();
  if (pressed(ImGuiKey_Backspace)) {
    if (hasSel()) { snapshot(0); deleteSel(); }
    else if (cur.col > 0 || cur.line > 0) {
      snapshot(2);
      Pos a = ctrl ? wordLeft(cur) : cur.col > 0 ? Pos{ cur.line, cur.col - 1 } : Pos{ cur.line - 1, (int)lines[cur.line - 1].size() };
      replaceRange(a, cur, Line());
    }
    changed();
  }
  if (pressed(ImGuiKey_Delete)) {
    if (hasSel()) { snapshot(0); deleteSel(); }
    else {
      Pos b = ctrl ? wordRight(cur) : cur.col < (int)lines[cur.line].size() ? Pos{ cur.line, cur.col + 1 } : cur.line + 1 < (int)lines.size() ? Pos{ cur.line + 1, 0 } : cur;
      if (b.line != cur.line || b.col != cur.col) { snapshot(2); replaceRange(cur, b, Line()); }
    }
    changed();
  }
  // typed characters
  if (!ctrl) {
    Line typed;
    for (ImWchar w : io.InputQueueCharacters) if (w >= 32 && w != 127) typed += (char32_t)w;
    io.InputQueueCharacters.resize(0);
    if (!typed.empty()) {
      snapshot(hasSel() ? 0 : 1);
      insert(typed);
      lastEdit = 1;
      changed();
    }
  }
}

// ---------------------------------------------------------------- drawing
void CodeEditor::draw(const char* id, ImVec2 size) {
  const auto& th = app::theme();
  ImGuiIO& io = ImGui::GetIO();
  ImGui::PushFont(app::fontMono, 0);
  charW = ImGui::CalcTextSize("M").x;
  lineH = std::floor(ImGui::GetTextLineHeight() + ui::s(4));
  int digits = std::max(3, (int)std::to_string(lines.size()).size());
  float gutterW = std::floor(charW * digits + ui::s(30)), padL = ui::s(8);
  int longest = 0;
  for (int l = 0; l < (int)lines.size(); l++) longest = std::max(longest, visCol(l, (int)lines[l].size()));
  ImGui::PushStyleColor(ImGuiCol_ChildBg, th.dark ? IM_COL32(26, 28, 33, 255) : IM_COL32(253, 253, 255, 255));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  ImGui::BeginChild(id, size, ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar | ImGuiWindowFlags_NoNavInputs);
  if (wantFocus) { ImGui::SetWindowFocus(); wantFocus = false; }
  hasFocus = ImGui::IsWindowFocused();
  ImVec2 win = ImGui::GetWindowPos();
  float sx = ImGui::GetScrollX(), sy = ImGui::GetScrollY();
  float viewH = ImGui::GetWindowHeight() - (ImGui::GetScrollMaxX() > 0 ? ImGui::GetStyle().ScrollbarSize : 0);
  float viewW = ImGui::GetWindowWidth() - (ImGui::GetScrollMaxY() > 0 ? ImGui::GetStyle().ScrollbarSize : 0);
  ImGui::Dummy(ImVec2(gutterW + padL + (longest + 4) * charW, lines.size() * lineH + ui::s(8)));
  float top = ui::s(4);

  // ---- mouse
  ImVec2 mp = io.MousePos;
  auto posAt = [&](ImVec2 p) {
    int l = (int)std::floor((p.y - win.y + sy - top) / lineH);
    l = std::clamp(l, 0, (int)lines.size() - 1);
    float x = p.x - win.x + sx - gutterW - padL;
    int vis = (int)std::floor(x / charW + 0.5f);
    return Pos{ l, colAtVis(l, std::max(0, vis)) };
  };
  bool hoverWin = ImGui::IsWindowHovered();
  bool inGutter = mp.x < win.x + gutterW;
  if (hoverWin && ImGui::IsMouseClicked(0)) {
    if (inGutter) {
      int l = (int)std::floor((mp.y - win.y + sy - top) / lineH);
      if (l >= 0 && l < (int)lines.size() && onGutter) onGutter(l + 1);
    } else {
      Pos p = posAt(mp);
      if (ImGui::IsMouseDoubleClicked(0)) {
        const Line& s = lines[p.line]; int a = p.col, b = p.col;
        while (a > 0 && word(s[a - 1])) a--;
        while (b < (int)s.size() && word(s[b])) b++;
        anchor = { p.line, a }; cur = { p.line, b };
      } else {
        moveTo(p, io.KeyShift);
        dragging = true;
      }
      preferredX = -1;
    }
  }
  if (dragging) {
    if (!ImGui::IsMouseDown(0)) dragging = false;
    else {
      cur = posAt(mp);
      if (mp.y < win.y) ImGui::SetScrollY(std::max(0.0f, sy - lineH));
      if (mp.y > win.y + viewH) ImGui::SetScrollY(sy + lineH);
      app::animate();
    }
  }
  if (hoverWin && !inGutter) ImGui::SetMouseCursor(ImGuiMouseCursor_TextInput);
  if (hasFocus) keys();

  // ---- scrolling to the caret or a line
  if (scrollToLine >= 0) {
    float y = scrollToLine * lineH + top;
    if (y < sy + lineH || y > sy + viewH - 2 * lineH) ImGui::SetScrollY(std::max(0.0f, y - viewH / 3));
    scrollToLine = -1;
  }
  if (scrollToCaret) {
    float y = cur.line * lineH + top, x = gutterW + padL + visCol(cur.line, cur.col) * charW;
    if (y < sy) ImGui::SetScrollY(y);
    else if (y + lineH > sy + viewH) ImGui::SetScrollY(y + lineH - viewH);
    if (x < sx + gutterW + padL) ImGui::SetScrollX(std::max(0.0f, x - gutterW - padL - charW * 4));
    else if (x + charW * 2 > sx + viewW) ImGui::SetScrollX(x + charW * 6 - viewW);
    scrollToCaret = false;
  }
  sx = ImGui::GetScrollX(); sy = ImGui::GetScrollY();

  // ---- lines
  ImDrawList* dl = ImGui::GetWindowDrawList();
  int first = std::max(0, (int)std::floor((sy - top) / lineH)), last = std::min((int)lines.size() - 1, (int)std::ceil((sy + viewH) / lineH));
  float x0 = win.x - sx + gutterW + padL;
  Pos s0 = selStart(), s1 = selEnd();
  ImU32 selCol = th.dark ? IM_COL32(60, 100, 160, 140) : IM_COL32(170, 205, 250, 200);
  for (int l = first; l <= last; l++) {
    float y = win.y - sy + top + l * lineH;
    if (l + 1 == current) dl->AddRectFilled(ImVec2(win.x, y), ImVec2(win.x + viewW, y + lineH), th.dark ? IM_COL32(110, 90, 10, 150) : IM_COL32(255, 228, 120, 200));
    else if (errs.count(l + 1)) dl->AddRectFilled(ImVec2(win.x, y), ImVec2(win.x + viewW, y + lineH), th.dark ? IM_COL32(120, 30, 30, 90) : IM_COL32(255, 220, 220, 200));
    else if (hasFocus && l == cur.line && !hasSel()) dl->AddRectFilled(ImVec2(win.x, y), ImVec2(win.x + viewW, y + lineH), th.dark ? IM_COL32(255, 255, 255, 10) : IM_COL32(0, 0, 0, 9));
    if (hasSel() && l >= s0.line && l <= s1.line) {
      int a = l == s0.line ? visCol(l, s0.col) : 0, b = l == s1.line ? visCol(l, s1.col) : visCol(l, (int)lines[l].size()) + 1;
      dl->AddRectFilled(ImVec2(x0 + a * charW, y), ImVec2(x0 + b * charW, y + lineH), selCol);
    }
    const Line& s = lines[l];
    auto spans = highlight(s);
    float ty = y + (lineH - ImGui::GetTextLineHeight()) / 2;
    int pos = 0;
    auto drawPart = [&](int a, int b, ImU32 c) {
      if (b <= a) return;
      Line part;
      int v = visCol(l, a);
      for (int i = a; i < b; i++) {
        if (s[i] == '\t') { int nv = (v / TAB + 1) * TAB; part += Line(nv - v, ' '); v = nv; }
        else { part += s[i]; v++; }
      }
      std::string u = utf8(part);
      dl->AddText(ImVec2(x0 + visCol(l, a) * charW, ty), c, u.c_str());
    };
    for (auto& sp : spans) {
      drawPart(pos, sp.start, colour(PLAIN));
      drawPart(sp.start, sp.end, colour(sp.kind));
      pos = sp.end;
    }
    drawPart(pos, (int)s.size(), colour(PLAIN));
  }
  // caret
  if (hasFocus && std::fmod(ImGui::GetTime() - blinkStart, 1.06) < 0.62) {
    float y = win.y - sy + top + cur.line * lineH, x = x0 + visCol(cur.line, cur.col) * charW;
    dl->AddRectFilled(ImVec2(x, y + 1), ImVec2(x + std::max(1.5f, ui::s(2)), y + lineH - 1), th.accent);
  }
  if (hasFocus) app::wakeAfter(0.3);
  // ---- gutter (stays in place when scrolling sideways)
  dl->PushClipRect(win, ImVec2(win.x + gutterW, win.y + viewH), true);
  dl->AddRectFilled(win, ImVec2(win.x + gutterW, win.y + viewH), th.dark ? IM_COL32(33, 36, 42, 255) : IM_COL32(244, 245, 249, 255));
  for (int l = first; l <= last; l++) {
    float y = win.y - sy + top + l * lineH;
    bool e = errs.count(l + 1), w = warns.count(l + 1), b = bps.count(l + 1);
    if (e || w) dl->AddRectFilled(ImVec2(win.x, y), ImVec2(win.x + ui::s(4), y + lineH), e ? th.bad : th.warn);
    std::string n = std::to_string(l + 1);
    float tw = ImGui::CalcTextSize(n.c_str()).x;
    dl->AddText(ImVec2(win.x + gutterW - tw - ui::s(8), y + (lineH - ImGui::GetTextLineHeight()) / 2), l == cur.line ? th.ink : th.inkSoft, n.c_str());
    if (b) dl->AddCircleFilled(ImVec2(win.x + ui::s(13), y + lineH / 2), std::min(lineH * 0.3f, ui::s(5.5f)), IM_COL32(220, 50, 50, 255));
    if (l + 1 == current) {
      float cx = win.x + ui::s(13), cy = y + lineH / 2, r = lineH * 0.3f;
      dl->AddTriangleFilled(ImVec2(cx - r, cy - r), ImVec2(cx + r, cy), ImVec2(cx - r, cy + r), IM_COL32(240, 170, 0, 255));
    }
  }
  dl->AddLine(ImVec2(win.x + gutterW - 0.5f, win.y), ImVec2(win.x + gutterW - 0.5f, win.y + viewH), th.line);
  dl->PopClipRect();
  // tooltips of the marks
  if (hoverWin && inGutter) {
    int l = (int)std::floor((mp.y - win.y + sy - top) / lineH) + 1;
    ImGui::PopFont();
    if (errs.count(l)) ui::tooltip(errs[l].c_str());
    else if (warns.count(l)) ui::tooltip(warns[l].c_str());
    else ui::tooltip("Click: breakpoint on or off");
    ImGui::PushFont(app::fontMono, 0);
  } else if (hoverWin) {
    int l = (int)std::floor((mp.y - win.y + sy - top) / lineH) + 1;
    if (errs.count(l) && mp.x > x0) { ImGui::PopFont(); ui::tooltip(errs[l].c_str()); ImGui::PushFont(app::fontMono, 0); }
  }
  ImGui::EndChild();
  ImGui::PopStyleVar();
  ImGui::PopStyleColor();
  ImGui::PopFont();
}
