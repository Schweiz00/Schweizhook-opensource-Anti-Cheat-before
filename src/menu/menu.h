#pragma once

/*
 * IMGUI MENÜ
 * Yeşil/Kırmızı durum noktaları
 * Sayısal Tag ID ile ülke değiştirme
 */

#include "../config.h"
#include "../game/game_structs.h"

namespace Menu {
void SetupStyle();
void Render();
void RenderBackgroundVideo(); // New function for rendering video bg

enum class Lang { TR, EN };
inline Lang currentLanguage = Lang::TR;

// Localization helper
inline const char* Loc(const char* tr, const char* en) {
    return (currentLanguage == Lang::TR) ? tr : en;
}

struct MenuState {
  // Lobby
  bool joinAsGhost = false;
  bool fakeHost = false;
  bool crasherEnabled = false;
  int tagSwitchID = 1; // Sayısal ülke ID (1=GER)
  int gameSpeed = 3;
  int boostAmount = 100;

  // In-game
  bool fogOfWar = false;
  bool allowTraits = false;
  bool debugMode = false;

  // Spoof
  bool spoofSteamName = false;
  char spoofName[64] = "Player";

  // Current tab
  int currentTab = 0;
  
  // Video Settings
  int currentVideoBg = 0; // 0 = TLOU, 1 = Kizlar
};

inline MenuState g_state;

} // namespace Menu
