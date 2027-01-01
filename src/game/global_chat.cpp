#include "global_chat.h"
#include "../config.h"
#include "../hooks/dx11_hook.h"
#include <iostream>


class ISteamMatchmaking {
public:
    virtual int GetFavoriteGameCount() = 0;
    virtual bool GetFavoriteGame(int iGame, uint32 *pnAppID, uint32 *pnIP, uint16 *pnConnPort, uint16 *pnQueryPort, uint32 *punFlags, uint32 *pRTime32LastPlayedOnServer) = 0;
    virtual int AddFavoriteGame(uint32 nAppID, uint32 nIP, uint16 nConnPort, uint16 nQueryPort, uint32 unFlags, uint32 rTime32LastPlayedOnServer) = 0;
    virtual bool RemoveFavoriteGame(uint32 nAppID, uint32 nIP, uint16 nConnPort, uint16 nQueryPort, uint32 unFlags) = 0;

    virtual uint64 RequestLobbyList() = 0;
    virtual void AddRequestLobbyListStringFilter(const char *pchKeyToMatch, const char *pchValueToMatch, int eComparisonType) = 0;
    virtual void AddRequestLobbyListNumericalFilter(const char *pchKeyToMatch, int nValueToMatch, int eComparisonType) = 0;
    virtual void AddRequestLobbyListNearValueFilter(const char *pchKeyToMatch, int nValueToBeCloseTo) = 0;
    virtual void AddRequestLobbyListFilterSlotsAvailable(int nSlotsAvailable) = 0;
    virtual void AddRequestLobbyListDistanceFilter(int eLobbyDistanceFilter) = 0;
    virtual void AddRequestLobbyListResultCountFilter(int cMaxResults) = 0;
    virtual void AddRequestLobbyListCompatibleMembersFilter(CSteamID steamIDLobby) = 0;

    virtual CSteamID GetLobbyByIndex(int iLobby) = 0;
    virtual uint64 CreateLobby(int eLobbyType, int cMaxMembers) = 0;
    virtual uint64 JoinLobby(CSteamID steamIDLobby) = 0;
    virtual void LeaveLobby(CSteamID steamIDLobby) = 0;
    virtual bool InviteUserToLobby(CSteamID steamIDLobby, CSteamID steamIDInvitee) = 0;
    virtual int GetNumLobbyMembers(CSteamID steamIDLobby) = 0;
    virtual CSteamID GetLobbyMemberByIndex(CSteamID steamIDLobby, int iMember) = 0;
    virtual const char *GetLobbyData(CSteamID steamIDLobby, const char *pchKey) = 0;
    virtual bool SetLobbyData(CSteamID steamIDLobby, const char *pchKey, const char *pchValue) = 0;
    virtual int GetLobbyDataCount(CSteamID steamIDLobby) = 0;
    virtual bool GetLobbyDataByIndex(CSteamID steamIDLobby, int iLobbyData, char *pchKey, int cchKeyBufferSize, char *pchValue, int cchValueBufferSize) = 0;
    virtual bool DeleteLobbyData(CSteamID steamIDLobby, const char *pchKey) = 0;
    virtual const char *GetLobbyMemberData(CSteamID steamIDLobby, CSteamID steamIDUser, const char *pchKey) = 0;
    virtual void SetLobbyMemberData(CSteamID steamIDLobby, const char *pchKey, const char *pchValue) = 0;
    virtual bool SendLobbyChatMsg(CSteamID steamIDLobby, const void *pvMsgBody, int cubMsgBody) = 0;
    virtual int GetLobbyChatEntry(CSteamID steamIDLobby, int iChatID, CSteamID *pSteamIDUser, void *pvData, int cubData, int *peChatEntryType) = 0;
    virtual bool RequestLobbyData(CSteamID steamIDLobby) = 0;

    virtual void SetLobbyGameServer(CSteamID steamIDLobby, uint32 unGameServerIP, uint16 unGameServerPort, CSteamID steamIDGameServer) = 0;
    virtual bool GetLobbyGameServer(CSteamID steamIDLobby, uint32 *punGameServerIP, uint16 *punGameServerPort, CSteamID *psteamIDGameServer) = 0;
    virtual bool SetLobbyMemberLimit(CSteamID steamIDLobby, int cMaxMembers) = 0;
    virtual int GetLobbyMemberLimit(CSteamID steamIDLobby) = 0;
    virtual bool SetLobbyType(CSteamID steamIDLobby, int eLobbyType) = 0;
    virtual bool SetLobbyJoinable(CSteamID steamIDLobby, bool bLobbyJoinable) = 0;
    virtual CSteamID GetLobbyOwner(CSteamID steamIDLobby) = 0;
    virtual bool SetLobbyOwner(CSteamID steamIDLobby, CSteamID steamIDNewOwner) = 0;
};

namespace GameManager {

bool GlobalChat::m_initialized = false;
bool GlobalChat::m_isConnecting = false;
uint64 GlobalChat::m_lobbyID = 0;
int GlobalChat::m_lastChatId = 0;
DWORD GlobalChat::m_lastPollTick = 0;
uint64 GlobalChat::m_localSteamID = 0;

ISteamMatchmaking* GlobalChat::m_pMatchmaking = nullptr;
void* GlobalChat::m_pSteamUtils = nullptr;
void* GlobalChat::m_pSteamFriends = nullptr;

std::vector<ChatMessage> GlobalChat::m_messages;
std::vector<std::pair<uint64, std::string>> GlobalChat::m_onlineUsers;
std::vector<std::pair<uint64, int>> GlobalChat::m_pendingCalls;
std::unordered_map<uint64, void*> GlobalChat::m_avatars;

typedef void* (*SteamClientFn)();
typedef int (*SteamAPI_GetHSteamUserFn)();
typedef int (*SteamAPI_GetHSteamPipeFn)();
typedef void* (*SteamInternal_FindOrCreateUserInterfaceFn)(int hSteamUser, const char* pszVersion);
typedef const char*(__cdecl *fn_SteamAPI_ISteamFriends_GetFriendPersonaName)(void* pSteamFriends, uint64 steamIDFriend);
typedef int(__cdecl *fn_SteamAPI_ISteamFriends_GetMediumFriendAvatar)(void* pSteamFriends, uint64 steamIDFriend);

static fn_SteamAPI_ISteamFriends_GetFriendPersonaName pFlatGetName = nullptr;
static fn_SteamAPI_ISteamFriends_GetMediumFriendAvatar pGetMediumAvatar = nullptr;

class ISteamUtils {
public:
    virtual uint32 GetSecondsSinceAppActive() = 0;
    virtual uint32 GetSecondsSinceComputerActive() = 0;
    virtual int GetConnectedUniverse() = 0;
    virtual uint32 GetServerRealTime() = 0;
    virtual const char *GetIPCountry() = 0;
    virtual bool GetImageSize(int iImage, uint32 *pnWidth, uint32 *pnHeight) = 0;
    virtual bool GetImageRGBA(int iImage, uint8 *pubDest, int nDestBufferSize) = 0;
    virtual bool GetCSERIPPort(uint32 *unIP, uint16 *usPort) = 0;
    virtual uint8 GetCurrentBatteryPower() = 0;
    virtual uint32 GetAppID() = 0;
    virtual void SetOverlayNotificationPosition(int eNotificationPosition) = 0;
    virtual bool IsAPICallCompleted(uint64 hSteamAPICall, bool *pbFailed) = 0;
    virtual int GetAPICallFailureReason(uint64 hSteamAPICall) = 0;
    virtual bool GetAPICallResult(uint64 hSteamAPICall, void *pCallback, int cubCallback, int iCallbackExpected, bool *pbFailed) = 0;
};

void* GlobalChat::GetSteamFriendsInterface() {
    return m_pSteamFriends;
}

// ---------------------------------------------------------
// SEH SAFE WRAPPERS to prevent MSVC C2712 error
// ---------------------------------------------------------
static const char* GetSteamNameRaw_SEH(uint64 steamID) {
    __try {
        if (!pFlatGetName || !GlobalChat::GetSteamFriendsInterface()) return nullptr;
        return pFlatGetName(GlobalChat::GetSteamFriendsInterface(), steamID);
    } __except(1) { return nullptr; }
}

static int GetLobbyChatEntry_SEH(ISteamMatchmaking* pMM, uint64 lobbyID, int chatID, uint64* pSender, void* pData, int cbData, int* pType) {
    __try {
        return pMM->GetLobbyChatEntry(lobbyID, chatID, (CSteamID*)pSender, pData, cbData, pType);
    } __except(1) { return 0; }
}


// ---------------------------------------------------------

// ImGui varsayilan fontu sadece temel ASCII glifleri cizer. Steam persona
// isimleri UTF-8 (susleme/emoji/Kiril icerebilir) -> cizilemeyenler ekranda
// '?' / bos kare olur. Cizilebilir ASCII disindaki her seyi ayikla.
static std::string SanitizeName(const char* raw) {
    std::string out;
    if (raw) {
        for (const unsigned char* p = (const unsigned char*)raw; *p; ++p) {
            if (*p >= 0x20 && *p < 0x7F) out.push_back((char)*p); // yazdirilabilir ASCII
        }
    }
    // Bas/son bosluklari kirp
    size_t a = out.find_first_not_of(' ');
    size_t b = out.find_last_not_of(' ');
    if (a == std::string::npos) out.clear();
    else out = out.substr(a, b - a + 1);
    return out;
}

std::string GetSteamName(uint64 steamID) {
    const char* name = GetSteamNameRaw_SEH(steamID);
    std::string clean = SanitizeName(name);
    if (!clean.empty()) return clean;
    // Isim tamamen ASCII disiydi -> steamID sonundan okunabilir bir isim uret
    char buf[24];
    sprintf(buf, "Player%04u", (unsigned)(steamID % 10000));
    return std::string(buf);
}

void GlobalChat::Initialize() {
    if (m_initialized) return;
    LOG("GlobalChat::Initialize() starting...");

    HMODULE hSteamApi = GetModuleHandleA("steam_api64.dll");
    if (!hSteamApi) {
        LOG_ERR("steam_api64.dll not found in GlobalChat::Initialize!");
        return;
    }

    SteamAPI_GetHSteamUserFn getHUser = (SteamAPI_GetHSteamUserFn)GetProcAddress(hSteamApi, "SteamAPI_GetHSteamUser");
    SteamInternal_FindOrCreateUserInterfaceFn findUI = (SteamInternal_FindOrCreateUserInterfaceFn)GetProcAddress(hSteamApi, "SteamInternal_FindOrCreateUserInterface");
    
    pFlatGetName = (fn_SteamAPI_ISteamFriends_GetFriendPersonaName)GetProcAddress(hSteamApi, "SteamAPI_ISteamFriends_GetFriendPersonaName");
    pGetMediumAvatar = (fn_SteamAPI_ISteamFriends_GetMediumFriendAvatar)GetProcAddress(hSteamApi, "SteamAPI_ISteamFriends_GetMediumFriendAvatar");

    if (getHUser && findUI) {
        int hUser = getHUser();
        LOG("GlobalChat::Initialize() - hUser ID: " << hUser);
        if (hUser > 0) {
            m_pMatchmaking = (ISteamMatchmaking*)findUI(hUser, "SteamMatchMaking009");
            m_pSteamUtils = findUI(hUser, "SteamUtils009");
            
            const char* frVersions[] = { "SteamFriends017", "SteamFriends016", "SteamFriends015" };
            for (const char* ver : frVersions) {
                m_pSteamFriends = findUI(hUser, ver);
                if (m_pSteamFriends) break;
            }
        }
    }

    if (m_pMatchmaking && m_pSteamUtils && m_pSteamFriends) {
        LOG_OK("GlobalChat::Initialize() completely SUCCESSFUL!");
        m_initialized = true;

        // Get our own Steam ID
        typedef uint64(__cdecl *fn_GetSteamID)(void*);
        fn_GetSteamID pGetID = (fn_GetSteamID)GetProcAddress(hSteamApi, "SteamAPI_ISteamUser_GetSteamID");
        if (pGetID) {
            void* pSteamUser = findUI(getHUser(), "SteamUser021");
            if (!pSteamUser) pSteamUser = findUI(getHUser(), "SteamUser020");
            if (!pSteamUser) pSteamUser = findUI(getHUser(), "SteamUser019");
            if (pSteamUser) {
                m_localSteamID = pGetID(pSteamUser);
                LOG_OK("GlobalChat - Local SteamID: " << m_localSteamID);
            }
        }
    } else {
        LOG_WARN("GlobalChat::Initialize() FAILED to find all interfaces!");
    }
}

static uint64 RequestLobbyList_SEH(ISteamMatchmaking* pMM) {
    __try { return pMM->RequestLobbyList(); } __except(1) { return 0; }
}
static void AddRequestLobbyListStringFilter_SEH(ISteamMatchmaking* pMM, const char* k, const char* v, int c) {
    __try { pMM->AddRequestLobbyListStringFilter(k, v, c); } __except(1) {}
}
static void LeaveLobby_SEH(ISteamMatchmaking* pMM, uint64 l) {
    __try { pMM->LeaveLobby(l); } __except(1) {}
}
static void SendLobbyChatMsg_SEH(ISteamMatchmaking* pMM, uint64 l, const char* text, int len) {
    __try { pMM->SendLobbyChatMsg(l, text, len); } __except(1) {}
}
static bool IsAPICallCompleted_SEH(ISteamUtils* pU, uint64 call, bool* pFail) {
    __try { return pU->IsAPICallCompleted(call, pFail); } __except(1) { *pFail = true; return true; }
}
static bool GetAPICallResult_SEH(ISteamUtils* pU, uint64 call, void* pCb, int cbSize, int expt, bool* pFail) {
    __try { return pU->GetAPICallResult(call, pCb, cbSize, expt, pFail); } __except(1) { *pFail = true; return false; }
}
static int GetNumLobbyMembers_SEH(ISteamMatchmaking* pMM, uint64 l) {
    __try { 
        return pMM->GetNumLobbyMembers(l);
    } __except(1) { 
        LOG_ERR("GetNumLobbyMembers_SEH EXCEPTION OCCURRED FOR LOBBY " << l);
        return -999; 
    }
}

static uint64 GetLobbyMemberByIndex_SEH(ISteamMatchmaking* pMM, uint64 l, int i) {
    __try {
        uint64 result = 0;
        // RCX = this, RDX = hidden return ptr, R8 = lobbyID, R9 = index
        typedef void* (*fn_GetMember)(void*, uint64*, uint64, int);
        void** vtable = *(void***)pMM;
        ((fn_GetMember)vtable[18])(pMM, &result, l, i);
        return result;
    } __except(1) { 
        LOG_ERR("GetLobbyMemberByIndex_SEH EXCEPTION OCCURRED!");
        return 0; 
    }
}

static uint64 GetLobbyByIndex_SEH(ISteamMatchmaking* pMM, int idx) {
    __try { 
        uint64 result = 0;
        // RCX = this, RDX = hidden return ptr, R8 = index
        typedef void* (*fn_GetByIDX)(void*, uint64*, int);
        void** vtable = *(void***)pMM;
        ((fn_GetByIDX)vtable[12])(pMM, &result, idx);
        return result;
    } __except(1) { return 0; }
}

static uint64 JoinLobby_SEH(ISteamMatchmaking* pMM, uint64 l) {
    __try { 
        return pMM->JoinLobby(l);
    } __except(1) { return 0; }
}
static uint64 CreateLobby_SEH(ISteamMatchmaking* pMM, int t, int c) {
    __try { return pMM->CreateLobby(t, c); } __except(1) { return 0; }
}
static void SetLobbyData_SEH(ISteamMatchmaking* pMM, uint64 l, const char* k, const char* v) {
    __try { pMM->SetLobbyData(l, k, v); } __except(1) {}
}

void GlobalChat::Connect() {
    if (!m_initialized) Initialize();
    if (!m_initialized || m_lobbyID != 0 || m_isConnecting) return;

    LOG("GlobalChat::Connect() executing...");
    m_isConnecting = true;
    
    // Join the specific lobby or auto-create it
    AddRequestLobbyListStringFilter_SEH(m_pMatchmaking, "SchweizHook_Global", "1", 0);
    uint64 callId = RequestLobbyList_SEH(m_pMatchmaking);

    if (!callId) {
        LOG_ERR("GlobalChat::Connect() - RequestLobbyList returned 0!");
        m_isConnecting = false;
        return;
    }
    LOG("GlobalChat::Connect() pushed pending call: " << std::hex << callId << std::dec);
    m_pendingCalls.push_back({callId, 510}); // Expected type for RequestLobbyList is 510
}

void GlobalChat::Disconnect() {
    if (m_lobbyID != 0 && m_pMatchmaking) {
        LeaveLobby_SEH(m_pMatchmaking, m_lobbyID);
    }
    m_lobbyID = 0;
    m_isConnecting = false;
    m_messages.clear();
    m_onlineUsers.clear();
}

void GlobalChat::SendMsg(const std::string& text) {
    if (!IsConnected() || !m_pMatchmaking) return;
    SendLobbyChatMsg_SEH(m_pMatchmaking, m_lobbyID, text.c_str(), text.length() + 1);
}

void GlobalChat::PollChatMessages() {
    if (!IsConnected() || !m_pMatchmaking) return;
    
    char buffer[4096];
    uint64 sender = 0; // use uint64 to avoid struct warnings
    int entryType = 0;
    
    // Poll sequentially for all missed chat IDs
    while (true) {
        int bytesRead = GetLobbyChatEntry_SEH(m_pMatchmaking, m_lobbyID, m_lastChatId, &sender, buffer, sizeof(buffer), &entryType);
        
        if (bytesRead > 0) {
            if (entryType == 1) { // 1 = k_EChatEntryTypeChatMsg
                ChatMessage msg;
                msg.senderID = sender;
                msg.senderName = GetSteamName(sender);
                msg.text = std::string(buffer);
                m_messages.push_back(msg);
            }
            m_lastChatId++;
        } else {
            break; // No more messages
        }
    }
}

void GlobalChat::PollOnlineUsers() {
    if (!IsConnected() || !m_pMatchmaking) return;
    
    m_onlineUsers.clear();
    int count = GetNumLobbyMembers_SEH(m_pMatchmaking, m_lobbyID);
    
    for (int i = 0; i < count; i++) {
        uint64 memberID = GetLobbyMemberByIndex_SEH(m_pMatchmaking, m_lobbyID, i);
        if (memberID) {
            m_onlineUsers.push_back({ memberID, GetSteamName(memberID) });
        } else {
            m_onlineUsers.push_back({ 0, "ERR: Member " + std::to_string(i) + " ID is 0" });
        }
    }
}

#pragma pack(push, 8)
struct LobbyMatchList_t {
    enum { k_iCallback = 510 };
    uint32 m_nLobbiesMatching;
};
struct LobbyCreated_t {
    enum { k_iCallback = 513 };
    int m_eResult;
    uint64 m_ulSteamIDLobby;
};
struct LobbyEnter_t {
    enum { k_iCallback = 504 };
    uint64 m_ulSteamIDLobby;
    uint32 m_rgfChatPermissions;
    bool m_bLocked;
    uint32 m_EChatRoomEnterResponse;
};
#pragma pack(pop)

void GlobalChat::Update() {
    if (!m_initialized) return;

    if (IsConnected()) {
        // Poll messages EVERY frame for zero delay
        PollChatMessages();

        // Poll online users every 1000ms (not urgent)
        if (GetTickCount() - m_lastPollTick > 1000) {
            PollOnlineUsers();
            m_lastPollTick = GetTickCount();
        }
        return;
    }

    if (m_isConnecting && m_pSteamUtils && !m_pendingCalls.empty()) {
        ISteamUtils* pUtils = (ISteamUtils*)m_pSteamUtils;
        
        std::vector<std::pair<uint64, int>> newlyPending; // Safe collection to prevent iterator invalidation

        for (auto it = m_pendingCalls.begin(); it != m_pendingCalls.end(); ) {
            uint64 apiCall = it->first;
            int expectedType = it->second;
            bool failed = false;
            
            bool completed = IsAPICallCompleted_SEH(pUtils, apiCall, &failed);

            if (completed) {
                LOG("GlobalChat::Update() - Pending Call Completed: " << std::hex << apiCall << std::dec);
                if (!failed) {
                    LobbyMatchList_t matchCb;
                    LobbyCreated_t createCb;
                    LobbyEnter_t enterCb;
                    bool cbFailed = false;

                    // 1. Did we get search results?
                    if (expectedType == 510 && GetAPICallResult_SEH(pUtils, apiCall, &matchCb, sizeof(matchCb), 510, &cbFailed)) {
                        if (cbFailed) {
                            LOG_ERR("GlobalChat::Update() - RequestLobbyList FAILED ON STEAM BACKEND!");
                            m_isConnecting = false;
                        } else {
                            LOG("GlobalChat::Update() - Search Results Match: " << matchCb.m_nLobbiesMatching);
                            if (matchCb.m_nLobbiesMatching > 0) {
                                uint64 targetLobby = GetLobbyByIndex_SEH(m_pMatchmaking, 0);
                                uint64 joinCall = JoinLobby_SEH(m_pMatchmaking, targetLobby);
                                if (joinCall) newlyPending.push_back({joinCall, 504});
                                else m_isConnecting = false;
                            } else {
                                uint64 createCall = CreateLobby_SEH(m_pMatchmaking, 3, 250);
                                if (createCall) newlyPending.push_back({createCall, 513});
                                else m_isConnecting = false;
                            }
                        }
                    // 2. Did we create a new lobby?
                    } else if (expectedType == 513 && GetAPICallResult_SEH(pUtils, apiCall, &createCb, sizeof(createCb), 513, &cbFailed)) {
                        if (cbFailed) {
                            LOG_ERR("GlobalChat::Update() - Lobby Create FAILED ON STEAM BACKEND!");
                            m_isConnecting = false;
                        } else {
                            LOG("GlobalChat::Update() - Lobby Create Response: " << createCb.m_eResult);
                            if (createCb.m_eResult == 1 && createCb.m_ulSteamIDLobby != 0) {
                                m_lobbyID = createCb.m_ulSteamIDLobby;
                                SetLobbyData_SEH(m_pMatchmaking, m_lobbyID, "SchweizHook_Global", "1");
                                m_lastChatId = 0;
                                SendMsg("Ayni Steam kanalina katildin!");
                                m_isConnecting = false;
                                LOG_OK("GlobalChat::Update() - LOBBY CREATED & JOINED! ID: " << m_lobbyID);
                            } else {
                                m_isConnecting = false;
                            }
                        }
                    // 3. Did we join an existing lobby?
                    } else if (expectedType == 504 && GetAPICallResult_SEH(pUtils, apiCall, &enterCb, sizeof(enterCb), 504, &cbFailed)) {
                        if (cbFailed) {
                            LOG_ERR("GlobalChat::Update() - Lobby Enter FAILED ON STEAM BACKEND!");
                            m_isConnecting = false;
                        } else {
                            LOG("GlobalChat::Update() - Lobby Enter Response: " << enterCb.m_EChatRoomEnterResponse);
                            if (enterCb.m_EChatRoomEnterResponse == 1 && enterCb.m_ulSteamIDLobby != 0) {
                                m_lobbyID = enterCb.m_ulSteamIDLobby;
                                m_lastChatId = 0;
                                m_isConnecting = false;
                                LOG_OK("GlobalChat::Update() - LOBBY JOINED! ID: " << m_lobbyID);
                            } else {
                                m_isConnecting = false;
                            }
                        }
                    } else {
                        LOG_WARN("GlobalChat::Update() - Call completed but NO KNOWN CALLBACK MATCHED! apiCall=" << std::hex << apiCall << std::dec << " expected=" << expectedType);
                    }
                }
                it = m_pendingCalls.erase(it);
            } else {
                ++it;
            }
        }
        
        // Add all new calls to the main list
        for (const auto& call : newlyPending) {
            m_pendingCalls.push_back(call);
        }
    }
}

void* GlobalChat::FetchAvatarTexture(uint64 steamID) {
    if (!pGetMediumAvatar || !m_pSteamFriends || !m_pSteamUtils) return nullptr;
    
    int iImage = pGetMediumAvatar(m_pSteamFriends, steamID);
    if (iImage <= 0) return nullptr;

    ISteamUtils* pUtils = (ISteamUtils*)m_pSteamUtils;
    uint32 width = 0, height = 0;
    
    bool sizeOk = false;
    __try { sizeOk = pUtils->GetImageSize(iImage, &width, &height); } __except(1) { return nullptr; }
    
    if (!sizeOk || width == 0 || height == 0) return nullptr;

    uint8* rgba = new uint8[width * height * 4];
    bool rgbaOk = false;
    __try { rgbaOk = pUtils->GetImageRGBA(iImage, rgba, width * height * 4); } __except(1) { delete[] rgba; return nullptr; }

    if (!rgbaOk) {
        delete[] rgba;
        return nullptr;
    }

    ID3D11Device* pDevice = DX11Hook::GetDevice();
    if (!pDevice) {
        delete[] rgba;
        return nullptr;
    }

    D3D11_TEXTURE2D_DESC desc;
    ZeroMemory(&desc, sizeof(desc));
    desc.Width = width;
    desc.Height = height;
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_DEFAULT;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    desc.CPUAccessFlags = 0;

    D3D11_SUBRESOURCE_DATA subResource;
    subResource.pSysMem = rgba;
    subResource.SysMemPitch = desc.Width * 4;
    subResource.SysMemSlicePitch = 0;

    ID3D11Texture2D *pTexture = nullptr;
    HRESULT hr = pDevice->CreateTexture2D(&desc, &subResource, &pTexture);
    delete[] rgba;

    if (FAILED(hr) || !pTexture) return nullptr;

    ID3D11ShaderResourceView* pSRV = nullptr;
    D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc;
    ZeroMemory(&srvDesc, sizeof(srvDesc));
    srvDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    srvDesc.Texture2D.MipLevels = desc.MipLevels;
    srvDesc.Texture2D.MostDetailedMip = 0;

    pDevice->CreateShaderResourceView(pTexture, &srvDesc, &pSRV);
    pTexture->Release();

    return pSRV;
}

void* GlobalChat::GetAvatarCache(uint64 steamID) {
    if (m_avatars.find(steamID) != m_avatars.end()) {
        return m_avatars[steamID];
    }
    void* result = FetchAvatarTexture(steamID);
    m_avatars[steamID] = result;
    return result;
}

} // namespace GameManager
