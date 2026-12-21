// C64 Pixel Studio: sprites, sprite objects, character sets, tiles, levels and bitmaps for the C64
#include "studio.h"
#include "romfind.h"
#include "imgui_stdlib.h"
#include <algorithm>
#include <cstring>
#include <cstdlib>

Studio* studio = nullptr;
static const char* MODE_NAMES[MODE_COUNT] = { "Sprites", "Objects", "Characters", "Tiles", "Level", "Bitmap" };
static const char* MODE_KEYS[MODE_COUNT] = { "sprites", "objects", "chars", "tiles", "map", "bitmap" };

// ---------------------------------------------------------------- start
void Studio::loadRom() {
  std::vector<uint8_t> d;
  S from;
  if (roms::locate("chargen", d, from) && d.size() >= 4096) {
    memcpy(rom, d.data(), 4096); romOriginal = true; romFrom = from;
  } else {
    romOriginal = false; romFrom.clear();
    std::vector<uint8_t> o;
    if (app::readFile(app::dataPath("roms/open-chargen.bin"), o) && o.size() >= 4096) memcpy(rom, o.data(), 4096);
  }
  ps::setCharRom(rom);
}

void Studio::init() {
  studio = this;
  loadRom();
  p = ps::newProject();
  ghosts = app::store::flag("ghosts", true);
  mapGrid = app::store::flag("mapGrid", true);
  mapScreens = app::store::flag("mapScreens", true);
  bmGrid = app::store::flag("bmGrid", false);
  pngScale = std::clamp((int)app::store::getNum("pngScale", 2), 1, 8);
  path = app::store::get("projectPath", "");
  fileDirty = app::store::flag("projectDirty", false);
  S t;
  bool restored = false;
  if (app::readText(app::prefDir() + "/autosave.json", t)) {
    try { p = ps::fromJSON(t); restored = true; } catch (...) {}
  }
  if (!restored) { path.clear(); fileDirty = false; }
  S m = app::store::get("mode", "sprites");
  for (int i = 0; i < MODE_COUNT; i++) if (m == MODE_KEYS[i]) mode = i;
  clampSel();
  tileW = p.tileW; tileH = p.tileH; mapW = p.map.w; mapH = p.map.h;
  if (restored && !app::testMode()) app::toast("Your last project is back.");
  title();
}

// options of the test mode (after init)
void Studio::applyArgs() {
  if (argsDone) return;
  argsDone = true;
  if (!argOpen.empty()) {
    S text;
    if (app::readText(argOpen, text)) loadProject(text, argOpen);
    undos.clear();
  }
  if (!argMode.empty()) for (int i = 0; i < MODE_COUNT; i++) if (argMode == MODE_KEYS[i]) mode = i;
  if (argSelect >= 0) { sel.sprite = sel.tile = sel.mapTile = sel.object = argSelect; sel.chr = argSelect & 255; }
  clampSel();
  if (!argImport.empty()) importFile(argImport);
  if (argExport) exportOpen = true;
  if (argPlay && !p.objects.empty()) { playing = true; playFrame = sel.frame; playLast = app::now(); }
}

bool Studio::arg(const S& a, const S& v) {
  if (a == "--mode") { argMode = v; return true; }
  if (a == "--open") { argOpen = v; return true; }
  if (a == "--import") { argImport = v; return true; }
  if (a == "--export") { argExport = v != "0"; return true; }
  if (a == "--tool") { for (int i = 0; i < ped::TOOL_COUNT; i++) if (toupper(v[0]) == ped::TOOL_KEYS[i]) ped::tool = (ped::Tool)i; return true; }
  if (a == "--select") { argSelect = atoi(v.c_str()); return true; }
  if (a == "--play") { argPlay = v != "0"; return true; }
  return false;
}

void Studio::drop(const S& f) { importFile(f); }

void Studio::shutdown() { autosave(); }
bool Studio::canClose() { autosave(); return true; }

// ---------------------------------------------------------------- undo and saving
void Studio::checkpoint(const char* label) {
  undos.push_back({ label, p });
  if (undos.size() > 120) undos.erase(undos.begin());
  redos.clear();
}
void Studio::changed() {
  version++;
  fileDirty = true;
  saveAt = app::now() + 0.6;
  app::wakeAfter(0.65);
  title();
}
void Studio::undo() {
  if (undos.empty()) return;
  redos.push_back({ undos.back().label, p });
  p = std::move(undos.back().p);
  app::toast("Undo: " + undos.back().label);
  undos.pop_back();
  clampSel(); changed();
}
void Studio::redo() {
  if (redos.empty()) return;
  undos.push_back({ redos.back().label, p });
  p = std::move(redos.back().p);
  app::toast("Redo: " + redos.back().label);
  redos.pop_back();
  clampSel(); changed();
}
void Studio::autosave() {
  if (saveAt < 0) return;
  saveAt = -1;
  app::writeText(app::prefDir() + "/autosave.json", ps::toJSON(p));
  app::store::set("projectPath", path);
  app::store::setFlag("projectDirty", fileDirty);
}
void Studio::tick() {
  if (saveAt >= 0 && app::now() >= saveAt) autosave();
}
void Studio::title() {
  S n = p.name.empty() ? S("untitled") : p.name;
  app::setTitleSuffix(n + (fileDirty && !path.empty() ? " *" : ""));
}
void Studio::clampSel() {
  sel.sprite = std::clamp(sel.sprite, 0, (int)p.sprites.size() - 1);
  sel.object = std::clamp(sel.object, 0, std::max(0, (int)p.objects.size() - 1));
  const ps::Object* o = sel.object < (int)p.objects.size() ? &p.objects[sel.object] : nullptr;
  sel.frame = o ? std::clamp(sel.frame, 0, (int)o->frames.size() - 1) : 0;
  const ps::Frame* f = o ? &o->frames[sel.frame] : nullptr;
  sel.layer = f ? std::clamp(sel.layer, 0, std::max(0, (int)f->layers.size() - 1)) : 0;
  sel.tile = std::clamp(sel.tile, 0, (int)p.tiles.size() - 1);
  sel.mapTile = std::clamp(sel.mapTile, 0, (int)p.tiles.size() - 1);
  sel.chr &= 255;
}
void Studio::setMode(int m) {
  if (m == mode) return;
  if (mode == M_OBJECTS) stopPlay();
  mode = m;
  app::store::set("mode", MODE_KEYS[m]);
}

// a text field: one undo step per editing session
bool Studio::nameField(const char* id, S& v, const char* undoLabel, float width, const char* hint) {
  ImGui::SetNextItemWidth(width);
  S before = v;
  bool ch = hint ? ImGui::InputTextWithHint(id, hint, &v) : ImGui::InputText(id, &v);
  if (ImGui::IsItemActivated()) fresh = true;
  if (ch) {
    if (fresh) { S now = v; v = before; checkpoint(undoLabel); v = now; fresh = false; }
    changed();
  }
  return ch;
}

// ---------------------------------------------------------------- menus and keys
void Studio::menuFile() {
  if (ImGui::MenuItem("New project")) newProject();
  if (ImGui::MenuItem("Open project\xE2\x80\xA6", "Ctrl+O")) openProject();
  if (ImGui::MenuItem("Save project", "Ctrl+S")) saveProject(false);
  if (ImGui::MenuItem("Save project as\xE2\x80\xA6", "Ctrl+Shift+S")) saveProject(true);
  ImGui::Separator();
  if (ImGui::MenuItem("Import\xE2\x80\xA6", "Ctrl+I")) importDialog();
  if (ImGui::MenuItem("Convert a picture\xE2\x80\xA6")) openConverter("");
  if (ImGui::MenuItem("Export\xE2\x80\xA6", "Ctrl+E")) exportOpen = true;
  ImGui::Separator();
}
void Studio::menus() {
  if (ImGui::BeginMenu("Edit")) {
    S u = undos.empty() ? S("Undo") : "Undo " + undos.back().label, r = redos.empty() ? S("Redo") : "Redo " + redos.back().label;
    if (ImGui::MenuItem(u.c_str(), "Ctrl+Z", false, !undos.empty())) undo();
    if (ImGui::MenuItem(r.c_str(), "Ctrl+Y", false, !redos.empty())) redo();
    ImGui::Separator();
    bool cp = mode == M_SPRITES || mode == M_CHARS || mode == M_TILES;
    if (ImGui::MenuItem("Copy", "Ctrl+C", false, cp)) { if (mode == M_SPRITES) spriteOp("copy"); else if (mode == M_CHARS) charOp("copy"); else if (mode == M_TILES) { clipTile = p.tiles[sel.tile]; haveClipTile = true; app::toast("Tile copied."); } }
    if (ImGui::MenuItem("Paste", "Ctrl+V", false, cp)) { if (mode == M_SPRITES) spriteOp("paste"); else if (mode == M_CHARS) charOp("paste"); else if (mode == M_TILES && haveClipTile && clipTile.size() == p.tiles[sel.tile].size()) { checkpoint("Paste"); p.tiles[sel.tile] = clipTile; changed(); } }
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu("Mode")) {
    for (int i = 0; i < MODE_COUNT; i++) {
      S k = "Ctrl+" + std::to_string(i + 1);
      if (ImGui::MenuItem(MODE_NAMES[i], k.c_str(), mode == i)) setMode(i);
    }
    ImGui::Separator();
    for (int i = 0; i < ped::TOOL_COUNT; i++) {
      S k(1, ped::TOOL_KEYS[i]);
      if (ImGui::MenuItem(ped::TOOL_NAMES[i], k.c_str(), ped::tool == i)) ped::tool = (ped::Tool)i;
    }
    ImGui::EndMenu();
  }
}

void Studio::keys() {
  ImGuiIO& io = ImGui::GetIO();
  if (ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel) || exportOpen || imp.open || conv.open) return;
  bool ctrl = io.KeyCtrl || io.KeySuper;
  auto pressed = [](ImGuiKey k) { return ImGui::IsKeyPressed(k, false); };
  if (ctrl && pressed(ImGuiKey_S)) { saveProject(io.KeyShift); return; }
  if (ctrl && pressed(ImGuiKey_O)) { openProject(); return; }
  if (ctrl && pressed(ImGuiKey_I)) { importDialog(); return; }
  if (ctrl && pressed(ImGuiKey_E)) { exportOpen = true; return; }
  for (int i = 0; i < MODE_COUNT; i++) if (ctrl && pressed((ImGuiKey)(ImGuiKey_1 + i))) { setMode(i); return; }
  if (io.WantTextInput) return;
  if (ctrl && (pressed(ImGuiKey_Z) || pressed(ImGuiKey_Y))) { if (pressed(ImGuiKey_Y) || io.KeyShift) redo(); else undo(); return; }
  if (ctrl && (pressed(ImGuiKey_C) || pressed(ImGuiKey_V))) {
    bool c = pressed(ImGuiKey_C);
    if (mode == M_SPRITES) spriteOp(c ? "copy" : "paste");
    else if (mode == M_CHARS) charOp(c ? "copy" : "paste");
    else if (mode == M_TILES) {
      if (c) { clipTile = p.tiles[sel.tile]; haveClipTile = true; app::toast("Tile copied."); }
      else if (haveClipTile && clipTile.size() == p.tiles[sel.tile].size()) { checkpoint("Paste"); p.tiles[sel.tile] = clipTile; changed(); }
    }
    return;
  }
  if (ctrl || io.KeyAlt) return;
  static const ImGuiKey TK[ped::TOOL_COUNT] = { ImGuiKey_P, ImGuiKey_L, ImGuiKey_R, ImGuiKey_B, ImGuiKey_E, ImGuiKey_F, ImGuiKey_K };
  if (mode != M_OBJECTS && mode != M_TILES)
    for (int i = 0; i < ped::TOOL_COUNT; i++) if (pressed(TK[i]) && !(mode == M_LEVEL && i == ped::Oval)) ped::tool = (ped::Tool)i;
  bool prev = ImGui::IsKeyPressed(ImGuiKey_LeftBracket), next = ImGui::IsKeyPressed(ImGuiKey_RightBracket);
  if (prev || next) {
    int d = next ? 1 : -1;
    if (mode == M_SPRITES) sel.sprite = std::clamp(sel.sprite + d, 0, (int)p.sprites.size() - 1);
    else if (mode == M_CHARS) sel.chr = (sel.chr + d + 256) & 255;
    else if (mode == M_TILES) sel.tile = std::clamp(sel.tile + d, 0, (int)p.tiles.size() - 1);
    else if (mode == M_LEVEL) sel.mapTile = std::clamp(sel.mapTile + d, 0, (int)p.tiles.size() - 1);
    else if (mode == M_OBJECTS && !p.objects.empty()) { stopPlay(); sel.frame = std::clamp(sel.frame + d, 0, (int)p.objects[sel.object].frames.size() - 1); }
  }
  if (pressed(ImGuiKey_X)) {
    if (mode == M_SPRITES) std::swap(sprSlot[0], sprSlot[1]);
    else if (mode == M_CHARS) std::swap(chrSlot[0], chrSlot[1]);
    else if (mode == M_BITMAP) std::swap(bmLR[0], bmLR[1]);
  }
  int dx = ImGui::IsKeyPressed(ImGuiKey_RightArrow) - ImGui::IsKeyPressed(ImGuiKey_LeftArrow);
  int dy = ImGui::IsKeyPressed(ImGuiKey_DownArrow) - ImGui::IsKeyPressed(ImGuiKey_UpArrow);
  if ((dx || dy) && !ImGui::IsAnyItemActive()) {
    if (mode == M_OBJECTS && !p.objects.empty() && !playing) {
      auto& f = p.objects[sel.object].frames[sel.frame];
      if (sel.layer < (int)f.layers.size()) { checkpoint("Move sprite"); f.layers[sel.layer].x += dx; f.layers[sel.layer].y += dy; changed(); }
    } else if (mode == M_CHARS) sel.chr = (sel.chr + dx + dy * 16 + 256) & 255;
  }
  if (mode == M_OBJECTS && pressed(ImGuiKey_Space) && !p.objects.empty()) { if (playing) stopPlay(); else { playing = true; playFrame = sel.frame; playTicks = 0; playLast = app::now(); } }
}

// ---------------------------------------------------------------- the window
void Studio::frame() {
  applyArgs();
  if (playing) app::animate();
  switch (mode) {
    case M_SPRITES: sidebarSprites(); break;
    case M_OBJECTS: sidebarObjects(); break;
    case M_CHARS: sidebarChars(); break;
    case M_TILES: sidebarTiles(); break;
    case M_LEVEL: sidebarLevel(); break;
    default: sidebarBitmap(); break;
  }
  ui::beginView();
  ui::beginToolbar();
  int m = mode;
  if (ui::segmented("mode", m, { "Sprites", "Objects", "Characters", "Tiles", "Level", "Bitmap" }, ui::s(560))) setMode(m);
  if (mode == M_SPRITES || mode == M_CHARS || mode == M_BITMAP || mode == M_LEVEL) {
    ImGui::SameLine(0, ui::s(18));
    if (mode == M_LEVEL) { if (ped::tool == ped::Oval) ped::tool = ped::FRect; ped::toolButtons({ ped::Pen, ped::Line, ped::Rect, ped::FRect, ped::Fill, ped::Pick }); }
    else ped::toolButtons({ ped::Pen, ped::Line, ped::Rect, ped::FRect, ped::Oval, ped::Fill, ped::Pick });
  }
  if (mode == M_LEVEL) {
    ImGui::SameLine(0, ui::s(18));
    if (ui::check("Tile grid", mapGrid)) app::store::setFlag("mapGrid", mapGrid);
    ImGui::SameLine(0, ui::s(12));
    if (ui::check("Screen borders", mapScreens)) app::store::setFlag("mapScreens", mapScreens);
  } else if (mode == M_BITMAP) {
    ImGui::SameLine(0, ui::s(18));
    if (ui::check("Cell grid", bmGrid)) app::store::setFlag("bmGrid", bmGrid);
  }
  const char* hint = mode == M_OBJECTS ? "Drag a sprite to move it; arrow keys move it by one pixel"
                   : mode == M_TILES ? "Left button puts the character, right button picks one"
                   : mode == M_LEVEL ? "Right button picks a tile \xC2\xB7 wheel zooms, middle button drags"
                   : mode == M_BITMAP ? "Left/right button: left/right colour \xC2\xB7 wheel zooms, middle button drags"
                   : "Left button: L slot, right button: R slot \xC2\xB7 Alt+click picks";
  ui::toolbarHint(hint);
  ui::endToolbar();
  switch (mode) {
    case M_SPRITES: viewSprites(); break;
    case M_OBJECTS: viewObjects(); break;
    case M_CHARS: viewChars(); break;
    case M_TILES: viewTiles(); break;
    case M_LEVEL: viewLevel(); break;
    default: viewBitmap(); break;
  }
  ui::endView();
  exportWindow();
  importWindow();
  converterWindow();
  keys();
}

void Studio::status() {
  const S* s = mode == M_SPRITES ? &sprStatus : mode == M_OBJECTS ? &objStatus : mode == M_CHARS ? &chrStatus : mode == M_TILES ? &tileStatus
             : mode == M_LEVEL ? &mapStatus : &bmStatus;
  if (!s->empty()) { ImGui::TextUnformatted(s->c_str()); return; }
  S t = (p.name.empty() ? S("untitled") : p.name) + "  \xC2\xB7  " + std::to_string(p.sprites.size()) + " sprites, " + std::to_string(p.objects.size()) +
        " objects, " + std::to_string(p.tiles.size()) + " tiles, level " + std::to_string(p.map.w) + "\xC3\x97" + std::to_string(p.map.h);
  if (!path.empty()) t += "  \xC2\xB7  " + app::baseName(path) + (fileDirty ? " (changed)" : "");
  ImGui::TextUnformatted(t.c_str());
}

void Studio::help() {
  ui::rich("<b>C64 Pixel Studio</b> draws graphics for the C64: sprites, sprite objects made of several sprites and animation frames, "
           "character sets, tiles and game levels built from them, and multicolour or hires bitmaps. Pictures can be converted to C64 bitmaps.<br><br>"
           "<b>Drawing:</b> the left mouse button paints with the first colour (L), the right button with the second (R). Tools: pen (P), line (L), "
           "rectangle (R), filled rectangle (B), ellipse (E), fill (F) and pick a colour (K, or Alt+click). Ctrl+Z and Ctrl+Y undo and redo, "
           "[ and ] step through sprites, characters and tiles, X swaps the two colours, Ctrl+C and Ctrl+V copy and paste a sprite, character or tile. "
           "Ctrl+1 to Ctrl+6 switch the mode.<br><br>"
           "<b>Objects</b> are made of sprites: several sprites on top of each other (for example a hires outline over a multicolour sprite, or a large "
           "figure from four sprites) and several frames for an animation. Space plays the animation.<br><br>"
           "<b>Levels</b> are built from tiles, and tiles from characters. Every character has its own colour; in multicolour mode, colours 8\xE2\x80\x93" "15 "
           "make a character multicolour, like on the C64.<br><br>"
           "<b>Bitmaps</b> follow the C64 rules: in multicolour, a 4\xC3\x97" "8 cell holds the background and three more colours; in hires an 8\xC3\x97" "8 "
           "cell holds two. The converter turns pictures (PNG, JPEG, GIF, BMP) into C64 bitmaps, with or without dithering.<br><br>"
           "Your work is kept while you edit and comes back when you start the program again. <b>Save project</b> writes all of it to a file "
           "(the same format as the web version); <b>Export</b> writes sprites, characters, tiles, levels and bitmaps in C64 formats: raw data, PRG, "
           "SpritePad 1.x, Koala Painter, Art Studio, assembler source and PNG. <b>Import</b> reads them, also by dropping a file on the window.<br><br>"
           "The C64 character set comes from the original character ROM when one is found (chosen by you, in the program's data/roms folder or in a "
           "VICE installation), otherwise from the free MEGA65 Open ROMs.");
}

int main(int argc, char** argv) {
  static app::Config cfg;
  cfg.id = "pixel-studio"; cfg.exe = "pixelstudio"; cfg.title = "C64 Pixel Studio"; cfg.bin = "PixelStudio"; cfg.version = PT_VERSION;
  cfg.suite = "C64-Tools";
  cfg.about = "Draws sprites, sprite objects, character sets, tiles, game levels and bitmaps for the C64 and converts pictures into C64 bitmaps.";
  cfg.w = 1440; cfg.h = 920; cfg.minW = 1100; cfg.minH = 700;
  static Studio s;
  return app::run(cfg, s, argc, argv);
}
