// MOS 6581/8580 SID sound chip: three oscillators (24-bit accumulators, triangle/saw/pulse/noise,
// ring modulation, hard sync), ADSR envelopes with the real rate and exponential tables, and a
// state-variable filter. Clocked lazily: clockTo(cycle) runs it in small steps up to the given CPU
// cycle and box-filters the result to the output rate. Also delivers every single voice (for the
// oscilloscopes of the SID Player) and can mute voices.
#pragma once
#include <cstdint>
#include <vector>

struct SID6581 {
  struct Voice {
    int64_t acc = 0, raw = 0; int freq = 0, pw = 0, ctrl = 0, ad = 0, sr = 0;
    int lfsr = 0x7FFFF8;
    int env = 0, state = 2, rateCnt = 0, expCnt = 0;
    bool rose = false; int wave = 0;
  };
  double clockHz, sampleRate = 44100, cps = 0, fs = 0;
  int model = 6581;
  Voice v[3];
  uint8_t regs[32];
  int fc = 0, res = 0, filt = 0, mode = 0, vol = 0;
  double lp = 0, bp = 0, hp = 0, w0 = 0, damp = 1;
  int64_t clk = 0; int stepAcc = 0;
  double sAcc = 0, sSum = 0;
  std::vector<float> out, vout[3];       // samples generated so far (mix, single voices)
  double vs[3] = { 0, 0, 0 }, vSum[3] = { 0, 0, 0 };
  int mute = 0;                          // bit mask of muted voices
  double dcX = 0, dcY = 0;
  int lastWrite = 0;
  bool keepVoices = false;               // fill vout (SID Player)

  SID6581(double clock, double rate);
  void setSampleRate(double rate);
  void reset();
  void setModel(int m) { model = m; updateFilter(); }
  void write(int r, int val);
  int read(int r);
  void clockTo(int64_t t);
  // takes the samples generated so far
  void takeSamples(std::vector<float>& mix, std::vector<float>* voices = nullptr);

  struct State { uint8_t regs[32]; Voice voices[3]; int fc, res, filt, mode, vol; int64_t clk; int model; };
  void saveState(State& o) const;
  void loadState(const State& o);

 private:
  void updateFilter();
  void stepEnv(Voice& vc, int n);
  double step(int n);
  void emit(double x, double a, double b, double c);
};
