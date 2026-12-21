#include "psmodel.h"
#include "http.h"      // json::parse
#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <sstream>
#include <cstdio>

namespace ps {

const uint32_t PALETTE[16] = { 0x000000, 0xFFFFFF, 0x813338, 0x75CEC8, 0x8E3C97, 0x56AC4D, 0x2E2C9B, 0xEDF171,
                               0x8E5029, 0x553800, 0xC46C71, 0x4A4A4A, 0x7B7B7B, 0xA9FF9F, 0x706DEB, 0xB2B2B2 };
const char* NAMES[16] = { "black", "white", "red", "cyan", "purple", "green", "blue", "yellow", "orange", "brown",
                          "light red", "dark grey", "grey", "light green", "light blue", "light grey" };
static inline void rgbOf(int c, int& r, int& g, int& b) { uint32_t v = PALETTE[c & 15]; r = (v >> 16) & 255; g = (v >> 8) & 255; b = v & 255; }

static uint8_t ROM[4096];
static bool haveRom = false;
void setCharRom(const uint8_t* r) { memcpy(ROM, r, 4096); haveRom = true; }
const uint8_t* charRom() { return haveRom ? ROM : nullptr; }

// ================================================================ project
Sprite newSprite(const std::string& name) { Sprite s; s.name = name; return s; }
Bitmap newBitmap(bool mc) {
  Bitmap b;
  b.mc = mc;
  memset(b.screen, mc ? 0x00 : 0x10, 1000);
  return b;
}
Project newProject() {
  Project p;
  if (haveRom) memcpy(p.chars, ROM, 2048);
  memset(p.charCols, 14, 256);
  p.sprites.push_back(newSprite("sprite 0"));
  p.tiles.push_back(Bytes(4, 0x20));
  p.map.w = 64; p.map.h = 12; p.map.cells.assign(64 * 12, 0);
  p.bitmap = newBitmap(true);
  return p;
}

static const char* B64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
static std::string b64(const uint8_t* d, size_t n) {
  std::string o;
  for (size_t i = 0; i < n; i += 3) {
    uint32_t v = d[i] << 16 | (i + 1 < n ? d[i + 1] << 8 : 0) | (i + 2 < n ? d[i + 2] : 0);
    o += B64[(v >> 18) & 63]; o += B64[(v >> 12) & 63];
    o += i + 1 < n ? B64[(v >> 6) & 63] : '=';
    o += i + 2 < n ? B64[v & 63] : '=';
  }
  return o;
}
static Bytes unb64(const std::string& s) {
  Bytes o;
  uint32_t v = 0; int bits = 0;
  for (char c : s) {
    const char* p = strchr(B64, c);
    if (!p || !c) continue;
    v = (v << 6) | (uint32_t)(p - B64); bits += 6;
    if (bits >= 8) { bits -= 8; o.push_back((uint8_t)((v >> bits) & 0xFF)); }
  }
  return o;
}
static std::string esc(const std::string& s) {
  std::string o = "\"";
  for (unsigned char c : s) {
    if (c == '"') o += "\\\""; else if (c == '\\') o += "\\\\"; else if (c == '\n') o += "\\n"; else if (c == '\r') o += "\\r"; else if (c == '\t') o += "\\t";
    else if (c < 0x20) { char b[8]; snprintf(b, sizeof b, "\\u%04x", c); o += b; }
    else o += (char)c;
  }
  return o + "\"";
}

std::string toJSON(const Project& p) {
  std::ostringstream o;
  const Colors& c = p.colors;
  o << "{\"format\":\"c64-pixel-studio\",\"version\":1,\"name\":" << esc(p.name)
    << ",\"colors\":{\"bg\":" << c.bg << ",\"border\":" << c.border << ",\"sprMc1\":" << c.sprMc1 << ",\"sprMc2\":" << c.sprMc2
    << ",\"chrMc1\":" << c.chrMc1 << ",\"chrMc2\":" << c.chrMc2 << "},\"sprites\":[";
  for (size_t i = 0; i < p.sprites.size(); i++) {
    const Sprite& s = p.sprites[i];
    o << (i ? "," : "") << "{\"name\":" << esc(s.name) << ",\"data\":\"" << b64(s.data, 64) << "\",\"col\":" << s.col
      << ",\"mc\":" << (s.mc ? "true" : "false") << ",\"xe\":" << (s.xe ? "true" : "false") << ",\"ye\":" << (s.ye ? "true" : "false") << "}";
  }
  o << "],\"objects\":[";
  for (size_t i = 0; i < p.objects.size(); i++) {
    const Object& ob = p.objects[i];
    o << (i ? "," : "") << "{\"name\":" << esc(ob.name) << ",\"speed\":" << ob.speed << ",\"frames\":[";
    for (size_t f = 0; f < ob.frames.size(); f++) {
      o << (f ? "," : "") << "{\"layers\":[";
      for (size_t l = 0; l < ob.frames[f].layers.size(); l++) {
        const Layer& L = ob.frames[f].layers[l];
        o << (l ? "," : "") << "{\"s\":" << L.s << ",\"x\":" << L.x << ",\"y\":" << L.y << "}";
      }
      o << "]}";
    }
    o << "]}";
  }
  o << "],\"charMode\":\"" << (p.charMc ? "mc" : "hires") << "\",\"chars\":\"" << b64(p.chars, 2048) << "\",\"charCols\":\"" << b64(p.charCols, 256)
    << "\",\"tileW\":" << p.tileW << ",\"tileH\":" << p.tileH << ",\"tiles\":[";
  for (size_t i = 0; i < p.tiles.size(); i++) o << (i ? "," : "") << "\"" << b64(p.tiles[i].data(), p.tiles[i].size()) << "\"";
  Bytes cells(p.map.cells.size() * 2);
  for (size_t i = 0; i < p.map.cells.size(); i++) { cells[i * 2] = p.map.cells[i] & 0xFF; cells[i * 2 + 1] = p.map.cells[i] >> 8; }
  o << "],\"map\":{\"w\":" << p.map.w << ",\"h\":" << p.map.h << ",\"cells\":\"" << b64(cells.data(), cells.size()) << "\"}"
    << ",\"bitmap\":{\"mc\":" << (p.bitmap.mc ? "true" : "false") << ",\"bg\":" << p.bitmap.bg << ",\"border\":" << p.bitmap.border
    << ",\"bitmap\":\"" << b64(p.bitmap.bitmap, 8000) << "\",\"screen\":\"" << b64(p.bitmap.screen, 1000) << "\",\"color\":\"" << b64(p.bitmap.color, 1000) << "\"}}";
  return o.str();
}

static int num(const json::Value& v, int def) { return v.type == json::Value::Number ? (int)v.n : v.type == json::Value::Bool ? (v.b ? 1 : 0) : def; }
static bool truthy(const json::Value& v) { return v.type == json::Value::Bool ? v.b : v.type == json::Value::Number ? v.n != 0 : v.type == json::Value::String ? !v.s.empty() : false; }

Project fromJSON(const std::string& text) {
  bool ok = false;
  json::Value j = json::parse(text, &ok);
  if (!ok || j.type != json::Value::Object) throw Error("This is not a C64 Pixel Studio project.");
  const json::Value& fmt = j["format"];
  if (fmt.type == json::Value::String && fmt.s != "c64-pixel-studio") throw Error("This is not a C64 Pixel Studio project.");
  Project p = newProject();
  p.name = j["name"].str("untitled");
  if (p.name.empty()) p.name = "untitled";
  const json::Value& c = j["colors"];
  if (c.type == json::Value::Object) {
    p.colors.bg = num(c["bg"], p.colors.bg); p.colors.border = num(c["border"], p.colors.border);
    p.colors.sprMc1 = num(c["sprMc1"], p.colors.sprMc1); p.colors.sprMc2 = num(c["sprMc2"], p.colors.sprMc2);
    p.colors.chrMc1 = num(c["chrMc1"], p.colors.chrMc1); p.colors.chrMc2 = num(c["chrMc2"], p.colors.chrMc2);
  }
  const json::Value& sp = j["sprites"];
  if (sp.type == json::Value::Array && !sp.a.empty()) {
    p.sprites.clear();
    for (auto& s : sp.a) {
      Sprite n = newSprite(s["name"].str());
      Bytes d = unb64(s["data"].str());
      memcpy(n.data, d.data(), std::min<size_t>(64, d.size()));
      n.col = num(s["col"], 0) & 15; n.mc = truthy(s["mc"]); n.xe = truthy(s["xe"]); n.ye = truthy(s["ye"]);
      p.sprites.push_back(n);
    }
  }
  const json::Value& ob = j["objects"];
  if (ob.type == json::Value::Array) {
    for (auto& o : ob.a) {
      Object n;
      n.name = o["name"].str();
      n.speed = std::max(1, num(o["speed"], 8));
      for (auto& f : o["frames"].a) {
        Frame fr;
        for (auto& l : f["layers"].a) fr.layers.push_back({ num(l["s"], 0), num(l["x"], 0), num(l["y"], 0) });
        n.frames.push_back(fr);
      }
      if (n.frames.empty()) n.frames.push_back(Frame());
      p.objects.push_back(n);
    }
  }
  p.charMc = j["charMode"].str() == "mc";
  if (j["chars"].type == json::Value::String) { Bytes b = unb64(j["chars"].s); memcpy(p.chars, b.data(), std::min<size_t>(2048, b.size())); }
  if (j["charCols"].type == json::Value::String) { Bytes b = unb64(j["charCols"].s); memcpy(p.charCols, b.data(), std::min<size_t>(256, b.size())); }
  int tw = num(j["tileW"], 0), th = num(j["tileH"], 0);
  p.tileW = std::max(1, std::min(8, tw ? tw : 2));
  p.tileH = std::max(1, std::min(8, th ? th : 2));
  const json::Value& ti = j["tiles"];
  if (ti.type == json::Value::Array && !ti.a.empty()) {
    p.tiles.clear();
    for (auto& t : ti.a) {
      Bytes a(p.tileW * p.tileH, 0), d = unb64(t.str());
      memcpy(a.data(), d.data(), std::min(a.size(), d.size()));
      p.tiles.push_back(a);
    }
  } else for (auto& t : p.tiles) t.assign(p.tileW * p.tileH, 0x20);
  const json::Value& m = j["map"];
  if (m.type == json::Value::Object) {
    int w = std::max(1, std::min(1024, num(m["w"], 0))), h = std::max(1, std::min(1024, num(m["h"], 0)));
    p.map.w = w; p.map.h = h; p.map.cells.assign((size_t)w * h, 0);
    if (m["cells"].type == json::Value::String) {
      Bytes d = unb64(m["cells"].s);
      for (size_t i = 0; i < p.map.cells.size() && i * 2 + 1 < d.size(); i++) p.map.cells[i] = d[i * 2] | (d[i * 2 + 1] << 8);
    }
  }
  const json::Value& bm = j["bitmap"];
  if (bm.type == json::Value::Object) {
    Bitmap b = newBitmap(!(bm["mc"].type == json::Value::Bool && !bm["mc"].b));
    b.bg = num(bm["bg"], 0) & 15; b.border = num(bm["border"], 0) & 15;
    if (bm["bitmap"].type == json::Value::String) { Bytes d = unb64(bm["bitmap"].s); memcpy(b.bitmap, d.data(), std::min<size_t>(8000, d.size())); }
    if (bm["screen"].type == json::Value::String) { Bytes d = unb64(bm["screen"].s); memcpy(b.screen, d.data(), std::min<size_t>(1000, d.size())); }
    if (bm["color"].type == json::Value::String) { Bytes d = unb64(bm["color"].s); memcpy(b.color, d.data(), std::min<size_t>(1000, d.size())); }
    p.bitmap = b;
  }
  return p;
}

void resizeTiles(Project& p, int w, int h) {
  for (auto& t : p.tiles) {
    Bytes n(w * h, 0x20);
    for (int y = 0; y < std::min(h, p.tileH); y++) for (int x = 0; x < std::min(w, p.tileW); x++) n[y * w + x] = t[y * p.tileW + x];
    t = n;
  }
  p.tileW = w; p.tileH = h;
}
void resizeMap(Project& p, int w, int h) {
  std::vector<uint16_t> n((size_t)w * h, 0);
  for (int y = 0; y < std::min(h, p.map.h); y++) for (int x = 0; x < std::min(w, p.map.w); x++) n[y * w + x] = p.map.cells[y * p.map.w + x];
  p.map.w = w; p.map.h = h; p.map.cells = n;
}

// ================================================================ pixels
int getPx(const uint8_t* buf, int bpr, int x, int y, bool mc) {
  int b = buf[y * bpr + (mc ? x >> 2 : x >> 3)];
  return mc ? (b >> (6 - (x & 3) * 2)) & 3 : (b >> (7 - (x & 7))) & 1;
}
void setPx(uint8_t* buf, int bpr, int x, int y, bool mc, int v) {
  int i = y * bpr + (mc ? x >> 2 : x >> 3);
  if (mc) { int s = 6 - (x & 3) * 2; buf[i] = (uint8_t)((buf[i] & ~(3 << s)) | ((v & 3) << s)); }
  else { int m = 0x80 >> (x & 7); buf[i] = (uint8_t)(v ? buf[i] | m : buf[i] & ~m); }
}
std::vector<int> spriteSlots(const Sprite& s, const Colors& c) { return s.mc ? std::vector<int>{ -1, c.sprMc1, s.col, c.sprMc2 } : std::vector<int>{ -1, s.col }; }
CharSlots charSlots(int col, const Colors& c, bool mcMode) {
  bool mc = mcMode && col >= 8;
  return { mc, mc ? std::vector<int>{ c.bg, c.chrMc1, c.chrMc2, col & 7 } : std::vector<int>{ c.bg, col } };
}
void Image::put(int x, int y, int c, int sx, int sy) {
  uint32_t v = rgba(c);
  for (int dy = 0; dy < sy; dy++) {
    int yy = y + dy;
    if (yy < 0 || yy >= h) continue;
    for (int dx = 0; dx < sx; dx++) { int xx = x + dx; if (xx >= 0 && xx < w) px[(size_t)yy * w + xx] = v; }
  }
}
void checker(Image& img) {
  for (int y = 0; y < img.h; y++)
    for (int x = 0; x < img.w; x++) { uint32_t v = ((x >> 2) + (y >> 2)) & 1 ? 0xD9 : 0xC8; img.px[(size_t)y * img.w + x] = 0xFF000000u | v | (v << 8) | (v << 16); }
}
void drawSprite(Image& img, int ox, int oy, const Sprite& s, const Colors& c, int sx, int sy, int bg) {
  auto slots = spriteSlots(s, c);
  int ex = s.xe ? 2 : 1, ey = s.ye ? 2 : 1;
  for (int y = 0; y < 21; y++)
    for (int x = 0; x < (s.mc ? 12 : 24); x++) {
      int col = slots[getPx(s.data, 3, x, y, s.mc)];
      if (col < 0) col = bg;
      if (col < 0) continue;
      int pw = (s.mc ? 2 : 1) * sx * ex, X = ox + x * pw, Y = oy + y * sy * ey;
      if (X < 0 || Y < 0 || X + pw > img.w || Y + sy * ey > img.h) continue;
      img.put(X, Y, col, pw, sy * ey);
    }
}
void drawChar(Image& img, int ox, int oy, const uint8_t* chars, int code, int col, const Colors& c, bool mcMode, int s) {
  CharSlots cs = charSlots(col, c, mcMode);
  for (int y = 0; y < 8; y++)
    for (int x = 0; x < (cs.mc ? 4 : 8); x++)
      img.put(ox + x * (cs.mc ? 2 : 1) * s, oy + y * s, cs.slots[getPx(chars + code * 8, 1, x, y, cs.mc)], (cs.mc ? 2 : 1) * s, s);
}

int bmWidth(const Bitmap& b) { return b.mc ? 160 : 320; }
int bmCell(const Bitmap& b, int x, int y) { return (y >> 3) * 40 + (b.mc ? x >> 2 : x >> 3); }
int bmBits(const Bitmap& b, int x, int y) {
  int v = b.bitmap[bmCell(b, x, y) * 8 + (y & 7)];
  return b.mc ? (v >> (6 - (x & 3) * 2)) & 3 : (v >> (7 - (x & 7))) & 1;
}
int bmSlotColour(const Bitmap& b, int cell, int slot) {
  if (b.mc) return slot == 0 ? b.bg : slot == 1 ? b.screen[cell] >> 4 : slot == 2 ? b.screen[cell] & 15 : b.color[cell] & 15;
  return slot ? b.screen[cell] >> 4 : b.screen[cell] & 15;
}
int bmGet(const Bitmap& b, int x, int y) { return bmSlotColour(b, bmCell(b, x, y), bmBits(b, x, y)); }
void bmSetBits(Bitmap& b, int x, int y, int v) {
  int i = bmCell(b, x, y) * 8 + (y & 7);
  if (b.mc) { int s = 6 - (x & 3) * 2; b.bitmap[i] = (uint8_t)((b.bitmap[i] & ~(3 << s)) | (v << s)); }
  else { int m = 0x80 >> (x & 7); b.bitmap[i] = (uint8_t)(v ? b.bitmap[i] | m : b.bitmap[i] & ~m); }
}
void bmSetSlot(Bitmap& b, int cell, int slot, int c) {
  if (b.mc) {
    if (slot == 1) b.screen[cell] = (uint8_t)((b.screen[cell] & 0x0F) | (c << 4));
    else if (slot == 2) b.screen[cell] = (uint8_t)((b.screen[cell] & 0xF0) | c);
    else if (slot == 3) b.color[cell] = (uint8_t)c;
  } else if (slot) b.screen[cell] = (uint8_t)((b.screen[cell] & 0x0F) | (c << 4));
  else b.screen[cell] = (uint8_t)((b.screen[cell] & 0xF0) | c);
}
static void bmUsage(const Bitmap& b, int cell, int n[4]) {
  n[0] = n[1] = n[2] = n[3] = 0;
  int cx = cell % 40, cy = cell / 40, w = b.mc ? 4 : 8;
  for (int y = 0; y < 8; y++) for (int x = 0; x < w; x++) n[bmBits(b, cx * w + x, cy * 8 + y)]++;
}
bool bmPaint(Bitmap& b, int x, int y, int c) {
  int cell = bmCell(b, x, y);
  static const int MC[4] = { 0, 1, 2, 3 }, HI[2] = { 1, 0 };
  const int* slots = b.mc ? MC : HI;
  int ns = b.mc ? 4 : 2;
  for (int i = 0; i < ns; i++)
    if (bmSlotColour(b, cell, slots[i]) == c && !(b.mc && slots[i] == 0 && c != b.bg)) { bmSetBits(b, x, y, slots[i]); return false; }
  if (b.mc && c == b.bg) { bmSetBits(b, x, y, 0); return false; }
  int use[4];
  bmUsage(b, cell, use);
  int own = bmBits(b, x, y), fr = -1, least = -1;
  static const int CMC[3] = { 1, 2, 3 }, CHI[2] = { 1, 0 };
  const int* cand = b.mc ? CMC : CHI;
  int nc = b.mc ? 3 : 2;
  for (int j = 0; j < nc; j++) {
    int s = cand[j];
    if (!use[s] || (use[s] == 1 && own == s)) { fr = s; break; }
    if (least < 0 || use[s] < use[least]) least = s;
  }
  int slot = fr >= 0 ? fr : least;
  bmSetSlot(b, cell, slot, c);
  bmSetBits(b, x, y, slot);
  return fr < 0;
}
void drawBitmap(Image& img, const Bitmap& b, int sx, int sy) {
  int pw = b.mc ? 2 : 1, w = bmWidth(b);
  for (int y = 0; y < 200; y++) for (int x = 0; x < w; x++) img.put(x * pw * sx, y * sy, bmGet(b, x, y), pw * sx, sy);
}

// ================================================================ operations
static uint32_t rowBits(const uint8_t* d, int y) { return (d[y * 3] << 16) | (d[y * 3 + 1] << 8) | d[y * 3 + 2]; }
static void setRow(uint8_t* d, int y, uint32_t v) { d[y * 3] = (v >> 16) & 255; d[y * 3 + 1] = (v >> 8) & 255; d[y * 3 + 2] = v & 255; }
void spriteOp(Sprite& s, const std::string& op) {
  uint8_t* d = s.data;
  int n = s.mc ? 2 : 1;
  if (op == "left" || op == "right") {
    for (int y = 0; y < 21; y++) {
      uint32_t v = rowBits(d, y);
      v = op == "left" ? ((v << n) | (v >> (24 - n))) & 0xFFFFFF : ((v >> n) | (v << (24 - n))) & 0xFFFFFF;
      setRow(d, y, v);
    }
  } else if (op == "up" || op == "down") {
    std::vector<uint32_t> rows;
    for (int y = 0; y < 21; y++) rows.push_back(rowBits(d, y));
    if (op == "up") std::rotate(rows.begin(), rows.begin() + 1, rows.end()); else std::rotate(rows.rbegin(), rows.rbegin() + 1, rows.rend());
    for (int y = 0; y < 21; y++) setRow(d, y, rows[y]);
  } else if (op == "fliph") {
    for (int y = 0; y < 21; y++) {
      uint32_t v = rowBits(d, y), r = 0;
      for (int x = 0; x < 24; x += n) r |= ((v >> x) & (n == 2 ? 3u : 1u)) << (24 - n - x);
      setRow(d, y, r);
    }
  } else if (op == "flipv") {
    for (int y = 0; y < 10; y++) { uint32_t a = rowBits(d, y), b = rowBits(d, 20 - y); setRow(d, y, b); setRow(d, 20 - y, a); }
  } else if (op == "invert") { for (int i = 0; i < 63; i++) d[i] ^= 0xFF; }
  else if (op == "clear") memset(d, 0, 63);
}
void charOp(uint8_t* chars, int c, const std::string& op, bool mc) {
  uint8_t* r = chars + c * 8;
  int n = mc ? 2 : 1;
  uint8_t rows[8];
  memcpy(rows, r, 8);
  if (op == "left") for (int y = 0; y < 8; y++) rows[y] = (uint8_t)(((rows[y] << n) | (rows[y] >> (8 - n))) & 255);
  else if (op == "right") for (int y = 0; y < 8; y++) rows[y] = (uint8_t)(((rows[y] >> n) | (rows[y] << (8 - n))) & 255);
  else if (op == "up") std::rotate(rows, rows + 1, rows + 8);
  else if (op == "down") std::rotate(rows, rows + 7, rows + 8);
  else if (op == "flipv") std::reverse(rows, rows + 8);
  else if (op == "fliph") for (int y = 0; y < 8; y++) { int b = 0; for (int i = 0; i < 8; i += n) b |= ((rows[y] >> i) & (n == 2 ? 3 : 1)) << (8 - n - i); rows[y] = (uint8_t)b; }
  else if (op == "rotate") {
    uint8_t r2[8] = {};
    for (int y = 0; y < 8; y++) for (int i = 0; i < 8; i++) if (rows[y] & (0x80 >> i)) r2[i] |= 1 << y;
    memcpy(rows, r2, 8);
  } else if (op == "invert") for (int y = 0; y < 8; y++) rows[y] ^= 255;
  else if (op == "clear") memset(rows, 0, 8);
  memcpy(r, rows, 8);
}
int screenCode(char32_t a) {
  if (a >= 65 && a <= 90) return a - 64;
  if (a >= 97 && a <= 122) return a - 96;
  if (a == 64) return 0;
  if (a == 91) return 27;
  if (a == 163) return 28;
  if (a == 93) return 29;
  if (a >= 32 && a <= 63) return (int)a;
  return 32;
}

// ================================================================ formats
static std::string hx(int v, int n) { char b[16]; snprintf(b, sizeof b, "%0*X", n, v); return b; }
Bytes withLoad(int addr, const Bytes& d) { Bytes o = { (uint8_t)(addr & 0xFF), (uint8_t)(addr >> 8) }; o.insert(o.end(), d.begin(), d.end()); return o; }
Bytes spriteBytes(const Sprite& s) { Bytes d(s.data, s.data + 64); d[63] = (uint8_t)((s.col & 15) | (s.mc ? 0x80 : 0)); return d; }
Bytes spritesRaw(const std::vector<Sprite>& l) { Bytes o; for (auto& s : l) { Bytes b = spriteBytes(s); o.insert(o.end(), b.begin(), b.end()); } return o; }
std::vector<Sprite> spritesFromRaw(const uint8_t* b, size_t n) {
  std::vector<Sprite> out;
  for (size_t o = 0; o + 63 <= n; o += 64) {
    Sprite s = newSprite("sprite " + std::to_string(out.size()));
    memcpy(s.data, b + o, 63);
    int a = o + 63 < n ? b[o + 63] : 1;
    s.col = (a & 15) ? (a & 15) : 1; s.mc = a & 0x80;
    out.push_back(s);
  }
  return out;
}
Bytes spdWrite(const Project& p) {
  int n = std::min<int>(256, (int)p.sprites.size());
  Bytes o = { 0x53, 0x50, 0x44, 1, (uint8_t)(n - 1), 0, (uint8_t)p.colors.bg, (uint8_t)p.colors.sprMc1, (uint8_t)p.colors.sprMc2 };
  Bytes s = spritesRaw(std::vector<Sprite>(p.sprites.begin(), p.sprites.begin() + n));
  o.insert(o.end(), s.begin(), s.end());
  o.insert(o.end(), { 0, 0, 8, 0 });
  return o;
}
SpdResult spdRead(const Bytes& b) {
  if (b.size() < 9 || b[0] != 0x53 || b[1] != 0x50 || b[2] != 0x44) throw Error("This is not a SpritePad file.");
  if (b[3] != 1) throw Error("This SpritePad file has version " + std::to_string(b[3]) + ". Only SpritePad 1.x files (version 1) can be read; save it in the 1.x format or as raw sprites.");
  int n = b[4] + 1, na = b[5] + 1;
  SpdResult r;
  size_t end = std::min(b.size(), (size_t)(9 + n * 64));
  r.sprites = spritesFromRaw(b.data() + 9, end - 9);
  size_t a = 9 + n * 64;
  if (b.size() >= a + na * 4) {
    for (int i = 0; i < na; i++) {
      int st = b[a + i], en = b[a + na + i], timer = b[a + 2 * na + i];
      if (en < st || en >= (int)r.sprites.size() || (na == 1 && st == en)) continue;
      Object o;
      o.name = "animation " + std::to_string(r.objects.size() + 1);
      o.speed = std::max(1, timer ? timer : 8);
      for (int f = st; f <= en; f++) { Frame fr; fr.layers.push_back({ f, 0, 0 }); o.frames.push_back(fr); }
      r.objects.push_back(o);
    }
  }
  r.bg = b[6] & 15; r.mc1 = b[7] & 15; r.mc2 = b[8] & 15;
  return r;
}
Bytes tilesRaw(const Project& p) { Bytes o; for (auto& t : p.tiles) o.insert(o.end(), t.begin(), t.end()); return o; }
Bytes mapRaw(const Project& p) {
  Bytes o;
  if (p.tiles.size() <= 256) { for (uint16_t c : p.map.cells) o.push_back((uint8_t)c); return o; }
  for (uint16_t c : p.map.cells) { o.push_back(c & 0xFF); o.push_back(c >> 8); }
  return o;
}
Expanded mapExpanded(const Project& p) {
  int tw = p.tileW, th = p.tileH, W = p.map.w * tw, H = p.map.h * th;
  Expanded e{ W, H, Bytes((size_t)W * H), Bytes((size_t)W * H) };
  for (int my = 0; my < p.map.h; my++)
    for (int mx = 0; mx < p.map.w; mx++) {
      int ti = p.map.cells[my * p.map.w + mx];
      const Bytes& t = ti < (int)p.tiles.size() ? p.tiles[ti] : p.tiles[0];
      for (int y = 0; y < th; y++)
        for (int x = 0; x < tw; x++) {
          int c = t[y * tw + x];
          size_t o = (size_t)(my * th + y) * W + mx * tw + x;
          e.chars[o] = (uint8_t)c; e.cols[o] = p.charCols[c];
        }
    }
  return e;
}
Bytes koalaWrite(const Bitmap& b) {
  Bytes d(10001, 0);
  memcpy(d.data(), b.bitmap, 8000); memcpy(d.data() + 8000, b.screen, 1000); memcpy(d.data() + 9000, b.color, 1000); d[10000] = (uint8_t)b.bg;
  return withLoad(0x6000, d);
}
Bytes artStudioWrite(const Bitmap& b) {
  Bytes d(9007, 0);
  memcpy(d.data(), b.bitmap, 8000); memcpy(d.data() + 8000, b.screen, 1000); d[9000] = (uint8_t)b.border;
  return withLoad(0x2000, d);
}
Bitmap bitmapRead(const Bytes& bytes, const std::string& name) {
  size_t n = bytes.size();
  if (n == 10003 || n == 10001 || n == 10006) {
    size_t o = n == 10001 ? 0 : 2;
    Bitmap b = newBitmap(true);
    memcpy(b.bitmap, bytes.data() + o, 8000); memcpy(b.screen, bytes.data() + o + 8000, 1000); memcpy(b.color, bytes.data() + o + 9000, 1000);
    b.bg = bytes[o + 10000] & 15;
    for (auto& c : b.color) c &= 15;
    return b;
  }
  if (n == 9009 || n == 9002 || n == 9003) {
    Bitmap b = newBitmap(false);
    memcpy(b.bitmap, bytes.data() + 2, 8000); memcpy(b.screen, bytes.data() + 8002, 1000);
    if (n > 9002) b.border = bytes[9002] & 15;
    return b;
  }
  throw Error((name.empty() ? std::string("The file") : name) + " is not a Koala Painter (10003 bytes) or Art Studio (9009 bytes) picture.");
}
std::string asmBytes(const std::string& label, const Bytes& bytes, int perLine, const std::string& comment) {
  std::string o;
  if (!comment.empty()) o += "; " + comment + "\n";
  o += label + ":";
  for (size_t i = 0; i < bytes.size(); i += perLine) {
    o += "\n        .byte ";
    for (size_t j = i; j < std::min(bytes.size(), i + perLine); j++) o += (j > i ? ",$" : "$") + hx(bytes[j], 2);
  }
  return o + "\n";
}
std::string asmSprites(const Project& p) {
  std::string o = "; " + std::to_string(p.sprites.size()) + " sprites, 64 bytes each (byte 63: colour, bit 7 multicolour)\n; multicolour 1 ($D025): " +
                  std::to_string(p.colors.sprMc1) + ", multicolour 2 ($D026): " + std::to_string(p.colors.sprMc2) + "\n";
  for (size_t i = 0; i < p.sprites.size(); i++) {
    const Sprite& s = p.sprites[i];
    o += "\n" + asmBytes("sprite_" + std::to_string(i), spriteBytes(s), 3, (s.name.empty() ? "sprite " + std::to_string(i) : s.name) + (s.mc ? ", multicolour" : ", hires") + ", colour " + std::to_string(s.col));
  }
  return o;
}
std::string asmObjects(const Project& p) {
  std::vector<std::string> out = { "; objects: for every frame the number of layers, then sprite number, X and Y offset per layer", "" };
  for (size_t i = 0; i < p.objects.size(); i++) {
    const Object& o = p.objects[i];
    std::string label = "object_" + std::to_string(i);
    out.push_back("; " + (o.name.empty() ? label : o.name) + ": " + std::to_string(o.frames.size()) + " frames, " + std::to_string(o.speed) + " screen frames each");
    out.push_back(label + "_frames = " + std::to_string(o.frames.size()));
    out.push_back(label + "_speed = " + std::to_string(o.speed));
    for (size_t k = 0; k < o.frames.size(); k++) {
      Bytes b = { (uint8_t)o.frames[k].layers.size() };
      for (auto& l : o.frames[k].layers) { b.push_back((uint8_t)(l.s & 0xFF)); b.push_back((uint8_t)(l.x & 0xFF)); b.push_back((uint8_t)(l.y & 0xFF)); }
      std::string a = asmBytes(label + "_frame_" + std::to_string(k), b, 16, "");
      while (!a.empty() && isspace((unsigned char)a.back())) a.pop_back();
      out.push_back(a);
    }
    out.push_back("");
  }
  std::string s;
  for (size_t i = 0; i < out.size(); i++) s += (i ? "\n" : "") + out[i];
  return s;
}

// ================================================================ converter
static const int BAYER[64] = { 0, 32, 8, 40, 2, 34, 10, 42, 48, 16, 56, 24, 50, 18, 58, 26, 12, 44, 4, 36, 14, 46, 6, 38, 60, 28, 52, 20, 62, 30, 54, 22,
                               3, 35, 11, 43, 1, 33, 9, 41, 51, 19, 59, 27, 49, 17, 57, 25, 15, 47, 7, 39, 13, 45, 5, 37, 63, 31, 55, 23, 61, 29, 53, 21 };
static double dist(double r, double g, double b, int c) {
  int pr, pg, pb; rgbOf(c, pr, pg, pb);
  double dr = r - pr, dg = g - pg, db = b - pb;
  return dr * dr * 0.3 + dg * dg * 0.59 + db * db * 0.11;
}
static int nearestOf(double r, double g, double b, const std::vector<int>& list) {
  int best = list[0]; double bd = 1e12;
  for (int c : list) { double d = dist(r, g, b, c); if (d < bd) { bd = d; best = c; } }
  return best;
}
static std::vector<uint8_t> quantize(const std::vector<float>& rgb, int w, int h, int dither, const std::function<const std::vector<int>&(int, int)>& allowed) {
  std::vector<uint8_t> out((size_t)w * h);
  std::vector<float> errBuf;
  if (dither == 2) errBuf = rgb;
  const std::vector<float>& err = dither == 2 ? errBuf : rgb;
  auto spread = [&](int x, int y, double r, double g, double b, double f) {
    if (x < 0 || x >= w || y >= h) return;
    size_t i = ((size_t)y * w + x) * 3;
    errBuf[i] = (float)(errBuf[i] + r * f * 0.85); errBuf[i + 1] = (float)(errBuf[i + 1] + g * f * 0.85); errBuf[i + 2] = (float)(errBuf[i + 2] + b * f * 0.85);
  };
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) {
      size_t i = ((size_t)y * w + x) * 3;
      double r = err[i], g = err[i + 1], b = err[i + 2];
      if (dither == 1) { double t = (BAYER[(y & 7) * 8 + (x & 7)] / 64.0 - 0.5) * 48; r += t; g += t; b += t; }
      int c = nearestOf(r, g, b, allowed(x, y));
      out[(size_t)y * w + x] = (uint8_t)c;
      if (dither == 2) {
        int pr, pg, pb; rgbOf(c, pr, pg, pb);
        double er = r - pr, eg = g - pg, eb = b - pb;
        spread(x + 1, y, er, eg, eb, 7 / 16.0);
        spread(x - 1, y + 1, er, eg, eb, 3 / 16.0);
        spread(x, y + 1, er, eg, eb, 5 / 16.0);
        spread(x + 1, y + 1, er, eg, eb, 1 / 16.0);
      }
    }
  return out;
}
Bitmap convert(const std::vector<uint32_t>& src, const ConvertOptions& o) {
  bool mc = o.mc;
  int w = mc ? 160 : 320, h = 200, cw = mc ? 4 : 8;
  std::vector<float> rgb((size_t)w * h * 3);
  double br = o.brightness * 1.28, ct = 1 + o.contrast / 100, sat = o.saturation / 100;
  for (size_t i = 0; i < (size_t)w * h; i++) {
    uint32_t p = src[i];
    double a = ((p >> 24) & 255) / 255.0, r = (p & 255) * a, g = ((p >> 8) & 255) * a, b = ((p >> 16) & 255) * a;
    double l = 0.299 * r + 0.587 * g + 0.114 * b;
    r = l + (r - l) * sat; g = l + (g - l) * sat; b = l + (b - l) * sat;
    r = (r - 128) * ct + 128 + br; g = (g - 128) * ct + 128 + br; b = (b - 128) * ct + 128 + br;
    rgb[i * 3] = (float)r; rgb[i * 3 + 1] = (float)g; rgb[i * 3 + 2] = (float)b;
  }
  static const std::vector<int> ALL = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 };
  auto first = quantize(rgb, w, h, o.dither, [](int, int) -> const std::vector<int>& { return ALL; });
  int bg = 0;
  if (mc) {
    if (o.bg < 0) {
      int cnt[16] = {};
      for (uint8_t c : first) cnt[c]++;
      for (int k = 1; k < 16; k++) if (cnt[k] > cnt[bg]) bg = k;
    } else bg = o.bg & 15;
  }
  Bitmap bm = newBitmap(mc);
  bm.bg = bg; bm.border = mc ? bg : 0;
  std::vector<std::vector<int>> cellCols(1000);
  for (int cell = 0; cell < 1000; cell++) {
    int cx = cell % 40, cy = cell / 40, n[16] = {};
    for (int y = 0; y < 8; y++) for (int x = 0; x < cw; x++) n[first[(size_t)(cy * 8 + y) * w + cx * cw + x]]++;
    if (mc) n[bg] = -1;
    std::vector<int> order = ALL;
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return n[a] > n[b]; });
    std::vector<int> cols;
    for (int k = 0; k < (mc ? 3 : 2); k++) if (n[order[k]] > 0) cols.push_back(order[k]);
    while ((int)cols.size() < (mc ? 3 : 2)) cols.push_back(mc ? bg : (!cols.empty() && cols[0] == 0 ? 1 : 0));
    if (mc) { cellCols[cell] = { bg, cols[0], cols[1], cols[2] }; bm.screen[cell] = (uint8_t)((cols[0] << 4) | cols[1]); bm.color[cell] = (uint8_t)cols[2]; }
    else { cellCols[cell] = cols; bm.screen[cell] = (uint8_t)((cols[0] << 4) | cols[1]); }
  }
  auto fin = quantize(rgb, w, h, o.dither, [&](int x, int y) -> const std::vector<int>& { return cellCols[(y >> 3) * 40 + x / cw]; });
  for (int py = 0; py < h; py++)
    for (int px = 0; px < w; px++) {
      int c = fin[(size_t)py * w + px];
      const auto& cl = cellCols[(py >> 3) * 40 + px / cw];
      int slot;
      if (mc) { auto it = std::find(cl.begin(), cl.end(), c); slot = it == cl.end() ? -1 : (int)(it - cl.begin()); }
      else slot = c == cl[0] ? 1 : 0;
      bmSetBits(bm, px, py, slot < 0 ? 0 : slot);
    }
  return bm;
}

// separable resampling: area average when shrinking, linear when growing
static std::vector<float> resample1(const std::vector<float>& src, int sw, int sh, int nw, bool horizontal, int dstLen) {
  int srcLen = horizontal ? sw : sh, other = horizontal ? sh : sw;
  std::vector<float> out((size_t)(horizontal ? dstLen * sh : sw * dstLen) * 4, 0);
  double scale = (double)srcLen / dstLen;
  (void)nw;
  for (int d = 0; d < dstLen; d++) {
    std::vector<std::pair<int, double>> taps;
    if (scale > 1) {
      double a = d * scale, b = a + scale;
      for (int s = (int)std::floor(a); s < (int)std::ceil(b) && s < srcLen; s++) {
        double wgt = std::min(b, s + 1.0) - std::max(a, (double)s);
        if (wgt > 0) taps.push_back({ s, wgt / scale });
      }
    } else {
      double c = (d + 0.5) * scale - 0.5;
      int s0 = (int)std::floor(c);
      double f = c - s0;
      taps.push_back({ std::clamp(s0, 0, srcLen - 1), 1 - f });
      taps.push_back({ std::clamp(s0 + 1, 0, srcLen - 1), f });
    }
    for (int o = 0; o < other; o++)
      for (auto& t : taps) {
        size_t si = horizontal ? ((size_t)o * sw + t.first) * 4 : ((size_t)t.first * sw + o) * 4;
        size_t di = horizontal ? ((size_t)o * dstLen + d) * 4 : ((size_t)d * sw + o) * 4;
        for (int k = 0; k < 4; k++) out[di + k] += (float)(src[si + k] * t.second);
      }
  }
  return out;
}
std::vector<uint32_t> resample(const std::vector<uint32_t>& src, int sw, int sh, int w, int h) {
  std::vector<float> f((size_t)sw * sh * 4);
  for (size_t i = 0; i < (size_t)sw * sh; i++) {
    uint32_t p = src[i];
    double a = ((p >> 24) & 255) / 255.0;
    f[i * 4] = (float)((p & 255) * a); f[i * 4 + 1] = (float)(((p >> 8) & 255) * a); f[i * 4 + 2] = (float)(((p >> 16) & 255) * a); f[i * 4 + 3] = (float)((p >> 24) & 255);
  }
  auto hpass = resample1(f, sw, sh, w, true, w);
  auto vpass = resample1(hpass, w, sh, h, false, h);
  std::vector<uint32_t> out((size_t)w * h);
  for (size_t i = 0; i < out.size(); i++) {
    double a = vpass[i * 4 + 3];
    auto ch = [&](int k) { double v = a > 0 ? vpass[i * 4 + k] * 255.0 / a : 0; return (uint32_t)std::clamp((int)std::lround(v), 0, 255); };
    out[i] = ch(0) | (ch(1) << 8) | (ch(2) << 16) | ((uint32_t)std::clamp((int)std::lround(a), 0, 255) << 24);
  }
  return out;
}
std::vector<uint32_t> fitPicture(const std::vector<uint32_t>& src, int sw, int sh, int w, int h, int fit) {
  std::vector<uint32_t> out((size_t)w * h, 0xFF000000u);
  int dw = w, dh = h, dx = 0, dy = 0;
  if (fit != 2) {
    double s = fit == 0 ? std::max((double)w / sw, (double)h / sh) : std::min((double)w / sw, (double)h / sh);
    dw = std::max(1, (int)std::lround(sw * s)); dh = std::max(1, (int)std::lround(sh * s));
    dx = (int)std::lround((w - dw) / 2.0); dy = (int)std::lround((h - dh) / 2.0);
  }
  auto r = resample(src, sw, sh, dw, dh);
  for (int y = 0; y < dh; y++) {
    int ty = y + dy;
    if (ty < 0 || ty >= h) continue;
    for (int x = 0; x < dw; x++) {
      int tx = x + dx;
      if (tx < 0 || tx >= w) continue;
      uint32_t p = r[(size_t)y * dw + x];
      double a = ((p >> 24) & 255) / 255.0;
      // over black
      uint32_t rr = (uint32_t)std::lround((p & 255) * a), gg = (uint32_t)std::lround(((p >> 8) & 255) * a), bb = (uint32_t)std::lround(((p >> 16) & 255) * a);
      out[(size_t)ty * w + tx] = rr | (gg << 8) | (bb << 16) | 0xFF000000u;
    }
  }
  return out;
}

}  // namespace ps
