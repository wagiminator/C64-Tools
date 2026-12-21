// The ROM window of the emulators: which ROM files are in use (original or the free Open ROMs),
// choose a file for each or let the program search (data/roms next to the program, VICE folders).
#pragma once
#include "roms.h"
#include <functional>

namespace romui {

struct Window {
  bool open = false;
  bool drive = true;                        // show the 1541 DOS ROM
  std::function<void()> onChange;           // the choice changed: load the ROMs again (roms::find())
  void draw(const roms::Set& current);
};

}  // namespace romui
