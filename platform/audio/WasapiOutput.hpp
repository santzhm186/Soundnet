#pragma once
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mmreg.h>
#include <atomic>
#include <string>
#include <thread>

namespace tri::win32 {

// Call open/start/stop/close serially on the control thread. WASAPI and COM
// stay on a single worker, regardless of the caller's COM apartment. The
// callback owns neither its context nor its scratch planes. They remain valid
// through the last callback, which has completed when stop() returns.
class WasapiOutput final {
public:
    using RenderCallback=void(*)(void*,float*,float*,int) noexcept;

    WasapiOutput()=default;
    ~WasapiOutput() {close();}
    WasapiOutput(const WasapiOutput&)=delete;
    WasapiOutput& operator=(const WasapiOutput&)=delete;

    bool open(double& sampleRate,int& maxFrames,std::string& why);
    bool start(void* context,RenderCallback render,std::string& why);
    void stop() noexcept;
    void close() noexcept;
    double sampleRate() const noexcept {return rate;}
    int maxFrames() const noexcept {return frameLimit;}

    // A device failure ends rendering. The host can read its diagnostic from
    // the control thread, including after stop(), until the next open/start.
    bool playbackStatus(std::string& why) const;

private:
    enum class Command {Start,Stop,Close};
    std::thread worker;
    HANDLE requested=nullptr,completed=nullptr;
    Command command=Command::Close;
    HRESULT result=S_OK;
    const char* operation=nullptr;
    std::atomic<HRESULT> playbackError{S_OK};
    bool started=false;
    RenderCallback callback=nullptr;
    void* callbackContext=nullptr;
    double rate=48000;
    int frameLimit=0;

    void run() noexcept;
    HRESULT send(Command next) noexcept;
};

// The stereo client format and packet writer are also exercised without
// activating a device. Windows performs conversion to the endpoint mix format.
namespace wasapi {
bool streamFormat(const WAVEFORMATEX& mix,WAVEFORMATEX& stream) noexcept;
void renderPacket(float* interleaved,UINT32 frames,void* context,
                  WasapiOutput::RenderCallback render) noexcept;
}
}
#endif
