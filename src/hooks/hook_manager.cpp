/*
 * ============================================================================
 *  HOOK MANAGER - Uygulama Dosyası (MinHook Wrapper)
 * ============================================================================
 */

#include "hook_manager.h"

namespace HookManager {
// MinHook durumunu takip et
static bool g_initialized = false;

// ======================== BAŞLATMA ========================

bool Initialize() {
  /*
   * MH_Initialize():
   * MinHook kütüphanesini başlatır.
   * İçeride trampoline havuzu ve gerekli yapıları oluşturur.
   *
   * Dönüş değerleri:
   *   MH_OK          - Başarılı
   *   MH_ERROR_ALREADY_INITIALIZED - Zaten başlatılmış
   *   MH_ERROR_MEMORY_ALLOC - Bellek ayırma hatası
   */

  MH_STATUS status = MH_Initialize();

  if (status != MH_OK && status != MH_ERROR_ALREADY_INITIALIZED) {
    LOG_ERR("MinHook baslatma hatasi: " << MH_StatusToString(status));
    return false;
  }

  g_initialized = true;
  LOG_OK("MinHook baslatildi");
  return true;
}

// ======================== HOOK OLUŞTURMA ========================

bool CreateHook(void *target, void *detour, void **original) {
  if (!g_initialized) {
    LOG_ERR("MinHook henuz baslatilmadi!");
    return false;
  }

  /*
   * MH_CreateHook():
   *
   * Parametreler:
   *   target   - Hook edilecek fonksiyonun adresi
   *   detour   - Bizim hook fonksiyonumuz (çağrıyı biz yakalarız)
   *   original - Orijinal fonksiyona giden trampoline pointer'ı
   *
   * Ne yapar:
   * 1. target'ın ilk instruction'larını analiz eder
   * 2. Bu instruction'ları trampoline'a kopyalar
   * 3. target'ın başına detour'a JMP yazar
   * 4. original pointer'ına trampoline adresini yazar
   *
   * Bu sayede:
   * - target çağrıldığında → detour çalışır
   * - original() çağrıldığında → orijinal kod çalışır
   */

  MH_STATUS status = MH_CreateHook(target, detour, original);

  if (status != MH_OK) {
    LOG_ERR("Hook olusturma hatasi: " << MH_StatusToString(status));
    return false;
  }

  LOG_OK("Hook olusturuldu: target=0x" << std::hex
                                       << reinterpret_cast<uintptr_t>(target));
  return true;
}

// ======================== HOOK'LARI AKTİF ET ========================

bool EnableAll() {
  /*
   * MH_EnableHook(MH_ALL_HOOKS):
   * Oluşturulmuş tüm hook'ları aktif eder.
   *
   * Hook oluşturma ve aktif etme neden ayrı?
   *   Tüm hook'ları önce oluşturup sonra topluca aktif etmek,
   *   yarış koşullarını (race condition) önler.
   */

  MH_STATUS status = MH_EnableHook(MH_ALL_HOOKS);

  if (status != MH_OK) {
    LOG_ERR("Hook'lari aktif etme hatasi: " << MH_StatusToString(status));
    return false;
  }

  LOG_OK("Tum hook'lar aktif");
  return true;
}

// ======================== TEK HOOK DEVRE DIŞI ========================

bool DisableHook(void *target) {
  MH_STATUS status = MH_DisableHook(target);

  if (status != MH_OK) {
    LOG_ERR("Hook devre disi birakma hatasi: " << MH_StatusToString(status));
    return false;
  }

  return true;
}

// ======================== TEMİZLİK ========================

void Shutdown() {
  /*
   * Temizlik sırası önemli:
   * 1. Tüm hook'ları devre dışı bırak
   * 2. MinHook'u kapat
   *
   * Bunu yapmazsak:
   * - Devre dışı bırakılmamış hook'lar oyun çökmesine neden olabilir
   * - Bellek sızıntısı oluşabilir
   */

  if (g_initialized) {
    MH_DisableHook(MH_ALL_HOOKS); // Tüm hook'ları devre dışı bırak
    MH_Uninitialize();            // MinHook'u kapat
    g_initialized = false;
    LOG_OK("MinHook kapatildi, tum hook'lar kaldirildi");
  }
}

} // namespace HookManager
