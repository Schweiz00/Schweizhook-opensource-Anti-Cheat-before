#pragma once

#include "../memory/pattern_scanner.h"
#include "game_structs.h"
#include <vector>
#include <mutex>
#include <string>
#include <windows.h>

namespace GameManager {

bool Initialize();
bool HookGameFunctions();
bool IsReady();
uintptr_t GetBaseAddress();
uintptr_t GetModuleSize();

extern volatile bool g_triggerHotJoinCombo;

enum class AddressStatus { NOT_SEARCHED, FOUND, NOT_FOUND };

struct ScanEntry {
  const char *name;
  const char *category;
  AddressStatus status;
  uintptr_t address;
  bool isHooked;
  const char *patternPreview;
  uintptr_t livePointer;
  bool pointerActive;
};

constexpr int MAX_SCAN_ENTRIES = 16;

struct ScanResults {
  ScanEntry entries[MAX_SCAN_ENTRIES];
  int count = 0;
  int foundCount = 0;
  int totalCount = 0;
  bool scanComplete = false;
  DWORD lastScanTime = 0;
};

const ScanResults &GetScanResults();
void RescanAll();

struct StaticMemoryEntry {
  const char *name;
  uintptr_t address;
  uintptr_t value;
  bool valid;
};

constexpr int MAX_STATIC_ENTRIES = 32;

struct StaticMemoryDump {
  StaticMemoryEntry entries[MAX_STATIC_ENTRIES];
  int count = 0;
};

const StaticMemoryDump &DumpStaticMemory();

struct ResolvedAddresses {
  AddressStatus sessionPost = AddressStatus::NOT_SEARCHED;
  AddressStatus gameSetPlayer = AddressStatus::NOT_SEARCHED;
  AddressStatus crashFix = AddressStatus::NOT_SEARCHED;
  AddressStatus multiConfig = AddressStatus::NOT_SEARCHED;
  AddressStatus getCCommand = AddressStatus::NOT_SEARCHED;
  AddressStatus setAI = AddressStatus::NOT_SEARCHED;
  AddressStatus addPlayer = AddressStatus::NOT_SEARCHED;
};

const ResolvedAddresses &GetAddressStatus();

bool IsHost();
bool IsSessionActive();
bool IsGameStateActive();

uintptr_t GetSessionPointer();
uintptr_t GetGameStatePointer();

bool SendCrasher(unsigned int crashValue);
bool SendCountryBuff(void* pGameCString, uint32_t multiplier);
bool EnableAI(int countryTag);
bool DisableAI(int countryTag);
bool TagSwitch(int countryTag);

void SetStaticTag(int tagId);
void ApplyTagSwitch();
int GetStaticTag();
int GetDetectedTag();

extern int g_activeTagId;

void SetGhostJoin(bool enabled);
bool IsGhostJoinEnabled();

void SetFakeHost(bool enabled);
bool IsFakeHost();

void SetAntiKickBanEnabled(bool enabled);
bool IsAntiKickBanEnabled();

void SetAllowKickEnabled(bool enabled);
bool IsAllowKickEnabled();

void SetAntiACStealth(bool enabled);
bool IsAntiACStealthEnabled();

extern bool bCustomSteamNameEnabled;
extern char szCustomSteamName[64];

extern bool bCustomInGameNameEnabled;
extern char szCustomInGameName[32];

bool KickPlayer(int playerIndex);

void ToggleDebug();

// Chat 5-saniye "posting too frequently" limitini kaldirir (sub_141E448D0
// -> mov al,1; ret). Acikken sinirsiz mesaj/spam.
void ToggleUnlimitedChat(bool enable);
bool IsUnlimitedChat();

// TUM DLC'leri ac: ISteamApps::BIsDlcInstalled/BIsSubscribedApp (008 vtable
// [7]/[6]) hook'lanir -> oyun tum DLC'leri sahipli sanir. Menude aç/kapa.
void ToggleDlcUnlock(bool enable);
bool IsDlcUnlockEnabled();

// Ozel chat: menuden verilen isim+metinle chat komutu kurup gonderir.
// IsCustomChatReady() true olmasi icin kullanicinin bir kez chat atmasi
// gerekir (chat penceresi hook ile yakalanir).
bool SendCustomChat(const char *name, const char *text);
bool IsCustomChatReady();
void ToggleAllowTraits();

bool IsAntiCheatLogBypassEnabled();

void ToggleHostIPGrabber();
bool IsHostIPGrabberEnabled();
const char *GetCurrentHostIP();
void ClearHostIPHistory();
int GetHostIPHistoryCount();
const char *GetHostIPHistoryAt(int index);

bool IsFOWDisabled();
bool IsDebugEnabled();
bool IsAllowTraitsEnabled();

void ToggleInstantBuild();
bool IsInstantBuildEnabled();

bool ChangeSpeed(int delta);
bool PauseGameCmd();
bool SendDesyncEmote();
bool ForceHotJoinBypass();
bool RuinSaveGame();
void ToggleHotJoinBypass();
bool IsHotJoinBypassEnabled();
void ToggleInfinitePause();
void SetPauseBypass();
void SetSpeedBypass();
bool IsInfinitePauseEnabled();

void OnFrameTick();
extern bool g_forceTimeLock;
extern int g_targetSpeed;

bool AddFakePlayer();
bool SpamFakePlayers(int count);

extern char g_fakePlayerPrefix[128];
void StartFakePlayerFlood(int count, int delayMs = 20);
void StopFakePlayerFlood();
bool IsFakePlayerFloodActive();
int  GetFakeFloodDone();
int  GetFakeFloodTarget();

void StartFakeSpamLoop(int delayMs = 0);
void StopFakeSpamLoop();
bool IsFakeSpamLoopActive();
int  GetFakeSpamLoopDone();

extern char g_fakeBotName[128];
extern int  g_fakeBotTargetID;
bool PerformFakeBotKick(int targetMachineID, const char* botName);

void StartInjectBotLoop(int startMachineID, const char* botName, int delayMs = 10, int maxCount = 0);
void StopInjectBotLoop();
bool IsInjectBotLoopActive();
int  GetInjectBotLoopDone();

struct LobbyPlayer {
    int  machineId;
    char name[64];
};
std::vector<LobbyPlayer> GetLobbyPlayers();

// Oyun ici oyuncu listesi. GetLobbyPlayers()'tan farki: o hook beslemeli
// (AddPlayer tetiklenmezse bos kalir), bu ise gamestate'teki oyuncu dizisini
// DOGRUDAN okur -- offsetler sub_1401DB460 imzasindan turetildi.
struct GamePlayer {
    int  machineId;
    bool isHost;   // machineId == 1
    bool isMe;     // kayit adresi bizimkiyle ayni mi
};
std::vector<GamePlayer> GetGamePlayers();

// Oyuncu DB'sinde makineId==1 (host) olan kaydin HAM ADRESINI dondurur (yoksa 0).
// SaveTransfer "herkese zorla" bunu sub_140D86400'e hedef peer olarak verir.
uintptr_t GetHostPlayerEntry();
void ClearLobbyPlayers();

extern uintptr_t g_vtable_RemoveProductionLine;
extern char g_lastRemoveProductionLineSnapshot[256];
extern bool g_hasRemoveProductionLineSnapshot;

void SpamRemoveProductionLines();

bool ForceStartGame();

bool ForceKickBanVisible();
bool IsKickBanVisibleForced();

void SetBindGameKickToBotKick(bool enabled);
bool IsBindGameKickToBotKickEnabled();

bool SendReopenLobbyCommand();
bool SendRequestGameStateSync();

// Oyuncu veritabanini konsola doker: resync bayragi, oyuncu sayisi,
// makine kimlikleri ve BIZ kayitli miyiz.
void DumpPlayerDatabase();

// Resync spam: CRequestGameStateSynchCommand'i araliksiz gonderir.
// Komut lockstep'te her istemcide calisir -> herkeste resync bildirimi.
// Sadece OYUN ICINDE calisir (gamestate+2617 bayragi lobide 0).
void ToggleResyncSpam(bool enable);
bool IsResyncSpamEnabled();
int  GetResyncSpamSent();
void SetResyncSpamInterval(int ms);
int  GetResyncSpamInterval();

bool SendCountryBuff(int countryIndex, uint32_t multiplier);
bool IsBuffCmdCaptured();
bool IsBuffReplayPending();
int GetBuffCapturedCount();
bool IsCountryBuffCaptured(int countryIndex);
const char *GetBuffCountryName(int countryIndex);
int GetBuffMaxSlots();
void ResetAllBuffSnapshots();

void ForceDisconnectToMenu();
void SetAllowNextStateChange(bool allow);

void SetRttiVtable(const char *classKey, uintptr_t vtable);

void ToggleYesman();
void ToggleManpower();
void ToggleAllowDiplo();
void ToggleNuke();
void ToggleObserver();
void ToggleXP();

extern int g_activeSpoofEventId;
extern int g_activeSpoofOptionIndex;
extern bool g_enableEventSpoofing;
extern bool g_antiDesyncEnabled;
extern bool g_antiMoveEnabled;
extern bool g_antiNavalEnabled;
extern bool g_antiCountryEnabled;
extern bool g_antiReadyEnabled;
extern bool g_antiBookmarkEnabled;
extern bool g_antiChatEnabled;
extern int g_blockedDesyncCount;

extern bool g_netAnalyzerEnabled;
struct NetPacketLog {
    char time[16];
    char rttiName[64];
    uintptr_t vtableAddr;
    char hex[128];
};
extern std::vector<NetPacketLog> g_netPacketLogs;
extern std::mutex g_netPacketLogsMutex;
void ClearNetPacketLogs();
std::vector<NetPacketLog> GetNetPacketLogsCopy();

extern bool g_isScanningModTags;
extern int g_scannedTagCount;
void ScanForCustomDiffTags();
void ResetScannedTags();


// ── Event odul sistemi ──────────────────────────────────────────────────
// Oyunun bekleyen (pending) event listesini okur ve secilen option'i
// CSelectEventOptionCommand olarak network uzerinden gonderir.
// Odulun icerigi event script'inde sabittir; kontrol edebildigimiz sey
// odulun HANGI ulkeye gidecegi (scope) ve HANGI option'in secildigi.
struct PendingEventInfo {
  int key;          // pending listedeki anahtar (komutun +0x28 alani)
  int eventId;      // CEvent +0x0C
  int optionCount;  // CEvent +0x374
  int scopeCountry; // EventScope +0x08 — odulun sahibi
  uintptr_t pEvent;
  uintptr_t pScope;
};

std::vector<PendingEventInfo> GetPendingEvents();
int GetPendingEventCount();
// overrideEvent verilirse pendingKey sadece TASIYICI olarak kullanilir ve
// komut o event yerine overrideEvent'i calistirir (MP-guvenli odul yolu).
bool SelectEventOption(int pendingKey, int optionIndex,
                       int targetCountryTag = 0,
                       void *overrideEvent = nullptr);

// "generic.1012" gibi bir ID'den CEvent* dondurur (yoksa nullptr).
void *LookupEventByName(const char *eventIdStr);

// ── Odul kuyrugu ────────────────────────────────────────────────────────
// RequestReward: kuyruga bir odul ekler. Sonraki haber event'i geldiginde
// o event tasiyici olarak kullanilir ve odul otomatik gonderilir.
// Tekrar odul icin tekrar cagrilir. targetTag 0 -> kendi ulkemiz.
void RequestReward(const char *eventId, int optionIndex, int targetTag = 0);
void CancelRewardQueue();
int GetRewardQueueCount();
int GetRewardSentCount();
void DumpPendingEvents();
void ResolveEventOffsets();
bool IsEventSystemReady();
bool IsEventGameStateResolved();
unsigned int ResolveEventId(const char *eventIdStr);
bool FireEvent(const char *eventIdStr, int targetCountryTag,
               int *outKey = nullptr);
} // namespace GameManager
