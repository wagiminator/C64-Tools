#include "updi.h"
#include <chrono>
#include <thread>
#include <cstring>
#include <cstdio>
#include <algorithm>

namespace updi {

namespace {
using Clock = std::chrono::steady_clock;
long long ms(Clock::time_point t) { return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t).count(); }

const int BAUD = 230400, TIMEOUT = 1000;
enum : int {
  BREAK = 0x00, LDS = 0x00, STS = 0x40, LD = 0x20, ST = 0x60, LDCS = 0x80, STCS = 0xC0, REPEAT = 0xA0, KEY = 0xE0,
  PTR_INC = 0x04, PTR_ADDRESS = 0x08, ADDRESS_16 = 0x04, ADDRESS_24 = 0x08, DATA_8 = 0x00, DATA_16 = 0x01, DATA_24 = 0x02,
  SYNC = 0x55, ACK = 0x40, REPEAT_BYTE = 0x00,
  CS_STATUSA = 0x00, CS_CTRLA = 0x02, CS_CTRLB = 0x03,
  CTRLA_RSD_BIT = 3, CTRLA_IBDLY_BIT = 7, CTRLB_CCDETDIS_BIT = 3, CTRLB_UPDIDIS_BIT = 2,
  ASI_KEY_STATUS = 0x07, ASI_RESET_REQ = 0x08, ASI_SYS_STATUS = 0x0B,
  KEY_STATUS_CHIPERASE = 3, KEY_STATUS_NVMPROG = 4,
  SYS_STATUS_RSTSYS = 5, SYS_STATUS_NVMPROG = 3, SYS_STATUS_LOCKSTATUS = 0,
  RESET_REQ_VALUE = 0x59, MAX_REPEAT = 0x100, READ_BLOCK = 256,
  KEY_SIB = 0x04, KEY_KEY = 0x00, KEY_64 = 0x00, SIB_32BYTES = 0x02,
  NVMCTRL_CTRLA = 0x00, NVM_BUSY_MASK = 0x03,
  V0_DATAL = 0x06, V0_ADDRL = 0x08, V0_ADDRH = 0x09,
  V0_WRITE_PAGE = 0x01, V0_PAGE_BUFFER_CLR = 0x04, V0_CHIP_ERASE = 0x05, V0_WRITE_FUSE = 0x07,
  NOCMD = 0x00, FLASH_WRITE = 0x02, FLASH_PAGE_WRITE = 0x04, FLASH_PAGE_BUFFER_CLEAR = 0x0F,
  EEPROM_ERASE_WRITE = 0x13, EEPROM_PAGE_ERASE_WRITE = 0x15, EEPROM_PAGE_BUFFER_CLEAR = 0x1F, CHIP_ERASE = 0x20,
};
const int NVMCTRL = 0x1000;
const char* KEY_NVM = "NVMProg ";
const char* KEY_CHIPERASE = "NVMErase";

const Family FAMILIES[] = {
  { "tiny0", 0x008000, 0x1100, 0x1280, {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10}, 5,12,2,{1} },
  { "tiny1", 0x008000, 0x1100, 0x1280, {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10}, 5,12,2,{1} },
  { "tiny1-auto", 0x008000, 0x1100, 0x1280, {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10}, 5,12,2,{1} },
  { "tiny2", 0x008000, 0x1100, 0x1280, {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10}, 5,12,2,{1, 3} },
  { "mega0", 0x004000, 0x1100, 0x1280, {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10}, -1,0,0,{} },
  { "DA", 0x800000, 0x1100, 0x1050, {0, 1, 2, 5, 6, 7, 8}, -1,0,0,{} },
  { "DA-S", 0x800000, 0x1100, 0x1050, {0, 1, 2, 5, 6, 7, 8, 10}, -1,0,0,{} },
  { "DB", 0x800000, 0x1100, 0x1050, {0, 1, 2, 5, 6, 7, 8}, -1,0,0,{} },
  { "DD", 0x800000, 0x1100, 0x1050, {0, 1, 2, 5, 6, 7, 8}, 5,16,4,{1} },
  { "DU", 0x800000, 0x1080, 0x1050, {0, 1, 2, 5, 6, 7, 8, 10}, 5,16,4,{1} },
  { "EA", 0x800000, 0x1100, 0x1050, {0, 1, 2, 5, 6, 7, 8}, 5,16,4,{1} },
  { "EB", 0x800000, 0x1080, 0x1050, {0, 1, 2, 5, 6, 7, 8, 10}, 5,16,4,{1} },
  { "EC", 0x800000, 0x1080, 0x1050, {0, 1, 2, 5, 6, 7, 8, 10}, 5,16,4,{1} },
  { "LA", 0x800000, 0x1080, 0x1050, {0, 1, 2, 3, 4, 5, 6, 7, 8, 10}, 3,2,1,{1} },
  { "SD", 0x800000, 0x1080, 0x1050, {0, 1, 5, 6, 7, 8, 10}, -1,0,0,{} },
};
const Device DEVICES[] = {
  { "ATtiny202", 0x1E9123, "tiny0", 0x00800, 0x040 },
  { "ATtiny204", 0x1E9122, "tiny0", 0x00800, 0x040 },
  { "ATtiny402", 0x1E9227, "tiny0", 0x01000, 0x040 },
  { "ATtiny404", 0x1E9226, "tiny0", 0x01000, 0x040 },
  { "ATtiny406", 0x1E9225, "tiny0", 0x01000, 0x040 },
  { "ATtiny804", 0x1E9325, "tiny0", 0x02000, 0x040 },
  { "ATtiny806", 0x1E9324, "tiny0", 0x02000, 0x040 },
  { "ATtiny807", 0x1E9323, "tiny0", 0x02000, 0x040 },
  { "ATtiny1604", 0x1E9425, "tiny0", 0x04000, 0x040 },
  { "ATtiny1606", 0x1E9424, "tiny0", 0x04000, 0x040 },
  { "ATtiny1607", 0x1E9423, "tiny0", 0x04000, 0x040 },
  { "ATtiny212", 0x1E9121, "tiny1", 0x00800, 0x040 },
  { "ATtiny214", 0x1E9120, "tiny1", 0x00800, 0x040 },
  { "ATtiny412", 0x1E9223, "tiny1", 0x01000, 0x040 },
  { "ATtiny414", 0x1E9222, "tiny1", 0x01000, 0x040 },
  { "ATtiny416", 0x1E9221, "tiny1", 0x01000, 0x040 },
  { "ATtiny417", 0x1E9220, "tiny1", 0x01000, 0x040 },
  { "ATtiny814", 0x1E9322, "tiny1", 0x02000, 0x040 },
  { "ATtiny816", 0x1E9321, "tiny1", 0x02000, 0x040 },
  { "ATtiny817", 0x1E9320, "tiny1", 0x02000, 0x040 },
  { "ATtiny1614", 0x1E9422, "tiny1", 0x04000, 0x040 },
  { "ATtiny1616", 0x1E9421, "tiny1", 0x04000, 0x040 },
  { "ATtiny1617", 0x1E9420, "tiny1", 0x04000, 0x040 },
  { "ATtiny3216", 0x1E9521, "tiny1", 0x08000, 0x080 },
  { "ATtiny3217", 0x1E9522, "tiny1", 0x08000, 0x080 },
  { "ATtiny416auto", 0x1E9228, "tiny1-auto", 0x01000, 0x040 },
  { "ATtiny424", 0x1E922C, "tiny2", 0x01000, 0x040 },
  { "ATtiny426", 0x1E922B, "tiny2", 0x01000, 0x040 },
  { "ATtiny427", 0x1E922A, "tiny2", 0x01000, 0x040 },
  { "ATtiny824", 0x1E9329, "tiny2", 0x02000, 0x040 },
  { "ATtiny826", 0x1E9328, "tiny2", 0x02000, 0x040 },
  { "ATtiny827", 0x1E9327, "tiny2", 0x02000, 0x040 },
  { "ATtiny1624", 0x1E942A, "tiny2", 0x04000, 0x040 },
  { "ATtiny1626", 0x1E9429, "tiny2", 0x04000, 0x040 },
  { "ATtiny1627", 0x1E9428, "tiny2", 0x04000, 0x040 },
  { "ATtiny3224", 0x1E9528, "tiny2", 0x08000, 0x080 },
  { "ATtiny3226", 0x1E9527, "tiny2", 0x08000, 0x080 },
  { "ATtiny3227", 0x1E9526, "tiny2", 0x08000, 0x080 },
  { "ATmega808", 0x1E9326, "mega0", 0x02000, 0x040 },
  { "ATmega809", 0x1E932A, "mega0", 0x02000, 0x040 },
  { "ATmega1608", 0x1E9427, "mega0", 0x04000, 0x040 },
  { "ATmega1609", 0x1E9426, "mega0", 0x04000, 0x040 },
  { "ATmega3208", 0x1E9530, "mega0", 0x08000, 0x080 },
  { "ATmega3209", 0x1E9531, "mega0", 0x08000, 0x080 },
  { "ATmega4808", 0x1E9650, "mega0", 0x0C000, 0x080 },
  { "ATmega4809", 0x1E9651, "mega0", 0x0C000, 0x080 },
  { "AVR32DA28", 0x1E9534, "DA", 0x08000, 0x200 },
  { "AVR32DA32", 0x1E9533, "DA", 0x08000, 0x200 },
  { "AVR32DA48", 0x1E9532, "DA", 0x08000, 0x200 },
  { "AVR64DA28", 0x1E9615, "DA", 0x10000, 0x200 },
  { "AVR64DA32", 0x1E9614, "DA", 0x10000, 0x200 },
  { "AVR64DA48", 0x1E9613, "DA", 0x10000, 0x200 },
  { "AVR64DA64", 0x1E9612, "DA", 0x10000, 0x200 },
  { "AVR128DA28", 0x1E970A, "DA", 0x20000, 0x200 },
  { "AVR128DA32", 0x1E9709, "DA", 0x20000, 0x200 },
  { "AVR128DA48", 0x1E9708, "DA", 0x20000, 0x200 },
  { "AVR128DA64", 0x1E9707, "DA", 0x20000, 0x200 },
  { "AVR32DA28S", 0x1E9572, "DA-S", 0x08000, 0x200 },
  { "AVR32DA32S", 0x1E9571, "DA-S", 0x08000, 0x200 },
  { "AVR32DA48S", 0x1E9570, "DA-S", 0x08000, 0x200 },
  { "AVR64DA28S", 0x1E962E, "DA-S", 0x10000, 0x200 },
  { "AVR64DA32S", 0x1E962D, "DA-S", 0x10000, 0x200 },
  { "AVR64DA48S", 0x1E962C, "DA-S", 0x10000, 0x200 },
  { "AVR64DA64S", 0x1E962B, "DA-S", 0x10000, 0x200 },
  { "AVR128DA28S", 0x1E9712, "DA-S", 0x20000, 0x200 },
  { "AVR128DA32S", 0x1E9711, "DA-S", 0x20000, 0x200 },
  { "AVR128DA48S", 0x1E9710, "DA-S", 0x20000, 0x200 },
  { "AVR128DA64S", 0x1E970F, "DA-S", 0x20000, 0x200 },
  { "AVR32DB28", 0x1E9537, "DB", 0x08000, 0x200 },
  { "AVR32DB32", 0x1E9536, "DB", 0x08000, 0x200 },
  { "AVR32DB48", 0x1E9535, "DB", 0x08000, 0x200 },
  { "AVR64DB28", 0x1E9619, "DB", 0x10000, 0x200 },
  { "AVR64DB32", 0x1E9618, "DB", 0x10000, 0x200 },
  { "AVR64DB48", 0x1E9617, "DB", 0x10000, 0x200 },
  { "AVR64DB64", 0x1E9616, "DB", 0x10000, 0x200 },
  { "AVR128DB28", 0x1E970E, "DB", 0x20000, 0x200 },
  { "AVR128DB32", 0x1E970D, "DB", 0x20000, 0x200 },
  { "AVR128DB48", 0x1E970C, "DB", 0x20000, 0x200 },
  { "AVR128DB64", 0x1E970B, "DB", 0x20000, 0x200 },
  { "AVR16DD14", 0x1E9434, "DD", 0x04000, 0x200 },
  { "AVR16DD20", 0x1E9433, "DD", 0x04000, 0x200 },
  { "AVR16DD28", 0x1E9432, "DD", 0x04000, 0x200 },
  { "AVR16DD32", 0x1E9431, "DD", 0x04000, 0x200 },
  { "AVR32DD14", 0x1E953B, "DD", 0x08000, 0x200 },
  { "AVR32DD20", 0x1E953A, "DD", 0x08000, 0x200 },
  { "AVR32DD28", 0x1E9539, "DD", 0x08000, 0x200 },
  { "AVR32DD32", 0x1E9538, "DD", 0x08000, 0x200 },
  { "AVR64DD14", 0x1E961D, "DD", 0x10000, 0x200 },
  { "AVR64DD20", 0x1E961C, "DD", 0x10000, 0x200 },
  { "AVR64DD28", 0x1E961B, "DD", 0x10000, 0x200 },
  { "AVR64DD32", 0x1E961A, "DD", 0x10000, 0x200 },
  { "AVR16DU14", 0x1E943B, "DU", 0x04000, 0x200 },
  { "AVR16DU20", 0x1E943A, "DU", 0x04000, 0x200 },
  { "AVR16DU28", 0x1E9439, "DU", 0x04000, 0x200 },
  { "AVR16DU32", 0x1E9438, "DU", 0x04000, 0x200 },
  { "AVR32DU14", 0x1E954F, "DU", 0x08000, 0x200 },
  { "AVR32DU20", 0x1E954E, "DU", 0x08000, 0x200 },
  { "AVR32DU28", 0x1E9540, "DU", 0x08000, 0x200 },
  { "AVR32DU32", 0x1E953F, "DU", 0x08000, 0x200 },
  { "AVR64DU28", 0x1E9622, "DU", 0x10000, 0x200 },
  { "AVR64DU32", 0x1E9621, "DU", 0x10000, 0x200 },
  { "AVR8EA28", 0x1E932C, "EA", 0x02000, 0x040 },
  { "AVR8EA32", 0x1E932B, "EA", 0x02000, 0x040 },
  { "AVR16EA28", 0x1E9437, "EA", 0x04000, 0x040 },
  { "AVR16EA32", 0x1E9436, "EA", 0x04000, 0x040 },
  { "AVR16EA48", 0x1E9435, "EA", 0x04000, 0x040 },
  { "AVR32EA28", 0x1E953E, "EA", 0x08000, 0x040 },
  { "AVR32EA32", 0x1E953D, "EA", 0x08000, 0x040 },
  { "AVR32EA48", 0x1E953C, "EA", 0x08000, 0x040 },
  { "AVR64EA28", 0x1E9620, "EA", 0x10000, 0x080 },
  { "AVR64EA32", 0x1E961F, "EA", 0x10000, 0x080 },
  { "AVR64EA48", 0x1E961E, "EA", 0x10000, 0x080 },
  { "AVR16EB14", 0x1E9449, "EB", 0x04000, 0x040 },
  { "AVR16EB20", 0x1E9440, "EB", 0x04000, 0x040 },
  { "AVR16EB28", 0x1E943F, "EB", 0x04000, 0x040 },
  { "AVR16EB32", 0x1E943E, "EB", 0x04000, 0x040 },
  { "AVR32EB14", 0x1E952D, "EB", 0x08000, 0x040 },
  { "AVR32EB20", 0x1E952C, "EB", 0x08000, 0x040 },
  { "AVR32EB28", 0x1E952B, "EB", 0x08000, 0x040 },
  { "AVR32EB32", 0x1E952A, "EB", 0x08000, 0x040 },
  { "AVR64EC28", 0x1E962A, "EC", 0x10000, 0x080 },
  { "AVR64EC48", 0x1E9628, "EC", 0x10000, 0x080 },
  { "AVR16LA14", 0x1E9454, "LA", 0x04000, 0x040 },
  { "AVR16LA20", 0x1E9453, "LA", 0x04000, 0x040 },
  { "AVR16LA28", 0x1E9452, "LA", 0x04000, 0x040 },
  { "AVR16LA32", 0x1E9451, "LA", 0x04000, 0x040 },
  { "AVR32LA14", 0x1E9529, "LA", 0x08000, 0x040 },
  { "AVR32LA20", 0x1E9560, "LA", 0x08000, 0x040 },
  { "AVR32LA28", 0x1E9559, "LA", 0x08000, 0x040 },
  { "AVR32LA32", 0x1E9558, "LA", 0x08000, 0x040 },
  { "AVR32SD20", 0x1E9554, "SD", 0x08000, 0x200 },
  { "AVR32SD28", 0x1E9553, "SD", 0x08000, 0x200 },
  { "AVR32SD32", 0x1E9552, "SD", 0x08000, 0x200 },
};
// NVM controller version -> [status register, error mask]
bool nvmParams(char v, int& status, int& mask) {
  switch (v) {
    case '0': status = 0x02; mask = 0x04; return true;
    case '2': status = 0x02; mask = 0x30; return true;
    case '3': case '4': case '5': status = 0x06; mask = 0x70; return true;
    case '6': status = 0x07; mask = 0x70; return true;
  }
  return false;
}
bool pageOriented(char v) { return v == '3' || v == '5'; }
std::string hexs(int v, int n) { char b[16]; snprintf(b, sizeof b, "0x%0*X", n, v); return b; }
}  // namespace

void Programmer::openMain(const std::string& path) { port_.open(path, BAUD, sio::EVEN, 2); }
void Programmer::doubleBreak() {
  port_.reconfigure(300, sio::NONE, 1);
  uint8_t b[2] = { BREAK, BREAK };
  port_.write(b, 2);
  port_.read(2, TIMEOUT);
  std::this_thread::sleep_for(std::chrono::milliseconds(10));
  port_.reconfigure(BAUD, sio::EVEN, 2);
  port_.flushInput();
}
void Programmer::send(const std::vector<uint8_t>& b) {
  port_.write(b);
  port_.read(b.size(), TIMEOUT);       // echo
}
std::vector<uint8_t> Programmer::receive(size_t n) { return port_.read(n, TIMEOUT); }
std::vector<uint8_t> Programmer::addr(int a) const {
  if (addr24_) return { (uint8_t)(a & 0xFF), (uint8_t)((a >> 8) & 0xFF), (uint8_t)((a >> 16) & 0xFF) };
  return { (uint8_t)(a & 0xFF), (uint8_t)((a >> 8) & 0xFF) };
}
int Programmer::asize() const { return addr24_ ? ADDRESS_24 : ADDRESS_16; }
int Programmer::ldcs(int a) {
  send({ SYNC, (uint8_t)(LDCS | (a & 0x0F)) });
  auto r = receive(1);
  return r.size() == 1 ? r[0] : 0;
}
void Programmer::stcs(int a, int v) { send({ SYNC, (uint8_t)(STCS | (a & 0x0F)), (uint8_t)v }); }
void Programmer::ack(const char* what) {
  auto r = receive(1);
  if (r.size() != 1 || r[0] != ACK) throw Error(std::string("Failed to communicate with device (") + what + ")");
}
static std::vector<uint8_t> cat(std::vector<uint8_t> a, const std::vector<uint8_t>& b) { a.insert(a.end(), b.begin(), b.end()); return a; }
int Programmer::ld(int a) {
  send(cat({ SYNC, (uint8_t)(LDS | asize() | DATA_8) }, addr(a)));
  auto r = receive(1);
  if (r.size() != 1) throw Error("Failed to communicate with device (ld)");
  return r[0];
}
void Programmer::st(int a, int v) {
  send(cat({ SYNC, (uint8_t)(STS | asize() | DATA_8) }, addr(a)));
  ack("st");
  send({ (uint8_t)(v & 0xFF) });
  ack("st");
}
void Programmer::st16(int a, int v) {
  send(cat({ SYNC, (uint8_t)(STS | asize() | DATA_16) }, addr(a)));
  ack("st16");
  send({ (uint8_t)(v & 0xFF), (uint8_t)((v >> 8) & 0xFF) });
  ack("st16");
}
std::vector<uint8_t> Programmer::ldPtrInc(int n) {
  send({ SYNC, LD | PTR_INC | DATA_8 });
  auto r = receive(n);
  if ((int)r.size() != n) throw Error("Failed to communicate with device (ld_ptr_inc)");
  return r;
}
std::vector<uint8_t> Programmer::ldPtrInc16(int words) {
  send({ SYNC, LD | PTR_INC | DATA_16 });
  auto r = receive(words << 1);
  if ((int)r.size() != words << 1) throw Error("Failed to communicate with device (ld_ptr_inc16)");
  return r;
}
void Programmer::stPtr(int a) {
  send(cat({ SYNC, (uint8_t)(ST | PTR_ADDRESS | (addr24_ ? DATA_24 : DATA_16)) }, addr(a)));
  ack("st_ptr");
}
void Programmer::stPtrInc16(const std::vector<uint8_t>& data) {
  int on = 1 << CTRLA_IBDLY_BIT, off = on | (1 << CTRLA_RSD_BIT);
  stcs(CS_CTRLA, off);
  send({ SYNC, ST | PTR_INC | DATA_16 });
  send(data);
  stcs(CS_CTRLA, on);
}
void Programmer::repeat(int n) {
  if (n < 1 || n > MAX_REPEAT) throw Error("Invalid repeat count");
  send({ SYNC, REPEAT | REPEAT_BYTE, (uint8_t)((n - 1) & 0xFF) });
}
void Programmer::key(const char* k) {
  send({ SYNC, KEY | KEY_KEY | KEY_64 });
  std::vector<uint8_t> r;
  for (int i = 7; i >= 0; i--) r.push_back((uint8_t)k[i]);
  send(r);
}
bool Programmer::readSib(std::string& sib) {
  send({ SYNC, KEY | KEY_SIB | SIB_32BYTES });
  auto r = receive(32);
  for (uint8_t b : r) if (b > 0x7F) return false;
  sib.assign(r.begin(), r.end());
  return sib.size() >= 19 && sib.substr(8, 2) == "P:";
}
void Programmer::reset(bool apply) { stcs(ASI_RESET_REQ, apply ? RESET_REQ_VALUE : 0x00); }
bool Programmer::inProgMode() { return ldcs(ASI_SYS_STATUS) & (1 << SYS_STATUS_NVMPROG); }
bool Programmer::waitUnlocked(int t) {
  auto t0 = Clock::now();
  while (ms(t0) <= t) if (!(ldcs(ASI_SYS_STATUS) & (1 << SYS_STATUS_LOCKSTATUS))) return true;
  return false;
}
struct LockedError : Error { using Error::Error; };
void Programmer::enterProgMode() {
  if (inProgMode()) return;
  reset(true);
  key(KEY_NVM);
  if (!(ldcs(ASI_KEY_STATUS) & (1 << KEY_STATUS_NVMPROG))) { reset(false); throw Error("Key not accepted"); }
  reset(true);
  reset(false);
  if (!waitUnlocked(100)) throw LockedError("Failed to enter NVM programming mode: device is locked");
  auto t0 = Clock::now();
  while (!inProgMode()) if (ms(t0) > 500) throw Error("Failed to enter NVM programming mode");
}
void Programmer::eraseByKey() {
  key(KEY_CHIPERASE);
  if (!(ldcs(ASI_KEY_STATUS) & (1 << KEY_STATUS_CHIPERASE))) throw Error("Key not accepted");
  reset(true);
  reset(false);
  if (!waitUnlocked(500)) throw Error("Failed to chip erase using key");
}
void Programmer::initLink() {
  stcs(CS_CTRLB, 1 << CTRLB_CCDETDIS_BIT);
  stcs(CS_CTRLA, 1 << CTRLA_IBDLY_BIT);
}
void Programmer::connect(const std::string& path) {
  path_ = path;
  openMain(path);
  try {
    doubleBreak();
    initLink();
    if (ldcs(CS_STATUSA) == 0) throw Error("No chip answers on UPDI. Check the wiring (TX and RX joined through a resistor to UPDI, GND, power).");
    if (ldcs(ASI_SYS_STATUS) & (1 << SYS_STATUS_RSTSYS)) reset(false);
    std::string sib;
    if (!readSib(sib)) throw Error("The chip sent no valid System Information Block");
    nvm_ = sib[10];
    int s, m;
    if (!nvmParams(nvm_, s, m)) throw Error(std::string("Unsupported NVM controller version P:") + nvm_);
    addr24_ = nvm_ != '0';
    try { enterProgMode(); } catch (const LockedError&) { locked_ = true; }
  } catch (...) {
    port_.close();
    throw;
  }
}
void Programmer::unlock() {
  eraseByKey();
  initLink();
  enterProgMode();
  locked_ = false;
}
void Programmer::exit() {
  try {
    reset(true);
    reset(false);
    stcs(CS_CTRLB, (1 << CTRLB_UPDIDIS_BIT) | (1 << CTRLB_CCDETDIS_BIT));
  } catch (...) {}
  port_.close();
}
std::vector<uint8_t> Programmer::readData(int a, int size) {
  if (size > MAX_REPEAT) throw Error("Can't read that many bytes in one go");
  stPtr(a);
  if (size > 1) repeat(size);
  return ldPtrInc(size);
}
std::vector<uint8_t> Programmer::readDataWords(int a, int words) {
  if (words > MAX_REPEAT) throw Error("Can't read that many words in one go");
  stPtr(a);
  if (words > 1) repeat(words);
  return ldPtrInc16(words);
}
void Programmer::writeDataWords(int a, const std::vector<uint8_t>& data) {
  if (data.size() == 2) { st16(a, data[0] + (data[1] << 8)); return; }
  if ((int)data.size() > MAX_REPEAT << 1) throw Error("Invalid data length");
  stPtr(a);
  repeat((int)data.size() >> 1);
  stPtrInc16(data);
}
const Device& Programmer::detect() {
  std::vector<int> cand = (nvm_ == '0' || nvm_ == '2' || nvm_ == '3') ? std::vector<int>{ 0x1100, 0x1080 } : std::vector<int>{ 0x1080, 0x1100 };
  int first = -1;
  for (int a : cand) {
    auto sig = readData(a, 3);
    int id = (sig[0] << 16) | (sig[1] << 8) | sig[2];
    if (first < 0) first = id;
    for (auto& d : DEVICES) {
      if (d.id != id) continue;
      for (auto& f : FAMILIES) {
        if (strcmp(f.name, d.family) || f.sigrow != a) continue;
        family_ = &f;
        flashSize_ = d.flashSize;
        pageSize_ = d.pageSize;
        return d;
      }
    }
  }
  throw Error("Unknown or unsupported device (ID " + hexs(first, 6) + ")");
}
void Programmer::waitNvmReady(const char* when, bool clear) {
  int statusReg = 0x02, errorMask = 0x04;
  nvmParams(nvm_, statusReg, errorMask);
  auto t0 = Clock::now();
  std::string result = std::string("Timeout waiting for NVM controller ") + when;
  bool ok = false;
  while (ms(t0) <= 10000) {
    int s = ld(NVMCTRL + statusReg);
    if (s & errorMask) { result = "NVM controller error (STATUS " + hexs(s, 2) + ") " + when; break; }
    if (!(s & NVM_BUSY_MASK)) { ok = true; break; }
  }
  if (clear) nvmCommand(NOCMD);
  if (!ok) throw Error(result);
}
void Programmer::nvmCommand(int cmd) { st(NVMCTRL + NVMCTRL_CTRLA, cmd); }
void Programmer::erase() {
  waitNvmReady("before chip erase");
  if (nvm_ == '0') { nvmCommand(V0_CHIP_ERASE); waitNvmReady("after chip erase"); }
  else { nvmCommand(CHIP_ERASE); waitNvmReady("after chip erase", true); }
}
void Programmer::writePage(int a, const std::vector<uint8_t>& page) {
  if (nvm_ == '0') {
    waitNvmReady("before page buffer clear");
    nvmCommand(V0_PAGE_BUFFER_CLR);
    waitNvmReady("after page buffer clear");
    writeDataWords(a, page);
    nvmCommand(V0_WRITE_PAGE);
    waitNvmReady("after page write");
  } else if (pageOriented(nvm_)) {
    waitNvmReady("before page buffer clear");
    nvmCommand(FLASH_PAGE_BUFFER_CLEAR);
    waitNvmReady("after page buffer clear");
    writeDataWords(a, page);
    nvmCommand(FLASH_PAGE_WRITE);
    waitNvmReady("after page write", true);
  } else {
    waitNvmReady("before flash write");
    nvmCommand(FLASH_WRITE);
    writeDataWords(a, page);
    waitNvmReady("after flash write", true);
  }
}
void Programmer::flashData(const std::vector<uint8_t>& data, const std::function<void(double)>& progress) {
  if ((int)data.size() > flashSize_) throw Error("Not enough memory");
  size_t len = (data.size() + pageSize_ - 1) / pageSize_ * pageSize_;
  std::vector<uint8_t> buf(len, 0xFF);
  std::copy(data.begin(), data.end(), buf.begin());
  for (size_t off = 0; off < len; off += pageSize_) {
    writePage(family_->flashStart + (int)off, std::vector<uint8_t>(buf.begin() + off, buf.begin() + off + pageSize_));
    if (progress) progress(std::min(1.0, (double)(off + pageSize_) / len));
  }
}
void Programmer::verifyData(const std::vector<uint8_t>& data, const std::function<void(double)>& progress) {
  if ((int)data.size() > flashSize_) throw Error("Not enough memory");
  int size = (int)data.size(), a = family_->flashStart, end = a + size, pos = 0;
  std::vector<uint8_t> out(size);
  while (a < end) {
    int words = std::min((int)READ_BLOCK, end - a + 1) >> 1;
    auto r = readDataWords(a, words);
    for (int i = 0; i < (int)r.size() && pos + i < size; i++) out[pos + i] = r[i];
    pos += words << 1;
    a += words << 1;
    if (progress) progress(std::min(1.0, (double)pos / size));
  }
  for (int i = 0; i < size; i++) if (out[i] != data[i]) throw Error("Flash verification failure at address " + hexs(i, 4));
}
int Programmer::readFuse(int n) { return ld(family_->fuses + n); }
void Programmer::setFuse(int n, int value) {
  int a = family_->fuses + n;
  if (nvm_ == '0') {
    waitNvmReady("before fuse write");
    st(NVMCTRL + V0_ADDRL, a & 0xFF);
    st(NVMCTRL + V0_ADDRH, (a >> 8) & 0xFF);
    st(NVMCTRL + V0_DATAL, value & 0xFF);
    nvmCommand(V0_WRITE_FUSE);
    waitNvmReady("after fuse write");
  } else if (pageOriented(nvm_)) {
    waitNvmReady("before fuse write");
    nvmCommand(EEPROM_PAGE_BUFFER_CLEAR);
    waitNvmReady("after page buffer clear");
    st(a, value);
    nvmCommand(EEPROM_PAGE_ERASE_WRITE);
    waitNvmReady("after fuse write", true);
  } else {
    waitNvmReady("before fuse write");
    nvmCommand(EEPROM_ERASE_WRITE);
    st(a, value);
    waitNvmReady("after fuse write", true);
  }
}
void Programmer::verifyFuse(int n, int v) { if (readFuse(n) != v) throw Error("Fuse " + std::to_string(n) + " verification failure"); }

}  // namespace updi
