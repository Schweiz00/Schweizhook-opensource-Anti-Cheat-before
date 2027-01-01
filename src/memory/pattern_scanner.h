#pragma once

/*
 * Pattern Scanner
 * char* pattern + char* mask formatı
 */

#include "../config.h"

namespace PatternScanner {
// char* + mask formatı
uintptr_t FindPattern(const char *moduleName, const char *pattern,
                      const char *mask);

// IDA style: space-separated hex string ("48 8B C4 48 89 58 10")
uintptr_t FindPatternIDA(const char *moduleName, const char *idaPattern);

// Sonucu kontrol et (0xDEADBEEF = bulunamadı)
inline bool IsValid(uintptr_t addr) { return addr != 0 && addr != 0xDEADBEEF; }

} // namespace PatternScanner
