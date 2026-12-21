#include "disasm.h"
#include <map>
#include <set>
#include <cstdio>
#include <cstdlib>
#include <cctype>
#include <sstream>

namespace dis {

static const char* T =
  "BRK imp,ORA izx,JAM imp,SLO izx,NOP zp,ORA zp,ASL zp,SLO zp,PHP imp,ORA imm,ASL acc,ANC imm,NOP abs,ORA abs,ASL abs,SLO abs,"
  "BPL rel,ORA izy,JAM imp,SLO izy,NOP zpx,ORA zpx,ASL zpx,SLO zpx,CLC imp,ORA aby,NOP imp,SLO aby,NOP abx,ORA abx,ASL abx,SLO abx,"
  "JSR abs,AND izx,JAM imp,RLA izx,BIT zp,AND zp,ROL zp,RLA zp,PLP imp,AND imm,ROL acc,ANC imm,BIT abs,AND abs,ROL abs,RLA abs,"
  "BMI rel,AND izy,JAM imp,RLA izy,NOP zpx,AND zpx,ROL zpx,RLA zpx,SEC imp,AND aby,NOP imp,RLA aby,NOP abx,AND abx,ROL abx,RLA abx,"
  "RTI imp,EOR izx,JAM imp,SRE izx,NOP zp,EOR zp,LSR zp,SRE zp,PHA imp,EOR imm,LSR acc,ALR imm,JMP abs,EOR abs,LSR abs,SRE abs,"
  "BVC rel,EOR izy,JAM imp,SRE izy,NOP zpx,EOR zpx,LSR zpx,SRE zpx,CLI imp,EOR aby,NOP imp,SRE aby,NOP abx,EOR abx,LSR abx,SRE abx,"
  "RTS imp,ADC izx,JAM imp,RRA izx,NOP zp,ADC zp,ROR zp,RRA zp,PLA imp,ADC imm,ROR acc,ARR imm,JMP ind,ADC abs,ROR abs,RRA abs,"
  "BVS rel,ADC izy,JAM imp,RRA izy,NOP zpx,ADC zpx,ROR zpx,RRA zpx,SEI imp,ADC aby,NOP imp,RRA aby,NOP abx,ADC abx,ROR abx,RRA abx,"
  "NOP imm,STA izx,NOP imm,SAX izx,STY zp,STA zp,STX zp,SAX zp,DEY imp,NOP imm,TXA imp,ANE imm,STY abs,STA abs,STX abs,SAX abs,"
  "BCC rel,STA izy,JAM imp,SHA izy,STY zpx,STA zpx,STX zpy,SAX zpy,TYA imp,STA aby,TXS imp,TAS aby,SHY abx,STA abx,SHX aby,SHA aby,"
  "LDY imm,LDA izx,LDX imm,LAX izx,LDY zp,LDA zp,LDX zp,LAX zp,TAY imp,LDA imm,TAX imp,LXA imm,LDY abs,LDA abs,LDX abs,LAX abs,"
  "BCS rel,LDA izy,JAM imp,LAX izy,LDY zpx,LDA zpx,LDX zpy,LAX zpy,CLV imp,LDA aby,TSX imp,LAS aby,LDY abx,LDA abx,LDX aby,LAX aby,"
  "CPY imm,CMP izx,NOP imm,DCP izx,CPY zp,CMP zp,DEC zp,DCP zp,INY imp,CMP imm,DEX imp,SBX imm,CPY abs,CMP abs,DEC abs,DCP abs,"
  "BNE rel,CMP izy,JAM imp,DCP izy,NOP zpx,CMP zpx,DEC zpx,DCP zpx,CLD imp,CMP aby,NOP imp,DCP aby,NOP abx,CMP abx,DEC abx,DCP abx,"
  "CPX imm,SBC izx,NOP imm,ISC izx,CPX zp,SBC zp,INC zp,ISC zp,INX imp,SBC imm,NOP imp,SBC imm,CPX abs,SBC abs,INC abs,ISC abs,"
  "BEQ rel,SBC izy,JAM imp,ISC izy,NOP zpx,SBC zpx,INC zpx,ISC zpx,SED imp,SBC aby,NOP imp,ISC aby,NOP abx,SBC abx,INC abx,ISC abx";

Op OPS[256];
uint8_t LENGTHS[256];
static std::map<std::string, int> BY_MNEM;

static int modeLen(const std::string& m) {
  if (m == "imp" || m == "acc") return 1;
  if (m == "abs" || m == "abx" || m == "aby" || m == "ind") return 3;
  return 2;
}

static struct Init {
  Init() {
    std::set<std::string> official;
    std::istringstream os("ADC AND ASL BCC BCS BEQ BIT BMI BNE BPL BRK BVC BVS CLC CLD CLI CLV CMP CPX CPY DEC DEX DEY EOR INC INX INY "
                          "JMP JSR LDA LDX LDY LSR NOP ORA PHA PHP PLA PLP ROL ROR RTI RTS SBC SEC SED SEI STA STX STY TAX TAY TSX TXA TXS TYA");
    std::string w;
    while (os >> w) official.insert(w);
    std::string all = T;
    size_t p = 0;
    for (int op = 0; op < 256; op++) {
      size_t q = all.find(',', p);
      std::string s = all.substr(p, q == std::string::npos ? std::string::npos : q - p);
      p = q + 1;
      size_t sp = s.find(' ');
      Op& o = OPS[op];
      o.m = s.substr(0, sp); o.mode = s.substr(sp + 1); o.len = modeLen(o.mode);
      o.doc = official.count(o.m) && !(o.m == "NOP" && op != 0xEA) && op != 0xEB;
      LENGTHS[op] = (uint8_t)o.len;
    }
    for (int op = 0; op < 256; op++) {
      std::string k = OPS[op].m + " " + OPS[op].mode;
      auto it = BY_MNEM.find(k);
      // documented opcodes first; the first undocumented one otherwise
      if (it == BY_MNEM.end() || (OPS[op].doc && !OPS[it->second].doc)) BY_MNEM[k] = op;
    }
  }
} init;

static const std::map<int, const char*> LABELS = {
  { 0x0314, "CINV (IRQ vector)" }, { 0x0315, "CINV+1" }, { 0x0316, "CBINV (BRK vector)" }, { 0x0317, "CBINV+1" },
  { 0x0318, "NMINV (NMI vector)" }, { 0x0319, "NMINV+1" }, { 0x0001, "CPU port" }, { 0x0000, "CPU port DDR" },
  { 0xFFFA, "NMI vector" }, { 0xFFFC, "reset vector" }, { 0xFFFE, "IRQ vector" },
  { 0xFF81, "CINT" }, { 0xFF84, "IOINIT" }, { 0xFF87, "RAMTAS" }, { 0xFF8A, "RESTOR" }, { 0xFF8D, "VECTOR" }, { 0xFF90, "SETMSG" },
  { 0xFF93, "SECOND" }, { 0xFF96, "TKSA" }, { 0xFF99, "MEMTOP" }, { 0xFF9C, "MEMBOT" }, { 0xFF9F, "SCNKEY" }, { 0xFFA2, "SETTMO" },
  { 0xFFA5, "ACPTR" }, { 0xFFA8, "CIOUT" }, { 0xFFAB, "UNTLK" }, { 0xFFAE, "UNLSN" }, { 0xFFB1, "LISTEN" }, { 0xFFB4, "TALK" },
  { 0xFFB7, "READST" }, { 0xFFBA, "SETLFS" }, { 0xFFBD, "SETNAM" }, { 0xFFC0, "OPEN" }, { 0xFFC3, "CLOSE" }, { 0xFFC6, "CHKIN" },
  { 0xFFC9, "CHKOUT" }, { 0xFFCC, "CLRCHN" }, { 0xFFCF, "CHRIN" }, { 0xFFD2, "CHROUT" }, { 0xFFD5, "LOAD" }, { 0xFFD8, "SAVE" },
  { 0xFFDB, "SETTIM" }, { 0xFFDE, "RDTIM" }, { 0xFFE1, "STOP" }, { 0xFFE4, "GETIN" }, { 0xFFE7, "CLALL" }, { 0xFFEA, "UDTIM" },
  { 0xFFED, "SCREEN" }, { 0xFFF0, "PLOT" }, { 0xFFF3, "IOBASE" } };
static const char* VICN[] = { "sprite 0 X", "sprite 0 Y", "sprite 1 X", "sprite 1 Y", "sprite 2 X", "sprite 2 Y", "sprite 3 X", "sprite 3 Y",
  "sprite 4 X", "sprite 4 Y", "sprite 5 X", "sprite 5 Y", "sprite 6 X", "sprite 6 Y", "sprite 7 X", "sprite 7 Y",
  "sprite X bit 8", "control 1", "raster", "light pen X", "light pen Y", "sprite enable", "control 2", "sprite Y expand",
  "memory pointers", "IRQ flags", "IRQ mask", "sprite priority", "sprite multicolour", "sprite X expand",
  "sprite-sprite hit", "sprite-background hit", "border colour", "background 0", "background 1", "background 2",
  "background 3", "sprite multicolour 0", "sprite multicolour 1", "sprite 0 colour", "sprite 1 colour", "sprite 2 colour",
  "sprite 3 colour", "sprite 4 colour", "sprite 5 colour", "sprite 6 colour", "sprite 7 colour" };
static const char* SIDV[] = { "freq lo", "freq hi", "pulse lo", "pulse hi", "control", "attack/decay", "sustain/release" };
static const char* SIDX[] = { "filter cutoff lo", "filter cutoff hi", "resonance/routing", "volume/filter mode", "paddle X", "paddle Y", "OSC3", "ENV3" };
static const char* CIAN[] = { "port A", "port B", "DDR A", "DDR B", "timer A lo", "timer A hi", "timer B lo", "timer B hi",
  "TOD tenths", "TOD seconds", "TOD minutes", "TOD hours", "serial data", "interrupt control", "control A", "control B" };

std::string kernalLabel(int a) { auto it = LABELS.find(a); return it == LABELS.end() ? "" : it->second; }

std::string label(int a) {
  auto it = LABELS.find(a);
  if (it != LABELS.end()) return it->second;
  if (a >= 0xD000 && a <= 0xD02E) return std::string("VIC ") + VICN[a - 0xD000];
  if (a >= 0xD400 && a <= 0xD41C) {
    int r = a - 0xD400;
    return r < 21 ? "SID voice " + std::to_string(r / 7 + 1) + " " + SIDV[r % 7] : std::string("SID ") + SIDX[r - 21];
  }
  if (a >= 0xDC00 && a <= 0xDC0F) return std::string("CIA1 ") + CIAN[a - 0xDC00];
  if (a >= 0xDD00 && a <= 0xDD0F) return std::string("CIA2 ") + CIAN[a - 0xDD00];
  if (a >= 0xD800 && a <= 0xDBE7) return "colour RAM";
  return "";
}

std::string hex(int v, int n) {
  char b[16];
  snprintf(b, sizeof b, "%0*X", n, (unsigned)v);
  std::string s = b;
  return s.size() > (size_t)n ? s.substr(s.size() - n) : s;
}

Line disassemble(const Peek& peek, int addr) {
  int op = peek(addr), b1 = peek((addr + 1) & 0xFFFF), b2 = peek((addr + 2) & 0xFFFF);
  const Op& o = OPS[op];
  int w = b1 | (b2 << 8), target = -1, ref = -1;
  std::string arg;
  const std::string& md = o.mode;
  if (md == "acc") arg = "A";
  else if (md == "imm") arg = "#$" + hex(b1, 2);
  else if (md == "zp") { arg = "$" + hex(b1, 2); ref = b1; }
  else if (md == "zpx") arg = "$" + hex(b1, 2) + ",X";
  else if (md == "zpy") arg = "$" + hex(b1, 2) + ",Y";
  else if (md == "izx") arg = "($" + hex(b1, 2) + ",X)";
  else if (md == "izy") arg = "($" + hex(b1, 2) + "),Y";
  else if (md == "abs") { arg = "$" + hex(w, 4); ref = w; if (o.m == "JMP" || o.m == "JSR") target = w; }
  else if (md == "abx") { arg = "$" + hex(w, 4) + ",X"; ref = w; }
  else if (md == "aby") { arg = "$" + hex(w, 4) + ",Y"; ref = w; }
  else if (md == "ind") { arg = "($" + hex(w, 4) + ")"; ref = w; }
  else if (md == "rel") { target = (addr + 2 + (b1 < 0x80 ? b1 : b1 - 256)) & 0xFFFF; arg = "$" + hex(target, 4); }
  Line l;
  l.addr = addr; l.op = op; l.len = o.len; l.bytes = { op };
  if (o.len > 1) l.bytes.push_back(b1);
  if (o.len > 2) l.bytes.push_back(b2);
  l.mnem = o.m; l.arg = arg; l.text = o.m + (arg.empty() ? "" : " " + arg); l.doc = o.doc; l.target = target; l.ref = ref;
  if (target >= 0) l.label = kernalLabel(target);
  else if (ref >= 0) l.label = label(ref);
  return l;
}

int previous(const Peek& peek, int addr) {
  for (int back = 12; back >= 1; back--) {
    int a = (addr - back) & 0xFFFF, prev = -1, guard = 0;
    while (a != addr && guard++ < 16) {
      int l = LENGTHS[peek(a)];
      int next = (a + l) & 0xFFFF;
      if (((addr - a) & 0xFFFF) < l) break;
      prev = a; a = next;
    }
    if (a == addr && prev >= 0) return prev;
  }
  return (addr - 1) & 0xFFFF;
}

static std::string trim(const std::string& s) {
  size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
  return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

bool parseNum(const std::string& in, Num& out) {
  std::string s = trim(in);
  if (s.empty()) return false;
  out.dec = false;
  if (s[0] == '+' && s.size() > 1) {
    for (size_t i = 1; i < s.size(); i++) if (!isdigit((unsigned char)s[i])) return false;
    out.v = (int)strtol(s.c_str() + 1, nullptr, 10); out.digits = s.size() - 1 > 3 ? 4 : 2; out.dec = true; return true;
  }
  if (s[0] == '%' && s.size() > 1) {
    for (size_t i = 1; i < s.size(); i++) if (s[i] != '0' && s[i] != '1') return false;
    out.v = (int)strtol(s.c_str() + 1, nullptr, 2); out.digits = s.size() - 1 > 8 ? 4 : 2; return true;
  }
  if (s.size() == 3 && s[0] == '\'' && s[2] == '\'') { out.v = (unsigned char)s[1]; out.digits = 2; return true; }
  size_t st = s[0] == '$' ? 1 : 0;
  if (st >= s.size()) return false;
  for (size_t i = st; i < s.size(); i++) if (!isxdigit((unsigned char)s[i])) return false;
  out.v = (int)strtol(s.c_str() + st, nullptr, 16); out.digits = (int)(s.size() - st);
  return true;
}

int opcode(const std::string& m, const std::string& mode) {
  auto it = BY_MNEM.find(m + " " + mode);
  return it == BY_MNEM.end() ? -1 : it->second;
}

bool assemble(int addr, const std::string& line, std::vector<int>& bytes, std::string& error) {
  std::string s = line;
  size_t sc = s.find(';');
  if (sc != std::string::npos) s = s.substr(0, sc);
  s = trim(s);
  if (s.size() < 3 || !isalpha((unsigned char)s[0]) || !isalpha((unsigned char)s[1]) || !isalpha((unsigned char)s[2]) ||
      (s.size() > 3 && isalpha((unsigned char)s[3]))) {
    error = "Expected an instruction like LDA #$01."; return false;
  }
  std::string mn = s.substr(0, 3), arg;
  for (auto& c : mn) c = (char)toupper((unsigned char)c);
  for (char c : s.substr(3)) if (!isspace((unsigned char)c)) arg += (char)toupper((unsigned char)c);
  bool known = false;
  for (auto& o : OPS) if (o.m == mn) { known = true; break; }
  if (!known) { error = "Unknown instruction " + mn + "."; return false; }
  int op;
  if (arg.empty()) {
    op = opcode(mn, "imp");
    if (op < 0) op = opcode(mn, "acc");
    if (op < 0) { error = mn + " needs an operand."; return false; }
    bytes = { op }; return true;
  }
  if (arg == "A" && opcode(mn, "acc") >= 0) { bytes = { opcode(mn, "acc") }; return true; }
  if (arg[0] == '#') {
    Num n;
    if (!parseNum(arg.substr(1), n) || n.v > 0xFF) { error = "Immediate value must be a byte."; return false; }
    op = opcode(mn, "imm");
    if (op < 0) { error = mn + " has no immediate mode."; return false; }
    bytes = { op, n.v }; return true;
  }
  // forms: (x,X)  (x),Y  (x)  x,X  x,Y  x
  struct Form { std::string inner, small, big; };
  Form f;
  auto ends = [&](const std::string& suf) { return arg.size() > suf.size() && arg.compare(arg.size() - suf.size(), suf.size(), suf) == 0; };
  if (arg[0] == '(' && ends(",X)")) f = { arg.substr(1, arg.size() - 4), "izx", "" };
  else if (arg[0] == '(' && ends("),Y")) f = { arg.substr(1, arg.size() - 4), "izy", "" };
  else if (arg[0] == '(' && ends(")")) f = { arg.substr(1, arg.size() - 2), "ind", "" };
  else if (ends(",X")) f = { arg.substr(0, arg.size() - 2), "zpx", "abx" };
  else if (ends(",Y")) f = { arg.substr(0, arg.size() - 2), "zpy", "aby" };
  else f = { arg, "zp", "abs" };
  Num num;
  if (!parseNum(f.inner, num) || num.v > 0xFFFF) { error = "Cannot read the operand " + f.inner + "."; return false; }
  int val = num.v;
  if (opcode(mn, "rel") >= 0) {
    int off = val - ((addr + 2) & 0xFFFF);
    if (off < -128 || off > 127) { error = "Branch target is out of range (" + std::to_string(off) + " bytes)."; return false; }
    bytes = { opcode(mn, "rel"), off & 0xFF }; return true;
  }
  std::string mode;
  if (f.big.empty()) {
    mode = f.small;
    if (mode != "ind" && val > 0xFF) { error = "Indirect indexed modes need a zero-page address."; return false; }
  } else if (val <= 0xFF && num.digits <= 2 && opcode(mn, f.small) >= 0) mode = f.small;
  else mode = f.big;
  op = opcode(mn, mode);
  if (op < 0 && mode == "zpy") { mode = "aby"; op = opcode(mn, mode); }
  if (op < 0 && mode == "zp") { mode = "abs"; op = opcode(mn, mode); }
  if (op < 0) { error = mn + " cannot be used with this addressing mode."; return false; }
  if (modeLen(mode) == 2) bytes = { op, val & 0xFF };
  else bytes = { op, val & 0xFF, val >> 8 };
  return true;
}

}  // namespace dis
