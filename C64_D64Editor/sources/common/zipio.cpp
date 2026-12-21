#include "zipio.h"
#include "miniz.h"
#include <cstring>
#include <utility>

namespace zipio {
bool isZip(const std::vector<uint8_t>& d) { return d.size() >= 4 && d[0] == 0x50 && d[1] == 0x4b; }
bool read(const std::vector<uint8_t>& d, std::vector<Entry>& out) {
  mz_zip_archive z; memset(&z, 0, sizeof z);
  if (!mz_zip_reader_init_mem(&z, d.data(), d.size(), 0)) return false;
  int n = (int)mz_zip_reader_get_num_files(&z);
  for (int i = 0; i < n; i++) {
    mz_zip_archive_file_stat st;
    if (!mz_zip_reader_file_stat(&z, i, &st) || st.m_is_directory) continue;
    size_t sz = 0;
    void* p = mz_zip_reader_extract_to_heap(&z, i, &sz, 0);
    if (!p) continue;   // unsupported compression: skip the entry
    Entry e;
    e.path = st.m_filename;
    size_t s = e.path.find_last_of('/');
    e.name = s == std::string::npos ? e.path : e.path.substr(s + 1);
    e.data.assign((uint8_t*)p, (uint8_t*)p + sz);
    mz_free(p);
    out.push_back(std::move(e));
  }
  mz_zip_reader_end(&z);
  return true;
}
Writer::Writer() {
  mz_zip_archive* a = new mz_zip_archive; memset(a, 0, sizeof *a);
  if (!mz_zip_writer_init_heap(a, 0, 1 << 16)) { delete a; a = nullptr; }
  z = a;
}
Writer::~Writer() { if (z) { mz_zip_writer_end((mz_zip_archive*)z); delete (mz_zip_archive*)z; } }
bool Writer::add(const std::string& name, const void* data, size_t n) {
  return z && mz_zip_writer_add_mem((mz_zip_archive*)z, name.c_str(), data, n, MZ_DEFAULT_LEVEL);
}
bool Writer::finish(std::vector<uint8_t>& out) {
  if (!z) return false;
  void* buf = nullptr; size_t sz = 0;
  if (!mz_zip_writer_finalize_heap_archive((mz_zip_archive*)z, &buf, &sz)) return false;
  out.assign((uint8_t*)buf, (uint8_t*)buf + sz);
  mz_free(buf);
  return true;
}
}
