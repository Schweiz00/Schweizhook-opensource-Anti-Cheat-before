#pragma once

#include <d3d11.h>
#include <string>

// VideoPlayer class to handle Media Foundation video decoding
class VideoPlayer {
public:
    static bool Initialize(ID3D11Device* device, ID3D11DeviceContext* context);
    static void Shutdown();

    // Loads a new video file. If loop is true, the video will restart on end.
    static bool LoadVideo(const std::wstring& filePath, bool loop = true);

    // Loads a video from DLL resource.
    static bool LoadVideoFromResource(int resourceId, bool loop = true);

    
    // Updates the texture with the latest video frame. Call this every frame.
    static void Update();

    // Gets the current video texture to be rendered in ImGui
    static ID3D11ShaderResourceView* GetTextureSRV();
    static void GetVideoSize(UINT32& width, UINT32& height);

    static void SetMuted(bool muted);
    static bool IsMuted();
    
    // Controls
    static void Play();
    static void Pause();

private:
    VideoPlayer() = default;
    ~VideoPlayer() = default;
};
