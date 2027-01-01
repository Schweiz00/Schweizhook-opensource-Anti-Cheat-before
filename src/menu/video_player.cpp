#include "video_player.h"
#include "../config.h"
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <propvarutil.h>
#include <shlwapi.h>
#include <mfmediaengine.h>



#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfreadwrite.lib")
#pragma comment(lib, "mfuuid.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "propsys.lib")

static ID3D11Device* g_pDevice = nullptr;
static ID3D11DeviceContext* g_pDeviceContext = nullptr;

// Visuals (SourceReader - Stable)
static IMFSourceReader* g_pReader = nullptr;
static ID3D11Texture2D* g_pTexture = nullptr;
static ID3D11ShaderResourceView* g_pTextureSRV = nullptr;

// Audio (MediaEngine - High Quality MP4 Audio)
static IMFMediaEngine* g_pAudioEngine = nullptr;

static bool g_bIsInitialized = false;
static bool g_bIsPlaying = false;
static bool g_bLoop = true;
static bool g_bMuted = false;
static std::wstring g_CurrentVideoPath;
static UINT32 g_VideoWidth = 0;
static UINT32 g_VideoHeight = 0;
static DWORD g_LastFrameTick = 0;
static const DWORD FRAME_INTERVAL_MS = 30;

#include <thread>
#include <mutex>
#include <vector>
#include <atomic>

// Background Decoding Thread
static std::thread g_DecodeThread;
static std::mutex g_DecodeMutex;
static std::atomic<bool> g_bThreadRunning(false);
static std::vector<BYTE> g_SharedFrameData;
static std::atomic<bool> g_bNewFrameReady(false);
static UINT32 g_SharedPitch = 0;
static UINT32 g_SharedLen = 0;

static void DecodeThreadProc();

// Notify Class for Looping Audio
class AudioNotify : public IMFMediaEngineNotify {
    long m_cRef;
public:
    AudioNotify() : m_cRef(1) {}
    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) {
        if (__uuidof(IMFMediaEngineNotify) == riid || __uuidof(IUnknown) == riid) {
            *ppv = static_cast<IMFMediaEngineNotify*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() { return InterlockedIncrement(&m_cRef); }
    STDMETHODIMP_(ULONG) Release() {
        long cRef = InterlockedDecrement(&m_cRef);
        if (cRef == 0) delete this;
        return cRef;
    }
    STDMETHODIMP EventNotify(DWORD event, DWORD_PTR param1, DWORD param2) {
        if (event == MF_MEDIA_ENGINE_EVENT_ENDED) {
            LOG("VideoPlayer: Audio ended, looping...");
            if (g_pAudioEngine) {
                g_pAudioEngine->SetCurrentTime(0.0);
                g_pAudioEngine->Play();
            }
        } else if (event == MF_MEDIA_ENGINE_EVENT_ERROR) {
            LOG_ERR("VideoPlayer: Audio Engine Error! Code: " << param1);
        } else if (event == MF_MEDIA_ENGINE_EVENT_PLAYING) {
            LOG("VideoPlayer: Audio is now PLAYING.");
        }
        return S_OK;
    }
};

static void SafeReleaseTexture() {
    if (g_pTextureSRV) { g_pTextureSRV->Release(); g_pTextureSRV = nullptr; }
    if (g_pTexture) { g_pTexture->Release(); g_pTexture = nullptr; }
}

bool VideoPlayer::Initialize(ID3D11Device* device, ID3D11DeviceContext* context) {
    if (g_bIsInitialized) return true;

    g_pDevice = device;
    g_pDeviceContext = context;

    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    MFStartup(MF_VERSION);

    // Create Headless Media Engine for Audio Only (No DX11/Video output set to avoid crashes)
    IMFMediaEngineClassFactory* pFactory = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_MFMediaEngineClassFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&pFactory));
    if (SUCCEEDED(hr)) {
        IMFAttributes* pAttr = nullptr;
        MFCreateAttributes(&pAttr, 2);
        pAttr->SetUnknown(MF_MEDIA_ENGINE_CALLBACK, new AudioNotify());
        
        hr = pFactory->CreateInstance(0, pAttr, &g_pAudioEngine);
        pAttr->Release();
        pFactory->Release();
    }

    if (FAILED(hr)) {
        LOG_ERR("VideoPlayer: Audio Engine (MediaEngine) baslatilamadi. HRESULT: " << std::hex << hr);
        // We can still play video without sound
    } else {
        LOG_OK("VideoPlayer: Audio Engine hazir.");
    }

    g_bIsInitialized = true;
    return true;
}

void VideoPlayer::Shutdown() {
    g_bThreadRunning = false;
    if (g_DecodeThread.joinable()) {
        g_DecodeThread.join();
    }
    
    if (g_pReader) { g_pReader->Release(); g_pReader = nullptr; }
    if (g_pAudioEngine) { g_pAudioEngine->Shutdown(); g_pAudioEngine->Release(); g_pAudioEngine = nullptr; }
    SafeReleaseTexture();
    MFShutdown();
    g_bIsInitialized = false;
}

bool VideoPlayer::LoadVideo(const std::wstring& filePath, bool loop) {
    if (!g_bIsInitialized) return false;

    // Stop old thread
    g_bThreadRunning = false;
    if (g_DecodeThread.joinable()) g_DecodeThread.join();

    // Reset Video
    if (g_pReader) { g_pReader->Release(); g_pReader = nullptr; }
    SafeReleaseTexture();

    g_CurrentVideoPath = filePath;
    g_bLoop = loop;
    g_LastFrameTick = GetTickCount();

    // 1. Video Frame Loading (SourceReader)
    IMFAttributes* attributes = nullptr;
    MFCreateAttributes(&attributes, 1);
    attributes->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
    
    HRESULT hr = MFCreateSourceReaderFromURL(filePath.c_str(), attributes, &g_pReader);
    attributes->Release();

    if (FAILED(hr) || !g_pReader) {
        LOG_ERR("VideoPlayer: SourceReader olusturulamadi. HRESULT: " << std::hex << hr);
        return false;
    }

    IMFMediaType* mediaType = nullptr;
    MFCreateMediaType(&mediaType);
    mediaType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    mediaType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
    g_pReader->SetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, NULL, mediaType);
    mediaType->Release();

    IMFMediaType* currentType = nullptr;
    if (SUCCEEDED(g_pReader->GetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, &currentType))) {
        MFGetAttributeSize(currentType, MF_MT_FRAME_SIZE, &g_VideoWidth, &g_VideoHeight);
        currentType->Release();
    }

    // 2. Audio Loading (MediaEngine)
    if (g_pAudioEngine) {
        BSTR bstrURL = SysAllocString(filePath.c_str());
        LOG("VideoPlayer: Audio source ayarlanıyor: " << filePath.c_str());
        hr = g_pAudioEngine->SetSource(bstrURL);
        SysFreeString(bstrURL);
        
        if (FAILED(hr)) {
            LOG_ERR("VideoPlayer: SetSource basarisiz. HRESULT: " << std::hex << hr);
        } else {
            g_pAudioEngine->SetLoop(loop ? TRUE : FALSE);
            g_pAudioEngine->SetVolume(g_bMuted ? 0.0 : 0.1); // Reset volume to 0.2
            g_pAudioEngine->Play();
            LOG("VideoPlayer: Audio Play() cagrildi.");
        }
    }

    g_bIsPlaying = true;
    
    // Start background decoding thread
    g_bThreadRunning = true;
    g_DecodeThread = std::thread(DecodeThreadProc);

    LOG_OK("Video Player: Dosyadan (" << g_VideoWidth << "x" << g_VideoHeight << ") ve Audio yuklendi.");
    return true;
}

bool VideoPlayer::LoadVideoFromResource(int resourceId, bool loop) {
    if (!g_bIsInitialized) return false;

    HRSRC res = FindResourceA(g_hModule, MAKEINTRESOURCEA(resourceId), (LPCSTR)RT_RCDATA);
    if (!res) return false;

    HGLOBAL resData = LoadResource(g_hModule, res);
    if (!resData) return false;

    void* ptr = LockResource(resData);
    DWORD size = SizeofResource(g_hModule, res);

    if (!ptr || size == 0) return false;

    // Create IMFByteStream from memory
    IStream* pStream = SHCreateMemStream((const BYTE*)ptr, size);
    if (!pStream) return false;

    IMFByteStream* pByteStream = nullptr;
    HRESULT hr = MFCreateMFByteStreamOnStream(pStream, &pByteStream);
    pStream->Release();

    if (FAILED(hr)) return false;

    // Stop old thread
    g_bThreadRunning = false;
    if (g_DecodeThread.joinable()) g_DecodeThread.join();

    // Reset Video
    if (g_pReader) { g_pReader->Release(); g_pReader = nullptr; }
    SafeReleaseTexture();

    g_bLoop = loop;
    g_LastFrameTick = GetTickCount();

    // 1. Video Frame Loading (SourceReader)
    IMFAttributes* attributes = nullptr;
    MFCreateAttributes(&attributes, 1);
    attributes->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
    
    hr = MFCreateSourceReaderFromByteStream(pByteStream, attributes, &g_pReader);
    attributes->Release();

    if (FAILED(hr) || !g_pReader) {
        LOG_ERR("VideoPlayer: SourceReader (Resource) olusturulamadi. HRESULT: " << std::hex << hr);
        pByteStream->Release();
        return false;
    }

    IMFMediaType* mediaType = nullptr;
    MFCreateMediaType(&mediaType);
    mediaType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    mediaType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
    g_pReader->SetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, NULL, mediaType);
    mediaType->Release();

    IMFMediaType* currentType = nullptr;
    if (SUCCEEDED(g_pReader->GetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, &currentType))) {
        MFGetAttributeSize(currentType, MF_MT_FRAME_SIZE, &g_VideoWidth, &g_VideoHeight);
        currentType->Release();
    }

    // 2. Audio Loading (MediaEngine)
    if (g_pAudioEngine) {
        // MediaEngine needs its own byte stream. 
        IStream* pStreamAudio = SHCreateMemStream((const BYTE*)ptr, size);
        IMFByteStream* pByteStreamAudio = nullptr;
        if (SUCCEEDED(MFCreateMFByteStreamOnStream(pStreamAudio, &pByteStreamAudio))) {
            IMFMediaEngineEx* pEngineEx = nullptr;
            if (SUCCEEDED(g_pAudioEngine->QueryInterface(IID_PPV_ARGS(&pEngineEx)))) {
                // Use a .mp4 hint so Media Engine knows how to decode the stream
                BSTR bstrHint = SysAllocString(L"video.mp4");
                hr = pEngineEx->SetSourceFromByteStream(pByteStreamAudio, bstrHint);
                SysFreeString(bstrHint);
                pEngineEx->Release();
            } else {
                hr = E_NOINTERFACE;
            }
            pByteStreamAudio->Release();
        } else {
            hr = E_FAIL;
        }
        pStreamAudio->Release();
        
        if (FAILED(hr)) {
            LOG_ERR("VideoPlayer: SetSourceFromByteStream basarisiz. HRESULT: " << std::hex << hr);
        } else {
            g_pAudioEngine->SetLoop(loop ? TRUE : FALSE);
            g_pAudioEngine->SetVolume(g_bMuted ? 0.0 : 0.1);
            g_pAudioEngine->Play();
        }
    }




    pByteStream->Release();
    g_bIsPlaying = true;
    
    // Start background decoding thread
    g_bThreadRunning = true;
    g_DecodeThread = std::thread(DecodeThreadProc);

    LOG_OK("Video Player: Resource ID " << resourceId << " (" << g_VideoWidth << "x" << g_VideoHeight << ") yuklendi.");
    return true;
}


static void DecodeThreadProc() {
    DWORD lastTick = GetTickCount();
    while (g_bThreadRunning) {
        if (!g_bIsPlaying || !g_pReader) {
            Sleep(10);
            continue;
        }

        DWORD now = GetTickCount();
        if ((now - lastTick) < FRAME_INTERVAL_MS) {
            Sleep(1);
            continue;
        }
        lastTick = now;

        IMFSample* sample = nullptr;
        DWORD streamIndex = 0, flags = 0;
        LONGLONG timestamp = 0;

        HRESULT hr = g_pReader->ReadSample(MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, &streamIndex, &flags, &timestamp, &sample);
        if (FAILED(hr)) continue;

        if (flags & MF_SOURCE_READERF_ENDOFSTREAM) {
            if (g_bLoop) {
                PROPVARIANT var; PropVariantInit(&var);
                var.vt = VT_I8; var.hVal.QuadPart = 0;
                g_pReader->SetCurrentPosition(GUID_NULL, var);
                PropVariantClear(&var);
            } else {
                g_bIsPlaying = false;
            }
        }

        if (sample) {
            IMFMediaBuffer* buffer = nullptr;
            if (SUCCEEDED(sample->ConvertToContiguousBuffer(&buffer))) {
                BYTE* data = nullptr; DWORD len = 0;
                buffer->Lock(&data, nullptr, &len);

                if (data && g_VideoWidth > 0 && g_VideoHeight > 0) {
                    std::lock_guard<std::mutex> lock(g_DecodeMutex);
                    g_SharedFrameData.assign(data, data + len);
                    g_SharedLen = len;
                    g_SharedPitch = (len >= (g_VideoWidth * 4 * g_VideoHeight)) ? (len / g_VideoHeight) : (g_VideoWidth * 4);
                    g_bNewFrameReady = true;
                }
                buffer->Unlock(); buffer->Release();
            }
            sample->Release();
        }
    }
}

void VideoPlayer::Update() {
    if (!g_bIsPlaying || !g_pDevice || !g_pDeviceContext) return;

    if (!g_bNewFrameReady) return;

    std::lock_guard<std::mutex> lock(g_DecodeMutex);
    if (!g_bNewFrameReady || g_SharedFrameData.empty() || g_VideoWidth == 0 || g_VideoHeight == 0) return;

    if (!g_pTexture) {
        D3D11_TEXTURE2D_DESC desc = {};
        desc.Width = g_VideoWidth; desc.Height = g_VideoHeight;
        desc.MipLevels = 1; desc.ArraySize = 1;
        desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.SampleDesc.Count = 1; desc.Usage = D3D11_USAGE_DYNAMIC;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE; desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        if (SUCCEEDED(g_pDevice->CreateTexture2D(&desc, nullptr, &g_pTexture))) {
            g_pDevice->CreateShaderResourceView(g_pTexture, nullptr, &g_pTextureSRV);
        }
    }

    D3D11_MAPPED_SUBRESOURCE mapped;
    if (g_pTexture && SUCCEEDED(g_pDeviceContext->Map(g_pTexture, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
        for (UINT y = 0; y < g_VideoHeight; ++y) {
            DWORD*       dst = (DWORD*)((BYTE*)mapped.pData + y * mapped.RowPitch);
            const DWORD* src = (const DWORD*)(g_SharedFrameData.data() + y * g_SharedPitch);
            for (UINT x = 0; x < g_VideoWidth; ++x)
                dst[x] = src[x] | 0xFF000000u;  // alpha=255, single pass
        }
        g_pDeviceContext->Unmap(g_pTexture, 0);
    }
    
    g_bNewFrameReady = false;
}

ID3D11ShaderResourceView* VideoPlayer::GetTextureSRV() { return g_pTextureSRV; }

void VideoPlayer::GetVideoSize(UINT32& width, UINT32& height) {
    width = g_VideoWidth;
    height = g_VideoHeight;
}

void VideoPlayer::SetMuted(bool muted) {
    g_bMuted = muted;
    if (g_pAudioEngine) {
        g_pAudioEngine->SetVolume(muted ? 0.0 : 0.1);
    }
}

bool VideoPlayer::IsMuted() { return g_bMuted; }

void VideoPlayer::Play() { 
    g_bIsPlaying = true; 
    if (g_pAudioEngine) g_pAudioEngine->Play(); 
}

void VideoPlayer::Pause() { 
    g_bIsPlaying = false; 
    if (g_pAudioEngine) g_pAudioEngine->Pause(); 
}
