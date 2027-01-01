/*
 * Pattern Scanner - Uygulama
 */

#include "pattern_scanner.h"
#include <Psapi.h>
#include <sstream>

namespace PatternScanner {
uintptr_t FindPattern(const char *moduleName, const char *pattern,
                      const char *mask) {
  HMODULE hModule = GetModuleHandleA(moduleName);
  if (!hModule)
    return 0xDEADBEEF;

  uintptr_t base = (uintptr_t)hModule;

  MODULEINFO modInfo;
  if (!GetModuleInformation(GetCurrentProcess(), hModule, &modInfo,
                            sizeof(MODULEINFO)))
    return 0xDEADBEEF;

  uintptr_t size = modInfo.SizeOfImage;
  uintptr_t patternLength = (uintptr_t)strlen(mask);
  if (patternLength == 0) return 0xDEADBEEF;

  int firstByte = (mask[0] != '?') ? (unsigned char)pattern[0] : -1;
  const uint8_t *scanBytes = reinterpret_cast<const uint8_t *>(base);

  for (uintptr_t i = 0; i < size - patternLength; ) {
    if (firstByte != -1) {
        const void* match = memchr(scanBytes + i, firstByte, size - patternLength - i);
        if (!match) break;
        i = (uintptr_t)((const uint8_t*)match - scanBytes);
    }

    bool found = true;
    for (uintptr_t j = 0; j < patternLength; j++) {
      if (mask[j] != '?' && pattern[j] != *(char *)(base + i + j)) {
        found = false;
        break;
      }
    }

    if (found)
      return base + i;
      
    i++;
  }

  return 0xDEADBEEF;
}

uintptr_t FindPatternIDA(const char *moduleName, const char *idaPattern) {
  HMODULE hModule = GetModuleHandleA(moduleName);
  if (!hModule)
    return 0xDEADBEEF;

  uintptr_t base = (uintptr_t)hModule;

  MODULEINFO modInfo;
  if (!GetModuleInformation(GetCurrentProcess(), hModule, &modInfo,
                            sizeof(MODULEINFO)))
    return 0xDEADBEEF;

  uintptr_t size = modInfo.SizeOfImage;

  // IDA pattern'ı parse et
  int pat[256];
  size_t patLen = 0;
  std::string pattern(idaPattern);
  std::istringstream iss(pattern);
  std::string token;

  while (iss >> token && patLen < 256) {
    if (token == "?" || token == "??")
      pat[patLen++] = -1; // wildcard
    else
      pat[patLen++] = std::stoi(token, nullptr, 16);
  }

  if (patLen == 0) return 0xDEADBEEF;

  const uint8_t *scanBytes = reinterpret_cast<const uint8_t *>(base);
  int firstByte = pat[0];

  for (size_t i = 0; i < size - patLen; ) {
    // Ilk byte biliniyorsa, memchr ile devasa hiz kazaniriz (SIMD kullanir)
    if (firstByte != -1) {
        const void* match = memchr(scanBytes + i, firstByte, size - patLen - i);
        if (!match) break; // Baska eslesme yok
        i = (size_t)((const uint8_t*)match - scanBytes);
    }

    bool found = true;
    for (size_t j = 0; j < patLen; j++) {
      if (pat[j] != -1 && scanBytes[i + j] != (uint8_t)pat[j]) {
        found = false;
        break;
      }
    }

    if (found)
      return base + i;
      
    i++;
  }

  return 0xDEADBEEF;
}

} // namespace PatternScanner
