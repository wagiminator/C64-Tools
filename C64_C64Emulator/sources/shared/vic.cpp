#include "vic.h"
#include "c64.h"
#include <cstring>
#include <algorithm>

// "Colodore" palette by Philip "Pepto" Timmermann
const uint32_t VIC6569::PALETTE[16] = { 0x000000, 0xFFFFFF, 0x813338, 0x75CEC8, 0x8E3C97, 0x56AC4D, 0x2E2C9B, 0xEDF171,
                                        0x8E5029, 0x553800, 0xC46C71, 0x4A4A4A, 0x7B7B7B, 0xA9FF9F, 0x706DEB, 0xB2B2B2 };

// BA is low 3 cycles before and during the two sprite fetch cycles
static uint8_t BA_MASK[64];
static struct BaInit {
  BaInit() {
    for (int n = 0; n < 8; n++)
      for (int k = 0; k < 5; k++) {
        int c = 55 + 2 * n + k;
        if (c > 63) c -= 63;
        BA_MASK[c] |= 1 << n;
      }
  }
} baInit;

VIC6569::VIC6569(C64* machine) : m(machine) {
  memset(fb, 0, sizeof fb);
  setPalette(PALETTE);
  reset();
}

void VIC6569::setPalette(const uint32_t* rgb) {
  // stored as ABGR bytes in memory order R,G,B,A (little endian uint32 0xAABBGGRR)
  for (int i = 0; i < 16; i++) {
    uint32_t c = rgb[i];
    pal[i] = 0xFF000000u | ((c & 0xFF) << 16) | (c & 0xFF00) | ((c >> 16) & 0xFF);
  }
}

void VIC6569::reset() {
  memset(regs, 0, sizeof regs);
  memset(gfx, 0, sizeof gfx); memset(fg, 0, sizeof fg); memset(brd, 0, sizeof brd);
  memset(vm, 0, sizeof vm); memset(cm, 0, sizeof cm);
  raster = 0; cyc = 1; rasterIrqLine = 0; irqFlags = 0; irqOut = 0;
  vc = 0; vcbase = 0; rc = 0; vmli = 0;
  idle = true; denLatch = false; vff = true; bad = false;
  ySeen = 0; baStart = 99;
  memset(mc, 0, 8); memset(mcbase, 0, 8); memset(expFF, 1, 8);
  dmaMask = 0; dispMask = 0;
  memset(sNext, 0, sizeof sNext); memset(sCur, 0, sizeof sCur);
  showNext = 0; showCur = 0; sprSpr = 0; sprBg = 0;
  sprCur.clear(); sprFrame.clear(); sprSeen.clear(); chrCur.clear(); chrFrame.clear();
  frameDone = false; frame = 0; rasterIrqDone = false;
  updatePointers();
}

void VIC6569::updatePointers() {
  int r = regs[0x18];
  vmBase = (r & 0xF0) << 6;
  chBase = (r & 0x0E) << 10;
  bmBase = (r & 0x08) << 10;
}

int VIC6569::rd(int a) { return m->vicRead(a & 0x3FFF); }

void VIC6569::updateIrq() {
  int lvl = (irqFlags & regs[0x1A] & 0x0F) ? 1 : 0;
  if (lvl != irqOut) { irqOut = lvl; m->setIrq(2, lvl); }
}

bool VIC6569::baNow() const {
  int c = cyc;
  if (c >= 12 && c <= 54 && badlineCond()) return true;
  return (dmaMask & BA_MASK[c]) != 0;
}

void VIC6569::checkRasterIrq() {
  if (raster == rasterIrqLine) {
    if (!rasterIrqDone) {
      rasterIrqDone = true;
      irqFlags |= 0x01;
      updateIrq();
    }
  } else rasterIrqDone = false;
}

void VIC6569::cycle() {
  int c = cyc, n;
  if (c == 1) {
    // new line: hand over the sprite data fetched at the end of the last line
    showCur = showNext;
    showNext = 0;
    for (n = 0; n < 8; n++) sCur[n] = sNext[n];
    checkRasterIrq();
    if (raster == 0x30) denLatch = false;
    baStart = 99;
  }
  if (raster == 0x30 && (regs[0x11] & 0x10)) denLatch = true;

  bad = badlineCond();
  if (bad && baStart == 99) baStart = c < 12 ? 12 : c;

  if (c == 12 && !noGfx) {
    // start of the visible part: background fill
    memset(gfx, regs[0x21] & 15, sizeof gfx);
    memset(fg, 0, sizeof fg);
  }

  if (c == 14) {
    if (chrTrace && raster >= 0x30 && raster <= 0xF7) traceChars();
    vc = vcbase;
    vmli = 0;
    if (bad) rc = 0;
  } else if (c == 15) {
    for (n = 0; n < 8; n++) if (expFF[n]) mcbase[n] = (mcbase[n] + 2) & 0x3F;
  } else if (c == 16) {
    for (n = 0; n < 8; n++) {
      if (expFF[n]) mcbase[n] = (mcbase[n] + 1) & 0x3F;
      if (mcbase[n] == 63) { dmaMask &= ~(1 << n); dispMask &= ~(1 << n); }
    }
  } else if (c == 55 || c == 56) {
    int ye = regs[0x17], en = regs[0x15], ry = raster & 0xFF;
    for (n = 0; n < 8; n++) {
      int bit = 1 << n;
      if (c == 55 && (ye & bit)) expFF[n] ^= 1;
      if ((en & bit) && regs[n * 2 + 1] == ry && !(dmaMask & bit)) {
        dmaMask |= bit;
        mcbase[n] = 0;
        if (ye & bit) expFF[n] = 0;
      }
    }
  } else if (c == 58) {
    if (rc == 7) { idle = true; vcbase = vc; }
    if (!idle || bad) { idle = false; rc = (rc + 1) & 7; }
    int ry2 = raster & 0xFF;
    for (n = 0; n < 8; n++) {
      int b = 1 << n;
      mc[n] = mcbase[n];
      if ((dmaMask & b) && regs[n * 2 + 1] == ry2) dispMask |= b;
      if (dmaMask & b) {
        int ptr = rd(vmBase | 0x3F8 | n) << 6;
        int mm = mc[n];
        sNext[n] = (rd(ptr | mm) << 16) | (rd(ptr | ((mm + 1) & 63)) << 8) | rd(ptr | ((mm + 2) & 63));
        mc[n] = (mm + 3) & 63;
        if (dispMask & b) showNext |= b;
        if (mm == 0 && sprTrace) traceSprite(n, ptr);
      }
    }
  }

  // graphics: g-access (first phase) and c-access (second phase). A bad line that starts in the middle
  // of a line (DMA delay, "VSP") switches to display state only after this cycle's g-access; its first
  // three c-accesses come while the CPU still has the bus and read $FF (the colour is the low nibble of
  // the CPU's next opcode).
  if (c >= 16 && c <= 55) gAccess(c);
  if (bad) idle = false;
  if (c >= 15 && c <= 54 && bad) {
    if (c < baStart + 3) {
      vm[vmli] = 0xFF;
      cm[vmli] = m->ram[m->cpu.pc & 0xFFFF] & 15;
    } else {
      vm[vmli] = rd(vmBase | vc);
      cm[vmli] = m->colorRam[vc & 0x3FF] & 15;
    }
  }

  // border color for the 8 pixels of this cycle
  if (c >= 12 && c <= 59 && !noGfx) {
    int x0 = (c - 12) << 3, bc = regs[0x20] & 15;
    for (int i = 0; i < 8; i++) brd[x0 + i] = bc;
  }

  ySeen = regs[0x11] & 7;
  if (c == 63) {
    endLine();
    cyc = 1;
  } else cyc = c + 1;
}

void VIC6569::gAccess(int c) {
  if (noGfx) {
    if (!idle) { vc = (vc + 1) & 0x3FF; vmli++; }
    return;
  }
  int r11 = regs[0x11], r16 = regs[0x16];
  int ecm = r11 & 0x40, bmm = r11 & 0x20, mcm = r16 & 0x10;
  int gd, vmc = 0, col = 0;
  if (!idle) {
    vmc = vm[vmli];
    col = cm[vmli];
    if (bmm) gd = rd(bmBase | (vc << 3) | rc);
    else gd = rd(chBase | ((ecm ? vmc & 0x3F : vmc) << 3) | rc);
    vc = (vc + 1) & 0x3FF;
    vmli++;
  } else {
    gd = rd(ecm ? 0x39FF : 0x3FFF);
  }
  int x = 32 + ((c - 16) << 3) + (r16 & 7);
  int i, bit, p;
  int b0 = regs[0x21] & 15;
  if (c == 16) { for (i = 32; i < x; i++) { gfx[i] = b0; fg[i] = 0; } }
  int mode = (ecm ? 4 : 0) | (bmm ? 2 : 0) | (mcm ? 1 : 0);
  switch (mode) {
    case 0:  // standard text
      for (i = 0; i < 8; i++) { bit = (gd >> (7 - i)) & 1; gfx[x + i] = bit ? col : b0; fg[x + i] = bit; }
      break;
    case 1:  // multicolor text
      if (col & 8) {
        cl[0] = b0; cl[1] = regs[0x22] & 15; cl[2] = regs[0x23] & 15; cl[3] = col & 7;
        for (i = 0; i < 8; i += 2) { p = (gd >> (6 - i)) & 3; gfx[x + i] = gfx[x + i + 1] = cl[p]; fg[x + i] = fg[x + i + 1] = p >> 1; }
      } else {
        for (i = 0; i < 8; i++) { bit = (gd >> (7 - i)) & 1; gfx[x + i] = bit ? col : b0; fg[x + i] = bit; }
      }
      break;
    case 2: {  // standard bitmap
      int c1 = vmc >> 4, c0 = vmc & 15;
      for (i = 0; i < 8; i++) { bit = (gd >> (7 - i)) & 1; gfx[x + i] = bit ? c1 : c0; fg[x + i] = bit; }
      break;
    }
    case 3:  // multicolor bitmap
      cl[0] = b0; cl[1] = vmc >> 4; cl[2] = vmc & 15; cl[3] = col;
      for (i = 0; i < 8; i += 2) { p = (gd >> (6 - i)) & 3; gfx[x + i] = gfx[x + i + 1] = cl[p]; fg[x + i] = fg[x + i + 1] = p >> 1; }
      break;
    case 4: {  // extended background color text
      int eb = regs[0x21 + (vmc >> 6)] & 15;
      for (i = 0; i < 8; i++) { bit = (gd >> (7 - i)) & 1; gfx[x + i] = bit ? col : eb; fg[x + i] = bit; }
      break;
    }
    default:  // invalid modes: black, but foreground still counts for collisions
      if ((mode == 5 && (col & 8)) || mode == 7) {
        for (i = 0; i < 8; i += 2) { p = (gd >> (6 - i)) & 3; gfx[x + i] = gfx[x + i + 1] = 0; fg[x + i] = fg[x + i + 1] = p >> 1; }
      } else {
        for (i = 0; i < 8; i++) { gfx[x + i] = 0; fg[x + i] = (gd >> (7 - i)) & 1; }
      }
  }
}

// Character set viewer: which character sets, screens and modes the lines of this frame use
void VIC6569::traceChars() {
  int bank = m->vicBank, chr = bank | chBase, scr = bank | vmBase;
  int mode = (regs[0x11] & 0x60) | (regs[0x16] & 0x10);
  int cols = (regs[0x21] & 15) | ((regs[0x22] & 15) << 4) | ((regs[0x23] & 15) << 8) | ((regs[0x24] & 15) << 12);
  if (!chrCur.empty()) {
    CharTrace& last = chrCur.back();
    if (last.chr == chr && last.scr == scr && last.mode == mode && last.cols == cols) { last.to = raster; return; }
  }
  chrCur.push_back({ chr, scr, mode, cols, (bank & 0x4000) == 0 && (chBase & 0x3000) == 0x1000, raster, raster, regs[0x11] & 7 });
}

// Sprite viewer: remember every sprite that starts in this frame (also multiplexed ones)
void VIC6569::traceSprite(int n, int ptr) {
  int bit = 1 << n, bank = m->vicBank;
  int mcf = regs[0x1C] & bit ? 1 : 0, col = regs[0x27 + n] & 15, mc0 = regs[0x25] & 15, mc1 = regs[0x26] & 15;
  std::string key = std::to_string(bank | ptr) + ":" + std::to_string(col) + ":" +
                    (mcf ? std::to_string(mc0) + ":" + std::to_string(mc1) : std::string("h")) + ":" + std::to_string(n);
  if (sprSeen.count(key)) return;
  sprSeen.insert(key);
  SpriteTrace t;
  t.n = n; t.addr = bank | ptr;
  for (int i = 0; i < 64; i++) t.data[i] = (uint8_t)rd(ptr | i);
  t.line = raster; t.x = regs[n * 2] | ((regs[0x10] & bit) ? 0x100 : 0); t.y = regs[n * 2 + 1];
  t.col = col; t.mc = mcf; t.mc0 = mc0; t.mc1 = mc1;
  t.xe = regs[0x1D] & bit ? 1 : 0; t.ye = regs[0x17] & bit ? 1 : 0; t.behind = regs[0x1B] & bit ? 1 : 0;
  sprCur.push_back(t);
}

bool VIC6569::drawSprites() {
  int show = showCur;
  if (!show) return false;
  memset(sprCol, 255, sizeof sprCol); memset(sprOcc, 0, sizeof sprOcc);
  int mcr = regs[0x1C], xe = regs[0x1D], pri = regs[0x1B], msb = regs[0x10];
  int mc0 = regs[0x25] & 15, mc1 = regs[0x26] & 15;
  int bgHit = 0;
  for (int n = 0; n < 8; n++) {
    int bit = 1 << n;
    if (!(show & bit)) continue;
    uint32_t data = sCur[n];
    if (!data) continue;
    int sx = regs[n * 2] | ((msb & bit) ? 0x100 : 0);
    if (sx >= 0x1F8) sx -= 504;
    int px = sx + 8;
    int w = (xe & bit) ? 2 : 1;
    int own = regs[0x27 + n] & 15, behind = (pri & bit) ? 1 : 0;
    if (mcr & bit) {
      for (int i = 0; i < 12; i++) {
        int p = (data >> (22 - 2 * i)) & 3;
        if (!p) continue;
        int c = p == 1 ? mc0 : p == 2 ? own : mc1;
        for (int k = 0; k < 2 * w; k++) {
          int x = px + i * 2 * w + k;
          if (x < 0 || x >= W) continue;
          sprOcc[x] |= bit;
          if (sprCol[x] == 255) { sprCol[x] = c; sprBehind[x] = behind; }
          if (fg[x]) bgHit |= bit;
        }
      }
    } else {
      for (int i = 0; i < 24; i++) {
        if (!((data >> (23 - i)) & 1)) continue;
        for (int k = 0; k < w; k++) {
          int x = px + i * w + k;
          if (x < 0 || x >= W) continue;
          sprOcc[x] |= bit;
          if (sprCol[x] == 255) { sprCol[x] = own; sprBehind[x] = behind; }
          if (fg[x]) bgHit |= bit;
        }
      }
    }
  }
  int ss = 0;
  for (int x = 0; x < W; x++) { int o = sprOcc[x]; if (o & (o - 1)) ss |= o; }
  if (ss) {
    if (!sprSpr) { irqFlags |= 0x04; updateIrq(); }
    sprSpr |= ss;
  }
  if (bgHit) {
    if (!sprBg) { irqFlags |= 0x02; updateIrq(); }
    sprBg |= bgHit;
  }
  return true;
}

void VIC6569::endLine() {
  int r = raster;
  int rsel = regs[0x11] & 0x08;
  if (r == (rsel ? 251 : 247)) vff = true;
  if (r == (rsel ? 51 : 55) && (regs[0x11] & 0x10)) vff = false;

  if (noGfx) {
    // no picture
  } else if (r >= FIRST_LINE && r < FIRST_LINE + H) {
    bool spr = drawSprites();
    uint32_t* out = fb + (r - FIRST_LINE) * W;
    int csel = regs[0x16] & 0x08;
    int lx = csel ? 32 : 39, rx = csel ? 352 : 343;
    for (int x = 0; x < W; x++) {
      int ci;
      if (vff || x < lx || x >= rx) ci = brd[x];
      else {
        ci = gfx[x];
        if (spr) { int s = sprCol[x]; if (s != 255 && !(sprBehind[x] && fg[x])) ci = s; }
      }
      out[x] = pal[ci & 15];
    }
  } else if (showCur) {
    drawSprites();     // collisions also happen outside the visible area
  }

  r++;
  if (r == LINES) {
    r = 0;
    vcbase = 0;
    frameDone = true;
    if (sprTrace) {
      sprFrame.swap(sprCur); sprCur.clear(); sprSeen.clear();
      if (onSprites) onSprites(sprFrame);
    }
    if (chrTrace) { chrFrame.swap(chrCur); chrCur.clear(); }
    frame++;
  }
  raster = r;
}

int VIC6569::read(int a) {
  a &= 0x3F;
  int v;
  switch (a) {
    case 0x11: return (regs[0x11] & 0x7F) | ((raster & 0x100) >> 1);
    case 0x12: return raster & 0xFF;
    case 0x13: case 0x14: return 0;
    case 0x16: return regs[0x16] | 0xC0;
    case 0x18: return regs[0x18] | 0x01;
    case 0x19: return irqFlags | 0x70 | (irqOut ? 0x80 : 0);
    case 0x1A: return regs[0x1A] | 0xF0;
    case 0x1E: v = sprSpr; sprSpr = 0; return v;
    case 0x1F: v = sprBg; sprBg = 0; return v;
  }
  if (a >= 0x20 && a <= 0x2E) return regs[a] | 0xF0;
  if (a >= 0x2F) return 0xFF;
  return regs[a];
}

void VIC6569::write(int a, int v) {
  a &= 0x3F;
  switch (a) {
    case 0x11:
      regs[0x11] = v;
      rasterIrqLine = (rasterIrqLine & 0xFF) | ((v & 0x80) << 1);
      checkRasterIrq();
      return;
    case 0x12:
      rasterIrqLine = (rasterIrqLine & 0x100) | v;
      checkRasterIrq();
      return;
    case 0x17:
      for (int n = 0; n < 8; n++) if (!(v & (1 << n))) expFF[n] = 1;
      regs[0x17] = v;
      return;
    case 0x18: regs[0x18] = v; updatePointers(); return;
    case 0x19: irqFlags &= ~v & 0x0F; updateIrq(); return;
    case 0x1A: regs[0x1A] = v & 0x0F; updateIrq(); return;
    case 0x1E: case 0x1F: return;
  }
  if (a < 0x2F) regs[a] = v;
}

void VIC6569::saveState(State& o) const {
  memcpy(o.regs, regs, sizeof regs);
  o.raster = raster; o.cyc = cyc; o.rasterIrqLine = rasterIrqLine; o.irqFlags = irqFlags; o.irqOut = irqOut;
  o.vc = vc; o.vcbase = vcbase; o.rc = rc; o.vmli = vmli; o.idle = idle; o.denLatch = denLatch; o.vff = vff;
  memcpy(o.mc, mc, 8); memcpy(o.mcbase, mcbase, 8); memcpy(o.expFF, expFF, 8);
  o.dmaMask = dmaMask; o.dispMask = dispMask;
  memcpy(o.sNext, sNext, sizeof sNext); memcpy(o.sCur, sCur, sizeof sCur);
  o.showNext = showNext; o.showCur = showCur; o.sprSpr = sprSpr; o.sprBg = sprBg;
  memcpy(o.vm, vm, 40); memcpy(o.cm, cm, 40); o.rasterIrqDone = rasterIrqDone; o.ySeen = ySeen; o.baStart = baStart;
}
void VIC6569::loadState(const State& o) {
  memcpy(regs, o.regs, sizeof regs);
  raster = o.raster; cyc = o.cyc; rasterIrqLine = o.rasterIrqLine; irqFlags = o.irqFlags; irqOut = o.irqOut;
  vc = o.vc; vcbase = o.vcbase; rc = o.rc; vmli = o.vmli; idle = o.idle; denLatch = o.denLatch; vff = o.vff;
  memcpy(mc, o.mc, 8); memcpy(mcbase, o.mcbase, 8); memcpy(expFF, o.expFF, 8);
  dmaMask = o.dmaMask; dispMask = o.dispMask;
  memcpy(sNext, o.sNext, sizeof sNext); memcpy(sCur, o.sCur, sizeof sCur);
  showNext = o.showNext; showCur = o.showCur; sprSpr = o.sprSpr; sprBg = o.sprBg;
  memcpy(vm, o.vm, 40); memcpy(cm, o.cm, 40); rasterIrqDone = o.rasterIrqDone; ySeen = o.ySeen; baStart = o.baStart;
  updatePointers();
}
