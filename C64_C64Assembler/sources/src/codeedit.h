// C64 Assembler: the code editor (syntax colours, line numbers, breakpoints and error marks in the
// gutter, undo, the keys of the web version: Tab indents, Enter keeps the indentation, Ctrl+/ comments).
#pragma once
#include "imgui.h"
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

struct CodeEditor {
  using Line = std::u32string;
  struct Pos { int line = 0, col = 0; };

  std::function<void()> onChange;
  std::function<void(int line)> onGutter;           // 1-based
  bool readOnly = false;

  void setText(const std::string& utf8);
  std::string text() const;
  int lineCount() const { return (int)lines.size(); }
  Pos caret() const { return cur; }                  // 0-based
  void setMarks(const std::map<int, std::string>& errors, const std::map<int, std::string>& warnings, const std::set<int>& breaks, int current);
  void gotoLine(int line1, bool focus = true);       // 1-based
  void focus() { wantFocus = true; }
  bool focused() const { return hasFocus; }
  std::string wordAtCaret() const;                   // instruction, $address, number or name under the caret
  void insertAboveCaret(const std::string& text);    // at the start of the caret's line, selected afterwards
  std::string lineText(int line1) const;
  // draws the editor into the given size (the rest of the window when 0)
  void draw(const char* id, ImVec2 size = ImVec2(0, 0));

  // token kinds of the highlighting (also used for the snippets of the reference)
  enum Kind { PLAIN, COMMENT, STRING, LABEL, DIRECTIVE, NUMBER, OPCODE, ILLEGAL, MACRO, REG, IDENT };
  struct Span { int start, end; Kind kind; };
  static std::vector<Span> highlight(const Line& line);
  static ImU32 colour(Kind k);
  static Line u32(const std::string& s);
  static std::string utf8(const Line& s);

 private:
  std::vector<Line> lines{ Line() };
  Pos cur, anchor;
  bool hasFocus = false, wantFocus = false, dragging = false;
  int scrollToLine = -1;
  bool scrollToCaret = false;
  double blinkStart = 0;
  std::map<int, std::string> errs, warns;
  std::set<int> bps;
  int current = -1;
  struct Snap { std::vector<Line> lines; Pos cur, anchor; };
  std::vector<Snap> undos, redos;
  int lastEdit = 0;   // 1 typing, 2 deleting: consecutive ones share one undo step
  float charW = 8, lineH = 16;
  int preferredX = -1;

  bool hasSel() const { return cur.line != anchor.line || cur.col != anchor.col; }
  Pos selStart() const;
  Pos selEnd() const;
  std::string selectedText() const;
  void snapshot(int kind);
  void changed();
  void deleteSel();
  void insert(const Line& t);
  void replaceRange(Pos a, Pos b, const Line& t);
  int visCol(int line, int col) const;
  int colAtVis(int line, int vis) const;
  void moveTo(Pos p, bool select);
  Pos clampPos(Pos p) const;
  void keys();
  void tabKey(bool shift);
  void enterKey();
  void commentLines();
  void undo();
  void redo();
};
