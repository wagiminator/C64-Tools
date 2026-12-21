#include "cartgen.h"
#include "menucode.h"
#include <algorithm>
#include <cstring>
#include <map>
#include <cstdio>
#include <utility>

namespace cart {

const int SIZES[5] = { 64, 128, 256, 512, 1024 };
const char* DEFAULT_HELP = "(Shift)CRSR: Scroll, Fn/Ret: Menu select";

// C64 screen codes of the lower case character set (index = code); '|' marks codes without a key
static const char* SCR = "@abcdefghijklmnopqrstuvwxyz[|]|| !\"#$%&'()*+,-./0123456789:;<=>?|ABCDEFGHIJKLMNOPQRSTUVWXYZ";

static int scrCode(char c) {
  if (c == '|') return -1;
  const char* p = strchr(SCR, c);
  return p && c ? (int)(p - SCR) : -1;
}
bool isValidChar(char c) { return scrCode(c) >= 0; }
std::vector<int> screenCodes(const std::string& t) {
  std::vector<int> v;
  for (char c : t) { int s = scrCode(c); v.push_back(s < 0 ? 0x20 : s); }
  return v;
}

static std::string centerText(const std::string& t) {
  int pos = (40 - (int)t.size()) / 2;
  if ((int)t.size() > 40) pos = (40 - (int)t.size() - 1) / 2;    // Math.floor of a negative number
  std::string s(std::max(0, pos), ' ');
  s += t;
  int rest = 40 - pos - (int)t.size();
  if (rest > 0) s += std::string(rest, ' ');
  return s;
}
static std::string thousands(long v) {
  std::string s = std::to_string(v < 0 ? -v : v), o;
  int n = 0;
  for (int i = (int)s.size() - 1; i >= 0; i--) { o.insert(o.begin(), s[i]); if (++n % 3 == 0 && i > 0) o.insert(o.begin(), ','); }
  return v < 0 ? "-" + o : o;
}
static const std::string LQ = "\xE2\x80\x9C", RQ = "\xE2\x80\x9D";

struct Prg { int load; const uint8_t* data; int len; };
static Prg parsePrg(const Bytes& b) {
  if (b.size() < 3) return { 0, nullptr, 0 };
  return { b[0] | (b[1] << 8), b.data() + 2, (int)b.size() - 2 };
}

struct MItem { std::string name; int id; Prg prg; bool has; int load, run, len; };
struct MMenu { std::string title; std::vector<MItem> items; int spacing, width, height, offset, itemsOffset; };

// Programs the copy routine cannot start safely
static void checkProgram(const MItem& it, std::vector<std::string>& warnings, std::vector<std::string>& errors) {
  int from = it.load, to = it.load + it.len;
  if (to > 0x10000) errors.push_back(LQ + it.name + RQ + " ends beyond $FFFF and cannot be loaded. Check that it is a real PRG file.");
  else if (from < 0x0400 && to > 0x0340) warnings.push_back(LQ + it.name + RQ + " loads over $0340-$03FF, where the cartridge copies programs from. It will probably not start.");
  else if (from < 0xE000 && to > 0xD000) warnings.push_back(LQ + it.name + RQ + " loads into $D000-$DFFF (I/O area). It will probably not start.");
}

Result build(const Options& o) {
  Result r;
  int size = (o.sizeKB ? o.sizeKB : 64) * 1024;
  const unsigned char* mc = o.single ? MENU_SINGLE : MENU_MULTI;
  size_t mcLen = o.single ? sizeof MENU_SINGLE : sizeof MENU_MULTI;
  Bytes menuCode(mc + 2, mc + mcLen);

  std::vector<const Menu*> menus;
  int nonEmpty = 0;
  for (auto& m : o.menus) if (!m.items.empty()) { nonEmpty++; if ((int)menus.size() < MAX_MENUS) menus.push_back(&m); }
  if (menus.empty()) r.errors.push_back("Add at least one program.");
  if (nonEmpty > MAX_MENUS) r.errors.push_back("At most " + std::to_string(MAX_MENUS) + " menus are possible.");

  // per menu: items with the "Basic" entry at the end, size and position
  int namesLen = 0;
  std::vector<MMenu> list;
  for (size_t mi = 0; mi < menus.size(); mi++) {
    const Menu& m = *menus[mi];
    if ((int)m.items.size() > MAX_ITEMS)
      r.errors.push_back("Menu " + std::to_string(mi + 1) + " has " + std::to_string(m.items.size()) + " programs; " + std::to_string(MAX_ITEMS) + " is the maximum.");
    MMenu mm;
    std::string title = m.title.substr(0, std::min<size_t>(40, m.title.size()));
    for (auto& it : m.items) {
      Prg p = parsePrg(it.prg);
      MItem x{ it.name.substr(0, std::min<size_t>(31, it.name.size())), it.id, p, true, p.load, it.run ? it.run : p.load, p.len };
      mm.items.push_back(x);
    }
    mm.items.push_back({ "Basic", -1, { 0, nullptr, 0 }, false, 0, 0xFCE2, 0 });
    mm.spacing = m.spacing ? 1 : 0;
    int w = 0;
    for (auto& x : mm.items) w = std::max(w, (int)x.name.size() + 3);
    mm.width = std::min(w, 34);
    mm.height = std::min(mm.spacing ? 10 : 20, (int)mm.items.size());
    int x = (40 - mm.width - 3 - 3) / 2 + 1;
    int y = (25 - mm.height - mm.spacing * (mm.height - 1) - 3);
    y = y >= 0 ? y / 2 : (y - 1) / 2;
    mm.title = centerText(title);
    mm.offset = x + 40 * y;
    mm.itemsOffset = namesLen;
    for (auto& it : mm.items) namesLen += (int)it.name.size() + 1;
    list.push_back(std::move(mm));
  }

  // sizes and addresses
  int menusNo = (int)list.size();
  int namesOffset = 2 + 5 + 8 * (1 + 2 + 1 + 1 + 1 + 2 + 2) + 40;
  int itemsTextOffset = namesOffset + menusNo * 40;
  int dataSize = itemsTextOffset + namesLen;
  int tableSize = 0;
  for (auto& m : list) tableSize += 9 * (int)m.items.size();
  int prgLen = (int)menuCode.size();
  r.menuSize = prgLen + dataSize + tableSize;      // must fit in the first bank
  if (r.menuSize > BANK)
    r.errors.push_back("The menu needs " + thousands(r.menuSize) + " bytes, but only 8,192 fit into the first 8 KB bank. Shorten the program names or use fewer programs.");
  int tableAddr = prgLen + dataSize + 0x8000;
  int namesAddr = prgLen + namesOffset + 0x8000;
  int itemsAddr = namesAddr + menusNo * 40;

  // program table and data placement
  Bytes table;
  std::map<int, std::vector<uint8_t>> stored;      // program id -> table entry
  std::vector<const MItem*> blobs;
  int bank = 0, address = r.menuSize + 0x8000, offset = r.menuSize;
  for (auto& m : list)
    for (auto& it : m.items) {
      if (it.has && it.id >= 0 && stored.count(it.id)) { auto& e = stored[it.id]; table.insert(table.end(), e.begin(), e.end()); continue; }
      int run = it.run == 0x0801 ? 0 : it.run;     // 0 = start with RUN
      std::vector<uint8_t> e = { (uint8_t)bank, (uint8_t)(address & 0xFF), (uint8_t)((address >> 8) & 0xFF), (uint8_t)(it.len & 0xFF), (uint8_t)((it.len >> 8) & 0xFF),
                                 (uint8_t)(it.load & 0xFF), (uint8_t)((it.load >> 8) & 0xFF), (uint8_t)(run & 0xFF), (uint8_t)((run >> 8) & 0xFF) };
      table.insert(table.end(), e.begin(), e.end());
      if (it.has) {
        if (it.id >= 0) stored[it.id] = e;
        blobs.push_back(&it);
        r.layout.push_back({ it.id, it.name, bank, address, offset, it.len, it.load, it.run });
        checkProgram(it, r.warnings, r.errors);
      }
      address += it.len;
      offset += it.len;
      while (address > 0x9FFF) { address -= BANK; bank++; }
    }

  // assemble
  Bytes out = menuCode;
  auto byte = [&](int v) { out.push_back((uint8_t)(v & 0xFF)); };
  auto word = [&](int v) { out.push_back((uint8_t)(v & 0xFF)); out.push_back((uint8_t)((v >> 8) & 0xFF)); };
  auto text = [&](const std::string& t, bool zero) { for (int c : screenCodes(t)) out.push_back((uint8_t)c); if (zero) out.push_back(0); };
  word(tableAddr);
  byte(o.border); byte(o.background); byte(o.character);
  byte(o.wave); byte(o.sound);
  for (int i = 0; i < 8; i++) byte(i < menusNo ? (int)list[i].items.size() : 0);
  for (int i = 0; i < 8; i++) word(i < menusNo ? list[i].offset : 0);
  for (int i = 0; i < 8; i++) byte(i < menusNo ? list[i].width : 0);
  for (int i = 0; i < 8; i++) byte(i < menusNo ? list[i].height : 0);
  for (int i = 0; i < 8; i++) byte(i < menusNo ? list[i].spacing : 0);
  for (int i = 0; i < 8; i++) word(i < menusNo ? namesAddr + 40 * i : 0);
  for (int i = 0; i < 8; i++) word(i < menusNo ? itemsAddr + list[i].itemsOffset : 0);
  std::string help = o.help.substr(0, std::min<size_t>(40, o.help.size()));
  text(centerText(help), false);
  for (auto& m : list) text(m.title, false);
  for (auto& m : list) for (auto& it : m.items) text(it.name, true);
  out.insert(out.end(), table.begin(), table.end());
  for (auto* b : blobs) out.insert(out.end(), b->prg.data, b->prg.data + b->len);

  r.length = (int)out.size();
  r.size = size;
  r.free = size - r.length;
  if (r.length > size)
    r.errors.push_back("The programs need " + thousands(r.length) + " bytes, " + thousands(r.length - size) + " more than the " + std::to_string(o.sizeKB) + " KB EPROM holds.");
  if (r.errors.empty()) {
    r.bin.assign(size, 0xFF);
    std::copy(out.begin(), out.end(), r.bin.begin());
  }
  for (auto& m : list) {
    Screen s{ m.title, m.width, m.height, m.spacing, m.offset % 40, m.offset / 40, {} };
    for (auto& it : m.items) s.items.push_back(it.name);
    r.screens.push_back(std::move(s));
  }
  r.help = centerText(help);
  return r;
}

Bytes toCRT(const Bytes& bin, const std::string& name) {
  int banks = (int)bin.size() / BANK;
  Bytes out(0x40 + (size_t)banks * (0x10 + BANK), 0);
  memcpy(out.data(), "C64 CARTRIDGE   ", 16);
  out[0x13] = 0x40;                       // header length
  out[0x14] = 1; out[0x15] = 0;           // version 1.0
  out[0x16] = 0; out[0x17] = 19;          // hardware type: Magic Desk
  out[0x18] = 0;                          // EXROM line
  out[0x19] = 1;                          // GAME line
  std::string n;
  for (char c : (name.empty() ? std::string("MAGIC DESK") : name)) {
    if (c < 0x20 || c > 0x7E) continue;
    n += (char)toupper((unsigned char)c);
    if (n.size() == 32) break;
  }
  memcpy(out.data() + 0x20, n.data(), n.size());
  for (int b = 0; b < banks; b++) {
    size_t p = 0x40 + (size_t)b * (0x10 + BANK);
    memcpy(out.data() + p, "CHIP", 4);
    out[p + 6] = (BANK + 0x10) >> 8; out[p + 7] = (BANK + 0x10) & 0xFF;
    out[p + 9] = 0;                                        // ROM
    out[p + 10] = (uint8_t)(b >> 8); out[p + 11] = (uint8_t)(b & 0xFF);
    out[p + 12] = 0x80; out[p + 13] = 0x00;                // load address $8000
    out[p + 14] = BANK >> 8; out[p + 15] = BANK & 0xFF;    // size
    memcpy(out.data() + p + 0x10, bin.data() + (size_t)b * BANK, BANK);
  }
  return out;
}

// ---------------------------------------------------------------- the menu screen (menu.asm)
ScreenImage render(const Screen* s, const std::string& help, int first) {
  ScreenImage im;
  im.border = 6; im.paper = 0;
  memset(im.code, 0xA0, sizeof im.code);           // clear_screen: reversed spaces in blue
  memset(im.color, 6, sizeof im.color);
  if (!s) return im;
  auto put = [&](int pos, int code, int col) { if (pos >= 0 && pos < 1000) { im.code[pos] = (uint8_t)code; if (col >= 0) im.color[pos] = (uint8_t)col; } };
  auto t = screenCodes(s->title), h = screenCodes(help);
  for (int i = 0; i < 40; i++) {
    put(i, (i < (int)t.size() ? t[i] : 0x20) | 0x80, -1);
    put(24 * 40 + i, (i < (int)h.size() ? h[i] : 0x20) | 0x80, -1);
  }
  // draw_menu_border: first, middle, bottom and last line
  static const int CHR[16] = { 0xEC, 0xE2, 0xFB, 0xA0, 0x61, 0x20, 0xE1, 0xE6, 0xFC, 0x62, 0xFE, 0xE6, 0xA0, 0xE6, 0xE6, 0xE6 };
  static const int COL[16] = { 10, 10, 10, 6, 10, 5, 10, 2, 10, 10, 10, 2, 6, 2, 2, 2 };
  int pos = s->x + 40 * s->y;
  auto line = [&](int x) {
    put(pos, CHR[x], COL[x]);
    for (int i = 1; i <= s->width; i++) put(pos + i, CHR[x + 1], COL[x + 1]);
    put(pos + s->width + 1, CHR[x + 2], COL[x + 2]);
    put(pos + s->width + 2, CHR[x + 3], COL[x + 3]);
  };
  line(0); pos += 40;
  int count = s->spacing ? s->height * 2 - 1 : s->height;
  for (int c = count; c > 0; c--) {
    line(4);
    if (!s->spacing || (c & 1)) { put(pos + 1, 0xF5, 12); put(pos + 2, 0xB1, 15); put(pos + 3, 0xF6, 12); }
    pos += 40;
  }
  line(8); pos += 40;
  line(12);
  // draw_menu_items: names from x+4, keys at x+2
  static const char* KEYS = "1234567890abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ";
  int iwidth = s->width - 3, n = (int)s->items.size();
  int base = s->x + 40 * s->y;
  for (int l = 0; l < s->height && first + l < n; l++) {
    int idx = first + l;
    int row = base + 40 * (1 + l * (s->spacing ? 2 : 1));
    auto codes = screenCodes(s->items[idx]);
    for (int i = 0; i < iwidth; i++) put(row + 4 + i, i < (int)codes.size() ? codes[i] : 0x20, -1);
    int k;
    if (idx == n - 1) k = 0x5F;                    // "Basic": left arrow
    else { char c = KEYS[idx]; k = c >= 'a' && c <= 'z' ? c - 'a' + 0x41 : c >= 'A' && c <= 'Z' ? c - 'A' + 0xC1 : c; }
    int code = k >= 0xC1 ? k : k >= 0x40 ? k + 0x40 : k | 0x80;
    put(row + 2, code & 0xFF, -1);
  }
  return im;
}

}  // namespace cart
