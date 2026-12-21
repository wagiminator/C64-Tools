#include "fwpanel.h"
#include "app.h"
#include "ui.h"
#include <thread>
#include <memory>

static std::string thousands(long v) {
  std::string s = std::to_string(v), o;
  int n = 0;
  for (int i = (int)s.size() - 1; i >= 0; i--) { o.insert(o.begin(), s[i]); if (++n % 3 == 0 && i > 0) o.insert(o.begin(), ','); }
  return o;
}

void FirmwarePanel::init() { fillVersions(); }

void FirmwarePanel::fillVersions() {
  builtIn_ = kinds.empty() ? std::vector<adapterfw::Firmware>() : adapterfw::builtIn(kinds[kindIdx_]);
  versionIdx_ = 0;
  own_.clear(); ownName_.clear(); ownInfo_.clear();
}

void FirmwarePanel::select(const std::string& kind) {
  if (running_) return;
  for (int i = 0; i < (int)kinds.size(); i++)
    if (kinds[i] == kind && i != kindIdx_) { kindIdx_ = i; fillVersions(); }
}

void FirmwarePanel::draw(bool toolBusy) {
  if (kinds.empty()) return;
  const std::string kind = kinds[kindIdx_];
  bool updiKind = adapterfw::isUpdi(kind);
  ImGui::BeginDisabled(running_);
  if (ui::combo("Adapter", kindIdx_, kinds, -1)) fillVersions();
  std::vector<std::string> v;
  for (size_t i = 0; i < builtIn_.size(); i++) v.push_back("v" + builtIn_[i].version + (i == 0 ? " (latest)" : ""));
  v.push_back("Own file (.bin, .hex)\xE2\x80\xA6");
  ui::combo("Firmware", versionIdx_, v, -1);
  bool own = versionIdx_ == (int)builtIn_.size();
  if (own) {
    if (ui::button(ownName_.empty() ? "Choose file\xE2\x80\xA6" : "Choose another file\xE2\x80\xA6", false, -1)) {
      app::openFile({ { "Firmware", "bin;hex;ihx" }, { "All files", "*" } }, [this, kind](std::vector<std::string> p) {
        if (p.empty()) return;
        std::vector<uint8_t> b;
        std::string name = app::baseName(p[0]);
        own_.clear();
        ownName_ = name;
        if (!app::readFile(p[0], b)) { ownInfo_ = name + " could not be read."; ownWarn_ = true; return; }
        try {
          std::vector<std::string> notes;
          own_ = adapterfw::ownFile(kind, name, b, notes);
          ownInfo_ = name + ": " + thousands((long)own_.size()) + " bytes.";
          for (auto& n : notes) ownInfo_ += " " + n;
          ownWarn_ = !notes.empty();
        } catch (const std::exception& e) {
          ownInfo_ = name + ": " + e.what();
          ownWarn_ = true;
          if (log) log(std::string("The firmware file could not be read: ") + e.what(), true);
        }
      }, false, "firmware");
    }
    if (!ownInfo_.empty()) ui::rich(ownWarn_ ? "<warn>" + ownInfo_ + "</warn>" : ownInfo_, ImGui::GetContentRegionAvail().x);
  }
  ImGui::EndDisabled();
  bool haveImage = own ? !own_.empty() : !builtIn_.empty();
  bool can = haveImage && !running_ && !toolBusy && (updiKind ? true : (bool)flashCh55x);
  ImGui::BeginDisabled(!can);
  if (ui::button("Flash firmware", false, -1)) start();
  ImGui::EndDisabled();
  if (progress_ >= 0) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const auto& th = app::theme();
    float w = ImGui::GetContentRegionAvail().x;
    ImVec2 a = ImGui::GetCursorScreenPos(), b(a.x + w, a.y + ui::s(6));
    dl->AddRectFilled(a, b, th.surface2, ui::s(3));
    dl->AddRectFilled(a, ImVec2(a.x + w * (float)progress_, b.y), th.accent, ui::s(3));
    ImGui::Dummy(ImVec2(w, ui::s(10)));
  }
  if (updiKind)
    ui::note("Set the mode switch of the " + kind + " to UPDI, choose the adapter's port above and click Flash firmware. Afterwards set the switch back to UART.");
  else if (flashCh55x)
    ui::note("A connected " + kind + " restarts in its bootloader by itself; otherwise hold BOOT while plugging it in. "
             "Windows needs the WinUSB driver for the bootloader (Zadig); Linux needs the udev rule from the README.");
  else
    ui::note("The " + kind + " is updated with the C64 Disk Transfer.");
}

void FirmwarePanel::start() {
  const std::string kind = kinds[kindIdx_];
  bool own = versionIdx_ == (int)builtIn_.size();
  std::vector<uint8_t> image = own ? own_ : builtIn_[versionIdx_].data;
  std::string label = own ? ownName_ : "firmware v" + builtIn_[versionIdx_].version;
  bool sameKind = currentKind && currentKind() == kind;
  bool connected = currentKind && !currentKind().empty();
  std::string path = port ? port() : "";
  if (adapterfw::isUpdi(kind) && path.empty()) { if (log) log("Choose the port of the adapter first (Adapter section).", true); return; }
  running_ = true;
  progress_ = 0;
  if (setBusy) setBusy(true);
  // bootloader restart needs the running connection; everything else needs the port free
  bool bootFirst = !adapterfw::isUpdi(kind) && sameKind && enterBootloader;
  if (connected && !bootFirst && release) release();
  if (log) log("Flashing " + label + " into the " + kind + " \xE2\x80\xA6", false);
  auto logMain = [this](const std::string& t) { app::runOnMain([this, t]() { if (log) log(t, false); }); app::wake(); };
  auto prog = [this](double f) { app::runOnMain([this, f]() { progress_ = f; }); app::wake(); };
  std::thread([=]() {
    std::string err;
    try {
      if (adapterfw::isUpdi(kind)) adapterfw::flashUpdi(path, kind, image, logMain, prog);
      else {
        if (bootFirst) {
          logMain("Restarting the " + kind + " in bootloader mode \xE2\x80\xA6");
          enterBootloader();
          std::this_thread::sleep_for(std::chrono::milliseconds(100));
          auto done = std::make_shared<std::atomic<bool>>(false);
          app::runOnMain([this, done]() { if (release) release(); *done = true; });
          app::wake();
          while (!*done) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        flashCh55x(kind, image, logMain, prog);
      }
    } catch (const std::exception& e) {
      err = e.what();
    }
    app::runOnMain([this, err, kind]() {
      running_ = false;
      progress_ = -1;
      if (setBusy) setBusy(false);
      if (!log) return;
      if (!err.empty()) log("Firmware update failed: " + err, true);
      else if (adapterfw::isUpdi(kind)) log("Firmware written and verified. Set the mode switch of the " + kind + " back to UART and connect it again.", false);
      else log("Firmware written and verified. The " + kind + " restarts with the new firmware; connect it again.", false);
    });
    app::wake();
  }).detach();
}
