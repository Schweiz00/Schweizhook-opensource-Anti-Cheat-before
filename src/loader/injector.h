#pragma once
#include <windows.h>
#include <string>
#include <vector>

namespace Loader {
    // Finds the process ID by name
    DWORD GetProcessIdByName(const std::wstring& processName);

    // Injects a DLL into a process using LoadLibraryA
    bool InjectDLL(DWORD processId, const std::string& dllPath);

    // Checks if a process is running
    bool IsProcessRunning(const std::wstring& processName);
}
