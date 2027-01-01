#include <windows.h>
#include <filesystem>
#include <string>
#include <random>
#include "ui.h"

namespace fs = std::filesystem;

std::string GenerateRandomString(size_t length) {
    const std::string characters = "abcdefghijklmnopqrstuvwxyz0123456789";
    std::random_device rd;
    std::mt19937 generator(rd());
    std::uniform_int_distribution<> distribution(0, characters.size() - 1);

    std::string randomString;
    for (size_t i = 0; i < length; ++i) {
        randomString += characters[distribution(generator)];
    }
    return randomString;
}

int APIENTRY wWinMain(_In_ HINSTANCE hInstance,
    _In_opt_ HINSTANCE hPrevInstance,
    _In_ LPWSTR    lpCmdLine,
    _In_ int       nCmdShow)
{
    char szExeFileName[MAX_PATH];
    GetModuleFileNameA(NULL, szExeFileName, MAX_PATH);
    std::string currentPath = szExeFileName;

    std::string newName = GenerateRandomString(12) + ".exe";
    std::filesystem::path p(currentPath);
    std::filesystem::path newPath = p.parent_path() / newName;

    // Stealth: Rename the executable while it's running
    MoveFileA(currentPath.c_str(), newPath.string().c_str());

    // Launch UI
    UI::RunMainWindow();

    return 0;
}
