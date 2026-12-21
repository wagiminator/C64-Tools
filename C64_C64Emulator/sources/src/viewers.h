// C64 Emulator: sprite viewer and character set viewer (ports of sprites.js and charset.js).
#pragma once
#include "app.h"
#include "c64.h"
#include <map>
#include <string>
#include <vector>

struct Sprite {
  int n = -1, addr = 0, line = 0, x = 0, y = 0, col = 1, mc = 0, mc0 = 0, mc1 = 0, xe = 0, ye = 0, behind = 0;
  uint8_t data[64] = {};
  int seen = 0, slot = -1; bool rom = false;
  std::string key;
};

struct SpriteView {
  C64* c64 = nullptr;
  bool open = false;
  SpriteView();
  void attach(C64* m);
  void setOpen(bool on);
  void draw(float w, float h);

 private:
  int tab = 0;                       // 0 on screen, 1 collected, 2 memory
  bool frozen = false, collecting = true;
  std::vector<Sprite> shown, collected;
  std::map<std::string, size_t> collectedKeys;
  bool hasSel = false; Sprite sel;
  int memBank = -1, memMc = 0, memCol = 1, memMc0 = 11, memMc1 = 12, memSel = -1;
  int bg = 0; bool grid = true; int scale = 4;   // bg: 0 checker, 1 black, 2 screen colour
  double lastPoll = 0;
  std::string msg; double msgUntil = 0;
  app::Texture atlas, memTex, bigTex;
  std::string atlasSig;
  void persist();
  void trace(bool on);
  void onFrame(const std::vector<VIC6569::SpriteTrace>& list);
  int bankNow() const;
  Sprite slot(int n) const;
  std::vector<Sprite>& list() { return tab == 0 ? shown : collected; }
  std::vector<Sprite> allForDownload();
  void tools(float w);
  void gallery(float w, float h);
  void memory(float w, float h);
  void detail(float w);
  void png(const std::vector<Sprite>& l, int sc, const std::string& name);
  void bin(const std::vector<Sprite>& l, const std::string& name);
  void say(const std::string& t);
};

struct CharView {
  C64* c64 = nullptr;
  bool open = false;
  CharView();
  void attach(C64* m);
  void setOpen(bool on);
  void draw(float w, float h);

 private:
  struct Colours { int mc = 0, col = 14, bg = 6, mc1 = 1, mc2 = 2; bool transparent = false; };
  struct Set {
    int addr = 0; bool rom = false; int romOff = 0; Colours o;
    std::vector<int> perChar, used; bool hasUse = false;
    int r0 = 0, r1 = 0; bool ecm = false, bmm = false; VIC6569::CharTrace seg{};
  };
  int tab = 0, segIdx = 0, sel = -1;
  bool frozen = false, marks = true, grid = true, transparent = false;
  int scale = 2;
  int memBank = 0, memBase = 2, memMc = 0, memCol = 14, memBg = 6, memMc1 = 1, memMc2 = 2;
  std::vector<VIC6569::CharTrace> segs;
  double lastPoll = 0;
  std::string msg; double msgUntil = 0;
  app::Texture gridTex, bigTex;
  bool gridFocus = false;
  void persist();
  bool current(Set& cs) const;
  void glyph(const Set& cs, int code, uint8_t out[8]) const;
  Colours coloursFor(const Set& cs, int code, bool transp) const;
  void png(const Set& cs, const std::vector<int>& codes, int perRow, int sc, const std::string& name);
  std::string asmOf(const Set& cs, const std::vector<int>& codes) const;
  std::string baseName(const Set& cs) const;
  void say(const std::string& t);
};

// shared helpers
void saveBytes(const std::string& name, const std::vector<uint8_t>& data, const char* what, const char* ext);
void saveText(const std::string& name, const std::string& text, const char* what, const char* ext);
uint32_t vicRgba(int c);   // RGBA (R in the low byte)
