// HTTPS downloads without extra build dependencies: WinHTTP on Windows, the system's libcurl
// (loaded at run time) on Linux and macOS. Used by the tools that load files from GitHub.
#pragma once
#include <string>
#include <vector>
#include <functional>
#include <cstdint>
#include <utility>

namespace http {
struct Response { int status = 0; std::vector<uint8_t> body; std::string error; };
Response get(const std::string& url, const std::vector<std::string>& headers = {});   // blocking
// in a worker thread; the callback runs on the main thread
void getAsync(const std::string& url, std::function<void(Response)> cb, const std::vector<std::string>& headers = {});
bool available();
}

// a small JSON reader (enough for API answers)
namespace json {
struct Value {
  enum Type { Null, Bool, Number, String, Array, Object } type = Null;
  bool b = false; double n = 0; std::string s;
  std::vector<Value> a; std::vector<std::pair<std::string, Value>> o;
  const Value& operator[](const std::string& k) const;
  const Value& operator[](size_t i) const;
  std::string str(const std::string& def = "") const { return type == String ? s : def; }
};
Value parse(const std::string& text, bool* ok = nullptr);
}
