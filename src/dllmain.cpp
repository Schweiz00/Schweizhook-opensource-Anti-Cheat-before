#include "config.h"
#include "game/game_manager.h"
#include "hooks/dx11_hook.h"
#include "hooks/hook_manager.h"
#include "utils/crash_logger.h"
#include <thread>
#include <iostream>


HMODULE g_hModule = nullptr;

DWORD WINAPI MainThread(LPVOID lpParam) {
  g_hModule = static_cast<HMODULE>(lpParam);

  // Konsolu otomatik ac (Her zaman ac ki cout cokmesin, gerekirse gizle)
  if (Config::DEBUG_MODE) {
      AllocConsole();
      FILE* fp;
      freopen_s(&fp, "CONOUT$", "w", stdout);
      freopen_s(&fp, "CONOUT$", "w", stderr);
      freopen_s(&fp, "CONIN$", "r", stdin);
      SetConsoleTitleA("HOI4 - SchweizHook DebugConsole");
      std::cout << "[+] SchweizHook Konsolu Otomatik Acildi!" << std::endl;
  }

  CrashLogger::Initialize();

  LOG("Oyun modullerinin yuklenmesi bekleniyor...");
  HMODULE hGameModule = nullptr;
  for (int wait = 0; wait < 60; wait++) { // Max 6 saniye (100ms * 60)
      hGameModule = GetModuleHandleA("hoi4.exe");
      if (hGameModule) {
          // PE header'ini dogrula - modul tam yuklendi mi?
          __try {
              IMAGE_DOS_HEADER* dos = (IMAGE_DOS_HEADER*)hGameModule;
              if (dos->e_magic == IMAGE_DOS_SIGNATURE) {
                  IMAGE_NT_HEADERS* nt = (IMAGE_NT_HEADERS*)((uintptr_t)hGameModule + dos->e_lfanew);
                  if (nt->Signature == IMAGE_NT_SIGNATURE && nt->OptionalHeader.SizeOfImage > 0x1000000) {
                      LOG_OK("HOI4 modulu dogrulandi: Base=0x" << std::hex << (uintptr_t)hGameModule 
                             << " Size=" << std::dec << (nt->OptionalHeader.SizeOfImage / 1024 / 1024) << " MB");
                      break;
                  }
              }
          } __except(EXCEPTION_EXECUTE_HANDLER) {}
      }
      Sleep(100);
  }
  if (!hGameModule) {
      LOG_ERR("hoi4.exe modulu bulunamadi! Cikiliyor...");
      FreeLibraryAndExitThread(g_hModule, 0);
      return 0;
  }

  // Steam API'nin yuklenmesini bekle
  for (int wait = 0; wait < 30; wait++) {
      if (GetModuleHandleA("steam_api64.dll")) break;
      Sleep(100);
  }

  static volatile bool s_bIsInjecting = true;
  CreateThread(NULL, 0, [](LPVOID) -> DWORD {
      HWND hwndConsole = GetConsoleWindow();
      while (s_bIsInjecting) {
          if (hwndConsole) {
              PostMessage(hwndConsole, WM_KEYDOWN, VK_RETURN, 0);
              PostMessage(hwndConsole, WM_KEYUP, VK_RETURN, 0);
          }
          Sleep(500); 
      }
      return 0;
  }, NULL, 0, NULL);

  if (!HookManager::Initialize()) {
    Sleep(3000);
    FreeLibraryAndExitThread(g_hModule, 0);
    return 0;
  }

  if (!GameManager::Initialize()) {
    Sleep(3000);
    FreeLibraryAndExitThread(g_hModule, 0);
    return 0;
  }

  GameManager::HookGameFunctions();
  GameManager::DumpStaticMemory();

  if (!DX11Hook::Initialize()) {
    LOG_ERR("DX11 Hook baslatilamadi!");
  }
  ULONGLONG lastPauseTime = 0;
  while (true) {
    if (GetAsyncKeyState(Config::UNHOOK_KEY) & 0x8000) {
      break;
    }
    
    static bool infinitePauseSent = false;
    if (GameManager::IsInfinitePauseEnabled()) {
        if (!infinitePauseSent) {
            GameManager::SetPauseBypass(); // Hook'un bu pause'u gecirmesi icin
            GameManager::PauseGameCmd();
            infinitePauseSent = true;
        }
    } else {
        infinitePauseSent = false; // Toggle kapatilinca bayrak sifirla
    }

    Sleep(10);
  }

  LOG("Temizlik baslatiliyor...");
  DX11Hook::Shutdown();
  HookManager::Shutdown();
  CrashLogger::Shutdown();

  LOG_OK("Temizlik tamamlandi. Gule gule!");
  Sleep(500);

  FreeLibraryAndExitThread(g_hModule, 0);

  return 0;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call,
                      LPVOID lpReserved) {
  switch (ul_reason_for_call) {
  case DLL_PROCESS_ATTACH: {
    DisableThreadLibraryCalls(hModule);

    HANDLE hThread = CreateThread(nullptr, 0, MainThread, hModule, 0, nullptr);

    if (hThread)
      CloseHandle(hThread);
    break;
  }
  case DLL_PROCESS_DETACH:
    break;
  }

  return TRUE;
}
