// 6510 disassembler and one-line assembler: all 256 opcodes (undocumented ones with their common names),
// labels for the KERNAL jump table, vectors and the I/O registers.
// Numbers in the assembler are hexadecimal ($ optional); +12 is decimal, %1010 binary.
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include <functional>

namespace dis {

struct Op { std::string m, mode; int len; bool doc; };
extern Op OPS[256];
extern uint8_t LENGTHS[256];

struct Line {
  int addr, op, len; std::vector<int> bytes; std::string mnem, arg, text; bool doc; int target, ref; std::string label;
};
using Peek = std::function<int(int)>;

std::string hex(int v, int n);
std::string label(int a);
std::string kernalLabel(int a);   // only the LABELS table
Line disassemble(const Peek& peek, int addr);
int previous(const Peek& peek, int addr);

struct Num { int v; int digits; bool dec; };
bool parseNum(const std::string& s, Num& out);
// returns false and sets error
bool assemble(int addr, const std::string& line, std::vector<int>& bytes, std::string& error);
int opcode(const std::string& m, const std::string& mode);

}  // namespace dis
