#include "ui.h"
#include <vector>
#include <thread>
#include <chrono>
#include <string>
#include <cstdio>
#include <algorithm>
#include <cmath>

#include "imgui.h"
#include "imgui_impl_win32.h"
#include "imgui_impl_dx11.h"
#include <d3d11.h>
#include <tchar.h>


#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"
#include "resource.h"
#include "ellie_bg_data.h"

// ================================================================
// Forward declarations (Loader namespace - injector.cpp)
// ================================================================
namespace Loader {
    DWORD GetProcessIdByName(const std::wstring& processName);
    bool InjectDLL(DWORD processId, const std::string& dllPath);
}
std::string GenerateRandomString(size_t length);

// ================================================================
// Resource extraction (embedded DLL)
// ================================================================
static bool ExtractResourceToFile(int resourceId, const std::string& targetPath) {
    HMODULE hModule = GetModuleHandleA(NULL);
    HRSRC hRes = FindResourceA(hModule, MAKEINTRESOURCEA(resourceId), (LPCSTR)RT_RCDATA);
    if (!hRes) return false;
    HGLOBAL hData = LoadResource(hModule, hRes);
    if (!hData) return false;
    DWORD size = SizeofResource(hModule, hRes);
    void* pData = LockResource(hData);
    HANDLE hFile = CreateFileA(targetPath.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hFile == INVALID_HANDLE_VALUE) return false;
    DWORD written;
    WriteFile(hFile, pData, size, &written, NULL);
    CloseHandle(hFile);
    return true;
}

// ================================================================
// ImGui WndProc handler (global scope - extern)
// ================================================================
extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

// ================================================================
// Global state (file-scope)
// ================================================================
static ID3D11Device*            g_pd3dDevice = nullptr;
static ID3D11DeviceContext*     g_pd3dDeviceContext = nullptr;
static IDXGISwapChain*          g_pSwapChain = nullptr;
static ID3D11RenderTargetView*  g_mainRenderTargetView = nullptr;
static bool                     g_imguiInitialized = false;

// Background
static ID3D11ShaderResourceView* g_pBgTexture = nullptr;
static int g_bgW = 0, g_bgH = 0;

static ID3D11ShaderResourceView* g_pEllieBg = nullptr;
static int g_ellieW = 0, g_ellieH = 0;

// App state
enum class AppState { WAITING_FOR_GAME, INJECTING, DONE };
static AppState  g_appState = AppState::WAITING_FOR_GAME;
static float     g_progress = 0.0f;
static bool      g_shouldClose = false;

static ImFont* g_fontMain = nullptr;
static ImFont* g_fontSmall = nullptr;
static ImFont* g_fontTitle = nullptr;

// ================================================================
// D3D11 helpers
// ================================================================
static void CreateRenderTarget() {
    ID3D11Texture2D* pBack = nullptr;
    g_pSwapChain->GetBuffer(0, IID_PPV_ARGS(&pBack));
    if (pBack) {
        g_pd3dDevice->CreateRenderTargetView(pBack, nullptr, &g_mainRenderTargetView);
        pBack->Release();
    }
}

static void CleanupRenderTarget() {
    if (g_mainRenderTargetView) { g_mainRenderTargetView->Release(); g_mainRenderTargetView = nullptr; }
}

static bool CreateDeviceD3D(HWND hWnd) {
    DXGI_SWAP_CHAIN_DESC sd = {};
    sd.BufferCount = 2;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferDesc.RefreshRate.Numerator = 60;
    sd.BufferDesc.RefreshRate.Denominator = 1;
    sd.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hWnd;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    D3D_FEATURE_LEVEL featureLevel;
    const D3D_FEATURE_LEVEL levels[2] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0 };
    HRESULT hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0,
        levels, 2, D3D11_SDK_VERSION, &sd, &g_pSwapChain, &g_pd3dDevice, &featureLevel, &g_pd3dDeviceContext);
    if (hr == DXGI_ERROR_UNSUPPORTED)
        hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0,
            levels, 2, D3D11_SDK_VERSION, &sd, &g_pSwapChain, &g_pd3dDevice, &featureLevel, &g_pd3dDeviceContext);
    if (FAILED(hr)) return false;

    CreateRenderTarget();
    return true;
}

static void CleanupDeviceD3D() {
    CleanupRenderTarget();
    if (g_pSwapChain)        { g_pSwapChain->Release();        g_pSwapChain = nullptr; }
    if (g_pd3dDeviceContext) { g_pd3dDeviceContext->Release();  g_pd3dDeviceContext = nullptr; }
    if (g_pd3dDevice)        { g_pd3dDevice->Release();         g_pd3dDevice = nullptr; }
}

// ================================================================
// WndProc
// ================================================================
static LRESULT WINAPI WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (g_imguiInitialized) {
        if (ImGui_ImplWin32_WndProcHandler(hWnd, msg, wParam, lParam))
            return true;
    }

    switch (msg) {
    case WM_SIZE:
        if (g_pd3dDevice && wParam != SIZE_MINIMIZED) {
            CleanupRenderTarget();
            if (g_pSwapChain) g_pSwapChain->ResizeBuffers(0, 0, 0, DXGI_FORMAT_UNKNOWN, 0);
            CreateRenderTarget();
        }
        return 0;
    case WM_DESTROY:
        ::PostQuitMessage(0);
        return 0;
    }
    return ::DefWindowProcW(hWnd, msg, wParam, lParam);
}

// ================================================================
// Texture loader
// ================================================================
static bool LoadTextureFromMemory(const void* data, size_t size,
    ID3D11ShaderResourceView** outSRV, int* outW, int* outH)
{
    if (!data || size == 0) return false;
    int w = 0, h = 0;
    unsigned char* pixels = stbi_load_from_memory((const stbi_uc*)data, (int)size, &w, &h, NULL, 4);
    if (!pixels) return false;

    D3D11_TEXTURE2D_DESC desc = {};
    desc.Width = w;
    desc.Height = h;
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_DEFAULT;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA sub = {};
    sub.pSysMem = pixels;
    sub.SysMemPitch = w * 4;

    ID3D11Texture2D* pTex = nullptr;
    g_pd3dDevice->CreateTexture2D(&desc, &sub, &pTex);
    stbi_image_free(pixels);
    if (!pTex) return false;

    D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
    srvDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    srvDesc.Texture2D.MipLevels = 1;
    g_pd3dDevice->CreateShaderResourceView(pTex, &srvDesc, outSRV);
    pTex->Release();

    *outW = w;
    *outH = h;
    return true;
}

static bool LoadTextureFromResource(int resourceId, ID3D11ShaderResourceView** outSRV, int* outW, int* outH) {
    HMODULE hModule = GetModuleHandleA(NULL);
    HRSRC hRes = FindResourceA(hModule, MAKEINTRESOURCEA(resourceId), (LPCSTR)RT_RCDATA);
    if (!hRes) return false;
    HGLOBAL hData = LoadResource(hModule, hRes);
    if (!hData) return false;
    DWORD size = SizeofResource(hModule, hRes);
    void* pData = LockResource(hData);
    return LoadTextureFromMemory(pData, size, outSRV, outW, outH);
}

// ================================================================
// Injector thread
// ================================================================
static void InjectorThread() {
    g_appState = AppState::WAITING_FOR_GAME;

    DWORD pid = 0;
    while (pid == 0) {
        pid = Loader::GetProcessIdByName(L"hoi4.exe");
        if (pid == 0) std::this_thread::sleep_for(std::chrono::milliseconds(500));
    }

    // DRM/SteamStub atlatilana ve oyun tamamen acilana kadar pencereyi bekle
    HWND hGameWnd = NULL;
    while (!hGameWnd) {
        struct EnumData { DWORD pid; HWND hwnd; } data = { pid, NULL };
        EnumWindows([](HWND hwnd, LPARAM lParam) -> BOOL {
            EnumData* pData = (EnumData*)lParam;
            DWORD processId = 0;
            GetWindowThreadProcessId(hwnd, &processId);
            if (processId == pData->pid && IsWindowVisible(hwnd)) {
                pData->hwnd = hwnd;
                return FALSE; // bulundu, donguyu durdur
            }
            return TRUE;
        }, (LPARAM)&data);
        hGameWnd = data.hwnd;
        if (!hGameWnd) std::this_thread::sleep_for(std::chrono::milliseconds(1000));
    }

    // [KRITIK DUZELTME] Oyun motorunun baslamasini bekliyoruz.
    // Eskiden 3 saniyeydi, simdi hizli inject icin 500ms'ye dusuruldu.
    std::this_thread::sleep_for(std::chrono::milliseconds(500));

    g_appState = AppState::INJECTING;

    for (int i = 0; i <= 100; i++) {
        g_progress = i / 100.0f;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }

    char exePath[MAX_PATH];
    GetModuleFileNameA(NULL, exePath, MAX_PATH);
    std::string exeDir(exePath);
    size_t lastSlash = exeDir.find_last_of("\\/");
    if (lastSlash != std::string::npos) exeDir = exeDir.substr(0, lastSlash + 1);
    std::string dllPath = exeDir + "HOI4_Educational.dll";

    DWORD fileAttr = GetFileAttributesA(dllPath.c_str());
    if (fileAttr != INVALID_FILE_ATTRIBUTES) {
        Loader::InjectDLL(pid, dllPath);
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
    } else {
        std::string name = GenerateRandomString(10) + ".tmp";
        char tmp[MAX_PATH];
        GetTempPathA(MAX_PATH, tmp);
        std::string tmpDll = std::string(tmp) + "\\" + name;
        if (ExtractResourceToFile(IDR_DLL1, tmpDll)) {
            Loader::InjectDLL(pid, tmpDll);
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
            std::remove(tmpDll.c_str());
        }
    }

    g_appState = AppState::DONE;
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    g_shouldClose = true;
}

// ================================================================
// ANA PENCERE
// ================================================================
namespace UI {

void RunMainWindow() {
    WNDCLASSEXW wc = {};
    wc.cbSize        = sizeof(wc);
    wc.style         = CS_CLASSDC;
    wc.lpfnWndProc   = WndProc;
    wc.hInstance      = GetModuleHandle(nullptr);
    wc.lpszClassName  = L"UmbrellaLoader";
    ::RegisterClassExW(&wc);

    const int W = 854, H = 480;
    int sx = (GetSystemMetrics(SM_CXSCREEN) - W) / 2;
    int sy = (GetSystemMetrics(SM_CYSCREEN) - H) / 2;
    HWND hwnd = ::CreateWindowExW(WS_EX_TOPMOST, wc.lpszClassName, L"Umbrella Setup",
        WS_POPUP, sx, sy, W, H, nullptr, nullptr, wc.hInstance, nullptr);
    ::SetWindowLongA(hwnd, GWL_EXSTYLE, GetWindowLongA(hwnd, GWL_EXSTYLE) | WS_EX_LAYERED);
    ::SetLayeredWindowAttributes(hwnd, 0, 250, LWA_ALPHA); 

    if (!hwnd) return;

    if (!CreateDeviceD3D(hwnd)) {
        CleanupDeviceD3D();
        ::UnregisterClassW(wc.lpszClassName, wc.hInstance);
        return;
    }

    ::ShowWindow(hwnd, SW_SHOW);
    ::UpdateWindow(hwnd);
    ::SetForegroundWindow(hwnd);

    LoadTextureFromResource(IDR_BG1, &g_pBgTexture, &g_bgW, &g_bgH);
    LoadTextureFromMemory(ellie_bg_data, ellie_bg_size, &g_pEllieBg, &g_ellieW, &g_ellieH);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO(); (void)io;
    io.IniFilename = NULL;

    ImGui::StyleColorsDark();
    ImGuiStyle& style = ImGui::GetStyle();
    style.WindowBorderSize = 0.0f;
    style.WindowPadding = ImVec2(0,0);
    
    ImFontConfig fontCfg;
    fontCfg.OversampleH = 2;
    fontCfg.OversampleV = 2;
    g_fontMain = io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\consola.ttf", 15.0f, &fontCfg);
    g_fontSmall = io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\consola.ttf", 12.0f, &fontCfg);
    g_fontTitle = io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\consola.ttf", 20.0f, &fontCfg);
    if (!g_fontMain) g_fontMain = io.Fonts->AddFontDefault();
    if (!g_fontSmall) g_fontSmall = io.Fonts->AddFontDefault();
    if (!g_fontTitle) g_fontTitle = io.Fonts->AddFontDefault();

    ImGui_ImplWin32_Init(hwnd);
    ImGui_ImplDX11_Init(g_pd3dDevice, g_pd3dDeviceContext);
    g_imguiInitialized = true;

    std::thread(InjectorThread).detach();
    float startupTime = 0.0f;

    bool done = false;
    while (!done && !g_shouldClose) {
        MSG msg;
        while (::PeekMessage(&msg, nullptr, 0U, 0U, PM_REMOVE)) {
            ::TranslateMessage(&msg);
            ::DispatchMessage(&msg);
            if (msg.message == WM_QUIT) done = true;
        }
        if (done) break;
        
        startupTime += io.DeltaTime;

        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();

        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(ImVec2((float)W, (float)H));
        ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
            ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings;

        ImGui::Begin("##Umbrella", nullptr, flags);

        ImDrawList* dl = ImGui::GetWindowDrawList();

        if (ImGui::IsWindowHovered() && ImGui::IsMouseClicked(0)) {
            ReleaseCapture();
            ::SendMessage(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
        }

        // --- ARKA PLAN (ELLIE CUSTOM BG) ---
        // Siyah zemin ustune ciz
        dl->AddRectFilled(ImVec2(0,0), ImVec2((float)W, (float)H), IM_COL32(0,0,0,255));

        if (g_pEllieBg) {
            dl->AddImage((ImTextureID)g_pEllieBg, ImVec2(0, 0), ImVec2((float)W, (float)H));
        } else if (g_pBgTexture) {
            dl->AddImage((ImTextureID)g_pBgTexture, ImVec2(0, 0), ImVec2((float)W, (float)H));
        }

        float fadeOver = 1.0f - (std::min)(startupTime / 1.5f, 1.0f);
        if (fadeOver > 0.0f) {
            dl->AddRectFilled(ImVec2(0,0), ImVec2((float)W, (float)H), IM_COL32(0,0,0, (int)(255 * fadeOver)));
        }



        // --- TERMINAL YAZILARI ---
        ImGui::PushFont(g_fontMain);
        float textX = W * 0.52f; // S harfinin hizasina denk getirmek icin saga kaydirildi
        float textY = 320.0f; // Asagi kaydirildi (organic frame yerlessin diye)

        if (startupTime > 1.5f) {
            ImGui::SetCursorPos(ImVec2(textX, textY));
            ImGui::TextColored(ImVec4(0.8f, 0.8f, 0.8f, 1.0f), "SCHWEIZ SYSTEM BOOT");
            textY += 30.0f;
        }

        // INJECTION STATUS
        if (startupTime > 2.0f) {
            ImGui::SetCursorPos(ImVec2(textX, textY));
            float pulse = (sinf((float)ImGui::GetTime() * 5.0f) + 1.0f) * 0.5f;
            ImGui::TextColored(ImVec4(0.8f, 0.8f + 0.2f * pulse, 0.8f, 1.0f), "SYSTEM READY");
            textY += 25.0f;
        }

        if (startupTime > 2.5f) {
            const char* stateStr = "INITIALIZING...";
            if (g_appState == AppState::WAITING_FOR_GAME) stateStr = "WAITING FOR TARGET (HOI4.EXE)...";
            else if (g_appState == AppState::INJECTING) stateStr = "OVERRIDING MEMORY...";
            else if (g_appState == AppState::DONE) stateStr = "SYSTEM OVERRIDE SUCCESSFUL.";

            float pulse = (sinf((float)ImGui::GetTime() * 4.0f) + 1.0f) * 0.5f;
            ImU32 statCol = IM_COL32(180 + (int)(75*pulse), 180 + (int)(75*pulse), 200 + (int)(55*pulse), 255);
            if (g_appState == AppState::DONE) statCol = IM_COL32(50, 255, 50, 255);

            dl->AddText(g_fontMain, 15.0f, ImVec2(textX, textY + 15.0f), statCol, stateStr);

            float barW = W * 0.9f;
            float barH = 5.0f;
            ImVec2 barPos = ImVec2((W - barW) / 2.0f, H - 20.0f);

            dl->AddRectFilled(barPos, ImVec2(barPos.x + barW, barPos.y + barH), IM_COL32(20, 20, 20, 255));
            dl->AddRect(barPos, ImVec2(barPos.x + barW, barPos.y + barH), IM_COL32(80, 0, 0, 255));

            if (g_progress > 0.0f) {
                float currentW = barW * g_progress;
                dl->AddRectFilled(ImVec2(barPos.x + 1, barPos.y + 1), ImVec2(barPos.x + currentW - 1, barPos.y + barH - 1), IM_COL32(200, 0, 0, 255));
            }
        }
        ImGui::PopFont();

        ImGui::SetCursorPos(ImVec2((float)W - 35.0f, 15.0f));
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0,0,0,0));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.2f, 0.0f, 0.0f, 0.5f));
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.5f, 0.5f, 0.5f, 0.5f));
        if (ImGui::Button("X", ImVec2(20, 20))) done = true;
        ImGui::PopStyleColor(3);

        ImGui::End();

        ImGui::Render();
        const float clear[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
        g_pd3dDeviceContext->OMSetRenderTargets(1, &g_mainRenderTargetView, nullptr);
        g_pd3dDeviceContext->ClearRenderTargetView(g_mainRenderTargetView, clear);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        g_pSwapChain->Present(1, 0);
    }

    g_imguiInitialized = false;
    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();

    if (g_pBgTexture) { g_pBgTexture->Release(); g_pBgTexture = nullptr; }
    if (g_pEllieBg) { g_pEllieBg->Release(); g_pEllieBg = nullptr; }
    CleanupDeviceD3D();
    ::DestroyWindow(hwnd);
    ::UnregisterClassW(wc.lpszClassName, wc.hInstance);
}

} // namespace UI
