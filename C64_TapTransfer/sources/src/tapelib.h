// C64 TAP tape images: reading and writing TAP files (version 0 and 1), decoding files saved with the
// standard C64 ROM loader and cleaning up recordings. Pulses are kept as durations in C64 clock cycles.
// Port of tap.js.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace tap {

const int PAL_CLOCK = 985248, UNIT = 8, V0_PAUSE = 20000, LONG = 0x100 * UNIT;
struct Ideal { static constexpr int S = 0x30, M = 0x42, L = 0x56; };

struct File { int version = 1, machine = 0, video = 0; std::vector<uint32_t> pulses; bool sizeOk = true; };
// throws std::runtime_error("signature") or ("version")
File parse(const std::vector<uint8_t>& bytes);
std::vector<uint8_t> build(const std::vector<uint32_t>& pulses);       // TAP version 1

struct Block {
  std::string kind;           // "header" | "data"
  int copy = 1; bool syncOk = false, complete = false, checksumOk = false, repaired = false;
  size_t pilot = 0, sync = 0, end = 0, trailerEnd = 0;
  double k = 1;
  std::vector<int> bytes; std::vector<size_t> byteAt; std::vector<int> bad;
  std::vector<uint8_t> payload;
  int twin = -1;
  int type = 0, start = 0, endAddr = 0; std::vector<uint8_t> name;     // header fields
};
std::vector<Block> decodeCBM(const std::vector<uint32_t>& p);
std::vector<Block> analyze(const std::vector<uint32_t>& p);           // ignores glitches, positions refer to p
std::vector<uint32_t> encodeCBM(const std::string& name, int startAddr, const std::vector<uint8_t>& data, int type = 3);

struct Report { int glitches = 0, pauses = 0, cbmBlocks = 0, cbmIdeal = 0, repaired = 0, stillBad = 0, snapped = 0, clusterSegments = 0; };
struct Options { bool glitches = true, pauses = true, cbm = true, repair = true, generic = true; };
std::vector<uint32_t> optimize(const std::vector<uint32_t>& input, const Options& o, Report& report);

}  // namespace tap
