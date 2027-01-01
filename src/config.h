#pragma once

/*
 * HOI4 Trainer
 */

#include <Windows.h>
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace Config {
// PROJECT_NAME / VERSION kaldirildi — kimse referans etmiyordu ve
// literal olarak .rdata'da plaintext "SchweizHook" birakiyordu.
constexpr int MENU_TOGGLE_KEY = VK_INSERT;
constexpr int UNHOOK_KEY = VK_END;

constexpr float MENU_WIDTH = 480.0f;
constexpr float MENU_HEIGHT = 600.0f;

  static constexpr bool DEBUG_MODE = false;
} // namespace Config

extern HMODULE g_hModule;

#define LOG(msg)                                                               \
  do {                                                                         \
    if (Config::DEBUG_MODE) std::cout << "[HOI4] " << msg << std::endl;        \
  } while (0)

#define LOG_OK(msg)                                                            \
  do {                                                                         \
    if (Config::DEBUG_MODE) std::cout << "[HOI4 OK] " << msg << std::endl;     \
  } while (0)

#define LOG_ERR(msg)                                                           \
  do {                                                                         \
    if (Config::DEBUG_MODE) std::cerr << "[HOI4 ERR] " << msg << std::endl;    \
  } while (0)

#define LOG_WARN(msg)                                                          \
  do {                                                                         \
    if (Config::DEBUG_MODE) std::cout << "[HOI4 WARN] " << msg << std::endl;   \
  } while (0)
