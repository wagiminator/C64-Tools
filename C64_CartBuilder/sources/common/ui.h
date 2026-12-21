// Widgets shared by the PC tools (on top of Dear ImGui)
#pragma once
#include <string>
#include <vector>
#include <functional>
#include "imgui.h"
#include <utility>

namespace ui {

float s(float v);                  // value × UI scale
// rich text with a few tags: <b> <big> <ok> <warn> <bad> <soft> <code> <sub> <sup> <br> <a> (accent)
// &lt; &gt; &amp; for the characters themselves; wraps at the available width (or wrap > 0)
void rich(const std::string& text, float wrap = 0, float size = 0);
ImVec2 richSize(const std::string& text, float wrap, float size = 0);
bool link(const char* text);       // underlined accent text, true when clicked

// ---- the common layout of every tool: sidebar on the left, view on the right
void beginSidebar(float width = 300);   // scrollable panel with the settings
void endSidebar();
void section(const char* title, bool first = false);  // heading of a group of settings in the sidebar
bool beginView(bool scroll = false, bool pad = false);  // the rest of the window
void endView();
void beginToolbar();                    // a row of controls at the top of the view
void endToolbar();
void toolbarHint(const char* text);       // grey text at the right end of the toolbar (if there is room)
void emptyState(const char* title, const char* text, const char* button = nullptr, bool* clicked = nullptr);

// cards: white panels with a brand-coloured heading
bool beginCard(const char* id, const char* title, const char* lead = nullptr, float width = 0);
void endCard();
void heading(const char* text, float size = 0);   // bold brand-coloured title
void subheading(const char* text);                // small bold
void label(const char* text);                     // the label above a field (as ui::field draws it)
void note(const std::string& text);              // soft grey rich text

// labelled input with unit; the label sits above the box like on the web page
// bad = the text is not a valid value (red frame)
bool field(const char* label, std::string& value, const char* unit = nullptr, float width = 0, bool bad = false,
           const char* hint = nullptr);
// number input that takes the value when editing ends (Enter or leaving the field), clamped to [lo, hi];
// empty or invalid text gives def. Returns true when the value changed.
bool number(const char* label, double& v, double lo, double hi, double def, const char* unit = nullptr, float width = 0,
            const char* emptyText = nullptr);
bool integer(const char* label, int& v, int lo, int hi, int def, float width = 0, const char* emptyText = nullptr);
bool combo(const char* label, int& idx, const std::vector<std::string>& items, float width = 0);
bool check(const char* label, bool& v);
// a grid of fields: call nextField() before every field to lay them out in columns
// text field with a drop-down of suggestions (value, shown text); the value can also be typed
bool editCombo(const char* label, std::string& value, const std::vector<std::pair<std::string, std::string>>& list, float width = 0);
void beginFields(float minWidth = 0);
void nextField(int span = 1);
void endFields();

// segmented buttons ("Top | Bottom")
bool segmented(const char* id, int& idx, const std::vector<std::string>& items, float width = 0);
bool button(const char* label, bool primary = false, float width = 0);
bool iconButton(const char* label, const char* tip);
void tooltip(const char* text);
void spinner(float r);
// side navigation list; returns true when selection changed
bool navItem(const char* label, bool selected, const char* sub = nullptr);
void navGroup(const char* label);

// helpers for tables of results
bool beginTable(const char* id, int cols, bool clickable = false);
void header(const std::vector<const char*>& cols, const std::vector<bool>& right = {});
void cell(const std::string& text, bool right = false, ImU32 col = 0);
bool rowClicked(int row);          // in clickable tables: true when this row was clicked (call before the first cell)
void endTable();

// zoomable, pannable view of a content area (pixels of a picture, mm of a board):
// wheel zooms around the mouse, drag pans, double click fits
struct PanZoom {
  float zoom = 1, ox = 0, oy = 0;   // screen = origin + (content * zoom) + offset
  bool fitPending = true;
  float minZoom = 0.02f, maxZoom = 400;
  ImVec2 origin, size;              // screen rectangle of the view
  ImVec2 content;                   // size of the content
  float margin = 24;
  bool hovered = false, dragging = false;
  // call inside a window: takes the given size (0 = rest), returns true when the view changed
  bool update(const char* id, ImVec2 contentSize, ImVec2 viewSize = ImVec2(0, 0), bool allowDrag = true);
  void fit();
  void zoomBy(float f, ImVec2 at);
  ImVec2 toScreen(ImVec2 c) const { return ImVec2(origin.x + c.x * zoom + ox, origin.y + c.y * zoom + oy); }
  ImVec2 toContent(ImVec2 p) const { return ImVec2((p.x - origin.x - ox) / zoom, (p.y - origin.y - oy) / zoom); }
};
void checker(ImDrawList* dl, ImVec2 a, ImVec2 b, float cell);   // transparency background

// draw helpers
ImU32 alpha(ImU32 c, float a);
ImU32 mix(ImU32 a, ImU32 b, float t);
ImU32 hex(const char* s, float a = 1);  // "#rrggbb"

}  // namespace ui
