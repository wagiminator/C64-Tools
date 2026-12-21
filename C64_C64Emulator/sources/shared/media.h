// Image formats: PRG, P00, D64 (35/40/42 tracks, with error bytes), G64, T64, TAP, CRT, ZIP.
// Also GCR encoding/decoding for the 1541 drive emulation and the directory listing / file lookup
// used by the fast loader.
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include <memory>
#include <map>

namespace media {

using Bytes = std::vector<uint8_t>;
struct Disk;

int SPT(int t);
int TRACK_BYTES(int t);
int SPEED(int t);
extern const char* TYPES[5];
std::string ext(const std::string& name);
std::string petsciiToText(const Bytes& b);

struct FileEntry {
  Bytes name; int type = 0x82; int blocks = 0;
  int t = 0, s = 0; Disk* disk = nullptr;
  int dirT = 0, dirS = 0, dirOff = 0;   // directory entry (disk)
  Bytes data; bool hasData = false; bool isDirectory = false;
};

// a source of files for LOAD: disk or T64
struct Source {
  std::string kind, name;              // "disk" | "t64"
  std::vector<FileEntry> files;
  Bytes diskName, diskId;
  int free = 0;
  virtual ~Source() {}
};

struct Disk : Source {
  std::string format = "d64";
  int tracks = 35;
  Bytes sectors, errors;               // D64 layout; errors empty if none
  Bytes gcr[86]; bool hasGcr[86] = {};  // per half-track (2..85)
  int speed[86] = {};
  bool dirty = false, writeProtect = false, gcrStale = false;
  Disk() { kind = "disk"; }
  int offset(int t, int s) const;
  uint8_t* sector(int t, int s);
  void readFiles();
  Bytes fileData(const FileEntry& f);
  bool saveFile(const Bytes& nameBytes, const Bytes& data);
  void buildGcr();
  Bytes toD64();
  void syncFromGcr();
  Bytes toG64();
};

struct Tap { std::string name; int version = 1; std::vector<uint32_t> pulses; double cycles = 0; };
struct CrtChip { int type, bank, addr, size; Bytes data; };
struct Crt { std::string name, title; int type = 0, exrom = 1, game = 1; std::vector<CrtChip> chips; };

struct Image {
  std::string kind, name;              // prg | disk | t64 | tap | crt
  std::shared_ptr<Disk> disk;
  std::shared_ptr<Source> t64;
  std::shared_ptr<Tap> tap;
  std::shared_ptr<Crt> crt;
  Bytes prg;
};

// throws std::runtime_error with a readable message
Image parse(const std::string& name, const Bytes& bytes);
// ZIP archives give all supported images inside
std::vector<Image> load(const std::string& name, const Bytes& bytes);
std::shared_ptr<Disk> parseD64(const std::string& name, const Bytes& bytes);
std::shared_ptr<Disk> blankDisk(const std::string& label);
std::map<int, Bytes> decodeTrack(const Bytes& gcr, int track);

struct TapeBlock { int start, end; Bytes bytes; bool bad = false; };
bool readTapeBlock(const std::vector<uint32_t>& p, int start, TapeBlock& out);
struct TapeFile { Bytes header; int type; Bytes name; int start; Bytes data; int end; };
bool findTapeFile(const Tap& tap, int from, const Bytes& nameBytes, TapeFile& out);

Bytes directoryProgram(Source& src, const Bytes& pattern);
// returns nullptr if not found; the entry stays valid until the next call (directory) or as long as src lives
FileEntry* findFile(Source& src, const Bytes& nameBytes);

}  // namespace media
