# Event Ödül Sistemi — İmza Referansı

HOI4 **1.16.x** için doğrulanmış. Hepsi `src/game/game_manager.cpp` içinde
string literal olarak duruyor, `PatternScanner::FindPatternIDA` ile taranıyor.
`ResolveEventOffsets()` her açılışta çözer ve sonucu konsola yazar.

Tasarım ilkesi: **offsetler sabit yazılmaz, imza eşleşmesinin içinden okunur.**
Her imzada wildcard (`?`) tam olarak ihtiyaç duyulan değerin üzerindedir, çünkü
o değerler zaten instruction immediate'i olarak fonksiyonun içinde durur. Oyun
güncellenip struct offsetleri kayarsa sistem kendini onarır.

---

## 1. SIG_FindPendingEvent — 48 byte

IDA: `sub_1401DA9C0` · RVA `0x1DA9C0`

```
48 8B 81 ? ? ? ? 48 63 89 ? ? ? ? 4C 6B C1 ? 4C 03 C0 49 3B C0 74 ? 66 0F 1F
44 00 00 39 10 74 ? 48 83 C0 ? 49 3B C0 75 ? 33 C0 C3
```
```
xxx????xxx????xxx?xxxxxxx?xxxxxxxxx?xxx?xxxx?xxx
```

| Konum | Boyut | Türetilen | 1.16.x |
|---|---|---|---|
| +3 | dword | `GS_PENDING_ARRAY` | `0x560` |
| +10 | dword | `GS_PENDING_COUNT` | `0x56C` |
| +17 | byte | `PENDING_STRIDE` | `0x38` |

```asm
48 8B 81 60 05 00 00    mov    rax, [rcx+0x560]
48 63 89 6C 05 00 00    movsxd rcx, [rcx+0x56C]
4C 6B C1 38             imul   r8, rcx, 0x38
```

---

## 2. SIG_EventOptionArray — 15 byte

`CEvent::ExecuteOption` içindeki option dizisi erişimi.

```
48 8B 83 ? ? ? ? 48 8B ? 48 8B 0C F8 E8
```
```
xxx????xx?xxxxx
```

| Konum | Boyut | Türetilen | 1.16.x |
|---|---|---|---|
| +3 | dword | `EV_OPTION_ARRAY` | `0x368` |

---

## 3. SIG_EventOptionCount — 14 byte

```
8B 83 ? ? ? ? 85 C0 74 ? 3B ? 7D ?
```
```
xx????xxx?x?x?
```

| Konum | Boyut | Türetilen | 1.16.x |
|---|---|---|---|
| +2 | dword | `EV_OPTION_COUNT` | `0x374` |

---

## 4. SIG_SelectEventOptionCtor — 72 byte

IDA: `sub_141527B30` · RVA `0x1527B30` — komut kurmak için **şart**.

```
48 89 5C 24 ? 48 89 4C 24 ? 55 56 57 48 83 EC ? 49 8B F9 49 8B F0 8B EA 48 8B
D9 C6 41 08 00 C7 41 0C FF FF FF FF 33 C9 89 4B ? C7 43 ? 00 00 FF FF 66 89 4B
? 48 89 4B ? 48 8D 05 ? ? ? ? 48 89 03 89 53 ?
```
```
xxxx?xxxx?xxxxxx?xxxxxxxxxxxxxxxxxxxxxxxxxx?xx?xxxxxxx?xxx?xxx????xxxxx?
```

| Konum | Boyut | Türetilen | 1.16.x |
|---|---|---|---|
| — | — | ctor adresi | `0x1527B30` |
| +71 | byte | `CMD_PENDING_KEY` | `0x28` |
| +75 | byte | `CMD_EVENT_REF` | `0x2C` |

İmza fonksiyon **prologue'undan** başlar. (İlk sürümde 28 byte içeriden
başlıyordu ve offsetler kayıyordu — düzeltildi.)

**İmza:** `ctor(this, pendingKey, pEvent, &countryTag, pScope, optionIndex)`

---

## 5. SIG_SelectEventOptionFields — 33 byte

Aynı ctor'un tag / scope / option index yazan bölümü.

```
8B 07 89 43 ? 48 8D 4B ? 48 8B 7C 24 ? 48 8B D7 E8 ? ? ? ? 90 8B 44 24 ? 89 83
? ? ? ?
```
```
xxxx?xxx?xxxx?xxxx????xxxx?xx????
```

| Konum | Boyut | Türetilen | 1.16.x |
|---|---|---|---|
| +4 | byte | `CMD_COUNTRY_TAG` | `0x34` |
| +8 | byte | `CMD_SCOPE` | `0x38` |
| +29 | dword | **`CMD_OPTION_INDEX`** | `0xE8` |

```asm
8B 07                mov  eax, [rdi]
89 43 34             mov  [rbx+0x34], eax     ; ülke tag
48 8D 4B 38          lea  rcx, [rbx+0x38]     ; scope
...
89 83 E8 00 00 00    mov  [rbx+0xE8], eax     ; OPTION INDEX
```

> **En kritik alan bu.** `0x34` option index sanılıp `0xE8` sıfır bırakıldığında
> komut `CSessionPost`'tan `OK` dönüyor ama oyun hiçbir şey yapmıyordu.
> `IsValid` `cmd+0x34 > 0` istiyor — çünkü orası bir **ülke tag'i**.

---

## 6. SIG_EventIdFromString — 42 byte

IDA: `sub_1401F03A0` — `"china.9"` → sayısal ID.
Ayırt edici bayt: `B2 2E` = `mov dl, '.'`

```
48 89 5C 24 ? 48 89 6C 24 ? 48 89 74 24 ? 57 41 56 41 57 48 81 EC ? ? ? ? 48 8B
D9 41 BE FF FF FF FF 45 8B C6 B2 2E E8
```
```
xxxx?xxxx?xxxx?xxxxxxxx????xxxxxxxxxxxxxxx
```

Formül: `id = 100000 × (namespace_index + 10) + event_numarası`

MSVC `std::string*` alır (+0 buf/ptr, +16 size, +24 cap). DLL de MSVC `/MT`
olduğu için layout birebir uyuşur, marshalling gerekmez.

---

## 7. SIG_DbLookup — 32 byte

IDA: `sub_14220A3D0` — `{type=50, id}` → `CEvent*`

```
48 83 EC ? 8B 01 3D 68 12 00 00 76 ? 48 8B 05 ? ? ? ? 48 85 C0 74 ? 48 8B D1 48
8B C8 E8
```
```
xxx?xxxxxxxx?xxx????xxxx?xxxxxxx
```

Dönen nesne RTTI adıyla doğrulanır (`"Event"` içermeli); konsolun yaptığı
`__RTDynamicCast` çağrısına gerek kalmaz.

---

## 8. SIG_AddPendingEvent — 46 byte

IDA: `sub_1401CAB70` — event'i pending listeye ekler, **key** döner.
Ayırt edici: `B9 B0 00 00 00` = `mov ecx, 176` (EventScope kopyası için alloc)

```
48 89 5C 24 ? 48 89 6C 24 ? 48 89 74 24 ? 57 41 54 41 55 41 56 41 57 48 83 EC ?
49 8B F9 4D 8B E0 4C 8B EA 4C 8B F1 B9 B0 00 00 00 E8
```
```
xxxx?xxxx?xxxx?xxxxxxxxxxxx?xxxxxxxxxxxxxxxxxx
```

| Konum | Boyut | Kullanım |
|---|---|---|
| +41 | dword | `SCOPE_SIZE` **doğrulaması** (176) |

`SCOPE_SIZE` yığın dizisi boyutu olduğu için `constexpr` kalmak zorunda; runtime'da
oyunun kendi immediate'iyle karşılaştırılır, uyuşmazsa konsola hata basılır.

**İmza:** `AddPendingEvent(gs, pEvent, &tag, pScope, pTime, forcedKey) -> key`

Kayıt düzeni: `+0` key · `+8` pEvent · `+16` scope kopyası · `+24` ülke tag ·
`+40` zaman. Sayaç `gs+1176` (`0x498`).

---

## 9. SIG_EventScopeCtor — 39 byte

IDA: `sub_1405286D0`

```
4C 8B C1 48 8D 05 ? ? ? ? 48 89 01 33 C9 41 89 48 08 41 C7 40 0C 01 00 00 00 41
C7 40 10 ? ? ? ? 49 89 48 30
```
```
xxxxxx????xxxxxxxxxxxxxxxxxxxxx????xxxx
```

---

## 10. SIG_EventScopeSetCountry — 40 byte

IDA: `sub_14052DD00` — `scope+0x08 = tag`

```
48 89 5C 24 ? 57 48 83 EC ? 48 8B FA 48 8B D9 45 84 C0 74 ? E8 ? ? ? ? 8B 07 89
43 ? 48 8B 5C 24 ? 48 83 C4 ?
```
```
xxxx?xxxx?xxxxxxxxxx?x????xxxx?xxxx?xxx?
```

---

## Hâlâ sabit yazılı olanlar

Bunlar imzadan türetilmiyor. Oyun güncellenirse **elle kontrol edilmeli.**

| Sabit | Değer | Not |
|---|---|---|
| `SELECT_EVENT_OPTION_CMD_SIZE` | 240 | Çağıran fonksiyondaki `mov ecx, 240`'tan alınabilir; henüz imzası yok |
| `SCOPE_SIZE` | 176 | Runtime'da **doğrulanıyor**, uyuşmazsa konsola hata |
| `GS_CURRENT_DATE` | 1128 | `AddPendingEvent` çağıranından okunabilir |
| `DB_TYPE_EVENT` | 50 | Konsol kodunda sabit |
| `PE_KEY / PE_EVENT / PE_SCOPE` | 0x00 / 0x08 / 0x10 | `AddPendingEvent` içinden türetilebilir |
| `EV_ID` | 0x0C | Sadece gösterim amaçlı, kritik değil |
| `SCOPE_COUNTRY / ROOT / FROM / PREV` | 0x08 / 0x18 / 0x20 / 0x28 | `SCOPE_COUNTRY` `SetCountry` imzasından türetilebilir |

---

## Açılışta beklenen konsol çıktısı

```
[EVENT] FindPendingEvent: 0x7ff7...
[EVENT] SelectEventOption ctor: 0x7ff7...
[EVENT] Atesleme zinciri: 5/5 fonksiyon bulundu
[EVENT] EventScope boyutu dogrulandi: 176
[EVENT] Offset cozumu: 10/10 imzadan turetildi
[EVENT]   gs.array=0x560 gs.count=0x56c stride=0x38 ev.optArr=0x368
          ev.optCnt=0x374 cmd.key=0x28 cmd.ref=0x2c cmd.tag=0x34
          cmd.scope=0x38 cmd.opt=0xe8
```

**10/10 ve 5/5 değilse** hangi imzanın tutmadığı ayrıca loglanır. Eksik imza
varsa varsayılan offsetler kullanılır — çalışabilir de, sessizce bozuk da
olabilir. Özellikle `cmd.opt` `0xe8` değilse ödüller hiçbir şey yapmaz.
