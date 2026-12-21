// ZIP archives (miniz): read all entries, write a new archive
#pragma once
#include <string>
#include <vector>
#include <cstdint>

namespace zipio {
struct Entry { std::string name, path; std::vector<uint8_t> data; };
bool isZip(const std::vector<uint8_t>& d);
bool read(const std::vector<uint8_t>& d, std::vector<Entry>& out);   // false = not a valid archive
struct Writer {
  void* z = nullptr;
  Writer(); ~Writer();
  bool add(const std::string& name, const void* data, size_t n);
  bool add(const std::string& name, const std::string& s) { return add(name, s.data(), s.size()); }
  bool finish(std::vector<uint8_t>& out);
};
}
