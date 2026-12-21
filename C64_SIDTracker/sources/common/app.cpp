// Shared application shell (see app.h)
#include "app.h"
#include "ui.h"
#include <SDL3/SDL.h>
#include "imgui_impl_sdl3.h"
#include "imgui_impl_sdlrenderer3.h"
#ifdef PT_IMPLOT
#include "implot.h"
#endif
#include "stb_image.h"
#include "stb_image_write.h"
#include <cstdio>
#include <cstring>
#include <cmath>
#include <map>
#include <mutex>
#include <deque>
#include <fstream>
#include <sstream>
#include <algorithm>
#include <utility>
#include <cstdlib>

namespace app {

ImFont* fontReg = nullptr;
ImFont* fontBold = nullptr;
ImFont* fontMono = nullptr;
float fontSize = 15.0f;

namespace {
const Config* C = nullptr;
Tool* T = nullptr;
SDL_Window* win = nullptr;
SDL_Renderer* ren = nullptr;
Uint32 wakeEvent = 0;
bool running = true, anim = false, test = false;
int frames = 0, busyFrames = 3;
double wakeAt = 0;
Uint64 t0 = 0;
std::string exeDirS, dataDirS, prefDirS, titleSuffix;
std::map<std::string, std::string> kv;
bool kvDirty = false;
std::mutex qMu;
std::deque<std::function<void()>> queue;
std::string toastMsg; bool toastErr = false; double toastT = -100;
std::string msgTitle, msgText; bool msgOpen = false;
std::string cfTitle, cfText, cfOk; std::function<void()> cfFn; bool cfOpen = false;
bool aboutOpen = false, helpOpen = false;
Theme th;
int themeMode = 0;  // 0 system, 1 light, 2 dark
float uiScale = 1.0f, dpiScale = 1.0f;
// test mode
std::string shotPath; int shotAfter = 8; int testW = 0, testH = 0;
bool fullscreen = false;
}

double now() { return (double)(SDL_GetTicksNS() - t0) * 1e-9; }
int frameNo() { return frames; }
bool testMode() { return test; }
SDL_Window* window() { return win; }
SDL_Renderer* renderer() { return ren; }
void animate() { anim = true; }
void wakeAfter(double s) { double t = now() + s; if (wakeAt <= now() || t < wakeAt) wakeAt = t; }
void quit() { running = false; }

void requestQuit() { if (!T || T->canClose()) running = false; }
void wake() {
  if (!wakeEvent) return;
  SDL_Event e; SDL_zero(e); e.type = wakeEvent; SDL_PushEvent(&e);
}
void runOnMain(std::function<void()> fn) {
  { std::lock_guard<std::mutex> l(qMu); queue.push_back(std::move(fn)); }
  wake();
}
void setTitleSuffix(const std::string& s) {
  if (s == titleSuffix) return;
  titleSuffix = s;
  std::string t = C->title; if (!s.empty()) t += " \xE2\x80\x93 " + s;
  if (win) SDL_SetWindowTitle(win, t.c_str());
}
void toggleFullscreen() { fullscreen = !fullscreen; SDL_SetWindowFullscreen(win, fullscreen); }
bool isFullscreen() { return fullscreen; }
static bool chrome = true;
void setChrome(bool on) { chrome = on; }
void toast(const std::string& m, bool err) { toastMsg = m; toastErr = err; toastT = now(); wakeAfter(6.1); }
void message(const std::string& t, const std::string& x) { msgTitle = t; msgText = x; msgOpen = true; }
void confirm(const std::string& t, const std::string& x, const std::string& ok, std::function<void()> fn) { cfTitle = t; cfText = x; cfOk = ok; cfFn = fn; cfOpen = true; }
const Theme& theme() { return th; }
ImVec4 col4(ImU32 c) { return ImGui::ColorConvertU32ToFloat4(c); }

// ------------------------------------------------------------------ paths and settings
std::string exeDir() { return exeDirS; }
std::string prefDir() { return prefDirS; }
static bool exists(const std::string& p) { SDL_PathInfo i; return SDL_GetPathInfo(p.c_str(), &i); }
std::string dataPath(const std::string& rel) { return dataDirS + rel; }
static void findDirs() {
  const char* b = SDL_GetBasePath();
  exeDirS = b ? b : "./";
  std::string cands[] = { exeDirS + "data/", exeDirS + "../share/" + C->exe + "/data/", exeDirS + "../Resources/data/",
                          exeDirS + "../data/", "data/" };
  dataDirS = cands[0];
  for (auto& c : cands) if (exists(c + "fonts")) { dataDirS = c; break; }
  if (exists(exeDirS + "portable.txt")) {
    prefDirS = exeDirS + C->bin + "-Data/";
    SDL_CreateDirectory(prefDirS.c_str());
  } else {
    char* p = SDL_GetPrefPath("wagiminator", C->id);
    prefDirS = p ? p : exeDirS; SDL_free(p);
  }
  if (const char* e = SDL_getenv("PT_PREF_DIR")) { prefDirS = e; if (prefDirS.back() != '/') prefDirS += '/'; SDL_CreateDirectory(prefDirS.c_str()); }
}
namespace store {
static void load() {
  std::ifstream f(prefDirS + "settings.txt");
  std::string line;
  while (std::getline(f, line)) {
    size_t e = line.find('=');
    if (e == std::string::npos) continue;
    std::string v = line.substr(e + 1), r;
    for (size_t i = 0; i < v.size(); i++) {   // \n and \\ escapes
      if (v[i] == '\\' && i + 1 < v.size()) { char c = v[++i]; r += c == 'n' ? '\n' : c; } else r += v[i];
    }
    kv[line.substr(0, e)] = r;
  }
}
std::string get(const std::string& k, const std::string& d) { auto it = kv.find(k); return it == kv.end() ? d : it->second; }
double getNum(const std::string& k, double d) { auto it = kv.find(k); if (it == kv.end()) return d; char* e; double v = strtod(it->second.c_str(), &e); return e == it->second.c_str() ? d : v; }
bool flag(const std::string& k, bool d) { auto it = kv.find(k); return it == kv.end() ? d : it->second == "1"; }
void set(const std::string& k, const std::string& v) { auto it = kv.find(k); if (it != kv.end() && it->second == v) return; kv[k] = v; kvDirty = true; }
void setNum(const std::string& k, double v) { char b[64]; snprintf(b, sizeof b, "%.10g", v); set(k, b); }
void setFlag(const std::string& k, bool v) { set(k, v ? "1" : "0"); }
void save() {
  if (!kvDirty || test) return;
  std::string s;
  for (auto& p : kv) {
    s += p.first; s += '=';
    for (char c : p.second) { if (c == '\n') s += "\\n"; else if (c == '\\') s += "\\\\"; else s += c; }
    s += '\n';
  }
  std::string tmp = prefDirS + "settings.tmp";
  if (writeFile(tmp, s.data(), s.size())) { SDL_RenamePath(tmp.c_str(), (prefDirS + "settings.txt").c_str()); kvDirty = false; }
}
}  // namespace store

// ------------------------------------------------------------------ files
bool readFile(const std::string& p, std::vector<uint8_t>& out) {
  SDL_IOStream* io = SDL_IOFromFile(p.c_str(), "rb");
  if (!io) return false;
  Sint64 n = SDL_GetIOSize(io);
  if (n < 0) { SDL_CloseIO(io); return false; }
  out.resize((size_t)n);
  size_t got = n ? SDL_ReadIO(io, out.data(), (size_t)n) : 0;
  SDL_CloseIO(io);
  return got == (size_t)n;
}
bool readText(const std::string& p, std::string& out) {
  std::vector<uint8_t> b;
  if (!readFile(p, b)) return false;
  out.assign(b.begin(), b.end());
  return true;
}
bool writeFile(const std::string& p, const void* d, size_t n) {
  SDL_IOStream* io = SDL_IOFromFile(p.c_str(), "wb");
  if (!io) return false;
  bool ok = SDL_WriteIO(io, d, n) == n;
  return SDL_CloseIO(io) && ok;
}
std::string baseName(const std::string& p) { size_t s = p.find_last_of("/\\"); return s == std::string::npos ? p : p.substr(s + 1); }
std::string extLower(const std::string& p) {
  std::string b = baseName(p); size_t d = b.rfind('.');
  if (d == std::string::npos) return "";
  std::string e = b.substr(d + 1);
  for (auto& c : e) c = (char)tolower((unsigned char)c);
  return e;
}
void openUrl(const std::string& u) { SDL_OpenURL(u.c_str()); }

namespace {
struct DlgCtx { std::function<void(std::vector<std::string>)> cb; std::string key; std::vector<SDL_DialogFileFilter> f; std::vector<std::string> keep; };
void SDLCALL dlgDone(void* ud, const char* const* list, int) {
  DlgCtx* c = (DlgCtx*)ud;
  std::vector<std::string> r;
  if (list) for (int i = 0; list[i]; i++) r.push_back(list[i]);
  runOnMain([c, r]() {
    if (!r.empty() && !c->key.empty()) {
      std::string d = r[0]; size_t s = d.find_last_of("/\\");
      if (s != std::string::npos) store::set("dir." + c->key, d.substr(0, s));
    }
    c->cb(r); delete c;
  });
}
DlgCtx* mkCtx(const std::vector<Filter>& f, const std::string& key) {
  DlgCtx* c = new DlgCtx; c->key = key;
  for (auto& x : f) c->f.push_back({ x.name, x.pattern });
  return c;
}
std::string startDir(const std::string& key, const std::string& name = "") {
  std::string d = key.empty() ? "" : store::get("dir." + key);
  if (d.empty()) return name;
  return name.empty() ? d : d + "/" + name;
}
}
void openFile(const std::vector<Filter>& f, std::function<void(std::vector<std::string>)> cb, bool many, const std::string& key) {
  DlgCtx* c = mkCtx(f, key); c->cb = cb;
  c->keep.push_back(startDir(key));
  SDL_ShowOpenFileDialog(dlgDone, c, win, c->f.data(), (int)c->f.size(), c->keep[0].empty() ? nullptr : c->keep[0].c_str(), many);
}
void saveFile(const std::vector<Filter>& f, const std::string& name, std::function<void(std::string)> cb, const std::string& key) {
  DlgCtx* c = mkCtx(f, key);
  c->cb = [cb](std::vector<std::string> r) { cb(r.empty() ? "" : r[0]); };
  c->keep.push_back(startDir(key, name));
  SDL_ShowSaveFileDialog(dlgDone, c, win, c->f.data(), (int)c->f.size(), c->keep[0].empty() ? nullptr : c->keep[0].c_str());
}
void openFolder(std::function<void(std::string)> cb, const std::string& key) {
  DlgCtx* c = mkCtx({}, key);
  c->cb = [cb](std::vector<std::string> r) { cb(r.empty() ? "" : r[0]); };
  c->keep.push_back(startDir(key));
  SDL_ShowOpenFolderDialog(dlgDone, c, win, c->keep[0].empty() ? nullptr : c->keep[0].c_str(), false);
}

// ------------------------------------------------------------------ textures
void Texture::update(const uint32_t* px, int w_, int h_, int stride, bool premul, bool nearest) {
  if (!tex || w != w_ || h != h_) {
    release();
    SDL_Texture* t = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STATIC, w_, h_);
    if (!t) return;
    tex = t; w = w_; h = h_;
  }
  SDL_Texture* t = (SDL_Texture*)tex;
  SDL_SetTextureBlendMode(t, premul ? SDL_BLENDMODE_BLEND_PREMULTIPLIED : SDL_BLENDMODE_BLEND);
  SDL_SetTextureScaleMode(t, nearest ? SDL_SCALEMODE_NEAREST : SDL_SCALEMODE_LINEAR);
  this->nearest = nearest;
  SDL_UpdateTexture(t, nullptr, px, stride);
}
void addImage(ImDrawList* dl, const Texture& t, ImVec2 a, ImVec2 b, ImVec2 uv0, ImVec2 uv1) {
  if (!t.tex) return;
  ImGuiPlatformIO& pio = ImGui::GetPlatformIO();
  if (t.nearest && pio.DrawCallback_SetSamplerNearest) dl->AddCallback(pio.DrawCallback_SetSamplerNearest, nullptr);
  dl->AddImage(t.ref(), a, b, uv0, uv1);
  if (t.nearest && pio.DrawCallback_SetSamplerLinear) dl->AddCallback(pio.DrawCallback_SetSamplerLinear, nullptr);
}
void Texture::release() { if (tex) SDL_DestroyTexture((SDL_Texture*)tex); tex = nullptr; w = h = 0; }
Texture::~Texture() { if (tex && ren) release(); }

namespace {
struct Offscreen { int w, h; std::function<void(ImDrawList*)> draw; std::function<void(const uint32_t*, int, int)> done; };
std::vector<Offscreen> offscreen;
ImDrawList* buildList(int w, int h, const std::function<void(ImDrawList*)>& draw) {
  ImDrawList* dl = IM_NEW(ImDrawList)(ImGui::GetDrawListSharedData());
  dl->_ResetForNewFrame();
  dl->_SetPixelDensity(1.0f);
  dl->Flags = ImDrawListFlags_AntiAliasedLines | ImDrawListFlags_AntiAliasedLinesUseTex | ImDrawListFlags_AntiAliasedFill | ImDrawListFlags_AllowVtxOffset;
  dl->PushTexture(ImGui::GetIO().Fonts->TexRef);
  dl->PushClipRect(ImVec2(0, 0), ImVec2((float)w, (float)h));
  draw(dl);
  dl->PopClipRect();
  dl->PopTexture();
  return dl;
}
}
void renderOffscreen(int w, int h, std::function<void(ImDrawList*)> draw, std::function<void(const uint32_t*, int, int)> done) {
  // a first pass now bakes the glyphs it needs into the font atlas (which the frame then uploads);
  // the picture itself is built after the frame, with the final atlas
  IM_DELETE(buildList(w, h, draw));
  offscreen.push_back({ w, h, draw, done });
  busyFrames = std::max(busyFrames, 1);
}
// after the frame was rendered (the font atlas holds every glyph used now)
static void flushOffscreen(ImDrawData* main) {
  if (offscreen.empty()) return;
  auto jobs = std::move(offscreen); offscreen.clear();
  for (auto& j : jobs) {
    ImDrawList* dl = buildList(j.w, j.h, j.draw);
    SDL_Texture* t = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_TARGET, j.w, j.h);
    std::vector<uint32_t> px;
    if (t) {
      SDL_Texture* old = SDL_GetRenderTarget(ren);
      float sx = 1, sy = 1; SDL_GetRenderScale(ren, &sx, &sy);
      SDL_SetRenderTarget(ren, t);
      SDL_SetRenderScale(ren, 1, 1);
      SDL_SetRenderDrawColor(ren, 255, 255, 255, 255);
      SDL_RenderClear(ren);
      ImDrawData dd;
      dd.Valid = true; dd.CmdListsCount = 1; dd.CmdLists.push_back(dl);
      dd.TotalIdxCount = dl->IdxBuffer.Size; dd.TotalVtxCount = dl->VtxBuffer.Size;
      dd.DisplayPos = ImVec2(0, 0); dd.DisplaySize = ImVec2((float)j.w, (float)j.h); dd.FramebufferScale = ImVec2(1, 1);
      dd.Textures = main->Textures; dd.OwnerViewport = main->OwnerViewport;
      ImGui_ImplSDLRenderer3_RenderDrawData(&dd, ren);
      SDL_Surface* s = SDL_RenderReadPixels(ren, nullptr);
      if (s) {
        SDL_Surface* c = SDL_ConvertSurface(s, SDL_PIXELFORMAT_ABGR8888);
        if (c) { px.resize((size_t)j.w * j.h); for (int y = 0; y < j.h; y++) memcpy(&px[(size_t)y * j.w], (uint8_t*)c->pixels + (size_t)y * c->pitch, (size_t)j.w * 4); SDL_DestroySurface(c); }
        SDL_DestroySurface(s);
      }
      SDL_SetRenderTarget(ren, old);
      SDL_SetRenderScale(ren, sx, sy);
      SDL_DestroyTexture(t);
    }
    IM_DELETE(dl);
    if (j.done) j.done(px.empty() ? nullptr : px.data(), j.w, j.h);
  }
}

bool savePng(const std::string& path, const uint32_t* px, int w, int h, int stride) {
  return stbi_write_png(path.c_str(), w, h, 4, px, stride) != 0;
}

// ------------------------------------------------------------------ theme
static void applyTheme() {
  bool dark = themeMode == 2 || (themeMode == 0 && SDL_GetSystemTheme() == SDL_SYSTEM_THEME_DARK);
  auto C32 = [](unsigned rgb, int a = 255) { return IM_COL32((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255, a); };
  th.dark = dark;
  if (!dark) {   // colours of wagiminator.github.io
    th.bg = C32(0xf4f4f9); th.surface = C32(0xffffff); th.surface2 = C32(0xf0f1f5); th.ink = C32(0x2b2f36);
    th.inkSoft = C32(0x5d6470); th.line = C32(0xdcdde6); th.brand = C32(0x00509e); th.accent = C32(0x1f6fb2);
    th.accentDark = C32(0x17578d); th.ok = C32(0x2e7d32); th.warn = C32(0x9a6400); th.bad = C32(0xb3261e);
    th.badBg = C32(0xfdf0ef); th.code = C32(0xeceef4); th.sel = C32(0xe3eefa);
  } else {
    th.bg = C32(0x16181d); th.surface = C32(0x20232a); th.surface2 = C32(0x2a2e37); th.ink = C32(0xe4e6eb);
    th.inkSoft = C32(0x9aa1ad); th.line = C32(0x363a45); th.brand = C32(0x7db4f0); th.accent = C32(0x4a94dc);
    th.accentDark = C32(0x3a7cc0); th.ok = C32(0x66bb6a); th.warn = C32(0xe0a83c); th.bad = C32(0xef6b60);
    th.badBg = C32(0x3a2222); th.code = C32(0x2c3038); th.sel = C32(0x23364d);
  }
  ImGuiStyle& s = ImGui::GetStyle();
  s = ImGuiStyle();
  s.WindowRounding = 6; s.ChildRounding = 8; s.FrameRounding = 5; s.PopupRounding = 6; s.ScrollbarRounding = 6;
  s.GrabRounding = 4; s.TabRounding = 5; s.WindowBorderSize = 0; s.ChildBorderSize = 0; s.FrameBorderSize = 1;
  s.PopupBorderSize = 1; s.FramePadding = ImVec2(8, 5); s.ItemSpacing = ImVec2(10, 7); s.ItemInnerSpacing = ImVec2(6, 5);
  s.WindowPadding = ImVec2(14, 12); s.ScrollbarSize = 13; s.GrabMinSize = 12; s.CellPadding = ImVec2(8, 4);
  s.SeparatorTextBorderSize = 2; s.IndentSpacing = 18; s.TabBarBorderSize = 2;
  ImVec4* c = s.Colors;
  ImVec4 ink = col4(th.ink), soft = col4(th.inkSoft), surf = col4(th.surface), bg = col4(th.bg), line = col4(th.line);
  ImVec4 acc = col4(th.accent), s2 = col4(th.surface2);
  auto A = [](ImVec4 v, float a) { v.w = a; return v; };
  c[ImGuiCol_Text] = ink; c[ImGuiCol_TextDisabled] = soft; c[ImGuiCol_WindowBg] = bg; c[ImGuiCol_ChildBg] = A(surf, 0);
  c[ImGuiCol_PopupBg] = surf; c[ImGuiCol_Border] = line; c[ImGuiCol_BorderShadow] = A(ink, 0);
  c[ImGuiCol_FrameBg] = surf; c[ImGuiCol_FrameBgHovered] = dark ? s2 : col4(0xfffaf5f0); c[ImGuiCol_FrameBgActive] = col4(th.sel);
  c[ImGuiCol_TitleBg] = bg; c[ImGuiCol_TitleBgActive] = bg; c[ImGuiCol_TitleBgCollapsed] = bg;
  c[ImGuiCol_MenuBarBg] = surf; c[ImGuiCol_ScrollbarBg] = A(bg, 0); c[ImGuiCol_ScrollbarGrab] = A(soft, 0.35f);
  c[ImGuiCol_ScrollbarGrabHovered] = A(soft, 0.55f); c[ImGuiCol_ScrollbarGrabActive] = A(soft, 0.75f);
  c[ImGuiCol_CheckMark] = acc; c[ImGuiCol_SliderGrab] = acc; c[ImGuiCol_SliderGrabActive] = col4(th.accentDark);
  c[ImGuiCol_Button] = s2; c[ImGuiCol_ButtonHovered] = col4(th.sel); c[ImGuiCol_ButtonActive] = A(acc, 0.35f);
  c[ImGuiCol_Header] = col4(th.sel); c[ImGuiCol_HeaderHovered] = A(acc, dark ? 0.30f : 0.16f); c[ImGuiCol_HeaderActive] = A(acc, 0.28f);
  c[ImGuiCol_Separator] = line; c[ImGuiCol_SeparatorHovered] = acc; c[ImGuiCol_SeparatorActive] = acc;
  c[ImGuiCol_ResizeGrip] = A(acc, 0.2f); c[ImGuiCol_ResizeGripHovered] = A(acc, 0.5f); c[ImGuiCol_ResizeGripActive] = acc;
  c[ImGuiCol_Tab] = A(surf, 0); c[ImGuiCol_TabHovered] = col4(th.sel); c[ImGuiCol_TabSelected] = A(surf, 0);
  c[ImGuiCol_TabSelectedOverline] = acc; c[ImGuiCol_TabDimmed] = A(surf, 0); c[ImGuiCol_TabDimmedSelected] = A(surf, 0);
  c[ImGuiCol_PlotLines] = acc; c[ImGuiCol_PlotHistogram] = acc;
  c[ImGuiCol_TableHeaderBg] = s2; c[ImGuiCol_TableBorderStrong] = line; c[ImGuiCol_TableBorderLight] = A(line, 0.7f);
  c[ImGuiCol_TableRowBg] = A(surf, 0); c[ImGuiCol_TableRowBgAlt] = A(s2, 0.55f);
  c[ImGuiCol_TextSelectedBg] = A(acc, 0.3f); c[ImGuiCol_NavCursor] = col4(0xff00a4f0);
  c[ImGuiCol_ModalWindowDimBg] = ImVec4(0.08f, 0.1f, 0.14f, 0.35f);
  s.ScaleAllSizes(uiScale);
  s.FontScaleDpi = uiScale;
#ifdef PT_IMPLOT
  ImPlotStyle& ps = ImPlot::GetStyle();
  ps = ImPlotStyle();
  if (dark) ImPlot::StyleColorsDark(); else ImPlot::StyleColorsLight();
  ps.Colors[ImPlotCol_PlotBg] = col4(th.surface); ps.Colors[ImPlotCol_FrameBg] = A(surf, 0);
  ps.Colors[ImPlotCol_AxisGrid] = A(soft, 0.25f);
#endif
}
static void setTheme(int m) { themeMode = m; store::setNum("app.theme", m); applyTheme(); }

// ------------------------------------------------------------------ fonts
static void loadFonts() {
  ImGuiIO& io = ImGui::GetIO();
  io.Fonts->Clear();
  static const ImWchar sym[] = { 0x0370, 0x03FF, 0x2010, 0x22FF, 0x2300, 0x23FF, 0x2460, 0x27BF, 0x2B00, 0x2BFF, 0 };
  auto add = [&](const char* file, const char* fb) -> ImFont* {
    ImFontConfig cfg; cfg.OversampleH = 2; cfg.OversampleV = 1;
    ImFont* f = io.Fonts->AddFontFromFileTTF(dataPath(std::string("fonts/") + file).c_str(), fontSize, &cfg);
    if (!f) { f = io.Fonts->AddFontDefault(); return f; }
    ImFontConfig m; m.MergeMode = true; m.GlyphRanges = sym;
    io.Fonts->AddFontFromFileTTF(dataPath(std::string("fonts/") + fb).c_str(), fontSize, &m);
    return f;
  };
  fontReg = add("Chivo-Regular.ttf", "DejaVuSans-Sym.ttf");
  fontBold = add("Chivo-Bold.ttf", "DejaVuSans-Bold-Sym.ttf");
  fontMono = add("DejaVuSansMono.ttf", "DejaVuSans-Sym.ttf");
  io.FontDefault = fontReg;
}

static void setIcon() {
  int w, h, n;
  unsigned char* px = stbi_load(dataPath("icon.png").c_str(), &w, &h, &n, 4);
  if (!px) return;
  SDL_Surface* s = SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_ABGR8888, px, w * 4);
  if (s) { SDL_SetWindowIcon(win, s); SDL_DestroySurface(s); }
  stbi_image_free(px);
}

// ------------------------------------------------------------------ chrome: menus, status bar, dialogs
static void aboutBox() {
  if (aboutOpen) { ImGui::OpenPopup("About"); aboutOpen = false; }
  ImGui::SetNextWindowSize(ImVec2(460 * uiScale, 0));
  if (ImGui::BeginPopupModal("About", nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_AlwaysAutoResize)) {
    ImGui::PushFont(fontBold, 20); ImGui::PushStyleColor(ImGuiCol_Text, col4(th.brand));
    ImGui::TextUnformatted(C->title); ImGui::PopStyleColor(); ImGui::PopFont();
    ImGui::TextDisabled("Version %s", C->version);
    ImGui::Spacing();
    ui::rich(C->about);
    ImGui::Spacing();
    ui::rich(std::string("Part of the <b>") + C->suite + "</b> by wagiminator: native versions of the browser tools on wagiminator.github.io.");
    ImGui::Spacing();
    std::string repo = std::string("github.com/wagiminator/") + C->suite;
    if (ui::link(repo.c_str())) openUrl("https://" + repo);
    if (ui::link("wagiminator.github.io")) openUrl("https://wagiminator.github.io/");
    ImGui::Spacing();
    ImGui::TextDisabled("License: CC BY-SA 3.0. Built with SDL3, Dear ImGui and other open source");
    ImGui::TextDisabled("libraries (see the README for their licenses).");
    ImGui::Spacing();
    if (ImGui::Button("Close", ImVec2(120 * uiScale, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
  }
  if (msgOpen) { ImGui::OpenPopup("##msg"); msgOpen = false; }
  ImGui::SetNextWindowSize(ImVec2(480 * uiScale, 0));
  if (ImGui::BeginPopupModal("##msg", nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_AlwaysAutoResize)) {
    ImGui::PushFont(fontBold, 17); ImGui::TextUnformatted(msgTitle.c_str()); ImGui::PopFont();
    ImGui::Spacing(); ui::rich(msgText); ImGui::Spacing();
    if (ImGui::Button("OK", ImVec2(120 * uiScale, 0)) || ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
  }
  if (cfOpen) { ImGui::OpenPopup("##confirm"); cfOpen = false; }
  ImGui::SetNextWindowSize(ImVec2(440 * uiScale, 0));
  if (ImGui::BeginPopupModal("##confirm", nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_AlwaysAutoResize)) {
    ImGui::PushFont(fontBold, 17); ImGui::TextUnformatted(cfTitle.c_str()); ImGui::PopFont();
    ImGui::Spacing(); ui::rich(cfText); ImGui::Spacing();
    if (ui::button(cfOk.c_str(), true, 120 * uiScale) || ImGui::IsKeyPressed(ImGuiKey_Enter)) { ImGui::CloseCurrentPopup(); if (cfFn) cfFn(); cfFn = nullptr; }
    ImGui::SameLine();
    if (ui::button("Cancel", false, 120 * uiScale) || ImGui::IsKeyPressed(ImGuiKey_Escape)) { ImGui::CloseCurrentPopup(); cfFn = nullptr; }
    ImGui::EndPopup();
  }
  if (helpOpen) { ImGui::OpenPopup("Quick guide"); helpOpen = false; }
  ImGuiViewport* vp = ImGui::GetMainViewport();
  ImGui::SetNextWindowSize(ImVec2(std::min(720 * uiScale, vp->Size.x - 60), std::min(620 * uiScale, vp->Size.y - 80)), ImGuiCond_Appearing);
  bool open = true;
  if (ImGui::BeginPopupModal("Quick guide", &open, 0)) {
    T->help();
    ImGui::EndPopup();
  }
}

static void menuBar() {
  if (!ImGui::BeginMenuBar()) return;
  if (ImGui::BeginMenu("File")) {
    T->menuFile();
    if (ImGui::MenuItem("Quit", "Ctrl+Q")) requestQuit();
    ImGui::EndMenu();
  }
  T->menus();
  if (ImGui::BeginMenu("View")) {
    if (ImGui::BeginMenu("Theme")) {
      if (ImGui::MenuItem("Like the system", nullptr, themeMode == 0)) setTheme(0);
      if (ImGui::MenuItem("Light", nullptr, themeMode == 1)) setTheme(1);
      if (ImGui::MenuItem("Dark", nullptr, themeMode == 2)) setTheme(2);
      ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Text size")) {
      const float sz[] = { 0.85f, 1.0f, 1.15f, 1.3f, 1.5f };
      const char* nm[] = { "Small", "Normal", "Large", "Larger", "Largest" };
      float cur = (float)store::getNum("app.textScale", 1.0);
      for (int i = 0; i < 5; i++) if (ImGui::MenuItem(nm[i], nullptr, std::fabs(cur - sz[i]) < 0.01f)) {
        store::setNum("app.textScale", sz[i]); uiScale = dpiScale * sz[i]; applyTheme();
      }
      ImGui::EndMenu();
    }
    if (ImGui::MenuItem("Full screen", "F11", fullscreen)) toggleFullscreen();
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu("Help")) {
    if (ImGui::MenuItem("Quick guide", "F1")) helpOpen = true;
    if (ImGui::MenuItem("Browser version")) openUrl(std::string("https://wagiminator.github.io/apps/") + C->id + "/");
    ImGui::Separator();
    if (ImGui::MenuItem("About")) aboutOpen = true;
    ImGui::EndMenu();
  }
  ImGui::EndMenuBar();
}

static void statusBar(float h) {
  ImGuiViewport* vp = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x, vp->WorkPos.y + vp->WorkSize.y - h));
  ImGui::SetNextWindowSize(ImVec2(vp->WorkSize.x, h));
  ImGui::PushStyleColor(ImGuiCol_WindowBg, col4(th.surface));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12 * uiScale, 3 * uiScale));
  ImGui::Begin("##status", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
               ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNav);
  ImGui::GetWindowDrawList()->AddLine(ImGui::GetWindowPos(), ImVec2(ImGui::GetWindowPos().x + vp->WorkSize.x, ImGui::GetWindowPos().y), th.line);
  ImGui::AlignTextToFramePadding();
  ImGui::PushStyleColor(ImGuiCol_Text, col4(th.inkSoft));
  double age = now() - toastT;
  if (age < 6) {
    ImGui::PushStyleColor(ImGuiCol_Text, col4(toastErr ? th.bad : th.ok));
    ImGui::TextUnformatted(toastMsg.c_str());
    ImGui::PopStyleColor();
  } else T->status();
  ImGui::PopStyleColor();
  ImGui::End();
  ImGui::PopStyleVar();
  ImGui::PopStyleColor();
}

static void drawFrame() {
  ImGuiViewport* vp = ImGui::GetMainViewport();
  float sh = chrome ? ImGui::GetFrameHeight() + 6 * uiScale : 0;
  ImGui::SetNextWindowPos(vp->WorkPos);
  ImGui::SetNextWindowSize(ImVec2(vp->WorkSize.x, vp->WorkSize.y - sh));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  ImGui::Begin("##main", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | (chrome ? ImGuiWindowFlags_MenuBar : 0) |
               ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoScrollbar |
               ImGuiWindowFlags_NoScrollWithMouse);
  ImGui::PopStyleVar();
  if (chrome) {
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(10 * uiScale, 6 * uiScale));
    menuBar();
    ImGui::PopStyleVar();
  }
  T->frame();
  aboutBox();
  ImGui::End();
  if (chrome) statusBar(sh);
}

// ------------------------------------------------------------------ main loop
static void handleKeys() {
  ImGuiIO& io = ImGui::GetIO();
  if (ImGui::IsKeyPressed(ImGuiKey_F11, false) && !T->ownsKey(ImGuiKey_F11)) toggleFullscreen();
  if (ImGui::IsKeyPressed(ImGuiKey_F1, false) && !T->ownsKey(ImGuiKey_F1)) helpOpen = true;
  if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Q, false)) requestQuit();
}

int run(const Config& cfg, Tool& tool, int argc, char** argv) {
  C = &cfg; T = &tool;
  // arguments: --shot file.png [--after N] [--size WxH] [--theme light|dark] [--scale k] plus tool options
  std::vector<std::pair<std::string, std::string>> targs;
  std::string openArg;
  float forceScale = 0;
  for (int i = 1; i < argc; i++) {
    std::string a = argv[i];
    if (a.rfind("--", 0) == 0) {
      std::string v = (i + 1 < argc && std::string(argv[i + 1]).rfind("--", 0) != 0) ? argv[++i] : "";
      if (a == "--shot") { shotPath = v; test = true; }
      else if (a == "--after") shotAfter = atoi(v.c_str());
      else if (a == "--size") sscanf(v.c_str(), "%dx%d", &testW, &testH);
      else if (a == "--theme") themeMode = v == "dark" ? 2 : 1;
      else if (a == "--scale") forceScale = (float)atof(v.c_str());
      else targs.push_back({ a, v });
    } else openArg = a;
  }
  SDL_SetHint(SDL_HINT_APP_ID, (std::string("io.github.wagiminator.") + cfg.bin).c_str());
  SDL_SetAppMetadata(cfg.title, cfg.version, (std::string("io.github.wagiminator.") + cfg.bin).c_str());
  SDL_SetHint(SDL_HINT_VIDEO_ALLOW_SCREENSAVER, "1");
  SDL_SetHint(SDL_HINT_RENDER_VSYNC, "1");
  if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) { fprintf(stderr, "SDL_Init: %s\n", SDL_GetError()); return 1; }
  t0 = SDL_GetTicksNS();
  findDirs();
  store::load();
  if (!test) themeMode = (int)store::getNum("app.theme", 0);
  wakeEvent = SDL_RegisterEvents(1);

  int w = (int)store::getNum("app.w", cfg.w), h = (int)store::getNum("app.h", cfg.h);
  if (test) { w = testW ? testW : cfg.w; h = testH ? testH : cfg.h; }
  SDL_WindowFlags fl = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_HIDDEN;
  if (!test && store::flag("app.max", false)) fl |= SDL_WINDOW_MAXIMIZED;
  win = SDL_CreateWindow(cfg.title, w, h, fl);
  if (!win) { fprintf(stderr, "window: %s\n", SDL_GetError()); return 1; }
  SDL_SetWindowMinimumSize(win, cfg.minW, cfg.minH);
  ren = SDL_CreateRenderer(win, nullptr);
  if (!ren) { fprintf(stderr, "renderer: %s\n", SDL_GetError()); return 1; }
  SDL_SetRenderVSync(ren, 1);
  setIcon();

  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
#ifdef PT_IMPLOT
  ImPlot::CreateContext();
#endif
  ImGuiIO& io = ImGui::GetIO();
  io.IniFilename = nullptr;
  io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
  io.ConfigWindowsMoveFromTitleBarOnly = true;
  dpiScale = forceScale > 0 ? forceScale : SDL_GetWindowDisplayScale(win);
  if (dpiScale <= 0) dpiScale = 1;
  uiScale = dpiScale * (test ? 1.0f : (float)store::getNum("app.textScale", 1.0));
  ImGui_ImplSDL3_InitForSDLRenderer(win, ren);
  ImGui_ImplSDLRenderer3_Init(ren);
  loadFonts();
  applyTheme();
  tool.init();
  for (auto& a : targs) if (!tool.arg(a.first, a.second)) fprintf(stderr, "unknown option %s\n", a.first.c_str());
  if (!openArg.empty()) tool.drop(openArg);
  SDL_ShowWindow(win);

  std::vector<uint32_t> shot;
  while (running) {
    // sleep until something happens (or a wake-up time / animation needs a frame)
    SDL_Event e;
    bool have;
    if (anim || busyFrames > 0 || test) have = SDL_PollEvent(&e);
    else {
      int ms = 1000;
      if (wakeAt > now()) ms = std::max(1, std::min(ms, (int)((wakeAt - now()) * 1000) + 1));
      have = SDL_WaitEventTimeout(&e, ms);
    }
    while (have) {
      ImGui_ImplSDL3_ProcessEvent(&e);
      switch (e.type) {
        case SDL_EVENT_QUIT: requestQuit(); break;
        case SDL_EVENT_WINDOW_CLOSE_REQUESTED: if (e.window.windowID == SDL_GetWindowID(win)) requestQuit(); break;
        case SDL_EVENT_DROP_FILE: if (e.drop.data) tool.drop(e.drop.data); break;
        case SDL_EVENT_SYSTEM_THEME_CHANGED: if (themeMode == 0) applyTheme(); break;
        case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED:
          if (forceScale <= 0) {
            dpiScale = SDL_GetWindowDisplayScale(win); if (dpiScale <= 0) dpiScale = 1;
            uiScale = dpiScale * (float)store::getNum("app.textScale", 1.0); applyTheme();
          }
          break;
        default: break;
      }
      busyFrames = std::max(busyFrames, 3);
      have = SDL_PollEvent(&e);
    }
    {
      std::deque<std::function<void()>> q;
      { std::lock_guard<std::mutex> l(qMu); q.swap(queue); }
      for (auto& f : q) { f(); busyFrames = std::max(busyFrames, 2); }
    }
    tool.tick();
    if (wakeAt > 0 && now() >= wakeAt) { wakeAt = 0; busyFrames = std::max(busyFrames, 1); }
    if (!anim && busyFrames <= 0 && !test) continue;
    if (SDL_GetWindowFlags(win) & SDL_WINDOW_MINIMIZED) { if (!anim) busyFrames = 0; SDL_Delay(30); continue; }
    anim = false;
    if (busyFrames > 0) busyFrames--;

    ImGui_ImplSDLRenderer3_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();
    handleKeys();
    drawFrame();
    ImGui::Render();
    SDL_SetRenderScale(ren, io.DisplayFramebufferScale.x, io.DisplayFramebufferScale.y);
    ImVec4 bg = col4(th.bg);
    SDL_SetRenderDrawColorFloat(ren, bg.x, bg.y, bg.z, 1);
    SDL_RenderClear(ren);
    ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), ren);
    flushOffscreen(ImGui::GetDrawData());
    frames++;
    if (test && frames >= shotAfter) {
      SDL_Surface* s = SDL_RenderReadPixels(ren, nullptr);
      if (s) {
        SDL_Surface* c = SDL_ConvertSurface(s, SDL_PIXELFORMAT_ABGR8888);
        if (c) { savePng(shotPath, (const uint32_t*)c->pixels, c->w, c->h, c->pitch); SDL_DestroySurface(c); }
        SDL_DestroySurface(s);
      }
      running = false;
    }
    SDL_RenderPresent(ren);
    if (frames % 120 == 0) store::save();
  }
  if (!test) {
    bool max = (SDL_GetWindowFlags(win) & SDL_WINDOW_MAXIMIZED) != 0;
    store::setFlag("app.max", max);
    if (!max && !fullscreen) { int ww, hh; SDL_GetWindowSize(win, &ww, &hh); store::setNum("app.w", ww); store::setNum("app.h", hh); }
  }
  tool.shutdown();
  store::save();
  ImGui_ImplSDLRenderer3_Shutdown();
  ImGui_ImplSDL3_Shutdown();
#ifdef PT_IMPLOT
  ImPlot::DestroyContext();
#endif
  ImGui::DestroyContext();
  SDL_DestroyRenderer(ren); ren = nullptr;
  SDL_DestroyWindow(win);
  SDL_Quit();
  return 0;
}

}  // namespace app
