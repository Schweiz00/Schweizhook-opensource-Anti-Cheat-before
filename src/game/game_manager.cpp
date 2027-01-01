#include "game_manager.h"
#include "../../libs/MinHook/include/MinHook.h"
#include "../memory/runtime_dumper.h"
#include "SchweizHook_features.h"
#include "pattern_provider.h"
#include "save_transfer.h"
#include <Psapi.h>
#include <TlHelp32.h>
#include <mutex>
#include <thread>
#include <atomic>
#include <vector>


// Extracted definitions

namespace GameManager {

std::mutex g_netPacketLogsMutex;

uintptr_t g_vtable_RemoveProductionLine = 0;
uintptr_t g_vtable_MoveCommand = 0;
uintptr_t g_vtable_NavalMissionMove = 0;
uintptr_t g_vtable_RequestReadyStatus = 0;
uintptr_t g_vtable_SetReadyStatus = 0;
uintptr_t g_vtable_ChatRequestSync = 0;
uintptr_t g_vtable_ChatSyncAll = 0;
uintptr_t g_vtable_SendChatMessageLock = 0;

bool g_antiMoveEnabled = false;
bool g_antiNavalEnabled = false;
bool g_antiCountryEnabled = false;
bool g_antiReadyEnabled = false;
bool g_antiBookmarkEnabled = false;
bool g_antiChatEnabled = false;

char g_lastRemoveProductionLineSnapshot[256] = {0};
bool g_hasRemoveProductionLineSnapshot = false;

static uintptr_t g_gameBase = 0;
static uintptr_t g_gameSize = 0;
static bool g_ready = false;
static ResolvedAddresses g_addrStatus;
static ScanResults g_scanResults;
static StaticMemoryDump g_staticDump;
extern bool g_myLocalGhost;
extern volatile bool g_triggerHotJoinCombo;

int g_activeSpoofEventId = 0;
int g_activeSpoofOptionIndex = 0;
bool g_enableEventSpoofing = false;
uintptr_t g_vtable_SelectEventOption = 0;

static void *pCSession = nullptr;
static void *pCGameState = nullptr;
static bool g_isHost = false;

static uintptr_t g_addr_DebugFlag = 0;
static uintptr_t g_addr_AntiCheatLogFlag = 0;
static uintptr_t g_addr_GameStateInstance = 0;
static uintptr_t g_addr_AllowTraitsFlag = 0;
static bool g_antiCheatLogBypass = false;

typedef void *(__fastcall *fn_CLogStream)(void *pThis, const char *Log);
typedef void *(__fastcall *fn_COperator)(void *pThis, __int64 *Log);
static fn_CLogStream pCLogStreamTramp = nullptr;
static fn_COperator pCOperatorTramp = nullptr;
static bool g_hostIPAddressFlag = false;        // bAddress mimic
static bool g_hostIPGrabberEnabled = false;
static std::string g_currentHostIP = "";
static std::vector<std::string> g_hostIPHistory;
static std::mutex g_hostIPMutex;

static bool g_fowDisabled = false;
static bool g_debugEnabled = false;
static bool g_allowTraits = false;
static bool g_ghostJoin = false;
static bool g_fakeHost = false;
static bool g_wasFakeHostBeforeLoad = false;
static bool g_instantBuild = false;
static bool g_infinitePause = false;
static bool g_hotjoinBypass = false;
static bool g_hotjoinPatched = false;
static unsigned char g_hotjoinOrigBytes[6];
static int g_hotjoinPatchSize = 0;

static uintptr_t g_addr_SessionPost = 0;
static uintptr_t g_addr_GameSetPlayer = 0;
static uintptr_t g_addr_CrashFix = 0;
static uintptr_t g_addr_MultiConfig = 0;
static uintptr_t g_addr_GetCCommand = 0;
static uintptr_t g_addr_SetAI = 0;
static uintptr_t g_addr_AddPlayer = 0;

// Chat 5-saniye cooldown kontrolu (IDA: sub_141E448D0).
// "gonderebilir miyim?" -> 0 donerse "posting too frequently, wait 5s".
// Ilk 3 bayti B0 01 C3 (mov al,1; ret) yapinca hep TRUE -> sinirsiz chat.
static uintptr_t g_addr_ChatCooldown = 0;
static unsigned char g_chatCooldownOrig[3] = {0};
static bool g_unlimitedChat = false;

// --- OZEL CHAT GONDERICI (menuden ozel isim + mesaj) ---
// CPlayerLobby constructor'ini (sub_1418588C0) hook'lariz -> lobi ACILINCA
// chat penceresi (=CPlayerLobby) OTOMATIK yakalanir, kullanicinin mesaj
// atmasina GEREK YOK. Kanal *(pencere+88), gonderim aninda okunur.
// Sonra oyunun kendi payload/komut kuruculariyla (sub_1422D0610 /
// sub_1422D2C30) OZEL isim+metin iceren komut kurulup CSessionPost ile
// gonderilir. Gonderen ismi payload+48'e gomulu (Execute ezmez) -> chat
// ozel ismi gosterir.
typedef void *(__fastcall *fn_PlayerLobbyCtor)(void *a1, void *a2);
typedef __int64(__fastcall *fn_BuildChatMsg)(void *obj80, void *textCS,
                                             void *nameCS);
typedef __int64(__fastcall *fn_ChatMsgCtor)(void *obj56, void *payload,
                                            void *channelRef, __int64 a4);
// CPlayerLobby chat gosterim handler'i (sub_14185C410): (pencere, mesaj) ->
// mesaji chat penceresine yazar. Yerel gosterim icin DOGRUDAN cagrilir.
typedef void(__fastcall *fn_ChatDisplay)(void *playerLobby, void *msg);
static fn_PlayerLobbyCtor pLobbyCtorTramp = nullptr;
static fn_BuildChatMsg pBuildChatMsg = nullptr;
static fn_ChatMsgCtor pChatMsgCtor = nullptr;
static fn_ChatDisplay pChatDisplay = nullptr;      // cagirilan (hook varsa tramp)
static fn_ChatDisplay pChatDisplayTramp = nullptr; // MinHook trampolini
static void *g_chatWindow = nullptr; // AKTIF chat penceresi (display handler'dan taze tutulur)

// CSendChatMessage::Execute (sub_1422D3420) ve ref-resolver (sub_14220A3D0).
// Execute her chat komutu islenirken (GELEN mesajlar dahil) cagrilir; oradan
// KESIN cozulen kanal ref'ini (cmd+0x28, id+gen) yakalayip kendi gonderimimizde
// kullaniriz -> komut host'ta da gecerli olur, karsi taraf da gorur.
typedef void(__fastcall *fn_ChatExecute)(void *cmd);
typedef long long(__fastcall *fn_RefResolve)(void *pRef);
static fn_ChatExecute pChatExecuteTramp = nullptr;
static fn_RefResolve pRefResolve = nullptr;
static volatile unsigned long long g_chatChannelRef = 0;

// Oyunun KENDI chat gonderiminden (sen normal mesaj yazinca) CSessionPost
// hook'unda yakalanan GERCEK session + kanal ref. Kendi ozel gonderimimiz
// bunlari birebir kullanir -> oyunun tam parametreleri -> karsi taraf gorur.
// GERCEK CSendChatMessage vtable + session + kanal ref — oyunun kendi chat
// komutundan RTTI ile yakalanir (hk_CSessionPost). Komutu ELLE kururken
// kullanilir (ctor imzasi bu komut ailesinde BENZERSIZ DEGIL, IDA ile
// dogrulandi: ayni prolog+test r8 birden fazla ctor'da var).
static void *g_realChatVtable = nullptr;
static void *g_realChatSession = nullptr;
static volatile unsigned long long g_realChatChannelRef = 0;

// Dosyada asagida tanimli; HookGameFunctions ondan once kullaniyor.
static void *__fastcall hk_PlayerLobbyCtor(void *a1, void *a2);
static void __fastcall hk_ChatDisplay(void *a1, void *a2);
static void __fastcall hk_ChatExecute(void *cmd);
bool IsCustomChatReady();

typedef bool(__fastcall *fn_CSessionPost)(void *pThis, CCommand *pCommand,
                                          bool ForceSend);
static fn_CSessionPost pCSessionPostHook = nullptr;
static fn_CSessionPost pCSessionPostTramp = nullptr;

typedef __int64(__fastcall *fn_CGameStateSetPlayer)(void *pThis, int *pTag);
static fn_CGameStateSetPlayer pCGameStateSetPlayerTramp = nullptr;
static void *g_pCGameState = nullptr;



typedef void *(__fastcall *fn_CCrashFix)(void *pThis, unsigned int a1);
static fn_CCrashFix pCCrashFixFunc = nullptr;
static fn_CCrashFix pCCrashFixTramp = nullptr;

typedef void* (__fastcall* fn_CPauseGameFunc)(void* pthis, __int64 a2, char a3);
static fn_CPauseGameFunc pCPauseGameFunc = nullptr;

typedef void* (__fastcall* fn_CIncreaseSpeedFunc)(void* pThis);
static fn_CIncreaseSpeedFunc pCIncreaseSpeedFunc = nullptr;

typedef void* (__fastcall* fn_CCrashFunc)(void* pThis, unsigned int a1);
static fn_CCrashFunc pCCrashFunc = nullptr;

typedef void* (__fastcall* fn_CStartGameCommandFunc)(void* pThis);
static fn_CStartGameCommandFunc pCStartGameCommandFunc = nullptr;

typedef CMultiplayerConfig *(__fastcall *fn_MultiConfig)(void *pThis,
                                                         void *Unknown,
                                                         DWORD *PlayerName,
                                                         __int64 Configuration,
                                                         bool isGameOwner);
static fn_MultiConfig pMultiConfigFunc = nullptr;
static fn_MultiConfig pMultiConfigTramp = nullptr;

typedef LPVOID(__fastcall *fn_GetCCommand)(__int64 a1);
static fn_GetCCommand pGetCCommandFunc = nullptr;

typedef CAiEnableCommand *(__fastcall *fn_SetAI)(void *pThis, int *tag,
                                                 int toggled);
static fn_SetAI pSetAIFunc = nullptr;

typedef CCommand* (__fastcall* fn_GetCustomDiffM)(void* pThis, __int64 a2, int a3);
static fn_GetCustomDiffM pBoostFunc = nullptr;

struct CString {
  char *_str;
};

typedef void *(__fastcall *fn_AddPlayer)(void *pThis, void *playerName,
                                         void *steamName, void *unknown, int nMachineId, bool bHotjoin,
                                         __int64 a7);
static fn_AddPlayer pAddPlayerHook = nullptr;
static fn_AddPlayer pAddPlayerTramp = nullptr;

typedef void (__fastcall *fn_AddHumanItem)(void *pThis, void *Human);
static fn_AddHumanItem pAddHumanItemHook  = nullptr;
static fn_AddHumanItem pAddHumanItemTramp = nullptr;

typedef void (__fastcall *fn_SetState)(long long pThis, int stateTarget);
static fn_SetState pSetStateTramp = nullptr;

static volatile bool g_allowNextStateChange = false;

void SetAllowNextStateChange(bool allow) { g_allowNextStateChange = allow; }

static void __fastcall hk_SetState(long long pThis, int stateTarget) {
  int a2 = stateTarget;
  // std::dec sart: onceki loglardan std::hex yapisik kalabiliyor ve durum
  // numarasi hex basiliyordu (15 -> "f" gibi), okumasi yaniltiyordu.
  LOG("[SetState] incoming=" << std::dec << stateTarget << " ("
      << SchweizHook::StateName(stateTarget) << ")");
  bool allow = SchweizHook::OnSetState(pThis, a2);
  if (!allow) { LOG("[SetState] BLOCKED"); return; }
  if (a2 != stateTarget) {
    LOG_OK("[SetState] " << std::dec << stateTarget << " -> " << a2 << " ("
           << SchweizHook::StateName(a2) << ")");
  }
  pSetStateTramp(pThis, a2);
}

typedef void (__fastcall *fn_NetDisconnect)(long long pThis);
static fn_NetDisconnect pNetDisconnectTramp = nullptr;

static void __fastcall hk_NetDisconnect(long long pThis) {
  bool allow = SchweizHook::OnNetDisconnect((void*)pThis);
  if (!allow) return;
  pNetDisconnectTramp(pThis);
}

typedef void (__fastcall *fn_MatchMakingLeave)(long long pThis);
static fn_MatchMakingLeave pMatchMakingLeaveTramp = nullptr;

static void __fastcall hk_MatchMakingLeave(long long pThis) {
  bool allow = SchweizHook::OnMatchMakingLeave((void*)pThis);
  if (!allow) return;
  pMatchMakingLeaveTramp(pThis);
}

static char g_emptyStr[4] = {0, 0, 0, 0};
volatile bool g_triggerHotJoinCombo = false;

static char g_myLocalSteamName[64] = {0};
static bool g_myNameDetected = false;
static bool g_ghostIsHost = false;
static int g_addPlayerCallIndex = 0;

static uintptr_t g_addPlayerVtable = 0;

static void LobbyPlayers_AddOrUpdate(int mid, const char* name);
extern volatile bool g_bindGameKickToBotKick;
extern char g_fakeBotName[128];

bool g_antiDesyncEnabled = false;
int g_blockedDesyncCount = 0;

bool g_netAnalyzerEnabled = false;
std::vector<NetPacketLog> g_netPacketLogs;

void ClearNetPacketLogs() {
  std::lock_guard<std::mutex> lock(g_netPacketLogsMutex);
  g_netPacketLogs.clear();
}

std::vector<NetPacketLog> GetNetPacketLogsCopy() {
  std::lock_guard<std::mutex> lock(g_netPacketLogsMutex);
  return g_netPacketLogs;
}

static uintptr_t g_vtable_RemovePlayer = 0;
static uintptr_t g_vtable_SetGamePlayOptions = 0;
static uintptr_t g_vtable_SetHotJoin = 0;
static uintptr_t g_vtable_SelectBookmark = 0;
static uintptr_t g_vtable_SetDifficulty = 0;
static uintptr_t g_vtable_SetGameRule = 0;
static uintptr_t g_vtable_SetCountryController = 0;

static uintptr_t g_vtable_StartGame = 0;
static uintptr_t g_vtable_IncreaseSpeed = 0;
static uintptr_t g_vtable_DecreaseSpeed = 0;
static uintptr_t g_vtable_PauseGame = 0;
static uintptr_t g_vtable_OutOfSync = 0;
static uintptr_t g_vtable_ConnectionLost = 0;
static uintptr_t g_vtable_ServerLost = 0;
static uintptr_t g_vtable_Disconnect = 0;
static uintptr_t g_vtable_SetRandomSeed = 0;
static uintptr_t g_vtable_SetGameUniqueId = 0;
static uintptr_t g_vtable_SetDLCsCommand = 0;
static bool g_vtablesInitialized = false;

void SetRttiVtable(const char *key, uintptr_t vtable) {
  if (!key || !vtable) return;
#define FILL(field, k) if (strcmp(key, k) == 0 && !(field)) { (field) = vtable; \
    LOG_OK("[RTTI->GM] " k " vtable: 0x" << std::hex << vtable); return; }

  FILL(g_addPlayerVtable,         "CAddPlayer")
  FILL(g_vtable_RemovePlayer,     "CRemovePlayer")
  FILL(g_vtable_SelectEventOption,"CSelectEventOpt")
  FILL(g_vtable_SetGamePlayOptions,"CSetGamePlayOpts")
  FILL(g_vtable_StartGame,        "CStartGame")
  FILL(g_vtable_PauseGame,        "CPauseGame")
#undef FILL
}

static unsigned char g_lastCmdSnapshot[256] = {0};
static bool g_hasCmdSnapshot = false;

static CCommand *g_lastRemovePlayerCmd = nullptr;
static int g_kickReplayPlayerIndex = -1;
static bool g_kickReplayPending = false;

static constexpr int BUFF_COUNTRY_COUNT = 256;
static unsigned char g_buffCmdSnapshots[BUFF_COUNTRY_COUNT][256] = {0};
static bool g_buffCmdCaptured[BUFF_COUNTRY_COUNT] = {false};
static char g_buffCountryNames[BUFF_COUNTRY_COUNT][48] = {0};
static int g_buffCapturedCount = 0;
static bool g_buffReplayPending = false;
static void *g_buffSessionPtr = nullptr;

static bool g_engineDosActive = false;
static bool g_engineFreezeActive = false;
static bool g_pauseBypassOnce = false;
static bool g_speedBypassOnce = false;

bool g_forceTimeLock = false;
int g_targetSpeed = 0;
static int g_actualGameSpeed = 3;
static bool g_isGamePaused = true;

bool bCustomSteamNameEnabled = false;
char szCustomSteamName[64] = {0};

bool bCustomInGameNameEnabled = false;
char szCustomInGameName[32] = {0};

int g_activeTagId = 1;
static int g_detectedTagId = 1;

int GetStaticTag() { return g_activeTagId; }

int GetDetectedTag() { return g_detectedTagId; }

void ResetAllBuffSnapshots() {
  memset(g_buffCmdSnapshots, 0, sizeof(g_buffCmdSnapshots));
  memset(g_buffCmdCaptured, 0, sizeof(g_buffCmdCaptured));
  memset(g_buffCountryNames, 0, sizeof(g_buffCountryNames));
  g_buffCapturedCount = 0;
  g_buffSessionPtr = nullptr;
  LOG_OK(
      "[BUFF] Tum snapshot'lar sifirlandi! Lobide slider'lari tekrar oynatin.");
}

static void ResolveRTTIName(uintptr_t cmdVtable, char *outName, int outSize) {
  strncpy(outName, "UNKNOWN", outSize - 1);
  __try {
    uintptr_t pCOL = *(uintptr_t *)(cmdVtable - 8);
    if (pCOL > 0x10000) {
      DWORD typeDescOffset = *(DWORD *)(pCOL + 12);
      if (typeDescOffset > 0 && typeDescOffset < g_gameSize) {
        uintptr_t typeDescAddr = g_gameBase + typeDescOffset;
        const char *name = (const char *)(typeDescAddr + 16);
        if (name[0] == '.' && name[1] == '?') {
          const char *start = name + 4;
          size_t len = strlen(start);
          if (len > 2 && len < (size_t)(outSize - 1)) {
            size_t copyLen = len;
            if (start[len - 1] == '@' && start[len - 2] == '@')
              copyLen = len - 2;
            memcpy(outName, start, copyLen);
            outName[copyLen] = '\0';
          }
        } else {
          strncpy(outName, name, outSize - 1);
        }
      }
    }
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    strncpy(outName, "RTTI_FAIL", outSize - 1);
  }
}

// CSendChatMessage vtable'ini BASLANGICTA RTTI ile bulur (oyun-ici chat
// aktivitesi beklemeden). Benzersiz sinif-adi string'inden yururuz:
//   ".?AVCSendChatMessage@CChatBuffer@@"  (TypeDescriptor+0x10)
//   -> TypeDescriptor = str-0x10 ; tdOffset = TD-base
//   -> Complete Object Locator: COL+12 == tdOffset, COL+0 == 1 (x64 imza)
//   -> vtable: [vtable-8] == COL (mutlak adres)
// Hardcoded adres yok; sadece essiz string -> guncelleme-proof.
static void *ResolveChatVtableViaRTTI() {
  uintptr_t base = g_gameBase;
  uintptr_t size = g_gameSize;
  if (!base || !size)
    return nullptr;
  __try {
    static const char kName[] = ".?AVCSendChatMessage@CChatBuffer@@";
    size_t nlen = sizeof(kName) - 1;

    // 1) essiz RTTI sinif-adi string'ini bul
    uintptr_t strAddr = 0;
    for (uintptr_t p = base; p + nlen < base + size; ++p) {
      if (*(const char *)p == '.' && memcmp((const void *)p, kName, nlen) == 0) {
        strAddr = p;
        break;
      }
    }
    if (!strAddr)
      return nullptr;

    // 2) TypeDescriptor ve offseti
    uintptr_t td = strAddr - 0x10;
    unsigned int tdOffset = (unsigned int)(td - base);

    // 3) Complete Object Locator (COL+12 == tdOffset, COL+0 imza 0/1)
    uintptr_t col = 0;
    for (uintptr_t p = base; p + 16 <= base + size; p += 4) {
      if (*(unsigned int *)p == tdOffset) {
        uintptr_t c = p - 12;
        if (c >= base) {
          unsigned int sig = *(unsigned int *)c;
          if (sig == 0 || sig == 1) {
            col = c;
            break;
          }
        }
      }
    }
    if (!col)
      return nullptr;

    // 4) vtable: [vtable-8] == COL (mutlak) -> vtable = konum + 8.
    //    Dogrulama: vtable[0] modul icinde bir kod pointer'i olmali.
    for (uintptr_t p = base; p + 16 <= base + size; p += 8) {
      if (*(uintptr_t *)p == col) {
        uintptr_t vt = p + 8;
        uintptr_t slot0 = *(uintptr_t *)vt;
        if (slot0 >= base && slot0 < base + size)
          return (void *)vt;
      }
    }
    return nullptr;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    return nullptr;
  }
}

// Genel: bir komut sinifinin vtable'ini RTTI sinif-adi string'inden bulur.
// ResolveChatVtableViaRTTI ile ayni zincir (string -> TypeDescriptor -> COL ->
// vtable). Hardcoded adres yok -> oyun guncellense bile bozulmaz.
// kName ornegi: ".?AVCSetRandomSeed@@"
static uintptr_t ResolveCommandVtableViaRTTI(const char *kName) {
  uintptr_t base = g_gameBase;
  uintptr_t size = g_gameSize;
  if (!base || !size || !kName)
    return 0;
  __try {
    size_t nlen = strlen(kName);
    if (nlen < 3)
      return 0;

    // 1) essiz RTTI sinif-adi string'ini bul
    uintptr_t strAddr = 0;
    for (uintptr_t p = base; p + nlen < base + size; ++p) {
      if (*(const char *)p == kName[0] &&
          memcmp((const void *)p, kName, nlen) == 0) {
        strAddr = p;
        break;
      }
    }
    if (!strAddr)
      return 0;

    // 2) TypeDescriptor ve offseti (name alani TD+0x10'dadir)
    uintptr_t td = strAddr - 0x10;
    unsigned int tdOffset = (unsigned int)(td - base);

    // 3) Complete Object Locator (COL+12 == tdOffset, COL+0 imza 0/1)
    uintptr_t col = 0;
    for (uintptr_t p = base; p + 16 <= base + size; p += 4) {
      if (*(unsigned int *)p == tdOffset) {
        uintptr_t c = p - 12;
        if (c >= base) {
          unsigned int sig = *(unsigned int *)c;
          if (sig == 0 || sig == 1) {
            col = c;
            break;
          }
        }
      }
    }
    if (!col)
      return 0;

    // 4) vtable: [vtable-8] == COL (mutlak) -> vtable = konum + 8.
    for (uintptr_t p = base; p + 16 <= base + size; p += 8) {
      if (*(uintptr_t *)p == col) {
        uintptr_t vt = p + 8;
        uintptr_t slot0 = *(uintptr_t *)vt;
        if (slot0 >= base && slot0 < base + size)
          return vt;
      }
    }
    return 0;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    return 0;
  }
}

// Kisa sinif adindan (or. "CSelectEventOptionCommand") canli vtable cozer.
static uintptr_t ResolveClassVtableByName(const char *shortName) {
  if (!shortName || !shortName[0])
    return 0;
  char mangled[192];
  _snprintf_s(mangled, sizeof(mangled), _TRUNCATE, ".?AV%s@@", shortName);
  return ResolveCommandVtableViaRTTI(mangled);
}

// Vtable'lari yalnizca RTTI sinif adlarindan cozer; statik adres yok.
static uintptr_t g_vtable_ReopenLobby = 0;
static uintptr_t g_vtable_ReqSyncRTTI = 0;
static void InitCommandVtablesViaRTTI() {
  if (g_vtablesInitialized || g_gameBase == 0)
    return;
  if (!g_vtable_IncreaseSpeed)
    g_vtable_IncreaseSpeed =
        ResolveCommandVtableViaRTTI(".?AVCIncreaseGameSpeedCommand@@");
  if (!g_vtable_DecreaseSpeed)
    g_vtable_DecreaseSpeed =
        ResolveCommandVtableViaRTTI(".?AVCDecreaseGameSpeedCommand@@");
  if (!g_vtable_PauseGame)
    g_vtable_PauseGame = ResolveCommandVtableViaRTTI(".?AVCPauseGame@@");
  if (!g_vtable_SetRandomSeed)
    g_vtable_SetRandomSeed = ResolveCommandVtableViaRTTI(".?AVCSetRandomSeed@@");
  if (!g_vtable_SetGameUniqueId)
    g_vtable_SetGameUniqueId =
        ResolveCommandVtableViaRTTI(".?AVCSetGameUniqueId@@");
  if (!g_vtable_SetDLCsCommand)
    g_vtable_SetDLCsCommand =
        ResolveCommandVtableViaRTTI(".?AVCSetDLCsCommand@@");
  g_vtable_ReopenLobby =
      ResolveCommandVtableViaRTTI(".?AVCReopenLobbyCommand@@");
  g_vtable_ReqSyncRTTI =
      ResolveCommandVtableViaRTTI(".?AVCRequestGameStateSynchCommand@@");
  g_vtablesInitialized = true;
  LOG_OK("[RTTI] Vtable cozumleme tamamlandi");
}



// ── Event odul sistemi ──────────────────────────────────────────────────
// IDA'dan cikarilan zincir (hoi4.exe 1.16.x):
//
//   CSelectEventOptionCommand::Execute   [vtable slot 10, +0x50]
//     -> CEvent::ExecuteOption(pEvent, pScope, optionIndex)
//        -> ExecuteEffectList(option + 0x120, pScope)
//           -> effectList->vtable[0x60](pScope)     <- effect'ler burada calisir
//
// Onemli: effect'in NE oldugu event script'inde sabittir (degistiremeyiz),
// ama pScope tamamen komuttan gelir -> odulun KIME gidecegini biz secebiliriz.
// CSelectEventOptionCommand::IsValid scope'u DOGRULAMIYOR (sadece debug assert).
// Tek sert kosul: event'in pending listesinde gercekten var olmasi.

// Offset'lerin bir kismi pattern eslesmesinin byte'larindan RUNTIME'da
// okunur (bkz. ResolveEventOffsets). Asagidaki degerler 1.16.x icin
// dogrulanmis varsayilanlardir; oyun guncellenirse resolver bunlari ezer.
// Bu yuzden constexpr DEGIL.
// CSelectEventOptionCommand ctor  (IDA: sub_141527B30)
//   ctor(this, pendingKey, pEvent, &countryTag, pScope, optionIndex)
//
// DIKKAT: 4. argüman ULKE TAG'i, 6. argüman OPTION INDEX'tir.
// IDA: Execute (sub_141527E00) satir 556:
//     CEvent::ExecuteOption( pEvent, cmd+0x38 /*scope*/, cmd[58] /*=0xE8*/ )
// option dizisi de ayni alanla indeksleniyor:
//     *(QWORD*)(*(QWORD*)(pEvent+872) + 8 * cmd[58])
// cmd+0x34 ise ULKE TAG'idir (Execute satir 576: GetCountry(cmd+0x34)).
// IsValid'in "> 0" sarti bu yuzden vardir -- gecerli bir tag bekler,
// option index degil.
typedef void *(__fastcall *fn_SelectEventOptionCtor)(void *pThis, int pendingKey,
                                                     void *pEvent,
                                                     int *pCountryTag,
                                                     void *pScope,
                                                     int optionIndex);
static fn_SelectEventOptionCtor pSelectEventOptionCtor = nullptr;

// Oyunun kendisi bu komutu boyle kuruyor (IDA: sub_1412249F0):
//   v7 = sub_1421B4B50(240);              <- havuzdan 240 byte
//   v7 = sub_141527B30(v7, key, pEvent, &opt, pScope, x);
//   sub_14223BBC0(session, v7, 0);        <- post
// GetCCommand'in parametresi TYPE ID DEGIL, BYTE CINSINDEN BOYUTTUR.
// Artik imzadan turetiliyor (ResolveEventOffsets, sub_1412249F0 icindeki
// "mov ecx, 240"). Komut struct'i buyurse bu deger kayar -> alloc kucuk kalir,
// o yuzden sabit birakilmadi. Dizi boyutu olarak KULLANILMIYOR (sadece alloc
// argumani), o yuzden mutable olmasi sorun degil.
size_t SELECT_EVENT_OPTION_CMD_SIZE = 240;

namespace EventOffsets {
// CGameState  -- CGameStateFindPendingEvent pattern'inden turetilir
uintptr_t GS_PENDING_ARRAY = 1376; // 0x560
uintptr_t GS_PENDING_COUNT = 1388; // 0x56C
size_t PENDING_STRIDE = 56;        // 14 DWORD

// PendingEvent (sabit -- pattern'den turetilmiyor)
constexpr uintptr_t PE_KEY = 0x00;
constexpr uintptr_t PE_EVENT = 0x08;
constexpr uintptr_t PE_SCOPE = 0x10;

// CEvent  -- CEventOptionArray/CountAccess pattern'lerinden turetilir
constexpr uintptr_t EV_ID = 0x0C;
uintptr_t EV_OPTION_ARRAY = 0x368; // 872
uintptr_t EV_OPTION_COUNT = 0x374; // 884

// CSelectEventOptionCommand -- ctor + Fields pattern'lerinden turetilir
uintptr_t CMD_PENDING_KEY = 0x28;
uintptr_t CMD_EVENT_REF = 0x2C;
uintptr_t CMD_COUNTRY_TAG = 0x34; // IsValid "> 0" sarti burayi dener
uintptr_t CMD_SCOPE = 0x38;
// Gercek option index burada. Execute bunu ExecuteOption'a gecirir ve option
// dizisini bununla indeksler. SIG_SelectEventOptionFields deseninin sonundaki
// "89 83 ? ? ? ?" (mov [rbx+0xE8], eax) icinden runtime'da okunur -- bu alan
// kayarsa komut sessizce hicbir sey yapmaz, o yuzden sabit birakilmamali.
uintptr_t CMD_OPTION_INDEX = 0xE8;

// EventScope
// SCOPE_COUNTRY imzadan turetilir (EventScope::SetCountry "mov [rbx+8],eax").
// Odul yonlendirmesinde hedef ulke buraya yazildigi icin kayarsa odul yanlis
// ulkeye gider -> sabit birakilmadi. Digerleri EventScope ic offsetleri,
// nadiren kayar; kaymalarina karsi kod calisirken dogrulaniyor (asagida).
uintptr_t SCOPE_COUNTRY = 0x08;
constexpr uintptr_t SCOPE_ROOT = 0x18;
constexpr uintptr_t SCOPE_FROM = 0x20;
constexpr uintptr_t SCOPE_PREV = 0x28;
constexpr uintptr_t SCOPE_TARGET_ID = 0xA8;
constexpr size_t SCOPE_SIZE = 176; // 0xB0

bool g_resolved = false;
} // namespace EventOffsets

// Pattern eslesmesinin BASINDAN itibaren `at` byte sonrasindaki degeri okur.
// size 1 veya 4. Adres gecersizse varsayilani korur.
static bool ReadOffsetAt(uintptr_t base, int at, int size, uintptr_t &out) {
  if (!PatternScanner::IsValid(base))
    return false;
  __try {
    if (size == 1)
      out = *(unsigned char *)(base + at);
    else
      out = *(unsigned int *)(base + at);
    return true;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    return false;
  }
}

// Event sistemi offset'lerini pattern'lerden turetir.
// Amac: oyun guncellendiginde struct offsetleri kaydiginda kodu elle
// duzeltmek zorunda kalmamak -- degerler zaten instruction immediate'i
// olarak fonksiyonlarin icinde duruyor.
// ── Event sistemi imzalari ──────────────────────────────────────────────
// Dogrudan kaynakta. Her imza, ihtiyacimiz olan struct offsetlerini
// instruction immediate'i olarak zaten iceriyor; wildcard'lar tam o
// baytlarin uzerinde. Bu sayede offsetler hardcode edilmiyor, eslesmenin
// icinden okunuyor -> oyun guncellenip offsetler kaysa da kendini duzeltir.

// CGameState::FindPendingEvent  (IDA: sub_1401DA9C0)
//   mov rax,[rcx+0x560] / movsxd rcx,[rcx+0x56C] / imul r8,rcx,0x38
//   +3  = pending dizi offset (dword)
//   +10 = pending sayi offset (dword)
//   +17 = stride (byte)
static const char *SIG_FindPendingEvent =
    "48 8B 81 ? ? ? ? 48 63 89 ? ? ? ? 4C 6B C1 ? 4C 03 C0 49 3B C0 74 ? "
    "66 0F 1F 44 00 00 39 10 74 ? 48 83 C0 ? 49 3B C0 75 ? 33 C0 C3";

// CEvent::ExecuteOption icindeki option dizisi erisimi
//   mov rax,[rbx+0x368] / mov rcx,[rax+rdi*8]      +3 = option dizi offset
static const char *SIG_EventOptionArray =
    "48 8B 83 ? ? ? ? 48 8B ? 48 8B 0C F8 E8";

// CEvent::ExecuteOption icindeki option sayisi erisimi
//   mov eax,[rbx+0x374] / test eax,eax             +2 = option sayi offset
static const char *SIG_EventOptionCount =
    "8B 83 ? ? ? ? 85 C0 74 ? 3B ? 7D ?";

// CSelectEventOptionCommand::ctor  (IDA: sub_141527B30) - fonksiyon basindan
//   +59 = vtable lea rel32,  +71 = cmd pending key,  +75 = cmd event ref
static const char *SIG_SelectEventOptionCtor =
    "48 89 5C 24 ? 48 89 4C 24 ? 55 56 57 48 83 EC ? 49 8B F9 49 8B F0 8B EA "
    "48 8B D9 C6 41 08 00 C7 41 0C FF FF FF FF 33 C9 89 4B ? C7 43 ? 00 00 "
    "FF FF 66 89 4B ? 48 89 4B ? 48 8D 05 ? ? ? ? 48 89 03 89 53 ?";

// Ayni ctor icinde option index + scope yazimi
//   mov [rbx+0x34],eax / lea rcx,[rbx+0x38]        +4 = option idx, +8 = scope
static const char *SIG_SelectEventOptionFields =
    "8B 07 89 43 ? 48 8D 4B ? 48 8B 7C 24 ? 48 8B D7 E8 ? ? ? ? 90 8B 44 24 ? "
    "89 83 ? ? ? ?";

// SelectEventOption'i KURAN fonksiyon (IDA: sub_1412249F0). Komutu havuzdan
// ayirirken boyutu immediate olarak yaziyor:
//   48 8B F0              mov  rsi, rax
//   B9 F0 00 00 00        mov  ecx, 240        <- +4 = komut byte boyutu
//   E8 ? ? ? ?            call pool_alloc
//   ... (test/lea'lar) ... E8 = ctor cagrisi
// +4'teki dword komut boyutu. Struct buyurse burasi da buyur -> hep dogru.
static const char *SIG_SelectEventOptionCaller =
    "48 8B F0 B9 ? ? ? ? E8 ? ? ? ? 48 89 44 24 ? 48 85 C0 74 ? "
    "44 8B 97 ? ? ? ? 48 8D 4B ? 4C 8D 4B ? 44 89 54 24 ? 48 89 4C 24 ? "
    "4C 8B 43 ? 8B 53 ? 48 8B C8 E8";


typedef unsigned int(__fastcall *fn_EventIdFromString)(void *stdString,
                                                       __int64 zero);
typedef void *(__fastcall *fn_DbLookup)(int *typeAndId);
typedef unsigned int(__fastcall *fn_AddPendingEvent)(void *gs, void *pEvent,
                                                     int *pTag, void *pScope,
                                                     void *pTime,
                                                     unsigned int forcedKey);
typedef void *(__fastcall *fn_EventScopeCtor)(void *scope, int seed);
typedef void *(__fastcall *fn_EventScopeSetCountry)(void *scope, int *pTag,
                                                    char reset);

static fn_EventIdFromString pEventIdFromString = nullptr;
static fn_DbLookup pDbLookup = nullptr;
static fn_AddPendingEvent pAddPendingEvent = nullptr;
static fn_EventScopeCtor pEventScopeCtor = nullptr;
static fn_EventScopeSetCountry pEventScopeSetCountry = nullptr;

// Database lookup'a verilen tip kodu. Konsol kodunda sabit 50.
constexpr int DB_TYPE_EVENT = 50;
// CGameState icindeki gecerli tarih (saat cinsinden).
constexpr uintptr_t GS_CURRENT_DATE = 1128;
// --- Event atesleme zinciri imzalari ---

// EventIdFromString  (IDA: sub_1401F03A0)  "china.9" -> sayisal id
// Ayirt edici: B2 2E = mov dl,'.'  (nokta ile namespace/numara ayrimi)
static const char *SIG_EventIdFromString =
    "48 89 5C 24 ? 48 89 6C 24 ? 48 89 74 24 ? 57 41 56 41 57 48 81 EC ? ? ? "
    "? 48 8B D9 41 BE FF FF FF FF 45 8B C6 B2 2E E8";

// Database::LookupByTypeAndId  (IDA: sub_14220A3D0)  {50, id} -> CEvent*
static const char *SIG_DbLookup =
    "48 83 EC ? 8B 01 3D 68 12 00 00 76 ? 48 8B 05 ? ? ? ? 48 85 C0 74 ? "
    "48 8B D1 48 8B C8 E8";

// CGameState::AddPendingEvent  (IDA: sub_1401CAB70) -> key
// Ayirt edici: B9 B0 00 00 00 = mov ecx,176 (EventScope kopyasi icin alloc)
static const char *SIG_AddPendingEvent =
    "48 89 5C 24 ? 48 89 6C 24 ? 48 89 74 24 ? 57 41 54 41 55 41 56 41 57 "
    "48 83 EC ? 49 8B F9 4D 8B E0 4C 8B EA 4C 8B F1 B9 B0 00 00 00 E8";

// EventScope::ctor  (IDA: sub_1405286D0)
static const char *SIG_EventScopeCtor =
    "4C 8B C1 48 8D 05 ? ? ? ? 48 89 01 33 C9 41 89 48 08 41 C7 40 0C 01 00 "
    "00 00 41 C7 40 10 ? ? ? ? 49 89 48 30";

// EventScope::SetCountry  (IDA: sub_14052DD00)  scope+0x08 = tag
static const char *SIG_EventScopeSetCountry =
    "48 89 5C 24 ? 57 48 83 EC ? 48 8B FA 48 8B D9 45 84 C0 74 ? E8 ? ? ? ? "
    "8B 07 89 43 ? 48 8B 5C 24 ? 48 83 C4 ?";

// ---------------------------------------------------------------------------
//  CRequestGameStateSynchCommand fabrikasi   (IDA: sub_140DD2C40)
// ---------------------------------------------------------------------------
//  RTTI yuruyusuyle bulundu (sinif adi string -> TypeDescriptor -> COL -> vtable).
//
//  Fabrikanin yaptigi is:
//    obj = malloc(64)
//    obj+8  = 0 (byte)     obj+12 = 0xFFFFFFFF    obj+16 = 0
//    obj+24 = 0 (word)     obj+28 = 0 (qword)
//    *obj   = &CRequestGameStateSynchCommand::vftable
//    obj+20 = 0xFFFF0000
//    blob_init(obj+40)                      <- eski elle kurma bunu ATLIYORDU
//
//  Imzadan turetilenler (sabit adres YOK, guncelleme kendini duzeltir):
//    match+7  : dword  -> malloc boyutu (64)
//    match+57 : 48 8D 05 <rel32>, rel32 match+60'ta, sonraki komut match+64
//               vtable = match + 64 + rel32
static const char *SIG_ReqGameStateSyncCtor =
    "40 53 48 83 EC 20 B9 40 00 00 00 E8 ? ? ? ? 48 89 44 24 30 48 8B D8 "
    "48 85 C0 74 ? C6 40 08 00 48 8D 4B 28 C7 40 0C FF FF FF FF 33 C0 "
    "89 43 10 66 89 43 18 48 89 43 1C 48 8D 05 ? ? ? ? 48 89 03 "
    "C7 43 14 00 00 FF FF E8";

typedef void *(__fastcall *fn_ReqGameStateSyncCtor)();
static fn_ReqGameStateSyncCtor pReqGameStateSyncCtor = nullptr;
static uintptr_t g_reqSyncVtable = 0;
static int g_reqSyncSize = 0;

// ---------------------------------------------------------------------------
//  OYUNCU VERITABANI  (IDA: sub_1401DB460 = GetPlayerByMachineId)
// ---------------------------------------------------------------------------
//    v3 = BizimMakineId(session)
//    if (gamestate+260 <= 0) return gamestate+272;      // sahte kayit
//    dizi = *(gamestate+248)
//    for (i = dizi+152; *i != v3; i += 160)
//        if (++n >= gamestate+260) return gamestate+272; // BULUNAMADI
//    return dizi + 160*n;                                // bizim kaydimiz
//
//  Donen deger gamestate+272 ise oyun bizi kayitli oyuncu olarak GORMUYOR.
//  Bedava ve kesin bir test: tahmin yurutmeye gerek yok.
//
//  Imzadan turetilenler:
//    +36 dword -> oyuncu sayisi offseti (260)
//    +50 dword -> dizi offseti          (248)
//    +63 dword -> kimlik alani offseti  (152)
//    +80 dword -> kayit adimi           (160)
//    +92 dword -> "bulunamadi" offseti  (272)
static const char *SIG_FindPlayerByMachineId =
    "40 53 48 83 EC 20 48 8B D9 48 8B 0D ? ? ? ? 48 8B 01 FF 90 88 00 00 00 "
    "48 8B C8 E8 ? ? ? ? 48 63 8B ? ? ? ? 45 33 C0 85 C9 7E ? "
    "4C 8B 93 ? ? ? ? 4C 8B C9 41 8B D0 49 8D 8A ? ? ? ? 39 01 74 ? "
    "41 FF C0 48 FF C2 48 81 C1 ? ? ? ? 49 3B D1 7C ? 48 8D 83 ? ? ? ?";

// CRequestGameStateSynchCommand::Execute'un giris kapisi:
//    mov  rax, [rip+...]        <- gamestate globali
//    test rax, rax
//    jz   ...
//    cmp  byte ptr [rax+0A39h], 0    <- +2617 bayragi; 0 ise Execute HICBIR SEY yapmaz
//    jz   ...
//  +18 dword -> bayrak offseti (2617)
static const char *SIG_ResyncGate =
    "48 8B 05 ? ? ? ? 48 85 C0 0F 84 ? ? ? ? 80 B8 ? ? ? ? 00 0F 84";

namespace PlayerDb {
uintptr_t PLAYER_ARRAY = 248;
uintptr_t PLAYER_COUNT = 260;
uintptr_t PLAYER_ID = 152;
uintptr_t PLAYER_STRIDE = 160;
uintptr_t NOT_FOUND = 272;
uintptr_t RESYNC_FLAG = 2617;
} // namespace PlayerDb

typedef uintptr_t(__fastcall *fn_FindPlayerByMachineId)(uintptr_t gamestate);
static fn_FindPlayerByMachineId pFindPlayerByMachineId = nullptr;

// Resync spam'i saniyede birkac kez gonderim yapiyor; her birini loglamak
// konsolu kullanilmaz hale getiriyor. Spam tick'i bunu acip kapatir.
static bool g_reqSyncQuiet = false;

// Ag komutu imzalarini cozer. ResolveEventOffsets'ten ayri tutuldu:
// event sistemiyle ilgisi yok.
// Imza eslesmesi icinden ham okuma yapan POD yardimci.
// Ayri fonksiyon: __try, yikicisi olan nesne barindiran fonksiyonda kullanilamaz
// (MSVC C2712), LOG makrolari ise stream nesnesi yaratiyor.
static bool ReadDerivedDword(uintptr_t base, int off, uintptr_t &out) {
  __try {
    out = (uintptr_t)(*(unsigned int *)(base + off));
    return true;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    return false;
  }
}

static bool ReadRel32Target(uintptr_t base, int relOff, int nextOff,
                            uintptr_t &out) {
  __try {
    int rel = *(int *)(base + relOff);
    out = base + nextOff + (intptr_t)rel;
    return true;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    return false;
  }
}

void ResolveNetCommandOffsets() {
  // --- CRequestGameStateSynchCommand fabrikasi ---
  uintptr_t p =
      PatternScanner::FindPatternIDA("hoi4.exe", SIG_ReqGameStateSyncCtor);
  if (PatternScanner::IsValid(p)) {
    pReqGameStateSyncCtor = (fn_ReqGameStateSyncCtor)p;
    uintptr_t v;
    if (ReadDerivedDword(p, 7, v)) g_reqSyncSize = (int)v;
    if (ReadRel32Target(p, 60, 64, v)) g_reqSyncVtable = v;
    LOG_OK("[REQSYNC] ctor: 0x" << std::hex << p << "  vtable: 0x"
           << g_reqSyncVtable << std::dec << "  boyut: " << g_reqSyncSize);
  } else {
    pReqGameStateSyncCtor = nullptr;
    LOG_ERR("[REQSYNC] ctor imzasi eslesmedi - komut kurulamaz");
  }

  // --- Oyuncu veritabani arama fonksiyonu + offsetler ---
  uintptr_t q =
      PatternScanner::FindPatternIDA("hoi4.exe", SIG_FindPlayerByMachineId);
  if (PatternScanner::IsValid(q)) {
    pFindPlayerByMachineId = (fn_FindPlayerByMachineId)q;
    uintptr_t v;
    int hit = 0;
    if (ReadDerivedDword(q, 36, v)) { PlayerDb::PLAYER_COUNT = v;  hit++; }
    if (ReadDerivedDword(q, 50, v)) { PlayerDb::PLAYER_ARRAY = v;  hit++; }
    if (ReadDerivedDword(q, 63, v)) { PlayerDb::PLAYER_ID = v;     hit++; }
    if (ReadDerivedDword(q, 80, v)) { PlayerDb::PLAYER_STRIDE = v; hit++; }
    if (ReadDerivedDword(q, 92, v)) { PlayerDb::NOT_FOUND = v;     hit++; }
    LOG_OK("[PLAYERDB] FindPlayer: 0x" << std::hex << q << std::dec
           << "  dizi=" << PlayerDb::PLAYER_ARRAY
           << " sayi=" << PlayerDb::PLAYER_COUNT
           << " id=" << PlayerDb::PLAYER_ID
           << " adim=" << PlayerDb::PLAYER_STRIDE
           << " yok=" << PlayerDb::NOT_FOUND
           << "  (" << hit << "/5 turetildi)");
  } else {
    pFindPlayerByMachineId = nullptr;
    LOG_WARN("[PLAYERDB] FindPlayer imzasi eslesmedi - varsayilan offsetler");
  }

  // --- Resync kapisindaki bayrak offseti ---
  uintptr_t r = PatternScanner::FindPatternIDA("hoi4.exe", SIG_ResyncGate);
  if (PatternScanner::IsValid(r)) {
    uintptr_t v;
    if (ReadDerivedDword(r, 18, v)) PlayerDb::RESYNC_FLAG = v;
    LOG_OK("[PLAYERDB] Resync kapisi: 0x" << std::hex << r << std::dec
           << "  bayrak offset=" << PlayerDb::RESYNC_FLAG);
  } else {
    LOG_WARN("[PLAYERDB] Resync kapi imzasi eslesmedi - bayrak offseti varsayilan");
  }
}

// --- Teshis: oyuncu veritabani anlik goruntusu ---
// Tum ham okumalar burada; LOG'lar disarida (C2712).
struct PlayerDbSnapshot {
  uintptr_t gamestate;
  uintptr_t arrayPtr;
  uintptr_t ourEntry;
  uintptr_t notFoundAddr;
  int resyncFlag;
  int count;
  int ids[64];
  int idCount;
  bool registered;
  bool haveFindFn;
};

static bool ReadPlayerDbRaw(uintptr_t gs, PlayerDbSnapshot &s) {
  __try {
    s.gamestate = gs;
    s.resyncFlag = *(unsigned char *)(gs + PlayerDb::RESYNC_FLAG);
    s.count = *(int *)(gs + PlayerDb::PLAYER_COUNT);
    s.arrayPtr = *(uintptr_t *)(gs + PlayerDb::PLAYER_ARRAY);
    s.notFoundAddr = gs + PlayerDb::NOT_FOUND;

    s.idCount = 0;
    if (s.arrayPtr && s.count > 0) {
      int n = (s.count > 64) ? 64 : s.count;
      for (int i = 0; i < n; ++i) {
        uintptr_t e = s.arrayPtr + (uintptr_t)i * PlayerDb::PLAYER_STRIDE;
        s.ids[s.idCount++] = *(int *)(e + PlayerDb::PLAYER_ID);
      }
    }

    s.haveFindFn = (pFindPlayerByMachineId != nullptr);
    if (s.haveFindFn) {
      s.ourEntry = pFindPlayerByMachineId(gs);
      s.registered = (s.ourEntry != s.notFoundAddr);
    } else {
      s.ourEntry = 0;
      s.registered = false;
    }
    return true;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    return false;
  }
}

// Dosyada asagida tanimli (statik gamestate pointer'i cozer).
static uintptr_t ResolveGameStateForEvents();

void DumpPlayerDatabase() {
  uintptr_t gs = ResolveGameStateForEvents();
  if (!gs) {
    LOG_WARN("[PLAYERDB] GameState yok (lobide/oyunda degiliz?)");
    return;
  }

  PlayerDbSnapshot s = {};
  if (!ReadPlayerDbRaw(gs, s)) {
    LOG_ERR("[PLAYERDB] Okuma sirasinda exception");
    return;
  }

  LOG("");
  LOG("=========== OYUNCU VERITABANI ===========");
  LOG("  GameState      : 0x" << std::hex << s.gamestate << std::dec);
  LOG("  Resync bayragi : " << s.resyncFlag
      << (s.resyncFlag ? "  (ACIK - Execute calisir)"
                       : "  (KAPALI - Execute HICBIR SEY yapmaz)"));
  LOG("  Oyuncu sayisi  : " << s.count);
  LOG("  Dizi           : 0x" << std::hex << s.arrayPtr << std::dec);

  if (s.idCount == 0) {
    LOG("  -> Dizi bos: hicbir oyuncu kayitli gorunmuyor");
  } else {
    for (int i = 0; i < s.idCount; ++i)
      LOG("    [" << i << "] makineId=" << s.ids[i]
          << (s.ids[i] == 1 ? "   <- HOST" : ""));
    if (s.count > s.idCount)
      LOG("    ... (" << (s.count - s.idCount) << " kayit daha)");
  }

  if (!s.haveFindFn) {
    LOG_WARN("  Kayit testi yapilamadi (FindPlayer imzasi yok)");
  } else if (s.registered) {
    LOG_OK("  BIZ KAYITLIYIZ  -> kayit 0x" << std::hex << s.ourEntry << std::dec);
  } else {
    LOG_ERR("  BIZ KAYITLI DEGILIZ -> oyun bize sahte kayit (gamestate+"
            << PlayerDb::NOT_FOUND << ") veriyor");
  }
  LOG("=========================================");
  LOG("");
}

// --- Oyun ici oyuncu listesi (hedef secici icin) ---------------------------
// Ham okumalar burada, vektor kurulumu disarida (C2712: __try iceren
// fonksiyonda yikicisi olan nesne bulunamaz).
static int ReadGamePlayersRaw(uintptr_t gs, GamePlayer *buf, int maxCount) {
  int n = 0;
  __try {
    uintptr_t arr = *(uintptr_t *)(gs + PlayerDb::PLAYER_ARRAY);
    int count = *(int *)(gs + PlayerDb::PLAYER_COUNT);
    if (!arr || count <= 0)
      return 0;
    if (count > maxCount)
      count = maxCount;

    // Kendi kaydimizin adresi: oyunun kendi arama fonksiyonu bulur.
    // Bulamazsa gamestate+272 (sahte kayit) doner -- o zaman "ben" yok.
    uintptr_t mine = 0;
    uintptr_t notFound = gs + PlayerDb::NOT_FOUND;
    if (pFindPlayerByMachineId)
      mine = pFindPlayerByMachineId(gs);

    for (int i = 0; i < count; ++i) {
      uintptr_t e = arr + (uintptr_t)i * PlayerDb::PLAYER_STRIDE;
      buf[n].machineId = *(int *)(e + PlayerDb::PLAYER_ID);
      buf[n].isHost = (buf[n].machineId == 1);
      buf[n].isMe = (mine != 0 && mine != notFound && e == mine);
      ++n;
    }
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    n = 0;
  }
  return n;
}

std::vector<GamePlayer> GetGamePlayers() {
  std::vector<GamePlayer> out;
  uintptr_t gs = ResolveGameStateForEvents();
  if (!gs)
    return out;

  constexpr int MAX_PLAYERS = 64;
  GamePlayer buf[MAX_PLAYERS] = {};
  int n = ReadGamePlayersRaw(gs, buf, MAX_PLAYERS);

  for (int i = 0; i < n; ++i)
    out.push_back(buf[i]);
  return out;
}

uintptr_t GetHostPlayerEntry() {
  uintptr_t gs = ResolveGameStateForEvents();
  if (!gs)
    return 0;
  __try {
    uintptr_t arr = *(uintptr_t *)(gs + PlayerDb::PLAYER_ARRAY);
    int count = *(int *)(gs + PlayerDb::PLAYER_COUNT);
    if (!arr || count <= 0)
      return 0;
    if (count > 64)
      count = 64;
    for (int i = 0; i < count; ++i) {
      uintptr_t e = arr + (uintptr_t)i * PlayerDb::PLAYER_STRIDE;
      if (*(int *)(e + PlayerDb::PLAYER_ID) == 1) // makineId == 1 -> host
        return e;
    }
  } __except (EXCEPTION_EXECUTE_HANDLER) {
  }
  return 0;
}

// Event sistemi offsetlerini imzalardan turetir.
// Amac: oyun guncellendiginde struct offsetleri kaydiginda kodu elle
// duzeltmek zorunda kalmamak -- degerler zaten instruction immediate'i
// olarak fonksiyonlarin icinde duruyor.
void ResolveEventOffsets() {
  using namespace EventOffsets;
  int hit = 0;
  uintptr_t v;

  uintptr_t p = PatternScanner::FindPatternIDA("hoi4.exe", SIG_FindPendingEvent);
  if (PatternScanner::IsValid(p)) {
    if (ReadOffsetAt(p, 3, 4, v))  { GS_PENDING_ARRAY = v; hit++; }
    if (ReadOffsetAt(p, 10, 4, v)) { GS_PENDING_COUNT = v; hit++; }
    if (ReadOffsetAt(p, 17, 1, v)) { PENDING_STRIDE = (size_t)v; hit++; }
    LOG_OK("[EVENT] FindPendingEvent: 0x" << std::hex << p << std::dec);
  } else {
    LOG_WARN("[EVENT] FindPendingEvent imzasi eslesmedi, varsayilan offsetler");
  }

  p = PatternScanner::FindPatternIDA("hoi4.exe", SIG_EventOptionArray);
  if (PatternScanner::IsValid(p) && ReadOffsetAt(p, 3, 4, v)) {
    EV_OPTION_ARRAY = v;
    hit++;
  }

  p = PatternScanner::FindPatternIDA("hoi4.exe", SIG_EventOptionCount);
  if (PatternScanner::IsValid(p) && ReadOffsetAt(p, 2, 4, v)) {
    EV_OPTION_COUNT = v;
    hit++;
  }

  // Komut kurmak icin ctor adresi SART.
  p = PatternScanner::FindPatternIDA("hoi4.exe", SIG_SelectEventOptionCtor);
  if (PatternScanner::IsValid(p)) {
    pSelectEventOptionCtor = (fn_SelectEventOptionCtor)p;
    LOG_OK("[EVENT] SelectEventOption ctor: 0x" << std::hex << p << std::dec);
    if (ReadOffsetAt(p, 71, 1, v)) { CMD_PENDING_KEY = v; hit++; }
    if (ReadOffsetAt(p, 75, 1, v)) { CMD_EVENT_REF = v; hit++; }
  } else {
    pSelectEventOptionCtor = nullptr;
    LOG_ERR("[EVENT] ctor imzasi eslesmedi - komut GONDERILEMEZ");
  }

  // Bu imza ctor'un "tag + scope + option index yaz" bolumune denk gelir:
  //   8B 07              mov  eax, [rdi]
  //   89 43 34           mov  [rbx+0x34], eax      <- +4  ulke tag
  //   48 8D 4B 38        lea  rcx, [rbx+0x38]      <- +8  scope
  //   ...
  //   89 83 E8 00 00 00  mov  [rbx+0xE8], eax      <- +29 OPTION INDEX
  p = PatternScanner::FindPatternIDA("hoi4.exe", SIG_SelectEventOptionFields);
  if (PatternScanner::IsValid(p)) {
    if (ReadOffsetAt(p, 4, 1, v)) { CMD_COUNTRY_TAG = v; hit++; }
    if (ReadOffsetAt(p, 8, 1, v)) { CMD_SCOPE = v; hit++; }
    if (ReadOffsetAt(p, 29, 4, v)) { CMD_OPTION_INDEX = v; hit++; }
  } else {
    LOG_WARN("[EVENT] Fields imzasi eslesmedi - option index SABIT deger "
             "kullaniyor, oyun guncellendiyse odul sessizce calismayabilir");
  }


  // --- Atesleme zinciri ---
  struct { const char *sig; void **out; const char *name; } fireFns[] = {
      {SIG_EventIdFromString, (void **)&pEventIdFromString, "EventIdFromString"},
      {SIG_DbLookup, (void **)&pDbLookup, "DbLookup"},
      {SIG_AddPendingEvent, (void **)&pAddPendingEvent, "AddPendingEvent"},
      {SIG_EventScopeCtor, (void **)&pEventScopeCtor, "EventScopeCtor"},
      {SIG_EventScopeSetCountry, (void **)&pEventScopeSetCountry,
       "EventScopeSetCountry"},
  };
  int fireOk = 0;
  for (auto &f : fireFns) {
    uintptr_t addr = PatternScanner::FindPatternIDA("hoi4.exe", f.sig);
    if (PatternScanner::IsValid(addr)) {
      *f.out = (void *)addr;
      fireOk++;
    } else {
      *f.out = nullptr;
      LOG_WARN("[EVENT] imza eslesmedi: " << f.name);
    }
  }
  LOG_OK("[EVENT] Atesleme zinciri: " << fireOk << "/5 fonksiyon bulundu");
  // --- Boyut sabitlerini dogrula ---
  // Bunlar dizi boyutu olarak kullanildigi icin constexpr kalmak zorunda,
  // ama oyunun kendi immediate'leriyle karsilastirip uyusmazligi bildirebiliriz.
  // Uyusmuyorsa yigin tamponlari yanlis boyutta demektir -> tehlikeli.
  if (pAddPendingEvent) {
    uintptr_t v2;
    // SIG_AddPendingEvent sonundaki "B9 B0 00 00 00" = mov ecx, 176
    if (ReadOffsetAt((uintptr_t)pAddPendingEvent, 41, 4, v2)) {
      if (v2 != EventOffsets::SCOPE_SIZE)
        LOG_ERR("[EVENT] UYARI: EventScope boyutu degismis! kod="
                << EventOffsets::SCOPE_SIZE << " oyun=" << v2
                << " -> scope kopyalari GUVENSIZ, kodu guncelle");
      else
        LOG("[EVENT] EventScope boyutu dogrulandi: " << v2);
    }
  }

  // --- Komut boyutu (SELECT_EVENT_OPTION_CMD_SIZE) ---
  // sub_1412249F0 icindeki "mov ecx, 240" immediate'i. Akil-sagligi: mantikli
  // bir komut boyutu araliginda degilse turetmeyi reddet, sabiti koru.
  {
    uintptr_t p2 =
        PatternScanner::FindPatternIDA("hoi4.exe", SIG_SelectEventOptionCaller);
    uintptr_t v2;
    if (PatternScanner::IsValid(p2) && ReadOffsetAt(p2, 4, 4, v2)) {
      if (v2 >= 64 && v2 <= 4096) {
        SELECT_EVENT_OPTION_CMD_SIZE = (size_t)v2;
        LOG_OK("[EVENT] komut boyutu imzadan: " << v2);
      } else {
        LOG_WARN("[EVENT] komut boyutu mantiksiz (" << v2
                 << "), sabit " << SELECT_EVENT_OPTION_CMD_SIZE << " korunuyor");
      }
    } else {
      LOG_WARN("[EVENT] komut boyutu imzasi eslesmedi, sabit "
               << SELECT_EVENT_OPTION_CMD_SIZE << " korunuyor");
    }
  }

  // --- SCOPE_COUNTRY ---
  // EventScope::SetCountry "mov [rbx+off],eax" -> off imza icinde 30. baytta.
  // Akil-sagligi: EventScope 176 byte, ulke alani makul araliktatir (0..0x40).
  if (pEventScopeSetCountry) {
    uintptr_t v2;
    if (ReadOffsetAt((uintptr_t)pEventScopeSetCountry, 30, 1, v2)) {
      if (v2 > 0 && v2 <= 0x40) {
        EventOffsets::SCOPE_COUNTRY = v2;
        hit++;
        LOG_OK("[EVENT] SCOPE_COUNTRY imzadan: 0x" << std::hex << v2 << std::dec);
      } else {
        LOG_WARN("[EVENT] SCOPE_COUNTRY mantiksiz (0x" << std::hex << v2
                 << std::dec << "), sabit 0x8 korunuyor");
      }
    }
  }

  g_resolved = true;
  LOG_OK("[EVENT] Offset cozumu: " << hit << "/10 imzadan turetildi");
  LOG("[EVENT]   gs.array=0x" << std::hex << GS_PENDING_ARRAY
      << " gs.count=0x" << GS_PENDING_COUNT
      << " stride=0x" << PENDING_STRIDE
      << " ev.optArr=0x" << EV_OPTION_ARRAY
      << " ev.optCnt=0x" << EV_OPTION_COUNT
      << " cmd.key=0x" << CMD_PENDING_KEY
      << " cmd.ref=0x" << CMD_EVENT_REF
      << " cmd.tag=0x" << CMD_COUNTRY_TAG
      << " cmd.scope=0x" << CMD_SCOPE
      << " cmd.opt=0x" << CMD_OPTION_INDEX << std::dec);
}

// __try, destructor'i olan bir nesne barindiran fonksiyonda kullanilamaz
// (MSVC C2712 — nesnenin bulundugu yer __try blogunun disinda olsa bile).
// Bu yuzden ham okuma POD-only ayri bir fonksiyonda yapiliyor.
static int ReadPendingEventsRaw(uintptr_t gs, PendingEventInfo *buf,
                                int maxCount) {
  int n = 0;
  __try {
    uintptr_t arr = *(uintptr_t *)(gs + EventOffsets::GS_PENDING_ARRAY);
    int count = *(int *)(gs + EventOffsets::GS_PENDING_COUNT);
    if (arr && count > 0) {
      if (count > maxCount)
        count = maxCount;
      for (int i = 0; i < count; ++i) {
        uintptr_t pe = arr + (size_t)i * EventOffsets::PENDING_STRIDE;
        PendingEventInfo &info = buf[n];
        info.key = *(int *)(pe + EventOffsets::PE_KEY);
        info.pEvent = *(uintptr_t *)(pe + EventOffsets::PE_EVENT);
        info.pScope = *(uintptr_t *)(pe + EventOffsets::PE_SCOPE);
        if (info.pEvent) {
          info.eventId = *(int *)(info.pEvent + EventOffsets::EV_ID);
          info.optionCount =
              *(int *)(info.pEvent + EventOffsets::EV_OPTION_COUNT);
        }
        if (info.pScope)
          info.scopeCountry =
              *(int *)(info.pScope + EventOffsets::SCOPE_COUNTRY);
        ++n;
      }
    }
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    n = 0;
  }
  return n;
}

// Event kodu icin gamestate cozumu.
// pCGameState yalnizca CGameStateSetPlayer hook'u tetiklenince dolar; oyuna
// yeni girildiginde veya lobi degistiginde bos olabilir. Oysa oyunun kendisi
// pending event aramasini STATIK pointer uzerinden yapiyor
// (IDA: sub_1401DA9C0(qword_143316E90, key)), o yuzden once onu deniyoruz.
static uintptr_t ResolveGameStateForEvents() {
  if (g_addr_GameStateInstance) {
    __try {
      uintptr_t gs = *(uintptr_t *)g_addr_GameStateInstance;
      if (gs) {
        uintptr_t vt = *(uintptr_t *)gs;
        if (vt > g_gameBase && vt < g_gameBase + g_gameSize)
          return gs;
      }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
  }
  return GetGameStatePointer(); // hook ile yakalanan fallback
}

std::vector<PendingEventInfo> GetPendingEvents() {
  std::vector<PendingEventInfo> out;
  uintptr_t gs = ResolveGameStateForEvents();
  if (!gs)
    return out;

  constexpr int MAX_PENDING = 256;
  PendingEventInfo buf[MAX_PENDING] = {};
  int n = ReadPendingEventsRaw(gs, buf, MAX_PENDING);

  for (int i = 0; i < n; ++i)
    out.push_back(buf[i]);
  return out;
}

int GetPendingEventCount() {
  uintptr_t gs = ResolveGameStateForEvents();
  if (!gs)
    return 0;
  __try {
    int count = *(int *)(gs + EventOffsets::GS_PENDING_COUNT);
    return (count > 0 && count < 4096) ? count : 0;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    return 0;
  }
}

// Bir pending event'in secilen option'ini, odulu targetCountryTag'e
// yonlendirerek network uzerinden calistirir.
// targetCountryTag <= 0 ise event'in kendi scope'u korunur.
// overrideEvent != nullptr ise komut, pending event yerine O event'i
// calistirir. MP'nin anahtari bu:
//
//   IsValid (sub_141528CA0) release'de yalnizca pending KEY'in var olmasini
//   zorunlu tutar. Hemen ardindaki iki kontrol -- "pEvent == pPendingEvent->
//   _pEvent" ve "_Scope.IsEquivalentRecursive(...)" -- sadece assert'tir ve
//   byte_1435C8BF2 (debug bayragi) kapaliyken hic calismaz.
//
// Dolayisiyla herkeste var olan bir event'i (global haber event'i) TASIYICI
// olarak kullanip, komutun icindeki referansi istedigimiz odul event'ine
// cevirebiliriz. Her istemci pending key'i bulur, dogrular ve ayni odul
// event'ini calistirir -> desync yok. Yerel AddPendingEvent'e gerek kalmaz
// (o yontem MP'de zaten calismaz: event sadece bizde olusur, host reddeder).
bool SelectEventOption(int pendingKey, int optionIndex, int targetCountryTag,
                       void *overrideEvent) {
  if (!pCSession || !pGetCCommandFunc || !pCSessionPostTramp) {
    LOG_ERR("[EVENT] Session/Alloc/Post hazir degil");
    return false;
  }
  if (optionIndex < 0) {
    LOG_ERR("[EVENT] option index >= 0 olmali (IsValid reddeder)");
    return false;
  }
  if (!pSelectEventOptionCtor) {
    LOG_ERR("[EVENT] ctor adresi yok - CSelectEventOptionCommandCtor pattern'i "
            "eslesmedi");
    return false;
  }

  uintptr_t gs = ResolveGameStateForEvents();
  if (!gs) {
    LOG_ERR("[EVENT] GameState yok");
    return false;
  }

  __try {
    // Pending event'i bul (IsValid ayni aramayi yapacak).
    uintptr_t arr = *(uintptr_t *)(gs + EventOffsets::GS_PENDING_ARRAY);
    int count = *(int *)(gs + EventOffsets::GS_PENDING_COUNT);
    uintptr_t pe = 0;
    for (int i = 0; i < count; ++i) {
      uintptr_t p = arr + (size_t)i * EventOffsets::PENDING_STRIDE;
      if (*(int *)(p + EventOffsets::PE_KEY) == pendingKey) {
        pe = p;
        break;
      }
    }
    if (!pe) {
      LOG_ERR("[EVENT] pending event bulunamadi: key=" << pendingKey);
      return false;
    }

    uintptr_t carrierEvent = *(uintptr_t *)(pe + EventOffsets::PE_EVENT);
    uintptr_t pScope = *(uintptr_t *)(pe + EventOffsets::PE_SCOPE);
    if (!carrierEvent || !pScope) {
      LOG_ERR("[EVENT] pEvent/pScope null");
      return false;
    }

    // Pending event yalnizca TASIYICI: key'i IsValid'i gecmek icin lazim.
    // Calisacak event override verildiyse odur.
    uintptr_t pEvent =
        overrideEvent ? (uintptr_t)overrideEvent : carrierEvent;

    int optCount = *(int *)(pEvent + EventOffsets::EV_OPTION_COUNT);
    if (optionIndex >= optCount) {
      LOG_ERR("[EVENT] option index " << optionIndex << " >= option sayisi "
                                      << optCount);
      return false;
    }
    // IsValid, tasiyicinin option sayisi 0 ise pending kontrolunu atlar;
    // ama biz her halukarda gercek bir key kullaniyoruz.

    // Odulu baska ulkeye yonlendirecegiz: pending event'in scope'unu KOPYALA,
    // kopyanin country alanini degistir, ctor'a o kopyayi ver. Orijinal
    // gamestate scope'una dokunmuyoruz.
    unsigned char scopeCopy[EventOffsets::SCOPE_SIZE];
    memcpy(scopeCopy, (void *)pScope, EventOffsets::SCOPE_SIZE);
    if (targetCountryTag > 0) {
      *(int *)(scopeCopy + EventOffsets::SCOPE_COUNTRY) = targetCountryTag;
      // EventScope kendi icinde ROOT/FROM/PREV alanlarini kendine isaret
      // ettirir; kopyanin yeni adresine gore duzelt.
      uintptr_t self = (uintptr_t)scopeCopy;
      *(uintptr_t *)(scopeCopy + EventOffsets::SCOPE_ROOT) = self;
      *(uintptr_t *)(scopeCopy + EventOffsets::SCOPE_FROM) = self;
      *(uintptr_t *)(scopeCopy + EventOffsets::SCOPE_PREV) = self;
    }
    void *scopeArg = (targetCountryTag > 0) ? (void *)scopeCopy : (void *)pScope;

    // Komuttaki ulke tag'i. IsValid bunun "> 0" olmasini sart kosuyor, yani
    // 0 birakilirsa komut sessizce reddedilir (post yine OK doner!).
    // Yonlendirme istenmisse hedef tag, istenmemisse event'in kendi sahibi.
    int cmdCountryTag = targetCountryTag;
    if (cmdCountryTag <= 0)
      cmdCountryTag = *(int *)(pScope + EventOffsets::SCOPE_COUNTRY);
    if (cmdCountryTag <= 0) {
      LOG_ERR("[EVENT] gecerli ulke tag'i yok (IsValid reddeder)");
      return false;
    }

    void *cmd = pGetCCommandFunc((__int64)SELECT_EVENT_OPTION_CMD_SIZE);
    if (!cmd) {
      LOG_ERR("[EVENT] alloc(240) null dondu");
      return false;
    }

    // 4. arg = ULKE TAG (cmd+0x34),  6. arg = OPTION INDEX (cmd+0xE8).
    cmd = pSelectEventOptionCtor(cmd, pendingKey, (void *)pEvent,
                                 &cmdCountryTag, scopeArg, optionIndex);
    if (!cmd) {
      LOG_ERR("[EVENT] ctor null dondu");
      return false;
    }

    bool ok = pCSessionPostTramp(pCSession, (CCommand *)cmd, true);
    LOG_OK("[EVENT] option gonderildi: key=" << pendingKey
           << " opt=" << optionIndex << " tag=" << cmdCountryTag
           << " -> " << (ok ? "OK" : "RED"));
    return ok;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    LOG_ERR("[EVENT] SelectEventOption exception");
    return false;
  }
}


// Event sistemi gonderime hazir mi? Menu bunu gosterir.
// IsGameStateActive() hook ile yakalanan pointer'a bakar ve oyuna yeni
// girildiginde bos olabilir; burada statik pointer uzerinden cozuyoruz.
bool IsEventSystemReady() {
  return ResolveGameStateForEvents() != 0 && pCSession != nullptr &&
         pSelectEventOptionCtor != nullptr && pGetCCommandFunc != nullptr &&
         pCSessionPostTramp != nullptr;
}

bool IsEventGameStateResolved() { return ResolveGameStateForEvents() != 0; }

// ── Event ateşleme ──────────────────────────────────────────────────────
// Oyunun konsol "event <id> <tag>" komutuyla ayni yolu izler
// (IDA: ConsoleCmd_Event @ 0x140257A50):
//
//   id metni  -> EventIdFromString   ("china.9" -> 100000*(nsIndex+10)+9)
//   {50, id}  -> Database lookup     -> CEvent*
//   EventScope kur + hedef ulkeyi ata
//   AddPendingEvent(...)             -> KEY
//   KEY       -> SelectEventOption(key, option, tag)   [zaten calisiyor]
//
// Trigger sartlari BU YOLDA KONTROL EDILMEZ; konsol komutu da etmez.
// Yani sartini tutmadigimiz event'leri de ateslenebiliyoruz.


// "china.9" gibi bir event ID'sini oyunun sayisal ID'sine cevirir.
// Bulunamazsa 0xFFFFFFFF doner.
// __try, destructor'lu nesne barindiran fonksiyonda kullanilamaz (C2712),
// bu yuzden cagri POD-only ayri fonksiyonda.
static unsigned int CallEventIdFromString(void *pStdString) {
  __try {
    return pEventIdFromString(pStdString, 0);
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    return 0xFFFFFFFF;
  }
}

unsigned int ResolveEventId(const char *eventIdStr) {
  if (!pEventIdFromString || !eventIdStr || !*eventIdStr)
    return 0xFFFFFFFF;
  // Oyun MSVC std::string bekliyor (+0 buf/ptr, +16 size, +24 cap).
  // DLL de MSVC /MT ile derlendigi icin layout birebir uyusuyor.
  std::string s(eventIdStr);
  return CallEventIdFromString(&s);
}

// Sayisal ID'den CEvent* bulur. RTTI adiyla dogrular, yanlis tipse null doner.
static void *LookupEventObject(unsigned int numericId) {
  if (!pDbLookup)
    return nullptr;
  __try {
    int query[2] = {DB_TYPE_EVENT, (int)numericId};
    void *pRef = pDbLookup(query);
    if (!pRef)
      return nullptr;
    uintptr_t vt = *(uintptr_t *)pRef;
    if (vt <= g_gameBase || vt >= g_gameBase + g_gameSize)
      return nullptr;
    // Konsol burada dynamic_cast yapiyor. Biz RTTI adini okuyup
    // dogruluyoruz -- ayni guvenligi saglar, __RTDynamicCast'e gerek kalmaz.
    char name[96];
    ResolveRTTIName(vt, name, sizeof(name));
    if (!strstr(name, "Event"))
      return nullptr;
    return pRef;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    return nullptr;
  }
}

// "generic.1012" -> CEvent*. MP yolunda komuta gomulecek odul event'i
// bununla bulunur; pending listeye HIC dokunulmaz.
void *LookupEventByName(const char *eventIdStr) {
  unsigned int id = ResolveEventId(eventIdStr);
  if (id == 0xFFFFFFFF || id == 0)
    return nullptr;
  return LookupEventObject(id);
}

bool FireEvent(const char *eventIdStr, int targetCountryTag, int *outKey) {
  if (outKey)
    *outKey = -1;
  if (!pAddPendingEvent || !pEventScopeCtor || !pEventScopeSetCountry) {
    LOG_ERR("[EVENT] Atesleme fonksiyonlari cozulemedi");
    return false;
  }
  uintptr_t gs = ResolveGameStateForEvents();
  if (!gs) {
    LOG_ERR("[EVENT] GameState yok");
    return false;
  }

  unsigned int numericId = ResolveEventId(eventIdStr);
  if (numericId == 0xFFFFFFFF || numericId == 0) {
    LOG_ERR("[EVENT] Event ID cozulemedi: " << eventIdStr);
    return false;
  }

  void *pEvent = LookupEventObject(numericId);
  if (!pEvent) {
    LOG_ERR("[EVENT] Boyle bir event yok: " << eventIdStr << " (id="
            << numericId << ")");
    return false;
  }

  __try {
    int tag = targetCountryTag;

    unsigned char scope[EventOffsets::SCOPE_SIZE];
    pEventScopeCtor(scope, tag);
    pEventScopeSetCountry(scope, &tag, 1);

    // AddPendingEvent yalnizca +8'deki tarihi okur; vtable alanlarini
    // kendi global'lerinden yazar. Bu yuzden sifirlanmis tampon yeterli.
    unsigned char timeBuf[32] = {};
    *(int *)(timeBuf + 8) = *(int *)(gs + GS_CURRENT_DATE);

    unsigned int key =
        pAddPendingEvent((void *)gs, pEvent, &tag, scope, timeBuf, 0);

    if (outKey)
      *outKey = (int)key;
    LOG_OK("[EVENT] Ateslendi: " << eventIdStr << " (id=" << numericId
           << ") tag=" << tag << " -> key=" << key);
    return true;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    LOG_ERR("[EVENT] FireEvent exception: " << eventIdStr);
    return false;
  }
}
void DumpPendingEvents() {
  auto list = GetPendingEvents();
  LOG_OK("[EVENT] " << list.size() << " bekleyen event");
  for (const auto &e : list)
    LOG("[EVENT] key=" << e.key << " id=" << e.eventId
                       << " options=" << e.optionCount
                       << " scopeTag=" << e.scopeCountry);
}

static void *__fastcall hk_CLogStream(void *pThis, const char *Log) {
  __try {
    if (Log && g_hostIPGrabberEnabled) {
      // "CProxyServer::PackageCallback" mesajini ara
      const char *needle = "CProxyServer::PackageCallback";
      if (strstr(Log, needle) != nullptr) {
        g_hostIPAddressFlag = true; // bir sonraki Operator IP olacak
      }
    }
  } __except (EXCEPTION_EXECUTE_HANDLER) {}
  return pCLogStreamTramp ? pCLogStreamTramp(pThis, Log) : nullptr;
}

static bool SafeExtractIPString(__int64 *Log, char *outBuf, size_t outSize) {
  if (!Log || !outBuf || outSize < 2) return false;
  __try {
    __int64 *rawPtr = Log;
    if (Log[3] >= 16) {
      rawPtr = (__int64 *)*Log;
    }
    if (!rawPtr) return false;
    const char *ipStr = (const char *)rawPtr;
    size_t len = 0;
    while (len < outSize - 1 && ipStr[len] != '\0') {
      char c = ipStr[len];
        if (c < 0x20 || (unsigned char)c > 0x7E) {
        if (c != '\0') return false;
        break;
      }
      outBuf[len] = c;
      len++;
    }
    outBuf[len] = '\0';
    if (len < 7 || len >= outSize - 1) return false;
    bool hasDot = false;
    for (size_t i = 0; i < len; i++) if (outBuf[i] == '.') { hasDot = true; break; }
    return hasDot;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    return false;
  }
}

static void RecordHostIP(const char *ip) {
  std::lock_guard<std::mutex> lock(g_hostIPMutex);
  g_currentHostIP = ip;
  for (const auto &h : g_hostIPHistory) {
    if (h == ip) return;
  }
  g_hostIPHistory.push_back(ip);
  if (g_hostIPHistory.size() > 100) {
    g_hostIPHistory.erase(g_hostIPHistory.begin());
  }
}

static void *__fastcall hk_COperator(void *pThis, __int64 *Log) {
  if (g_hostIPAddressFlag && Log && g_hostIPGrabberEnabled) {
    char ipBuf[64] = {0};
    if (SafeExtractIPString(Log, ipBuf, sizeof(ipBuf))) {
      RecordHostIP(ipBuf);
    }
    g_hostIPAddressFlag = false;
  }
  return pCOperatorTramp ? pCOperatorTramp(pThis, Log) : nullptr;
}

static __int64 __fastcall hk_CGameStateSetPlayer(void *pThis, int *pTag) {
  if (pThis && !g_pCGameState) {
    g_pCGameState = pThis;
    LOG_OK("[TAG] CGameState yakalandi: 0x" << std::hex << (uintptr_t)pThis);
  } else if (pThis) {
    g_pCGameState = pThis;
  }
  if (pCGameStateSetPlayerTramp) {
    return pCGameStateSetPlayerTramp(pThis, pTag);
  }
  return 0;
}

static bool BindKickInterceptor_ReadPayload(CCommand* pCommand, int* outReason, int* outMid) {
  __try {
    uintptr_t cmdVtable = *(uintptr_t *)pCommand;
    if (cmdVtable != g_vtable_RemovePlayer) return false;
    unsigned char *buf = (unsigned char *)pCommand;
    *outReason = *(int *)(buf + 40);
    *outMid    = *(int *)(buf + 44);
    return true;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    return false;
  }
}

static bool BindKickInterceptor(CCommand* pCommand) {
  int reason = -1, targetMid = -1;
  if (!BindKickInterceptor_ReadPayload(pCommand, &reason, &targetMid)) return false;
  if (targetMid <= 0) return true; // gecersiz ID, yine de yut

  auto players = GetLobbyPlayers();
  for (auto& p : players) {
    if (p.machineId == targetMid &&
        strncmp(p.name, g_fakeBotName, 127) == 0) {
      LOG_WARN("[BIND-KICK] Hedef zaten TROLL_BOT (ID=" << targetMid
               << "), atlaniyor");
      return true;
    }
  }
  LOG_OK("[BIND-KICK] Oyun Kick/Ban basildi -> Bot Kick ID=" << targetMid
         << " (reason=" << reason << ")");
  CreateThread(NULL, 0,
      [](LPVOID param) -> DWORD {
        int mid = (int)(intptr_t)param;
        PerformFakeBotKick(mid, g_fakeBotName);
        return 0;
      },
      (LPVOID)(intptr_t)targetMid, 0, NULL);
  return true;
}

static bool __fastcall hk_CSessionPost(void *pThis, CCommand *pCommand,
                                       bool ForceSend) {
  if (pCommand) {
    uintptr_t cmdVtable = *(uintptr_t *)pCommand;

    // Oyunun KENDI chat gonderimini RTTI ile yakala (sen normal mesaj yazinca):
    // DOGRU vtable + session + kanal ref'i sakla ki ozel gonderimimizi oyunun
    // BIREBIR layout'uyla ELLE kurabilelim (ctor imzasi benzersiz degil).
    if (!g_realChatVtable) {
      __try {
        char rn[96];
        ResolveRTTIName(cmdVtable, rn, sizeof(rn));
        if (strstr(rn, "CSendChatMessage")) {
          g_realChatVtable = (void *)cmdVtable;
          g_realChatSession = pThis;
          g_realChatChannelRef = *(unsigned long long *)((char *)pCommand + 40);
          LOG_OK("[CHAT] GERCEK chat komutu yakalandi: vtable=0x"
                 << std::hex << cmdVtable << " kanalRef=0x"
                 << g_realChatChannelRef << std::dec << " (ozel gonderim artik hazir)");
        }
      } __except (EXCEPTION_EXECUTE_HANDLER) {
      }
    }

    // 0.A DOSYA TRANSFERI: komutun DUSURULMESINI engelle.
    //
    // CSessionPost (IDA: sub_14223BBC0, session.cpp:362) su kapiyi uyguluyor:
    //
    //   if ( ForceSend || session+1941 || cmd->vt[+128]() || cmd->vt[+96]() )
    //        -> *(int*)(cmd+12) = *(int*)(session+164);   // gonderen ID
    //           kuyruga al; return 1;
    //   else -> log("Dropped command: ..."); delete cmd; return 0;
    //
    // CLargeFile::Send post'u ForceSend=0 ile yapiyor ve bizim komutumuz
    // diger uc sarti da gecemiyor -> kuyruga hic girmeden siliniyor.
    // Oyun-ici olcum bunu dogruladi: IsValid HIC cagrilmiyordu.
    //
    // Not: cmd+12'yi elle yazmanin anlami yok; session zaten kendi +164'unden
    // eziyor. Tek gereken komutun dusurulmemesi.
    if (SaveTransfer::IsSendingNow() && !ForceSend) {
      LOG_OK("[SaveTransfer] ForceSend zorlandi (komut dusurulmesin)");
      ForceSend = true;
    }

    // 0. SNAPSHOT YAKALAYICILAR
    if (g_vtable_RemoveProductionLine != 0 &&
        cmdVtable == g_vtable_RemoveProductionLine) {
      memcpy(g_lastRemoveProductionLineSnapshot, pCommand, 256);
      g_hasRemoveProductionLineSnapshot = true;
    }

    // 1. ANTI-DESYNC: Eger ClientOutOfSync yakalarsak ve aktifse return true;
    if (g_antiDesyncEnabled && g_vtable_OutOfSync != 0 &&
        cmdVtable == g_vtable_OutOfSync) {
      g_blockedDesyncCount++;
      LOG_OK("[ANTI-DESYNC] ClientOutOfSync paketi sunucuya gonderilmeden "
             "engellendi!");
      return true; // Fake basari (oyun gonderildi sanir)
    }

    // 1.5 ANTI-MOVE & LOCKERS
    if (g_antiMoveEnabled && g_vtable_MoveCommand != 0 &&
        cmdVtable == g_vtable_MoveCommand) {
      LOG_OK("[LOCKER] Birim hareket paketi kilitlendi!");
      return true;
    }
    if (g_antiNavalEnabled && g_vtable_NavalMissionMove != 0 &&
        cmdVtable == g_vtable_NavalMissionMove) {
      LOG_OK("[LOCKER] Donanma gorev paketi kilitlendi!");
      return true;
    }
    if (g_antiCountryEnabled && g_vtable_SetCountryController != 0 &&
        cmdVtable == g_vtable_SetCountryController) {
      LOG_OK("[LOCKER] Ulke secim paketi kilitlendi!");
      return true;
    }
    if (g_antiReadyEnabled && ((g_vtable_RequestReadyStatus != 0 &&
                                cmdVtable == g_vtable_RequestReadyStatus) ||
                               (g_vtable_SetReadyStatus != 0 &&
                                cmdVtable == g_vtable_SetReadyStatus))) {
      LOG_OK("[LOCKER] Hazir (Ready) durumu kilitlendi!");
      return true;
    }
    if (g_antiBookmarkEnabled && g_vtable_SelectBookmark != 0 &&
        cmdVtable == g_vtable_SelectBookmark) {
      LOG_OK("[LOCKER] Bookmark paketi kilitlendi!");
      return true;
    }
    if (g_antiChatEnabled &&
        ((g_vtable_ChatRequestSync != 0 &&
          cmdVtable == g_vtable_ChatRequestSync) ||
         (g_vtable_ChatSyncAll != 0 && cmdVtable == g_vtable_ChatSyncAll) ||
         (g_vtable_SendChatMessageLock != 0 &&
          cmdVtable == g_vtable_SendChatMessageLock))) {
      LOG_OK("[LOCKER] Sohbet (Chat) paketi kilitlendi!");
      return true;
    }

    char rttiCheckName[64] = {0};
    ResolveRTTIName(cmdVtable, rttiCheckName, 64);
    if (strstr(rttiCheckName, "StartGameCommand") ||
        strstr(rttiCheckName, "Save") || strstr(rttiCheckName, "Load") ||
        strstr(rttiCheckName, "Transfer")) {
      if (g_fakeHost) {
        LOG_WARN("[FAKE HOST] Gecis paketi yakalandi! FakeHost gecici kapatiliyor.");
        g_wasFakeHostBeforeLoad = true;
        GameManager::SetFakeHost(false);
      }
    }

    // === GUEST'KEN SAVE'I HERKESE ZORLA (goal B) ===
    // CStartFileTransfer::IsValid alicida "cmd+12 == 1 (host)" istiyor
    // (IDA: sub_1422CC410 -> sub_142254D10). CSessionPost cmd+12'yi
    // session+164'ten (bizim gercek guest kimligimiz) damgaliyor
    // (sub_14223BBC0:26). Bu yuzden bu komut hook'tan gecerken session+164'u
    // GECICI 1 yapiyoruz -> tramp cmd+12=1 damgalar -> host DAHIL tum
    // alicilarin IsValid'i gecer. Async chunk post'lari da bu hook'tan
    // gectigi icin kapsaniyor. ForceSend=true ile de dusurulmesini onluyoruz.
    if (SaveTransfer::IsForceEveryone() &&
        strstr(rttiCheckName, "Transfer")) {
      int savedSender = 0;
      bool spoofed = false;
      __try {
        int *sid = (int *)((uintptr_t)pThis + 164);
        savedSender = *sid;
        *sid = 1; // host gibi damgala
        spoofed = true;
      } __except (EXCEPTION_EXECUTE_HANDLER) {
      }
      bool r = pCSessionPostTramp(pThis, pCommand, true);
      if (spoofed) {
        __try {
          *(int *)((uintptr_t)pThis + 164) = savedSender;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
      }
      LOG_OK("[FORCE-ALL] Transfer komutu cmd+12=1 damgalandi ('"
             << rttiCheckName << "')");
      return r;
    }

    // Teshis: guest kac parca yolluyor -> transfer tamamlaniyor mu?
    // (CSendChunk spoof gerektirmez; sadece sayiyoruz, akisa dokunmuyoruz.)
    if (SaveTransfer::IsForceEveryone() && strstr(rttiCheckName, "Chunk")) {
      SaveTransfer::NoteChunkSent();
    }

    if (g_netAnalyzerEnabled) {
      __try {
        char rttiName[64];
        ResolveRTTIName(cmdVtable, rttiName, 64);

        if (!strstr(rttiName, "HourlyTick") && !strstr(rttiName, "AiCommand") &&
            !strstr(rttiName, "ClientPing") && !strstr(rttiName, "SyncAll") &&
            !strstr(rttiName, "RequestSync") &&
            !strstr(rttiName, "DailyUpdate")) {

          NetPacketLog logEntry;
          memset(&logEntry, 0, sizeof(logEntry));

          SYSTEMTIME st;
          GetLocalTime(&st);
          sprintf(logEntry.time, "%02d:%02d:%02d.%03d", st.wHour, st.wMinute,
                  st.wSecond, st.wMilliseconds);

          strncpy(logEntry.rttiName, rttiName, 63);
          logEntry.vtableAddr = cmdVtable;

          MEMORY_BASIC_INFORMATION mbi;
          if (VirtualQuery(pCommand, &mbi, sizeof(mbi)) != 0 &&
              (mbi.State == MEM_COMMIT)) {
            size_t bytes =
                (size_t)mbi.BaseAddress + mbi.RegionSize - (size_t)pCommand;
            int readSize = (bytes > 32) ? 32 : (int)bytes;
            int pos = 0;
            for (int i = 0; i < readSize; i++) {
              pos += sprintf(logEntry.hex + pos, "%02X ",
                             ((unsigned char *)pCommand)[i]);
            }
          }

          g_netPacketLogsMutex.lock();
          g_netPacketLogs.push_back(logEntry);
          if (g_netPacketLogs.size() > 100) {
            g_netPacketLogs.erase(g_netPacketLogs.begin());
          }
          g_netPacketLogsMutex.unlock();

          LOG_OK("[CMD-SPY] [" << rttiName << "] KOMUTU -> vtable: 0x"
                               << std::hex << logEntry.vtableAddr << std::dec);
        }
      } __except (1) {
      }
    }
  }

  if (pCSession != nullptr && pCSession != pThis) {
    LOG_OK("[SESSION] Lobi degisti: 0x" << std::hex << (uintptr_t)pCSession << " -> 0x" << (uintptr_t)pThis);
    ClearLobbyPlayers();
  }
  pCSession = pThis;

  InitCommandVtablesViaRTTI();

  extern int g_localCountryIndex;

  if (pCommand && g_vtable_SelectEventOption != 0) {
    __try {
      uintptr_t cmdVtable = *(uintptr_t *)pCommand;
      if (cmdVtable == g_vtable_SelectEventOption) {
        unsigned char *cmdBuf = (unsigned char *)pCommand;

        int currentCountryId = *(int *)(cmdBuf + 40);
        if (currentCountryId >= 0 && currentCountryId < 200) {
          g_localCountryIndex = currentCountryId;
        }

        if (g_enableEventSpoofing && g_activeSpoofEventId != 0) {
          *(int *)(cmdBuf + 48) = g_activeSpoofEventId;
          *(int *)(cmdBuf + 52) = g_activeSpoofOptionIndex;

          if (g_fakeHost) {
            *(unsigned int *)(cmdBuf + 12) = 0;
          }

          static int spoofLogCount = 0;
          if (spoofLogCount < 50) {
            LOG_OK("[EVENT SPOOFER] Orijinal event gizlice "
                   << g_activeSpoofEventId << " buff'i ile degistirildi!");
            spoofLogCount++;
          }
        }
      }
    } __except (1) {
    }
  }

  // seenCount 64'e ulaşınca yeni vtable yok demektir, ağır RTTI işlemlerini
  // ATLA
  static int cmdSpySeenCount = 0;
  if (pCommand && cmdSpySeenCount < 64) {
    __try {
      uintptr_t cmdVtable = *(uintptr_t *)pCommand;

      // Her vtable'ı sadece BİR KEZ logla
      static uintptr_t seenVtables[64] = {0};
      int &seenCount = cmdSpySeenCount;
      bool alreadySeen = false;
      for (int i = 0; i < seenCount; i++) {
        if (seenVtables[i] == cmdVtable) {
          alreadySeen = true;
          break;
        }
      }

      if (!alreadySeen && seenCount < 64) {
        seenVtables[seenCount++] = cmdVtable;

        uintptr_t vtableAddr = cmdVtable;

        // vtable[-8] = CompleteObjectLocator pointer
        // COL+12 = TypeDescriptor offset (from image base)
        // TypeDesc+16 = class name ".?AVClassName@@"
        char rttiName[128] = "RTTI_FAIL";
        __try {
          uintptr_t pCOL = *(uintptr_t *)(cmdVtable - 8);
          if (pCOL > 0x10000) {
            DWORD typeDescOffset = *(DWORD *)(pCOL + 12);
            if (typeDescOffset > 0 && typeDescOffset < g_gameSize) {
              uintptr_t typeDescAddr = g_gameBase + typeDescOffset;
              const char *name = (const char *)(typeDescAddr + 16);
              if (name[0] == '.' && name[1] == '?') {
                const char *start = name + 4;
                size_t len = strlen(start);
                if (len > 2 && len < 120) {
                  size_t copyLen = len;
                  if (start[len - 1] == '@' && start[len - 2] == '@')
                    copyLen = len - 2;
                  memcpy(rttiName, start, copyLen);
                  rttiName[copyLen] = '\0';
                }
              } else {
                strncpy(rttiName, name, 80);
              }
            }
          }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
          strcpy(rttiName, "RTTI_EXCEPTION");
        }

        char hexBuf[250] = {0};
        int pos = 0;

        MEMORY_BASIC_INFORMATION dumpMbi;
        int safeDumpSize = 0;
        if (VirtualQuery(pCommand, &dumpMbi, sizeof(dumpMbi)) != 0 &&
            (dumpMbi.State == MEM_COMMIT) &&
            (dumpMbi.Protect & (PAGE_READONLY | PAGE_READWRITE |
                                PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE)) !=
                0 &&
            (dumpMbi.Protect & PAGE_GUARD) == 0) {

          size_t bytesToPageEnd = (size_t)dumpMbi.BaseAddress +
                                  dumpMbi.RegionSize - (size_t)pCommand;
          safeDumpSize = (bytesToPageEnd > 64) ? 64 : (int)bytesToPageEnd;

          for (int i = 0; i < safeDumpSize && pos < 240; i++) {
            unsigned char b = ((unsigned char *)pCommand)[i];
            pos += sprintf(hexBuf + pos, "%02X ", b);
          }
        }

        LOG("[CMD-SPY] ═══ " << rttiName << " ═══");
        LOG("[CMD-SPY] Vtable: 0x" << std::hex << cmdVtable);
        LOG("[CMD-SPY] HEX: " << hexBuf);

        if (strstr(rttiName, "AddPlayer"))
          g_addPlayerVtable = cmdVtable;
        else if (strstr(rttiName, "RemovePlayer")) {
          g_vtable_RemovePlayer = cmdVtable;
        } else if (strstr(rttiName, "SetGamePlayOptions"))
          g_vtable_SetGamePlayOptions = cmdVtable;
        else if (strstr(rttiName, "SetCoopHotJoin"))
          g_vtable_SetHotJoin = cmdVtable;
        else if (strstr(rttiName, "SelectBookmark"))
          g_vtable_SelectBookmark = cmdVtable;
        else if (strstr(rttiName, "CustomDifficulty"))
          g_vtable_SetDifficulty = cmdVtable;
        else if (strstr(rttiName, "SetGameRule"))
          g_vtable_SetGameRule = cmdVtable;
        else if (strstr(rttiName, "StartGame")) {
          g_vtable_StartGame = cmdVtable;
        } else if (strstr(rttiName, "IncreaseGameSpeed")) {
          g_vtable_IncreaseSpeed = cmdVtable;
        } else if (strstr(rttiName, "DecreaseGameSpeed")) {
          g_vtable_DecreaseSpeed = cmdVtable;
        } else if (strstr(rttiName, "PauseGame")) {
          g_vtable_PauseGame = cmdVtable;
        } else if (strstr(rttiName, "ClientOutOfSync")) {
          g_vtable_OutOfSync = cmdVtable;
        } else if (strstr(rttiName, "ConnectionLost")) {
          g_vtable_ConnectionLost = cmdVtable;
        } else if (strstr(rttiName, "ServerLost")) {
          g_vtable_ServerLost = cmdVtable;
        } else if (strstr(rttiName, "ClientDisconnected")) {
          g_vtable_Disconnect = cmdVtable;
        } else if (strstr(rttiName, "SelectEventOption")) {
          g_vtable_SelectEventOption = cmdVtable;
          LOG_OK("[CMD-SPY] >>> CSelectEventOptionCommand YAKALANDI! vtable=0x"
                 << std::hex << cmdVtable);
        } else if (strstr(rttiName, "RemoveProductionLine")) {
          g_vtable_RemoveProductionLine = cmdVtable;
        }
      }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
  }

  bool skipOriginalPost = false;

  if (g_bindGameKickToBotKick && pCommand && g_vtable_RemovePlayer != 0) {
    if (BindKickInterceptor(pCommand)) return true;
  }

  if ((GameManager::IsAntiKickBanEnabled() || g_hotjoinBypass) && pCommand) {
    __try {
      uintptr_t cmdVtable = *(uintptr_t *)pCommand;
      bool shouldBlock = false;
      const char *blockReason = nullptr;

      if (g_vtable_RemovePlayer != 0 && cmdVtable == g_vtable_RemovePlayer) {
        shouldBlock = true;
        blockReason = "CRemovePlayerCommand (vtable)";
      }
      if (g_vtable_ConnectionLost != 0 &&
          cmdVtable == g_vtable_ConnectionLost) {
        shouldBlock = true;
        blockReason = "ConnectionLost (vtable)";
      }
      if (g_vtable_ServerLost != 0 && cmdVtable == g_vtable_ServerLost) {
        shouldBlock = true;
        blockReason = "ServerLost (vtable)";
      }
      if (g_vtable_Disconnect != 0 && cmdVtable == g_vtable_Disconnect) {
        shouldBlock = true;
        blockReason = "Disconnect (vtable)";
      }
      if (g_vtable_OutOfSync != 0 && cmdVtable == g_vtable_OutOfSync) {
        shouldBlock = true;
        blockReason = "OutOfSync (vtable)";
      }

      if (!shouldBlock && cmdVtable > 0x10000) {
        __try {
          uintptr_t pCOL = *(uintptr_t *)(cmdVtable - 8);
          if (pCOL > 0x10000) {
            DWORD typeDescOffset = *(DWORD *)(pCOL + 12);
            if (typeDescOffset > 0 && typeDescOffset < g_gameSize) {
              uintptr_t typeDescAddr = g_gameBase + typeDescOffset;
              const char *name = (const char *)(typeDescAddr + 16);
              if (name[0] == '.' && name[1] == '?') {
                const char *className = name + 4;
                if (strstr(className, "RemovePlayer") ||
                    strstr(className, "ConnectionLost") ||
                    strstr(className, "ServerLost") ||
                    strstr(className, "Disconnect") ||
                    strstr(className, "ClientOutOfSync") ||
                    strstr(className, "LeaveSession") ||
                    strstr(className, "QuitSession") ||
                    strstr(className, "DropPlayer") ||
                    strstr(className, "BanPlayer") ||
                    strstr(className, "KickPlayer")) {
                  shouldBlock = true;
                  blockReason = className;

                  if (strstr(className, "RemovePlayer"))
                    g_vtable_RemovePlayer = cmdVtable;
                  else if (strstr(className, "ConnectionLost"))
                    g_vtable_ConnectionLost = cmdVtable;
                  else if (strstr(className, "ServerLost"))
                    g_vtable_ServerLost = cmdVtable;
                  else if (strstr(className, "Disconnect"))
                    g_vtable_Disconnect = cmdVtable;
                }
              }
            }
          }
        } __except (1) {
        }
      }

      if (shouldBlock) {
        static int ghostLogCount = 0;
        if (ghostLogCount < 20) {
          LOG_OK("[GHOST-MODE] " << (blockReason ? blockReason : "UNKNOWN") << " yutuldu.");
          ghostLogCount++;
        }
        return true;
      }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
      LOG_ERR("[ANTI-KICK] Kontrol sirasinda hata!");
    }
  }

  if (g_kickReplayPending && pCommand && g_vtable_RemovePlayer != 0) {
    __try {
      uintptr_t cmdVtable = *(uintptr_t *)pCommand;
      if (cmdVtable == g_vtable_RemovePlayer) {
        g_kickReplayPending = false;
        pCSessionPostTramp(pThis, pCommand, ForceSend);
        unsigned char *buf = (unsigned char *)pCommand;
        int origIdx40 = *(int *)(buf + 40);
        int origIdx44 = *(int *)(buf + 44);
        int origIdx56 = *(int *)(buf + 56);
        *(int *)(buf + 40) = g_kickReplayPlayerIndex;
        *(int *)(buf + 44) = g_kickReplayPlayerIndex;
        *(int *)(buf + 56) = g_kickReplayPlayerIndex;
        pCSessionPostTramp(pThis, pCommand, true);
        *(int *)(buf + 40) = origIdx40;
        *(int *)(buf + 44) = origIdx44;
        *(int *)(buf + 56) = origIdx56;
        LOG_OK("[KICK REPLAY] === Player " << g_kickReplayPlayerIndex
                                           << " KICK edildi! ===");
        skipOriginalPost = true;
      }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
      LOG_ERR("[KICK REPLAY] Hata!");
    }
  }

  if (pCommand && g_vtable_SetDifficulty != 0) {
    __try {
      uintptr_t cmdVtable = *(uintptr_t *)pCommand;
      if (cmdVtable == g_vtable_SetDifficulty) {
        MEMORY_BASIC_INFORMATION mbi;
        if (VirtualQuery(pCommand, &mbi, sizeof(mbi)) != 0 &&
            (mbi.State == MEM_COMMIT)) {
          size_t bytesToEnd =
              (size_t)mbi.BaseAddress + mbi.RegionSize - (size_t)pCommand;
          int copySize = (bytesToEnd > 256) ? 256 : (int)bytesToEnd;
          if (copySize >= 64) {
            // String'i okuyarak hangi ulke oldugunu belirle
            int countrySlot = -1;
            char detectedName[48] = {0};
            __try {
              unsigned char *cmdBuf = (unsigned char *)pCommand;
              size_t sLen = *(size_t *)(cmdBuf + 0x38);
              size_t sCap = *(size_t *)(cmdBuf + 0x40);
              const char *sPtr = nullptr;
              if (sLen > 0 && sLen < 48) {
                if (sCap >= 16) {
                  sPtr = *(const char **)(cmdBuf + 0x28); // pointer mode
                } else {
                  sPtr = (const char *)(cmdBuf + 0x28); // SSO mode
                }
                if (sPtr) {
                  MEMORY_BASIC_INFORMATION strMbi;
                  if (VirtualQuery(sPtr, &strMbi, sizeof(strMbi)) != 0 &&
                      (strMbi.State == MEM_COMMIT)) {
                    // String'i kopyala
                    strncpy_s(detectedName, sizeof(detectedName), sPtr, sLen);

                    // Oncelik: Bilinen vanilla ulkeleri (sabit slot)
                    if (strstr(sPtr, "_ger"))
                      countrySlot = 0;
                    else if (strstr(sPtr, "_sov"))
                      countrySlot = 1;
                    else if (strstr(sPtr, "_eng"))
                      countrySlot = 2;
                    else if (strstr(sPtr, "_usa"))
                      countrySlot = 3;
                    else if (strstr(sPtr, "_fra"))
                      countrySlot = 4;
                    else if (strstr(sPtr, "_jap"))
                      countrySlot = 5;
                    else if (strstr(sPtr, "_ita"))
                      countrySlot = 6;
                    else if (strstr(sPtr, "_chi"))
                      countrySlot = 7;
                    else {
                      for (int s = 8; s < BUFF_COUNTRY_COUNT; s++) {
                        if (g_buffCmdCaptured[s] &&
                            strcmp(g_buffCountryNames[s], detectedName) == 0) {
                          countrySlot = s;
                          break;
                        }
                      }
                      if (countrySlot < 0) {
                        for (int s = 8; s < BUFF_COUNTRY_COUNT; s++) {
                          if (!g_buffCmdCaptured[s]) {
                            countrySlot = s;
                            break;
                          }
                        }
                      }
                    }
                  }
                }
              }
            } __except (1) {
            }

            if (countrySlot >= 0 && countrySlot < BUFF_COUNTRY_COUNT) {
              bool wasNew = !g_buffCmdCaptured[countrySlot];
              memset(g_buffCmdSnapshots[countrySlot], 0, 256);
              memcpy(g_buffCmdSnapshots[countrySlot], pCommand, copySize);
              g_buffCmdCaptured[countrySlot] = true;
              strncpy_s(g_buffCountryNames[countrySlot],
                        sizeof(g_buffCountryNames[countrySlot]), detectedName,
                        _TRUNCATE);
              if (wasNew) {
                g_buffCapturedCount++;
                LOG_OK("[COUNTRY BUFF] "
                       << detectedName << " snapshot yakalandi! ("
                       << g_buffCapturedCount << "/" << BUFF_COUNTRY_COUNT
                       << " slot)");
              }
            }
          }
        }
      }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
  }

  if ((g_ghostJoin || GameManager::bCustomSteamNameEnabled ||
       GameManager::bCustomInGameNameEnabled) &&
      pCommand && g_addPlayerVtable != 0) {
    __try {
      uintptr_t cmdVtable = *(uintptr_t *)pCommand;

      if (cmdVtable == g_addPlayerVtable) {
        if (g_ghostJoin) {
          LOG_OK("[GHOST-NET] CAddPlayerCommand paketi DUSURULDU! Lobide hic gorunmeyeceksiniz.");
          return true; // Paketi sunucuya yollama, gercek Ghost Join!
        }

        uintptr_t cmdBase = (uintptr_t)pCommand;

        char steamName[64] = {0};
        size_t *pSteamLen = (size_t *)(cmdBase + 72 + 16);
        size_t *pSteamCap = (size_t *)(cmdBase + 72 + 24);
        if (*pSteamLen > 0 && *pSteamLen < 64) {
          if (*pSteamCap < 16)
            memcpy(steamName, (char *)(cmdBase + 72), *pSteamLen);
          else {
            char *hp = *(char **)(cmdBase + 72);
            if (hp)
              memcpy(steamName, hp, *pSteamLen);
          }
        }

        LOG("[GHOST-NET] CSessionPost: CAddPlayerCommand ('"
            << steamName << "') -> Inceleniyor");

        size_t *pNameLen = (size_t *)(cmdBase + 40 + 16);
        size_t *pNameCap = (size_t *)(cmdBase + 40 + 24);

        if (GameManager::bCustomInGameNameEnabled &&
            GameManager::szCustomInGameName[0] != '\0') {
          size_t cLen = strlen(GameManager::szCustomInGameName);
          if (*pNameCap < 16) {
            strncpy((char *)(cmdBase + 40), GameManager::szCustomInGameName,
                    15);
            ((char *)(cmdBase + 40))[15] = '\0';
          } else {
            char *hp = *(char **)(cmdBase + 40);
            if (hp) {
              strncpy(hp, GameManager::szCustomInGameName, *pNameCap - 1);
              hp[*pNameCap - 1] = '\0';
            }
          }
          *pNameLen = cLen;
          LOG_OK("[GHOST-NET] Oyun Ici Isim degistirildi: "
                 << GameManager::szCustomInGameName);
        }

        if (GameManager::bCustomSteamNameEnabled &&
            GameManager::szCustomSteamName[0] != '\0') {
          size_t cLen = strlen(GameManager::szCustomSteamName);
          if (*pSteamCap < 16) {
            strncpy((char *)(cmdBase + 72), GameManager::szCustomSteamName, 15);
            ((char *)(cmdBase + 72))[15] = '\0';
          } else {
            char *hp = *(char **)(cmdBase + 72);
            if (hp) {
              strncpy(hp, GameManager::szCustomSteamName, *pSteamCap - 1);
              hp[*pSteamCap - 1] = '\0';
            }
          }
          *pSteamLen = cLen;
          LOG_OK("[GHOST-NET] Steam Ismi degistirildi: "
                 << GameManager::szCustomSteamName);
        }

        LOG_OK("[GHOST-NET] === AG PAKETINDE ISIM GUNCELLEMESI YAPILDI ===");
      }

      if (pCommand && g_hotjoinBypass) {
        __try {
          uintptr_t cmdVtable = *(uintptr_t *)pCommand;
          char rttiName[128] = {0};
          
          __try {
            uintptr_t pCOL = *(uintptr_t *)(cmdVtable - 8);
            if (pCOL > 0x10000) {
              DWORD typeDescOffset = *(DWORD *)(pCOL + 12);
              if (typeDescOffset > 0 && typeDescOffset < GameManager::g_gameSize) {
                uintptr_t typeDescAddr = GameManager::g_gameBase + typeDescOffset;
                const char *name = (const char *)(typeDescAddr + 16);
                if (name[0] == '.' && name[1] == '?') {
                  const char *start = name + 4;
                  size_t len = strlen(start);
                  if (len > 2 && len < 120) {
                    size_t copyLen = len;
                    if (start[len - 1] == '@' && start[len - 2] == '@') copyLen = len - 2;
                    memcpy(rttiName, start, copyLen);
                  }
                } else {
                  strncpy(rttiName, name, 80);
                }
              }
            }
          } __except (EXCEPTION_EXECUTE_HANDLER) {}

          if (strstr(rttiName, "HotJoin")) {
             unsigned char *cmdBuf = (unsigned char *)pCommand;
             if (g_vtable_SetHotJoin != 0 && cmdVtable != g_vtable_SetHotJoin) {
                 *(uintptr_t *)pCommand = g_vtable_SetHotJoin;
             }

             LOG_OK("[HOTJOIN] >>> " << rttiName << " YAKALANDI -> FORCE ACCEPT YAPILDI <<<");
          }
        } __except (EXCEPTION_EXECUTE_HANDLER) {}
      }

    } __except (EXCEPTION_EXECUTE_HANDLER) {
      LOG_ERR("[GHOST-NET] CSessionPost exception!");
    }
  }

  if (pCommand && !g_hasCmdSnapshot) {
    __try {
      MEMORY_BASIC_INFORMATION cmdMbi;
      if (VirtualQuery(pCommand, &cmdMbi, sizeof(cmdMbi)) != 0 &&
          (cmdMbi.State == MEM_COMMIT) && (cmdMbi.Protect & PAGE_GUARD) == 0) {
        size_t bytesToEnd =
            (size_t)cmdMbi.BaseAddress + cmdMbi.RegionSize - (size_t)pCommand;
        int safeCopy = (bytesToEnd > 256) ? 256 : (int)bytesToEnd;
        if (safeCopy >= 8) {
          memset(g_lastCmdSnapshot, 0, 256);
          memcpy(g_lastCmdSnapshot, pCommand, safeCopy);
          g_hasCmdSnapshot = true;
        }
      }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
  }

  if (g_infinitePause && pCommand) {
    __try {
      uintptr_t cmdVtable = *(uintptr_t *)pCommand;
      if (g_vtable_PauseGame != 0 && cmdVtable == g_vtable_PauseGame) {
        if (g_pauseBypassOnce) {
          // Bizim ilk pause komutumuz - gecmesine izin ver
          g_pauseBypassOnce = false;
        } else {
          // Host veya baska biri unpause yapmaya calisiyor -> ENGELLE!
          return true;
        }
      }

      bool speedChangedByHost = false;
      if (g_vtable_IncreaseSpeed != 0 && cmdVtable == g_vtable_IncreaseSpeed)
        speedChangedByHost = true;
      if (g_vtable_DecreaseSpeed != 0 && cmdVtable == g_vtable_DecreaseSpeed)
        speedChangedByHost = true;
      if (g_vtable_SetGamePlayOptions != 0 &&
          cmdVtable == g_vtable_SetGamePlayOptions)
        speedChangedByHost = true;

      if (speedChangedByHost) {
        if (g_speedBypassOnce) {
          g_speedBypassOnce = false;
        } else {
          return true;
        }
      }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
  }

  if (pCommand) {
    __try {
      uintptr_t cmdVtable = *(uintptr_t *)pCommand;
      if (g_vtable_IncreaseSpeed != 0 && cmdVtable == g_vtable_IncreaseSpeed) {
        g_actualGameSpeed++;
        if (g_actualGameSpeed > 5)
          g_actualGameSpeed = 5;
      } else if (g_vtable_DecreaseSpeed != 0 &&
                 cmdVtable == g_vtable_DecreaseSpeed) {
        g_actualGameSpeed--;
        if (g_actualGameSpeed < 1)
          g_actualGameSpeed = 1;
      } else if (g_vtable_PauseGame != 0 && cmdVtable == g_vtable_PauseGame) {
        g_isGamePaused = !g_isGamePaused;
      }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
  }

  if (skipOriginalPost)
    return true;

  return pCSessionPostTramp(pThis, pCommand, ForceSend);
}



static void *__fastcall hk_CCrashFix(void *pThis, unsigned int a1) {
  return pCCrashFixTramp(pThis, a1);
}

static CMultiplayerConfig *__fastcall hk_MultiConfig(void *pThis, void *Unknown,
                                                     DWORD *PlayerName,
                                                     __int64 Configuration,
                                                     bool isGameOwner) {
  bool effectiveOwner = isGameOwner;
  if (g_fakeHost || GameManager::IsAllowKickEnabled()) {
    effectiveOwner = true;
    if (!isGameOwner) {
      LOG_OK("[FAKE HOST] isGameOwner = false -> TRUE");
    }
  }
  g_isHost = effectiveOwner;

  if (PlayerName && !g_myNameDetected) {
    __try {
      uintptr_t strAddr = (uintptr_t)PlayerName;
      size_t len = *(size_t *)(strAddr + 16);
      size_t cap = *(size_t *)(strAddr + 24);

      if (len > 0 && len < 60) {
        char nameBuf[64] = {0};
        if (cap < 16) {
          memcpy(nameBuf, (char *)strAddr, len);
        } else {
          char *hp = *(char **)strAddr;
          if (hp)
            memcpy(nameBuf, hp, len);
        }
        nameBuf[len] = '\0';

        if (strlen(nameBuf) > 0) {
          strncpy(g_myLocalSteamName, nameBuf, 63);
          g_myNameDetected = true;
          LOG_OK("[GHOST] MultiConfig'ten isim alindi: '"
                 << g_myLocalSteamName
                 << "' (host=" << (effectiveOwner ? "EVET" : "HAYIR") << ")");
        }
      }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
      LOG_ERR("[GHOST] MultiConfig PlayerName okuma hatasi");
    }
  }

  g_addPlayerCallIndex = 0;

  return pMultiConfigTramp(pThis, Unknown, PlayerName, Configuration,
                           effectiveOwner);
}

static void WipeMsvcString(uintptr_t stringAddr, const char *label) {
  __try {
    char *buf = (char *)stringAddr;
    size_t *pSize = (size_t *)(stringAddr + 16);
    size_t *pCap = (size_t *)(stringAddr + 24);

    size_t len = *pSize;
    size_t cap = *pCap;

    if (len == 0) {
      LOG("[GHOST] " << label << ": zaten bos, atlaniyor");
      return;
    }

    char nameBuf[65] = {0};
    if (cap < 16) {
      memcpy(nameBuf, buf, len < 64 ? len : 63);
    } else {
      char *heapPtr = *(char **)stringAddr;
      if (heapPtr) {
        memcpy(nameBuf, heapPtr, len < 64 ? len : 63);
      }
    }

    LOG("[GHOST] " << label << ": '" << nameBuf << "' -> SILINIYOR");

    if (cap < 16) {
      memset(buf, 0, 16);
    } else {
      char *heapPtr = *(char **)stringAddr;
      if (heapPtr) {
        memset(heapPtr, 0, len);
      }
    }
    *pSize = 0;

    LOG_OK("[GHOST] " << label << " silindi!");

  } __except (EXCEPTION_EXECUTE_HANDLER) {
    LOG_ERR("[GHOST] " << label << " silinirken exception!");
  }
}

static bool ReadMsvcString(uintptr_t stringAddr, char *outBuf,
                           size_t outBufSize) {
  __try {
    char *buf = (char *)stringAddr;
    size_t *pSize = (size_t *)(stringAddr + 16);
    size_t *pCap = (size_t *)(stringAddr + 24);

    size_t len = *pSize;
    size_t cap = *pCap;

    if (len == 0 || len >= outBufSize)
      return false;

    if (cap < 16) {
      memcpy(outBuf, buf, len);
    } else {
      char *heapPtr = *(char **)stringAddr;
      if (!heapPtr)
        return false;
      memcpy(outBuf, heapPtr, len);
    }
    outBuf[len] = '\0';
    return true;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    return false;
  }
}

void*   g_capturedProfile_a4      = nullptr;
__int64 g_capturedSteamProfile_a7 = 0;
void*   g_capturedUserCString_a2  = nullptr;
void*   g_capturedNameCString_a3  = nullptr;

alignas(16) static unsigned char g_captureUserCStringBuf[64] = {0};
alignas(16) static unsigned char g_captureNameCStringBuf[64] = {0};
alignas(16) static unsigned char g_captureProfileBuf[256]    = {0};
alignas(16) static unsigned char g_captureSteamProfileBuf[64] = {0};
static bool g_snapshotValid = false;

static void *__fastcall hk_AddPlayer(void *pThis, void *a2, void *a3, void *a4, int a5,
                                     bool a6, __int64 a7) {
  int originalMachineId = a5;

  if (SchweizHook::bLobbyHostRemoval) {
    a5 = 1;
    LOG_OK("[KILL] Lobby Instant Kill AKTIF — machineId " << originalMachineId
           << " -> 1 (host collision tetiklenmeli)");
  }
  SchweizHook::gMachineID = a5;

  if (g_ghostJoin) {
    if (pGetCCommandFunc && pSetAIFunc) {
      int tag = 0;
      int *tagPtr = &tag;
      CAiEnableCommand *cmd = (CAiEnableCommand *)pGetCCommandFunc(56);
      if (cmd) {
        LOG_OK("[GHOST] CAddPlayerCommand ENGELLENDI, yerine AIEnable gonderiliyor!");
        return (void *)pSetAIFunc(cmd, tagPtr, 0);
      }
    }
  }

  if (pThis) {
    g_addPlayerCallIndex++;
    if (g_addPlayerVtable == 0) {
      g_addPlayerVtable = *(uintptr_t *)pThis;
      LOG_OK("[GHOST] CAddPlayerCommand vtable kaydedildi: 0x"
             << std::hex << g_addPlayerVtable);
    }
  }

  __try {
    bool firstCapture = !g_snapshotValid;
    if (a2) memcpy(g_captureUserCStringBuf, a2, 32);
    if (a3) memcpy(g_captureNameCStringBuf, a3, 32);
    if (a4) memcpy(g_captureProfileBuf, a4, 32);
    memcpy(g_captureSteamProfileBuf, &a7, sizeof(a7));
    if (a7 && (uintptr_t)a7 > 0x10000) {
      memcpy(g_captureSteamProfileBuf + 8, (void*)a7, 32);
    }
    g_capturedUserCString_a2  = g_captureUserCStringBuf;
    g_capturedNameCString_a3  = g_captureNameCStringBuf;
    g_capturedProfile_a4      = g_captureProfileBuf;
    g_capturedSteamProfile_a7 = a7;
    g_snapshotValid = true;
    if (firstCapture) {
      LOG_OK("[FAKE-V4] Snapshot alindi — fake flood/bot-kick artik kullanilabilir");
    }
  } __except (EXCEPTION_EXECUTE_HANDLER) {}


  __try {
    char nameBuf[64] = "?";
    if (a2) {
      uint64_t cap = *(uint64_t*)((char*)a2 + 24);
      const char* src = (cap > 15) ? *(const char**)a2 : (const char*)a2;
      if (src) {
        strncpy_s(nameBuf, src, 63);
        nameBuf[63] = 0;
      }
    }
    LobbyPlayers_AddOrUpdate(a5, nameBuf);
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    LobbyPlayers_AddOrUpdate(a5, "?");
  }

  return pAddPlayerTramp(pThis, a2, a3, a4, a5, a6, a7);
}

static void __fastcall hk_AddHumanItem(void *pThis, void *Human) {
  __try {
    if (Human) {
      unsigned int mid = *(unsigned int*)((uintptr_t)Human + 152);

      char nameBuf[64] = "?";
      auto readCString = [&](uintptr_t csAddr) -> bool {
        __try {
          uint64_t cap = *(uint64_t*)((char*)csAddr + 24);
          uint64_t len = *(uint64_t*)((char*)csAddr + 16);
          if (cap > 0x1000 || len > 0x1000) return false; // sanity check
          const char* src = (cap > 15) ? *(const char**)csAddr : (const char*)csAddr;
          if (!src) return false;
          // Yazdirilabilir ilk 63 char'i kopyala
          size_t i = 0;
          for (; i < 63 && i < len; i++) {
            char c = src[i];
            if (c == 0) break;
            if ((unsigned char)c < 32) return false;
            nameBuf[i] = c;
          }
          nameBuf[i] = 0;
          return i > 0;
        } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
      };

      if (!readCString((uintptr_t)Human + 64)) {
        if (!readCString((uintptr_t)Human + 32)) {
          strcpy_s(nameBuf, "?");
        }
      }
      LobbyPlayers_AddOrUpdate((int)mid, nameBuf);
    }
  } __except (EXCEPTION_EXECUTE_HANDLER) {}
  if (pAddHumanItemTramp) pAddHumanItemTramp(pThis, Human);
}

bool Initialize() {
  HMODULE hMod = GetModuleHandleA("hoi4.exe");
  if (!hMod) {
    LOG_ERR("hoi4.exe modulu bulunamadi!");
    return false;
  }

  g_gameBase = (uintptr_t)hMod;

  MODULEINFO modInfo;
  GetModuleInformation(GetCurrentProcess(), hMod, &modInfo, sizeof(MODULEINFO));
  g_gameSize = modInfo.SizeOfImage;

  LOG_OK("HOI4 Base: 0x" << std::hex << g_gameBase);
  LOG_OK("HOI4 Size: 0x" << std::hex << g_gameSize << " (" << std::dec
                         << (g_gameSize / 1024 / 1024) << " MB)");

  PatternProvider::Ensure();

  SchweizHook::Initialize();

  return true;
}

static void AddScanEntry(const char *name, const char *category, uintptr_t addr,
                         bool hooked, const char *preview) {
  if (g_scanResults.count >= MAX_SCAN_ENTRIES)
    return;

  auto &e = g_scanResults.entries[g_scanResults.count];
  e.name = name;
  e.category = category;
  e.address = addr;
  e.status = PatternScanner::IsValid(addr) ? AddressStatus::FOUND
                                           : AddressStatus::NOT_FOUND;
  e.isHooked = hooked;
  e.patternPreview = preview;
  e.livePointer = 0;
  e.pointerActive = false;

  if (e.status == AddressStatus::FOUND)
    g_scanResults.foundCount++;
  g_scanResults.count++;
  g_scanResults.totalCount++;
}

static uintptr_t ScanAndHook(const char *name, const char *category,
                             const char *patternKey,
                             void *detour, void **trampoline,
                             const char *preview) {
  LOG("[SCAN] " << name << " araniyor...");

  uintptr_t addr = PatternProvider::ScanKey(patternKey);

  if (PatternScanner::IsValid(addr)) {
    if (detour && trampoline) {
      MH_STATUS st = MH_CreateHook((LPVOID)addr, detour, trampoline);
      if (st == MH_OK) {
        MH_EnableHook((LPVOID)addr);
        AddScanEntry(name, category, addr, true, preview);
        LOG_OK("  " << name << ": 0x" << std::hex << addr << " [HOOK OK]");
        return addr;
      } else {
        AddScanEntry(name, category, addr, false, preview);
        LOG_ERR("  " << name << " hook hatasi: " << MH_StatusToString(st));
        return addr;
      }
    } else {
      AddScanEntry(name, category, addr, false, preview);
      LOG_OK("  " << name << ": 0x" << std::hex << addr << " [PTR OK]");
      return addr;
    }
  } else {
    AddScanEntry(name, category, 0, false, preview);
    LOG_WARN("  " << name << ": BULUNAMADI");
    return 0;
  }
}

bool HookGameFunctions() {
  using namespace GameStructs::Signatures;

  if (!PatternProvider::Ensure()) {
    LOG("[PATTERN] Sunucudan pattern paketi alinamadi -> hook iptal");
    return false;
  }

  // Event sistemi offsetlerini pattern byte'larindan turet (varsayilanlari ezer).
  ResolveEventOffsets();
  ResolveNetCommandOffsets();

  memset(&g_scanResults, 0, sizeof(g_scanResults));

  LOG("");
  LOG("============================================");
  LOG("  OTOMATIK ADRES TARAYICI BASLIYOR");
  LOG("  HOI4 Base: 0x" << std::hex << g_gameBase);
  LOG("  Modul Boyutu: " << std::dec << (g_gameSize / 1024 / 1024) << " MB");
  LOG("============================================");
  LOG("");

  uintptr_t addrSetState = PatternProvider::ScanKey("inl_1");
  if (PatternScanner::IsValid(addrSetState)) {
      MH_STATUS stSetState = MH_CreateHook((LPVOID)addrSetState, (LPVOID)&hk_SetState, (LPVOID *)&pSetStateTramp);
      if (stSetState == MH_OK) {
          MH_EnableHook((LPVOID)addrSetState);
          LOG_OK("  CSession::SetState: 0x" << std::hex << addrSetState << " [HOOK OK]");
          AddScanEntry("CSession::SetState", "Anti-Ban", addrSetState, true, "Pattern");
      }
  }
  
  uintptr_t addrNetDisconnect = PatternProvider::ScanKey("inl_2");
  if (PatternScanner::IsValid(addrNetDisconnect)) {
      MH_STATUS stNetDisc = MH_CreateHook((LPVOID)addrNetDisconnect, (LPVOID)&hk_NetDisconnect, (LPVOID *)&pNetDisconnectTramp);
      if (stNetDisc == MH_OK) {
          MH_EnableHook((LPVOID)addrNetDisconnect);
          LOG_OK("  NetDisconnect: 0x" << std::hex << addrNetDisconnect << " [HOOK OK]");
          AddScanEntry("NetDisconnect", "Anti-Ban", addrNetDisconnect, true, "Pattern");
      }
  }

  uintptr_t addrMatchMakingLeave = PatternProvider::ScanKey("inl_3");
  if (PatternScanner::IsValid(addrMatchMakingLeave)) {
      MH_STATUS stMML = MH_CreateHook((LPVOID)addrMatchMakingLeave, (LPVOID)&hk_MatchMakingLeave, (LPVOID *)&pMatchMakingLeaveTramp);
      if (stMML == MH_OK) {
          MH_EnableHook((LPVOID)addrMatchMakingLeave);
          LOG_OK("  MatchMakingLeave: 0x" << std::hex << addrMatchMakingLeave << " [HOOK OK]");
          AddScanEntry("MatchMakingLeave", "Anti-Ban", addrMatchMakingLeave, true, "Pattern");
      }
  }

  uintptr_t addrCCrashFunc = PatternProvider::ScanKey("CCrashFunc");
  if (PatternScanner::IsValid(addrCCrashFunc)) {
      pCCrashFixFunc = (fn_CCrashFix)addrCCrashFunc;
      MH_STATUS stCrash = MH_CreateHook((LPVOID)addrCCrashFunc, (LPVOID)&hk_CCrashFix, (LPVOID *)&pCCrashFixTramp);
      if (stCrash == MH_OK) {
          MH_EnableHook((LPVOID)addrCCrashFunc);
          LOG_OK("  CCrashFunc: 0x" << std::hex << addrCCrashFunc << " [HOOK OK]");
          AddScanEntry("CCrashFunc", "Sistem Komutlari", addrCCrashFunc, true, "Pattern");
      }
  }

  uintptr_t addrCPauseGameFunc = PatternProvider::ScanKey("CPauseGameFunc");
  if (PatternScanner::IsValid(addrCPauseGameFunc)) {
      pCPauseGameFunc = (fn_CPauseGameFunc)addrCPauseGameFunc;
      LOG_OK("  CPauseGameFunc: 0x" << std::hex << addrCPauseGameFunc << " [PTR OK]");
      AddScanEntry("CPauseGameFunc", "Sistem Komutlari", addrCPauseGameFunc, false, "Pattern");
  } else {
      LOG_WARN("  CPauseGameFunc: BULUNAMADI (Pause/InfinitePause calismaz)");
  }

  uintptr_t addrIncSpeed = PatternProvider::ScanKey("CIncreaseSpeedFunc");
  if (PatternScanner::IsValid(addrIncSpeed)) {
      pCIncreaseSpeedFunc = (fn_CIncreaseSpeedFunc)addrIncSpeed;
      LOG_OK("  CIncreaseSpeedFunc: 0x" << std::hex << addrIncSpeed << " [PTR OK]");
      AddScanEntry("CIncreaseSpeedFunc", "Sistem Komutlari", addrIncSpeed, false, "Pattern");
  } else {
      LOG_WARN("  CIncreaseSpeedFunc: BULUNAMADI (ChangeSpeed sadece vtable yontemiyle calisir)");
  }

  uintptr_t addrStartFunc = PatternProvider::ScanKey("CStartGameCommandFunc");
  if (PatternScanner::IsValid(addrStartFunc)) {
      pCStartGameCommandFunc = (fn_CStartGameCommandFunc)addrStartFunc;
      LOG_OK("  CStartGameCommandFunc: 0x" << std::hex << addrStartFunc << " [PTR OK]");
      AddScanEntry("CStartGameCommandFunc", "Sistem Komutlari", addrStartFunc, false, "Pattern");
  } else {
      LOG_WARN("  CStartGameCommandFunc: BULUNAMADI");
  }

  uintptr_t addrCrashF = PatternProvider::ScanKey("CCrashFunc");
  if (PatternScanner::IsValid(addrCrashF)) {
      pCCrashFunc = (fn_CCrashFunc)addrCrashF;
      LOG_OK("  CCrashFunc: 0x" << std::hex << addrCrashF << " [PTR OK]");
      AddScanEntry("CCrashFunc", "Sistem Komutlari", addrCrashF, false, "Pattern");
  } else {
      LOG_WARN("  CCrashFunc: BULUNAMADI (eski CCrashFix kullanilacak)");
  }

  g_addr_SessionPost = 0;
  uintptr_t v2Mid = PatternProvider::ScanKey("CSessionPostV2");
  if (PatternScanner::IsValid(v2Mid)) {
    uintptr_t v2Start = v2Mid + CSessionPost_V2_StartOffset;
    LOG_OK("[SCAN] CSessionPost V2 bulundu: 0x" << std::hex << v2Start);
    MH_STATUS st = MH_CreateHook((LPVOID)v2Start, (void *)&hk_CSessionPost,
                                 (void **)&pCSessionPostTramp);
    if (st == MH_OK) {
      MH_EnableHook((LPVOID)v2Start);
      g_addr_SessionPost = v2Start;
      AddScanEntry("CSessionPost", "Network", v2Start, true,
                   "CSessionPost V2");
      LOG_OK("  CSessionPost V2 hook OK");
    } else {
      LOG_ERR("[SCAN] CSessionPost V2 hook hatasi: " << MH_StatusToString(st));
    }
  }
  if (!PatternScanner::IsValid(g_addr_SessionPost)) {
    LOG_WARN("[SCAN] CSessionPost V2 yok, V1 fallback'e dusuluyor...");
    g_addr_SessionPost =
        ScanAndHook("CSessionPost", "Network", "CSessionPost",
                    (void *)&hk_CSessionPost,
                    (void **)&pCSessionPostTramp, "CSessionPost V1");
  }
  pCSessionPostHook = (fn_CSessionPost)g_addr_SessionPost;
  g_addrStatus.sessionPost = PatternScanner::IsValid(g_addr_SessionPost)
                                 ? AddressStatus::FOUND
                                 : AddressStatus::NOT_FOUND;

  g_addr_GameSetPlayer = 0;
  uintptr_t v1addr = PatternProvider::ScanKey("CGameStateSetPlayerV1");
  if (PatternScanner::IsValid(v1addr)) {
    LOG_OK("[TAG] CGameStateSetPlayer V1 bulundu: 0x" << std::hex << v1addr);
    MH_STATUS st = MH_CreateHook((LPVOID)v1addr,
                                 (void *)&hk_CGameStateSetPlayer,
                                 (void **)&pCGameStateSetPlayerTramp);
    if (st == MH_OK) {
      MH_EnableHook((LPVOID)v1addr);
      g_addr_GameSetPlayer = v1addr;
      AddScanEntry("CGameStateSetPlayer", "TagSwitch", v1addr, true,
                   "CGameStateSetPlayer V1");
      LOG_OK("[TAG] CGameStateSetPlayer V1 hook OK");
    } else {
      LOG_ERR("[TAG] CGameStateSetPlayer V1 hook hatasi: "
              << MH_StatusToString(st));
    }
  }

  if (!PatternScanner::IsValid(g_addr_GameSetPlayer)) {
    g_addr_GameSetPlayer = ScanAndHook(
        "CGameStateSetPlayer", "TagSwitch", "CGameStateSetPlayer",
        (void *)&hk_CGameStateSetPlayer,
        (void **)&pCGameStateSetPlayerTramp,
        "CGameStateSetPlayer V0");
  }

  g_addrStatus.gameSetPlayer = PatternScanner::IsValid(g_addr_GameSetPlayer)
                                   ? AddressStatus::FOUND
                                   : AddressStatus::NOT_FOUND;

  g_addrStatus.crashFix = AddressStatus::NOT_FOUND;

  g_addr_MultiConfig = ScanAndHook(
      "MultiplayerConfig", "Lobby", "MultiConfig",
      (void *)&hk_MultiConfig, (void **)&pMultiConfigTramp,
      "MultiplayerConfig");
  pMultiConfigFunc = (fn_MultiConfig)g_addr_MultiConfig;
  g_addrStatus.multiConfig = PatternScanner::IsValid(g_addr_MultiConfig)
                                 ? AddressStatus::FOUND
                                 : AddressStatus::NOT_FOUND;

  uintptr_t addrGetCCommand = PatternProvider::ScanKey("inl_4");
  if (PatternScanner::IsValid(addrGetCCommand)) {
      pGetCCommandFunc = (fn_GetCCommand)addrGetCCommand;
      g_addrStatus.getCCommand = AddressStatus::FOUND;
      LOG_OK("  GetCCommand: 0x" << std::hex << addrGetCCommand << " [PTR OK]");
      AddScanEntry("GetCCommand", "Sistem Komutlari", addrGetCCommand, false, "Pattern");
  } else {
      g_addrStatus.getCCommand = AddressStatus::NOT_FOUND;
  }

  uintptr_t addrSetAI = PatternProvider::ScanKey("inl_5");
  if (PatternScanner::IsValid(addrSetAI)) {
      pSetAIFunc = (fn_SetAI)addrSetAI;
      g_addrStatus.setAI = AddressStatus::FOUND;
      LOG_OK("  SetAI: 0x" << std::hex << addrSetAI << " [PTR OK]");
      AddScanEntry("SetAI", "AI Sistemi", addrSetAI, false, "Pattern");
  } else {
      g_addrStatus.setAI = AddressStatus::NOT_FOUND;
  }

  uintptr_t addrBoostFunc = PatternProvider::ScanKey("inl_6");
  if (PatternScanner::IsValid(addrBoostFunc)) {
      pBoostFunc = (fn_GetCustomDiffM)addrBoostFunc;
      LOG_OK("  BoostFunc: 0x" << std::hex << addrBoostFunc << " [PTR OK]");
      AddScanEntry("BoostFunc", "Country Buff", addrBoostFunc, false, "Pattern");
  }

  const RuntimeDumper::DumpResults &dumpRes = RuntimeDumper::GetResults();
  uintptr_t autoAddPlayerAddr = 0;
  for (int i = 0; i < dumpRes.count; i++) {
    if (strcmp(dumpRes.entries[i].name, "GhostJoinTarget") == 0) {
      autoAddPlayerAddr = dumpRes.entries[i].address;
      break;
    }
  }

  if (autoAddPlayerAddr != 0) {
    LOG("[SCAN] AddPlayer (GhostJoinTarget) String Xref ile otomatik "
        "bulundu: "
        "0x"
        << std::hex << autoAddPlayerAddr);
    g_addr_AddPlayer = autoAddPlayerAddr;

    if (g_scanResults.count < MAX_SCAN_ENTRIES) {
      ScanEntry &e = g_scanResults.entries[g_scanResults.count++];
      e.name = "AddPlayerCommand";
      e.category = "Lobby";
      e.address = g_addr_AddPlayer;
      e.status = AddressStatus::FOUND;
      e.isHooked = false;
      e.patternPreview = "V4_AUTO_DISCOVERY";
    }

    pAddPlayerHook = (fn_AddPlayer)g_addr_AddPlayer;
    MH_STATUS st = MH_CreateHook((LPVOID)pAddPlayerHook, (LPVOID)&hk_AddPlayer,
                                 (LPVOID *)&pAddPlayerTramp);
    if (st == MH_OK) {
      MH_EnableHook((LPVOID)pAddPlayerHook);
      if (g_scanResults.count > 0) {
        g_scanResults.entries[g_scanResults.count - 1].isHooked = true;
        g_scanResults.foundCount++;
      }
      LOG_OK("  AddPlayer V4: 0x" << std::hex << autoAddPlayerAddr
                                  << " [HOOK OK]");
    } else {
      LOG("[ERROR] AddPlayer V4 hook olusturulamadi: "
          << MH_StatusToString(st));
    }
  } else {
    g_addr_AddPlayer = 0;

    // V2 pattern dene
    if (!PatternScanner::IsValid(g_addr_AddPlayer)) {
      LOG("[SCAN] AddPlayer V2 deneniyor...");
      uintptr_t addrV2 =
          PatternProvider::ScanKey("AddPlayerV2");
      if (PatternScanner::IsValid(addrV2)) {
        pAddPlayerHook = (fn_AddPlayer)addrV2;
        MH_STATUS st =
            MH_CreateHook((LPVOID)pAddPlayerHook, (LPVOID)&hk_AddPlayer,
                          (LPVOID *)&pAddPlayerTramp);
        if (st == MH_OK) {
          MH_EnableHook((LPVOID)pAddPlayerHook);
          g_addr_AddPlayer = addrV2;
          // Son girdiyi güncelle
          auto &e = g_scanResults.entries[g_scanResults.count - 1];
          e.address = addrV2;
          e.status = AddressStatus::FOUND;
          e.isHooked = true;
          g_scanResults.foundCount++;
          LOG_OK("  AddPlayer V2: 0x" << std::hex << addrV2 << " [HOOK OK]");
        }
      } else {
        LOG("[SCAN] AddPlayer V2 de bulunamadi!");
      }
    }
  }

  pAddPlayerHook = (fn_AddPlayer)g_addr_AddPlayer;
  g_addrStatus.addPlayer = PatternScanner::IsValid(g_addr_AddPlayer)
                               ? AddressStatus::FOUND
                               : AddressStatus::NOT_FOUND;

  {
    uintptr_t addrHuman = PatternProvider::ScanKey("inl_7");
    if (PatternScanner::IsValid(addrHuman)) {
      pAddHumanItemHook = (fn_AddHumanItem)addrHuman;
      MH_STATUS st = MH_CreateHook((LPVOID)pAddHumanItemHook,
                                   (LPVOID)&hk_AddHumanItem,
                                   (LPVOID *)&pAddHumanItemTramp);
      if (st == MH_OK) {
        MH_EnableHook((LPVOID)pAddHumanItemHook);
        AddScanEntry("AddHumanItem", "Lobby", addrHuman, true,
                     "bulk-sync capture");
        LOG_OK("  AddHumanItem (Silver): 0x" << std::hex << addrHuman
                                              << " [HOOK OK]");
      } else {
        LOG_ERR("[SCAN] AddHumanItem hook hatasi: " << MH_StatusToString(st));
      }
    } else {
      LOG_WARN("[SCAN] AddHumanItem pattern bulunamadi — bulk player list eksik olacak");
    }
  }

  {
    uintptr_t verPatch = PatternProvider::ScanKey("inl_8");
    if (PatternScanner::IsValid(verPatch)) {
      uintptr_t jcc = verPatch + 3; // jnz byte
      __try {
        DWORD oldp;
        if (VirtualProtect((void *)jcc, 1, PAGE_EXECUTE_READWRITE, &oldp)) {
          uint8_t orig = *(uint8_t *)jcc;
          *(uint8_t *)jcc = 0xEB; // jnz -> jmp
          VirtualProtect((void *)jcc, 1, oldp, &oldp);
          LOG_OK("  Version Check Patch (Silver): 0x"
                 << std::hex << jcc << " (orig=0x" << (int)orig
                 << " -> 0xEB jmp) [OK]");
          AddScanEntry("VersionCheckPatch", "Bypass", verPatch, true,
                       "jnz -> jmp");
        } else {
          LOG_ERR("[SCAN] VersionCheckPatch VirtualProtect hatasi");
        }
      } __except (EXCEPTION_EXECUTE_HANDLER) {
        LOG_ERR("[SCAN] VersionCheckPatch SEH exception");
      }
    } else {
      LOG_WARN("[SCAN] VersionCheckPatch pattern bulunamadi — checksum bypass eksik olabilir");
    }
  }

  // ── Chat 5-saniye cooldown adresi (sinirsiz chat / spam icin) ──
  // sub_141E448D0: imul rax,[rbx+10h],1000000000 (cooldown ns) ayirt edici.
  // Sadece chat gonderiminden cagriliyor -> yamalamak guvenli.
  {
    static const char *SIG_ChatCooldown =
        "40 53 48 83 EC 20 48 8B D9 48 8D 4C 24 ? E8 ? ? ? ? "
        "48 69 43 10 00 CA 9A 3B 48 8B 4C 24 ? 48 2B 4B 38 48 3B C8 74";
    uintptr_t addr =
        PatternScanner::FindPatternIDA("hoi4.exe", SIG_ChatCooldown);
    if (PatternScanner::IsValid(addr)) {
      g_addr_ChatCooldown = addr;
      __try {
        memcpy(g_chatCooldownOrig, (void *)addr, 3);
      } __except (EXCEPTION_EXECUTE_HANDLER) {
      }
      LOG_OK("  ChatCooldown (5sn limit): 0x" << std::hex << addr << std::dec
             << " [BULUNDU]");
      AddScanEntry("ChatCooldown", "Chat", addr, false, "Pattern");
    } else {
      LOG_WARN("[SCAN] ChatCooldown pattern eslesmedi - sinirsiz chat calismaz");
    }
  }

  // ── Ozel chat: CPlayerLobby ctor (hook) + payload/komut kuruculari ──
  {
    // CPlayerLobby ctor (sub_1418588C0) — lobi acilinca pencere yakalanir.
    static const char *SIG_LobbyCtor =
        "48 89 5C 24 10 48 89 74 24 18 48 89 4C 24 08 55 57 41 54 41 56 41 57 "
        "48 8D 6C 24 C0 48 81 EC 40 01 00 00 48 8B F2 48 8B";
    // CChatMessage payload kurucu (sub_1422D0610)
    static const char *SIG_BuildChatMsg =
        "48 89 5C 24 10 48 89 4C 24 08 57 48 83 EC 20 49 8B D8 48 8B F9 "
        "48 8D 05 ? ? ? ? 48 89 01 48 83 C1 08 E8";
    // CSendChatMessage komut ctor (sub_1422D2C30).
    // NOT: eski kisa imza BENZERSIZ DEGILDI -> ayni prolog'a sahip BASKA bir
    // komut ctor'una cozuluyordu -> cmd+48 (payload) set edilmiyordu -> komut
    // gecersiz -> host dusuruyordu (yerel gosterim payload'i ayri kullandigi
    // icin calisiyordu). Imza ctor'un +14=0xFFFF0000 + alan-init + vtable-lea'ya
    // kadar uzatildi -> tek sub_1422D2C30'a eslesir.
    // IDA ile dogrulandi: ayni prolog'a sahip BASKA ctor'lar var (orn.
    // sub_141331800, vtable=0x142999b10). Tek ayirt edici: sub_1422D2C30
    // kanali 3. arg'dan (r8) alir -> "4D 85 C0" (test r8,r8); yanlis olan
    // "48 85 D2" (test rdx,rdx). Imza kanal-kurulum + test r8'e kadar uzatildi
    // -> yalniz sub_1422D2C30'a (vtable-lea -> 0x142b32d78) eslesir.
    static const char *SIG_ChatMsgCtor =
        "48 89 5C 24 18 48 89 4C 24 08 57 48 83 EC 30 48 8B FA 48 8B D9 "
        "C6 41 08 00 C7 41 0C FF FF FF FF 33 C9 89 4B 10 C7 43 14 00 00 FF FF "
        "66 89 4B 18 48 89 4B 1C 48 8D 05 ? ? ? ? 48 89 03 48 8D 4B 28 "
        "48 8B 05 ? ? ? ? 48 89 01 4D 85 C0";
    // CPlayerLobby chat gosterim handler'i (sub_14185C410)
    static const char *SIG_ChatDisplay =
        "48 89 5C 24 08 55 56 57 41 56 41 57 48 8D 6C 24 C9 "
        "48 81 EC F0 00 00 00 48 8B FA 4C 8B F1 33 F6 48 8B 02 48 8B CA FF 50";
    // CSendChatMessage::Execute (sub_1422D3420): cmd+0x28 kanal ref'i cozumu.
    static const char *SIG_ChatExecute =
        "48 89 5C 24 18 57 48 83 EC 20 83 79 28 00 48 8B F9 75 0A "
        "83 79 2C 00 0F 84 ? ? ? ? 48 83 C1 28 E8";
    // Ref resolver (sub_14220A3D0): ref id -> nesne (global ref tablosu).
    static const char *SIG_RefResolve =
        "48 83 EC 28 8B 01 3D 68 12 00 00 76 24 48 8B 05 ? ? ? ? "
        "48 85 C0 74 59 48 8B D1 48 8B C8 E8";

    uintptr_t aLobby =
        PatternScanner::FindPatternIDA("hoi4.exe", SIG_LobbyCtor);
    uintptr_t aBuild =
        PatternScanner::FindPatternIDA("hoi4.exe", SIG_BuildChatMsg);
    uintptr_t aCtor =
        PatternScanner::FindPatternIDA("hoi4.exe", SIG_ChatMsgCtor);
    uintptr_t aDisp =
        PatternScanner::FindPatternIDA("hoi4.exe", SIG_ChatDisplay);
    uintptr_t aExec =
        PatternScanner::FindPatternIDA("hoi4.exe", SIG_ChatExecute);
    uintptr_t aRefR =
        PatternScanner::FindPatternIDA("hoi4.exe", SIG_RefResolve);

    if (PatternScanner::IsValid(aRefR))
      pRefResolve = (fn_RefResolve)aRefR;
    if (PatternScanner::IsValid(aExec)) {
      MH_STATUS stE = MH_CreateHook((LPVOID)aExec, (LPVOID)&hk_ChatExecute,
                                    (LPVOID *)&pChatExecuteTramp);
      if (stE == MH_OK && MH_EnableHook((LPVOID)aExec) == MH_OK) {
        LOG_OK("  Chat Execute hook: 0x" << std::hex << aExec << std::dec
               << "  (kanal ref yakalanir -> karsi taraf gorur)");
      } else {
        LOG_WARN("[SCAN] Chat Execute hook kurulamadi");
      }
    } else {
      LOG_WARN("[SCAN] Chat Execute pattern eslesmedi");
    }

    if (PatternScanner::IsValid(aBuild))
      pBuildChatMsg = (fn_BuildChatMsg)aBuild;
    // NOT: pChatMsgCtor (SIG_ChatMsgCtor) bu komut ailesinde imza BENZERSIZ
    // olmadigi icin GUVENILMEZ (yanlis ctor'a eslesip cmd+48 payload'i bozup
    // crash veriyordu). Artik komutu ELLE kuruyoruz; ctor'a gerek yok. Vtable
    // oyunun kendi chat komutundan RTTI ile (hk_CSessionPost) yakalanir.
    if (PatternScanner::IsValid(aCtor))
      pChatMsgCtor = (fn_ChatMsgCtor)aCtor; // (kullanilmiyor; sadece hazir-kontrol)

    // DOGRU CSendChatMessage vtable'ini BASLANGICTA RTTI ile bul -> oyun-ici
    // chat aktivitesi beklemeye ("sa" yazmaya) gerek YOK. Bulamazsa runtime
    // RTTI yakalama (hk_CSessionPost/hk_ChatExecute) yedek olarak devrede.
    g_realChatVtable = ResolveChatVtableViaRTTI();
    if (g_realChatVtable)
      LOG_OK("  Chat vtable (RTTI ile): 0x" << std::hex
             << (uintptr_t)g_realChatVtable << std::dec << "  (ozel chat HAZIR)");
    else
      LOG_WARN("[SCAN] Chat vtable RTTI ile bulunamadi - ilk chat mesajinda yakalanacak");

    // Display handler'i HOOK'la: her mesaj gosteriminde (baskalarininki dahil)
    // aktif chat penceresini (a1) yakalayip g_chatWindow'u TAZE tutar. Boylece
    // gonderim aninda dogru+cozulebilir kanal (*(pencere+88)) kullanilir.
    if (PatternScanner::IsValid(aDisp)) {
      MH_STATUS stD = MH_CreateHook((LPVOID)aDisp, (LPVOID)&hk_ChatDisplay,
                                    (LPVOID *)&pChatDisplayTramp);
      if (stD == MH_OK && MH_EnableHook((LPVOID)aDisp) == MH_OK) {
        pChatDisplay = pChatDisplayTramp; // yerel gosterim tramp uzerinden (rekursiyon yok)
        LOG_OK("  Chat display handler hook: 0x" << std::hex << aDisp << std::dec
               << "  (aktif pencere her mesajda yakalanir)");
      } else {
        pChatDisplay = (fn_ChatDisplay)aDisp; // hook olmazsa ham cagir
      }
    }

    if (PatternScanner::IsValid(aLobby)) {
      MH_STATUS st = MH_CreateHook((LPVOID)aLobby, (LPVOID)&hk_PlayerLobbyCtor,
                                   (LPVOID *)&pLobbyCtorTramp);
      if (st == MH_OK && MH_EnableHook((LPVOID)aLobby) == MH_OK) {
        LOG_OK("  CPlayerLobby ctor hook: 0x" << std::hex << aLobby << std::dec
               << "  (lobi acilinca pencere OTOMATIK yakalanir)");
        AddScanEntry("PlayerLobbyCtor", "Chat", aLobby, true, "Pattern");
      } else {
        LOG_ERR("[SCAN] CPlayerLobby ctor hook kurulamadi");
      }
    } else {
      LOG_WARN("[SCAN] CPlayerLobby ctor pattern eslesmedi - ozel chat yok");
    }
    LOG("[CHAT] Ozel gonderici: build=" << (pBuildChatMsg ? "OK" : "YOK")
        << " ctor=" << (pChatMsgCtor ? "OK" : "YOK"));
  }

  __try {
    // iDebug flag adresi
    uintptr_t debugPatAddr = PatternProvider::ScanKey("DebugFlag");
    if (PatternScanner::IsValid(debugPatAddr)) {
      // Pattern: 80 3D [disp32] [imm8] -> cmp byte [rip+X], imm
      // Hedef flag adresi = pattern_addr + 7 + disp32
      int disp = *(int *)(debugPatAddr + 2);
      uintptr_t flagAddr = debugPatAddr + 7 + disp;
      if (flagAddr > g_gameBase && flagAddr < g_gameBase + g_gameSize) {
        g_addr_DebugFlag = flagAddr;
        LOG_OK("[SH] iDebug flag adresi: 0x"
               << std::hex << flagAddr << " (pattern: 0x" << debugPatAddr
               << ")");
      } else {
        LOG_WARN("[SH] iDebug flag adresi modul sinirlari disinda — atlandi");
      }
    } else {
      LOG_WARN("[SH] iDebug pattern bulunamadi");
    }
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    LOG_ERR("[SH] iDebug scan CRASH");
  }

  __try {
    // AntiCheatLog flag adresi
    uintptr_t logPatAddr = PatternProvider::ScanKey("AntiCheatLogFlag");
    if (PatternScanner::IsValid(logPatAddr)) {
      int disp = *(int *)(logPatAddr + 2);
      uintptr_t flagAddr = logPatAddr + 7 + disp;
      if (flagAddr > g_gameBase && flagAddr < g_gameBase + g_gameSize) {
        g_addr_AntiCheatLogFlag = flagAddr;
        LOG_OK("[SH] AntiCheatLog flag adresi: 0x"
               << std::hex << flagAddr << " (pattern: 0x" << logPatAddr
               << ")");
      } else {
        LOG_WARN("[SH] AntiCheatLog flag adresi modul sinirlari disinda — atlandi");
      }
    } else {
      LOG_WARN("[SH] RandombLog pattern bulunamadi");
    }
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    LOG_ERR("[SH] RandombLog scan CRASH");
  }

  __try {
    uintptr_t addrLogStream = PatternProvider::ScanKey("CLogStream");
    if (PatternScanner::IsValid(addrLogStream)) {
      MH_STATUS st = MH_CreateHook((LPVOID)addrLogStream,
                                   (LPVOID)&hk_CLogStream,
                                   (LPVOID *)&pCLogStreamTramp);
      if (st == MH_OK) {
        MH_EnableHook((LPVOID)addrLogStream);
        AddScanEntry("CLogStream (HostIP)", "Network", addrLogStream, true,
                     "pattern");
        LOG_OK("[SH] CLogStream hook: 0x" << std::hex << addrLogStream
                                          << " [OK]");
      } else {
        LOG_ERR("[SH] CLogStream hook hatasi: " << MH_StatusToString(st));
      }
    } else {
      LOG_WARN("[SH] CLogStream pattern bulunamadi — Host IP calismayacak");
    }

    // 5) COperator hook (Host IP grabber icin)
    uintptr_t addrOperator = PatternProvider::ScanKey("COperator");
    if (PatternScanner::IsValid(addrOperator)) {
      MH_STATUS st = MH_CreateHook((LPVOID)addrOperator,
                                   (LPVOID)&hk_COperator,
                                   (LPVOID *)&pCOperatorTramp);
      if (st == MH_OK) {
        MH_EnableHook((LPVOID)addrOperator);
        AddScanEntry("COperator (HostIP)", "Network", addrOperator, true,
                     "pattern");
        LOG_OK("[SH] COperator hook: 0x" << std::hex << addrOperator
                                         << " [OK]");
      } else {
        LOG_ERR("[SH] COperator hook hatasi: " << MH_StatusToString(st));
      }
    } else {
      LOG_WARN("[SH] COperator pattern bulunamadi — Host IP calismayacak");
    }
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    LOG_ERR("[SH] Host IP grabber hook'lari CRASH");
  }

  __try {
    // AllowTraits flag adresi
    uintptr_t atPatAddr = PatternProvider::ScanKey("AllowTraits");
    if (PatternScanner::IsValid(atPatAddr)) {
      int rel33 = *(int *)(atPatAddr + 3);
      uintptr_t traitsByteAddr = atPatAddr + 7 + rel33;
      if (traitsByteAddr > g_gameBase && traitsByteAddr < g_gameBase + g_gameSize) {
        g_addr_AllowTraitsFlag = traitsByteAddr;
        LOG_OK("[SH] AllowTraits flag adresi: 0x"
               << std::hex << traitsByteAddr << " (pattern: 0x" << atPatAddr
               << ")");
      } else {
        LOG_WARN("[SH] AllowTraits flag adresi modul sinirlari disinda — atlandi");
      }
    } else {
      LOG_WARN("[SH] AllowTraits pattern bulunamadi");
    }
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    LOG_ERR("[SH] AllowTraits scan CRASH");
  }

  __try {
    uintptr_t pInstAddr = PatternProvider::ScanKey("GameStateInstance");
    if (PatternScanner::IsValid(pInstAddr)) {
      int disp = *(int *)(pInstAddr + 3);
      uintptr_t gsStaticAddr = pInstAddr + 7 + disp;
      if (gsStaticAddr > g_gameBase && gsStaticAddr < g_gameBase + g_gameSize) {
        g_addr_GameStateInstance = gsStaticAddr;
        LOG_OK("[SH] GameState global adresi: 0x"
               << std::hex << gsStaticAddr << " (pattern: 0x" << pInstAddr << ")");
      } else {
        LOG_WARN("[SH] GameState global adresi modul sinirlari disinda — atlandi");
      }
    } else {
      LOG_WARN("[SH] pInstanceAddr pattern bulunamadi — hook fallback kullanilacak");
    }
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    LOG_ERR("[SH] pInstanceAddr scan CRASH");
  }

  InitCommandVtablesViaRTTI();

  // ── Save Transfer (Silver-tarzi TEK hook: LoadSaveGame) ──
  // Eski 4 dusuk-seviye hook bot-kick ile cakisiyordu; save_transfer.cpp
  // artik yalnizca sub_140D8BCE0'i hook'luyor -> cakisma yok.
  __try {
    if (SaveTransfer::Initialize()) {
      AddScanEntry("SaveTransfer", "File Transfer", 0, true, "Pattern");
      LOG_OK("[SaveTransfer] LoadSaveGame hook'u kuruldu");
    } else {
      LOG_WARN("[SaveTransfer] Hook kurulamadi (pattern eslesmemis olabilir)");
    }
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    LOG_ERR("[SaveTransfer] Initialize CRASH");
  }

  g_scanResults.scanComplete = true;
  g_scanResults.lastScanTime = GetTickCount();

  LOG("");
  LOG("============================================");
  LOG("  TARAMA SONUCU: " << std::dec << g_scanResults.foundCount << "/"
                          << g_scanResults.totalCount << " adres bulundu");
  LOG("============================================");

  if (g_scanResults.foundCount == 0) {
    LOG_ERR("HICBIR ADRES BULUNAMADI!");
    LOG_ERR("  - HOI4 versiyonu desteklenmiyor olabilir");
    LOG_ERR("  - Oyun henuz tam yuklenmemis olabilir");
  } else if (g_scanResults.foundCount < g_scanResults.totalCount) {
    LOG_WARN("Bazi adresler bulunamadi");
  } else {
    LOG_OK("TUM ADRESLER BULUNDU!");
  }

  LOG("");
  g_ready = (g_scanResults.foundCount > 0);
  return g_ready;
}

void RescanAll() {
  LOG("");
  LOG(">>> YENIDEN TARAMA BASLATIILIYOR <<<");

  if (pCSessionPostHook)
    MH_DisableHook(pCSessionPostHook);

  if (pCCrashFixFunc)
    MH_DisableHook(pCCrashFixFunc);
  if (pMultiConfigFunc)
    MH_DisableHook(pMultiConfigFunc);
  if (pAddPlayerHook)
    MH_DisableHook(pAddPlayerHook);

  pCSessionPostHook = nullptr;
  pCSessionPostTramp = nullptr;

  pCCrashFixFunc = nullptr;
  pCCrashFixTramp = nullptr;
  pMultiConfigFunc = nullptr;
  pMultiConfigTramp = nullptr;
  pAddPlayerHook = nullptr;
  pAddPlayerTramp = nullptr;
  pGetCCommandFunc = nullptr;
  pSetAIFunc = nullptr;
  pCStartGameCommandFunc = nullptr;

  HookGameFunctions();
  DumpStaticMemory();
}

static void AddStaticEntry(const char *name, uintptr_t addr) {
  if (g_staticDump.count >= MAX_STATIC_ENTRIES)
    return;

  auto &e = g_staticDump.entries[g_staticDump.count];
  e.name = name;
  e.address = addr;
  e.value = 0;
  e.valid = false;

  if (addr != 0) {
    __try {
      e.value = *(uintptr_t *)addr;
      e.valid = true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
      e.valid = false;
    }
  }

  g_staticDump.count++;
}

const StaticMemoryDump &DumpStaticMemory() {
  g_staticDump.count = 0;

  AddStaticEntry("CSessionPost (func)", g_addr_SessionPost);
  AddStaticEntry("CGameStateSetPlayer (func)", g_addr_GameSetPlayer);
  AddStaticEntry("CCrashFix (func)", g_addr_CrashFix);
  AddStaticEntry("MultiplayerConfig (func)", g_addr_MultiConfig);
  AddStaticEntry("GetCCommand (func)", g_addr_GetCCommand);
  AddStaticEntry("SetAI (func)", g_addr_SetAI);
  AddStaticEntry("AddPlayerCommand (func)", g_addr_AddPlayer);

  AddStaticEntry("pCSession (runtime)", (uintptr_t)pCSession);
  AddStaticEntry("pCGameState (runtime)", (uintptr_t)pCGameState);

  AddStaticEntry("hoi4.exe Base", g_gameBase);
  AddStaticEntry("hoi4.exe End", g_gameBase + g_gameSize);

  if (pCSession) {
    __try {
      uintptr_t vtable = *(uintptr_t *)pCSession;
      AddStaticEntry("pCSession->vtable", vtable);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
  }

  if (pCGameState) {
    __try {
      uintptr_t vtable = *(uintptr_t *)pCGameState;
      AddStaticEntry("pCGameState->vtable", vtable);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
  }

  LOG_OK("Statik bellek dokumu: " << std::dec << g_staticDump.count
                                  << " girdi");
  return g_staticDump;
}

bool IsReady() { return g_ready; }
uintptr_t GetBaseAddress() { return g_gameBase; }
uintptr_t GetModuleSize() { return g_gameSize; }
bool IsHost() { return g_isHost; }
bool IsSessionActive() {
  if (!pCSession)
    return false;
  __try {
    uintptr_t vtable = *(volatile uintptr_t *)pCSession;
    if (vtable > g_gameBase && vtable < g_gameBase + g_gameSize) {
      return true;
    } else {
      pCSession = nullptr;
      return false;
    }
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    pCSession = nullptr;
    return false;
  }
}
bool IsGameStateActive() {
  if (!pCGameState)
    return false;
  __try {
    uintptr_t vtable = *(volatile uintptr_t *)pCGameState;
    if (vtable > g_gameBase && vtable < g_gameBase + g_gameSize) {
      return true;
    } else {
      pCGameState = nullptr;
      return false;
    }
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    pCGameState = nullptr;
    return false;
  }
}
uintptr_t GetSessionPointer() { return (uintptr_t)pCSession; }
uintptr_t GetGameStatePointer() { return (uintptr_t)pCGameState; }

const ResolvedAddresses &GetAddressStatus() { return g_addrStatus; }
const ScanResults &GetScanResults() { return g_scanResults; }

bool IsFOWDisabled() { return g_fowDisabled; }
bool IsDebugEnabled() { return g_debugEnabled; }
bool IsAllowTraitsEnabled() { return g_allowTraits; }
bool IsGhostJoinEnabled() { return g_ghostJoin; }

bool SendCrasher(unsigned int crashValue) {
  if (!pCSession) {
    LOG_WARN("Crasher: pCSession = nullptr (ADRES BULUNAMADI - oyuna "
             "girin)");
    return false;
  }
  if (!pGetCCommandFunc || !pCSessionPostTramp) {
    LOG_ERR("Crasher: pGetCCommandFunc/pCSessionPostTramp BULUNAMADI");
    return false;
  }

  if (pCCrashFunc) {
    __try {
      void *cmd = pGetCCommandFunc(48);
      if (cmd) {
        cmd = pCCrashFunc(cmd, crashValue);
        bool result = pCSessionPostTramp(pCSession, (CCommand *)cmd, true);
        LOG_OK("Crasher (" << crashValue << ") gonderildi");
        return result;
      }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
      LOG_ERR("Crasher: CRASH — fallback'a dusulecek");
    }
  }

  // YOL 2: Eski CCrashFix (fallback)
  if (!pCCrashFixTramp) {
    LOG_ERR("Crasher: hicbir crash fonksiyonu yok");
    return false;
  }
  __try {
    CCrash *cmd = (CCrash *)pGetCCommandFunc(48);
    if (!cmd) {
      LOG_ERR("Crasher: GetCCommand null dondu");
      return false;
    }
    cmd = (CCrash *)pCCrashFixTramp(cmd, crashValue);
    bool result = pCSessionPostTramp(pCSession, cmd, true);
    LOG("Crasher (eski CCrashFix, " << crashValue << ") gonderildi");
    return result;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    LOG_ERR("Crasher: CRASH ONLENDI — fonksiyon imzasi uyumsuz olabilir");
    return false;
  }
}

bool EnableAI(int countryTag) {
  // Önce CSession::Post dene (host olarak)
  if (pCSession && pGetCCommandFunc && pSetAIFunc && pCSessionPostTramp) {
    __try {
      int *tagPtr = &countryTag;
      CAiEnableCommand *cmd = (CAiEnableCommand *)pGetCCommandFunc(56);
      if (cmd) {
        cmd = pSetAIFunc(cmd, tagPtr, 2);
        bool result = pCSessionPostTramp(pCSession, cmd, true);
        LOG("AI Enabled (CSession): Tag=" << std::dec << countryTag);
        return result;
      }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
      LOG("EnableAI: CSession yolu basarisiz");
    }
  }

  // Fallback: Statik pointer ile doğrudan yaz
  LOG_ERR("EnableAI: CSession yolu basarisiz (statik offset kaldirildi)");
  return false;
}

bool DisableAI(int countryTag) {
  // Önce CSession::Post dene
  if (pCSession && pGetCCommandFunc && pSetAIFunc && pCSessionPostTramp) {
    __try {
      int *tagPtr = &countryTag;
      CAiEnableCommand *cmd = (CAiEnableCommand *)pGetCCommandFunc(56);
      if (cmd) {
        cmd = pSetAIFunc(cmd, tagPtr, 0);
        bool result = pCSessionPostTramp(pCSession, cmd, true);
        LOG("AI Disabled (CSession): Tag=" << std::dec << countryTag);
        return result;
      }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
      LOG("DisableAI: CSession yolu basarisiz");
    }
  }

  // Fallback: Statik pointer
  LOG_ERR("DisableAI: CSession yolu basarisiz (statik offset kaldirildi)");
  return false;
}


void SetGhostJoin(bool enabled) {
  g_ghostJoin = enabled;
  LOG((enabled ? "Ghost Join: AKTIF" : "Ghost Join: KAPALI"));
}

void SetFakeHost(bool enabled) {
  g_fakeHost = enabled;
  if (enabled) {
    LOG_OK("[FAKE HOST] AKTIF — Oyun seni HOST olarak gorecek!");

    // CSession bellegini modifiye et (sadece bilinen guvenli offset'ler)
    if (pCSession) {
      __try {
        bool *isHost0 = (bool *)((uintptr_t)pCSession +
                                 0x10); // Yeni kesfedilen Asil Host bayragi
        bool *isHost1 = (bool *)((uintptr_t)pCSession + 0x1e);
        bool *isHost2 = (bool *)((uintptr_t)pCSession + 0x1f);

        if (!IsBadWritePtr(isHost0, 1))
          *isHost0 = true;
        if (!IsBadWritePtr(isHost1, 1))
          *isHost1 = true;
        if (!IsBadWritePtr(isHost2, 1))
          *isHost2 = true;

        LOG_OK("[FAKE HOST] CSession IsHost bayraklari (0x10, 0x1e, 0x1f) TRUE "
               "yapildi.");
      } __except (EXCEPTION_EXECUTE_HANDLER) {
        LOG_ERR("[FAKE HOST] CSession bellegi degistirilemedi.");
      }
    }
  } else {
    LOG("[FAKE HOST] KAPALI");
    if (pCSession) {
      __try {
        bool *isHost0 = (bool *)((uintptr_t)pCSession + 0x10);
        bool *isHost1 = (bool *)((uintptr_t)pCSession + 0x1e);
        bool *isHost2 = (bool *)((uintptr_t)pCSession + 0x1f);

        if (!IsBadWritePtr(isHost0, 1))
          *isHost0 = false;
        if (!IsBadWritePtr(isHost1, 1))
          *isHost1 = false;
        if (!IsBadWritePtr(isHost2, 1))
          *isHost2 = false;
        LOG_OK("[FAKE HOST] CSession IsHost bayraklari FALSE yapildi.");
      } __except (EXCEPTION_EXECUTE_HANDLER) {
      }
    }
  }
}

bool IsFakeHost() { return g_fakeHost; }

static int g_kickCmdTypeID = -1;
static bool g_kickTypeScanned = false;

bool KickPlayer(int playerIndex) {
  if (!pCSession) {
    LOG_ERR("[KICK] pCSession null");
    return false;
  }
  if (!pCSessionPostTramp) {
    LOG_ERR("[KICK] CSession::Post hook yok");
    return false;
  }
  if (g_vtable_RemovePlayer == 0) {
    LOG_ERR("[KICK] CRemovePlayerCommand vtable yok");
    return false;
  }

  // YÖNTEM 1: Replay yöntemi (eğer host birisini kicklerse biz de araya
  // kaynarız) Host'un bir sonraki CRemovePlayerCommand'ini yakala ve
  // player index'i değiştir
  g_kickReplayPlayerIndex = playerIndex;
  g_kickReplayPending = true;
  LOG_OK("[KICK] Replay modu aktif. Host birini kicklediginde Player "
         << std::dec << playerIndex << " kicklenecek.");
  LOG("[KICK] Alternatif: CSessionPost ile dogrudan deneniyor...");

  // YÖNTEM 2: Direkt HeapAlloc ile gönder (__try/__except içinde)
  __try {
    CCommand *cmd = nullptr;

    if (pGetCCommandFunc && g_kickCmdTypeID >= 0) {
      cmd = (CCommand *)pGetCCommandFunc(g_kickCmdTypeID);
      if (cmd)
        LOG("[KICK] GetCCommand OK");
    }

    if (!cmd) {
      unsigned char *buf =
          (unsigned char *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, 128);
      if (!buf) {
        LOG_ERR("[KICK] HeapAlloc basarisiz");
        return false;
      }
      *(uintptr_t *)(buf + 0) = g_vtable_RemovePlayer;
      *(unsigned int *)(buf + 12) = 0xFFFFFFFF;
      *(unsigned short *)(buf + 22) = 0xFFFF;
      cmd = (CCommand *)buf;
      LOG("[KICK] HeapAlloc fallback");
    }

    unsigned char *buf = (unsigned char *)cmd;
    *(int *)(buf + 40) = playerIndex;
    *(int *)(buf + 44) = playerIndex;
    *(int *)(buf + 56) = playerIndex;

    LOG("[KICK] playerIndex=" << std::dec << playerIndex);
    bool result = pCSessionPostTramp(pCSession, cmd, true);
    if (result)
      LOG_OK("[KICK] === KOMUT GONDERILDI! ===");
    else
      LOG_ERR("[KICK] CSessionPost false dondu");
    return result;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    LOG_ERR("[KICK] HeapAlloc yontemi CRASH oldu (beklenen). Replay "
            "yontemini "
            "bekleniyor.");
    return false;
  }
}

bool ForceStartGame() {
  if (!pCSession || !pCSessionPostTramp) {
    LOG_ERR("[CMD] Session hook aktif degil");
    return false;
  }

  if (pGetCCommandFunc && pCStartGameCommandFunc) {
    __try {
      void *cmd = pGetCCommandFunc(41); // 41 = StartGame jump-table index
      if (cmd) {
        cmd = pCStartGameCommandFunc(cmd);
        if (cmd) {
          bool result = hk_CSessionPost(pCSession, (CCommand *)cmd, true);
          if (result) {
            LOG_OK("[CMD] CStartGameCommand gonderildi");
            return true;
          }
          LOG_WARN("[CMD] StartGame false dondu, RTTI vtable deneniyor");
        }
      }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
      LOG_ERR("[CMD] StartGame CRASH, RTTI vtable deneniyor");
    }
  }

  if (g_vtable_StartGame == 0) {
    LOG_ERR("[CMD] CStartGameCommand vtable yok ve pattern de yok");
    return false;
  }

  __try {
    unsigned char *buf =
        (unsigned char *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, 256);
    if (!buf) {
      LOG_ERR("[CMD] ForceStartGame HeapAlloc basarisiz");
      return false;
    }

    memset(buf, 0, 256);
    *(uintptr_t *)(buf + 0) = g_vtable_StartGame;
    *(unsigned int *)(buf + 12) = 0xFFFFFFFF;
    *(unsigned short *)(buf + 22) = 0xFFFF;

    CCommand *cmd = (CCommand *)buf;
    bool result = hk_CSessionPost(pCSession, cmd, true);

    if (result)
      LOG_OK("[CMD] === CStartGameCommand (RTTI vtable) GONDERILDI! ===");
    else
      LOG_ERR("[CMD] CStartGameCommand gonderilemedi (her iki yol).");

    return result;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    LOG_ERR("[CMD] ForceStartGame vtable CRASH onlendi (SEH)");
    return false;
  }
}

void ForceDisconnectToMenu() {
  if (!pCSession || !pCSessionPostTramp)
    return;

  uintptr_t vtable = g_vtable_ServerLost;
  if (vtable == 0)
    vtable = g_vtable_ConnectionLost;
  if (vtable == 0)
    vtable = g_vtable_OutOfSync;
  if (vtable == 0)
    vtable = g_vtable_Disconnect;

  if (vtable == 0) {
    LOG_ERR("[CMD] Disconnect vtable (CMD-SPY) henuz bulunamadi, force "
            "disconnect atilamiyor!");
    return;
  }

  __try {
    unsigned char *buf =
        (unsigned char *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, 128);
    if (!buf)
      return;

    *(uintptr_t *)(buf + 0) = vtable;
    *(unsigned int *)(buf + 12) = 0xFFFFFFFF;
    *(unsigned short *)(buf + 22) = 0xFFFF;

    CCommand *cmd = (CCommand *)buf;

    // Izin bayragini ac, ana menuye atilmasini serbest birak
    GameManager::SetAllowNextStateChange(true);

    pCSessionPostTramp(pCSession, cmd, true);
    LOG_OK(
        "[CMD] === Local Disconnect Tetiklendi (Oyun Ana Menuye Atacak) ===");

  } __except (EXCEPTION_EXECUTE_HANDLER) {
    LOG_ERR("[CMD] ForceDisconnectToMenu HATA (SEH)!");
    GameManager::SetAllowNextStateChange(false);
  }

  // Izin bayragini kisa tut (kendi etki edene kadar), __try blogu disinda
  // calistir!
  CreateThread(
      NULL, 0,
      [](LPVOID) -> DWORD {
        Sleep(500);
        GameManager::SetAllowNextStateChange(false);
        return 0;
      },
      NULL, 0, NULL);
}

// Chat 5-saniye limitini kaldirir/geri koyar (sub_141E448D0 -> mov al,1; ret).
void ToggleUnlimitedChat(bool enable) {
  if (g_addr_ChatCooldown == 0) {
    LOG_WARN("[CHAT] Cooldown adresi yok (pattern eslesmedi) - yapilamaz");
    return;
  }
  DWORD oldp;
  __try {
    if (VirtualProtect((void *)g_addr_ChatCooldown, 3, PAGE_EXECUTE_READWRITE,
                       &oldp)) {
      if (enable) {
        unsigned char patch[3] = {0xB0, 0x01, 0xC3}; // mov al,1 ; ret
        memcpy((void *)g_addr_ChatCooldown, patch, 3);
        LOG_OK("[CHAT] Sinirsiz chat ACIK - 5sn limit kaldirildi");
      } else {
        memcpy((void *)g_addr_ChatCooldown, g_chatCooldownOrig, 3);
        LOG("[CHAT] Sinirsiz chat KAPALI");
      }
      VirtualProtect((void *)g_addr_ChatCooldown, 3, oldp, &oldp);
      g_unlimitedChat = enable;
    }
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    LOG_ERR("[CHAT] cooldown patch SEH exception");
  }
}
bool IsUnlimitedChat() { return g_unlimitedChat; }

// ============================================================================
//  DLC KILIDI AC — ISteamApps hook (STEAMAPPS_INTERFACE_VERSION008)
// ----------------------------------------------------------------------------
//  Oyun DLC sahipligini Steam'den sorar: ISteamApps::BIsDlcInstalled(appId)
//  ve bazi DLC'ler icin BIsSubscribedApp(appId). Bunlari hook'layip true
//  dondurunce oyun TUM DLC'leri sahipli sanir. Interface hoi4.exe'de degil
//  steamclient'ta -> vtable'i patch'leriz (008 layout: [6]=BIsSubscribedApp,
//  [7]=BIsDlcInstalled). Hook default KAPALI; g_dlcUnlock ile aninda ac/kapa.
// ============================================================================
typedef bool(__fastcall *fn_BIsDlcInstalled)(void *self, unsigned int appID);
typedef bool(__fastcall *fn_BIsSubscribedApp)(void *self, unsigned int appID);
static fn_BIsDlcInstalled g_origBIsDlcInstalled = nullptr;
static fn_BIsSubscribedApp g_origBIsSubscribedApp = nullptr;
static bool g_dlcUnlock = false;
static bool g_dlcHookInstalled = false;

static bool __fastcall hk_BIsDlcInstalled(void *self, unsigned int appID) {
  if (g_dlcUnlock)
    return true;
  return g_origBIsDlcInstalled ? g_origBIsDlcInstalled(self, appID) : false;
}
static bool __fastcall hk_BIsSubscribedApp(void *self, unsigned int appID) {
  if (g_dlcUnlock)
    return true;
  return g_origBIsSubscribedApp ? g_origBIsSubscribedApp(self, appID) : true;
}

static void PatchSteamAppsVtableSlot(void **vtable, int index, void *hook,
                                     void **ppOrig) {
  __try {
    *ppOrig = vtable[index];
    DWORD oldProt;
    if (VirtualProtect(&vtable[index], sizeof(void *), PAGE_EXECUTE_READWRITE,
                       &oldProt)) {
      vtable[index] = hook;
      VirtualProtect(&vtable[index], sizeof(void *), oldProt, &oldProt);
    }
  } __except (EXCEPTION_EXECUTE_HANDLER) {
  }
}

static void InstallDlcUnlockHook() {
  if (g_dlcHookInstalled)
    return;
  __try {
    HMODULE hApi = GetModuleHandleA("steam_api64.dll");
    if (!hApi)
      return;
    typedef int(*fnGetHUser)();
    typedef void *(*fnFindUI)(int, const char *);
    fnGetHUser getHUser =
        (fnGetHUser)GetProcAddress(hApi, "SteamAPI_GetHSteamUser");
    fnFindUI findUI = (fnFindUI)GetProcAddress(
        hApi, "SteamInternal_FindOrCreateUserInterface");
    if (!getHUser || !findUI)
      return;
    void *steamApps = findUI(getHUser(), "STEAMAPPS_INTERFACE_VERSION008");
    if (!steamApps)
      return;
    void **vtable = *(void ***)steamApps;
    if (!vtable)
      return;
    // 008: [6]=BIsSubscribedApp, [7]=BIsDlcInstalled
    PatchSteamAppsVtableSlot(vtable, 7, (void *)&hk_BIsDlcInstalled,
                             (void **)&g_origBIsDlcInstalled);
    PatchSteamAppsVtableSlot(vtable, 6, (void *)&hk_BIsSubscribedApp,
                             (void **)&g_origBIsSubscribedApp);
    g_dlcHookInstalled = true;
    LOG_OK("[DLC] ISteamApps hook kuruldu (BIsDlcInstalled[7]+BIsSubscribedApp[6])");
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    LOG_ERR("[DLC] hook kurulumu SEH exception");
  }
}

void ToggleDlcUnlock(bool enable) {
  if (enable && !g_dlcHookInstalled)
    InstallDlcUnlockHook();
  g_dlcUnlock = enable;
  LOG_OK("[DLC] Tum DLC kilidi: " << (enable ? "ACIK" : "KAPALI"));
}

bool IsDlcUnlockEnabled() { return g_dlcUnlock; }

// CPlayerLobby ctor hook'u: lobi acilinca chat penceresini otomatik yakalar.
// Tramp'i cagirir (nesneyi kurar), sonra kurulan nesneyi (=a1, return) tutar.
static void *__fastcall hk_PlayerLobbyCtor(void *a1, void *a2) {
  void *r = pLobbyCtorTramp(a1, a2);
  g_chatWindow = r;
  LOG_OK("[CHAT] CPlayerLobby yakalandi: 0x" << std::hex << (uintptr_t)r
         << std::dec << " (ozel chat hazir)");
  return r;
}

// Chat display handler (sub_14185C410) hook'u: oyun HER mesaji gosterirken
// (baskalarinin mesajlari dahil) cagrilir. a1 = O AN aktif CPlayerLobby.
// Bunu yakalayarak g_chatWindow'u TAZE tutariz -> gonderimde dogru+cozulebilir
// kanal (*(a1+88)) ve session (*(a1+80)) kullanilir. Trampolini cagirir.
static void __fastcall hk_ChatDisplay(void *a1, void *a2) {
  if (a1)
    g_chatWindow = a1;
  if (pChatDisplayTramp)
    pChatDisplayTramp(a1, a2);
}

// CSendChatMessage::Execute hook'u. Her chat komutu (kendi + GELEN) burada
// islenir. cmd+0x28 = kanal ref (id+gen). Resolver ile COZULEN bir ref
// yakalayip saklariz; SendCustomChat bunu kullanir -> gecerli komut -> herkes gorur.
static void __fastcall hk_ChatExecute(void *cmd) {
  __try {
    if (cmd) {
      // sub_1422D3420 birden fazla komut tipinde paylasilir; RTTI ile SADECE
      // CSendChatMessage ise DOGRU vtable'i yakala. Boylece GELEN (baskalarinin)
      // mesajlarindan otomatik armlanir -> kullanicinin yazmasi sart degil.
      if (!g_realChatVtable) {
        void *vt = *(void **)cmd;
        char rn[96];
        ResolveRTTIName((uintptr_t)vt, rn, sizeof(rn));
        if (strstr(rn, "CSendChatMessage")) {
          g_realChatVtable = vt;
          unsigned long long r = *(unsigned long long *)((uintptr_t)cmd + 0x28);
          if ((unsigned int)r != 0)
            g_realChatChannelRef = r;
        }
      }
      unsigned long long ref = *(unsigned long long *)((uintptr_t)cmd + 0x28);
      if ((unsigned int)ref != 0 && pRefResolve && pRefResolve(&ref) != 0)
        g_chatChannelRef = ref;
    }
  } __except (EXCEPTION_EXECUTE_HANDLER) {
  }
  if (pChatExecuteTramp)
    pChatExecuteTramp(cmd);
}

// MSVC std::string'i 32 bayta elle kur (SSO <16, degilse heap).
// sub_1422D0610 bunu KOPYALAR (CString copy ctor) -> gecici olabilir.
// Uzun isimde heap sizar (kabul); spam'de kisa metin kullanilir.
struct ChatStdStr {
  char buf[16];
  unsigned long long size;
  unsigned long long cap;
};
static void BuildChatStdStr(ChatStdStr *s, const char *str) {
  memset(s, 0, sizeof(ChatStdStr));
  size_t len = str ? strnlen(str, 4096) : 0;
  if (len <= 15) {
    memcpy(s->buf, str, len);
    s->size = len;
    s->cap = 15;
  } else {
    char *h = (char *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, len + 1);
    if (!h) {
      memcpy(s->buf, str, 15);
      s->size = 15;
      s->cap = 15;
      return;
    }
    memcpy(h, str, len);
    *(char **)s->buf = h;
    s->size = len;
    s->cap = len;
  }
}

// Ozel isim + metin ile chat komutu kurup gonderir.
bool SendCustomChat(const char *name, const char *text) {
  if (!g_chatWindow || !pBuildChatMsg || !pCSession || !pCSessionPostTramp) {
    LOG_WARN("[CHAT] hazir degil: win=" << (g_chatWindow ? "OK" : "YOK")
             << " build=" << (pBuildChatMsg ? "OK" : "YOK")
             << " sess=" << (pCSession ? "OK" : "YOK"));
    return false;
  }
  __try {
    ChatStdStr textCS, nameCS;
    BuildChatStdStr(&textCS, (text && text[0]) ? text : " ");
    BuildChatStdStr(&nameCS, (name && name[0]) ? name : "?");

    // payload (CChatMessage, 80 bayt): metin +8, isim +48
    void *payload = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, 80);
    if (!payload)
      return false;
    pBuildChatMsg(payload, &textCS, &nameCS);

    void *channel = *(void **)((uintptr_t)g_chatWindow + 88);

    // TESHIS: kanal ref-id'si (cmd+40 = *(kanal+8)). Bu deger global ref
    // tablosunda cozulmezse komut GECERSIZ olur -> host dusurur -> kimse gormez.
    unsigned int chanRef = 0xFFFFFFFF;
    __try {
      if (channel) chanRef = *(unsigned int *)((uintptr_t)channel + 8);
    } __except (EXCEPTION_EXECUTE_HANDLER) {}

    // DOGRU vtable oyunun kendi chat komutundan RTTI ile yakalanmis olmali.
    // Yoksa henuz lobide chat aktivitesi olmamis -> gonderme, yereldeki
    // gosterimi yapip cik (biri mesaj atinca yakalanir, sonra calisir).
    if (!g_realChatVtable) {
      if (pChatDisplay)
        pChatDisplay(g_chatWindow, payload);
      LOG_WARN("[CHAT] gercek chat vtable henuz yok -> lobide bir chat mesaji "
               "at/gelsin (RTTI ile otomatik yakalanir), sonra ozel gonder.");
      return true;
    }

    // Kanal ref (id+gen): HER ZAMAN o anki pencerenin kanalindan TAZE al.
    // (Yakalanan deger BASKA ODADA bayat olur -> gecersiz -> crash.) Taze 0
    // ise yedek olarak yakalananlari dene.
    unsigned long long refToUse = 0;
    if (channel) {
      __try {
        refToUse = *(unsigned long long *)((uintptr_t)channel + 8);
      } __except (EXCEPTION_EXECUTE_HANDLER) {
      }
    }
    if (refToUse == 0)
      refToUse = (g_realChatChannelRef != 0) ? g_realChatChannelRef : g_chatChannelRef;

    // komut (CSendChatMessage, 56 bayt) — ctor GUVENILMEZ (imza benzersiz
    // degil), o yuzden ELLE kuruyoruz. Oyunun gercek komutuyla BIREBIR layout:
    //   +0 vtable, +12 = -1 (makineId), +20 = 0xFFFF0000, +40/+44 = kanal ref,
    //   +48 = payload.  (gerisi HEAP_ZERO_MEMORY ile zaten 0)
    void *cmd = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, 56);
    if (!cmd)
      return false;
    *(void **)((uintptr_t)cmd + 0) = g_realChatVtable;
    *(int *)((uintptr_t)cmd + 12) = -1;
    *(unsigned int *)((uintptr_t)cmd + 20) = 0xFFFF0000u;
    *(unsigned long long *)((uintptr_t)cmd + 40) = refToUse;
    *(void **)((uintptr_t)cmd + 48) = payload;
    chanRef = (unsigned int)refToUse;

    // Session'i O ANKI pencereden TAZE al (yakalanan g_realChatSession baska
    // odada BAYAT olur -> post crash). Oyunun kendi chat'i de boyle yapar:
    // *(pencere+80) = oyun-lobi objesi, vtable[17] (offset 136) session'i verir.
    void *session = pCSession;
    void *gameLobby = *(void **)((uintptr_t)g_chatWindow + 80);
    if (gameLobby) {
      void **vt = *(void ***)gameLobby;
      typedef void *(__fastcall * fnGetSess)(void *);
      void *s = ((fnGetSess)vt[17])(gameLobby); // vtable+136 = index 17
      if (s)
        session = s;
    }

    // NOT: payload+40 elle YAZILMAZ (-1 kalir; alici Execute'ta makineId yazar).

    // Aga gonder (baska oyuncular gorsun) - oyunla BIREBIR ayni: ForceSend=0.
    bool ok = pCSessionPostTramp(session, (CCommand *)cmd, false);

    // YEREL GOSTERIM: komut artik AGA duzgun gidiyor -> host echo'su ile senin
    // ekranina da doner (dogal Execute gosterir), tipki normal chat gibi. O
    // yuzden post BASARILIYSA elle GOSTERME (yoksa CIFT gorunur). Sadece post
    // dustuyse (ag yok) fallback olarak elle goster.
    bool shown = false;
    if (!ok && pChatDisplay) {
      pChatDisplay(g_chatWindow, payload);
      shown = true;
    }

    LOG_OK("[CHAT] gonderildi: win=0x" << std::hex << (uintptr_t)g_chatWindow
           << " sess=0x" << (uintptr_t)session
           << " kanal=0x" << (uintptr_t)channel
           << " refId=0x" << chanRef << std::dec
           << " post=" << (ok ? "OK" : "DUSTU")
           << " goster=" << (shown ? "OK" : "YOK") << "  '" << name << ": "
           << text << "'");
    return ok;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    LOG_ERR("[CHAT] SendCustomChat SEH exception");
    return false;
  }
}

bool IsCustomChatReady() { return g_chatWindow != nullptr; }

void ToggleDebug() {
  if (g_addr_DebugFlag != 0) {
    __try {
      if (!IsBadReadPtr((void *)g_addr_DebugFlag, 1)) {
        g_debugEnabled = !g_debugEnabled;
        DWORD oldProtect;
        VirtualProtect((void *)g_addr_DebugFlag, 1, PAGE_READWRITE, &oldProtect);
        *(unsigned char *)g_addr_DebugFlag = g_debugEnabled ? 1 : 0;
        VirtualProtect((void *)g_addr_DebugFlag, 1, oldProtect, &oldProtect);
        LOG_OK("[SH] Debug (pattern): " << (g_debugEnabled ? "ACIK" : "KAPALI"));
        return;
      }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
      LOG_ERR("[SH] Debug flag yazimi CRASH — fallback");
    }
  }
  LOG_ERR("Debug: DebugFlag pattern adresi bulunamadi");
}

bool IsAntiCheatLogBypassEnabled() { return g_antiCheatLogBypass; }

void ToggleHostIPGrabber() {
  g_hostIPGrabberEnabled = !g_hostIPGrabberEnabled;
  LOG_OK("[HOSTIP] Grabber: " << (g_hostIPGrabberEnabled ? "ACIK" : "KAPALI"));
}

bool IsHostIPGrabberEnabled() { return g_hostIPGrabberEnabled; }

const char *GetCurrentHostIP() {
  std::lock_guard<std::mutex> lock(g_hostIPMutex);
  return g_currentHostIP.c_str();
}

void ClearHostIPHistory() {
  std::lock_guard<std::mutex> lock(g_hostIPMutex);
  g_hostIPHistory.clear();
  g_currentHostIP.clear();
  LOG_OK("[HOSTIP] Gecmis temizlendi");
}

int GetHostIPHistoryCount() {
  std::lock_guard<std::mutex> lock(g_hostIPMutex);
  return (int)g_hostIPHistory.size();
}

const char *GetHostIPHistoryAt(int index) {
  std::lock_guard<std::mutex> lock(g_hostIPMutex);
  if (index < 0 || index >= (int)g_hostIPHistory.size()) return "";
  return g_hostIPHistory[index].c_str();
}

void ToggleAllowTraits() {
  g_allowTraits = !g_allowTraits;
  bool written = false;

  if (g_addr_AllowTraitsFlag != 0) {
    __try {
      if (!IsBadReadPtr((void *)g_addr_AllowTraitsFlag, 1)) {
        DWORD oldProtect;
        VirtualProtect((void *)g_addr_AllowTraitsFlag, 1, PAGE_READWRITE, &oldProtect);
        *(unsigned char *)g_addr_AllowTraitsFlag = g_allowTraits ? 1 : 0;
        VirtualProtect((void *)g_addr_AllowTraitsFlag, 1, oldProtect, &oldProtect);
        written = true;
        LOG_OK("[SH] AllowTraits (pattern): " << (g_allowTraits ? "ACIK" : "KAPALI"));
      }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
      LOG_ERR("[SH] AllowTraits flag yazimi CRASH — fallback");
    }
  }

  if (!written) {
    LOG_ERR("AllowTraits: pattern adresi bulunamadi");
  }
  if (written && g_addr_AllowTraitsFlag == 0) {
    LOG((g_allowTraits ? "AllowTraits: ACIK" : "AllowTraits: KAPALI"));
  }
}

void ToggleInstantBuild() {
  g_instantBuild = !g_instantBuild;

  // Eğer pCSession ve CCommand zinciri çalışıyorsa, komut gönder
  if (pCSession && pGetCCommandFunc && pCSessionPostTramp) {
    // GetCCommand ile boş bir komut oluştur ve gönder
    // ic toggle olarak çalışır
    CCommand *cmd = (CCommand *)pGetCCommandFunc(48);
    if (cmd) {
      // CCommand'ın vtable'ını InstantBuild handler'ına yönlendir
      // Bu basit bir yaklaşım, doğrudan bellek yazma
      pCSessionPostTramp(pCSession, cmd, true);
    }
  }

  LOG((g_instantBuild ? "InstantBuild: ACIK" : "InstantBuild: KAPALI"));
}

bool IsInstantBuildEnabled() { return g_instantBuild; }

bool ChangeSpeed(int delta) {
  if (!pCSession || !pCSessionPostTramp) {
    LOG_WARN("ChangeSpeed: pCSession veya pCSessionPostTramp null");
    return false;
  }

  if (delta > 0 && pCIncreaseSpeedFunc && pGetCCommandFunc) {
    __try {
      void *cmd = pGetCCommandFunc(48); // Index 48 = CGameSpeed
      if (cmd) {
        cmd = pCIncreaseSpeedFunc(cmd);
        SetSpeedBypass();
        bool result = hk_CSessionPost(pCSession, (CCommand *)cmd, true);
        LOG_OK("[CMD] CIncreaseSpeed gonderildi");
        return result;
      }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
      LOG_ERR("[CMD] CIncreaseSpeed CRASH — vtable fallback");
    }
  }
  uintptr_t vtable =
      (delta > 0) ? g_vtable_IncreaseSpeed : g_vtable_DecreaseSpeed;
  if (vtable == 0) {
    LOG_ERR("[CMD] Speed vtable yok (RTTI veya CMD-SPY bekle)");
    return false;
  }

  __try {
    // Asynchronous queue icin HeapAlloc
    unsigned char *buf =
        (unsigned char *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, 256);
    if (!buf) {
      LOG_ERR("[CMD] ChangeSpeed HeapAlloc basarisiz");
      return false;
    }

    memset(buf, 0, 256);

    *(uintptr_t *)(buf + 0) = vtable;
    *(unsigned int *)(buf + 12) = 0;
    *(unsigned short *)(buf + 22) = 0;

    SetSpeedBypass();

    CCommand *cmd = (CCommand *)buf;
    bool result = hk_CSessionPost(pCSession, cmd, true);

    if (result)
      LOG_OK("[CMD] " << (delta > 0 ? "CIncreaseGameSpeed" : "CDecreaseGameSpeed") << " gonderildi");
    else
      LOG_ERR("[CMD] Speed gonderilemedi.");

    return result;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    LOG_ERR("[CMD] ChangeSpeed CRASH (SEH)");
    return false;
  }
}

bool PauseGameCmd() {
  if (!pCSession || !pCSessionPostTramp) {
    LOG_WARN("[CMD] PauseGame: pCSession veya pCSessionPostTramp null");
    return false;
  }

  __try {
    if (pCPauseGameFunc && pGetCCommandFunc) {
      void *cmd = pGetCCommandFunc(88);
      if (cmd) {
        // CPauseGameFunc(cmd, arg2, arg3) -> arg3 is probably 1 for Pause
        cmd = pCPauseGameFunc(cmd, 0, 1);
        bool result = pCSessionPostTramp(pCSession, (CCommand *)cmd, true);
        LOG_OK("[CMD] === PauseGame (Constructor) GONDERILDI! ===");
        return result;
      }
    }

    if (g_vtable_PauseGame == 0) {
      LOG_ERR("[CMD] CPauseGame vtable yok (RTTI veya CMD-SPY bekle)");
      return false;
    }

    // CMD-SPY Fallback
    unsigned char *buf =
        (unsigned char *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, 256);
    if (!buf) {
      return false;
    }

    memset(buf, 0, 256);
    *(uintptr_t *)(buf + 0) = g_vtable_PauseGame;
    *(unsigned int *)(buf + 12) = 0;
    *(unsigned short *)(buf + 22) = 0;

    const char *pauseName = "SchweizHook";
    if (bCustomInGameNameEnabled && strlen(szCustomInGameName) > 0) {
      pauseName = szCustomInGameName;
    }

    size_t nameLen = strlen(pauseName);
    if (nameLen > 0) {
      if (nameLen < 15) {
        strncpy((char *)(buf + 40), pauseName, 15);
        *(size_t *)(buf + 56) = nameLen;
        *(size_t *)(buf + 64) = 15;
      } else {
        char *heapStr =
            (char *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, nameLen + 1);
        if (heapStr) {
          strcpy(heapStr, pauseName);
          *(char **)(buf + 40) = heapStr;
          *(size_t *)(buf + 56) = nameLen;
          *(size_t *)(buf + 64) = nameLen + 10;
        }
      }
    }

    CCommand *cmd = (CCommand *)buf;
    bool result = hk_CSessionPost(pCSession, cmd, true);

    if (result)
      LOG_OK("[CMD] === CPauseGame (VTable) GONDERILDI! ===");
    else
      LOG_ERR("[CMD] CPauseGame gonderilemedi.");

    return result;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    LOG_ERR("[CMD] PauseGame CRASH (SEH)");
    return false;
  }
}

bool SendDesyncEmote() {
  if (!pCSession || !pCSessionPostTramp) {
    LOG_WARN("[CMD] DesyncEmote: pCSession veya pCSessionPostTramp null");
    return false;
  }

  if (g_vtable_OutOfSync == 0) {
    LOG_ERR("[CMD] CClientOutOfSyncCommand vtable yok (RTTI "
            "veya CMD-SPY bekle)");
    return false;
  }

  bool anySuccess = false;
  // 10 adet OOS paketi ardarda firlatarak Host'u garantili Desync'e
  // sokuyoruz
  for (int i = 0; i < 10; i++) {
    __try {
      unsigned char *buf =
          (unsigned char *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, 256);
      if (!buf)
        continue;

      *(uintptr_t *)(buf + 0) = g_vtable_OutOfSync;
      *(unsigned int *)(buf + 12) = 0xFFFFFFFF;
      *(unsigned short *)(buf + 22) = 0xFFFF;

      // Rastgele checksum'lar uydurarak her paketi farkli yapiyoruz
      *(unsigned int *)(buf + 40) = 0xDEADBEEF + i;
      *(unsigned int *)(buf + 44) = 0x1337C0DE ^ (i * 0x11111111);
      *(unsigned int *)(buf + 48) = 0xCAFEBABE + i;
      *(unsigned int *)(buf + 52) = 0xBAADF00D;

      if (pCSessionPostTramp(pCSession, (CCommand *)buf, true))
        anySuccess = true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
      continue; // Hata olursa digerlerine devam et
    }
  }

  if (anySuccess)
    LOG_OK("[CMD] === DESYNC TSUNAMI (10x CClientOutOfSync) "
           "GONDERILDI! ===");
  else
    LOG_ERR("[CMD] DESYNC gonderilemedi.");

  return anySuccess;
}

bool ForceHotJoinBypass() {
  if (g_gameBase == 0) {
    LOG_WARN("[CMD] HotJoinBypass: gameBase 0");
    return false;
  }

  bool anyOk = false;

  if (!IsSessionActive() || !pCSessionPostTramp) {
    LOG_WARN("[CMD] HotJoinBypass: Session aktif degil (paket gonderilemez)");
    return g_hotjoinPatched; // Patch basarili olduysa true don
  }

  // 1) SetCoopHotJoinOptions
  if (g_vtable_SetHotJoin != 0) {
    for (int pID = 0; pID < 3; pID++) {
      __try {
        unsigned char *buf =
            (unsigned char *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, 256);
        if (!buf)
          continue;

        *(uintptr_t *)(buf + 0) = g_vtable_SetHotJoin;
        *(unsigned int *)(buf + 12) = 0xFFFFFFFF;
        *(unsigned short *)(buf + 22) = 0xFFFF;
        *(int32_t *)(buf + 24) = pID; // Player slot
        *(int32_t *)(buf + 28) = -1;  // Country

        if (pCSessionPostTramp(pCSession, (CCommand *)buf, true))
          anyOk = true;
      } __except (EXCEPTION_EXECUTE_HANDLER) {
        continue;
      }
    }
  }

  // 2) CReopenLobbyCommand (RTTI ile cozulur)
  if (g_vtable_ReopenLobby != 0) {
    __try {
      unsigned char *buf =
          (unsigned char *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, 256);
      if (buf) {
        *(uintptr_t *)(buf + 0) = g_vtable_ReopenLobby;
        *(unsigned int *)(buf + 12) = 0xFFFFFFFF;
        *(unsigned short *)(buf + 22) = 0xFFFF;
        if (pCSessionPostTramp(pCSession, (CCommand *)buf, true))
          anyOk = true;
      }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
  }

  // 3) CRequestGameStateSynchCommand (pattern/RTTI ile cozulur)
  uintptr_t vtable_ReqSync = g_reqSyncVtable ? g_reqSyncVtable : g_vtable_ReqSyncRTTI;
  if (vtable_ReqSync != 0) {
    __try {
      unsigned char *buf =
          (unsigned char *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, 256);
      if (buf) {
        *(uintptr_t *)(buf + 0) = vtable_ReqSync;
        *(unsigned int *)(buf + 12) = 0xFFFFFFFF;
        *(unsigned short *)(buf + 22) = 0xFFFF;
        if (pCSessionPostTramp(pCSession, (CCommand *)buf, true))
          anyOk = true;
      }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
  }

  return anyOk || g_hotjoinPatched;
}

bool SendReopenLobbyCommand() {
  if (!IsSessionActive() || !pCSessionPostTramp || !pCSession) {
    LOG_WARN("[REOPEN] Session aktif degil");
    return false;
  }
  if (g_vtable_ReopenLobby == 0) {
    LOG_WARN("[REOPEN] vtable RTTI ile cozulemedi");
    return false;
  }
  uintptr_t vtable_ReopenLobby = g_vtable_ReopenLobby;
  __try {
    unsigned char *buf =
        (unsigned char *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, 256);
    if (!buf) return false;
    *(uintptr_t *)(buf + 0) = vtable_ReopenLobby;
    *(unsigned int *)(buf + 12) = 0xFFFFFFFF;
    *(unsigned short *)(buf + 22) = 0xFFFF;
    bool ok = pCSessionPostTramp(pCSession, (CCommand *)buf, true);
    LOG_OK("[REOPEN] CReopenLobbyCommand gonderildi (ok=" << ok << ")");
    return ok;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    LOG_ERR("[REOPEN] SEH exception");
  }
  return false;
}

bool SendRequestGameStateSync() {
  if (!IsSessionActive() || !pCSessionPostTramp || !pCSession) {
    LOG_WARN("[REQSYNC] Session aktif degil");
    return false;
  }
  // --- 1) Tercih edilen yol: oyunun kendi fabrikasini cagir ---
  // Butun alanlari (blob init dahil) oyun kendi kurar, yanlis kurma riski yok.
  if (pReqGameStateSyncCtor) {
    bool ok = false;
    void *cmd = nullptr;
    __try {
      cmd = pReqGameStateSyncCtor();
      if (cmd) ok = pCSessionPostTramp(pCSession, (CCommand *)cmd, true);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
      ok = false;
    }
    if (cmd == nullptr) {
      LOG_ERR("[REQSYNC] ctor nullptr dondu");
      return false;
    }
    // Spam modunda her gonderimi loglamak konsolu boguyor.
    if (!g_reqSyncQuiet)
      LOG_OK("[REQSYNC] ctor ile gonderildi (ok=" << ok << ")");
    return ok;
  }

  // --- 2) Yedek: elle kur ---
  // Vtable imzadan turetilen deger; hardcoded adres kullanilmiyor.
  if (g_reqSyncVtable == 0) {
    LOG_WARN("[REQSYNC] vtable cozulemedi (imza eslesmedi)");
    return false;
  }
  size_t sz = (g_reqSyncSize > 0) ? (size_t)g_reqSyncSize : 64;
  __try {
    unsigned char *buf =
        (unsigned char *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sz);
    if (!buf) return false;
    // Fabrikanin yazdigi alanlar (IDA: sub_140DD2C40):
    *(uintptr_t *)(buf + 0) = g_reqSyncVtable;
    *(unsigned int *)(buf + 12) = 0xFFFFFFFF;
    *(unsigned int *)(buf + 20) = 0xFFFF0000; // eskiden +22'ye WORD yaziliyordu
    bool ok = pCSessionPostTramp(pCSession, (CCommand *)buf, true);
    LOG_OK("[REQSYNC] elle kurulup gonderildi (ok=" << ok << ")");
    return ok;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    LOG_ERR("[REQSYNC] SEH exception");
  }
  return false;
}

bool RuinSaveGame() {
  if (!IsSessionActive() || !pCSessionPostTramp) {
    LOG_WARN("[CMD] RuinSave: Session aktif degil");
    return false;
  }
  bool anyOk = false;

  // 1) SetRandomSeed (Seed'i 0xDEADBEEF yap)
  uintptr_t vtable_SetRandomSeed = g_vtable_SetRandomSeed;
  if (vtable_SetRandomSeed != 0) __try {
    unsigned char *buf = new unsigned char[256];
    if (buf) {
      memset(buf, 0, 256);
      *(uintptr_t *)(buf + 0) = vtable_SetRandomSeed;
      *(unsigned int *)(buf + 12) = 0;
      *(unsigned short *)(buf + 22) = 0;
      *(unsigned int *)(buf + 24) = 0xDEADBEEF;
      if (hk_CSessionPost(pCSession, (CCommand *)buf, true))
        anyOk = true;
    }
  } __except (EXCEPTION_EXECUTE_HANDLER) {
  }

  // 2) SetGameUniqueId (ID'yi boz)
  uintptr_t vtable_SetGameUniqueId = g_vtable_SetGameUniqueId;
  if (vtable_SetGameUniqueId != 0) __try {
    unsigned char *buf = new unsigned char[256];
    if (buf) {
      memset(buf, 0, 256);
      *(uintptr_t *)(buf + 0) = vtable_SetGameUniqueId;
      *(unsigned int *)(buf + 12) = 0;
      *(unsigned short *)(buf + 22) = 0;
      static char evilId[] = "CORRUPTED_GAME_ID";
      *(char **)(buf + 40) = evilId;
      if (hk_CSessionPost(pCSession, (CCommand *)buf, true))
        anyOk = true;
    }
  } __except (EXCEPTION_EXECUTE_HANDLER) {
  }

  // 3) SetDLCsCommand (DLC Listesini Bosalt/Boz)
  uintptr_t vtable_SetDLCsCommand = g_vtable_SetDLCsCommand;
  if (vtable_SetDLCsCommand != 0) __try {
    unsigned char *buf = new unsigned char[256];
    if (buf) {
      memset(buf, 0, 256);
      *(uintptr_t *)(buf + 0) = vtable_SetDLCsCommand;
      *(unsigned int *)(buf + 12) = 0; // Host Player ID
      *(unsigned short *)(buf + 22) = 0;
      if (hk_CSessionPost(pCSession, (CCommand *)buf, true))
        anyOk = true;
    }
  } __except (EXCEPTION_EXECUTE_HANDLER) {
  }

  if (anyOk) {
    LOG_OK("[NET] 💣 Ruin Save & Game (RandomSeed + UniqueId + DLCs) "
           "firlatildi!");
  }
  return anyOk;
}


// g_hotjoinBypass artik dosyanin ustunde tanimli (satir ~50)
void ToggleHotJoinBypass() {
  g_hotjoinBypass = !g_hotjoinBypass;

  LOG((g_hotjoinBypass ? "HotJoin Bypass: ACIK" : "HotJoin Bypass: KAPALI"));
}
bool IsHotJoinBypassEnabled() { return g_hotjoinBypass; }

void ToggleInfinitePause() {
  g_infinitePause = !g_infinitePause;
  if (g_infinitePause) {
    g_pauseBypassOnce = true; // Hook'un ilk pause komutumuzu gecirmesi icin
  }
  LOG((g_infinitePause ? "Infinite Pause: ACIK" : "Infinite Pause: KAPALI"));
}

void SetPauseBypass() { g_pauseBypassOnce = true; }
void SetSpeedBypass() { g_speedBypassOnce = true; }

bool IsInfinitePauseEnabled() { return g_infinitePause; }

// Guest Time Lock: Oyun hizini slider'a tam isabetle kilitler.
// - Eger g_actualGameSpeed secilen degerden farkliysa aninda duzeltir.
// - Pause durumunu sadece gerektiginde degistirir (0 ise pause, degilse
// unpause).
// ── Odul kuyrugu (iste-ve-bekle) ────────────────────────────────────────
// Kullanici butona basinca kuyruga BIR odul eklenir. Sonraki haber event'i
// geldiginde o event tasiyici olarak kullanilir, odul gonderilir ve kuyruk
// bir azalir. Tekrar odul isteniyorsa butona tekrar basilir.
//
// Surekli acik bir "otomatik mod" degil: her odul acikca talep edilir.
// Boylece PP durduk yere firlamaz ve MP'de goze batmaz.
int g_rewardQueueCount = 0; // kac odul bekliyor
char g_autoRewardEventId[96] = "generic.1012";
int g_autoRewardOption = 0;
int g_autoRewardTag = 0; // 0 -> kendi tag'imiz
int g_autoRewardSent = 0;

// Ayni tasiyiciyi iki kez kullanmayiz; her talep ayri bir event bekler.
static std::vector<int> g_autoUsedKeys;
static DWORD g_autoLastScanTime = 0;

void RequestReward(const char *eventId, int optionIndex, int targetTag) {
  if (eventId && *eventId) {
    strncpy(g_autoRewardEventId, eventId, sizeof(g_autoRewardEventId) - 1);
    g_autoRewardEventId[sizeof(g_autoRewardEventId) - 1] = '\0';
  }
  g_autoRewardOption = optionIndex;
  g_autoRewardTag = targetTag;
  g_rewardQueueCount++;
  LOG_OK("[ODUL] Talep alindi: " << g_autoRewardEventId << " opt="
         << optionIndex << " -> kuyruk=" << g_rewardQueueCount);
}

void CancelRewardQueue() {
  g_rewardQueueCount = 0;
  LOG("[ODUL] Kuyruk temizlendi");
}

int GetRewardQueueCount() { return g_rewardQueueCount; }
int GetRewardSentCount() { return g_autoRewardSent; }

static void AutoMpRewardTick() {
  if (g_rewardQueueCount <= 0)
    return;

  DWORD now = GetTickCount();
  if (now - g_autoLastScanTime < 400) // her karede taramaya gerek yok
    return;
  g_autoLastScanTime = now;

  if (!IsEventSystemReady())
    return;

  auto list = GetPendingEvents();
  if (list.empty()) {
    // Liste bosaldi: eski key kayitlari anlamsiz, birikmesinler.
    g_autoUsedKeys.clear();
    return;
  }

  // Artik var olmayan key'leri kayittan dus.
  for (size_t i = 0; i < g_autoUsedKeys.size();) {
    bool stillThere = false;
    for (const auto &e : list)
      if (e.key == g_autoUsedKeys[i]) {
        stillThere = true;
        break;
      }
    if (stillThere)
      ++i;
    else
      g_autoUsedKeys.erase(g_autoUsedKeys.begin() + i);
  }

  for (const auto &e : list) {
    bool used = false;
    for (int k : g_autoUsedKeys)
      if (k == e.key) {
        used = true;
        break;
      }
    if (used)
      continue;

    void *reward = LookupEventByName(g_autoRewardEventId);
    if (!reward) {
      LOG_ERR("[ODUL] Event bulunamadi: " << g_autoRewardEventId
              << " - kuyruk iptal edildi");
      g_rewardQueueCount = 0;
      return;
    }

    int tag = (g_autoRewardTag > 0) ? g_autoRewardTag : GetDetectedTag();
    g_autoUsedKeys.push_back(e.key);

    if (SelectEventOption(e.key, g_autoRewardOption, tag, reward)) {
      g_rewardQueueCount--;
      g_autoRewardSent++;
      LOG_OK("[ODUL] tasiyici key=" << e.key << " ile "
             << g_autoRewardEventId << " gonderildi (kalan kuyruk="
             << g_rewardQueueCount << ")");
    } else {
      LOG_WARN("[ODUL] key=" << e.key << " tasiyici olarak reddedildi, "
               "sonraki event beklenecek");
    }
    break; // tur basina tek gonderim
  }
}

// ---------------------------------------------------------------------------
//  RESYNC SPAM
// ---------------------------------------------------------------------------
//  CRequestGameStateSynchCommand lockstep'te HER istemcide calisir
//  (IDA: sub_140DD4B50). Checksum tutarsa "Resync" bildirimi uretir
//  (sub_141986850), tutmazsa durum transferi zinciri baslar.
//
//  Execute'un kapilari (olcumle dogrulandi):
//    - gamestate + 2617 == 1   -> oyun BASLAMIS olmali (lobide 0, oyunda 1)
//    - calistiran makine host OLMAMALI (kayit+152 != 1)
//  Yani bu ozellik sadece OYUN ICINDE ve istemciyken anlamli.
static bool g_resyncSpam = false;
static int g_resyncSpamIntervalMs = 300;
static int g_resyncSpamSent = 0;
static DWORD g_resyncLastTick = 0;

void ToggleResyncSpam(bool enable) {
  g_resyncSpam = enable;
  if (enable) {
    g_resyncSpamSent = 0;
    LOG_OK("[RESYNC-SPAM] ACIK (aralik=" << g_resyncSpamIntervalMs << " ms)");
  } else {
    LOG("[RESYNC-SPAM] KAPALI (toplam " << g_resyncSpamSent << " gonderildi)");
  }
}
bool IsResyncSpamEnabled() { return g_resyncSpam; }
int GetResyncSpamSent() { return g_resyncSpamSent; }
void SetResyncSpamInterval(int ms) {
  if (ms < 50) ms = 50;
  if (ms > 5000) ms = 5000;
  g_resyncSpamIntervalMs = ms;
}
int GetResyncSpamInterval() { return g_resyncSpamIntervalMs; }

static void ResyncSpamTick() {
  if (!g_resyncSpam)
    return;

  DWORD now = GetTickCount();
  if (now - g_resyncLastTick < (DWORD)g_resyncSpamIntervalMs)
    return;
  g_resyncLastTick = now;

  if (!IsSessionActive())
    return;

  g_reqSyncQuiet = true;
  bool ok = SendRequestGameStateSync();
  g_reqSyncQuiet = false;

  if (ok) {
    g_resyncSpamSent++;
    // 20 gonderimde bir haber ver, akisi bogmadan.
    if ((g_resyncSpamSent % 20) == 0)
      LOG("[RESYNC-SPAM] " << g_resyncSpamSent << " gonderildi");
  }
}

void OnFrameTick() {
  AutoMpRewardTick();
  ResyncSpamTick();

  if (!g_forceTimeLock)
    return;

  static DWORD lastTick = 0;
  DWORD now = GetTickCount();
  if (now - lastTick < 250)
    return;
  lastTick = now;

  // === HER ZAMAN DURDURMA SPAMI (Ağ Spamı) ===
  // Bu sürekli pause/unpause spamı oyun motorunu manipüle ederek zamanı
  // kilitler.
  if (g_vtable_PauseGame != 0) {
    SetPauseBypass();
    PauseGameCmd();
  }

  if (g_targetSpeed == 0)
    return;

  // === HIZ EŞİTLEME DÖNGÜSÜ ===
  // g_actualGameSpeed degiskeni ChangeSpeed cagirildikca aninda güncellenir.
  int loopGuard = 0;
  while (g_actualGameSpeed < g_targetSpeed && loopGuard < 5) {
    if (g_vtable_IncreaseSpeed == 0)
      break;
    SetSpeedBypass();
    ChangeSpeed(1);
    loopGuard++;
  }

  loopGuard = 0;
  while (g_actualGameSpeed > g_targetSpeed && loopGuard < 5) {
    if (g_vtable_DecreaseSpeed == 0)
      break;
    SetSpeedBypass();
    ChangeSpeed(-1);
    loopGuard++;
  }
}

char g_fakePlayerPrefix[128] = "null";
static std::atomic<int> g_fakePlayerId{9000};
static std::mutex g_fakePlayerMutex;

char g_fakeBotName[128] = "SchweizHook";
int  g_fakeBotTargetID = 2;

static std::mutex g_lobbyPlayersMutex;
static std::vector<LobbyPlayer> g_lobbyPlayersList;

static void LobbyPlayers_AddOrUpdate(int mid, const char* name) {
    std::lock_guard<std::mutex> lk(g_lobbyPlayersMutex);
    for (auto& p : g_lobbyPlayersList) {
        if (p.machineId == mid) {
            // Ismi sadece "?" ise ve gelen isim geçerliyse guncelle
            if (name && name[0] && strcmp(name, "?") != 0 &&
                strcmp(p.name, "?") == 0) {
                strncpy_s(p.name, name, 63);
                p.name[63] = 0;
            }
            return;
        }
    }
    LobbyPlayer lp{};
    lp.machineId = mid;
    strncpy_s(lp.name, (name && name[0]) ? name : "?", 63);
    lp.name[63] = 0;
    g_lobbyPlayersList.push_back(lp);
}

std::vector<LobbyPlayer> GetLobbyPlayers() {
    std::lock_guard<std::mutex> lk(g_lobbyPlayersMutex);
    return g_lobbyPlayersList;
}

void ClearLobbyPlayers() {
    std::lock_guard<std::mutex> lk(g_lobbyPlayersMutex);
    g_lobbyPlayersList.clear();
}
static std::atomic<bool> g_fakeFloodActive{false};
static std::atomic<int>  g_fakeFloodDone{0};
static std::atomic<int>  g_fakeFloodTarget{0};

extern void*   g_capturedProfile_a4;
extern __int64 g_capturedSteamProfile_a7;
extern void*   g_capturedUserCString_a2;
extern void*   g_capturedNameCString_a3;

static bool AddFakePlayerImpl(int myId) {
  if (!g_capturedProfile_a4 || !g_capturedUserCString_a2 ||
      !g_capturedNameCString_a3) {
    LOG_WARN("[FAKE-V4] Pointer'lar yakalanmadi — LOBIYE GIRIP CIKMAN LAZIM");
    return false;
  }
  if (!pAddPlayerTramp || !pCSession || !pCSessionPostTramp) return false;

  __try {
    unsigned char *newCmd =
        (unsigned char *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, 256);
    if (!newCmd) return false;

    char nameBuf[160] = {0};
    _snprintf_s(nameBuf, sizeof(nameBuf), _TRUNCATE, "%s_%d",
                g_fakePlayerPrefix, myId);
    int uniqueId = 10000 + myId;
    size_t nameLen = strnlen(nameBuf, sizeof(nameBuf) - 1);

    // MSVC std::string layout — SSO (<16) veya LONG (>=16)
    struct FakeCString {
      union { char sso[16]; char *heapPtr; };
      uint64_t length;
      uint64_t capacity;
      char padding[32];
    };
    FakeCString fakeUser = {}, fakeName = {};
    if (g_capturedUserCString_a2) memcpy(&fakeUser, g_capturedUserCString_a2, sizeof(FakeCString));
    if (g_capturedNameCString_a3) memcpy(&fakeName, g_capturedNameCString_a3, sizeof(FakeCString));

    char* heapUser = nullptr; char* heapName = nullptr;
    if (nameLen <= 15) {
      memset(fakeUser.sso, 0, 16); memset(fakeName.sso, 0, 16);
      memcpy(fakeUser.sso, nameBuf, nameLen);
      memcpy(fakeName.sso, nameBuf, nameLen);
      fakeUser.length = nameLen; fakeName.length = nameLen;
      fakeUser.capacity = 15;    fakeName.capacity = 15;
    } else {
      heapUser = (char*)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, nameLen + 1);
      heapName = (char*)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, nameLen + 1);
      if (!heapUser || !heapName) {
        if (heapUser) HeapFree(GetProcessHeap(), 0, heapUser);
        if (heapName) HeapFree(GetProcessHeap(), 0, heapName);
        HeapFree(GetProcessHeap(), 0, newCmd);
        return false;
      }
      memcpy(heapUser, nameBuf, nameLen);
      memcpy(heapName, nameBuf, nameLen);
      fakeUser.heapPtr = heapUser; fakeName.heapPtr = heapName;
      fakeUser.length = nameLen;   fakeName.length = nameLen;
      fakeUser.capacity = nameLen; fakeName.capacity = nameLen;
    }

    pAddPlayerTramp(newCmd, &fakeUser, &fakeName,
                    g_capturedProfile_a4, uniqueId, false,
                    g_capturedSteamProfile_a7);
    pCSessionPostTramp(pCSession, (CCommand *)newCmd, true);

    LOG_OK("[FAKE-V4] " << nameBuf << " (uniqueID=" << uniqueId << ")");
    return true;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    LOG_ERR("[FAKE-V4] SEH exception");
  }
  return false;
}

bool AddFakePlayer() {
  if (!pCSession || !pCSessionPostTramp) return false;
  std::lock_guard<std::mutex> lock(g_fakePlayerMutex);
  return AddFakePlayerImpl(g_fakePlayerId.fetch_add(1));
}

static void ManualSetCString_BotKick(unsigned char* buf, const char* str) {
  memset(buf, 0, 64);
  size_t len = strnlen(str, 126);
  if (len <= 15) {
    // SSO mode
    memcpy(buf, str, len);
    buf[len] = 0;
    *(size_t*)(buf + 16) = len; // _Mysize
    *(size_t*)(buf + 24) = 15;  // _Myres (SSO marker)
  } else {
    // LONG mode: heap CString (123+ char uzun isim destegi).
    // Not: loop spam'de her cagri heap birakir (flood ile ayni davranis).
    char* heap = (char*)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, len + 1);
    if (!heap) { // fallback: SSO'ya kirp
      memcpy(buf, str, 15); buf[15] = 0;
      *(size_t*)(buf + 16) = 15; *(size_t*)(buf + 24) = 15;
      return;
    }
    memcpy(heap, str, len);
    *(char**)(buf + 0)  = heap;  // _Bx.heapPtr
    *(size_t*)(buf + 16) = len;  // _Mysize
    *(size_t*)(buf + 24) = len;  // _Myres (>=16 => LONG mode)
  }
}

static bool PerformFakeBotKickImpl(int targetMachineID, const char* botName) {
  __try {
    alignas(16) static unsigned char s_userCS[64] = {0};
    alignas(16) static unsigned char s_nameCS[64] = {0};
    // DIKKAT: AddPlayer ctor (sub_141983930) 7. argumani (social id)
    // sub_140DAF1D0'a veriyor; o fonksiyon buffer'dan +8/+24/+32/+44 okuyor
    // (en az 48 bayt). Eski [4]=32B / [8]=32B COK KUCUKTU -> +32/+44 buffer
    // DISINDAN cop okuyor, v5!=0 olunca a2+24'u pointer sanip dereference
    // ediyor -> SEH crash. Buffer'lari genisletip sifirliyoruz -> v5=0 ->
    // riskli dongu atlanir. (SaveTransfer'in static'leri .bss'i kaydirdigi
    // icin cop bazen 0 bazen degildi -> "SaveTransfer bozuyor" yanilgisi.)
    static DWORD    s_profileBuffer[32]  = {0}; // 128B
    static __int64  s_socialIdBuffer[16] = {0}; // 128B (>=48 sart)

    const char* useName = (botName && botName[0]) ? botName : "SchweizHook";
    ManualSetCString_BotKick(s_userCS, useName);
    ManualSetCString_BotKick(s_nameCS, useName);

    // Fresh command buffer
    unsigned char* newCmd =
        (unsigned char*)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, 256);
    if (!newCmd) return false;

    pAddPlayerTramp(newCmd,
                    (void*)s_userCS,
                    (void*)s_nameCS,
                    (void*)s_profileBuffer,
                    targetMachineID,
                    true,
                    (__int64)s_socialIdBuffer);

    pCSessionPostTramp(pCSession, (CCommand*)newCmd, true);

    LOG_OK("[BOT-KICK] AddPlayer(hotjoin=1) gonderildi: ID="
           << targetMachineID << " Name=" << useName);
    return true;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    LOG_ERR("[BOT-KICK] SEH exception");
  }
  return false;
}

bool PerformFakeBotKick(int targetMachineID, const char* botName) {
  if (!pAddPlayerTramp || !pCSession || !pCSessionPostTramp) {
    LOG_WARN("[BOT-KICK] Hook'lar hazir degil (lobide olduğundan emin ol)");
    return false;
  }
  std::lock_guard<std::mutex> lock(g_fakePlayerMutex);
  return PerformFakeBotKickImpl(targetMachineID, botName);
}

static bool g_kickBanVisibleForced = false;

bool ForceKickBanVisible() {
  if (g_kickBanVisibleForced) {
    LOG_WARN("[KICK-BAN] Zaten uygulandi");
    return true;
  }
  uintptr_t pat = PatternProvider::ScanKey("inl_9");
  if (!PatternScanner::IsValid(pat)) {
    LOG_ERR("[KICK-BAN] Pattern bulunamadi");
    return false;
  }

  uintptr_t jz1 = pat - 14; // host check jz (6 byte)
  uintptr_t jz2 = pat + 7;  // self check jz (6 byte)

  __try {
    DWORD oldp;
    if (!VirtualProtect((void*)jz1, 6, PAGE_EXECUTE_READWRITE, &oldp)) {
      LOG_ERR("[KICK-BAN] VirtualProtect jz1 hatasi");
      return false;
    }
    for (int i = 0; i < 6; i++) *((uint8_t*)jz1 + i) = 0x90;
    VirtualProtect((void*)jz1, 6, oldp, &oldp);

    if (!VirtualProtect((void*)jz2, 6, PAGE_EXECUTE_READWRITE, &oldp)) {
      LOG_ERR("[KICK-BAN] VirtualProtect jz2 hatasi");
      return false;
    }
    for (int i = 0; i < 6; i++) *((uint8_t*)jz2 + i) = 0x90;
    VirtualProtect((void*)jz2, 6, oldp, &oldp);

    g_kickBanVisibleForced = true;
    LOG_OK("[KICK-BAN] Kick/Ban butonlari gorunur yapildi (pat=0x"
           << std::hex << pat << " jz1=0x" << jz1 << " jz2=0x" << jz2 << ")");
    return true;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    LOG_ERR("[KICK-BAN] SEH exception");
    return false;
  }
}

bool IsKickBanVisibleForced() { return g_kickBanVisibleForced; }

volatile bool g_bindGameKickToBotKick = false;
void SetBindGameKickToBotKick(bool enabled) { g_bindGameKickToBotKick = enabled; }
bool IsBindGameKickToBotKickEnabled() { return g_bindGameKickToBotKick; }

bool SpamFakePlayers(int count) {
  int success = 0;
  for (int i = 0; i < count; i++) {
    if (AddFakePlayer()) success++;
    Sleep(20);
  }
  LOG("[FAKE] Spam: " << success << "/" << count);
  return success > 0;
}

void StartFakePlayerFlood(int count, int delayMs) {
  if (g_fakeFloodActive.load()) return;
  if (count <= 0) count = 100;
  if (delayMs < 10) delayMs = 10;
  g_fakeFloodTarget.store(count);
  g_fakeFloodDone.store(0);
  g_fakeFloodActive.store(true);

  constexpr int NUM_THREADS = 5;
  constexpr int BATCH_SIZE  = 3;
  int perThread = (count + NUM_THREADS - 1) / NUM_THREADS;
  const int totalThreads = NUM_THREADS;

  LOG_OK("[FAKE] ULTRA FLOOD — total=" << count << " threads=" << NUM_THREADS
         << " batch=" << BATCH_SIZE << " delay=" << delayMs << "ms");

  for (int t = 0; t < NUM_THREADS; ++t) {
    std::thread([=]() {
      SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
      int local = 0;
      for (int i = 0; i < perThread; i++) {
        if (!g_fakeFloodActive.load()) break;
        if (g_fakeFloodDone.load() >= count) break;
        AddFakePlayer();
        g_fakeFloodDone.fetch_add(1);
        local++;
        if (local % BATCH_SIZE == 0 && delayMs > 0) Sleep(delayMs);
      }
      SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_NORMAL);
      static std::atomic<int> s_fin{0};
      if (s_fin.fetch_add(1) + 1 >= totalThreads) {
        s_fin.store(0);
        g_fakeFloodActive.store(false);
        LOG_OK("[FAKE] FLOOD BITTI — " << g_fakeFloodDone.load() << "/" << count);
      }
    }).detach();
  }
}

void StopFakePlayerFlood()      { g_fakeFloodActive.store(false); }
bool IsFakePlayerFloodActive()  { return g_fakeFloodActive.load(); }
int  GetFakeFloodDone()         { return g_fakeFloodDone.load(); }
int  GetFakeFloodTarget()       { return g_fakeFloodTarget.load(); }

static std::atomic<bool> g_injectLoopActive{false};
static std::atomic<int>  g_injectLoopDone{0};
static char              g_injectLoopName[64] = {0};

void StartInjectBotLoop(int startMachineID, const char* botName, int delayMs, int maxCount) {
  if (g_injectLoopActive.load()) return;
  if (delayMs < 1) delayMs = 1;
  strncpy_s(g_injectLoopName, sizeof(g_injectLoopName),
            (botName && botName[0]) ? botName : "SchweizHook", _TRUNCATE);
  g_injectLoopDone.store(0);
  g_injectLoopActive.store(true);

  std::thread([startMachineID, delayMs, maxCount]() {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
    int id = startMachineID;
    while (g_injectLoopActive.load()) {
      if (maxCount > 0 && g_injectLoopDone.load() >= maxCount) break;
      if (PerformFakeBotKick(id, g_injectLoopName)) {
        g_injectLoopDone.fetch_add(1);
      }
      id++;                       // her tur farkli ID -> distinct bot
      if (id > 2000000000) id = startMachineID; // tasma guvenligi
      Sleep(delayMs);
    }
    g_injectLoopActive.store(false);
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_NORMAL);
    LOG_OK("[INJECT-LOOP] durdu, toplam gonderilen=" << g_injectLoopDone.load());
  }).detach();

  LOG_OK("[INJECT-LOOP] BASLADI startID=" << startMachineID
         << " delay=" << delayMs << "ms count=" << maxCount << " name=" << g_injectLoopName);
}

void StopInjectBotLoop()       { g_injectLoopActive.store(false); }
bool IsInjectBotLoopActive()   { return g_injectLoopActive.load(); }
int  GetInjectBotLoopDone()    { return g_injectLoopDone.load(); }

// ===========================================================================
//  HIZLI FAKE PLAYER SPAM  (statik buffer, uzun isim destekli, hotjoin=false)
//  Inject Bot ile ayni yalin/hizli metod ama:
//   - hotjoin=false  -> normal distinct oyuncu gibi gorunur (kick degil)
//   - 128-char isim   -> SSO(<=15) veya heap(LONG) CString
//   - captured pointer GEREKMEZ -> lobiye girip cikmaya gerek yok
// ===========================================================================
static bool AddFakePlayerFastImpl(int uniqueId, const char* name) {
  if (!pAddPlayerTramp || !pCSession || !pCSessionPostTramp) return false;
  __try {
    struct FakeCString {
      union { char sso[16]; char* heapPtr; };
      uint64_t length;
      uint64_t capacity;
      char padding[32];
    };
    static DWORD   s_profile[8] = {0};
    static __int64 s_social[4]  = {0};

    unsigned char* newCmd =
        (unsigned char*)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, 256);
    if (!newCmd) return false;

    size_t nameLen = strnlen(name, 150);
    FakeCString userCS = {}, nameCS = {};
    if (nameLen <= 15) {
      memcpy(userCS.sso, name, nameLen);
      memcpy(nameCS.sso, name, nameLen);
      userCS.length = nameLen;   nameCS.length = nameLen;
      userCS.capacity = 15;      nameCS.capacity = 15;
    } else {
      // LONG mode: heap CString. AddFakePlayerImpl ile ayni davranis (free edilmez;
      // oyun konstruktoru string'i sahipleniyor/kopyaliyor).
      char* hUser = (char*)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, nameLen + 1);
      char* hName = (char*)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, nameLen + 1);
      if (!hUser || !hName) {
        if (hUser) HeapFree(GetProcessHeap(), 0, hUser);
        if (hName) HeapFree(GetProcessHeap(), 0, hName);
        HeapFree(GetProcessHeap(), 0, newCmd);
        return false;
      }
      memcpy(hUser, name, nameLen);
      memcpy(hName, name, nameLen);
      userCS.heapPtr = hUser;    nameCS.heapPtr = hName;
      userCS.length = nameLen;   nameCS.length = nameLen;
      userCS.capacity = nameLen; nameCS.capacity = nameLen;
    }

    pAddPlayerTramp(newCmd, &userCS, &nameCS,
                    (void*)s_profile, uniqueId, false, (__int64)s_social);
    pCSessionPostTramp(pCSession, (CCommand*)newCmd, true);
    return true;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    LOG_ERR("[FAST-FLOOD] SEH exception");
  }
  return false;
}

static std::atomic<bool> g_fastFloodActive{false};
static std::atomic<int>  g_fastFloodDone{0};

void StartFakeSpamLoop(int delayMs) {
  if (g_fastFloodActive.load()) return;
  if (delayMs < 0) delayMs = 0;
  g_fastFloodDone.store(0);
  g_fastFloodActive.store(true);

  std::thread([delayMs]() {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
    while (g_fastFloodActive.load()) {
      int id = g_fakePlayerId.fetch_add(1);
      char nameBuf[160] = {0};
      _snprintf_s(nameBuf, sizeof(nameBuf), _TRUNCATE, "%s_%d",
                  g_fakePlayerPrefix, id);
      if (AddFakePlayerFastImpl(10000 + id, nameBuf)) g_fastFloodDone.fetch_add(1);
      if (delayMs > 0) Sleep(delayMs);
    }
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_NORMAL);
    LOG_OK("[FAST-FLOOD] durdu, toplam gonderilen=" << g_fastFloodDone.load());
  }).detach();

  LOG_OK("[FAST-FLOOD] BASLADI (sinirsiz) delay=" << delayMs << "ms");
}

void StopFakeSpamLoop()      { g_fastFloodActive.store(false); }
bool IsFakeSpamLoopActive()  { return g_fastFloodActive.load(); }
int  GetFakeSpamLoopDone()   { return g_fastFloodDone.load(); }

void ToggleYesman() {
  auto &gl = RuntimeDumper::GetFoundGlobals();
  if (gl.yesmanFlag) {
    RuntimeDumper::ToggleGlobalFlag(gl.yesmanFlag);
    LOG("Yesman: " << (RuntimeDumper::ReadGlobalFlag(gl.yesmanFlag)
                           ? "ACIK"
                           : "KAPALI"));
  } else {
    LOG_WARN("Yesman: Flag adresi bulunamadı — DeepScan çalıştırın");
  }
}

void ToggleManpower() {
  auto &gl = RuntimeDumper::GetFoundGlobals();
  if (gl.manpowerFlag) {
    RuntimeDumper::ToggleGlobalFlag(gl.manpowerFlag);
    LOG("Manpower: " << (RuntimeDumper::ReadGlobalFlag(gl.manpowerFlag)
                             ? "ACIK"
                             : "KAPALI"));
  } else {
    LOG_WARN("Manpower: Flag adresi bulunamadı — DeepScan çalıştırın");
  }
}

void ToggleAllowDiplo() {
  auto &gl = RuntimeDumper::GetFoundGlobals();
  if (gl.allowDiploFlag) {
    RuntimeDumper::ToggleGlobalFlag(gl.allowDiploFlag);
    LOG("AllowDiplo: " << (RuntimeDumper::ReadGlobalFlag(gl.allowDiploFlag)
                               ? "ACIK"
                               : "KAPALI"));
  } else {
    LOG_WARN("AllowDiplo: Flag adresi bulunamadı — DeepScan çalıştırın");
  }
}

void ToggleNuke() {
  auto &gl = RuntimeDumper::GetFoundGlobals();
  if (gl.nukeFlag) {
    RuntimeDumper::ToggleGlobalFlag(gl.nukeFlag);
    LOG("Nuke: " << (RuntimeDumper::ReadGlobalFlag(gl.nukeFlag) ? "ACIK"
                                                                : "KAPALI"));
  } else {
    LOG_WARN("Nuke: Flag adresi bulunamadı — DeepScan çalıştırın");
  }
}

void ToggleObserver() {
  auto &gl = RuntimeDumper::GetFoundGlobals();
  if (gl.observerFlag) {
    RuntimeDumper::ToggleGlobalFlag(gl.observerFlag);
    LOG("Observer: " << (RuntimeDumper::ReadGlobalFlag(gl.observerFlag)
                             ? "ACIK"
                             : "KAPALI"));
  } else {
    LOG_WARN("Observer: Flag adresi bulunamadı — DeepScan çalıştırın");
  }
}

void ToggleXP() {
  auto &gl = RuntimeDumper::GetFoundGlobals();
  if (gl.xpFlag) {
    RuntimeDumper::ToggleGlobalFlag(gl.xpFlag);
    LOG("XP: " << (RuntimeDumper::ReadGlobalFlag(gl.xpFlag) ? "ACIK"
                                                            : "KAPALI"));
  } else {
    LOG_WARN("XP: Flag adresi bulunamadı — DeepScan çalıştırın");
  }
}

void SetStaticTag(int tagId) { g_activeTagId = tagId; }

void ApplyTagSwitch() {
  if (!g_pCGameState && g_addr_GameStateInstance != 0) {
    __try {
      void *pGS = *(void **)g_addr_GameStateInstance;
      if (pGS != nullptr) {
        // Geçerli pointer mı? (data section icinde, makul boyutta)
        uintptr_t pGSu = (uintptr_t)pGS;
        if (pGSu > 0x10000 && pGSu < 0x7FFFFFFFFFFF) {
          g_pCGameState = pGS;
          LOG_OK("[TAG] g_pCGameState LAZY DEREF basarili: 0x"
                 << std::hex << pGSu);
        }
      }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
      LOG_ERR("[TAG] GameState lazy deref CRASH — hook fallback'e dusulecek");
    }
  }

  if (g_pCGameState && pCGameStateSetPlayerTramp) {
    int tag = g_activeTagId;
    __try {
      __int64 r = pCGameStateSetPlayerTramp(g_pCGameState, &tag);
      LOG_OK("[TAG] TagSwitch: tag=" << std::dec << g_activeTagId << " result=0x" << std::hex << r);
      return;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
      LOG_ERR("[TAG] TagSwitch crash, fallback'e dusulecek");
      g_pCGameState = nullptr;
    }
  }

  LOG_ERR("[TAG] TagSwitch uygulanamadi (GameState/hook yok)");
}

bool SendCountryBuff(void* pGameCString, uint32_t multiplier) {
  LOG_OK("[BUFF] SendCountryBuff cagirildi - Pointer: " << pGameCString << " Multiplier: " << multiplier);
  if (!pCSessionPostTramp) {
    LOG_ERR("[BUFF] Hook hazir degil!");
    return false;
  }

  uintptr_t freshSession = GetSessionPointer();
  if (!freshSession) {
    LOG_ERR("[BUFF] CSession bulunamadi! Oyun aktif degil.");
    return false;
  }

  if (!pGameCString) {
    LOG_ERR("[BUFF] pGameCString gecersiz!");
    return false;
  }

  __try {
    if (pGetCCommandFunc && pBoostFunc) {
      CCommand* Strength = (CCommand*)pGetCCommandFunc(88);
      if (Strength) {
        uint32_t finalMultiplier = multiplier;
        if (finalMultiplier > 0 && finalMultiplier < 1000) {
           finalMultiplier = finalMultiplier * 2500;
        }
        Strength = pBoostFunc(Strength, (__int64)pGameCString, finalMultiplier);
        bool result = pCSessionPostTramp(pCSession, Strength, true);
        LOG_OK("[BUFF] === KOMUT GONDERILDI! === (" << pGameCString << " -> " << finalMultiplier << ")");
        return result;
      } else {
        LOG_ERR("[BUFF] GetCCommand(88) basarisiz oldu");
      }
    } else {
      LOG_ERR("[BUFF] Fonksiyon pointerlari eksik (GetCCommand veya BoostFunc)!");
    }
  } __except (EXCEPTION_EXECUTE_HANDLER) {
      LOG_ERR("[BUFF] SchweizHook yaklasimi CRASH oldu!");
  }
  return false;
}

bool IsBuffCmdCaptured() { return g_buffCapturedCount > 0; }

bool IsBuffReplayPending() { return g_buffReplayPending; }

int GetBuffCapturedCount() { return g_buffCapturedCount; }

bool IsCountryBuffCaptured(int countryIndex) {
  if (countryIndex < 0 || countryIndex >= BUFF_COUNTRY_COUNT)
    return false;
  return g_buffCmdCaptured[countryIndex];
}

const char *GetBuffCountryName(int countryIndex) {
  if (countryIndex < 0 || countryIndex >= BUFF_COUNTRY_COUNT)
    return "";
  return g_buffCountryNames[countryIndex];
}

int GetBuffMaxSlots() { return BUFF_COUNTRY_COUNT; }

// Chat spammer has been completely removed.

void SpamRemoveProductionLines() {
  if (!g_hasRemoveProductionLineSnapshot ||
      g_vtable_RemoveProductionLine == 0) {
    LOG_ERR("RemoveProductionLine icin Snapshot yok! Lutfen oyunda 1 hatti "
            "elinizle silin.");
    return;
  }

  char cmdBuf[256];
  for (int i = 0; i < 500; i++) {
    memcpy(cmdBuf, g_lastRemoveProductionLineSnapshot, 256);
    *(int32_t *)(cmdBuf + 0x28) = i;
    // Ayrica hex dump'taki ID yerleri (Opsiyonel bruteforce)
    *(int32_t *)(cmdBuf + 0x08) = i;
    *(int32_t *)(cmdBuf + 0x18) = i;

    unsigned char *buf =
        (unsigned char *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, 256);
    if (buf) {
      memcpy(buf, cmdBuf, 128);
      __try {
        if (pCSession && pCSessionPostTramp)
          pCSessionPostTramp(pCSession, (CCommand *)buf, true);
      } __except (1) {
      }
    }
  }
  LOG_OK("Sent 500 RemoveProductionLine commands! The queue should be "
         "wiped.");
}

int g_localCountryIndex =
    -1; // Local oyuncunun ulke ID'si (Ilk eventte ogrenilir)

std::atomic<bool> g_antiKickBan{false};
std::atomic<bool> g_allowKick{false};

void SetAntiKickBanEnabled(bool enabled) { g_antiKickBan.store(enabled); }
bool IsAntiKickBanEnabled() { return g_antiKickBan.load(); }

  void SetAllowKickEnabled(bool enabled) { g_allowKick.store(enabled); }
bool IsAllowKickEnabled() { return g_allowKick.load(); }

bool g_antiACStealthEnabled = false;

void SetAntiACStealth(bool enabled) {
  g_antiACStealthEnabled = enabled;
  if (enabled) {
    LOG_OK("[ANTI-AC] WinDivert Anti-Cheat Bypass AKTIF! Paket imzalari bozulacak.");
  } else {
    LOG_WARN("[ANTI-AC] WinDivert Anti-Cheat Bypass DEAKTIF.");
  }
}

bool IsAntiACStealthEnabled() { return g_antiACStealthEnabled; }

bool g_isScanningModTags = false;
int g_scannedTagCount = 0;

void ResetScannedTags() {
    for (int s = 8; s < BUFF_COUNTRY_COUNT; s++) {
        g_buffCmdCaptured[s] = false;
        memset(g_buffCountryNames[s], 0, sizeof(g_buffCountryNames[s]));
    }
    g_scannedTagCount = 0;
    LOG_OK("[SCANNER] Taranan mod ulkeleri basariyla resetlendi!");
}

void ScanForCustomDiffTags() {
    if (g_isScanningModTags) return;
    
    g_isScanningModTags = true;
    LOG_OK("[SCANNER] Deep Memory Scan modlu ulkeler icin baslatildi... Lutfen 2-5 saniye bekleyin.");
    
    // Arka planda calis
    std::thread([]() {
        SYSTEM_INFO sysInfo;
        GetSystemInfo(&sysInfo);
        
        char* currentAddr = (char*)sysInfo.lpMinimumApplicationAddress;
        char* maxAddr = (char*)sysInfo.lpMaximumApplicationAddress;
        
        const char* targetStr = "custom_diff_strong_";
        size_t targetLen = strlen(targetStr);
        
        int foundCount = 0;
        
        while (currentAddr < maxAddr) {
            MEMORY_BASIC_INFORMATION mbi;
            if (VirtualQuery(currentAddr, &mbi, sizeof(mbi)) == 0) {
                break;
            }
            
            // Sadece okunabilir, commit edilmis ve guard olmayan bolgeler
            if (mbi.State == MEM_COMMIT && 
                (mbi.Protect == PAGE_READWRITE || mbi.Protect == PAGE_READONLY || mbi.Protect == PAGE_EXECUTE_READ || mbi.Protect == PAGE_EXECUTE_READWRITE) && 
                !(mbi.Protect & PAGE_GUARD)) {
                
                char* pBase = (char*)mbi.BaseAddress;
                size_t regionSize = mbi.RegionSize;
                
                __try {
                    for (size_t i = 0; i < regionSize - targetLen - 10; ++i) {
                        if (pBase[i] == 'c' && memcmp(pBase + i, targetStr, targetLen) == 0) {
                            // "custom_diff_strong_xxx" bulundu.
                            char tagBuf[48] = {0};
                            
                            size_t tagLen = 0;
                            // Sadece alfanumerik ve alt cizgi karakterleri gecerlidir.
                            while (tagLen < 47 && pBase[i + tagLen] >= 32 && pBase[i + tagLen] <= 126 && pBase[i + tagLen] != ' ' && pBase[i + tagLen] != '"' && pBase[i + tagLen] != '\'') {
                                tagBuf[tagLen] = pBase[i + tagLen];
                                tagLen++;
                            }
                            tagBuf[tagLen] = '\0';
                            
                            if (tagLen > targetLen && tagLen < 40) { // Cok uzun veya kisa seyleri ele 
                                // Listede var mi kontrolu
                                bool exists = false;
                                for (int s = 0; s < BUFF_COUNTRY_COUNT; s++) {
                                    if (g_buffCmdCaptured[s] && strcmp(g_buffCountryNames[s], tagBuf) == 0) {
                                        exists = true;
                                        break;
                                    }
                                }
                                
                                if (!exists) {
                                    // Yeni bos slot bul (Vanilla ulkelerin uzerine yazmamak icin 8'den basla)
                                    for (int s = 8; s < BUFF_COUNTRY_COUNT; s++) {
                                        if (!g_buffCmdCaptured[s]) {
                                            strncpy_s(g_buffCountryNames[s], sizeof(g_buffCountryNames[s]), tagBuf, _TRUNCATE);
                                            // Snapshot kopyalamaya gerek yok, ExecuteCountryBuff icinde sentetik uretecegiz.
                                            g_buffCmdCaptured[s] = true;
                                            
                                            g_buffCapturedCount++;
                                            foundCount++;
                                            break;
                                        }
                                    }
                                }
                            }
                        }
                    }
                } __except(1) {
                    // Sayfa erisim hatasi veya memory corruption, yoksay
                }
            }
            
            // Sonraki bolgeye gec
            if (mbi.RegionSize == 0) break;
            currentAddr = (char*)mbi.BaseAddress + mbi.RegionSize;
        }
        
        LOG_OK("[SCANNER] Tarama tamamlandi. Toplam " << foundCount << " adet Mod country rule (custom_diff) tespit edildi!");
        g_scannedTagCount = foundCount;
        g_isScanningModTags = false;
        
    }).detach();
}

// -----------------------------------------------------------------------------
// CHECKSUM SPOOFER
// -----------------------------------------------------------------------------
char g_originalChecksum[33] = "";
char g_targetChecksum[33] = "";
bool g_isSpoofingChecksum = false;

void SpoofChecksum() {
    if (g_isSpoofingChecksum) return;
    
    if (strlen(g_originalChecksum) != 32 || strlen(g_targetChecksum) != 32) {
        LOG_ERR("[SPOOF] Gelecek veya mevcut Checksum tam 32 karakter (MD5) olmali!");
        return;
    }

    g_isSpoofingChecksum = true;
    LOG_OK("[SPOOF] Checksum degistirme basladi: " << g_originalChecksum << " -> " << g_targetChecksum);

    std::thread([]() {
        SYSTEM_INFO sysInfo;
        GetSystemInfo(&sysInfo);
        
        char* currentAddr = (char*)sysInfo.lpMinimumApplicationAddress;
        char* maxAddr = (char*)sysInfo.lpMaximumApplicationAddress;
        
        int replacedCount = 0;
        size_t targetLen = 32;

        while (currentAddr < maxAddr) {
            MEMORY_BASIC_INFORMATION mbi;
            if (VirtualQuery(currentAddr, &mbi, sizeof(mbi)) == 0) {
                break;
            }
            
            // Sadace yazilabilir ve okuma yapilabilir bellek alanlarini tara
            if (mbi.State == MEM_COMMIT && 
                (mbi.Protect == PAGE_READWRITE || mbi.Protect == PAGE_EXECUTE_READWRITE) && 
                !(mbi.Protect & PAGE_GUARD)) {
                
                char* pBase = (char*)mbi.BaseAddress;
                size_t regionSize = mbi.RegionSize;
                
                __try {
                    for (size_t i = 0; i < regionSize - targetLen; ++i) {
                        // Orijinal ckecksum'i bulduk mu?
                        if (pBase[i] == g_originalChecksum[0] && memcmp(pBase + i, g_originalChecksum, targetLen) == 0) {
                            
                            // Ustune Yaz! (Bellekte orijinal olan her yeri hedefle degistir)
                            memcpy(pBase + i, g_targetChecksum, targetLen);
                            replacedCount++;
                        }
                    }
                } __except(1) { } // Sayfa erisim hatasi veya memory corruption, yoksay
            }
            
            // Sonraki bolgeye gec
            if (mbi.RegionSize == 0) break;
            currentAddr = (char*)mbi.BaseAddress + mbi.RegionSize;
        }
        
        LOG_OK("[SPOOF] Tarama bitti! Toplamda " << replacedCount << " adet orijinal MD5/Hash adresi basariyla TARGET HASH ile ezildi.");
        g_isSpoofingChecksum = false;
    }).detach();
}

} // namespace GameManager
