// D64 disk image parser and renderer: tracks are rings (track 1 outside), sectors are ring segments and
// every bit of every byte is drawn, so the data structure becomes visible.
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include <set>

namespace d64v {

using Bytes = std::vector<uint8_t>;
extern const int FORMATS[6][3];   // bytes, tracks, has error info
int sectorsPerTrack(int t);

struct File {
  std::string name, type; Bytes rawName; bool closed, locked; int blocks, track, sector;
  std::vector<int> sectors;
};

struct Disk {
  Bytes bytes; int tracks = 35; bool hasErrorInfo = false; int errorCount = 0; std::string bamExtension;
  std::string name, id, dosType; Bytes rawName, rawId, rawDos; int blocksFree = 0;
  std::vector<File> files; int totalSectors = 0;
  std::vector<int> trackOffset, trackFirstSector;
  std::vector<uint8_t> category;   // 0 data, 1 directory/BAM, 2 free, 3 read error, 4 unknown
  std::vector<int16_t> owner;
  int sectorIndex(int t, int s) const { return trackFirstSector[t] + s; }
};

// false: not a D64 (wrong size)
bool parse(const Bytes& data, Disk& d);

struct Category { const char* label; uint8_t on[3], off[3]; };
extern const Category PALETTE[5];

struct Options { int size = 2048; bool transparent = false; std::string label; bool diskName = true; const std::set<int>* highlight = nullptr; };
// RGBA (R in the low byte, straight alpha); fontFile: TTF for the label text
void render(const Disk& d, const Options& o, const std::string& fontFile, std::vector<uint32_t>& out);
bool hitTest(const Disk& d, int size, double x, double y, int& track, int& sector);

}  // namespace d64v
