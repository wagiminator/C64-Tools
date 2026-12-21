#include "roms.h"
#include "romfind.h"
#include "app.h"

namespace roms {

Set find() {
  Set s;
  Roms open;
  loadOpenRoms(app::dataPath("roms/"), open);
  media::Bytes b; std::string from;
  if (locate("kernal", b, from)) { s.c64.kernal = b; s.original[0] = true; s.kernalFrom = from; } else s.c64.kernal = open.kernal;
  if (locate("basic", b, from)) { s.c64.basic = b; s.original[1] = true; s.basicFrom = from; } else s.c64.basic = open.basic;
  if (locate("chargen", b, from)) { s.c64.chargen = b; s.original[2] = true; s.chargenFrom = from; } else s.c64.chargen = open.chargen;
  if (locate("dos1541", b, from)) {
    if (b.size() == 0x8000) b.erase(b.begin(), b.begin() + 0x4000);
    s.dos = b; s.dosFrom = from;
  }
  return s;
}

std::string Set::summary() const {
  std::string r = allOriginal() ? "Original ROMs" : (original[0] || original[1] || original[2]) ? "Original and Open ROMs" : "Open ROMs";
  r += dos.empty() ? ", virtual 1541" : ", 1541 with DOS ROM";
  return r;
}

}  // namespace roms
