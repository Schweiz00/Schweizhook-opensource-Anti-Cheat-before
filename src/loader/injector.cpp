#include "injector.h"
#include <tlhelp32.h>
#include <iostream>

namespace Loader {

    DWORD GetProcessIdByName(const std::wstring& processName) {
        DWORD pid = 0;
        HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snapshot != INVALID_HANDLE_VALUE) {
            PROCESSENTRY32W processEntry;
            processEntry.dwSize = sizeof(processEntry);

            if (Process32FirstW(snapshot, &processEntry)) {
                do {
                    if (processName == processEntry.szExeFile) {
                        pid = processEntry.th32ProcessID;
                        break;
                    }
                } while (Process32NextW(snapshot, &processEntry));
            }
            CloseHandle(snapshot);
        }
        return pid;
    }

    bool InjectDLL(DWORD processId, const std::string& dllPath) {
        HANDLE hProcess = OpenProcess(PROCESS_ALL_ACCESS, FALSE, processId);
        if (!hProcess) {
            std::cerr << "[ERROR] Could not open process. Error: " << GetLastError() << std::endl;
            return false;
        }

        void* pRemoteBuf = VirtualAllocEx(hProcess, NULL, dllPath.size() + 1, MEM_COMMIT, PAGE_READWRITE);
        if (!pRemoteBuf) {
            std::cerr << "[ERROR] Could not allocate memory in target process." << std::endl;
            CloseHandle(hProcess);
            return false;
        }

        if (!WriteProcessMemory(hProcess, pRemoteBuf, (void*)dllPath.c_str(), dllPath.size() + 1, NULL)) {
            std::cerr << "[ERROR] Could not write to target process memory." << std::endl;
            VirtualFreeEx(hProcess, pRemoteBuf, 0, MEM_RELEASE);
            CloseHandle(hProcess);
            return false;
        }

        HMODULE hKernel32 = GetModuleHandleA("kernel32.dll");
        if (!hKernel32) {
            std::cerr << "[ERROR] Could not get handle for kernel32.dll" << std::endl;
            VirtualFreeEx(hProcess, pRemoteBuf, 0, MEM_RELEASE);
            CloseHandle(hProcess);
            return false;
        }

        FARPROC pLoadLibrary = GetProcAddress(hKernel32, "LoadLibraryA");
        if (!pLoadLibrary) {
            std::cerr << "[ERROR] Could not find LoadLibraryA address." << std::endl;
            VirtualFreeEx(hProcess, pRemoteBuf, 0, MEM_RELEASE);
            CloseHandle(hProcess);
            return false;
        }

        HANDLE hThread = CreateRemoteThread(hProcess, NULL, 0, (LPTHREAD_START_ROUTINE)pLoadLibrary, pRemoteBuf, 0, NULL);
        if (!hThread) {
            std::cerr << "[ERROR] Could not create remote thread." << std::endl;
            VirtualFreeEx(hProcess, pRemoteBuf, 0, MEM_RELEASE);
            CloseHandle(hProcess);
            return false;
        }

        WaitForSingleObject(hThread, INFINITE);

        CloseHandle(hThread);
        VirtualFreeEx(hProcess, pRemoteBuf, 0, MEM_RELEASE);
        CloseHandle(hProcess);

        return true;
    }

    bool IsProcessRunning(const std::wstring& processName) {
        return GetProcessIdByName(processName) != 0;
    }
}
