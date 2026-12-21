#include "chprog.h"
#include "usb.h"
#include <algorithm>
#include <chrono>
#include <thread>
#include <cstdio>

namespace chprog {

namespace {
struct Dev { const char* name; int id, codeSize, dataSize; };
const Dev DEVICES[] = {
  { "CH543", 0x1243, 14336, 256 },
  { "CH544", 0x1244, 61440, 1024 },
  { "CH545", 0x1245, 61440, 1024 },
  { "CH546", 0x1246, 32768, 1024 },
  { "CH547", 0x1247, 61440, 1024 },
  { "CH548", 0x1248, 32768, 1024 },
  { "CH549", 0x1249, 61440, 1024 },
  { "CH551", 0x1151, 10240, 128 },
  { "CH552", 0x1152, 14336, 128 },
  { "CH554", 0x1154, 14336, 128 },
  { "CH555", 0x1155, 61440, 1024 },
  { "CH556", 0x1156, 61440, 1024 },
  { "CH557", 0x1157, 61440, 1024 },
  { "CH558", 0x1158, 32768, 5120 },
  { "CH559", 0x1159, 61440, 1024 },
  { "CH563", 0x1063, 229376, 28672 },
  { "CH563", 0x1042, 229376, 28672 },
  { "CH563", 0x1043, 229376, 28672 },
  { "CH563", 0x1044, 229376, 28672 },
  { "CH563", 0x1045, 229376, 28672 },
  { "CH565", 0x1065, 458752, 32768 },
  { "CH566", 0x1066, 65536, 32768 },
  { "CH567", 0x1067, 196608, 32768 },
  { "CH568", 0x1068, 196608, 32768 },
  { "CH569", 0x1069, 458752, 32768 },
  { "CH563", 0x1163, 229376, 28672 },
  { "CH565", 0x1165, 458752, 32768 },
  { "CH567", 0x1167, 196608, 32768 },
  { "CH568", 0x1168, 196608, 32768 },
  { "CH569", 0x1169, 458752, 32768 },
  { "CH570", 0x1370, 245760, 0 },
  { "CH571", 0x1371, 196608, 32768 },
  { "CH572", 0x1372, 245760, 0 },
  { "CH573", 0x1373, 458752, 32768 },
  { "CH577", 0x1377, 131072, 2048 },
  { "CH578", 0x1358, 163840, 2048 },
  { "CH578", 0x1378, 163840, 2048 },
  { "CH579", 0x1379, 256000, 2048 },
  { "CH581", 0x1681, 196608, 32768 },
  { "CH582", 0x1682, 458752, 32768 },
  { "CH583", 0x1683, 458752, 32768 },
  { "CH584", 0x1684, 458752, 32768 },
  { "CH585", 0x1685, 458752, 32768 },
  { "CH591", 0x2291, 196608, 32768 },
  { "CH592", 0x2292, 458752, 32768 },
  { "CH643W", 0x2430, 63488, 0 },
  { "CH643Q", 0x2431, 63488, 0 },
  { "CH643L", 0x2433, 63488, 0 },
  { "CH643U", 0x2434, 63488, 0 },
  { "CH643", 0x24ff, 63488, 0 },
  { "CH32F103x6", 0x1432, 32768, 0 },
  { "CH32F103x8", 0x1433, 65536, 0 },
  { "CH32F103x8", 0x143f, 65536, 0 },
  { "CH32F103x8", 0x14ff, 65536, 0 },
  { "CH32F203VCT6", 0x1830, 262144, 0 },
  { "CH32F203RCT6", 0x1831, 262144, 0 },
  { "CH32F203CBT6", 0x1832, 131072, 0 },
  { "CH32F203RBT6", 0x1833, 131072, 0 },
  { "CH32F205RBT6", 0x1850, 131072, 0 },
  { "CH32F207VCT6", 0x1870, 262144, 0 },
  { "CH32F208WBU6", 0x1880, 491520, 0 },
  { "CH32F208RBT6", 0x1881, 131072, 0 },
  { "CH32F203C8U6", 0x2030, 65536, 0 },
  { "CH32F203C8T6", 0x2031, 65536, 0 },
  { "CH32F203K8T6", 0x2032, 65536, 0 },
  { "CH32F203C6T6", 0x2033, 32768, 0 },
  { "CH32F208WBU6", 0x2080, 491520, 0 },
  { "CH32F208RBT6", 0x2081, 131072, 0 },
  { "CH32V103x6", 0x1532, 32768, 0 },
  { "CH32V103x8", 0x1533, 65536, 0 },
  { "CH32V103x8", 0x153f, 65536, 0 },
  { "CH32V103x8", 0x15ff, 65536, 0 },
  { "CH32V203C8U6", 0x1930, 65536, 0 },
  { "CH32V203C8T6", 0x1931, 65536, 0 },
  { "CH32V203K8T6", 0x1932, 65536, 0 },
  { "CH32V203C6T6", 0x1933, 32768, 0 },
  { "CH32V203RBT6", 0x1934, 131072, 0 },
  { "CH32V203K6T6", 0x1935, 32768, 0 },
  { "CH32V203G6U6", 0x1936, 32768, 0 },
  { "CH32V203F6P6", 0x1937, 32768, 0 },
  { "CH32V203F6P6", 0x1939, 32768, 0 },
  { "CH32V203F8P6", 0x193a, 65536, 0 },
  { "CH32V203G8R6", 0x193b, 65536, 0 },
  { "CH32V203F8U6", 0x193e, 65536, 0 },
  { "CH32V208WBU6", 0x1980, 491520, 0 },
  { "CH32V208RBT6", 0x1981, 131072, 0 },
  { "CH32V208CBU6", 0x1982, 131072, 0 },
  { "CH32V208GBU6", 0x1983, 131072, 0 },
  { "CH32V303VCT6", 0x1730, 262144, 0 },
  { "CH32V303RCT6", 0x1731, 262144, 0 },
  { "CH32V303RBT6", 0x1732, 131072, 0 },
  { "CH32V303CBT6", 0x1733, 131072, 0 },
  { "CH32V305RBT6", 0x1750, 131072, 0 },
  { "CH32V305FBP6", 0x1752, 131072, 0 },
  { "CH32V305GBU6", 0x175b, 131072, 0 },
  { "CH32V307VCT6", 0x1770, 262144, 0 },
  { "CH32V307RCT6", 0x1771, 262144, 0 },
  { "CH32V307WCU6", 0x1773, 262144, 0 },
  { "CH32V317VCT6", 0x2670, 262144, 0 },
  { "CH32V317WCU6", 0x2673, 262144, 0 },
  { "CH32X033F8P6", 0x235a, 63488, 0 },
  { "CH32X035R8T6", 0x2350, 63488, 0 },
  { "CH32X035C8T6", 0x2351, 63488, 0 },
  { "CH32X035G8U6", 0x2356, 63488, 0 },
  { "CH32X035F7P6", 0x2357, 49152, 0 },
  { "CH32X035G8R6", 0x235b, 63488, 0 },
  { "CH32X035F8U6", 0x235e, 63488, 0 },
  { "CH32L103C8U6", 0x2530, 65536, 0 },
  { "CH32L103C8T6", 0x2531, 65536, 0 },
  { "CH32L103K8U6", 0x2532, 65536, 0 },
  { "CH32L103F7P6", 0x2537, 49152, 0 },
  { "CH32L103F8P6", 0x253a, 65536, 0 },
  { "CH32L103G8R6", 0x253b, 65536, 0 },
  { "CH32L103F8U6", 0x253d, 65536, 0 },
};
const int UID4[] = { 17 }, MINERASE4[] = { 16 }, LASTWRITE[] = { 16, 18, 20, 21, 22, 23, 24, 25, 32, 34, 35, 36, 37, 38 },
          WPREMOVE[] = { 20, 21, 23, 24, 25, 32, 35, 36, 37, 38 };
template <size_t N> bool in(const int (&a)[N], int v) { return std::find(a, a + N, v) != a + N; }
const int EP = 2, PACKET = 64, TIMEOUT = 5000, TIMEOUT_ERASE = 10000, TIMEOUT_REBOOT = 500, KEY_LEN = 8;
const int CODE_ERASE = 0xA4, CODE_WRITE = 0xA5, CODE_VERIFY = 0xA6, KEY_SET = 0xA3;
using Bytes = std::vector<uint8_t>;

std::string hex4(int v) { char b[16]; snprintf(b, sizeof b, "0x%04x", v); return b; }
std::string thousands(long v) {
  std::string s = std::to_string(v), o;
  int n = 0;
  for (int i = (int)s.size() - 1; i >= 0; i--) { o.insert(o.begin(), s[i]); if (++n % 3 == 0 && i > 0) o.insert(o.begin(), ','); }
  return o;
}

struct Link {
  usb::Handle h;
  void write(const Bytes& d) {
    if (h.bulkOut(EP, d.data(), (int)d.size(), TIMEOUT) != (int)d.size()) throw Error("USB write failed: " + usb::errorText(h.lastError));
  }
  Bytes read(int timeout) {
    uint8_t buf[PACKET];
    int n = h.bulkIn(EP, buf, PACKET, timeout);
    if (n <= 0) return {};
    return Bytes(buf, buf + n);
  }
  Bytes command(const Bytes& s, int timeout = TIMEOUT) { write(s); return read(timeout); }
};

struct Programmer {
  Link& link;
  const Dev* device = nullptr;
  int uidLen = 8, minErase = 8, chipType = 0, chipFamily = 0, chipId = 0, codeFlashSize = 0;
  bool lastWrite = false, wpRemove = false, unlocked = false;
  uint8_t xorKey[KEY_LEN] = {};
  std::string chipName, bootloader;
  explicit Programmer(Link& l) : link(l) {}

  static const Dev* find(int family, int type) {
    int id = (family << 8) + type;
    for (auto& d : DEVICES) if (d.id == id) return &d;
    for (auto& d : DEVICES) if (d.id == (family << 8) + 0xFF) return &d;
    return nullptr;
  }
  void detect() {
    Bytes detectCmd = { 0xA1, 0x12, 0x00, 0x52, 0x11 };
    for (char c : std::string("MCU ISP & WCH.CN")) detectCmd.push_back((uint8_t)c);
    Bytes ident = link.command(detectCmd);
    if (ident.size() != 6) throw Error("Failed to identify the chip");
    Bytes cfg = link.command({ 0xA7, 0x02, 0x00, 0x1F, 0x00 });
    if (cfg.size() != 30) throw Error("Failed to read the chip configuration");
    Bytes configData(cfg.begin() + 6, cfg.begin() + 18);
    bootloader = std::to_string(cfg[19]) + "." + std::to_string(cfg[20]) + "." + std::to_string(cfg[21]);
    chipType = ident[4]; chipFamily = ident[5];
    chipId = (chipFamily << 8) + chipType;
    device = find(chipFamily, chipType);
    if (!device) throw Error("Unsupported chip (ID: " + hex4(chipId) + ")");
    chipName = device->name;
    codeFlashSize = device->codeSize;
    if (in(UID4, chipFamily)) uidLen = 4;
    if (in(LASTWRITE, chipFamily)) lastWrite = true;
    if (in(WPREMOVE, chipFamily)) wpRemove = true;
    if (in(MINERASE4, chipFamily)) minErase = 4;
    int sum = 0;
    for (int x = 0; x < uidLen; x++) sum += cfg[22 + x];
    for (int x = 0; x < KEY_LEN - 1; x++) xorKey[x] = sum & 0xFF;
    xorKey[KEY_LEN - 1] = (sum + chipType) & 0xFF;
    sendKey();
    if (wpRemove && configData[0] == 0xFF) {
      configData[0] = 0xA5;
      Bytes c = { 0xA8, 0x0E, 0x00, 0x07, 0x00 };
      c.insert(c.end(), configData.begin(), configData.end());
      link.command(c);
      unlocked = true;
    }
    if (chipId == 0x1379) {
      configData[8] &= 0x7F;
      Bytes c = { 0xA8, 0x0E, 0x00, 0x07, 0x00 };
      c.insert(c.end(), configData.begin(), configData.end());
      link.command(c);
    }
  }
  void sendKey() {
    int sum = 0;
    for (int x = 0; x < KEY_LEN; x++) sum += xorKey[x];
    Bytes c = { (uint8_t)KEY_SET, 0x1E, 0x00 };
    c.resize(3 + 0x1E, 0);
    Bytes r = link.command(c);
    if (r.size() < 5 || r[4] != (sum & 0xFF)) throw Error("Failed to set the encryption key");
  }
  Error notEnough(size_t size) { return Error("Not enough memory (" + thousands((long)size) + " bytes, the chip has " + thousands(codeFlashSize) + " bytes)"); }
  void erase(size_t size) {
    if ((int)size > codeFlashSize) throw notEnough(size);
    int k = (int)((size + 1023) / 1024);
    if (k < minErase) k = minErase;
    Bytes r = link.command({ (uint8_t)CODE_ERASE, 0x04, 0x00, (uint8_t)(k & 0xFF), (uint8_t)(k >> 8), 0x00, 0x00 }, TIMEOUT_ERASE);
    if (r.size() < 5 || r[4] != 0x00) throw Error("Failed to erase the chip");
  }
  void writeFlash(const Bytes& data, int mode, const std::function<void(double)>& progress) {
    size_t padded = (data.size() + KEY_LEN - 1) / KEY_LEN * KEY_LEN;
    Bytes buf(padded, 0xFF);
    std::copy(data.begin(), data.end(), buf.begin());
    for (size_t x = 0; x < buf.size(); x++) buf[x] ^= xorKey[x % KEY_LEN];
    size_t rest = buf.size(), offset = 0;
    while (rest > 0) {
      size_t len = std::min<size_t>(rest, 0x38);
      Bytes c = { (uint8_t)mode, (uint8_t)(len + 5), 0, (uint8_t)(offset & 0xFF), (uint8_t)((offset >> 8) & 0xFF), (uint8_t)((offset >> 16) & 0xFF),
                  (uint8_t)((offset >> 24) & 0xFF), (uint8_t)(rest & 0xFF) };
      c.insert(c.end(), buf.begin() + offset, buf.begin() + offset + len);
      Bytes r = link.command(c);
      char at[32];
      snprintf(at, sizeof at, "offset 0x%08zx", offset);
      if (r.size() < 5) throw Error(std::string("No reply from the bootloader at ") + at);
      if (mode == CODE_WRITE) { if (r[4] != 0x00 && r[4] != 0xFE && r[4] != 0xF5) throw Error(std::string("Failed to write at ") + at); }
      else if (r[4] != 0x00) throw Error(std::string("Failed to verify at ") + at);
      offset += len;
      rest -= len;
      if (progress) progress((double)offset / buf.size());
    }
    if (lastWrite && mode == CODE_WRITE) link.command({ (uint8_t)mode, 5, 0, (uint8_t)(offset & 0xFF), (uint8_t)((offset >> 8) & 0xFF), (uint8_t)((offset >> 16) & 0xFF), (uint8_t)((offset >> 24) & 0xFF), 0x00 });
  }
  void exit() { try { link.command({ 0xA2, 0x01, 0x00, 0x01 }, TIMEOUT_REBOOT); } catch (...) {} }
};
}  // namespace

void program(const std::vector<uint8_t>& data, int waitMs, const std::function<void(const std::string&)>& check,
             const std::function<void(const std::string&)>& log, const std::function<void(double)>& progress) {
  std::string err;
  if (!usb::init(err)) throw Error(err);
  auto t0 = std::chrono::steady_clock::now();
  std::vector<usb::Device> list;
  for (;;) {
    list = usb::find({ { VID1, PID }, { VID2, PID } }, false);
    if (!list.empty()) break;
    usb::freeList(list);
    if (std::chrono::steady_clock::now() - t0 > std::chrono::milliseconds(waitMs))
      throw Error("No bootloader found. Hold BOOT while plugging the adapter in, then try again.");
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
  }
  Link link;
  bool ok = link.h.open(list[0], err);
  usb::freeList(list);
  if (!ok) throw Error("The bootloader could not be opened: " + err);
  if (!link.h.claim(0, err)) { link.h.close(); throw Error("The bootloader is in use by another program or has no WinUSB driver (Windows: install it with Zadig). " + err); }
  try {
    link.read(1);            // clear the receive buffer
    Programmer p(link);
    log("Detecting chip \xE2\x80\xA6");
    p.detect();
    log("Found " + p.chipName + " with bootloader v" + p.bootloader + ".");
    if (check) check(p.chipName);
    if (p.unlocked) log("Read protection removed.");
    log("Flashing " + thousands((long)data.size()) + " bytes to " + p.chipName + " \xE2\x80\xA6");
    p.erase(data.size());
    p.writeFlash(data, CODE_WRITE, [&](double f) { if (progress) progress(f * 0.5); });
    log("Verifying " + thousands((long)data.size()) + " bytes \xE2\x80\xA6");
    if ((int)data.size() > p.codeFlashSize) throw p.notEnough(data.size());
    p.sendKey();
    p.writeFlash(data, CODE_VERIFY, [&](double f) { if (progress) progress(0.5 + f * 0.5); });
    p.exit();
  } catch (...) {
    link.h.close();
    throw;
  }
  link.h.close();
}

}  // namespace chprog
