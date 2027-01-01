#pragma once

/*
 * ============================================================================
 *  RUNTIME DISASSEMBLER — Mini IDA Pro
 * ============================================================================
 *
 *  Oyunun çalışan belleğinden:
 *  1. Xref fonksiyonlarını tam disassemble eder
 *  2. CALL/JMP hedeflerini çözer
 *  3. String referanslarını gösterir
 *  4. VTable fonksiyon listelerini döker
 *  5. Tüm çıktıyı dosyaya kaydeder
 *
 *  Kullanım: Dumper → "FULL DISASSEMBLY" → HOI4_dump.txt oluşur
 *  Dosyayı kopyalayıp analiz için paylaşabilirsiniz.
 *
 * ============================================================================
 */

#include "../config.h"
#include <string>
#include <vector>

namespace Disassembler {

// Bir disassembly satırı
struct DisasmLine {
  uintptr_t address;
  char hexBytes[32]; // raw byte hex
  char mnemonic[64]; // decoded instruction
  char comment[128]; // → string ref, call target, etc.
  bool isCall;
  bool isJump;
  bool isStringRef;
};

// Dump ayarları
struct DumpConfig {
  int bytesPerFunction = 2048; // fonksiyon başına kaç byte decode
  bool dumpXrefs = true;       // xref fonksiyonları dump
  bool dumpVTables = true;     // vtable fonksiyonları dump
  bool dumpStrRefs = true;     // string referanslarını göster
  bool dumpCallGraph = true;   // CALL hedeflerini göster
  bool hexDump = true;         // ham hex byte göster
  bool fullTextScan = false;   // TÜM .text section tarama
};

// Ana fonksiyonlar
bool RunFullDisassembly(const DumpConfig &cfg = DumpConfig());
const std::string &GetLastDumpPath();
int GetDumpLineCount();

// Belirli bir adresi disassemble et
std::vector<DisasmLine> DisassembleAt(uintptr_t addr, int bytes);

// Durumu sorgula
bool IsRunning();
float GetProgress();

} // namespace Disassembler
