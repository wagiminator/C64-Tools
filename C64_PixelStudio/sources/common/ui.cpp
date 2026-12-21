// Widgets shared by the PC tools
#include "ui.h"
#include "app.h"
#include "imgui_internal.h"
#include "misc/imgui_stdlib.h"
#include <cstring>
#include <cmath>
#include <algorithm>
#include <map>
#include <cstdio>
#include <utility>
#include <cstdlib>

namespace ui {

float s(float v) { return v * ImGui::GetStyle().FontScaleDpi; }
ImU32 alpha(ImU32 c, float a) { ImVec4 v = ImGui::ColorConvertU32ToFloat4(c); v.w *= a; return ImGui::ColorConvertFloat4ToU32(v); }
ImU32 mix(ImU32 a, ImU32 b, float t) {
  ImVec4 x = ImGui::ColorConvertU32ToFloat4(a), y = ImGui::ColorConvertU32ToFloat4(b);
  return ImGui::ColorConvertFloat4ToU32(ImVec4(x.x + (y.x - x.x) * t, x.y + (y.y - x.y) * t, x.z + (y.z - x.z) * t, x.w + (y.w - x.w) * t));
}
ImU32 hex(const char* h, float a) {
  if (*h == '#') h++;
  unsigned v = (unsigned)strtoul(h, nullptr, 16);
  if (strlen(h) == 3) v = ((v & 0xf00) << 12) | ((v & 0xf00) << 8) | ((v & 0xf0) << 8) | ((v & 0xf0) << 4) | ((v & 0xf) << 4) | (v & 0xf);
  return IM_COL32((v >> 16) & 255, (v >> 8) & 255, v & 255, (int)(a * 255));
}

// ------------------------------------------------------------------ rich text
namespace {
enum { B = 1, BIG = 2, OK = 4, WARN = 8, BAD = 16, SOFT = 32, CODE = 64, SUB = 128, SUP = 256, ACC = 512 };
struct Run { std::string t; int st; bool br; };
std::vector<Run> parse(const std::string& s) {
  std::vector<Run> out;
  int st = 0;
  std::string cur;
  auto flush = [&]() { if (!cur.empty()) { out.push_back({ cur, st, false }); cur.clear(); } };
  for (size_t i = 0; i < s.size();) {
    if (s[i] == '<') {
      size_t e = s.find('>', i);
      if (e != std::string::npos) {
        std::string tag = s.substr(i + 1, e - i - 1);
        bool close = !tag.empty() && tag[0] == '/';
        if (close) tag = tag.substr(1);
        int f = tag == "b" ? B : tag == "big" ? BIG : tag == "ok" ? OK : tag == "warn" ? WARN : tag == "bad" ? BAD :
                tag == "soft" ? SOFT : tag == "code" ? CODE : tag == "sub" ? SUB : tag == "sup" ? SUP : tag == "a" ? ACC : 0;
        if (tag == "br" || tag == "br/") { flush(); out.push_back({ "", st, true }); i = e + 1; continue; }
        if (f) { flush(); if (close) st &= ~f; else st |= f; i = e + 1; continue; }
      }
    }
    if (s[i] == '&') {
      const char* ents[][2] = { { "&lt;", "<" }, { "&gt;", ">" }, { "&amp;", "&" }, { "&nbsp;", "\xC2\xA0" } };
      bool hit = false;
      for (auto& en : ents) if (s.compare(i, strlen(en[0]), en[0]) == 0) { cur += en[1]; i += strlen(en[0]); hit = true; break; }
      if (hit) continue;
    }
    if (s[i] == '\n') { flush(); out.push_back({ "", st, true }); i++; continue; }
    cur += s[i++];
  }
  flush();
  return out;
}
ImFont* fontOf(int st) { return st & CODE ? app::fontMono : (st & (B | BIG)) ? app::fontBold : app::fontReg; }
float sizeOf(int st, float base) { float z = base; if (st & BIG) z *= 1.27f; if (st & (SUB | SUP)) z *= 0.74f; if (st & CODE) z *= 0.93f; return z; }
ImU32 colOf(int st) {
  const app::Theme& t = app::theme();
  return st & BAD ? t.bad : st & WARN ? t.warn : st & OK ? t.ok : st & ACC ? t.accent : st & SOFT ? t.inkSoft : t.ink;
}
// lays out (and optionally draws) the runs; returns the size
ImVec2 layout(const std::vector<Run>& runs, float wrap, float base, ImVec2 org, ImDrawList* dl) {
  float scale = ImGui::GetStyle().FontScaleDpi;
  float lineH = base * scale * 1.42f;
  float x = 0, y = 0, maxX = 0;
  float lineMax = lineH;
  bool atSpace = true;   // a line may only break where a space was
  for (auto& r : runs) {
    if (r.br) { y += lineMax; x = 0; lineMax = lineH; atSpace = true; continue; }
    ImFont* f = fontOf(r.st);
    float sz = sizeOf(r.st, base) * scale;
    float lh = (r.st & BIG) ? sz * 1.3f : lineH;
    float yoff = (r.st & SUB) ? base * scale * 0.42f : (r.st & SUP) ? -base * scale * 0.05f : 0;
    if (r.st & BIG) yoff = -(sz - base * scale) * 0.55f;
    // split into words, keep spaces at the end of a word
    const char* p = r.t.c_str();
    const char* end = p + r.t.size();
    while (p < end) {
      const char* q = p;
      while (q < end && *q != ' ') q++;
      while (q < end && *q == ' ') q++;
      ImVec2 ws = f->CalcTextSizeA(sz, FLT_MAX, 0, p, q);
      const char* qt = q; while (qt > p && qt[-1] == ' ') qt--;
      float wNoSp = f->CalcTextSizeA(sz, FLT_MAX, 0, p, qt).x;
      if (wrap > 0 && x > 0 && atSpace && x + wNoSp > wrap) { y += lineMax; x = 0; lineMax = lineH; }
      if (dl) {
        ImU32 c = colOf(r.st);
        if (r.st & CODE) dl->AddRectFilled(ImVec2(org.x + x - 1, org.y + y + 2), ImVec2(org.x + x + wNoSp + 2, org.y + y + lineH - 3), app::theme().code, 3);
        dl->AddText(f, sz, ImVec2(org.x + x, org.y + y + (lineH - sz) * 0.45f + yoff), c, p, qt);
        if (r.st & ACC) dl->AddLine(ImVec2(org.x + x, org.y + y + lineH - 4), ImVec2(org.x + x + wNoSp, org.y + y + lineH - 4), alpha(c, 0.6f));
      }
      x += ws.x;
      maxX = std::max(maxX, x);
      lineMax = std::max(lineMax, lh);
      atSpace = q > p && q[-1] == ' ';
      p = q;
    }
  }
  if (x > 0 || runs.empty()) y += lineMax;
  return ImVec2(maxX, y);
}
}  // namespace

ImVec2 richSize(const std::string& text, float wrap, float size) {
  return layout(parse(text), wrap, size > 0 ? size : app::fontSize, ImVec2(0, 0), nullptr);
}
void rich(const std::string& text, float wrap, float size) {
  if (wrap <= 0) wrap = ImGui::GetContentRegionAvail().x;
  auto runs = parse(text);
  float base = size > 0 ? size : app::fontSize;
  ImVec2 sz = layout(runs, wrap, base, ImVec2(0, 0), nullptr);
  ImVec2 pos = ImGui::GetCursorScreenPos();
  layout(runs, wrap, base, pos, ImGui::GetWindowDrawList());
  ImGui::Dummy(ImVec2(std::max(1.0f, sz.x), sz.y));
}
bool link(const char* text) {
  ImVec2 p = ImGui::GetCursorScreenPos();
  ImVec2 sz = ImGui::CalcTextSize(text);
  bool clicked = ImGui::InvisibleButton(text, sz);
  bool hov = ImGui::IsItemHovered();
  ImU32 c = hov ? app::theme().accentDark : app::theme().accent;
  ImGui::GetWindowDrawList()->AddText(p, c, text);
  if (hov) { ImGui::GetWindowDrawList()->AddLine(ImVec2(p.x, p.y + sz.y), ImVec2(p.x + sz.x, p.y + sz.y), c); ImGui::SetMouseCursor(ImGuiMouseCursor_Hand); }
  return clicked;
}

// ------------------------------------------------------------------ layout
void beginSidebar(float width) {
  const app::Theme& t = app::theme();
  ImGui::PushStyleColor(ImGuiCol_ChildBg, app::col4(t.surface));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(s(16), s(12)));
  ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 0);
  ImGui::BeginChild("##sidebar", ImVec2(s(width), 0), ImGuiChildFlags_AlwaysUseWindowPadding, 0);
  ImGui::PushItemWidth(-1);
}
void endSidebar() {
  ImGui::PopItemWidth();
  ImGui::Dummy(ImVec2(0, s(8)));
  ImVec2 a = ImGui::GetWindowPos(), sz = ImGui::GetWindowSize();
  ImGui::EndChild();
  ImGui::GetWindowDrawList()->AddLine(ImVec2(a.x + sz.x - 0.5f, a.y), ImVec2(a.x + sz.x - 0.5f, a.y + sz.y), app::theme().line);
  ImGui::PopStyleVar(2);
  ImGui::PopStyleColor();
  ImGui::SameLine(0, 0);
}
void section(const char* title, bool first) {
  if (!first) ImGui::Dummy(ImVec2(0, s(8)));
  ImGui::PushFont(app::fontBold, 12.0f);
  ImGui::PushStyleColor(ImGuiCol_Text, app::col4(app::theme().inkSoft));
  std::string u = title; for (auto& c : u) c = (char)toupper((unsigned char)c);
  ImGui::TextUnformatted(u.c_str());
  ImGui::PopStyleColor();
  ImGui::PopFont();
  ImVec2 p = ImGui::GetCursorScreenPos();
  ImGui::GetWindowDrawList()->AddLine(ImVec2(p.x, p.y - s(3)), ImVec2(p.x + ImGui::GetContentRegionAvail().x, p.y - s(3)), app::theme().line);
  ImGui::Dummy(ImVec2(0, s(1)));
}
bool beginView(bool scroll, bool pad) {
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, pad ? ImVec2(s(20), s(16)) : ImVec2(0, 0));
  ImGui::PushStyleColor(ImGuiCol_ChildBg, app::col4(app::theme().bg));
  bool r = ImGui::BeginChild("##view", ImVec2(0, 0), pad ? ImGuiChildFlags_AlwaysUseWindowPadding : 0,
                             scroll ? 0 : (ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse));
  return r;
}
void endView() {
  ImGui::EndChild();
  ImGui::PopStyleColor();
  ImGui::PopStyleVar();
}
void beginToolbar() {
  const app::Theme& t = app::theme();
  ImGui::PushStyleColor(ImGuiCol_ChildBg, app::col4(t.surface));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(s(12), s(7)));
  ImGui::BeginChild("##toolbar", ImVec2(0, ImGui::GetFrameHeight() + s(14)), ImGuiChildFlags_AlwaysUseWindowPadding,
                    ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
  ImGui::AlignTextToFramePadding();
}
void endToolbar() {
  ImVec2 a = ImGui::GetWindowPos(), sz = ImGui::GetWindowSize();
  ImGui::EndChild();
  ImGui::GetWindowDrawList()->AddLine(ImVec2(a.x, a.y + sz.y - 0.5f), ImVec2(a.x + sz.x, a.y + sz.y - 0.5f), app::theme().line);
  ImGui::PopStyleVar();
  ImGui::PopStyleColor();
}
void toolbarHint(const char* hint) {
  float hw = ImGui::CalcTextSize(hint).x;
  ImGui::SameLine();
  if (ImGui::GetContentRegionAvail().x > hw + s(10)) {
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - hw);
    ImGui::TextDisabled("%s", hint);
  } else ImGui::NewLine();
}
void emptyState(const char* title, const char* text, const char* button, bool* clicked) {
  ImVec2 av = ImGui::GetContentRegionAvail();
  float w = std::min(av.x - s(40), s(440));
  float h = s(30) + richSize(text, w).y + (button ? s(50) : 0);
  ImVec2 p0 = ImGui::GetCursorPos();
  ImGui::SetCursorPos(ImVec2(p0.x + (av.x - w) * 0.5f, p0.y + std::max(s(20), (av.y - h) * 0.42f)));
  ImGui::BeginGroup();
  ImGui::PushFont(app::fontBold, 19.0f);
  float tw = ImGui::CalcTextSize(title).x;
  ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (w - tw) * 0.5f);
  ImGui::PushStyleColor(ImGuiCol_Text, app::col4(app::theme().ink));
  ImGui::TextUnformatted(title);
  ImGui::PopStyleColor();
  ImGui::PopFont();
  ImVec2 ts = richSize("<soft>" + std::string(text) + "</soft>", w);
  float x0 = ImGui::GetCursorPosX();
  ImGui::SetCursorPosX(x0 + (w - ts.x) * 0.5f);
  rich("<soft>" + std::string(text) + "</soft>", w);
  if (button) {
    ImGui::Dummy(ImVec2(0, s(6)));
    float bw = ImGui::CalcTextSize(button).x + s(40);
    ImGui::SetCursorPosX(x0 + (w - bw) * 0.5f);
    bool c = ui::button(button, true, bw);
    if (clicked) *clicked = c;
  }
  ImGui::EndGroup();
}

// ------------------------------------------------------------------ cards
static std::vector<ImDrawListSplitter> splitters;
static std::vector<ImVec2> cardStart;
static std::vector<float> cardWidth;
bool beginCard(const char* id, const char* title, const char* lead, float width) {
  ImGui::PushID(id);
  if (width <= 0) width = ImGui::GetContentRegionAvail().x;
  ImDrawList* dl = ImGui::GetWindowDrawList();
  splitters.emplace_back();
  splitters.back().Split(dl, 2);
  splitters.back().SetCurrentChannel(dl, 1);
  ImVec2 p = ImGui::GetCursorScreenPos();
  cardStart.push_back(p);
  cardWidth.push_back(width);
  float pad = s(16);
  ImGui::SetCursorScreenPos(ImVec2(p.x + pad, p.y + s(13)));
  ImGui::BeginGroup();
  ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
  ImGui::PushItemWidth(width - 2 * pad);
  ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + width - 2 * pad);
  if (title && *title) heading(title);
  if (lead && *lead) { note(lead); ImGui::Dummy(ImVec2(0, s(2))); }
  return true;
}
void endCard() {
  ImGui::PopTextWrapPos();
  ImGui::PopItemWidth();
  ImGui::PopStyleColor();
  ImGui::EndGroup();
  ImVec2 p = cardStart.back(); float w = cardWidth.back();
  cardStart.pop_back(); cardWidth.pop_back();
  float bottom = ImGui::GetItemRectMax().y + s(15);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  splitters.back().SetCurrentChannel(dl, 0);
  const app::Theme& t = app::theme();
  float r = s(8);
  if (!t.dark) {
    dl->AddRectFilled(ImVec2(p.x, p.y + s(2)), ImVec2(p.x + w, bottom + s(3)), IM_COL32(20, 30, 60, 10), r);
    dl->AddRectFilled(ImVec2(p.x, p.y + s(1)), ImVec2(p.x + w, bottom + s(1)), IM_COL32(20, 30, 60, 14), r);
  }
  dl->AddRectFilled(p, ImVec2(p.x + w, bottom), t.surface, r);
  if (t.dark) dl->AddRect(p, ImVec2(p.x + w, bottom), t.line, r);
  splitters.back().Merge(dl);
  splitters.pop_back();
  ImGui::SetCursorScreenPos(p);
  ImGui::Dummy(ImVec2(w, bottom - p.y));
  ImGui::PopID();
}
void heading(const char* text, float size) {
  ImGui::PushFont(app::fontBold, size > 0 ? size : 18.0f);
  ImGui::PushStyleColor(ImGuiCol_Text, app::col4(app::theme().brand));
  ImGui::TextUnformatted(text);
  ImGui::PopStyleColor();
  ImGui::PopFont();
}
void subheading(const char* text) {
  ImGui::Dummy(ImVec2(0, s(3)));
  ImGui::PushFont(app::fontBold, 14.0f);
  ImGui::TextUnformatted(text);
  ImGui::PopFont();
}
void note(const std::string& text) { rich("<soft>" + text + "</soft>", 0, 14.0f); }

// ------------------------------------------------------------------ fields
namespace {
struct Grid { float x0, w, colW, rowY, rowH, fieldW; int cols, col; bool active; };
std::vector<Grid> grids;
float defaultFieldWidth() {
  if (!grids.empty() && grids.back().active) return -1;
  return ImGui::CalcItemWidth();
}
}
void beginFields(float minWidth) {
  if (minWidth <= 0) minWidth = 150;
  Grid g;
  g.x0 = ImGui::GetCursorPosX();
  g.w = ImGui::GetContentRegionAvail().x;
  float gap = s(12);
  g.cols = std::max(1, (int)((g.w + gap) / (s(minWidth) + gap)));
  g.colW = (g.w - gap * (g.cols - 1)) / g.cols;
  g.rowY = ImGui::GetCursorPosY(); g.rowH = 0; g.col = 0; g.active = false;
  grids.push_back(g);
}
void nextField(int span) {
  IM_ASSERT(!grids.empty() && "nextField() without beginFields()");
  if (grids.empty()) return;
  Grid& g = grids.back();
  float gap = s(12);
  if (g.active) {
    g.rowH = std::max(g.rowH, ImGui::GetItemRectMax().y - ImGui::GetWindowPos().y + ImGui::GetScrollY() - g.rowY);
    ImGui::EndGroup();
    g.rowH = std::max(g.rowH, ImGui::GetItemRectMax().y - ImGui::GetWindowPos().y + ImGui::GetScrollY() - g.rowY);
  }
  span = std::min(span, g.cols);
  if (g.col + span > g.cols) { g.rowY += g.rowH + s(6); g.rowH = 0; g.col = 0; }
  ImGui::SetCursorPos(ImVec2(g.x0 + g.col * (g.colW + gap), g.rowY));
  g.col += span;
  ImGui::BeginGroup();
  g.fieldW = g.colW * span + gap * (span - 1);
  g.active = true;
}
void endFields() {
  Grid& g = grids.back();
  if (g.active) {
    ImGui::EndGroup();
    g.rowH = std::max(g.rowH, ImGui::GetItemRectMax().y - ImGui::GetWindowPos().y + ImGui::GetScrollY() - g.rowY);
  }
  ImGui::SetCursorPos(ImVec2(g.x0, g.rowY + g.rowH + s(4)));
  grids.pop_back();
  ImGui::Dummy(ImVec2(0, 0));
}
static float itemW(float width) {
  if (width > 0) return width;
  if (!grids.empty() && grids.back().active) return grids.back().fieldW;
  return ImGui::CalcItemWidth();
}
void label(const char* l) {
  if (!l || !*l) return;
  std::string t = l;
  size_t hh = t.find("##"); if (hh != std::string::npos) t = t.substr(0, hh);
  if (t.empty()) return;
  ImGui::PushFont(app::fontBold, 13.0f);
  rich(t, 0, 13.0f);
  ImGui::PopFont();
  ImGui::SetCursorPosY(ImGui::GetCursorPosY() - s(5));
}
bool field(const char* l, std::string& v, const char* unit, float width, bool bad, const char* hint) {
  ImGui::PushID(l);
  label(l);
  float w = itemW(width);
  const app::Theme& t = app::theme();
  float uw = 0;
  if (unit && *unit) uw = std::max(s(34), ImGui::CalcTextSize(unit).x + s(14));
  if (bad) { ImGui::PushStyleColor(ImGuiCol_Border, app::col4(t.bad)); ImGui::PushStyleColor(ImGuiCol_FrameBg, app::col4(t.badBg)); }
  ImGui::SetNextItemWidth(w - uw);
  bool ch = hint ? ImGui::InputTextWithHint("##v", hint, &v) : ImGui::InputText("##v", &v);
  if (bad) ImGui::PopStyleColor(2);
  if (uw > 0) {
    ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 ua(b.x - 1, a.y), ub(b.x + uw, b.y);
    dl->AddRectFilled(ua, ub, t.surface2, ImGui::GetStyle().FrameRounding, ImDrawFlags_RoundCornersRight);
    dl->AddRect(ua, ub, bad ? t.bad : t.line, ImGui::GetStyle().FrameRounding, ImDrawFlags_RoundCornersRight);
    ImVec2 ts = ImGui::CalcTextSize(unit);
    ImGui::PushFont(nullptr, 13.0f);
    ts = ImGui::CalcTextSize(unit);
    dl->AddText(ImVec2(ua.x + (uw - ts.x) * 0.5f, a.y + (b.y - a.y - ts.y) * 0.5f), t.inkSoft, unit);
    ImGui::PopFont();
    ImGui::SameLine(0, 0); ImGui::Dummy(ImVec2(uw, b.y - a.y));
  }
  ImGui::PopID();
  return ch;
}
static std::string fmtNum(double v) {
  char b[64]; snprintf(b, sizeof b, "%.6f", v);
  std::string t = b;
  if (t.find('.') != std::string::npos) { while (t.back() == '0') t.pop_back(); if (t.back() == '.') t.pop_back(); }
  return t == "-0" ? "0" : t;
}
static std::map<ImGuiID, std::string> numBuf;
bool number(const char* l, double& v, double lo, double hi, double def, const char* unit, float width, const char* emptyText) {
  ImGuiID id = ImGui::GetID(l);
  std::string fl = std::string(l) + "##num";
  ImGui::PushID(fl.c_str()); ImGuiID inId = ImGui::GetID("##v"); ImGui::PopID();
  bool editing = ImGui::GetActiveID() == inId;
  auto it = numBuf.find(id);
  std::string shown = (emptyText && v == def) ? "" : fmtNum(v);
  if (it == numBuf.end() || !editing) { numBuf[id] = shown; it = numBuf.find(id); }
  std::string& buf = it->second;
  field(fl.c_str(), buf, unit, width, false, emptyText && *emptyText ? emptyText : nullptr);
  bool done = ImGui::IsItemDeactivatedAfterEdit();
  if (!done) return false;
  std::string t = buf; for (auto& c : t) if (c == ',') c = '.';
  char* e; double x = strtod(t.c_str(), &e);
  bool ok = e != t.c_str();
  double nv = ok && std::isfinite(x) ? std::clamp(x, lo, hi) : def;
  buf = (emptyText && nv == def) ? "" : fmtNum(nv);
  if (nv == v) return false;
  v = nv; return true;
}
bool integer(const char* l, int& v, int lo, int hi, int def, float width, const char* emptyText) {
  double d = v;
  ImGuiID id = ImGui::GetID(l);
  (void)id;
  bool r = number(l, d, lo, hi, def, nullptr, width, emptyText);
  if (r) v = (int)std::floor(d);
  return r;
}
bool editCombo(const char* l, std::string& v, const std::vector<std::pair<std::string, std::string>>& list, float width) {
  ImGui::PushID(l);
  label(l);
  float w = itemW(width), bw = ImGui::GetFrameHeight();
  ImGui::SetNextItemWidth(w - bw + 1);
  bool ch = ImGui::InputText("##v", &v);
  ImGui::SameLine(0, 0);
  ImVec2 p = ImGui::GetCursorScreenPos(); p.x -= 1;
  ImGui::SetCursorScreenPos(p);
  if (ImGui::InvisibleButton("##dd", ImVec2(bw, bw))) ImGui::OpenPopup("##list");
  const app::Theme& t = app::theme();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  bool hov = ImGui::IsItemHovered();
  dl->AddRectFilled(p, ImVec2(p.x + bw, p.y + bw), ImGui::GetColorU32(hov ? ImGuiCol_ButtonHovered : ImGuiCol_Button), ImGui::GetStyle().FrameRounding, ImDrawFlags_RoundCornersRight);
  dl->AddRect(p, ImVec2(p.x + bw, p.y + bw), ImGui::GetColorU32(ImGuiCol_Border), ImGui::GetStyle().FrameRounding, ImDrawFlags_RoundCornersRight);
  float cx = p.x + bw * 0.5f, cy = p.y + bw * 0.5f, a = s(3.5f);
  dl->AddTriangleFilled(ImVec2(cx - a, cy - a * 0.5f), ImVec2(cx + a, cy - a * 0.5f), ImVec2(cx, cy + a * 0.6f), t.ink);
  ImGui::SetNextWindowPos(ImVec2(p.x + bw - w, p.y + bw));
  ImGui::SetNextWindowSizeConstraints(ImVec2(w, 0), ImVec2(FLT_MAX, s(320)));
  if (ImGui::BeginPopup("##list")) {
    for (auto& x : list) if (ImGui::Selectable(x.second.c_str(), x.first == v)) { v = x.first; ch = true; }
    ImGui::EndPopup();
  }
  ImGui::PopID();
  return ch;
}
bool combo(const char* l, int& idx, const std::vector<std::string>& items, float width) {
  ImGui::PushID(l);
  label(l);
  ImGui::SetNextItemWidth(itemW(width));
  bool ch = false;
  if (idx < 0 || idx >= (int)items.size()) idx = 0;
  if (ImGui::BeginCombo("##c", items.empty() ? "" : items[idx].c_str())) {
    for (int i = 0; i < (int)items.size(); i++) {
      bool sel = i == idx;
      if (ImGui::Selectable(items[i].c_str(), sel)) { idx = i; ch = true; }
      if (sel) ImGui::SetItemDefaultFocus();
    }
    ImGui::EndCombo();
  }
  ImGui::PopID();
  return ch;
}
bool check(const char* l, bool& v) {
  // checkbox with a label that wraps at the available width
  std::string t = l; size_t hh = t.find("##"); std::string id = "##c" + t;
  if (hh != std::string::npos) t = t.substr(0, hh);
  float avail = ImGui::GetContentRegionAvail().x;
  float box = ImGui::GetFrameHeight();
  ImGui::BeginGroup();
  bool r = ImGui::Checkbox(id.c_str(), &v);
  if (!t.empty()) {
    ImGui::SameLine(0, ImGui::GetStyle().ItemInnerSpacing.x);
    float w = avail - box - ImGui::GetStyle().ItemInnerSpacing.x;
    ImVec2 sz = richSize(t, w);
    float y = ImGui::GetCursorPosY();
    if (sz.y < box) ImGui::SetCursorPosY(y + (box - sz.y) * 0.5f);
    ImVec2 p = ImGui::GetCursorScreenPos();
    rich(t, w);
    if (ImGui::IsMouseHoveringRect(p, ImVec2(p.x + sz.x, p.y + sz.y)) && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) { v = !v; r = true; }
  }
  ImGui::EndGroup();
  return r;
}

bool segmented(const char* id, int& idx, const std::vector<std::string>& items, float width) {
  ImGui::PushID(id);
  const app::Theme& t = app::theme();
  float w = width > 0 ? width : 0;
  float h = ImGui::GetFrameHeight();
  float total = 0;
  std::vector<float> ws;
  for (auto& it : items) { float x = ImGui::CalcTextSize(it.c_str()).x + s(22); ws.push_back(x); total += x; }
  if (w > 0) for (auto& x : ws) x *= w / total; else w = total;
  ImVec2 p = ImGui::GetCursorScreenPos();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  float r = ImGui::GetStyle().FrameRounding;
  dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), t.surface2, r);
  dl->AddRect(p, ImVec2(p.x + w, p.y + h), t.line, r);
  bool ch = false;
  float x = p.x;
  for (int i = 0; i < (int)items.size(); i++) {
    ImGui::SetCursorScreenPos(ImVec2(x, p.y));
    ImGui::PushID(i);
    if (ImGui::InvisibleButton("##s", ImVec2(ws[i], h))) { if (idx != i) ch = true; idx = i; }
    bool hov = ImGui::IsItemHovered();
    ImGui::PopID();
    if (i == idx) dl->AddRectFilled(ImVec2(x + 2, p.y + 2), ImVec2(x + ws[i] - 2, p.y + h - 2), t.accent, r - 1);
    else if (hov) dl->AddRectFilled(ImVec2(x + 2, p.y + 2), ImVec2(x + ws[i] - 2, p.y + h - 2), t.sel, r - 1);
    ImVec2 ts = ImGui::CalcTextSize(items[i].c_str());
    dl->AddText(ImVec2(x + (ws[i] - ts.x) * 0.5f, p.y + (h - ts.y) * 0.5f), i == idx ? IM_COL32_WHITE : t.ink, items[i].c_str());
    x += ws[i];
  }
  ImGui::SetCursorScreenPos(p);
  ImGui::Dummy(ImVec2(w, h));
  ImGui::PopID();
  return ch;
}
bool button(const char* l, bool primary, float width) {
  const app::Theme& t = app::theme();
  if (primary) {
    ImGui::PushStyleColor(ImGuiCol_Button, app::col4(t.accent));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, app::col4(t.accentDark));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, app::col4(t.accentDark));
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
    ImGui::PushStyleColor(ImGuiCol_Border, app::col4(t.accentDark));
  }
  bool r = ImGui::Button(l, ImVec2(width, 0));
  if (primary) ImGui::PopStyleColor(5);
  return r;
}
bool iconButton(const char* l, const char* tip) {
  bool r = ImGui::Button(l);
  if (tip) tooltip(tip);
  return r;
}
void tooltip(const char* text) {
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort | ImGuiHoveredFlags_AllowWhenDisabled)) {
    ImGui::BeginTooltip();
    ImGui::PushTextWrapPos(s(360));
    ImGui::TextUnformatted(text);
    ImGui::PopTextWrapPos();
    ImGui::EndTooltip();
  }
}
void spinner(float r) {
  ImVec2 p = ImGui::GetCursorScreenPos();
  ImGui::Dummy(ImVec2(r * 2, r * 2));
  float a0 = (float)app::now() * 6.0f;
  ImGui::GetWindowDrawList()->PathArcTo(ImVec2(p.x + r, p.y + r), r - 2, a0, a0 + 4.2f, 24);
  ImGui::GetWindowDrawList()->PathStroke(app::theme().accent, 0, s(2.5f));
  app::animate();
}
bool navItem(const char* l, bool sel, const char* sub) {
  const app::Theme& t = app::theme();
  ImVec2 p = ImGui::GetCursorScreenPos();
  float w = ImGui::GetContentRegionAvail().x;
  float h = ImGui::GetFrameHeight() + (sub ? s(14) : s(2));
  bool c = ImGui::InvisibleButton(l, ImVec2(w, h));
  bool hov = ImGui::IsItemHovered();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  if (sel) { dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), t.sel, s(5)); dl->AddRectFilled(p, ImVec2(p.x + s(3), p.y + h), t.accent, s(2)); }
  else if (hov) dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), ui::alpha(t.sel, 0.6f), s(5));
  std::string txt = l; size_t hh = txt.find("##"); if (hh != std::string::npos) txt = txt.substr(0, hh);
  ImFont* f = sel ? app::fontBold : app::fontReg;
  float fs = 14.5f * ImGui::GetStyle().FontScaleDpi;
  dl->AddText(f, fs, ImVec2(p.x + s(12), p.y + (sub ? s(4) : (h - fs) * 0.5f)), sel ? t.accent : t.ink, txt.c_str());
  if (sub) dl->AddText(app::fontReg, 12.0f * ImGui::GetStyle().FontScaleDpi, ImVec2(p.x + s(12), p.y + s(4) + fs + s(1)), t.inkSoft, sub);
  return c;
}
void navGroup(const char* l) {
  ImGui::Dummy(ImVec2(0, s(6)));
  ImGui::PushFont(app::fontBold, 12.0f);
  ImGui::PushStyleColor(ImGuiCol_Text, app::col4(app::theme().inkSoft));
  ImGui::SetCursorPosX(ImGui::GetCursorPosX() + s(4));
  std::string u = l; for (auto& c : u) c = (char)toupper((unsigned char)c);
  ImGui::TextUnformatted(u.c_str());
  ImGui::PopStyleColor();
  ImGui::PopFont();
}

// ------------------------------------------------------------------ tables
static bool tblClickable = false, firstPending = false;
bool beginTable(const char* id, int cols, bool clickable) {
  tblClickable = clickable;
  firstPending = false;
  ImGuiTableFlags f = ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchSame | ImGuiTableFlags_PadOuterX;
  return ImGui::BeginTable(id, cols, f);
}
void header(const std::vector<const char*>& cols, const std::vector<bool>& right) {
  ImGui::TableNextRow(ImGuiTableRowFlags_Headers);
  for (size_t i = 0; i < cols.size(); i++) {
    ImGui::TableSetColumnIndex((int)i);
    ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg, app::theme().surface2);
    std::string c = std::string("<b>") + cols[i] + "</b>";
    bool r = i < right.size() && right[i];
    float w = richSize(c, 0, 13.0f).x;
    if (r) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, ImGui::GetContentRegionAvail().x - w));
    rich(c, r ? w + 2 : 0, 13.0f);
  }
  firstPending = false;
}
bool rowClicked(int row) {
  ImGui::TableNextRow();
  ImGui::TableSetColumnIndex(0);
  firstPending = true;
  if (!tblClickable) return false;
  ImVec2 p = ImGui::GetCursorPos();
  ImGui::PushID(row);
  float h = app::fontSize * ImGui::GetStyle().FontScaleDpi * 1.42f;
  bool c = ImGui::Selectable("##row", false, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap, ImVec2(0, h));
  if (ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
  ImGui::PopID();
  ImGui::SetCursorPos(p);
  return c;
}
void cell(const std::string& text, bool right, ImU32 col) {
  if (firstPending) firstPending = false; else ImGui::TableNextColumn();
  float w = 0;
  if (right) {
    w = richSize(text, 0).x;
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, ImGui::GetContentRegionAvail().x - w));
  }
  if (col) {
    ImGui::PushStyleColor(ImGuiCol_Text, app::col4(col));
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::PopStyleColor();
    std::string t = text;
    (void)p;
    const app::Theme& th = app::theme();
    const char* tag = col == th.ok ? "ok" : col == th.warn ? "warn" : col == th.bad ? "bad" : col == th.inkSoft ? "soft" : nullptr;
    if (tag) t = std::string("<") + tag + ">" + text + "</" + tag + ">";
    rich(t, right ? w + 2 : 0);
  } else rich(text, right ? w + 2 : 0);
}
void endTable() { ImGui::EndTable(); }

// ------------------------------------------------------------------ pan and zoom
void PanZoom::fit() {
  if (content.x <= 0 || content.y <= 0 || size.x <= 0 || size.y <= 0) return;
  float m = s(margin);
  zoom = std::min((size.x - 2 * m) / content.x, (size.y - 2 * m) / content.y);
  zoom = std::clamp(zoom, minZoom, maxZoom);
  ox = (size.x - content.x * zoom) * 0.5f; oy = (size.y - content.y * zoom) * 0.5f;
  fitPending = false;
}
void PanZoom::zoomBy(float f, ImVec2 at) {
  float nz = std::clamp(zoom * f, minZoom, maxZoom);
  ImVec2 c = toContent(at);
  zoom = nz;
  ox = at.x - origin.x - c.x * zoom; oy = at.y - origin.y - c.y * zoom;
}
bool PanZoom::update(const char* id, ImVec2 cs, ImVec2 vs, bool allowDrag) {
  ImVec2 av = ImGui::GetContentRegionAvail();
  if (vs.x <= 0) vs.x = av.x;
  if (vs.y <= 0) vs.y = av.y;
  vs.x = std::max(vs.x, 10.0f); vs.y = std::max(vs.y, 10.0f);
  bool changed = false;
  ImVec2 o = ImGui::GetCursorScreenPos();
  bool resized = std::fabs(vs.x - size.x) > 0.5f || std::fabs(vs.y - size.y) > 0.5f;
  if (resized && !fitPending && size.x > 0) {   // keep the centre when the view is resized
    ImVec2 c = toContent(ImVec2(origin.x + size.x * 0.5f, origin.y + size.y * 0.5f));
    origin = o; size = vs;
    ox = size.x * 0.5f - c.x * zoom; oy = size.y * 0.5f - c.y * zoom;
    changed = true;
  }
  origin = o; size = vs;
  if (cs.x != content.x || cs.y != content.y) { content = cs; }
  if (fitPending) { fit(); changed = true; }
  ImGui::InvisibleButton(id, vs, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle | ImGuiButtonFlags_MouseButtonRight);
  hovered = ImGui::IsItemHovered();
  ImGuiIO& io = ImGui::GetIO();
  if (hovered && io.MouseWheel != 0) { zoomBy(std::pow(1.18f, io.MouseWheel), io.MousePos); changed = true; }
  bool active = ImGui::IsItemActive();
  dragging = false;
  if (active && (allowDrag || ImGui::IsMouseDown(ImGuiMouseButton_Middle)) && (io.MouseDelta.x != 0 || io.MouseDelta.y != 0) &&
      (ImGui::IsMouseDragging(ImGuiMouseButton_Left, 2) || ImGui::IsMouseDown(ImGuiMouseButton_Middle) || ImGui::IsMouseDown(ImGuiMouseButton_Right))) {
    ox += io.MouseDelta.x; oy += io.MouseDelta.y; changed = true; dragging = true;
  }
  if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) { fit(); changed = true; }
  if (hovered) {
    if (ImGui::IsKeyPressed(ImGuiKey_Equal) || ImGui::IsKeyPressed(ImGuiKey_KeypadAdd)) { zoomBy(1.25f, ImVec2(origin.x + size.x / 2, origin.y + size.y / 2)); changed = true; }
    if (ImGui::IsKeyPressed(ImGuiKey_Minus) || ImGui::IsKeyPressed(ImGuiKey_KeypadSubtract)) { zoomBy(0.8f, ImVec2(origin.x + size.x / 2, origin.y + size.y / 2)); changed = true; }
    if (ImGui::IsKeyPressed(ImGuiKey_0) || ImGui::IsKeyPressed(ImGuiKey_Keypad0)) { fit(); changed = true; }
  }
  return changed;
}
void checker(ImDrawList* dl, ImVec2 a, ImVec2 b, float cell) {
  ImU32 c1 = app::theme().dark ? IM_COL32(52, 55, 62, 255) : IM_COL32(236, 237, 242, 255);
  ImU32 c2 = app::theme().dark ? IM_COL32(44, 47, 53, 255) : IM_COL32(226, 228, 235, 255);
  dl->AddRectFilled(a, b, c1);
  dl->PushClipRect(a, b, true);
  for (float y = a.y; y < b.y; y += cell)
    for (float x = a.x + (((int)((y - a.y) / cell)) & 1) * cell; x < b.x; x += 2 * cell) dl->AddRectFilled(ImVec2(x, y), ImVec2(x + cell, y + cell), c2);
  dl->PopClipRect();
}

}  // namespace ui
