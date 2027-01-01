#pragma once

/*
 * Pattern Provider
 * ---------------------------------------------------------------------------
 * Byte-pattern imzalari yerel olarak gomulu patterns_data.h icinden yuklenir.
 * Sunucu, sifreleme veya dogrulama yoktur; imzalar duz halde RAM'de tutulur.
 */

#include <string>
#include <cstdint>

namespace PatternProvider {

// Isimli imza icin tarama. Yuklu degilse veya anahtar yoksa 0xDEADBEEF.
uintptr_t ScanKey(const char* key);

// Gomulu patterns.json'u parse edip global'leri doldurur. Idempotent.
bool Ensure();

// Duz patterns.json metnini parse edip global'leri doldurur.
bool LoadFromJson(const std::string& json);

// Global'ler dolu mu?
bool IsLoaded();

} // namespace PatternProvider
