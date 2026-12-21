#include "sid.h"
#include <cmath>
#include <cstring>
#include <algorithm>

static const int STEP = 4;   // internal resolution in CPU cycles
static const int RATE[16] = { 9, 32, 63, 95, 149, 220, 267, 313, 392, 977, 1954, 3126, 3907, 11720, 19532, 31251 };
static uint8_t EXPT[256];
static struct ExpInit {
  ExpInit() {
    for (int i = 0; i < 256; i++) EXPT[i] = i >= 94 ? 1 : i >= 55 ? 2 : i >= 27 ? 4 : i >= 15 ? 8 : i >= 7 ? 16 : i >= 1 ? 30 : 1;
  }
} expInit;

SID6581::SID6581(double clock, double rate) : clockHz(clock) {
  setSampleRate(rate);
  reset();
}

void SID6581::setSampleRate(double rate) {
  sampleRate = rate;
  cps = clockHz / rate;     // CPU cycles per output sample
  fs = clockHz / STEP;      // internal rate
  updateFilter();
}

void SID6581::reset() {
  for (auto& vc : v) vc = Voice();
  memset(regs, 0, sizeof regs);
  fc = 0; res = 0; filt = 0; mode = 0; vol = 0;
  lp = bp = hp = 0;
  clk = 0; stepAcc = 0; sAcc = 0; sSum = 0;
  out.clear(); for (auto& o : vout) o.clear();
  vs[0] = vs[1] = vs[2] = 0; vSum[0] = vSum[1] = vSum[2] = 0;
  mute = 0; dcX = 0; dcY = 0; lastWrite = 0;
  updateFilter();
}

void SID6581::updateFilter() {
  double f;
  if (model == 8580) f = 30 + fc * 5.8;
  else f = 220 * std::pow(2.0, (fc / 2047.0) * 5.3);
  f = std::min(f, 16000.0);
  w0 = 2 * std::sin(M_PI * f / fs);
  double q = 0.707 + (res / 15.0) * (model == 8580 ? 1.9 : 1.4);
  damp = 1 / q;
}

void SID6581::write(int r, int val) {
  r &= 0x1F;
  regs[r] = val;
  lastWrite = val;
  if (r < 21) {
    Voice& vc = v[r / 7];
    switch (r % 7) {
      case 0: vc.freq = (vc.freq & 0xFF00) | val; break;
      case 1: vc.freq = (vc.freq & 0x00FF) | (val << 8); break;
      case 2: vc.pw = (vc.pw & 0xF00) | val; break;
      case 3: vc.pw = (vc.pw & 0x0FF) | ((val & 0x0F) << 8); break;
      case 4:
        if ((val & 1) && !(vc.ctrl & 1)) { vc.state = 0; vc.rateCnt = 0; }
        else if (!(val & 1) && (vc.ctrl & 1)) { vc.state = 2; }
        if (val & 8) { vc.acc = 0; vc.lfsr = 0x7FFFF8; }
        vc.ctrl = val;
        break;
      case 5: vc.ad = val; break;
      case 6: vc.sr = val; break;
    }
  } else {
    switch (r) {
      case 21: fc = (fc & 0x7F8) | (val & 7); updateFilter(); break;
      case 22: fc = (fc & 7) | (val << 3); updateFilter(); break;
      case 23: res = val >> 4; filt = val & 0x0F; updateFilter(); break;
      case 24: mode = val & 0xF0; vol = val & 0x0F; break;
    }
  }
}

int SID6581::read(int r) {
  r &= 0x1F;
  if (r == 25 || r == 26) return 0xFF;            // paddles (not connected)
  if (r == 27) return (v[2].wave >> 4) & 0xFF;    // OSC3
  if (r == 28) return v[2].env;                   // ENV3
  return lastWrite;
}

static int waveOut(const SID6581::Voice& vc, const SID6581::Voice& src) {
  int c = vc.ctrl; int64_t acc = vc.acc; int o = 0xFFF; bool any = false;
  if (c & 0x10) {
    int64_t msb = (c & 0x04) ? ((acc ^ src.acc) & 0x800000) : (acc & 0x800000);
    o &= (int)(((msb ? ~acc : acc) >> 11) & 0xFFF); any = true;
  }
  if (c & 0x20) { o &= (int)(acc >> 12); any = true; }
  if (c & 0x40) { o &= ((c & 0x08) || (acc >> 12) >= vc.pw) ? 0xFFF : 0; any = true; }
  if (c & 0x80) {
    int l = vc.lfsr;
    o &= ((l >> 11) & 0x800) | ((l >> 10) & 0x400) | ((l >> 7) & 0x200) | ((l >> 5) & 0x100) |
         ((l >> 4) & 0x080) | ((l >> 1) & 0x040) | ((l << 1) & 0x020) | ((l << 2) & 0x010);
    any = true;
  }
  return any ? o : 0;
}

void SID6581::stepEnv(Voice& vc, int n) {
  vc.rateCnt += n;
  int per = RATE[vc.state == 0 ? vc.ad >> 4 : vc.state == 1 ? vc.ad & 15 : vc.sr & 15];
  while (vc.rateCnt >= per) {
    vc.rateCnt -= per;
    if (vc.state == 0) {
      if (vc.env < 255) vc.env++;
      if (vc.env == 255) vc.state = 1;
    } else {
      if (++vc.expCnt >= EXPT[vc.env]) {
        vc.expCnt = 0;
        if (vc.state == 1) {
          int sus = (vc.sr >> 4) * 17;
          if (vc.env > sus) vc.env--;
        } else if (vc.env > 0) vc.env--;
      }
    }
  }
}

static inline int64_t fdiv(int64_t a, int64_t b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }

double SID6581::step(int n) {
  for (int i = 0; i < 3; i++) {
    Voice& vc = v[i];
    if (vc.ctrl & 8) { vc.raw = 0; vc.rose = false; continue; }
    int64_t raw = vc.acc + (int64_t)vc.freq * n;
    vc.rose = fdiv(raw + 0x800000, 0x1000000) > fdiv(vc.acc + 0x800000, 0x1000000);
    int64_t clocks = fdiv(raw + 0x80000, 0x100000) - fdiv(vc.acc + 0x80000, 0x100000);
    if (clocks > 0) {
      int l = vc.lfsr;
      if (clocks > 23) clocks = 23;
      while (clocks--) l = ((l << 1) | (((l >> 22) ^ (l >> 17)) & 1)) & 0x7FFFFF;
      vc.lfsr = l;
    }
    vc.raw = raw;
  }
  for (int i = 0; i < 3; i++) {
    Voice& vc = v[i];
    if (vc.ctrl & 8) continue;
    const Voice& src = v[(i + 2) % 3];
    if ((vc.ctrl & 0x02) && src.rose) vc.acc = 0; else vc.acc = vc.raw & 0xFFFFFF;
  }
  double filtIn = 0, direct = 0;
  for (int i = 0; i < 3; i++) {
    Voice& vc = v[i];
    stepEnv(vc, n);
    vc.wave = waveOut(vc, v[(i + 2) % 3]);
    double s = (vc.wave - 0x800) * vc.env / 255.0;
    vs[i] = s;
    if (mute & (1 << i)) continue;
    if (filt & (1 << i)) filtIn += s;
    else if (!(i == 2 && (mode & 0x80))) direct += s;
  }
  hp = filtIn - lp - damp * bp;
  bp += w0 * hp;
  lp += w0 * bp;
  double fo = 0;
  if (mode & 0x10) fo += lp;
  if (mode & 0x20) fo += bp;
  if (mode & 0x40) fo += hp;
  double dc = model == 8580 ? 0 : 1600;
  return (direct + fo + dc) * vol / 15.0 / 7000.0;
}

void SID6581::clockTo(int64_t t) {
  int64_t d = t - clk;
  if (d <= 0) return;
  clk = t;
  stepAcc += (int)std::min<int64_t>(d, 1 << 30);
  while (stepAcc >= STEP) {
    stepAcc -= STEP;
    double val = step(STEP);
    double rem = STEP;
    while (rem > 0) {
      double need = cps - sAcc;
      if (rem >= need) {
        sSum += val * need;
        for (int k = 0; k < 3; k++) vSum[k] += vs[k] * need;
        emit(sSum / cps, vSum[0] / cps, vSum[1] / cps, vSum[2] / cps);
        sSum = 0; sAcc = 0; rem -= need;
        vSum[0] = vSum[1] = vSum[2] = 0;
      } else {
        sSum += val * rem; sAcc += rem;
        for (int k = 0; k < 3; k++) vSum[k] += vs[k] * rem;
        rem = 0;
      }
    }
  }
}

void SID6581::emit(double x, double a, double b, double c) {
  // DC blocker (the C64 audio output is AC coupled)
  double y = x - dcX + 0.9985 * dcY;
  dcX = x; dcY = y;
  out.push_back((float)y);
  if (keepVoices) {
    // single voices, scaled to -1..1 (before volume and filter)
    vout[0].push_back((float)(a / 2048)); vout[1].push_back((float)(b / 2048)); vout[2].push_back((float)(c / 2048));
  }
}

void SID6581::takeSamples(std::vector<float>& mix, std::vector<float>* voices) {
  mix.swap(out); out.clear();
  if (voices) for (int k = 0; k < 3; k++) { voices[k].swap(vout[k]); vout[k].clear(); }
  else for (auto& o : vout) o.clear();
}

void SID6581::saveState(State& o) const {
  memcpy(o.regs, regs, 32);
  for (int i = 0; i < 3; i++) o.voices[i] = v[i];
  o.fc = fc; o.res = res; o.filt = filt; o.mode = mode; o.vol = vol; o.clk = clk; o.model = model;
}
void SID6581::loadState(const State& o) {
  memcpy(regs, o.regs, 32);
  for (int i = 0; i < 3; i++) v[i] = o.voices[i];
  fc = o.fc; res = o.res; filt = o.filt; mode = o.mode; vol = o.vol; clk = o.clk;
  model = o.model; lp = bp = hp = 0; sAcc = 0; sSum = 0;
  updateFilter();
}
