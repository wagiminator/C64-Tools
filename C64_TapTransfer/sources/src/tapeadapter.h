// Datasette adapters TapeBuddy64, TapeDump64 and DumpMaster64 (port of tapeadapter.js, which follows
// tape-read.py, tape-write.py and tapedump.py of github.com/wagiminator/C64-Collection).
//   TapeBuddy64:  commands 'r'/'w', pulses as 16-bit values
//   DumpMaster64: commands 'R'/'W' followed by a length byte (0), pulses as 16-bit values
//   TapeDump64:   command 'r', read only, pulses as 8-bit values
// Pulse lengths on the wire are TAP values (8 µs each); here they are cycles (TAP value * 8).
// All calls block: use them from a worker thread.
#pragma once
#include "serialport.h"
#include <atomic>
#include <functional>
#include <stdexcept>
#include <string>
#include <vector>

namespace tape {

extern const char* ADAPTERS[3];
// code: timeout | noanswer | disconnected | noend | stalled | readonly | other (message in what())
struct Error : std::runtime_error { std::string code; Error(const std::string& c, const std::string& m = "") : std::runtime_error(m.empty() ? c : m), code(c) {} };
std::string errorText(const std::exception& e);

struct ReadResult { bool checksumOk, overflow; };
struct WriteResult { bool checksumOk, underrun, stopped, complete; };

class Adapter {
 public:
  sio::Port port;
  std::string kind, version, ident;
  bool canWrite() const { return kind != "TapeDump64"; }
  bool wide() const { return kind != "TapeDump64"; }       // 16-bit pulse values

  // opens the port and identifies the adapter; preferred ("" = automatic) is used if it answers with an
  // unknown name; throws Error
  void connect(const std::string& path, const std::string& preferred);
  void close() { port.close(); }

  // reads until the adapter reports the end (STOP, end of tape or 25 s without pulses)
  ReadResult read(const std::function<void()>& onPlay, const std::function<void(const std::vector<uint32_t>&)>& onPulses,
                  const std::function<void(int)>& onWaiting, std::atomic<bool>* cancel = nullptr);
  WriteResult write(const std::vector<uint32_t>& pulses, const std::function<void()>& onRecord,
                    const std::function<void(size_t, double)>& onProgress, const std::function<void(int)>& onWaiting);

  // pulses (cycles) -> 16-bit values for the adapter, and for each value the index of its pulse
  static void values(const std::vector<uint32_t>& pulses, std::vector<uint16_t>& vals, std::vector<uint32_t>& at);

 private:
  void command(char c);
  void waitForButton(const std::function<void(int)>& onWaiting);
};

}  // namespace tape
