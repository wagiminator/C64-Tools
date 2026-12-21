#include "song.h"
#include "driver.h"
#include "http.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <set>
#include <cstdio>
#include <cstdlib>

namespace trk {

static const char* NAMES[12] = { "C-", "C#", "D-", "D#", "E-", "F-", "F#", "G-", "G#", "A-", "A#", "B-" };
static const double PAL = 985248;

std::string noteName(int n) {
  if (!n) return "\xC2\xB7\xC2\xB7\xC2\xB7";
  if (n == NOTE_OFF) return "===";
  n -= 1;
  return std::string(NAMES[n % 12]) + std::to_string(n / 12);
}
Pattern emptyRows() { return Pattern(MAXROWS, Row{ 0, 0, 0, 0 }); }
Instrument newInstrument(const std::string& name) { Instrument i; i.name = name; return i; }
Song newSong() {
  Song s;
  s.instruments.push_back(newInstrument("Pulse"));
  s.patterns = { emptyRows(), emptyRows(), emptyRows() };
  Pos p; p.p = { 0, 1, 2 };
  s.order.push_back(p);
  return s;
}

// ---------------------------------------------------------------- files
static std::u32string u32(const std::string& s) {
  std::u32string o;
  for (size_t i = 0; i < s.size();) {
    unsigned char b = s[i]; char32_t c = b; size_t k = 1;
    if (b >= 0xF0 && i + 3 < s.size()) { c = ((b & 7u) << 18) | ((s[i + 1] & 63u) << 12) | ((s[i + 2] & 63u) << 6) | (s[i + 3] & 63u); k = 4; }
    else if (b >= 0xE0 && b < 0xF0 && i + 2 < s.size()) { c = ((b & 15u) << 12) | ((s[i + 1] & 63u) << 6) | (s[i + 2] & 63u); k = 3; }
    else if (b >= 0xC0 && b < 0xE0 && i + 1 < s.size()) { c = ((b & 31u) << 6) | (s[i + 1] & 63u); k = 2; }
    o += c; i += k;
  }
  return o;
}
static std::string utf8(const std::u32string& w) {
  std::string o;
  for (char32_t c : w) {
    if (c < 0x80) o += (char)c;
    else if (c < 0x800) { o += (char)(0xC0 | (c >> 6)); o += (char)(0x80 | (c & 63)); }
    else if (c < 0x10000) { o += (char)(0xE0 | (c >> 12)); o += (char)(0x80 | ((c >> 6) & 63)); o += (char)(0x80 | (c & 63)); }
    else { o += (char)(0xF0 | (c >> 18)); o += (char)(0x80 | ((c >> 12) & 63)); o += (char)(0x80 | ((c >> 6) & 63)); o += (char)(0x80 | (c & 63)); }
  }
  return o;
}
static std::string cut(const std::string& s, size_t n) { auto w = u32(s); if (w.size() > n) w.resize(n); return utf8(w); }
static std::string jstr(const std::string& s) {
  std::string o = "\"";
  for (unsigned char c : s) {
    if (c == '"') o += "\\\""; else if (c == '\\') o += "\\\\"; else if (c == '\n') o += "\\n"; else if (c == '\r') o += "\\r"; else if (c == '\t') o += "\\t";
    else if (c == '\b') o += "\\b"; else if (c == '\f') o += "\\f";
    else if (c < 0x20) { char b[8]; snprintf(b, sizeof b, "\\u%04x", c); o += b; } else o += (char)c;
  }
  return o + "\"";
}
static std::string b(bool v) { return v ? "true" : "false"; }
static std::string n(int v) { return std::to_string(v); }

std::string toJSON(const Song& s) {
  std::string o = "{\"format\":\"c64-sid-tracker\",\"version\":1,\"name\":" + jstr(s.name) + ",\"author\":" + jstr(s.author) + ",\"released\":" + jstr(s.released) +
                  ",\"speed\":" + n(s.speed) + ",\"rows\":" + n(s.rows) + ",\"multi\":" + n(s.multi) + ",\"model\":" + n(s.model) + ",\"load\":" + n(s.load) + ",\"instruments\":[";
  for (size_t k = 0; k < s.instruments.size(); k++) {
    const Instrument& i = s.instruments[k];
    o += (k ? "," : "") + std::string("{\"name\":") + jstr(i.name) + ",\"ad\":" + n(i.ad) + ",\"sr\":" + n(i.sr) + ",\"hr\":" + b(i.hr) + ",\"wave\":[";
    for (size_t w = 0; w < i.wave.size(); w++) o += (w ? "," : "") + std::string("{\"w\":") + n(i.wave[w].w) + ",\"n\":" + n(i.wave[w].n) + ",\"abs\":" + b(i.wave[w].abs) + "}";
    o += "],\"loop\":" + n(i.loop) + ",\"pw\":" + n(i.pw) + ",\"pspeed\":" + n(i.pspeed) + ",\"pmin\":" + n(i.pmin) + ",\"pmax\":" + n(i.pmax) + ",\"vdel\":" + n(i.vdel) +
         ",\"vspd\":" + n(i.vspd) + ",\"vdep\":" + n(i.vdep) + ",\"filter\":" + b(i.filter) + ",\"ftype\":" + n(i.ftype) + ",\"fres\":" + n(i.fres) + ",\"fcut\":" + n(i.fcut) +
         ",\"fsweep\":" + n(i.fsweep) + "}";
  }
  o += "],\"patterns\":[";
  for (size_t p = 0; p < s.patterns.size(); p++) {
    o += p ? ",[" : "[";
    bool first = true;
    for (size_t r = 0; r < s.patterns[p].size(); r++) {
      const Row& x = s.patterns[p][r];
      if (!(x[0] || x[1] || x[2] || x[3])) continue;
      o += (first ? "[" : ",[") + n((int)r) + "," + n(x[0]) + "," + n(x[1]) + "," + n(x[2]) + "," + n(x[3]) + "]";
      first = false;
    }
    o += "]";
  }
  o += "],\"order\":[";
  for (size_t k = 0; k < s.order.size(); k++) {
    const Pos& x = s.order[k];
    o += (k ? "," : "") + std::string("{\"p\":[") + n(x.p[0]) + "," + n(x.p[1]) + "," + n(x.p[2]) + "],\"t\":[" + n(x.t[0]) + "," + n(x.t[1]) + "," + n(x.t[2]) + "]}";
  }
  return o + "],\"loop\":" + n(s.loop) + "}";
}

// Math.round(+v) with the JavaScript conversions; NaN (missing, text that is no number): the default
static bool jsNum(const json::Value& v, double& out) {
  switch (v.type) {
    case json::Value::Number: out = v.n; return std::isfinite(v.n);
    case json::Value::Bool: out = v.b ? 1 : 0; return true;
    case json::Value::String: {
      std::string t = v.s;
      size_t a = t.find_first_not_of(" \t\r\n"), e = t.find_last_not_of(" \t\r\n");
      if (a == std::string::npos) { out = 0; return true; }
      t = t.substr(a, e - a + 1);
      char* end = nullptr;
      out = t.size() > 2 && t[0] == '0' && (t[1] == 'x' || t[1] == 'X') ? (double)strtoll(t.c_str() + 2, &end, 16) : strtod(t.c_str(), &end);
      return end && *end == 0 && std::isfinite(out);
    }
    default: return false;
  }
}
static int clampv(const json::Value& v, int a, int bb, int d) {
  double x;
  if (!jsNum(v, x)) return d;
  x = std::floor(x + 0.5);
  return (int)std::max((double)a, std::min((double)bb, x));
}
static bool truthy(const json::Value& v) {
  switch (v.type) {
    case json::Value::Bool: return v.b;
    case json::Value::Number: return v.n != 0 && !std::isnan(v.n);
    case json::Value::String: return !v.s.empty();
    case json::Value::Array: case json::Value::Object: return true;
    default: return false;
  }
}
static std::string jstrOr(const json::Value& v, const std::string& d) {
  if (!truthy(v)) return d;
  if (v.type == json::Value::String) return v.s;
  if (v.type == json::Value::Number) { char b[32]; snprintf(b, sizeof b, "%g", v.n); return b; }
  if (v.type == json::Value::Bool) return v.b ? "true" : "false";
  return d;
}
static Instrument cleanInstrument(const json::Value& i) {
  Instrument d = newInstrument();
  d.name = cut(jstrOr(i["name"], "Instrument"), 24);
  d.ad = clampv(i["ad"], 0, 255, d.ad); d.sr = clampv(i["sr"], 0, 255, d.sr);
  d.hr = !(i["hr"].type == json::Value::Bool && !i["hr"].b);
  d.wave.clear();
  if (i["wave"].type == json::Value::Array)
    for (size_t k = 0; k < i["wave"].a.size() && k < 32; k++) {
      const json::Value& w = i["wave"].a[k];
      WaveStep s;
      s.abs = truthy(w["abs"]);
      s.w = clampv(w["w"], 0, 254, 0x41);
      s.n = s.abs ? clampv(w["n"], 0, 94, 48) : clampv(w["n"], -64, 63, 0);
      d.wave.push_back(s);
    }
  if (d.wave.empty()) d.wave.push_back(WaveStep());
  d.loop = clampv(i["loop"], -1, (int)d.wave.size() - 1, -1);
  d.pw = clampv(i["pw"], 0, 4095, d.pw); d.pspeed = clampv(i["pspeed"], 0, 255, 0);
  d.pmin = clampv(i["pmin"], 0, 4095, d.pmin); d.pmax = clampv(i["pmax"], 0, 4095, d.pmax);
  d.vdel = clampv(i["vdel"], 0, 255, 0); d.vspd = clampv(i["vspd"], 0, 31, 0); d.vdep = clampv(i["vdep"], 0, 15, 0);
  d.filter = truthy(i["filter"]); d.ftype = clampv(i["ftype"], 0, 7, 1); d.fres = clampv(i["fres"], 0, 15, 8);
  d.fcut = clampv(i["fcut"], 0, 255, 96); d.fsweep = clampv(i["fsweep"], -128, 127, 0);
  return d;
}
Song fromJSON(const std::string& text) {
  bool ok = false;
  json::Value d = json::parse(text, &ok);
  if (!ok || d.type != json::Value::Object || d["format"].str() != "c64-sid-tracker") throw Error("This is not a song of the C64 SID Tracker.");
  Song s = newSong();
  s.name = cut(jstrOr(d["name"], "Untitled"), 32);
  s.author = cut(jstrOr(d["author"], ""), 32);
  s.released = cut(jstrOr(d["released"], ""), 32);
  s.speed = clampv(d["speed"], 1, 31, 6);
  s.rows = clampv(d["rows"], 1, MAXROWS, 32);
  s.multi = clampv(d["multi"], 1, 4, 1);
  s.model = d["model"].type == json::Value::Number && d["model"].n == 8580 ? 8580 : 6581;
  s.load = clampv(d["load"], 0x0800, 0xF000, 0x1000) & 0xFF00;
  s.instruments.clear();
  if (d["instruments"].type == json::Value::Array)
    for (size_t k = 0; k < d["instruments"].a.size() && k < (size_t)MAXINS; k++) s.instruments.push_back(cleanInstrument(d["instruments"].a[k]));
  if (s.instruments.empty()) s.instruments.push_back(newInstrument("Pulse"));
  s.patterns.clear();
  if (d["patterns"].type == json::Value::Array)
    for (size_t k = 0; k < d["patterns"].a.size() && k < (size_t)MAXPAT; k++) {
      Pattern p = emptyRows();
      const json::Value& rows = d["patterns"].a[k];
      if (rows.type == json::Value::Array)
        for (auto& r : rows.a) {
          double x = 0;
          int i = jsNum(r[(size_t)0], x) ? (int)(int64_t)std::trunc(x) : 0;
          if (i < 0 || i >= MAXROWS) continue;
          p[i] = { clampv(r[(size_t)1], 0, NOTE_OFF, 0), clampv(r[(size_t)2], 0, MAXINS, 0), clampv(r[(size_t)3], 0, 15, 0), clampv(r[(size_t)4], 0, 255, 0) };
        }
      s.patterns.push_back(p);
    }
  if (s.patterns.empty()) s.patterns.push_back(emptyRows());
  int np = (int)s.patterns.size();
  s.order.clear();
  if (d["order"].type == json::Value::Array)
    for (size_t k = 0; k < d["order"].a.size() && k < (size_t)MAXPOS; k++) {
      const json::Value& o = d["order"].a[k];
      Pos ps;
      for (int v = 0; v < 3; v++) {
        ps.p[v] = clampv(o["p"].type == json::Value::Array ? o["p"][(size_t)v] : json::Value(), 0, np - 1, 0);
        ps.t[v] = clampv(o["t"].type == json::Value::Array ? o["t"][(size_t)v] : json::Value(), -32, 31, 0);
      }
      s.order.push_back(ps);
    }
  if (s.order.empty()) s.order.push_back(Pos());
  s.loop = clampv(d["loop"], 0, (int)s.order.size() - 1, 0);
  return s;
}

// ---------------------------------------------------------------- the player data
int FREQ[96];
static bool freqInit = [] {
  FREQ[0] = 0;
  for (int k = 0; k < 95; k++) FREQ[k + 1] = (int)std::min(65535.0, std::floor(440 * std::pow(2.0, (k - 57) / 12.0) * 16777216 / PAL + 0.5));
  return true;
}();

Bytes packPattern(const Pattern& rows, int len, int insCount) {
  Bytes out;
  int empty = 0;
  auto flush = [&]() { while (empty > 0) { int k = std::min(64, empty); out.push_back((uint8_t)(0xC0 + k - 1)); empty -= k; } };
  for (int i = 0; i < len; i++) {
    const Row& r = rows[i];
    int note = r[0], ins = r[1] <= insCount ? r[1] : 0, cmd = r[2], par = r[3];
    if (!note && !ins && !cmd) { empty++; continue; }
    flush();
    if (ins) out.push_back((uint8_t)(0xA0 + ins));
    if (cmd) { out.push_back((uint8_t)(0x80 + cmd)); out.push_back((uint8_t)par); }
    if (note >= 1 && note <= 95) out.push_back((uint8_t)note);
    else if (note == NOTE_OFF) out.push_back(0x61);
    else { empty = 1; continue; }
  }
  flush();
  out.push_back(0);
  return out;
}

struct WaveTable { std::vector<int> w, n, start; };
static WaveTable waveTable(const Song& s) {
  WaveTable t{ { 0xFF }, { 0xFF }, { 0 } };
  for (auto& ins : s.instruments) {
    int st = (int)t.w.size();
    t.start.push_back(st);
    for (auto& x : ins.wave) { t.w.push_back(x.w & 0xFE); t.n.push_back(x.abs ? 0x80 | (x.n + 1) : x.n & 0x7F); }
    t.w.push_back(0xFF);
    t.n.push_back(ins.loop >= 0 && ins.loop < (int)ins.wave.size() ? st + ins.loop : 0xFF);
  }
  if (t.w.size() > 255) throw Error("The wave programs of all instruments are too long together (" + std::to_string(t.w.size() - 1) + " of 254 steps).");
  return t;
}

Build build(const Song& song, const BuildOpts& opts) {
  int load = (opts.load >= 0 ? opts.load : song.load) & 0xFF00;
  std::vector<int> bytes(drv::CODE, drv::CODE + sizeof drv::CODE);
  int off = load - 0x1000;
  for (int r : drv::RELOCS) bytes[r] = (bytes[r] + (off >> 8)) & 0xFF;
  std::map<std::string, int> tables;
  auto table = [&](const std::string& name, const std::vector<int>& data) { tables[name] = load + (int)bytes.size(); for (int x : data) bytes.push_back(x & 0xFF); };
  std::vector<int> f(96);
  for (int k = 0; k < 96; k++) f[k] = FREQ[k] & 0xFF;
  table("freqlo", f);
  for (int k = 0; k < 96; k++) f[k] = FREQ[k] >> 8;
  table("freqhi", f);
  auto field = [&](const std::function<int(const Instrument&)>& fn) {
    std::vector<int> v = { 0 };
    for (auto& x : song.instruments) v.push_back(fn(x));
    return v;
  };
  WaveTable wt = waveTable(song);
  table("i_ad", field([](const Instrument& x) { return x.ad; }));
  table("i_sr", field([](const Instrument& x) { return x.sr; }));
  table("i_wave", wt.start);
  table("i_pw", field([](const Instrument& x) { return x.pw >> 4; }));
  table("i_pspl", field([](const Instrument& x) { return (x.pspeed * 16) & 0xFF; }));
  table("i_psph", field([](const Instrument& x) { return (x.pspeed * 16) >> 8; }));
  table("i_pmin", field([](const Instrument& x) { return std::min(x.pmin, x.pmax) >> 4; }));
  table("i_pmax", field([](const Instrument& x) { return std::max(x.pmin, x.pmax) >> 4; }));
  table("i_vdel", field([](const Instrument& x) { return x.vdel; }));
  table("i_vspd", field([](const Instrument& x) { return x.vspd; }));
  table("i_vdep", field([](const Instrument& x) { return x.vdep; }));
  table("i_flags", field([](const Instrument& x) { return (x.hr ? 1 : 0) | (x.filter ? 2 : 0); }));
  table("i_fcut", field([](const Instrument& x) { return x.fcut; }));
  table("i_fswp", field([](const Instrument& x) { return x.fsweep & 0xFF; }));
  table("i_fres", field([](const Instrument& x) { return x.fres << 4; }));
  table("i_ftyp", field([](const Instrument& x) { return (x.ftype & 7) << 4; }));
  table("wtw", wt.w);
  table("wtn", wt.n);

  bool pattern = opts.pattern >= 0;
  std::vector<int> positions;
  if (pattern) positions.push_back(opts.pattern);
  else for (size_t k = 0; k < song.order.size(); k++) positions.push_back((int)k);
  int loop = pattern ? 0 : song.loop;
  std::set<int> used;
  std::vector<std::vector<int>> lists, posIndex;
  std::vector<std::map<int, int>> byteToPos;
  for (int v = 0; v < 3; v++) {
    std::vector<int> list, idx;
    std::map<int, int> map;
    int prev = 0;
    bool anyT = false;
    for (int p : positions) if (song.order[p].t[v] != 0) anyT = true;
    for (size_t k = 0; k < positions.size(); k++) {
      const Pos& o = song.order[positions[k]];
      int t = o.t[v];
      idx.push_back((int)list.size());
      if (t != prev || ((int)k == loop && anyT) || pattern) list.push_back(0xA0 + t);
      prev = t;
      map[(int)list.size()] = positions[k];
      list.push_back(o.p[v]);
      used.insert(o.p[v]);
    }
    list.push_back(0xFF); list.push_back(idx[loop]);
    if (list.size() > 255) throw Error("The order list is too long for voice " + std::to_string(v + 1) + ".");
    lists.push_back(list); posIndex.push_back(idx); byteToPos.push_back(map);
  }
  int maxPat = *used.rbegin();
  std::vector<int> listAddr;
  for (int k = 0; k < 3; k++) { int a = load + (int)bytes.size(); table("o" + std::to_string(k), lists[k]); listAddr.push_back(a); }
  std::vector<int> patAddr;
  for (int i = 0; i <= maxPat; i++) {
    if (!used.count(i)) { patAddr.push_back(0); continue; }
    patAddr.push_back(load + (int)bytes.size());
    Bytes packed = packPattern(song.patterns[i], song.rows, (int)song.instruments.size());
    for (uint8_t x : packed) bytes.push_back(x);
  }
  int tabStart = tables["patlo"] = load + (int)bytes.size();
  for (int a : patAddr) bytes.push_back(a & 0xFF);
  tables["pathi"] = load + (int)bytes.size();
  for (int a : patAddr) bytes.push_back(a >> 8);
  for (auto& p : drv::PATCHES) {
    int a = tables[p.table] + p.add;
    bytes[p.at] = a & 0xFF; bytes[p.at + 1] = a >> 8;
  }
  std::map<std::string, int> L;
  for (const drv::Label* l = drv::LABELS; l->name; l++) L[l->name] = l->off;
  auto poke = [&](const char* label, int k, int val) { bytes[L[label] + k] = val & 0xFF; };
  for (int v = 0; v < 3; v++) { poke("olo", v, listAddr[v]); poke("ohi", v, listAddr[v] >> 8); }
  int startPos = std::max(0, std::min((int)positions.size() - 1, pattern ? 0 : opts.start));
  for (int v = 0; v < 3; v++) {
    poke("startpos", v, posIndex[v][startPos]);
    poke("starttr", v, song.order[positions[startPos]].t[v]);
  }
  poke("skiprows", 0, std::max(0, std::min(song.rows - 1, opts.row)));
  poke("initspd", 0, opts.speed ? opts.speed : song.speed);
  int cia = song.multi > 1 ? (int)std::floor(19656.0 / song.multi + 0.5) - 1 : 0;
  poke("cialo", 0, cia); poke("ciahi", 0, cia >> 8);
  poke("autoplay", 0, opts.autoplay ? 1 : 0);
  poke("keepsid", 0, opts.keep ? 1 : 0);
  int end = load + (int)bytes.size() - 1;
  if (end > 0xFFFF) throw Error("The song does not fit in the C64 memory at this load address.");
  Build b;
  b.bytes.resize(bytes.size());
  for (size_t i = 0; i < bytes.size(); i++) b.bytes[i] = (uint8_t)(bytes[i] & 0xFF);
  b.load = load; b.end = end;
  for (auto& [k, v] : L) b.labels[k] = load + v;
  b.init = load; b.play = load + 3; b.jam = load + 6;
  b.positions = positions; b.byteToPos = byteToPos; b.waveStart = wt.start; b.waveLen = (int)wt.w.size();
  b.dataSize = (int)bytes.size() - (int)sizeof drv::CODE; b.tableEnd = tabStart;
  return b;
}

int speedAt(const Song& song, int pos, int row) {
  int sp = song.speed;
  for (int p = 0; p <= pos && p < (int)song.order.size(); p++) {
    int last = p == pos ? row : song.rows;
    for (int r = 0; r < last; r++)
      for (int v = 0; v < 3; v++) {
        const Row& c = song.patterns[song.order[p].p[v]][r];
        if (c[2] == 15 && c[3]) sp = c[3];
      }
  }
  return sp;
}

static Bytes latin1(const std::string& s, int n) {
  Bytes a(n, 0);
  auto w = u32(s);
  for (int i = 0; i < std::min(n, (int)w.size()); i++) a[i] = w[i] < 256 ? (uint8_t)w[i] : 63;
  return a;
}
Bytes psid(const Song& song) {
  Build b = build(song);
  Bytes h(0x7C, 0);
  auto w16 = [&](int o, int v) { h[o] = (v >> 8) & 0xFF; h[o + 1] = v & 0xFF; };
  h[0] = 'P'; h[1] = 'S'; h[2] = 'I'; h[3] = 'D';
  w16(4, 2); w16(6, 0x7C); w16(8, 0); w16(0x0A, b.init); w16(0x0C, b.play);
  w16(0x0E, 1); w16(0x10, 1);
  h[0x15] = song.multi > 1 ? 1 : 0;
  Bytes t = latin1(song.name, 32); std::copy(t.begin(), t.end(), h.begin() + 0x16);
  t = latin1(song.author, 32); std::copy(t.begin(), t.end(), h.begin() + 0x36);
  t = latin1(song.released, 32); std::copy(t.begin(), t.end(), h.begin() + 0x56);
  w16(0x76, (1 << 2) | ((song.model == 8580 ? 2 : 1) << 4));
  Bytes out = h;
  out.push_back((uint8_t)(b.load & 0xFF)); out.push_back((uint8_t)(b.load >> 8));
  out.insert(out.end(), b.bytes.begin(), b.bytes.end());
  return out;
}
Bytes prg(const Song& song) {
  Build b = build(song);
  Bytes out = { (uint8_t)(b.load & 0xFF), (uint8_t)(b.load >> 8) };
  out.insert(out.end(), b.bytes.begin(), b.bytes.end());
  return out;
}
static std::string petscii(const std::string& s) {
  std::string o;
  for (char32_t c : u32(s)) {
    if (c >= 'a' && c <= 'z') c -= 32;
    o += (c >= 0x20 && c <= 0x5F) || c == '\r' ? (char)c : '?';
  }
  return o;
}
Bytes runnable(const Song& song) {
  Build b = build(song);
  if (b.load < 0x0A00 || b.end >= 0xA000) throw Error("A program to RUN needs the music between $0A00 and $9FFF (load address in the song settings).");
  int base = 0x0801;
  std::vector<int> code = { 0x0B, 0x08, 0x0A, 0x00, 0x9E, 0x32, 0x30, 0x36, 0x31, 0x00, 0x00, 0x00 };
  std::string title = petscii(song.name) + (song.author.empty() ? std::string() : "\r" + petscii("by " + song.author)) + "\r";
  int latch = (int)std::floor(19656.0 / (song.multi ? song.multi : 1) + 0.5) - 1;
  int start = base + (int)code.size();
  std::vector<int> prog = {
    0x78,
    0xA9, 0, 0x8D, 0x14, 0x03,
    0xA9, 0, 0x8D, 0x15, 0x03,
    0xA9, latch & 0xFF, 0x8D, 0x04, 0xDC,
    0xA9, latch >> 8, 0x8D, 0x05, 0xDC,
    0xA9, 0x11, 0x8D, 0x0E, 0xDC,
    0xA9, 0x00, 0x20, b.init & 0xFF, b.init >> 8,
    0x58,
    0xA2, 0x00,
    0xBD, 0, 0, 0xF0, 0x06, 0x20, 0xD2, 0xFF, 0xE8, 0xD0, 0xF5,
    0x60,
  };
  int irqAt = start + (int)prog.size();
  for (int x : { 0x20, b.play & 0xFF, b.play >> 8, 0x4C, 0x31, 0xEA }) prog.push_back(x);
  int textAt = start + (int)prog.size();
  prog[2] = irqAt & 0xFF; prog[7] = irqAt >> 8;
  prog[35] = textAt & 0xFF; prog[36] = textAt >> 8;
  for (size_t i = 0; i < title.size() && i < 200; i++) prog.push_back((unsigned char)title[i]);
  prog.push_back(0);
  code.insert(code.end(), prog.begin(), prog.end());
  int size = b.end + 1 - base;
  Bytes out((size_t)size + 2, 0);
  out[0] = 0x01; out[1] = 0x08;
  for (size_t i = 0; i < code.size() && 2 + i < out.size(); i++) out[2 + i] = (uint8_t)code[i];
  if (base + (int)code.size() > b.load) throw Error("The title is too long for this load address.");
  std::copy(b.bytes.begin(), b.bytes.end(), out.begin() + 2 + b.load - base);
  return out;
}

}  // namespace trk
