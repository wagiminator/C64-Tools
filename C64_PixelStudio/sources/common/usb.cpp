// only built into the tools that use USB devices (PT_LIBUSB)
#ifdef PT_LIBUSB
#include "usb.h"
#include <libusb.h>
#include <mutex>
#include <cstring>
#include <cstdlib>
#include <atomic>
#include <utility>

namespace usb {

static libusb_context* ctx = nullptr;
static std::mutex initMu;

bool init(std::string& err) {
  std::lock_guard<std::mutex> g(initMu);
  if (ctx) return true;
  int r = libusb_init(&ctx);
  if (r != 0) { ctx = nullptr; err = "USB is not available (" + std::string(libusb_error_name(r)) + ")."; return false; }
  return true;
}
std::string errorText(int code) {
  switch (code) {
    case LIBUSB_ERROR_ACCESS:
#if defined(__linux__)
      return "No permission for the USB device. Install the udev rule for it (see Help \xE2\x80\xBA Quick guide) and plug it in again.";
#elif defined(_WIN32)
      return "The USB device cannot be opened. It needs the WinUSB driver (install it with Zadig), and no other program may use it.";
#else
      return "No permission for the USB device.";
#endif
    case LIBUSB_ERROR_NOT_SUPPORTED:
#ifdef _WIN32
      return "The USB device has no WinUSB driver. Install it with Zadig (for the device before and after the firmware is loaded).";
#else
      return "The USB device is not supported by this system.";
#endif
    case LIBUSB_ERROR_BUSY: return "The USB device is in use by another program (close OpenHantek, PulseView or sigrok first).";
    case LIBUSB_ERROR_NO_DEVICE: return "The USB device was unplugged.";
    case LIBUSB_ERROR_TIMEOUT: return "The USB device does not answer.";
    case LIBUSB_ERROR_PIPE: return "The USB device refused the request.";
    default: return std::string("USB error: ") + libusb_error_name(code) + ".";
  }
}
std::vector<Device> find(const std::vector<std::pair<int, int>>& ids, bool wantStrings) {
  std::vector<Device> out;
  if (!ctx) return out;
  libusb_device** list;
  ssize_t n = libusb_get_device_list(ctx, &list);
  for (ssize_t i = 0; i < n; i++) {
    libusb_device_descriptor d;
    if (libusb_get_device_descriptor(list[i], &d) != 0) continue;
    bool match = false;
    for (auto& id : ids) if (id.first == d.idVendor && id.second == d.idProduct) match = true;
    if (!match) continue;
    Device dv; dv.vid = d.idVendor; dv.pid = d.idProduct; dv.bcd = d.bcdDevice; dv.dev = libusb_ref_device(list[i]);
    dv.bus = libusb_get_bus_number(list[i]); dv.addr = libusb_get_device_address(list[i]);
    if (wantStrings) {
      libusb_device_handle* h;
      if (libusb_open(list[i], &h) == 0) {
        unsigned char b[256];
        if (d.iManufacturer && libusb_get_string_descriptor_ascii(h, d.iManufacturer, b, sizeof b) > 0) dv.manufacturer = (char*)b;
        if (d.iProduct && libusb_get_string_descriptor_ascii(h, d.iProduct, b, sizeof b) > 0) dv.product = (char*)b;
        libusb_close(h);
      }
    }
    out.push_back(dv);
  }
  libusb_free_device_list(list, 1);
  return out;
}
void freeList(std::vector<Device>& l) { for (auto& d : l) if (d.dev) libusb_unref_device(d.dev); l.clear(); }

bool Handle::open(const Device& d, std::string& err) {
  close();
  int r = libusb_open(d.dev, &h);
  if (r != 0) { h = nullptr; lastError = r; err = errorText(r); return false; }
  libusb_set_auto_detach_kernel_driver(h, 1);
  return true;
}
bool Handle::claim(int iface, std::string& err) {
  int cfg = 0;
  if (libusb_get_configuration(h, &cfg) == 0 && cfg == 0) libusb_set_configuration(h, 1);
  int r = libusb_claim_interface(h, iface);
  if (r != 0) { lastError = r; err = errorText(r); return false; }
  return true;
}
void Handle::close() { if (h) { libusb_release_interface(h, 0); libusb_close(h); h = nullptr; } }
bool Handle::vendorOut(int req, int value, int index, const void* data, int len, int timeoutMs) {
  if (!h) return false;
  int r = libusb_control_transfer(h, LIBUSB_ENDPOINT_OUT | LIBUSB_REQUEST_TYPE_VENDOR | LIBUSB_RECIPIENT_DEVICE, (uint8_t)req, (uint16_t)value, (uint16_t)index,
                                  (unsigned char*)data, (uint16_t)len, timeoutMs);
  if (r < 0) { lastError = r; return false; }
  return true;
}
int Handle::vendorIn(int req, int value, int index, void* data, int len, int timeoutMs) {
  if (!h) return -1;
  int r = libusb_control_transfer(h, LIBUSB_ENDPOINT_IN | LIBUSB_REQUEST_TYPE_VENDOR | LIBUSB_RECIPIENT_DEVICE, (uint8_t)req, (uint16_t)value, (uint16_t)index,
                                  (unsigned char*)data, (uint16_t)len, timeoutMs);
  if (r < 0) { lastError = r; return -1; }
  return r;
}
int Handle::bulkIn(int ep, void* data, int len, int timeoutMs) {
  if (!h) return -1;
  int got = 0;
  int r = libusb_bulk_transfer(h, (unsigned char)(ep | LIBUSB_ENDPOINT_IN), (unsigned char*)data, len, &got, timeoutMs);
  if (r == LIBUSB_ERROR_TIMEOUT) return got;
  if (r < 0) { lastError = r; return -1; }
  return got;
}

int Handle::bulkOut(int ep, const void* data, int len, int timeoutMs) {
  if (!h) return -1;
  int put = 0;
  int r = libusb_bulk_transfer(h, (unsigned char)(ep & 0x7F), (unsigned char*)data, len, &put, timeoutMs);
  if (r < 0 && r != LIBUSB_ERROR_TIMEOUT) { lastError = r; return -1; }
  return put;
}

struct StreamCtx {
  std::function<bool(const uint8_t*, int)>* fn; std::atomic<int> active{ 0 }; bool stop = false; int error = 0;
};
static void LIBUSB_CALL onTransfer(libusb_transfer* t) {
  StreamCtx* s = (StreamCtx*)t->user_data;
  if (t->status == LIBUSB_TRANSFER_COMPLETED || t->status == LIBUSB_TRANSFER_TIMED_OUT) {
    if (!s->stop && t->actual_length > 0 && !(*s->fn)(t->buffer, t->actual_length)) s->stop = true;
  } else if (t->status != LIBUSB_TRANSFER_CANCELLED) {
    if (!s->error) s->error = t->status == LIBUSB_TRANSFER_NO_DEVICE ? LIBUSB_ERROR_NO_DEVICE : LIBUSB_ERROR_IO;
    s->stop = true;
  }
  if (!s->stop && libusb_submit_transfer(t) == 0) return;
  s->active--;
}
int Handle::stream(int ep, int size, int n, std::function<bool(const uint8_t*, int)> onData, std::function<void()> started) {
  if (!h) return LIBUSB_ERROR_NO_DEVICE;
  StreamCtx s; s.fn = &onData;
  std::vector<libusb_transfer*> ts; std::vector<std::vector<uint8_t>> bufs(n, std::vector<uint8_t>(size));
  for (int i = 0; i < n; i++) {
    libusb_transfer* t = libusb_alloc_transfer(0);
    libusb_fill_bulk_transfer(t, h, (unsigned char)(ep | LIBUSB_ENDPOINT_IN), bufs[i].data(), size, onTransfer, &s, 1000);
    if (libusb_submit_transfer(t) == 0) { s.active++; ts.push_back(t); } else libusb_free_transfer(t);
  }
  if (!s.active) return LIBUSB_ERROR_IO;
  if (started) started();
  timeval tv = { 0, 100000 };
  while (s.active > 0) {
    libusb_handle_events_timeout_completed(ctx, &tv, nullptr);
    if (s.stop) for (auto* t : ts) libusb_cancel_transfer(t);
  }
  for (auto* t : ts) libusb_free_transfer(t);
  return s.error;
}

std::vector<Segment> parseHex(const std::string& text) {
  std::vector<Segment> out; size_t p = 0;
  auto hx = [](const std::string& s, size_t at, int n) { return (int)strtol(s.substr(at, n).c_str(), nullptr, 16); };
  while (p < text.size()) {
    size_t e = text.find('\n', p); if (e == std::string::npos) e = text.size();
    std::string l = text.substr(p, e - p); p = e + 1;
    while (!l.empty() && (l.back() == '\r' || l.back() == ' ')) l.pop_back();
    if (l.size() < 11 || l[0] != ':') continue;
    int n = hx(l, 1, 2), a = hx(l, 3, 4), t = hx(l, 7, 2);
    if (t != 0 || (int)l.size() < 11 + 2 * n) continue;
    std::vector<uint8_t> d(n); for (int i = 0; i < n; i++) d[i] = (uint8_t)hx(l, 9 + 2 * i, 2);
    if (!out.empty() && out.back().addr + (int)out.back().data.size() == a && out.back().data.size() + n <= 1024) out.back().data.insert(out.back().data.end(), d.begin(), d.end());
    else out.push_back({ a, d });
  }
  return out;
}
bool fx2Load(Handle& h, const std::vector<Segment>& segs, std::string& err) {
  uint8_t one = 1, zero = 0;
  if (!h.vendorOut(0xA0, 0xE600, 0, &one, 1)) { err = errorText(h.lastError); return false; }   // hold the 8051 in reset
  for (auto& s : segs) if (!h.vendorOut(0xA0, s.addr, 0, s.data.data(), (int)s.data.size(), 2000)) { err = errorText(h.lastError); return false; }
  h.vendorOut(0xA0, 0xE600, 0, &zero, 1);   // run: the chip comes back as a new device (may fail as it goes)
  return true;
}

}  // namespace usb
#endif
