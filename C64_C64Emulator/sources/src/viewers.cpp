#include "viewers.h"
#include "imgui_stdlib.h"
#include "ui.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <cstdio>

namespace {
using S = std::string;
const char* COLOURS[16] = { "black", "white", "red", "cyan", "purple", "green", "blue", "yellow", "orange", "brown", "light red", "dark grey", "grey", "light green", "light blue", "light grey" };
const int MAX_COLLECT = 512;
S hx(int v, int n) { char b[16]; snprintf(b, sizeof b, "%0*X", n, v & ((n >= 8) ? -1 : (1 << (4 * n)) - 1)); return b; }
S lowerS(S s) { for (auto& c : s) c = (char)tolower((unsigned char)c); return s; }
uint32_t rgbaOf(uint32_t rgb) { return 0xFF000000u | ((rgb & 0xFF) << 16) | (rgb & 0xFF00) | ((rgb >> 16) & 0xFF); }
ImU32 colOf(int c) { uint32_t v = VIC6569::PALETTE[c & 15]; return IM_COL32((v >> 16) & 255, (v >> 8) & 255, v & 255, 255); }
S keyOf(const Sprite& s) {
  S k = s.mc ? "m" + std::to_string(s.col) + "." + std::to_string(s.mc0) + "." + std::to_string(s.mc1) : "h" + std::to_string(s.col);
  for (int i = 0; i < 63; i++) k += hx(s.data[i], 2);
  return k;
}
// draw a sprite into RGBA pixels; bg < 0: transparent
void paint(std::vector<uint32_t>& px, int w, int ox, int oy, const Sprite& s, int scale, int bg) {
  uint32_t cols[4] = { 0, vicRgba(s.mc0), vicRgba(s.col), vicRgba(s.mc1) }, hi = vicRgba(s.col), back = bg < 0 ? 0 : vicRgba(bg);
  for (int y = 0; y < 21; y++)
    for (int x = 0; x < 24; x++) {
      int byte = s.data[y * 3 + (x >> 3)];
      uint32_t c;
      if (s.mc) { int p = (byte >> (6 - ((x & 7) & 6))) & 3; c = p ? cols[p] : back; }
      else c = (byte & (0x80 >> (x & 7))) ? hi : back;
      if (!c) continue;
      for (int dy = 0; dy < scale; dy++) {
        size_t o = (size_t)(oy + y * scale + dy) * w + ox + x * scale;
        for (int dx = 0; dx < scale; dx++) px[o + dx] = c;
      }
    }
}
// one 8x8 character
struct CharColours { int mc, col, bg, mc1, mc2; };
void paintChar(std::vector<uint32_t>& px, int w, int ox, int oy, const uint8_t* bytes, const CharColours& o, int scale) {
  bool isMc = o.mc && o.col >= 8;
  uint32_t fg = vicRgba(isMc ? o.col & 7 : o.col), back = o.bg < 0 ? 0 : vicRgba(o.bg);
  uint32_t pal[4] = { back, vicRgba(o.mc1), vicRgba(o.mc2), fg };
  for (int y = 0; y < 8; y++) {
    int b = bytes[y];
    for (int x = 0; x < 8; x++) {
      uint32_t c = isMc ? pal[(b >> (6 - (x & 6))) & 3] : (b & (0x80 >> x)) ? fg : back;
      if (!c) continue;
      for (int dy = 0; dy < scale; dy++) {
        size_t p = (size_t)(oy + y * scale + dy) * w + ox + x * scale;
        for (int dx = 0; dx < scale; dx++) px[p + dx] = c;
      }
    }
  }
}
int screenToPetscii(int sc) {
  sc &= 0x7F;
  if (sc < 0x20) return sc + 0x40;
  if (sc < 0x40) return sc;
  if (sc < 0x60) return sc + 0x80;
  return sc + 0x40;
}
void swatch(int c) {
  ImVec2 p = ImGui::GetCursorScreenPos();
  float h = ImGui::GetTextLineHeight();
  ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(p.x, p.y + h * 0.15f), ImVec2(p.x + h * 0.7f, p.y + h * 0.85f), colOf(c), ui::s(2));
  ImGui::GetWindowDrawList()->AddRect(ImVec2(p.x, p.y + h * 0.15f), ImVec2(p.x + h * 0.7f, p.y + h * 0.85f), app::theme().line, ui::s(2));
  ImGui::Dummy(ImVec2(h * 0.7f, h));
  ImGui::SameLine(0, ui::s(4));
  ImGui::Text("%d %s", c & 15, COLOURS[c & 15]);
}
bool colourCombo(const char* id, int& v, float w) {
  ImGui::SetNextItemWidth(w);
  bool ch = false;
  S cur = std::to_string(v) + " " + COLOURS[v & 15];
  if (ImGui::BeginCombo(id, cur.c_str(), ImGuiComboFlags_HeightLarge)) {
    for (int i = 0; i < 16; i++) {
      ImGui::PushID(i);
      ImVec2 p = ImGui::GetCursorScreenPos();
      float h = ImGui::GetTextLineHeight();
      if (ImGui::Selectable("##c", v == i, 0, ImVec2(0, h))) { v = i; ch = true; }
      ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(p.x, p.y + h * 0.15f), ImVec2(p.x + h, p.y + h * 0.85f), colOf(i), ui::s(2));
      ImGui::GetWindowDrawList()->AddText(ImVec2(p.x + h + ui::s(6), p.y), ImGui::GetColorU32(ImGuiCol_Text), (std::to_string(i) + " " + COLOURS[i]).c_str());
      ImGui::PopID();
    }
    ImGui::EndCombo();
  }
  return ch;
}
void fact(const char* k, const S& v) {
  ImGui::TextColored(app::col4(app::theme().inkSoft), "%s", k);
  ImGui::SameLine(ui::s(96));
  ImGui::TextWrapped("%s", v.c_str());
}
void factLabel(const char* k) {
  ImGui::TextColored(app::col4(app::theme().inkSoft), "%s", k);
  ImGui::SameLine(ui::s(96));
}
}  // namespace

uint32_t vicRgba(int c) { return rgbaOf(VIC6569::PALETTE[c & 15]); }

void saveBytes(const S& name, const std::vector<uint8_t>& data, const char* what, const char* ext) {
  app::saveFile({ { what, ext } }, name, [data, ext](S f) {
    if (f.empty()) return;
    if (app::extLower(f) != ext) f += S(".") + ext;
    if (app::writeFile(f, data.data(), data.size())) app::toast("Saved " + app::baseName(f));
    else app::toast(app::baseName(f) + " could not be saved.", true);
  }, "export");
}
void saveText(const S& name, const S& text, const char* what, const char* ext) {
  saveBytes(name, std::vector<uint8_t>(text.begin(), text.end()), what, ext);
}
static void savePngFile(const S& name, std::vector<uint32_t> px, int w, int h) {
  auto data = std::make_shared<std::vector<uint32_t>>(std::move(px));
  app::saveFile({ { "PNG pictures", "png" } }, name, [data, w, h](S f) {
    if (f.empty()) return;
    if (app::extLower(f) != "png") f += ".png";
    if (app::savePng(f, data->data(), w, h, w * 4)) app::toast("Saved " + app::baseName(f));
    else app::toast(app::baseName(f) + " could not be saved.", true);
  }, "export");
}

// ================================================================ sprites
SpriteView::SpriteView() {
  tab = std::clamp((int)app::store::getNum("spr.tab", 0), 0, 2);
  memBank = std::clamp((int)app::store::getNum("spr.bank", -1), -1, 3);
  memMc = (int)app::store::getNum("spr.mc", 0) ? 1 : 0;
  memCol = (int)app::store::getNum("spr.col", 1) & 15;
  memMc0 = (int)app::store::getNum("spr.mc0", 11) & 15;
  memMc1 = (int)app::store::getNum("spr.mc1", 12) & 15;
  bg = std::clamp((int)app::store::getNum("spr.bg", 0), 0, 2);
  grid = app::store::getNum("spr.grid", 1) != 0;
  scale = (int)app::store::getNum("spr.scale", 4);
  if (scale != 1 && scale != 2 && scale != 4 && scale != 8) scale = 4;
}
void SpriteView::persist() {
  app::store::setNum("spr.tab", tab); app::store::setNum("spr.bank", memBank); app::store::setNum("spr.mc", memMc);
  app::store::setNum("spr.col", memCol); app::store::setNum("spr.mc0", memMc0); app::store::setNum("spr.mc1", memMc1);
  app::store::setNum("spr.bg", bg); app::store::setNum("spr.grid", grid); app::store::setNum("spr.scale", scale);
}
void SpriteView::attach(C64* m) { c64 = m; if (open) trace(true); }
void SpriteView::trace(bool on) {
  if (!c64) return;
  c64->vic.sprTrace = on;
  if (on) c64->vic.onSprites = [this](const std::vector<VIC6569::SpriteTrace>& l) { onFrame(l); };
  else c64->vic.onSprites = nullptr;
}
static Sprite fromTrace(const VIC6569::SpriteTrace& t) {
  Sprite s;
  s.n = t.n; s.addr = t.addr; memcpy(s.data, t.data, 64); s.line = t.line; s.x = t.x; s.y = t.y; s.col = t.col; s.mc = t.mc;
  s.mc0 = t.mc0; s.mc1 = t.mc1; s.xe = t.xe; s.ye = t.ye; s.behind = t.behind;
  return s;
}
void SpriteView::onFrame(const std::vector<VIC6569::SpriteTrace>& l) {
  if (!collecting) return;
  for (size_t i = 0; i < l.size() && collected.size() < (size_t)MAX_COLLECT; i++) {
    Sprite s = fromTrace(l[i]);
    S k = keyOf(s);
    auto it = collectedKeys.find(k);
    if (it != collectedKeys.end()) { collected[it->second].seen++; continue; }
    s.seen = 1; s.key = k;
    collectedKeys[k] = collected.size();
    collected.push_back(s);
  }
}
void SpriteView::setOpen(bool on) {
  open = on;
  trace(on);
  if (on && c64) { shown.clear(); for (auto& t : c64->vic.sprFrame) shown.push_back(fromTrace(t)); }
}
int SpriteView::bankNow() const { return memBank >= 0 ? memBank : c64->vicBank >> 14; }
// sprite data of a memory slot, as the VIC sees it (character ROM in banks 0 and 2)
Sprite SpriteView::slot(int n) const {
  int bank = bankNow() << 14;
  bool rom = (bank & 0x4000) == 0;
  Sprite s;
  for (int i = 0; i < 64; i++) {
    int a = n * 64 + i;
    s.data[i] = rom && (a & 0x3000) == 0x1000 ? c64->charRom[a & 0x0FFF] : c64->ram[bank | a];
  }
  s.n = -1; s.addr = bank | (n * 64); s.mc = memMc; s.col = memCol; s.mc0 = memMc0; s.mc1 = memMc1; s.slot = n;
  s.rom = rom && ((n * 64) & 0x3000) == 0x1000;
  s.key = "slot" + std::to_string(n);
  return s;
}
std::vector<Sprite> SpriteView::allForDownload() {
  if (tab == 2) { std::vector<Sprite> o; for (int n = 0; n < 256; n++) o.push_back(slot(n)); return o; }
  return list();
}
void SpriteView::say(const S& t) { msg = t; msgUntil = app::now() + 4; }
void SpriteView::png(const std::vector<Sprite>& l, int sc, const S& name) {
  int cols = std::min(8, (int)l.size()), rows = ((int)l.size() + cols - 1) / cols;
  int W = cols * 24 * sc, H = rows * 21 * sc;
  std::vector<uint32_t> px((size_t)W * H, 0);
  for (size_t i = 0; i < l.size(); i++) paint(px, W, (int)(i % cols) * 24 * sc, (int)(i / cols) * 21 * sc, l[i], sc, -1);
  savePngFile(name, std::move(px), W, H);
}
void SpriteView::bin(const std::vector<Sprite>& l, const S& name) {
  std::vector<uint8_t> o(l.size() * 64);
  for (size_t i = 0; i < l.size(); i++) memcpy(&o[i * 64], l[i].data, 64);
  saveBytes(name, o, "Raw sprite data", "bin");
}
static S spriteName(const Sprite& s) { return "sprite-" + lowerS(hx(s.addr, 4)) + (s.mc ? "-mc" : ""); }
static S spriteAsm(const Sprite& s) {
  S n = spriteName(s);
  std::replace(n.begin(), n.end(), '-', '_');
  S o = "; sprite at $" + hx(s.addr, 4) + (s.mc ? ", multicolour: colour " + std::to_string(s.col) + ", MC1 " + std::to_string(s.mc0) + ", MC2 " + std::to_string(s.mc1)
                                                 : ", hires, colour " + std::to_string(s.col)) + "\n" + n + ":\n";
  for (int y = 0; y < 21; y++) {
    S bins, hexs;
    for (int k = 0; k < 3; k++) {
      int v = s.data[y * 3 + k];
      S b;
      for (int i = 7; i >= 0; i--) b += (v >> i) & 1 ? '1' : '0';
      bins += (k ? "," : "") + S("%") + b;
      hexs += (k ? "," : "") + S("$") + hx(v, 2);
    }
    o += "        .byte " + bins + "   ; " + hexs + "\n";
  }
  o += "        .byte $" + hx(s.data[63], 2) + "   ; padding to 64 bytes\n";
  return o;
}

void SpriteView::tools(float w) {
  const auto& th = app::theme();
  float sc = ui::s(1);
  if (tab == 0) {
    if (ui::button(frozen ? "Unfreeze" : "Freeze")) { frozen = !frozen; if (!frozen) { shown.clear(); for (auto& t : c64->vic.sprFrame) shown.push_back(fromTrace(t)); } }
    ImGui::SameLine();
  } else if (tab == 1) {
    ui::check("Collect while the C64 runs", collecting);
    ImGui::SameLine();
    ImGui::BeginDisabled(collected.empty());
    if (ui::button("Clear")) { collected.clear(); collectedKeys.clear(); hasSel = false; }
    ImGui::EndDisabled();
    ImGui::SameLine();
  } else {
    ImGui::SetNextItemWidth(220 * sc);
    S cur = memBank < 0 ? "As the VIC uses it ($" + hx(c64->vicBank, 4) + ")" : "$" + hx(memBank << 14, 4) + "\xE2\x80\x93$" + hx((memBank << 14) + 0x3FFF, 4);
    if (ImGui::BeginCombo("##bank", cur.c_str())) {
      if (ImGui::Selectable(("As the VIC uses it ($" + hx(c64->vicBank, 4) + ")").c_str(), memBank < 0)) { memBank = -1; persist(); }
      for (int k = 0; k < 4; k++) if (ImGui::Selectable(("$" + hx(k << 14, 4) + "\xE2\x80\x93$" + hx((k << 14) + 0x3FFF, 4)).c_str(), memBank == k)) { memBank = k; persist(); }
      ImGui::EndCombo();
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(130 * sc);
    if (ImGui::Combo("##mode", &memMc, "Hires\0Multicolour\0")) persist();
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted("Colour"); ImGui::SameLine();
    if (colourCombo("##col", memCol, 130 * sc)) persist();
    if (memMc) {
      ImGui::SameLine(); ImGui::TextUnformatted("MC 1"); ImGui::SameLine();
      if (colourCombo("##mc0", memMc0, 130 * sc)) persist();
      ImGui::SameLine(); ImGui::TextUnformatted("MC 2"); ImGui::SameLine();
      if (colourCombo("##mc1", memMc1, 130 * sc)) persist();
    }
    if (ui::button("Colours from screen")) {
      std::vector<Sprite> pool = shown;
      if (pool.empty()) for (auto& t : c64->vic.sprFrame) pool.push_back(fromTrace(t));
      const Sprite* src = nullptr;
      for (auto& x : pool) if (x.mc) { src = &x; break; }
      if (!src) for (auto& x : pool) if (x.col) { src = &x; break; }
      if (!src && !pool.empty()) src = &pool[0];
      auto& r = c64->vic.regs;
      memMc = src ? src->mc : r[0x1C] & 1; memCol = src ? src->col : r[0x27] & 15; memMc0 = r[0x25] & 15; memMc1 = r[0x26] & 15;
      persist();
    }
    if (ImGui::IsItemHovered()) ui::tooltip("Take mode and colours from a sprite on screen");
    ImGui::SameLine();
  }
  bool any = tab == 2 || !list().empty();
  ImGui::BeginDisabled(!any);
  S base = tab == 2 ? "sprites-bank-" + lowerS(hx(bankNow() << 14, 4)) : tab == 0 ? S("sprites-frame") : S("sprites-collected");
  if (ui::button(tab == 2 ? "Bank as PNG" : "All as PNG")) { auto all = allForDownload(); if (!all.empty()) png(all, scale, base + ".png"); }
  ImGui::SameLine();
  if (ui::button(tab == 2 ? "Bank as .bin" : "All as .bin")) { auto all = allForDownload(); if (!all.empty()) bin(all, base + ".bin"); }
  ImGui::EndDisabled();
  (void)w; (void)th;
}

void SpriteView::gallery(float w, float h) {
  const auto& th = app::theme();
  auto& items = list();
  ImGui::BeginChild("##gal", ImVec2(w, h), ImGuiChildFlags_Borders, 0);
  if (items.empty()) {
    ui::note(tab == 0 ? "No sprites in the last frame." : collecting ? "Nothing collected yet. Let the C64 run a game with sprites." : "Collecting is off.");
    ImGui::EndChild();
    return;
  }
  // all thumbnails in one picture
  int cols = 16, rows = ((int)items.size() + cols - 1) / cols;
  int AW = cols * 24, AH = rows * 21;
  std::vector<uint32_t> px((size_t)AW * AH, 0);
  for (size_t i = 0; i < items.size(); i++) paint(px, AW, (int)(i % cols) * 24, (int)(i / cols) * 21, items[i], 1, -1);
  atlas.update(px.data(), AW, AH, AW * 4, false, true);
  float cardW = ui::s(116), cardH = ui::s(96), gap = ui::s(8);
  int perRow = std::max(1, (int)((ImGui::GetContentRegionAvail().x + gap) / (cardW + gap)));
  ImDrawList* dl = ImGui::GetWindowDrawList();
  for (size_t i = 0; i < items.size(); i++) {
    const Sprite& s = items[i];
    if (i % perRow) ImGui::SameLine(0, gap);
    ImGui::PushID((int)i);
    ImVec2 p = ImGui::GetCursorScreenPos();
    S k = s.key.empty() ? keyOf(s) : s.key;
    bool on = hasSel && sel.key == k;
    if (ImGui::InvisibleButton("##c", ImVec2(cardW, cardH))) { sel = s; sel.key = k; hasSel = true; }
    bool hov = ImGui::IsItemHovered();
    dl->AddRectFilled(p, ImVec2(p.x + cardW, p.y + cardH), on ? ui::alpha(th.accent, 0.25f) : hov ? th.surface2 : th.surface, ui::s(5));
    dl->AddRect(p, ImVec2(p.x + cardW, p.y + cardH), on ? th.accent : th.line, ui::s(5));
    float tw = 48 * ui::s(1), tH = 42 * ui::s(1);
    ImVec2 ta(p.x + (cardW - tw) / 2, p.y + ui::s(6));
    ui::checker(dl, ta, ImVec2(ta.x + tw, ta.y + tH), ui::s(6));
    float u0 = (float)(i % cols) * 24 / AW, v0 = (float)(i / cols) * 21 / AH;
    app::addImage(dl, atlas, ta, ImVec2(ta.x + tw, ta.y + tH), ImVec2(u0, v0), ImVec2(u0 + 24.0f / AW, v0 + 21.0f / AH));
    S cap1 = tab == 0 ? "Sprite " + std::to_string(s.n) + " \xC2\xB7 line " + std::to_string(s.line) : std::to_string(s.seen) + "\xC3\x97 seen";
    S cap2 = "$" + hx(s.addr, 4) + (s.mc ? " \xC2\xB7 MC" : "");
    float fs = ImGui::GetFontSize() * 0.8f;
    ImVec2 c1 = ImGui::CalcTextSize(cap1.c_str()), c2 = ImGui::CalcTextSize(cap2.c_str());
    dl->AddText(app::fontReg, fs, ImVec2(p.x + (cardW - c1.x * 0.8f) / 2, ta.y + tH + ui::s(4)), th.inkSoft, cap1.c_str());
    dl->AddText(app::fontReg, fs, ImVec2(p.x + (cardW - c2.x * 0.8f) / 2, ta.y + tH + ui::s(4) + fs * 1.2f), th.inkSoft, cap2.c_str());
    ImGui::PopID();
  }
  ImGui::EndChild();
}

void SpriteView::memory(float w, float h) {
  const int CW = 24 * 2 + 6, CH = 21 * 2 + 6, W = 16 * CW, H = 16 * CH;
  std::vector<uint32_t> px((size_t)W * H, 0);
  for (int n = 0; n < 256; n++) {
    Sprite s = slot(n);
    int ox = (n % 16) * CW + 3, oy = (n >> 4) * CH + 3;
    for (int y = -1; y < 43; y++)
      for (int x = -1; x < 49; x++) {
        bool on = n == memSel && (y == -1 || y == 42 || x == -1 || x == 48);
        uint32_t c = on ? 0xFF6CE4F4u : s.rom ? 0xFF5C304Au : 0xFF7C343Au;
        px[(size_t)(oy + y) * W + ox + x] = c;
      }
    paint(px, W, ox, oy, s, 2, -1);
  }
  memTex.update(px.data(), W, H, W * 4, false, true);
  float k = std::min(w / W, h / H);
  ImVec2 p = ImGui::GetCursorScreenPos();
  ImGui::InvisibleButton("##memspr", ImVec2(W * k, H * k));
  app::addImage(ImGui::GetWindowDrawList(), memTex, p, ImVec2(p.x + W * k, p.y + H * k));
  if (ImGui::IsItemClicked()) {
    ImVec2 m = ImGui::GetMousePos();
    int n = (int)((m.y - p.y) / k / CH) * 16 + (int)((m.x - p.x) / k / CW);
    if (n >= 0 && n < 256) { memSel = n; sel = slot(n); hasSel = true; }
  }
}

void SpriteView::detail(float w) {
  const auto& th = app::theme();
  ImGui::PushFont(app::fontBold, 0);
  ImGui::TextUnformatted("Selected sprite");
  ImGui::PopFont();
  float bw = std::min(w, ui::s(240)), bh = bw * 21 / 24;
  ImVec2 p = ImGui::GetCursorScreenPos();
  ImGui::Dummy(ImVec2(bw, bh));
  ImDrawList* dl = ImGui::GetWindowDrawList();
  if (bg == 0) ui::checker(dl, p, ImVec2(p.x + bw, p.y + bh), ui::s(8));
  else dl->AddRectFilled(p, ImVec2(p.x + bw, p.y + bh), bg == 1 ? IM_COL32(0, 0, 0, 255) : colOf(c64->vic.regs[0x21]));
  if (hasSel) {
    std::vector<uint32_t> px(24 * 21, 0);
    paint(px, 24, 0, 0, sel, 1, -1);
    bigTex.update(px.data(), 24, 21, 24 * 4, false, true);
    app::addImage(dl, bigTex, p, ImVec2(p.x + bw, p.y + bh));
    if (grid) {
      ImU32 g = IM_COL32(255, 255, 255, 30);
      for (int x = 0; x <= 24; x += sel.mc ? 2 : 1) dl->AddLine(ImVec2(p.x + x * bw / 24, p.y), ImVec2(p.x + x * bw / 24, p.y + bh), g);
      for (int y = 0; y <= 21; y++) dl->AddLine(ImVec2(p.x, p.y + y * bh / 21), ImVec2(p.x + bw, p.y + y * bh / 21), g);
    }
  }
  ImGui::SetNextItemWidth(ui::s(150));
  if (ImGui::Combo("##bg", &bg, "Checkerboard\0Black\0Screen colour\0")) persist();
  ImGui::SameLine();
  if (ui::check("Pixel grid", grid)) persist();
  if (!hasSel) { ui::note("Click a sprite to see it here."); return; }
  const Sprite& s = sel;
  int bank = s.addr & 0xC000, ptr = (s.addr & 0x3FFF) >> 6;
  fact("Address", "$" + hx(s.addr, 4) + "\xE2\x80\x93$" + hx(s.addr + 63, 4));
  fact("Pointer", "$" + hx(ptr, 2) + " (" + std::to_string(ptr) + ") in bank $" + hx(bank, 4));
  fact("Mode", s.mc ? "multicolour (12\xC3\x97" "21 double-wide pixels)" : "hires (24\xC3\x97" "21)");
  factLabel("Colours");
  ImGui::BeginGroup(); swatch(s.col); if (s.mc) { swatch(s.mc0); swatch(s.mc1); } ImGui::EndGroup();
  if (s.n >= 0) {
    fact("Position", "X " + std::to_string(s.x) + ", Y " + std::to_string(s.y) + (s.xe || s.ye ? S(" \xC2\xB7 expanded ") + (s.xe ? "X" : "") + (s.ye ? "Y" : "") : S()));
    fact("Shown as", "sprite " + std::to_string(s.n) + " from line " + std::to_string(s.line) + (s.behind ? ", behind the graphics" : ""));
  }
  if (s.seen) fact("Seen", std::to_string(s.seen) + (s.seen == 1 ? " frame" : " frames"));
  if (s.rom) fact("Note", "character ROM, as the VIC sees it");
  ImGui::Dummy(ImVec2(0, ui::s(4)));
  ImGui::PushFont(app::fontBold, 0); ImGui::TextUnformatted("Save"); ImGui::PopFont();
  ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted("Size"); ImGui::SameLine();
  int si = scale == 1 ? 0 : scale == 2 ? 1 : scale == 4 ? 2 : 3;
  ImGui::SetNextItemWidth(ui::s(120));
  if (ImGui::Combo("##scale", &si, "1\xC3\x97 (24\xC3\x97" "21)\0" "2\xC3\x97\0" "4\xC3\x97\0" "8\xC3\x97\0")) { scale = 1 << si; persist(); }
  if (ui::button("PNG")) png({ s }, scale, spriteName(s) + ".png");
  ImGui::SameLine();
  if (ui::button("Raw (.bin)")) bin({ s }, spriteName(s) + ".bin");
  if (ImGui::IsItemHovered()) ui::tooltip("63 bytes of sprite data plus one padding byte");
  ImGui::SameLine();
  if (ui::button("Source (.asm)")) saveText(spriteName(s) + ".asm", spriteAsm(s), "Assembler source", "asm");
  if (ui::button("Copy as .byte")) { ImGui::SetClipboardText(spriteAsm(s).c_str()); say("Copied to the clipboard."); }
  if (!msg.empty() && app::now() < msgUntil) ImGui::TextColored(app::col4(th.ok), "%s", msg.c_str());
}

void SpriteView::draw(float w, float h) {
  if (!c64) return;
  if (!c64->vic.sprTrace) trace(true);              // a reset switched it off
  if (app::now() - lastPoll > 0.3) {
    lastPoll = app::now();
    if (!frozen) { shown.clear(); for (auto& t : c64->vic.sprFrame) shown.push_back(fromTrace(t)); }
    if (tab == 2 && hasSel && sel.slot >= 0) sel = slot(sel.slot);
  }
  S ct = "Collected" + (collected.empty() ? S() : " (" + std::to_string(collected.size()) + ")");
  int t = tab;
  if (ui::segmented("##sprtab", t, { "On screen", ct, "Memory" }, ui::s(380))) { tab = t; persist(); }
  tools(w);
  float dw = std::clamp(w * 0.36f, ui::s(260), ui::s(340)), mw = w - dw - ui::s(14);
  float gh = h - ImGui::GetCursorPosY() - ImGui::GetTextLineHeightWithSpacing() * 3 - ui::s(10);
  ImGui::BeginGroup();
  if (tab == 2) memory(mw, std::max(ui::s(200), gh)); else gallery(mw, std::max(ui::s(200), gh));
  S foot = tab == 0 ? "Every sprite the VIC fetched in the last frame, also sprites reused further down the screen (multiplexing). Freeze keeps the frame to pick from."
         : tab == 1 ? "Every different sprite image since the viewer was opened (up to 512), with its colours. Play the game to gather its animation frames."
                    : "All 256 sprite slots of bank $" + hx(bankNow() << 14, 4) + "; the number of a slot is the value for the sprite pointer. Slots $40\xE2\x80\x93$7F in banks 0 and 2 show the character ROM, as the VIC sees it.";
  ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + mw);
  ImGui::TextColored(app::col4(app::theme().inkSoft), "%s", foot.c_str());
  ImGui::PopTextWrapPos();
  ImGui::EndGroup();
  ImGui::SameLine(0, ui::s(14));
  ImGui::BeginGroup();
  detail(dw);
  ImGui::EndGroup();
}

// ================================================================ characters
CharView::CharView() {
  tab = std::clamp((int)app::store::getNum("chr.tab", 0), 0, 1);
  memBank = (int)app::store::getNum("chr.bank", 0) & 3; memBase = (int)app::store::getNum("chr.base", 2) & 7;
  memMc = (int)app::store::getNum("chr.mc", 0) ? 1 : 0; memCol = (int)app::store::getNum("chr.col", 14) & 15;
  memBg = (int)app::store::getNum("chr.bg", 6) & 15; memMc1 = (int)app::store::getNum("chr.mc1", 1) & 15; memMc2 = (int)app::store::getNum("chr.mc2", 2) & 15;
  marks = app::store::getNum("chr.marks", 1) != 0; grid = app::store::getNum("chr.grid", 1) != 0;
  scale = (int)app::store::getNum("chr.scale", 2); if (scale != 1 && scale != 2 && scale != 4 && scale != 8) scale = 2;
  transparent = app::store::getNum("chr.transp", 0) != 0;
}
void CharView::persist() {
  app::store::setNum("chr.tab", tab); app::store::setNum("chr.bank", memBank); app::store::setNum("chr.base", memBase);
  app::store::setNum("chr.mc", memMc); app::store::setNum("chr.col", memCol); app::store::setNum("chr.bg", memBg);
  app::store::setNum("chr.mc1", memMc1); app::store::setNum("chr.mc2", memMc2); app::store::setNum("chr.marks", marks);
  app::store::setNum("chr.grid", grid); app::store::setNum("chr.scale", scale); app::store::setNum("chr.transp", transparent);
}
void CharView::attach(C64* m) { c64 = m; if (open && c64) c64->vic.chrTrace = true; }
void CharView::setOpen(bool on) {
  open = on;
  if (c64) c64->vic.chrTrace = on;
  if (on && c64) segs = c64->vic.chrFrame;
}
bool CharView::current(Set& cs) const {
  if (tab == 1) {
    cs.addr = (memBank << 14) | (memBase << 11);
    cs.rom = !(memBank & 1) && (memBase == 2 || memBase == 3);
    cs.romOff = memBase == 3 ? 0x800 : 0;
    cs.o = { memMc, memCol, memBg, memMc1, memMc2 };
    cs.hasUse = false;
    return true;
  }
  if (segIdx >= (int)segs.size()) return false;
  const auto& s = segs[segIdx];
  int mc = (s.mode & 0x10) ? 1 : 0;
  cs.ecm = (s.mode & 0x40) != 0; cs.bmm = (s.mode & 0x20) != 0;
  cs.r0 = std::max(0, (int)std::floor((s.from - 0x30 - s.ys) / 8.0)); cs.r1 = std::min(24, (int)std::floor((s.to - 0x30 - s.ys) / 8.0));
  cs.used.assign(256, 0); cs.perChar.assign(256, -1);
  int counts[16] = {};
  for (int row = cs.r0; row <= cs.r1; row++)
    for (int col = 0; col < 40; col++) {
      int i = row * 40 + col, code = c64->ram[(s.scr + i) & 0xFFFF], cr = c64->colorRam[i] & 15;
      if (cs.ecm) code &= 0x3F;
      cs.used[code]++; counts[cr]++;
      if (cs.perChar[code] < 0) cs.perChar[code] = cr;
    }
  int common = 0;
  for (int k = 1; k < 16; k++) if (counts[k] > counts[common]) common = k;
  cs.addr = s.chr; cs.rom = s.rom; cs.romOff = s.chr & 0x0800;
  cs.o = { mc, common, s.cols & 15, (s.cols >> 4) & 15, (s.cols >> 8) & 15 };
  cs.hasUse = true; cs.seg = s;
  return true;
}
void CharView::glyph(const Set& cs, int code, uint8_t out[8]) const {
  for (int y = 0; y < 8; y++) {
    int a = code * 8 + y;
    out[y] = cs.rom ? c64->charRom[(cs.romOff + a) & 0x0FFF] : c64->ram[(cs.addr + a) & 0xFFFF];
  }
}
CharView::Colours CharView::coloursFor(const Set& cs, int code, bool transp) const {
  Colours o = cs.o;
  if (cs.hasUse && cs.perChar[code] >= 0) o.col = cs.perChar[code];
  o.transparent = transp;
  return o;
}
S CharView::baseName(const Set& cs) const { return "charset-" + lowerS(hx(cs.rom ? 0xD000 + cs.romOff : cs.addr, 4)); }
void CharView::say(const S& t) { msg = t; msgUntil = app::now() + 4; }
void CharView::png(const Set& cs, const std::vector<int>& codes, int perRow, int sc, const S& name) {
  int rows = ((int)codes.size() + perRow - 1) / perRow;
  int W = std::min(perRow, (int)codes.size()) * 8 * sc, H = rows * 8 * sc;
  std::vector<uint32_t> px((size_t)W * H, 0);
  for (size_t i = 0; i < codes.size(); i++) {
    uint8_t g[8]; glyph(cs, cs.ecm ? codes[i] & 0x3F : codes[i], g);
    Colours o = coloursFor(cs, codes[i], transparent);
    paintChar(px, W, (int)(i % perRow) * 8 * sc, (int)(i / perRow) * 8 * sc, g, { o.mc, o.col, o.transparent ? -1 : o.bg, o.mc1, o.mc2 }, sc);
  }
  savePngFile(name, std::move(px), W, H);
}
S CharView::asmOf(const Set& cs, const std::vector<int>& codes) const {
  S o = "; character set at $" + hx(cs.rom ? 0xD000 + cs.romOff : cs.addr, 4) + (cs.rom ? " (character ROM)" : "") + "\n";
  for (int code : codes) {
    uint8_t g[8]; glyph(cs, code, g);
    o += "        .byte ";
    for (int i = 0; i < 8; i++) o += (i ? "," : "") + S("$") + hx(g[i], 2);
    o += "   ; $" + hx(code, 2) + "\n";
  }
  return o;
}

void CharView::draw(float w, float h) {
  if (!c64) return;
  const auto& th = app::theme();
  if (!c64->vic.chrTrace) c64->vic.chrTrace = true;
  if (app::now() - lastPoll > 0.4) {
    lastPoll = app::now();
    if (tab == 0 && !frozen) { segs = c64->vic.chrFrame; if (segIdx >= (int)segs.size()) segIdx = 0; }
  }
  int t = tab;
  if (ui::segmented("##chrtab", t, { "In use", "Memory" }, ui::s(260))) { tab = t; persist(); }
  Set cs;
  bool has = current(cs);
  float sc1 = ui::s(1);
  // tools
  if (tab == 0) {
    if (ui::check("Mark characters on the screen", marks)) persist();
    ImGui::SameLine();
    if (ui::button(frozen ? "Unfreeze" : "Freeze")) { frozen = !frozen; if (!frozen) segs = c64->vic.chrFrame; }
    ImGui::SameLine();
    ImGui::BeginDisabled(!has);
    if (ui::button("Change colours") && has) {
      int addr = cs.rom ? (cs.addr & 0xC000) | 0x1000 | cs.romOff : cs.addr;
      memBank = addr >> 14; memBase = (addr >> 11) & 7;
      memMc = cs.o.mc; memCol = cs.o.col; memBg = cs.o.bg; memMc1 = cs.o.mc1; memMc2 = cs.o.mc2;
      tab = 1; persist();
    }
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ui::tooltip("Open this character set in the Memory view, with these colours, to change them");
    // the character sets of the screen
    if (segs.empty()) ui::note("The screen shows no text lines right now (blank screen or border only).");
    for (size_t i = 0; i < segs.size(); i++) {
      const auto& s = segs[i];
      if (i) ImGui::SameLine();
      S mode = (s.mode & 0x20) ? "bitmap" : (s.mode & 0x40) ? "extended colour" : (s.mode & 0x10) ? "multicolour" : "hires";
      S l = "$" + hx(s.chr, 4) + (s.rom ? " ROM" : "") + "  lines " + std::to_string(s.from) + "\xE2\x80\x93" + std::to_string(s.to) + " \xC2\xB7 " + mode + "##seg" + std::to_string(i);
      if ((int)i == segIdx) ImGui::PushStyleColor(ImGuiCol_Button, app::col4(ui::alpha(th.accent, 0.35f)));
      if (ImGui::Button(l.c_str())) segIdx = (int)i;
      if ((int)i == segIdx) ImGui::PopStyleColor();
    }
  } else {
    ImGui::SetNextItemWidth(130 * sc1);
    S bl = "Bank $" + hx(memBank << 14, 4);
    if (ImGui::BeginCombo("##cbank", bl.c_str())) {
      for (int k = 0; k < 4; k++) if (ImGui::Selectable(("Bank $" + hx(k << 14, 4)).c_str(), memBank == k)) { memBank = k; persist(); }
      ImGui::EndCombo();
    }
    ImGui::SameLine();
    auto baseName2 = [this](int b) {
      int a = (memBank << 14) | (b << 11);
      bool rom = !(memBank & 1) && (b == 2 || b == 3);
      return "$" + hx(a, 4) + (rom ? S(" (ROM, ") + (b == 2 ? "upper case" : "lower case") + ")" : S());
    };
    ImGui::SetNextItemWidth(220 * sc1);
    if (ImGui::BeginCombo("##cbase", baseName2(memBase).c_str())) {
      for (int b = 0; b < 8; b++) if (ImGui::Selectable(baseName2(b).c_str(), memBase == b)) { memBase = b; persist(); }
      ImGui::EndCombo();
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(130 * sc1);
    if (ImGui::Combo("##cmode", &memMc, "Hires\0Multicolour\0")) persist();
    ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted("Colour"); ImGui::SameLine();
    if (colourCombo("##ccol", memCol, 130 * sc1)) persist();
    ImGui::SameLine(); ImGui::TextUnformatted("Background"); ImGui::SameLine();
    if (colourCombo("##cbg", memBg, 130 * sc1)) persist();
    if (memMc) {
      ImGui::SameLine(); ImGui::TextUnformatted("MC 1"); ImGui::SameLine();
      if (colourCombo("##cmc1", memMc1, 130 * sc1)) persist();
      ImGui::SameLine(); ImGui::TextUnformatted("MC 2"); ImGui::SameLine();
      if (colourCombo("##cmc2", memMc2, 130 * sc1)) persist();
    }
    has = current(cs);
  }
  float dw = std::clamp(w * 0.38f, ui::s(280), ui::s(360)), mw = w - dw - ui::s(14);
  // the grid of 256 characters
  ImGui::BeginGroup();
  const int CELL = 8 * 3 + 4, W = 16 * CELL;
  int nUsed = 0;
  if (has) {
    std::vector<uint32_t> px((size_t)W * W, 0);
    for (int code = 0; code < 256; code++) {
      int ox = (code % 16) * CELL + 2, oy = (code >> 4) * CELL + 2;
      bool isSel = code == sel;
      for (int y = -2; y < 26; y++)
        for (int x = -2; x < 26; x++) {
          if (y >= 0 && y < 24 && x >= 0 && x < 24) continue;
          if (!isSel && (y < -1 || y > 24 || x < -1 || x > 24)) continue;
          px[(size_t)(oy + y) * W + ox + x] = isSel ? 0xFF6CE4F4u : 0xFF7C343Au;
        }
      uint8_t g[8]; glyph(cs, cs.ecm ? code & 0x3F : code, g);
      Colours o = coloursFor(cs, code, false);
      paintChar(px, W, ox, oy, g, { o.mc, o.col, o.bg, o.mc1, o.mc2 }, 3);
      bool unused = cs.hasUse && !cs.used[code];
      if (cs.hasUse && !unused) nUsed++;
      if (unused && marks)
        for (int yy = 0; yy < 24; yy++)
          for (int xx = 0; xx < 24; xx++) {
            uint32_t& q = px[(size_t)(oy + yy) * W + ox + xx];
            int r = q & 255, gg = (q >> 8) & 255, b = (q >> 16) & 255;
            r = (int)(r * 0.3 + 0x22 * 0.7); gg = (int)(gg * 0.3 + 0x1e * 0.7); b = (int)(b * 0.3 + 0x52 * 0.7);
            q = 0xFF000000u | (b << 16) | (gg << 8) | r;
          }
    }
    gridTex.update(px.data(), W, W, W * 4, false, true);
    float k = std::max(1.0f, std::min(mw, h - ImGui::GetCursorPosY() - ui::s(70)) / W);
    k = std::min(k, mw / W);
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##chrgrid", ImVec2(W * k, W * k));
    app::addImage(ImGui::GetWindowDrawList(), gridTex, p, ImVec2(p.x + W * k, p.y + W * k));
    if (ImGui::IsItemClicked()) {
      ImVec2 m = ImGui::GetMousePos();
      int code = (int)((m.y - p.y) / k / CELL) * 16 + (int)((m.x - p.x) / k / CELL);
      if (code >= 0 && code < 256) { sel = code; gridFocus = true; }
    } else if (ImGui::IsMouseClicked(0)) gridFocus = false;
    if (gridFocus) {
      int d = ImGui::IsKeyPressed(ImGuiKey_RightArrow) ? 1 : ImGui::IsKeyPressed(ImGuiKey_LeftArrow) ? -1 : ImGui::IsKeyPressed(ImGuiKey_DownArrow) ? 16 : ImGui::IsKeyPressed(ImGuiKey_UpArrow) ? -16 : 0;
      if (d) sel = ((sel < 0 ? 0 : sel + d) + 256) % 256;
    }
    S foot;
    if (tab == 0) {
      foot = "Character set at $" + hx(cs.addr, 4) + (cs.rom ? " (character ROM)" : "") + " for screen rows " + std::to_string(cs.r0 + 1) + "\xE2\x80\x93" + std::to_string(cs.r1 + 1) +
             " (screen at $" + hx(cs.seg.scr, 4) + "). The screen uses " + std::to_string(nUsed) + " of " + (cs.ecm ? "64" : "256") + " characters" + (marks ? "; the others are dimmed" : "") + "." +
             (cs.bmm ? " These lines are in bitmap mode and do not use the character set." : "") +
             (cs.ecm ? " Extended colour mode: only the first 64 characters, the top two bits of a code choose the background." : "") +
             " Characters show in the colour of their first place on the screen.";
    } else {
      foot = "Character set at $" + hx(cs.addr, 4) + (cs.rom ? S(", where the VIC sees the character ROM (") + (cs.romOff ? "lower" : "upper") + " case)" : S()) +
             ". In multicolour, characters with a colour of 8 or more are multicolour, the others hires.";
    }
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + mw);
    ImGui::TextColored(app::col4(th.inkSoft), "%s", foot.c_str());
    ImGui::PopTextWrapPos();
  }
  ImGui::Dummy(ImVec2(mw, 0));
  ImGui::EndGroup();
  ImGui::SameLine(0, ui::s(14));
  // detail
  ImGui::BeginGroup();
  ImGui::PushFont(app::fontBold, 0); ImGui::TextUnformatted("Selected character"); ImGui::PopFont();
  if (!has || sel < 0) ui::note("Click a character to see it here.");
  else {
    int code = sel;
    uint8_t g[8]; glyph(cs, cs.ecm ? code & 0x3F : code, g);
    Colours o = coloursFor(cs, code, false);
    std::vector<uint32_t> px(64, 0);
    paintChar(px, 8, 0, 0, g, { o.mc, o.col, o.bg, o.mc1, o.mc2 }, 1);
    bigTex.update(px.data(), 8, 8, 32, false, true);
    float bs = ui::s(160);
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(bs, bs));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    app::addImage(dl, bigTex, p, ImVec2(p.x + bs, p.y + bs));
    if (grid) {
      ImU32 gc = IM_COL32(255, 255, 255, 36);
      int stp = o.mc && o.col >= 8 ? 2 : 1;
      for (int x = 0; x <= 8; x += stp) dl->AddLine(ImVec2(p.x + x * bs / 8, p.y), ImVec2(p.x + x * bs / 8, p.y + bs), gc);
      for (int y = 0; y <= 8; y++) dl->AddLine(ImVec2(p.x, p.y + y * bs / 8), ImVec2(p.x + bs, p.y + y * bs / 8), gc);
    }
    ImGui::SameLine(0, ui::s(12));
    ImGui::BeginGroup();
    ImGui::PushFont(app::fontMono, 0);
    for (int y = 0; y < 8; y++) {
      S b;
      for (int i = 7; i >= 0; i--) b += (g[y] >> i) & 1 ? '1' : '0';
      ImGui::Text("%s $%s", b.c_str(), hx(g[y], 2).c_str());
    }
    ImGui::PopFont();
    ImGui::EndGroup();
    if (ui::check("Pixel grid", grid)) persist();
    int at = cs.addr + code * 8;
    fact("Screen code", "$" + hx(code, 2) + " (" + std::to_string(code) + ")" + (code >= 128 ? ", reversed" : ""));
    fact("PETSCII", "$" + hx(screenToPetscii(code), 2) + (code >= 128 ? " with RVS ON" : ""));
    fact("Data", cs.rom ? "character ROM $" + hx(0xD000 + cs.romOff + code * 8, 4) : "$" + hx(at, 4) + "\xE2\x80\x93$" + hx(at + 7, 4));
    factLabel("Colour");
    ImGui::BeginGroup();
    swatch(o.mc && o.col >= 8 ? o.col & 7 : o.col);
    if (o.mc) { ImGui::SameLine(); ImGui::TextUnformatted(o.col >= 8 ? "\xC2\xB7 multicolour" : "\xC2\xB7 hires (colour below 8)"); }
    ImGui::EndGroup();
    if (cs.hasUse) fact("On screen", cs.used[code] ? std::to_string(cs.used[code]) + (cs.used[code] == 1 ? " time" : " times") : S("not used"));
  }
  ImGui::Dummy(ImVec2(0, ui::s(4)));
  ImGui::PushFont(app::fontBold, 0); ImGui::TextUnformatted("Save"); ImGui::PopFont();
  ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted("Size"); ImGui::SameLine();
  int si = scale == 1 ? 0 : scale == 2 ? 1 : scale == 4 ? 2 : 3;
  ImGui::SetNextItemWidth(ui::s(80));
  if (ImGui::Combo("##cscale", &si, "1\xC3\x97\0" "2\xC3\x97\0" "4\xC3\x97\0" "8\xC3\x97\0")) { scale = 1 << si; persist(); }
  ImGui::SameLine();
  if (ui::check("Transparent", transparent)) persist();
  ImGui::TextColored(app::col4(th.inkSoft), "This character");
  ImGui::BeginDisabled(!has || sel < 0);
  S cb = has ? baseName(cs) + "-" + lowerS(hx(std::max(0, sel), 2)) : S();
  if (ui::button("PNG##one")) png(cs, { sel }, 1, scale, cb + ".png");
  ImGui::SameLine();
  if (ui::button("Raw (.bin)##one")) { uint8_t g[8]; glyph(cs, sel, g); saveBytes(cb + ".bin", std::vector<uint8_t>(g, g + 8), "Raw character data", "bin"); }
  ImGui::SameLine();
  if (ui::button("Copy as .byte")) { ImGui::SetClipboardText(asmOf(cs, { sel }).c_str()); say("Copied to the clipboard."); }
  ImGui::EndDisabled();
  ImGui::TextColored(app::col4(th.inkSoft), "Whole character set");
  ImGui::BeginDisabled(!has);
  std::vector<int> all(256);
  for (int i = 0; i < 256; i++) all[i] = i;
  if (ui::button("PNG##all")) png(cs, all, 16, scale, baseName(cs) + ".png");
  ImGui::SameLine();
  auto allBytes = [&]() { std::vector<uint8_t> o(2048); for (int c = 0; c < 256; c++) glyph(cs, c, &o[c * 8]); return o; };
  if (ui::button("Raw (.bin)##all")) saveBytes(baseName(cs) + ".bin", allBytes(), "Raw character set", "bin");
  if (ImGui::IsItemHovered()) ui::tooltip("2048 bytes");
  if (ui::button("With load address (.64c)")) {
    auto d = allBytes();
    int la = cs.rom ? 0xD000 + cs.romOff : cs.addr;
    d.insert(d.begin(), { (uint8_t)(la & 0xFF), (uint8_t)(la >> 8) });
    saveBytes(baseName(cs) + ".64c", d, "Character set with load address", "64c");
  }
  if (ImGui::IsItemHovered()) ui::tooltip("Load address and 2048 bytes, as most C64 tools save it");
  ImGui::SameLine();
  if (ui::button("Source (.asm)")) saveText(baseName(cs) + ".asm", asmOf(cs, all), "Assembler source", "asm");
  ImGui::EndDisabled();
  if (!msg.empty() && app::now() < msgUntil) ImGui::TextColored(app::col4(th.ok), "%s", msg.c_str());
  ImGui::EndGroup();
}
