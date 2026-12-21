#include "serial.h"
#include <algorithm>
#include <cstring>
#include <cstdio>
#include <cstdlib>

#ifdef _WIN32
#include <windows.h>
#include <setupapi.h>
#else
#include <fcntl.h>
#include <unistd.h>
#include <termios.h>
#include <poll.h>
#include <errno.h>
#include <sys/ioctl.h>
#include <dirent.h>
#include <limits.h>
#endif
#ifdef __APPLE__
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/serial/IOSerialKeys.h>
#include <IOKit/serial/ioss.h>
#include <IOKit/usb/USBSpec.h>
#endif

namespace serial {

std::string PortInfo::label() const {
  std::string p = path;
#ifndef _WIN32
  size_t k = p.rfind('/'); if (k != std::string::npos) p = p.substr(k + 1);
#endif
  return name.empty() ? p : p + " \xE2\x80\x93 " + name;
}

// ================================================================ listing the ports
#if defined(_WIN32)
static std::string narrow(const wchar_t* w) {
  int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
  std::string s(n ? n - 1 : 0, '\0');
  if (n) WideCharToMultiByte(CP_UTF8, 0, w, -1, &s[0], n, nullptr, nullptr);
  return s;
}
static const GUID GUID_COMPORT = { 0x86E0D1E0, 0x8089, 0x11D0, { 0x9C, 0xE4, 0x08, 0x00, 0x3E, 0x30, 0x1F, 0x73 } };
std::vector<PortInfo> list() {
  std::vector<PortInfo> out;
  HDEVINFO set = SetupDiGetClassDevsW(&GUID_COMPORT, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
  if (set == INVALID_HANDLE_VALUE) return out;
  SP_DEVINFO_DATA d; d.cbSize = sizeof d;
  for (DWORD i = 0; SetupDiEnumDeviceInfo(set, i, &d); i++) {
    PortInfo p;
    HKEY key = SetupDiOpenDevRegKey(set, &d, DICS_FLAG_GLOBAL, 0, DIREG_DEV, KEY_READ);
    if (key != INVALID_HANDLE_VALUE) {
      wchar_t name[64]; DWORD sz = sizeof name, type = 0;
      if (RegQueryValueExW(key, L"PortName", nullptr, &type, (LPBYTE)name, &sz) == ERROR_SUCCESS && type == REG_SZ) p.path = narrow(name);
      RegCloseKey(key);
    }
    if (p.path.empty()) continue;
    wchar_t buf[512]; DWORD type = 0;
    if (SetupDiGetDeviceRegistryPropertyW(set, &d, SPDRP_FRIENDLYNAME, &type, (PBYTE)buf, sizeof buf, nullptr)) {
      p.name = narrow(buf);
      size_t k = p.name.rfind(" (COM"); if (k != std::string::npos) p.name = p.name.substr(0, k);
    }
    if (SetupDiGetDeviceRegistryPropertyW(set, &d, SPDRP_HARDWAREID, &type, (PBYTE)buf, sizeof buf, nullptr)) {
      std::string h = narrow(buf);
      for (auto& c : h) c = (char)toupper((unsigned char)c);
      size_t v = h.find("VID_"), q = h.find("PID_");
      if (v != std::string::npos) p.vid = (int)strtol(h.substr(v + 4, 4).c_str(), nullptr, 16);
      if (q != std::string::npos) p.pid = (int)strtol(h.substr(q + 4, 4).c_str(), nullptr, 16);
    }
    wchar_t inst[512];
    if (SetupDiGetDeviceInstanceIdW(set, &d, inst, 512, nullptr)) {
      std::string s = narrow(inst); size_t k = s.rfind('\\');
      if (k != std::string::npos && s.find('&', k) == std::string::npos) p.serial = s.substr(k + 1);
    }
    out.push_back(p);
  }
  SetupDiDestroyDeviceInfoList(set);
  std::sort(out.begin(), out.end(), [](const PortInfo& a, const PortInfo& b) {
    return a.path.size() != b.path.size() ? a.path.size() < b.path.size() : a.path < b.path; });
  return out;
}
#elif defined(__APPLE__)
static std::string cfString(CFTypeRef r) {
  if (!r || CFGetTypeID(r) != CFStringGetTypeID()) return "";
  char b[512]; if (!CFStringGetCString((CFStringRef)r, b, sizeof b, kCFStringEncodingUTF8)) return "";
  return b;
}
static int cfInt(CFTypeRef r) { int v = -1; if (r && CFGetTypeID(r) == CFNumberGetTypeID()) CFNumberGetValue((CFNumberRef)r, kCFNumberIntType, &v); return v; }
std::vector<PortInfo> list() {
  std::vector<PortInfo> out;
  CFMutableDictionaryRef m = IOServiceMatching(kIOSerialBSDServiceValue);
  if (!m) return out;
  CFDictionarySetValue(m, CFSTR(kIOSerialBSDTypeKey), CFSTR(kIOSerialBSDAllTypes));
  io_iterator_t it;
  if (IOServiceGetMatchingServices(kIOMainPortDefault, m, &it) != KERN_SUCCESS) return out;
  io_object_t s;
  while ((s = IOIteratorNext(it))) {
    PortInfo p;
    CFTypeRef path = IORegistryEntryCreateCFProperty(s, CFSTR(kIOCalloutDeviceKey), kCFAllocatorDefault, 0);
    p.path = cfString(path); if (path) CFRelease(path);
    auto prop = [&](CFStringRef k) { return IORegistryEntrySearchCFProperty(s, kIOServicePlane, k, kCFAllocatorDefault, kIORegistryIterateRecursively | kIORegistryIterateParents); };
    CFTypeRef v = prop(CFSTR("idVendor")), q = prop(CFSTR("idProduct")), n = prop(CFSTR("USB Product Name")), sn = prop(CFSTR("USB Serial Number"));
    p.vid = cfInt(v); p.pid = cfInt(q); p.name = cfString(n); p.serial = cfString(sn);
    for (CFTypeRef r : { v, q, n, sn }) if (r) CFRelease(r);
    IOObjectRelease(s);
    if (p.path.empty() || p.vid < 0) continue;     // only USB ports (no Bluetooth or debug consoles)
    out.push_back(p);
  }
  IOObjectRelease(it);
  std::sort(out.begin(), out.end(), [](const PortInfo& a, const PortInfo& b) { return a.path < b.path; });
  return out;
}
#else
static std::string readLine(const std::string& f) {
  FILE* fp = fopen(f.c_str(), "r"); if (!fp) return "";
  char b[256] = { 0 }; if (!fgets(b, sizeof b, fp)) b[0] = 0; fclose(fp);
  std::string s = b; while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ')) s.pop_back();
  return s;
}
std::vector<PortInfo> list() {
  std::vector<PortInfo> out;
  DIR* d = opendir("/sys/class/tty");
  if (!d) return out;
  while (dirent* e = readdir(d)) {
    std::string n = e->d_name;
    if (n[0] == '.') continue;
    std::string dev = "/sys/class/tty/" + n + "/device";
    char real[PATH_MAX];
    if (!realpath(dev.c_str(), real)) continue;
    // walk up to the USB device (the folder with idVendor)
    std::string p = real; PortInfo info; bool usb = false;
    for (int k = 0; k < 6 && p.size() > 1; k++) {
      std::string v = readLine(p + "/idVendor");
      if (!v.empty()) {
        info.vid = (int)strtol(v.c_str(), nullptr, 16); info.pid = (int)strtol(readLine(p + "/idProduct").c_str(), nullptr, 16);
        info.name = readLine(p + "/product"); info.serial = readLine(p + "/serial");
        std::string mf = readLine(p + "/manufacturer");
        if (info.name.empty()) info.name = mf;
        usb = true; break;
      }
      p = p.substr(0, p.rfind('/'));
    }
    if (!usb) continue;
    info.path = "/dev/" + n;
    out.push_back(info);
  }
  closedir(d);
  std::sort(out.begin(), out.end(), [](const PortInfo& a, const PortInfo& b) {
    return a.path.size() != b.path.size() ? a.path.size() < b.path.size() : a.path < b.path; });
  return out;
}
#endif

// ================================================================ the port
#ifdef _WIN32
bool Port::open(const std::string& path, int baud, std::string& err) {
  close();
  std::string full = "\\\\.\\" + path;
  int n = MultiByteToWideChar(CP_UTF8, 0, full.c_str(), -1, nullptr, 0);
  std::wstring w(n, L'\0'); MultiByteToWideChar(CP_UTF8, 0, full.c_str(), -1, &w[0], n);
  HANDLE f = CreateFileW(w.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
  if (f == INVALID_HANDLE_VALUE) {
    DWORD e = GetLastError();
    err = e == ERROR_ACCESS_DENIED ? "The port is in use by another program." : e == ERROR_FILE_NOT_FOUND ? "The port is not there any more." : "The port cannot be opened.";
    return false;
  }
  DCB dcb; memset(&dcb, 0, sizeof dcb); dcb.DCBlength = sizeof dcb;
  GetCommState(f, &dcb);
  dcb.BaudRate = baud; dcb.ByteSize = 8; dcb.Parity = NOPARITY; dcb.StopBits = ONESTOPBIT;
  dcb.fBinary = TRUE; dcb.fParity = FALSE; dcb.fOutxCtsFlow = FALSE; dcb.fOutxDsrFlow = FALSE; dcb.fDsrSensitivity = FALSE;
  dcb.fOutX = FALSE; dcb.fInX = FALSE; dcb.fNull = FALSE; dcb.fAbortOnError = FALSE;
  dcb.fDtrControl = DTR_CONTROL_ENABLE; dcb.fRtsControl = RTS_CONTROL_ENABLE;
  if (!SetCommState(f, &dcb)) { CloseHandle(f); err = "The port does not accept the settings."; return false; }
  SetupComm(f, 1 << 16, 1 << 14);
  PurgeComm(f, PURGE_RXCLEAR | PURGE_TXCLEAR);
  h = f; lastTimeout = -2;
  return true;
}
void Port::close() { if (h) { CloseHandle((HANDLE)h); h = nullptr; } }
bool Port::isOpen() const { return h != nullptr; }
int Port::read(uint8_t* buf, int n, int timeoutMs) {
  if (!h) return -1;
  if (timeoutMs != lastTimeout) {
    COMMTIMEOUTS t; memset(&t, 0, sizeof t);
    t.ReadIntervalTimeout = MAXDWORD; t.ReadTotalTimeoutMultiplier = MAXDWORD; t.ReadTotalTimeoutConstant = std::max(1, timeoutMs);
    t.WriteTotalTimeoutConstant = 2000;
    SetCommTimeouts((HANDLE)h, &t); lastTimeout = timeoutMs;
  }
  DWORD got = 0;
  if (!ReadFile((HANDLE)h, buf, n, &got, nullptr)) return -1;
  if (got == 0) {   // a timeout, or the device is gone
    DWORD errs; COMSTAT cs;
    if (!ClearCommError((HANDLE)h, &errs, &cs)) return -1;
  }
  return (int)got;
}
bool Port::write(const void* data, size_t n) {
  if (!h) return false;
  const uint8_t* p = (const uint8_t*)data;
  while (n) { DWORD w = 0; if (!WriteFile((HANDLE)h, p, (DWORD)n, &w, nullptr) || !w) return false; p += w; n -= w; }
  return true;
}
void Port::setDtrRts(bool dtr, bool rts) { if (h) { EscapeCommFunction((HANDLE)h, dtr ? SETDTR : CLRDTR); EscapeCommFunction((HANDLE)h, rts ? SETRTS : CLRRTS); } }
void Port::purge() { if (h) PurgeComm((HANDLE)h, PURGE_RXCLEAR); }
#else
static speed_t speedOf(int b) {
  switch (b) {
    case 1200: return B1200; case 2400: return B2400; case 4800: return B4800; case 9600: return B9600; case 19200: return B19200;
    case 38400: return B38400; case 57600: return B57600; case 115200: return B115200; case 230400: return B230400;
#ifdef B460800
    case 460800: return B460800;
#endif
#ifdef B921600
    case 921600: return B921600;
#endif
#ifdef B1000000
    case 1000000: return B1000000;
#endif
#ifdef B2000000
    case 2000000: return B2000000;
#endif
    default: return 0;
  }
}
bool Port::open(const std::string& path, int baud, std::string& err) {
  close();
  int f = ::open(path.c_str(), O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
  if (f < 0) {
    err = errno == EACCES ? "No permission for " + path + "."
#ifdef __linux__
                            " Add yourself to the dialout group (sudo usermod -aG dialout $USER) and log in again."
#endif
                          : errno == EBUSY ? "The port is in use by another program." : errno == ENOENT ? "The port is not there any more." : "The port cannot be opened (" + std::string(strerror(errno)) + ").";
    return false;
  }
  if (ioctl(f, TIOCEXCL) != 0 && errno == EBUSY) { ::close(f); err = "The port is in use by another program."; return false; }
  termios t;
  if (tcgetattr(f, &t) != 0) { ::close(f); err = "This is not a serial port."; return false; }
  cfmakeraw(&t);
  t.c_cflag |= CLOCAL | CREAD; t.c_cflag &= ~(CSTOPB | PARENB | CRTSCTS); t.c_cflag = (t.c_cflag & ~CSIZE) | CS8;
  t.c_iflag &= ~(IXON | IXOFF | IXANY);
  t.c_cc[VMIN] = 0; t.c_cc[VTIME] = 0;
  speed_t sp = speedOf(baud);
  if (sp) { cfsetispeed(&t, sp); cfsetospeed(&t, sp); } else { cfsetispeed(&t, B115200); cfsetospeed(&t, B115200); }
  if (tcsetattr(f, TCSANOW, &t) != 0) { ::close(f); err = "The port does not accept the settings."; return false; }
#ifdef __APPLE__
  if (!sp) { speed_t s = (speed_t)baud; ioctl(f, IOSSIOSPEED, &s); }
#endif
  tcflush(f, TCIOFLUSH);
  fd = f;
  return true;
}
void Port::close() { if (fd >= 0) { ::close(fd); fd = -1; } }
bool Port::isOpen() const { return fd >= 0; }
int Port::read(uint8_t* buf, int n, int timeoutMs) {
  if (fd < 0) return -1;
  pollfd p = { fd, POLLIN, 0 };
  int r = poll(&p, 1, timeoutMs);
  if (r < 0) return errno == EINTR ? 0 : -1;
  if (r == 0) return 0;
  if (p.revents & (POLLERR | POLLHUP | POLLNVAL)) return -1;
  ssize_t k = ::read(fd, buf, n);
  if (k < 0) return errno == EAGAIN || errno == EINTR ? 0 : -1;
  if (k == 0) return -1;      // readable but no data: the device is gone
  return (int)k;
}
bool Port::write(const void* data, size_t n) {
  if (fd < 0) return false;
  const uint8_t* p = (const uint8_t*)data;
  int idle = 0;
  while (n) {
    ssize_t w = ::write(fd, p, n);
    if (w < 0) {
      if (errno == EAGAIN || errno == EINTR) { pollfd q = { fd, POLLOUT, 0 }; if (poll(&q, 1, 200) <= 0 && ++idle > 10) return false; continue; }
      return false;
    }
    p += w; n -= (size_t)w; idle = 0;
  }
  return true;
}
void Port::setDtrRts(bool dtr, bool rts) {
  if (fd < 0) return;
  int b = TIOCM_DTR; ioctl(fd, dtr ? TIOCMBIS : TIOCMBIC, &b);
  b = TIOCM_RTS; ioctl(fd, rts ? TIOCMBIS : TIOCMBIC, &b);
}
void Port::purge() { if (fd >= 0) tcflush(fd, TCIFLUSH); }
#endif

}  // namespace serial
