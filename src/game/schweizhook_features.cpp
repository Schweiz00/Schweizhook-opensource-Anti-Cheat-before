#include "SchweizHook_features.h"
#include "game_manager.h"
#include "../memory/pattern_scanner.h"
#include "pattern_provider.h"
#include "../hooks/hook_manager.h"
#include <iostream>
#include <algorithm>
#include <cctype>

namespace SchweizHook {

bool bLobbyHostRemoval = false;
bool bSpoofSteam = false;
bool bRefuseConnect = false;
bool bMPLobby = false;
bool bGhost2 = false;
bool bHotJoin = false;
bool bChecksum = false;
int  iChecksumTargetState = 13;
bool bPasswordBypass = false;
int  iPasswordTargetState = 6;
char PlayerNameBuf[64] = {0};
int gMachineID = 0;

bool bFreeTemp = false;
bool bFreeUpgrade = false;
bool bSeeCombat = false;
bool bCrasher = false;
bool g_ghostPause = false;

bool bShowPlayers = false;
bool bLog = false;
bool bFindChost = false;
bool bDebug = false;

bool bFOWPatched = false;
bool bAllowTraitsPatched = false;
bool bDebugPatched = false;

std::vector<CountryBoost> gCountryBoosts;
int current_item = 0;
int boost = 0;
char BoostBuffer[32] = {0};
char TagBuffer[32] = {0};

std::string CurrentHost = "";
std::vector<std::string> IPVector;
bool bAddress = false;

static uintptr_t address_MPLobby = 0;
static uintptr_t address_MPLobbyReplace = 0;
static uintptr_t address_BrigadeChangeCost = 0;
static uintptr_t address_BrigadeGroupCost = 0;
static uintptr_t address_SupportCost = 0;
static uintptr_t address_RampCost = 0;
static uintptr_t address_BaseCost = 0;
static uintptr_t address_SeeCombat = 0;
static uintptr_t address_FOW = 0;
static uintptr_t address_FOWByte = 0;
static uintptr_t address_AllowTraits = 0;
static uintptr_t address_AllowTraitsByte = 0;
static uintptr_t address_Debug = 0;
static uintptr_t address_GameState = 0;

void PatchMemory(uintptr_t address, unsigned char* patch, DWORD size) {
    if (!PatternScanner::IsValid(address)) return;
    DWORD oldProtect;
    if (VirtualProtect((LPVOID)address, size, PAGE_EXECUTE_READWRITE, &oldProtect)) {
        memcpy((LPVOID)address, patch, size);
        VirtualProtect((LPVOID)address, size, oldProtect, &oldProtect);
    }
}

static void ToggleByte(uintptr_t addr) {
    if (!PatternScanner::IsValid(addr)) return;
    DWORD oldProtect;
    if (VirtualProtect((LPVOID)addr, 1, PAGE_EXECUTE_READWRITE, &oldProtect)) {
        unsigned char* pByte = (unsigned char*)addr;
        *pByte = (*pByte == 0) ? 1 : 0;
        VirtualProtect((LPVOID)addr, 1, oldProtect, &oldProtect);
    }
}

void Initialize() {
    IPVector.push_back("0.0.0.0:0");

    address_MPLobby = PatternProvider::ScanKey("inl_10");
    address_MPLobbyReplace = PatternProvider::ScanKey("inl_11");

    address_BrigadeChangeCost = PatternProvider::ScanKey("inl_12");
    address_BrigadeGroupCost = PatternProvider::ScanKey("inl_13");
    address_SupportCost = PatternProvider::ScanKey("inl_14");

    address_RampCost = PatternProvider::ScanKey("inl_15");
    address_BaseCost = PatternProvider::ScanKey("inl_16");

    address_SeeCombat = PatternProvider::ScanKey("inl_17");

    address_FOW = PatternProvider::ScanKey("inl_18");
    if (PatternScanner::IsValid(address_FOW)) {
        uintptr_t rip = address_FOW + 6;
        int rel32 = *(int*)(address_FOW + 2);
        address_FOWByte = rip + rel32;
    }

    address_AllowTraits = PatternProvider::ScanKey("AllowTraits");
    if (PatternScanner::IsValid(address_AllowTraits)) {
        uintptr_t instr_rip = address_AllowTraits + 7;
        int rel33 = *(int*)(address_AllowTraits + 3);
        address_AllowTraitsByte = instr_rip + rel33;
    }

    address_Debug = PatternProvider::ScanKey("DebugFlag");

    uintptr_t pInstAddr = PatternProvider::ScanKey("GameStateInstance");
    if (PatternScanner::IsValid(pInstAddr)) {
        int rel = *(int*)(pInstAddr + 3);
        uintptr_t instrEnd = pInstAddr + 7;
        address_GameState = instrEnd + rel;
    }

    LOG_OK("[SH] Initialize: MPLobby=" << (address_MPLobby ? "OK" : "FAIL")
        << " FOW=" << (address_FOWByte ? "OK" : "FAIL")
        << " AllowTraits=" << (address_AllowTraitsByte ? "OK" : "FAIL")
        << " Debug=" << (address_Debug ? "OK" : "FAIL")
        << " GameState=" << (address_GameState ? "OK" : "FAIL"));
}

void UpdatePerFrame() {
    if (bSeeCombat) SeeCombat(); else UnSeeCombat();
    if (bFreeTemp) FreeTemplate();
    if (bFreeUpgrade) FreeXP();
}

void OnLogStream(const char* log) {
    if (!log) return;
    std::string m = log;
    if (m.find("CProxyServer::PackageCallback") != std::string::npos) {
        bAddress = true;
    }
}

void OnOperator(__int64* Log) {
    if (!Log) return;
    if (bAddress) {
        __int64* rawPtr = Log;
        if (Log[3] >= 16) {
            rawPtr = (__int64*)*Log;
        }
        std::string m = (char*)rawPtr;
        CurrentHost = m;
        if (bFindChost) {
            if (std::find(IPVector.begin(), IPVector.end(), m) == IPVector.end()) {
                IPVector.push_back(m);
                LOG_OK("[SH] Bulunan IP: " << m);
            }
        }
    }
    bAddress = false;
}

bool OnNetDisconnect(void* pThis) {
    if (bRefuseConnect) return false;
    return true;
}

// ============================================================================
//  CSession BAGLANTI DURUMLARI (state)
//  IDA: sub_14223D740 = CSession::SetState, session.cpp:269
//       durum alani = session+72, isim tablosu fonksiyonun icindeki switch'te
// ----------------------------------------------------------------------------
//   0 DISCONNECTED              10 STATE_NAME_TAKEN
//   1 CONNECTING                11 STATE_NAME_INVALID
//   2 RECONNECTING              12 HOTJOIN_ASKING_FOR_JOIN
//   3 RECONNECTING_FAILED       13 HOTJOIN_WAITING_FOR_SAVE
//   4 CONNECTED                 14 HOTJOIN_IN_LOBBY
//   5 WAITING_FOR_GAMESTATE     15 HOTJOIN_REFUSED
//   6 ASYNCHRONOUSLY_CONNECTED  16 BAD_VERSION
//   7 REFUSED                   17 BAD_PASSWORD
//   8 KICKED                    18 STATE_JOIN_DISABLED
//   9 IS_BANNED
//
//  DIKKAT: Bunlar AG MESAJ TIPLERI DEGIL. Mesaj tipleri ayri bir enum
//  (sub_142350900): 14=REQUEST_HOTJOIN, 15=HOTJOIN_ACCEPTED, 16=HOTJOIN_DECLINED...
//  Ayni sayilar iki tabloda farkli sey demek; karistirilmamali.
//
//  SetState'in ikinci switch'i durumu dinleyicilere (session+8 zinciri) bildirir:
//    case 13 -> notify(0)   <-- CONNECTED (case 4) ile AYNI kod. 13 bu yuzden ise yarar.
//    case 14 -> case YOK, default: return. Hicbir dinleyici uyarilmaz.
//               Bu yuzden hedef olarak 14 vermek HICBIR SEY yapmaz.
//    case 15 -> notify(15)  <-- "Server has declined the join request" ekrani
// ============================================================================
namespace SessState {
enum : int {
  DISCONNECTED             = 0,
  CONNECTED                = 4,
  WAITING_FOR_GAMESTATE    = 5,
  ASYNCHRONOUSLY_CONNECTED = 6,
  HOTJOIN_ASKING_FOR_JOIN  = 12,
  HOTJOIN_WAITING_FOR_SAVE = 13,
  HOTJOIN_IN_LOBBY         = 14,
  HOTJOIN_REFUSED          = 15,
  BAD_VERSION              = 16,
  BAD_PASSWORD             = 17,
  STATE_JOIN_DISABLED      = 18,
};
} // namespace SessState

// Durum numarasini okunur isme cevirir (konsol teshisi icin).
const char *StateName(int s) {
    switch (s) {
    case 0:  return "DISCONNECTED";
    case 1:  return "CONNECTING";
    case 2:  return "RECONNECTING";
    case 3:  return "RECONNECTING_FAILED";
    case 4:  return "CONNECTED";
    case 5:  return "WAITING_FOR_GAMESTATE";
    case 6:  return "ASYNCHRONOUSLY_CONNECTED";
    case 7:  return "REFUSED";
    case 8:  return "KICKED";
    case 9:  return "IS_BANNED";
    case 10: return "STATE_NAME_TAKEN";
    case 11: return "STATE_NAME_INVALID";
    case 12: return "HOTJOIN_ASKING_FOR_JOIN";
    case 13: return "HOTJOIN_WAITING_FOR_SAVE";
    case 14: return "HOTJOIN_IN_LOBBY";
    case 15: return "HOTJOIN_REFUSED";
    case 16: return "BAD_VERSION";
    case 17: return "BAD_PASSWORD";
    case 18: return "STATE_JOIN_DISABLED";
    default: return "???";
    }
}

bool OnSetState(__int64 pThis, int& a2) {
    // 15 HOTJOIN_REFUSED -> 13 HOTJOIN_WAITING_FOR_SAVE
    // Red ekrani yerine "save bekleniyor" durumuna gecer; 13, dinleyicilere
    // CONNECTED ile ayni kodu (0) yolladigi icin baglanti kopmaz, lobide kaliriz.
    if (a2 == SessState::HOTJOIN_REFUSED && bHotJoin) {
        LOG_OK("[HotJoin] HOTJOIN_REFUSED(15) -> HOTJOIN_WAITING_FOR_SAVE(13)");
        a2 = SessState::HOTJOIN_WAITING_FOR_SAVE;
    }
    // 16 BAD_VERSION -> 13 : surum uyusmazligi ekranini atlar
    if (a2 == SessState::BAD_VERSION && bChecksum) {
        LOG_OK("[Checksum] BAD_VERSION(16) -> " << iChecksumTargetState);
        a2 = iChecksumTargetState;
    }
    // 17 BAD_PASSWORD -> 6 ASYNCHRONOUSLY_CONNECTED : sifre ekranini atlar
    if (a2 == SessState::BAD_PASSWORD && bPasswordBypass) {
        LOG_OK("[Password] BAD_PASSWORD(17) -> " << iPasswordTargetState);
        a2 = iPasswordTargetState;
    }
    // Host hotjoin'i tamamen kapattiysa 18 gelir; onu da red gibi ele al.
    if (a2 == SessState::STATE_JOIN_DISABLED && bHotJoin) {
        LOG_OK("[HotJoin] STATE_JOIN_DISABLED(18) -> HOTJOIN_WAITING_FOR_SAVE(13)");
        a2 = SessState::HOTJOIN_WAITING_FOR_SAVE;
    }

    if (bRefuseConnect) return false;
    return true;
}

bool OnMatchMakingLeave(void* pThis) {
    if (bRefuseConnect) return false;
    return true;
}

static unsigned char g_origMPLobbyBytes[6] = {0};
static bool g_mpLobbyOriginalSaved = false;

void ToggleMultiplayerLobbyHack(bool enable) {
    if (!PatternScanner::IsValid(address_MPLobby) || !PatternScanner::IsValid(address_MPLobbyReplace)) {
        address_MPLobby = PatternProvider::ScanKey("inl_10");
        address_MPLobbyReplace = PatternProvider::ScanKey("inl_11");
        if (!PatternScanner::IsValid(address_MPLobby) || !PatternScanner::IsValid(address_MPLobbyReplace)) return;
    }
    if (!g_mpLobbyOriginalSaved) {
        memcpy(g_origMPLobbyBytes, (void*)address_MPLobby, 6);
        g_mpLobbyOriginalSaved = true;
    }
    if (enable) {
        unsigned char patch[6] = {0};
        DWORD relativeOffset = (DWORD)(address_MPLobbyReplace - (address_MPLobby + 6));
        patch[0] = 0x0F;
        patch[1] = 0x83;
        *(DWORD*)(&patch[2]) = relativeOffset;
        PatchMemory(address_MPLobby, patch, 6);
    } else {
        PatchMemory(address_MPLobby, g_origMPLobbyBytes, 6);
    }
}

void FreeTemplate() {
    unsigned char patch[] = { 0x48, 0x31, 0xD2, 0x90, 0x90, 0x90, 0x90, 0x90 };
    if (PatternScanner::IsValid(address_BrigadeChangeCost)) PatchMemory(address_BrigadeChangeCost, patch, sizeof(patch));
    if (PatternScanner::IsValid(address_BrigadeGroupCost)) PatchMemory(address_BrigadeGroupCost, patch, sizeof(patch));
    if (PatternScanner::IsValid(address_SupportCost)) PatchMemory(address_SupportCost, patch, sizeof(patch));
}

void FreeXP() {
    unsigned char RampPatch[]{ 0x31, 0xC0, 0x90, 0x90, 0x90, 0x90, 0x90 };
    unsigned char BasePatch[]{ 0x83, 0xC0, 0x01, 0x90, 0x90, 0x90 };
    if (PatternScanner::IsValid(address_RampCost)) PatchMemory(address_RampCost, RampPatch, sizeof(RampPatch));
    if (PatternScanner::IsValid(address_BaseCost)) PatchMemory(address_BaseCost, BasePatch, sizeof(BasePatch));
}

void SeeCombat() {
    unsigned char Patch[]{ 0xB0, 0x01, 0xC3 };
    if (PatternScanner::IsValid(address_SeeCombat)) PatchMemory(address_SeeCombat, Patch, sizeof(Patch));
}

void UnSeeCombat() {
    unsigned char Patch[]{ 0x48, 0x8B, 0x41 };
    if (PatternScanner::IsValid(address_SeeCombat)) PatchMemory(address_SeeCombat, Patch, sizeof(Patch));
}

void ToggleFOW() {
    if (!PatternScanner::IsValid(address_FOWByte)) return;
    ToggleByte(address_FOWByte);
    bFOWPatched = !bFOWPatched;
    LOG_OK("[SH] FOW: " << (bFOWPatched ? "ON" : "OFF"));
}

void ToggleAllowTraits() {
    if (!PatternScanner::IsValid(address_AllowTraitsByte)) return;
    ToggleByte(address_AllowTraitsByte);
    bAllowTraitsPatched = !bAllowTraitsPatched;
    LOG_OK("[SH] AllowTraits: " << (bAllowTraitsPatched ? "ON" : "OFF"));
}

void EnableDebugPatch() {
    if (!PatternScanner::IsValid(address_Debug)) return;
    unsigned char Patch[7];
    memcpy(Patch, (void*)address_Debug, 7);
    Patch[6] = 0x01;
    PatchMemory(address_Debug, Patch, sizeof(Patch));
    bDebugPatched = true;
    LOG_OK("[SH] Debug Mode ON");
}

static bool SH_ReadGameStateArray(uintptr_t gameState, int* outCount, uintptr_t* outArray) {
    __try {
        *outCount = *(int*)(gameState + 1076);
        *outArray = *(uintptr_t*)(gameState + 1064);
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}

static bool SH_ReadBoostItem(uintptr_t arrayAddr, int i, void** outCStr, const char** outName, int* outMul) {
    __try {
        uintptr_t itemPtr = *(uintptr_t*)(arrayAddr + i * 8);
        if (itemPtr) {
            uintptr_t pSetting = *(uintptr_t*)(itemPtr + 8);
            if (pSetting) {
                uintptr_t keyStructAddr = pSetting + 56;
                *outCStr = (void*)keyStructAddr;
                *outName = *(const char**)keyStructAddr;
                *outMul = *(int*)(itemPtr + 208);
                return true;
            }
        }
    } __except(EXCEPTION_EXECUTE_HANDLER) {}
    return false;
}

void InitCountryBoosts() {
    gCountryBoosts.clear();
    if (!PatternScanner::IsValid(address_GameState)) return;

    uintptr_t gameState = *(uintptr_t*)address_GameState;
    if (!gameState) return;

    int count = 0;
    uintptr_t arrayAddr = 0;
    if (!SH_ReadGameStateArray(gameState, &count, &arrayAddr)) return;

    for (int i = 0; i < count; ++i) {
        void* pGameCString = nullptr;
        const char* pName = nullptr;
        int multiplier = 0;

        if (SH_ReadBoostItem(arrayAddr, i, &pGameCString, &pName, &multiplier)) {
            CountryBoost cb;
            cb.pGameCString = pGameCString;
            cb.pName = pName;
            cb.currentValue = (float)multiplier;
            cb.defaultValue = (float)multiplier;
            cb.tagId = i;
            gCountryBoosts.push_back(cb);
        }
    }
    LOG_OK("[SH] " << gCountryBoosts.size() << " ulke boost yuklendi");
}

void CrasherCmd(int a1) {
    GameManager::SendCrasher(a1);
}

void StartGameCmd() {
    GameManager::ForceStartGame();
}

void EnableAIOnAll(bool enable) {
    for (int i = 0; i <= 100; ++i) {
        if (enable)
            GameManager::EnableAI(i);
        else
            GameManager::DisableAI(i);
    }
}

void EnableAIByID(int id, bool enable) {
    if (enable)
        GameManager::EnableAI(id);
    else
        GameManager::DisableAI(id);
}

void GhostPauseCmd() {
    GameManager::PauseGameCmd();
}

void InfinitePauseCmd() {
    GameManager::PauseGameCmd();
}

void IncreaseSpeedCmd() {
    GameManager::ChangeSpeed(1);
}

void TagSwitchCmd(int tag) {
    GameManager::SetStaticTag(tag);
    GameManager::ApplyTagSwitch();
}

void BoostCmd(int boostAmount) {
    if (current_item < 0 || current_item >= (int)gCountryBoosts.size()) return;
    GameManager::SendCountryBuff(gCountryBoosts[current_item].pGameCString, (uint32_t)boostAmount);
}

} // namespace SchweizHook
