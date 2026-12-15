#include "../platform/audio/WasapiOutput.hpp"
#include "../platform/PerformanceBudget.hpp"
#include <array>
#include <cassert>
#include <cstdio>
#include <limits>

namespace {
using namespace tri::win32;
constexpr UINT32 quantum=tri::performance::defaultAudioQuantum;

void sharedModeUsesStereoFloat() {
    for(WORD channels:{WORD(1),WORD(2),WORD(6),WORD(8)}) {
        WAVEFORMATEX mix{};
        mix.wFormatTag=WAVE_FORMAT_PCM;
        mix.nChannels=channels;
        mix.nSamplesPerSec=44100;
        mix.wBitsPerSample=24;
        WAVEFORMATEX stream{};
        assert(wasapi::streamFormat(mix,stream));
        assert(stream.wFormatTag==WAVE_FORMAT_IEEE_FLOAT);
        assert(stream.nChannels==2&&stream.wBitsPerSample==32);
        assert(stream.nSamplesPerSec==44100&&stream.nAvgBytesPerSec==44100*8);
        assert(stream.nBlockAlign==8&&stream.cbSize==0);
    }
    WAVEFORMATEX mix{},stream{};
    mix.nSamplesPerSec=48000;
    assert(!wasapi::streamFormat(mix,stream));
    mix.nChannels=2;
    mix.nSamplesPerSec=0;
    assert(!wasapi::streamFormat(mix,stream));
    mix.nSamplesPerSec=192000;
    assert(wasapi::streamFormat(mix,stream));
    mix.nSamplesPerSec=0xffffffffu;
    assert(!wasapi::streamFormat(mix,stream));
}

struct Probe {
    int calls=0,frames=0;
    static void render(void* opaque,float* left,float* right,int count) noexcept {
        auto& probe=*static_cast<Probe*>(opaque);
        assert(count>0&&count<=static_cast<int>(quantum));
        ++probe.calls;
        for(int i=0;i<count;++i) {
            const float value=float(++probe.frames)/1024.f;
            left[i]=value;
            right[i]=-value;
        }
    }
};

void variablePacketSizes() {
    for(UINT32 frames:{0u,1u,quantum-1,quantum,quantum+1,2*quantum+37}) {
        Probe probe;
        std::array<float,2*(2*quantum+37)+2> output{};
        output.fill(2.f);
        wasapi::renderPacket(output.data()+1,frames,&probe,&Probe::render);
        assert(probe.calls==int((frames+quantum-1)/quantum));
        assert(probe.frames==int(frames));
        assert(output[0]==2.f&&output[2*frames+1]==2.f);
        for(UINT32 i=0;i<frames;++i) {
            assert(output[2*i+1]==float(i+1)/1024.f);
            assert(output[2*i+2]==-float(i+1)/1024.f);
        }
    }
}

void invalidSamplesAreSanitized() {
    float output[6]{};
    wasapi::renderPacket(output,3,nullptr,[](void*,float* left,float* right,int) noexcept {
        left[0]=-3.f;
        right[0]=3.f;
        left[1]=std::numeric_limits<float>::quiet_NaN();
        right[1]=std::numeric_limits<float>::infinity();
        left[2]=-.5f;
        right[2]=.25f;
    });
    assert(output[0]==-1.f&&output[1]==1.f);
    assert(output[2]==0.f&&output[3]==0.f);
    assert(output[4]==-.5f&&output[5]==.25f);
}

void unwrittenChannelsStaySilent() {
    std::array<float,2*(quantum+1)> output{};
    int packet=0;
    wasapi::renderPacket(output.data(),quantum+1,&packet,
        [](void* context,float* left,float* right,int) noexcept {
            if(++*static_cast<int*>(context)==1)left[0]=.5f;
            else right[0]=.5f;
        });
    assert(output[0]==.5f&&output[1]==0.f);
    assert(output[2*quantum]==0.f&&output[2*quantum+1]==.5f);
}

void unopenedDevice() {
    WasapiOutput output;
    std::string why;
    Probe probe;
    assert(!output.start(&probe,&Probe::render,why)&&!why.empty());
    output.stop();
    output.close();
    output.close();
    assert(!output.start(nullptr,nullptr,why)&&!why.empty());
    assert(probe.calls==0&&output.maxFrames()==0);
}
}

int main() {
    sharedModeUsesStereoFloat();
    variablePacketSizes();
    invalidSamplesAreSanitized();
    unwrittenChannelsStaySilent();
    unopenedDevice();
    std::puts("PASS: WASAPI client format, bounded stereo packets and unopened-device handling.");
}
