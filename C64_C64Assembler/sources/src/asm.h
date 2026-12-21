// C64 Assembler: a 6502/6510 assembler with a syntax close to 64tass (port of asm.js).
//   label  lda #$01        ; labels at the start of the line (a colon is allowed)
//   _loop / @loop          ; local to the last global label
//   - / +   bne -          ; anonymous labels: -, -- back, +, ++ forward
//   name = expr            ; constants
//   * = $0801              ; address
//   .byte .word .text .screen .ascii .null .fill .align .basic .binary .include
//   .if .elif .else .endif   .macro .endm   .rept .endr   .for i = 0 to 7 ... .endfor
//   .logical addr ... .endlogical   .cpu "6502"   .assert .cerror .error .warn
#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <vector>
#include <utility>

namespace asm6502 {

struct Msg { std::string file; int line = 0; std::string msg; };   // file "" and line 0: no place
struct ListLine { std::string file; int line = 0; int pc = -1; std::vector<uint8_t> bytes; std::string text; };
struct Symbol { std::string name; int64_t value = 0; std::string kind; std::string file; int line = 0; };
struct File { std::string name; bool binary = false; std::string text; std::vector<uint8_t> data; };

struct Result {
  std::vector<Msg> errors, warnings;
  int passes = 0;
  std::vector<ListLine> listing;
  std::vector<Symbol> symbols;
  bool empty = false;
  int start = 0, end = 0;
  std::vector<uint8_t> bin, prg;
  std::vector<std::pair<int, int>> segments;
  bool runBasic = false; int runAddr = 0;    // RUN (a .basic line at $0801) or SYS runAddr
  double ms = 0;
};

Result assemble(const std::vector<File>& files, const std::string& main, const std::map<std::string, int64_t>& defines = {});

// for the editor and the reference
enum Mode { IMP, ACC, IMM, ZP, ZPX, ZPY, ABS, ABSX, ABSY, IND, INDX, INDY, REL, MODES };
const int* opcodes(const std::string& mnemonic, bool* illegal = nullptr);   // 13 entries, -1 = none; nullptr if unknown
bool isOfficial(const std::string& lower);
bool isIllegal(const std::string& lower);
std::vector<std::string> mnemonics(bool illegal);
uint8_t petscii(uint32_t c);
uint8_t screencode(uint32_t c);

}  // namespace asm6502
