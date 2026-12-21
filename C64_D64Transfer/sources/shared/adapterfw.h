// Firmware update of the C64 adapters (DiskBuddy64, DumpMaster64, TapeBuddy64, TapeDump64 over SerialUPDI;
// DiskMaster64 over the CH552 USB bootloader, see chprog.h). Does what the adapters' flash-firmware.py
// scripts in github.com/wagiminator/C64-Collection do: erase, flash, verify, write and verify the fuses.
#pragma once
#include <cstdint>
#include <functional>
#include <stdexcept>
#include <string>
#include <vector>

namespace adapterfw {

struct Error : std::runtime_error { using std::runtime_error::runtime_error; };
const int CH340_VID = 0x1A86, CH340_PID = 0x7523;

struct Firmware { std::string version, file; std::vector<uint8_t> data; };
std::vector<Firmware> builtIn(const std::string& kind);          // newest first
bool isUpdi(const std::string& kind);                            // false: DiskMaster64 (CH552)
std::vector<std::string> targets(const std::string& kind);       // microcontrollers the firmware is made for
// own BIN or Intel HEX file -> flash image; notes: warnings for the user; throws Error
std::vector<uint8_t> ownFile(const std::string& kind, const std::string& name, const std::vector<uint8_t>& bytes, std::vector<std::string>& notes);
// Intel HEX -> image from address 0 (gaps 0xFF); throws Error
std::vector<uint8_t> parseHex(const std::string& text);

using Log = std::function<void(const std::string&)>;
using Progress = std::function<void(double)>;     // 0..1 over writing and verifying
// SerialUPDI through the adapter's CH340 with the mode switch set to UPDI
void flashUpdi(const std::string& port, const std::string& kind, const std::vector<uint8_t>& image, const Log& log, const Progress& progress);

}  // namespace adapterfw
