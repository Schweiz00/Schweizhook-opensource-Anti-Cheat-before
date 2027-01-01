#include "runtime_dumper.h"
#include "../game/game_manager.h"
#include "../game/game_structs.h"
#include <Psapi.h>
#include <cstdio>
#include <cstring>

namespace RuntimeDumper {

static DumpResults       g_results;
static FoundFunctions    g_funcs;
static FoundGlobals      g_globals;
static DeepScanV4Results g_v4results;
static FoundVtables      g_vtables;

static void AddEntry(const char *category, const char *name, uintptr_t addr) {
  if (g_results.count >= MAX_DUMP_ENTRIES) return;
  DumpEntry &e  = g_results.entries[g_results.count++];
  e.category    = category;
  strncpy_s(e.name, sizeof(e.name), name, _TRUNCATE);
  e.address     = addr;
  e.found       = (addr != 0);
}

static bool GetSection(uintptr_t base, const char *secName,
                       uintptr_t &outStart, uintptr_t &outEnd) {
  __try {
    auto *dos  = (IMAGE_DOS_HEADER *)base;
    auto *nt   = (IMAGE_NT_HEADERS64 *)(base + dos->e_lfanew);
    auto *sec  = IMAGE_FIRST_SECTION(nt);
    WORD  n    = nt->FileHeader.NumberOfSections;
    for (WORD i = 0; i < n; i++) {
      if (strncmp((char *)sec[i].Name, secName, 8) == 0) {
        outStart = base + sec[i].VirtualAddress;
        outEnd   = outStart + sec[i].Misc.VirtualSize;
        return true;
      }
    }
  } __except (EXCEPTION_EXECUTE_HANDLER) {}
  return false;
}

// MSVC TypeDescriptor: [vfptr 8b][spare 8b][name ".?AVClassName@@"]
static bool ExtractName(uintptr_t tdAddr, char *out, int maxLen) {
  __try {
    const char *raw = (const char *)(tdAddr + 16);
    // ".?AV" veya ".?AU" veya ".?AT" ile başlamalı
    if (raw[0] != '.' || raw[1] != '?' || raw[2] != 'A') return false;
    const char *start = raw + 4; // ".?AV" atla
    size_t len = strnlen(start, 120);
    if (len < 3) return false;
    // Sondaki "@@" kes
    size_t copyLen = (len >= 2 && start[len - 1] == '@' && start[len - 2] == '@')
                         ? len - 2
                         : len;
    if ((int)copyLen >= maxLen) copyLen = (size_t)(maxLen - 1);
    memcpy(out, start, copyLen);
    out[copyLen] = '\0';
    return true;
  } __except (EXCEPTION_EXECUTE_HANDLER) {}
  return false;
}

//
// Aranan layout .rdata içinde:
//   [col_addr +  0] DWORD signature  == 1  (x64 RTTI)
//   [col_addr +  4] DWORD offset          (vtable offset, genelde 0)
//   [col_addr +  8] DWORD cdOffset        (genelde 0)
//   [col_addr + 12] DWORD pTypeDesc   == TypeDescriptor offset
//   [col_addr + 16] DWORD pClassDesc       (geçerli offset)
//   [col_addr + 20] DWORD pSelf       == (col_addr - gameBase)
//   [col_addr + 24] QWORD ptr_to_COL  == col_addr  ← vtable[-1]
//   [col_addr + 32] QWORD vfunc[0]    (in .text)   ← vtable başlangıcı
//
int ScanRTTI() {
  uintptr_t base     = GameManager::GetBaseAddress();
  uintptr_t modSize  = GameManager::GetModuleSize();
  if (!base || !modSize) return 0;

  uintptr_t rdataS = 0, rdataE = 0;
  uintptr_t textS  = 0, textE  = 0;
  if (!GetSection(base, ".rdata", rdataS, rdataE)) return 0;
  GetSection(base, ".text",  textS,  textE);

  int found = 0;
  char name[128];

  for (uintptr_t p = rdataS; p + 32 <= rdataE; p += 4) {
    __try {
      // 1. COL signature == 1
      if (*(DWORD *)p != 1) continue;

      // 2. pTypeDescriptor offset geçerli aralıkta mı?
      DWORD tdRva = *(DWORD *)(p + 12);
      if (tdRva == 0 || tdRva >= (DWORD)modSize) continue;

      // 3. pSelf == (p - base)
      DWORD selfRva = *(DWORD *)(p + 20);
      if (selfRva != (DWORD)(p - base)) continue;

      // 4. pClassDescriptor geçerli mi?
      DWORD cdRva = *(DWORD *)(p + 16);
      if (cdRva == 0 || cdRva >= (DWORD)modSize) continue;

      // 5. TypeDescriptor adres kontrolü
      uintptr_t tdAddr = base + tdRva;
      if (tdAddr + 64 > base + modSize) continue;

      // 6. Sınıf ismini çıkar (".?AV" kontrolü dahil)
      name[0] = '\0';
      if (!ExtractName(tdAddr, name, sizeof(name))) continue;

      // 7. vtable[-1] == p (COL pointer)
      if (p + 32 > rdataE) continue;
      uintptr_t ptrVal = *(uintptr_t *)(p + 24);
      if (ptrVal != p) continue;

      // 8. vtable[0] .text içinde mi?
      uintptr_t vtable = p + 32;
      if (textS && textE) {
        uintptr_t vf0 = *(uintptr_t *)vtable;
        if (vf0 < textS || vf0 >= textE) continue;
      }

      AddEntry("RTTI", name, vtable);
      found++;
      g_results.rttiCount++;

#define SET_IF_EMPTY(field, substr) \
  if (!g_vtables.field && strstr(name, substr)) g_vtables.field = vtable

      SET_IF_EMPTY(CAddPlayer,       "CAddPlayerCommand");
      SET_IF_EMPTY(CRemovePlayer,    "CRemovePlayerCommand");
      SET_IF_EMPTY(CStartGame,       "CStartGameCommand");
      SET_IF_EMPTY(CSetGamePlayOpts, "CSetGamePlayOptionsCommand");
      SET_IF_EMPTY(CSelectEventOpt,  "CSelectEventOptionCommand");
      SET_IF_EMPTY(CSetCoopHotJoin,  "CSetCoopHotJoinCommand");
      SET_IF_EMPTY(CPauseGame,       "CPauseGameCommand");
      SET_IF_EMPTY(CIncreaseSpeed,   "CIncreaseGameSpeedCommand");
      SET_IF_EMPTY(CDecreaseSpeed,   "CDecreaseGameSpeedCommand");
      SET_IF_EMPTY(CClientOutOfSync, "CClientOutOfSyncCommand");
      SET_IF_EMPTY(CCrashCommand,    "CCrashCommand");
      SET_IF_EMPTY(CGameLobby,       "CGameLobby");
      SET_IF_EMPTY(CGameState,       "CGameState");
      // CSession: alt sınıfları almamak için tam eşleşme
      if (!g_vtables.CSession && strcmp(name, "CSession") == 0)
        g_vtables.CSession = vtable;

#undef SET_IF_EMPTY

    } __except (EXCEPTION_EXECUTE_HANDLER) {
      continue;
    }
  }

  return found;
}

const DumpResults       &GetResults()        { return g_results;   }
const FoundFunctions    &GetFoundFunctions() { return g_funcs;     }
const FoundGlobals      &GetFoundGlobals()   { return g_globals;   }
const DeepScanV4Results &GetV4Results()      { return g_v4results; }
const FoundVtables      &GetFoundVtables()   { return g_vtables;   }

uintptr_t GetVtableForClass(const char *className) {
  for (int i = 0; i < g_results.count; i++) {
    if (strcmp(g_results.entries[i].category, "RTTI") == 0 &&
        strcmp(g_results.entries[i].name, className) == 0)
      return g_results.entries[i].address;
  }
  return 0;
}

bool WriteGlobalFlag(uintptr_t addr, bool value) {
  if (!addr) return false;
  __try { *(uint8_t *)addr = value ? 1 : 0; return true; }
  __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool ToggleGlobalFlag(uintptr_t addr) {
  if (!addr) return false;
  __try { *(uint8_t *)addr ^= 1; return true; }
  __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

uint8_t ReadGlobalFlag(uintptr_t addr) {
  if (!addr) return 0;
  __try { return *(uint8_t *)addr; }
  __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}

bool RunFullDump() {
  DWORD t0 = GetTickCount();
  g_results = {};
  g_vtables = {};
  g_funcs   = {};
  g_globals = {};

  int rttiN   = ScanRTTI();

  // Bulunan vtable'ları GameManager'a aktar (sadece henüz 0 olanları)
  if (g_vtables.CAddPlayer)
    GameManager::SetRttiVtable("CAddPlayer",       g_vtables.CAddPlayer);
  if (g_vtables.CRemovePlayer)
    GameManager::SetRttiVtable("CRemovePlayer",    g_vtables.CRemovePlayer);
  if (g_vtables.CSelectEventOpt)
    GameManager::SetRttiVtable("CSelectEventOpt",  g_vtables.CSelectEventOpt);
  if (g_vtables.CSetGamePlayOpts)
    GameManager::SetRttiVtable("CSetGamePlayOpts", g_vtables.CSetGamePlayOpts);
  if (g_vtables.CStartGame)
    GameManager::SetRttiVtable("CStartGame",       g_vtables.CStartGame);
  if (g_vtables.CPauseGame)
    GameManager::SetRttiVtable("CPauseGame",       g_vtables.CPauseGame);

  g_results.complete   = true;
  g_results.scanTimeMs = GetTickCount() - t0;

  LOG_OK("[RTTI-SCAN] " << rttiN << " sinif | "
         << g_results.scanTimeMs << "ms");
  if (g_vtables.CAddPlayer)
    LOG_OK("[RTTI-SCAN] CAddPlayerCommand: 0x" << std::hex << g_vtables.CAddPlayer);
  if (g_vtables.CRemovePlayer)
    LOG_OK("[RTTI-SCAN] CRemovePlayerCommand: 0x" << std::hex << g_vtables.CRemovePlayer);
  if (g_vtables.CSelectEventOpt)
    LOG_OK("[RTTI-SCAN] CSelectEventOptionCommand: 0x" << std::hex << g_vtables.CSelectEventOpt);

  return rttiN > 0;
}

int ScanExports()           { return 0; }
int ScanXrefs()             { return 0; }
int DeepScanFunctions()     { return 0; }
int DeepScanV4()            { return 0; }
int ScanAllTextHandlers()   { return 0; }
int FollowCallChains()      { return 0; }
int CrossValidateWithDump() { return 0; }
int BreakpointVerify()      { return 0; }
int FingerprintScan()       { return 0; }

} // namespace RuntimeDumper
