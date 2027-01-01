#pragma once

/*
 * ============================================================================
 *  HOOK MANAGER (MinHook Yöneticisi)
 * ============================================================================
 *  
 *  Fonksiyon Hooking nedir?
 *  ─────────────────────────
 *  Bir fonksiyonun çağrılmasını yakalayıp kendi kodumuzu araya sokma tekniği.
 *  
 *  Nasıl çalışır? (Trampoline Hooking)
 *  ────────────────────────────────────
 *  1. Hedef fonksiyonun ilk birkaç instruction'ını kopyala (trampoline)
 *  2. Bu instruction'ların yerine bizim fonksiyonumuza JMP yaz
 *  3. Bizim fonksiyonumuz çalışır
 *  4. İstediğimizde orijinal fonksiyonu trampoline üzerinden çağırırız
 *  
 *  Görsel:
 *  
 *  ÖNCE:
 *  TargetFunc: push rbp        →  TargetFunc: JMP HookFunc
 *              mov rbp, rsp                   ...
 *              sub rsp, 0x20                  ...
 *              ...
 *  
 *  SONRA (hook aktif):
 *  Çağrı → JMP HookFunc → (bizim kod) → trampoline → orijinal kod → return
 *  
 *  MinHook:
 *  ─────────
 *  MinHook, bu karmaşık süreci bizim için otomatik olarak yönetir.
 *  Tek yapmamız gereken: hedef adres + hook fonksiyonu belirtmek.
 *  
 * ============================================================================
 */

#include "../config.h"
#include "../../libs/MinHook/include/MinHook.h"

namespace HookManager
{
    /*
     * MinHook kütüphanesini başlat
     * DLL yüklendiğinde bir kere çağrılmalı
     */
    bool Initialize();

    /*
     * Yeni bir fonksiyon hook'u oluştur
     * 
     * @param target    Hook edilecek fonksiyonun adresi
     * @param detour    Bizim hook fonksiyonumuzun adresi
     * @param original  Orijinal fonksiyon pointer'ı (trampoline)
     * @return          Başarılı ise true
     * 
     * Kullanım:
     *   // Orijinal fonksiyonu saklayacak pointer
     *   typedef int (*OriginalFunc_t)(int a, int b);
     *   OriginalFunc_t pOriginal = nullptr;
     *   
     *   // Hook fonksiyonu
     *   int HookedFunc(int a, int b) {
     *       // Önce veya sonra kendi kodumuzu çalıştır
     *       LOG("Fonksiyon cagirildi: a=" << a << " b=" << b);
     *       
     *       // Orijinal fonksiyonu çağır
     *       return pOriginal(a, b);
     *   }
     *   
     *   // Hook'u kur
     *   CreateHook(targetAddr, &HookedFunc, (void**)&pOriginal);
     */
    bool CreateHook(void* target, void* detour, void** original);

    /*
     * Tüm hook'ları aktif et
     * CreateHook ile oluşturulan hook'lar varsayılan olarak devre dışıdır.
     * Bu fonksiyon hepsini birden aktif eder.
     */
    bool EnableAll();

    /*
     * Belirli bir hook'u devre dışı bırak
     */
    bool DisableHook(void* target);

    /*
     * Tüm hook'ları kaldır ve MinHook'u temizle
     * DLL çıkarılırken (detach) çağrılmalı
     */
    void Shutdown();

} // namespace HookManager
