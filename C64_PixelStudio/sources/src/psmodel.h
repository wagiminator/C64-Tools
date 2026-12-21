// C64 Pixel Studio: the project (sprites, objects, character set, tiles, level, bitmap), C64 pixel formats,
// file formats and the picture converter. Port of model.js, gfx.js, formats.js and convert.js.
#pragma once
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace ps {

using Bytes = std::vector<uint8_t>;
struct Error : std::runtime_error { using std::runtime_error::runtime_error; };

// ---------------------------------------------------------------- colours
extern const uint32_t PALETTE[16];     // 0xRRGGBB (Colodore, like the C64 Emulator)
extern const char* NAMES[16];
inline uint32_t rgba(int c) { uint32_t v = PALETTE[c & 15]; return 0xFF000000u | ((v & 0xFF) << 16) | (v & 0xFF00) | ((v >> 16) & 0xFF); }

// ---------------------------------------------------------------- project
struct Sprite { std::string name; uint8_t data[64] = {}; int col = 1; bool mc = false, xe = false, ye = false; };
struct Layer { int s = 0, x = 0, y = 0; };
struct Frame { std::vector<Layer> layers; };
struct Object { std::string name; int speed = 8; std::vector<Frame> frames; };
struct Colors { int bg = 6, border = 14, sprMc1 = 11, sprMc2 = 1, chrMc1 = 11, chrMc2 = 12; };
struct Bitmap { bool mc = true; int bg = 0, border = 0; uint8_t bitmap[8000] = {}; uint8_t screen[1000] = {}; uint8_t color[1000] = {}; };
struct Map { int w = 64, h = 12; std::vector<uint16_t> cells; };
struct Project {
  std::string name = "untitled";
  Colors colors;
  std::vector<Sprite> sprites;
  std::vector<Object> objects;
  bool charMc = false;
  uint8_t chars[2048] = {};
  uint8_t charCols[256] = {};
  int tileW = 2, tileH = 2;
  std::vector<Bytes> tiles;
  Map map;
  Bitmap bitmap;
};

void setCharRom(const uint8_t* rom4096);     // the character ROM for new projects and "Start from"
const uint8_t* charRom();
Sprite newSprite(const std::string& name = "");
Bitmap newBitmap(bool mc);
Project newProject();
std::string toJSON(const Project& p);         // the project file of the web version
Project fromJSON(const std::string& text);    // throws Error
void resizeTiles(Project& p, int w, int h);
void resizeMap(Project& p, int w, int h);

// ---------------------------------------------------------------- pixels
int getPx(const uint8_t* buf, int bpr, int x, int y, bool mc);
void setPx(uint8_t* buf, int bpr, int x, int y, bool mc, int v);
// colour of every slot (-1 transparent)
std::vector<int> spriteSlots(const Sprite& s, const Colors& c);
struct CharSlots { bool mc; std::vector<int> slots; };
CharSlots charSlots(int col, const Colors& c, bool mcMode);

struct Image {
  int w = 0, h = 0; std::vector<uint32_t> px;   // RGBA (R in the low byte); 0 = transparent
  Image() {}
  Image(int w_, int h_, uint32_t fill = 0) : w(w_), h(h_), px((size_t)w_ * h_, fill) {}
  void put(int x, int y, int c, int sx, int sy);
};
void checker(Image& img);
void drawSprite(Image& img, int ox, int oy, const Sprite& s, const Colors& c, int sx, int sy, int bg = -1);
void drawChar(Image& img, int ox, int oy, const uint8_t* chars, int code, int col, const Colors& c, bool mcMode, int scale);

int bmWidth(const Bitmap& b);
int bmCell(const Bitmap& b, int x, int y);
int bmBits(const Bitmap& b, int x, int y);
int bmSlotColour(const Bitmap& b, int cell, int slot);
int bmGet(const Bitmap& b, int x, int y);
void bmSetBits(Bitmap& b, int x, int y, int v);
void bmSetSlot(Bitmap& b, int cell, int slot, int c);
bool bmPaint(Bitmap& b, int x, int y, int c);   // true: colour clash
void drawBitmap(Image& img, const Bitmap& b, int sx, int sy);

// ---------------------------------------------------------------- operations
void spriteOp(Sprite& s, const std::string& op);
void charOp(uint8_t* chars, int c, const std::string& op, bool mc);
int screenCode(char32_t ch);

// ---------------------------------------------------------------- formats
Bytes withLoad(int addr, const Bytes& data);
Bytes spriteBytes(const Sprite& s);
Bytes spritesRaw(const std::vector<Sprite>& list);
std::vector<Sprite> spritesFromRaw(const uint8_t* b, size_t n);
Bytes spdWrite(const Project& p);
struct SpdResult { std::vector<Sprite> sprites; std::vector<Object> objects; int bg, mc1, mc2; };
SpdResult spdRead(const Bytes& b);
Bytes tilesRaw(const Project& p);
Bytes mapRaw(const Project& p);
struct Expanded { int w, h; Bytes chars, cols; };
Expanded mapExpanded(const Project& p);
Bytes koalaWrite(const Bitmap& b);
Bytes artStudioWrite(const Bitmap& b);
Bitmap bitmapRead(const Bytes& b, const std::string& name);
std::string asmBytes(const std::string& label, const Bytes& bytes, int perLine, const std::string& comment);
std::string asmSprites(const Project& p);
std::string asmObjects(const Project& p);

// ---------------------------------------------------------------- picture converter
struct ConvertOptions { bool mc = true; int dither = 0; int bg = -1; double brightness = 0, contrast = 0, saturation = 100; };   // dither 0 none, 1 Bayer, 2 Floyd-Steinberg; bg -1 automatic
Bitmap convert(const std::vector<uint32_t>& rgba, const ConvertOptions& o);     // 160x200 (mc) or 320x200 pixels
// scales a picture into w x h: 0 fill and crop, 1 whole picture, 2 stretch (black around it)
std::vector<uint32_t> fitPicture(const std::vector<uint32_t>& src, int sw, int sh, int w, int h, int fit);
std::vector<uint32_t> resample(const std::vector<uint32_t>& src, int sw, int sh, int w, int h);

}  // namespace ps
