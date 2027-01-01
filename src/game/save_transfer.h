#pragma once

/*
 * ============================================================================
 *  SAVE / DOSYA TRANSFERI
 * ============================================================================
 *  HOI4 dosyalari lobide PARCALI olarak gonderir. Akis (IDA'dan dogrulandi):
 *
 *    Host : dosyayi 16 KB parcalara boler  (CLargeFile::Send)
 *           -> CStartFileTransfer komutu kurar (96 byte) -> session'a post eder
 *    Istemci : parcalari alir, "chunkreceived" ile ACK yollar
 *    Host : CGameLobby::IncomingFileChunkAck ile bitmap'i isaretler
 *
 *  Biz iki noktaya giriyoruz:
 *    - CLargeFile::Send    : oyun gercek bir transfer baslattiginda CLargeFile
 *                            isaretcisini yakalariz (baglam cache).
 *    - CLargeFile::SetName : gonderilen dosya adini kendi buffer'imizla ezeriz.
 *
 *  Imzalar bu kaynakta string-literal olarak durur (patterns.json'da DEGIL),
 *  PatternScanner::FindPatternIDA ile taranir. Ihtiyac duyulan offsetler
 *  imza eslesmesinin icinden okunur -> oyun guncellenirse kendini duzeltir.
 *
 *  NOT: Eski surum "LoadSaveGame" ve "AddFileExtensionIfNeeded" adli iki
 *  fonksiyonu hedefliyordu. IDA'da dogrulandi ki bunlar yanlis tespitti:
 *  hedef alinan adres aslinda bir sag-tik menusu fonksiyonuydu (assert'leri
 *  gamestate.h'den, referansi interface/rightclickmenu.gui) ve argüman sayisi
 *  da tutmuyordu. Bu yuzden hook hic kurulamiyordu.
 * ============================================================================
 */

#include <cstddef>
#include <cstdint>
#include <string>

namespace SaveTransfer {

// HOI4'un kendi string sinifi. Tek uyesi std::string oldugu icin binary
// layout'u std::string ile birebir aynidir; oyunun CString objelerine
// pointer uzerinden guvenle map edilir.
struct CString {
  std::basic_string<char, std::char_traits<char>, std::allocator<char>> _str;

  void assign(const char *str, std::size_t len) { _str.assign(str, len); }
};

// Hook'lari kurar. HookGameFunctions() icinden cagrilir, idempotent.
bool Initialize();

// Menu input buffer'lari — ImGui dogrudan bunlara yazar.
extern char g_nameBuffer[64];
extern char g_extBuffer[16];

// Adin ezilmesi acik mi? Kapaliyken oyun kendi adini kullanir.
extern bool g_overrideEnabled;

// Oyun en az bir kez transfer baslatti mi (CLargeFile yakalandi mi)?
bool IsReady();

// Yakalanan CLargeFile ile transferi g_nameBuffer + g_extBuffer adiyla
// yeniden tetikler. Dosyanin ICERIGI oyunun kendi verisidir; sadece ad degisir.
//   true  : tetiklendi
//   false : henuz hazir degil veya isim bos
bool TriggerUpload();

// Diskteki bir dosyayi okuyup oyunun transfer hattina sokar.
// Yakalanan CLargeFile kullanilir, ama veri SENIN dosyandir.
//
// Oyun giris buffer'indan yalnizca +0 (veri isaretcisi) ve +12 (boyut) okur
// (IDA: sub_1424C1390, blob.cpp:25), bu yuzden kendi blob'umuzu kurmak guvenli.
//   true  : gonderim tetiklendi
//   false : dosya okunamadi / bos / cok buyuk / baglam yok
bool SendFileFromDisk(const char *path);

// Su an bizim gonderimimiz mi calisiyor?
// game_manager'in CSessionPost hook'u bunu sorar: acikken gecen komutun
// gonderen kimligini (cmd+12) 1 yapar, cunku CStartFileTransfer::IsValid
// "sadece host baslatabilir" diye o alani kontrol ediyor.
bool IsSendingNow();

// GUEST'KEN SAVE'I HERKESE ZORLA modu.
// Acikken: CSessionPost hook'u her CStartFileTransfer komutunun cmd+12'sini
// (session+164 uzerinden) 1 yapar -> host DAHIL tum alicilarin IsValid'i gecer.
// TriggerUpload ayrica host'u (makineId 1) hedef alarak da gonderir, cunku
// oyunun dagitim dongusu host'u atliyor.
void SetForceEveryone(bool on);
bool IsForceEveryone();

// Teshis: guest herkese-zorla sirasinda kac CSendChunk yolladi.
// Transfer tamamlaniyor mu, yoksa birkac parcada mi duruyor -> bunu olcer.
// (CSessionPost hook'u her CSendChunk komutunda NoteChunkSent cagirir.)
void NoteChunkSent();
int  GetChunksSent();

// Menu input buffer'i — gonderilecek dosyanin tam yolu.
extern char g_pathBuffer[260];

// Kendi handler'imizi yaratirken kullanilacak hedef oyuncu numarasi.
extern int g_targetPeerId;

// Son gonderim denemesinin sonucu (menude gostermek icin).
extern char g_lastResult[160];

// --- Teshis (menude gostermek icin) ---
struct Status {
  // DIKKAT: sendHooked/sendAddr artik LoadSaveGame'i (sub_140D8BCE0) tasir,
  // CLargeFile::Send'i DEGIL. Asagidaki loadSave* alanlari ayni degerin
  // dogru adlandirilmis halidir; menu onlari kullanir.
  bool sendHooked;      // = LoadSaveGame hook'landi mi
  bool setNameHooked;   // CLargeFile::SetName cozuldu mu (cagrilabilir)
  bool captured;        // canli bir baglam yakalandi mi
  int derivedOffsets;   // OLU: artik hesaplanmiyor, hep 0 (eski tasarimdan)
  uintptr_t sendAddr;   // = LoadSaveGame adresi
  uintptr_t setNameAddr;
  int lastTotalChunks;  // son transferde kac parca
  int lastPeerId;

  // --- Silver-tarzi LoadSaveGame yolu: ASIL CALISAN YOL (host modu) ---
  uintptr_t loadSaveAddr;       // sub_140D8BCE0 (hook)
  uintptr_t sendToPeerAddr;     // sub_140D86400 (cagrilabilir)
  uintptr_t largeFileSendAddr;  // sub_1422CCD50 (cagrilabilir)
  int metaCaptures;             // kac kez save yuklendi (LoadSaveGame girisi)
  char lastMetaName[128];       // son yakalanan save adi (meta+32)
  bool lastRenameApplied;       // son yuklemede ad gercekten ezildi mi

  // --- OLU ALANLAR ---
  // CStartFileTransfer::Execute / IsValid hook'lari Silver-tarzi tek-hook
  // tasarimina gecerken KALDIRILDI. Bu sayaclar artik hicbir zaman artmaz.
  // Menude "0" gostermek yaniltici oldugu icin gosterilmiyorlar.
  bool execHooked;
  int execCount;   // kac kez transfer basladi
  int execChunks;  // son komuttaki parca sayisi
  int execPeer;    // son komuttaki peer
  int execSender;  // son komuttaki cmd+12 (IsValid "== 1" bunu ister)
  uintptr_t execAddr;

  // Yakalanan handler'in ag oturumu. Alici tarafta yaratilanlarda 0 gelir;
  // gonderim oncesi GameManager'in oturumuyla doldurulur.
  uintptr_t handlerSession;

  // --- Kendi handler'imiz ---
  bool ctorReady;        // ctor + null-ref global cozuldu mu
  bool usingOwnHandler;  // yakalanan degil, kendi yarattigimiz kullaniliyor
  uintptr_t ctorAddr;

  // --- IsValid teshisi ---
  // Komut reddediliyor mu, yoksa hic mi dagitilmiyor? validCount 0 kalirsa
  // komut hicbir istemcide degerlendirilmiyor demektir.
  bool validHooked;
  int validCount;
  int lastValidResult;  // 1 = gecerli, 0 = red
  int lastValidSender;  // cmd+12
  int lastValidChunks;  // cmd+40
};
const Status &GetStatus();

} // namespace SaveTransfer
