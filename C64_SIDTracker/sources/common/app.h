// Shared application shell of the PC tools: window, renderer, Dear ImGui, fonts, theme,
// settings, file dialogs, test mode. Every tool implements app::Tool and calls app::run().
#pragma once
#include <functional>
#include <string>
#include <vector>
#include <cstdint>
#include "imgui.h"

struct SDL_Window;
struct SDL_Renderer;

namespace app {

struct Config {
  const char* id;       // web slug and settings folder: "calculators" (wagiminator.github.io/apps/<id>/)
  const char* exe;      // executable name, data in ../share/<exe>/data when installed
  const char* title;    // window title: "Electronics Calculators"
  const char* bin;      // package name: "Calculators" (portable data folder <bin>-Data)
  const char* version;  // "1.0.0"
  const char* about;    // one line for the About box
  const char* suite = "PC-Tools";   // repository / collection: github.com/wagiminator/<suite>
  int w = 1280, h = 820, minW = 860, minH = 560;
};

struct Tool {
  virtual ~Tool() {}
  virtual void init() {}                          // after the window and fonts exist
  virtual bool arg(const std::string& a, const std::string& v) { (void)a; (void)v; return false; }  // --a v
  virtual void menuFile() {}                      // entries at the top of the File menu
  virtual void menus() {}                         // extra menus between File and View
  virtual void frame() = 0;                       // the whole tool UI below the menu bar
  virtual void status() {}                        // text of the status bar (left side)
  virtual void drop(const std::string& path) { (void)path; }  // file dropped on the window
  virtual void tick() {}                          // every loop, also without drawing (device polling)
  virtual void shutdown() {}
  virtual void help() {}                          // contents of Help > Quick guide
  // asked before the program closes; return false to keep it open (e.g. ask about unsaved changes and call app::quit() later)
  virtual bool canClose() { return true; }
  virtual bool ownsKey(int key) { (void)key; return false; }   // true: the tool uses this key (ImGuiKey) itself, e.g. F1 or F11
};

int run(const Config& cfg, Tool& tool, int argc, char** argv);

// ---- redraw control (the loop sleeps while nothing happens)
void wake();                  // thread safe: draw a new frame soon
void animate();               // keep drawing at the display rate during this frame
void wakeAfter(double sec);   // draw again after sec seconds
void quit();                 // closes for good (no canClose question)
void requestQuit();          // asks the tool first (canClose)
bool testMode();              // --shot run without user
double now();                 // seconds since start
int frameNo();

// ---- window
SDL_Window* window();
SDL_Renderer* renderer();
void setTitleSuffix(const std::string& s);  // "Title – suffix"
void toggleFullscreen();
bool isFullscreen();
void setChrome(bool on);    // false: no menu bar and status bar (the tool draws the whole window)

// ---- fonts and theme
extern ImFont* fontReg;
extern ImFont* fontBold;
extern ImFont* fontMono;
extern float fontSize;        // base size (unscaled), 15
struct Theme {
  bool dark;
  ImU32 bg, surface, surface2, ink, inkSoft, line, brand, accent, accentDark, ok, warn, bad, badBg, code, sel;
};
const Theme& theme();
ImVec4 col4(ImU32 c);

// ---- paths and settings (key=value in settings.txt; portable.txt next to the program keeps them in <bin>-Data)
std::string exeDir();
std::string dataPath(const std::string& rel);   // data/<rel> next to the program or in ../share/<id>/data
std::string prefDir();
namespace store {
std::string get(const std::string& key, const std::string& def = "");
double getNum(const std::string& key, double def);
bool flag(const std::string& key, bool def);
void set(const std::string& key, const std::string& v);
void setNum(const std::string& key, double v);
void setFlag(const std::string& key, bool v);
void save();
}

// ---- files
struct Filter { const char* name; const char* pattern; };   // {"Gerber files", "gbr;gtl;gbl;zip"}
// native dialogs; the callback runs on the main thread, path empty = cancelled
void openFile(const std::vector<Filter>& f, std::function<void(std::vector<std::string>)> cb, bool many = false,
              const std::string& key = "");
void saveFile(const std::vector<Filter>& f, const std::string& name, std::function<void(std::string)> cb,
              const std::string& key = "");
void openFolder(std::function<void(std::string)> cb, const std::string& key = "");
bool readFile(const std::string& path, std::vector<uint8_t>& out);
bool readText(const std::string& path, std::string& out);
bool writeFile(const std::string& path, const void* data, size_t n);
inline bool writeText(const std::string& path, const std::string& s) { return writeFile(path, s.data(), s.size()); }
std::string baseName(const std::string& path);
std::string extLower(const std::string& path);   // "gbr" without dot
void openUrl(const std::string& url);
void runOnMain(std::function<void()> fn);       // thread safe

// ---- messages
void toast(const std::string& msg, bool error = false);   // short note in the status bar
void message(const std::string& title, const std::string& text);  // modal box
void confirm(const std::string& title, const std::string& text, const std::string& ok, std::function<void()> onOk);  // OK / Cancel

// ---- textures from RGBA8 pixels (premultiplied=false)
struct Texture {
  void* tex = nullptr; int w = 0, h = 0; bool nearest = false;
  void update(const uint32_t* rgba, int w, int h, int stride, bool premul = false, bool nearest = false);
  void release();
  ImTextureRef ref() const { return ImTextureRef((ImTextureID)(intptr_t)tex); }
  ~Texture();
};

// draws a texture with its own filter (nearest for pixel art); ImDrawList::AddImage alone always filters linearly
void addImage(ImDrawList* dl, const Texture& t, ImVec2 a, ImVec2 b, ImVec2 uv0 = ImVec2(0, 0), ImVec2 uv1 = ImVec2(1, 1));
// draw into a picture of w × h pixels with ImDrawList calls (same fonts as the UI); the callback gets the pixels
// (RGBA8, R in the low byte) on the main thread after the frame. Use for "Save as picture" of charts.
void renderOffscreen(int w, int h, std::function<void(ImDrawList*)> draw, std::function<void(const uint32_t* px, int w, int h)> done);

// screenshot request for the test mode and for "Save view"
bool savePng(const std::string& path, const uint32_t* rgba, int w, int h, int stride);

}  // namespace app
