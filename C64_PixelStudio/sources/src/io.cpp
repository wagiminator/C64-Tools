// C64 Pixel Studio: project files, export, import and the picture converter
#include "studio.h"
#include "imgui_stdlib.h"
#include "stb_image.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <cstdlib>

using namespace ps;

static S lower(S s) { for (auto& c : s) c = (char)tolower((unsigned char)c); return s; }
static S dirOf(const S& p) { size_t k = p.find_last_of("/\\"); return k == S::npos ? S() : p.substr(0, k + 1); }

S Studio::fileBase() const {
  S n = p.name, o;
  while (!n.empty() && n.back() == ' ') n.pop_back();
  while (!n.empty() && n.front() == ' ') n.erase(n.begin());
  bool sp = false;
  for (unsigned char c : n) {
    if (isalnum(c) || c == '_' || c == '-') { if (sp && !o.empty()) o += '-'; sp = false; o += (char)tolower(c); }
    else if (c == ' ') sp = true;
  }
  return o.empty() ? "untitled" : o;
}

// ---------------------------------------------------------------- project files
void Studio::newProject() {
  checkpoint("New project");
  p = ps::newProject();
  sel = Sel();
  path.clear();
  tileW = p.tileW; tileH = p.tileH; mapW = p.map.w; mapH = p.map.h;
  changed();
  fileDirty = false;
  title();
  app::toast("New project. Undo brings the old one back.");
}
bool Studio::loadProject(const S& text, const S& from) {
  try {
    Project np = ps::fromJSON(text);
    checkpoint("Open project");
    p = std::move(np);
    clampSel();
    path = from;
    tileW = p.tileW; tileH = p.tileH; mapW = p.map.w; mapH = p.map.h;
    changed();
    fileDirty = false;
    title();
    app::toast("Project opened. Undo brings the previous one back.");
    return true;
  } catch (std::exception& e) {
    app::message("Open project", e.what());
    return false;
  }
}
void Studio::openProject() {
  app::openFile({ { "C64 Pixel Studio projects", "json;c64ps" }, { "All files", "*" } }, [this](std::vector<S> f) {
    if (f.empty()) return;
    S t;
    if (!app::readText(f[0], t)) { app::toast(app::baseName(f[0]) + " could not be read.", true); return; }
    loadProject(t, f[0]);
  }, false, "project");
}
void Studio::saveProject(bool as) {
  auto write = [this](const S& f) {
    if (app::writeText(f, ps::toJSON(p))) {
      path = f; fileDirty = false; title();
      saveAt = app::now();
      app::toast("Project saved as " + app::baseName(f) + ".");
    } else app::toast(app::baseName(f) + " could not be saved.", true);
  };
  if (!as && !path.empty()) { write(path); return; }
  app::saveFile({ { "C64 Pixel Studio project", "json" } }, fileBase() + ".json", [write](S f) {
    if (f.empty()) return;
    if (app::extLower(f) != "json" && app::extLower(f) != "c64ps") f += ".json";
    write(f);
  }, "project");
}

// ---------------------------------------------------------------- saving exports
void Studio::saveBytes(const S& name, const Bytes& data, const char* what, const char* ext) {
  app::saveFile({ { what, ext } }, name, [data, ext](S f) {
    if (f.empty()) return;
    if (app::extLower(f) != ext && S(ext) != "*") f += S(".") + ext;
    if (app::writeFile(f, data.data(), data.size())) app::toast("Saved " + app::baseName(f) + " (" + std::to_string(data.size()) + " bytes).");
    else app::toast(app::baseName(f) + " could not be saved.", true);
  }, "export");
}
void Studio::saveText(const S& name, const S& text) {
  app::saveFile({ { "Assembler source", "asm;s;txt" } }, name, [text](S f) {
    if (f.empty()) return;
    if (app::extLower(f).empty()) f += ".asm";
    if (app::writeText(f, text)) app::toast("Saved " + app::baseName(f) + ".");
    else app::toast(app::baseName(f) + " could not be saved.", true);
  }, "export");
}
void Studio::savePngImage(const S& name, const Image& img) {
  std::vector<uint32_t> px = img.px;
  int w = img.w, h = img.h;
  app::saveFile({ { "PNG picture", "png" } }, name, [px, w, h](S f) {
    if (f.empty()) return;
    if (app::extLower(f) != "png") f += ".png";
    if (app::savePng(f, px.data(), w, h, w * 4)) app::toast("Saved " + app::baseName(f) + " (" + std::to_string(w) + "\xC3\x97" + std::to_string(h) + ").");
    else app::toast(app::baseName(f) + " could not be saved.", true);
  }, "export");
}

void Studio::exportPng(const char* what, int sc) {
  S w = what, base = fileBase();
  if (w == "sprites") {
    int n = (int)p.sprites.size(), cols = std::min(8, n), rows = (n + cols - 1) / cols;
    Image img(cols * 24 * sc, rows * 21 * sc, 0);
    for (int i = 0; i < n; i++) { Sprite s = p.sprites[i]; s.xe = s.ye = false; drawSprite(img, (i % cols) * 24 * sc, (i / cols) * 21 * sc, s, p.colors, sc, sc, -1); }
    savePngImage(base + "-sprites.png", img);
  } else if (w == "object") {
    if (p.objects.empty()) return;
    const Object& o = p.objects[sel.object];
    Bounds b = bounds(o);
    int bw = b.x1 - b.x0, bh = b.y1 - b.y0;
    Image img(bw * sc * (int)o.frames.size(), bh * sc, 0);
    for (size_t i = 0; i < o.frames.size(); i++) drawFrame(img, o.frames[i], ((int)i * bw - b.x0) * sc, -b.y0 * sc, sc);
    S n = o.name.empty() ? S("object") : o.name, nn;
    for (unsigned char c : n) nn += isalnum(c) ? (char)c : '-';
    savePngImage(base + "-" + nn + ".png", img);
  } else if (w == "chars") {
    Image img(128 * sc, 128 * sc);
    for (int c = 0; c < 256; c++) drawChar(img, (c % 16) * 8 * sc, (c >> 4) * 8 * sc, p.chars, c, p.charCols[c], p.colors, p.charMc, sc);
    savePngImage(base + "-charset.png", img);
  } else if (w == "tiles") {
    int n = (int)p.tiles.size(), cols = std::min(16, n), tw = p.tileW * 8 * sc, th = p.tileH * 8 * sc;
    Image img(cols * tw, (n + cols - 1) / cols * th, 0);
    for (int i = 0; i < n; i++) tileImage(img, (i % cols) * tw, (i / cols) * th, p.tiles[i], sc);
    savePngImage(base + "-tiles.png", img);
  } else if (w == "map") {
    const Map& m = p.map;
    int tw = p.tileW * 8 * sc, th = p.tileH * 8 * sc;
    if ((double)m.w * tw * m.h * th > 64e6) { app::toast("The level is too large for a PNG at this size: choose 1\xC3\x97.", true); return; }
    Image img(m.w * tw, m.h * th);
    for (int y = 0; y < m.h; y++)
      for (int x = 0; x < m.w; x++) {
        int t = m.cells[(size_t)y * m.w + x];
        tileImage(img, x * tw, y * th, p.tiles[t < (int)p.tiles.size() ? t : 0], sc);
      }
    savePngImage(base + "-level.png", img);
  } else if (w == "bitmap") {
    Image img(320 * sc, 200 * sc);
    drawBitmap(img, p.bitmap, sc, sc);
    savePngImage(base + "-bitmap.png", img);
  }
}

static int readAddr(const S& s, int def) {
  S t = s;
  if (!t.empty() && t[0] == '$') t.erase(0, 1);
  if (t.empty() || t.size() > 4) return def;
  for (char c : t) if (!isxdigit((unsigned char)c)) return def;
  return (int)strtol(t.c_str(), nullptr, 16);
}

void Studio::exportWindow() {
  if (exportOpen && !ImGui::IsPopupOpen("Export")) ImGui::OpenPopup("Export");
  ImGui::SetNextWindowSize(ImVec2(ui::s(720), 0), ImGuiCond_Appearing);
  ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
  if (!ImGui::BeginPopupModal("Export", &exportOpen, ImGuiWindowFlags_NoSavedSettings)) return;
  const auto& th = app::theme();
  S base = fileBase();
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted("PNG size");
  ImGui::SameLine();
  int si = pngScale == 1 ? 0 : pngScale == 2 ? 1 : pngScale == 3 ? 2 : pngScale == 4 ? 3 : 4;
  if (ui::segmented("pngsc", si, { "1\xC3\x97", "2\xC3\x97", "3\xC3\x97", "4\xC3\x97", "8\xC3\x97" }, ui::s(260))) {
    static const int SC[5] = { 1, 2, 3, 4, 8 };
    pngScale = SC[si]; app::store::setNum("pngScale", pngScale);
  }
  ImGui::Dummy(ImVec2(0, ui::s(4)));
  auto section = [&](const char* title, const S& sub) {
    ImGui::Dummy(ImVec2(0, ui::s(4)));
    ImGui::PushFont(app::fontBold, 0);
    ImGui::PushStyleColor(ImGuiCol_Text, app::col4(th.brand));
    ImGui::TextUnformatted(title);
    ImGui::PopStyleColor();
    ImGui::PopFont();
    ImGui::SameLine();
    ImGui::TextDisabled("%s", sub.c_str());
  };
  auto btn = [&](const char* label, bool primary = false) { bool r = ui::button(label, primary); ImGui::SameLine(0, ui::s(6)); return r; };
  auto addr = [&](const char* id, S& v) {
    ImGui::AlignTextToFramePadding(); ImGui::TextDisabled("at $"); ImGui::SameLine(0, ui::s(2));
    ImGui::SetNextItemWidth(ui::s(56)); ImGui::InputText(id, &v, ImGuiInputTextFlags_CharsHexadecimal | ImGuiInputTextFlags_CharsUppercase);
    if (v.size() > 4) v.resize(4);
  };
  section("Project", "everything, to open again here or in the web version");
  if (btn("Project file (.json)", true)) saveProject(true);
  ImGui::NewLine();
  section("Sprites", std::to_string(p.sprites.size()) + " sprites");
  if (btn("Raw data (.bin)")) saveBytes(base + "-sprites.bin", spritesRaw(p.sprites), "Raw sprites", "bin");
  if (btn("SpritePad 1.x (.spd)")) saveBytes(base + ".spd", spdWrite(p), "SpritePad file", "spd");
  if (btn("Assembler (.asm)")) saveText(base + "-sprites.asm", asmSprites(p));
  if (btn("PNG")) exportPng("sprites", pngScale);
  if (btn("PRG")) saveBytes(base + "-sprites.prg", withLoad(readAddr(sprAddr, 0x2000), spritesRaw(p.sprites)), "C64 program file", "prg");
  addr("##sa", sprAddr);
  section("Objects", std::to_string(p.objects.size()) + " objects");
  if (btn("Tables (.asm)")) saveText(base + "-objects.asm", asmObjects(p));
  if (!p.objects.empty()) {
    S l = "Frames of \xE2\x80\x9C" + (p.objects[sel.object].name.empty() ? S("object") : p.objects[sel.object].name) + "\xE2\x80\x9D (PNG)";
    if (btn(l.c_str())) exportPng("object", pngScale);
  }
  ImGui::NewLine();
  section("Character set", p.charMc ? "multicolour" : "hires");
  if (btn("Raw data (.bin)##c")) saveBytes(base + "-charset.bin", Bytes(p.chars, p.chars + 2048), "Raw character set", "bin");
  if (btn("Colours (.bin)")) saveBytes(base + "-charcolours.bin", Bytes(p.charCols, p.charCols + 256), "Character colours", "bin");
  if (btn("Assembler (.asm)##c"))
    saveText(base + "-charset.asm", asmBytes("charset", Bytes(p.chars, p.chars + 2048), 8, "character set, 8 bytes per character") + "\n" +
                                      asmBytes("charcolours", Bytes(p.charCols, p.charCols + 256), 16, "colour of every character"));
  if (btn("PNG##c")) exportPng("chars", pngScale);
  if (btn(".64c")) saveBytes(base + "-charset.64c", withLoad(readAddr(chrAddr, 0x3000), Bytes(p.chars, p.chars + 2048)), "Character set with load address", "64c");
  addr("##ca", chrAddr);
  char sub[96];
  snprintf(sub, sizeof sub, "%d tiles of %d\xC3\x97%d", (int)p.tiles.size(), p.tileW, p.tileH);
  section("Tiles", sub);
  if (btn("Raw data (.bin)##t")) saveBytes(base + "-tiles.bin", tilesRaw(p), "Raw tiles", "bin");
  if (btn("Assembler (.asm)##t"))
    saveText(base + "-tiles.asm", asmBytes("tiles", tilesRaw(p), p.tileW * p.tileH, std::to_string(p.tiles.size()) + " tiles of " + std::to_string(p.tileW) + "x" +
                                                                                     std::to_string(p.tileH) + " characters, row by row"));
  if (btn("PNG##t")) exportPng("tiles", pngScale);
  ImGui::NewLine();
  snprintf(sub, sizeof sub, "%d\xC3\x97%d tiles", p.map.w, p.map.h);
  section("Level", sub);
  if (btn("Tile numbers (.bin)")) saveBytes(base + "-level.bin", mapRaw(p), "Tile numbers", "bin");
  if (btn("Screen codes (.bin)")) saveBytes(base + "-level-screen.bin", mapExpanded(p).chars, "Screen codes", "bin");
  if (btn("Colours (.bin)##l")) saveBytes(base + "-level-colours.bin", mapExpanded(p).cols, "Colours", "bin");
  if (btn("Assembler (.asm)##l"))
    saveText(base + "-level.asm", "level_width = " + std::to_string(p.map.w) + "\nlevel_height = " + std::to_string(p.map.h) + "\n\n" +
                                    asmBytes("level", mapRaw(p), std::min(32, p.map.w), S("tile numbers, row by row") + (p.tiles.size() > 256 ? " (16 bit, low byte first)" : "")));
  if (btn("PNG##l")) exportPng("map", pngScale);
  ImGui::NewLine();
  section("Bitmap", p.bitmap.mc ? "multicolour" : "hires");
  if (p.bitmap.mc) { if (btn("Koala Painter (.koa)")) saveBytes(base + ".koa", koalaWrite(p.bitmap), "Koala Painter picture", "koa"); }
  else if (btn("Art Studio (.aas)")) saveBytes(base + ".aas", artStudioWrite(p.bitmap), "Art Studio picture", "aas");
  if (btn(p.bitmap.mc ? "Bitmap, screen, colours (.bin)" : "Bitmap, screen (.bin)")) {
    Bitmap b = p.bitmap;
    app::saveFile({ { "Raw bitmap", "bin" } }, base + "-bitmap.bin", [b](S f) {
      if (f.empty()) return;
      if (app::extLower(f) != "bin") f += ".bin";
      S stem = f.substr(0, f.size() - 4);
      if (stem.size() > 7 && stem.compare(stem.size() - 7, 7, "-bitmap") == 0) stem.resize(stem.size() - 7);
      bool ok = app::writeFile(f, b.bitmap, 8000) && app::writeFile(stem + "-screen.bin", b.screen, 1000);
      if (b.mc) ok = ok && app::writeFile(stem + "-colours.bin", b.color, 1000);
      if (ok) app::toast(S("Saved ") + app::baseName(f) + ", " + app::baseName(stem) + "-screen.bin" + (b.mc ? ", " + app::baseName(stem) + "-colours.bin" : S()) + ".");
      else app::toast("The bitmap files could not be saved.", true);
    }, "export");
  }
  if (btn("PNG##b")) exportPng("bitmap", pngScale);
  ImGui::NewLine();
  ImGui::Dummy(ImVec2(0, ui::s(6)));
  ImGui::PushTextWrapPos(ImGui::GetContentRegionAvail().x);
  ImGui::TextDisabled("Raw sprites keep the colour in byte 63 of every sprite (bit 7: multicolour), as SpritePad does. Tile numbers are one byte each (two with "
                      "more than 256 tiles); screen codes and colours give the whole level character by character. The raw bitmap writes the bitmap, the "
                      "screen RAM and (multicolour) the colour RAM as files next to each other.");
  ImGui::PopTextWrapPos();
  ImGui::Dummy(ImVec2(0, ui::s(6)));
  float bw = ui::s(100);
  ImGui::SetCursorPosX(ImGui::GetWindowWidth() - bw - ImGui::GetStyle().WindowPadding.x);
  if (ui::button("Close", false, bw) || ImGui::IsKeyPressed(ImGuiKey_Escape)) { exportOpen = false; ImGui::CloseCurrentPopup(); }
  ImGui::EndPopup();
}

// ---------------------------------------------------------------- import
void Studio::importDialog() {
  app::openFile({ { "C64 graphics and pictures", "json;spd;spr;bin;prg;64c;raw;koa;kla;aas;art;hpi;png;jpg;jpeg;gif;bmp" }, { "All files", "*" } },
                [this](std::vector<S> f) { if (!f.empty()) importFile(f[0]); }, false, "import");
}
void Studio::importFile(const S& f) {
  S ext = app::extLower(f), name = app::baseName(f);
  if (ext == "png" || ext == "jpg" || ext == "jpeg" || ext == "gif" || ext == "bmp" || ext == "tga" || ext == "psd") { openConverter(f); return; }
  Bytes b;
  if (!app::readFile(f, b)) { app::toast(name + " could not be read.", true); return; }
  try {
    if (ext == "json" || ext == "c64ps" || (!b.empty() && b[0] == 0x7B && b.size() > 20)) { loadProject(S(b.begin(), b.end()), f); return; }
    if (ext == "spd" || (b.size() > 3 && b[0] == 0x53 && b[1] == 0x50 && b[2] == 0x44)) {
      imp = Import(); imp.open = true; imp.kind = 1; imp.name = name; imp.spd = spdRead(b); imp.how = 0;
      return;
    }
    size_t n = b.size();
    bool bmExt = ext == "koa" || ext == "kla" || ext == "aas" || ext == "art" || ext == "hpi";
    bool rawExt = ext == "bin" || ext == "prg" || ext == "64c" || ext == "raw" || ext == "spr";
    if (bmExt || ((n == 10003 || n == 10001 || n == 10006 || n == 9009 || n == 9002) && !rawExt)) {
      Bitmap bm = bitmapRead(b, name);
      checkpoint("Import picture");
      bm.border = bm.mc ? p.bitmap.border : bm.border;
      p.bitmap = bm; setMode(M_BITMAP); changed();
      app::toast(S("Picture imported (") + (bm.mc ? "Koala Painter" : "Art Studio") + ").");
      return;
    }
    // raw data: guess what it is
    bool load = n > 2 && ((n - 2) % 64 == 0 || (n - 2) % 64 == 63 || n == 2050 || ext == "prg" || ext == "64c") && ext != "bin";
    int guess = (ext == "64c" || n == 2048 || n == 2050) ? 1 : ((n - (load ? 2 : 0)) % 64 == 0 || ext == "spr") ? 0 : n == 256 ? 2 : 0;
    imp = Import(); imp.open = true; imp.kind = 2; imp.name = name; imp.ext = ext; imp.bytes = b; imp.what = guess; imp.load = load; imp.how = 0; imp.mapW = p.map.w;
  } catch (std::exception& e) { app::message("Import", e.what()); }
}

void Studio::doImport() {
  if (imp.kind == 1) {
    SpdResult& r = imp.spd;
    checkpoint("Import");
    int start = imp.how == 1 ? (int)p.sprites.size() : 0;
    if (imp.how == 1) { p.sprites.insert(p.sprites.end(), r.sprites.begin(), r.sprites.end()); if (p.sprites.size() > 256) p.sprites.resize(256); }
    else { p.sprites = r.sprites; p.objects.clear(); p.colors.bg = r.bg; p.colors.sprMc1 = r.mc1; p.colors.sprMc2 = r.mc2; }
    for (auto o : r.objects) { for (auto& f : o.frames) for (auto& l : f.layers) l.s += start; p.objects.push_back(o); }
    sel.sprite = start; setMode(M_SPRITES);
    app::toast(std::to_string(r.sprites.size()) + " sprites imported.");
  } else {
    Bytes b = imp.bytes;
    if (imp.load && b.size() >= 2) b.erase(b.begin(), b.begin() + 2);
    bool add = imp.how == 1;
    if (imp.what == 0) {
      auto list = spritesFromRaw(b.data(), b.size());
      if (list.empty()) { app::toast("Not enough bytes for a sprite.", true); return; }
      checkpoint("Import");
      if (add) { sel.sprite = (int)p.sprites.size(); p.sprites.insert(p.sprites.end(), list.begin(), list.end()); if (p.sprites.size() > 256) p.sprites.resize(256); }
      else {
        p.sprites = list; sel.sprite = 0;
        int n = (int)p.sprites.size();
        for (auto& o : p.objects) for (auto& f : o.frames) f.layers.erase(std::remove_if(f.layers.begin(), f.layers.end(), [n](const Layer& l) { return l.s >= n; }), f.layers.end());
      }
      setMode(M_SPRITES); app::toast(std::to_string(list.size()) + " sprites imported.");
    } else if (imp.what == 1) {
      checkpoint("Import");
      memset(p.chars, 0, 2048); memcpy(p.chars, b.data(), std::min<size_t>(2048, b.size()));
      setMode(M_CHARS); app::toast(std::to_string(std::min<size_t>(256, b.size() >> 3)) + " characters imported.");
    } else if (imp.what == 2) {
      checkpoint("Import");
      for (size_t i = 0; i < 256 && i < b.size(); i++) p.charCols[i] = b[i] & 15;
      setMode(M_CHARS); app::toast("Character colours imported.");
    } else if (imp.what == 3) {
      size_t sz = (size_t)p.tileW * p.tileH;
      std::vector<Bytes> tl;
      for (size_t o = 0; o + sz <= b.size(); o += sz) tl.push_back(Bytes(b.begin() + o, b.begin() + o + sz));
      if (tl.empty()) { app::toast("Not enough bytes for a tile.", true); return; }
      checkpoint("Import");
      if (add) { sel.tile = (int)p.tiles.size(); p.tiles.insert(p.tiles.end(), tl.begin(), tl.end()); }
      else { p.tiles = tl; sel.tile = 0; }
      setMode(M_TILES); app::toast(std::to_string(tl.size()) + " tiles imported.");
    } else {
      checkpoint("Import");
      int w = std::clamp(imp.mapW, 1, 1024), h = std::max(1, (int)((b.size() + w - 1) / w));
      p.map.w = w; p.map.h = h; p.map.cells.assign((size_t)w * h, 0);
      for (size_t i = 0; i < b.size(); i++) p.map.cells[i] = (uint16_t)std::min<int>(b[i], (int)p.tiles.size() - 1);
      mapW = w; mapH = h;
      setMode(M_LEVEL); app::toast("Level imported: " + std::to_string(w) + "\xC3\x97" + std::to_string(h) + " tiles.");
    }
  }
  clampSel(); changed();
}

void Studio::importWindow() {
  if (imp.open && !ImGui::IsPopupOpen("Import")) ImGui::OpenPopup("Import");
  ImGui::SetNextWindowSize(ImVec2(ui::s(480), 0), ImGuiCond_Appearing);
  ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
  if (!ImGui::BeginPopupModal("Import", &imp.open, ImGuiWindowFlags_NoSavedSettings)) return;
  ImGui::PushFont(app::fontBold, 0);
  ImGui::TextUnformatted(imp.name.c_str());
  ImGui::PopFont();
  ImGui::Dummy(ImVec2(0, ui::s(4)));
  if (imp.kind == 1) {
    S t = "SpritePad file with " + std::to_string(imp.spd.sprites.size()) + " sprites" +
          (imp.spd.objects.empty() ? S() : " and " + std::to_string(imp.spd.objects.size()) + " animations") + ".";
    ImGui::TextUnformatted(t.c_str());
    ImGui::RadioButton("Replace all sprites (and their colours)", &imp.how, 0);
    ImGui::RadioButton("Add them after the sprites I have", &imp.how, 1);
  } else {
    S t = std::to_string(imp.bytes.size()) + " bytes. What is in this file?";
    ImGui::TextUnformatted(t.c_str());
    S tl = "Tiles (" + std::to_string(p.tileW) + "\xC3\x97" + std::to_string(p.tileH) + " characters each)";
    const char* W[5] = { "Sprites (64 bytes each)", "Character set (8 bytes per character)", "Character colours (one byte per character)", tl.c_str(), "Level (one tile number per byte)" };
    for (int i = 0; i < 5; i++) ImGui::RadioButton(W[i], &imp.what, i);
    ImGui::Separator();
    ui::check("Starts with a load address (2 bytes)", imp.load);
    if (imp.what == 0 || imp.what == 3) {
      ImGui::RadioButton("Replace", &imp.how, 0); ImGui::SameLine(0, ui::s(16));
      ImGui::RadioButton("Add", &imp.how, 1);
    }
    if (imp.what == 4) ui::integer("Level width in tiles", imp.mapW, 1, 1024, p.map.w, ui::s(160));
  }
  ImGui::Dummy(ImVec2(0, ui::s(8)));
  float bw = ui::s(100), x = ImGui::GetWindowWidth() - 2 * bw - ui::s(8) - ImGui::GetStyle().WindowPadding.x;
  ImGui::SetCursorPosX(x);
  if (ui::button("Cancel", false, bw) || ImGui::IsKeyPressed(ImGuiKey_Escape)) { imp.open = false; ImGui::CloseCurrentPopup(); }
  ImGui::SameLine(0, ui::s(8));
  if (ui::button("Import", true, bw) || ImGui::IsKeyPressed(ImGuiKey_Enter)) { imp.open = false; ImGui::CloseCurrentPopup(); doImport(); }
  ImGui::EndPopup();
}

// ---------------------------------------------------------------- picture converter
void Studio::openConverter(const S& f) {
  if (f.empty()) {
    app::openFile({ { "Pictures", "png;jpg;jpeg;gif;bmp;tga;psd" }, { "All files", "*" } }, [this](std::vector<S> v) { if (!v.empty()) openConverter(v[0]); }, false, "picture");
    return;
  }
  Bytes b;
  if (!app::readFile(f, b)) { app::toast(app::baseName(f) + " could not be read.", true); return; }
  int w, h, n;
  unsigned char* px = stbi_load_from_memory(b.data(), (int)b.size(), &w, &h, &n, 4);
  if (!px) { app::message("Convert a picture", app::baseName(f) + " cannot be read. PNG, JPEG, GIF, BMP, TGA and PSD pictures work."); return; }
  conv.src.assign((const uint32_t*)px, (const uint32_t*)px + (size_t)w * h);
  stbi_image_free(px);
  conv.sw = w; conv.sh = h; conv.name = app::baseName(f);
  conv.mode = p.bitmap.mc ? 0 : 1;
  conv.open = true; conv.dirty = true;
}
void Studio::runConvert() {
  conv.dirty = false;
  conv.fitted = fitPicture(conv.src, conv.sw, conv.sh, 320, 200, conv.fit);
  bool mc = conv.mode == 0;
  std::vector<uint32_t> in = mc ? resample(conv.fitted, 320, 200, 160, 200) : conv.fitted;
  ConvertOptions o; o.mc = mc; o.dither = conv.dither; o.bg = conv.bg == 0 ? -1 : conv.bg - 1;
  o.brightness = conv.br; o.contrast = conv.ct; o.saturation = conv.sat;
  conv.result = convert(in, o);
  convSrcTex.update(conv.fitted.data(), 320, 200, 320 * 4, false, false);
  Image img(320, 200);
  drawBitmap(img, conv.result, 1, 1);
  convOutTex.update(img.px.data(), 320, 200, 320 * 4, false, true);
}
void Studio::converterWindow() {
  if (conv.open && !ImGui::IsPopupOpen("Convert a picture")) ImGui::OpenPopup("Convert a picture");
  ImGui::SetNextWindowSize(ImVec2(ui::s(1060), 0), ImGuiCond_Appearing);
  ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
  if (!ImGui::BeginPopupModal("Convert a picture", &conv.open, ImGuiWindowFlags_NoSavedSettings)) return;
  if (conv.dirty) runConvert();
  const auto& th = app::theme();
  ImGui::PushFont(app::fontBold, 0);
  ImGui::TextUnformatted(conv.name.c_str());
  ImGui::PopFont();
  ImGui::SameLine();
  ImGui::TextDisabled("%d\xC3\x97%d", conv.sw, conv.sh);
  ImGui::Dummy(ImVec2(0, ui::s(4)));
  float optW = ui::s(300), gap = ui::s(16);
  float avail = ImGui::GetContentRegionAvail().x - optW - gap;
  int k = std::max(1, (int)std::floor((avail - gap) / 2 / 320));
  float vw = 320.0f * k, vh = 200.0f * k;
  if (vw * 2 + gap > avail) { vw = (avail - gap) / 2; vh = vw * 200 / 320; }
  ImDrawList* dl = ImGui::GetWindowDrawList();
  for (int i = 0; i < 2; i++) {
    if (i) ImGui::SameLine(0, gap);
    ImGui::BeginGroup();
    ImGui::TextDisabled(i ? "C64" : "Original");
    ImVec2 a = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(vw, vh));
    app::addImage(dl, i ? convOutTex : convSrcTex, a, ImVec2(a.x + vw, a.y + vh));
    dl->AddRect(a, ImVec2(a.x + vw, a.y + vh), th.line);
    ImGui::EndGroup();
  }
  ImGui::SameLine(0, gap);
  ImGui::BeginGroup();
  ImGui::PushItemWidth(optW);
  bool ch = false;
  ui::label("Mode");
  ch |= ui::segmented("cvmode", conv.mode, { "Multicolour 160\xC3\x97" "200", "Hires 320\xC3\x97" "200" }, optW);
  ch |= ui::combo("Fit", conv.fit, { "Fill and crop", "Whole picture", "Stretch" }, optW);
  ch |= ui::combo("Dithering", conv.dither, { "None", "Ordered (Bayer)", "Error diffusion (Floyd\xE2\x80\x93Steinberg)" }, optW);
  std::vector<S> bgs = { "Automatic" };
  for (int i = 0; i < 16; i++) bgs.push_back(std::to_string(i) + "  " + NAMES[i]);
  ImGui::BeginDisabled(conv.mode != 0);
  ch |= ui::combo("Background", conv.bg, bgs, optW);
  ImGui::EndDisabled();
  auto slider = [&](const char* l, int& v, int lo, int hi) {
    ui::label(l);
    ImGui::SetNextItemWidth(optW);
    ImGui::PushID(l);
    bool r = ImGui::SliderInt("##s", &v, lo, hi);
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0)) { v = S(l) == "Saturation" ? 100 : 0; r = true; }
    ImGui::PopID();
    return r;
  };
  ch |= slider("Brightness", conv.br, -60, 60);
  ch |= slider("Contrast", conv.ct, -60, 80);
  ch |= slider("Saturation", conv.sat, 0, 200);
  ImGui::PopItemWidth();
  ImGui::TextDisabled("Double click a slider to reset it.");
  ImGui::EndGroup();
  if (ch) conv.dirty = true;
  ImGui::Dummy(ImVec2(0, ui::s(8)));
  float bw = ui::s(150), x = ImGui::GetWindowWidth() - 2 * bw - ui::s(8) - ImGui::GetStyle().WindowPadding.x;
  ImGui::SetCursorPosX(x);
  if (ui::button("Cancel", false, bw) || ImGui::IsKeyPressed(ImGuiKey_Escape)) { conv.open = false; ImGui::CloseCurrentPopup(); }
  ImGui::SameLine(0, ui::s(8));
  if (ui::button("Use this picture", true, bw)) {
    if (conv.dirty) runConvert();
    checkpoint("Convert picture");
    conv.result.border = p.bitmap.border;
    p.bitmap = conv.result;
    setMode(M_BITMAP); changed();
    app::toast("Picture converted. Undo brings the old one back.");
    conv.open = false; conv.src.clear(); ImGui::CloseCurrentPopup();
  }
  ImGui::EndPopup();
}
