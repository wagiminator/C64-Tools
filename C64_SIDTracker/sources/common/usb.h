// USB devices through libusb (dynamically linked, LGPL): listing, control transfers, bulk streams,
// and loading firmware into the RAM of a Cypress FX2 (oscilloscopes and logic analyzers).
#pragma once
#include <string>
#include <vector>
#include <functional>
#include <cstdint>
#include <utility>

struct libusb_device;
struct libusb_device_handle;

namespace usb {

struct Device {
  int vid = 0, pid = 0, bcd = 0;
  std::string manufacturer, product;   // read only for candidates (opens the device)
  libusb_device* dev = nullptr;        // referenced; released by freeList()
  int bus = 0, addr = 0;
};
bool init(std::string& err);           // once; false when libusb is not available
// devices with one of the ids; strings are read when wantStrings
std::vector<Device> find(const std::vector<std::pair<int, int>>& ids, bool wantStrings);
void freeList(std::vector<Device>& l);
std::string errorText(int code);       // with hints for permissions and drivers

struct Handle {
  libusb_device_handle* h = nullptr;
  int lastError = 0;
  bool open(const Device& d, std::string& err);
  bool claim(int iface, std::string& err);
  void close();
  bool isOpen() const { return h != nullptr; }
  // vendor requests to/from the device; return false on error (lastError)
  bool vendorOut(int req, int value, int index, const void* data, int len, int timeoutMs = 1000);
  int vendorIn(int req, int value, int index, void* data, int len, int timeoutMs = 1000);   // bytes or -1
  int bulkIn(int ep, void* data, int len, int timeoutMs);   // bytes, 0 on timeout, -1 on error
  int bulkOut(int ep, const void* data, int len, int timeoutMs);   // bytes written, -1 on error
  // continuous reading with n transfers of size bytes in flight; onData returns false to stop.
  // Runs in the calling thread until stopped or an error (returns the error code, 0 when stopped).
  int stream(int ep, int size, int n, std::function<bool(const uint8_t*, int)> onData, std::function<void()> started = nullptr);
  ~Handle() { close(); }
};

// Intel HEX → segments; FX2 firmware loading (vendor request 0xA0, CPUCS at 0xE600)
struct Segment { int addr; std::vector<uint8_t> data; };
std::vector<Segment> parseHex(const std::string& text);
bool fx2Load(Handle& h, const std::vector<Segment>& segs, std::string& err);

}  // namespace usb
