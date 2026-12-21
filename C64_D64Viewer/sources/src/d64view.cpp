#include "d64view.h"
#include "petscii.h"
#include <blend2d/blend2d.h>
#include <cmath>
#include <cstring>
#include <algorithm>
#include <utility>

namespace d64v {

const int FORMATS[6][3] = { { 174848, 35, 0 }, { 175531, 35, 1 }, { 196608, 40, 0 }, { 197376, 40, 1 }, { 205312, 42, 0 }, { 206114, 42, 1 } };
static const char* FILE_TYPES[5] = { "DEL", "SEQ", "PRG", "USR", "REL" };

int sectorsPerTrack(int t) { return t <= 17 ? 21 : t <= 24 ? 19 : t <= 30 ? 18 : 17; }

static Bytes sub(const Bytes& d, size_t a, size_t b) { return Bytes(d.begin() + std::min(a, d.size()), d.begin() + std::min(b, d.size())); }
static Bytes trimPad(const Bytes& b) { Bytes o; for (uint8_t c : b) { if (c == 0xA0) break; o.push_back(c); } return o; }

bool parse(const Bytes& data, Disk& d) {
  int fi = -1;
  for (int i = 0; i < 6; i++) if ((size_t)FORMATS[i][0] == data.size()) fi = i;
  if (fi < 0) return false;
  d = Disk();
  d.bytes = data;
  d.tracks = FORMATS[fi][1];
  d.hasErrorInfo = FORMATS[fi][2];
  d.trackOffset.assign(d.tracks + 1, 0); d.trackFirstSector.assign(d.tracks + 1, 0);
  int total = 0;
  for (int t = 1; t <= d.tracks; t++) { d.trackOffset[t] = total * 256; d.trackFirstSector[t] = total; total += sectorsPerTrack(t); }
  d.totalSectors = total;
  const uint8_t* errors = d.hasErrorInfo ? data.data() + total * 256 : nullptr;
  auto valid = [&](int t, int s) { return t >= 1 && t <= d.tracks && s >= 0 && s < sectorsPerTrack(t); };
  auto offsetOf = [&](int t, int s) { return d.trackOffset[t] + s * 256; };

  int bam = offsetOf(18, 0);
  std::vector<uint8_t> fr(total, 0), bamKnown(d.tracks + 1, 0);
  auto bitmapFree = [&](int base, int t) {
    for (int s = 0; s < sectorsPerTrack(t); s++) if (data[base + 1 + (s >> 3)] & (1 << (s & 7))) fr[d.sectorIndex(t, s)] = 1;
    bamKnown[t] = 1;
  };
  auto countBits = [&](int base, int n) { int c = 0; for (int s = 0; s < n; s++) if (data[base + 1 + (s >> 3)] & (1 << (s & 7))) c++; return c; };
  for (int t = 1; t <= std::min(d.tracks, 35); t++) bitmapFree(bam + 4 * t, t);
  // extended tracks 36-40: SpeedDOS (0xC0) or DolphinDOS (0xAC) BAM, accepted only if every free counter matches its bitmap
  if (d.tracks > 35) {
    int ext = std::min(d.tracks, 40);
    const std::pair<const char*, int> opts[2] = { { "SpeedDOS", 0xC0 }, { "DolphinDOS", 0xAC } };
    for (auto& o : opts) {
      bool ok = true, any = false;
      for (int t = 36; t <= ext; t++) {
        int p = bam + o.second + 4 * (t - 36);
        if (data[p] != countBits(p, sectorsPerTrack(t))) ok = false;
        if (data[p]) any = true;
      }
      if (ok && any) {
        for (int t = 36; t <= ext; t++) bitmapFree(bam + o.second + 4 * (t - 36), t);
        d.bamExtension = o.first;
        break;
      }
    }
  }
  d.rawName = trimPad(sub(data, bam + 0x90, bam + 0xA0)); d.name = petscii::toText(d.rawName);
  d.rawId = trimPad(sub(data, bam + 0xA2, bam + 0xA4)); d.id = petscii::toText(d.rawId);
  d.rawDos = trimPad(sub(data, bam + 0xA5, bam + 0xA7)); d.dosType = petscii::toText(d.rawDos);
  for (int t = 1; t <= std::min(d.tracks, 35); t++) if (t != 18) d.blocksFree += data[bam + 4 * t];

  d.owner.assign(total, -1);
  std::vector<uint8_t> dirSectors(total, 0);
  dirSectors[d.sectorIndex(18, 0)] = 1;
  int t = data[bam], s = data[bam + 1];
  std::set<int> seenDir;
  while (t != 0 && valid(t, s) && !seenDir.count(d.sectorIndex(t, s))) {
    seenDir.insert(d.sectorIndex(t, s));
    dirSectors[d.sectorIndex(t, s)] = 1;
    int o = offsetOf(t, s);
    for (int e = 0; e < 8; e++) {
      int p = o + e * 32;
      int type = data[p + 2];
      if ((type & 0x07) == 0 && !(type & 0x80)) continue;   // scratched / empty slot
      File f;
      f.rawName = trimPad(sub(data, p + 5, p + 21)); f.name = petscii::toText(f.rawName);
      f.type = (type & 7) < 5 ? FILE_TYPES[type & 7] : "???";
      f.closed = type & 0x80; f.locked = type & 0x40;
      f.blocks = data[p + 30] | (data[p + 31] << 8); f.track = data[p + 3]; f.sector = data[p + 4];
      int index = (int)d.files.size();
      int ft = f.track, fs = f.sector;
      std::set<int> seen;
      while (ft != 0 && valid(ft, fs) && !seen.count(d.sectorIndex(ft, fs)) && (int)seen.size() < total) {
        int si = d.sectorIndex(ft, fs);
        seen.insert(si);
        f.sectors.push_back(si);
        if (d.owner[si] == -1) d.owner[si] = (int16_t)index;
        int fo = offsetOf(ft, fs);
        ft = data[fo]; fs = data[fo + 1];
      }
      d.files.push_back(f);
    }
    int nt = data[o], ns = data[o + 1];
    t = nt; s = ns;
  }
  d.category.assign(total, 0);
  for (int tr = 1; tr <= d.tracks; tr++)
    for (int se = 0; se < sectorsPerTrack(tr); se++) {
      int i = d.sectorIndex(tr, se), c;
      if (errors && errors[i] > 1) { c = 3; d.errorCount++; }
      else if (dirSectors[i]) c = 1;
      else if (!bamKnown[tr]) c = d.owner[i] >= 0 ? 0 : 4;
      else if (fr[i]) c = 2;
      else c = 0;
      d.category[i] = (uint8_t)c;
    }
  return true;
}

const Category PALETTE[5] = {
  { "File data", { 52, 214, 72 }, { 6, 52, 14 } },
  { "BAM and directory", { 56, 190, 232 }, { 8, 44, 62 } },
  { "Free (leftover data)", { 92, 92, 92 }, { 36, 36, 36 } },
  { "Read error", { 255, 84, 72 }, { 86, 18, 16 } },
  { "Not covered by BAM", { 214, 170, 56 }, { 58, 44, 10 } } };

static const int BODY[3] = { 30, 30, 30 }, GAP[3] = { 12, 12, 12 };
static const uint32_t DARK = 0xFF131313;
struct { double disk = 0.98, dataOut = 0.955, dataIn = 0.515, trackGap = 0.14, sectorGap = 0.05, labelOut = 0.43, labelIn = 0.385,
         hubRim = 0.205, hole = 0.165, indexDist = 0.35, indexAngle = 100, indexHole = 0.017; } GEO;

struct Geo { double c, R, rOut, rIn, trackW; };
static Geo geometry(const Disk& d, int size) {
  Geo g; g.c = size / 2.0; g.R = g.c * GEO.disk; g.rOut = g.R * GEO.dataOut; g.rIn = g.R * GEO.dataIn; g.trackW = (g.rOut - g.rIn) / d.tracks;
  return g;
}

bool hitTest(const Disk& d, int size, double x, double y, int& track, int& sector) {
  Geo g = geometry(d, size);
  double dx = x - g.c, dy = y - g.c, r = std::hypot(dx, dy);
  if (r >= g.rOut || r < g.rIn) return false;
  track = 1 + (int)std::floor((g.rOut - r) / g.trackW);
  if (track > d.tracks) return false;
  double a = std::atan2(dx, -dy) / (2 * M_PI);
  if (a < 0) a += 1;
  sector = (int)std::floor(a * sectorsPerTrack(track));
  return true;
}

// text with wide letter spacing along a circle, centered at the top (reading clockwise) or at the bottom
static void arcText(BLContext& ctx, BLFont& font, double c, double r, const std::string& text, double fontPx, bool top) {
  // split into UTF-8 characters
  std::vector<std::string> chars;
  for (size_t i = 0; i < text.size();) {
    int n = 1; unsigned char ch = text[i];
    if (ch >= 0xF0) n = 4; else if (ch >= 0xE0) n = 3; else if (ch >= 0xC0) n = 2;
    chars.push_back(text.substr(i, n)); i += n;
  }
  double step = (fontPx * 2.1) / r, span = step * (chars.size() ? chars.size() - 1 : 0);
  for (size_t i = 0; i < chars.size(); i++) {
    double a = top ? -span / 2 + i * step : M_PI + span / 2 - i * step;
    BLGlyphBuffer gb; gb.set_utf8_text(chars[i].data(), chars[i].size());
    font.shape(gb);
    BLTextMetrics tm; font.get_text_metrics(gb, tm);
    double w = tm.advance.x;
    ctx.save();
    ctx.translate(c + std::sin(a) * r, c - std::cos(a) * r);
    ctx.rotate(top ? a : a - M_PI);
    // textBaseline "middle": centre of the em box
    double mid = (font.metrics().ascent - font.metrics().descent) / 2;
    ctx.fill_glyph_run(BLPoint(-w / 2, mid), font, gb.glyph_run(), BLRgba32(0xFF6A6A6A));
    ctx.restore();
  }
}

void render(const Disk& disk, const Options& o, const std::string& fontFile, std::vector<uint32_t>& out) {
  int size = o.size;
  Geo g = geometry(disk, size);
  double c = g.c, R = g.R, rOut = g.rOut, rIn = g.rIn, trackW = g.trackW;
  BLImage img(size, size, BL_FORMAT_PRGB32);
  {
    BLContext ctx(img);
    ctx.clear_all();
    if (!o.transparent) ctx.fill_all(BLRgba32(0xFF000000));
    ctx.fill_circle(c, c, R, BLRgba32(0xFF1E1E1E));
    ctx.end();
  }
  // ---- data area, pixel by pixel with supersampling
  BLImageData id; img.make_mutable(&id);
  uint8_t* base = (uint8_t*)id.pixel_data;
  int x0 = std::max(0, (int)std::floor(c - rOut - 1)), x1 = std::min(size, (int)std::ceil(c + rOut + 1));
  int n = disk.totalSectors;
  std::vector<float> colOn(n * 3), colOff(n * 3);
  for (int i = 0; i < n; i++) {
    const Category& p = PALETTE[disk.category[i]];
    double dim = o.highlight && !o.highlight->count(i) ? 0.22 : 1;
    for (int k = 0; k < 3; k++) {
      colOn[i * 3 + k] = (float)(p.on[k] * dim + BODY[k] * (1 - dim) * 0.5);
      colOff[i * 3 + k] = (float)(p.off[k] * dim + BODY[k] * (1 - dim) * 0.5);
    }
  }
  std::vector<int> spt(disk.tracks + 1);
  for (int t = 1; t <= disk.tracks; t++) spt[t] = sectorsPerTrack(t);
  int SS = size > 2048 ? 2 : 3; double inv = 1.0 / SS; int samples = SS * SS;
  double rOut2 = (rOut + 1) * (rOut + 1), rIn2 = (rIn - 1) * (rIn - 1);
  double tg = 1 - GEO.trackGap, sg = 1 - GEO.sectorGap, twoPi = 2 * M_PI;
  const uint8_t* bytes = disk.bytes.data();
  for (int py = x0; py < x1; py++) {
    double yc = py - c;
    uint32_t* row = (uint32_t*)(base + (intptr_t)py * id.stride);
    for (int pxi = x0; pxi < x1; pxi++) {
      double xc = pxi - c, d2 = xc * xc + yc * yc;
      if (d2 > rOut2 || d2 < rIn2) continue;
      double r = 0, gg = 0, b = 0;
      for (int sy = 0; sy < SS; sy++) {
        double y = yc + (sy + 0.5) * inv;
        for (int sx = 0; sx < SS; sx++) {
          double x = xc + (sx + 0.5) * inv;
          double rad = std::sqrt(x * x + y * y);
          double cr, cg, cb;
          if (rad >= rOut || rad < rIn) { cr = BODY[0]; cg = BODY[1]; cb = BODY[2]; }
          else {
            double tf = (rOut - rad) / trackW;
            int ti = (int)tf;
            double within = tf - ti;
            int track = ti + 1;
            if (within >= tg || track > disk.tracks) { cr = GAP[0]; cg = GAP[1]; cb = GAP[2]; }
            else {
              int ns = spt[track];
              double a = std::atan2(x, -y) / twoPi;
              if (a < 0) a += 1;
              double sf = a * ns;
              int s = (int)sf;
              double ws = sf - s;
              if (ws >= sg) { cr = GAP[0]; cg = GAP[1]; cb = GAP[2]; }
              else {
                int si = disk.trackFirstSector[track] + s;
                int byte = bytes[si * 256 + (int)(ws / sg * 256)];
                int bit = 7 - (int)(within / tg * 8);
                const float* col = (byte >> bit) & 1 ? colOn.data() : colOff.data();
                cr = col[si * 3]; cg = col[si * 3 + 1]; cb = col[si * 3 + 2];
              }
            }
          }
          r += cr; gg += cg; b += cb;
        }
      }
      row[pxi] = 0xFF000000u | ((uint32_t)(r / samples) << 16) | ((uint32_t)(gg / samples) << 8) | (uint32_t)(b / samples);
    }
  }
  // ---- rim, hub, label, holes
  {
    BLContext ctx(img);
    auto ring = [&](double r, double w) { ctx.set_stroke_width(w); ctx.stroke_circle(c, c, r, BLRgba32(DARK)); };
    ring(R * 0.975, R * 0.006);
    ring(R * ((GEO.labelOut + GEO.labelIn) / 2), R * (GEO.labelOut - GEO.labelIn));
    ring(R * (GEO.hubRim + GEO.hole) / 2, R * (GEO.hubRim - GEO.hole));
    double fontPx = std::max(8.0, R * 0.024);
    BLFontFace face;
    if (face.create_from_file(fontFile.c_str()) == BL_SUCCESS) {
      BLFont font; font.create_from_face(face, (float)fontPx);
      double rText = R * (GEO.labelOut + GEO.labelIn) / 2;
      if (!o.label.empty()) arcText(ctx, font, c, rText, o.label, fontPx, true);
      std::string bottom = disk.name;
      if (!disk.id.empty()) bottom += (bottom.empty() ? "" : "   ") + disk.id;
      for (auto& ch : bottom) ch = (char)tolower((unsigned char)ch);
      if (o.diskName && !bottom.empty()) arcText(ctx, font, c, rText, bottom, fontPx, false);
    }
    double ia = GEO.indexAngle * M_PI / 180;
    double ix = c + std::sin(ia) * R * GEO.indexDist, iy = c - std::cos(ia) * R * GEO.indexDist;
    ctx.fill_circle(ix, iy, R * GEO.indexHole * 1.5, BLRgba32(DARK));
    if (o.transparent) ctx.set_comp_op(BL_COMP_OP_CLEAR);
    ctx.fill_circle(c, c, R * GEO.hole, BLRgba32(0xFFFFFFFF));
    ctx.fill_circle(ix, iy, R * GEO.indexHole, BLRgba32(0xFFFFFFFF));
    ctx.end();
  }
  // PRGB32 -> RGBA (straight alpha)
  BLImageData rd; img.get_data(&rd);
  out.resize((size_t)size * size);
  for (int y = 0; y < size; y++) {
    const uint32_t* s = (const uint32_t*)((const uint8_t*)rd.pixel_data + (intptr_t)y * rd.stride);
    for (int x = 0; x < size; x++) {
      uint32_t p = s[x], a = p >> 24, r = (p >> 16) & 0xFF, gg = (p >> 8) & 0xFF, b = p & 0xFF;
      if (a && a < 255) { r = r * 255 / a; gg = gg * 255 / a; b = b * 255 / a; }
      out[(size_t)y * size + x] = (a << 24) | (b << 16) | (gg << 8) | r;
    }
  }
}

}  // namespace d64v
