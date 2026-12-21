#include "iecadapter.h"
#include "drivecode.h"
#include <chrono>
#include <thread>
#include <cstring>
#include <algorithm>

namespace iec {

const char* ADAPTERS[3] = { "DiskBuddy64", "DiskMaster64", "DumpMaster64" };
// drive identification by ROM bytes (adapted from OpenCBM)
const std::map<int, const char*> DEVICES = {
  { 0xFEB6, "CBM 2031" }, { 0xAAAA, "CBM 1540 or 1541" }, { 0xF00F, "CBM 1541-II" }, { 0xCD18, "CBM 1541C" }, { 0x10CA, "DolphinDOS 1541" },
  { 0x6F10, "SpeedDOS 1541" }, { 0x2710, "ProfDOS 1541" }, { 0x8085, "JiffyDOS 1541" }, { 0xAEEA, "64'er DOS 1541" }, { 0x180D, "Turbo 1541" },
  { 0x094C, "PrologicDOS 1541" }, { 0xFED7, "CBM 1570" }, { 0x02AC, "CBM 1571" }, { 0x01BA, "CBM 1581" }, { 0x32F0, "CBM 3040" },
  { 0xC320, "CBM 4040" }, { 0x20F8, "CBM 4040" }, { 0xF2E9, "CBM 8050" }, { 0xC866, "CBM 8250" }, { 0xC611, "CBM 8250" },
};
const std::set<int> SUPPORTED = { 0xAAAA, 0xF00F, 0xCD18, 0x10CA, 0x6F10, 0x2710, 0x8085, 0xAEEA, 0x180D, 0x094C };

enum { GETIDENT = 0x69, GETVERSION = 0x76, READTRACK = 0x72, WRITETRACK = 0x77, FORMATDISK = 0x66, READMEM = 0x6D, IEC_CMD = 0x63,
       GETSTATUS = 0x74, WRITEFAST = 0x0C, RESET = 0x0F, SETDEVICE = 0x12, BOOTLOADER = 0x62 };
enum { FASTUPLOAD = 0x0400, LOAD = 0x0500, START = 0x0503, SETTRACK18 = 0xD00E };

static const uint8_t GCR[16] = { 0x0A, 0x0B, 0x12, 0x13, 0x0E, 0x0F, 0x16, 0x17, 0x09, 0x19, 0x1A, 0x1B, 0x0D, 0x1D, 0x1E, 0x15 };
static const uint8_t GCR_DEC[32] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 8, 0, 1, 0, 12, 4, 5, 0, 0, 2, 3, 0, 15, 6, 7, 0, 9, 10, 11, 0, 13, 14, 0 };

Bytes encodeBlock(const uint8_t* data) {
  uint8_t raw[260] = {};
  raw[0] = 0x07;
  memcpy(raw + 1, data, 256);
  uint8_t parity = 0;
  for (int i = 0; i < 256; i++) parity ^= data[i];
  raw[257] = parity;
  Bytes out(325);
  for (int q = 0; q < 65; q++) {
    uint64_t acc = 0;
    for (int i = 0; i < 4; i++) { uint8_t b = raw[q * 4 + i]; acc = (acc << 5) | GCR[b >> 4]; acc = (acc << 5) | GCR[b & 15]; }
    for (int i = 0; i < 5; i++) out[q * 5 + i] = (uint8_t)((acc >> (8 * (4 - i))) & 0xFF);
  }
  return out;
}
bool decodeBlock(const uint8_t* gcr, Bytes& out) {
  uint8_t raw[260];
  for (int q = 0; q < 65; q++) {
    uint64_t acc = 0;
    for (int i = 0; i < 5; i++) acc = (acc << 8) | gcr[q * 5 + i];
    for (int i = 0; i < 4; i++) {
      int v = (int)((acc >> (10 * (3 - i))) & 0x3FF);
      raw[q * 4 + i] = (uint8_t)((GCR_DEC[v >> 5] << 4) | GCR_DEC[v & 31]);
    }
  }
  uint8_t parity = raw[257];
  out.assign(raw + 1, raw + 257);
  for (uint8_t b : out) parity ^= b;
  return parity == 0;
}
int sectorsPerTrack(int t) { return t <= 17 ? 21 : t <= 24 ? 19 : t <= 30 ? 18 : 17; }
size_t offsetOf(int t, int s) { size_t n = 0; for (int k = 1; k < t; k++) n += sectorsPerTrack(k); return (n + s) * 256; }

// order in which to read/write the sectors of a track: interleave 4, start shifted by 6 per track (like the
// Python GUIs; the command line scripts shift by 5)
std::vector<int> sectorOrder(int track, const std::vector<int>& wanted, int interleave, int trackGap) {
  int n = sectorsPerTrack(track);
  std::set<int> left(wanted.begin(), wanted.end());
  std::vector<int> order;
  int s = trackGap * (track - 1);
  while (!left.empty()) {
    s %= n;
    while (!left.count(s)) { s++; if (s >= n) s = 0; }
    order.push_back(s);
    left.erase(s);
    s += interleave;
  }
  return order;
}

static bool known(const std::string& s) { for (auto a : ADAPTERS) if (s == a) return true; return false; }
static Bytes ascii(const char* s) { return Bytes(s, s + strlen(s)); }
static Bytes cat(Bytes a, const Bytes& b) { a.insert(a.end(), b.begin(), b.end()); return a; }

void Adapter::send(int cmd, const Bytes& args) {
  Bytes b = { (uint8_t)cmd, (uint8_t)args.size() };
  b.insert(b.end(), args.begin(), args.end());
  port.write(b);
}
int Adapter::readByte(int t) { auto r = port.read(1, t ? t : timeout); return r.empty() ? -1 : r[0]; }
bool Adapter::iec(int cmd, const Bytes& args) { send(cmd, args); return readByte() == 0; }
void Adapter::bootloader() { send(BOOTLOADER); }

void Adapter::connect(const std::string& path, const std::string& preferred) {
  port.open(path, 460800);
  std::string id;
  for (int i = 0; i < 3 && !known(id); i++) {
    if (i) std::this_thread::sleep_for(std::chrono::milliseconds(400));    // the adapter may still be starting
    port.flushInput();
    send(GETIDENT);
    if (!port.readLine(id, timeout)) id.clear();
  }
  ident = id;
  kind = known(id) ? id : preferred;
  if (kind.empty()) {
    port.close();
    if (id == "TapeBuddy64" || id == "TapeDump64") throw Error("This is a " + id + ", which works with the Datasette only. Use the C64 Tape Transfer for it.");
    if (!id.empty()) throw Error("The device answered \xE2\x80\x9C" + id + "\xE2\x80\x9D, which is not a supported adapter.");
    throw Error("The device did not answer. Is it a DiskBuddy64, DiskMaster64 or DumpMaster64?");
  }
  send(GETVERSION);
  if (!port.readLine(version, timeout)) version.clear();
}

bool Adapter::setDevice(int dev) { return iec(SETDEVICE, { (uint8_t)dev }); }
std::string Adapter::status() { send(GETSTATUS); std::string s; port.readLine(s, timeout); return s; }
bool Adapter::checkDevice(int dev, std::string& st) {
  st.clear();
  if (!setDevice(dev)) return false;
  st = status();
  return !st.empty();
}
int Adapter::detectDevice(int dev) {
  if (!setDevice(dev)) return -1;
  Bytes m;
  if (!readMemory(0xFF40, 2, m) || m.size() != 2) return -1;
  int magic = m[0] | (m[1] << 8);
  if (magic == 0xAAAA) {
    Bytes t;
    int v = readMemory(0xFFFE, 2, t) && t.size() == 2 ? t[0] | (t[1] << 8) : 0xFE67;
    if (v != 0xFE67) magic = v;
  }
  return magic;
}
bool Adapter::readMemory(int addr, int size, Bytes& out) {
  out.clear();
  while (size > 0) {
    int len = std::min(256, size);
    if (!iec(READMEM, cat(ascii("M-R"), { (uint8_t)(addr & 0xFF), (uint8_t)(addr >> 8), (uint8_t)(len & 0xFF) }))) return false;
    auto d = port.read(len, timeout);
    port.read(1, timeout);              // trailing byte from the drive
    out.insert(out.end(), d.begin(), d.end());
    addr += len; size -= len;
  }
  return true;
}
bool Adapter::writeMemory(int addr, const Bytes& data) {
  for (size_t p = 0; p < data.size(); p += 32) {
    size_t n = std::min<size_t>(32, data.size() - p);
    int a = addr + (int)p;
    Bytes args = cat(ascii("M-W"), { (uint8_t)(a & 0xFF), (uint8_t)(a >> 8), (uint8_t)n });
    args.insert(args.end(), data.begin() + p, data.begin() + p + n);
    if (!iec(IEC_CMD, args)) return false;
  }
  return true;
}
bool Adapter::execute(int addr) { return iec(IEC_CMD, cat(ascii("M-E"), { (uint8_t)(addr & 0xFF), (uint8_t)(addr >> 8) })); }

bool Adapter::sendBlock(const Bytes& data) {
  if (chunked()) {
    // DiskBuddy64 asks for the next n bytes until the block is done
    size_t pos = 0;
    while (pos < data.size()) {
      int n = readByte();
      if (n <= 0) return false;
      size_t k = std::min<size_t>(n, data.size() - pos);
      port.write(data.data() + pos, k);
      pos += n;
    }
    return true;
  }
  if (readByte() != 0) return false;
  port.write(data);
  return true;
}
int Adapter::getBlock(int t, Bytes& out) {
  if (!chunked() && readByte(t) != 0) return -1;
  auto gcr = port.read(325, t);
  if (gcr.size() != 325) return -1;
  return decodeBlock(gcr.data(), out) ? 1 : 0;
}
static Bytes code(const std::string& kind, const std::string& name) {
  for (auto& c : drivecode::CODES) if (kind == c.kind && name == c.name) return Bytes(c.data, c.data + c.size);
  return {};
}
bool Adapter::upload(const std::string& name) {
  if (!writeMemory(FASTUPLOAD, code(kind, "fastupload"))) return false;
  Bytes data = code(kind, name);
  for (size_t p = 0; p < data.size(); p += 256) {
    Bytes chunk(data.begin() + p, data.begin() + std::min(data.size(), p + 256));
    int addr = LOAD + (int)p;
    if (!iec(IEC_CMD, cat(ascii("M-E"), { FASTUPLOAD & 0xFF, FASTUPLOAD >> 8, (uint8_t)(addr & 0xFF), (uint8_t)(addr >> 8), (uint8_t)(chunk.size() & 0xFF) }))) return false;
    if (chunked()) {
      send(WRITEFAST, { (uint8_t)(chunk.size() & 0xFF) });
      if (!sendBlock(chunk)) return false;
    } else {
      if (!iec(WRITEFAST, { (uint8_t)(chunk.size() & 0xFF) })) return false;
      port.write(chunk);
    }
    if (readByte() != 0) return false;
  }
  return true;
}
static Bytes startArgs(int track, const std::vector<int>& sectors) {
  Bytes a = cat(ascii("M-E"), { START & 0xFF, START >> 8, (uint8_t)track, (uint8_t)sectors.size() });
  for (int s : sectors) a.push_back((uint8_t)s);
  return a;
}
bool Adapter::startRead(int track, const std::vector<int>& sectors) { return iec(READTRACK, startArgs(track, sectors)); }
bool Adapter::startWrite(int track, const std::vector<int>& sectors) { return iec(WRITETRACK, startArgs(track, sectors)); }
bool Adapter::startFormat(int tracks, bool bump, bool clear, bool verify, const Bytes& name, const Bytes& id) {
  Bytes a = cat(ascii("M-E"), { START & 0xFF, START >> 8, (uint8_t)tracks, (uint8_t)(bump ? 1 : 0), (uint8_t)(clear ? 1 : 0), (uint8_t)(verify ? 1 : 0), 0x3A });
  a = cat(a, name);
  a.push_back(0x2C);
  a = cat(a, id);
  return iec(FORMATDISK, a);
}
// up to 3 tries; as in adapter.py, DiskBuddy64 gives up when no block arrives, the other adapters also try
// again after a reported read error
bool Adapter::readBlock(int track, int sector, Bytes& out) {
  for (int i = 0; i < 3; i++) {
    if (!startRead(track, { sector })) return false;
    int r = getBlock(4000, out);
    if (r < 0 && chunked()) return false;
    if (r == 1) return true;
  }
  return false;
}
bool Adapter::headToTrack18() { return execute(SETTRACK18); }

}  // namespace iec
