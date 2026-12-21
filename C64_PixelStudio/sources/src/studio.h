// C64 Pixel Studio: the tool (shared state, undo, the six editor modes, files)
#pragma once
#include "app.h"
#include "pixeled.h"
#include "psmodel.h"
#include "ui.h"
#include <cstdint>
#include <string>
#include <vector>

using S = std::string;

enum Mode { M_SPRITES, M_OBJECTS, M_CHARS, M_TILES, M_LEVEL, M_BITMAP, MODE_COUNT };

struct Studio : app::Tool {
  ps::Project p;
  int mode = M_SPRITES;
  struct Sel { int sprite = 0, object = 0, frame = 0, layer = 0, chr = 1, tile = 0, mapTile = 0; } sel;
  int sprSlot[2] = { 1, 0 }, chrSlot[2] = { 1, 0 }, bmLR[2] = { 1, 0 };
  uint8_t rom[4096] = {};
  S romFrom;
  bool romOriginal = false;

  // clipboard of the modes
  bool haveClipSprite = false, haveClipChar = false, haveClipTile = false;
  ps::Sprite clipSprite;
  uint8_t clipChar[8] = {}; int clipCharCol = 0;
  ps::Bytes clipTile;

  // undo
  struct Snap { S label; ps::Project p; };
  std::vector<Snap> undos, redos;
  uint64_t version = 1;          // changes with every change of the project (for the thumbnail caches)
  double saveAt = -1;            // autosave time
  S path;                        // the project file, if saved or opened
  bool fileDirty = false;        // changed since the file was saved or opened
  bool fresh = true;             // an edit field starts a new undo step

  // ---- per mode
  ped::Editor sprEd, chrEd, bmEd;
  bool ghosts = true;
  S sprStatus, chrStatus, tileStatus, mapStatus, bmStatus, objStatus;
  int bmCell = -1;
  int bmClashes = 0;
  // objects
  bool playing = false, onion = false;
  int playFrame = 0, playTicks = 0;
  double playLast = 0;
  struct ObjDrag { bool on = false, moved = false; float x, y; int lx, ly; } objDrag;
  int objScale = 4; ImVec2 objOrigin;
  // characters
  S tryText = "HELLO C64 PIXEL STUDIO!";
  app::Texture charGridTex, textTex, tileEdTex, previewTex, stageTex, bmTex, mapTex;
  // tiles
  int tileW = 2, tileH = 2;
  bool tilePainting = false;
  // level
  ped::ZoomView mapView;
  bool mapGrid = true, mapScreens = true;
  struct MapDrag { bool on = false; ped::Tool tool; int sx, sy, lx, ly, v, button; } mapDrag;
  int mapHX = -1, mapHY = -1;
  int mapW = 64, mapH = 12;
  std::vector<uint32_t> tilePx;  // tiles at 1×, one after the other (tileW*8 × tileH*8 each)
  uint64_t tilePxKey = ~0ull;
  // bitmap
  bool bmGrid = false;
  // thumbnails
  ped::Atlas sprAtlas, frameAtlas, tileAtlas, mapTileAtlas;

  // ---- dialogs
  bool exportOpen = false;
  int pngScale = 2;
  S sprAddr = "2000", chrAddr = "3000";
  // import
  struct Import { bool open = false; int kind = 0; S name, ext; ps::Bytes bytes; ps::SpdResult spd; int what = 0, how = 0; bool load = false; int mapW = 64; } imp;
  // converter
  struct Convert {
    bool open = false; S name;
    std::vector<uint32_t> src; int sw = 0, sh = 0;
    int mode = 0, fit = 0, dither = 0, bg = 0;   // bg 0 = automatic, 1..16 = colour 0..15
    int br = 0, ct = 0, sat = 100;
    bool dirty = true;
    std::vector<uint32_t> fitted;                 // 320×200
    ps::Bitmap result;
  } conv;
  app::Texture convSrcTex, convOutTex;

  // ---- test options
  S argMode, argOpen, argImport;
  bool argExport = false, argPlay = false, argsDone = false;
  int argSelect = -1;
  void applyArgs();

  // ---- main.cpp
  void init() override;
  bool arg(const S& a, const S& v) override;
  void menuFile() override;
  void menus() override;
  void frame() override;
  void status() override;
  void drop(const S& path) override;
  void tick() override;
  void help() override;
  bool canClose() override;
  void shutdown() override;
  void checkpoint(const char* label);
  void changed();
  void undo();
  void redo();
  void clampSel();
  void setMode(int m);
  void keys();
  void loadRom();
  void autosave();
  bool nameField(const char* id, S& v, const char* undoLabel, float width = -1, const char* hint = nullptr);
  void title();

  // ---- modes.cpp
  void sidebarSprites(); void viewSprites();
  void sidebarObjects(); void viewObjects();
  void sidebarChars(); void viewChars();
  void sidebarTiles(); void viewTiles();
  void sidebarLevel(); void viewLevel();
  void sidebarBitmap(); void viewBitmap();
  void spriteListOp(const char* a);
  void spriteOp(const char* o);
  void charOp(const char* o);
  bool charIsMc(int c) const { return p.charMc && p.charCols[c] >= 8; }
  std::vector<S> charSlotNames(int c) const;
  void drawCharGrid(const char* id, float cell, bool chooseOnly);
  void tileImage(ps::Image& img, int ox, int oy, const ps::Bytes& t, int scale) const;
  void buildTilePx();
  void objLayout(ImVec2 size);
  void stopPlay() { playing = false; }
  ps::Image frameImage(const ps::Object& o, const ps::Frame& f, int scale, bool checker) const;
  struct Bounds { int x0, y0, x1, y1; };
  Bounds bounds(const ps::Object& o) const;
  void drawFrame(ps::Image& img, const ps::Frame& f, int ox, int oy, int scale) const;
  void bitmapMode(bool mc);
  void clearBitmap();

  // ---- io.cpp
  void newProject();
  void openProject();
  void saveProject(bool as);
  bool loadProject(const S& text, const S& from);
  void importDialog();
  void importFile(const S& path);
  void importWindow();
  void doImport();
  void exportWindow();
  void openConverter(const S& path);
  void converterWindow();
  void runConvert();
  S fileBase() const;
  void saveBytes(const S& name, const ps::Bytes& data, const char* what, const char* ext);
  void saveText(const S& name, const S& text);
  void savePngImage(const S& name, const ps::Image& img);
  void exportPng(const char* what, int sc);
};

extern Studio* studio;
