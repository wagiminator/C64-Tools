#include "romfind.h"
#include "app.h"
#include <cstdio>
#include <cstdlib>

namespace roms {

static size_t sizeOf(const std::string& kind) { return kind == "chargen" ? 0x1000 : kind == "dos1541" ? 0x4000 : 0x2000; }

static const std::vector<std::string>& names(const std::string& kind) {
  static const std::vector<std::string> K = { "kernal-901227-03.bin", "kernal-901227-02.bin", "kernal-901227-01.bin", "kernal.901227-03.bin",
                                              "kernal", "kernal.bin", "kernal.rom", "KERNAL.ROM", "c64kernal.bin" };
  static const std::vector<std::string> B = { "basic-901226-01.bin", "basic.901226-01.bin", "basic", "basic.bin", "basic.rom", "BASIC.ROM", "c64basic.bin" };
  static const std::vector<std::string> C = { "chargen-901225-01.bin", "characters.901225-01.bin", "chargen", "chargen.rom", "CHARGEN.ROM", "c64chargen.bin" };
  static const std::vector<std::string> D = { "dos1541-325302-01+901229-05.bin", "dos1541-325302-01+901229-03.bin", "dos1541", "dos1541.bin",
                                              "dos1541.rom", "1541.rom", "1541-II.rom", "dos1541II", "d1541II" };
  if (kind == "kernal") return K;
  if (kind == "basic") return B;
  if (kind == "chargen") return C;
  return D;
}

std::vector<std::string> searchDirs() {
  std::vector<std::string> d;
  d.push_back(app::dataPath("roms/"));
  const char* home = getenv("HOME");
#ifdef _WIN32
  const char* pf = getenv("ProgramFiles");
  const char* up = getenv("USERPROFILE");
  if (up) { d.push_back(std::string(up) + "\\Documents\\C64 ROMs\\"); }
  if (pf) for (const char* v : { "\\GTK3VICE-3.9-win64\\C64\\", "\\GTK3VICE-3.8-win64\\C64\\", "\\GTK3VICE-3.7-win64\\C64\\", "\\WinVICE\\C64\\" }) d.push_back(std::string(pf) + v);
  if (pf) for (const char* v : { "\\GTK3VICE-3.9-win64\\DRIVES\\", "\\GTK3VICE-3.8-win64\\DRIVES\\", "\\GTK3VICE-3.7-win64\\DRIVES\\", "\\WinVICE\\DRIVES\\" }) d.push_back(std::string(pf) + v);
#else
  if (home) {
    d.push_back(std::string(home) + "/.local/share/vice/C64/");
    d.push_back(std::string(home) + "/.local/share/vice/DRIVES/");
    d.push_back(std::string(home) + "/.vice/C64/");
    d.push_back(std::string(home) + "/C64 ROMs/");
  }
  for (const char* v : { "/usr/share/vice/C64/", "/usr/lib/vice/C64/", "/usr/local/share/vice/C64/", "/usr/local/lib/vice/C64/",
                         "/opt/homebrew/share/vice/C64/", "/usr/share/vice/DRIVES/", "/usr/lib/vice/DRIVES/", "/usr/local/share/vice/DRIVES/",
                         "/usr/local/lib/vice/DRIVES/", "/opt/homebrew/share/vice/DRIVES/" })
    d.push_back(v);
#ifdef __APPLE__
  if (home) d.push_back(std::string(home) + "/Library/Application Support/VICE/C64/");
  d.push_back("/Applications/vice-arm64-gtk3/VICE.app/Contents/Resources/share/vice/C64/");
  d.push_back("/Applications/vice-x86-64-gtk3/VICE.app/Contents/Resources/share/vice/C64/");
  d.push_back("/Applications/vice-arm64-gtk3/VICE.app/Contents/Resources/share/vice/DRIVES/");
  d.push_back("/Applications/vice-x86-64-gtk3/VICE.app/Contents/Resources/share/vice/DRIVES/");
#endif
#endif
  return d;
}

static bool readFile(const std::string& path, std::vector<uint8_t>& out) {
  FILE* f = fopen(path.c_str(), "rb");
  if (!f) return false;
  fseek(f, 0, SEEK_END);
  long n = ftell(f);
  fseek(f, 0, SEEK_SET);
  if (n <= 0 || n > 0x20000) { fclose(f); return false; }
  out.resize(n);
  bool ok = fread(out.data(), 1, n, f) == (size_t)n;
  fclose(f);
  return ok;
}

bool validate(const std::string& kind, const std::vector<uint8_t>& data, std::string& err) {
  size_t want = sizeOf(kind);
  if (kind == "dos1541" && data.size() == 0x8000) return true;   // 32 KB images: the upper half is used
  if (data.size() != want) {
    err = "A " + (kind == "chargen" ? std::string("character ROM") : kind == "dos1541" ? std::string("1541 DOS ROM") : kind == "kernal" ? std::string("KERNAL ROM") : std::string("BASIC ROM")) +
          " has " + std::to_string(want) + " bytes; this file has " + std::to_string(data.size()) + ".";
    return false;
  }
  return true;
}

static std::string key(const std::string& kind) { return "rom." + kind; }
void setUserFile(const std::string& kind, const std::string& path) { app::store::set(key(kind), path); }
std::string userFile(const std::string& kind) { return app::store::get(key(kind), ""); }

bool locate(const std::string& kind, std::vector<uint8_t>& out, std::string& from) {
  std::string err, u = userFile(kind);
  if (!u.empty() && readFile(u, out) && validate(kind, out, err)) { from = u; return true; }
  for (auto& dir : searchDirs())
    for (auto& n : names(kind)) {
      std::string p = dir + n;
      if (readFile(p, out) && validate(kind, out, err)) { from = p; return true; }
    }
  return false;
}

}  // namespace roms
