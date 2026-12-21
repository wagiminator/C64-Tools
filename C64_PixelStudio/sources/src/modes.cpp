// C64 Pixel Studio: the six editor modes (sidebar and view of each)
#include "studio.h"
#include "romfind.h"
#include "imgui_stdlib.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdio>

using namespace ps;

static const char* DOT = "  \xC2\xB7  ";
static S hex2(int v) { char b[8]; snprintf(b, sizeof b, "%02X", v & 255); return b; }

static void beginBody() {
  ImVec2 av = ImGui::GetContentRegionAvail();
  ImGui::BeginChild("##body", av, 0, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
}
static void endBody() { ImGui::EndChild(); }
static float PAD() { return ui::s(16); }
// a row of small buttons; returns the index clicked or -1
static int buttonRow(const std::vector<const char*>& labels, const std::vector<const char*>& tips = {}, const std::vector<bool>& disabled = {}) {
  int res = -1;
  for (size_t i = 0; i < labels.size(); i++) {
    if (i) ImGui::SameLine(0, ui::s(4));
    bool dis = i < disabled.size() && disabled[i];
    ImGui::BeginDisabled(dis);
    ImGui::PushID((int)i);
    if (ui::button(labels[i])) res = (int)i;
    if (i < tips.size() && tips[i] && *tips[i] && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ui::tooltip(tips[i]);
    ImGui::PopID();
    ImGui::EndDisabled();
  }
  return res;
}
static void listHeader(const char* title, int n) {
  ImGui::AlignTextToFramePadding();
  ImGui::PushFont(app::fontBold, 0);
  ImGui::TextUnformatted(title);
  ImGui::PopFont();
  ImGui::SameLine();
  ImGui::TextDisabled("(%d)", n);
}
static void fillImage(Image& img, int c) { uint32_t v = rgba(c); std::fill(img.px.begin(), img.px.end(), v); }
static void blendInto(uint32_t* dst, uint32_t src, float a) {
  uint32_t d = *dst;
  auto mixc = [&](int sh) { int x = (d >> sh) & 255, y = (src >> sh) & 255; return (uint32_t)std::lround(x + (y - x) * a) << sh; };
  *dst = 0xFF000000u | mixc(0) | mixc(8) | mixc(16);
}
static void drawTex(ImDrawList* dl, const app::Texture& t, ImVec2 a, ImVec2 b) { app::addImage(dl, t, a, b); }

// ================================================================ sprites
void Studio::spriteOp(const char* o) {
  Sprite& s = p.sprites[sel.sprite];
  S op = o;
  if (op == "copy") { clipSprite = s; haveClipSprite = true; app::toast("Sprite copied."); return; }
  if (op == "paste") {
    if (!haveClipSprite) { app::toast("Copy a sprite first."); return; }
    checkpoint("Paste"); memcpy(s.data, clipSprite.data, 64); s.col = clipSprite.col; s.mc = clipSprite.mc; changed(); return;
  }
  checkpoint(op == "fliph" || op == "flipv" ? "Flip" : op == "invert" ? "Invert" : op == "clear" ? "Clear" : "Shift");
  ps::spriteOp(s, op);
  changed();
}
void Studio::spriteListOp(const char* a) {
  S op = a;
  auto& list = p.sprites;
  int i = sel.sprite;
  auto fixObjects = [&](int at, int d) {
    for (auto& o : p.objects)
      for (auto& f : o.frames) {
        if (d < 0) f.layers.erase(std::remove_if(f.layers.begin(), f.layers.end(), [&](const Layer& l) { return l.s == at; }), f.layers.end());
        for (auto& l : f.layers) if (l.s >= at) l.s += d;
      }
  };
  if (op == "add" || op == "dup") {
    if (list.size() >= 256) { app::toast("256 sprites is the most a VIC bank can show."); return; }
    checkpoint(op == "add" ? "New sprite" : "Duplicate sprite");
    Sprite n = op == "add" ? newSprite("") : list[i];
    if (op == "add") { n.col = list[i].col; n.mc = list[i].mc; }
    list.insert(list.begin() + i + 1, n);
    fixObjects(i + 1, 1);
    sel.sprite = i + 1;
  } else if (op == "del") {
    if (list.size() <= 1) { checkpoint("Clear sprite"); list[0] = newSprite(""); }
    else { checkpoint("Delete sprite"); list.erase(list.begin() + i); fixObjects(i, -1); sel.sprite = std::min(i, (int)list.size() - 1); }
  } else {
    int j = i + (op == "back" ? -1 : 1);
    if (j < 0 || j >= (int)list.size()) return;
    checkpoint("Move sprite");
    std::swap(list[i], list[j]);
    for (auto& o : p.objects) for (auto& f : o.frames) for (auto& l : f.layers) { if (l.s == i) l.s = j; else if (l.s == j) l.s = i; }
    sel.sprite = j;
  }
  changed();
}

static std::vector<S> spriteSlotNames(const Sprite& s) {
  return s.mc ? std::vector<S>{ "Transparent", "Multicolour 1 ($D025)", "Sprite colour", "Multicolour 2 ($D026)" } : std::vector<S>{ "Transparent", "Sprite colour" };
}

void Studio::sidebarSprites() {
  clampSel();
  ui::beginSidebar(320);
  Sprite& s = p.sprites[sel.sprite];
  ui::section("Sprite", true);
  ui::label("Name");
  nameField("##sname", s.name, "Name", -1, ("sprite " + std::to_string(sel.sprite)).c_str());
  ImGui::Dummy(ImVec2(0, ui::s(2)));
  bool mc = s.mc, xe = s.xe, ye = s.ye;
  if (ui::check("Multicolour (12\xC3\x97" "21, double-wide pixels)", mc)) { checkpoint("Sprite mode"); s.mc = mc; changed(); }
  if (ui::check("Expand X", xe)) { checkpoint("Sprite mode"); s.xe = xe; changed(); }
  ImGui::SameLine(0, ui::s(24));
  if (ui::check("Expand Y", ye)) { checkpoint("Sprite mode"); s.ye = ye; changed(); }
  if (ui::check("Show the other sprites of the object", ghosts)) app::store::setFlag("ghosts", ghosts);

  ui::section("Colours");
  auto names = spriteSlotNames(s);
  auto slotCols = spriteSlots(s, p.colors);
  for (int b = 0; b < 2; b++) if (sprSlot[b] >= (int)names.size()) sprSlot[b] = b == 0 ? 1 : 0;
  ped::slots("sslots", names, slotCols, sprSlot[0], sprSlot[1]);
  ImGui::Dummy(ImVec2(0, ui::s(4)));
  int btn = 0, c = ped::palette("spal", slotCols[sprSlot[0]], slotCols[sprSlot[1]], &btn);
  if (c >= 0) {
    int slot = sprSlot[btn];
    if (slot == 0) app::toast("Transparent has no colour: choose another slot first.");
    else {
      checkpoint("Colour");
      if (s.mc && slot == 1) p.colors.sprMc1 = c;
      else if (s.mc && slot == 3) p.colors.sprMc2 = c;
      else s.col = c;
      changed();
    }
  }
  ui::note("Left click on a slot: left mouse button paints with it (L); right click: right button (R). A colour from the palette goes into the L slot, "
           "with a right click into the R slot.");

  ui::section("Preview");
  {
    int w = 48 * (s.xe ? 2 : 1), h = 42 * (s.ye ? 2 : 1), W = std::max(w, 112), H = std::max(h, 96);
    Image img(W, H);
    fillImage(img, p.colors.bg);
    drawSprite(img, (W - w) / 2, (H - h) / 2, s, p.colors, 2, 2, -1);
    previewTex.update(img.px.data(), W, H, W * 4, false, true);
    float k = ui::s(1);
    float x = (ImGui::GetContentRegionAvail().x - W * k) / 2;
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, x));
    ImVec2 a = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(W * k, H * k));
    drawTex(ImGui::GetWindowDrawList(), previewTex, a, ImVec2(a.x + W * k, a.y + H * k));
    int bg = p.colors.bg;
    if (ped::colourCombo("Background", bg)) { checkpoint("Background"); p.colors.bg = bg; changed(); }
  }
  ui::endSidebar();
}

void Studio::viewSprites() {
  clampSel();
  beginBody();
  float pad = PAD();
  ImVec2 av = ImGui::GetContentRegionAvail();
  float listH = std::clamp(av.y * 0.3f, ui::s(150), ui::s(250));
  float rowH = ImGui::GetFrameHeight();
  ImGui::SetCursorPos(ImVec2(pad, pad * 0.7f));
  Sprite& s = p.sprites[sel.sprite];
  ImGui::PushFont(app::fontBold, 0);
  ImGui::Text("Sprite %d", sel.sprite);
  ImGui::PopFont();
  ImGui::SameLine();
  ImGui::TextDisabled("%s", s.mc ? "multicolour" : "hires");
  float edH = av.y - listH - rowH * 3 - pad * 3.2f - ImGui::GetTextLineHeight();
  ImGui::SetCursorPosX(pad);
  ped::Ops o;
  int si = sel.sprite;
  o.w = s.mc ? 12 : 24; o.h = 21; o.aspect = s.mc ? 2 : 1;
  o.get = [this, si](int x, int y) { Sprite& q = p.sprites[si]; return getPx(q.data, 3, x, y, q.mc); };
  o.set = [this, si](int x, int y, int v) { Sprite& q = p.sprites[si]; setPx(q.data, 3, x, y, q.mc, v); };
  auto cols = spriteSlots(s, p.colors);
  o.rgba = [cols](int v) { return v >= 0 && v < (int)cols.size() && cols[v] >= 0 ? rgba(cols[v]) : 0u; };
  o.paint = [this, cols](int b) { return std::min(sprSlot[b], (int)cols.size() - 1); };
  o.begin = [this](const char* l) { checkpoint(l); };
  o.end = [this]() { changed(); };
  o.pick = [this](int v, int b) { sprSlot[b] = v; };
  auto names = spriteSlotNames(s);
  o.hover = [this, si, names](int x, int y) {
    Sprite& q = p.sprites[si];
    sprStatus = x < 0 ? S() : "x " + std::to_string(q.mc ? x * 2 : x) + ", y " + std::to_string(y) + DOT + names[getPx(q.data, 3, x, y, q.mc)];
  };
  o.majorX = s.mc ? 4 : 8; o.majorY = 21;
  if (ghosts && sel.object < (int)p.objects.size()) {
    const Frame& f = p.objects[sel.object].frames[sel.frame];
    int me = -1;
    for (size_t i = 0; i < f.layers.size(); i++) if (f.layers[i].s == si) { me = (int)i; break; }
    if (me >= 0) {
      o.overlay = [this, f, me](uint32_t* px, int W, int H) {
        const Layer& base = f.layers[me];
        for (int k = (int)f.layers.size() - 1; k >= 0; k--) {
          if (k == me) continue;
          const Layer& l = f.layers[k];
          if (l.s < 0 || l.s >= (int)p.sprites.size()) continue;
          const Sprite& g = p.sprites[l.s];
          Image gi(24 * (g.xe ? 2 : 1), 21 * (g.ye ? 2 : 1), 0);
          drawSprite(gi, 0, 0, g, p.colors, 1, 1, -1);
          int dx = l.x - base.x, dy = l.y - base.y;
          for (int y = 0; y < gi.h; y++)
            for (int x = 0; x < gi.w; x++) {
              uint32_t c = gi.px[(size_t)y * gi.w + x];
              int X = x + dx, Y = y + dy;
              if (!c || X < 0 || Y < 0 || X >= W || Y >= H) continue;
              blendInto(&px[(size_t)Y * W + X], c, 0.4f);
            }
        }
      };
    }
  }
  sprEd.view.zoomable = false; sprEd.view.maxZoom = 24;
  sprEd.draw("##sed", ImVec2(av.x - 2 * pad, edH), o);
  ImGui::SetCursorPosX(pad);
  int r = buttonRow({ "\xE2\x86\x90", "\xE2\x86\x92", "\xE2\x86\x91", "\xE2\x86\x93", "Flip \xE2\x86\x94", "Flip \xE2\x86\x95", "Invert", "Clear", "Copy", "Paste" },
                    { "Shift left", "Shift right", "Shift up", "Shift down", "Mirror left to right", "Mirror top to bottom", "", "", "Ctrl+C", "Ctrl+V" });
  static const char* OPS[] = { "left", "right", "up", "down", "fliph", "flipv", "invert", "clear", "copy", "paste" };
  if (r >= 0) spriteOp(OPS[r]);
  ImGui::Dummy(ImVec2(0, pad * 0.5f));
  ImGui::SetCursorPosX(pad);
  listHeader("All sprites", (int)p.sprites.size());
  ImGui::SameLine(0, ui::s(16));
  r = buttonRow({ "Add", "Duplicate", "\xE2\x97\x80", "\xE2\x96\xB6", "Delete" }, { "", "", "Move one place back ([ and ] select)", "Move one place on", "" });
  static const char* LOPS[] = { "add", "dup", "back", "fwd", "del" };
  if (r >= 0) spriteListOp(LOPS[r]);
  sprAtlas.build((int)p.sprites.size(), 48, 42, version, [this](Image& img, int i, int ox, int oy) {
    Sprite q = p.sprites[i]; q.xe = q.ye = false;
    drawSprite(img, ox, oy, q, p.colors, 2, 2, -1);
  });
  ImGui::SetCursorPosX(pad);
  float th = std::max(ui::s(80), ImGui::GetContentRegionAvail().y - pad * 0.6f);
  ImGui::BeginChild("##slistwrap", ImVec2(av.x - 2 * pad, th));
  int c = ped::thumbs("##slist", sprAtlas, sel.sprite, ImVec2(ui::s(48), ui::s(42)), [this](int i) {
    return std::to_string(i) + (p.sprites[i].name.empty() ? S() : " " + p.sprites[i].name);
  }, th);
  ImGui::EndChild();
  if (c >= 0) sel.sprite = c;
  endBody();
}

// ================================================================ objects
Studio::Bounds Studio::bounds(const Object& o) const {
  Bounds b{ 0, 0, 24, 21 };
  for (auto& f : o.frames)
    for (auto& l : f.layers) {
      if (l.s < 0 || l.s >= (int)p.sprites.size()) continue;
      const Sprite& s = p.sprites[l.s];
      int w = 24 * (s.xe ? 2 : 1), h = 21 * (s.ye ? 2 : 1);
      b.x0 = std::min(b.x0, l.x); b.y0 = std::min(b.y0, l.y); b.x1 = std::max(b.x1, l.x + w); b.y1 = std::max(b.y1, l.y + h);
    }
  return b;
}
void Studio::drawFrame(Image& img, const Frame& f, int ox, int oy, int scale) const {
  for (int i = (int)f.layers.size() - 1; i >= 0; i--) {
    const Layer& l = f.layers[i];
    if (l.s >= 0 && l.s < (int)p.sprites.size()) drawSprite(img, ox + l.x * scale, oy + l.y * scale, p.sprites[l.s], p.colors, scale, scale, -1);
  }
}

void Studio::sidebarObjects() {
  clampSel();
  const auto& th = app::theme();
  ui::beginSidebar(330);
  ui::section("Objects", true);
  int r = buttonRow({ "New", "Delete" }, { "A new object with the sprite you are drawing", "" }, { false, p.objects.empty() });
  if (r == 0) {
    stopPlay(); checkpoint("New object");
    Object o; o.name = "object " + std::to_string(p.objects.size()); o.speed = 8;
    Frame f; f.layers.push_back({ sel.sprite, 0, 0 }); o.frames.push_back(f);
    p.objects.push_back(o);
    sel.object = (int)p.objects.size() - 1; sel.frame = 0; sel.layer = 0;
    changed();
  } else if (r == 1 && !p.objects.empty()) { stopPlay(); checkpoint("Delete object"); p.objects.erase(p.objects.begin() + sel.object); clampSel(); changed(); }
  ImGui::Dummy(ImVec2(0, ui::s(2)));
  if (p.objects.empty()) ui::note("No objects yet. <b>New</b> starts one with the sprite you are drawing.");
  float w = ImGui::GetContentRegionAvail().x;
  for (size_t i = 0; i < p.objects.size(); i++) {
    const Object& o = p.objects[i];
    ImGui::PushID((int)i);
    ImVec2 a = ImGui::GetCursorScreenPos();
    float h = ImGui::GetTextLineHeight() + ui::s(10);
    if (ImGui::InvisibleButton("##o", ImVec2(w, h))) { stopPlay(); sel.object = (int)i; sel.frame = 0; sel.layer = 0; }
    bool on = (int)i == sel.object, hov = ImGui::IsItemHovered();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(a, ImVec2(a.x + w, a.y + h), on ? th.sel : hov ? th.surface2 : th.surface, ui::s(4));
    if (on) dl->AddRect(a, ImVec2(a.x + w, a.y + h), th.accent, ui::s(4));
    S n = o.name.empty() ? "object " + std::to_string(i) : o.name;
    S fr = std::to_string(o.frames.size()) + (o.frames.size() == 1 ? " frame" : " frames");
    dl->AddText(ImVec2(a.x + ui::s(8), a.y + ui::s(5)), th.ink, n.c_str());
    ImVec2 ts = ImGui::CalcTextSize(fr.c_str());
    dl->AddText(ImVec2(a.x + w - ts.x - ui::s(8), a.y + ui::s(5)), th.inkSoft, fr.c_str());
    ImGui::PopID();
  }
  if (!p.objects.empty()) {
    Object& o = p.objects[sel.object];
    ImGui::Dummy(ImVec2(0, ui::s(4)));
    ui::label("Name");
    nameField("##oname", o.name, "Name", -1, ("object " + std::to_string(sel.object)).c_str());
    ui::label("Speed");
    std::vector<S> sp;
    for (int n = 1; n <= 50; n++) {
      char b[64]; snprintf(b, sizeof b, "%d %s (%g per second)", n, n == 1 ? "screen frame" : "screen frames", std::round(500.0 / n) / 10);
      sp.push_back(b);
    }
    int idx = std::clamp(o.speed, 1, 50) - 1;
    if (ui::combo("##speed", idx, sp)) { checkpoint("Speed"); o.speed = idx + 1; changed(); }

    ui::section("Sprites in this frame");
    Frame& f = o.frames[sel.frame];
    std::vector<S> sprNames;
    for (size_t i = 0; i < p.sprites.size(); i++) sprNames.push_back(std::to_string(i) + (p.sprites[i].name.empty() ? S() : " " + p.sprites[i].name));
    if (f.layers.empty()) ui::note("No sprites in this frame.");
    int act = -1, actI = -1;
    for (size_t i = 0; i < f.layers.size(); i++) {
      Layer& l = f.layers[i];
      ImGui::PushID((int)i);
      ImVec2 a = ImGui::GetCursorScreenPos();
      bool on = (int)i == sel.layer;
      float rh = ImGui::GetFrameHeight() * 2 + ui::s(14);
      ImDrawList* dl = ImGui::GetWindowDrawList();
      dl->AddRectFilled(a, ImVec2(a.x + w, a.y + rh), on ? th.sel : th.surface, ui::s(5));
      dl->AddRect(a, ImVec2(a.x + w, a.y + rh), on ? th.accent : th.line, ui::s(5));
      ImGui::SetCursorScreenPos(ImVec2(a.x + ui::s(6), a.y + ui::s(5)));
      int sIdx = std::clamp(l.s, 0, (int)p.sprites.size() - 1);
      float bw = ImGui::GetFrameHeight();
      ImGui::SetNextItemWidth(w - ui::s(12) - 4 * (bw + ui::s(3)));
      if (ImGui::BeginCombo("##spr", sprNames[sIdx].c_str(), ImGuiComboFlags_HeightLarge)) {
        for (size_t k = 0; k < sprNames.size(); k++) if (ImGui::Selectable(sprNames[k].c_str(), (int)k == sIdx)) { checkpoint("Change frame"); l.s = (int)k; changed(); }
        ImGui::EndCombo();
      }
      if (ImGui::IsItemActivated()) sel.layer = (int)i;
      static const char* B[4] = { "\xE2\x86\x91", "\xE2\x86\x93", "\xE2\x9C\x8E", "\xE2\x9C\x95" };
      static const char* T[4] = { "Higher (on top)", "Lower", "Draw this sprite", "Remove from the frame" };
      for (int k = 0; k < 4; k++) {
        ImGui::SameLine(0, ui::s(3));
        ImGui::PushID(k);
        if (ImGui::Button(B[k], ImVec2(bw, bw))) { act = k; actI = (int)i; }
        if (ImGui::IsItemHovered()) ui::tooltip(T[k]);
        ImGui::PopID();
      }
      ImGui::SetCursorScreenPos(ImVec2(a.x + ui::s(6), a.y + ui::s(9) + ImGui::GetFrameHeight()));
      float fw = (w - ui::s(12) - ui::s(40)) / 2;
      for (int k = 0; k < 2; k++) {
        if (k) ImGui::SameLine(0, ui::s(12));
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(k ? "Y" : "X");
        ImGui::SameLine(0, ui::s(6));
        int v = k ? l.y : l.x;
        ImGui::SetNextItemWidth(fw);
        ImGui::PushID(k + 10);
        if (ImGui::InputInt("##v", &v, 1, 8)) { v = std::clamp(v, -200, 200); if (v != (k ? l.y : l.x)) { checkpoint("Change frame"); (k ? l.y : l.x) = v; changed(); } }
        if (ImGui::IsItemActivated()) sel.layer = (int)i;
        ImGui::PopID();
      }
      ImGui::SetCursorScreenPos(a);
      ImGui::InvisibleButton("##sel", ImVec2(w, rh));
      if (ImGui::IsItemClicked()) sel.layer = (int)i;
      ImGui::SetCursorScreenPos(ImVec2(a.x, a.y + rh + ui::s(4)));
      ImGui::Dummy(ImVec2(0, 0));
      ImGui::PopID();
    }
    if (act >= 0) {
      sel.layer = actI;
      if (act == 2) { sel.sprite = f.layers[actI].s; setMode(M_SPRITES); }
      else {
        checkpoint("Change frame");
        if (act == 3) { f.layers.erase(f.layers.begin() + actI); sel.layer = std::max(0, actI - 1); }
        else if (act == 0 && actI > 0) { std::swap(f.layers[actI], f.layers[actI - 1]); sel.layer = actI - 1; }
        else if (act == 1 && actI < (int)f.layers.size() - 1) { std::swap(f.layers[actI], f.layers[actI + 1]); sel.layer = actI + 1; }
        changed();
      }
    }
    ImGui::BeginDisabled(f.layers.size() >= 8);
    if (ui::button("Add sprite")) {
      checkpoint("Add sprite");
      const Layer* last = f.layers.empty() ? nullptr : &f.layers.back();
      Layer nl{ sel.sprite, last ? last->x : 0, last ? last->y : 0 };
      f.layers.push_back(nl);
      sel.layer = (int)f.layers.size() - 1;
      changed();
    }
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ui::tooltip("Adds the sprite selected in the sprite list (up to 8 per frame)");
    ui::note("The first sprite lies on top, like sprite 0 on the C64. Offsets are in hires pixels; multicolour sprites share the two multicolours.");
  }
  ui::endSidebar();
}

void Studio::viewObjects() {
  clampSel();
  beginBody();
  const auto& th = app::theme();
  float pad = PAD();
  ImVec2 av = ImGui::GetContentRegionAvail();
  float listH = std::clamp(av.y * 0.28f, ui::s(150), ui::s(240));
  ImGui::SetCursorPos(ImVec2(pad, pad * 0.7f));
  if (p.objects.empty()) {
    bool c = false;
    ImGui::BeginGroup();
    ui::emptyState("No objects yet", "Objects are made of sprites: several sprites on top of each other (for example a hires outline over a multicolour sprite, "
                   "or a large figure from four sprites) and several frames for an animation. New starts one with the sprite you are drawing.", "New object", &c);
    ImGui::EndGroup();
    if (c) {
      checkpoint("New object");
      Object o; o.name = "object 0"; o.speed = 8; Frame f; f.layers.push_back({ sel.sprite, 0, 0 }); o.frames.push_back(f);
      p.objects.push_back(o); sel.object = 0; sel.frame = 0; sel.layer = 0; changed();
    }
    objStatus.clear();
    endBody();
    return;
  }
  Object& o = p.objects[sel.object];
  // ---- animation
  if (playing) {
    double t = app::now();
    if (t - playLast >= 0.02) {
      playTicks += (int)std::floor((t - playLast) / 0.02); playLast = t;
      if (playTicks >= o.speed) { playTicks = 0; playFrame = (playFrame + 1) % (int)o.frames.size(); }
    }
    playFrame = std::min(playFrame, (int)o.frames.size() - 1);
  }
  ImGui::PushFont(app::fontBold, 0);
  ImGui::AlignTextToFramePadding();
  ImGui::Text("Object %d", sel.object);
  ImGui::PopFont();
  ImGui::SameLine();
  ImGui::TextDisabled("frame %d of %d", (playing ? playFrame : sel.frame) + 1, (int)o.frames.size());
  ImGui::SameLine(0, ui::s(20));
  if (ui::button(playing ? "Stop" : "Play", !playing)) { if (playing) stopPlay(); else { playing = true; playFrame = sel.frame; playTicks = 0; playLast = app::now(); } }
  if (ImGui::IsItemHovered()) ui::tooltip("Space");
  ImGui::SameLine(0, ui::s(16));
  ui::check("Show the previous frame", onion);

  // ---- stage
  float stW = av.x - 2 * pad, stH = av.y - listH - ImGui::GetFrameHeight() * 2 - pad * 3;
  ImGui::SetCursorPosX(pad);
  ImVec2 a = ImGui::GetCursorScreenPos();
  ImGui::InvisibleButton("##stage", ImVec2(stW, stH));
  bool hov = ImGui::IsItemHovered();
  Bounds b = bounds(o);
  int m = 12, bw = b.x1 - b.x0 + 2 * m, bh = b.y1 - b.y0 + 2 * m;
  int sc = std::max(1, std::min(8, (int)std::floor(std::min(stW / bw, stH / bh))));
  float ox = std::round(a.x + (stW - (b.x1 - b.x0) * sc) / 2 - b.x0 * sc), oy = std::round(a.y + (stH - (b.y1 - b.y0) * sc) / 2 - b.y0 * sc);
  // the picture at 1× over the area that can be seen
  int x0 = (int)std::floor((a.x - ox) / sc), y0 = (int)std::floor((a.y - oy) / sc);
  int W = (int)std::ceil(stW / sc) + 1, H = (int)std::ceil(stH / sc) + 1;
  Image img(W, H);
  fillImage(img, p.colors.bg);
  const Frame& f = playing ? o.frames[playFrame] : o.frames[sel.frame];
  if (!playing && onion && sel.frame > 0) {
    Image g(W, H, 0);
    drawFrame(g, o.frames[sel.frame - 1], -x0, -y0, 1);
    for (size_t i = 0; i < img.px.size(); i++)
      if (g.px[i]) {
        uint32_t A = img.px[i], B = g.px[i];
        img.px[i] = 0xFF000000u | ((((A & 255) + (B & 255)) >> 1)) | (((((A >> 8) & 255) + ((B >> 8) & 255)) >> 1) << 8) | (((((A >> 16) & 255) + ((B >> 16) & 255)) >> 1) << 16);
      }
  }
  drawFrame(img, f, -x0, -y0, 1);
  stageTex.update(img.px.data(), W, H, W * 4, false, true);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  dl->PushClipRect(a, ImVec2(a.x + stW, a.y + stH), true);
  ImVec2 ia(ox + x0 * sc, oy + y0 * sc);
  drawTex(dl, stageTex, ia, ImVec2(ia.x + W * sc, ia.y + H * sc));
  if (!playing) {
    ImU32 dc = IM_COL32(255, 255, 255, 90);
    for (float y = a.y; y < a.y + stH; y += 6) dl->AddLine(ImVec2(ox + 0.5f, y), ImVec2(ox + 0.5f, std::min(y + 3, a.y + stH)), dc);
    for (float x = a.x; x < a.x + stW; x += 6) dl->AddLine(ImVec2(x, oy + 0.5f), ImVec2(std::min(x + 3, a.x + stW), oy + 0.5f), dc);
    if (sel.layer < (int)f.layers.size()) {
      const Layer& l = f.layers[sel.layer];
      if (l.s >= 0 && l.s < (int)p.sprites.size()) {
        const Sprite& s = p.sprites[l.s];
        float lx = ox + l.x * sc, ly = oy + l.y * sc, w = 24.0f * (s.xe ? 2 : 1) * sc, h = 21.0f * (s.ye ? 2 : 1) * sc;
        dl->AddRect(ImVec2(lx - 2, ly - 2), ImVec2(lx + w + 2, ly + h + 2), IM_COL32(240, 164, 0, 255), 0.0f, 0, 2.0f);
      }
    }
  }
  dl->AddRect(a, ImVec2(a.x + stW, a.y + stH), th.line);
  dl->PopClipRect();
  // ---- moving sprites
  ImGuiIO& io = ImGui::GetIO();
  float mx = (io.MousePos.x - ox) / sc, my = (io.MousePos.y - oy) / sc;
  objStatus = hov ? "x " + std::to_string((int)std::floor(mx)) + ", y " + std::to_string((int)std::floor(my)) : S();
  if (!playing && hov && ImGui::IsItemClicked()) {
    Frame& cf = o.frames[sel.frame];
    for (size_t i = 0; i < cf.layers.size(); i++) {
      const Layer& l = cf.layers[i];
      if (l.s < 0 || l.s >= (int)p.sprites.size()) continue;
      const Sprite& s = p.sprites[l.s];
      float lx = mx - l.x, ly = my - l.y;
      if (lx >= 0 && ly >= 0 && lx < 24 * (s.xe ? 2 : 1) && ly < 21 * (s.ye ? 2 : 1)) {
        sel.layer = (int)i;
        objDrag = { true, false, io.MousePos.x, io.MousePos.y, l.x, l.y };
        break;
      }
    }
  }
  if (objDrag.on) {
    Frame& cf = o.frames[sel.frame];
    if (!ImGui::IsMouseDown(0) || sel.layer >= (int)cf.layers.size()) { if (objDrag.moved) changed(); objDrag.on = false; }
    else {
      int dx = (int)std::lround((io.MousePos.x - objDrag.x) / sc), dy = (int)std::lround((io.MousePos.y - objDrag.y) / sc);
      if (!objDrag.moved && (dx || dy)) { checkpoint("Move sprite"); objDrag.moved = true; }
      if (objDrag.moved) { cf.layers[sel.layer].x = objDrag.lx + dx; cf.layers[sel.layer].y = objDrag.ly + dy; version++; }
    }
  }

  // ---- frames
  ImGui::Dummy(ImVec2(0, pad * 0.3f));
  ImGui::SetCursorPosX(pad);
  listHeader("Frames", (int)o.frames.size());
  ImGui::SameLine(0, ui::s(16));
  int r = buttonRow({ "Add", "Add with next sprites", "\xE2\x97\x80", "\xE2\x96\xB6", "Delete" },
                    { "A new frame like the current one", "A new frame with the next sprites (animation)", "Move one place back", "Move one place on", "" });
  if (r >= 0) {
    stopPlay();
    int i = sel.frame;
    if (r == 0 || r == 1) {
      Frame nf = o.frames[i];
      bool ok = true;
      if (r == 1) {
        std::vector<int> used;
        for (auto& l : nf.layers) if (std::find(used.begin(), used.end(), l.s) == used.end()) used.push_back(l.s);
        int step = used.empty() ? 1 : (int)used.size();
        for (auto& l : nf.layers) { l.s += step; if (l.s >= (int)p.sprites.size()) ok = false; }
        if (!ok) app::toast("There are not enough sprites after these: draw them first.");
      }
      if (ok) { checkpoint("New frame"); o.frames.insert(o.frames.begin() + i + 1, nf); sel.frame = i + 1; changed(); }
    } else if (r == 4) {
      if (o.frames.size() <= 1) app::toast("An object needs at least one frame.");
      else { checkpoint("Delete frame"); o.frames.erase(o.frames.begin() + i); sel.frame = std::min(i, (int)o.frames.size() - 1); changed(); }
    } else {
      int j = i + (r == 2 ? -1 : 1);
      if (j >= 0 && j < (int)o.frames.size()) { checkpoint("Move frame"); std::swap(o.frames[i], o.frames[j]); sel.frame = j; changed(); }
    }
  }
  Bounds fb = bounds(o);
  int fw = fb.x1 - fb.x0, fh = fb.y1 - fb.y0, fsc = std::max(1, std::min(2, 96 / std::max(fw, fh)));
  frameAtlas.build((int)o.frames.size(), fw * fsc, fh * fsc, version * 131 + sel.object, [this, &o, fb, fsc](Image& img, int i, int x, int y) {
    drawFrame(img, o.frames[i], x - fb.x0 * fsc, y - fb.y0 * fsc, fsc);
  });
  ImGui::SetCursorPosX(pad);
  float thH = std::max(ui::s(80), ImGui::GetContentRegionAvail().y - pad * 0.6f);
  ImGui::BeginChild("##fwrap", ImVec2(av.x - 2 * pad, thH));
  float k = std::min(1.0f, ui::s(110) / std::max(fw * fsc, fh * fsc));
  int c = ped::thumbs("##frames", frameAtlas, playing ? playFrame : sel.frame, ImVec2(std::round(fw * fsc * k * ui::s(1)), std::round(fh * fsc * k * ui::s(1))),
                      [](int i) { return "Frame " + std::to_string(i + 1); }, thH);
  ImGui::EndChild();
  if (c >= 0) { stopPlay(); sel.frame = c; clampSel(); }
  endBody();
}

// ================================================================ characters
std::vector<S> Studio::charSlotNames(int c) const {
  return charIsMc(c) ? std::vector<S>{ "Background ($D021)", "Multicolour 1 ($D022)", "Multicolour 2 ($D023)", "Character colour" }
                     : std::vector<S>{ "Background ($D021)", "Character colour" };
}
void Studio::charOp(const char* o) {
  S op = o;
  int c = sel.chr;
  if (op == "copy") { memcpy(clipChar, p.chars + c * 8, 8); clipCharCol = p.charCols[c]; haveClipChar = true; app::toast("Character copied."); return; }
  if (op == "paste") {
    if (!haveClipChar) { app::toast("Copy a character first."); return; }
    checkpoint("Paste"); memcpy(p.chars + c * 8, clipChar, 8); p.charCols[c] = (uint8_t)clipCharCol; changed(); return;
  }
  if (op == "rotate" && charIsMc(c)) { app::toast("Multicolour characters cannot be rotated: their pixels are double-wide."); return; }
  checkpoint("Change character");
  ps::charOp(p.chars, c, op, charIsMc(c));
  changed();
}

// the 16×16 character set; click selects
void Studio::drawCharGrid(const char* id, float g, bool) {
  const auto& th = app::theme();
  int G = std::max(1, (int)g), CELL = 8 * G + 2, W = 16 * CELL;
  Image img(W, W);
  ImU32 gap = th.dark ? IM_COL32(58, 62, 70, 255) : IM_COL32(220, 221, 230, 255);
  std::fill(img.px.begin(), img.px.end(), gap);
  for (int c = 0; c < 256; c++) drawChar(img, (c % 16) * CELL + 1, (c >> 4) * CELL + 1, p.chars, c, p.charCols[c], p.colors, p.charMc, G);
  charGridTex.update(img.px.data(), W, W, W * 4, false, true);
  ImVec2 a = ImGui::GetCursorScreenPos();
  ImGui::InvisibleButton(id, ImVec2((float)W, (float)W));
  ImDrawList* dl = ImGui::GetWindowDrawList();
  drawTex(dl, charGridTex, a, ImVec2(a.x + W, a.y + W));
  int s = sel.chr;
  dl->AddRect(ImVec2(a.x + (s % 16) * CELL, a.y + (s >> 4) * CELL), ImVec2(a.x + (s % 16 + 1) * CELL, a.y + ((s >> 4) + 1) * CELL), IM_COL32(240, 164, 0, 255), 0.0f, 0, 2.0f);
  if (ImGui::IsItemHovered()) {
    ImVec2 mp = ImGui::GetIO().MousePos;
    int x = (int)((mp.x - a.x) / CELL), y = (int)((mp.y - a.y) / CELL);
    if (x >= 0 && y >= 0 && x < 16 && y < 16) {
      int c = y * 16 + x;
      dl->AddRect(ImVec2(a.x + x * CELL, a.y + y * CELL), ImVec2(a.x + (x + 1) * CELL, a.y + (y + 1) * CELL), IM_COL32(255, 255, 255, 200));
      if (ImGui::IsItemClicked()) sel.chr = c;
      char t[48]; snprintf(t, sizeof t, "Character $%02X (%d)", c, c);
      ui::tooltip(t);
    }
  }
}

void Studio::sidebarChars() {
  ui::beginSidebar(320);
  int c = sel.chr;
  ui::section("Colours", true);
  int md = p.charMc ? 1 : 0;
  ui::label("Mode");
  if (ui::segmented("cmode", md, { "Hires", "Multicolour" }, ImGui::GetContentRegionAvail().x)) { checkpoint("Mode"); p.charMc = md == 1; changed(); }
  ImGui::Dummy(ImVec2(0, ui::s(4)));
  auto names = charSlotNames(c);
  std::vector<int> cols = charSlots(p.charCols[c], p.colors, p.charMc).slots;
  for (int b = 0; b < 2; b++) if (chrSlot[b] >= (int)names.size()) chrSlot[b] = b == 0 ? (int)names.size() - 1 : 0;
  ped::slots("cslots", names, cols, chrSlot[0], chrSlot[1]);
  ImGui::Dummy(ImVec2(0, ui::s(4)));
  int btn = 0, col = ped::palette("cpal", cols[chrSlot[0]], cols[chrSlot[1]], &btn);
  if (col >= 0) {
    int slot = chrSlot[btn];
    bool mc = charIsMc(c);
    checkpoint("Colour");
    if (slot == 0) p.colors.bg = col;
    else if (mc && slot == 1) p.colors.chrMc1 = col;
    else if (mc && slot == 2) p.colors.chrMc2 = col;
    else if (slot == (int)names.size() - 1) p.charCols[c] = (uint8_t)(mc ? (col & 7) | 8 : col);
    changed();
  }
  if (p.charMc) {
    bool mcc = charIsMc(c);
    if (ui::check("This character is multicolour", mcc)) { checkpoint("Multicolour"); p.charCols[c] = (uint8_t)(mcc ? (p.charCols[c] & 7) | 8 : p.charCols[c] & 7); changed(); }
  }
  ui::note(p.charMc ? "Multicolour characters have double-wide pixels and use colours 0\xE2\x80\x93" "7 as their own colour, like on the C64 (colour RAM 8\xE2\x80\x93" "15)."
                    : "Every character has its own colour (colour RAM). Left button paints with the L slot, right button with the R slot.");
  if (ui::button("Give all characters this colour", false, -1)) { checkpoint("Colours"); memset(p.charCols, p.charCols[c], 256); changed(); }

  ui::section("Start from");
  float w = ImGui::GetContentRegionAvail().x;
  if (ui::button("C64 characters, upper case", false, w)) { checkpoint("Character set"); memcpy(p.chars, rom, 2048); changed(); }
  if (ui::button("C64 characters, lower case", false, w)) { checkpoint("Character set"); memcpy(p.chars, rom + 2048, 2048); changed(); }
  if (ui::button("Empty character set", false, w)) { checkpoint("Character set"); memset(p.chars, 0, 2048); changed(); }
  ImGui::Dummy(ImVec2(0, ui::s(4)));
  ui::note(romOriginal ? "Character ROM: <b>original</b> (" + app::baseName(romFrom) + ")"
                       : S("Character ROM: the free <b>MEGA65 Open ROMs</b>. Put the original <b>chargen</b> file into the data/roms folder or choose it."));
  if (ui::button("Choose a character ROM\xE2\x80\xA6", false, w)) {
    app::openFile({ { "Character ROM (4096 bytes)", "bin;rom;*" } }, [this](std::vector<S> f) {
      if (f.empty()) return;
      std::vector<uint8_t> d; S err;
      if (!app::readFile(f[0], d) || !roms::validate("chargen", d, err)) { app::message("Character ROM", err.empty() ? S("This file is not a C64 character ROM.") : err); return; }
      roms::setUserFile("chargen", f[0]); loadRom(); app::toast("Character ROM: " + app::baseName(f[0]));
    }, false, "rom");
  }
  if (!roms::userFile("chargen").empty() && ui::button("Search automatically", false, w)) { roms::setUserFile("chargen", ""); loadRom(); }
  ui::endSidebar();
}

void Studio::viewChars() {
  beginBody();
  float pad = PAD();
  ImVec2 av = ImGui::GetContentRegionAvail();
  int c = sel.chr;
  bool mc = charIsMc(c);
  ImGui::SetCursorPos(ImVec2(pad, pad * 0.7f));
  ImGui::PushFont(app::fontBold, 0);
  ImGui::Text("Character $%02X (%d)", c, c);
  ImGui::PopFont();
  ImGui::SameLine();
  ImGui::TextDisabled("%s", mc ? "multicolour" : "hires");
  float rowH = ImGui::GetFrameHeight();
  float textH = ui::s(150);
  float areaH = av.y - textH - rowH * 2 - pad * 3.2f - ImGui::GetTextLineHeight();
  int G = std::clamp((int)std::floor(((std::min(areaH, (av.x - 2 * pad) * 0.5f)) / 16 - 2) / 8), 1, 3);
  float gridW = (float)(16 * (8 * G + 2));
  float edW = std::min(av.x - 2 * pad - gridW - pad, std::max(areaH, gridW));
  ImGui::SetCursorPosX(pad);
  ImVec2 top = ImGui::GetCursorPos();
  ped::Ops o;
  o.w = mc ? 4 : 8; o.h = 8; o.aspect = mc ? 2 : 1;
  o.get = [this, c, mc](int x, int y) { return getPx(p.chars + c * 8, 1, x, y, mc); };
  o.set = [this, c, mc](int x, int y, int v) { setPx(p.chars + c * 8, 1, x, y, mc, v); };
  std::vector<int> cols = charSlots(p.charCols[c], p.colors, p.charMc).slots;
  auto names = charSlotNames(c);
  o.rgba = [cols](int v) { return rgba(cols[std::clamp(v, 0, (int)cols.size() - 1)]); };
  o.paint = [this, cols](int b) { return std::min(chrSlot[b], (int)cols.size() - 1); };
  o.begin = [this](const char* l) { checkpoint(l); };
  o.end = [this]() { changed(); };
  o.pick = [this](int v, int b) { chrSlot[b] = v; };
  o.hover = [this, c, mc, names](int x, int y) {
    chrStatus = x < 0 ? S() : "x " + std::to_string(mc ? x * 2 : x) + ", y " + std::to_string(y) + DOT + names[getPx(p.chars + c * 8, 1, x, y, mc)];
  };
  chrEd.view.zoomable = false; chrEd.view.maxZoom = 48;
  chrEd.draw("##ced", ImVec2(edW, areaH), o);
  ImGui::SetCursorPos(ImVec2(pad + edW + pad, top.y + std::max(0.0f, (areaH - gridW) / 2)));
  drawCharGrid("##cgrid", (float)G, false);
  ImGui::SetCursorPos(ImVec2(pad, top.y + areaH + ui::s(6)));
  int r = buttonRow({ "\xE2\x86\x90", "\xE2\x86\x92", "\xE2\x86\x91", "\xE2\x86\x93", "Flip \xE2\x86\x94", "Flip \xE2\x86\x95", "Rotate", "Invert", "Clear", "Copy", "Paste" },
                    { "Shift left", "Shift right", "Shift up", "Shift down", "Mirror left to right", "Mirror top to bottom", "Turn by 90\xC2\xB0", "", "", "Ctrl+C", "Ctrl+V" },
                    { false, false, false, false, false, false, mc });
  static const char* OPS[] = { "left", "right", "up", "down", "fliph", "flipv", "rotate", "invert", "clear", "copy", "paste" };
  if (r >= 0) charOp(OPS[r]);
  ImGui::Dummy(ImVec2(0, pad * 0.6f));
  ImGui::SetCursorPosX(pad);
  ImGui::PushFont(app::fontBold, 0);
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted("Try the characters");
  ImGui::PopFont();
  ImGui::SameLine(0, ui::s(12));
  ImGui::SetNextItemWidth(std::min(ui::s(520), av.x - 2 * pad - ui::s(160)));
  ImGui::InputText("##try", &tryText);
  if (tryText.size() > 80) tryText.resize(80);
  // text preview: the screen codes of the typed text
  std::vector<char32_t> chars;
  for (size_t i = 0; i < tryText.size();) {
    unsigned char b = tryText[i];
    char32_t u = b; int n = 1;
    if (b >= 0xF0 && i + 3 < tryText.size() + 1) { u = ((b & 7) << 18) | ((tryText[i + 1] & 63) << 12) | ((tryText[i + 2] & 63) << 6) | (tryText[i + 3] & 63); n = 4; }
    else if (b >= 0xE0) { u = ((b & 15) << 12) | ((tryText[i + 1] & 63) << 6) | (tryText[i + 2] & 63); n = 3; }
    else if (b >= 0xC0) { u = ((b & 31) << 6) | (tryText[i + 1] & 63); n = 2; }
    chars.push_back(u); i += n;
  }
  if (chars.empty()) chars.push_back(' ');
  int lines = (int)(chars.size() + 39) / 40;
  Image img(320, lines * 8 + 8);
  fillImage(img, p.colors.bg);
  for (size_t i = 0; i < chars.size(); i++) drawChar(img, (int)(i % 40) * 8, 4 + (int)(i / 40) * 8, p.chars, screenCode(chars[i]), p.charCols[screenCode(chars[i])], p.colors, p.charMc, 1);
  textTex.update(img.px.data(), img.w, img.h, img.w * 4, false, true);
  ImGui::SetCursorPosX(pad);
  int k = std::clamp((int)std::floor((av.x - 2 * pad) / 320), 1, 2);
  ImVec2 a = ImGui::GetCursorScreenPos();
  ImGui::Dummy(ImVec2(320.0f * k, (float)img.h * k));
  drawTex(ImGui::GetWindowDrawList(), textTex, a, ImVec2(a.x + 320 * k, a.y + img.h * k));
  endBody();
}

// ================================================================ tiles
void Studio::tileImage(Image& img, int ox, int oy, const Bytes& t, int scale) const {
  for (int y = 0; y < p.tileH; y++)
    for (int x = 0; x < p.tileW; x++) {
      int c = t[y * p.tileW + x];
      drawChar(img, ox + x * 8 * scale, oy + y * 8 * scale, p.chars, c, p.charCols[c], p.colors, p.charMc, scale);
    }
}

void Studio::sidebarTiles() {
  clampSel();
  ui::beginSidebar(320);
  ui::section("Characters", true);
  float w = ImGui::GetContentRegionAvail().x;
  int G = std::clamp((int)std::floor((w / 16 - 2) / 8), 1, 3);
  float gw = 16.0f * (8 * G + 2);
  ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, (w - gw) / 2));
  drawCharGrid("##tgrid", (float)G, true);
  ImGui::TextDisabled("Character $%02X (%d)", sel.chr, sel.chr);
  ui::section("Tile size");
  std::vector<S> n8 = { "1", "2", "3", "4", "5", "6", "7", "8" };
  float hw = (w - ui::s(10)) / 2;
  int wi = tileW - 1, hi = tileH - 1;
  ImGui::BeginGroup(); ui::label("Width"); ImGui::PushID("tw"); if (ui::combo("##w", wi, n8, hw)) tileW = wi + 1; ImGui::PopID(); ImGui::EndGroup();
  ImGui::SameLine(0, ui::s(10));
  ImGui::BeginGroup(); ui::label("Height"); ImGui::PushID("th"); if (ui::combo("##h", hi, n8, hw)) tileH = hi + 1; ImGui::PopID(); ImGui::EndGroup();
  ImGui::BeginDisabled(tileW == p.tileW && tileH == p.tileH);
  if (ui::button("Change the tile size", false, w)) { checkpoint("Tile size"); resizeTiles(p, tileW, tileH); changed(); }
  ImGui::EndDisabled();
  ui::note("In characters. A smaller size cuts off the right and bottom of every tile.");
  ui::endSidebar();
}

void Studio::viewTiles() {
  clampSel();
  beginBody();
  float pad = PAD();
  ImVec2 av = ImGui::GetContentRegionAvail();
  float listH = std::clamp(av.y * 0.3f, ui::s(150), ui::s(250));
  ImGui::SetCursorPos(ImVec2(pad, pad * 0.7f));
  ImGui::PushFont(app::fontBold, 0);
  ImGui::Text("Tile %d", sel.tile);
  ImGui::PopFont();
  ImGui::SameLine();
  ImGui::TextDisabled("%d\xC3\x97%d characters", p.tileW, p.tileH);
  float edH = av.y - listH - ImGui::GetFrameHeight() * 2 - pad * 2.6f - ImGui::GetTextLineHeight();
  float edW = av.x - 2 * pad;
  int TW = p.tileW * 8, TH = p.tileH * 8;
  int ED = std::clamp((int)std::floor(std::min(edW / TW, edH / TH)), 1, 12);
  Bytes& t = p.tiles[sel.tile];
  Image img(TW, TH);
  tileImage(img, 0, 0, t, 1);
  tileEdTex.update(img.px.data(), TW, TH, TW * 4, false, true);
  ImGui::SetCursorPosX(pad);
  ImVec2 a0 = ImGui::GetCursorScreenPos();
  ImGui::InvisibleButton("##ted", ImVec2(edW, edH), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
  bool hov = ImGui::IsItemHovered();
  ImVec2 a(std::floor(a0.x + (edW - TW * ED) / 2), std::floor(a0.y + (edH - TH * ED) / 2));
  ImDrawList* dl = ImGui::GetWindowDrawList();
  drawTex(dl, tileEdTex, a, ImVec2(a.x + TW * ED, a.y + TH * ED));
  for (int x = 1; x < p.tileW; x++) dl->AddRectFilled(ImVec2(a.x + x * 8 * ED - 1, a.y), ImVec2(a.x + x * 8 * ED + 1, a.y + TH * ED), IM_COL32(240, 164, 0, 205));
  for (int y = 1; y < p.tileH; y++) dl->AddRectFilled(ImVec2(a.x, a.y + y * 8 * ED - 1), ImVec2(a.x + TW * ED, a.y + y * 8 * ED + 1), IM_COL32(240, 164, 0, 205));
  ImGuiIO& io = ImGui::GetIO();
  int cx = (int)std::floor((io.MousePos.x - a.x) / (8 * ED)), cy = (int)std::floor((io.MousePos.y - a.y) / (8 * ED));
  int i = hov && cx >= 0 && cy >= 0 && cx < p.tileW && cy < p.tileH ? cy * p.tileW + cx : -1;
  tileStatus = i < 0 ? S() : "Column " + std::to_string(cx) + ", row " + std::to_string(cy) + DOT + "character $" + hex2(t[i]);
  if (i >= 0) {
    dl->AddRect(ImVec2(a.x + cx * 8 * ED, a.y + cy * 8 * ED), ImVec2(a.x + (cx + 1) * 8 * ED, a.y + (cy + 1) * 8 * ED), IM_COL32(255, 255, 255, 220), 0.0f, 0, 2.0f);
    if (ImGui::IsItemClicked(ImGuiMouseButton_Right) || (ImGui::IsItemClicked(ImGuiMouseButton_Left) && io.KeyAlt)) sel.chr = t[i];
    else if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) { checkpoint("Change tile"); tilePainting = true; t[i] = (uint8_t)sel.chr; version++; }
  }
  if (tilePainting) {
    if (!ImGui::IsMouseDown(0)) { tilePainting = false; changed(); }
    else if (i >= 0 && t[i] != sel.chr) { t[i] = (uint8_t)sel.chr; version++; }
  }
  // ---- list
  ImGui::SetCursorPos(ImVec2(pad, ImGui::GetCursorPosY() + pad * 0.5f));
  listHeader("All tiles", (int)p.tiles.size());
  ImGui::SameLine(0, ui::s(16));
  int r = buttonRow({ "Add", "Duplicate", "\xE2\x97\x80", "\xE2\x96\xB6", "Delete" }, { "", "", "Move one place back", "Move one place on", "" });
  if (r >= 0) {
    auto& list = p.tiles;
    auto& m = p.map.cells;
    int k = sel.tile;
    if (r <= 1) {
      if (list.size() >= 1024) app::toast("1024 tiles at most.");
      else {
        checkpoint(r == 0 ? "New tile" : "Duplicate tile");
        list.insert(list.begin() + k + 1, r == 0 ? Bytes(p.tileW * p.tileH, 0x20) : list[k]);
        for (auto& v : m) if (v > k) v++;
        sel.tile = k + 1; changed();
      }
    } else if (r == 4) {
      if (list.size() <= 1) app::toast("A level needs at least one tile.");
      else {
        checkpoint("Delete tile");
        list.erase(list.begin() + k);
        for (auto& v : m) { if (v == k) v = 0; else if (v > k) v--; }
        sel.tile = std::min(k, (int)list.size() - 1); changed();
      }
    } else {
      int j = k + (r == 2 ? -1 : 1);
      if (j >= 0 && j < (int)list.size()) {
        checkpoint("Move tile");
        std::swap(list[k], list[j]);
        for (auto& v : m) { if (v == k) v = (uint16_t)j; else if (v == j) v = (uint16_t)k; }
        sel.tile = j; changed();
      }
    }
  }
  int sc = std::clamp(48 / (8 * std::max(p.tileW, p.tileH)), 1, 3);
  tileAtlas.build((int)p.tiles.size(), TW * sc, TH * sc, version, [this, sc](Image& im, int k, int x, int y) { tileImage(im, x, y, p.tiles[k], sc); });
  ImGui::SetCursorPosX(pad);
  float thH = std::max(ui::s(80), ImGui::GetContentRegionAvail().y - pad * 0.6f);
  ImGui::BeginChild("##twrap", ImVec2(av.x - 2 * pad, thH));
  int c = ped::thumbs("##tlist", tileAtlas, sel.tile, ImVec2(TW * sc * ui::s(1), TH * sc * ui::s(1)), [](int k) { return std::to_string(k); }, thH);
  ImGui::EndChild();
  if (c >= 0) sel.tile = c;
  endBody();
}

// ================================================================ level
void Studio::buildTilePx() {
  uint64_t h = 7;
  for (int i = 0; i < 2048; i++) h = h * 31 + p.chars[i];
  for (int i = 0; i < 256; i++) h = h * 31 + p.charCols[i];
  for (auto& t : p.tiles) for (uint8_t v : t) h = h * 31 + v;
  const Colors& c = p.colors;
  h = h * 31 + p.tiles.size(); h = h * 31 + p.tileW * 16 + p.tileH; h = h * 31 + c.bg * 4096 + c.chrMc1 * 256 + c.chrMc2 * 16 + p.charMc;
  if (h == tilePxKey) return;
  tilePxKey = h;
  int tw = p.tileW * 8, th = p.tileH * 8;
  tilePx.assign(p.tiles.size() * tw * th, 0);
  Image one(tw, th);
  for (size_t i = 0; i < p.tiles.size(); i++) {
    tileImage(one, 0, 0, p.tiles[i], 1);
    std::copy(one.px.begin(), one.px.end(), tilePx.begin() + i * tw * th);
  }
}

void Studio::sidebarLevel() {
  clampSel();
  buildTilePx();
  ui::beginSidebar(320);
  ui::section("Level size", true);
  float w = ImGui::GetContentRegionAvail().x, hw = (w - ui::s(10)) / 2;
  ImGui::BeginGroup(); ImGui::PushID("mw"); ui::integer("Width", mapW, 1, 1024, p.map.w, hw); ImGui::PopID(); ImGui::EndGroup();
  ImGui::SameLine(0, ui::s(10));
  ImGui::BeginGroup(); ImGui::PushID("mh"); ui::integer("Height", mapH, 1, 1024, p.map.h, hw); ImGui::PopID(); ImGui::EndGroup();
  ImGui::BeginDisabled(mapW == p.map.w && mapH == p.map.h);
  if (ui::button("Change the level size", false, w)) { checkpoint("Level size"); resizeMap(p, mapW, mapH); changed(); }
  ImGui::EndDisabled();
  char hint[160];
  snprintf(hint, sizeof hint, "In tiles of %d\xC3\x97%d characters: %g \xC3\x97 %g screens.", p.tileW, p.tileH, std::round(p.map.w * p.tileW / 40.0 * 10) / 10,
           std::round(p.map.h * p.tileH / 25.0 * 10) / 10);
  ui::note(hint);
  ui::section("Tiles");
  int tw = p.tileW * 8, th = p.tileH * 8;
  int sc = std::clamp(40 / (8 * std::max(p.tileW, p.tileH)), 1, 2);
  mapTileAtlas.build((int)p.tiles.size(), tw * sc, th * sc, tilePxKey, [this, tw, th, sc](Image& img, int i, int ox, int oy) {
    for (int y = 0; y < th * sc; y++)
      for (int x = 0; x < tw * sc; x++) img.px[(size_t)(oy + y) * img.w + ox + x] = tilePx[(size_t)i * tw * th + (y / sc) * tw + x / sc];
  });
  float h = std::max(ui::s(160), ImGui::GetContentRegionAvail().y - ui::s(24));
  int c = ped::thumbs("##mtiles", mapTileAtlas, sel.mapTile, ImVec2(tw * sc * ui::s(1), th * sc * ui::s(1)), [](int i) { return std::to_string(i); }, h);
  if (c >= 0) sel.mapTile = c;
  ui::endSidebar();
}

void Studio::viewLevel() {
  clampSel();
  buildTilePx();
  beginBody();
  ImVec2 av = ImGui::GetContentRegionAvail();
  Map& m = p.map;
  int tw = p.tileW * 8, th = p.tileH * 8, CW = m.w * tw, CH = m.h * th;
  ImVec2 pos = ImGui::GetCursorScreenPos();
  ImGui::InvisibleButton("##map", av, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
  bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  ImGuiIO& io = ImGui::GetIO();
  mapView.maxZoom = 8;
  if (mapView.zoom == 0) { mapView.origin = pos; mapView.size = av; mapView.zoom = 2; mapView.ox = 12; mapView.oy = 12; }
  mapView.layout(pos, av, (float)CW, (float)CH, 12);
  if (hov && io.MouseWheel != 0) { mapView.wheel(io.MouseWheel, io.MousePos); mapView.layout(pos, av, (float)CW, (float)CH, 12); }
  if (act && ImGui::IsMouseDown(ImGuiMouseButton_Middle) && (io.MouseDelta.x || io.MouseDelta.y)) { mapView.ox += io.MouseDelta.x; mapView.oy += io.MouseDelta.y; mapView.layout(pos, av, (float)CW, (float)CH, 12); }
  int z = mapView.zoom;
  float ox = pos.x + mapView.ox, oy = pos.y + mapView.oy;
  int cx = (int)std::floor((io.MousePos.x - ox) / (tw * z)), cy = (int)std::floor((io.MousePos.y - oy) / (th * z));
  bool inside = hov && cx >= 0 && cy >= 0 && cx < m.w && cy < m.h;
  mapHX = inside ? cx : -1; mapHY = inside ? cy : -1;
  auto put = [&](int x, int y, int v) { if (x >= 0 && y >= 0 && x < m.w && y < m.h) m.cells[(size_t)y * m.w + x] = (uint16_t)v; };
  // ---- mouse
  if (inside && !mapDrag.on && (ImGui::IsItemClicked(ImGuiMouseButton_Left) || ImGui::IsItemClicked(ImGuiMouseButton_Right))) {
    bool right = ImGui::IsItemClicked(ImGuiMouseButton_Right);
    ped::Tool t = io.KeyAlt || right ? ped::Pick : ped::tool;
    if (t == ped::Pick) sel.mapTile = m.cells[(size_t)cy * m.w + cx];
    else if (t == ped::Fill) {
      int from = m.cells[(size_t)cy * m.w + cx], v = sel.mapTile;
      if (from != v) {
        checkpoint("Fill");
        std::vector<std::pair<int, int>> st = { { cx, cy } };
        while (!st.empty()) {
          auto [x, y] = st.back(); st.pop_back();
          if (x < 0 || y < 0 || x >= m.w || y >= m.h || m.cells[(size_t)y * m.w + x] != from) continue;
          m.cells[(size_t)y * m.w + x] = (uint16_t)v;
          st.push_back({ x + 1, y }); st.push_back({ x - 1, y }); st.push_back({ x, y + 1 }); st.push_back({ x, y - 1 });
        }
        changed();
      }
    } else {
      if (t == ped::Oval) t = ped::FRect;
      mapDrag = { true, t, cx, cy, cx, cy, sel.mapTile, 0 };
      if (t == ped::Pen) { checkpoint("Draw"); put(cx, cy, sel.mapTile); version++; }
    }
  }
  if (mapDrag.on) {
    int x = std::clamp(cx, 0, m.w - 1), y = std::clamp(cy, 0, m.h - 1);
    if (mapDrag.tool == ped::Pen && (x != mapDrag.lx || y != mapDrag.ly)) { ped::line(mapDrag.lx, mapDrag.ly, x, y, [&](int px, int py) { put(px, py, mapDrag.v); }); version++; }
    mapDrag.lx = x; mapDrag.ly = y;
    if (!ImGui::IsMouseDown(0)) {
      mapDrag.on = false;
      if (mapDrag.tool != ped::Pen) {
        checkpoint("Draw");
        ped::Tool st = mapDrag.tool == ped::Line ? ped::Line : mapDrag.tool == ped::Rect ? ped::Rect : ped::FRect;
        for (auto& q : ped::shape(st, mapDrag.sx, mapDrag.sy, mapDrag.lx, mapDrag.ly)) put(q.first, q.second, mapDrag.v);
      }
      changed();
    }
  }
  mapStatus = inside ? "Tile column " + std::to_string(cx) + ", row " + std::to_string(cy) + DOT + "characters " + std::to_string(cx * p.tileW) + ", " +
                       std::to_string(cy * p.tileH) + DOT + "screen " + std::to_string(cx * p.tileW / 40 + 1) + DOT + "tile " + std::to_string(m.cells[(size_t)cy * m.w + cx])
                     : S();
  // ---- picture of the part that can be seen (1 pixel per C64 pixel)
  int vx0 = std::max(0, (int)std::floor((pos.x - ox) / z)), vy0 = std::max(0, (int)std::floor((pos.y - oy) / z));
  int vx1 = std::min(CW, (int)std::ceil((pos.x + av.x - ox) / z)), vy1 = std::min(CH, (int)std::ceil((pos.y + av.y - oy) / z));
  ImDrawList* dl = ImGui::GetWindowDrawList();
  dl->PushClipRect(pos, ImVec2(pos.x + av.x, pos.y + av.y), true);
  dl->AddRectFilled(pos, ImVec2(pos.x + av.x, pos.y + av.y), app::theme().dark ? IM_COL32(30, 32, 37, 255) : IM_COL32(214, 216, 224, 255));
  if (vx1 > vx0 && vy1 > vy0 && !tilePx.empty()) {
    int W = vx1 - vx0, H = vy1 - vy0;
    std::vector<uint32_t> img((size_t)W * H);
    std::vector<std::pair<int, int>> pts;
    std::vector<uint8_t> mark;
    if (mapDrag.on && mapDrag.tool != ped::Pen) {
      ped::Tool st = mapDrag.tool == ped::Line ? ped::Line : mapDrag.tool == ped::Rect ? ped::Rect : ped::FRect;
      pts = ped::shape(st, mapDrag.sx, mapDrag.sy, mapDrag.lx, mapDrag.ly);
      mark.assign((size_t)m.w * m.h, 0);
      for (auto& q : pts) mark[(size_t)q.second * m.w + q.first] = 1;
    }
    size_t tsz = (size_t)tw * th;
    for (int y = 0; y < H; y++) {
      int Y = vy0 + y, ty = Y / th, py = Y % th;
      for (int x = 0; x < W; x++) {
        int X = vx0 + x, tx = X / tw, pxx = X % tw;
        int ti = m.cells[(size_t)ty * m.w + tx];
        if (ti >= (int)p.tiles.size()) ti = 0;
        uint32_t c = tilePx[ti * tsz + (size_t)py * tw + pxx];
        if (!mark.empty() && mark[(size_t)ty * m.w + tx]) blendInto(&c, tilePx[(size_t)mapDrag.v * tsz + (size_t)py * tw + pxx], 0.65f);
        img[(size_t)y * W + x] = c;
      }
    }
    mapTex.update(img.data(), W, H, W * 4, false, true);
    ImVec2 ia(ox + vx0 * z, oy + vy0 * z);
    drawTex(dl, mapTex, ia, ImVec2(ia.x + W * z, ia.y + H * z));
    if (mapGrid && tw * z >= 8) {
      ImU32 gc = IM_COL32(255, 255, 255, 46);
      for (int x = vx0 / tw; x <= vx1 / tw; x++) dl->AddRectFilled(ImVec2(ox + x * tw * z, ia.y), ImVec2(ox + x * tw * z + 1, ia.y + H * z), gc);
      for (int y = vy0 / th; y <= vy1 / th; y++) dl->AddRectFilled(ImVec2(ia.x, oy + y * th * z), ImVec2(ia.x + W * z, oy + y * th * z + 1), gc);
    }
    if (mapScreens) {
      ImU32 sc = IM_COL32(240, 164, 0, 217);
      for (int x = 320; x < CW; x += 320) if (x >= vx0 && x <= vx1) dl->AddRectFilled(ImVec2(ox + x * z - 1, ia.y), ImVec2(ox + x * z + 1, ia.y + H * z), sc);
      for (int y = 200; y < CH; y += 200) if (y >= vy0 && y <= vy1) dl->AddRectFilled(ImVec2(ia.x, oy + y * z - 1), ImVec2(ia.x + W * z, oy + y * z + 1), sc);
    }
    if (inside && !mapDrag.on) dl->AddRect(ImVec2(ox + cx * tw * z + 1, oy + cy * th * z + 1), ImVec2(ox + (cx + 1) * tw * z - 1, oy + (cy + 1) * th * z - 1), IM_COL32(255, 255, 255, 255), 0.0f, 0, 2.0f);
  }
  // zoom badge
  char zb[32]; snprintf(zb, sizeof zb, "%d\xC3\x97", z);
  ImVec2 ts = ImGui::CalcTextSize(zb);
  ImVec2 zp(pos.x + av.x - ts.x - ui::s(18), pos.y + av.y - ts.y - ui::s(14));
  dl->AddRectFilled(ImVec2(zp.x - ui::s(6), zp.y - ui::s(3)), ImVec2(zp.x + ts.x + ui::s(6), zp.y + ts.y + ui::s(3)), IM_COL32(0, 0, 0, 140), ui::s(4));
  dl->AddText(zp, IM_COL32(255, 255, 255, 230), zb);
  dl->PopClipRect();
  if (mapDrag.on) app::animate();
  endBody();
}

// ================================================================ bitmap
void Studio::bitmapMode(bool mc) {
  Bitmap& b = p.bitmap;
  if (mc == b.mc) return;
  checkpoint("Mode");
  int w = mc ? 160 : 320;
  std::vector<uint32_t> px((size_t)w * 200);
  for (int y = 0; y < 200; y++)
    for (int x = 0; x < w; x++) px[(size_t)y * w + x] = rgba(mc ? bmGet(b, x * 2, y) : bmGet(b, x >> 1, y));
  ConvertOptions o; o.mc = mc; o.dither = 0; o.bg = mc ? -1 : 0;
  Bitmap n = convert(px, o);
  n.border = b.border;
  p.bitmap = n;
  changed();
}
void Studio::clearBitmap() {
  checkpoint("Clear picture");
  Bitmap& b = p.bitmap;
  memset(b.bitmap, 0, 8000); memset(b.color, 0, 1000);
  memset(b.screen, b.mc ? 0 : (bmLR[0] << 4) | bmLR[1], 1000);
  changed();
}

void Studio::sidebarBitmap() {
  const auto& th = app::theme();
  Bitmap& b = p.bitmap;
  ui::beginSidebar(320);
  ui::section("Colours", true);
  float w = ImGui::GetContentRegionAvail().x, lh = ImGui::GetTextLineHeight();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  ImVec2 a = ImGui::GetCursorScreenPos();
  for (int i = 0; i < 2; i++) {
    float x = a.x + i * (w / 2);
    ped::chip(dl, ImVec2(x, a.y), ImVec2(x + lh * 2.4f, a.y + lh * 2.1f), bmLR[i]);
    dl->AddText(ImVec2(x + lh * 2.8f, a.y), th.ink, i ? "Right button" : "Left button");
    S n = std::to_string(bmLR[i]) + " " + NAMES[bmLR[i]];
    dl->AddText(ImVec2(x + lh * 2.8f, a.y + lh), th.inkSoft, n.c_str());
  }
  ImGui::Dummy(ImVec2(w, lh * 2.1f + ui::s(8)));
  int btn = 0, c = ped::palette("bpal", bmLR[0], bmLR[1], &btn);
  if (c >= 0) bmLR[btn] = c;
  ui::note("Left click on a colour: left button colour, right click: right button colour. A cell holds the background and three colours (multicolour) "
           "or two colours (hires); a new colour replaces the one used least in the cell.");
  int bg = b.bg, bo = b.border;
  ImGui::BeginDisabled(!b.mc);
  if (ped::colourCombo("Background", bg)) { checkpoint("Background"); b.bg = bg; changed(); }
  ImGui::EndDisabled();
  if (ped::colourCombo("Border", bo)) { checkpoint("Border"); b.border = bo; changed(); }

  ui::section("Picture");
  int md = b.mc ? 0 : 1;
  ui::label("Mode");
  if (ui::segmented("bmode", md, { "Multicolour 160\xC3\x97" "200", "Hires 320\xC3\x97" "200" }, w)) bitmapMode(md == 0);
  ImGui::Dummy(ImVec2(0, ui::s(4)));
  if (ui::button("Convert a picture\xE2\x80\xA6", true, w)) openConverter("");
  if (ui::button("Clear", false, w)) clearBitmap();
  if (bmCell >= 0) {
    ImGui::Dummy(ImVec2(0, ui::s(6)));
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("Colours of this cell:");
    std::vector<int> sl = b.mc ? std::vector<int>{ 0, 1, 2, 3 } : std::vector<int>{ 1, 0 };
    for (int s : sl) {
      ImGui::SameLine(0, ui::s(6));
      ImVec2 q = ImGui::GetCursorScreenPos();
      float hh = ImGui::GetFrameHeight();
      ImGui::Dummy(ImVec2(hh * 1.2f, hh));
      ped::chip(ImGui::GetWindowDrawList(), ImVec2(q.x, q.y + hh * 0.15f), ImVec2(q.x + hh * 1.2f, q.y + hh * 0.85f), bmSlotColour(b, bmCell, s));
    }
  }
  ui::endSidebar();
}

void Studio::viewBitmap() {
  beginBody();
  ImVec2 av = ImGui::GetContentRegionAvail();
  Bitmap& b = p.bitmap;
  ped::Ops o;
  o.w = bmWidth(b); o.h = 200; o.aspect = b.mc ? 2 : 1;
  o.get = [this](int x, int y) { return bmGet(p.bitmap, x, y); };
  o.set = [this](int x, int y, int c) { if (bmPaint(p.bitmap, x, y, c)) bmClashes++; };
  o.rgba = [](int c) { return rgba(c); };
  o.paint = [this](int bt) { return bmLR[bt]; };
  o.begin = [this](const char* l) { checkpoint(l); bmClashes = 0; };
  o.end = [this]() {
    if (bmClashes) app::toast("Colour clash: a cell had no free colour, so its least used colour changed.");
    changed();
  };
  o.pick = [this](int c, int bt) { bmLR[bt] = c; };
  o.hover = [this](int x, int y) {
    const Bitmap& q = p.bitmap;
    if (x < 0) { bmStatus.clear(); bmCell = -1; return; }
    bmCell = ps::bmCell(q, x, y);
    bmStatus = "x " + std::to_string(x) + ", y " + std::to_string(y) + DOT + "cell " + std::to_string(bmCell % 40) + ", " + std::to_string(bmCell / 40) + DOT +
               NAMES[bmGet(q, x, y)];
  };
  o.minor = false;
  if (bmGrid) { o.majorX = b.mc ? 4 : 8; o.majorY = 8; }
  o.frame = rgba(b.border); o.frameCells = 16;
  bmEd.view.zoomable = true; bmEd.view.maxZoom = 8;
  bmEd.draw("##bed", av, o);
  // zoom badge
  ImDrawList* dl = ImGui::GetWindowDrawList();
  char zb[32]; snprintf(zb, sizeof zb, "%d\xC3\x97", bmEd.view.zoom);
  ImVec2 ts = ImGui::CalcTextSize(zb), pos = bmEd.view.origin;
  ImVec2 zp(pos.x + av.x - ts.x - ui::s(18), pos.y + av.y - ts.y - ui::s(14));
  dl->AddRectFilled(ImVec2(zp.x - ui::s(6), zp.y - ui::s(3)), ImVec2(zp.x + ts.x + ui::s(6), zp.y + ts.y + ui::s(3)), IM_COL32(0, 0, 0, 140), ui::s(4));
  dl->AddText(zp, IM_COL32(255, 255, 255, 230), zb);
  endBody();
}
