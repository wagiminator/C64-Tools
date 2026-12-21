// Numbers in and out like the JavaScript of the browser tools (toPrecision, toFixed, SI prefixes, 4k7 notation)
#pragma once
#include <string>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cctype>
#include <vector>

namespace num {

inline double jsRound(double x) { return std::floor(x + 0.5); }
inline bool finite(double v) { return std::isfinite(v); }

// JavaScript Number.prototype.toFixed
inline std::string fixed(double v, int d) {
  if (!std::isfinite(v)) return std::isnan(v) ? "NaN" : (v > 0 ? "Infinity" : "-Infinity");
  // round half away from zero like JS does for exact ties (2.5 -> 3)
  double p = std::pow(10.0, d), r = std::round(v * p);
  if (std::fabs(v * p) < 1e15) { char b[64]; snprintf(b, sizeof b, "%.*f", d, r / p); std::string s = b; if (s == "-0" || (s[0] == '-' && strspn(s.c_str() + 1, "0.") == s.size() - 1)) s = s.substr(1); return s; }
  char b[64]; snprintf(b, sizeof b, "%.*f", d, v); return b;
}
// JavaScript String(number) for "nice" numbers (up to 15 significant digits, no exponent below 1e21)
inline std::string str(double v) {
  if (!std::isfinite(v)) return std::isnan(v) ? "NaN" : (v > 0 ? "Infinity" : "-Infinity");
  if (v == 0) return "0";
  char b[64];
  for (int p = 1; p <= 17; p++) { snprintf(b, sizeof b, "%.*g", p, v); if (strtod(b, nullptr) == v) break; }
  std::string s = b;
  size_t e = s.find('e');
  if (e != std::string::npos) {   // expand exponents between 1e-7 and 1e21 like JS
    int ex = atoi(s.c_str() + e + 1);
    if (ex >= -6 && ex < 21) { snprintf(b, sizeof b, "%.*f", ex < 0 ? 16 - ex : 0, v); s = b; if (s.find('.') != std::string::npos) { while (s.back() == '0') s.pop_back(); if (s.back() == '.') s.pop_back(); } }
    else { std::string m = s.substr(0, e); s = m + "e" + (ex > 0 ? "+" : "") + std::to_string(ex); }
  }
  return s;
}
// JavaScript Number.prototype.toPrecision
inline std::string prec(double v, int p) {
  if (!std::isfinite(v)) return std::isnan(v) ? "NaN" : (v > 0 ? "Infinity" : "-Infinity");
  if (v == 0) { std::string s = "0"; if (p > 1) { s += "."; s.append(p - 1, '0'); } return s; }
  char b[64];
  snprintf(b, sizeof b, "%.*e", p - 1, v);
  std::string s = b;
  size_t ep = s.find('e');
  int e = atoi(s.c_str() + ep + 1);
  std::string mant = s.substr(0, ep);
  bool neg = mant[0] == '-'; if (neg) mant = mant.substr(1);
  std::string digits; for (char c : mant) if (isdigit((unsigned char)c)) digits += c;
  std::string out;
  if (e < -6 || e >= p) {
    out = digits.substr(0, 1); if (p > 1) out += "." + digits.substr(1);
    out += std::string("e") + (e >= 0 ? "+" : "-") + std::to_string(std::abs(e));
  } else if (e >= 0) {
    out = digits.substr(0, e + 1);
    if ((int)digits.size() > e + 1) out += "." + digits.substr(e + 1);
  } else {
    out = "0." + std::string(-e - 1, '0') + digits;
  }
  return neg ? "-" + out : out;
}
// +(x).toPrecision(p)
inline double roundPrec(double v, int p) { return strtod(prec(v, p).c_str(), nullptr); }

// "4k7", "4.7k", "4R7", "100n", "2u2", "1.2M", "1,5" -> number (NaN if not a number)
inline double parse(const std::string& in) {
  std::string s;
  for (char c : in) if (!isspace((unsigned char)c)) s += c;
  // strip trailing units Ω V A H z F % (case-insensitive)
  auto stripUnit = [&]() {
    for (;;) {
      if (s.size() >= 2 && (unsigned char)s[s.size() - 2] == 0xCE && (unsigned char)s.back() == 0xA9) { s.resize(s.size() - 2); continue; }  // Ω
      if (!s.empty() && strchr("VvAaHhZzFf%", s.back())) { s.pop_back(); continue; }
      break;
    }
  };
  stripUnit();
  size_t cm = s.find(','); if (cm != std::string::npos) s[cm] = '.';
  if (s.empty()) return NAN;
  // µ (UTF-8 C2 B5) -> u
  for (size_t i; (i = s.find("\xC2\xB5")) != std::string::npos;) s.replace(i, 2, "u");
  auto pf = [](char c) -> double {
    switch (c) { case 'p': return 1e-12; case 'n': return 1e-9; case 'u': return 1e-6; case 'm': return 1e-3; case 'k': case 'K': return 1e3;
      case 'M': return 1e6; case 'G': return 1e9; case 'R': case 'r': return 1; default: return 0; }
  };
  // 4k7, 4R7, k47: [+-]?\d* prefix \d*
  {
    size_t i = 0; std::string a, b; char sign = 0;
    if (i < s.size() && (s[i] == '+' || s[i] == '-')) sign = s[i++];
    while (i < s.size() && isdigit((unsigned char)s[i])) a += s[i++];
    if (i < s.size() && pf(s[i]) != 0) {
      char p = s[i++];
      while (i < s.size() && isdigit((unsigned char)s[i])) b += s[i++];
      if (i == s.size() && (!a.empty() || !b.empty())) {
        double v = strtod(((a.empty() ? "0" : a) + "." + (b.empty() ? "0" : b)).c_str(), nullptr) * pf(p);
        return sign == '-' ? -v : v;
      }
    }
  }
  // number with optional exponent and prefix (not R)
  {
    const char* c = s.c_str(); char* e;
    if (!(isdigit((unsigned char)c[0]) || c[0] == '.' || c[0] == '+' || c[0] == '-')) return NAN;
    double v = strtod(c, &e);
    if (e == c) return NAN;
    // JS regex allows "1." and ".5" and exponent; disallow hex/inf which strtod accepts
    for (const char* q = c; q < e; q++) if (!(isdigit((unsigned char)*q) || strchr("+-.eE", *q))) return NAN;
    std::string rest = e;
    if (rest.empty()) return v;
    if (rest.size() == 1 && pf(rest[0]) != 0 && rest[0] != 'R' && rest[0] != 'r') return v * pf(rest[0]);
    return NAN;
  }
}

// 4700 -> "4.7 k" + unit
inline std::string si(double v, const char* unit = "", int digits = 3) {
  if (!std::isfinite(v)) return "\xE2\x80\x93";
  if (v == 0) return std::string("0 ") + unit;
  static const double F[] = { 1e9, 1e6, 1e3, 1, 1e-3, 1e-6, 1e-9, 1e-12 };
  static const char* P[] = { "G", "M", "k", "", "m", "\xC2\xB5", "n", "p" };
  double a = std::fabs(v); int k = 7;
  for (int i = 0; i < 8; i++) if (a >= F[i] * 0.9995) { k = i; break; }
  double n = v / F[k];
  std::string t = prec(n, digits);
  if (t.find('e') != std::string::npos) t = str(jsRound(n));
  if (t.find('.') != std::string::npos) { while (t.back() == '0') t.pop_back(); if (t.back() == '.') t.pop_back(); }
  return t + " " + P[k] + unit;
}
// resistor notation: 4700 -> "4k7", 100 -> "100", 4.7 -> "4R7"
inline std::string rn(double v) {
  if (!std::isfinite(v)) return "\xE2\x80\x93";
  double f = v >= 1e6 ? 1e6 : v >= 1e3 ? 1e3 : 1; char c = v >= 1e6 ? 'M' : v >= 1e3 ? 'k' : 'R';
  std::string t = str(roundPrec(v / f, 3));
  size_t d = t.find('.');
  if (d != std::string::npos) { t[d] = c; return t; }
  return c == 'R' ? t : t + c;
}
inline std::string pct(double e, int d = 2) { return std::string(e >= 0 ? "+" : "\xE2\x88\x92") + fixed(std::fabs(e * 100), d) + " %"; }
inline std::string hex(long v, int width) { char b[32]; snprintf(b, sizeof b, "0x%0*lX", width, v); return b; }

}  // namespace num
