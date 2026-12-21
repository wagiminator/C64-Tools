#include "asm.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>
#include <memory>
#include <optional>
#include <regex>
#include <stdexcept>
#include <unordered_map>
#include <utility>

namespace asm6502 {

using W = std::wstring;
using std::optional;

// ---------------------------------------------------------------- text
static W wide(const std::string& s) {
  W o;
  size_t n = s.size();
  for (size_t i = 0; i < n;) {
    unsigned char b = s[i];
    uint32_t c = b; size_t k = 1;
    if (b >= 0xF0 && i + 3 < n) { c = ((b & 7u) << 18) | ((s[i + 1] & 63u) << 12) | ((s[i + 2] & 63u) << 6) | (s[i + 3] & 63u); k = 4; }
    else if (b >= 0xE0 && b < 0xF0 && i + 2 < n) { c = ((b & 15u) << 12) | ((s[i + 1] & 63u) << 6) | (s[i + 2] & 63u); k = 3; }
    else if (b >= 0xC0 && b < 0xE0 && i + 1 < n) { c = ((b & 31u) << 6) | (s[i + 1] & 63u); k = 2; }
    else if (b >= 0x80) c = 0xFFFD;
    if (sizeof(wchar_t) == 2 && c > 0xFFFF) { c -= 0x10000; o += (wchar_t)(0xD800 + (c >> 10)); o += (wchar_t)(0xDC00 + (c & 0x3FF)); }
    else o += (wchar_t)c;
    i += k;
  }
  return o;
}
static std::string narrow(const W& w) {
  std::string o;
  for (size_t i = 0; i < w.size(); i++) {
    uint32_t c = (uint32_t)w[i];
    if (sizeof(wchar_t) == 2 && c >= 0xD800 && c < 0xDC00 && i + 1 < w.size()) { c = 0x10000 + ((c - 0xD800) << 10) + ((uint32_t)w[i + 1] - 0xDC00); i++; }
    if (c < 0x80) o += (char)c;
    else if (c < 0x800) { o += (char)(0xC0 | (c >> 6)); o += (char)(0x80 | (c & 63)); }
    else if (c < 0x10000) { o += (char)(0xE0 | (c >> 12)); o += (char)(0x80 | ((c >> 6) & 63)); o += (char)(0x80 | (c & 63)); }
    else { o += (char)(0xF0 | (c >> 18)); o += (char)(0x80 | ((c >> 12) & 63)); o += (char)(0x80 | ((c >> 6) & 63)); o += (char)(0x80 | (c & 63)); }
  }
  return o;
}
static W lower(W s) { for (auto& c : s) if (c >= 'A' && c <= 'Z') c = (wchar_t)(c + 32); return s; }
static W upper(W s) { for (auto& c : s) if (c >= 'a' && c <= 'z') c = (wchar_t)(c - 32); return s; }
static bool isWs(wchar_t c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f' || c == 0xA0 || c == 0xFEFF || c == 0x2028 || c == 0x2029 || (c >= 0x2000 && c <= 0x200A) || c == 0x1680 || c == 0x202F || c == 0x205F || c == 0x3000; }
static W trim(const W& s) {
  size_t a = 0, b = s.size();
  while (a < b && isWs(s[a])) a++;
  while (b > a && isWs(s[b - 1])) b--;
  return s.substr(a, b - a);
}
static W rtrim(const W& s) { size_t b = s.size(); while (b > 0 && isWs(s[b - 1])) b--; return s.substr(0, b); }
static W num(int64_t v) { return std::to_wstring(v); }
static W hex(int64_t v, int n = 4) {
  uint32_t u = (uint32_t)(uint64_t)v;
  wchar_t b[16]; swprintf(b, 16, L"%0*X", n, u);
  W s = b;
  if ((int)s.size() > n) s = s.substr(s.size() - n);
  return L"$" + s;
}
static std::vector<W> splitLines(const W& t) {
  std::vector<W> out;
  size_t s = 0;
  for (size_t i = 0; i < t.size(); i++)
    if (t[i] == '\n') { size_t e = i; if (e > s && t[e - 1] == '\r') e--; out.push_back(t.substr(s, e - s)); s = i + 1; }
  out.push_back(t.substr(s));
  return out;
}
static bool isLineTerm(wchar_t c) { return c == '\n' || c == '\r' || c == 0x2028 || c == 0x2029; }

struct Error { W msg; };
[[noreturn]] static void fail(const W& m) { throw Error{ m }; }

// ---------------------------------------------------------------- opcodes
//                         imp  acc  imm  zp   zpx  zpy  abs  absx absy ind  indx indy rel
struct Op { int m[MODES]; };
#define N -1
static std::map<std::string, Op> makeOps() {
  std::map<std::string, Op> o;
  auto op = [](std::initializer_list<int> l) { Op r; for (int& x : r.m) x = N; int i = 0; for (int v : l) r.m[i++] = v; return r; };
  o["adc"] = op({ N, N, 0x69, 0x65, 0x75, N, 0x6D, 0x7D, 0x79, N, 0x61, 0x71 });
  o["and"] = op({ N, N, 0x29, 0x25, 0x35, N, 0x2D, 0x3D, 0x39, N, 0x21, 0x31 });
  o["asl"] = op({ 0x0A, 0x0A, N, 0x06, 0x16, N, 0x0E, 0x1E });
  o["bit"] = op({ N, N, N, 0x24, N, N, 0x2C });
  o["brk"] = op({ 0x00 });
  o["clc"] = op({ 0x18 }); o["cld"] = op({ 0xD8 }); o["cli"] = op({ 0x58 }); o["clv"] = op({ 0xB8 });
  o["cmp"] = op({ N, N, 0xC9, 0xC5, 0xD5, N, 0xCD, 0xDD, 0xD9, N, 0xC1, 0xD1 });
  o["cpx"] = op({ N, N, 0xE0, 0xE4, N, N, 0xEC });
  o["cpy"] = op({ N, N, 0xC0, 0xC4, N, N, 0xCC });
  o["dec"] = op({ N, N, N, 0xC6, 0xD6, N, 0xCE, 0xDE });
  o["dex"] = op({ 0xCA }); o["dey"] = op({ 0x88 });
  o["eor"] = op({ N, N, 0x49, 0x45, 0x55, N, 0x4D, 0x5D, 0x59, N, 0x41, 0x51 });
  o["inc"] = op({ N, N, N, 0xE6, 0xF6, N, 0xEE, 0xFE });
  o["inx"] = op({ 0xE8 }); o["iny"] = op({ 0xC8 });
  o["jmp"] = op({ N, N, N, N, N, N, 0x4C, N, N, 0x6C });
  o["jsr"] = op({ N, N, N, N, N, N, 0x20 });
  o["lda"] = op({ N, N, 0xA9, 0xA5, 0xB5, N, 0xAD, 0xBD, 0xB9, N, 0xA1, 0xB1 });
  o["ldx"] = op({ N, N, 0xA2, 0xA6, N, 0xB6, 0xAE, N, 0xBE });
  o["ldy"] = op({ N, N, 0xA0, 0xA4, 0xB4, N, 0xAC, 0xBC });
  o["lsr"] = op({ 0x4A, 0x4A, N, 0x46, 0x56, N, 0x4E, 0x5E });
  o["nop"] = op({ 0xEA });
  o["ora"] = op({ N, N, 0x09, 0x05, 0x15, N, 0x0D, 0x1D, 0x19, N, 0x01, 0x11 });
  o["pha"] = op({ 0x48 }); o["php"] = op({ 0x08 }); o["pla"] = op({ 0x68 }); o["plp"] = op({ 0x28 });
  o["rol"] = op({ 0x2A, 0x2A, N, 0x26, 0x36, N, 0x2E, 0x3E });
  o["ror"] = op({ 0x6A, 0x6A, N, 0x66, 0x76, N, 0x6E, 0x7E });
  o["rti"] = op({ 0x40 }); o["rts"] = op({ 0x60 });
  o["sbc"] = op({ N, N, 0xE9, 0xE5, 0xF5, N, 0xED, 0xFD, 0xF9, N, 0xE1, 0xF1 });
  o["sec"] = op({ 0x38 }); o["sed"] = op({ 0xF8 }); o["sei"] = op({ 0x78 });
  o["sta"] = op({ N, N, N, 0x85, 0x95, N, 0x8D, 0x9D, 0x99, N, 0x81, 0x91 });
  o["stx"] = op({ N, N, N, 0x86, N, 0x96, 0x8E });
  o["sty"] = op({ N, N, N, 0x84, 0x94, N, 0x8C });
  o["tax"] = op({ 0xAA }); o["tay"] = op({ 0xA8 }); o["tsx"] = op({ 0xBA }); o["txa"] = op({ 0x8A }); o["txs"] = op({ 0x9A }); o["tya"] = op({ 0x98 });
  const std::pair<const char*, int> BR[] = { { "bpl", 0x10 }, { "bmi", 0x30 }, { "bvc", 0x50 }, { "bvs", 0x70 }, { "bcc", 0x90 }, { "bcs", 0xB0 }, { "bne", 0xD0 }, { "beq", 0xF0 } };
  for (auto& b : BR) { Op r; for (int& x : r.m) x = N; r.m[REL] = b.second; o[b.first] = r; }
  return o;
}
static std::map<std::string, Op> makeIllegal() {
  std::map<std::string, Op> o;
  auto op = [](std::initializer_list<int> l) { Op r; for (int& x : r.m) x = N; int i = 0; for (int v : l) r.m[i++] = v; return r; };
  o["slo"] = op({ N, N, N, 0x07, 0x17, N, 0x0F, 0x1F, 0x1B, N, 0x03, 0x13 });
  o["rla"] = op({ N, N, N, 0x27, 0x37, N, 0x2F, 0x3F, 0x3B, N, 0x23, 0x33 });
  o["sre"] = op({ N, N, N, 0x47, 0x57, N, 0x4F, 0x5F, 0x5B, N, 0x43, 0x53 });
  o["rra"] = op({ N, N, N, 0x67, 0x77, N, 0x6F, 0x7F, 0x7B, N, 0x63, 0x73 });
  o["sax"] = op({ N, N, N, 0x87, N, 0x97, 0x8F, N, N, N, 0x83 });
  o["lax"] = op({ N, N, 0xAB, 0xA7, N, 0xB7, 0xAF, N, 0xBF, N, 0xA3, 0xB3 });
  o["dcp"] = op({ N, N, N, 0xC7, 0xD7, N, 0xCF, 0xDF, 0xDB, N, 0xC3, 0xD3 });
  o["isc"] = op({ N, N, N, 0xE7, 0xF7, N, 0xEF, 0xFF, 0xFB, N, 0xE3, 0xF3 });
  o["anc"] = op({ N, N, 0x0B }); o["alr"] = op({ N, N, 0x4B }); o["arr"] = op({ N, N, 0x6B });
  o["ane"] = op({ N, N, 0x8B }); o["sbx"] = op({ N, N, 0xCB }); o["las"] = op({ N, N, N, N, N, N, N, N, 0xBB });
  o["shy"] = op({ N, N, N, N, N, N, N, 0x9C }); o["shx"] = op({ N, N, N, N, N, N, N, N, 0x9E });
  o["sha"] = op({ N, N, N, N, N, N, N, N, 0x9F, N, N, 0x93 }); o["tas"] = op({ N, N, N, N, N, N, N, N, 0x9B });
  o["jam"] = op({ 0x02 });
  o["lxa"] = op({ N, N, 0xAB }); o["isb"] = o["isc"]; o["asr"] = o["alr"]; o["axs"] = o["sbx"]; o["xaa"] = o["ane"];
  return o;
}
static const std::map<std::string, Op>& OPS() { static auto o = makeOps(); return o; }
static const std::map<std::string, Op>& ILLEGAL() { static auto o = makeIllegal(); return o; }
static const Op& NOPX() { static Op o = [] { Op r; int v[] = { 0xEA, N, 0x80, 0x04, 0x14, N, 0x0C, 0x1C, N, N, N, N, N }; for (int i = 0; i < MODES; i++) r.m[i] = v[i]; return r; }(); return o; }
#undef N

const int* opcodes(const std::string& m, bool* ill) {
  auto i = OPS().find(m);
  if (i != OPS().end()) { if (ill) *ill = false; return i->second.m; }
  auto j = ILLEGAL().find(m);
  if (j != ILLEGAL().end()) { if (ill) *ill = true; return j->second.m; }
  return nullptr;
}
bool isOfficial(const std::string& l) { return OPS().count(l) > 0; }
bool isIllegal(const std::string& l) { return ILLEGAL().count(l) > 0; }
std::vector<std::string> mnemonics(bool ill) {
  std::vector<std::string> v;
  for (auto& o : ill ? ILLEGAL() : OPS()) v.push_back(o.first);
  return v;
}

// ---------------------------------------------------------------- text encodings
uint8_t petscii(uint32_t c) {
  if (c >= 97 && c <= 122) return (uint8_t)(c - 32);
  if (c >= 65 && c <= 90) return (uint8_t)c;
  if (c == 163) return 0x5C;
  if (c == 8593) return 0x5E;
  if (c == 8592) return 0x5F;
  if (c == 960) return 0xFF;
  return c < 256 ? (uint8_t)c : 0x3F;
}
uint8_t screencode(uint32_t c) {
  int p = petscii(c);
  if (p >= 0x40 && p <= 0x5F) return (uint8_t)(p - 0x40);
  if (p >= 0x20 && p <= 0x3F) return (uint8_t)p;
  if (p >= 0x60 && p <= 0x7F) return (uint8_t)(p - 0x20);
  if (p >= 0xA0 && p <= 0xBF) return (uint8_t)(p - 0x40);
  if (p >= 0xC0 && p <= 0xFE) return (uint8_t)(p - 0x80);
  return (uint8_t)(p & 0x7F);
}

// ---------------------------------------------------------------- expressions
struct Val { bool known = false; int64_t v = 0; };
static Val K(int64_t v) { return Val{ true, v }; }
static const Val UNKNOWN{};
static int32_t i32(int64_t v) { return (int32_t)(uint32_t)(uint64_t)v; }

struct Tok { enum Kind { NUM, STR, ID, OP } k; int64_t n = 0; W s; };
static W tokText(const Tok& t) { return t.k == Tok::NUM ? num(t.n) : t.s; }

static W unescapeStr(const W& s) {
  W o;
  for (size_t i = 0; i < s.size(); i++) {
    if (s[i] == '\\' && i + 1 < s.size() && !isLineTerm(s[i + 1])) { wchar_t c = s[++i]; o += c == 'n' ? L'\r' : c == '0' ? L'\0' : c; }
    else o += s[i];
  }
  return o;
}
static bool hexd(wchar_t c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
static int hexv(wchar_t c) { return c <= '9' ? c - '0' : (c | 32) - 'a' + 10; }
static bool idStart(wchar_t c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_' || c == '@' || c == '.'; }
static bool idChar(wchar_t c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '.'; }
static bool wordChar(wchar_t c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'; }

// a quoted string at s[i] ('"' there): the length or 0
static size_t strLen(const W& s, size_t i) {
  size_t j = i + 1;
  while (j < s.size()) {
    if (s[j] == '\\') { if (j + 1 < s.size() && !isLineTerm(s[j + 1])) { j += 2; continue; } return 0; }
    if (s[j] == '"') return j + 1 - i;
    j++;
  }
  return 0;
}
// a character constant at s[i] ('\'' there): the length or 0; the character in *ch
static size_t charLen(const W& s, size_t i, wchar_t* ch) {
  size_t n = s.size();
  if (i + 3 < n && s[i + 1] == '\\' && !isLineTerm(s[i + 2]) && s[i + 3] == '\'') { if (ch) *ch = s[i + 2]; return 4; }
  if (i + 2 < n && s[i + 1] != '\'' && s[i + 2] == '\'') { if (ch) *ch = s[i + 1]; return 3; }
  return 0;
}

static std::vector<Tok> tokenize(const W& s) {
  std::vector<Tok> t;
  size_t i = 0, n = s.size();
  while (i < n) {
    wchar_t c = s[i];
    if (c == ' ' || c == '\t') { i++; continue; }
    if (c == '$' && i + 1 < n && hexd(s[i + 1])) {
      size_t j = i + 1; uint64_t v = 0;
      while (j < n && hexd(s[j])) v = v * 16 + hexv(s[j++]);
      t.push_back({ Tok::NUM, (int64_t)v }); i = j; continue;
    }
    if (c == '0' && i + 2 < n && (s[i + 1] == 'x' || s[i + 1] == 'X') && hexd(s[i + 2])) {
      size_t j = i + 2; uint64_t v = 0;
      while (j < n && hexd(s[j])) v = v * 16 + hexv(s[j++]);
      t.push_back({ Tok::NUM, (int64_t)v }); i = j; continue;
    }
    if (c == '%' && i + 1 < n && (s[i + 1] == '0' || s[i + 1] == '1')) {
      size_t j = i + 1; uint64_t v = 0;
      while (j < n && (s[j] == '0' || s[j] == '1')) v = v * 2 + (s[j++] - '0');
      t.push_back({ Tok::NUM, (int64_t)v }); i = j; continue;
    }
    if (c == '0' && i + 2 < n && (s[i + 1] == 'b' || s[i + 1] == 'B') && (s[i + 2] == '0' || s[i + 2] == '1')) {
      size_t j = i + 2; uint64_t v = 0;
      while (j < n && (s[j] == '0' || s[j] == '1')) v = v * 2 + (s[j++] - '0');
      t.push_back({ Tok::NUM, (int64_t)v }); i = j; continue;
    }
    if (c >= '0' && c <= '9') {
      size_t j = i; uint64_t v = 0;
      while (j < n && s[j] >= '0' && s[j] <= '9') v = v * 10 + (s[j++] - '0');
      t.push_back({ Tok::NUM, (int64_t)v }); i = j; continue;
    }
    if (c == '\'') {
      wchar_t ch; size_t l = charLen(s, i, &ch);
      if (l) { t.push_back({ Tok::NUM, petscii((uint32_t)ch) }); i += l; continue; }
    }
    if (c == '"') {
      size_t l = strLen(s, i);
      if (l) { Tok k{ Tok::STR }; k.s = unescapeStr(s.substr(i + 1, l - 2)); t.push_back(k); i += l; continue; }
    }
    if (idStart(c)) {
      size_t j = i + 1;
      while (j < n && idChar(s[j])) j++;
      Tok k{ Tok::ID }; k.s = s.substr(i, j - i); t.push_back(k); i = j; continue;
    }
    if (i + 1 < n) {
      W two = s.substr(i, 2);
      if (two == L"<<" || two == L">>" || two == L"<=" || two == L">=" || two == L"==" || two == L"!=" || two == L"&&" || two == L"||") {
        Tok k{ Tok::OP }; k.s = two; t.push_back(k); i += 2; continue;
      }
    }
    if (W(L"+-*/%&|^~!<>(),=#[]").find(c) != W::npos) { Tok k{ Tok::OP }; k.s = W(1, c); t.push_back(k); i++; continue; }
    fail(L"Unexpected character '" + W(1, c) + L"'");
  }
  return t;
}

struct Ctx {
  std::function<Val()> pc;
  std::function<Val(const W&)> sym;
  std::function<Val(wchar_t, int)> anon;
};

static int prec(const W& o) {
  static const std::map<W, int> B = { { L"||", 1 }, { L"&&", 2 }, { L"|", 3 }, { L"^", 4 }, { L"&", 5 }, { L"==", 6 }, { L"!=", 6 }, { L"=", 6 },
                                      { L"<", 7 }, { L">", 7 }, { L"<=", 7 }, { L">=", 7 }, { L"<<", 8 }, { L">>", 8 }, { L"+", 9 }, { L"-", 9 },
                                      { L"*", 10 }, { L"/", 10 }, { L"%", 10 } };
  auto i = B.find(o);
  return i == B.end() ? 0 : i->second;
}
static Val binop(const W& o, Val a, Val b) {
  if (!a.known || !b.known) return UNKNOWN;
  int64_t x = a.v, y = b.v;
  if (o == L"+") return K(x + y);
  if (o == L"-") return K(x - y);
  if (o == L"*") return K(x * y);
  if (o == L"/") { if (y == 0) fail(L"Division by zero"); return K(x / y); }
  if (o == L"%") { if (y == 0) fail(L"Division by zero"); return K(x % y); }
  if (o == L"&") return K(i32(x) & i32(y));
  if (o == L"|") return K(i32(x) | i32(y));
  if (o == L"^") return K(i32(x) ^ i32(y));
  if (o == L"<<") return K((int32_t)((uint32_t)i32(x) << (i32(y) & 31)));
  if (o == L">>") return K(i32(x) >> (i32(y) & 31));
  if (o == L"==" || o == L"=") return K(x == y);
  if (o == L"!=") return K(x != y);
  if (o == L"<") return K(x < y);
  if (o == L">") return K(x > y);
  if (o == L"<=") return K(x <= y);
  if (o == L">=") return K(x >= y);
  if (o == L"&&") return K(x && y);
  if (o == L"||") return K(x || y);
  return UNKNOWN;
}

struct Expr {
  const std::vector<Tok>& t; size_t i = 0; Ctx& ctx;
  Expr(const std::vector<Tok>& tt, Ctx& c) : t(tt), ctx(c) {}
  const Tok* peek() { return i < t.size() ? &t[i] : nullptr; }
  const Tok* next() { return i < t.size() ? &t[i++] : (i++, nullptr); }
  bool done() { return i >= t.size(); }
  static bool isOp(const Tok* k, const wchar_t* v) { return k && k->k == Tok::OP && k->s == v; }
  Val parse(int minPrec) {
    Val left = unary();
    for (;;) {
      const Tok* k = peek();
      if (!k || k->k != Tok::OP || !prec(k->s) || prec(k->s) < minPrec) return left;
      next();
      W o = k->s;
      Val right = parse(prec(o) + 1);
      left = binop(o, left, right);
    }
  }
  bool anonRun(const W& c) {
    size_t j = i;
    while (j < t.size() && t[j].k == Tok::OP && t[j].s == c) j++;
    if (j >= t.size()) return true;
    const Tok& a = t[j];
    return a.k == Tok::OP && (a.s == L"," || a.s == L")" || a.s == L"]");
  }
  Val unary() {
    const Tok* k = next();
    if (!k) fail(L"Expression expected");
    if (k->k == Tok::OP) {
      W v = k->s;
      if ((v == L"-" || v == L"+") && anonRun(v)) {
        int n = 1;
        while (isOp(peek(), v.c_str())) { next(); n++; }
        return ctx.anon(v[0], n);
      }
      auto un = [](Val a, const std::function<int64_t(int64_t)>& f) { return a.known ? K(f(a.v)) : UNKNOWN; };
      if (v == L"-") return un(unary(), [](int64_t x) { return -x; });
      if (v == L"+") return unary();
      if (v == L"~") return un(unary(), [](int64_t x) { return (int64_t)~i32(x); });
      if (v == L"!") return un(unary(), [](int64_t x) { return (int64_t)(x ? 0 : 1); });
      if (v == L"<") return un(unary(), [](int64_t x) { return (int64_t)(i32(x) & 0xFF); });
      if (v == L">") return un(unary(), [](int64_t x) { return (int64_t)((i32(x) >> 8) & 0xFF); });
      if (v == L"*") return ctx.pc();
      if (v == L"(" || v == L"[") {
        Val r = parse(1);
        const Tok* c = next();
        const wchar_t* close = v == L"(" ? L")" : L"]";
        if (!c || !(c->k == Tok::OP && c->s == close)) fail(W(L"Missing ") + close);
        return r;
      }
      fail(L"Unexpected '" + v + L"'");
    }
    if (k->k == Tok::NUM) return K(k->n);
    if (k->k == Tok::STR) {
      if (k->s.size() == 1) return K(petscii((uint32_t)k->s[0]));
      fail(L"A text where a number is expected");
    }
    const Tok* nx = peek();
    W lw = lower(k->s);
    if (isOp(nx, L"(") && (lw == L"lo" || lw == L"hi" || lw == L"min" || lw == L"max" || lw == L"abs")) {
      next();
      std::vector<Val> args = { parse(1) };
      while (peek() && isOp(peek(), L",")) { next(); args.push_back(parse(1)); }
      const Tok* c = next();
      if (!c || !(t[i - 1].k == Tok::OP && t[i - 1].s == L")")) fail(L"Missing )");
      for (auto& a : args) if (!a.known) return UNKNOWN;
      if (lw == L"lo") return K(i32(args[0].v) & 0xFF);
      if (lw == L"hi") return K((i32(args[0].v) >> 8) & 0xFF);
      if (lw == L"min") { int64_t m = args[0].v; for (auto& a : args) m = std::min(m, a.v); return K(m); }
      if (lw == L"max") { int64_t m = args[0].v; for (auto& a : args) m = std::max(m, a.v); return K(m); }
      return K(std::llabs(args[0].v));
    }
    return ctx.sym(k->s);
  }
};

// split by top level commas (not inside brackets or strings)
static std::vector<W> splitArgs(const W& s) {
  std::vector<W> out;
  int depth = 0;
  W cur;
  wchar_t q = 0;
  for (size_t i = 0; i < s.size(); i++) {
    wchar_t c = s[i];
    if (q) { cur += c; if (c == '\\') { if (i + 1 < s.size()) cur += s[++i]; else ++i; } else if (c == q) q = 0; continue; }
    if (c == '"' || (c == '\'' && i + 2 < s.size() && s[i + 2] == '\'')) { q = c; cur += c; continue; }
    if (c == '(' || c == '[') depth++;
    if (c == ')' || c == ']') depth--;
    if (c == ',' && depth == 0) { out.push_back(trim(cur)); cur.clear(); continue; }
    cur += c;
  }
  if (!trim(cur).empty() || !out.empty()) out.push_back(trim(cur));
  return out;
}
static W stripComment(const W& s) {
  wchar_t q = 0;
  for (size_t i = 0; i < s.size(); i++) {
    wchar_t c = s[i];
    if (q) { if (c == '\\') i++; else if (c == q) q = 0; continue; }
    if (c == '"') { q = c; continue; }
    if (c == '\'' && i + 2 < s.size() && s[i + 2] == '\'') { i += 2; continue; }
    if (c == ';') return s.substr(0, i);
  }
  return s;
}

// ---------------------------------------------------------------- the assembler
struct Where { W file; int line = 0; };
struct Sym { bool has = false; int64_t value = 0; W kind; bool hasWhere = false; Where where; int exp = 0; };
struct SymTab {
  std::vector<W> order;
  std::unordered_map<W, Sym> m;
  Sym* find(const W& k) { auto i = m.find(k); return i == m.end() ? nullptr : &i->second; }
  const Sym* find(const W& k) const { auto i = m.find(k); return i == m.end() ? nullptr : &i->second; }
  void set(const W& k, const Sym& s) { auto i = m.find(k); if (i == m.end()) { order.push_back(k); m.emplace(k, s); } else i->second = s; }
};
struct Macro { W name; std::vector<W> params; std::vector<W> body; W file; int line = 0; };
struct Decision { bool zp; };
struct WMsg { W file; int line = 0; bool hasPlace = true; W msg; };
struct WList { W file; int line; int pc; std::vector<uint8_t> bytes; W text; };
struct WFile { bool binary; W text; std::vector<uint8_t> data; };

struct PassResult {
  SymTab syms;
  std::vector<uint8_t> mem, used;
  std::vector<WMsg> errors, warnings;
  bool unknownUsed = false;
  std::vector<optional<int64_t>> anonPlus;
  std::vector<WList> listing;
  optional<int64_t> basicStart, basicTarget;
  int overlaps = 0, pass = 0;
};

static const std::wregex& RX(const wchar_t* p, bool icase = false) {
  static std::map<std::pair<std::wstring, bool>, std::unique_ptr<std::wregex>> cache;
  auto key = std::make_pair(std::wstring(p), icase);
  auto it = cache.find(key);
  if (it != cache.end()) return *it->second;
  auto r = std::make_unique<std::wregex>(p, icase ? std::regex::ECMAScript | std::regex::icase : std::regex::ECMAScript);
  auto& ref = *r;
  cache.emplace(key, std::move(r));
  return ref;
}
static bool match(const W& s, std::wsmatch& m, const wchar_t* p, bool icase = false) { return std::regex_search(s, m, RX(p, icase), std::regex_constants::match_continuous); }
static bool test(const W& s, const wchar_t* p, bool icase = false) { std::wsmatch m; return std::regex_search(s, m, RX(p, icase)); }

// replace like String.prototype.replace with a global regex and a string replacement
static W replaceAll(const W& s, const std::wregex& re, const W& rep) {
  W out;
  auto begin = std::wsregex_iterator(s.begin(), s.end(), re), end = std::wsregex_iterator();
  size_t last = 0;
  for (auto it = begin; it != end; ++it) {
    const std::wsmatch& m = *it;
    size_t pos = (size_t)m.position(0), len = (size_t)m.length(0);
    out += s.substr(last, pos - last);
    for (size_t k = 0; k < rep.size(); k++) {
      if (rep[k] == '$' && k + 1 < rep.size()) {
        wchar_t c = rep[k + 1];
        if (c == '$') { out += L'$'; k++; continue; }
        if (c == '&') { out += m.str(0); k++; continue; }
        if (c == '`') { out += s.substr(0, pos); k++; continue; }
        if (c == '\'') { out += s.substr(pos + len); k++; continue; }
      }
      out += rep[k];
    }
    last = pos + len;
  }
  out += s.substr(last);
  return out;
}
static W reEscape(const W& p) {
  W o;
  for (wchar_t c : p) { if (W(L".*+?^${}()|[]\\").find(c) != W::npos) o += L'\\'; o += c; }
  return o;
}

struct Pass {
  const std::map<W, WFile>& files;
  W main;
  int pass;
  const SymTab& prevSyms;
  std::map<W, Decision>& decisions;
  const PassResult* prev;
  bool strict;
  std::map<W, Macro>& macros;

  PassResult R;
  optional<int64_t> pc, phys;
  bool logical = false;
  W global;
  std::vector<optional<int64_t>> anonMinus;
  std::vector<optional<int64_t>> prevPlus;
  int plusSeen = 0;
  bool illegal = true;
  int insn = 0, macroId = 0, depth = 0;
  Where where;
  struct Cond { bool active, done, parent; };
  std::vector<Cond> condStack;
  Ctx ctx;

  Pass(const std::map<W, WFile>& f, const W& m, int p, const SymTab& ps, std::map<W, Decision>& d, const PassResult* pr, bool s, std::map<W, Macro>& mc)
      : files(f), main(m), pass(p), prevSyms(ps), decisions(d), prev(pr), strict(s), macros(mc) {
    R.mem.assign(0x10000, 0); R.used.assign(0x10000, 0);
    if (prev) prevPlus = prev->anonPlus;
    ctx.pc = [this]() -> Val { if (!pc) fail(L"No address yet: put  * = $1000  (or another address) before the code"); return K(*pc); };
    ctx.sym = [this](const W& name) -> Val {
      W fn = fullName(name);
      const Sym* s = R.syms.find(fn);
      if (!s) s = prevSyms.find(fn);
      if (s && s->has) return K(s->value);
      W l = lower(name);
      if (l == L"a" || l == L"x" || l == L"y") fail(L"Register " + upper(name) + L" is not allowed here");
      if (strict) fail(L"Unknown label '" + name + L"'");
      R.unknownUsed = true;
      return UNKNOWN;
    };
    ctx.anon = [this](wchar_t dir, int n) -> Val {
      if (dir == '-') {
        int k = (int)anonMinus.size() - n;
        if (k < 0 || !anonMinus[k]) fail(L"No anonymous label " + W(n, L'-') + L" before this line");
        return K(*anonMinus[k]);
      }
      size_t k = (size_t)(plusSeen + n - 1);
      if (k >= prevPlus.size() || !prevPlus[k]) {
        R.unknownUsed = true;
        if (strict) fail(L"No anonymous label " + W(n, L'+') + L" after this line");
        return UNKNOWN;
      }
      return K(*prevPlus[k]);
    };
  }

  void err(const W& msg) { R.errors.push_back({ where.file, where.line, true, msg }); }
  void warn(const W& msg) { R.warnings.push_back({ where.file, where.line, true, msg }); }
  W fullName(const W& name) {
    if (!name.empty() && (name[0] == '_' || name[0] == '@')) {
      if (global.empty()) return L"@" + name.substr(1);
      return global + L"." + name.substr(1);
    }
    return name;
  }
  Val evalExpr(const W& s, bool needKnown = false) {
    auto toks = tokenize(s);
    Expr e(toks, ctx);
    Val v = e.parse(1);
    if (!e.done()) fail(L"Unexpected '" + tokText(*e.peek()) + L"' in the expression");
    if (needKnown && !v.known) fail(L"The value must be known here (no labels defined later)");
    return v;
  }
  void define(const W& name, optional<int64_t> v, const W& kind) {
    W fn = fullName(name);
    Sym* old = R.syms.find(fn);
    if (old && kind != L"var" && old->kind != L"var") {
      if (old->hasWhere && (old->where.file != where.file || old->where.line != where.line || old->exp != macroId)) fail(L"'" + name + L"' is defined twice");
    }
    Sym s; s.has = (bool)v; s.value = v ? *v : 0; s.kind = kind; s.hasWhere = true; s.where = where; s.exp = macroId;
    R.syms.set(fn, s);
  }
  int64_t emit(const std::vector<int64_t>& bytes) {
    if (!pc) fail(L"No address yet: put  * = $1000  (or another address) before the code");
    int64_t start = *phys;
    for (int64_t b : bytes) {
      int a = (int)(*phys & 0xFFFF);
      if (*phys > 0xFFFF) fail(L"The code runs past $FFFF");
      if (R.used[a]) R.overlaps++;
      R.mem[a] = (uint8_t)(b & 0xFF); R.used[a] = 1;
      (*phys)++; (*pc)++;
    }
    return start;
  }
  void reserve(int64_t n) {
    if (!pc) fail(L"No address yet");
    *phys += n; *pc += n;
  }
  void list(optional<int64_t> addr, const std::vector<int64_t>& bytes, const W& text) {
    if (R.listing.size() < 20000) {
      WList l{ where.file, where.line, addr ? (int)*addr : -1, {}, text };
      for (auto b : bytes) l.bytes.push_back((uint8_t)(b & 0xFF));
      R.listing.push_back(l);
    }
  }
  bool active() { return condStack.empty() || condStack.back().active; }

  void doLines(const std::vector<W>& lines, const W& file, int firstLine) {
    for (size_t i = 0; i < lines.size(); i++) {
      const W& raw = lines[i];
      int lineNo = firstLine + (int)i;
      where = { file, lineNo };
      try {
        W code = rtrim(stripComment(raw));
        std::wsmatch dm, mlabel;
        bool isBlock = false;
        if (code.find(L'.') != W::npos) {
          W lc = lower(code);
          if (lc.find(L".macro") != W::npos || lc.find(L".rept") != W::npos || lc.find(L".repeat") != W::npos || lc.find(L".for") != W::npos)
            isBlock = match(code, dm, L"^\\s*(?:[A-Za-z_][\\w]*\\s+)?\\.(macro|rept|repeat|for)\\b(.*)$", true);
        }
        if (isBlock && active()) {
          W kind = lower(dm[1].str());
          bool hasLabel = match(code, mlabel, L"^\\s*([A-Za-z_][\\w]*)\\s+\\.macro\\b", true);
          const wchar_t* endRe = kind == L"macro" ? L"^\\s*\\.(endm|endmacro)\\b" : kind == L"for" ? L"^\\s*\\.(endfor|next)\\b" : L"^\\s*\\.(endr|endrept|endrepeat)\\b";
          int dep = 1;
          size_t j = i + 1;
          for (; j < lines.size(); j++) {
            W cj = stripComment(lines[j]);
            if (cj.find(L'.') == W::npos) continue;
            if (test(cj, L"^\\s*(?:[A-Za-z_][\\w]*\\s+)?\\.(macro|rept|repeat|for)\\b", true)) dep++;
            else if (test(cj, L"^\\s*\\.(endm|endmacro|endr|endrept|endrepeat|endfor|next)\\b", true)) { dep--; if (dep == 0) break; }
          }
          if (j >= lines.size()) fail(L"." + kind + L" without its end");
          if (!test(stripComment(lines[j]), endRe, true)) fail(L"." + kind + L" ends with the wrong directive");
          std::vector<W> body(lines.begin() + i + 1, lines.begin() + j);
          int bodyLine = lineNo + 1;
          W rest = dm[2].str();
          if (kind == L"macro") {
            W name = hasLabel ? mlabel[1].str() : W(), params = trim(rest);
            if (!hasLabel) {
              std::wsmatch pm;
              if (!match(params, pm, L"^\\s*([A-Za-z_][\\w]*)\\s*(.*)$")) fail(L".macro needs a name");
              name = pm[1].str(); W p2 = pm[2].str(); params = p2;
            }
            Macro mc; mc.name = name; mc.body = body; mc.file = file; mc.line = bodyLine;
            if (!params.empty()) for (auto& p : splitArgs(params)) mc.params.push_back(trim(p));
            macros[lower(name)] = mc;
          } else if (kind == L"rept" || kind == L"repeat") {
            int64_t n = evalExpr(trim(rest), true).v;
            if (n < 0 || n > 65536) fail(L"Too many repetitions");
            for (int64_t k = 0; k < n; k++) { macroId++; doLines(body, file, bodyLine); }
          } else {
            std::wsmatch fm;
            if (!match(rest, fm, L"^\\s*([A-Za-z_][\\w]*)\\s*=\\s*(.+?)\\s+to\\s+(.+?)(?:\\s+step\\s+(.+))?\\s*$", true)) fail(L"Use  .for i = 0 to 7  (step is optional)");
            W var = fm[1].str(), sa = fm[2].str(), sb = fm[3].str(), ss = fm[4].matched ? fm[4].str() : W();
            int64_t a = evalExpr(sa, true).v, b = evalExpr(sb, true).v, st = fm[4].matched ? evalExpr(ss, true).v : 1;
            if (!st) fail(L"The step cannot be 0");
            int count = 0;
            for (int64_t v = a; st > 0 ? v <= b : v >= b; v += st) {
              if (++count > 65536) fail(L"Too many repetitions");
              Sym s; s.has = true; s.value = v; s.kind = L"var";
              R.syms.set(var, s);
              macroId++;
              doLines(body, file, bodyLine);
              where = { file, lineNo };
            }
          }
          i = j;
          continue;
        }
        line(code, raw);
      } catch (Error& e) {
        err(e.msg);
      }
    }
  }

  void condition(const W& dir, const W& rest) {
    Cond* top = condStack.empty() ? nullptr : &condStack.back();
    if (dir == L"if" || dir == L"ifdef" || dir == L"ifndef") {
      bool parent = active(), c = false;
      if (parent) {
        if (dir == L"if") { Val v = evalExpr(rest); if (!v.known) { R.unknownUsed = true; v = K(0); } c = v.v != 0; }
        else { W nm = fullName(trim(rest)); bool d = R.syms.find(nm) || prevSyms.find(nm); c = dir == L"ifdef" ? d : !d; }
      }
      condStack.push_back({ parent && c, c, parent });
      return;
    }
    if (dir == L"elif") {
      if (!top) fail(L".elif without .if");
      if (top->done || !top->parent) { top->active = false; return; }
      Val v = evalExpr(rest); if (!v.known) { R.unknownUsed = true; v = K(0); }
      top->active = v.v != 0; top->done = top->active;
      return;
    }
    if (dir == L"else") {
      if (!top) fail(L".else without .if");
      top->active = top->parent && !top->done; top->done = true;
      return;
    }
    if (!top) fail(L".endif without .if");
    condStack.pop_back();
  }

  bool isMnemonic(const W& w) { std::string l = narrow(lower(w)); return OPS().count(l) || (illegal && ILLEGAL().count(l)); }
  bool colLabel(const W& w, const W& after) { return !OPS().count(narrow(lower(w))) && test(after, L"^\\s*($|\\.|=)"); }

  void setOrg(const W& e) {
    int64_t v = evalExpr(e, true).v;
    if (v < 0 || v > 0xFFFF) fail(L"The address must be $0000-$FFFF");
    pc = v; phys = v; logical = false;
  }

  void line(const W& code, const W& raw) {
    std::wsmatch m;
    if (code.find(L'.') != W::npos && match(code, m, L"^\\s*\\.(if|ifdef|ifndef|elif|else|endif|fi)\\b\\s*(.*)$", true)) {
      W d = lower(m[1].str());
      condition(d == L"fi" ? L"endif" : d, m[2].str());
      return;
    }
    if (!active()) return;
    W s = code, label;
    bool hasLabel = false;
    if (trim(s).empty()) return;
    if ((s[0] == '-' || s[0] == '+') && (s.size() == 1 || isWs(s[1]))) {
      if (s[0] == '-') anonMinus.push_back(pc); else { R.anonPlus.push_back(pc); plusSeen++; }
      if (!pc) fail(L"No address yet");
      s = s.substr(1);
    } else if ((s.find(L'=') != W::npos || lower(s).find(L".equ") != W::npos || lower(s).find(L".var") != W::npos) &&
               match(s, m, L"^\\s*([A-Za-z_@.][\\w.]*)\\s*(=|\\.equ\\b|\\.var\\b|:?=)\\s*(.*)$", true) && m[1].str()[0] != '.' && !test(s, L"^\\s*\\*")) {
      W name = m[1].str(), op = m[2].str(), ex = m[3].str();
      Val v = evalExpr(ex);
      define(name, v.known ? optional<int64_t>(v.v) : std::nullopt, test(op, L"var", true) || op == L":=" ? L"var" : L"const");
      list(std::nullopt, {}, raw);
      return;
    } else if (match(s, m, L"^\\s*\\*\\s*=\\s*(.+)$")) {
      setOrg(m[1].str());
      list(std::nullopt, {}, raw);
      return;
    } else {
      std::wsmatch lm;
      if (match(s, lm, L"^([A-Za-z_@][\\w]*):?(?=\\s|$)")) {
        W w = lm[1].str(), whole = lm[0].str();
        bool isMac = macros.count(lower(w)) > 0;
        if ((!isMnemonic(w) || colLabel(w, s.substr(whole.size()))) && !(isMac && whole.back() != ':')) { label = w; hasLabel = true; s = s.substr(whole.size()); }
        else if (match(s, lm, L"^\\s*([A-Za-z_@][\\w]*):(?=\\s|$)")) { label = lm[1].str(); hasLabel = true; s = s.substr(lm[0].length()); }
      } else if (match(s, lm, L"^\\s*([A-Za-z_@][\\w]*):(?=\\s|$)")) { label = lm[1].str(); hasLabel = true; s = s.substr(lm[0].length()); }
    }
    if (hasLabel) {
      if (label[0] != '_' && label[0] != '@') global = label;
      if (!pc) fail(L"No address yet: put  * = $1000  (or another address) before the code");
      define(label, *pc, L"label");
    }
    s = trim(s);
    if (s.empty()) { list(pc, {}, raw); return; }
    if (match(s, m, L"^\\.([A-Za-z]+)\\b\\s*(.*)$")) { directive(lower(m[1].str()), trim(m[2].str()), raw); return; }
    if (match(s, m, L"^([A-Za-z]{3})(?:\\s+|$)(.*)$") && isMnemonic(m[1].str())) { instruction(lower(m[1].str()), trim(m[2].str()), raw); return; }
    if (match(s, m, L"^\\+?([A-Za-z_][\\w]*)\\s*(.*)$")) {
      auto it = macros.find(lower(m[1].str()));
      if (it != macros.end()) { Macro mc = it->second; callMacro(mc, trim(m[2].str())); return; }
    }
    size_t sp = 0;
    while (sp < s.size() && !isWs(s[sp])) sp++;
    fail(L"Unknown instruction '" + s.substr(0, sp) + L"'");
  }

  void callMacro(const Macro& mac, const W& argText) {
    std::vector<W> args = argText.empty() ? std::vector<W>() : splitArgs(argText);
    if (args.size() > mac.params.size()) fail(L"Too many arguments for " + mac.name);
    if (depth > 40) fail(L"Macros call each other too deep");
    int id = ++macroId;
    W saveGlobal = global;
    Where callWhere = where;
    std::vector<W> body;
    for (const W& l : mac.body) {
      W out = l;
      for (size_t k = 0; k < mac.params.size(); k++) {
        W a = k < args.size() ? args[k] : W();
        std::wregex r1(L"\\\\" + reEscape(mac.params[k]) + L"\\b"), r2(L"\\\\" + std::to_wstring(k + 1) + L"(?!\\d)");
        out = replaceAll(out, r1, a);
        out = replaceAll(out, r2, a);
      }
      body.push_back(out);
    }
    global = L"macro" + std::to_wstring(id);
    depth++;
    try { doLines(body, mac.file, mac.line); } catch (...) { depth--; global = saveGlobal; where = callWhere; throw; }
    depth--; global = saveGlobal; where = callWhere;
  }

  std::vector<int64_t> text(const W& enc, const std::vector<W>& args) {
    std::vector<int64_t> out;
    for (const W& a : args) {
      if (!a.empty() && a[0] == '"' && strLen(a, 0) == a.size()) {
        W str = unescapeStr(a.substr(1, a.size() - 2));
        for (wchar_t c : str) out.push_back(enc == L"screen" ? screencode((uint32_t)c) : enc == L"ascii" ? ((uint32_t)c & 0xFF) : petscii((uint32_t)c));
      } else {
        Val v = evalExpr(a);
        out.push_back(v.known ? (v.v & 0xFF) : 0);
      }
    }
    return out;
  }
  static W unquote(const W& s) {
    W r = s;
    if (!r.empty() && r[0] == '"') r = r.substr(1);
    if (!r.empty() && r.back() == '"') r.pop_back();
    return r;
  }

  void directive(const W& d, const W& rest, const W& raw) {
    std::vector<W> args;
    std::vector<int64_t> bytes;
    optional<int64_t> start;
    if (d == L"org") { setOrg(rest); list(std::nullopt, {}, raw); return; }
    if (d == L"byte" || d == L"db") {
      args = splitArgs(rest);
      bytes = text(L"petscii", args);
      for (auto& a : args) {
        if (!a.empty() && a[0] == '"') continue;
        Val x = evalExpr(a);
        if (x.known && (x.v < -128 || x.v > 255)) err(L"Value " + num(x.v) + L" does not fit in a byte");
      }
      start = pc; emit(bytes); list(start, bytes, raw); return;
    }
    if (d == L"word" || d == L"dw" || d == L"lohi") {
      args = splitArgs(rest);
      for (auto& a : args) {
        Val x = evalExpr(a);
        int64_t v = 0;
        if (x.known) { v = x.v; if (v < -32768 || v > 0xFFFF) err(L"Value " + num(v) + L" does not fit in a word"); }
        bytes.push_back(v & 0xFF); bytes.push_back((v >> 8) & 0xFF);
      }
      start = pc; emit(bytes); list(start, bytes, raw); return;
    }
    if (d == L"dword") {
      args = splitArgs(rest);
      for (auto& a : args) { Val x = evalExpr(a); int64_t v = x.known ? x.v : 0; bytes.push_back(v & 0xFF); bytes.push_back((v >> 8) & 0xFF); bytes.push_back((v >> 16) & 0xFF); bytes.push_back((v >> 24) & 0xFF); }
      start = pc; emit(bytes); list(start, bytes, raw); return;
    }
    if (d == L"text" || d == L"screen" || d == L"ascii" || d == L"null") {
      args = splitArgs(rest);
      bytes = text(d == L"null" ? L"petscii" : d, args);
      if (d == L"null") bytes.push_back(0);
      start = pc; emit(bytes); list(start, bytes, raw); return;
    }
    if (d == L"fill" || d == L"res") {
      args = splitArgs(rest);
      int64_t n = evalExpr(args.empty() ? W() : args[0], true).v;
      if (n < 0 || n > 0x10000) fail(L"Bad length for .fill");
      start = pc;
      if (args.size() > 1) {
        Val fv = evalExpr(args[1]);
        bytes.assign((size_t)n, fv.known ? fv.v : 0);
        emit(bytes);
      } else reserve(n);
      list(start, {}, raw); return;
    }
    if (d == L"align") {
      args = splitArgs(rest);
      int64_t al = evalExpr(args.empty() ? W() : args[0], true).v;
      if (al <= 0) fail(L"Bad alignment");
      int64_t p = pc ? *pc : 0;
      int64_t pad = (al - (p % al)) % al;
      start = pc;
      if (args.size() > 1) { int64_t av = evalExpr(args[1], true).v; bytes.assign((size_t)pad, av); emit(bytes); }
      else reserve(pad);
      list(start, {}, raw); return;
    }
    if (d == L"basic") {
      if (!pc) setOrg(L"$0801");
      int64_t st = *pc, target;
      if (!rest.empty()) {
        Val t = evalExpr(rest);
        target = t.known ? t.v : prev && prev->basicTarget ? *prev->basicTarget : st + 12;
      } else {
        target = st + 12;
        if (num(target).size() != 4) target = st + 8 + (int64_t)num(st + 13).size();
      }
      W digits = num(target & 0xFFFF);
      int64_t link = st + 6 + (int64_t)digits.size();
      bytes = { link & 0xFF, link >> 8, 10, 0, 0x9E };
      for (wchar_t c : digits) bytes.push_back(c);
      bytes.push_back(0); bytes.push_back(0); bytes.push_back(0);
      emit(bytes);
      R.basicStart = st; R.basicTarget = target & 0xFFFF;
      list(st, bytes, raw); return;
    }
    if (d == L"binary" || d == L"incbin") {
      args = splitArgs(rest);
      std::wsmatch bn;
      W a0 = args.empty() ? W() : args[0];
      if (!match(a0, bn, L"^\"(.*)\"$")) fail(L"Use  .binary \"file\"");
      W name = bn[1].str();
      auto it = files.find(name);
      if (it == files.end() || (!it->second.binary && it->second.text.empty())) fail(L"There is no file " + name + L" in the project");
      std::vector<uint8_t> bin;
      if (it->second.binary) bin = it->second.data;
      else { std::string u = narrow(it->second.text); bin.assign(u.begin(), u.end()); }
      int64_t off = args.size() > 1 && !args[1].empty() ? evalExpr(args[1], true).v : 0;
      int64_t blen = args.size() > 2 && !args[2].empty() ? evalExpr(args[2], true).v : (int64_t)bin.size() - off;
      if (off < 0 || blen < 0 || off + blen > (int64_t)bin.size()) fail(L"Offset or length beyond the end of " + name);
      start = pc;
      std::vector<int64_t> b(bin.begin() + off, bin.begin() + off + blen);
      emit(b);
      std::vector<int64_t> shown(bin.begin() + off, bin.begin() + std::min(off + blen, off + 8));
      list(start, shown, raw); return;
    }
    if (d == L"include") {
      std::wsmatch inc;
      if (!match(rest, inc, L"^\"(.*)\"$")) fail(L"Use  .include \"file\"");
      W name = inc[1].str();
      auto it = files.find(name);
      if (it == files.end()) fail(L"There is no file " + name + L" in the project");
      if (it->second.binary) fail(name + L" is not a source file");
      if (depth > 20) fail(L"Files include each other too deep");
      Where save = where;
      depth++;
      try { doLines(splitLines(it->second.text), name, 1); } catch (...) { depth--; where = save; throw; }
      depth--; where = save;
      return;
    }
    if (d == L"logical") {
      int64_t v = evalExpr(rest, true).v;
      if (!pc) fail(L"No address yet");
      logical = true; pc = v & 0xFFFF;
      list(std::nullopt, {}, raw); return;
    }
    if (d == L"endlogical" || d == L"here") { logical = false; pc = phys; list(std::nullopt, {}, raw); return; }
    if (d == L"cpu") {
      W cn;
      for (wchar_t c : rest) if (c != '"') cn += c;
      cn = lower(trim(cn));
      if (cn == L"6502") illegal = false;
      else if (cn == L"6502i" || cn == L"6510") illegal = true;
      else fail(L"Unknown CPU " + rest);
      return;
    }
    if (d == L"assert" || d == L"cerror" || d == L"cwarn") {
      args = splitArgs(rest);
      if (args.empty()) fail(L"Cannot read properties of undefined (reading 'length')");
      Val v = evalExpr(args[0]);
      W msg = args.size() > 1 && !args[1].empty() ? unquote(args[1]) : W(L"Assertion failed");
      if (v.known) {
        bool f = d == L"assert" ? !v.v : v.v != 0;
        if (f) { if (d == L"cwarn") warn(msg); else err(msg); }
      }
      return;
    }
    if (d == L"error") { W m = unquote(rest); err(m.empty() ? W(L"Error") : m); return; }
    if (d == L"warn") { warn(unquote(rest)); return; }
    if (d == L"endm" || d == L"endmacro" || d == L"endr" || d == L"endrept" || d == L"endfor" || d == L"next") fail(L"." + d + L" without its start");
    fail(L"Unknown directive ." + d);
  }

  void instruction(const W& mn, W operand, const W& raw) {
    std::string mns = narrow(mn);
    const Op* table = OPS().count(mns) ? &OPS().at(mns) : &ILLEGAL().at(mns);
    if (mn == L"nop" && !operand.empty()) table = &NOPX();
    const int* T = table->m;
    W force;
    std::wsmatch m;
    if (!operand.empty() && operand[0] == '@' && match(operand, m, L"^@([bw])\\s+(.*)$", true)) { force = lower(m[1].str()); W o2 = m[2].str(); operand = o2; }
    int mode = -1;   // -2: address (zp or abs), -3: ,x  -4: ,y
    W expr; bool hasExpr = false;
    insn++;
    W key = where.file + L":" + std::to_wstring(where.line) + L":" + std::to_wstring(macroId);
    W MN = upper(mn);
    if (operand.empty()) mode = T[IMP] >= 0 ? IMP : T[ACC] >= 0 ? ACC : -1;
    else if ((operand == L"a" || operand == L"A") && T[ACC] >= 0) mode = ACC;
    else if (operand[0] == '#') { mode = IMM; expr = operand.substr(1); hasExpr = true; }
    else if (match(operand, m, L"^\\((.+)\\)\\s*,\\s*y$", true)) { mode = INDY; expr = m[1].str(); hasExpr = true; }
    else if (match(operand, m, L"^\\((.+),\\s*x\\)$", true)) { mode = INDX; expr = m[1].str(); hasExpr = true; }
    else if (match(operand, m, L"^\\((.+)\\)$") && T[IND] >= 0) { mode = IND; expr = m[1].str(); hasExpr = true; }
    else if (match(operand, m, L"^(.+),\\s*([xy])$", true)) { mode = (m[2].str()[0] | 32) == 'x' ? -3 : -4; expr = m[1].str(); hasExpr = true; }
    else { mode = -2; expr = operand; hasExpr = true; }
    if (mode == -1) fail(MN + L" needs an operand");
    Val val = hasExpr ? evalExpr(expr) : UNKNOWN;
    bool known = val.known;
    int64_t v = val.v;
    optional<int64_t> start = pc;
    std::vector<int64_t> bytes;
    if (T[REL] >= 0) {
      if (mode != -2) fail(MN + L" takes a target address");
      int64_t off = known ? v - ((pc ? *pc : 0) + 2) : 0;
      if (known && (off < -128 || off > 127) && strict) fail(L"Branch too far (by " + num(off < 0 ? -128 - off : off - 127) + L" bytes)");
      bytes = { T[REL], off & 0xFF };
    } else if (mode == IMP || mode == ACC) bytes = { T[mode] };
    else if (mode == IMM) {
      if (T[IMM] < 0) fail(MN + L" has no immediate mode (#)");
      if (known && (v < -128 || v > 255)) fail(L"Value " + num(v) + L" does not fit in a byte (use < or > for the low or high byte)");
      bytes = { T[IMM], known ? v & 0xFF : 0 };
    } else if (mode == INDX || mode == INDY) {
      if (T[mode] < 0) fail(MN + L" has no (zp" + (mode == INDX ? L",X)" : L"),Y") + L" mode");
      if (known && (v < 0 || v > 255)) fail(L"The address must be in the zero page ($00-$FF)");
      bytes = { T[mode], known ? v : 0 };
    } else if (mode == IND) {
      if (known && (v < 0 || v > 0xFFFF)) fail(L"Address out of range");
      if (known && (v & 0xFF) == 0xFF) warn(L"JMP ($xxFF) takes the high byte from $xx00 on the 6502");
      bytes = { T[IND], known ? v & 0xFF : 0, known ? v >> 8 : 0 };
    } else {
      int zpMode = mode == -2 ? ZP : mode == -3 ? ZPX : ZPY, absMode = mode == -2 ? ABS : mode == -3 ? ABSX : ABSY;
      auto it = decisions.find(key);
      if (it == decisions.end()) {
        bool zp = force == L"b" || (force != L"w" && known && v >= 0 && v <= 255 && T[zpMode] >= 0);
        if (T[absMode] < 0 && T[zpMode] >= 0) zp = true;
        it = decisions.emplace(key, Decision{ zp }).first;
      }
      if (force == L"b") it->second.zp = true; else if (force == L"w") it->second.zp = false;
      bool useZp = it->second.zp && T[zpMode] >= 0;
      if (!useZp && T[absMode] < 0) {
        if (T[zpMode] >= 0) useZp = true;
        else fail(MN + L" has no " + (mode == -2 ? W(L"address") : mode == -3 ? W(L"X-indexed") : W(L"Y-indexed")) + L" mode");
      }
      if (known && (v < 0 || v > 0xFFFF)) fail(L"Address " + num(v) + L" out of range");
      if (useZp) {
        if (known && v > 255) fail(L"The address " + hex(v) + L" is not in the zero page");
        bytes = { T[zpMode], known ? v : 0 };
      } else bytes = { T[absMode], known ? v & 0xFF : 0, known ? v >> 8 : 0 };
    }
    emit(bytes);
    list(start, bytes, raw);
  }

  void run() {
    auto it = files.find(main);
    if (it == files.end() || it->second.binary) fail(L"No main file");
    auto lines = splitLines(it->second.text);
    try { doLines(lines, main, 1); } catch (Error& e) { err(e.msg); }
    if (!condStack.empty()) R.errors.push_back({ main, (int)lines.size(), true, L".if without .endif" });
    R.pass = pass;
  }
};

Result assemble(const std::vector<File>& in, const std::string& mainName, const std::map<std::string, int64_t>& defines) {
  auto t0 = std::chrono::steady_clock::now();
  std::map<W, WFile> files;
  for (auto& f : in) files[wide(f.name)] = WFile{ f.binary, wide(f.text), f.data };
  W main = wide(mainName);
  SymTab def;
  for (auto& d : defines) { Sym s; s.has = true; s.value = d.second; s.kind = L"const"; def.set(wide(d.first), s); }
  std::map<W, Decision> decisions;
  std::map<W, Macro> macros;
  SymTab prevSyms;
  std::unique_ptr<PassResult> result;
  Result out;
  auto runPass = [&](int pass, bool strict) {
    Pass P(files, main, pass, prevSyms, decisions, result.get(), strict, macros);
    for (auto& k : def.order) P.R.syms.set(k, def.m[k]);
    P.run();
    return std::make_unique<PassResult>(std::move(P.R));
  };
  int pass;
  try {
    for (pass = 1; pass <= 12; pass++) {
      auto r = runPass(pass, false);
      bool changed = pass == 1;
      if (!changed)
        for (auto& k : r->syms.order) {
          const Sym* p = prevSyms.find(k);
          const Sym& s = r->syms.m[k];
          if (!p || p->has != s.has || (s.has && p->value != s.value)) { changed = true; break; }
        }
      prevSyms = r->syms;
      result = std::move(r);
      if (!changed) break;
    }
    result = runPass(pass + 1, true);
  } catch (Error& e) {
    out.errors.push_back({ mainName, 1, narrow(e.msg) });
    out.empty = true;
    return out;
  }
  // ---- finish
  PassResult& r = *result;
  for (auto& e : r.errors) out.errors.push_back({ narrow(e.file), e.line, narrow(e.msg) });
  for (auto& e : r.warnings) out.warnings.push_back({ narrow(e.file), e.line, narrow(e.msg) });
  int lo = -1, hi = -1;
  for (int a = 0; a < 0x10000; a++) if (r.used[a]) { if (lo < 0) lo = a; hi = a; }
  if (r.overlaps) out.warnings.push_back({ "", 0, std::to_string(r.overlaps) + " bytes were written more than once (overlapping code)" });
  out.passes = r.pass;
  for (auto& l : r.listing) out.listing.push_back({ narrow(l.file), l.line, l.pc, l.bytes, narrow(l.text) });
  static const std::wregex macroLocal(L"^macro\\d+\\.");
  for (auto& k : r.syms.order) {
    const Sym& s = r.syms.m[k];
    if (!s.has || std::regex_search(k, macroLocal)) continue;
    out.symbols.push_back({ narrow(k), s.value, narrow(s.kind), s.hasWhere ? narrow(s.where.file) : std::string(), s.hasWhere ? s.where.line : 0 });
  }
  std::stable_sort(out.symbols.begin(), out.symbols.end(), [](const Symbol& a, const Symbol& b) {
    std::string x = a.name, y = b.name;
    for (auto& c : x) c = (char)tolower((unsigned char)c);
    for (auto& c : y) c = (char)tolower((unsigned char)c);
    return x < y;
  });
  if (lo < 0) { out.empty = true; }
  else {
    out.start = lo; out.end = hi + 1;
    out.bin.assign(r.mem.begin() + lo, r.mem.begin() + hi + 1);
    out.prg = { (uint8_t)(lo & 0xFF), (uint8_t)(lo >> 8) };
    out.prg.insert(out.prg.end(), out.bin.begin(), out.bin.end());
    int s = -1;
    for (int a = lo; a <= hi + 1; a++) {
      if (a <= hi && r.used[a]) { if (s < 0) s = a; }
      else if (s >= 0) { out.segments.push_back({ s, a }); s = -1; }
    }
    const Sym* st = r.syms.find(L"start");
    if (!st) st = r.syms.find(L"Start");
    if (!st) st = r.syms.find(L"START");
    if (r.basicStart && *r.basicStart == 0x0801) { out.runBasic = true; out.runAddr = (int)*r.basicTarget; }
    else if (st && st->has) out.runAddr = (int)st->value;
    else out.runAddr = lo;
  }
  out.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  return out;
}

}  // namespace asm6502
