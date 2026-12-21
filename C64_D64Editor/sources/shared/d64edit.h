// D64 disk image editing: BAM, directory and file chains. Files are placed like the 1541 DOS does it: as
// close to the directory track 18 as possible, on consecutive tracks, with a sector interleave (10 = DOS
// standard). Port of d64edit.js.
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include <stdexcept>
#include <utility>

namespace d64e {

using Bytes = std::vector<uint8_t>;
using TS = std::pair<int, int>;
extern const int DIR_TRACK, MAX_ENTRIES;
extern const char* TYPES[5];
int sectorsPerTrack(int t);

// PETSCII <-> text (upper case / graphics set; graphics as Unicode look-alikes, UTF-8)
std::string petsciiToText(const Bytes& bytes, bool full = false);
Bytes textToPetscii(const std::string& text, size_t length);
bool isPetsciiChar(const std::string& utf8ch);
std::vector<std::string> utf8Chars(const std::string& s);
int petsciiOf(const std::string& utf8ch);     // -1 if none
extern const char* GRAPHICS;                  // all graphics characters (UTF-8)

struct Error : std::runtime_error { std::string code; explicit Error(const std::string& c, const std::string& msg = "") : std::runtime_error(msg.empty() ? c : msg), code(c) {} };

struct Entry { Bytes raw; int type = 0, track = 0, sector = 0; Bytes name; int blocks = 0; };

struct Disk {
  Bytes bytes; int tracks = 35;
  std::vector<int> first; int totalSectors = 0;
  int bamExt = -1;                     // offset of the BAM for tracks 36-40
  std::vector<Entry> entries;
  std::vector<TS> dirSectors;

  Disk() {}
  Disk(Bytes b, int t);
  static Disk create(int tracks, const std::string& name, const std::string& id);
  // throws Error("size") ; notes: messages about the opened image
  static Disk open(const Bytes& data, std::vector<std::string>& notes);

  int offset(int t, int s) const { return (first[t] + s) * 256; }
  int index(int t, int s) const { return first[t] + s; }
  bool valid(int t, int s) const { return t >= 1 && t <= tracks && s >= 0 && s < sectorsPerTrack(t); }
  int allocTracks() const { return tracks == 35 ? 35 : bamExt >= 0 ? 40 : 35; }
  Bytes name() const;
  void setName(const Bytes& b);
  Bytes id() const;
  void setId(const Bytes& b);
  Bytes dosType() const;

  void detectExtendedBam();
  int bamPos(int t) const;
  bool isFree(int t, int s) const;
  void setFree(int t, int s, bool free);
  int freeOnTrack(int t) const;
  int blocksFree() const;
  int blocksTotal() const;
  int repairBam();

  struct Chain { std::vector<TS> sectors; bool ok; };
  Chain chain(int t, int s) const;
  std::vector<TS> fileSectors(const Entry& e) const;
  void loadDirectory();
  void saveDirectory();
  Bytes readFile(const Entry& e) const;
  std::vector<int> trackOrder() const;
  std::vector<TS> allocate(int n, int interleave);
  std::vector<TS> writeData(const Bytes& data, int interleave);
  void addFile(const std::string& name, int type, const Bytes& data, int interleave, int at = -1);
  void addSeparator(const std::string& name, int at = -1);
  void removeEntry(int i);
  void moveEntry(int from, int to);
  std::vector<int> sectorMap() const;   // -1 free, -2 dir/BAM, -3 used not file, >= 0 entry
  bool isFragmented(const Entry& e) const;
  bool movable(const Entry& e) const;
  struct DefragResult { int moved, kept, skipped, split; };
  DefragResult defragment(int interleave, bool eraseFree);
};

std::string listingLine(const Entry& e);
struct Import { std::string name; int type; Bytes data; };
Import importFile(const std::string& fileName, const Bytes& bytes);

}  // namespace d64e
