#include "adapterfw.h"
#include "adapterfw_data.h"
#include "updi.h"
#include <algorithm>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <utility>

namespace adapterfw {

// fuses of all tinyAVR adapters (FIRMWARE_FUSES in flash-firmware.py): 16 MHz, UPDI pin, BOD off, no boot section
static const int FUSES[][2] = { { 0, 0x00 }, { 1, 0x00 }, { 2, 0x01 }, { 4, 0x00 }, { 5, 0xC5 }, { 6, 0x04 }, { 7, 0x00 }, { 8, 0x00 } };

static std::string thousands(long v) {
  std::string s = std::to_string(v), o;
  int n = 0;
  for (int i = (int)s.size() - 1; i >= 0; i--) { o.insert(o.begin(), s[i]); if (++n % 3 == 0 && i > 0) o.insert(o.begin(), ','); }
  return o;
}

std::vector<uint8_t> parseHex(const std::string& text) {
  struct Seg { long addr; std::vector<uint8_t> d; };
  std::vector<Seg> segs;
  long base = 0;
  int line = 0;
  size_t pos = 0;
  while (pos <= text.size()) {
    size_t e = text.find('\n', pos);
    std::string s = text.substr(pos, e == std::string::npos ? std::string::npos : e - pos);
    pos = e == std::string::npos ? text.size() + 1 : e + 1;
    line++;
    while (!s.empty() && isspace((unsigned char)s.back())) s.pop_back();
    while (!s.empty() && isspace((unsigned char)s.front())) s.erase(s.begin());
    if (s.empty()) continue;
    bool ok = s[0] == ':' && s.size() % 2 == 1;
    for (size_t i = 1; ok && i < s.size(); i++) ok = isxdigit((unsigned char)s[i]);
    if (!ok) throw Error("Line " + std::to_string(line) + " is not an Intel HEX record");
    std::vector<int> b;
    for (size_t i = 1; i < s.size(); i += 2) b.push_back((int)strtol(s.substr(i, 2).c_str(), nullptr, 16));
    int len = b[0];
    if ((int)b.size() != len + 5) throw Error("Line " + std::to_string(line) + " has the wrong length");
    int sum = 0;
    for (int v : b) sum = (sum + v) & 255;
    if (sum) throw Error("Checksum error in line " + std::to_string(line));
    int off = (b[1] << 8) | b[2], type = b[3];
    if (type == 0) { Seg sg{ base + off, {} }; for (int i = 0; i < len; i++) sg.d.push_back((uint8_t)b[4 + i]); segs.push_back(sg); }
    else if (type == 1) break;
    else if (type == 2) base = ((b[4] << 8) | b[5]) * 16L;
    else if (type == 4) base = ((b[4] << 8) | b[5]) * 65536L;
  }
  if (segs.empty()) throw Error("The HEX file contains no data");
  long end = 0;
  for (auto& s : segs) { if (s.addr >= 0x100000) continue; end = std::max(end, s.addr + (long)s.d.size()); }
  if (!end) throw Error("The file has no data for the code flash.");
  std::vector<uint8_t> img(end, 0xFF);
  for (auto& s : segs) if (s.addr < 0x100000) std::copy(s.d.begin(), s.d.end(), img.begin() + s.addr);
  return img;
}

std::vector<Firmware> builtIn(const std::string& kind) {
  std::vector<Firmware> out;
  for (auto& b : adapterfw_data::BLOBS)
    if (kind == b.kind) {
      Firmware f{ b.version, b.file, std::vector<uint8_t>(b.data, b.data + b.size) };
      out.push_back(std::move(f));
    }
  return out;
}

bool isUpdi(const std::string& kind) { return kind != "DiskMaster64"; }

std::vector<std::string> targets(const std::string& kind) {
  if (kind == "DiskBuddy64" || kind == "TapeDump64") return { "ATtiny202", "ATtiny402", "ATtiny212", "ATtiny412" };
  if (kind == "DumpMaster64") return { "ATtiny804", "ATtiny814", "ATtiny1604", "ATtiny1614" };
  if (kind == "TapeBuddy64") return { "ATtiny404", "ATtiny414", "ATtiny804", "ATtiny814", "ATtiny1604", "ATtiny1614" };
  if (kind == "DiskMaster64") return { "CH552" };
  return {};
}

std::vector<uint8_t> ownFile(const std::string& kind, const std::string& name, const std::vector<uint8_t>& bytes, std::vector<std::string>& notes) {
  notes.clear();
  std::string ext = name.size() > 4 ? name.substr(name.size() - 4) : "";
  for (auto& c : ext) c = (char)tolower((unsigned char)c);
  bool hex = ext == ".hex" || ext == ".ihx" || (bytes.size() > 11 && bytes[0] == ':' && std::all_of(bytes.begin() + 1, bytes.begin() + 11, [](uint8_t c) { return isxdigit(c); }));
  std::vector<uint8_t> img;
  if (hex) img = parseHex(std::string(bytes.begin(), bytes.end()));
  else { if (bytes.empty()) throw Error("The file is empty"); img = bytes; }
  // the firmware answers the identify command with its name
  if (std::search(img.begin(), img.end(), kind.begin(), kind.end()) == img.end())
    notes.push_back("The file does not contain the name \xE2\x80\x9C" + kind + "\xE2\x80\x9D; it may be firmware for a different adapter.");
  return img;
}

void flashUpdi(const std::string& path, const std::string& kind, const std::vector<uint8_t>& image, const Log& log, const Progress& progress) {
  sio::Port port;
  updi::Programmer prog(port);
  log("Connecting to the microcontroller over UPDI \xE2\x80\xA6");
  try {
    prog.connect(path);
  } catch (const std::exception& e) {
    std::string m = e.what();
    if (m.find("could not be opened") != std::string::npos || m.find("in use") != std::string::npos || m.find("dialout") != std::string::npos) throw Error(m);
    std::string why = m.find("No chip answers") != std::string::npos ? "" : " (" + m + ")";
    throw Error("The microcontroller does not answer. Is the mode switch of the " + kind + " set to UPDI?" + why);
  }
  try {
    if (prog.locked()) { log("The chip is locked, unlocking with chip erase \xE2\x80\xA6"); prog.unlock(); }
    const updi::Device& dev = prog.detect();
    auto t = targets(kind);
    if (std::find(t.begin(), t.end(), dev.name) == t.end()) {
      std::string list;
      for (size_t i = 0; i < t.size(); i++) list += (i ? ", " : "") + t[i];
      throw Error(std::string("Found ") + dev.name + ", but the " + kind + " firmware is made for the " + list + ".");
    }
    log(std::string("Found ") + dev.name + ".");
    if ((int)image.size() > prog.flashSize())
      throw Error("The firmware needs " + thousands((long)image.size()) + " bytes, the " + dev.name + " has " + thousands(prog.flashSize()) + " bytes of flash.");
    log("Erasing the chip \xE2\x80\xA6");
    prog.erase();
    log("Flashing " + thousands((long)image.size()) + " bytes \xE2\x80\xA6");
    prog.flashData(image, [&](double f) { if (progress) progress(f * 0.5); });
    log("Verifying \xE2\x80\xA6");
    prog.verifyData(image, [&](double f) { if (progress) progress(0.5 + f * 0.5); });
    log("Writing and verifying fuses \xE2\x80\xA6");
    for (auto& f : FUSES) { prog.setFuse(f[0], f[1]); prog.verifyFuse(f[0], f[1]); }
    prog.exit();
  } catch (...) {
    prog.exit();
    throw;
  }
}

}  // namespace adapterfw
