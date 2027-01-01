#pragma once

#include <windows.h>
#include <string>
#include <vector>

namespace SchweizHook {


extern bool bLobbyHostRemoval;  // KILL Lobby INSTANTLY
extern bool bSpoofSteam;       // Spoof Steam Name
extern bool bRefuseConnect;     // AntiBan
extern bool bMPLobby;          // Multiplayer Lobby Hack
extern bool bGhost2;           // Join as Ghost
extern bool bHotJoin;          // Hotjoin Bypass
extern bool bChecksum;         // Checksum Bypass
extern int  iChecksumTargetState; // 16 -> hangi state'e rewrite (default 13)
extern bool bPasswordBypass;   // Password Bypass (sifre atlatma)
extern int  iPasswordTargetState; // 17 -> hangi state'e forge (default 6)
extern char PlayerNameBuf[64]; // Fake Name buffer
extern int gMachineID;         // Ghost Join Machine ID


extern bool bFreeTemp;         // Free Templates
extern bool bFreeUpgrade;      // Free Upgrades
extern bool bSeeCombat;        // See All Combat
extern bool bCrasher;          // Crasher toggle
extern bool g_ghostPause;      // Ghost Pause


extern bool bShowPlayers;      // Show Players
extern bool bLog;              // HOI4 Log
extern bool bFindChost;        // Show Host IP
extern bool bDebug;            // Debug console


extern bool bFOWPatched;
extern bool bAllowTraitsPatched;
extern bool bDebugPatched;


struct CountryBoost {
    void* pGameCString;   // CString* pointer
    const char* pName;
    float currentValue;
    float defaultValue;
    int tagId;
};
extern std::vector<CountryBoost> gCountryBoosts;
extern int current_item;
extern int boost;
extern char BoostBuffer[32];
extern char TagBuffer[32];


extern std::string CurrentHost;
extern std::vector<std::string> IPVector;
extern bool bAddress;          // Gecici flag


void Initialize();
void UpdatePerFrame();


void OnLogStream(const char* log);
void OnOperator(__int64* log);
bool OnNetDisconnect(void* pThis);
bool OnSetState(__int64 pThis, int& a2);
const char *StateName(int s);  // CSession durum numarasi -> isim
bool OnMatchMakingLeave(void* pThis);


void ToggleMultiplayerLobbyHack(bool enable);
void FreeTemplate();
void FreeXP();
void SeeCombat();
void UnSeeCombat();
void ToggleFOW();
void ToggleAllowTraits();
void EnableDebugPatch();


void CrasherCmd(int a1);
void StartGameCmd();
void EnableAIOnAll(bool enable);
void EnableAIByID(int id, bool enable);
void GhostPauseCmd();
void InfinitePauseCmd();
void IncreaseSpeedCmd();
void TagSwitchCmd(int tag);
void BoostCmd(int boostAmount);


void InitCountryBoosts();

} // namespace SchweizHook
