// "Firmware update" section of the C64 transfer tools: built-in firmware versions or an own BIN/HEX file,
// flashed in a worker thread (SerialUPDI for the tinyAVR adapters, a CH552 bootloader hook for the
// DiskMaster64). Draw it inside a sidebar.
#pragma once
#include "adapterfw.h"
#include <atomic>
#include <functional>
#include <string>
#include <vector>

struct FirmwarePanel {
  std::vector<std::string> kinds;
  // hooks of the tool
  std::function<void(const std::string&, bool)> log;            // text, is error (main thread)
  std::function<void(bool)> setBusy;                            // main thread
  std::function<std::string()> currentKind;                     // kind of the connected adapter or ""
  std::function<std::string()> port;                            // serial port chosen in the tool ("" = none)
  std::function<void()> release;                                // closes the tool's connection (main thread)
  // DiskMaster64: restart in the bootloader (worker thread, may be empty) and flash it (worker thread)
  std::function<void()> enterBootloader;
  std::function<void(const std::string&, const std::vector<uint8_t>&, const adapterfw::Log&, const adapterfw::Progress&)> flashCh55x;

  void init();
  void select(const std::string& kind);                         // preselect after connecting
  void draw(bool toolBusy);
  bool running() const { return running_; }

 private:
  void fillVersions();
  void start();
  int kindIdx_ = 0, versionIdx_ = 0;
  std::vector<adapterfw::Firmware> builtIn_;
  std::vector<uint8_t> own_;
  std::string ownName_, ownInfo_;
  bool ownWarn_ = false;
  std::atomic<bool> running_{ false };
  double progress_ = -1;
};
