// C64 Packer: makes C64 programs smaller. The packed program starts with RUN like before, unpacks itself and
// starts the original. Exomizer packs smallest, TSCrunch unpacks fastest. Programs can also go on a tape image
// with a fast loader.
#include "app.h"
#include "ui.h"
#include "packlib.h"
#include "imgui_stdlib.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <memory>
#include <thread>
#include <cstdio>
#include <cstdlib>

namespace {

using S = std::string;
using pack::Bytes;
const char* FORMATS[2] = { "exomizer", "tscrunch" };
const S LQ = "\xE2\x80\x9C", RQ = "\xE2\x80\x9D";

S thousands(long long v) {
  S s = std::to_string(v < 0 ? -v : v), o;
  int n = 0;
  for (int i = (int)s.size() - 1; i >= 0; i--) { o.insert(o.begin(), s[i]); if (++n % 3 == 0 && i > 0) o.insert(o.begin(), ','); }
  return v < 0 ? "-" + o : o;
}
S hexs(int v) { char b[8]; snprintf(b, sizeof b, "%X", v & 0xFFFF); return b; }

struct Result { bool ok = false; S error; pack::Sfx sfx{}; double seconds = 0; };

struct Packer : app::Tool {
  S name, path;
  Bytes prg;
  std::unique_ptr<pack::Info> info;
  S loadError;
  // start
  bool run = false; S addr;
  bool blank = false;
  // packing (worker)
  pack::Packed packed[2];
  bool havePacked[2] = { false, false };
  Result results[2];
  int fmt = 0;                       // 0 exomizer, 1 tscrunch
  std::atomic<int> gen{ 0 };
  int pending = 0;
  // tape
  S tapName; int tapWhat = 0;        // 0 packed, 1 not packed
  S tapInfo; bool tapOk = false; pack::Tape tape;
  S rawMsg;
  int argFmt = -1;

  void init() override { blank = app::store::flag("blank", false); }
  bool arg(const S& a, const S& v) override {
    if (a == "--format") { argFmt = v == "tscrunch" ? 1 : 0; return true; }
    return false;
  }
  void drop(const S& p) override { open(p); }

  // ---------------------------------------------------------------- program
  void open(const S& p) {
    Bytes b;
    S fn = app::baseName(p);
    if (!app::readFile(p, b)) { loadError = LQ + fn + RQ + " could not be read."; return; }
    // PC64 (.p00): a 26 byte header in front
    if (b.size() > 28 && memcmp(b.data(), "C64File", 7) == 0) b.erase(b.begin(), b.begin() + 26);
    try {
      auto i = std::make_unique<pack::Info>(pack::analyse(b, fn));
      info = std::move(i);
    } catch (const std::exception& e) { loadError = LQ + fn + RQ + ": " + e.what(); return; }
    loadError.clear();
    name = fn; path = p; prg = b;
    // how to start: the SYS address, RUN for BASIC, else the load address
    if (info->sys >= 0) { run = false; addr = hexs(info->sys); }
    else if (info->basic) { run = true; addr = hexs(info->load); }
    else { run = false; addr = hexs(info->load); }
    tapName.clear();
    S base = fn.substr(0, fn.find_last_of('.') == S::npos ? fn.size() : fn.find_last_of('.'));
    for (char c : base) { char u = (char)toupper((unsigned char)c); if (u >= 0x20 && u <= 0x5F && tapName.size() < 16) tapName += u; }
    packAll();
  }
  void openDialog() {
    app::openFile({ { "C64 programs", "prg;p00;bin;64c" }, { "All files", "*" } }, [this](std::vector<S> p) { if (!p.empty()) open(p[0]); }, false, "prg");
  }
  int startAddr() const {
    char* e = nullptr;
    long v = strtol(addr.c_str(), &e, 16);
    return addr.empty() || (e && *e) ? info->load : (int)(v & 0xFFFF);
  }
  S startHint() const {
    if (!info) return "";
    int s = startAddr();
    if (run && info->load != 0x0801) return "RUN starts a BASIC program at $0801; this program loads at " + pack::hex(info->load) + ".";
    if (!run && (s < info->load || s >= info->end)) return "The address is outside the program.";
    if (info->sys >= 0 && !run && s == info->sys) return "The SYS address of the BASIC line.";
    return "";
  }

  // ---------------------------------------------------------------- packing in a worker thread
  void packAll() {
    int g = ++gen;
    for (int f = 0; f < 2; f++) { havePacked[f] = false; results[f] = Result(); }
    pending = 2;
    auto in = std::make_shared<pack::Info>(*info);
    // TSCrunch first: it is quick
    std::thread([this, g, in]() {
      for (int f : { 1, 0 }) {
        if (g != gen) return;
        auto p = std::make_shared<pack::Packed>(pack::packOnly(*in, FORMATS[f]));
        app::runOnMain([this, g, f, p]() {
          if (g != gen) return;
          packed[f] = *p; havePacked[f] = true; pending--;
          build(f);
          if (!pending) finish();
        });
        app::wake();
      }
    }).detach();
  }
  void rebuild() {
    if (!info) return;
    for (int f = 0; f < 2; f++) if (havePacked[f]) build(f);
    finish();
  }
  void build(int f) {
    Result r;
    if (!packed[f].error.empty()) r.error = packed[f].error;
    else {
      try {
        pack::SfxOptions o;
        o.format = FORMATS[f]; o.run = run; o.start = startAddr(); o.blank = blank;
        r.sfx = pack::sfx(*info, o, packed[f]);
        r.seconds = pack::measure(r.sfx, *info);
        r.ok = true;
      } catch (const std::exception& e) { r.error = e.what(); }
    }
    results[f] = r;
  }
  void finish() {
    if (argFmt >= 0) { fmt = argFmt; argFmt = -1; }
    if (!results[fmt].ok) fmt = results[0].ok ? 0 : results[1].ok ? 1 : fmt;
    updateTap();
  }
  void updateTap() {
    tapOk = false;
    if (!info) return;
    try {
      Bytes src; bool r; int s;
      if (tapWhat == 0) {
        if (!results[fmt].ok) throw pack::Error("The program could not be packed.");
        // the packed program is a BASIC program with SYS 2061: the loader starts it with RUN
        src = results[fmt].sfx.prg; r = true; s = 0x080D;
      } else { src = prg; r = run; s = startAddr(); }
      tape = pack::buildTap(src, tapName, r, s);
      // the KERNAL loader: every byte 20 pulses of about 470 cycles on average, twice
      double rom = 12 + (src.size() * 2.0 * 20 * 480 + 2 * 9 * 20 * 480) / 985248;
      tapInfo = "Loading takes about " + std::to_string((int)std::lround(tape.seconds)) + " s (with the normal loader about " + std::to_string((int)std::lround(rom / 60)) + " min).";
      tapOk = true;
    } catch (const std::exception& e) { tapInfo = e.what(); }
  }

  S base() const {
    S n = name.substr(0, name.find_last_of('.') == S::npos ? name.size() : name.find_last_of('.')), o;
    for (char c : n) { if (isalnum((unsigned char)c) || c == '-' || c == '_') o += c; else if (c == ' ' && !o.empty() && o.back() != '-') o += '-'; }
    return o.empty() ? S("program") : o;
  }
  void saveBytes(const Bytes& data, const S& file, const char* filterName, const char* ext) {
    app::saveFile({ { filterName, ext }, { "All files", "*" } }, file, [data, ext](S p) {
      if (p.empty()) return;
      if (app::writeFile(p, data.data(), data.size())) app::toast("Saved " + app::baseName(p) + " (" + thousands((long long)data.size()) + " bytes).");
      else app::toast(app::baseName(p) + " could not be saved.", true);
    }, ext);
  }
  void savePrg() { if (results[fmt].ok) saveBytes(results[fmt].sfx.prg, base() + "-packed.prg", "C64 program", "prg"); }
  void saveTap() { if (tapOk) saveBytes(tape.tap, base() + ".tap", "TAP file", "tap"); }
  void saveRaw(const char* kind, const S& suffix) {
    try { saveBytes(pack::raw(*info, kind), base() + suffix, "Packed data", suffix.substr(suffix.find_last_of('.') + 1).c_str()); rawMsg.clear(); }
    catch (const std::exception& e) { rawMsg = e.what(); }
  }

  void menuFile() override {
    if (ImGui::MenuItem("Open program\xE2\x80\xA6", "Ctrl+O")) openDialog();
    if (ImGui::MenuItem("Save packed program\xE2\x80\xA6", "Ctrl+S", false, info && results[fmt].ok)) savePrg();
    if (ImGui::MenuItem("Save tape image\xE2\x80\xA6", nullptr, false, tapOk)) saveTap();
    ImGui::Separator();
  }

  // ---------------------------------------------------------------- sidebar
  void sidebar() {
    ui::beginSidebar(320);
    float w = ImGui::GetContentRegionAvail().x;
    ui::section("Program", true);
    if (ui::button(info ? "Open another\xE2\x80\xA6" : "Open program\xE2\x80\xA6", !info, -1)) openDialog();
    if (!loadError.empty()) ui::rich("<bad>" + loadError + "</bad>", w);
    if (info) {
      ImGui::PushFont(app::fontBold, 0); ImGui::TextWrapped("%s", name.c_str()); ImGui::PopFont();
      S kind = info->sys >= 0 ? "BASIC line SYS " + std::to_string(info->sys) + " (" + pack::hex(info->sys) + ")"
             : info->basic ? "BASIC program, " + std::to_string(info->lines) + (info->lines == 1 ? " line" : " lines") : S("machine code");
      std::pair<S, S> rows[3] = { { "Load", pack::hex(info->load) + "\xE2\x80\x93" + pack::hex(info->end - 1) }, { "Size", thousands((long long)info->data.size()) + " bytes" }, { "Kind", kind } };
      if (ImGui::BeginTable("facts", 2, ImGuiTableFlags_SizingStretchProp)) {
        for (auto& r : rows) {
          ImGui::TableNextRow(); ImGui::TableNextColumn(); ImGui::TextDisabled("%s", r.first.c_str());
          ImGui::TableNextColumn(); ImGui::TextWrapped("%s", r.second.c_str());
        }
        ImGui::EndTable();
      }

      ui::section("Start after unpacking");
      int mode = run ? 0 : 1;
      if (ImGui::RadioButton("RUN (a BASIC program)", &mode, 0)) { run = true; rebuild(); }
      if (ImGui::RadioButton("Jump to $", &mode, 1)) { run = false; rebuild(); }
      ImGui::SameLine(0, 0);
      ImGui::SetNextItemWidth(ui::s(70));
      ImGui::PushFont(app::fontMono, 0);
      if (ImGui::InputText("##addr", &addr, ImGuiInputTextFlags_CharsHexadecimal | ImGuiInputTextFlags_CharsUppercase)) { if (addr.size() > 4) addr.resize(4); run = false; }
      ImGui::PopFont();
      if (ImGui::IsItemDeactivatedAfterEdit()) rebuild();
      S h = startHint();
      if (!h.empty()) ui::note(h);

      ui::section("Packing");
      if (ui::check("Screen off while unpacking (a little faster)", blank)) { app::store::setFlag("blank", blank); rebuild(); }

      ui::section("Tape image");
      ui::note("A normal tape file loads the fast loader, which then reads the program about eight times faster and starts it.");
      ui::label("Name on the tape");
      ImGui::SetNextItemWidth(w);
      if (ImGui::InputText("##tapname", &tapName, ImGuiInputTextFlags_CharsUppercase)) { if (tapName.size() > 16) tapName.resize(16); updateTap(); }
      ui::label("Program");
      if (ui::segmented("tapwhat", tapWhat, { "Packed", "Not packed" }, w)) updateTap();
    }
    ui::endSidebar();
  }

  // ---------------------------------------------------------------- view
  void formatCard(int f, float w) {
    const auto& th = app::theme();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 a = ImGui::GetCursorScreenPos();
    float h = ui::s(116);
    ImGui::PushID(f);
    bool click = ImGui::InvisibleButton("##card", ImVec2(w, h));
    bool hov = ImGui::IsItemHovered();
    ImGui::PopID();
    bool sel = fmt == f;
    if (click && results[f].ok) { fmt = f; updateTap(); }
    ImVec2 b(a.x + w, a.y + h);
    dl->AddRectFilled(a, b, sel ? th.sel : hov ? th.surface2 : th.surface, ui::s(8));
    dl->AddRect(a, b, sel ? th.accent : th.line, ui::s(8), 0, sel ? ui::s(2) : 1);
    float x = a.x + ui::s(16), y = a.y + ui::s(12);
    float r = ui::s(7);
    dl->AddCircle(ImVec2(x + r, y + r + ui::s(2)), r, sel ? th.accent : th.inkSoft, 0, ui::s(1.5f));
    if (sel) dl->AddCircleFilled(ImVec2(x + r, y + r + ui::s(2)), r * 0.55f, th.accent);
    ImGui::PushFont(app::fontBold, app::fontSize * 1.1f);
    const char* title = f == 0 ? "Exomizer" : "TSCrunch";
    dl->AddText(ImVec2(x + 2 * r + ui::s(8), y), th.ink, title);
    float tw = ImGui::CalcTextSize(title).x;
    ImGui::PopFont();
    const char* tag = f == 0 ? "smallest" : "fastest";
    ImVec2 ts = ImGui::CalcTextSize(tag);
    float tx = x + 2 * r + ui::s(16) + tw;
    dl->AddRectFilled(ImVec2(tx - ui::s(6), y), ImVec2(tx + ts.x + ui::s(6), y + ts.y + ui::s(2)), (th.accent & 0x00FFFFFF) | (40u << 24), ui::s(10));
    dl->AddText(ImVec2(tx, y + ui::s(1)), th.accent, tag);
    y += ui::s(30);
    const Result& rs = results[f];
    S size = !havePacked[f] ? S("\xE2\x80\xA6") : rs.ok ? thousands(rs.sfx.size) : S("\xE2\x80\x93");
    ImGui::PushFont(app::fontBold, app::fontSize * 1.9f);
    dl->AddText(ImVec2(x, y), rs.ok || !havePacked[f] ? th.brand : th.bad, size.c_str());
    float sw = ImGui::CalcTextSize(size.c_str()).x;
    ImGui::PopFont();
    dl->AddText(ImVec2(x + sw + ui::s(8), y + ui::s(12)), th.inkSoft, "bytes");
    y += ui::s(38);
    float bw = w - ui::s(32);
    dl->AddRectFilled(ImVec2(x, y), ImVec2(x + bw, y + ui::s(6)), th.surface2, ui::s(3));
    if (rs.ok) dl->AddRectFilled(ImVec2(x, y), ImVec2(x + bw * std::min(1.0f, (float)rs.sfx.size / prg.size()), y + ui::s(6)), th.accent, ui::s(3));
    y += ui::s(12);
    S meta;
    if (!havePacked[f]) meta = "packing \xE2\x80\xA6";
    else if (!rs.ok) meta = rs.error;
    else {
      char b2[96];
      snprintf(b2, sizeof b2, "%.1f %% of the program  \xC2\xB7  unpacks in about %.1f s", std::round(rs.sfx.size * 1000.0 / prg.size()) / 10, std::max(0.1, rs.seconds));
      meta = b2;
    }
    ImGui::PushFont(nullptr, 13.0f);
    dl->PushClipRect(a, b, true);
    dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(x, y), rs.ok || !havePacked[f] ? th.inkSoft : th.bad, meta.c_str(), nullptr, bw);
    dl->PopClipRect();
    ImGui::PopFont();
    if (!havePacked[f]) { app::animate(); }
  }

  void memoryMap(float w) {
    const auto& th = app::theme();
    const Result& r = results[fmt];
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 a = ImGui::GetCursorScreenPos();
    float h = ui::s(30);
    dl->AddRectFilled(a, ImVec2(a.x + w, a.y + h), th.surface2, ui::s(4));
    ImGui::InvisibleButton("##map", ImVec2(w, h));
    bool hov = ImGui::IsItemHovered();
    float mx = ImGui::GetIO().MousePos.x;
    S tip;
    const ImU32 IO = IM_COL32(0x9A, 0x9A, 0x9A, 120), SYS = IM_COL32(0x8E, 0x83, 0xE0, 255), PROG = IM_COL32(0x56, 0xAC, 0x4D, 255),
                PK = IM_COL32(0xED, 0xC8, 0x4A, 255), UNP = IM_COL32(0xD9, 0x4F, 0x55, 255);
    auto seg = [&](int s, int e, ImU32 col, const S& title, bool hatch = false) {
      float x0 = a.x + s / 65536.0f * w, x1 = a.x + e / 65536.0f * w;
      if (x1 - x0 < 2) x1 = x0 + 2;
      dl->AddRectFilled(ImVec2(x0, a.y), ImVec2(x1, a.y + h), col);
      if (hatch) { dl->PushClipRect(ImVec2(x0, a.y), ImVec2(x1, a.y + h), true); for (float x = x0 - h; x < x1; x += ui::s(6)) dl->AddLine(ImVec2(x, a.y + h), ImVec2(x + h, a.y), IM_COL32(0, 0, 0, 40)); dl->PopClipRect(); }
      if (hov && mx >= x0 && mx < x1) tip = title + ": " + pack::hex(s) + "\xE2\x80\x93" + pack::hex(e - 1);
    };
    seg(0xD000, 0xE000, IO, "I/O area (RAM while unpacking)", true);
    seg(0x0000, 0x0200, SYS, "Zero page and stack");
    if (info) seg(info->load, info->end, PROG, "The program");
    if (r.ok) {
      seg(r.sfx.placed, r.sfx.placed + r.sfx.packedSize, PK, "Packed data");
      seg(r.sfx.unpackerAt, r.sfx.unpackerEnd, UNP, "Unpacker");
    }
    if (!tip.empty()) ImGui::SetTooltip("%s", tip.c_str());
    ImGui::PushFont(nullptr, 11.0f);
    const char* lab[5] = { "$0000", "$4000", "$8000", "$C000", "$FFFF" };
    for (int i = 0; i < 5; i++) {
      float tx = a.x + w * i / 4 - (i == 4 ? ImGui::CalcTextSize(lab[i]).x : i ? ImGui::CalcTextSize(lab[i]).x / 2 : 0);
      dl->AddText(ImVec2(tx, a.y + h + ui::s(3)), th.inkSoft, lab[i]);
    }
    ImGui::PopFont();
    ImGui::Dummy(ImVec2(w, ui::s(16)));
    // legend
    std::vector<std::pair<ImU32, S>> leg;
    if (info) leg.push_back({ PROG, "Program " + pack::hex(info->load) + "\xE2\x80\x93" + pack::hex(info->end - 1) });
    if (r.ok) {
      leg.push_back({ PK, "Packed data " + pack::hex(r.sfx.placed) + "\xE2\x80\x93" + pack::hex(r.sfx.placed + r.sfx.packedSize - 1) });
      leg.push_back({ UNP, "Unpacker " + pack::hex(r.sfx.unpackerAt) });
    }
    leg.push_back({ SYS, "Zero page, stack" });
    leg.push_back({ IO, "I/O area" });
    float s = ImGui::GetTextLineHeight() * 0.7f;
    for (size_t i = 0; i < leg.size(); i++) {
      if (i) ImGui::SameLine(0, ui::s(16));
      ImVec2 p = ImGui::GetCursorScreenPos();
      dl->AddRectFilled(ImVec2(p.x, p.y + (ImGui::GetTextLineHeight() - s) / 2), ImVec2(p.x + s, p.y + (ImGui::GetTextLineHeight() + s) / 2), leg[i].first, 2);
      ImGui::Dummy(ImVec2(s + ui::s(4), s));
      ImGui::SameLine(0, 0);
      ImGui::TextDisabled("%s", leg[i].second.c_str());
    }
  }

  void outRow(const char* title, const char* ext, const S& text, float w, const std::function<void()>& extra, const char* btn, bool enabled, const std::function<void()>& onClick, bool primary) {
    const auto& th = app::theme();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 a = ImGui::GetCursorScreenPos();
    dl->ChannelsSplit(2);
    dl->ChannelsSetCurrent(1);
    ImGui::Indent(ui::s(16));
    ImGui::Dummy(ImVec2(0, ui::s(8)));
    ImGui::PushFont(app::fontBold, 0);
    ImGui::TextUnformatted(title);
    ImGui::PopFont();
    ImGui::SameLine();
    ImGui::TextDisabled("%s", ext);
    float bw = ui::s(170);
    ImGui::PushTextWrapPos(a.x - ImGui::GetWindowPos().x + w - bw - ui::s(32));
    ImGui::TextDisabled("%s", text.c_str());
    ImGui::PopTextWrapPos();
    if (extra) extra();
    ImGui::Dummy(ImVec2(0, ui::s(6)));
    ImGui::Unindent(ui::s(16));
    ImVec2 b(a.x + w, ImGui::GetCursorScreenPos().y);
    if (btn) {
      ImGui::SetCursorScreenPos(ImVec2(b.x - bw - ui::s(16), a.y + ui::s(12)));
      ImGui::BeginDisabled(!enabled);
      if (ui::button(btn, primary, bw)) onClick();
      ImGui::EndDisabled();
    }
    dl->ChannelsSetCurrent(0);
    dl->AddRectFilled(a, b, th.surface, ui::s(8));
    dl->AddRect(a, b, th.line, ui::s(8));
    dl->ChannelsMerge();
    ImGui::SetCursorScreenPos(ImVec2(a.x, b.y + ui::s(10)));
    ImGui::Dummy(ImVec2(w, 0));
  }

  void frame() override {
    ImGuiIO& io = ImGui::GetIO();
    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_O, false)) openDialog();
    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_S, false)) savePrg();
    sidebar();
    ui::beginView();
    if (!info) {
      if (!loadError.empty()) { ImGui::Dummy(ImVec2(0, ui::s(20))); ImGui::Indent(ui::s(24)); ui::rich("<bad>" + loadError + "</bad>"); ImGui::Unindent(ui::s(24)); }
      bool c = false;
      ui::emptyState("Open a C64 program", "Drop a .prg file on this window or choose one: a C64 program with its load address. "
                     "It is packed with Exomizer (smallest) and TSCrunch (fastest); the packed program starts with RUN like before.", "Open program\xE2\x80\xA6", &c);
      if (c) openDialog();
      ui::endView();
      return;
    }
    ImVec2 avail = ImGui::GetContentRegionAvail();
    ImGui::BeginChild("##body", avail);
    float pad = ui::s(18);
    ImGui::SetCursorPos(ImVec2(pad, pad * 0.8f));
    float w = std::min(avail.x - 2 * pad - ImGui::GetStyle().ScrollbarSize, ui::s(900));
    ImGui::BeginGroup();
    ui::subheading("Packing");
    float cw = (w - ui::s(16)) / 2;
    formatCard(0, cw);
    ImGui::SameLine(0, ui::s(16));
    formatCard(1, cw);
    ImGui::Spacing();
    ImGui::TextDisabled("The program file: %s bytes. The sizes above are whole files with the unpacker and the BASIC line.", thousands((long long)prg.size()).c_str());
    ImGui::Dummy(ImVec2(0, ui::s(10)));
    ui::subheading("Memory while unpacking");
    memoryMap(w);
    ImGui::Dummy(ImVec2(0, ui::s(14)));
    ui::subheading("Save");
    const Result& r = results[fmt];
    outRow("Packed program", ".prg", "Load and RUN it like the original: on a C64, in an emulator, on a disk or a cartridge.", w, nullptr,
           r.ok ? ("Save .prg (" + thousands(r.sfx.size) + " bytes)").c_str() : "Save .prg", r.ok, [this]() { savePrg(); }, true);
    S tapBtn = "Save .tap";
    outRow("Tape image with a fast loader", ".tap", tapInfo.empty() ? S("Choose the name on the tape in the sidebar.") : tapInfo, w, nullptr,
           tapBtn.c_str(), tapOk, [this]() { saveTap(); }, false);
    outRow("Packed data for your own program", "", "Only the packed bytes, without unpacker and load address, for the unpacking routines that come with the packers.", w,
           [this]() {
             if (ui::button("TSCrunch", false, ui::s(170))) saveRaw("tscrunch", ".tsc");
             ImGui::SameLine(); ImGui::AlignTextToFramePadding(); ImGui::TextDisabled("like tscrunch -p: one byte zero run length first; for decrunch.asm");
             if (ui::button("Exomizer", false, ui::s(170))) saveRaw("exo-forward", ".exo");
             ImGui::SameLine(); ImGui::AlignTextToFramePadding(); ImGui::TextDisabled("like exomizer raw (protocol 39), read forward");
             if (ui::button("Exomizer, backwards", false, ui::s(170))) saveRaw("exo-backward", "-backwards.exo");
             ImGui::SameLine(); ImGui::AlignTextToFramePadding(); ImGui::TextDisabled("like exomizer raw -b, read from the end; for exodecrunch.s");
             if (!rawMsg.empty()) ui::rich("<bad>" + rawMsg + "</bad>");
           }, nullptr, false, nullptr, false);
    ImGui::EndGroup();
    ImGui::Dummy(ImVec2(0, pad));
    ImGui::EndChild();
    ui::endView();
  }
  void status() override {
    if (!info) { ImGui::TextUnformatted("No program open"); return; }
    S s = name + "  \xC2\xB7  " + thousands((long long)prg.size()) + " bytes";
    if (results[fmt].ok) s += "  \xC2\xB7  " + S(fmt == 0 ? "Exomizer" : "TSCrunch") + ": " + thousands(results[fmt].sfx.size) + " bytes";
    if (pending) s += "  \xC2\xB7  packing\xE2\x80\xA6";
    ImGui::TextUnformatted(s.c_str());
  }
  void help() override {
    ui::rich("<b>C64 Packer</b> makes C64 programs smaller. The packed program starts with RUN like before, unpacks itself and starts the "
             "original. Exomizer packs smallest, TSCrunch unpacks fastest.<br><br>"
             "The packed program has a BASIC line <b>10 SYS2061</b>. It moves the packed data and the unpacker to the top of the memory, unpacks "
             "the program to its own address and starts it. A BASIC program that is only a SYS line is started at the SYS address directly.<br><br>"
             "While it unpacks, the whole memory is RAM; the unpacker sits at $FC00. So programs can reach up to $FBFF, including $A000\xE2\x80\x93$FFFF "
             "under the ROMs.<br><br>"
             "Exomizer and TSCrunch are packers by Magnus Lind and Antonio Savona. The packed data here has their formats; the packing and the "
             "unpackers in the self-extracting file are written for this program. Every packed program is unpacked once on an emulated 6502 "
             "before you can save it, to check it.<br><br>"
             "The tape image starts loading with LOAD (or Shift+Run/Stop): the loader is in the tape header and starts by itself. It reads the "
             "program at about 400 bytes per second with the screen off.");
  }
};

}  // namespace

int main(int argc, char** argv) {
  static app::Config cfg;
  cfg.id = "c64-packer"; cfg.exe = "c64packer"; cfg.title = "C64 Packer"; cfg.bin = "C64Packer"; cfg.version = PT_VERSION;
  cfg.suite = "C64-Tools";
  cfg.about = "Packs C64 programs with Exomizer or TSCrunch into programs that unpack themselves, and puts them on tape images with a fast loader.";
  static Packer tool;
  return app::run(cfg, tool, argc, argv);
}
