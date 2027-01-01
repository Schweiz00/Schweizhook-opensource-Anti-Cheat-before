/*
 * Pattern Provider
 * ---------------------------------------------------------------------------
 *  Gomulu patterns.json (patterns_data.h) acik halde RAM'e yuklenir ve
 *  isimli imzalar map'te tutulur. Tarama sirasinda duz bytes/mask kullanilir.
 */

#include "pattern_provider.h"
#include "patterns_data.h"
#include "../memory/pattern_scanner.h"
#include "../config.h"

#include <map>
#include <string>
#include <sstream>

namespace PatternProvider {

namespace {

bool g_loaded = false;

struct Entry {
    std::string bytes;
    std::string mask;
};
std::map<std::string, Entry> g_store;

// "48 89 ? C0" -> bytes(0x00 wildcard) + mask("xx?x")
void IdaToBytesMask(const std::string& ida, std::string& bytes, std::string& mask) {
    bytes.clear(); mask.clear();
    std::istringstream iss(ida);
    std::string tok;
    while (iss >> tok) {
        if (tok == "?" || tok == "??") {
            bytes.push_back('\x00');
            mask.push_back('?');
        } else {
            bytes.push_back((char)(uint8_t)std::stoi(tok, nullptr, 16));
            mask.push_back('x');
        }
    }
}

// "patterns" blogundaki TUM "key":"value" ciftlerini g_store'a al.
void ParseAll(const std::string& block) {
    g_store.clear();

    size_t i = 0;
    while (true) {
        size_t k1 = block.find('"', i);
        if (k1 == std::string::npos) break;
        size_t k2 = block.find('"', k1 + 1);
        if (k2 == std::string::npos) break;
        std::string key = block.substr(k1 + 1, k2 - k1 - 1);

        size_t colon = block.find(':', k2);
        if (colon == std::string::npos) break;
        size_t v1 = block.find('"', colon);
        if (v1 == std::string::npos) break;
        std::string val;
        size_t j = v1 + 1;
        for (; j < block.size(); j++) {
            char c = block[j];
            if (c == '\\' && j + 1 < block.size()) { val += block[j + 1]; j++; continue; }
            if (c == '"') break;
            val += c;
        }

        Entry e;
        IdaToBytesMask(val, e.bytes, e.mask);
        g_store[key] = std::move(e);
        i = j + 1;
    }
}

} // namespace

bool IsLoaded() { return g_loaded; }

uintptr_t ScanKey(const char* key) {
    auto it = g_store.find(key);
    if (it == g_store.end()) return 0xDEADBEEF;

    return PatternScanner::FindPattern("hoi4.exe",
        it->second.bytes.c_str(), it->second.mask.c_str());
}

bool LoadFromJson(const std::string& json) {
    // "patterns": { ... } blogunu izole et.
    size_t pb = json.find("\"patterns\"");
    if (pb == std::string::npos) return false;
    size_t brace = json.find('{', pb);
    if (brace == std::string::npos) return false;
    int depth = 0; size_t end = std::string::npos;
    for (size_t i = brace; i < json.size(); i++) {
        if (json[i] == '{') depth++;
        else if (json[i] == '}') { if (--depth == 0) { end = i; break; } }
    }
    if (end == std::string::npos) return false;
    std::string block = json.substr(brace, end - brace + 1);

    ParseAll(block);
    if (g_store.empty()) return false;
    g_loaded = true;
    return true;
}

bool Ensure() {
    if (g_loaded) return true;
    bool ok = LoadFromJson(kEmbeddedPatterns);
    if (ok) LOG_OK("[PATTERN] " << g_store.size() << " pattern yuklendi (gomulu)");
    else    LOG_ERR("[PATTERN] Gomulu patternlar parse edilemedi, store=" << g_store.size());
    return ok;
}

} // namespace PatternProvider
