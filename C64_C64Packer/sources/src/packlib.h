// C64 Packer: packing programs with TSCrunch or Exomizer into self-extracting programs, raw packed data,
// and tape images with a turbo loader. Port of the web version (packer.js, tscrunch.js, exomizer.js, tap.js).
#pragma once
#include <cstdint>
#include <functional>
#include <stdexcept>
#include <string>
#include <vector>

namespace pack {

using Bytes = std::vector<uint8_t>;
struct Error : std::runtime_error { using std::runtime_error::runtime_error; };
std::string hex(int v, int n = 4);

// TSCrunch 1.3 format (port of its C encoder, so the packed data is the same)
namespace tscrunch {
struct Result { Bytes data; int zeroRun; };
Result pack(const Bytes& src, bool header);
Bytes unpack(const Bytes& p, int zeroRun);          // zeroRun < 0: the data has the header byte
}
// Exomizer 3 bit stream (raw mode, protocol flags), own optimal-parse packer
namespace exomizer {
Bytes pack(const Bytes& src, int flags = 39, int maxChain = 256, int passes = 8);
using Hook = std::function<void(bool lit, int len, int readBefore)>;
Bytes unpack(const Bytes& p, int flags = 39, const Hook& hook = nullptr);
}

struct Info { std::string name; int load = 0, end = 0; Bytes data; bool basic = false; int sys = -1, lines = 0, basicEnd = 0; };
Info analyse(const Bytes& prg, const std::string& name);

struct Item { int o, len, c0; bool lit; };
struct Packed { Bytes data; int zeroRun = 0; std::vector<Item> items; std::string error; };
Packed packOnly(const Info& info, const std::string& fmt, int effort = 256);

struct SfxOptions { std::string format; bool run = false; int start = -1; bool blank = false; };
struct Sfx { Bytes prg; bool blank; int size, packedSize, placed, safe, unpackerAt, unpackerEnd; };
Sfx sfx(const Info& info, const SfxOptions& o, const Packed& p);
// runs the packed program on a 6502 with plain RAM: unpack time and a check that it gives back the program
double measure(const Sfx& res, const Info& info);
Bytes raw(const Info& info, const std::string& kind);   // "tscrunch" | "exo-forward" | "exo-backward"

struct Tape { Bytes tap; double seconds; };
Tape buildTap(const Bytes& prg, const std::string& name, bool run, int start);

}  // namespace pack
