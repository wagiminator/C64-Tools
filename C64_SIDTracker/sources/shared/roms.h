// ROMs of the emulators: the original Commodore ROMs when they can be found (chosen by the user, in data/roms
// or in a VICE installation), otherwise the free MEGA65 Open ROMs that come with the program.
// The original ROMs are not distributed with the programs (copyright Commodore / Cloanto).
#pragma once
#include "c64.h"
#include "romfind.h"
#include <string>

namespace roms {

struct Set {
  Roms c64;                  // KERNAL, BASIC, character ROM
  media::Bytes dos;          // 1541 DOS (16 KB), empty if not found (virtual drive)
  bool original[3] = {};     // kernal, basic, chargen from Commodore
  std::string kernalFrom, basicFrom, chargenFrom, dosFrom;   // file paths ("" = Open ROMs)
  bool allOriginal() const { return original[0] && original[1] && original[2]; }
  std::string summary() const;   // "Original ROMs" / "Open ROMs" / mixed, plus the drive
};

Set find();                  // see romfind.h for the single files

}  // namespace roms
