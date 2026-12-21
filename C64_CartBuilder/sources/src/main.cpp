// C64 Cartridge Builder: one or more C64 programs on a Magic Desk cartridge (64 KB to 1 MB EPROM).
// Several programs get a selection menu, a single program starts right away. Writes a BIN file for the
// EPROM and a CRT file for emulators.
#include "app.h"
#include "ui.h"
#include "petscii.h"
#include "cartgen.h"
#include "imgui_stdlib.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <cstdlib>

namespace {

using S = std::string;
using cart::Bytes;

struct Eprom { int kb; const char* chip; const char* board; const char* note; };
const Eprom EPROMS[5] = {
  { 64, "27C512", "64k/256k cartridge", nullptr },
  { 128, "27C010", "other Magic Desk boards", "Not listed for the cartridges in the C64 Collection." },
  { 256, "27C020", "64k/256k cartridge", nullptr },
  { 512, "27C040", "512k cartridge", nullptr },
  { 1024, "27C080", "other Magic Desk boards", "Not listed for the cartridges in the C64 Collection; VICE supports Magic Desk up to 1 MB." },
};
// function keys that select menus 1-8 (menu.asm: menu index = PETSCII code - $85)
const char* FKEYS[8] = { "F1", "F3", "F5", "F7", "F2", "F4", "F6", "F8" };
const char* COLORS[16] = { "Black", "White", "Red", "Cyan", "Purple", "Green", "Blue", "Yellow", "Orange", "Brown", "Light red", "Dark grey", "Grey", "Light green", "Light blue", "Light grey" };
const char* KEYS = "1234567890abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ";
const ImU32 SEG[8] = { IM_COL32(0x56, 0xAC, 0x4D, 255), IM_COL32(0xED, 0xC8, 0x4A, 255), IM_COL32(0x75, 0xCE, 0xC8, 255), IM_COL32(0xC4, 0x6C, 0x71, 255),
                       IM_COL32(0xA9, 0xD9, 0x8F, 255), IM_COL32(0x8E, 0x83, 0xE0, 255), IM_COL32(0xD7, 0x9A, 0x5A, 255), IM_COL32(0xC2, 0x7F, 0xCF, 255) };
// C64 palette (Pepto)
const ImU32 PAL[16] = { IM_COL32(0x00, 0x00, 0x00, 255), IM_COL32(0xFF, 0xFF, 0xFF, 255), IM_COL32(0x68, 0x37, 0x2B, 255), IM_COL32(0x70, 0xA4, 0xB2, 255),
                        IM_COL32(0x6F, 0x3D, 0x86, 255), IM_COL32(0x58, 0x8D, 0x43, 255), IM_COL32(0x35, 0x28, 0x79, 255), IM_COL32(0xB8, 0xC7, 0x6F, 255),
                        IM_COL32(0x6F, 0x4F, 0x25, 255), IM_COL32(0x43, 0x39, 0x00, 255), IM_COL32(0x9A, 0x67, 0x59, 255), IM_COL32(0x44, 0x44, 0x44, 255),
                        IM_COL32(0x6C, 0x6C, 0x6C, 255), IM_COL32(0x9A, 0xD2, 0x84, 255), IM_COL32(0x6C, 0x5E, 0xB5, 255), IM_COL32(0x95, 0x95, 0x95, 255) };
const S LQ = "\xE2\x80\x9C", RQ = "\xE2\x80\x9D";

S thousands(long v) {
  S s = std::to_string(v < 0 ? -v : v), o;
  int n = 0;
  for (int i = (int)s.size() - 1; i >= 0; i--) { o.insert(o.begin(), s[i]); if (++n % 3 == 0 && i > 0) o.insert(o.begin(), ','); }
  return v < 0 ? "-" + o : o;
}
S hex4(int v) { char b[8]; snprintf(b, sizeof b, "$%04X", v & 0xFFFF); return b; }
S clean(const S& t, size_t max) {
  S o;
  for (char c : t) if (cart::isValidChar(c) && o.size() < max) o += c;
  return o;
}
// start address: "" = automatic (0), $hex, 0xhex or decimal; -1 = invalid
int parseRun(S t) {
  while (!t.empty() && t.back() == ' ') t.pop_back();
  while (!t.empty() && t.front() == ' ') t.erase(t.begin());
  if (t.empty()) return 0;
  int base = 10;
  if (t[0] == '$') { t = t.substr(1); base = 16; }
  else if (t.size() > 2 && t[0] == '0' && (t[1] == 'x' || t[1] == 'X')) { t = t.substr(2); base = 16; }
  if (t.empty() || t.size() > 6) return -1;
  for (char c : t) if (!(base == 16 ? isxdigit((unsigned char)c) : isdigit((unsigned char)c))) return -1;
  long v = strtol(t.c_str(), nullptr, base);
  return v >= 1 && v <= 0xFFFF ? (int)v : -1;
}

// text field that keeps only characters the menu can show
int filterCb(ImGuiInputTextCallbackData* d) { return d->EventChar < 128 && cart::isValidChar((char)d->EventChar) ? 0 : 1; }
bool menuText(const char* id, S& v, int max, float width, const char* hint = nullptr) {
  ImGui::SetNextItemWidth(width);
  S before = v;
  bool ch = hint ? ImGui::InputTextWithHint(id, hint, &v, ImGuiInputTextFlags_CallbackCharFilter, filterCb)
                 : ImGui::InputText(id, &v, ImGuiInputTextFlags_CallbackCharFilter, filterCb);
  if (ch) { S c = clean(v, max); if (c != v) v = c; }
  return ch && v != before;
}

struct Prog { int id; S fileName, name; Bytes prg; int load, len; S run; };
struct UMenu { int id; S title; bool spacing = false; std::vector<Prog> items; };

struct RowRect { int menu, item; float y0, y1; };
struct MenuRect { int menu; float y0, y1; };

struct Builder : app::Tool {
  int sizeIdx = 0;
  std::vector<UMenu> menus;
  int nextId = 1;
  bool direct = true, wave = true, sound = false;
  int border = 14, background = 6, character = 14;
  S helpLine = cart::DEFAULT_HELP, outName = "cartridge"; bool outTouched = false;
  cart::Result result;
  std::vector<S> problems;           // files that could not be added
  bool dirty = true;
  int previewMenu = 0, previewFirst = 0;
  // dragging programs
  int dragId = -1; bool dragging = false;
  std::vector<RowRect> rows; std::vector<MenuRect> menuRects;
  int dropMenu = -1, dropPos = -1; float dropY = -1;
  std::vector<S> dropped; int dropTarget = -1;
  int focusMenuTitle = -1;
  // test options
  std::vector<S> argAdd; int argMenus = 1; bool argSpacing = false;

  void init() override {
    sizeIdx = std::clamp((int)app::store::getNum("size", 0), 0, 4);
    wave = app::store::flag("wave", true);
    sound = app::store::flag("sound", false);
    border = (int)app::store::getNum("border", 14) & 15;
    background = (int)app::store::getNum("background", 6) & 15;
    character = (int)app::store::getNum("character", 14) & 15;
    helpLine = clean(app::store::get("help", cart::DEFAULT_HELP), 40);
    direct = app::store::flag("direct", true);
    menus.push_back(newMenu("My cartridge"));
  }
  bool arg(const S& a, const S& v) override {
    if (a == "--add") { argAdd.push_back(v); return true; }
    if (a == "--menus") { argMenus = std::clamp(atoi(v.c_str()), 1, 8); return true; }
    if (a == "--spacing") { argSpacing = v != "0"; return true; }
    if (a == "--size") { for (int i = 0; i < 5; i++) if (atoi(v.c_str()) == EPROMS[i].kb) sizeIdx = i; return true; }
    return false;
  }
  void drop(const S& p) override { dropped.push_back(p); app::wake(); }
  UMenu newMenu(const S& title) { UMenu m; m.id = nextId++; m.title = title; return m; }
  int itemCount() const { int n = 0; for (auto& m : menus) n += (int)m.items.size(); return n; }

  // ---------------------------------------------------------------- programs
  // PRG or PC64 (.P00) file -> name and program
  bool readProgram(const S& fileName, const Bytes& bytes, S& name, Bytes& prg, S& err) {
    name = fileName;
    size_t dot = name.find_last_of('.');
    if (dot != S::npos) name.resize(dot);
    for (auto& c : name) if (c == '_') c = ' ';
    prg = bytes;
    if (bytes.size() > 26 && memcmp(bytes.data(), "C64File", 7) == 0) {
      name.clear();
      for (int i = 8; i < 24 && bytes[i]; i++) name += (char)tolower(bytes[i]);
      prg.assign(bytes.begin() + 26, bytes.end());
    }
    if (prg.size() < 3) { err = LQ + fileName + RQ + " is too short to be a program."; return false; }
    name = clean(name, 31);
    while (!name.empty() && name.back() == ' ') name.pop_back();
    while (!name.empty() && name.front() == ' ') name.erase(name.begin());
    if (!name.empty() && name[0] >= 'a' && name[0] <= 'z') name[0] = (char)(name[0] - 32);
    if (name.empty()) name = "Program";
    return true;
  }
  void addFiles(const std::vector<S>& files, int menuIdx) {
    UMenu& target = menus[menuIdx < 0 || menuIdx >= (int)menus.size() ? menus.size() - 1 : menuIdx];
    problems.clear();
    for (auto& f : files) {
      Bytes b;
      S fn = app::baseName(f), name, err;
      Bytes prg;
      if (!app::readFile(f, b)) { problems.push_back(LQ + fn + RQ + " could not be read."); continue; }
      if (!readProgram(fn, b, name, prg, err)) { problems.push_back(err); continue; }
      target.items.push_back({ nextId++, fn, name, prg, prg[0] | (prg[1] << 8), (int)prg.size() - 2, "" });
    }
    dirty = true;
  }
  void addDialog() {
    app::openFile({ { "C64 programs", "prg;p00" }, { "All files", "*" } }, [this](std::vector<S> p) { if (!p.empty()) addFiles(p, -1); }, true, "prg");
  }
  void addMenu() {
    if ((int)menus.size() >= cart::MAX_MENUS) return;
    menus.push_back(newMenu("Menu " + std::to_string(menus.size() + 1)));
    focusMenuTitle = (int)menus.size() - 1;
    dirty = true;
  }
  // move an entry; at the edge of a menu it moves into the neighbor menu
  void move(int mi, int ii, int d) {
    Prog it = menus[mi].items[ii];
    menus[mi].items.erase(menus[mi].items.begin() + ii);
    int target = mi, pos = ii + d;
    if (pos < 0 && mi > 0) { target = mi - 1; pos = (int)menus[target].items.size(); }
    else if (pos > (int)menus[mi].items.size() && mi < (int)menus.size() - 1) { target = mi + 1; pos = 0; }
    pos = std::clamp(pos, 0, (int)menus[target].items.size());
    menus[target].items.insert(menus[target].items.begin() + pos, it);
    dirty = true;
  }

  cart::Options options() const {
    cart::Options o;
    o.sizeKB = EPROMS[sizeIdx].kb;
    o.single = itemCount() == 1 && direct;
    o.help = helpLine;
    o.wave = wave ? 1 : 0; o.sound = sound ? 1 : 0;
    o.border = border; o.background = background; o.character = character;
    for (auto& m : menus) {
      cart::Menu cm; cm.title = m.title; cm.spacing = m.spacing;
      for (auto& it : m.items) { int r = parseRun(it.run); cm.items.push_back({ it.id, it.name.empty() ? it.fileName : it.name, it.prg, r > 0 ? r : 0 }); }
      o.menus.push_back(std::move(cm));
    }
    return o;
  }
  void update() {
    if (!dirty) return;
    dirty = false;
    result = cart::build(options());
    if (!outTouched) {
      S src = !menus[0].title.empty() ? menus[0].title : itemCount() ? menus[0].items.empty() ? S() : menus[0].items[0].name : S("cartridge");
      if (src.empty()) for (auto& m : menus) if (!m.items.empty()) { src = m.items[0].name; break; }
      S b;
      for (char c : src) {
        char l = (char)tolower((unsigned char)c);
        if (isalnum((unsigned char)l)) b += l;
        else if (!b.empty() && b.back() != '_') b += '_';
      }
      while (!b.empty() && b.back() == '_') b.pop_back();
      outName = b.empty() ? "cartridge" : b;
    }
    app::store::setNum("size", sizeIdx);
    app::store::setFlag("wave", wave); app::store::setFlag("sound", sound); app::store::setFlag("direct", direct);
    app::store::setNum("border", border); app::store::setNum("background", background); app::store::setNum("character", character);
    app::store::set("help", helpLine);
  }
  bool single() const { return itemCount() == 1 && direct; }
  bool ready() {
    if (!itemCount() || !result.errors.empty() || !problems.empty() || result.bin.empty()) return false;
    for (auto& m : menus) for (auto& it : m.items) if (parseRun(it.run) < 0) return false;
    return true;
  }

  void saveOut(bool crt) {
    if (!ready()) return;
    S base = outName;
    S ext = crt ? "crt" : "bin";
    app::saveFile({ { crt ? "CRT cartridge image" : "EPROM image", ext.c_str() } }, base + "." + ext, [this, crt, ext](S p) {
      if (p.empty()) return;
      if (app::extLower(p) != ext) p += "." + ext;
      Bytes data = result.bin;
      if (crt) {
        S name = !menus[0].title.empty() ? menus[0].title : S();
        if (name.empty()) for (auto& m : menus) if (!m.items.empty()) { name = m.items[0].name; break; }
        data = cart::toCRT(result.bin, name.empty() ? "MAGIC DESK" : name);
      }
      if (app::writeFile(p, data.data(), data.size())) app::toast("Saved " + app::baseName(p) + " (" + thousands((long)data.size()) + " bytes).");
      else app::toast(app::baseName(p) + " could not be saved.", true);
    }, ext.c_str());
  }

  void menuFile() override {
    if (ImGui::MenuItem("Add programs\xE2\x80\xA6", "Ctrl+O")) addDialog();
    if (ImGui::MenuItem("Add menu", nullptr, false, (int)menus.size() < cart::MAX_MENUS)) addMenu();
    ImGui::Separator();
    if (ImGui::MenuItem("Save BIN for the EPROM\xE2\x80\xA6", "Ctrl+S", false, ready())) saveOut(false);
    if (ImGui::MenuItem("Save CRT for emulators\xE2\x80\xA6", "Ctrl+Shift+S", false, ready())) saveOut(true);
    ImGui::Separator();
  }

  // ---------------------------------------------------------------- sidebar
  void colorCombo(const char* label, int& v) {
    ui::label(label);
    ImGui::PushID(label);
    float h = ImGui::GetFrameHeight();
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::SetNextItemWidth(-1);
    S cur = "         " + std::to_string(v) + "  " + COLORS[v];
    if (ImGui::BeginCombo("##c", cur.c_str())) {
      for (int i = 0; i < 16; i++) {
        ImVec2 q = ImGui::GetCursorScreenPos();
        S l = "         " + std::to_string(i) + "  " + COLORS[i];
        if (ImGui::Selectable(l.c_str(), i == v)) { v = i; dirty = true; }
        float s = ImGui::GetTextLineHeight() * 0.8f;
        ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(q.x + 2, q.y + (ImGui::GetTextLineHeight() - s) * 0.5f), ImVec2(q.x + 2 + s * 1.4f, q.y + (ImGui::GetTextLineHeight() + s) * 0.5f), PAL[i], 2);
      }
      ImGui::EndCombo();
    }
    float s = h * 0.5f;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(ImVec2(p.x + ui::s(9), p.y + (h - s) * 0.5f), ImVec2(p.x + ui::s(9) + s * 1.4f, p.y + (h + s) * 0.5f), PAL[v], 2);
    dl->AddRect(ImVec2(p.x + ui::s(9), p.y + (h - s) * 0.5f), ImVec2(p.x + ui::s(9) + s * 1.4f, p.y + (h + s) * 0.5f), app::theme().line, 2);
    ImGui::PopID();
  }

  void sidebar() {
    const auto& th = app::theme();
    ui::beginSidebar(340);
    float w = ImGui::GetContentRegionAvail().x;

    // ---- EPROM
    ui::section("EPROM size", true);
    for (int i = 0; i < 5; i++) {
      const Eprom& e = EPROMS[i];
      ImGui::PushID(i);
      ImVec2 a = ImGui::GetCursorScreenPos();
      float h = ImGui::GetTextLineHeight() * 2.6f;
      if (ImGui::InvisibleButton("##e", ImVec2(w, h))) { sizeIdx = i; dirty = true; }
      bool hov = ImGui::IsItemHovered(), sel = i == sizeIdx;
      if (hov && e.note) ui::tooltip(e.note);
      ImDrawList* dl = ImGui::GetWindowDrawList();
      ImVec2 b(a.x + w, a.y + h);
      dl->AddRectFilled(a, b, sel ? th.sel : hov ? th.surface2 : th.surface, ui::s(5));
      dl->AddRect(a, b, sel ? th.accent : th.line, ui::s(5), 0, sel ? ui::s(1.5f) : 1);
      float r = ui::s(6), cy = a.y + h * 0.5f;
      dl->AddCircle(ImVec2(a.x + ui::s(14), cy), r, sel ? th.accent : th.inkSoft, 0, ui::s(1.5f));
      if (sel) dl->AddCircleFilled(ImVec2(a.x + ui::s(14), cy), r * 0.55f, th.accent);
      S kb = e.kb == 1024 ? S("1 MB") : std::to_string(e.kb) + " KB";
      float lh = ImGui::GetTextLineHeight();
      float ty = cy - lh;
      ImGui::PushFont(app::fontBold, 0);
      dl->AddText(ImVec2(a.x + ui::s(28), ty), th.ink, kb.c_str());
      ImGui::PopFont();
      float cw = ImGui::CalcTextSize(e.chip).x;
      dl->AddText(ImVec2(b.x - cw - ui::s(10), ty), th.ink, e.chip);
      ImGui::PushFont(nullptr, 12.5f);
      dl->AddText(ImVec2(a.x + ui::s(28), cy + ui::s(1)), th.inkSoft, e.board);
      ImGui::PopFont();
      ImGui::PopID();
      ImGui::Dummy(ImVec2(0, ui::s(1)));
    }

    // ---- free space
    ui::section("Free space");
    int size = EPROMS[sizeIdx].kb * 1024;
    int items = itemCount();
    int used = items ? result.length : 0, fr = size - used;
    char big[32];
    double kb = std::abs(fr) / 1024.0;
    if (fr % 1024 && std::abs(fr) < 10240) snprintf(big, sizeof big, "%.1f", kb); else snprintf(big, sizeof big, "%.0f", kb);
    ImGui::PushFont(app::fontBold, app::fontSize * 2.0f);
    ImGui::PushStyleColor(ImGuiCol_Text, app::col4(fr < 0 ? th.bad : th.brand));
    ImGui::TextUnformatted(big);
    ImGui::PopStyleColor();
    ImGui::PopFont();
    ImGui::SameLine();
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + app::fontSize * ui::s(1) * 0.75f);
    ImGui::TextUnformatted(fr >= 0 ? "KB free" : "KB too much");
    {
      ImDrawList* dl = ImGui::GetWindowDrawList();
      ImVec2 a = ImGui::GetCursorScreenPos(), b(a.x + w, a.y + ui::s(12));
      dl->AddRectFilled(a, b, th.surface2, ui::s(4));
      if (items) {
        float total = (float)std::max(size, used), x = a.x;
        auto seg = [&](int bytes, ImU32 col, const S& tip) {
          float sw = std::min(1.0f, bytes / total) * w;
          if (sw <= 0) return;
          dl->AddRectFilled(ImVec2(x, a.y), ImVec2(std::min(x + sw, b.x), b.y), col);
          if (ImGui::IsMouseHoveringRect(ImVec2(x, a.y), ImVec2(x + sw, b.y))) ImGui::SetTooltip("%s", tip.c_str());
          x += sw;
        };
        seg(result.menuSize, th.brand, "Menu and tables: " + thousands(result.menuSize) + " bytes");
        for (size_t i = 0; i < result.layout.size(); i++) {
          auto& l = result.layout[i];
          seg(l.length, SEG[i % 8], l.name + ": " + thousands(l.length) + " bytes, bank " + std::to_string(l.bank));
        }
      }
      ImGui::Dummy(ImVec2(w, ui::s(16)));
    }
    int banks = size / cart::BANK;
    std::vector<std::pair<S, S>> facts = {
      { "EPROM", (EPROMS[sizeIdx].kb == 1024 ? S("1 MB") : std::to_string(EPROMS[sizeIdx].kb) + " KB") + " (" + EPROMS[sizeIdx].chip + ")" },
      { "Used", thousands(used) + " bytes" },
      { "Free", fr >= 0 ? thousands(fr) + " bytes, " + std::to_string(fr / 254) + " blocks" : thousands(-fr) + " bytes too much" },
      { "Banks", std::to_string(std::min(banks, (used + cart::BANK - 1) / cart::BANK)) + " of " + std::to_string(banks) + " used" } };
    if (items) facts.push_back({ "Menu area", thousands(result.menuSize) + " of 8,192 bytes" });
    if (ImGui::BeginTable("facts", 2, ImGuiTableFlags_SizingStretchProp)) {
      for (auto& f : facts) {
        ImGui::TableNextRow(); ImGui::TableNextColumn(); ImGui::TextDisabled("%s", f.first.c_str());
        ImGui::TableNextColumn(); ImGui::TextUnformatted(f.second.c_str());
      }
      ImGui::EndTable();
    }

    // ---- options
    ui::section("Menu options");
    if (items == 1 && ui::check("Start a single program right away (no menu)", direct)) dirty = true;
    ImGui::BeginDisabled(single());
    ImGui::TextUnformatted("Text on the bottom line");
    ImGui::SameLine();
    ImGui::TextDisabled("(%d/40)", (int)helpLine.size());
    if (menuText("##help", helpLine, 40, w)) dirty = true;
    if (ui::check("Wave the menu", wave)) dirty = true;
    if (ui::check("Menu sound (Ross cartridges)", sound)) dirty = true;
    ImGui::EndDisabled();
    ui::label("Colors when a program starts");
    colorCombo("Border", border);
    colorCombo("Background", background);
    colorCombo("Text", character);

    // ---- output
    ui::section("Cartridge image");
    std::vector<S> errors = problems;
    for (auto& e : result.errors) if (items || e.find("at least one") == S::npos) errors.push_back(e);
    for (auto& m : menus) for (auto& it : m.items) if (parseRun(it.run) < 0) errors.push_back("The start address of " + LQ + it.name + RQ + " is not valid. Use $0801 to $FFFF or a decimal number.");
    std::vector<S> warnings = result.warnings;
    int empty = 0;
    for (auto& m : menus) if (m.items.empty()) empty++;
    if (empty && items) warnings.push_back((empty == 1 ? S("One menu is") : std::to_string(empty) + " menus are") + " empty and will not be on the cartridge.");
    for (auto& e : errors) ui::rich("<bad>" + e + "</bad>", w);
    for (auto& e : warnings) ui::rich("<warn>" + e + "</warn>", w);
    if (!items) ui::note("Add programs to build a cartridge.");
    else if (errors.empty()) {
      int nm = 0; for (auto& m : menus) if (!m.items.empty()) nm++;
      ui::rich(S("<ok>") + (single() ? "Ready: the program starts as soon as the C64 is switched on." : "Ready: " + std::to_string(items) + " programs in " + (nm > 1 ? "several menus" : "a menu") + ".") + "</ok>", w);
    }
    if (ui::field("File name", outName, nullptr, -1)) outTouched = true;
    bool ok = ready();
    ImGui::BeginDisabled(!ok);
    if (ui::button("Save .bin (EPROM)\xE2\x80\xA6", true, -1)) saveOut(false);
    if (ui::button("Save .crt (emulator)\xE2\x80\xA6", false, -1)) saveOut(true);
    ImGui::EndDisabled();
    ui::note("Burn the BIN file to the EPROM with your programmer. The CRT file runs in the C64 Emulator, VICE and other emulators (Magic Desk type).");
    ui::endSidebar();
  }

  // ---------------------------------------------------------------- program list
  void grip(ImDrawList* dl, ImVec2 c, ImU32 col) {
    float d = ui::s(1.6f), g = ui::s(4.5f);
    for (int y = -1; y <= 1; y++) for (int x = 0; x <= 1; x++) dl->AddCircleFilled(ImVec2(c.x + (x - 0.5f) * g, c.y + y * g), d, col);
  }
  void keyCap(ImDrawList* dl, ImVec2 a, float h, const S& k, ImU32 bg, ImU32 fg) {
    ImVec2 b(a.x + h, a.y + h);
    dl->AddRectFilled(a, b, bg, ui::s(4));
    ImVec2 ts = ImGui::CalcTextSize(k.c_str());
    dl->AddText(ImVec2(a.x + (h - ts.x) * 0.5f, a.y + (h - ts.y) * 0.5f), fg, k.c_str());
  }

  void programList(float width) {
    const auto& th = app::theme();
    ImGuiIO& io = ImGui::GetIO();
    bool multi = menus.size() > 1;
    rows.clear(); menuRects.clear();
    int removeMenu = -1;
    struct Act { int kind = 0, mi = 0, ii = 0; } act;
    for (int mi = 0; mi < (int)menus.size(); mi++) {
      UMenu& m = menus[mi];
      ImGui::PushID(m.id);
      ImVec2 c0 = ImGui::GetCursorScreenPos();
      ImDrawList* dl = ImGui::GetWindowDrawList();
      dl->ChannelsSplit(2);
      dl->ChannelsSetCurrent(1);
      ImGui::Indent(ui::s(14));
      ImGui::Dummy(ImVec2(0, ui::s(6)));
      float inner = width - ui::s(28);
      // header
      ImGui::PushFont(app::fontBold, 0);
      S lab = multi ? "Menu " + std::to_string(mi + 1) + " (" + FKEYS[mi] + ")" : S("Menu title");
      ImGui::AlignTextToFramePadding();
      ImGui::TextUnformatted(lab.c_str());
      ImGui::PopFont();
      ImGui::SameLine(ui::s(130));
      if (focusMenuTitle == mi) { ImGui::SetKeyboardFocusHere(); focusMenuTitle = -1; }
      float tw = inner - ui::s(130) + ui::s(14) - ui::s(230) - (multi ? ui::s(36) : 0);
      if (menuText("##title", m.title, 40, std::max(ui::s(120), tw), "Title shown above the menu")) dirty = true;
      ImGui::SameLine();
      if (ui::check("Empty line between entries", m.spacing)) dirty = true;
      if (multi) {
        ImGui::SameLine(inner + ui::s(14) - ImGui::GetFrameHeight());
        ImGui::BeginDisabled(!m.items.empty());
        if (ImGui::Button("\xE2\x9C\x95", ImVec2(ImGui::GetFrameHeight(), 0))) removeMenu = mi;
        ImGui::EndDisabled();
        ui::tooltip(m.items.empty() ? "Remove this menu" : "Only empty menus can be removed");
      }
      ImGui::Dummy(ImVec2(0, ui::s(2)));
      if (m.items.empty())
        ImGui::TextDisabled("%s", multi ? "No programs yet. Drop files here or drag entries from another menu." : "No programs yet.");
      // items
      float rh = ImGui::GetFrameHeight();
      for (int ii = 0; ii < (int)m.items.size(); ii++) {
        Prog& it = m.items[ii];
        ImGui::PushID(it.id);
        ImVec2 r0 = ImGui::GetCursorScreenPos();
        bool isDrag = dragging && dragId == it.id;
        // grip: drag handle
        ImGui::InvisibleButton("##grip", ImVec2(ui::s(16), rh));
        if (ImGui::IsItemActivated()) { dragId = it.id; dragging = false; }
        if (ImGui::IsItemHovered() || ImGui::IsItemActive()) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
        grip(dl, ImVec2(r0.x + ui::s(8), r0.y + rh * 0.5f), isDrag ? th.accent : th.inkSoft);
        ImGui::SameLine(0, ui::s(4));
        ImVec2 kp = ImGui::GetCursorScreenPos();
        S key = ii < 62 ? S(1, KEYS[ii]) : S("\xE2\x80\x93");
        keyCap(dl, kp, rh, key, th.surface2, th.ink);
        ImGui::Dummy(ImVec2(rh, rh));
        if (ImGui::IsItemHovered()) ui::tooltip("Key that starts this program in the menu");
        ImGui::SameLine(0, ui::s(8));
        float metaW = ui::s(150), runW = ui::s(84), actW = rh * 3 + ui::s(8);
        float nameW = std::max(ui::s(120), inner - ui::s(16) - rh - ui::s(12) - metaW - runW - actW - ui::s(30));
        if (menuText("##name", it.name, 31, nameW)) dirty = true;
        ImGui::SameLine(0, ui::s(10));
        ImVec2 mp = ImGui::GetCursorScreenPos();
        S l1 = hex4(it.load) + "\xE2\x80\x93" + hex4(std::min(0xFFFF, it.load + it.len - 1));
        char l2[64]; snprintf(l2, sizeof l2, "%.1f KB, %d blocks", it.len / 1024.0, (it.len + 253) / 254);
        ImGui::PushFont(nullptr, 12.5f);
        float lh = ImGui::GetTextLineHeight();
        dl->AddText(ImVec2(mp.x, mp.y + rh * 0.5f - lh), th.inkSoft, l1.c_str());
        dl->AddText(ImVec2(mp.x, mp.y + rh * 0.5f), th.inkSoft, l2);
        ImGui::PopFont();
        ImGui::Dummy(ImVec2(metaW, rh));
        if (ImGui::IsItemHovered()) ui::tooltip(it.fileName.c_str());
        ImGui::SameLine(0, ui::s(6));
        bool bad = parseRun(it.run) < 0;
        if (bad) { ImGui::PushStyleColor(ImGuiCol_Border, app::col4(th.bad)); ImGui::PushStyleColor(ImGuiCol_FrameBg, app::col4(th.badBg)); }
        ImGui::SetNextItemWidth(runW);
        S ph = it.load == 0x0801 ? S("RUN") : hex4(it.load);
        if (ImGui::InputTextWithHint("##run", ph.c_str(), &it.run)) dirty = true;
        if (bad) ImGui::PopStyleColor(2);
        ui::tooltip("Start address. Empty: RUN for BASIC programs, otherwise the load address. Enter $C000 or 49152.");
        ImGui::SameLine(0, ui::s(8));
        ImGui::BeginDisabled(mi == 0 && ii == 0);
        if (ImGui::Button("\xE2\x86\x91", ImVec2(rh, 0))) act = { 1, mi, ii };
        ImGui::EndDisabled();
        ui::tooltip("Move up");
        ImGui::SameLine(0, ui::s(4));
        ImGui::BeginDisabled(mi == (int)menus.size() - 1 && ii == (int)m.items.size() - 1);
        if (ImGui::Button("\xE2\x86\x93", ImVec2(rh, 0))) act = { 2, mi, ii };
        ImGui::EndDisabled();
        ui::tooltip("Move down");
        ImGui::SameLine(0, ui::s(4));
        ImGui::PushStyleColor(ImGuiCol_Text, app::col4(th.bad));
        if (ImGui::Button("\xE2\x9C\x95", ImVec2(rh, 0))) act = { 3, mi, ii };
        ImGui::PopStyleColor();
        ui::tooltip("Remove");
        // Alt+Up/Down while a field of this row is focused
        if (ImGui::IsWindowFocused() && io.KeyAlt) {}
        ImVec2 r1(r0.x + inner, r0.y + rh);
        if (isDrag) dl->AddRectFilled(ImVec2(r0.x - ui::s(4), r0.y - ui::s(2)), ImVec2(r1.x + ui::s(4), r1.y + ui::s(2)), (th.accent & 0x00FFFFFF) | (40u << 24), ui::s(4));
        rows.push_back({ mi, ii, r0.y - ui::s(3), r1.y + ui::s(3) });
        ImGui::PopID();
      }
      if (!m.items.empty() && !single()) {
        ImVec2 p = ImGui::GetCursorScreenPos();
        ImGui::Dummy(ImVec2(ui::s(16), rh));
        ImGui::SameLine(0, ui::s(4));
        keyCap(dl, ImGui::GetCursorScreenPos(), rh, "\xE2\x86\x90", th.surface2, th.inkSoft);
        ImGui::Dummy(ImVec2(rh, rh));
        ImGui::SameLine(0, ui::s(8));
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Basic");
        ImGui::SameLine(0, ui::s(12));
        ImGui::TextDisabled("always the last entry: leaves the menu and starts BASIC");
        (void)p;
      }
      ImGui::Dummy(ImVec2(0, ui::s(6)));
      ImGui::Unindent(ui::s(14));
      ImVec2 c1(c0.x + width, ImGui::GetCursorScreenPos().y);
      dl->ChannelsSetCurrent(0);
      bool target = dragging && dropMenu == mi && dropPos < 0;
      bool fileTarget = !dropped.empty() && false;
      dl->AddRectFilled(c0, c1, th.surface, ui::s(8));
      dl->AddRect(c0, c1, target || fileTarget ? th.accent : th.line, ui::s(8), 0, target ? ui::s(2) : 1);
      dl->ChannelsMerge();
      menuRects.push_back({ mi, c0.y, c1.y });
      ImGui::PopID();
      ImGui::Dummy(ImVec2(0, ui::s(10)));
    }
    if (removeMenu >= 0) { menus.erase(menus.begin() + removeMenu); dirty = true; }
    if (act.kind == 1) move(act.mi, act.ii, -1);
    if (act.kind == 2) move(act.mi, act.ii, 1);
    if (act.kind == 3) { menus[act.mi].items.erase(menus[act.mi].items.begin() + act.ii); dirty = true; }

    // dragging an entry within and between menus
    if (dragId >= 0 && ImGui::IsMouseDragging(0, ui::s(5))) dragging = true;
    if (dragging) {
      float y = io.MousePos.y;
      dropMenu = -1; dropPos = -1; dropY = -1;
      for (auto& r : rows)
        if (y >= r.y0 && y < r.y1) {
          dropMenu = r.menu;
          bool after = y > (r.y0 + r.y1) * 0.5f;
          dropPos = r.item + (after ? 1 : 0);
          dropY = after ? r.y1 : r.y0;
        }
      if (dropMenu < 0) for (auto& r : menuRects) if (y >= r.y0 && y < r.y1) { dropMenu = r.menu; dropPos = -1; }
      if (dropY >= 0) {
        ImVec2 wp = ImGui::GetWindowPos();
        float x0 = ImGui::GetCursorScreenPos().x + ui::s(10);
        ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(x0, dropY - ui::s(1.5f)), ImVec2(x0 + width - ui::s(20), dropY + ui::s(1.5f)), th.accent);
        (void)wp;
      }
      ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
      app::animate();
    }
    if (ImGui::IsMouseReleased(0) && dragId >= 0) {
      if (dragging && dropMenu >= 0) {
        int fm = -1, fi = -1;
        for (int a = 0; a < (int)menus.size(); a++) for (int b = 0; b < (int)menus[a].items.size(); b++) if (menus[a].items[b].id == dragId) { fm = a; fi = b; }
        if (fm >= 0) {
          Prog it = menus[fm].items[fi];
          int pos = dropPos < 0 ? (int)menus[dropMenu].items.size() : dropPos;
          if (fm == dropMenu && pos > fi) pos--;
          menus[fm].items.erase(menus[fm].items.begin() + fi);
          pos = std::clamp(pos, 0, (int)menus[dropMenu].items.size());
          menus[dropMenu].items.insert(menus[dropMenu].items.begin() + pos, it);
          dirty = true;
        }
      }
      dragId = -1; dragging = false; dropMenu = -1; dropPos = -1;
    }
  }

  // ---------------------------------------------------------------- menu preview (the real character set)
  void preview(float scale) {
    const auto& th = app::theme();
    const auto& f = petscii::font();
    auto& screens = result.screens;
    if (previewMenu >= (int)screens.size()) previewMenu = 0;
    if (single()) { ui::note("There is no menu: the program starts as soon as the C64 is switched on."); return; }
    if (screens.size() > 1) {
      for (int i = 0; i < (int)screens.size(); i++) {
        if (i) ImGui::SameLine(0, ui::s(4));
        bool sel = i == previewMenu;
        if (sel) ImGui::PushStyleColor(ImGuiCol_Button, app::col4(th.accent)), ImGui::PushStyleColor(ImGuiCol_Text, app::col4(IM_COL32_WHITE));
        if (ImGui::Button(FKEYS[i], ImVec2(ui::s(40), 0))) { previewMenu = i; previewFirst = 0; }
        if (sel) ImGui::PopStyleColor(2);
        S t = screens[i].title;
        while (!t.empty() && t.back() == ' ') t.pop_back();
        while (!t.empty() && t.front() == ' ') t.erase(t.begin());
        ui::tooltip(("Menu " + std::to_string(i + 1) + (t.empty() ? S() : ": " + t)).c_str());
      }
    }
    const cart::Screen* sc = screens.empty() ? nullptr : &screens[previewMenu];
    int maxFirst = sc ? std::max(0, (int)sc->items.size() - sc->height) : 0;
    previewFirst = std::clamp(previewFirst, 0, maxFirst);
    auto im = cart::render(sc, result.help, previewFirst);
    float cs = 8 * scale, bd = 24 * scale;
    ImVec2 p0 = ImGui::GetCursorScreenPos();
    ImVec2 size(40 * cs + 2 * bd, 25 * cs + 2 * bd);
    ImGui::InvisibleButton("##preview", size);
    if (ImGui::IsItemHovered() && maxFirst > 0) {
      float wh = ImGui::GetIO().MouseWheel;
      if (wh != 0) previewFirst = std::clamp(previewFirst - (int)wh, 0, maxFirst);
    }
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p0, ImVec2(p0.x + size.x, p0.y + size.y), PAL[im.border]);
    ImVec2 s0(p0.x + bd, p0.y + bd);
    dl->AddRectFilled(s0, ImVec2(s0.x + 40 * cs, s0.y + 25 * cs), PAL[im.paper]);
    petscii::Font::begin(dl);
    for (int i = 0; i < 1000; i++) f.glyph(dl, ImVec2(s0.x + (i % 40) * cs, s0.y + (i / 40) * cs), im.code[i], cs, PAL[im.color[i] & 15], 1);
    petscii::Font::end(dl);
    ImGui::Spacing();
    S note = "The menu as the C64 draws it, without the waving. Programs start with the key in front of their name; "
             "F-keys or RETURN switch between menus.";
    if (maxFirst > 0) note += " Turn the mouse wheel over the screen to scroll the menu (on the C64: cursor keys).";
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + size.x);
    ImGui::TextDisabled("%s", note.c_str());
    ImGui::PopTextWrapPos();
  }

  // ---------------------------------------------------------------- frame
  void testArgs() {
    static bool done = false;
    if (done) return;
    done = true;
    while ((int)menus.size() < argMenus) addMenu();
    focusMenuTitle = -1;
    for (size_t i = 0; i < argAdd.size(); i++) addFiles({ argAdd[i] }, argMenus > 1 ? (int)(i % argMenus) : -1);
    if (argSpacing) menus[0].spacing = true;
    dirty = true;
  }
  void frame() override {
    ImGuiIO& io = ImGui::GetIO();
    testArgs();
    if (!dropped.empty()) {
      // dropped on a menu card: add there, otherwise to the last menu
      int target = -1;
      for (auto& r : menuRects) if (io.MousePos.y >= r.y0 && io.MousePos.y < r.y1) target = r.menu;
      std::vector<S> files = std::move(dropped);
      dropped.clear();
      addFiles(files, target);
    }
    update();
    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_O, false)) addDialog();
    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_S, false)) saveOut(io.KeyShift);
    sidebar();
    ui::beginView();
    ui::beginToolbar();
    if (ui::button("Add programs\xE2\x80\xA6", true)) addDialog();
    ImGui::SameLine();
    ImGui::BeginDisabled((int)menus.size() >= cart::MAX_MENUS);
    if (ui::button("Add menu")) addMenu();
    ImGui::EndDisabled();
    ui::toolbarHint(itemCount() > 1 ? "Drag entries by their handle to change the order or move them to another menu"
                                    : "Drop .prg files on the window to add them");
    ui::endToolbar();
    ImVec2 avail = ImGui::GetContentRegionAvail();
    ImGui::BeginChild("##body", avail);
    float pad = ui::s(18);
    ImGui::SetCursorPos(ImVec2(pad, pad * 0.8f));
    float full = avail.x - 2 * pad - ImGui::GetStyle().ScrollbarSize;
    if (!itemCount() && menus.size() == 1 && menus[0].items.empty()) {
      bool c = false;
      ImGui::BeginGroup();
      ui::emptyState("Add C64 programs", "Drop .prg files on this window or choose them. One-file programs in PRG format (the first two bytes are the "
                     "load address); PC64 files (.P00) work too. Several programs get a selection menu, a single program starts right away.",
                     "Add programs\xE2\x80\xA6", &c);
      if (c) addDialog();
      ImGui::EndGroup();
    } else {
      float listW = std::min(full, ui::s(860));
      float pw1 = 40 * 8 + 48;        // preview width at scale 1 (unscaled pixels)
      bool side = full - pad - pw1 * 2 >= ui::s(540);
      ImGui::BeginGroup();
      ui::subheading("Programs");
      ImGui::Dummy(ImVec2(0, ui::s(2)));
      programList(side ? std::min(listW, full - pad - pw1 * 2) : listW);
      if (itemCount() > 1) ImGui::TextDisabled("Keys show which key starts the program in the menu.");
      ImGui::EndGroup();
      float scale;
      if (side) {
        ImGui::SameLine(0, pad);
        float pw = full - ImGui::GetItemRectSize().x - pad;
        scale = std::max(1.0f, std::floor(pw / pw1));
        ImGui::BeginGroup();
      } else {
        ImGui::Dummy(ImVec2(0, pad * 0.5f));
        ImGui::SetCursorPosX(pad);
        scale = std::max(1.0f, std::min(2.0f, std::floor(full / pw1)));
        ImGui::BeginGroup();
      }
      if (itemCount()) {
        ui::subheading("Menu preview");
        ImGui::Dummy(ImVec2(0, ui::s(2)));
        preview(scale);
      }
      ImGui::EndGroup();
      ImGui::Dummy(ImVec2(0, pad));
    }
    ImGui::EndChild();
    ui::endView();
  }
  void status() override {
    int n = itemCount();
    if (!n) { ImGui::TextUnformatted("No programs yet"); return; }
    int nm = 0; for (auto& m : menus) if (!m.items.empty()) nm++;
    S s = std::to_string(n) + (n == 1 ? " program" : " programs") + " in " + std::to_string(nm) + (nm == 1 ? " menu" : " menus") + "  \xC2\xB7  " +
          thousands(result.length) + " of " + thousands(EPROMS[sizeIdx].kb * 1024) + " bytes";
    ImGui::TextUnformatted(s.c_str());
  }
  void help() override {
    ui::rich("<b>C64 Cartridge Builder</b> puts one or more C64 programs on a Magic Desk cartridge, such as the 64k/256k and the 512k cartridge "
             "of the C64 Collection. Several programs get a selection menu; a single program starts right away. The result is a BIN file for "
             "the EPROM and a CRT file for emulators.<br><br>"
             "<b>Programs:</b> one-file programs in PRG format (the first two bytes are the load address) or PC64 files (.P00). "
             "Drop them on a menu to add them there. The name is what the menu shows (up to 31 characters). The start address is empty for "
             "BASIC programs (they start with RUN) and for machine code that starts at its load address; otherwise enter it as $C000 or 49152.<br><br>"
             "<b>Menus:</b> up to 8 menus with up to 62 programs each, selected with F1, F3, F5, F7, F2, F4, F6 and F8 or RETURN. "
             "Every menu ends with an entry that leaves the menu and starts BASIC. Drag entries by their handle to change the order "
             "or to move them to another menu.<br><br>"
             "<b>Layout:</b> the menu program, its texts and the program table fill the start of the first 8 KB bank; the programs follow one "
             "after the other across the banks. A program that appears in several menus is stored once.<br><br>"
             "The menu program is the one of the Magic Desk Cartridge Generator by \xC5\xBD" "arko \xC5\xBDivanov (GPL v3), with the single "
             "program variant by Feandreu; cartridge hardware by Marko \xC5\xA0olaji\xC4\x87.");
  }
};

}  // namespace

int main(int argc, char** argv) {
  static app::Config cfg;
  cfg.id = "cart-builder"; cfg.exe = "cartbuilder"; cfg.title = "C64 Cartridge Builder"; cfg.bin = "CartBuilder"; cfg.version = PT_VERSION;
  cfg.suite = "C64-Tools";
  cfg.about = "Puts one or more C64 programs on a Magic Desk cartridge, with a selection menu, as a BIN file for the EPROM and a CRT file for emulators.";
  static Builder tool;
  return app::run(cfg, tool, argc, argv);
}
