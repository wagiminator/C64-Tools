// Serial ports (USB-to-serial adapters such as the CH340 of the C64 adapters) for Linux, Windows and macOS.
// Blocking calls with timeouts, like pySerial; use them from a worker thread, not from the UI.
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include <deque>

namespace sio {

struct PortInfo {
  std::string path;         // /dev/ttyUSB0, COM3, /dev/cu.wchusbserial1420
  std::string description;  // product or friendly name
  int vid = -1, pid = -1;   // -1 if unknown
};
// all serial ports; with vid/pid only the matching ones (macOS: ports whose name suggests a USB adapter
// are included when the IDs cannot be read)
std::vector<PortInfo> list(int vid = -1, int pid = -1);

enum Parity { NONE, EVEN };

class Port {
 public:
  Port() {}
  ~Port() { close(); }
  Port(const Port&) = delete;
  Port& operator=(const Port&) = delete;

  // throws std::runtime_error with a readable message
  void open(const std::string& path, int baud, Parity parity = NONE, int stopBits = 1);
  void reconfigure(int baud, Parity parity, int stopBits);   // keeps the port open
  void close();
  bool isOpen() const;
  const std::string& path() const { return path_; }

  // up to n bytes; waits at most timeoutMs for them (may return fewer)
  std::vector<uint8_t> read(size_t n, int timeoutMs);
  // up to and including "\n"; the line without line endings, or false on timeout
  bool readLine(std::string& line, int timeoutMs);
  void write(const uint8_t* data, size_t n);
  void write(const std::vector<uint8_t>& d) { write(d.data(), d.size()); }
  void flushInput();
  void unread(const uint8_t* data, size_t n);     // put bytes back in front of the input
  size_t available();                             // bytes that can be read right now
  void setSignals(bool dtr, bool rts);
  bool disconnected() const { return gone_; }     // the device was unplugged

 private:
  size_t readRaw(uint8_t* buf, size_t n, int timeoutMs);
  std::string path_;
  std::deque<uint8_t> pending_;
  bool gone_ = false;
#ifdef _WIN32
  void* h_ = nullptr;
#else
  int fd_ = -1;
#endif
};

}  // namespace sio
