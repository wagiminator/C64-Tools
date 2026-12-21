#include "http.h"
#include "app.h"
#include <algorithm>
#include <thread>
#include <cstring>
#include <cstdlib>
#ifdef _WIN32
#include <windows.h>
#include <winhttp.h>
#else
#include <dlfcn.h>
#endif

namespace http {

#ifdef _WIN32
static std::wstring wide(const std::string& s) {
  int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
  std::wstring w(n ? n - 1 : 0, L'\0');
  if (n) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, &w[0], n);
  return w;
}
bool available() { return true; }
Response get(const std::string& url, const std::vector<std::string>& headers) {
  Response r;
  std::wstring wu = wide(url);
  URL_COMPONENTS uc; memset(&uc, 0, sizeof uc); uc.dwStructSize = sizeof uc;
  wchar_t host[256], path[4096];
  uc.lpszHostName = host; uc.dwHostNameLength = 256; uc.lpszUrlPath = path; uc.dwUrlPathLength = 4096;
  wchar_t extra[4096]; uc.lpszExtraInfo = extra; uc.dwExtraInfoLength = 4096;
  if (!WinHttpCrackUrl(wu.c_str(), 0, 0, &uc)) { r.error = "bad address"; return r; }
  std::wstring full = std::wstring(path, uc.dwUrlPathLength) + std::wstring(extra, uc.dwExtraInfoLength);
  HINTERNET s = WinHttpOpen(L"wagiminator-pc-tools/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
  if (!s) s = WinHttpOpen(L"wagiminator-pc-tools/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
  if (!s) { r.error = "no connection"; return r; }
  DWORD redir = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS; WinHttpSetOption(s, WINHTTP_OPTION_REDIRECT_POLICY, &redir, sizeof redir);
  HINTERNET c = WinHttpConnect(s, std::wstring(host, uc.dwHostNameLength).c_str(), uc.nPort, 0);
  HINTERNET q = c ? WinHttpOpenRequest(c, L"GET", full.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, uc.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0) : nullptr;
  if (q) {
    for (auto& h : headers) { std::wstring wh = wide(h); WinHttpAddRequestHeaders(q, wh.c_str(), (DWORD)-1, WINHTTP_ADDREQ_FLAG_ADD); }
    if (WinHttpSendRequest(q, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) && WinHttpReceiveResponse(q, nullptr)) {
      DWORD code = 0, sz = sizeof code;
      WinHttpQueryHeaders(q, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &code, &sz, WINHTTP_NO_HEADER_INDEX);
      r.status = (int)code;
      for (;;) {
        DWORD avail = 0; if (!WinHttpQueryDataAvailable(q, &avail) || !avail) break;
        size_t at = r.body.size(); r.body.resize(at + avail);
        DWORD got = 0; if (!WinHttpReadData(q, r.body.data() + at, avail, &got)) break;
        r.body.resize(at + got);
      }
    } else r.error = "no connection";
    WinHttpCloseHandle(q);
  } else r.error = "no connection";
  if (c) WinHttpCloseHandle(c);
  WinHttpCloseHandle(s);
  return r;
}
#else
// libcurl, loaded when needed (no build dependency; every Linux desktop and macOS has it)
typedef void CURL;
struct Curl {
  void* lib = nullptr;
  CURL* (*init)() = nullptr; int (*setopt)(CURL*, int, ...) = nullptr; int (*perform)(CURL*) = nullptr;
  int (*getinfo)(CURL*, int, ...) = nullptr; void (*cleanup)(CURL*) = nullptr; const char* (*strerror)(int) = nullptr;
  void* (*slist_append)(void*, const char*) = nullptr; void (*slist_free_all)(void*) = nullptr;
  bool load() {
    if (lib) return init != nullptr;
    const char* names[] = {
#ifdef __APPLE__
      "/usr/lib/libcurl.4.dylib", "libcurl.4.dylib", "libcurl.dylib",
#else
      "libcurl.so.4", "libcurl-gnutls.so.4", "libcurl-nss.so.4", "libcurl.so",
#endif
    };
    for (auto n : names) if ((lib = dlopen(n, RTLD_NOW | RTLD_LOCAL))) break;
    if (!lib) { lib = (void*)1; return false; }
    init = (CURL * (*)()) dlsym(lib, "curl_easy_init"); setopt = (int (*)(CURL*, int, ...))dlsym(lib, "curl_easy_setopt");
    perform = (int (*)(CURL*))dlsym(lib, "curl_easy_perform"); getinfo = (int (*)(CURL*, int, ...))dlsym(lib, "curl_easy_getinfo");
    cleanup = (void (*)(CURL*))dlsym(lib, "curl_easy_cleanup"); strerror = (const char* (*)(int))dlsym(lib, "curl_easy_strerror");
    slist_append = (void* (*)(void*, const char*))dlsym(lib, "curl_slist_append"); slist_free_all = (void (*)(void*))dlsym(lib, "curl_slist_free_all");
    if (!init || !setopt || !perform || !getinfo || !cleanup) { init = nullptr; return false; }
    return true;
  }
} curl;
enum { OPT_URL = 10002, OPT_WRITEDATA = 10001, OPT_WRITEFUNCTION = 20011, OPT_FOLLOWLOCATION = 52, OPT_USERAGENT = 10018, OPT_HTTPHEADER = 10023,
       OPT_TIMEOUT = 13, OPT_CONNECTTIMEOUT = 78, OPT_NOSIGNAL = 99, INFO_RESPONSE_CODE = 0x200002 };
static size_t onData(char* p, size_t sz, size_t n, void* ud) { auto* v = (std::vector<uint8_t>*)ud; v->insert(v->end(), p, p + sz * n); return sz * n; }
bool available() { return curl.load(); }
Response get(const std::string& url, const std::vector<std::string>& headers) {
  Response r;
  if (!curl.load()) { r.error = "libcurl is not installed"; return r; }
  CURL* h = curl.init();
  if (!h) { r.error = "no connection"; return r; }
  void* list = nullptr;
  for (auto& x : headers) if (curl.slist_append) list = curl.slist_append(list, x.c_str());
  curl.setopt(h, OPT_URL, url.c_str());
  curl.setopt(h, OPT_FOLLOWLOCATION, 1L);
  curl.setopt(h, OPT_USERAGENT, "wagiminator-pc-tools/1.0");
  curl.setopt(h, OPT_NOSIGNAL, 1L);
  curl.setopt(h, OPT_CONNECTTIMEOUT, 20L);
  curl.setopt(h, OPT_TIMEOUT, 120L);
  if (list) curl.setopt(h, OPT_HTTPHEADER, list);
  curl.setopt(h, OPT_WRITEFUNCTION, &onData);
  curl.setopt(h, OPT_WRITEDATA, &r.body);
  int rc = curl.perform(h);
  long code = 0; curl.getinfo(h, INFO_RESPONSE_CODE, &code); r.status = (int)code;
  if (rc != 0) r.error = curl.strerror ? curl.strerror(rc) : "no connection";
  if (list && curl.slist_free_all) curl.slist_free_all(list);
  curl.cleanup(h);
  return r;
}
#endif

void getAsync(const std::string& url, std::function<void(Response)> cb, const std::vector<std::string>& headers) {
  std::thread([url, cb, headers]() {
    Response r = get(url, headers);
    app::runOnMain([cb, r]() { cb(r); });
  }).detach();
}
}  // namespace http

namespace json {
static const Value nullValue;
const Value& Value::operator[](const std::string& k) const { if (type == Object) for (auto& p : o) if (p.first == k) return p.second; return nullValue; }
const Value& Value::operator[](size_t i) const { return type == Array && i < a.size() ? a[i] : nullValue; }
namespace {
struct P {
  const char* p; const char* e; bool ok = true;
  void ws() { while (p < e && (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t')) p++; }
  static void utf8(std::string& s, unsigned c) {
    if (c < 0x80) s += (char)c; else if (c < 0x800) { s += (char)(0xC0 | (c >> 6)); s += (char)(0x80 | (c & 63)); }
    else if (c < 0x10000) { s += (char)(0xE0 | (c >> 12)); s += (char)(0x80 | ((c >> 6) & 63)); s += (char)(0x80 | (c & 63)); }
    else { s += (char)(0xF0 | (c >> 18)); s += (char)(0x80 | ((c >> 12) & 63)); s += (char)(0x80 | ((c >> 6) & 63)); s += (char)(0x80 | (c & 63)); }
  }
  std::string str() {
    std::string s; p++;
    while (p < e && *p != '"') {
      if (*p == '\\' && p + 1 < e) {
        p++;
        switch (*p) {
          case 'n': s += '\n'; break; case 't': s += '\t'; break; case 'r': s += '\r'; break; case 'b': s += '\b'; break; case 'f': s += '\f'; break;
          case 'u': {
            unsigned c = p + 4 < e ? (unsigned)strtoul(std::string(p + 1, 4).c_str(), nullptr, 16) : 0; p += 4;
            if (c >= 0xD800 && c < 0xDC00 && p + 6 < e && p[1] == '\\' && p[2] == 'u') { unsigned d = (unsigned)strtoul(std::string(p + 3, 4).c_str(), nullptr, 16); c = 0x10000 + ((c - 0xD800) << 10) + (d - 0xDC00); p += 6; }
            utf8(s, c); break;
          }
          default: s += *p;
        }
        p++;
      } else s += *p++;
    }
    if (p < e) p++; else ok = false;
    return s;
  }
  Value val(int depth) {
    Value v; ws();
    if (p >= e || depth > 200) { ok = false; return v; }
    if (*p == '{') {
      v.type = Value::Object; p++; ws();
      if (p < e && *p == '}') { p++; return v; }
      while (ok && p < e) {
        ws(); if (p >= e || *p != '"') { ok = false; break; }
        std::string k = str(); ws(); if (p >= e || *p != ':') { ok = false; break; } p++;
        v.o.push_back({ k, val(depth + 1) }); ws();
        if (p < e && *p == ',') { p++; continue; } if (p < e && *p == '}') { p++; break; } ok = false;
      }
    } else if (*p == '[') {
      v.type = Value::Array; p++; ws();
      if (p < e && *p == ']') { p++; return v; }
      while (ok && p < e) {
        v.a.push_back(val(depth + 1)); ws();
        if (p < e && *p == ',') { p++; continue; } if (p < e && *p == ']') { p++; break; } ok = false;
      }
    } else if (*p == '"') { v.type = Value::String; v.s = str(); }
    else if (!strncmp(p, "true", std::min<size_t>(4, e - p))) { v.type = Value::Bool; v.b = true; p += 4; }
    else if (!strncmp(p, "false", std::min<size_t>(5, e - p))) { v.type = Value::Bool; p += 5; }
    else if (!strncmp(p, "null", std::min<size_t>(4, e - p))) { p += 4; }
    else { char* q; v.type = Value::Number; v.n = strtod(p, &q); if (q == p) ok = false; p = q; }
    return v;
  }
};
}
Value parse(const std::string& t, bool* ok) { P p{ t.data(), t.data() + t.size() }; Value v = p.val(0); if (ok) *ok = p.ok; return v; }
}  // namespace json
