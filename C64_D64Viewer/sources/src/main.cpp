// C64 Disk Viewer: a D64 disk image as a picture of the floppy, every ring a track, every segment a sector,
// every stripe a bit.
#include "app.h"
#include "ui.h"
#include "num.h"
#include "petscii.h"
#include "d64view.h"
#include "imgui_stdlib.h"
#include <thread>
#include <atomic>
#include <mutex>
#include <algorithm>
#include <memory>

namespace {

using S = std::string;

S thousands(long v) {
  S s = std::to_string(v), o;
  int n = 0;
  for (int i = (int)s.size() - 1; i >= 0; i--) { o.insert(o.begin(), s[i]); if (++n % 3 == 0 && i > 0 && s[i - 1] != '-') o.insert(o.begin(), ','); }
  return o;
}
std::vector<int> pad(std::vector<int> v, size_t n, int c = 0x20) { while (v.size() < n) v.push_back(c); return v; }
std::vector<int> bytesOf(const d64v::Bytes& b) { return std::vector<int>(b.begin(), b.end()); }
std::vector<int> ascii(const S& s) { return petscii::fromAscii(s); }
std::vector<int> cat(std::vector<int> a, const std::vector<int>& b) { a.insert(a.end(), b.begin(), b.end()); return a; }

const int SIZES[3] = { 1024, 2048, 4096 };
const char* CATEGORY_TEXT[5] = { "file data", "BAM / directory", "free", "read error", "not covered by BAM" };

struct Viewer : app::Tool {
  std::shared_ptr<d64v::Disk> disk;
  S fileName, path, error, label; long fileSize = 0;
  int highlight = -1, sizeIdx = 1; bool transparent = false, showDiskName = true;
  // picture
  app::Texture tex; int texFor = 0;              // size the texture shows
  std::vector<uint32_t> pixels; int pixSize = 0; // the full picture (for saving)
  std::mutex mx; bool fresh = false; std::vector<uint32_t> nextPx; int nextSize = 0;
  std::atomic<int> job{ 0 }; std::atomic<int> busy{ 0 };
  double labelChanged = -1;
  ui::PanZoom pz;
  S hoverText;
  S shotSave; int pendingHighlight = -1;

  void init() override {
    sizeIdx = (int)app::store::getNum("size", 1);
    transparent = app::store::flag("transparent", false);
    showDiskName = app::store::flag("diskname", true);
  }
  bool arg(const S& a, const S& v) override {
    if (a == "--highlight") { pendingHighlight = atoi(v.c_str()); return true; }
    if (a == "--size") { for (int i = 0; i < 3; i++) if (atoi(v.c_str()) == SIZES[i]) sizeIdx = i; return true; }
    if (a == "--transparent") { transparent = v != "0"; return true; }
    if (a == "--save") { shotSave = v; return true; }
    return false;
  }
  void drop(const S& p) override { open(p); }

  void open(const S& p) {
    std::vector<uint8_t> data;
    if (!app::readFile(p, data)) { error = "\xE2\x80\x9C" + app::baseName(p) + "\xE2\x80\x9D could not be read. Check that the file is still there and try again."; return; }
    auto d = std::make_shared<d64v::Disk>();
    if (!d64v::parse(data, *d)) {
      S sizes;
      for (int i = 0; i < 6; i++) sizes += (i ? ", " : "") + thousands(d64v::FORMATS[i][0]);
      error = "\xE2\x80\x9C" + app::baseName(p) + "\xE2\x80\x9D is not a D64 disk image. It has " + thousands((long)data.size()) +
              " bytes; a D64 image has one of these sizes: " + sizes + " bytes. Choose a different file.";
      return;
    }
    error.clear();
    disk = d; path = p; fileName = app::baseName(p); fileSize = (long)data.size(); highlight = -1;
    label = fileName; for (auto& c : label) c = (char)tolower((unsigned char)c);
    if (pendingHighlight >= 0 && pendingHighlight < (int)d->files.size()) { highlight = pendingHighlight; pendingHighlight = -1; }
    pz.fitPending = true;
    redraw();
  }
  void openDialog() {
    app::openFile({ { "D64 disk images", "d64" }, { "All files", "*" } }, [this](std::vector<S> p) { if (!p.empty()) open(p[0]); }, false, "d64");
  }

  void redraw() {
    if (!disk) return;
    int j = ++job;
    busy++;
    d64v::Options o;
    o.size = SIZES[sizeIdx]; o.transparent = transparent; o.label = label; o.diskName = showDiskName;
    auto d = disk;
    std::set<int> hl;
    if (highlight >= 0 && highlight < (int)d->files.size()) hl.insert(d->files[highlight].sectors.begin(), d->files[highlight].sectors.end());
    S font = app::dataPath("fonts/Chivo-Regular.ttf");
    std::thread([this, j, o, d, hl, font]() mutable {
      if (!hl.empty()) o.highlight = &hl;
      std::vector<uint32_t> px;
      d64v::render(*d, o, font, px);
      app::runOnMain([this, j, px = std::move(px), sz = o.size]() mutable {
        busy--;
        if (j != job) return;
        pixels = std::move(px); pixSize = sz;
        // the screen gets at most 2048 pixels (averaged down from bigger pictures)
        if (sz > 2048) {
          int f = sz / 2048, w = sz / f;
          std::vector<uint32_t> small((size_t)w * w);
          for (int y = 0; y < w; y++)
            for (int x = 0; x < w; x++) {
              uint32_t a[4] = { 0, 0, 0, 0 };
              for (int dy = 0; dy < f; dy++)
                for (int dx = 0; dx < f; dx++) {
                  uint32_t p = pixels[(size_t)(y * f + dy) * sz + x * f + dx];
                  for (int k = 0; k < 4; k++) a[k] += (p >> (8 * k)) & 0xFF;
                }
              uint32_t q = 0;
              for (int k = 0; k < 4; k++) q |= (a[k] / (f * f)) << (8 * k);
              small[(size_t)y * w + x] = q;
            }
          tex.update(small.data(), w, w, w * 4);
        } else tex.update(pixels.data(), sz, sz, sz * 4);
        texFor = sz;
        if (!shotSave.empty()) { savePng(shotSave); shotSave.clear(); }
        app::wake();
      });
    }).detach();
    app::wake();
  }

  void savePng(const S& p) {
    if (pixels.empty()) return;
    bool ok = app::savePng(p, pixels.data(), pixSize, pixSize, pixSize * 4);
    if (ok) app::toast("Saved " + app::baseName(p) + "."); else app::toast("The picture could not be saved.", true);
  }
  void saveDialog() {
    if (pixels.empty()) return;
    S base = fileName;
    if (base.size() > 4 && (base.substr(base.size() - 4) == ".d64" || base.substr(base.size() - 4) == ".D64")) base.resize(base.size() - 4);
    if (base.empty()) base = "disk";
    app::saveFile({ { "PNG picture", "png" } }, base + ".png", [this](S p) { if (!p.empty()) { if (app::extLower(p) != "png") p += ".png"; savePng(p); } }, "png");
  }

  void menuFile() override {
    if (ImGui::MenuItem("Open disk image\xE2\x80\xA6", "Ctrl+O")) openDialog();
    if (ImGui::MenuItem("Save picture\xE2\x80\xA6", "Ctrl+S", false, !pixels.empty() && busy == 0)) saveDialog();
    ImGui::Separator();
  }

  // ---------------------------------------------------------------- sidebar
  void directory() {
    const auto& f = petscii::font();
    const auto& th = app::theme();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 p0 = ImGui::GetCursorScreenPos();
    float w = ImGui::GetContentRegionAvail().x;
    float cs = std::min(ui::s(12), std::floor((w - ui::s(20)) / 28));   // C64 character size: 28 columns fit
    int lines = (int)disk->files.size() + 2 + (disk->files.empty() ? 1 : 0);
    float lh = cs + ui::s(5), pd = ui::s(10);
    float h = lines * lh + 2 * pd;
    ImU32 bg = IM_COL32(0x40, 0x31, 0x8D, 255), fg = IM_COL32(0x88, 0x7E, 0xCB, 255);   // C64 blue screen
    dl->AddRectFilled(p0, ImVec2(p0.x + w, p0.y + h), bg, ui::s(4));
    float y = p0.y + pd, x = p0.x + pd;
    // header: 0 "NAME            " ID DOS (reversed)
    std::vector<int> head = cat(cat(cat({ 0x22 }, pad(bytesOf(disk->rawName), 16)), { 0x22, 0x20 }), pad(bytesOf(disk->rawId), 2));
    head = cat(cat(head, { 0x20 }), pad(bytesOf(disk->rawDos), 2));
    float hx = x + f.text(dl, ImVec2(x, y), ascii("0 "), cs, fg);
    f.text(dl, ImVec2(hx, y), head, cs, fg, 0, true);
    y += lh;
    for (size_t i = 0; i < disk->files.size(); i++) {
      const auto& fl = disk->files[i];
      ImGui::SetCursorScreenPos(ImVec2(p0.x + ui::s(4), y - ui::s(2)));
      ImGui::PushID((int)i);
      bool click = ImGui::InvisibleButton("##f", ImVec2(w - ui::s(8), lh));
      bool hov = ImGui::IsItemHovered();
      ImGui::PopID();
      if (hov) ImGui::SetTooltip("%d sectors on disk", (int)fl.sectors.size());
      if ((int)i == highlight) dl->AddRectFilled(ImVec2(p0.x + ui::s(4), y - ui::s(2)), ImVec2(p0.x + w - ui::s(4), y - ui::s(2) + lh), fg, ui::s(3));
      else if (hov) dl->AddRectFilled(ImVec2(p0.x + ui::s(4), y - ui::s(2)), ImVec2(p0.x + w - ui::s(4), y - ui::s(2) + lh), IM_COL32(0x88, 0x7E, 0xCB, 60), ui::s(3));
      std::vector<int> line = pad(ascii(std::to_string(fl.blocks)), 5);
      line = cat(line, pad(cat(cat({ 0x22 }, bytesOf(fl.rawName)), { 0x22 }), 18));
      line.push_back(fl.closed ? 0x20 : 0x2A);
      line = cat(line, ascii(fl.type));
      if (fl.locked) line.push_back(0x3C);
      f.text(dl, ImVec2(x, y), line, cs, (int)i == highlight ? bg : fg);
      if (click) setHighlight(highlight == (int)i ? -1 : (int)i);
      y += lh;
    }
    if (disk->files.empty()) { f.text(dl, ImVec2(x, y), ascii("(NO FILES)"), cs, fg); y += lh; }
    f.text(dl, ImVec2(x, y), ascii(std::to_string(disk->blocksFree) + " BLOCKS FREE."), cs, fg);
    ImGui::SetCursorScreenPos(ImVec2(p0.x, p0.y + h + ui::s(6)));
    ImGui::Dummy(ImVec2(w, 0));
    (void)th;
  }
  void setHighlight(int i) { highlight = i; redraw(); }

  void sidebar() {
    ui::beginSidebar(330);
    ui::section("Disk image", true);
    if (ui::button("Open D64 image\xE2\x80\xA6", !disk, -1)) openDialog();
    if (disk) ui::note(fileName);
    ui::section("Picture");
    ImGui::BeginDisabled(!disk);
    std::vector<S> sz = { "1024 \xC3\x97 1024 px", "2048 \xC3\x97 2048 px", "4096 \xC3\x97 4096 px" };
    if (ui::combo("Size", sizeIdx, sz, -1)) { app::store::setNum("size", sizeIdx); redraw(); }
    ui::label("Background");
    int bg = transparent ? 1 : 0;
    if (ui::segmented("bg", bg, { "Black", "Transparent" }, ImGui::GetContentRegionAvail().x)) { transparent = bg == 1; app::store::setFlag("transparent", transparent); redraw(); }
    if (ui::field("Label text", label, nullptr, -1)) { if (label.size() > 40) label.resize(40); labelChanged = app::now(); app::wakeAfter(0.45); }
    if (ui::check("Disk name and ID on the label", showDiskName)) { app::store::setFlag("diskname", showDiskName); redraw(); }
    if (ui::button("Save PNG\xE2\x80\xA6", true, -1)) saveDialog();
    ImGui::EndDisabled();
    if (disk) {
      ui::section("Legend");
      int counts[5] = {};
      for (uint8_t c : disk->category) counts[c]++;
      for (int i = 0; i < 5; i++) {
        if (i >= 3 && !counts[i]) continue;
        const auto& p = d64v::PALETTE[i];
        ImVec2 q = ImGui::GetCursorScreenPos();
        float s = ImGui::GetTextLineHeight();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        for (int k = 0; k < 4; k++) {
          const uint8_t* c = k % 2 ? p.off : p.on;
          dl->AddRectFilled(ImVec2(q.x + k * s * 0.35f, q.y + 2), ImVec2(q.x + (k + 1) * s * 0.35f, q.y + s - 2), IM_COL32(c[0], c[1], c[2], 255));
        }
        ImGui::Dummy(ImVec2(s * 1.4f + ui::s(6), s));
        ImGui::SameLine();
        ImGui::TextUnformatted(p.label);
        S n = std::to_string(counts[i]) + " sectors";
        ImGui::SameLine(ImGui::GetContentRegionMax().x - ImGui::CalcTextSize(n.c_str()).x);
        ImGui::TextDisabled("%s", n.c_str());
      }
      ui::section("Directory");
      ui::note("Click a file to highlight its sectors. The saved picture shows the highlight too.");
      directory();
      if (highlight >= 0 && ui::button("Show all files", false, -1)) setHighlight(-1);
      ui::section("Disk");
      std::vector<std::pair<S, S>> rows = {
        { "File size", thousands(fileSize) + " bytes" },
        { "Tracks", std::to_string(disk->tracks) + " (" + std::to_string(disk->totalSectors) + " sectors)" },
        { "Error info", disk->hasErrorInfo ? (disk->errorCount ? std::to_string(disk->errorCount) + " bad sectors" : S("included, no errors")) : S("not included") },
        { "Disk name", disk->name.empty() ? S("(empty)") : disk->name },
        { "ID / DOS", disk->id + " / " + disk->dosType },
        { "Files", std::to_string(disk->files.size()) },
        { "Blocks free", std::to_string(disk->blocksFree) } };
      if (disk->tracks > 35) rows.insert(rows.begin() + 2, { "Extra tracks", disk->bamExtension.empty() ? S("no BAM found") : disk->bamExtension + " BAM" });
      if (ImGui::BeginTable("facts", 2, ImGuiTableFlags_SizingStretchProp)) {
        for (auto& r : rows) {
          ImGui::TableNextRow(); ImGui::TableNextColumn(); ImGui::TextDisabled("%s", r.first.c_str());
          ImGui::TableNextColumn(); ImGui::TextUnformatted(r.second.c_str());
        }
        ImGui::EndTable();
      }
    }
    ui::endSidebar();
  }

  // ---------------------------------------------------------------- view
  void frame() override {
    ImGuiIO& io = ImGui::GetIO();
    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_O, false)) openDialog();
    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_S, false)) saveDialog();
    if (labelChanged > 0 && app::now() - labelChanged > 0.4) { labelChanged = -1; redraw(); }
    sidebar();
    ui::beginView();
    if (!disk) {
      if (!error.empty()) { ImGui::Dummy(ImVec2(0, ui::s(20))); ImGui::Indent(ui::s(24)); ui::rich("<bad>" + error + "</bad>"); ImGui::Unindent(ui::s(24)); }
      bool c = false;
      ui::emptyState("Open a D64 disk image", "Drop a .d64 file on this window or choose one. The disk appears as a picture of the floppy: "
                     "every ring is a track, every segment a sector, every stripe a bit.", "Open D64 image\xE2\x80\xA6", &c);
      if (c) openDialog();
      ui::endView();
      return;
    }
    ui::beginToolbar();
    if (ui::button("Fit")) pz.fit();
    ImGui::SameLine();
    if (busy > 0) { ui::spinner(ui::s(8)); ImGui::SameLine(); ImGui::TextDisabled("Drawing the disk\xE2\x80\xA6"); }
    ui::toolbarHint("Wheel: zoom  \xC2\xB7  drag: move  \xC2\xB7  double click: fit");
    ui::endToolbar();
    if (!error.empty()) { ImGui::Indent(ui::s(12)); ui::rich("<bad>" + error + "</bad>"); ImGui::Unindent(ui::s(12)); }
    pz.margin = 20;
    float side = 1000;     // content units
    pz.update("##disk", ImVec2(side, side));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->PushClipRect(pz.origin, ImVec2(pz.origin.x + pz.size.x, pz.origin.y + pz.size.y), true);
    ImVec2 a = pz.toScreen(ImVec2(0, 0)), b = pz.toScreen(ImVec2(side, side));
    if (transparent) {   // checkerboard behind a transparent picture
      float cs = ui::s(10);
      for (float y = a.y; y < b.y; y += cs)
        for (float x = a.x; x < b.x; x += cs) {
          bool dark = ((int)((x - a.x) / cs) + (int)((y - a.y) / cs)) & 1;
          dl->AddRectFilled(ImVec2(x, y), ImVec2(std::min(x + cs, b.x), std::min(y + cs, b.y)), dark ? IM_COL32(200, 200, 200, 255) : IM_COL32(236, 236, 236, 255));
        }
    }
    if (tex.tex) app::addImage(dl, tex, a, b);
    dl->PopClipRect();
    hoverText.clear();
    if (pz.hovered && texFor) {
      ImVec2 c = pz.toContent(io.MousePos);
      int tr, se;
      if (d64v::hitTest(*disk, texFor, c.x / side * texFor, c.y / side * texFor, tr, se)) {
        int i = disk->sectorIndex(tr, se), owner = disk->owner[i];
        hoverText = "Track " + std::to_string(tr) + ", sector " + std::to_string(se) + ": ";
        if (disk->category[i] == 3) hoverText += "read error";
        else if (owner >= 0) hoverText += "\xE2\x80\x9C" + disk->files[owner].name + "\xE2\x80\x9D (" + disk->files[owner].type + ")";
        else hoverText += CATEGORY_TEXT[disk->category[i]];
      }
    }
    ui::endView();
  }
  void status() override {
    if (!hoverText.empty()) ImGui::TextUnformatted(hoverText.c_str());
    else if (disk) ImGui::TextUnformatted("Point at the disk to see track, sector and file.");
    else ImGui::TextUnformatted("No disk image open");
  }
  void help() override {
    ui::rich("<b>C64 Disk Viewer</b> turns a Commodore 64 disk image (.d64) into a picture of the floppy: every ring is a track "
             "(track 1 outside), every segment a sector and every stripe a bit, the most significant bit outside.<br><br>"
             "Green sectors hold file data, blue ones the BAM and the directory, grey ones are free (with whatever data was left there). "
             "Red sectors have a read error in the error info of the image; yellow ones lie on extra tracks that no BAM covers.<br><br>"
             "Click a file in the directory to highlight its sectors; the saved picture shows the highlight too. "
             "Images with 35, 40 and 42 tracks are supported, with or without error info, and the SpeedDOS and DolphinDOS BAM of 40-track disks.");
  }
};

}  // namespace

int main(int argc, char** argv) {
  static app::Config cfg;
  cfg.id = "d64-viewer"; cfg.exe = "d64viewer"; cfg.title = "C64 Disk Viewer"; cfg.bin = "D64Viewer"; cfg.version = PT_VERSION;
  cfg.suite = "C64-Tools";
  cfg.about = "Turns a Commodore 64 disk image into a picture of the floppy disk, showing every track, sector and bit.";
  static Viewer tool;
  return app::run(cfg, tool, argc, argv);
}
