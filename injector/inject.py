"""
============================================================================
 BASIT DLL INJECTOR (Eğitim Amaçlı)
============================================================================

 Bu script, DLL dosyasını hedef process'e inject eder.
 
 DLL Injection Teknikleri:
 ───────────────────────────
 1. LoadLibrary Injection (Bu script bunu kullanır)
    - Hedef process'te LoadLibraryA çağrısı yapar
    - En yaygın ve en basit yöntem
 
 2. Manual Mapping
    - DLL'i doğrudan belleğe yükler
    - LoadLibrary kullanmaz
    - Daha zor tespit edilir
 
 3. Thread Hijacking
    - Mevcut bir thread'i ele geçirir
    - Yeni thread oluşturmaz
 
 LoadLibrary Injection Adımları:
 ──────────────────────────────
 1. OpenProcess   - Hedef process'e handle al
 2. VirtualAllocEx - Hedef process'te bellek ayır
 3. WriteProcessMemory - DLL yolunu bu belleğe yaz
 4. CreateRemoteThread - LoadLibraryA'yı DLL yolu ile çağır
 5. Temizlik

 Kullanım:
 ─────────
 python inject.py --pid <process_id>
 python inject.py --name hoi4.exe
 python inject.py --name hoi4.exe --dll "C:\\path\\to\\HOI4_Educational.dll"

============================================================================
"""

import ctypes
import ctypes.wintypes as wintypes
import sys
import os
import argparse
import time

# ======================== WINDOWS API SABİTLERİ ========================

PROCESS_ALL_ACCESS = 0x1F0FFF
MEM_COMMIT = 0x1000
MEM_RESERVE = 0x2000
MEM_RELEASE = 0x8000
PAGE_READWRITE = 0x04

# ======================== WINDOWS API FONKSİYONLARI ========================

kernel32 = ctypes.WinDLL('kernel32', use_last_error=True)

# Process açma
OpenProcess = kernel32.OpenProcess
OpenProcess.restype = wintypes.HANDLE
OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]

# Bellek ayırma (hedef process'te)
VirtualAllocEx = kernel32.VirtualAllocEx
VirtualAllocEx.restype = wintypes.LPVOID
VirtualAllocEx.argtypes = [wintypes.HANDLE, wintypes.LPVOID, ctypes.c_size_t, 
                           wintypes.DWORD, wintypes.DWORD]

# Belleğe yazma (hedef process'te)
WriteProcessMemory = kernel32.WriteProcessMemory
WriteProcessMemory.restype = wintypes.BOOL
WriteProcessMemory.argtypes = [wintypes.HANDLE, wintypes.LPVOID, wintypes.LPCVOID,
                               ctypes.c_size_t, ctypes.POINTER(ctypes.c_size_t)]

# Uzak thread oluşturma (hedef process'te)
CreateRemoteThread = kernel32.CreateRemoteThread
CreateRemoteThread.restype = wintypes.HANDLE
CreateRemoteThread.argtypes = [wintypes.HANDLE, ctypes.c_void_p, ctypes.c_size_t,
                               wintypes.LPVOID, wintypes.LPVOID, wintypes.DWORD,
                               ctypes.POINTER(wintypes.DWORD)]

# Bellek serbest bırakma
VirtualFreeEx = kernel32.VirtualFreeEx
VirtualFreeEx.restype = wintypes.BOOL
VirtualFreeEx.argtypes = [wintypes.HANDLE, wintypes.LPVOID, ctypes.c_size_t, wintypes.DWORD]

# Handle kapatma
CloseHandle = kernel32.CloseHandle

# Thread bekleme
WaitForSingleObject = kernel32.WaitForSingleObject

# ======================== PROCESS BULMA ========================

def find_process_by_name(process_name: str) -> int:
    """
    Process adına göre PID bul
    
    CreateToolhelp32Snapshot API'si ile çalışan tüm process'leri listeler
    ve adı eşleşen process'in PID'sini döndürür.
    """
    import ctypes
    
    TH32CS_SNAPPROCESS = 0x2
    
    class PROCESSENTRY32(ctypes.Structure):
        _fields_ = [
            ('dwSize', wintypes.DWORD),
            ('cntUsage', wintypes.DWORD),
            ('th32ProcessID', wintypes.DWORD),
            ('th32DefaultHeapID', ctypes.POINTER(ctypes.c_ulong)),
            ('th32ModuleID', wintypes.DWORD),
            ('cntThreads', wintypes.DWORD),
            ('th32ParentProcessID', wintypes.DWORD),
            ('pcPriClassBase', ctypes.c_long),
            ('dwFlags', wintypes.DWORD),
            ('szExeFile', ctypes.c_char * 260),
        ]
    
    snapshot = kernel32.CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0)
    
    pe32 = PROCESSENTRY32()
    pe32.dwSize = ctypes.sizeof(PROCESSENTRY32)
    
    if kernel32.Process32First(snapshot, ctypes.byref(pe32)):
        while True:
            name = pe32.szExeFile.decode('utf-8', errors='ignore')
            if name.lower() == process_name.lower():
                pid = pe32.th32ProcessID
                CloseHandle(snapshot)
                return pid
            
            if not kernel32.Process32Next(snapshot, ctypes.byref(pe32)):
                break
    
    CloseHandle(snapshot)
    return 0

# ======================== DLL INJECTION ========================

def inject_dll(pid: int, dll_path: str) -> bool:
    """
    DLL'i hedef process'e inject et (LoadLibrary yöntemi)
    
    Adımlar:
    1. OpenProcess      → Process'e erişim handle'ı al
    2. VirtualAllocEx   → Hedef process'te bellek ayır (DLL yolu için)
    3. WriteProcessMemory → DLL tam yolunu bu belleğe yaz
    4. GetProcAddress   → kernel32.dll'deki LoadLibraryA adresini al
    5. CreateRemoteThread → Hedef process'te LoadLibraryA'yı çağır
    6. Temizlik          → Belleği serbest bırak, handle'ları kapat
    """
    
    print(f"\n{'='*50}")
    print(f"  HOI4 Educational DLL Injector")
    print(f"{'='*50}")
    print(f"\n  Hedef PID   : {pid}")
    print(f"  DLL Yolu    : {dll_path}")
    print()
    
    # DLL dosyası var mı kontrol et
    if not os.path.exists(dll_path):
        print(f"[HATA] DLL dosyasi bulunamadi: {dll_path}")
        return False
    
    # Tam yol al
    dll_path = os.path.abspath(dll_path)
    dll_bytes = dll_path.encode('ascii') + b'\x00'
    
    print(f"[1/5] Process aciliyor (PID: {pid})...")
    
    # 1. Process'e handle al
    # PROCESS_ALL_ACCESS: Tam yetki (okuma, yazma, thread oluşturma vs.)
    h_process = OpenProcess(PROCESS_ALL_ACCESS, False, pid)
    
    if not h_process:
        error = ctypes.get_last_error()
        print(f"[HATA] Process acilamadi! Hata kodu: {error}")
        print(f"[IPUCU] Yonetici olarak calistirin (Run as Administrator)")
        return False
    
    print(f"[2/5] Hedef process'te bellek ayriliyor ({len(dll_bytes)} byte)...")
    
    # 2. Hedef process'te bellek ayır
    # Bu belleğe DLL yolunu yazacağız
    alloc_addr = VirtualAllocEx(
        h_process,          # Hedef process handle
        None,               # Adres (null = OS seçsin)
        len(dll_bytes),     # Boyut
        MEM_COMMIT | MEM_RESERVE,  # Commit + Reserve
        PAGE_READWRITE      # Okuma + Yazma izni
    )
    
    if not alloc_addr:
        print(f"[HATA] Bellek ayrilamadi!")
        CloseHandle(h_process)
        return False
    
    print(f"     Ayrilan adres: 0x{alloc_addr:016X}")
    
    print(f"[3/5] DLL yolu belleğe yaziliyor...")
    
    # 3. DLL tam yolunu ayrılan belleğe yaz
    written = ctypes.c_size_t(0)
    success = WriteProcessMemory(
        h_process,                          # Hedef process
        alloc_addr,                         # Hedef adres
        dll_bytes,                          # Yazılacak veri (DLL yolu)
        len(dll_bytes),                     # Veri boyutu
        ctypes.byref(written)               # Yazılan byte sayısı
    )
    
    if not success:
        print(f"[HATA] Belleğe yazma başarısız!")
        VirtualFreeEx(h_process, alloc_addr, 0, MEM_RELEASE)
        CloseHandle(h_process)
        return False
    
    print(f"[4/5] LoadLibraryA ile DLL yukleniyor...")
    
    # 4. kernel32.dll'deki LoadLibraryA fonksiyonunun adresini al
    # 
    # Neden bu çalışır?
    # kernel32.dll her process'te aynı adrese yüklenir (ASLR hariç,
    # ama kernel32 için Windows bunu garantiler).
    # Bu yüzden bizim process'teki LoadLibraryA adresi,
    # hedef process'teki adres ile aynıdır.
    
    h_kernel32 = kernel32.GetModuleHandleA(b"kernel32.dll")
    load_library_addr = kernel32.GetProcAddress(h_kernel32, b"LoadLibraryA")
    
    if not load_library_addr:
        print(f"[HATA] LoadLibraryA adresi alinamadi!")
        VirtualFreeEx(h_process, alloc_addr, 0, MEM_RELEASE)
        CloseHandle(h_process)
        return False
    
    print(f"     LoadLibraryA adresi: 0x{load_library_addr:016X}")
    
    # 5. Hedef process'te yeni thread oluştur
    # Bu thread LoadLibraryA(dll_path) çağrısını yapar
    # LoadLibraryA DLL'i yükler → DllMain çağrılır → Hook'lar kurulur
    
    thread_id = wintypes.DWORD(0)
    h_thread = CreateRemoteThread(
        h_process,                          # Hedef process
        None,                               # Güvenlik öznitelikleri
        0,                                  # Stack boyutu (varsayılan)
        load_library_addr,                  # Thread fonksiyonu = LoadLibraryA
        alloc_addr,                         # Parametre = DLL yolu adresi
        0,                                  # Bayraklar (hemen başla)
        ctypes.byref(thread_id)             # Thread ID
    )
    
    if not h_thread:
        print(f"[HATA] Uzak thread olusturulamadi!")
        VirtualFreeEx(h_process, alloc_addr, 0, MEM_RELEASE)
        CloseHandle(h_process)
        return False
    
    print(f"[5/5] Thread olusturuldu (TID: {thread_id.value}), bekleniyor...")
    
    # Thread'in tamamlanmasını bekle
    WaitForSingleObject(h_thread, 5000)  # 5 saniye timeout
    
    # 6. Temizlik
    VirtualFreeEx(h_process, alloc_addr, 0, MEM_RELEASE)
    CloseHandle(h_thread)
    CloseHandle(h_process)
    
    print(f"\n[BASARILI] DLL basariyla inject edildi!")
    print(f"  Oyun icinde INSERT tusuna basin (menu ac/kapat)")
    print(f"  END tusuna basin (hook'lari kaldir ve cik)")
    print()
    
    return True

# ======================== ANA PROGRAM ========================

def main():
    parser = argparse.ArgumentParser(
        description='HOI4 Educational DLL Injector',
        formatter_class=argparse.RawDescriptionHelpFormatter,
        epilog="""
Ornekler:
  python inject.py --name hoi4.exe
  python inject.py --pid 12345
  python inject.py --name hoi4.exe --dll "C:\\path\\to\\HOI4_Educational.dll"
        """
    )
    
    group = parser.add_mutually_exclusive_group(required=True)
    group.add_argument('--pid', type=int, help='Hedef process ID')
    group.add_argument('--name', type=str, help='Hedef process adi (orn: hoi4.exe)')
    
    parser.add_argument('--dll', type=str, default=None,
                       help='DLL dosya yolu (varsayilan: ayni dizindeki HOI4_Educational.dll)')
    
    args = parser.parse_args()
    
    # PID bul
    pid = args.pid
    if args.name:
        print(f"[*] '{args.name}' process'i araniyor...")
        pid = find_process_by_name(args.name)
        if pid == 0:
            print(f"[HATA] '{args.name}' process'i bulunamadi!")
            print(f"[IPUCU] Oyunun calisiyor oldugundan emin olun.")
            sys.exit(1)
        print(f"[*] Bulundu! PID: {pid}")
    
    # DLL yolu
    if args.dll:
        dll_path = args.dll
    else:
        # Varsayılan: script'in bulunduğu dizindeki DLL
        script_dir = os.path.dirname(os.path.abspath(__file__))
        dll_path = os.path.join(script_dir, "..", "build", "bin", "Release", "HOI4_Educational.dll")
        
        if not os.path.exists(dll_path):
            # Alternatif yol dene
            dll_path = os.path.join(script_dir, "..", "build", "Release", "HOI4_Educational.dll")
    
    # Inject et
    success = inject_dll(pid, dll_path)
    
    if not success:
        sys.exit(1)

if __name__ == "__main__":
    main()
