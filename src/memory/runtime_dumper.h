#pragma once

// RTTI tarayici - sinif vtable'larini ve string referanslarini bulur

#include "../config.h"

namespace RuntimeDumper {

struct DumpEntry {
  const char *category;
  char name[128];
  uintptr_t address;
  bool found;
};

constexpr int MAX_DUMP_ENTRIES = 512;

struct DumpResults {
  DumpEntry entries[MAX_DUMP_ENTRIES];
  int count = 0;
  int rttiCount = 0;
  int stringCount = 0;
  int exportCount = 0;
  int xrefCount = 0;
  int deepCount = 0;
  int deepV4Count = 0;
  bool complete = false;
  DWORD scanTimeMs = 0;
};


struct FoundFunctions {
  uintptr_t toggleFOW = 0;
  uintptr_t toggleDebug = 0;
  uintptr_t toggleAllowTraits = 0;
  uintptr_t instantBuild = 0;
  uintptr_t teleport = 0;
  uintptr_t observer = 0;
  uintptr_t nuke = 0;
  uintptr_t experience = 0;
  uintptr_t tagSwitch = 0;
  uintptr_t aiToggle = 0;
  uintptr_t yesman = 0;
  uintptr_t manpower = 0;
  uintptr_t allowDiplo = 0;
};

struct FoundGlobals {
  uintptr_t fowFlag = 0;
  uintptr_t debugFlag = 0;
  uintptr_t allowTraitsFlag = 0;
  uintptr_t instantBuildFlag = 0;
  uintptr_t teleportFlag = 0;
  uintptr_t aiFlag = 0;
  uintptr_t yesmanFlag = 0;
  uintptr_t manpowerFlag = 0;
  uintptr_t allowDiploFlag = 0;
  uintptr_t nukeFlag = 0;
  uintptr_t observerFlag = 0;
  uintptr_t xpFlag = 0;
  uintptr_t tagFlag = 0;
};

struct DeepScanVerification {
  const char *name;
  uintptr_t address;
  int confidence;
  int methodsUsed;
  bool xrefVerified;
  bool breakpointTested;
  bool patternMatched;
  bool callChainValid;
  char methodsDetail[256];
};

constexpr int MAX_VERIFICATIONS = 64;

struct DeepScanV4Results {
  DeepScanVerification entries[MAX_VERIFICATIONS];
  int count = 0;
  int totalHandlersFound = 0;
  int totalFlagsFound = 0;
  int totalBreakpointHits = 0;
  int avgConfidence = 0;
  DWORD v4ScanTimeMs = 0;
};

bool RunFullDump();
const DumpResults &GetResults();

int ScanRTTI();
int ScanExports();
int ScanXrefs();
int DeepScanFunctions();
int DeepScanV4();
int ScanAllTextHandlers();
int FollowCallChains();
int CrossValidateWithDump();
int BreakpointVerify();
int FingerprintScan();

struct FoundVtables {
  uintptr_t CAddPlayer       = 0;
  uintptr_t CRemovePlayer    = 0;
  uintptr_t CSession         = 0;
  uintptr_t CGameLobby       = 0;
  uintptr_t CGameState       = 0;
  uintptr_t CStartGame       = 0;
  uintptr_t CSetGamePlayOpts = 0;
  uintptr_t CSelectEventOpt  = 0;
  uintptr_t CSetCoopHotJoin  = 0;
  uintptr_t CPauseGame       = 0;
  uintptr_t CIncreaseSpeed   = 0;
  uintptr_t CDecreaseSpeed   = 0;
  uintptr_t CClientOutOfSync = 0;
  uintptr_t CCrashCommand    = 0;
};

// Sonuçlar
const FoundFunctions &GetFoundFunctions();
const FoundGlobals &GetFoundGlobals();
const DeepScanV4Results &GetV4Results();
const FoundVtables &GetFoundVtables();
uintptr_t GetVtableForClass(const char *className);

// Global flag yazma (doğrudan bellek manipülasyonu)
bool WriteGlobalFlag(uintptr_t addr, bool value);
bool ToggleGlobalFlag(uintptr_t addr);
uint8_t ReadGlobalFlag(uintptr_t addr);

} // namespace RuntimeDumper
