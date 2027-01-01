/*
 * ============================================================================
 *  KIERO - DirectX VTable Hooking Library (Uygulama)
 * ============================================================================
 *  
 *  Bu dosya Kiero kütüphanesinin DirectX 11 desteğini içerir.
 *  
 *  Orijinal: https://github.com/Rebzzel/kiero
 *  Lisans: MIT
 *  
 *  Eğitim amaçlı basitleştirilmiş ve yorumlanmış versiyon.
 *  
 * ============================================================================
 */

#include "kiero.h"
#include <MinHook.h>

#include <d3d11.h>
#include <dxgi.h>
#include <cstdio>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")

namespace kiero
{
    // ======================== İÇ DEĞİŞKENLER ========================
    
    /*
     * g_methodsTable: DirectX vtable kopyası
     * 
     * vtable (Virtual Method Table):
     * COM objelerinde sanal fonksiyonların adreslerini tutan bir dizidir.
     * Her fonksiyon bir indekse sahiptir.
     * 
     * IDXGISwapChain vtable (DX11):
     * [0]  QueryInterface
     * [1]  AddRef
     * [2]  Release
     * [3]  SetPrivateData
     * [4]  SetPrivateDataInterface
     * [5]  GetPrivateData
     * [6]  GetParent
     * [7]  GetDevice
     * [8]  Present            ← Bu fonksiyonu hook'luyoruz
     * [9]  GetBuffer
     * [10] SetFullscreenState
     * [11] GetFullscreenState
     * [12] GetDesc
     * [13] ResizeBuffers      ← Bu fonksiyonu hook'luyoruz
     * [14] ResizeTarget
     * [15] GetContainingOutput
     * [16] GetFrameStatistics
     * [17] GetLastPresentCount
     */
    
    static void**     g_methodsTable = nullptr;
    static uint16_t   g_methodsTableSize = 0;
    static bool       g_initialized = false;
    static RenderType g_renderType = RenderType::None;

    // ======================== DIRECTX 11 VTABLE BULMA ========================
    
    /*
     * D3D11 vtable'ını bulma süreci:
     * 
     * Problem: IDXGISwapChain vtable adresini bilmiyoruz
     * Çözüm:   Geçici bir SwapChain oluşturup vtable'ını kopyalıyoruz
     * 
     * Adımlar:
     * 1. Geçici gizli pencere oluştur
     * 2. Bu pencere ile D3D11 device + swap chain oluştur
     * 3. Swap chain objesinin vtable'ını kopyala
     * 4. Geçici kaynakları temizle
     * 5. Kopyalanan vtable adresleri her SwapChain objesi için geçerlidir
     *    (Aynı DLL'deki vtable statiktir)
     */
    
    static Status initD3D11()
    {
        // 1. Geçici pencere oluştur
        WNDCLASSEX wc = {};
        wc.cbSize = sizeof(WNDCLASSEX);
        wc.style = CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc = DefWindowProc;  // Varsayılan mesaj işleyici
        wc.hInstance = GetModuleHandle(nullptr);
        wc.lpszClassName = L"KieroTempWindow";
        
        RegisterClassEx(&wc);
        
        // Gizli pencere (görünmez)
        HWND hWnd = CreateWindow(
            wc.lpszClassName, L"Kiero Temp",
            WS_OVERLAPPEDWINDOW,
            0, 0, 100, 100,
            nullptr, nullptr, wc.hInstance, nullptr
        );
        
        if (!hWnd)
        {
            UnregisterClass(wc.lpszClassName, wc.hInstance);
            return Status::UnknownError;
        }
        
        // 2. SwapChain açıklaması
        DXGI_SWAP_CHAIN_DESC sd = {};
        sd.BufferCount = 1;
        sd.BufferDesc.Width = 2;
        sd.BufferDesc.Height = 2;
        sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        sd.BufferDesc.RefreshRate.Numerator = 60;
        sd.BufferDesc.RefreshRate.Denominator = 1;
        sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        sd.OutputWindow = hWnd;
        sd.SampleDesc.Count = 1;
        sd.SampleDesc.Quality = 0;
        sd.Windowed = TRUE;
        sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
        
        // Feature level
        D3D_FEATURE_LEVEL featureLevel;
        D3D_FEATURE_LEVEL featureLevels[] = { D3D_FEATURE_LEVEL_11_0 };
        
        // 3. Device ve SwapChain oluştur
        ID3D11Device* pDevice = nullptr;
        ID3D11DeviceContext* pContext = nullptr;
        IDXGISwapChain* pSwapChain = nullptr;
        
        HRESULT hr = D3D11CreateDeviceAndSwapChain(
            nullptr,                    // Adapter (varsayılan GPU)
            D3D_DRIVER_TYPE_HARDWARE,   // Donanım sürücüsü
            nullptr,                    // Yazılım rasterizer (yok)
            0,                          // Bayraklar
            featureLevels,              // Feature level listesi
            1,                          // Feature level sayısı
            D3D11_SDK_VERSION,          // SDK versiyonu
            &sd,                        // SwapChain açıklaması
            &pSwapChain,                // [out] SwapChain
            &pDevice,                   // [out] Device
            &featureLevel,              // [out] Seçilen feature level
            &pContext                   // [out] Device context
        );
        
        if (FAILED(hr))
        {
            DestroyWindow(hWnd);
            UnregisterClass(wc.lpszClassName, wc.hInstance);
            return Status::UnknownError;
        }
        
        // 4. vtable'ı kopyala
        /*
         * COM objesinin vtable'ına nasıl erişiyoruz?
         * 
         * COM objesi bellek düzeni:
         * [pointer to vtable] ← objenin ilk 8 byte'ı (x64)
         *    ↓
         * vtable: [func0_addr, func1_addr, func2_addr, ...]
         * 
         * Yani:
         * void** vtable = *(void***)pSwapChain;
         * vtable[8] = Present fonksiyonunun adresi
         */
        
        // SwapChain vtable boyutu (18 fonksiyon)
        g_methodsTableSize = 18;
        g_methodsTable = new void*[g_methodsTableSize];
        
        // vtable pointer'ını al
        void** swapChainVtable = *(void***)pSwapChain;
        
        // vtable'ı kopyala
        for (uint16_t i = 0; i < g_methodsTableSize; i++)
        {
            g_methodsTable[i] = swapChainVtable[i];
        }
        
        // 5. Geçici kaynakları temizle
        pSwapChain->Release();
        pDevice->Release();
        pContext->Release();
        
        DestroyWindow(hWnd);
        UnregisterClass(wc.lpszClassName, wc.hInstance);
        
        return Status::Success;
    }

    // ======================== PUBLIC API ========================
    
    Status init(RenderType renderType)
    {
        if (g_initialized)
            return Status::AlreadyInitialized;
        
        Status result = Status::UnknownError;
        
        switch (renderType)
        {
            case RenderType::D3D11:
                result = initD3D11();
                break;
            default:
                return Status::UnknownError;
        }
        
        if (result == Status::Success)
        {
            g_initialized = true;
            g_renderType = renderType;
        }
        
        return result;
    }

    void shutdown()
    {
        if (g_methodsTable)
        {
            delete[] g_methodsTable;
            g_methodsTable = nullptr;
        }
        g_initialized = false;
        g_renderType = RenderType::None;
    }

    Status bind(uint16_t index, void** original, void* detour)
    {
        if (!g_initialized)
            return Status::NotInitialized;
        
        if (index >= g_methodsTableSize)
            return Status::UnknownError;
        
        /*
         * Hook kurma:
         * 1. Orijinal fonksiyon adresini sakla
         * 2. vtable'daki adresi bizim fonksiyonumuzla değiştir
         * 
         * Not: Burada MinHook kullanıyoruz çünkü vtable doğrudan
         * değiştirmek bazı durumlarda sorun çıkarabilir.
         * MinHook trampoline yöntemi daha güvenlidir.
         */
        
        // Orijinal fonksiyon adresini al
        void* target = g_methodsTable[index];
        
        // MinHook ile hook kur
        if (MH_CreateHook(target, detour, original) != MH_OK)
            return Status::UnknownError;
        
        if (MH_EnableHook(target) != MH_OK)
            return Status::UnknownError;
        
        return Status::Success;
    }

    Status unbind(uint16_t index)
    {
        if (!g_initialized || index >= g_methodsTableSize)
            return Status::NotInitialized;
        
        void* target = g_methodsTable[index];
        MH_DisableHook(target);
        MH_RemoveHook(target);
        
        return Status::Success;
    }

    void* getMethodsTable(uint16_t index)
    {
        if (!g_initialized || index >= g_methodsTableSize)
            return nullptr;
        
        return g_methodsTable[index];
    }

} // namespace kiero
