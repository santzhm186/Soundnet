#include "WasapiOutput.hpp"
#ifdef _WIN32
#include "../PerformanceBudget.hpp"
#include <audioclient.h>
#include <avrt.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace tri::win32 {
namespace {
constexpr UINT32 quantum=performance::defaultAudioQuantum;

std::string diagnostic(HRESULT hr,const char* action) {
    char code[32]{};
    std::snprintf(code,sizeof(code)," (HRESULT 0x%08lX)",static_cast<unsigned long>(hr));
    return std::string(action)+code;
}

float sample(float value) noexcept {
    return std::isfinite(value)?std::clamp(value,-1.f,1.f):0.f;
}
}

bool wasapi::streamFormat(const WAVEFORMATEX& mix,WAVEFORMATEX& stream) noexcept {
    if(!mix.nChannels||mix.nSamplesPerSec<8000||mix.nSamplesPerSec>192000)return false;
    // Always submit interleaved Float32 stereo. AUTOCONVERTPCM lets the system
    // handle mono downmix, surround channel masks, and valid bits in PCM.
    stream={};
    stream.wFormatTag=WAVE_FORMAT_IEEE_FLOAT;
    stream.nChannels=2;
    stream.nSamplesPerSec=mix.nSamplesPerSec;
    stream.wBitsPerSample=32;
    stream.nBlockAlign=2*sizeof(float);
    stream.nAvgBytesPerSec=stream.nSamplesPerSec*stream.nBlockAlign;
    return true;
}

void wasapi::renderPacket(float* interleaved,UINT32 frames,void* context,
                          WasapiOutput::RenderCallback render) noexcept {
    // Only two fixed-size planes are needed, even for a large device packet.
    float left[quantum],right[quantum];
    while(frames) {
        const UINT32 count=std::min(frames,quantum);
        std::fill_n(left,count,0.f);
        std::fill_n(right,count,0.f);
        render(context,left,right,static_cast<int>(count));
        for(UINT32 i=0;i<count;++i) {
            *interleaved++=sample(left[i]);
            *interleaved++=sample(right[i]);
        }
        frames-=count;
    }
}

namespace {
using Microsoft::WRL::ComPtr;
struct Endpoint {
    ComPtr<IAudioClient> client;
    ComPtr<IAudioRenderClient> renderer;
    HANDLE ready=nullptr;
    HANDLE task=nullptr;
    UINT32 capacity=0;
    bool playing=false;

    ~Endpoint() {
        stop();
        renderer.Reset();
        client.Reset();
        if(ready)CloseHandle(ready);
    }

    HRESULT open(double& rate,int& frameLimit,const char*& operation) noexcept {
        ComPtr<IMMDeviceEnumerator> enumerator;
        ComPtr<IMMDevice> device;
        operation="无法创建 Windows 音频设备枚举器";
        HRESULT hr=CoCreateInstance(__uuidof(MMDeviceEnumerator),nullptr,CLSCTX_ALL,
                                    IID_PPV_ARGS(&enumerator));
        if(FAILED(hr))return hr;
        operation="没有可用的 Windows 默认输出设备";
        hr=enumerator->GetDefaultAudioEndpoint(eRender,eConsole,&device);
        if(FAILED(hr))return hr;
        operation="无法打开 Windows 音频客户端";
        hr=device->Activate(__uuidof(IAudioClient),CLSCTX_ALL,nullptr,
                            reinterpret_cast<void**>(client.GetAddressOf()));
        if(FAILED(hr))return hr;
        operation="无法读取 Windows 音频格式";
        WAVEFORMATEX* mix=nullptr;
        hr=client->GetMixFormat(&mix);
        if(FAILED(hr))return hr;
        WAVEFORMATEX stream{};
        const bool supported=mix&&wasapi::streamFormat(*mix,stream);
        CoTaskMemFree(mix);
        if(!supported)return AUDCLNT_E_UNSUPPORTED_FORMAT;

        // A zero shared-mode duration requests the system's default buffer.
        operation="无法初始化 Windows 共享音频流";
        hr=client->Initialize(AUDCLNT_SHAREMODE_SHARED,
            AUDCLNT_STREAMFLAGS_EVENTCALLBACK|AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM,
            0,0,&stream,nullptr);
        if(FAILED(hr))return hr;
        operation="无法读取 Windows 音频缓冲区";
        hr=client->GetBufferSize(&capacity);
        if(FAILED(hr))return hr;
        if(!capacity||capacity>stream.nSamplesPerSec)return E_UNEXPECTED;
        operation="无法获取 Windows 音频写入服务";
        hr=client->GetService(IID_PPV_ARGS(&renderer));
        if(FAILED(hr))return hr;
        operation="无法创建 Windows 音频事件";
        ready=CreateEventW(nullptr,FALSE,FALSE,nullptr);
        if(!ready)return HRESULT_FROM_WIN32(GetLastError());
        operation="无法绑定 Windows 音频事件";
        hr=client->SetEventHandle(ready);
        if(FAILED(hr))return hr;
        rate=stream.nSamplesPerSec;
        frameLimit=static_cast<int>(std::min(capacity,quantum));
        return S_OK;
    }

    HRESULT start() noexcept {
        // Drop stale packets on restart. Prime with silence so a failed Start
        // never advances the graph or invokes a caller's render callback.
        HRESULT hr=client->Reset();
        if(FAILED(hr))return hr;
        ResetEvent(ready);
        BYTE* raw=nullptr;
        hr=renderer->GetBuffer(capacity,&raw);
        if(FAILED(hr))return hr;
        hr=renderer->ReleaseBuffer(capacity,AUDCLNT_BUFFERFLAGS_SILENT);
        if(FAILED(hr))return hr;
        hr=client->Start();
        if(FAILED(hr))return hr;
        playing=true;
        DWORD index=0;
        task=AvSetMmThreadCharacteristicsW(L"Pro Audio",&index);
        return S_OK;
    }

    HRESULT stop() noexcept {
        if(!playing)return S_OK;
        playing=false;
        const HRESULT hr=client->Stop();
        if(task)AvRevertMmThreadCharacteristics(task);
        task=nullptr;
        return hr;
    }

    HRESULT write(void* context,WasapiOutput::RenderCallback callback) noexcept {
        UINT32 padding=0;
        HRESULT hr=client->GetCurrentPadding(&padding);
        if(FAILED(hr))return hr;
        if(padding>capacity)return E_UNEXPECTED;
        const UINT32 frames=capacity-padding;
        if(!frames)return S_OK;
        BYTE* raw=nullptr;
        hr=renderer->GetBuffer(frames,&raw);
        if(FAILED(hr))return hr;
        wasapi::renderPacket(reinterpret_cast<float*>(raw),frames,context,callback);
        return renderer->ReleaseBuffer(frames,0);
    }
};
}

bool WasapiOutput::open(double& sampleRate,int& maxFrames,std::string& why) {
    close();
    why.clear();
    playbackError.store(S_OK);
    requested=CreateEventW(nullptr,FALSE,FALSE,nullptr);
    completed=CreateEventW(nullptr,FALSE,FALSE,nullptr);
    if(!requested||!completed) {
        why="无法创建 Windows 音频控制事件。";close();return false;
    }
    try {
        worker=std::thread([this]{run();});
    } catch(...) {
        why="无法创建 Windows 音频线程。";close();return false;
    }
    if(WaitForSingleObject(completed,INFINITE)!=WAIT_OBJECT_0) {
        why="无法等待 Windows 音频设备。";close();return false;
    }
    if(FAILED(result)) {
        why=diagnostic(result,operation);close();return false;
    }
    sampleRate=rate;
    maxFrames=frameLimit;
    return true;
}

HRESULT WasapiOutput::send(Command next) noexcept {
    command=next;
    if(!SetEvent(requested))return HRESULT_FROM_WIN32(GetLastError());
    if(WaitForSingleObject(completed,INFINITE)!=WAIT_OBJECT_0)
        return HRESULT_FROM_WIN32(GetLastError());
    return result;
}

bool WasapiOutput::start(void* context,RenderCallback render,std::string& why) {
    if(!worker.joinable()||!render) {
        why="Windows 音频设备尚未准备好。";return false;
    }
    if(started) {why="Windows 音频设备已经在播放。";return false;}
    callbackContext=context;
    callback=render;
    playbackError.store(S_OK);
    const HRESULT hr=send(Command::Start);
    if(FAILED(hr)) {
        callback=nullptr;callbackContext=nullptr;
        why=diagnostic(hr,"无法启动 Windows 音频流");return false;
    }
    started=true;
    why.clear();
    return true;
}

bool WasapiOutput::playbackStatus(std::string& why) const {
    const HRESULT hr=playbackError.load();
    if(FAILED(hr)) {why=diagnostic(hr,"Windows 音频流已中断");return false;}
    why.clear();
    return true;
}

void WasapiOutput::stop() noexcept {
    if(!started)return;
    const HRESULT hr=send(Command::Stop);
    if(FAILED(hr))playbackError.store(hr);
    started=false;
    callback=nullptr;
    callbackContext=nullptr;
}

void WasapiOutput::close() noexcept {
    stop();
    if(worker.joinable()) {
        command=Command::Close;
        SetEvent(requested);
        worker.join();
    }
    if(requested){CloseHandle(requested);requested=nullptr;}
    if(completed){CloseHandle(completed);completed=nullptr;}
    rate=48000;
    frameLimit=0;
}

void WasapiOutput::run() noexcept {
    operation="无法初始化 Windows 音频 COM";
    result=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    if(FAILED(result)) {SetEvent(completed);return;}
    {
        Endpoint endpoint;
        result=endpoint.open(rate,frameLimit,operation);
        SetEvent(completed);
        if(SUCCEEDED(result)) {
            // The control event has priority over ready packets. Acknowledging
            // Stop transfers callback ownership back to the control thread.
            const HANDLE events[]={requested,endpoint.ready};
            for(;;) {
                const DWORD wait=WaitForMultipleObjects(endpoint.playing?2:1,events,FALSE,
                                                        endpoint.playing?2000:INFINITE);
                if(wait==WAIT_OBJECT_0) {
                    if(command==Command::Close)break;
                    result=command==Command::Start?endpoint.start():endpoint.stop();
                    SetEvent(completed);
                    continue;
                }
                const HRESULT hr=wait==WAIT_OBJECT_0+1
                    ?endpoint.write(callbackContext,callback)
                    :HRESULT_FROM_WIN32(wait==WAIT_TIMEOUT?ERROR_TIMEOUT:GetLastError());
                if(FAILED(hr)) {
                    playbackError.store(hr);
                    endpoint.stop();
                }
            }
        }
    }
    CoUninitialize();
}
}
#endif
