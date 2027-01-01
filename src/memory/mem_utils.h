#pragma once

/*
 * Bellek Yardımcı Fonksiyonları
 */

#include "../config.h"
#include <Psapi.h>

namespace Memory {
struct ModuleInfo {
  uintptr_t baseAddress = 0;
  uintptr_t size = 0;
};

inline ModuleInfo GetModuleInfo(const char *moduleName) {
  ModuleInfo info;
  HMODULE hMod = GetModuleHandleA(moduleName);
  if (!hMod)
    return info;

  info.baseAddress = (uintptr_t)hMod;

  MODULEINFO mi;
  if (GetModuleInformation(GetCurrentProcess(), hMod, &mi,
                           sizeof(MODULEINFO))) {
    info.size = mi.SizeOfImage;
  }

  return info;
}

} // namespace Memory
