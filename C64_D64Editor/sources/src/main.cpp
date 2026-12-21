// C64 Disk Editor: add and remove files on a D64 disk image, arrange the directory, add separator lines.
// Files are placed the way the 1541 does it: next to the directory track, sector by sector with an interleave.
#include "app.h"
#include "ui.h"
#include "petscii.h"
#include "d64edit.h"
#include "imgui_stdlib.h"
#include <deque>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <cstdlib>

namespace {

using S = std::string;
using d64e::Disk;
using d64e::Bytes;

const ImU32 C64_BLUE = IM_COL32(0x40, 0x31, 0x8D, 255), C64_LIGHT = IM_COL32(0x78, 0x69, 0xC4, 255);
const ImU32 FILE_COLORS[8] = { IM_COL32(0x56, 0xAC, 0x4D, 255), IM_COL32(0xED, 0xF1, 0x71, 255), IM_COL32(0x75, 0xCE, 0xC8, 255),
                               IM_COL32(0xC4, 0x6C, 0x71, 255), IM_COL32(0xA9, 0xFF, 0x9F, 255), IM_COL32(0x70, 0x6D, 0xEB, 255),
                               IM_COL32(0xB3, 0x8B, 0x55, 255), IM_COL32(0xC2, 0x7F, 0xCF, 255) };
const char* GLYPHS = "─│┼╭╮╰╯╱╲╳●○♥♠♣♦▒▌▐▀▄▔▁π£↑←";
const char* SEPARATOR = "────────────────";
const S LQ = "\xE2\x80\x9C", RQ = "\xE2\x80\x9D";

S thousands(long v) {
  S s = std::to_string(v), o;
  int n = 0;
  for (int i = (int)s.size() - 1; i >= 0; i--) { o.insert(o.begin(), s[i]); if (++n % 3 == 0 && i > 0) o.insert(o.begin(), ','); }
  return o;
}
int utf8Len(const S& s) { return (int)d64e::utf8Chars(s).size(); }
std::vector<int> ascii(const S& s) { return petscii::fromAscii(s); }
std::vector<int> ints(const Bytes& b) { return std::vector<int>(b.begin(), b.end()); }
void padTo(std::vector<int>& v, size_t n) { while (v.size() < n) v.push_back(0x20); }

// ---------------------------------------------------------------- PETSCII text field
// Keeps only characters that exist on the C64 (upper case), at most max characters.
struct PetField {
  S buf; int max = 16; int cursor = -1, setCursor = -1; bool focus = false;
  static int cb(ImGuiInputTextCallbackData* d) {
    PetField* f = (PetField*)d->UserData;
    if (d->EventFlag == ImGuiInputTextFlags_CallbackCharFilter) {
      ImWchar c = d->EventChar;
      if (c >= 'a' && c <= 'z') { d->EventChar = (ImWchar)(c - 32); c = d->EventChar; }
      char u[5] = {};
      if (c < 0x80) u[0] = (char)c;
      else if (c < 0x800) { u[0] = (char)(0xC0 | (c >> 6)); u[1] = (char)(0x80 | (c & 0x3F)); }
      else { u[0] = (char)(0xE0 | (c >> 12)); u[1] = (char)(0x80 | ((c >> 6) & 0x3F)); u[2] = (char)(0x80 | (c & 0x3F)); }
      return d64e::isPetsciiChar(u) ? 0 : 1;
    }
    if (d->EventFlag == ImGuiInputTextFlags_CallbackEdit) {
      // cut to max characters (pasted text may be longer)
      int n = 0, i = 0;
      while (i < d->BufTextLen) {
        unsigned char c = d->Buf[i]; int l = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
        if (++n > f->max) { d->DeleteChars(i, d->BufTextLen - i); break; }
        i += l;
      }
      // pasted text: drop characters without a PETSCII code
      S cur(d->Buf, d->BufTextLen), clean;
      for (auto& ch : d64e::utf8Chars(cur)) { S u = ch; if (u.size() == 1) u[0] = (char)toupper((unsigned char)u[0]); if (d64e::isPetsciiChar(u)) clean += u; }
      if (clean != cur) { d->DeleteChars(0, d->BufTextLen); d->InsertChars(0, clean.c_str()); }
    }
    if (d->EventFlag == ImGuiInputTextFlags_CallbackAlways) {
      if (f->setCursor >= 0) { d->CursorPos = d->SelectionStart = d->SelectionEnd = std::min(f->setCursor, d->BufTextLen); f->setCursor = -1; }
      f->cursor = d->CursorPos;
    }
    return 0;
  }
  // returns true when the text changed
  bool draw(const char* id, float width) {
    ImGui::PushFont(app::fontMono, 0);
    ImGui::SetNextItemWidth(width);
    if (focus) { ImGui::SetKeyboardFocusHere(); focus = false; }
    bool ch = ImGui::InputText(id, &buf, ImGuiInputTextFlags_CallbackCharFilter | ImGuiInputTextFlags_CallbackEdit | ImGuiInputTextFlags_CallbackAlways, cb, this);
    ImGui::PopFont();
    return ch;
  }
  void insert(const S& ch) {
    if (utf8Len(buf) >= max) return;
    int at = cursor < 0 || cursor > (int)buf.size() ? (int)buf.size() : cursor;
    buf.insert((size_t)at, ch);
    cursor = at + (int)ch.size();
    setCursor = cursor; focus = true;
  }
};

struct Snapshot { Disk disk; int selected; bool modified; };

struct Editor : app::Tool {
  Disk disk;
  S fileName, path;                // opened or saved .d64 ("" = new disk)
  int selected = -1;
  bool modified = false;
  std::deque<Snapshot> undoList, redoList;
  std::vector<S> notes;
  int interleave = 10; bool eraseFree = true;
  PetField nameF, diskNameF, idF;
  const void* editing = nullptr;   // field whose keystrokes form the current undo step
  std::vector<S> dropped;
  S hoverText;
  // directory dragging
  int pressRow = -1; bool dragging = false; int dropSlot = -1;
  // new disk dialog
  bool newOpen = false; PetField newName, newId; int newTracks = 0;
  // test options
  int argSelect = -1; std::vector<S> argAdd; bool argDefrag = false, argNew = false;

  void init() override {
    interleave = std::clamp((int)app::store::getNum("interleave", 10), 1, 20);
    eraseFree = app::store::flag("eraseFree", true);
    nameF.max = 16; diskNameF.max = 16; idF.max = 2; newName.max = 16; newId.max = 2;
    setDisk(Disk::create(35, "NEW DISK", "00"), "", "", {});
  }
  bool arg(const S& a, const S& v) override {
    if (a == "--select") { argSelect = atoi(v.c_str()); return true; }
    if (a == "--add") { argAdd.push_back(v); return true; }
    if (a == "--defrag") { argDefrag = v != "0"; return true; }
    if (a == "--new-dialog") { argNew = true; return true; }
    return false;
  }
  void drop(const S& p) override { dropped.push_back(p); app::wake(); }

  // ---------------------------------------------------------------- changes with undo
  Snapshot snapshot() const { return { disk, selected, modified }; }
  void restore(Snapshot& s) { disk = std::move(s.disk); selected = s.selected; modified = s.modified; updateTitle(); }

  static S errorText(const std::exception& e) {
    if (auto* de = dynamic_cast<const d64e::Error*>(&e)) {
      if (de->code == "dirfull") return "The directory is full (" + std::to_string(d64e::MAX_ENTRIES) + " entries). Delete an entry first.";
      if (de->code == "full") return de->what() != S("full") ? S(de->what()) : S("There is not enough free space on the disk.");
    }
    return e.what();
  }
  // run a change; on error the disk is restored and the message shown
  bool change(const std::function<S()>& fn) {
    Snapshot before = snapshot();
    try {
      S msg = fn();
      undoList.push_back(std::move(before));
      if (undoList.size() > 100) undoList.pop_front();
      redoList.clear();
      modified = true;
      updateTitle();
      if (!msg.empty()) app::toast(msg);
      return true;
    } catch (const std::exception& e) {
      disk = std::move(before.disk); selected = before.selected;
      app::toast(errorText(e), true);
      return false;
    }
  }
  // typing in a field: consecutive keystrokes in the same field form one undo step
  void liveEdit(const void* field, const std::function<void()>& apply) {
    if (editing != field) { editing = field; change([&]() { apply(); return S(); }); }
    else {
      try { apply(); } catch (const std::exception& e) { app::toast(errorText(e), true); }
    }
  }
  void undo() {
    if (undoList.empty()) return;
    redoList.push_back(snapshot());
    restore(undoList.back()); undoList.pop_back();
    editing = nullptr;
    app::toast("Undone.");
  }
  void redo() {
    if (redoList.empty()) return;
    undoList.push_back(snapshot());
    restore(redoList.back()); redoList.pop_back();
    editing = nullptr;
    app::toast("Redone.");
  }

  // ---------------------------------------------------------------- disks
  void updateTitle() { app::setTitleSuffix((fileName.empty() ? S("New disk") : fileName) + (modified ? " (modified)" : "")); }
  void setDisk(Disk d, const S& name, const S& p, std::vector<S> n) {
    disk = std::move(d); fileName = name; path = p; notes = std::move(n);
    selected = -1; modified = false; undoList.clear(); redoList.clear(); editing = nullptr;
    updateTitle();
  }
  // run fn now, or after the user agreed to drop the unsaved changes
  void discardThen(std::function<void()> fn) {
    if (!modified) { fn(); return; }
    app::confirm("Discard changes?", "Your changes to this disk are not saved. Discard them?", "Discard", fn);
  }
  bool canClose() override {
    if (!modified) return true;
    app::confirm("Quit without saving?", "Your changes to this disk are not saved. Quit anyway?", "Quit", []() { app::quit(); });
    return false;
  }

  void openD64(const S& p) {
    Bytes data;
    S name = app::baseName(p);
    if (!app::readFile(p, data)) { app::toast(LQ + name + RQ + " could not be read.", true); return; }
    try {
      std::vector<S> n;
      Disk d = Disk::open(data, n);
      setDisk(std::move(d), name, p, n);
      app::toast("Opened " + name + ".");
    } catch (const d64e::Error& e) {
      if (e.code == "size") app::toast(LQ + name + RQ + " is not a D64 disk image (" + thousands((long)data.size()) + " bytes). A D64 image has 174,848 to 206,114 bytes.", true);
      else app::toast(LQ + name + RQ + " could not be opened: " + e.what(), true);
    } catch (const std::exception& e) {
      app::toast(LQ + name + RQ + " could not be opened: " + e.what(), true);
    }
  }
  void openDialog() {
    discardThen([this]() {
      app::openFile({ { "D64 disk images", "d64" }, { "All files", "*" } }, [this](std::vector<S> p) { if (!p.empty()) openD64(p[0]); }, false, "d64");
    });
  }

  // add host files at directory position at (-1 = end)
  void addFiles(const std::vector<S>& files, int at) {
    struct F { S name; Bytes bytes; };
    std::vector<F> list;
    for (auto& f : files) {
      F x{ app::baseName(f), {} };
      if (!app::readFile(f, x.bytes)) { app::toast(LQ + x.name + RQ + " could not be read.", true); return; }
      list.push_back(std::move(x));
    }
    int pos = at < 0 ? (int)disk.entries.size() : at;
    std::vector<S> added;
    S warning;
    bool ok = change([&]() {
      for (auto& f : list) {
        auto imp = d64e::importFile(f.name, f.bytes);
        int need = std::max(1, (int)std::ceil(imp.data.size() / 254.0));
        if (need > disk.blocksFree()) {
          S detail = "Not enough space for " + LQ + f.name + RQ + ": it needs " + std::to_string(need) + " blocks, " +
                     std::to_string(disk.blocksFree()) + " are free." + (added.empty() ? "" : " The files before it were added.");
          if (!added.empty()) { warning = detail; break; }    // keep the files that fit
          throw d64e::Error("full", detail);
        }
        disk.addFile(imp.name, imp.type, imp.data, interleave, pos);
        added.push_back(imp.name + " (" + std::to_string(need) + " blocks)");
        selected = pos++;
      }
      if (added.size() == 1) return "Added " + added[0] + ".";
      S all;
      for (size_t i = 0; i < added.size(); i++) all += (i ? ", " : "") + added[i];
      return added.empty() ? S() : "Added " + std::to_string(added.size()) + " files: " + all + ".";
    });
    if (ok && !warning.empty()) app::toast(warning, true);
  }
  void addDialog() {
    app::openFile({ { "C64 files", "prg;seq;usr;p00;s00;u00" }, { "All files", "*" } },
                  [this](std::vector<S> p) { if (!p.empty()) addFiles(p, selected >= 0 ? selected + 1 : -1); }, true, "add");
  }
  void addSeparator() {
    int at = selected >= 0 ? selected + 1 : (int)disk.entries.size();
    change([&]() { disk.addSeparator(SEPARATOR, at); selected = at; return S("Added a separator line. Edit its text in the Entry panel."); });
  }

  S defaultBase() const {
    S base = fileName;
    if (base.size() > 4) { S e = base.substr(base.size() - 4); for (auto& c : e) c = (char)tolower((unsigned char)c); if (e == ".d64") base.resize(base.size() - 4); }
    if (base.empty()) {
      S n = d64e::petsciiToText(disk.name());
      while (!n.empty() && n.back() == ' ') n.pop_back();
      for (unsigned char c : n) {
        if (isalnum(c) || c == '.' || c == '_' || c == '-') base += (char)tolower(c);
        else if (base.empty() || base.back() != '_') base += '_';
      }
    }
    return base.empty() ? S("disk") : base;
  }
  void writeTo(const S& p) {
    if (!app::writeFile(p, disk.bytes.data(), disk.bytes.size())) { app::toast(app::baseName(p) + " could not be saved.", true); return; }
    path = p; fileName = app::baseName(p); modified = false;
    for (auto& s : undoList) s.modified = true;      // undoing after a save leads back to unsaved states
    for (auto& s : redoList) s.modified = true;
    updateTitle();
    app::toast("Saved " + fileName + ".");
  }
  void saveAs() {
    app::saveFile({ { "D64 disk image", "d64" } }, defaultBase() + ".d64", [this](S p) {
      if (p.empty()) return;
      if (app::extLower(p) != "d64") p += ".d64";
      writeTo(p);
    }, "d64");
  }
  void save() { if (path.empty()) saveAs(); else writeTo(path); }

  // ---------------------------------------------------------------- entry actions
  void select(int i) { selected = i; editing = nullptr; }
  void moveSelected(int delta) {
    int i = selected, j = i + delta;
    if (i < 0 || j < 0 || j >= (int)disk.entries.size()) return;
    change([&]() { disk.moveEntry(i, j); selected = j; return S(); });
  }
  void deleteSelected() {
    int i = selected;
    if (i < 0) return;
    S name = d64e::petsciiToText(disk.entries[i].name);
    change([&]() {
      disk.removeEntry(i);
      selected = std::min(i, (int)disk.entries.size() - 1);
      return "Deleted " + LQ + name + RQ + ". Use Undo to bring it back.";
    });
  }
  void extract() {
    if (selected < 0) return;
    const auto& e = disk.entries[selected];
    S n = d64e::petsciiToText(e.name), name;
    while (!n.empty() && n.back() == ' ') n.pop_back();
    while (!n.empty() && n.front() == ' ') n.erase(n.begin());
    for (unsigned char c : n) {
      if (isalnum(c) || c == ' ' || c == '.' || c == '_' || c == '-') name += (char)tolower(c);
      else if (name.empty() || name.back() != '_') name += '_';
    }
    if (name.empty()) name = "file";
    S ext = (e.type & 7) < 5 ? d64e::TYPES[e.type & 7] : "PRG";
    for (auto& c : ext) c = (char)tolower((unsigned char)c);
    Bytes data = disk.readFile(e);
    app::saveFile({ { "C64 file", ext.c_str() }, { "All files", "*" } }, name + "." + ext, [data](S p) {
      if (p.empty()) return;
      if (app::writeFile(p, data.data(), data.size())) app::toast("Saved " + app::baseName(p) + " (" + thousands((long)data.size()) + " bytes).");
      else app::toast(app::baseName(p) + " could not be saved.", true);
    }, "extract");
  }
  void defragment() {
    change([&]() {
      auto r = disk.defragment(interleave, eraseFree);
      S msg = "Defragmented: " + std::to_string(r.moved) + (r.moved == 1 ? " file" : " files") + " rewritten next to the directory.";
      if (r.split) msg += " " + std::to_string(r.split) + " still " + (r.split == 1 ? "has" : "have") + " to be split because no single area is large enough.";
      if (r.skipped) msg += " " + std::to_string(r.skipped) + (r.skipped == 1 ? " entry was" : " entries were") + " left in place (REL, deleted or damaged files).";
      if (r.kept) msg += " " + std::to_string(r.kept) + " used sectors outside of files (e.g. loader data) were left untouched.";
      return msg;
    });
  }

  void menuFile() override {
    if (ImGui::MenuItem("New disk\xE2\x80\xA6", "Ctrl+N")) newDisk();
    if (ImGui::MenuItem("Open disk image\xE2\x80\xA6", "Ctrl+O")) openDialog();
    if (ImGui::MenuItem("Save", "Ctrl+S")) save();
    if (ImGui::MenuItem("Save as\xE2\x80\xA6", "Ctrl+Shift+S")) saveAs();
    ImGui::Separator();
    if (ImGui::MenuItem("Add files\xE2\x80\xA6", "Ctrl+I")) addDialog();
    if (ImGui::MenuItem("Extract file\xE2\x80\xA6", nullptr, false, selected >= 0 && !disk.fileSectors(disk.entries[selected]).empty())) extract();
    ImGui::Separator();
  }
  void menus() override {
    if (!ImGui::BeginMenu("Edit")) return;
    if (ImGui::MenuItem("Undo", "Ctrl+Z", false, !undoList.empty())) undo();
    if (ImGui::MenuItem("Redo", "Ctrl+Y", false, !redoList.empty())) redo();
    ImGui::Separator();
    if (ImGui::MenuItem("Add separator")) addSeparator();
    if (ImGui::MenuItem("Move entry up", "Alt+Up", false, selected > 0)) moveSelected(-1);
    if (ImGui::MenuItem("Move entry down", "Alt+Down", false, selected >= 0 && selected < (int)disk.entries.size() - 1)) moveSelected(1);
    if (ImGui::MenuItem("Delete entry", "Del", false, selected >= 0)) deleteSelected();
    ImGui::Separator();
    if (ImGui::MenuItem("Defragment disk")) defragment();
    ImGui::EndMenu();
  }
  void newDisk() {
    discardThen([this]() { newName.buf = "NEW DISK"; newId.buf = "00"; newTracks = 0; newOpen = true; });
  }
  void newDialog() {
    if (newOpen) { ImGui::OpenPopup("New disk"); newOpen = false; newName.focus = true; }
    ImGui::SetNextWindowSize(ImVec2(ui::s(380), 0));
    if (!ImGui::BeginPopupModal("New disk", nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_AlwaysAutoResize)) return;
    float w = ImGui::GetContentRegionAvail().x;
    ui::label("Disk name"); newName.draw("##nn", w);
    ui::label("ID"); newId.draw("##ni", ui::s(80));
    ui::label("Tracks");
    ImGui::RadioButton("35 (standard, 664 blocks)", &newTracks, 0);
    ImGui::RadioButton("40 (SpeedDOS, 749 blocks)", &newTracks, 1);
    ImGui::Spacing();
    if (ui::button("Create disk", true, ui::s(120)) || ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false)) {
      int tracks = newTracks ? 40 : 35;
      setDisk(Disk::create(tracks, newName.buf, newId.buf), "", "", {});
      app::toast("Created a new " + std::to_string(tracks) + "-track disk.");
      ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ui::button("Cancel", false, ui::s(120)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
  }

  // ---------------------------------------------------------------- sidebar
  void glyphButtons(PetField& f) {
    const auto& font = petscii::font();
    auto chars = d64e::utf8Chars(GLYPHS);
    float avail = ImGui::GetContentRegionAvail().x;
    float gap = ui::s(3);
    float gs = std::max(8.0f, std::floor(ui::s(16) / 8) * 8);      // whole multiples of the 8-pixel character
    float bs = gs + std::floor(ui::s(8));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 p0 = ImGui::GetCursorScreenPos();
    int perRow = std::max(1, (int)((avail + gap) / (bs + gap)));
    petscii::Font::begin(dl);
    for (size_t i = 0; i < chars.size(); i++) {
      ImVec2 a(p0.x + (i % perRow) * (bs + gap), p0.y + (i / perRow) * (bs + gap));
      ImGui::SetCursorScreenPos(a);
      ImGui::PushID((int)i);
      bool click = ImGui::InvisibleButton("##g", ImVec2(bs, bs));
      bool hov = ImGui::IsItemHovered();
      ImGui::PopID();
      dl->AddRectFilled(a, ImVec2(a.x + bs, a.y + bs), hov ? C64_LIGHT : C64_BLUE, ui::s(3));
      int pet = d64e::petsciiOf(chars[i]);
      if (pet >= 0) font.glyph(dl, ImVec2(a.x + (bs - gs) * 0.5f, a.y + (bs - gs) * 0.5f), petscii::toScreen(pet), gs, hov ? C64_BLUE : C64_LIGHT);
      if (hov) ImGui::SetTooltip("Insert %s", chars[i].c_str());
      if (click) f.insert(chars[i]);
    }
    petscii::Font::end(dl);
    int rows = ((int)chars.size() + perRow - 1) / perRow;
    ImGui::SetCursorScreenPos(ImVec2(p0.x, p0.y + rows * (bs + gap)));
    ImGui::Dummy(ImVec2(avail, ui::s(2)));
  }

  void sidebar() {
    const auto& th = app::theme();
    ui::beginSidebar(340);
    float w = ImGui::GetContentRegionAvail().x;

    // ---- disk
    ui::section("Disk", true);
    ImGui::PushFont(app::fontBold, 0);
    ImGui::TextUnformatted(fileName.empty() ? "New disk" : fileName.c_str());
    ImGui::PopFont();
    if (modified) { ImGui::SameLine(); ImGui::TextDisabled("(modified)"); }
    float bw = (w - ImGui::GetStyle().ItemSpacing.x * 2) / 3;
    if (ui::button("New\xE2\x80\xA6", false, bw)) newDisk();
    ImGui::SameLine();
    if (ui::button("Open\xE2\x80\xA6", false, bw)) openDialog();
    ImGui::SameLine();
    if (ui::button("Save", true, bw)) save();
    ui::label("Disk name");
    bool nameActive = false;
    if (diskNameF.draw("##dn", w)) {
      liveEdit(&diskNameF, [&]() { disk.setName(d64e::textToPetscii(diskNameF.buf, 16)); });
    }
    nameActive = ImGui::IsItemActive();
    if (ImGui::IsItemDeactivated()) editing = nullptr;
    if (!nameActive) diskNameF.buf = d64e::petsciiToText(disk.name());
    ui::label("ID");
    if (idF.draw("##id", ui::s(80))) liveEdit(&idF, [&]() { disk.setId(d64e::textToPetscii(idF.buf, 2)); });
    bool idActive = ImGui::IsItemActive();
    if (ImGui::IsItemDeactivated()) editing = nullptr;
    if (!idActive) idF.buf = d64e::petsciiToText(disk.id(), true);
    ui::note(std::to_string(disk.tracks) + " tracks, " + std::to_string(disk.blocksTotal()) + " blocks for files.");
    for (auto& n : notes) ui::rich("<warn>" + n + "</warn>", w);

    // ---- free space
    ui::section("Free space");
    int fr = disk.blocksFree(), total = disk.blocksTotal();
    ImGui::PushFont(app::fontBold, app::fontSize * 2.0f);
    ImGui::PushStyleColor(ImGuiCol_Text, app::col4(th.brand));
    ImGui::TextUnformatted(std::to_string(fr).c_str());
    ImGui::PopStyleColor();
    ImGui::PopFont();
    ImGui::SameLine();
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + app::fontSize * ui::s(1) * 0.75f);
    ImGui::TextUnformatted("blocks free");
    {
      ImDrawList* dl = ImGui::GetWindowDrawList();
      ImVec2 a = ImGui::GetCursorScreenPos(), b(a.x + w, a.y + ui::s(8));
      dl->AddRectFilled(a, b, th.surface2, ui::s(4));
      float f = total ? (float)(total - fr) / total : 0;
      if (f > 0) dl->AddRectFilled(a, ImVec2(a.x + w * f, b.y), C64_LIGHT, ui::s(4));
      ImGui::Dummy(ImVec2(w, ui::s(12)));
    }
    int split = 0;
    for (auto& e : disk.entries) if (disk.isFragmented(e)) split++;
    ui::note(std::to_string(total - fr) + " of " + std::to_string(total) + " blocks used, about " + std::to_string((int)std::lround(fr * 254 / 1024.0)) +
             " KB free. Directory: " + std::to_string(disk.entries.size()) + " of " + std::to_string(d64e::MAX_ENTRIES) + " entries.");
    ui::note(split == 0 ? "No file is split across the disk." : split == 1 ? "1 file is split across the disk." : std::to_string(split) + " files are split across the disk.");
    std::vector<S> il;
    for (int i = 1; i <= 20; i++) il.push_back(i == 10 ? "10 (1541 standard)" : std::to_string(i));
    int ii = interleave - 1;
    if (ui::combo("Sector interleave", ii, il, -1)) { interleave = ii + 1; app::store::setNum("interleave", interleave); }
    ui::note("Used for new files and for defragmenting. 10 is what the 1541 uses; fast loaders often prefer a smaller value.");
    if (ui::check("Erase free sectors while defragmenting", eraseFree)) app::store::setFlag("eraseFree", eraseFree);
    if (ui::button("Defragment disk", false, -1)) defragment();

    // ---- entry
    ui::section("Entry");
    if (selected < 0 || selected >= (int)disk.entries.size()) {
      ui::note("Select an entry in the directory to edit it.");
    } else {
      auto& e = disk.entries[selected];
      ImGui::TextUnformatted("Name");
      ImGui::SameLine();
      ImGui::TextDisabled("(%d/16)", utf8Len(nameF.buf));
      if (nameF.draw("##en", w)) {
        int sel = selected;
        liveEdit(&nameF, [&, sel]() { disk.entries[sel].name = d64e::textToPetscii(nameF.buf, 16); disk.saveDirectory(); });
      }
      bool active = ImGui::IsItemActive();
      if (ImGui::IsItemDeactivated()) editing = nullptr;
      if (!active && !nameF.focus) nameF.buf = d64e::petsciiToText(e.name);
      glyphButtons(nameF);

      auto sectors = disk.fileSectors(e);
      int type = e.type & 7;
      float half = (w - ImGui::GetStyle().ItemSpacing.x) / 2;
      ImGui::BeginGroup();
      if (type == 4) {
        ImGui::BeginDisabled();
        int z = 0;
        ui::combo("Type", z, { "REL" }, half);
        ImGui::EndDisabled();
      } else {
        int t = type;
        if (ui::combo("Type", t, { "DEL", "SEQ", "PRG", "USR" }, half)) setTypeBits(t, !!(e.type & 0x40), !!(e.type & 0x80));
      }
      ImGui::EndGroup();
      ImGui::SameLine();
      ImGui::BeginGroup();
      int blocks = e.blocks;
      ImGui::BeginDisabled(!sectors.empty());
      if (ui::integer("Blocks shown", blocks, 0, 65535, e.blocks, half)) {
        int sel = selected;
        change([&]() { disk.entries[sel].blocks = blocks; disk.saveDirectory(); return S(); });
      }
      ImGui::EndDisabled();
      ImGui::EndGroup();
      bool locked = e.type & 0x40, closed = e.type & 0x80;
      if (ui::check("Locked (shown as <)", locked)) setTypeBits(type, locked, closed);
      if (ui::check("Closed (unclosed files show *)", closed)) setTypeBits(type, locked, closed);
      if (!sectors.empty())
        ui::note(std::to_string(sectors.size()) + " blocks on disk, starting at track " + std::to_string(e.track) + ", sector " + std::to_string(e.sector) +
                 (disk.isFragmented(e) ? ". The file is split across the disk." : "."));
      else ui::note("No data on disk (for example a separator line). The number of blocks shown can be set freely.");
      ImGui::BeginDisabled(selected == 0);
      if (ui::button("Move up", false, half)) moveSelected(-1);
      ImGui::EndDisabled();
      ImGui::SameLine();
      ImGui::BeginDisabled(selected == (int)disk.entries.size() - 1);
      if (ui::button("Move down", false, half)) moveSelected(1);
      ImGui::EndDisabled();
      ImGui::BeginDisabled(sectors.empty());
      if (ui::button("Extract file\xE2\x80\xA6", false, half)) extract();
      ImGui::EndDisabled();
      ImGui::SameLine();
      ImGui::PushStyleColor(ImGuiCol_Text, app::col4(th.bad));
      if (ui::button("Delete", false, half)) deleteSelected();
      ImGui::PopStyleColor();
    }
    ui::endSidebar();
  }
  void setTypeBits(int type, bool locked, bool closed) {
    int sel = selected;
    change([&]() {
      auto& e = disk.entries[sel];
      e.type = type | (locked ? 0x40 : 0) | (closed ? 0x80 : 0) | (e.type & 0x38);
      disk.saveDirectory();
      return S();
    });
  }

  // ---------------------------------------------------------------- directory (C64 screen)
  float dirWidth(float cs) const { return 28 * cs + 2 * ui::s(14) + 2 * ui::s(10); }
  void directory(float cs, float height) {
    const auto& f = petscii::font();
    ImGuiIO& io = ImGui::GetIO();
    float border = ui::s(14), pd = ui::s(10);
    float lh = cs + ui::s(4);
    int n = (int)disk.entries.size();
    float contentH = (n + 2 + (n == 0 ? 1 : 0)) * lh + 2 * pd + 2 * border;
    float w = dirWidth(cs);
    if (height <= 0 || height > contentH) height = contentH;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, app::col4(C64_BLUE));
    ImGui::BeginChild("##screen", ImVec2(w, height), ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 wp = ImGui::GetWindowPos(), ws = ImGui::GetWindowSize();
    ImVec2 p0 = ImGui::GetCursorScreenPos();
    float x = p0.x + border + pd, y = p0.y + border + pd;
    // header
    std::vector<int> head = { 0x22 };
    auto nm = ints(disk.name()); head.insert(head.end(), nm.begin(), nm.end());
    head.push_back(0x22); head.push_back(0x20);
    auto id = ints(disk.id()); head.insert(head.end(), id.begin(), id.end());
    head.push_back(0x20);
    auto dos = ints(disk.dosType()); head.insert(head.end(), dos.begin(), dos.end());
    float hx = x + f.text(dl, ImVec2(x, y), ascii("0 "), cs, C64_LIGHT);
    f.text(dl, ImVec2(hx, y), head, cs, C64_LIGHT, 0, true);
    y += lh;
    float rowsTop = y;
    bool released = ImGui::IsMouseReleased(0);
    for (int i = 0; i < n; i++) {
      const auto& e = disk.entries[i];
      ImVec2 ra(x - ui::s(4), y - ui::s(2)), rb(x + 28 * cs + ui::s(4), y - ui::s(2) + lh);
      ImGui::SetCursorScreenPos(ra);
      ImGui::PushID(i);
      ImGui::InvisibleButton("##r", ImVec2(rb.x - ra.x, lh));
      bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActivated();
      ImGui::PopID();
      if (act) { select(i); pressRow = i; dragging = false; }
      bool sel = i == selected;
      if (sel) dl->AddRectFilled(ra, rb, C64_LIGHT);
      else if (hov && !dragging) dl->AddRectFilled(ra, rb, IM_COL32(0x78, 0x69, 0xC4, 70));
      // blocks, "name"rest, type
      std::vector<int> line = ascii(std::to_string(e.blocks)); padTo(line, 5);
      std::vector<int> q = { 0x22 };
      size_t k = 0;
      for (; k < e.name.size() && e.name[k] != 0xA0; k++) q.push_back(e.name[k]);
      q.push_back(0x22);
      for (k = k + 1; k < e.name.size(); k++) q.push_back(e.name[k] == 0xA0 ? 0x20 : e.name[k]);
      padTo(q, 18);
      line.insert(line.end(), q.begin(), q.end());
      line.push_back(e.type & 0x80 ? 0x20 : 0x2A);
      auto t = ascii((e.type & 7) < 5 ? d64e::TYPES[e.type & 7] : "???"); line.insert(line.end(), t.begin(), t.end());
      if (e.type & 0x40) line.push_back(0x3C);
      f.text(dl, ImVec2(x, y), line, cs, sel ? C64_BLUE : C64_LIGHT);
      y += lh;
    }
    if (n == 0) { f.text(dl, ImVec2(x, y), ascii("NO FILES. ADD SOME!"), cs, C64_LIGHT); y += lh; }
    f.text(dl, ImVec2(x, y), ascii(std::to_string(disk.blocksFree()) + " BLOCKS FREE."), cs, C64_LIGHT);
    y += lh;
    ImGui::SetCursorScreenPos(ImVec2(p0.x, y + pd + border));
    ImGui::Dummy(ImVec2(w, 0));
    // dragging to reorder
    if (pressRow >= 0 && ImGui::IsMouseDragging(0, ui::s(5))) dragging = true;
    if (dragging) {
      dropSlot = std::clamp((int)std::floor((io.MousePos.y - rowsTop) / lh + 0.5f), 0, n);
      float ly = rowsTop + dropSlot * lh - ui::s(2);
      dl->AddRectFilled(ImVec2(x - ui::s(4), ly - ui::s(1.5f)), ImVec2(x + 28 * cs + ui::s(4), ly + ui::s(1.5f)), IM_COL32(255, 255, 255, 230));
      ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
      // scroll near the edges
      if (io.MousePos.y < wp.y + ui::s(30)) ImGui::SetScrollY(ImGui::GetScrollY() - ui::s(8));
      if (io.MousePos.y > wp.y + ws.y - ui::s(30)) ImGui::SetScrollY(ImGui::GetScrollY() + ui::s(8));
      app::animate();
    }
    if (released && pressRow >= 0) {
      if (dragging) {
        int from = pressRow, to = dropSlot;
        if (to > from) to--;
        if (to != from && from < n) change([&]() { disk.moveEntry(from, to); selected = to; return S(); });
      }
      pressRow = -1; dragging = false;
    }
    // C64 border, drawn over the scrolled content
    ImVec2 a = wp, b(wp.x + ws.x, wp.y + ws.y);
    dl->PushClipRectFullScreen();
    dl->AddRect(ImVec2(a.x + border * 0.5f, a.y + border * 0.5f), ImVec2(b.x - border * 0.5f, b.y - border * 0.5f), C64_LIGHT, 0, 0, border);
    dl->PopClipRect();
    ImGui::EndChild();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
  }

  // ---------------------------------------------------------------- disk map
  void diskMap(float width) {
    const auto& th = app::theme();
    ImGuiIO& io = ImGui::GetIO();
    auto map = disk.sectorMap();
    std::vector<int> colorIndex(disk.entries.size(), 0);
    int nc = 0;
    for (size_t i = 0; i < disk.entries.size(); i++) if (!disk.fileSectors(disk.entries[i]).empty()) colorIndex[i] = nc++;
    float pd = ui::s(10), gap = ui::s(2);
    float labelH = ImGui::GetTextLineHeight();
    float cell = std::floor(std::clamp((width - 2 * pd - gap * (disk.tracks - 1)) / disk.tracks, ui::s(8), ui::s(22)));
    float gw = disk.tracks * cell + (disk.tracks - 1) * gap, gh = 21 * cell + 20 * gap;
    ImVec2 p0 = ImGui::GetCursorScreenPos();
    float boxW = std::max(width, gw + 2 * pd);
    ImVec2 b(p0.x + boxW, p0.y + labelH + gh + 2 * pd + ui::s(4));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p0, b, IM_COL32(0x1E, 0x1E, 0x1E, 255), ui::s(6));
    ImGui::InvisibleButton("##map", ImVec2(boxW, b.y - p0.y));
    bool clicked = ImGui::IsItemClicked(0), hovered = ImGui::IsItemHovered();
    float gx = p0.x + (boxW - gw) * 0.5f, gy = p0.y + pd + labelH + ui::s(4);
    ImGui::PushFont(nullptr, 11.0f);
    for (int t = 1; t <= disk.tracks; t++) {
      float cx = gx + (t - 1) * (cell + gap);
      if (t == 1 || t % 5 == 0) {
        S l = std::to_string(t);
        ImVec2 ts = ImGui::CalcTextSize(l.c_str());
        dl->AddText(ImVec2(cx + (cell - ts.x) * 0.5f, p0.y + pd), IM_COL32(0x8A, 0x8A, 0x8A, 255), l.c_str());
      }
      for (int s = 0; s < d64e::sectorsPerTrack(t); s++) {
        ImVec2 a(cx, gy + s * (cell + gap)), c(a.x + cell, a.y + cell);
        int owner = map[disk.index(t, s)];
        if (owner == -1) dl->AddRectFilled(a, c, IM_COL32(0x3A, 0x3A, 0x3A, 255), ui::s(1));
        else if (owner == -2) dl->AddRectFilled(a, c, C64_LIGHT, ui::s(1));
        else if (owner == -3) {
          dl->AddRectFilled(a, c, IM_COL32(0x55, 0x55, 0x55, 255), ui::s(1));
          dl->PushClipRect(a, c, true);
          for (float k = -cell; k < cell; k += ui::s(4)) dl->AddLine(ImVec2(a.x + k, c.y), ImVec2(a.x + k + cell, a.y), IM_COL32(0x8A, 0x8A, 0x8A, 255), ui::s(1.5f));
          dl->PopClipRect();
        } else {
          ImU32 col = FILE_COLORS[colorIndex[owner] % 8];
          if (selected >= 0 && owner != selected) col = (col & 0x00FFFFFF) | (77u << 24);
          dl->AddRectFilled(a, c, col, ui::s(1));
          if (owner == selected) dl->AddRect(ImVec2(a.x - 1, a.y - 1), ImVec2(c.x + 1, c.y + 1), IM_COL32_WHITE, ui::s(1));
        }
        if (hovered && io.MousePos.x >= a.x && io.MousePos.x < c.x + gap && io.MousePos.y >= a.y && io.MousePos.y < c.y + gap) {
          hoverText = "Track " + std::to_string(t) + ", sector " + std::to_string(s) + ": ";
          if (owner == -1) hoverText += "free";
          else if (owner == -2) hoverText += "BAM / directory";
          else if (owner == -3) hoverText += "used, not part of a file";
          else hoverText += LQ + d64e::petsciiToText(disk.entries[owner].name) + RQ;
          if (owner >= 0) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
          if (clicked && owner >= 0) select(owner);
        }
      }
    }
    ImGui::PopFont();
    // legend
    ImGui::Spacing();
    float sw = ImGui::GetTextLineHeight() * 0.8f;
    auto item = [&](int kind, const char* text) {
      ImVec2 a = ImGui::GetCursorScreenPos();
      a.y += (ImGui::GetTextLineHeight() - sw) * 0.5f;
      ImVec2 c(a.x + sw, a.y + sw);
      if (kind == 0) dl->AddRectFilled(a, c, IM_COL32(0x3A, 0x3A, 0x3A, 255), 1);
      else if (kind == 1) dl->AddRectFilled(a, c, C64_LIGHT, 1);
      else if (kind == 2) { dl->AddRectFilled(a, c, IM_COL32(0x55, 0x55, 0x55, 255), 1); dl->AddLine(ImVec2(a.x, c.y), ImVec2(c.x, a.y), IM_COL32(0x8A, 0x8A, 0x8A, 255), 1.5f); }
      else for (int k = 0; k < 3; k++) dl->AddRectFilled(ImVec2(a.x + sw * k / 3, a.y), ImVec2(a.x + sw * (k + 1) / 3, c.y), FILE_COLORS[k]);
      ImGui::Dummy(ImVec2(sw + ui::s(4), sw));
      ImGui::SameLine(0, 0);
      ImGui::TextUnformatted(text);
      ImGui::SameLine(0, ui::s(18));
    };
    item(0, "Free"); item(1, "BAM and directory"); item(2, "Used, not part of a file"); item(3, "Files (one color each)");
    ImGui::NewLine();
    (void)th;
  }

  // ---------------------------------------------------------------- frame
  void handleDrops() {
    if (dropped.empty()) return;
    std::vector<S> files = std::move(dropped);
    dropped.clear();
    auto isD64 = [](const S& p) { return app::extLower(p) == "d64"; };
    if (files.size() == 1 && isD64(files[0])) { S p = files[0]; discardThen([this, p]() { openD64(p); }); return; }
    std::vector<S> rest;
    bool d64 = false;
    for (auto& f : files) { if (isD64(f)) d64 = true; else rest.push_back(f); }
    if (d64) app::toast("Disk images are opened one at a time; drop a single .d64 file to open it.", true);
    if (!rest.empty()) addFiles(rest, selected >= 0 ? selected + 1 : -1);
  }
  void testArgs() {
    static bool done = false;
    if (done) return;
    done = true;
    if (!argAdd.empty()) addFiles(argAdd, -1);
    if (argDefrag) defragment();
    if (argSelect >= 0 && argSelect < (int)disk.entries.size()) select(argSelect);
    if (argNew) newDisk();
  }
  void frame() override {
    ImGuiIO& io = ImGui::GetIO();
    handleDrops();
    testArgs();
    bool typing = io.WantTextInput;
    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_O, false)) openDialog();
    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_N, false)) newDisk();
    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_I, false)) addDialog();
    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_S, false)) { if (io.KeyShift) saveAs(); else save(); }
    if (!typing) {
      if (io.KeyCtrl && !io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_Z)) undo();
      if (io.KeyCtrl && (ImGui::IsKeyPressed(ImGuiKey_Y) || (io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_Z)))) redo();
      if (!io.KeyCtrl && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId)) {
        int n = (int)disk.entries.size();
        if (ImGui::IsKeyPressed(ImGuiKey_UpArrow)) { if (io.KeyAlt) moveSelected(-1); else if (n) select(selected <= 0 ? 0 : selected - 1); }
        if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) { if (io.KeyAlt) moveSelected(1); else if (n) select(std::min(n - 1, selected + 1)); }
        if (ImGui::IsKeyPressed(ImGuiKey_Delete, false)) deleteSelected();
      }
    }
    hoverText.clear();
    sidebar();
    ui::beginView();
    ui::beginToolbar();
    if (ui::button("Add files\xE2\x80\xA6", true)) addDialog();
    ImGui::SameLine();
    if (ui::button("Add separator")) addSeparator();
    ImGui::SameLine(0, ui::s(16));
    ImGui::BeginDisabled(undoList.empty());
    if (ui::button("Undo")) undo();
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(redoList.empty());
    if (ui::button("Redo")) redo();
    ImGui::EndDisabled();
    ui::toolbarHint("Drop program files on the window to add them  \xC2\xB7  drag entries to reorder");
    ui::endToolbar();

    ImVec2 avail = ImGui::GetContentRegionAvail();
    float pad = ui::s(16);
    float cs = std::max(8.0f, std::floor(ui::s(16) / 8) * 8);
    if (dirWidth(cs) > avail.x - 2 * pad) cs = std::max(6.0f, std::floor((avail.x - 2 * pad - 2 * ui::s(24)) / 28));
    float dw = dirWidth(cs);
    bool wide = avail.x >= dw + ui::s(420) + 3 * pad;
    ImGui::BeginChild("##body", avail, ImGuiChildFlags_None, wide ? ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse : 0);
    ImGui::SetCursorPos(ImVec2(pad, pad * 0.75f));
    if (wide) {
      float h = ImGui::GetContentRegionAvail().y - pad;
      ImGui::BeginGroup();
      ui::subheading("Directory");
      directory(cs, h - ImGui::GetTextLineHeightWithSpacing());
      ImGui::EndGroup();
      ImGui::SameLine(0, pad);
      ImGui::BeginGroup();
      ui::subheading("Disk map");
      float mw = ImGui::GetContentRegionAvail().x - pad;
      diskMap(std::min(mw, ui::s(820)));
      ImGui::Spacing();
      ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + std::min(mw, ui::s(820)));
      ImGui::TextDisabled("One column per track, one cell per sector. Click a cell to select its file.");
      ImGui::PopTextWrapPos();
      ImGui::EndGroup();
    } else {
      ImGui::BeginGroup();
      ui::subheading("Directory");
      directory(cs, 0);
      ImGui::Spacing(); ImGui::Spacing();
      ui::subheading("Disk map");
      diskMap(std::min(avail.x - 2 * pad, ui::s(820)));
      ImGui::TextDisabled("One column per track, one cell per sector. Click a cell to select its file.");
      ImGui::Dummy(ImVec2(0, pad));
      ImGui::EndGroup();
    }
    ImGui::EndChild();
    ui::endView();
    newDialog();
  }
  void status() override {
    if (!hoverText.empty()) { ImGui::TextUnformatted(hoverText.c_str()); return; }
    S s = std::to_string(disk.entries.size()) + (disk.entries.size() == 1 ? " entry" : " entries") + "  \xC2\xB7  " + std::to_string(disk.blocksFree()) + " blocks free";
    if (selected >= 0 && selected < (int)disk.entries.size()) s += "  \xC2\xB7  selected: " + LQ + d64e::petsciiToText(disk.entries[selected].name) + RQ;
    ImGui::TextUnformatted(s.c_str());
  }
  void help() override {
    ui::rich("<b>C64 Disk Editor</b> adds and removes files on a Commodore 64 disk image (.d64), arranges the directory, adds separator lines "
             "and saves the result.<br><br>"
             "Files are placed the way the 1541 does it: next to the directory track 18, sector by sector with an interleave (10 is the 1541 standard; "
             "fast loaders often prefer a smaller value). <b>Defragment disk</b> rewrites all files in directory order so that every file lies on "
             "consecutive tracks next to the directory. REL files and used sectors outside of files (for example loader data) stay where they are.<br><br>"
             "<b>Adding files:</b> drop them on the window or use <b>Add files</b>. .prg, .seq and .usr files keep their type; PC64 files "
             "(.p00, .s00, .u00) bring their C64 name. New files are inserted after the selected entry.<br><br>"
             "<b>Directory:</b> click an entry to edit it in the Entry panel, drag it to reorder (or Alt+Up/Down), Del deletes it. "
             "The name field takes only characters that exist on the C64; the buttons below it insert C64 graphics characters, "
             "for separator lines and directory art.<br><br>"
             "<b>Disk map:</b> one column per track, one cell per sector, one color per file. Click a cell to select its file.<br><br>"
             "Every change can be undone (Ctrl+Z, Ctrl+Y). Images with 35, 40 and 42 tracks are supported; error info is not kept when you save.");
  }
};

}  // namespace

int main(int argc, char** argv) {
  static app::Config cfg;
  cfg.id = "d64-editor"; cfg.exe = "d64editor"; cfg.title = "C64 Disk Editor"; cfg.bin = "D64Editor"; cfg.version = PT_VERSION;
  cfg.suite = "C64-Tools";
  cfg.about = "Adds and removes files on Commodore 64 disk images, arranges the directory and adds separator lines.";
  static Editor tool;
  return app::run(cfg, tool, argc, argv);
}
