#include "cart.h"
#include "c64.h"
#include <stdexcept>
#include <cstring>
#include <algorithm>

const std::map<int, const char*> Cartridge::NAMES = {
  { 0, "Normal" }, { 4, "Simons' BASIC" }, { 5, "Ocean" }, { 7, "Fun Play / Power Play" }, { 8, "Super Games" }, { 10, "Epyx FastLoad" },
  { 15, "C64 Game System / System 3" }, { 17, "Dinamic" }, { 19, "Magic Desk / Domark / HES" }, { 32, "EasyFlash" } };
static uint8_t EMPTY[0x2000];
static struct EmptyInit { EmptyInit() { memset(EMPTY, 0xFF, sizeof EMPTY); } } emptyInit;

static media::Bytes pad(const media::Bytes& d) {
  if (d.size() == 0x2000) return d;
  media::Bytes a(0x2000, 0xFF);
  memcpy(a.data(), d.data(), std::min<size_t>(d.size(), 0x2000));
  if (d.size() <= 0x1000) memcpy(a.data() + 0x1000, d.data(), d.size());
  return a;
}

Cartridge::Cartridge(std::shared_ptr<media::Crt> c, C64* machine) : crt(c), m(machine), type(c->type) {
  auto it = NAMES.find(type);
  if (it == NAMES.end()) {
    std::string list;
    for (auto& kv : NAMES) list += (list.empty() ? "" : ", ") + std::string(kv.second);
    throw std::runtime_error("This cartridge type (" + std::to_string(type) + ") is not supported. Supported: " + list + ".");
  }
  name = it->second;
  for (auto& ch : c->chips) {
    int b = ch.bank;
    if (ch.size > 0x2000) {
      lo[b] = pad(media::Bytes(ch.data.begin(), ch.data.begin() + std::min<size_t>(0x2000, ch.data.size())));
      hi[b] = pad(ch.data.size() > 0x2000 ? media::Bytes(ch.data.begin() + 0x2000, ch.data.begin() + std::min<size_t>(0x4000, ch.data.size())) : media::Bytes());
    } else if (ch.addr == 0x8000) lo[b] = pad(ch.data);
    else hi[b] = pad(ch.data);
  }
  reset();
}

void Cartridge::reset() {
  bank = 0;
  exrom = crt->exrom; game = crt->game;
  irq = 0;
  // the JS counts array "length" as highest bank + 1
  int loLen = lo.empty() ? 0 : lo.rbegin()->first + 1, hiLen = hi.empty() ? 0 : hi.rbegin()->first + 1;
  switch (type) {
    case 4: exrom = 0; game = 1; break;
    case 5: exrom = 0; game = hiLen ? 0 : 1; if (loLen > 16 && !hiLen) game = 1; break;
    case 7: exrom = 0; game = 1; break;
    case 8: exrom = 0; game = 0; break;
    case 10: exrom = 0; game = 1; break;
    case 15: case 17: case 19: exrom = 0; game = 1; break;
    case 32: ef = 0; exrom = 1; game = 0; break;
  }
  select();
}

void Cartridge::select() {
  auto pick = [&](std::map<int, media::Bytes>& mm) -> const uint8_t* {
    auto it = mm.find(bank);
    if (it != mm.end()) return it->second.data();
    it = mm.find(0);
    if (it != mm.end()) return it->second.data();
    return EMPTY;
  };
  roml = pick(lo);
  romh = pick(hi);
  if (m) m->updateMap();
}

void Cartridge::setLines(int ex, int gm) { exrom = ex; game = gm; if (m) m->updateMap(); }

int Cartridge::readIO1(int a) {
  switch (type) {
    case 4: setLines(0, 1); return 0xFF;
    case 10: return roml[0x1F00 | (a & 0xFF)];
    case 15: bank = 0; select(); return 0xFF;
    case 17: bank = a & 0x0F; select(); return 0xFF;
  }
  return 0xFF;
}
int Cartridge::readIO2(int a) {
  switch (type) {
    case 10: return roml[0x1F00 | (a & 0xFF)];
    case 32: return ram[a & 0xFF];
  }
  return 0xFF;
}
void Cartridge::writeIO1(int a, int v) {
  switch (type) {
    case 4: setLines(0, 0); break;
    case 5: bank = v & 0x3F; select(); break;
    case 7:
      if (v == 0x86) setLines(1, 1);
      else { bank = ((v >> 3) & 7) | ((v & 1) << 3); select(); }
      break;
    case 15: bank = a & 0x3F; select(); break;
    case 19: bank = v & 0x7F; select(); setLines((v & 0x80) ? 1 : 0, 1); break;
    case 32:
      if ((a & 0x02) == 0) { bank = v & 0x3F; select(); }
      else {
        ef = v;
        int ex = (v & 0x02) ? 0 : 1;
        int gm = (v & 0x04) ? ((v & 0x01) ? 0 : 1) : 0;
        setLines(ex, gm);
      }
      break;
  }
}
void Cartridge::writeIO2(int a, int v) {
  switch (type) {
    case 8:
      if (locked) break;
      bank = v & 3; select();
      if (v & 0x04) setLines(1, 1); else setLines(0, 0);
      if (v & 0x08) locked = true;
      break;
    case 32: ram[a & 0xFF] = v; break;
  }
}

void Cartridge::saveState(State& o) const { o.bank = bank; o.exrom = exrom; o.game = game; memcpy(o.ram, ram, 256); o.locked = locked; }
void Cartridge::loadState(const State& o) { bank = o.bank; exrom = o.exrom; game = o.game; memcpy(ram, o.ram, 256); locked = o.locked; select(); }

void Datasette::advance(int n, CIA6526& cia) {
  const auto& pulses = image->pulses;
  rem -= n;
  elapsed += n;
  while (rem <= 0) {
    cia.flag();
    pos++;
    if (pos >= pulses.size()) { playing = false; update(); rem = 0; return; }
    rem += pulses[pos];
  }
}
