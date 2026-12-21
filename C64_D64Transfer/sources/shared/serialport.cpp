#include "serialport.h"
#include <stdexcept>
#include <chrono>
#include <thread>
#include <algorithm>
#include <cstring>
#include <cstdio>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <setupapi.h>
#include <devguid.h>
#else
#include <fcntl.h>
#include <unistd.h>
#include <termios.h>
#include <poll.h>
#include <errno.h>
#include <sys/ioctl.h>
#include <dirent.h>
#include <climits>
#include <cstdlib>
#endif
#ifdef __APPLE__
#include <IOKit/IOKitLib.h>
#include <IOKit/serial/IOSerialKeys.h>
#include <IOKit/serial/ioss.h>
#include <IOKit/usb/IOUSBLib.h>
#include <CoreFoundation/CoreFoundation.h>
#endif

namespace sio {

using Clock = std::chrono::steady_clock;
static long long msSince(Clock::time_point t) { return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t).count(); }

// ---------------------------------------------------------------- listing ports
#if defined(_WIN32)
std::vector<PortInfo> list(int vid, int pid) {
  std::vector<PortInfo> out;
  HDEVINFO set = SetupDiGetClassDevsA(&GUID_DEVCLASS_PORTS, nullptr, nullptr, DIGCF_PRESENT);
  if (set == INVALID_HANDLE_VALUE) return out;
  SP_DEVINFO_DATA info;
  info.cbSize = sizeof info;
  for (DWORD i = 0; SetupDiEnumDeviceInfo(set, i, &info); i++) {
    PortInfo p;
    HKEY key = SetupDiOpenDevRegKey(set, &info, DICS_FLAG_GLOBAL, 0, DIREG_DEV, KEY_READ);
    if (key != INVALID_HANDLE_VALUE) {
      char name[256] = {};
      DWORD len = sizeof name - 1, type = 0;
      if (RegQueryValueExA(key, "PortName", nullptr, &type, (LPBYTE)name, &len) == ERROR_SUCCESS) p.path = name;
      RegCloseKey(key);
    }
    if (p.path.rfind("COM", 0) != 0) continue;
    char buf[1024] = {};
    if (SetupDiGetDeviceRegistryPropertyA(set, &info, SPDRP_FRIENDLYNAME, nullptr, (PBYTE)buf, sizeof buf - 1, nullptr)) p.description = buf;
    memset(buf, 0, sizeof buf);
    if (SetupDiGetDeviceRegistryPropertyA(set, &info, SPDRP_HARDWAREID, nullptr, (PBYTE)buf, sizeof buf - 2, nullptr)) {
      std::string hw = buf;
      for (auto& c : hw) c = (char)toupper((unsigned char)c);
      size_t v = hw.find("VID_"), q = hw.find("PID_");
      if (v != std::string::npos) p.vid = (int)strtol(hw.substr(v + 4, 4).c_str(), nullptr, 16);
      if (q != std::string::npos) p.pid = (int)strtol(hw.substr(q + 4, 4).c_str(), nullptr, 16);
    }
    if (vid >= 0 && (p.vid != vid || (pid >= 0 && p.pid != pid))) continue;
    out.push_back(p);
  }
  SetupDiDestroyDeviceInfoList(set);
  std::sort(out.begin(), out.end(), [](const PortInfo& a, const PortInfo& b) { return a.path < b.path; });
  return out;
}
#elif defined(__APPLE__)
static int numberProp(io_object_t o, const char* key) {
  CFStringRef k = CFStringCreateWithCString(kCFAllocatorDefault, key, kCFStringEncodingASCII);
  CFTypeRef v = IORegistryEntrySearchCFProperty(o, kIOServicePlane, k, kCFAllocatorDefault, kIORegistryIterateRecursively | kIORegistryIterateParents);
  CFRelease(k);
  int r = -1;
  if (v) {
    if (CFGetTypeID(v) == CFNumberGetTypeID()) CFNumberGetValue((CFNumberRef)v, kCFNumberIntType, &r);
    CFRelease(v);
  }
  return r;
}
static std::string stringProp(io_object_t o, const char* key, bool parents) {
  CFStringRef k = CFStringCreateWithCString(kCFAllocatorDefault, key, kCFStringEncodingASCII);
  CFTypeRef v = parents ? IORegistryEntrySearchCFProperty(o, kIOServicePlane, k, kCFAllocatorDefault, kIORegistryIterateRecursively | kIORegistryIterateParents)
                        : IORegistryEntryCreateCFProperty(o, k, kCFAllocatorDefault, 0);
  CFRelease(k);
  std::string r;
  if (v) {
    char buf[512];
    if (CFGetTypeID(v) == CFStringGetTypeID() && CFStringGetCString((CFStringRef)v, buf, sizeof buf, kCFStringEncodingUTF8)) r = buf;
    CFRelease(v);
  }
  return r;
}
std::vector<PortInfo> list(int vid, int pid) {
  std::vector<PortInfo> out;
  CFMutableDictionaryRef match = IOServiceMatching(kIOSerialBSDServiceValue);
  if (!match) return out;
  CFDictionarySetValue(match, CFSTR(kIOSerialBSDTypeKey), CFSTR(kIOSerialBSDAllTypes));
  io_iterator_t it = 0;
  if (IOServiceGetMatchingServices(MACH_PORT_NULL, match, &it) != KERN_SUCCESS) return out;
  io_object_t o;
  while ((o = IOIteratorNext(it))) {
    PortInfo p;
    p.path = stringProp(o, kIOCalloutDeviceKey, false);
    p.vid = numberProp(o, "idVendor");
    p.pid = numberProp(o, "idProduct");
    p.description = stringProp(o, "USB Product Name", true);
    IOObjectRelease(o);
    if (p.path.empty() || p.path.find("Bluetooth") != std::string::npos) continue;
    if (vid >= 0 && (p.vid != vid || (pid >= 0 && p.pid != pid))) continue;
    out.push_back(p);
  }
  IOObjectRelease(it);
  std::sort(out.begin(), out.end(), [](const PortInfo& a, const PortInfo& b) { return a.path < b.path; });
  return out;
}
#else
static std::string readSys(const std::string& path) {
  FILE* f = fopen(path.c_str(), "r");
  if (!f) return "";
  char buf[256] = {};
  size_t n = fread(buf, 1, sizeof buf - 1, f);
  fclose(f);
  std::string s(buf, n);
  while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ')) s.pop_back();
  return s;
}
std::vector<PortInfo> list(int vid, int pid) {
  std::vector<PortInfo> out;
  DIR* d = opendir("/sys/class/tty");
  if (!d) return out;
  while (dirent* e = readdir(d)) {
    std::string name = e->d_name;
    if (name.rfind("ttyUSB", 0) != 0 && name.rfind("ttyACM", 0) != 0) continue;
    PortInfo p;
    p.path = "/dev/" + name;
    char real[PATH_MAX];
    std::string dev = "/sys/class/tty/" + name + "/device";
    if (realpath(dev.c_str(), real)) {
      // walk up from the interface to the USB device that has idVendor
      std::string dir = real;
      for (int up = 0; up < 5 && dir.size() > 1; up++) {
        std::string v = readSys(dir + "/idVendor");
        if (!v.empty()) {
          p.vid = (int)strtol(v.c_str(), nullptr, 16);
          p.pid = (int)strtol(readSys(dir + "/idProduct").c_str(), nullptr, 16);
          p.description = readSys(dir + "/product");
          break;
        }
        dir = dir.substr(0, dir.find_last_of('/'));
      }
    }
    if (vid >= 0 && (p.vid != vid || (pid >= 0 && p.pid != pid))) continue;
    out.push_back(p);
  }
  closedir(d);
  std::sort(out.begin(), out.end(), [](const PortInfo& a, const PortInfo& b) { return a.path < b.path; });
  return out;
}
#endif

// ---------------------------------------------------------------- opening and configuring
#ifdef _WIN32
void Port::open(const std::string& path, int baud, Parity parity, int stopBits) {
  close();
  std::string dev = "\\\\.\\" + path;
  HANDLE h = CreateFileA(dev.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
  if (h == INVALID_HANDLE_VALUE) {
    DWORD e = GetLastError();
    if (e == ERROR_ACCESS_DENIED) throw std::runtime_error(path + " is in use by another program. Close it and try again.");
    throw std::runtime_error(path + " could not be opened (error " + std::to_string(e) + ").");
  }
  h_ = h;
  path_ = path;
  gone_ = false;
  pending_.clear();
  SetupComm(h, 1 << 16, 1 << 16);
  reconfigure(baud, parity, stopBits);
  setSignals(true, true);
  PurgeComm(h, PURGE_RXCLEAR | PURGE_TXCLEAR);
}
void Port::reconfigure(int baud, Parity parity, int stopBits) {
  HANDLE h = (HANDLE)h_;
  DCB dcb;
  memset(&dcb, 0, sizeof dcb);
  dcb.DCBlength = sizeof dcb;
  GetCommState(h, &dcb);
  dcb.BaudRate = baud;
  dcb.ByteSize = 8;
  dcb.Parity = parity == EVEN ? EVENPARITY : NOPARITY;
  dcb.fParity = parity == EVEN;
  dcb.StopBits = stopBits == 2 ? TWOSTOPBITS : ONESTOPBIT;
  dcb.fBinary = TRUE;
  dcb.fOutxCtsFlow = dcb.fOutxDsrFlow = FALSE;
  dcb.fDtrControl = DTR_CONTROL_ENABLE;
  dcb.fRtsControl = RTS_CONTROL_ENABLE;
  dcb.fOutX = dcb.fInX = FALSE;
  dcb.fNull = FALSE;
  dcb.fAbortOnError = FALSE;
  if (!SetCommState(h, &dcb)) throw std::runtime_error(path_ + ": the port settings could not be set.");
  COMMTIMEOUTS to = {};
  to.ReadIntervalTimeout = MAXDWORD;      // return at once with what is there
  to.ReadTotalTimeoutMultiplier = 0;
  to.ReadTotalTimeoutConstant = 0;
  to.WriteTotalTimeoutConstant = 2000;
  SetCommTimeouts(h, &to);
}
void Port::close() {
  if (h_) CloseHandle((HANDLE)h_);
  h_ = nullptr;
  pending_.clear();
}
bool Port::isOpen() const { return h_ != nullptr; }
size_t Port::readRaw(uint8_t* buf, size_t n, int timeoutMs) {
  auto t0 = Clock::now();
  for (;;) {
    DWORD got = 0;
    if (!ReadFile((HANDLE)h_, buf, (DWORD)n, &got, nullptr)) {
      DWORD e = GetLastError();
      if (e == ERROR_ACCESS_DENIED || e == ERROR_BAD_COMMAND || e == ERROR_OPERATION_ABORTED || e == ERROR_DEVICE_NOT_CONNECTED) { gone_ = true; return 0; }
    }
    if (got) return got;
    if (msSince(t0) >= timeoutMs) return 0;
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
}
void Port::write(const uint8_t* d, size_t n) {
  if (!h_ || gone_) throw std::runtime_error("The adapter was disconnected.");
  while (n) {
    DWORD put = 0;
    if (!WriteFile((HANDLE)h_, d, (DWORD)n, &put, nullptr)) { gone_ = true; throw std::runtime_error("The adapter was disconnected."); }
    if (!put) throw std::runtime_error("Writing to the adapter timed out.");
    d += put; n -= put;
  }
}
void Port::setSignals(bool dtr, bool rts) {
  if (!h_) return;
  EscapeCommFunction((HANDLE)h_, dtr ? SETDTR : CLRDTR);
  EscapeCommFunction((HANDLE)h_, rts ? SETRTS : CLRRTS);
}
static size_t inQueue(void* h) {
  COMSTAT st;
  DWORD err;
  if (!ClearCommError((HANDLE)h, &err, &st)) return 0;
  return st.cbInQue;
}
void Port::flushInput() { pending_.clear(); if (h_) PurgeComm((HANDLE)h_, PURGE_RXCLEAR); }
size_t Port::available() { return pending_.size() + (h_ ? inQueue(h_) : 0); }
#else
#ifndef __APPLE__
static speed_t speedOf(int baud) {
  switch (baud) {
    case 300: return B300; case 1200: return B1200; case 2400: return B2400; case 4800: return B4800; case 9600: return B9600;
    case 19200: return B19200; case 38400: return B38400; case 57600: return B57600; case 115200: return B115200;
    case 230400: return B230400; case 460800: return B460800; case 500000: return B500000; case 921600: return B921600;
    case 1000000: return B1000000; case 2000000: return B2000000;
    default: return 0;
  }
}
#endif
void Port::open(const std::string& path, int baud, Parity parity, int stopBits) {
  close();
  int fd = ::open(path.c_str(), O_RDWR | O_NOCTTY | O_NONBLOCK);
  if (fd < 0) {
    int e = errno;
    if (e == EACCES) throw std::runtime_error(path + " may not be opened. On Linux, add yourself to the group \"dialout\" (or \"uucp\") and log in again.");
    if (e == EBUSY) throw std::runtime_error(path + " is in use by another program. Close it and try again.");
    throw std::runtime_error(path + " could not be opened: " + strerror(e));
  }
#ifdef TIOCEXCL
  ioctl(fd, TIOCEXCL);
#endif
  fd_ = fd;
  path_ = path;
  gone_ = false;
  pending_.clear();
  try { reconfigure(baud, parity, stopBits); } catch (...) { close(); throw; }
  setSignals(true, true);
  tcflush(fd, TCIOFLUSH);
}
void Port::reconfigure(int baud, Parity parity, int stopBits) {
  tcdrain(fd_);
  termios t;
  if (tcgetattr(fd_, &t) != 0) throw std::runtime_error(path_ + ": the port settings could not be read.");
  cfmakeraw(&t);
  t.c_cflag |= CLOCAL | CREAD;
  t.c_cflag &= ~(CSIZE | PARENB | PARODD | CSTOPB);
#ifdef CRTSCTS
  t.c_cflag &= ~CRTSCTS;
#endif
  t.c_cflag |= CS8;
  if (parity == EVEN) t.c_cflag |= PARENB;
  if (stopBits == 2) t.c_cflag |= CSTOPB;
  t.c_iflag &= ~(IXON | IXOFF | IXANY | INPCK);
  t.c_cc[VMIN] = 0;
  t.c_cc[VTIME] = 0;
#ifdef __APPLE__
  speed_t sp = baud <= 230400 ? (speed_t)baud : B9600;    // macOS: the speed is the number; higher ones via IOSSIOSPEED
  cfsetispeed(&t, sp);
  cfsetospeed(&t, sp);
  if (tcsetattr(fd_, TCSANOW, &t) != 0) throw std::runtime_error(path_ + ": the port settings could not be set.");
  if (baud > 230400) {
    speed_t s = baud;
    if (ioctl(fd_, IOSSIOSPEED, &s) == -1) throw std::runtime_error(path_ + ": " + std::to_string(baud) + " baud is not supported.");
  }
#else
  speed_t sp = speedOf(baud);
  if (!sp) throw std::runtime_error(std::to_string(baud) + " baud is not supported.");
  cfsetispeed(&t, sp);
  cfsetospeed(&t, sp);
  if (tcsetattr(fd_, TCSANOW, &t) != 0) throw std::runtime_error(path_ + ": the port settings could not be set.");
#endif
}
void Port::close() {
  if (fd_ >= 0) ::close(fd_);
  fd_ = -1;
  pending_.clear();
}
bool Port::isOpen() const { return fd_ >= 0; }
size_t Port::readRaw(uint8_t* buf, size_t n, int timeoutMs) {
  auto t0 = Clock::now();
  for (;;) {
    long left = timeoutMs - (long)msSince(t0);
    pollfd p = { fd_, POLLIN, 0 };
    int r = poll(&p, 1, (int)std::max(0L, left));
    if (r < 0 && errno == EINTR) continue;
    if (r > 0) {
      if (p.revents & (POLLHUP | POLLERR | POLLNVAL)) { gone_ = true; return 0; }
      ssize_t got = ::read(fd_, buf, n);
      if (got > 0) return (size_t)got;
      if (got == 0 || (got < 0 && errno != EAGAIN && errno != EINTR)) { gone_ = true; return 0; }
    }
    if (left <= 0) return 0;
  }
}
void Port::write(const uint8_t* d, size_t n) {
  if (fd_ < 0 || gone_) throw std::runtime_error("The adapter was disconnected.");
  auto t0 = Clock::now();
  while (n) {
    ssize_t put = ::write(fd_, d, n);
    if (put > 0) { d += put; n -= (size_t)put; continue; }
    if (put < 0 && errno != EAGAIN && errno != EINTR) { gone_ = true; throw std::runtime_error("The adapter was disconnected."); }
    if (msSince(t0) > 2000) throw std::runtime_error("Writing to the adapter timed out.");
    pollfd p = { fd_, POLLOUT, 0 };
    poll(&p, 1, 50);
  }
}
void Port::setSignals(bool dtr, bool rts) {
  if (fd_ < 0) return;
  int bits = 0;
  ioctl(fd_, TIOCMGET, &bits);
  bits = dtr ? bits | TIOCM_DTR : bits & ~TIOCM_DTR;
  bits = rts ? bits | TIOCM_RTS : bits & ~TIOCM_RTS;
  ioctl(fd_, TIOCMSET, &bits);
}
void Port::flushInput() { pending_.clear(); if (fd_ >= 0) tcflush(fd_, TCIFLUSH); }
size_t Port::available() {
  int n = 0;
  if (fd_ >= 0) ioctl(fd_, FIONREAD, &n);
  return pending_.size() + (size_t)std::max(0, n);
}
#endif

// ---------------------------------------------------------------- common
std::vector<uint8_t> Port::read(size_t n, int timeoutMs) {
  std::vector<uint8_t> out;
  out.reserve(n);
  while (!pending_.empty() && out.size() < n) { out.push_back(pending_.front()); pending_.pop_front(); }
  auto t0 = Clock::now();
  uint8_t buf[4096];
  while (out.size() < n && !gone_) {
    long left = timeoutMs - (long)msSince(t0);
    if (left < 0) break;
    size_t got = readRaw(buf, std::min(sizeof buf, n - out.size()), (int)left);
    if (!got && msSince(t0) >= timeoutMs) break;
    out.insert(out.end(), buf, buf + got);
  }
  return out;
}
bool Port::readLine(std::string& line, int timeoutMs) {
  line.clear();
  auto t0 = Clock::now();
  for (;;) {
    long left = timeoutMs - (long)msSince(t0);
    auto b = read(1, (int)std::max(0L, left));
    if (b.empty()) return false;
    if (b[0] == '\n') break;
    line += (char)b[0];
  }
  while (!line.empty() && line.back() == '\r') line.pop_back();
  return true;
}
void Port::unread(const uint8_t* d, size_t n) { pending_.insert(pending_.begin(), d, d + n); }

}  // namespace sio
