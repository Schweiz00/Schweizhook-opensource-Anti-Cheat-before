#pragma once

/*
 * ============================================================================
 *  DIRECTX 11 HOOK (Kiero Tabanlı)
 * ============================================================================
 *
 *  DirectX Hooking nedir?
 *  ──────────────────────
 *  Oyunun ekrana görüntü çizmek için kullandığı DirectX fonksiyonlarını
 *  hook'layarak kendi çizimlerimizi (ImGui menü) overlay olarak ekliyoruz.
 *
 *  Nasıl çalışır?
 *  ──────────────
 *  1. DirectX 11, COM (Component Object Model) tabanlı bir API'dır
 *  2. Her COM objesi bir vtable (sanal fonksiyon tablosu) içerir
 *  3. IDXGISwapChain::Present fonksiyonu her kare (frame) çağrılır
 *  4. Bu fonksiyonu hook'layarak ImGui'yi render ediyoruz
 *
 *  Kiero ne yapar?
 *  ───────────────
 *  Kiero, DirectX'in vtable'ını otomatik olarak bulur.
 *  Biz sadece hangi fonksiyonu hook'lamak istediğimizi söyleriz.
 *
 *  IDXGISwapChain vtable indeksleri (DX11):
 *  ────────────────────────────────────────
 *  Index 8  = Present           ← Her kare çağrılır, ImGui burada render edilir
 *  Index 13 = ResizeBuffers     ← Pencere boyutu değişince çağrılır
 *
 * ============================================================================
 */

#include "../config.h"

#include <d3d11.h>
#include <dxgi.h>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")

namespace DX11Hook {
/*
 * DirectX 11 hook'unu başlat
 *
 * İşlem akışı:
 * 1. Kiero ile DX11 vtable'ı bul
 * 2. Present fonksiyonunu hook'la
 * 3. ResizeBuffers fonksiyonunu hook'la
 * 4. ImGui context'ini oluştur
 */
bool Initialize();

/*
 * Hook'ları kaldır ve kaynakları temizle
 *
 * Temizlik sırası:
 * 1. ImGui'yi kapat
 * 2. Hook'ları kaldır
 * 3. DirectX kaynaklarını serbest bırak
 */
void Shutdown();

// D3D11 Aygıtını döndür (Texture yüklemek için)
ID3D11Device *GetDevice();

// ======================== DURUM DEĞİŞKENLERİ ========================

// Menü görünürlüğü (INSERT tuşu ile toggle)
inline bool g_showMenu = true;

// Hook başarılı mı?
inline bool g_initialized = false;

} // namespace DX11Hook
