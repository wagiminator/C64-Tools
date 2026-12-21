#include "tapeadapter.h"
#include <chrono>
#include <cmath>
#include <thread>
#include <algorithm>

namespace tape {

const char* ADAPTERS[3] = { "TapeBuddy64", "TapeDump64", "DumpMaster64" };
static const int MAX_CHUNK = 32640;      // longest pulse the adapters can write in one value
using Clock = std::chrono::steady_clock;
static double now() { return std::chrono::duration<double, std::milli>(Clock::now().time_since_epoch()).count(); }
static bool known(const std::string& s) { for (auto a : ADAPTERS) if (s == a) return true; return false; }

std::string errorText(const std::exception& e) {
  if (auto* t = dynamic_cast<const Error*>(&e)) {
    if (t->code == "timeout") return "The button was not pressed within 10 seconds.";
    if (t->code == "noanswer") return "The adapter did not answer. Check the cable and the UART switch.";
    if (t->code == "disconnected") return "The adapter was disconnected.";
    if (t->code == "noend") return "The adapter did not send its final report.";
    if (t->code == "stalled") return "The adapter stopped asking for data.";
    if (t->code == "readonly") return "This adapter can only read tapes.";
  }
  return e.what();
}

void Adapter::command(char c) {
  // DumpMaster64 expects a length byte after every command
  std::vector<uint8_t> b = { (uint8_t)c };
  if (kind == "DumpMaster64") b.push_back(0);
  port.write(b);
}

void Adapter::connect(const std::string& path, const std::string& preferred) {
  port.open(path, 460800);
  std::string id;
  bool got = false;
  for (int i = 0; i < 3 && !known(id); i++) {
    if (i) std::this_thread::sleep_for(std::chrono::milliseconds(400));
    port.flushInput();
    // "i" plus a zero length byte: DumpMaster64 needs it, the others ignore it
    port.write({ 0x69, 0x00 });
    got = port.readLine(id, 1000);
    if (!got) id.clear();
  }
  ident = id;
  kind = known(id) ? id : (!preferred.empty() ? preferred : "");
  if (kind.empty()) {
    port.close();
    if (id == "DiskBuddy64" || id == "DiskMaster64") throw Error("other", "This is a " + id + ", which works with disk drives only. Use the C64 Disk Transfer for it.");
    if (!id.empty()) throw Error("other", "The device answered \xE2\x80\x9C" + id + "\xE2\x80\x9D, which is not a tape adapter.");
    throw Error("other", "The device did not answer. Is it a TapeBuddy64, TapeDump64 or DumpMaster64 with its switch set to UART?");
  }
  command('v');
  if (!port.readLine(version, 1000)) version.clear();
}

void Adapter::waitForButton(const std::function<void(int)>& onWaiting) {
  double until = now() + 15000;
  while (now() < until) {
    auto r = port.read(1, 500);
    if (!r.empty()) {
      if (r[0] != 0) throw Error("timeout");
      return;
    }
    if (port.disconnected()) throw Error("disconnected");
    if (onWaiting) onWaiting((int)std::max(0.0, std::ceil((until - 5000 - now()) / 1000)));
  }
  throw Error("noanswer");
}

ReadResult Adapter::read(const std::function<void()>& onPlay, const std::function<void(const std::vector<uint32_t>&)>& onPulses,
                         const std::function<void(int)>& onWaiting, std::atomic<bool>* cancel) {
  port.flushInput();
  command(kind == "DumpMaster64" ? 'R' : 'r');
  waitForButton(onWaiting);
  if (onPlay) onPlay();
  int checksum = 0;
  bool started = !wide(), done = false;
  int odd = -1;
  while (!done) {
    if (cancel && *cancel) throw Error("other", "Reading was cancelled.");
    size_t avail = std::max<size_t>(1, std::min<size_t>(port.available(), 8192));
    auto chunk = port.read(avail, 1000);
    if (chunk.empty()) {
      if (port.disconnected()) throw Error("disconnected");
      continue;
    }
    std::vector<uint32_t> pulses;
    size_t i = 0;
    if (wide()) {
      std::vector<uint8_t> bytes;
      if (odd >= 0) { bytes.push_back((uint8_t)odd); odd = -1; }
      bytes.insert(bytes.end(), chunk.begin(), chunk.end());
      for (; i + 1 < bytes.size(); i += 2) {
        int v = bytes[i] | (bytes[i + 1] << 8);
        checksum = (checksum + bytes[i] + bytes[i + 1]) & 0xFFFF;
        if (v == 0) { done = true; i += 2; break; }
        // leading noise is skipped until the first pulse that looks like data
        if (!started && v > 32 && v < 64) started = true;
        if (started) pulses.push_back((uint32_t)v * 8);
      }
      if (!done && i < bytes.size()) odd = bytes[i];
      else if (done && i < bytes.size()) port.unread(bytes.data() + i, bytes.size() - i);
    } else {
      for (; i < chunk.size(); i++) {
        int v = chunk[i];
        if (v == 0) { done = true; i++; break; }
        checksum = (checksum + v) & 0xFFFF;
        pulses.push_back(v == 255 ? 20000 : (uint32_t)v * 8);   // 255 = pause (TAP version 0 "00")
      }
      if (i < chunk.size()) port.unread(chunk.data() + i, chunk.size() - i);
    }
    if (!pulses.empty() && onPulses) onPulses(pulses);
  }
  auto tail = port.read(3, 3000);
  if (tail.size() < 3) throw Error("noend");
  int testsum = tail[0] | (tail[1] << 8);
  return { testsum == checksum, tail[2] != 0 };
}

void Adapter::values(const std::vector<uint32_t>& pulses, std::vector<uint16_t>& vals, std::vector<uint32_t>& at) {
  vals.clear(); at.clear();
  for (size_t i = 0; i < pulses.size(); i++) {
    uint32_t c = pulses[i];
    long u = std::lround(c / 8.0);
    if (u >= 1 && u <= 0xFF) { vals.push_back((uint16_t)u); at.push_back((uint32_t)i); continue; }
    long d = std::max<long>(1, c / 8);
    while (d > 0) {
      long part = d % MAX_CHUNK;
      if (part == 0) part = MAX_CHUNK;
      vals.push_back((uint16_t)part); at.push_back((uint32_t)i);
      d -= part;
    }
  }
}

WriteResult Adapter::write(const std::vector<uint32_t>& pulses, const std::function<void()>& onRecord,
                           const std::function<void(size_t, double)>& onProgress, const std::function<void(int)>& onWaiting) {
  if (!canWrite()) throw Error("readonly");
  std::vector<uint16_t> vals;
  std::vector<uint32_t> at;
  values(pulses, vals, at);
  port.flushInput();
  command(kind == "DumpMaster64" ? 'W' : 'w');
  waitForButton(onWaiting);
  if (onRecord) onRecord();
  size_t pos = 0;
  int checksum = 0;
  for (;;) {
    // the adapter asks for the next package (number of bytes); 0 = finished
    auto r = port.read(1, 15000);
    if (r.empty()) throw Error(port.disconnected() ? "disconnected" : "stalled");
    int size = r[0];
    if (size == 0) break;
    std::vector<uint8_t> out;
    auto push = [&](int v) { out.push_back(v & 0xFF); out.push_back((v >> 8) & 0xFF); checksum = (checksum + (v & 0xFF) + ((v >> 8) & 0xFF)) & 0xFFFF; };
    if (pos >= vals.size()) push(0);
    while (size > 0 && pos < vals.size()) {
      push(vals[pos++]);
      size -= 2;
      if (size > 0 && pos >= vals.size()) push(0);
    }
    port.write(out);
    if (onProgress && !at.empty()) onProgress(at[std::min(pos, at.size()) ? std::min(pos, at.size()) - 1 : 0], vals.empty() ? 1.0 : (double)pos / vals.size());
  }
  auto tail = port.read(4, 3000);
  if (tail.size() < 4) throw Error("noend");
  return { (tail[0] | (tail[1] << 8)) == checksum, tail[2] != 0, tail[3] != 0, pos >= vals.size() };
}

}  // namespace tape
