// C64 Assembler: the quick reference window (instructions, memory map, KERNAL, I/O registers, codes,
// snippets). It stays open while you type; F1 looks up the word at the caret.
#pragma once
#include <functional>
#include <optional>
#include <set>
#include <string>

struct RefWindow {
  enum Tab { INS, MEM, KERNAL, IO, CODES, SNIP, TABS };
  bool open = false;
  int tab = INS;
  std::string filter, note, noteShown;
  // insert NAME = $addr into the code (returns a message when it could not)
  std::function<std::string(const std::string& name, int addr, const std::string& desc)> insert;
  std::function<std::string(const std::string& text)> insertBlock;
  std::function<std::optional<int>(const std::string& word)> resolve;
  std::function<void()> focusEditor;

  void init();
  void show(int t);
  void toggle(int t) { if (open && tab == t) open = false; else show(t); }
  bool lookup(const std::string& word);
  void draw();
  static std::string defineLine(const std::string& name, int addr, const std::string& desc);
  static const char* tabLabel(int t);

 private:
  std::set<std::string> expanded;   // open instructions
  std::string hit;                  // the entry to mark ("ins:lda", "row:53280")
  bool scrollHit = false, scrollTop = false;
  int hits = 0;
  bool place = true;
  void insertNamed(const std::string& name);
  bool match(const std::string& q) ;
  void tabInstructions();
  void tabMemory();
  void tabKernal();
  void tabIO();
  void tabCodes();
  void tabSnippets();
};
