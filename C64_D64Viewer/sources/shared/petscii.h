// C64 text on screen: the character ROM as a texture, PETSCII to screen codes, and drawing of C64-style
// text lines (directory listings, the KERNAL look) with ImGui.
#pragma once
#include "app.h"
#include <cstdint>
#include <string>
#include <vector>

namespace petscii {

int toScreen(int p);                                   // PETSCII -> screen code (reverse not included)
std::vector<int> fromAscii(const std::string& s);      // plain text -> PETSCII (upper case letters)
std::string toText(const std::vector<uint8_t>& b, bool stopAtPad = true);   // readable text (directory names)

struct Font {
  app::Texture tex;          // 2 sets × 256 characters, 16 × 32 cells of 8 × 8 pixels
  bool ok = false;
  bool load();               // from data/roms/open-chargen.bin
  // sharp pixels for glyph() calls between begin() and end() (screen() and text() do this themselves)
  static void begin(ImDrawList* dl);
  static void end(ImDrawList* dl);
  // one character (screen code 0..255, set 0 = upper case/graphics, 1 = lower case); size = pixel height
  void glyph(ImDrawList* dl, ImVec2 p, int code, float size, ImU32 col, int set = 0) const;
  // a line of screen codes; returns the width
  float screen(ImDrawList* dl, ImVec2 p, const std::vector<int>& codes, float size, ImU32 col, int set = 0) const;
  // a line of PETSCII bytes
  float text(ImDrawList* dl, ImVec2 p, const std::vector<int>& pet, float size, ImU32 col, int set = 0, bool reverse = false) const;
};

const Font& font();          // shared instance, loaded on first use

}  // namespace petscii
