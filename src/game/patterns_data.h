#pragma once

// G?m?l? pattern tan?mlar? (yerel, ?ifresiz d?z JSON).
// Byte-pattern imzalar? burada a??k olarak tutulur; sunucu/?ifreleme yoktur.

static const char *kEmbeddedPatterns = R"PATTERNS({
  "version": 1,
  "meta": { "CSessionPostV2_StartOffset": -28 },
  "patterns": {
    "CSessionPost": "48 89 5C 24 ? 57 48 81 EC ? ? ? ? 48 8B FA 48 8B D9 45 84 C0",
    "CSessionPostV2": "44 38 81 95 07 00 00 0F 85",
    "CGameStateSetPlayer": "40 56 57 41 57 48 83 EC ? 8B 02",
    "CGameStateSetPlayerV1": "40 56 57 48 83 EC ? 8B 02 48 89 6C 24",
    "DebugFlag": "80 3D ? ? ? ? ? 74 ? 49 8B 8F",
    "AntiCheatLogFlag": "80 3D ? ? ? ? ? 74 ? 41 B9 ? ? ? ? 41 B8 ? ? ? ? 48 8D 15 ? ? ? ? 48 8D 4C 24 ? E8 ? ? ? ? 44 8B CF",
    "CLogStream": "40 53 48 83 EC ? 48 8B D9 49 C7 C0 ? ? ? ? 49 FF C0 42 80 3C 02 ? 75 ? E8 ? ? ? ? 48 8B C3 48 83 C4 ? 5B C3 CC CC CC CC CC CC CC CC 48 89 54 24",
    "COperator": "48 83 7A ? ? 76 ? 48 8B 12 E9 ? ? ? ? CC 48 83 79",
    "AllowTraits": "48 8D 15 ? ? ? ? 48 8D 8E ? ? ? ? E8 ? ? ? ? 48 8D 15 ? ? ? ? 48 8D 8E ? ? ? ? E8 ? ? ? ? 41 8B 8E",
    "GameStateInstance": "4C 8B 3D ? ? ? ? 49 63 B7 ? ? ? ? 48 85 F6 7E ? 33 DB",
    "CCrashFix": "48 89 5C 24 ? 57 48 83 EC ? 8B DA 48 8B F9 E8 ? ? ? ? 33 C9 89 5F ? 48 8B 5C 24 ? 48 8D 05 ? ? ? ? 48 89 07 48 8B C7 66 C7 47 ? ? ? C7 47 ? ? ? ? ? 89 4F ? C7 47 ? ? ? ? ? 66 89 4F ? 48 89 4F ? 48 83 C4 ? 5F C3 48 89 5C 24 ? 57 48 83 EC ? 48 8D 05",
    "MultiConfig": "48 89 5C 24 ? 48 89 6C 24 ? 48 89 4C 24 ? 56 57 41 56 48 83 EC ? 49 8B F1 49 8B F8 48 8B DA 48 8B E9",
    "GetCCommand": "E9 ? ? ? ? CC CC CC CC CC CC CC CC CC CC CC E9 ? ? ? ? CC CC CC CC CC CC CC CC CC CC CC 40 53 48 83 EC ? 33 C0",
    "SetAI": "48 89 5C 24 ? 48 89 74 24 ? 57 48 83 EC ? 41 8B F0 48 8B DA 48 8B F9 E8 ? ? ? ? 33 C9 66 C7 47 ? ? ? 48 8D 05 ? ? ? ? 89 4F ? 48 89 07 66 89 4F ? 48 89 4F ? C7 47 ? ? ? ? ? C7 47 ? ? ? ? ? 8B 03 48 8B 5C 24 ? 89 47 ? 48 8B C7 89 77 ? 48 8B 74 24 ? 48 83 C4 ? 5F C3 CC CC CC CC CC CC CC CC CC CC CC CC CC 48 89 5C 24 ? 57 48 83 EC ? 48 8B F9",
    "AddPlayer": "48 89 5C 24 ? 48 89 74 24 ? 48 89 4C 24 ? 57 48 83 EC ? 49 8B F9 49 8B D8 48 8B F1 C6 41 ? ? C7 41 ? ? ? ? ? 33 C9 89 4E ? C7 46 ? ? ? ? ? 66 89 4E ? 48 89 4E ? 48 8D 05 ? ? ? ? 48 89 06 48 8D 4E ? E8 ? ? ? ? 90 48 8D 4E",
    "CPauseGameFunc": "48 89 5C 24 ? 48 89 74 24 ? 48 89 4C 24 ? 57 48 83 EC ? 41 0F B6 F1 41 0F B6 D8 48 8B F9 C6 41 ? ? C7 41 ? ? ? ? ? 33 C9 89 4F ? C7 47 ? ? ? ? ? 66 89 4F ? 48 89 4F ? 48 8D 05 ? ? ? ? 48 89 07 48 8D 4F ? E8 ? ? ? ? 88 5F ? 40 88 77 ? 48 8B C7 48 8B 5C 24 ? 48 8B 74 24 ? 48 83 C4 ? 5F C3 CC CC CC CC CC 33 D2",
    "CIncreaseSpeedFunc": "33 D2 C6 41 ? ? 48 8D 05 ? ? ? ? C7 41 ? ? ? ? ? 48 89 01 48 8B C1 89 51 ? C7 41 ? ? ? ? ? 66 89 51 ? 48 89 51 ? C3 CC CC CC 45 33 C0 C6 41 ? ? 48 8D 05 ? ? ? ? C7 41 ? ? ? ? ? 48 89 01 48 8B C1 44 89 41 ? C7 41 ? ? ? ? ? 66 44 89 41 ? 4C 89 41 ? 89 51",
    "CStartGameCommandFunc": "33 D2 C6 41 ? ? 48 8D 05 ? ? ? ? C7 41 ? ? ? ? ? 48 89 01 48 8B C1 89 51 ? C7 41 ? ? ? ? ? 66 89 51 ? 48 89 51 ? C3 CC CC CC 48 89 5C 24 ? 57",
    "CCrashFunc": "45 33 C0 C6 41 ? ? 48 8D 05 ? ? ? ? C7 41 ? ? ? ? ? 48 89 01 48 8B C1 44 89 41 ? C7 41 ? ? ? ? ? 66 44 89 41 ? 4C 89 41 ? 89 51 ? C3 CC CC CC CC CC CC CC CC CC CC CC CC CC 48 89 5C 24 ? 57 48 83 EC ? 48 8D 05",
    "AddPlayerV2": "48 89 5C 24 ? 48 89 74 24 ? 48 89 4C 24 ? 57 48 83 EC ? 49 8B F9 49 8B D8 48 8B F1 C6 41 ? ? C7 41 ? ? ? ? ? 33 C9 89 4E ? C7 46 ? ? ? ? ? 66 89 4E ? 48 89 4E ? 48 8D 05 ? ? ? ? 48 89 06 48 8D 4E ? E8 ? ? ? ? 90 48 8D 4E",
    "inl_1": "48 89 5C 24 ? 48 89 6C 24 ? 48 89 74 24 ? 57 48 81 EC ? ? ? ? 48 63 DA",
    "inl_2": "48 85 C9 74 ? 48 8B 01 48 FF 60 ? 32 C0 C3 CC 48 85 C9 74 ? 48 8B 01 48 FF A0 ? ? ? ? 32 C0 C3 CC CC CC CC CC CC CC CC CC CC CC CC CC CC 48 85 C9 74 ? 48 8B 01 48 FF A0 ? ? ? ? C3",
    "inl_3": "48 85 C9 74 ? 48 8B 01 48 FF A0 ? ? ? ? C3 48 85 C9 74 ? 48 8B 01 48 FF A0 ? ? ? ? C3 48 83 EC",
    "inl_4": "E9 ? ? ? ? CC CC CC CC CC CC CC CC CC CC CC E9 ? ? ? ? CC CC CC CC CC CC CC CC CC CC CC 33 C0",
    "inl_5": "45 33 C9 C6 41 ? ? 48 8D 05 ? ? ? ? 44 89 49 ? 48 89 01 66 44 89 49 ? 4C 89 49 ? C7 41 ? ? ? ? ? C7 41 ? ? ? ? ? 8B 02 89 41 ? 48 8B C1 44 89 41 ? C3 CC CC CC CC CC CC CC 40 53",
    "inl_6": "48 89 5C 24 ? 48 89 4C 24 ? 57 48 83 EC ? 49 8B D8 48 8B F9 C6 41 ? ? C7 41 ? ? ? ? ? 33 C9 89 4F ? C7 47 ? ? ? ? ? 66 89 4F ? 48 89 4F ? 48 8D 05 ? ? ? ? 48 89 07 48 8D 4F ? E8 ? ? ? ? 48 89 5F ? 48 8B C7 48 8B 5C 24 ? 48 83 C4 ? 5F C3 CC CC CC CC CC CC CC 45 33 C0",
    "inl_7": "48 89 5C 24 ? 55 56 57 41 54 41 55 41 56 41 57 48 8B EC 48 83 EC ? 4C 8B EA 48 8B F1",
    "inl_8": "40 84 F6 75 ? E8",
    "inl_9": "41 39 86 C8 0A 00 00 0F 84",
    "inl_10": "74 ? 83 FA ? 75 ? 48 8B CB",
    "inl_11": "48 8B CB E8 ? ? ? ? EB ? 48 8B CB E8 ? ? ? ? 48 8B 93",
    "inl_12": "48 0F AF 15 ? ? ? ? 4C 8B 01",
    "inl_13": "48 0F AF 0D ? ? ? ? 48 B8 ? ? ? ? ? ? ? ? 48 F7 E9 48 C1 FA ? 48 8B C2 48 C1 E8 ? 48 03 D0 49 01 16",
    "inl_14": "48 0F AF 15 ? ? ? ? 48 F7 EA 48 C1 FA ? 48 8B C2 48 C1 E8 ? 48 03 D0 48 03 FA",
    "inl_15": "0F AF 05 ? ? ? ? 03 05 ? ? ? ? 48 63 C8",
    "inl_16": "03 05 ? ? ? ? 48 63 C8",
    "inl_17": "48 8B 41 ? 80 B8 ? ? ? ? ? 75 ? 48 8B 41",
    "inl_18": "38 05 ? ? ? ? 0F 94 C0 44 0F B6 C8 88 05 ? ? ? ? 45 8B C1 49 83 F0 ? 49 83 C0 ? 48 8D 05 ? ? ? ? 48 8D 15 ? ? ? ? 45 84 C9 48 0F 44 D0 E8 ? ? ? ? 48 8B 0D"
  }
})PATTERNS";
