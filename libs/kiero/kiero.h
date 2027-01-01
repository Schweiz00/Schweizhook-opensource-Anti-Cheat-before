#pragma once

/*
 * ============================================================================
 *  KIERO - DirectX VTable Hooking Library
 * ============================================================================
 *  
 *  Kiero, DirectX/Vulkan/OpenGL vtable'larını otomatik olarak bulan
 *  ve hook kurmayı kolaylaştıran hafif bir kütüphanedir.
 *  
 *  Orijinal: https://github.com/Rebzzel/kiero
 *  Lisans: MIT
 *  
 *  Bu dosya eğitim amaçlı basitleştirilmiş versiyondur.
 *  
 * ============================================================================
 */

#include <cstdint>
#include <Windows.h>

namespace kiero
{
    // Desteklenen render API'ları
    enum class RenderType : int
    {
        None = 0,
        D3D9,
        D3D10,
        D3D11,
        D3D12,
        OpenGL,
        Vulkan,
        Auto   // Otomatik tespit
    };

    // Dönüş durumları
    enum class Status : int
    {
        UnknownError    = -1,
        NotInitialized  = -2,
        AlreadyInitialized = -3,
        Success         = 0
    };

    /*
     * Kiero'yu başlat ve belirtilen render API'sının vtable'ını bul
     * 
     * @param renderType  Hedef render API'si (D3D11 vs.)
     * @return            Status::Success başarılıysa
     * 
     * Nasıl çalışır (D3D11 için):
     * 1. Geçici bir pencere oluşturur
     * 2. D3D11CreateDeviceAndSwapChain çağrılır
     * 3. IDXGISwapChain vtable'ını kopyalar
     * 4. Geçici kaynakları temizler
     * 5. Artık vtable indeksleri kullanılabilir
     */
    Status init(RenderType renderType);

    /*
     * Kiero'yu kapat ve kaynakları temizle
     */
    void shutdown();

    /*
     * Belirtilen vtable indeksindeki fonksiyonu hook'la
     * 
     * @param index     vtable indeksi (Present = 8, ResizeBuffers = 13)
     * @param original  Orijinal fonksiyon pointer'ı (out)
     * @param detour    Hook fonksiyonu
     * @return          Status::Success başarılıysa
     */
    Status bind(uint16_t index, void** original, void* detour);

    /*
     * Belirtilen vtable indeksindeki hook'u kaldır
     */
    Status unbind(uint16_t index);

    /*
     * vtable'daki fonksiyon adresini al
     * 
     * @param index  vtable indeksi
     * @return       Fonksiyonun adresi
     */
    void* getMethodsTable(uint16_t index);

} // namespace kiero
