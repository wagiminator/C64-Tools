// USB bootloader programmer for WCH microcontrollers (CH55x and others with the factory bootloader 2.x),
// used for the DiskMaster64 (CH552). Port of chprog.js (chprog.py v2.6 by Stefan Wagner, MIT License,
// github.com/wagiminator/MCU-Flash-Tools). Blocking calls; use them from a worker thread.
#pragma once
#include <cstdint>
#include <functional>
#include <stdexcept>
#include <string>
#include <vector>

namespace chprog {

struct Error : std::runtime_error { using std::runtime_error::runtime_error; };
const int VID1 = 0x4348, VID2 = 0x1A86, PID = 0x55E0;

// waits up to waitMs for a bootloader, then detects, erases, flashes, verifies and restarts the chip.
// check(chipName) may throw to refuse a chip.
void program(const std::vector<uint8_t>& data, int waitMs, const std::function<void(const std::string&)>& check,
             const std::function<void(const std::string&)>& log, const std::function<void(double)>& progress);

}  // namespace chprog
