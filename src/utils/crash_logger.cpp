#include "crash_logger.h"
#include <iostream>
#include <fstream>
#include <sstream>
#include <iomanip>
#include <ShlObj.h>
#include <DbgHelp.h>
#include <Psapi.h>

#pragma comment(lib, "Dbghelp.lib")

namespace CrashLogger {
    PVOID pHandler = nullptr;

    const char* GetExceptionCodeString(DWORD code) {
        switch (code) {
        case EXCEPTION_ACCESS_VIOLATION: return "EXCEPTION_ACCESS_VIOLATION";
        case EXCEPTION_ARRAY_BOUNDS_EXCEEDED: return "EXCEPTION_ARRAY_BOUNDS_EXCEEDED";
        case EXCEPTION_BREAKPOINT: return "EXCEPTION_BREAKPOINT";
        case EXCEPTION_DATATYPE_MISALIGNMENT: return "EXCEPTION_DATATYPE_MISALIGNMENT";
        case EXCEPTION_FLT_DENORMAL_OPERAND: return "EXCEPTION_FLT_DENORMAL_OPERAND";
        case EXCEPTION_FLT_DIVIDE_BY_ZERO: return "EXCEPTION_FLT_DIVIDE_BY_ZERO";
        case EXCEPTION_FLT_INEXACT_RESULT: return "EXCEPTION_FLT_INEXACT_RESULT";
        case EXCEPTION_FLT_INVALID_OPERATION: return "EXCEPTION_FLT_INVALID_OPERATION";
        case EXCEPTION_FLT_OVERFLOW: return "EXCEPTION_FLT_OVERFLOW";
        case EXCEPTION_FLT_STACK_CHECK: return "EXCEPTION_FLT_STACK_CHECK";
        case EXCEPTION_FLT_UNDERFLOW: return "EXCEPTION_FLT_UNDERFLOW";
        case EXCEPTION_ILLEGAL_INSTRUCTION: return "EXCEPTION_ILLEGAL_INSTRUCTION";
        case EXCEPTION_IN_PAGE_ERROR: return "EXCEPTION_IN_PAGE_ERROR";
        case EXCEPTION_INT_DIVIDE_BY_ZERO: return "EXCEPTION_INT_DIVIDE_BY_ZERO";
        case EXCEPTION_INT_OVERFLOW: return "EXCEPTION_INT_OVERFLOW";
        case EXCEPTION_INVALID_DISPOSITION: return "EXCEPTION_INVALID_DISPOSITION";
        case EXCEPTION_NONCONTINUABLE_EXCEPTION: return "EXCEPTION_NONCONTINUABLE_EXCEPTION";
        case EXCEPTION_PRIV_INSTRUCTION: return "EXCEPTION_PRIV_INSTRUCTION";
        case EXCEPTION_SINGLE_STEP: return "EXCEPTION_SINGLE_STEP";
        case EXCEPTION_STACK_OVERFLOW: return "EXCEPTION_STACK_OVERFLOW";
        default: return "UNKNOWN_EXCEPTION";
        }
    }

    // Crash adresinin hangi modüle ait olduğunu bul
    static void GetModuleFromAddress(uintptr_t address, char* outModule, size_t outSize, uintptr_t* outOffset) {
        strncpy(outModule, "UNKNOWN", outSize - 1);
        *outOffset = 0;

        HMODULE hMods[256];
        DWORD cbNeeded;
        HANDLE hProcess = GetCurrentProcess();

        if (EnumProcessModules(hProcess, hMods, sizeof(hMods), &cbNeeded)) {
            int modCount = cbNeeded / sizeof(HMODULE);
            for (int i = 0; i < modCount; i++) {
                MODULEINFO mi;
                if (GetModuleInformation(hProcess, hMods[i], &mi, sizeof(mi))) {
                    uintptr_t modBase = (uintptr_t)mi.lpBaseOfDll;
                    uintptr_t modEnd = modBase + mi.SizeOfImage;
                    if (address >= modBase && address < modEnd) {
                        GetModuleFileNameA(hMods[i], outModule, (DWORD)outSize);
                        // Sadece dosya adını göster
                        char* lastSlash = strrchr(outModule, '\\');
                        if (lastSlash) {
                            memmove(outModule, lastSlash + 1, strlen(lastSlash + 1) + 1);
                        }
                        *outOffset = address - modBase;
                        return;
                    }
                }
            }
        }
    }

    // Stack walk ile çağrı zincirini oluştur
    static void BuildStackTrace(PCONTEXT ctx, std::stringstream& ss) {
        ss << "\n--- STACK TRACE ---\n";

#ifdef _M_AMD64
        // Manuel stack walk: RBP zincirini takip et (en güvenilir yöntem)
        // StackWalk64 sembol sunucusu ister, biz sadece return address'leri toplarız
        uintptr_t rip = ctx->Rip;
        uintptr_t rsp = ctx->Rsp;
        
        // İlk frame: Crash noktası
        char modName[256] = {0};
        uintptr_t modOffset = 0;
        GetModuleFromAddress(rip, modName, sizeof(modName), &modOffset);
        ss << "  [0] 0x" << std::hex << rip << " (" << modName << "+0x" << modOffset << ")\n";

        // RSP'den return address'leri tara (basit ama etkili)
        int frameCount = 1;
        for (int i = 0; i < 128 && frameCount < 16; i++) {
            __try {
                uintptr_t stackVal = *(uintptr_t*)(rsp + i * 8);
                // Makul bir kod adresi mi kontrol et
                if (stackVal > 0x10000 && stackVal < 0x7FFFFFFFFFFF) {
                    MEMORY_BASIC_INFORMATION mbi;
                    if (VirtualQuery((void*)stackVal, &mbi, sizeof(mbi)) != 0) {
                        if ((mbi.State == MEM_COMMIT) && 
                            (mbi.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY))) {
                            char fModName[256] = {0};
                            uintptr_t fModOffset = 0;
                            GetModuleFromAddress(stackVal, fModName, sizeof(fModName), &fModOffset);
                            ss << "  [" << std::dec << frameCount << "] 0x" << std::hex << stackVal 
                               << " (" << fModName << "+0x" << fModOffset << ")\n";
                            frameCount++;
                        }
                    }
                }
            } __except(EXCEPTION_EXECUTE_HANDLER) {
                break;
            }
        }
        
        if (frameCount <= 1) {
            ss << "  (Stack trace alinamadi)\n";
        }
#else
        ss << "  (x86 stack trace desteklenmiyor)\n";
#endif
    }

    LONG WINAPI UnhandledExceptionFilter(PEXCEPTION_POINTERS pExceptionInfo) {
        DWORD ExceptionCode = pExceptionInfo->ExceptionRecord->ExceptionCode;

        std::stringstream ss;
        ss << "================ CRASH DETECTED ================\n";
        ss << "Exception Code: 0x" << std::hex << std::uppercase << ExceptionCode 
           << " (" << GetExceptionCodeString(ExceptionCode) << ")\n";
        ss << "Exception Address: 0x" << pExceptionInfo->ExceptionRecord->ExceptionAddress << "\n";

        // Crash adresinin modülünü bul
        char crashModule[256] = {0};
        uintptr_t crashOffset = 0;
        GetModuleFromAddress((uintptr_t)pExceptionInfo->ExceptionRecord->ExceptionAddress, 
                             crashModule, sizeof(crashModule), &crashOffset);
        ss << "Crash Module: " << crashModule << " + 0x" << std::hex << crashOffset << "\n";

        // Memory Access Violation Details
        if (ExceptionCode == EXCEPTION_ACCESS_VIOLATION || ExceptionCode == EXCEPTION_IN_PAGE_ERROR) {
            ULONG_PTR* info = pExceptionInfo->ExceptionRecord->ExceptionInformation;
            if (pExceptionInfo->ExceptionRecord->NumberParameters >= 2) {
                const char* accessType = (info[0] == 0) ? "Read" : (info[0] == 1) ? "Write" : "Execution";
                ss << "Operation: " << accessType << " on Memory Address: 0x" << info[1] << "\n";
            }
        }

        // Registers (x64)
#ifdef _M_AMD64
        auto ctx = pExceptionInfo->ContextRecord;
        ss << "\n--- REGISTERS ---\n";
        ss << "RAX: 0x" << ctx->Rax << "  RBX: 0x" << ctx->Rbx << "  RCX: 0x" << ctx->Rcx << "\n";
        ss << "RDX: 0x" << ctx->Rdx << "  RSI: 0x" << ctx->Rsi << "  RDI: 0x" << ctx->Rdi << "\n";
        ss << "RBP: 0x" << ctx->Rbp << "  RSP: 0x" << ctx->Rsp << "  RIP: 0x" << ctx->Rip << "\n";
        ss << "R8 : 0x" << ctx->R8  << "  R9 : 0x" << ctx->R9  << "  R10: 0x" << ctx->R10 << "\n";
        ss << "R11: 0x" << ctx->R11 << "  R12: 0x" << ctx->R12 << "  R13: 0x" << ctx->R13 << "\n";
        ss << "R14: 0x" << ctx->R14 << "  R15: 0x" << ctx->R15 << "\n";

        // Stack trace
        BuildStackTrace(ctx, ss);
#endif

        // Yüklü modüller listesi (crash debug için çok önemli)
        ss << "\n--- LOADED MODULES ---\n";
        HMODULE hMods[128];
        DWORD cbNeeded;
        if (EnumProcessModules(GetCurrentProcess(), hMods, sizeof(hMods), &cbNeeded)) {
            int modCount = cbNeeded / sizeof(HMODULE);
            if (modCount > 32) modCount = 32; // İlk 32 modül yeterli
            for (int i = 0; i < modCount; i++) {
                char modName[256] = {0};
                MODULEINFO mi;
                GetModuleFileNameA(hMods[i], modName, sizeof(modName));
                GetModuleInformation(GetCurrentProcess(), hMods[i], &mi, sizeof(mi));
                char* lastSlash = strrchr(modName, '\\');
                if (lastSlash) lastSlash++; else lastSlash = modName;
                ss << "  " << lastSlash << " [0x" << std::hex << (uintptr_t)mi.lpBaseOfDll 
                   << " - 0x" << ((uintptr_t)mi.lpBaseOfDll + mi.SizeOfImage) << "]\n";
            }
        }

        ss << "================================================\n";

        // Print to Console
        std::cerr << "\n\n" << ss.str() << "\n";
        
        // Desktop logging disabled per user request

        return EXCEPTION_CONTINUE_SEARCH;
    }

    static LPTOP_LEVEL_EXCEPTION_FILTER pOriginalFilter = nullptr;

    void Initialize() {
        pOriginalFilter = ::SetUnhandledExceptionFilter(UnhandledExceptionFilter);
    }

    void Shutdown() {
        ::SetUnhandledExceptionFilter(pOriginalFilter);
    }
}
