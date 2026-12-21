// Magic Desk cartridge image generator. C++ port of crtgen.py v3.0 of the Magic Desk Cartridge Generator,
// (c) 2013-2019 Zarko Zivanov, cartridge hardware (c) Marko Solajic, as included in
// github.com/wagiminator/C64-Collection. Licensed under the GNU General Public License v3 like the original.
//
// Image layout (all in the first 8 KB bank, which appears at $8000):
//   menu program | configuration and menu texts | program table
// followed by the programs, one after the other across the 8 KB banks. Bank switching is done by writing
// the bank to $DE00.
// Difference to crtgen.py: a program that appears in several menus is stored once and all its entries
// point to that copy. crtgen.py stores the first such program a second time without advancing its
// address counter, which shifts every later program against its table entry.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace cart {

using Bytes = std::vector<uint8_t>;
extern const int SIZES[5];     // KB
const int MAX_MENUS = 8, MAX_ITEMS = 10 + 26 * 2, BANK = 0x2000;
extern const char* DEFAULT_HELP;

bool isValidChar(char c);                 // characters the menu can show
std::vector<int> screenCodes(const std::string& text);   // lower case character set

struct Item { int id = -1; std::string name; Bytes prg; int run = 0; };   // prg with load address; run 0 = automatic
struct Menu { std::string title; bool spacing = false; std::vector<Item> items; };
struct Options {
  int sizeKB = 64;
  std::vector<Menu> menus;
  std::string help = DEFAULT_HELP;
  int wave = 1, sound = 0, border = 14, background = 6, character = 14;
  bool single = false;                    // start the first program without a menu
};
struct Placed { int id; std::string name; int bank, address, offset, length, load, run; };
struct Screen { std::string title; int width, height, spacing, x, y; std::vector<std::string> items; };
struct Result {
  Bytes bin;                              // empty if there are errors
  int length = 0, size = 0, free = 0, menuSize = 0;
  std::vector<std::string> errors, warnings;
  std::vector<Placed> layout;
  std::vector<Screen> screens;            // layout of every menu as the menu program draws it
  std::string help;                       // bottom line (40 characters)
};

Result build(const Options& o);
Bytes toCRT(const Bytes& bin, const std::string& name);   // VICE CRT, Magic Desk (type 19)

// The C64 screen of a menu as the menu program draws it: 40 × 25 screen codes (lower case set) and colors
struct ScreenImage { uint8_t code[1000]; uint8_t color[1000]; int border, paper; };
ScreenImage render(const Screen* s, const std::string& help, int first = 0);

}  // namespace cart
