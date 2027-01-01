/*
 * RUNTIME DISASSEMBLER v2 — Mini IDA Pro (HDE64-based)
 * Uses MinHook's HDE64 for correct instruction lengths
 */
#include "disassembler.h"
#include "../../libs/MinHook/src/hde/hde64.h"
#include "runtime_dumper.h"
#include <Psapi.h>
#include <ctime>
#include <fstream>

namespace Disassembler {

static std::string g_lastPath;
static int g_lineCount = 0;
static bool g_running = false;
static float g_progress = 0.0f;
static uintptr_t g_base = 0, g_size = 0;
static uintptr_t g_textStart = 0, g_textSize = 0;
static uintptr_t g_rdataStart = 0, g_rdataSize = 0;
static uintptr_t g_dataStart = 0, g_dataSize = 0;

// SEH helpers
static uint8_t SafeReadByte(uintptr_t a) {
  __try {
    return *(uint8_t *)a;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    return 0xFF;
  }
}
static uintptr_t SafeReadPtr(uintptr_t a) {
  __try {
    return *(uintptr_t *)a;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    return 0;
  }
}
static bool SafeHDE(uintptr_t addr, hde64s *hs) {
  __try {
    hde64_disasm((const void *)addr, hs);
    return true;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    return false;
  }
}
static bool SafeReadDataLine(uintptr_t ds, int off, int sz, uint8_t *ob,
                             char *oa) {
  __try {
    const uint8_t *d = (const uint8_t *)ds;
    for (int j = 0; j < 16 && (off + j) < sz; j++) {
      ob[j] = d[off + j];
      char c = d[off + j];
      oa[j] = (c >= 0x20 && c < 0x7F) ? c : '.';
    }
    return true;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    return false;
  }
}

static void InitSections() {
  HMODULE hMod = GetModuleHandleA("hoi4.exe");
  if (!hMod)
    return;
  g_base = (uintptr_t)hMod;
  MODULEINFO mi;
  GetModuleInformation(GetCurrentProcess(), hMod, &mi, sizeof(mi));
  g_size = mi.SizeOfImage;
  __try {
    auto dos = (PIMAGE_DOS_HEADER)g_base;
    auto nt = (PIMAGE_NT_HEADERS)(g_base + dos->e_lfanew);
    auto sec = IMAGE_FIRST_SECTION(nt);
    for (int i = 0; i < nt->FileHeader.NumberOfSections; i++) {
      if (!strcmp((char *)sec[i].Name, ".text")) {
        g_textStart = g_base + sec[i].VirtualAddress;
        g_textSize = sec[i].Misc.VirtualSize;
      }
      if (!strcmp((char *)sec[i].Name, ".rdata")) {
        g_rdataStart = g_base + sec[i].VirtualAddress;
        g_rdataSize = sec[i].Misc.VirtualSize;
      }
      if (!strcmp((char *)sec[i].Name, ".data")) {
        g_dataStart = g_base + sec[i].VirtualAddress;
        g_dataSize = sec[i].Misc.VirtualSize;
      }
    }
  } __except (EXCEPTION_EXECUTE_HANDLER) {
  }
}

static const char *GetSeg(uintptr_t a) {
  if (a >= g_textStart && a < g_textStart + g_textSize)
    return ".text";
  if (a >= g_rdataStart && a < g_rdataStart + g_rdataSize)
    return ".rdata";
  if (a >= g_dataStart && a < g_dataStart + g_dataSize)
    return ".data";
  if (a >= g_base && a < g_base + g_size)
    return ".other";
  return "EXTERN";
}

static const char *R64(int i) {
  static const char *r[] = {"rax", "rcx", "rdx", "rbx", "rsp", "rbp",
                            "rsi", "rdi", "r8",  "r9",  "r10", "r11",
                            "r12", "r13", "r14", "r15"};
  return (i >= 0 && i < 16) ? r[i] : "r??";
}
static const char *R32(int i) {
  static const char *r[] = {"eax",  "ecx",  "edx",  "ebx", "esp",  "ebp",
                            "esi",  "edi",  "r8d",  "r9d", "r10d", "r11d",
                            "r12d", "r13d", "r14d", "r15d"};
  return (i >= 0 && i < 16) ? r[i] : "r??d";
}

static bool TryReadString(uintptr_t addr, char *buf, int maxLen) {
  __try {
    const char *p = (const char *)addr;
    int i = 0;
    for (; i < maxLen - 1; i++) {
      char c = p[i];
      if (c == 0)
        break;
      if (c < 0x20 || c > 0x7E)
        return false;
      buf[i] = c;
    }
    buf[i] = 0;
    return i >= 2;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    return false;
  }
}

// Format ModRM operand string
static void FmtMemOp(char *buf, int sz, const hde64s &h, uintptr_t addr,
                     bool rexB) {
  int mod = h.modrm_mod, rm = h.modrm_rm | (rexB ? 8 : 0);
  if (mod == 0 && h.modrm_rm == 5) { // RIP-relative
    uintptr_t target = addr + h.len + (int32_t)h.disp.disp32;
    snprintf(buf, sz, "[0x%llX]", (unsigned long long)target);
  } else if (mod == 3) {
    snprintf(buf, sz, "%s", R64(rm));
  } else if (mod == 0) {
    snprintf(buf, sz, "[%s]", R64(rm));
  } else if (mod == 1) {
    snprintf(buf, sz, "[%s+0x%X]", R64(rm), (uint8_t)h.disp.disp8);
  } else {
    snprintf(buf, sz, "[%s+0x%X]", R64(rm), h.disp.disp32);
  }
}

static int DecodeInstruction(uintptr_t addr, DisasmLine &out) {
  memset(&out, 0, sizeof(out));
  out.address = addr;

  hde64s hs;
  if (!SafeHDE(addr, &hs) || (hs.flags & F_ERROR)) {
    strcpy_s(out.mnemonic, "db ???");
    snprintf(out.hexBytes, 32, "%02X ", SafeReadByte(addr));
    return 1;
  }

  int len = hs.len;
  const uint8_t *c = (const uint8_t *)addr;

  // Build hex string
  int hw = 0;
  for (int i = 0; i < len && i < 12; i++)
    hw += snprintf(out.hexBytes + hw, 32 - hw, "%02X ", c[i]);
  if (len > 12)
    strcat_s(out.hexBytes, "...");

  // Decode registers
  int reg = hs.modrm_reg | (hs.rex_r ? 8 : 0);
  int rm = hs.modrm_rm | (hs.rex_b ? 8 : 0);
  char memop[64] = {};
  if (hs.flags & F_MODRM)
    FmtMemOp(memop, 64, hs, addr, hs.rex_b != 0);

  // RIP-relative target for memory ops
  uintptr_t ripTarget = 0;
  bool isRipRel =
      (hs.modrm_mod == 0 && hs.modrm_rm == 5 && (hs.flags & F_MODRM));
  if (isRipRel)
    ripTarget = addr + len + (int32_t)hs.disp.disp32;

  // Opcode decoding
  uint8_t op = hs.opcode;
  uint8_t op2 = hs.opcode2;
  bool w = hs.rex_w != 0;

  // ── Simple 1-byte opcodes ──
  if (op == 0xC3) {
    strcpy_s(out.mnemonic, "ret");
    strcpy_s(out.comment, "RETURN");
  } else if (op == 0xCC)
    strcpy_s(out.mnemonic, "int3");
  else if (op == 0x90)
    strcpy_s(out.mnemonic, "nop");
  else if (op == 0xC9)
    strcpy_s(out.mnemonic, "leave");
  // PUSH/POP r64
  else if (op >= 0x50 && op <= 0x57) {
    int r = (op - 0x50) | (hs.rex_b ? 8 : 0);
    snprintf(out.mnemonic, 64, "push %s", R64(r));
    if (r == 5 || r == 3)
      strcpy_s(out.comment, "PROLOGUE");
  } else if (op >= 0x58 && op <= 0x5F) {
    int r = (op - 0x58) | (hs.rex_b ? 8 : 0);
    snprintf(out.mnemonic, 64, "pop %s", R64(r));
  }
  // CALL rel32
  else if (op == 0xE8) {
    uintptr_t t = addr + 5 + (int32_t)hs.imm.imm32;
    snprintf(out.mnemonic, 64, "call 0x%llX", (unsigned long long)t);
    char sb[64];
    if (TryReadString(t, sb, 60))
      snprintf(out.comment, 128, "-> \"%s\"", sb);
    else
      snprintf(out.comment, 128, "-> %s +0x%llX", GetSeg(t),
               (unsigned long long)(t - g_base));
    out.isCall = true;
  }
  // JMP rel32/rel8
  else if (op == 0xE9) {
    uintptr_t t = addr + 5 + (int32_t)hs.imm.imm32;
    snprintf(out.mnemonic, 64, "jmp 0x%llX", (unsigned long long)t);
    snprintf(out.comment, 128, "-> %s", GetSeg(t));
    out.isJump = true;
  } else if (op == 0xEB) {
    uintptr_t t = addr + 2 + (int8_t)hs.imm.imm8;
    snprintf(out.mnemonic, 64, "jmp short 0x%llX", (unsigned long long)t);
    out.isJump = true;
  }
  // Jcc short
  else if (op >= 0x70 && op <= 0x7F) {
    static const char *jn[] = {"jo",  "jno", "jb",  "jnb", "jz", "jnz",
                               "jbe", "ja",  "js",  "jns", "jp", "jnp",
                               "jl",  "jge", "jle", "jg"};
    uintptr_t t = addr + 2 + (int8_t)hs.imm.imm8;
    snprintf(out.mnemonic, 64, "%s 0x%llX", jn[op - 0x70],
             (unsigned long long)t);
    out.isJump = true;
  }
  // MOV r32, imm32
  else if (op >= 0xB8 && op <= 0xBF) {
    int r = (op - 0xB8) | (hs.rex_b ? 8 : 0);
    if (w)
      snprintf(out.mnemonic, 64, "mov %s, 0x%llX", R64(r),
               (unsigned long long)hs.imm.imm64);
    else
      snprintf(out.mnemonic, 64, "mov %s, 0x%X", R32(r), hs.imm.imm32);
  }
  // MOV r8, imm8
  else if (op >= 0xB0 && op <= 0xB7) {
    snprintf(out.mnemonic, 64, "mov r%db, 0x%02X", op - 0xB0, hs.imm.imm8);
  }
  // LEA r, [mem]
  else if (op == 0x8D && (hs.flags & F_MODRM)) {
    const char *rn = w ? R64(reg) : R32(reg);
    snprintf(out.mnemonic, 64, "lea %s, %s", rn, memop);
    if (isRipRel) {
      char sb[64];
      if (TryReadString(ripTarget, sb, 60)) {
        snprintf(out.comment, 128, "-> \"%s\"", sb);
        out.isStringRef = true;
      } else
        snprintf(out.comment, 128, "%s +0x%llX", GetSeg(ripTarget),
                 (unsigned long long)(ripTarget - g_base));
    }
  }
  // MOV r, [mem] (8B) or MOV [mem], r (89)
  else if ((op == 0x8B || op == 0x89) && (hs.flags & F_MODRM)) {
    const char *rn = w ? R64(reg) : R32(reg);
    if (op == 0x8B)
      snprintf(out.mnemonic, 64, "mov %s, %s", rn, memop);
    else
      snprintf(out.mnemonic, 64, "mov %s, %s", memop, rn);
    if (isRipRel)
      snprintf(out.comment, 128, "%s%s +0x%llX", op == 0x89 ? "WRITE " : "",
               GetSeg(ripTarget), (unsigned long long)(ripTarget - g_base));
  }
  // CMP r, r/m (39/3B)
  else if ((op == 0x39 || op == 0x3B) && (hs.flags & F_MODRM)) {
    const char *rn = w ? R64(reg) : R32(reg);
    if (op == 0x39)
      snprintf(out.mnemonic, 64, "cmp %s, %s", memop, rn);
    else
      snprintf(out.mnemonic, 64, "cmp %s, %s", rn, memop);
  }
  // TEST r, r/m (85) or XOR (33/31)
  else if (op == 0x85 && (hs.flags & F_MODRM)) {
    snprintf(out.mnemonic, 64, "test %s, %s", memop, w ? R64(reg) : R32(reg));
  } else if ((op == 0x33 || op == 0x31) && (hs.flags & F_MODRM)) {
    const char *rn = w ? R64(reg) : R32(reg);
    if (op == 0x33)
      snprintf(out.mnemonic, 64, "xor %s, %s", rn, memop);
    else
      snprintf(out.mnemonic, 64, "xor %s, %s", memop, rn);
  }
  // SUB/ADD/AND/OR with imm8 (83)
  else if (op == 0x83 && (hs.flags & F_MODRM)) {
    static const char *ops[] = {"add", "or",  "adc", "sbb",
                                "and", "sub", "xor", "cmp"};
    snprintf(out.mnemonic, 64, "%s %s, 0x%02X", ops[reg & 7], memop,
             hs.imm.imm8);
    if (reg == 5 && hs.modrm_rm == 4 && hs.modrm_mod == 3)
      strcpy_s(out.comment, "PROLOGUE");
    if (reg == 0 && hs.modrm_rm == 4 && hs.modrm_mod == 3)
      strcpy_s(out.comment, "EPILOGUE");
  }
  // MOV byte [mem], imm8 (C6 /0)
  else if (op == 0xC6 && (hs.flags & F_MODRM) && hs.modrm_reg == 0) {
    snprintf(out.mnemonic, 64, "mov byte %s, 0x%02X", memop, hs.imm.imm8);
    if (isRipRel)
      snprintf(out.comment, 128, "FLAG WRITE %s +0x%llX val=%d",
               GetSeg(ripTarget), (unsigned long long)(ripTarget - g_base),
               hs.imm.imm8);
  }
  // MOV dword [mem], imm32 (C7 /0)
  else if (op == 0xC7 && (hs.flags & F_MODRM) && hs.modrm_reg == 0) {
    snprintf(out.mnemonic, 64, "mov dword %s, 0x%X", memop, hs.imm.imm32);
    if (isRipRel)
      snprintf(out.comment, 128, "WRITE %s +0x%llX", GetSeg(ripTarget),
               (unsigned long long)(ripTarget - g_base));
  }
  // XOR byte [rip+d], imm8 (80 /6)
  else if (op == 0x80 && (hs.flags & F_MODRM)) {
    static const char *ops[] = {"add", "or",  "adc", "sbb",
                                "and", "sub", "xor", "cmp"};
    snprintf(out.mnemonic, 64, "%s byte %s, 0x%02X", ops[hs.modrm_reg], memop,
             hs.imm.imm8);
    if (isRipRel && hs.modrm_reg == 6)
      snprintf(out.comment, 128, "FLAG TOGGLE! %s +0x%llX", GetSeg(ripTarget),
               (unsigned long long)(ripTarget - g_base));
    if (isRipRel && hs.modrm_reg == 7)
      snprintf(out.comment, 128, "FLAG CHECK %s +0x%llX", GetSeg(ripTarget),
               (unsigned long long)(ripTarget - g_base));
  }
  // CALL/JMP [rip+d] (FF /2 or /4)
  else if (op == 0xFF && (hs.flags & F_MODRM)) {
    if (hs.modrm_reg == 2) {
      snprintf(out.mnemonic, 64, "call %s", memop);
      out.isCall = true;
    } else if (hs.modrm_reg == 4) {
      snprintf(out.mnemonic, 64, "jmp %s", memop);
      out.isJump = true;
    } else if (hs.modrm_reg == 6)
      snprintf(out.mnemonic, 64, "push %s", memop);
    else
      snprintf(out.mnemonic, 64, "ff /%d %s", hs.modrm_reg, memop);
    if (isRipRel) {
      uintptr_t actual = SafeReadPtr(ripTarget);
      if (actual)
        snprintf(out.comment, 128, "-> indirect 0x%llX %s",
                 (unsigned long long)actual, GetSeg(actual));
    }
  }
  // TEST al, imm8 / CMP al, imm8
  else if (op == 0xA8)
    snprintf(out.mnemonic, 64, "test al, 0x%02X", hs.imm.imm8);
  else if (op == 0x3C)
    snprintf(out.mnemonic, 64, "cmp al, 0x%02X", hs.imm.imm8);
  // MOVZX (0F B6/B7)
  else if (op == 0x0F && (op2 == 0xB6 || op2 == 0xB7) && (hs.flags & F_MODRM)) {
    const char *sz = (op2 == 0xB6) ? "byte" : "word";
    snprintf(out.mnemonic, 64, "movzx %s, %s %s", R32(reg), sz, memop);
    if (isRipRel)
      snprintf(out.comment, 128, "global %s +0x%llX", GetSeg(ripTarget),
               (unsigned long long)(ripTarget - g_base));
  }
  // MOVSX (0F BE/BF)
  else if (op == 0x0F && (op2 == 0xBE || op2 == 0xBF) && (hs.flags & F_MODRM)) {
    snprintf(out.mnemonic, 64, "movsx %s, %s", w ? R64(reg) : R32(reg), memop);
  }
  // Jcc rel32 (0F 80-8F)
  else if (op == 0x0F && op2 >= 0x80 && op2 <= 0x8F) {
    static const char *jn[] = {"jo",  "jno", "jb",  "jnb", "jz", "jnz",
                               "jbe", "ja",  "js",  "jns", "jp", "jnp",
                               "jl",  "jge", "jle", "jg"};
    uintptr_t t = addr + len + (int32_t)hs.imm.imm32;
    snprintf(out.mnemonic, 64, "%s 0x%llX", jn[op2 - 0x80],
             (unsigned long long)t);
    out.isJump = true;
  }
  // SETcc (0F 90-9F)
  else if (op == 0x0F && op2 >= 0x90 && op2 <= 0x9F) {
    static const char *sn[] = {
        "seto", "setno", "setb", "setnb", "setz", "setnz", "setbe", "seta",
        "sets", "setns", "setp", "setnp", "setl", "setge", "setle", "setg"};
    snprintf(out.mnemonic, 64, "%s %s", sn[op2 - 0x90], memop);
  }
  // CMOVcc (0F 40-4F)
  else if (op == 0x0F && op2 >= 0x40 && op2 <= 0x4F) {
    static const char *cn[] = {"cmovo", "cmovno", "cmovb",  "cmovnb",
                               "cmovz", "cmovnz", "cmovbe", "cmova",
                               "cmovs", "cmovns", "cmovp",  "cmovnp",
                               "cmovl", "cmovge", "cmovle", "cmovg"};
    snprintf(out.mnemonic, 64, "%s %s, %s", cn[op2 - 0x40], R64(reg), memop);
  }
  // XORPS/MOVUPS/MOVAPS (SSE)
  else if (op == 0x0F && op2 == 0x57)
    snprintf(out.mnemonic, 64, "xorps xmm%d, xmm%d", reg, rm);
  else if (op == 0x0F && (op2 == 0x10 || op2 == 0x11)) {
    const char *mn = (op2 == 0x10) ? "movups" : "movups";
    if (op2 == 0x10)
      snprintf(out.mnemonic, 64, "%s xmm%d, %s", mn, reg, memop);
    else
      snprintf(out.mnemonic, 64, "%s %s, xmm%d", mn, memop, reg);
  } else if (op == 0x0F && (op2 == 0x28 || op2 == 0x29)) {
    if (op2 == 0x28)
      snprintf(out.mnemonic, 64, "movaps xmm%d, %s", reg, memop);
    else
      snprintf(out.mnemonic, 64, "movaps %s, xmm%d", memop, reg);
  }
  // NOP (0F 1F /0)
  else if (op == 0x0F && op2 == 0x1F)
    snprintf(out.mnemonic, 64, "nop %s", memop);
  // IMUL r, r/m (0F AF)
  else if (op == 0x0F && op2 == 0xAF)
    snprintf(out.mnemonic, 64, "imul %s, %s", R64(reg), memop);
  // MOV r8, r/m8 (8A) / MOV r/m8, r8 (88)
  else if ((op == 0x8A || op == 0x88) && (hs.flags & F_MODRM)) {
    if (op == 0x8A)
      snprintf(out.mnemonic, 64, "mov r%db, %s", reg, memop);
    else
      snprintf(out.mnemonic, 64, "mov %s, r%db", memop, reg);
  }
  // RET imm16
  else if (op == 0xC2)
    snprintf(out.mnemonic, 64, "ret 0x%X", hs.imm.imm16);
  // Default: show hex
  else {
    int w2 = 0;
    for (int i = 0; i < len && i < 8; i++)
      w2 += snprintf(out.mnemonic + w2, 64 - w2, "%02X ", c[i]);
  }

  return len;
}

std::vector<DisasmLine> DisassembleAt(uintptr_t addr, int bytes) {
  std::vector<DisasmLine> lines;
  uintptr_t pos = addr, end = addr + bytes;
  while (pos < end) {
    DisasmLine line;
    int len = DecodeInstruction(pos, line);
    lines.push_back(line);
    pos += len;
    if (len == 0)
      break;
  }
  return lines;
}

bool RunFullDisassembly(const DumpConfig &cfg) {
  if (g_running)
    return false;
  g_running = true;
  g_progress = 0.0f;
  g_lineCount = 0;
  InitSections();
  if (!g_base) {
    g_running = false;
    return false;
  }

  char path[MAX_PATH];
  GetTempPathA(MAX_PATH, path);
  strcat_s(path, "HOI4_dump.txt");
  g_lastPath = path;
  std::ofstream f(path);
  if (!f.is_open()) {
    g_running = false;
    return false;
  }

  LOG("");
  LOG("================================================================");
  LOG("  RUNTIME DISASSEMBLER v2 — FULL DUMP");
  LOG("  Dosya: " << path);
  LOG("================================================================");

  time_t now = time(nullptr);
  char tb[64];
  ctime_s(tb, 64, &now);
  f << "================================================================\n";
  f << "  HOI4 RUNTIME DISASSEMBLY DUMP v2 (HDE64-based)\n";
  f << "  Tarih: " << tb;
  f << "  Base: 0x" << std::hex << g_base << "\n";
  f << "  Size: " << std::dec << (g_size / 1024 / 1024) << " MB\n";
  f << "  .text:  0x" << std::hex << g_textStart << " (" << std::dec
    << (g_textSize / 1024) << " KB)\n";
  f << "  .rdata: 0x" << std::hex << g_rdataStart << " (" << std::dec
    << (g_rdataSize / 1024) << " KB)\n";
  f << "  .data:  0x" << std::hex << g_dataStart << " (" << std::dec
    << (g_dataSize / 1024) << " KB)\n";
  f << "================================================================\n\n";

  auto &dumper = RuntimeDumper::GetResults();
  auto &funcs = RuntimeDumper::GetFoundFunctions();

  // BOLUM 1: XREF FONKSIYONLARI
  f << "\n################################################################\n";
  f << "#  BOLUM 1: XREF FONKSIYONLARI — KONSOL KOMUT HANDLERLARI     #\n";
  f << "################################################################\n\n";

  struct XF {
    const char *name;
    uintptr_t addr;
  };
  XF xfuncs[] = {
      {"ToggleFOW", funcs.toggleFOW},
      {"ToggleDebug", funcs.toggleDebug},
      {"AllowTraits", funcs.toggleAllowTraits},
      {"InstantBuild", funcs.instantBuild},
      {"Teleport", funcs.teleport},
      {"Observer", funcs.observer},
      {"Nuke", funcs.nuke},
      {"Experience", funcs.experience},
      {"TagSwitch", funcs.tagSwitch},
      {"AI", funcs.aiToggle},
      {"Yesman", funcs.yesman},
      {"Manpower", funcs.manpower},
      {"AllowDiplo", funcs.allowDiplo},
  };
  int total = sizeof(xfuncs) / sizeof(xfuncs[0]);
  for (int i = 0; i < total; i++) {
    g_progress = (float)i / (float)(total + 5);
    if (xfuncs[i].addr == 0)
      continue;
    f << "--------------------------------------------\n";
    f << "  FUNC: " << xfuncs[i].name << "\n";
    f << "  ADDR: 0x" << std::hex << xfuncs[i].addr << "\n";
    f << "--------------------------------------------\n";
    auto lines = DisassembleAt(xfuncs[i].addr, cfg.bytesPerFunction);
    for (auto &l : lines) {
      char lb[256];
      snprintf(lb, 256, "  %llX  %-36s %-44s %s%s%s\n",
               (unsigned long long)l.address, l.hexBytes, l.mnemonic,
               l.comment[0] ? "; " : "", l.comment,
               l.isCall ? " [CALL]" : (l.isJump ? " [JMP]" : ""));
      f << lb;
      g_lineCount++;
    }
    f << "\n";
  }

  // BOLUM 2: VTABLE
  if (cfg.dumpVTables) {
    f << "\n################################################################\n";
    f << "#  BOLUM 2: VTABLE FONKSIYONLARI                              #\n";
    f << "################################################################\n\n";
    for (int i = 0; i < dumper.count; i++) {
      auto &e = dumper.entries[i];
      if (strcmp(e.category, "VTable") != 0)
        continue;
      f << "  VTABLE: " << e.name << " @ 0x" << std::hex << e.address << "\n";
      for (int v = 0; v < 20; v++) {
        uintptr_t vf = SafeReadPtr(e.address + v * 8);
        if (vf < g_textStart || vf >= g_textStart + g_textSize)
          break;
        f << "  [" << std::dec << v << "] 0x" << std::hex << vf << " (+0x"
          << (vf - g_base) << ")\n";
        auto vl = DisassembleAt(vf, 80);
        for (auto &l : vl) {
          char lb[256];
          snprintf(lb, 256, "      %llX  %-32s %-40s %s%s\n",
                   (unsigned long long)l.address, l.hexBytes, l.mnemonic,
                   l.comment[0] ? "; " : "", l.comment);
          f << lb;
          g_lineCount++;
        }
      }
      f << "\n";
    }
  }

  // BOLUM 3-6: String, RTTI, Deep, Export
  auto dumpCat = [&](const char *title, const char *cat) {
    f << "\n################################################################\n";
    f << "#  " << title << "\n";
    f << "################################################################\n\n";
    for (int i = 0; i < dumper.count; i++) {
      auto &e = dumper.entries[i];
      if (strcmp(e.category, cat) != 0)
        continue;
      if (strcmp(cat, "Deep") == 0) {
        uint8_t v = SafeReadByte(e.address);
        f << "  " << e.name << " @ 0x" << std::hex << e.address
          << " val=" << std::dec << (int)v << "\n";
      } else {
        f << "  " << e.name << " @ 0x" << std::hex << e.address << "\n";
      }
      g_lineCount++;
    }
  };
  if (cfg.dumpStrRefs)
    dumpCat("BOLUM 3: STRING REFERANSLARI", "String");
  dumpCat("BOLUM 4: RTTI SINIF YAPILARI", "RTTI");
  dumpCat("BOLUM 5: DEEP SCAN GLOBAL DEGISKENLER", "Deep");
  dumpCat("BOLUM 6: PE EXPORT TABLOSU", "Export");

  // BOLUM 7: Hex dump
  if (cfg.hexDump && g_dataStart) {
    f << "\n################################################################\n";
    f << "#  BOLUM 7: .DATA SEGMENT HEX DUMP (ilk 64KB)                #\n";
    f << "################################################################\n\n";
    int ds = (g_dataSize > 65536) ? 65536 : (int)g_dataSize;
    for (int i = 0; i < ds; i += 16) {
      uint8_t b[16] = {};
      char a[17] = {};
      if (!SafeReadDataLine(g_dataStart, i, ds, b, a)) {
        f << "  (okunamadi)\n";
        break;
      }
      char line[128];
      int w = snprintf(line, 128, "  %llX  ",
                       (unsigned long long)(g_dataStart + i));
      for (int j = 0; j < 16 && (i + j) < ds; j++)
        w += snprintf(line + w, 128 - w, "%02X ", b[j]);
      while (w < 60)
        line[w++] = ' ';
      int al = (ds - i < 16) ? (ds - i) : 16;
      memcpy(line + w, a, al);
      w += al;
      line[w++] = '\n';
      line[w] = 0;
      f << line;
      g_lineCount++;
    }
  }

  if (cfg.fullTextScan && g_textStart && g_textSize > 0) {
    f << "\n################################################################\n";
    f << "#  BOLUM 8: FULL .TEXT SECTION SCAN                            #\n";
    f << "#  Tum fonksiyon prologlari, string ref, CALL hedefleri        #\n";
    f << "#  .text boyut: " << std::dec << (g_textSize / 1024) << " KB\n";
    f << "################################################################\n\n";

    LOG("FULL .TEXT SCAN BASLIYOR: " << (g_textSize / 1024)
                                     << " KB taranacak...");

    int funcCount = 0;
    int stringRefCount = 0;
    int callCount = 0;
    uintptr_t pos = g_textStart;
    uintptr_t textEnd = g_textStart + g_textSize;

    // Fonksiyon başlangıçlarını bul ve disassemble et
    while (pos < textEnd - 16) {
      g_progress =
          0.85f + 0.14f * ((float)(pos - g_textStart) / (float)g_textSize);

      // CC padding atla (fonksiyonlar arası dolgu)
      uint8_t b0 = SafeReadByte(pos);
      if (b0 == 0xCC || b0 == 0x00) {
        pos++;
        continue;
      }

      // Fonksiyon prolog pattern'ları kontrol et
      uint8_t b1 = SafeReadByte(pos + 1);
      uint8_t b2 = SafeReadByte(pos + 2);
      uint8_t b3 = SafeReadByte(pos + 3);
      bool isProlog = false;

      // push rbp (40 55 veya 55)
      if (b0 == 0x55)
        isProlog = true;
      if (b0 == 0x40 && b1 == 0x55)
        isProlog = true;
      if (b0 == 0x40 && b1 == 0x53)
        isProlog = true; // push rbx
      // push rbx/rdi/rsi/r12-r15 (REX.B + 50-57)
      if ((b0 & 0xF0) == 0x40 && (b1 >= 0x50 && b1 <= 0x57))
        isProlog = true;
      // sub rsp, imm (48 83 EC xx veya 48 81 EC xx xx xx xx)
      if (b0 == 0x48 && b1 == 0x83 && b2 == 0xEC)
        isProlog = true;
      if (b0 == 0x48 && b1 == 0x81 && b2 == 0xEC)
        isProlog = true;
      // mov [rsp+8], rbx (48 89 5C 24 08) — common prologue
      if (b0 == 0x48 && b1 == 0x89 && b2 == 0x5C && b3 == 0x24)
        isProlog = true;
      // mov [rsp+xx], rcx (48 89 4C 24)
      if (b0 == 0x48 && b1 == 0x89 && b2 == 0x4C && b3 == 0x24)
        isProlog = true;
      // mov qword ptr [rsp+xx], r.. (4C 89 44/4C/54)
      if (b0 == 0x4C && b1 == 0x89)
        isProlog = true;

      if (!isProlog) {
        pos++;
        continue;
      }

      // Fonksiyon bulundu!
      funcCount++;
      uintptr_t funcAddr = pos;

      f << "\n  ──── FUNC_" << std::dec << funcCount << " @ 0x" << std::hex
        << funcAddr << " ────\n";
      g_lineCount++;

      // Bu fonksiyonu disassemble et
      int maxBytes = cfg.bytesPerFunction;
      uintptr_t ip = funcAddr;
      uintptr_t funcEnd = funcAddr + maxBytes;
      if (funcEnd > textEnd)
        funcEnd = textEnd;

      bool hitRet = false;
      int retCount = 0;

      while (ip < funcEnd) {
        hde64s hs;
        if (!SafeHDE(ip, &hs) || (hs.flags & F_ERROR)) {
          ip++;
          continue;
        }
        int len = hs.len;
        if (len == 0) {
          ip++;
          continue;
        }

        uint8_t op = hs.opcode;
        uint8_t op2 = hs.opcode2;

        // RET — fonksiyon sonu
        if (op == 0xC3) {
          retCount++;
          // İkinci RET'den sonra veya CC padding sonra dur
          if (retCount >= 2) {
            uint8_t next = SafeReadByte(ip + 1);
            if (next == 0xCC || next == 0x00) {
              ip += len;
              break;
            }
          }
        }

        // String referansı: LEA r, [rip+disp32]
        if (op == 0x8D && (hs.flags & F_MODRM) && hs.modrm_mod == 0 &&
            hs.modrm_rm == 5) {
          uintptr_t target = ip + len + (int32_t)hs.disp.disp32;
          char sb[80];
          if (TryReadString(target, sb, 76)) {
            int modreg = hs.modrm_reg | (hs.rex_r ? 8 : 0);
            f << "    " << std::hex << ip << "  lea " << R64(modreg) << ", [0x"
              << target << "]  ; -> \"" << sb << "\"\n";
            stringRefCount++;
            g_lineCount++;
          }
        }

        // CALL rel32 (E8)
        if (op == 0xE8) {
          uintptr_t target = ip + 5 + (int32_t)hs.imm.imm32;
          f << "    " << std::hex << ip << "  call 0x" << target << "  ; -> "
            << GetSeg(target) << " +0x" << (target - g_base) << "\n";
          callCount++;
          g_lineCount++;
        }

        // CALL [rip+disp32] — indirect call (FF 15)
        if (op == 0xFF && (hs.flags & F_MODRM) && hs.modrm_reg == 2 &&
            hs.modrm_mod == 0 && hs.modrm_rm == 5) {
          uintptr_t mem = ip + len + (int32_t)hs.disp.disp32;
          uintptr_t actual = SafeReadPtr(mem);
          f << "    " << std::hex << ip << "  call [0x" << mem
            << "]  ; indirect -> 0x" << actual << "\n";
          callCount++;
          g_lineCount++;
        }

        // MOV byte [rip+d], imm8 — FLAG WRITE
        if (op == 0xC6 && (hs.flags & F_MODRM) && hs.modrm_reg == 0 &&
            hs.modrm_mod == 0 && hs.modrm_rm == 5) {
          uintptr_t target = ip + len + (int32_t)hs.disp.disp32;
          f << "    " << std::hex << ip << "  mov byte [0x" << target << "], 0x"
            << (int)hs.imm.imm8 << "  ; *** FLAG WRITE *** " << GetSeg(target)
            << " +0x" << (target - g_base) << "\n";
          g_lineCount++;
        }

        // XOR/CMP byte [rip+d], imm8 — FLAG TOGGLE/CHECK (80 /6 or /7)
        if (op == 0x80 && (hs.flags & F_MODRM) && hs.modrm_mod == 0 &&
            hs.modrm_rm == 5) {
          uintptr_t target = ip + len + (int32_t)hs.disp.disp32;
          const char *type = (hs.modrm_reg == 6)   ? "FLAG TOGGLE"
                             : (hs.modrm_reg == 7) ? "FLAG CHECK"
                                                   : "FLAG OP";
          f << "    " << std::hex << ip << "  op80 /" << (int)hs.modrm_reg
            << " byte [0x" << target << "], 0x" << (int)hs.imm.imm8
            << "  ; *** " << type << " *** +0x" << (target - g_base) << "\n";
          g_lineCount++;
        }

        ip += len;
      }

      pos = ip; // Sonraki fonksiyon için devam
    }

    f << "\n  ══════════════════════════════════════\n";
    f << "  FULL SCAN SONUC:\n";
    f << "    Fonksiyon sayisi:     " << std::dec << funcCount << "\n";
    f << "    String referansi:     " << stringRefCount << "\n";
    f << "    CALL hedefi:          " << callCount << "\n";
    f << "  ══════════════════════════════════════\n\n";

    LOG_OK("FULL SCAN: " << funcCount << " fonksiyon, " << stringRefCount
                         << " string, " << callCount << " call");
  }

  f << "\n================================================================\n";
  f << "  DUMP TAMAMLANDI: " << std::dec << g_lineCount << " satir\n";
  f << "================================================================\n";
  f.close();
  g_progress = 1.0f;
  g_running = false;
  LOG_OK("DUMP v2 TAMAMLANDI: " << g_lineCount << " satir -> " << path);
  return true;
}

const std::string &GetLastDumpPath() { return g_lastPath; }
int GetDumpLineCount() { return g_lineCount; }
bool IsRunning() { return g_running; }
float GetProgress() { return g_progress; }

} // namespace Disassembler
