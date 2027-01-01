#pragma once
#include <windows.h>
#include <string>
#include <vector>
#include <unordered_map>
#include <utility>

typedef unsigned long long uint64;
typedef unsigned int uint32;
typedef unsigned short uint16;
typedef unsigned char uint8;
typedef uint64 CSteamID;

class ISteamMatchmaking;

namespace GameManager {

struct ChatMessage {
    uint64 senderID;
    std::string senderName;
    std::string text;
};

class GlobalChat {
public:
    static void Initialize();
    static void Update();

    static void Connect();
    static void Disconnect();
    static void SendMsg(const std::string& text);

    static bool IsConnected() { return m_lobbyID != 0; }
    static bool IsConnecting() { return m_isConnecting; }
    static const std::vector<ChatMessage>& GetMessages() { return m_messages; }
    static const std::vector<std::pair<uint64, std::string>>& GetOnlineUsers() { return m_onlineUsers; }
    static void* GetSteamFriendsInterface();
    static void* GetAvatarCache(uint64 steamID);
    static uint64 GetLocalSteamID() { return m_localSteamID; }

private:
    static bool m_initialized;
    static bool m_isConnecting;
    static uint64 m_lobbyID;
    static int m_lastChatId;
    static DWORD m_lastPollTick;
    static uint64 m_localSteamID;

    static ISteamMatchmaking* m_pMatchmaking;
    static void* m_pSteamUtils;
    static void* m_pSteamFriends;

    static std::vector<ChatMessage> m_messages;
    static std::vector<std::pair<uint64, std::string>> m_onlineUsers;
    static std::vector<std::pair<uint64, int>> m_pendingCalls;
    
    // Hashmap that will hold our cached ID3D11ShaderResourceView* textures
    static std::unordered_map<uint64, void*> m_avatars;
    static void* FetchAvatarTexture(uint64 steamID);

    static void PollChatMessages();
    static void PollOnlineUsers();
};

} // namespace GameManager
