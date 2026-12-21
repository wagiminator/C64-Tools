#include "petscii.h"
#include "romfind.h"
#include <cstring>
#include <cstdio>

namespace petscii {

int toScreen(int p) {
  p &= 0xFF;
  if (p < 0x20) return p + 0x80;            // control codes show reversed
  if (p < 0x40) return p;
  if (p < 0x60) return p - 0x40;
  if (p < 0x80) return p - 0x20;
  if (p < 0xA0) return p + 0x40;
  if (p < 0xC0) return p - 0x40;
  if (p < 0xFF) return p - 0x80;
  return 0x5E;
}

std::vector<int> fromAscii(const std::string& s) {
  std::vector<int> o;
  for (unsigned char c : s) {
    if (c >= 'a' && c <= 'z') o.push_back(c - 0x20);
    else if (c >= 0x20 && c < 0x60) o.push_back(c);
    else if (c == '\n') o.push_back(13);
    else if (c >= 0x80) continue;
    else o.push_back(0x20);
  }
  return o;
}

std::string toText(const std::vector<uint8_t>& bytes, bool stopAtPad) {
  std::string s;
  for (uint8_t b : bytes) {
    if (b == 0xA0 && stopAtPad) break;
    if (b >= 0x20 && b <= 0x5F) {
      if (b == 0x5C) s += "\xC2\xA3";
      else if (b == 0x5E) s += "\xE2\x86\x91";
      else if (b == 0x5F) s += "\xE2\x86\x90";
      else s += (char)b;
    } else if (b >= 0xC1 && b <= 0xDA) s += (char)(b - 0x80);
    else if (b >= 0x61 && b <= 0x7A) s += (char)(b - 0x20);
    else if (b == 0xA0) s += ' ';
    else s += "\xE2\x96\x92";
  }
  return s;
}

bool Font::load() {
  // the original character ROM if there is one, otherwise the Open ROMs one that comes with the program
  uint8_t rom[4096] = {};
  std::vector<uint8_t> orig; std::string from;
  if (roms::locate("chargen", orig, from)) memcpy(rom, orig.data(), sizeof rom);
  else {
    FILE* f = fopen(app::dataPath("roms/open-chargen.bin").c_str(), "rb");
    if (!f) return false;
    size_t n = fread(rom, 1, sizeof rom, f);
    fclose(f);
    if (n != sizeof rom) return false;
  }
  // 128 × 256 pixels: set 0 in rows 0..15, set 1 in rows 16..31 (16 characters per row)
  std::vector<uint32_t> px(128 * 256, 0);
  for (int set = 0; set < 2; set++)
    for (int c = 0; c < 256; c++) {
      int base = set * 2048 + (c & 0x7F) * 8;
      bool rev = c & 0x80;
      int cx = (c & 15) * 8, cy = (set * 16 + (c >> 4)) * 8;
      for (int y = 0; y < 8; y++) {
        int row = rom[base + y];
        if (rev) row ^= 0xFF;
        for (int x = 0; x < 8; x++) px[(cy + y) * 128 + cx + x] = (row >> (7 - x)) & 1 ? 0xFFFFFFFFu : 0;
      }
    }
  tex.update(px.data(), 128, 256, 128 * 4, false, true);
  ok = true;
  return true;
}

void Font::glyph(ImDrawList* dl, ImVec2 p, int code, float size, ImU32 col, int set) const {
  if (!ok) return;
  code &= 0xFF;
  float u0 = (code & 15) / 16.0f, v0 = (set * 16 + (code >> 4)) / 32.0f;
  ImGuiPlatformIO& pio = ImGui::GetPlatformIO();
  (void)pio;
  dl->AddImage(tex.ref(), p, ImVec2(p.x + size, p.y + size), ImVec2(u0, v0), ImVec2(u0 + 1 / 16.0f, v0 + 1 / 32.0f), col);
}

void Font::begin(ImDrawList* dl) {
  ImGuiPlatformIO& pio = ImGui::GetPlatformIO();
  if (pio.DrawCallback_SetSamplerNearest) dl->AddCallback(pio.DrawCallback_SetSamplerNearest, nullptr);
}
void Font::end(ImDrawList* dl) {
  ImGuiPlatformIO& pio = ImGui::GetPlatformIO();
  if (pio.DrawCallback_SetSamplerLinear) dl->AddCallback(pio.DrawCallback_SetSamplerLinear, nullptr);
}

float Font::screen(ImDrawList* dl, ImVec2 p, const std::vector<int>& codes, float size, ImU32 col, int set) const {
  if (!ok) return 0;
  ImGuiPlatformIO& pio = ImGui::GetPlatformIO();
  if (pio.DrawCallback_SetSamplerNearest) dl->AddCallback(pio.DrawCallback_SetSamplerNearest, nullptr);
  float x = p.x;
  for (int c : codes) { glyph(dl, ImVec2(x, p.y), c, size, col, set); x += size; }
  if (pio.DrawCallback_SetSamplerLinear) dl->AddCallback(pio.DrawCallback_SetSamplerLinear, nullptr);
  return x - p.x;
}

float Font::text(ImDrawList* dl, ImVec2 p, const std::vector<int>& pet, float size, ImU32 col, int set, bool reverse) const {
  std::vector<int> codes;
  for (int c : pet) codes.push_back(toScreen(c) ^ (reverse ? 0x80 : 0));
  return screen(dl, p, codes, size, col, set);
}

const Font& font() {
  static Font f;
  static bool tried = false;
  if (!tried) { tried = true; f.load(); }
  return f;
}

}  // namespace petscii
