// Serial UPDI programmer for AVRs with UPDI (tinyAVR 0/1/2, megaAVR 0, AVR Dx/Ex/Lx/Sx): the USB-to-serial
// converter's TX and RX are joined to the UPDI pin, so every byte sent comes back as an echo. UPDI runs at
// 230400 baud 8E2; a double break at 300 baud resets the UPDI port first. Port of updi.js (megaupdi.py by
// Stefan Wagner, MIT License, github.com/wagiminator/MCU-Flash-Tools). Flash and fuses only.
// All calls block; use them from a worker thread. Errors throw updi::Error.
#pragma once
#include "serialport.h"
#include <functional>
#include <stdexcept>
#include <string>
#include <vector>

namespace updi {

struct Error : std::runtime_error { using std::runtime_error::runtime_error; };
struct Family { const char* name; int flashStart, sigrow, fuses; std::vector<int> fuseList; int pinFuse, pinMask, pinShift; std::vector<int> pinValues; };
struct Device { const char* name; int id; const char* family; int flashSize, pageSize; };

class Programmer {
 public:
  explicit Programmer(sio::Port& port) : port_(port) {}
  void connect(const std::string& path);       // opens the port; sets locked() if the chip is locked
  bool locked() const { return locked_; }
  void unlock();                               // chip erase by key
  const Device& detect();
  int flashSize() const { return flashSize_; }
  void erase();
  void flashData(const std::vector<uint8_t>& data, const std::function<void(double)>& progress = nullptr);
  void verifyData(const std::vector<uint8_t>& data, const std::function<void(double)>& progress = nullptr);
  int readFuse(int n);
  void setFuse(int n, int value);
  void verifyFuse(int n, int value);
  void exit();                                 // resets the chip and closes the port

 private:
  void openMain(const std::string& path);
  void doubleBreak();
  void send(const std::vector<uint8_t>& b);
  std::vector<uint8_t> receive(size_t n);
  std::vector<uint8_t> addr(int a) const;
  int asize() const;
  int ldcs(int a);
  void stcs(int a, int v);
  void ack(const char* what);
  int ld(int a);
  void st(int a, int v);
  void st16(int a, int v);
  std::vector<uint8_t> ldPtrInc16(int words);
  std::vector<uint8_t> ldPtrInc(int n);
  void stPtr(int a);
  void stPtrInc16(const std::vector<uint8_t>& data);
  void repeat(int n);
  void key(const char* k);
  bool readSib(std::string& sib);
  void reset(bool apply);
  bool inProgMode();
  bool waitUnlocked(int ms);
  void enterProgMode();
  void eraseByKey();
  void initLink();
  std::vector<uint8_t> readData(int a, int size);
  std::vector<uint8_t> readDataWords(int a, int words);
  void writeDataWords(int a, const std::vector<uint8_t>& data);
  void waitNvmReady(const char* when, bool clear = false);
  void nvmCommand(int cmd);
  void writePage(int a, const std::vector<uint8_t>& page);

  sio::Port& port_;
  std::string path_;
  bool addr24_ = false, locked_ = false;
  char nvm_ = '0';
  const Family* family_ = nullptr;
  int flashSize_ = 0x800, pageSize_ = 64;
};

}  // namespace updi
