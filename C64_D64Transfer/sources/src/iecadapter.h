// IEC adapters DiskBuddy64, DiskMaster64 and DumpMaster64 (port of adapter.js, which follows
// software/pc/libs/adapter.py of github.com/wagiminator/C64-Collection). The adapters share one command
// set and differ in how blocks are transferred:
//   DiskBuddy64:  no status byte before a block that is read; blocks that are written are requested in chunks
//   DiskMaster64, DumpMaster64: a status byte before every block
// All calls block: use them from a worker thread.
#pragma once
#include "serialport.h"
#include <cstdint>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace iec {

using Bytes = std::vector<uint8_t>;
extern const char* ADAPTERS[3];
const int CDC_VID = 0x16C0, CDC_PID = 0x27DD;     // DiskMaster64
extern const std::map<int, const char*> DEVICES; // drive ROM magic -> model
extern const std::set<int> SUPPORTED;

struct Error : std::runtime_error { using std::runtime_error::runtime_error; };

Bytes encodeBlock(const uint8_t* data);           // 256 bytes -> 325 GCR bytes
bool decodeBlock(const uint8_t* gcr, Bytes& out); // false: checksum error
int sectorsPerTrack(int t);
size_t offsetOf(int t, int s);
std::vector<int> sectorOrder(int track, const std::vector<int>& wanted, int interleave = 4, int trackGap = 6);

class Adapter {
 public:
  sio::Port port;
  std::string kind, version, ident;
  int timeout = 1000;

  void connect(const std::string& path, const std::string& preferred);   // throws Error
  void close() { port.close(); }
  bool chunked() const { return kind == "DiskBuddy64"; }

  void send(int cmd, const Bytes& args = {});
  int readByte(int timeoutMs = 0);
  bool iec(int cmd, const Bytes& args = {});
  void bootloader();                               // DiskMaster64: restart in the CH552 bootloader

  bool setDevice(int dev);
  std::string status();
  bool checkDevice(int dev, std::string& status);
  int detectDevice(int dev);                       // drive ROM magic, -1 if none
  bool readMemory(int addr, int size, Bytes& out);
  bool writeMemory(int addr, const Bytes& data);
  bool execute(int addr);

  bool sendBlock(const Bytes& data);
  // 1: block, 0: checksum error, -1: no answer
  int getBlock(int timeoutMs, Bytes& out);
  bool upload(const std::string& name);            // fastupload the slow way, then the code fast
  bool startRead(int track, const std::vector<int>& sectors);
  bool startWrite(int track, const std::vector<int>& sectors);
  bool startFormat(int tracks, bool bump, bool clear, bool verify, const Bytes& name, const Bytes& id);
  bool readBlock(int track, int sector, Bytes& out);   // up to 3 tries
  bool headToTrack18();
};

}  // namespace iec
