#pragma once

// Pattern imzalar? yerel olarak g?m?l? patterns_data.h i?inden y?klenir.

#include "../config.h"

// Forward declaration for CCommand
struct CCommand {
  char pad[64];
};

struct CCrash : CCommand {};
struct CAiEnableCommand : CCommand {};
struct CMultiplayerConfig {};

namespace GameStructs {
namespace Signatures {
// Tum pointer'lar PatternProvider::LoadFromJson() ile doldurulur.
// C++17 inline degisken: tum TU'lar ayni tek ornege referans verir.

// ── CSessionPost ──
inline const char *CSessionPost_Pattern = nullptr;
inline const char *CSessionPost_Mask = nullptr;

// ── CSessionPost V2 (fonksiyon ortasi match; geri gitmek icin StartOffset) ──
inline const char *CSessionPost_PatternV2 = nullptr;
inline const char *CSessionPost_MaskV2 = nullptr;
inline constexpr int CSessionPost_V2_StartOffset = -0x1C;

// ── CGameStateSetPlayer ──
inline const char *CGameStateSetPlayer_Pattern = nullptr;
inline const char *CGameStateSetPlayer_Mask = nullptr;
inline const char *CGameStateSetPlayer_PatternV1 = nullptr;
inline const char *CGameStateSetPlayer_MaskV1 = nullptr;

// ── iDebug ──
inline const char *Debug_FlagPattern = nullptr;
inline const char *Debug_FlagMask = nullptr;

// ── RandombLog / AntiCheat log flag ──
inline const char *AntiCheatLog_FlagPattern = nullptr;
inline const char *AntiCheatLog_FlagMask = nullptr;

// ── CLogStream (host IP grabber) ──
inline const char *CLogStream_Pattern = nullptr;
inline const char *CLogStream_Mask = nullptr;

// ── COperator (host IP grabber) ──
inline const char *COperator_Pattern = nullptr;
inline const char *COperator_Mask = nullptr;

// ── AllowTraits ──
inline const char *AllowTraits_Pattern = nullptr;
inline const char *AllowTraits_Mask = nullptr;

// ── pInstanceAddr (GameState global pointer) ──
inline const char *GameStateInstance_Pattern = nullptr;
inline const char *GameStateInstance_Mask = nullptr;

// ── CCrashFix (Crasher korumasi) ──
inline const char *CCrashFix_Pattern = nullptr;
inline const char *CCrashFix_Mask = nullptr;

// ── MultiplayerConfig (host detection) ──
inline const char *MultiConfig_Pattern = nullptr;
inline const char *MultiConfig_Mask = nullptr;

// ── GetCCommand (komut olusturucu) ──
inline const char *GetCCommand_Pattern = nullptr;
inline const char *GetCCommand_Mask = nullptr;

// ── SetAI ──
inline const char *SetAI_Pattern = nullptr;
inline const char *SetAI_Mask = nullptr;

// ── CAddPlayerCommand ──
inline const char *AddPlayer_Pattern = nullptr;
inline const char *AddPlayer_Mask = nullptr;

// ── CPauseGameFunc ──
inline const char *CPauseGameFunc_Pattern = nullptr;
inline const char *CPauseGameFunc_Mask = nullptr;

// ── CIncreaseSpeedFunc ──
inline const char *CIncreaseSpeedFunc_Pattern = nullptr;
inline const char *CIncreaseSpeedFunc_Mask = nullptr;

// ── CStartGameCommandFunc ──
inline const char *CStartGameCommandFunc_Pattern = nullptr;
inline const char *CStartGameCommandFunc_Mask = nullptr;

// ── CCrashFunc ──
inline const char *CCrashFunc_Pattern = nullptr;
inline const char *CCrashFunc_Mask = nullptr;

// ── CAddPlayerCommand V2 (IDA formatinda tuketilir) ──
inline const char *AddPlayerV2_Pattern = nullptr;
} // namespace Signatures

struct CGameState {
  char pad[0x10]; // Padding
  int countryId;  // Oyuncunun ülke ID'si
};

/*
 * HOI4'te ülkeler sayısal ID kullanır.
 * Debug modu açınca bu ID'leri görebilirsiniz.
 * Tag switch yaparken bu numaraları kullanın.
 *
 * NOT: Bu ID'ler modlara göre değişebilir!
 */
namespace CountryIDs {
// Majör Ülkeler
constexpr int GERMANY = 1; // GER
constexpr int ENGLAND = 2; // ENG
constexpr int SOVIET = 3;  // SOV
constexpr int ITALY = 4;   // ITA
constexpr int FRANCE = 5;  // FRA
constexpr int JAPAN = 6;   // JAP
constexpr int USA = 68;    // USA

// Diğer Ülkeler
constexpr int TURKEY = 65;      // TUR
constexpr int SPAIN = 48;       // SPR
constexpr int POLAND = 35;      // POL
constexpr int CHINA = 14;       // CHI
constexpr int CANADA = 10;      // CAN
constexpr int AUSTRALIA = 8;    // AST
constexpr int BRAZIL = 9;       // BRA
constexpr int MEXICO = 32;      // MEX
constexpr int CUBA = 72;        // CUB
constexpr int HUNGARY = 23;     // HUN
constexpr int ROMANIA = 42;     // ROM
constexpr int BULGARIA = 10;    // BUL
constexpr int FINLAND = 17;     // FIN
constexpr int SWEDEN = 55;      // SWE
constexpr int NORWAY = 34;      // NOR
constexpr int DENMARK = 15;     // DEN
constexpr int NETHERLANDS = 33; // HOL
constexpr int BELGIUM = 11;     // BEL
constexpr int GREECE = 21;      // GRE
constexpr int YUGOSLAVIA = 69;  // YUG
constexpr int PORTUGAL = 38;    // POR
} // namespace CountryIDs

struct CountryData {
  char tag[4] = {0};
  float politicalPower = 0.0f;
  float stability = 0.0f;
  float warSupport = 0.0f;
  int manpower = 0;
  float commandPower = 0.0f;
  float armyExperience = 0.0f;
  float navyExperience = 0.0f;
  float airExperience = 0.0f;
  bool aiEnabled = true;
};

struct LobbyData {
  bool isHost = false;
  int playerCount = 0;
  int gameSpeed = 3;
  bool isPaused = false;
};

struct GameFlags {
  bool debugMode = false;
  bool fogOfWar = true;
  bool allowTraits = false;
  bool instantConstruction = false;
  bool godMode = false;
};

struct ServerEntry {
  char serverName[128] = {0};
  char hostName[64] = {0};
  char password[64] = {0};
  int playerCount = 0;
  int maxPlayers = 0;
  bool hasPassword = false;
  bool isPublic = true;
  bool isRunning = false;
};

} // namespace GameStructs
