// C64 Pixel Studio: the pixel editor widget (pen, line, rectangles, ellipse, fill, pick; left and right
// mouse button), a zoomable view, thumbnail lists, colour swatches and the drawing tool buttons.
#pragma once
#include "app.h"
#include "psmodel.h"
#include <functional>
#include <string>
#include <vector>
#include <utility>

namespace ped {

enum Tool { Pen, Line, Rect, FRect, Oval, Fill, Pick, TOOL_COUNT };
extern Tool tool;                       // shared by all editors
extern const char* TOOL_NAMES[TOOL_COUNT];
extern const char TOOL_KEYS[TOOL_COUNT];

void line(int x0, int y0, int x1, int y1, const std::function<void(int, int)>& f);
std::vector<std::pair<int, int>> shape(Tool t, int ax, int ay, int bx, int by);

// nearest-neighbour drawing of textures for a batch of AddImage calls
void nearestOn(ImDrawList* dl);
void nearestOff(ImDrawList* dl);

// integer zoom and pan of content of cw × ch pixels; middle button drags, wheel zooms
struct ZoomView {
  int zoom = 0;                // 0: not laid out yet
  float ox = 0, oy = 0;        // screen position of the content's top left, relative to origin
  ImVec2 origin, size;
  int maxZoom = 16;
  bool zoomable = true;        // false: always the largest scale that fits
  void fit(float cw, float ch, float margin);
  // call with the area; returns the scale in use
  void layout(ImVec2 pos, ImVec2 sz, float cw, float ch, float margin = 12);
  void wheel(float steps, ImVec2 at);
  ImVec2 toScreen(float x, float y) const { return ImVec2(origin.x + ox + x * zoom, origin.y + oy + y * zoom); }
};

struct Ops {
  int w = 8, h = 8, aspect = 1;                       // cells; display pixels per cell horizontally
  std::function<int(int, int)> get;
  std::function<void(int, int, int)> set;
  std::function<uint32_t(int)> rgba;                 // 0: transparent (checkerboard)
  std::function<int(int)> paint;                     // value for button 0 (left) and 1 (right), -1: nothing
  std::function<void(const char*)> begin;
  std::function<void()> end;
  std::function<void(int, int)> pick;                 // value, button
  std::function<void(int, int)> hover;                // cell, -1 when outside
  std::function<void(uint32_t* px, int W, int H)> overlay;   // into the picture (display pixels), after the cells
  std::function<void(ImDrawList*, ImVec2 a, float scale)> overlayScreen;   // on the screen, after the grid
  int majorX = 0, majorY = 0;                         // major grid in cells
  bool minor = true;
  uint32_t frame = 0;                                 // border around the picture (bitmap border colour), 0 none
  float frameCells = 0;                               // width of that border in display pixels
};

struct Editor {
  ZoomView view;
  app::Texture tex;
  std::vector<uint32_t> img;
  struct Drag { Tool tool; int sx, sy, lx, ly, v; } drag{};
  bool dragging = false;
  int dragButton = 0;
  int hx = -1, hy = -1;
  void draw(const char* id, ImVec2 size, Ops& o);
  void cancel() { dragging = false; }
};

// thumbnails of a list in a texture atlas, rebuilt when the key changes
struct Atlas {
  app::Texture tex;
  int cw = 0, ch = 0, cols = 1, n = 0;
  uint64_t key = ~0ull;
  void build(int n, int cw, int ch, uint64_t key, const std::function<void(ps::Image&, int i, int ox, int oy)>& draw);
  void draw(ImDrawList* dl, int i, ImVec2 a, ImVec2 b) const;   // call between nearestOn/Off
};

// a wrapped grid of thumbnails with a caption; returns the clicked item or -1. Fills the given height.
int thumbs(const char* id, const Atlas& at, int sel, ImVec2 thumb, const std::function<std::string(int)>& caption, float height,
           int* rightClicked = nullptr);

// 16 colour swatches in two rows; marks the left and right colour; returns the colour clicked (button in *button)
int palette(const char* id, int left, int right, int* button, float width = 0);
// a list of colour slots (chip, name, colour), left click: L, right click: R
bool slots(const char* id, const std::vector<std::string>& names, const std::vector<int>& cols, int& L, int& R);
// a combo of the 16 colours with swatches
bool colourCombo(const char* label, int& v, float width = 0);
// a tool button row; only: the tools to show
void toolButtons(const std::vector<Tool>& only);
// a big chip with a caption (left/right colour of the bitmap)
void chip(ImDrawList* dl, ImVec2 a, ImVec2 b, int c);
ImU32 col32(int c);

}  // namespace ped
