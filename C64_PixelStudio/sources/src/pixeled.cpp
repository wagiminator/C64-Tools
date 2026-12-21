#include "pixeled.h"
#include "ui.h"
#include "imgui_internal.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace ped {

Tool tool = Pen;
const char* TOOL_NAMES[TOOL_COUNT] = { "Pen", "Line", "Rectangle", "Filled rectangle", "Ellipse", "Fill", "Pick a colour" };
const char TOOL_KEYS[TOOL_COUNT] = { 'P', 'L', 'R', 'B', 'E', 'F', 'K' };

ImU32 col32(int c) { return ps::rgba(c); }

void line(int x0, int y0, int x1, int y1, const std::function<void(int, int)>& f) {
  int dx = std::abs(x1 - x0), dy = -std::abs(y1 - y0), sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1, err = dx + dy;
  for (;;) {
    f(x0, y0);
    if (x0 == x1 && y0 == y1) break;
    int e2 = 2 * err;
    if (e2 >= dy) { err += dy; x0 += sx; }
    if (e2 <= dx) { err += dx; y0 += sy; }
  }
}
std::vector<std::pair<int, int>> shape(Tool t, int ax, int ay, int bx, int by) {
  std::vector<std::pair<int, int>> pts;
  auto add = [&](int x, int y) { pts.push_back({ x, y }); };
  int x0 = std::min(ax, bx), x1 = std::max(ax, bx), y0 = std::min(ay, by), y1 = std::max(ay, by);
  if (t == Line) line(ax, ay, bx, by, add);
  else if (t == Rect) {
    for (int x = x0; x <= x1; x++) { add(x, y0); if (y1 != y0) add(x, y1); }
    for (int y = y0 + 1; y < y1; y++) { add(x0, y); if (x1 != x0) add(x1, y); }
  } else if (t == FRect) { for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++) add(x, y); }
  else if (t == Oval) {
    double cx = (x0 + x1) / 2.0, cy = (y0 + y1) / 2.0, rx = (x1 - x0) / 2.0 + 0.5, ry = (y1 - y0) / 2.0 + 0.5;
    for (int y = y0; y <= y1; y++)
      for (int x = x0; x <= x1; x++) {
        double nx = (x - cx) / rx, ny = (y - cy) / ry;
        double inner = std::pow((x - cx) / std::max(0.5, rx - 1), 2) + std::pow((y - cy) / std::max(0.5, ry - 1), 2);
        if (nx * nx + ny * ny <= 1 && (inner > 1 || rx < 1.6 || ry < 1.6)) add(x, y);
      }
  }
  return pts;
}

void nearestOn(ImDrawList* dl) { auto& p = ImGui::GetPlatformIO(); if (p.DrawCallback_SetSamplerNearest) dl->AddCallback(p.DrawCallback_SetSamplerNearest, nullptr); }
void nearestOff(ImDrawList* dl) { auto& p = ImGui::GetPlatformIO(); if (p.DrawCallback_SetSamplerLinear) dl->AddCallback(p.DrawCallback_SetSamplerLinear, nullptr); }

// ---------------------------------------------------------------- zoom view
void ZoomView::fit(float cw, float ch, float m) {
  int z = (int)std::floor(std::min((size.x - 2 * m) / cw, (size.y - 2 * m) / ch));
  zoom = std::clamp(z, 1, maxZoom);
  ox = std::floor((size.x - cw * zoom) / 2); oy = std::floor((size.y - ch * zoom) / 2);
}
void ZoomView::layout(ImVec2 pos, ImVec2 sz, float cw, float ch, float m) {
  origin = pos; size = sz;
  if (!zoomable || zoom == 0) { fit(cw, ch, m); return; }
  float W = cw * zoom, H = ch * zoom;
  if (W + 2 * m <= size.x) ox = std::floor((size.x - W) / 2);
  else ox = std::clamp(ox, size.x - W - m, m);
  if (H + 2 * m <= size.y) oy = std::floor((size.y - H) / 2);
  else oy = std::clamp(oy, size.y - H - m, m);
}
void ZoomView::wheel(float steps, ImVec2 at) {
  int nz = std::clamp(zoom + (steps > 0 ? 1 : -1), 1, maxZoom);
  if (nz == zoom) return;
  float cx = (at.x - origin.x - ox) / zoom, cy = (at.y - origin.y - oy) / zoom;
  zoom = nz;
  ox = std::floor(at.x - origin.x - cx * zoom); oy = std::floor(at.y - origin.y - cy * zoom);
}

// ---------------------------------------------------------------- editor
void Editor::draw(const char* id, ImVec2 size, Ops& o) {
  ImGuiIO& io = ImGui::GetIO();
  int W = o.w * o.aspect, H = o.h;
  float m = o.frame ? o.frameCells : 0;
  ImVec2 pos = ImGui::GetCursorScreenPos();
  size.x = std::max(size.x, 40.0f); size.y = std::max(size.y, 40.0f);
  view.layout(pos, size, W + 2 * m, (float)H + 2 * m, o.frame ? 4 : 0);
  ImGui::InvisibleButton(id, size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
  bool hovered = ImGui::IsItemHovered(), active = ImGui::IsItemActive();
  float z = (float)view.zoom;
  if (view.zoomable && hovered && io.MouseWheel != 0) { view.wheel(io.MouseWheel, io.MousePos); view.layout(pos, size, W + 2 * m, (float)H + 2 * m, 4); }
  if (view.zoomable && active && ImGui::IsMouseDown(ImGuiMouseButton_Middle) && (io.MouseDelta.x || io.MouseDelta.y)) {
    view.ox += io.MouseDelta.x; view.oy += io.MouseDelta.y; view.layout(pos, size, W + 2 * m, (float)H + 2 * m, 4);
  }
  z = (float)view.zoom;
  ImVec2 a(pos.x + view.ox + m * z, pos.y + view.oy + m * z);   // top left of the pixels
  float fx = (io.MousePos.x - a.x) / z, fy = (io.MousePos.y - a.y) / z;
  int cx = (int)std::floor(fx / o.aspect), cy = (int)std::floor(fy);
  bool inside = cx >= 0 && cy >= 0 && cx < o.w && cy < o.h;
  hx = hovered && inside ? cx : -1; hy = hovered && inside ? cy : -1;
  if (o.hover) o.hover(hx, hy);

  // ---- mouse
  if (!dragging && inside && (ImGui::IsItemClicked(ImGuiMouseButton_Left) || ImGui::IsItemClicked(ImGuiMouseButton_Right))) {
    int button = ImGui::IsItemClicked(ImGuiMouseButton_Right) ? 1 : 0;
    Tool t = io.KeyAlt ? Pick : tool;
    if (t == Pick) { if (o.pick) o.pick(o.get(cx, cy), button); }
    else {
      int v = o.paint ? o.paint(button) : -1;
      if (v >= 0) {
        if (t == Fill) {
          int from = o.get(cx, cy);
          if (from != v) {
            o.begin("Fill");
            std::vector<uint8_t> seen((size_t)o.w * o.h);
            std::vector<std::pair<int, int>> stack = { { cx, cy } }, list;
            while (!stack.empty()) {
              auto [x, y] = stack.back(); stack.pop_back();
              if (x < 0 || y < 0 || x >= o.w || y >= o.h || seen[(size_t)y * o.w + x] || o.get(x, y) != from) continue;
              seen[(size_t)y * o.w + x] = 1; list.push_back({ x, y });
              stack.push_back({ x + 1, y }); stack.push_back({ x - 1, y }); stack.push_back({ x, y + 1 }); stack.push_back({ x, y - 1 });
            }
            for (auto& p : list) o.set(p.first, p.second, v);
            o.end();
          }
        } else {
          dragging = true;
          drag = { t, cx, cy, cx, cy, v };
          dragButton = button;
          if (t == Pen) { o.begin("Draw"); o.set(cx, cy, v); }
        }
      }
    }
  }
  if (dragging) {
    int x = std::clamp(cx, 0, o.w - 1), y = std::clamp(cy, 0, o.h - 1);
    if (drag.tool == Pen) { if (x != drag.lx || y != drag.ly) line(drag.lx, drag.ly, x, y, [&](int px, int py) { o.set(px, py, drag.v); }); }
    drag.lx = x; drag.ly = y;
    if (!ImGui::IsMouseDown(dragButton)) {
      dragging = false;
      if (drag.tool != Pen) {
        static const char* L[TOOL_COUNT] = { "Draw", "Line", "Rectangle", "Filled rectangle", "Ellipse", "Fill", "Pick" };
        o.begin(L[drag.tool]);
        for (auto& p : shape(drag.tool, drag.sx, drag.sy, drag.lx, drag.ly)) o.set(p.first, p.second, drag.v);
      }
      o.end();
    }
    app::animate();
  }

  // ---- picture
  img.assign((size_t)W * H, 0);
  uint32_t cache[32]; bool have[32] = {};
  for (int y = 0; y < H; y++)
    for (int x = 0; x < o.w; x++) {
      int v = o.get(x, y);
      uint32_t c;
      if (v >= 0 && v < 32) { if (!have[v]) { cache[v] = o.rgba(v); have[v] = true; } c = cache[v]; }
      else c = o.rgba(v);
      if (!c) { uint32_t g = ((x * o.aspect) + y) & 1 ? 0xD8 : 0xC4; c = 0xFF000000u | g | g << 8 | g << 16; }
      for (int k = 0; k < o.aspect; k++) img[(size_t)y * W + x * o.aspect + k] = c;
    }
  if (dragging && drag.tool != Pen) {
    uint32_t c = o.rgba(drag.v);
    if (!c) c = 0xFFFFFFFFu;
    for (auto& p : shape(drag.tool, drag.sx, drag.sy, drag.lx, drag.ly))
      if (p.first >= 0 && p.second >= 0 && p.first < o.w && p.second < o.h)
        for (int k = 0; k < o.aspect; k++) img[(size_t)p.second * W + p.first * o.aspect + k] = c;
  }
  if (o.overlay) o.overlay(img.data(), W, H);
  tex.update(img.data(), W, H, W * 4, false, true);

  ImDrawList* dl = ImGui::GetWindowDrawList();
  dl->PushClipRect(pos, ImVec2(pos.x + size.x, pos.y + size.y), true);
  ImVec2 b(a.x + W * z, a.y + H * z);
  if (o.frame) dl->AddRectFilled(ImVec2(a.x - m * z, a.y - m * z), ImVec2(b.x + m * z, b.y + m * z), o.frame);
  app::addImage(dl, tex, a, b);
  float cw = z * o.aspect, ch = z;
  if (cw >= 6 && o.minor) {
    ImU32 l = IM_COL32(255, 255, 255, 33), d = IM_COL32(0, 0, 0, 33);
    for (int gx = 1; gx < o.w; gx++) { float x = std::round(a.x + gx * cw); dl->AddRectFilled(ImVec2(x, a.y), ImVec2(x + 1, b.y), l); dl->AddRectFilled(ImVec2(x - 1, a.y), ImVec2(x, b.y), d); }
    for (int gy = 1; gy < o.h; gy++) { float y = std::round(a.y + gy * ch); dl->AddRectFilled(ImVec2(a.x, y), ImVec2(b.x, y + 1), l); dl->AddRectFilled(ImVec2(a.x, y - 1), ImVec2(b.x, y), d); }
  }
  if (o.majorX > 0 || o.majorY > 0) {
    ImU32 c = IM_COL32(240, 164, 0, 190);
    if (o.majorX > 0) for (int gx = o.majorX; gx < o.w; gx += o.majorX) { float x = std::round(a.x + gx * cw); dl->AddRectFilled(ImVec2(x - 1, a.y), ImVec2(x + 1, b.y), c); }
    if (o.majorY > 0) for (int gy = o.majorY; gy < o.h; gy += o.majorY) { float y = std::round(a.y + gy * ch); dl->AddRectFilled(ImVec2(a.x, y - 1), ImVec2(b.x, y + 1), c); }
  }
  if (o.overlayScreen) o.overlayScreen(dl, a, z);
  if (hx >= 0 && !dragging) {
    float x = std::round(a.x + hx * cw), y = a.y + hy * ch;
    dl->AddRect(ImVec2(x + 0.5f, y + 0.5f), ImVec2(x + std::round(cw) - 0.5f, y + ch - 0.5f), IM_COL32(255, 255, 255, 230));
    if (cw >= 10) dl->AddRect(ImVec2(x + 1.5f, y + 1.5f), ImVec2(x + std::round(cw) - 1.5f, y + ch - 1.5f), IM_COL32(0, 0, 0, 90));
  }
  dl->PopClipRect();
}

// ---------------------------------------------------------------- thumbnails
void Atlas::build(int count, int w, int h, uint64_t k, const std::function<void(ps::Image&, int, int, int)>& draw) {
  if (k == key && count == n && w == cw && h == ch && tex.tex) return;
  key = k; n = count; cw = w; ch = h;
  if (n <= 0) return;
  cols = std::max(1, std::min(n, 4096 / std::max(1, cw)));
  int rows = (n + cols - 1) / cols;
  ps::Image img(cols * cw, rows * ch, 0);
  for (int i = 0; i < n; i++) draw(img, i, (i % cols) * cw, (i / cols) * ch);
  tex.update(img.px.data(), img.w, img.h, img.w * 4, false, true);
}
void Atlas::draw(ImDrawList* dl, int i, ImVec2 a, ImVec2 b) const {
  if (!tex.tex || i < 0 || i >= n) return;
  float u0 = (float)((i % cols) * cw) / tex.w, v0 = (float)((i / cols) * ch) / tex.h;
  dl->AddImage(tex.ref(), a, b, ImVec2(u0, v0), ImVec2(u0 + (float)cw / tex.w, v0 + (float)ch / tex.h));
}

int thumbs(const char* id, const Atlas& at, int sel, ImVec2 th, const std::function<std::string(int)>& caption, float height, int* right) {
  const auto& t = app::theme();
  int clicked = -1;
  if (right) *right = -1;
  ImGui::PushStyleColor(ImGuiCol_ChildBg, t.surface);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(ui::s(8), ui::s(8)));
  ImGui::BeginChild(id, ImVec2(-1, height), ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding);
  ImGuiStorage* st = ImGui::GetStateStorage();
  ImGuiID sid = ImGui::GetID("##lastsel");
  int last = st->GetInt(sid, -2);
  float pad = ui::s(5), lh = ImGui::GetTextLineHeight();
  float iw = std::max(th.x, ui::s(60)) + 2 * pad, ih = th.y + lh + 3 * pad, gap = ui::s(6);
  float avail = ImGui::GetContentRegionAvail().x;
  int per = std::max(1, (int)((avail + gap) / (iw + gap)));
  ImVec2 start = ImGui::GetCursorPos();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  float scrollY = ImGui::GetScrollY(), winH = ImGui::GetWindowHeight();
  for (int i = 0; i < at.n; i++) {
    float x = start.x + (i % per) * (iw + gap), y = start.y + (i / per) * (ih + gap);
    ImGui::SetCursorPos(ImVec2(x, y));
    ImGui::PushID(i);
    bool visible = y + ih >= scrollY - 4 && y <= scrollY + winH + 4;
    if (ImGui::InvisibleButton("##t", ImVec2(iw, ih), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight)) clicked = i;
    if (right && ImGui::IsItemClicked(ImGuiMouseButton_Right)) *right = i;
    bool hov = ImGui::IsItemHovered();
    if (i == sel && last != sel) ImGui::SetScrollHereY(0.5f);
    if (visible) {
      ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
      dl->AddRectFilled(a, b, i == sel ? t.sel : hov ? t.surface2 : t.bg, ui::s(5));
      dl->AddRect(a, b, i == sel ? t.accent : t.line, ui::s(5), 0, i == sel ? ui::s(2) : 1);
      ImVec2 ia(std::floor(a.x + (iw - th.x) / 2), a.y + pad);
      ui::checker(dl, ia, ImVec2(ia.x + th.x, ia.y + th.y), ui::s(4));
      nearestOn(dl);
      at.draw(dl, i, ia, ImVec2(ia.x + th.x, ia.y + th.y));
      nearestOff(dl);
      std::string c = caption(i);
      ImVec2 ts = ImGui::CalcTextSize(c.c_str());
      dl->PushClipRect(a, b, true);
      dl->AddText(ImVec2(a.x + std::max(pad, (iw - ts.x) / 2), a.y + th.y + 2 * pad), i == sel ? t.ink : t.inkSoft, c.c_str());
      dl->PopClipRect();
    }
    ImGui::PopID();
  }
  st->SetInt(sid, sel);
  ImGui::EndChild();
  ImGui::PopStyleVar();
  ImGui::PopStyleColor();
  return clicked;
}

// ---------------------------------------------------------------- colours
static void swatchBox(ImDrawList* dl, ImVec2 a, ImVec2 b, int c, float r) {
  const auto& t = app::theme();
  if (c < 0) {
    ui::checker(dl, a, b, std::max(3.0f, (b.y - a.y) / 4));
    dl->AddLine(ImVec2(a.x + 1, b.y - 1), ImVec2(b.x - 1, a.y + 1), t.bad, ui::s(1.5f));
  } else dl->AddRectFilled(a, b, col32(c), r);
  dl->AddRect(a, b, t.dark ? IM_COL32(255, 255, 255, 60) : IM_COL32(0, 0, 0, 70), r);
}
void chip(ImDrawList* dl, ImVec2 a, ImVec2 b, int c) { swatchBox(dl, a, b, c, ui::s(3)); }

int palette(const char* id, int left, int right, int* button, float width) {
  const auto& t = app::theme();
  int res = -1;
  if (button) *button = 0;
  ImGui::PushID(id);
  float w = width > 0 ? width : ImGui::GetContentRegionAvail().x, gap = ui::s(4);
  float sw = std::min(ui::s(34), std::floor((w - 7 * gap) / 8)), sh = std::floor(sw * 0.8f);
  ImVec2 o = ImGui::GetCursorScreenPos();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  for (int c = 0; c < 16; c++) {
    ImVec2 a(o.x + (c % 8) * (sw + gap), o.y + (c / 8) * (sh + gap)), b(a.x + sw, a.y + sh);
    ImGui::SetCursorScreenPos(a);
    ImGui::PushID(c);
    ImGui::InvisibleButton("##s", ImVec2(sw, sh), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
    if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) { res = c; if (button) *button = 0; }
    if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) { res = c; if (button) *button = 1; }
    if (ImGui::IsItemHovered()) { std::string tip = std::to_string(c) + "  " + ps::NAMES[c]; ui::tooltip(tip.c_str()); }
    swatchBox(dl, a, b, c, ui::s(3));
    bool L = c == left, R = c == right;
    if (L || R) {
      dl->AddRect(ImVec2(a.x - 2, a.y - 2), ImVec2(b.x + 2, b.y + 2), t.accent, ui::s(4), 0, ui::s(2));
      const char* tag = L && R ? "LR" : L ? "L" : "R";
      ImGui::PushFont(app::fontBold, app::fontSize * 0.75f);
      ImVec2 ts = ImGui::CalcTextSize(tag);
      ImVec2 p(b.x - ts.x - ui::s(3), b.y - ts.y - ui::s(1));
      dl->AddRectFilled(ImVec2(p.x - ui::s(2), p.y), ImVec2(b.x - 1, b.y - 1), IM_COL32(0, 0, 0, 150), ui::s(2));
      dl->AddText(p, IM_COL32(255, 255, 255, 255), tag);
      ImGui::PopFont();
    }
    ImGui::PopID();
  }
  ImGui::SetCursorScreenPos(ImVec2(o.x, o.y + 2 * sh + gap));
  ImGui::Dummy(ImVec2(w, ui::s(4)));
  ImGui::PopID();
  return res;
}

bool slots(const char* id, const std::vector<std::string>& names, const std::vector<int>& cols, int& L, int& R) {
  const auto& t = app::theme();
  bool changed = false;
  ImGui::PushID(id);
  float w = ImGui::GetContentRegionAvail().x, lh = ImGui::GetTextLineHeight(), h = lh * 2 + ui::s(8);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  for (size_t i = 0; i < names.size(); i++) {
    ImGui::PushID((int)i);
    ImVec2 a = ImGui::GetCursorScreenPos();
    if (ImGui::InvisibleButton("##slot", ImVec2(w, h), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight)) {}
    if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) { L = (int)i; changed = true; }
    if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) { R = (int)i; changed = true; }
    bool hov = ImGui::IsItemHovered(), isL = L == (int)i, isR = R == (int)i;
    if (hov) ui::tooltip("Left click: paint with the left button. Right click: paint with the right button.");
    ImVec2 b(a.x + w, a.y + h);
    dl->AddRectFilled(a, b, isL ? t.sel : hov ? t.surface2 : t.surface, ui::s(5));
    dl->AddRect(a, b, isL ? t.accent : t.line, ui::s(5), 0, isL ? ui::s(1.5f) : 1);
    float cs = h - ui::s(14);
    swatchBox(dl, ImVec2(a.x + ui::s(7), a.y + ui::s(7)), ImVec2(a.x + ui::s(7) + cs * 1.3f, a.y + ui::s(7) + cs), cols[i], ui::s(3));
    float tx = a.x + ui::s(14) + cs * 1.3f;
    dl->PushClipRect(a, ImVec2(b.x - ui::s(46), b.y), true);
    dl->AddText(ImVec2(tx, a.y + ui::s(4)), t.ink, names[i].c_str());
    std::string sub = cols[i] < 0 ? "transparent" : std::to_string(cols[i]) + "  " + ps::NAMES[cols[i]];
    dl->AddText(ImVec2(tx, a.y + ui::s(4) + lh), t.inkSoft, sub.c_str());
    dl->PopClipRect();
    float bx = b.x - ui::s(8);
    ImGui::PushFont(app::fontBold, 0);
    for (int k = 1; k >= 0; k--) {
      bool on = k == 0 ? isL : isR;
      if (!on) continue;
      const char* tag = k == 0 ? "L" : "R";
      float bw = lh * 1.2f;
      ImVec2 p(bx - bw, a.y + (h - lh * 1.2f) / 2);
      dl->AddRectFilled(p, ImVec2(bx, p.y + lh * 1.2f), k == 0 ? t.accent : t.inkSoft, ui::s(3));
      ImVec2 ts = ImGui::CalcTextSize(tag);
      dl->AddText(ImVec2(p.x + (bw - ts.x) / 2, p.y + (lh * 1.2f - ts.y) / 2), IM_COL32(255, 255, 255, 255), tag);
      bx -= bw + ui::s(4);
    }
    ImGui::PopFont();
    ImGui::Dummy(ImVec2(0, ui::s(2)));
    ImGui::PopID();
  }
  ImGui::PopID();
  return changed;
}

bool colourCombo(const char* label, int& v, float width) {
  bool changed = false;
  if (label && *label != '#') ui::label(label);
  ImGui::PushID(label);
  float h = ImGui::GetFrameHeight();
  ImVec2 p = ImGui::GetCursorScreenPos();
  ImGui::SetNextItemWidth(width > 0 ? width : -1);
  std::string cur = "         " + std::to_string(v) + "  " + ps::NAMES[v & 15];
  if (ImGui::BeginCombo("##c", cur.c_str(), ImGuiComboFlags_HeightLarge)) {
    for (int i = 0; i < 16; i++) {
      ImVec2 q = ImGui::GetCursorScreenPos();
      std::string l = "         " + std::to_string(i) + "  " + ps::NAMES[i];
      if (ImGui::Selectable(l.c_str(), i == v)) { v = i; changed = true; }
      float s = ImGui::GetTextLineHeight() * 0.8f;
      chip(ImGui::GetWindowDrawList(), ImVec2(q.x + 2, q.y + (ImGui::GetTextLineHeight() - s) * 0.5f), ImVec2(q.x + 2 + s * 1.4f, q.y + (ImGui::GetTextLineHeight() + s) * 0.5f), i);
    }
    ImGui::EndCombo();
  }
  float s = h * 0.5f;
  chip(ImGui::GetWindowDrawList(), ImVec2(p.x + ui::s(9), p.y + (h - s) * 0.5f), ImVec2(p.x + ui::s(9) + s * 1.4f, p.y + (h + s) * 0.5f), v & 15);
  ImGui::PopID();
  return changed;
}

// ---------------------------------------------------------------- tool buttons
static void icon(ImDrawList* dl, Tool t, ImVec2 o, float s, ImU32 c) {
  auto P = [&](float x, float y) { return ImVec2(o.x + x * s / 24, o.y + y * s / 24); };
  float lw = std::max(1.5f, s / 14);
  switch (t) {
    case Pen: {
      ImVec2 p[5] = { P(4, 20), P(8, 19), P(18, 9), P(15, 6), P(5, 16) };
      dl->AddPolyline(p, 5, c, ImDrawFlags_Closed, lw);
      dl->AddLine(P(14, 7), P(17, 10), c, lw);
      break;
    }
    case Line: dl->AddLine(P(5, 19), P(19, 5), c, lw); break;
    case Rect: dl->AddRect(P(5, 6), P(19, 18), c, 0, 0, lw); break;
    case FRect: dl->AddRectFilled(P(5, 6), P(19, 18), c); break;
    case Oval: dl->AddEllipse(P(12, 12), ImVec2(8 * s / 24, 6 * s / 24), c, 0, 0, lw); break;
    case Fill: {
      ImVec2 p[4] = { P(4, 12), P(11, 5), P(18, 12), P(11, 19) };
      dl->AddPolyline(p, 4, c, ImDrawFlags_Closed, lw);
      dl->AddLine(P(4, 12), P(18, 12), c, lw);
      dl->AddCircleFilled(P(20, 18.5f), 2.2f * s / 24, c);
      dl->AddTriangleFilled(P(20, 14), P(18, 17.8f), P(22, 17.8f), c);
      break;
    }
    case Pick: {
      dl->AddLine(P(16, 8), P(6, 18), c, lw);
      dl->AddLine(P(6, 18), P(5, 20), c, lw);
      dl->AddLine(P(13, 5.5f), P(18.5f, 11), c, lw);
      dl->AddCircleFilled(P(18, 6), 3 * s / 24, c);
      break;
    }
    default: break;
  }
}
void toolButtons(const std::vector<Tool>& only) {
  const auto& t = app::theme();
  float h = ImGui::GetFrameHeight();
  ImGui::PushID("tools");
  for (size_t k = 0; k < only.size(); k++) {
    Tool tl = only[k];
    if (k) ImGui::SameLine(0, ui::s(2));
    ImGui::PushID((int)tl);
    ImVec2 a = ImGui::GetCursorScreenPos();
    if (ImGui::InvisibleButton("##tool", ImVec2(h * 1.15f, h))) tool = tl;
    bool hov = ImGui::IsItemHovered(), on = tool == tl;
    if (hov) {
      std::string tip = std::string(TOOL_NAMES[tl]) + " (" + TOOL_KEYS[tl] + (tl == Pick ? " or Alt+click)" : ")");
      ui::tooltip(tip.c_str());
    }
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 b(a.x + h * 1.15f, a.y + h);
    dl->AddRectFilled(a, b, on ? t.accent : hov ? t.surface2 : t.surface, ui::s(4));
    if (!on) dl->AddRect(a, b, t.line, ui::s(4));
    float s = h * 0.72f;
    icon(dl, tl, ImVec2(a.x + (h * 1.15f - s) / 2, a.y + (h - s) / 2), s, on ? IM_COL32(255, 255, 255, 255) : t.ink);
    ImGui::PopID();
  }
  ImGui::PopID();
}

}  // namespace ped
