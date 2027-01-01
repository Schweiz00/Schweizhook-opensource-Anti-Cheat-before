#include "save_transfer.h"

#include "../config.h"
#include "../memory/pattern_scanner.h"
#include "game_manager.h"
#include "../../libs/MinHook/include/MinHook.h"

#include <cstring>
#include <iostream>
#include <string>
#include <vector>
#include <windows.h>

namespace SaveTransfer {

// ============================================================================
//  IDA IMZALARI — hepsi hoi4.exe uzerinde dogrulandi
// ============================================================================
//
// CLargeFile::Send  (IDA: sub_1422CCD50, largefile.cpp:296)
//   void Send(CLargeFile *lf, Buffer *dosya, char flag)
//
//   Dosyayi 0x4000 (16 KB) parcalara boler, parcalari lf+72'deki diziye
//   yazar, sonra CStartFileTransfer komutunu kurup session'a post eder.
//   Log: "Appending #N size: M"
//
//   Ayirt edici: prologue + "mov [rcx+0x80], r12d" (lf+128 = kalan parca = 0)
//   +48 (dword) = kalan-parca sayaci offset'i  (0x80)
static const char *SIG_LargeFileSend =
    "48 89 54 24 ? 53 55 56 57 41 54 41 55 41 56 41 57 48 81 EC ? ? ? ? "
    "0F 29 B4 24 ? ? ? ? 41 0F B6 D8 4C 8B FA 48 8B F1 45 33 E4 "
    "44 89 A1 ? ? ? ? E8";
//
// CLargeFile::SetName  (IDA: sub_1422CCAB0)
//   void SetName(CLargeFile *lf, CString *ad, int checksum)
//
//   Adi lf+160'a yazar, ".." / "." gibi tehlikeli adlari temizler,
//   checksum'i lf+192'ye koyar.
//
//   Ayirt edici: "lea rbx, [rbp+0xA0]" — dosya adi offset'i imzanin icinde.
//   +38 (dword) = dosya adi offset'i  (0xA0 = 160)
static const char *SIG_LargeFileSetName =
    "48 89 5C 24 ? 48 89 6C 24 ? 41 56 48 83 EC ? 45 8B F0 48 8B E9 "
    "45 33 C0 48 8D 4C 24 ? E8 ? ? ? ? 48 8D 9D ? ? ? ? 48 8B D0 48 8B CB";
//
// CStartFileTransfer::Execute  (IDA: sub_1422CC0C0, vtable[10], largefile.cpp:37)
//   void Execute(Command *cmd)
//
//   ALICI tarafta calisir: her dosya transferi basladiginda tetiklenir.
//   Bizim icin teshis noktasi — oyunun bu sistemi gercekten kullanip
//   kullanmadigini kesin gosterir. Ayrica komut alanlarini okuyabiliriz.
//   Komut: +40 parca sayisi | +52 peer | +56 checksum | +64 ad CString
static const char *SIG_StartTransferExecute =
    "48 89 5C 24 ? 48 89 6C 24 ? 48 89 74 24 ? 57 48 81 EC ? ? ? ? "
    "48 8B F1 33 FF E8 ? ? ? ? C7 44 24 ? 01 03 00 00";
//
// CLargefileHandler::ctor  (IDA: sub_1422CADE0)
//   void *ctor(void *obj, void *nullRef, int peerId)
//
//   240 byte'lik nesneyi kurar, veritabanina kaydeder. Onemli: lf+144
//   (ag oturumu) SIFIR birakilir, biz doldurmaliyiz.
//
//   Ayirt edici: "mov rax,[rip+X] / mov [rcx+8],rax" — X, null-ref global'ini
//   gosterir. +45 (rel32), sonraki komut +49 -> global = match+49+rel32
// CStartFileTransfer::IsValid  (IDA: sub_1422CC410, vtable[9])
//   bool IsValid(Command *cmd, char *outReason)
//
//   TESHIS: komut reddediliyor mu, yoksa hic mi dagitilmiyor?
//   Sartlari: cmd+12 == 1 (host)  ve  cmd+40 <= 0x4000 (boyut)
static const char *SIG_StartTransferIsValid =
    "48 89 5C 24 ? 57 48 83 EC ? 48 8B DA 48 8B F9 E8 ? ? ? ? "
    "84 C0 75 ? 48 85 DB 0F 84 ? ? ? ? 48 8B CB E8";

static const char *SIG_LargeFileCtor =
    "48 89 5C 24 ? 48 89 54 24 ? 48 89 4C 24 ? 55 56 57 41 56 41 57 "
    "48 83 EC ? 41 8B F0 48 8B D9 48 8D 05 ? ? ? ? 48 89 01 "
    "48 8B 05 ? ? ? ? 48 89 41 08 C6 41 10 00";

// ============================================================================
//  OFFSETLER
// ============================================================================
// Imzadan turetilenler (varsayilan degerler 1.16.x/1.19.x icin dogrulandi).
namespace LF {
uintptr_t NAME = 160;    // CString  — gonderilen dosya adi
uintptr_t PENDING = 128; // int      — kalan parca sayisi
// Asagidakiler imzada gecmiyor; Send/SetName/ChunkAck decompile'indan alindi.
constexpr uintptr_t TOTAL_CHUNKS = 36;  // int
constexpr uintptr_t CHUNK_ARRAY = 72;   // parca dizisi (24 byte'lik kayitlar)
constexpr uintptr_t CHUNK_COUNT = 132;  // int — bolunen parca adedi
constexpr uintptr_t RECEIVED = 136;     // int
constexpr uintptr_t PEER_ID = 152;      // int
constexpr uintptr_t CHECKSUM = 192;     // int
constexpr size_t CHUNK_SIZE = 0x4000;   // 16 KB
// Ag oturumu. Send bunu post icin kullanir:
//   sub_14223BBC0( *(QWORD*)(lf+144), cmd, 0 )
// Ctor bu alani SIFIR birakir; alici tarafta yaratilan handler'da 0 kalir.
// Gondermeden once GameManager'in oturum isaretcisiyle doldurulmali.
constexpr uintptr_t SESSION = 144;
} // namespace LF

// CStartFileTransfer komut layout'u (96 byte) — Execute/IsValid'den dogrulandi.
// Su an dogrudan komut kurmuyoruz (Send bunu kendisi yapiyor), ama alanlar
// belgeli dursun: ileride komutu elle kurmak gerekirse hazir.
namespace CMD {
constexpr size_t SIZE = 96;
constexpr uintptr_t SENDER_ID = 12;   // IsValid "== 1" (host) sart kosar
constexpr uintptr_t CHUNK_COUNT = 40; // IsValid "<= 0x4000" sart kosar
constexpr uintptr_t REF = 44;         // {type,id} — Database lookup ile cozulur
constexpr uintptr_t PEER_ID = 52;
constexpr uintptr_t CHECKSUM = 56;
constexpr uintptr_t NAME = 64; // CString
constexpr int HOST_SENDER_ID = 1;
constexpr unsigned MAX_CHUNKS = 0x4000; // ~256 MB tavan
} // namespace CMD

// ============================================================================
//  FONKSIYON TIPLERI
// ============================================================================
typedef void(__fastcall *fnLargeFileSend)(void *lf, void *buffer, char flag);
typedef void(__fastcall *fnLargeFileSetName)(void *lf, CString *name,
                                             int checksum);
typedef void *(__fastcall *fnStartTransferExecute)(void *cmd);
typedef void *(__fastcall *fnLargeFileCtor)(void *obj, void *nullRef,
                                            int peerId);
typedef char(__fastcall *fnStartTransferIsValid)(void *cmd, char *outReason);

static fnLargeFileSend pSendTramp = nullptr;
static fnLargeFileSetName pSetNameTramp = nullptr;
static fnStartTransferExecute pExecTramp = nullptr;
static fnLargeFileCtor pCtor = nullptr;
static fnStartTransferIsValid pIsValidTramp = nullptr;
static void *pSendTarget = nullptr;
static void *pSetNameTarget = nullptr;
static void *pExecTarget = nullptr;
static void *pIsValidTarget = nullptr;

// Null-ref global'inin ADRESI (icerigi degil). Ctor'a bu adresteki DEGER
// verilirse ctor kendi id'sini uretir.
static uintptr_t g_nullRefAddr = 0;

// Kendi yarattigimiz handler (varsa). Yakalananla karismasin diye ayri.
static void *g_ownHandler = nullptr;

// ============================================================================
//  DURUM
// ============================================================================
char g_nameBuffer[64] = "filename";
char g_extBuffer[16] = ".hoi4";
char g_pathBuffer[260] = "";
char g_lastResult[160] = "";
bool g_overrideEnabled = false;
int g_targetPeerId = 1;

static Status g_status = {};

// Oyunun dogal transferinde yakalanan baglam.
static void *g_pLargeFile = nullptr;
static void *g_pLastBuffer = nullptr;
static char g_lastFlag = 0;

// Override edilen ad TEK bir kalici objede tutulur -> her tikta yeni alloc yok.
static CString g_overrideName;

// ============================================================================
//  Imza eslesmesinin icinden offset okuma
// ============================================================================
// __try, destructor'lu nesne barindiran fonksiyonda kullanilamaz (C2712),
// bu yuzden okuma POD-only ayri fonksiyonda.
static bool ReadDwordAt(uintptr_t base, int at, uintptr_t &out) {
  if (!PatternScanner::IsValid(base))
    return false;
  __try {
    out = *(unsigned int *)(base + at);
    return true;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    return false;
  }
}

// ============================================================================
//  HOOK: CLargeFile::Send
//  Oyun gercek bir transfer baslattiginda CLargeFile'i cache'ler.
// ============================================================================
static void ReadLargeFileInfo(void *lf) {
  __try {
    g_status.lastTotalChunks = *(int *)((uintptr_t)lf + LF::CHUNK_COUNT);
    g_status.lastPeerId = *(int *)((uintptr_t)lf + LF::PEER_ID);
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    g_status.lastTotalChunks = -1;
    g_status.lastPeerId = -1;
  }
}

static void __fastcall hkLargeFileSend(void *lf, void *buffer, char flag) {
  g_pLargeFile = lf;
  g_pLastBuffer = buffer;
  g_lastFlag = flag;
  g_status.captured = true;

  ReadLargeFileInfo(lf);

  if (Config::DEBUG_MODE) {
    LOG("[SaveTransfer] Send yakalandi: lf=0x"
        << std::hex << (uintptr_t)lf << std::dec
        << " parca=" << g_status.lastTotalChunks
        << " peer=" << g_status.lastPeerId);
  }

  pSendTramp(lf, buffer, flag);
}

// ============================================================================
//  HOOK: CStartFileTransfer::Execute  (TESHIS)
//  Alici tarafta her transfer basladiginda calisir. Oyunun bu sistemi
//  gercekten kullanip kullanmadigini kesin gosterir.
// ============================================================================
static void ReadTransferCmd(void *cmd) {
  __try {
    unsigned int *c = (unsigned int *)cmd;
    g_status.execChunks = (int)c[CMD::CHUNK_COUNT / 4];
    g_status.execPeer = (int)c[CMD::PEER_ID / 4];
    g_status.execSender = (int)c[CMD::SENDER_ID / 4];
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    g_status.execChunks = -1;
  }
}

// IsValid teshis hook'u: cagriliyor mu, ne donuyor, hangi alanlarla?
static char __fastcall hkStartTransferIsValid(void *cmd, char *outReason) {
  char r = pIsValidTramp(cmd, outReason);
  g_status.validCount++;
  g_status.lastValidResult = (int)r;
  __try {
    unsigned int *c = (unsigned int *)cmd;
    g_status.lastValidSender = (int)c[3];  // cmd+12
    g_status.lastValidChunks = (int)c[10]; // cmd+40
  } __except (EXCEPTION_EXECUTE_HANDLER) {
  }
  LOG_OK("[SaveTransfer] IsValid cagrildi -> "
         << (r ? "GECERLI" : "RED") << "  cmd+12=" << g_status.lastValidSender
         << " cmd+40=" << g_status.lastValidChunks);
  return r;
}

static void *__fastcall hkStartTransferExecute(void *cmd) {
  g_status.execCount++;
  ReadTransferCmd(cmd);

  LOG_OK("[SaveTransfer] TRANSFER GORULDU #"
         << g_status.execCount << " parca=" << g_status.execChunks
         << " peer=" << g_status.execPeer
         << " gonderen(cmd+12)=" << g_status.execSender);

  return pExecTramp(cmd);
}

// ============================================================================
//  HOOK: CLargeFile::SetName
//  Gonderilen dosya adini kendi buffer'imizla ezer.
// ============================================================================
// CLargefileHandler'i ilk argumandan yakala.
// Execute (alici taraf) handler'i yaratir yaratmaz SetName'i cagirir, yani
// bu hook her transferde gecerli bir handler goruyor. Gonderen olmayi
// beklemeye gerek yok.
static void CaptureHandler(void *lf) {
  g_pLargeFile = lf;
  g_status.captured = true;
  __try {
    g_status.lastTotalChunks = *(int *)((uintptr_t)lf + LF::CHUNK_COUNT);
    g_status.lastPeerId = *(int *)((uintptr_t)lf + LF::PEER_ID);
    g_status.handlerSession = *(uintptr_t *)((uintptr_t)lf + LF::SESSION);
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    g_status.handlerSession = 0;
  }
}

static void __fastcall hkLargeFileSetName(void *lf, CString *name,
                                          int checksum) {
  CaptureHandler(lf);

  if (g_overrideEnabled && name) {
    std::string full = std::string(g_nameBuffer) + std::string(g_extBuffer);
    if (!full.empty()) {
      name->assign(full.c_str(), full.size());
      if (Config::DEBUG_MODE)
        LOG("[SaveTransfer] Ad ezildi -> " << full);
    }
  }
  pSetNameTramp(lf, name, checksum);
}

// ============================================================================
//  GENEL API
// ============================================================================
// __try, destructor'lu nesne barindiran fonksiyonda kullanilamaz (C2712);
// TriggerUpload icinde std::string var, o yuzden okuma burada.
static int ReadChecksum(void *lf) {
  __try {
    return *(int *)((uintptr_t)lf + LF::CHECKSUM);
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    return 0;
  }
}

// ============================================================================
//  SILVER-TARZI: LoadSaveGame (sub_140D8BCE0) TEK HOOK
// ============================================================================
//  Host bir save yuklerken bu fonksiyon meta'yi (CSaveGameMeta) alir ve save'i
//  tum non-host oyunculara dagitir. Silver'in yontemi: meta'nin save-adi
//  alanini ez, sonra fonksiyonu yeniden cagir.
//
//  Silver'in 1.16 pattern'i BOZUK (register alloc + struct layout degismis).
//  Guncel meta: save-adi INLINE std::string (+32 veya +96); Silver'in meta+40
//  CString* yazimi gecersiz. Hangisi oldugu ilk cagrida yazdirilarak
//  dogrulanir -> g_nameOffset.
static const char *SIG_LoadSaveGame =
    "48 89 5C 24 10 48 89 74 24 18 55 57 41 54 41 56 41 57 48 8D 6C 24 F0 "
    "48 81 EC ? ? ? ? 49 8B F0 4C 8B FA 4C 8B F1 80 B9 ? ? ? ? 00 74";

typedef __int64(__fastcall *fnLoadSaveGame)(void *pThis, void *meta, int *a3,
                                            void *tag);
static fnLoadSaveGame pLoadSaveTramp = nullptr;
static void *pLoadSaveTarget = nullptr;

// Save'i TEK bir peer'e gonderen oyun fonksiyonu (IDA: sub_140D86400).
//   __int64 SendSaveToPeer(CGameLobby *lobby, PlayerEntry *peer)
//   peer+152 = hedef makineId; lobby+1176 = save buffer; lobby+200 = ad.
// Dagitim dongusu host'u atladigi icin host'a ULASMAK icin bunu makineId==1
// kaydiyla elle cagiriyoruz. Ayirt edici: cmp dword [rcx+0F4h], 0 (lobby+244).
static const char *SIG_SendSaveToPeer =
    "48 89 5C 24 10 55 56 57 48 83 EC 20 48 8B EA 48 8B F9 "
    "83 B9 F4 00 00 00 00 75 ? 33 C0";
typedef __int64(__fastcall *fnSendSaveToPeer)(void *lobby, void *peer);
static fnSendSaveToPeer pSendSaveToPeer = nullptr;

// Herkese-zorla modu. CSessionPost hook'u bunu okur (IsForceEveryone).
static bool g_forceEveryone = false;
static int g_chunksSent = 0;
void SetForceEveryone(bool on) {
  g_forceEveryone = on;
  if (on) {
    g_chunksSent = 0; // yeni test -> sayaci sifirla
    LOG_OK("[SaveTransfer] Herkese-zorla ACIK (parca sayaci sifirlandi)");
  }
}
bool IsForceEveryone() { return g_forceEveryone; }

void NoteChunkSent() {
  ++g_chunksSent;
  // Her 25 parcada bir ilerlemeyi bildir -> konsolu bogmadan gorunur.
  if ((g_chunksSent % 25) == 0 || g_chunksSent <= 3)
    LOG("[SaveTransfer] CSendChunk sayaci: " << g_chunksSent
        << "  (16KB/parca -> ~" << (g_chunksSent * 16) << " KB gitti)");
}
int GetChunksSent() { return g_chunksSent; }

// Yakalanan baglam (host bir save yuklerken dolar).
static void *g_lobby = nullptr;
static void *g_meta = nullptr;
static int *g_iLoad = nullptr;
static void *g_tag = nullptr;
static bool g_metaCaptured = false;

// Meta icindeki save-adi CString offset'i.
// IDA'da IKI bagimsiz kanitla dogrulandi -> +32:
//   1) sub_140D8B1B0:46  "if (lobby+200 != meta+32)"  (lobby+200 = gonderilen ad)
//   2) sub_140D87690:21  ad kurucu meta+32'yi BASE dosya adi olarak okuyor
// Uzanti AYRI dayatilmiyor: ad (uzantisiyla) tek string olarak +32'de -> tek
// hook tam adi kontrol eder. Hook yine +32 ve +96'yi yazdirir (son dogrulama).
uintptr_t g_nameOffset = 32;

// MSVC std::string'i ham oku (POD-only -> C2712 yok).
//   +0 ptr/SSO-buffer | +16 size | +24 capacity  (cap>15 -> heap)
static bool ReadInlineCStringRaw(void *base, uintptr_t off, char *out,
                                 size_t outCap) {
  __try {
    unsigned char *p = (unsigned char *)base + off;
    size_t size = *(size_t *)(p + 16);
    size_t cap = *(size_t *)(p + 24);
    const char *data = (cap > 15) ? *(const char **)p : (const char *)p;
    if (size >= outCap)
      size = outCap - 1;
    memcpy(out, data, size);
    out[size] = 0;
    return true;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    return false;
  }
}

// Meta'nin inline std::string alanini bizim (kalici) CString'imizle EZ.
// Eski alan buffer'i bilincli olarak sizdirilir: oyunun CRT'siyle ayrilmis
// buffer'i BIZIM CRT'mizle free etmek CRASH olur. Oyun sadece KOPYALAR
// (sub_14011DC90), bizim string'i asla free etmez -> guvenli.
static void OverrideMetaName(void *meta, uintptr_t off, CString *src) {
  __try {
    memcpy((unsigned char *)meta + off, src, sizeof(std::string));
  } __except (EXCEPTION_EXECUTE_HANDLER) {
  }
}

static bool CallLoadSaveRaw(void *pThis, void *meta, int *a3, void *tag) {
  __try {
    pLoadSaveTramp(pThis, meta, a3, tag);
    return true;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    return false;
  }
}

// Host'a (makineId 1) elle gonder. Spoof'u CSessionPost hook'u yapar
// (g_forceEveryone acikken transfer komutunun cmd+12'sini 1 damgalar).
static bool SendToHostRaw(void *lobby, uintptr_t hostEntry) {
  __try {
    pSendSaveToPeer(lobby, (void *)hostEntry);
    return true;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    return false;
  }
}

static __int64 __fastcall hkLoadSaveGame(void *pThis, void *meta, int *a3,
                                         void *tag) {
  g_lobby = pThis;
  g_meta = meta;
  g_iLoad = a3;
  g_tag = tag;
  g_metaCaptured = true;
  g_status.captured = true;

  // meta+32 = save adi (IDA'da iki bagimsiz kanitla dogrulandi, bkz. basliktaki
  // not). meta+96 = _Path. Ikisini de yazdirmaya devam ediyoruz cunku oyun
  // guncellenirse kaymayi ANINDA burada gormus oluruz.
  char n32[256] = {0};
  char n96[256] = {0};
  ReadInlineCStringRaw(meta, 32, n32, sizeof(n32));
  ReadInlineCStringRaw(meta, 96, n96, sizeof(n96));
  LOG_OK("[SaveTransfer] LoadSaveGame yakalandi -> save adi(meta+32)='"
         << n32 << "'   yol(meta+96)='" << n96 << "'");

  // Menude gostermek icin: kacinci yukleme + hangi save.
  g_status.metaCaptures++;
  strncpy(g_status.lastMetaName, n32, sizeof(g_status.lastMetaName) - 1);
  g_status.lastMetaName[sizeof(g_status.lastMetaName) - 1] = '\0';
  g_status.lastRenameApplied = false;

  // OTOMATIK AD EZME: "Dosya adini ez" acikken, tramp'tan ONCE meta'nin
  // save-adi alanini buffer'imizla ez. Buton gerekmez -> save yuklenir
  // yuklenmez yeni adla dagitilir. (ASIL CALISAN YOL BUDUR.)
  if (g_overrideEnabled) {
    std::string full = std::string(g_nameBuffer) + std::string(g_extBuffer);
    if (!full.empty()) {
      g_overrideName.assign(full.c_str(), full.size());
      OverrideMetaName(meta, g_nameOffset, &g_overrideName);
      g_status.lastRenameApplied = true;
      strncpy(g_status.lastMetaName, full.c_str(),
              sizeof(g_status.lastMetaName) - 1);
      g_status.lastMetaName[sizeof(g_status.lastMetaName) - 1] = '\0';
      LOG_OK("[SaveTransfer] Ad ezildi -> '" << full << "'");
    }
  }

  __int64 r = pLoadSaveTramp(pThis, meta, a3, tag);

  // OTOMATIK HERKESE ZORLA: dagitim dongusu host'u atliyor -> host'a (makineId
  // 1) elle gonder. Transfer komutlarinin cmd+12 spoof'u CSessionPost
  // hook'unda g_forceEveryone acikken otomatik yapilir.
  if (g_forceEveryone && pSendSaveToPeer) {
    uintptr_t hostEntry = GameManager::GetHostPlayerEntry();
    if (hostEntry) {
      SendToHostRaw(pThis, hostEntry);
      LOG_OK("[SaveTransfer] Host'a (makineId 1) da gonderildi");
    } else {
      LOG_WARN("[SaveTransfer] Host kaydi bulunamadi - sadece guest'lere");
    }
  }

  return r;
}

bool IsReady() { return g_metaCaptured && g_meta != nullptr; }

const Status &GetStatus() { return g_status; }

bool TriggerUpload() {
  if (!g_metaCaptured || !pLoadSaveTramp || !g_meta) {
    strncpy(g_lastResult,
            "Once host bir save yuklemeli (meta henuz yakalanmadi)",
            sizeof(g_lastResult) - 1);
    return false;
  }

  std::string full = std::string(g_nameBuffer) + std::string(g_extBuffer);
  if (full.empty())
    return false;

  // Kalici override objesine yaz. Oyun bunu sadece KOPYALAR, asla free etmez.
  g_overrideName.assign(full.c_str(), full.size());

  // Meta'nin inline save-adi alanini ez (dogrulanmis offset).
  OverrideMetaName(g_meta, g_nameOffset, &g_overrideName);

  // LoadSaveGame'i yakalanan baglamla yeniden calistir -> save YENI adla
  // non-host oyunculara dagitilir. g_forceEveryone acikken bu dagitimdaki
  // transfer komutlari CSessionPost hook'unda cmd+12=1 damgalanir.
  bool ok = CallLoadSaveRaw(g_lobby, g_meta, g_iLoad, g_tag);

  // HERKESE ZORLA: dagitim dongusu host'u (makineId 1) atliyor -> host'a
  // save'i ELLE gonder. Spoof yine CSessionPost hook'unda olur.
  int hostSent = 0;
  if (g_forceEveryone && pSendSaveToPeer) {
    uintptr_t hostEntry = GameManager::GetHostPlayerEntry();
    if (hostEntry && SendToHostRaw(g_lobby, hostEntry))
      hostSent = 1;
    else
      LOG_WARN("[SaveTransfer] Host kaydi (makineId 1) yok/gonderilemedi - "
               "sadece guest'lere gitti");
  }

  _snprintf(g_lastResult, sizeof(g_lastResult) - 1,
            ok ? (g_forceEveryone
                      ? "Herkese zorlandi: %s  (host'a gonderim: %s)"
                      : "Yeniden yuklendi: %s")
               : "CRASH: %s",
            full.c_str(), hostSent ? "EVET" : "HAYIR");
  LOG_OK("[SaveTransfer] " << g_lastResult);
  return ok;
}

// ============================================================================
//  DISKTEKI DOSYAYI GONDER
// ============================================================================
// Oyunun giris buffer'i (CPdxArray<int8> / blob):
//   +0  char* veri     +8  int kapasite
//   +12 int boyut      +16 allocator*   (giriste okunmuyor)
// Send yalnizca +0 ve +12'yi okur -> kendi blob'umuzu kurabiliriz.
struct GameBlob {
  void *data;
  int capacity;
  int size;
  void *allocator;
};

// ============================================================================
//  KENDI HANDLER'IMIZI YARAT
//  Host'un save yuklemesini beklemeden gonderebilmek icin.
//
//  Oyun da ayni seyi yapiyor (Execute icinde):
//      obj = malloc(240);  ctor(obj, nullRef, peerId);
//  Duz malloc kullanmasi bizim icin iyi haber -- allocator uyumsuzlugu yok.
//
//  Ctor lf+144'u (ag oturumu) SIFIR birakir, onu biz dolduruyoruz.
// ============================================================================
static void *CreateOwnHandler(int peerId) {
  if (!pCtor || !g_nullRefAddr)
    return nullptr;

  void *obj = malloc(240);
  if (!obj)
    return nullptr;
  memset(obj, 0, 240);

  __try {
    void *nullRefValue = *(void **)g_nullRefAddr;
    pCtor(obj, nullRefValue, peerId);
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    free(obj);
    return nullptr;
  }
  return obj;
}

// Handler'in oturum alanini garanti altina al.
// Alici tarafta yaratilan handler'da lf+144 SIFIRDIR; oyle birakirsak
// Send icindeki post cagrisi sub_14223BBC0(0, ...) olur ve oyun coker.
// Donus: oturum hazir mi.
static bool EnsureSession(void *lf) {
  __try {
    uintptr_t *slot = (uintptr_t *)((uintptr_t)lf + LF::SESSION);
    if (*slot != 0)
      return true; // zaten dolu (gonderen tarafta yaratilmis handler)
    uintptr_t sess = GameManager::GetSessionPointer();
    if (sess == 0)
      return false;
    *slot = sess;
    return true;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    return false;
  }
}

// Kendi gonderimimizin suresince acik kalir. CSessionPost hook'u bu pencerede
// gecen komutun gonderen kimligini (cmd+12) 1 yapar -- IsValid host sarti icin.
static volatile bool g_sendingNow = false;
bool IsSendingNow() { return g_sendingNow; }

// __try, destructor'lu nesne barindiran fonksiyonda kullanilamaz (C2712).
// Cagri POD-only burada yapiliyor.
static bool CallSendRaw(void *lf, void *blob, char flag) {
  g_sendingNow = true;
  __try {
    pSendTramp(lf, blob, flag);
    g_sendingNow = false;
    return true;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    g_sendingNow = false;
    return false;
  }
}

bool SendFileFromDisk(const char *path) {
  g_lastResult[0] = '\0';

  if (!path || !*path) {
    strncpy(g_lastResult, "Dosya yolu bos", sizeof(g_lastResult) - 1);
    return false;
  }
  if (!pSendTramp || !pSetNameTramp) {
    strncpy(g_lastResult, "Hook'lar kurulmamis", sizeof(g_lastResult) - 1);
    return false;
  }

  // Yakalanmis handler yoksa kendimiz yaratalim -> host'u beklemeye gerek yok.
  if (!g_pLargeFile) {
    if (!g_ownHandler)
      g_ownHandler = CreateOwnHandler(g_targetPeerId);
    if (!g_ownHandler) {
      strncpy(g_lastResult,
              "Handler yaratilamadi (ctor imzasi eslesmemis olabilir)",
              sizeof(g_lastResult) - 1);
      return false;
    }
    g_pLargeFile = g_ownHandler;
    g_status.usingOwnHandler = true;
  }

  HANDLE h = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, nullptr,
                         OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) {
    _snprintf(g_lastResult, sizeof(g_lastResult) - 1,
              "Dosya acilamadi (hata %lu)", GetLastError());
    return false;
  }

  LARGE_INTEGER li{};
  if (!GetFileSizeEx(h, &li) || li.QuadPart <= 0) {
    CloseHandle(h);
    strncpy(g_lastResult, "Dosya bos veya boyut okunamadi",
            sizeof(g_lastResult) - 1);
    return false;
  }

  // IsValid tavani: parca sayisi <= 0x4000, parca 16 KB -> ~256 MB.
  const unsigned long long maxBytes =
      (unsigned long long)CMD::MAX_CHUNKS * LF::CHUNK_SIZE;
  if ((unsigned long long)li.QuadPart > maxBytes) {
    CloseHandle(h);
    _snprintf(g_lastResult, sizeof(g_lastResult) - 1,
              "Dosya cok buyuk: %llu MB (tavan %llu MB)",
              (unsigned long long)li.QuadPart / (1024ull * 1024ull),
              maxBytes / (1024ull * 1024ull));
    return false;
  }

  int size = (int)li.QuadPart;
  std::vector<char> data((size_t)size);
  DWORD read = 0;
  BOOL ok = ReadFile(h, data.data(), (DWORD)size, &read, nullptr);
  CloseHandle(h);
  if (!ok || read != (DWORD)size) {
    strncpy(g_lastResult, "Dosya okunamadi", sizeof(g_lastResult) - 1);
    return false;
  }

  // Adi ayarla: kullanici bos biraktiysa dosyanin kendi adini kullan.
  std::string base = g_nameBuffer;
  std::string ext = g_extBuffer;
  std::string name;
  if (base.empty()) {
    const char *slash = strrchr(path, '\\');
    name = slash ? (slash + 1) : path;
  } else if (!ext.empty() && base.size() >= ext.size() &&
             base.compare(base.size() - ext.size(), ext.size(), ext) == 0) {
    // Kullanici uzantiyi ada zaten yazmis -> ikinci kez ekleme.
    name = base;
  } else {
    name = base + ext;
  }
  g_overrideName.assign(name.c_str(), name.size());
  pSetNameTramp(g_pLargeFile, &g_overrideName, 0);

  if (!EnsureSession(g_pLargeFile)) {
    strncpy(g_lastResult,
            "Ag oturumu yok - lobide/oyunda degilsin veya oturum bulunamadi",
            sizeof(g_lastResult) - 1);
    return false;
  }

  GameBlob blob{};
  blob.data = data.data();
  blob.capacity = size;
  blob.size = size;
  blob.allocator = nullptr; // giriste okunmuyor

  int chunks = size / (int)LF::CHUNK_SIZE + ((size % (int)LF::CHUNK_SIZE) ? 1 : 0);

  if (!CallSendRaw(g_pLargeFile, &blob, g_lastFlag)) {
    strncpy(g_lastResult, "Send CRASH - gonderim iptal",
            sizeof(g_lastResult) - 1);
    return false;
  }

  _snprintf(g_lastResult, sizeof(g_lastResult) - 1,
            "Gonderildi: %s  (%d byte, %d parca)", name.c_str(), size, chunks);
  LOG_OK("[SaveTransfer] " << g_lastResult);
  return true;
}

bool Initialize() {
  static bool s_done = false;
  if (s_done)
    return true;

  // ── Silver-tarzi TEK hook: LoadSaveGame (sub_140D8BCE0) ──
  // Eski 4 dusuk-seviye hook (CLargeFile::Send/SetName, CStartFileTransfer::
  // Execute/IsValid) KALDIRILDI. Bunlardan biri bot-kick / inject-loop ile
  // cakisip "SEH exception"a yol aciyordu (bkz. game_manager: bu dosya #if 0
  // ile kapatilinca bot-kick duzelmisti). Silver'in tek hook'u hem daha basit
  // hem cakismayi kokten onler.
  pLoadSaveTarget =
      (void *)PatternScanner::FindPatternIDA("hoi4.exe", SIG_LoadSaveGame);
  g_status.sendAddr = (uintptr_t)pLoadSaveTarget; // geriye donuk uyumluluk
  g_status.loadSaveAddr = (uintptr_t)pLoadSaveTarget;
  g_status.setNameAddr = 0;
  g_status.derivedOffsets = 0; // OLU alan, artik hesaplanmiyor

  if (!PatternScanner::IsValid((uintptr_t)pLoadSaveTarget)) {
    LOG_ERR("[SaveTransfer] LoadSaveGame imzasi eslesmedi - hook kurulamadi");
    return false;
  }

  if (MH_CreateHook(pLoadSaveTarget, &hkLoadSaveGame,
                    (LPVOID *)&pLoadSaveTramp) == MH_OK &&
      MH_EnableHook(pLoadSaveTarget) == MH_OK) {
    g_status.sendHooked = true;
    LOG_OK("[SaveTransfer] LoadSaveGame hook: 0x"
           << std::hex << (uintptr_t)pLoadSaveTarget << std::dec
           << "  (host save yukleyince meta+32/+96 konsola yazilir)");
    s_done = true;
  } else {
    LOG_ERR("[SaveTransfer] LoadSaveGame hook olusturulamadi");
  }

  // "Herkese zorla" icin host'a elle gonderim fonksiyonu (sub_140D86400).
  // Hook DEGIL, sadece cagirdigimiz fonksiyon -> bot-kick cakismasi yok.
  uintptr_t sendAddr =
      PatternScanner::FindPatternIDA("hoi4.exe", SIG_SendSaveToPeer);
  if (PatternScanner::IsValid(sendAddr)) {
    pSendSaveToPeer = (fnSendSaveToPeer)sendAddr;
    g_status.sendToPeerAddr = sendAddr;
    LOG_OK("[SaveTransfer] SendSaveToPeer: 0x" << std::hex << sendAddr
           << std::dec << "  (herkese-zorla host hedefi hazir)");
  } else {
    pSendSaveToPeer = nullptr;
    LOG_WARN("[SaveTransfer] SendSaveToPeer imzasi eslesmedi - herkese-zorla "
             "host'a ulasamaz (sadece guest'lere)");
  }

  // ── Dusuk-seviye gonderim fonksiyonlari (HOOK DEGIL, sadece cagrilabilir
  //    pointer -> bot-kick cakismasi yok). SendFileFromDisk (diskteki keyfi
  //    dosya = PNG dahil) bunlari kullanir. Eskiden hook'landiklari icin
  //    yanlislikla bot-kick crash'ine baglanmis + kaldirilmislardi; gercek
  //    sebep buffer'di. Simdi cagrilabilir olarak geri geliyorlar. ──
  {
    uintptr_t aSend =
        PatternScanner::FindPatternIDA("hoi4.exe", SIG_LargeFileSend);
    if (PatternScanner::IsValid(aSend)) {
      pSendTramp = (fnLargeFileSend)aSend;
      g_status.largeFileSendAddr = aSend;
      LOG_OK("[SaveTransfer] CLargeFile::Send: 0x" << std::hex << aSend << std::dec);
    } else {
      LOG_WARN("[SaveTransfer] CLargeFile::Send imzasi eslesmedi - dosya gonderme calismaz");
    }

    uintptr_t aSetName =
        PatternScanner::FindPatternIDA("hoi4.exe", SIG_LargeFileSetName);
    if (PatternScanner::IsValid(aSetName)) {
      pSetNameTramp = (fnLargeFileSetName)aSetName;
      g_status.setNameHooked = true;
      g_status.setNameAddr = aSetName;
      LOG_OK("[SaveTransfer] CLargeFile::SetName: 0x" << std::hex << aSetName << std::dec);
    } else {
      LOG_WARN("[SaveTransfer] CLargeFile::SetName imzasi eslesmedi");
    }

    // Ctor + null-ref: host transfer baslatmasini BEKLEMEDEN kendi handler'imizi
    // yaratabilmek icin. null-ref global adresi = ctorMatch+49 + rel32@(+45)
    // (mov rax,[rip+X] / mov [rcx+8],rax -> X'in isaret ettigi global).
    uintptr_t aCtor =
        PatternScanner::FindPatternIDA("hoi4.exe", SIG_LargeFileCtor);
    if (PatternScanner::IsValid(aCtor)) {
      pCtor = (fnLargeFileCtor)aCtor;
      g_status.ctorAddr = aCtor;
      __try {
        int rel = *(int *)(aCtor + 45);
        g_nullRefAddr = aCtor + 49 + (int64_t)rel;
        g_status.ctorReady = (pCtor != nullptr && g_nullRefAddr != 0);
      } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_nullRefAddr = 0;
      }
      LOG_OK("[SaveTransfer] CLargeFile::ctor: 0x" << std::hex << aCtor
             << "  nullRef=0x" << g_nullRefAddr << std::dec
             << (g_status.ctorReady ? "  [HAZIR]" : "  [nullRef YOK]"));
    } else {
      LOG_WARN("[SaveTransfer] CLargeFile::ctor imzasi eslesmedi - kendi handler yaratilamaz");
    }
  }

  return s_done;
}

} // namespace SaveTransfer
