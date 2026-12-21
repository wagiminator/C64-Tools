#include "c64host.h"
#include "imgui_internal.h"
#include <algorithm>
#include <cmath>

namespace c64h {

// ---------------------------------------------------------------- keyboard
static const std::map<uint32_t, KeyMap>& charMap() {
  static const std::map<uint32_t, KeyMap> m = {
    { '!', { "1", 1 } }, { '"', { "2", 1 } }, { '#', { "3", 1 } }, { '$', { "4", 1 } }, { '%', { "5", 1 } }, { '&', { "6", 1 } }, { '\'', { "7", 1 } },
    { '(', { "8", 1 } }, { ')', { "9", 1 } }, { '+', { "PLUS", 0 } }, { '-', { "MINUS", 0 } }, { '*', { "ASTERISK", 0 } }, { '/', { "SLASH", 0 } },
    { '=', { "EQUALS", 0 } }, { ':', { "COLON", 0 } }, { ';', { "SEMICOLON", 0 } }, { ',', { "COMMA", 0 } }, { '.', { "PERIOD", 0 } },
    { '@', { "AT", 0 } }, { 0xA3, { "POUND", 0 } }, { '^', { "UP_ARROW", 0 } }, { '[', { "COLON", 1 } }, { ']', { "SEMICOLON", 1 } },
    { '<', { "COMMA", 1 } }, { '>', { "PERIOD", 1 } }, { '?', { "SLASH", 1 } }, { ' ', { "SPACE", -1 } }, { '`', { "LEFT_ARROW", 0 } },
    { '_', { "LEFT_ARROW", 0 } }, { '\\', { "POUND", 0 } }, { 0x3C0, { "UP_ARROW", 1 } }, { '|', { "MINUS", 1 } },
  };
  return m;
}
static bool specialKey(int k, KeyMap& m) {
  switch (k) {
    case ImGuiKey_Enter: case ImGuiKey_KeypadEnter: m = { "RETURN", -1 }; return true;
    case ImGuiKey_Backspace: m = { "DEL", -1 }; return true;
    case ImGuiKey_Delete: m = { "DEL", 0 }; return true;
    case ImGuiKey_Insert: m = { "DEL", 1 }; return true;
    case ImGuiKey_Home: m = { "HOME", -1 }; return true;
    case ImGuiKey_RightArrow: m = { "CRSR_RIGHT", 0 }; return true;
    case ImGuiKey_LeftArrow: m = { "CRSR_RIGHT", 1 }; return true;
    case ImGuiKey_DownArrow: m = { "CRSR_DOWN", 0 }; return true;
    case ImGuiKey_UpArrow: m = { "CRSR_DOWN", 1 }; return true;
    case ImGuiKey_Escape: m = { "RUN_STOP", -1 }; return true;
    case ImGuiKey_Tab: case ImGuiKey_LeftCtrl: m = { "CTRL", -1 }; return true;
    case ImGuiKey_LeftAlt: m = { "CBM", -1 }; return true;
    case ImGuiKey_LeftShift: m = { "LSHIFT", -1 }; return true;
    case ImGuiKey_RightShift: m = { "RSHIFT", -1 }; return true;
    case ImGuiKey_F1: m = { "F1", 0 }; return true;
    case ImGuiKey_F2: m = { "F1", 1 }; return true;
    case ImGuiKey_F3: m = { "F3", 0 }; return true;
    case ImGuiKey_F4: m = { "F3", 1 }; return true;
    case ImGuiKey_F5: m = { "F5", 0 }; return true;
    case ImGuiKey_F6: m = { "F5", 1 }; return true;
    case ImGuiKey_F7: m = { "F7", 0 }; return true;
    case ImGuiKey_F8: m = { "F7", 1 }; return true;
    default: return false;
  }
}
static int joyBitsOf(int mode, int k) {
  if (mode == Keyboard::NUMPAD) switch (k) {
    case ImGuiKey_Keypad8: return 1; case ImGuiKey_Keypad2: return 2; case ImGuiKey_Keypad4: return 4; case ImGuiKey_Keypad6: return 8;
    case ImGuiKey_Keypad7: return 5; case ImGuiKey_Keypad9: return 9; case ImGuiKey_Keypad1: return 6; case ImGuiKey_Keypad3: return 10;
    case ImGuiKey_Keypad0: case ImGuiKey_Keypad5: case ImGuiKey_KeypadDecimal: return 16;
  }
  if (mode == Keyboard::CURSOR) switch (k) {
    case ImGuiKey_UpArrow: return 1; case ImGuiKey_DownArrow: return 2; case ImGuiKey_LeftArrow: return 4; case ImGuiKey_RightArrow: return 8; case ImGuiKey_Space: return 16;
  }
  if (mode == Keyboard::WASD) switch (k) {
    case ImGuiKey_W: return 1; case ImGuiKey_S: return 2; case ImGuiKey_A: return 4; case ImGuiKey_D: return 8; case ImGuiKey_LeftShift: return 16;
  }
  return 0;
}
// the character of a key on a US keyboard (when the system sends no text for it)
static uint32_t usChar(int k, bool shift) {
  if (k >= ImGuiKey_A && k <= ImGuiKey_Z) return (uint32_t)((shift ? 'A' : 'a') + (k - ImGuiKey_A));
  if (k >= ImGuiKey_0 && k <= ImGuiKey_9) { static const char* S = ")!@#$%^&*("; int d = k - ImGuiKey_0; return shift ? (uint32_t)S[d] : (uint32_t)('0' + d); }
  if (k >= ImGuiKey_Keypad0 && k <= ImGuiKey_Keypad9) return (uint32_t)('0' + (k - ImGuiKey_Keypad0));
  switch (k) {
    case ImGuiKey_Space: return ' ';
    case ImGuiKey_Apostrophe: return shift ? '"' : '\'';
    case ImGuiKey_Comma: return shift ? '<' : ',';
    case ImGuiKey_Minus: return shift ? '_' : '-';
    case ImGuiKey_Period: return shift ? '>' : '.';
    case ImGuiKey_Slash: return shift ? '?' : '/';
    case ImGuiKey_Semicolon: return shift ? ':' : ';';
    case ImGuiKey_Equal: return shift ? '+' : '=';
    case ImGuiKey_LeftBracket: return shift ? '{' : '[';
    case ImGuiKey_Backslash: return shift ? '|' : '\\';
    case ImGuiKey_RightBracket: return shift ? '}' : ']';
    case ImGuiKey_GraveAccent: return shift ? '~' : '`';
    case ImGuiKey_KeypadDecimal: return '.';
    case ImGuiKey_KeypadDivide: return '/';
    case ImGuiKey_KeypadMultiply: return '*';
    case ImGuiKey_KeypadSubtract: return '-';
    case ImGuiKey_KeypadAdd: return '+';
    case ImGuiKey_KeypadEqual: return '=';
  }
  return 0;
}
static bool mapChar(uint32_t ch, KeyMap& m) {
  if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z')) { m = { std::string(1, (char)toupper((int)ch)), -1 }; return true; }
  if (ch >= '0' && ch <= '9') { m = { std::string(1, (char)ch), -1 }; return true; }
  auto it = charMap().find(ch);
  if (it == charMap().end()) return false;
  m = it->second;
  return true;
}
static bool isModifierName(const std::string& k) { return k == "LSHIFT" || k == "RSHIFT" || k == "CTRL" || k == "CBM"; }

void Keyboard::apply(C64& c) {
  c.releaseAllKeys();
  bool force = false, off = false;
  for (auto& [code, k] : state) {
    if (k.key == "LSHIFT" || k.key == "RSHIFT") continue;
    c.key(k.key, true);
    if (k.shift == 1) force = true;
    if (k.shift == 0) off = true;
  }
  for (auto& n : screenKeys) if (n != "RESTORE") c.key(n, true);
  bool lshift = state.count(ImGuiKey_LeftShift) && !off, rshift = state.count(ImGuiKey_RightShift) && !off;
  if (force) lshift = true;
  if (lshift) c.key("LSHIFT", true);
  if (rshift) c.key("RSHIFT", true);
}
void Keyboard::process(C64& c) {
  if (wait > 0) { wait--; return; }
  while (!queue.empty()) {
    Ev ev = queue.front();
    queue.pop_front();
    if (ev.down) state[ev.code] = ev.map; else state.erase(ev.code);
    apply(c);
    if (ev.down && !isModifierName(ev.map.key)) { wait = 2; return; }
    if (!ev.down) { wait = 1; return; }
  }
}
void Keyboard::clear(C64* c) {
  state.clear(); queue.clear(); joyKeys.clear(); wait = 0;
  if (c) apply(*c);
}
int Keyboard::joyBits() const { int b = 0; for (auto& j : joyKeys) b |= j.second; return b; }

void Keyboard::feed(C64& c, const std::vector<int>& skip) {
  ImGuiIO& io = ImGui::GetIO();
  std::deque<uint32_t> chars;
  for (ImWchar w : io.InputQueueCharacters) chars.push_back((uint32_t)w);
  io.InputQueueCharacters.resize(0);
  auto takeChar = [&](uint32_t expect) {
    if (chars.empty()) return (uint32_t)0;
    if (expect) { auto it = std::find(chars.begin(), chars.end(), expect); if (it != chars.end()) { chars.erase(it); return expect; } }
    uint32_t ch = chars.front(); chars.pop_front(); return ch;
  };
  bool shift = io.KeyShift;
  for (int k = ImGuiKey_NamedKey_BEGIN; k < ImGuiKey_NamedKey_END; k++) {
    if (k >= ImGuiKey_MouseLeft && k <= ImGuiKey_MouseWheelY) continue;
    if (k >= ImGuiKey_GamepadStart && k <= ImGuiKey_GamepadRStickDown) continue;
    bool skipped = std::find(skip.begin(), skip.end(), k) != skip.end();
    if (ImGui::IsKeyPressed((ImGuiKey)k, false)) {
      if (skipped) continue;
      if (k == ImGuiKey_PageUp) { c.restoreKey(true); continue; }
      int jb = joyBitsOf(joyMode, k);
      if (jb) { joyKeys[k] = jb; uint32_t e = usChar(k, false); if (e) takeChar(e); continue; }
      if ((io.KeyCtrl && k != ImGuiKey_LeftCtrl && k != ImGuiKey_RightCtrl && k != ImGuiKey_Tab) || io.KeySuper) continue;
      KeyMap m;
      bool have = specialKey(k, m);
      if (!have) {
        uint32_t expect = usChar(k, shift);
        if (!expect && !(k == ImGuiKey_GraveAccent)) continue;   // a key without a character (lock keys, ...)
        uint32_t ch = takeChar(expect);
        if (!ch) ch = expect;
        have = mapChar(ch, m);
        if (!have && k == ImGuiKey_GraveAccent) { m = { "UP_ARROW", 0 }; have = true; }   // dead key ^ on German keyboards
      }
      if (have) queue.push_back({ true, k, m });
    }
    if (ImGui::IsKeyReleased((ImGuiKey)k)) {
      if (k == ImGuiKey_PageUp) { c.restoreKey(false); continue; }
      if (joyKeys.count(k)) { joyKeys.erase(k); continue; }
      bool known = state.count(k) > 0;
      for (auto& q : queue) if (q.code == k) known = true;
      if (known) queue.push_back({ false, k, {} });
    }
  }
}
void Keyboard::typeText(C64& c, const std::string& text) {
  std::string t;
  for (size_t i = 0; i < text.size(); i++) {
    unsigned char ch = text[i];
    if (ch == '\r') continue;
    if (ch >= 0x80) { while (i + 1 < text.size() && ((unsigned char)text[i + 1] & 0xC0) == 0x80) i++; t += '?'; continue; }
    t += (char)ch;
  }
  c.type(t);
}

// ---------------------------------------------------------------- frames and sound
int Pacer::due(double now, int maxFrames) {
  if (last < 0) { last = now; return 0; }
  double dt = std::min(now - last, 0.1);
  last = now;
  acc += dt * hz;
  int n = 0;
  while (acc >= 1 && n < maxFrames) { acc -= 1; n++; }
  if (acc > 2) acc = 0;
  return n;
}

void Sound::start(SID6581& sid) {
  if (!on || out.ok || tried) return;
  tried = true;
  if (out.open(44100)) sid.setSampleRate(out.rate);
}
void Sound::setOn(bool v) {
  on = v;
  if (!on) { out.clear(); out.pause(true); }
  else { out.pause(false); }
}
void Sound::feed(SID6581& sid, const std::vector<float>& s) {
  if (!on || !out.ok || s.empty()) return;
  int target = (int)std::lround(out.rate * 0.08);
  int fill = out.queued();
  if (fill > target * 3) return;
  if (fill < target / 4) out.silence(target - fill);
  out.push(s);
  double err = std::clamp((double)(fill - target) / target, -1.0, 1.0);
  sid.cps = (C64::CLOCK / out.rate) * (1 + 0.01 * err);
}

// ---------------------------------------------------------------- screen
void Screen::update(const VIC6569& vic) {
  tex.update(vic.fb + cropY * VIC6569::W + cropX, w(), h(), VIC6569::W * 4, false, true);
}
void Screen::draw(ImDrawList* dl, ImVec2 a, ImVec2 b, bool sharp) {
  float W = b.x - a.x, H = b.y - a.y;
  float s = std::min(W / w(), H / h());
  if (sharp && s >= 1) s = std::floor(s);
  float dw = w() * s, dh = h() * s;
  ImVec2 p(std::floor(a.x + (W - dw) / 2), std::floor(a.y + (H - dh) / 2));
  app::addImage(dl, tex, p, ImVec2(p.x + dw, p.y + dh));
}

void captureKeyboard(bool on) {
  ImGuiIO& io = ImGui::GetIO();
  if (on) {
    io.ConfigFlags &= ~ImGuiConfigFlags_NavEnableKeyboard;
    ImGui::GetCurrentContext()->PlatformImeData.WantTextInput = true;
  } else io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
}

}  // namespace c64h
