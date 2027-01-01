/*
 * ============================================================================
 *  DIRECTX 11 HOOK - Uygulama Dosyası
 * ============================================================================
 *
 *  Bu dosya DirectX 11 Present ve ResizeBuffers fonksiyonlarını hook'lar.
 *  Her kare (frame) çağrılan Present fonksiyonu içinde ImGui render edilir.
 *
 * ============================================================================
 */

#include "dx11_hook.h"
#include "../config.h"
#include "../game/game_manager.h"
#include "../game/global_chat.h"
#include "../menu/menu.h"
#include "../menu/video_player.h"
#include "../resources/resource_ids.h"

// Kiero kütüphanesi
#include "../../libs/kiero/kiero.h"

// ImGui
#include "../../libs/imgui/imgui.h"
#include "../../libs/imgui/imgui_impl_dx11.h"
#include "../../libs/imgui/imgui_impl_win32.h"

// Video Player
#include "../menu/video_player.h"

// ======================== GLOBAL DEĞİŞKENLER ========================

/*
 * DirectX 11 bileşenleri:
 *
 * ID3D11Device         - GPU ile iletişim kuran ana obje
 * ID3D11DeviceContext   - Çizim komutlarını gönderen obje
 * ID3D11RenderTargetView - Render hedefini (ekranı) temsil eder
 * IDXGISwapChain       - Front/back buffer yönetimi (double buffering)
 */
static ID3D11Device *g_pDevice = nullptr;
static ID3D11DeviceContext *g_pContext = nullptr;
static ID3D11RenderTargetView *g_pRenderTarget = nullptr;

// Orijinal fonksiyon pointer'ları (hook'u kaldırdığımızda bunları çağırırız)
typedef HRESULT(__stdcall *Present_t)(IDXGISwapChain *, UINT, UINT);
typedef HRESULT(__stdcall *ResizeBuffers_t)(IDXGISwapChain *, UINT, UINT, UINT,
                                            DXGI_FORMAT, UINT);

static Present_t oPresent = nullptr;
static ResizeBuffers_t oResizeBuffers = nullptr;

// Pencere handle'ı ve orijinal WndProc
static HWND g_hWnd = nullptr;
static WNDPROC g_oWndProc = nullptr;

// İlk kare mi? (Tek seferlik başlatma için)
static bool g_firstFrame = true;

// ======================== YARDIMCI FONKSİYONLAR ========================

/*
 * Render target oluştur
 *
 * Render target, ImGui'nin üzerine çizim yapacağı yüzeydir.
 * SwapChain'in back buffer'ından oluşturulur.
 */
static void CreateRenderTarget(IDXGISwapChain *pSwapChain) {
  ID3D11Texture2D *pBackBuffer = nullptr;

  // SwapChain'den back buffer'ı al
  pSwapChain->GetBuffer(0, __uuidof(ID3D11Texture2D), (void **)&pBackBuffer);

  if (pBackBuffer) {
    // Back buffer'dan render target view oluştur
    g_pDevice->CreateRenderTargetView(pBackBuffer, nullptr, &g_pRenderTarget);
    pBackBuffer->Release();
  }
}

/*
 * Render target'ı temizle
 * Pencere boyutu değiştiğinde çağrılır (ResizeBuffers hook'unda)
 */
static void CleanupRenderTarget() {
  if (g_pRenderTarget) {
    g_pRenderTarget->Release();
    g_pRenderTarget = nullptr;
  }
}

// ======================== WNDPROC HOOK ========================

/*
 * Windows mesaj işleyici hook'u
 *
 * Neden hook'luyoruz?
 *   ImGui'nin fare ve klavye olaylarını alması için Windows mesajlarını
 *   yakalamamız gerekir. Bu hook, oyunun WndProc'unu yakalar ve
 *   önce ImGui'ye mesajı iletir.
 *
 * Mesaj akışı:
 *   Windows → WndProc Hook → ImGui (menü açıksa) → Oyun WndProc
 */
extern LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg,
                                              WPARAM wParam, LPARAM lParam);

LRESULT WINAPI HookedWndProc(HWND hWnd, UINT msg, WPARAM wParam,
                             LPARAM lParam) {
  // INSERT tuşu ile menüyü aç/kapat
  if (msg == WM_KEYDOWN && wParam == Config::MENU_TOGGLE_KEY) {
    DX11Hook::g_showMenu = !DX11Hook::g_showMenu;
    LOG("Menu durumu: " << (DX11Hook::g_showMenu ? "ACIK" : "KAPALI"));
    
    // MOUSE STUCK FIX: Menü açılıp kapanırken oyundaki farenin basılı kalmasını engelle!
    if (!DX11Hook::g_showMenu) {
        // Menü kapandığında oyuna sahte bir LBUTTONUP gönder, böylece oyun motoru 
        // "Kullanıcı farenin tuşuna basılı tutuyor" diyerek oyun içi UI elementlerini (slider vb.) bozmaz.
        CallWindowProc(g_oWndProc, hWnd, WM_LBUTTONUP, 0, 0);
    }
  }

  // Menü açıkken ImGui'ye mesajları ilet
  if (DX11Hook::g_showMenu) {
    ImGui_ImplWin32_WndProcHandler(hWnd, msg, wParam, lParam);

    ImGuiIO &io = ImGui::GetIO();
    // Yalnızca ImGui fareyi gerçekten kullanmak istiyorsa arka planı engelle.
    // MOUSEMOVE'u asla engelleme, böylece oyunun donanım/yazılım faresi arkada hareket etsin!
    if (io.WantCaptureMouse) {
      if (msg != WM_MOUSEMOVE && msg >= WM_MOUSEFIRST && msg <= WM_MOUSELAST) {
        return 0; // Windows Mouse eventleri için doğru iptal dönüş değeri 0'dır
      }
    }
    // Eger ImGui klavyeyi kullaniyorsa onu da engelle (text input falan)
    if (io.WantCaptureKeyboard && (msg >= WM_KEYFIRST && msg <= WM_KEYLAST)) {
      return 0;
    }
  }

  // Orijinal WndProc'u çağır (oyunun normal mesaj işlemesi devam eder)
  return CallWindowProc(g_oWndProc, hWnd, msg, wParam, lParam);
}

// ======================== PRESENT HOOK ========================

/*
 * IDXGISwapChain::Present Hook
 *
 * Bu fonksiyon her kare (frame) çağrılır!
 * Oyunun son çizim adımı olan Present'ı hook'layarak,
 * oyunun çizdiği görüntünün üstüne ImGui menüsünü ekliyoruz.
 *
 * Present fonksiyonu parametreleri:
 *   SyncInterval - VSync ayarı (0 = kapalı, 1 = açık)
 *   Flags        - Ek bayraklar
 *
 * Çağrı sırası (her kare):
 *   1. Oyun sahneyi çizer (3D modeller, UI vs.)
 *   2. Present çağrılır ← BİZ BURADA ARADAYız
 *   3. Biz ImGui'yi render ederiz
 *   4. Orijinal Present'ı çağırırız (back buffer → front buffer swap)
 */
HRESULT __stdcall HookedPresent(IDXGISwapChain *pSwapChain, UINT SyncInterval,
                                UINT Flags) {
  if (g_firstFrame) {
    g_firstFrame = false;

    LOG("Ilk kare - DirectX baslatiyor...");

    // SwapChain'den Device ve Context'i al
    if (SUCCEEDED(pSwapChain->GetDevice(__uuidof(ID3D11Device),
                                        (void **)&g_pDevice))) {
      g_pDevice->GetImmediateContext(&g_pContext);

      // SwapChain'in hedef penceresini bul
      DXGI_SWAP_CHAIN_DESC desc;
      pSwapChain->GetDesc(&desc);
      g_hWnd = desc.OutputWindow;

      // Render target oluştur
      CreateRenderTarget(pSwapChain);

      // ImGui context oluştur
      ImGui::CreateContext();

      // ImGui I/O ayarları
      ImGuiIO &io = ImGui::GetIO();
      io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;

      // Platform ve renderer backend'lerini başlat
      ImGui_ImplWin32_Init(g_hWnd);
      ImGui_ImplDX11_Init(g_pDevice, g_pContext);

      // Font Ayarları (Backend'den SONRA yapılmalı - ImGui hatasını düzeltir)
      ImFontConfig fontConfig;
      fontConfig.PixelSnapH = true;
      fontConfig.OversampleH = 1;
      fontConfig.OversampleV = 1;

      static const ImWchar ranges[] = {
          0x0020, 0x00FF, // Basic Latin + Latin Supplement (Ç, ö, ü vb.)
          0x011E, 0x011F, // Ğ, ğ
          0x0130, 0x0131, // İ, ı
          0x015E, 0x015F, // Ş, ş
          0,
      };
      io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\Tahoma.ttf", 16.0f,
                                   &fontConfig, ranges);
      io.Fonts->Build();

      // Menü stilini ayarla
      Menu::SetupStyle();

      // WndProc hook (fare/klavye olayları için)
      g_oWndProc = (WNDPROC)SetWindowLongPtr(g_hWnd, GWLP_WNDPROC,
                                             (LONG_PTR)HookedWndProc);

      if (VideoPlayer::Initialize(g_pDevice, g_pContext)) {
        LOG_OK("VideoPlayer baslatildi.");

        // The Last of Us videosunu yükle
        if (!VideoPlayer::LoadVideoFromResource(IDR_VIDEO_TLOU, true)) {
          LOG_ERR("VideoPlayer: Baslangic videosu (Resource) yuklenemedi!");
        }
        VideoPlayer::SetMuted(false);
      } else {
        LOG_ERR("VideoPlayer baslatilamadi.");
      }

      LOG_OK("DirectX 11 ve ImGui baslatildi!");
    }
  }

  if (g_pContext && g_pRenderTarget) {
    // Yeni ImGui frame başlat
    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();

    // Arkada chat döngüsünü güncelle (Menü açık olsa da kapalı olsa da
    // çalışır!)
    if (!GameManager::GlobalChat::IsConnected() &&
        !GameManager::GlobalChat::IsConnecting()) {
      GameManager::GlobalChat::Connect();
    }
    GameManager::GlobalChat::Update();

    ImGui::NewFrame();

    // Video Player Update
    VideoPlayer::Update();

    // Menü açıksa çiz
    if (DX11Hook::g_showMenu) {
      Menu::Render();
    }

    // ImGui frame'i bitir ve çizim komutlarını derle
    ImGui::EndFrame();
    ImGui::Render();

    // Render target'ı ayarla ve ImGui çizim verilerini GPU'ya gönder
    g_pContext->OMSetRenderTargets(1, &g_pRenderTarget, nullptr);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
  }

  // Guest Time Lock: saniyede 4x Host'a hiz dayatir
  GameManager::OnFrameTick();

  // Orijinal Present fonksiyonunu çağır (buffer swap gerçekleşir)
  return oPresent(pSwapChain, SyncInterval, Flags);
}

// ======================== RESIZE BUFFERS HOOK ========================

/*
 * IDXGISwapChain::ResizeBuffers Hook
 *
 * Pencere boyutu değiştiğinde çağrılır.
 * Render target'ı yeniden oluşturmamız gerekir.
 *
 * Eğer bu hook'u koymazsak, pencere boyutu değiştiğinde
 * eski render target geçersiz olur ve çökme meydana gelir.
 */
HRESULT __stdcall HookedResizeBuffers(IDXGISwapChain *pSwapChain,
                                      UINT BufferCount, UINT Width, UINT Height,
                                      DXGI_FORMAT NewFormat,
                                      UINT SwapChainFlags) {
  // DX11 DEVICE LOSS CRASH FIX: Alt-Tab atıldığında oyun ResizeBuffers çağırır.
  // Eğer RenderTarget hala Pipeline'a (Output Merger) bağlıysa, Release()
  // çağırsak bile GPU referans tutmaya devam eder ve ResizeBuffers HATA
  // (DXGI_ERROR_INVALID_CALL) döndürerek oyunu çökertir. Önce
  // OMSetRenderTargets ile pipeline'dan siliyoruz.
  if (g_pContext) {
    ID3D11RenderTargetView *nullViews[] = {nullptr};
    g_pContext->OMSetRenderTargets(1, nullViews, nullptr);
  }

  // Kendi oluşturduğumuz Render Target View'i sil
  CleanupRenderTarget();

  // Orijinal ResizeBuffers'ı çağır
  HRESULT result = oResizeBuffers(pSwapChain, BufferCount, Width, Height,
                                  NewFormat, SwapChainFlags);

  // Görüntü boyutları değiştiği için yeni boyuta uygun Render Target View
  // oluştur
  if (SUCCEEDED(result)) {
    CreateRenderTarget(pSwapChain);
  }

  return result;
}

// ======================== BAŞLATMA VE TEMİZLİK ========================

namespace DX11Hook {
bool Initialize() {
  LOG("Kiero baslatiyor...");

  HWND hGameWnd = FindWindowA("Paradox Interactive", nullptr);
  if (!hGameWnd)
      hGameWnd = FindWindowA(nullptr, "Hearts of Iron IV");
      
  if (hGameWnd) {
      LOG_OK("HOI4 penceresi bulundu: 0x" << std::hex << (uintptr_t)hGameWnd);
  } else {
      LOG_OK("HOI4 penceresi henüz bulunamadi, Kiero tespiti yine de yapilacak (Gecikmesiz)...");
  }

  /*
   * Kiero::init():
   * DirectX'in vtable'ını bulur.
   * Geçici pencere + swap chain ile vtable adreslerini alır.
   *
   * RETRY MEKANİZMASI: Farklı PC'lerde DirectX geç başlatılabilir.
   * 10 kez 1'er saniye arayla dene.
   */

  bool kieroSuccess = false;
  for (int attempt = 1; attempt <= 10; attempt++) {
    if (kiero::init(kiero::RenderType::D3D11) == kiero::Status::Success) {
      LOG_OK("Kiero D3D11 vtable bulundu (deneme " << attempt << "/10)");
      kieroSuccess = true;
      break;
    }
    LOG_WARN("Kiero deneme " << attempt << "/10 basarisiz, 200ms bekleniyor...");
    Sleep(200);
  }

  if (kieroSuccess) {
    /*
     * kiero::bind():
     * Belirtilen vtable indeksindeki fonksiyonu hook'lar.
     *
     * Index 8  = IDXGISwapChain::Present
     * Index 13 = IDXGISwapChain::ResizeBuffers
     */

    // Present hook (her kare ImGui render)
    kiero::bind(8, (void **)&oPresent, (void *)HookedPresent);
    LOG_OK("Present hook kuruldu (Index 8)");

    // ResizeBuffers hook (pencere boyut değişimi)
    kiero::bind(13, (void **)&oResizeBuffers, (void *)HookedResizeBuffers);
    LOG_OK("ResizeBuffers hook kuruldu (Index 13)");

    g_initialized = true;
    return true;
  }

  LOG_ERR("Kiero 10 denemede de baslatilamadi! DirectX 11 bulunamadi.");
  return false;
}

void Shutdown() {
  LOG("DX11 hook kapatiliyor...");

  // WndProc'u geri yükle
  if (g_oWndProc && g_hWnd) {
    SetWindowLongPtr(g_hWnd, GWLP_WNDPROC, (LONG_PTR)g_oWndProc);
  }

  // ImGui temizle
  ImGui_ImplDX11_Shutdown();
  ImGui_ImplWin32_Shutdown();
  ImGui::DestroyContext();

  // Render target temizle
  CleanupRenderTarget();

  // VideoPlayer kapat
  VideoPlayer::Shutdown();

  // Device context serbest bırak
  if (g_pContext) {
    g_pContext->Release();
    g_pContext = nullptr;
  }

  // Kiero hook'ları kaldır
  kiero::shutdown();

  g_initialized = false;
  LOG_OK("DX11 hook kapatildi");
}

} // namespace DX11Hook

ID3D11Device *DX11Hook::GetDevice() { return g_pDevice; }
