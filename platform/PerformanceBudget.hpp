#pragma once
// Cross-platform engineering budgets. These are policy values, not guesses
// about a particular machine: hosts may lower them for a constrained device,
// but a project must never silently exceed them while being decoded.
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <thread>

namespace tri::performance {
inline constexpr size_t maxProjectManifestBytes=64ull*1024*1024;
inline constexpr size_t maxProjectAssetBytes=4ull*1024*1024*1024;
inline constexpr size_t maxSingleAssetBytes=256ull*1024*1024;
inline constexpr size_t maxDecodedAudioSamples=16ull*1024*1024;
inline constexpr size_t maxNodeResourceBytes=512ull*1024*1024;
inline constexpr size_t maxResourceEntriesPerNode=1024;
inline constexpr size_t maxProjectResourceEntries=8192;
inline constexpr size_t maxBackgroundWorkers=8;
inline constexpr int defaultAudioQuantum=128;
inline constexpr size_t defaultEventCapacity=4096;

struct ProjectSize {
    size_t manifestBytes=0;
    size_t assetBytes=0;
    size_t nodeCount=0;
    size_t edgeCount=0;
    size_t resourceCount=0;
    bool withinBudget() const noexcept {
        return manifestBytes<=maxProjectManifestBytes &&
            assetBytes<=maxProjectAssetBytes && nodeCount<=4096 && edgeCount<=16384 &&
            resourceCount<=maxProjectResourceEntries;
    }
};

struct MachineProfile {
    unsigned logicalCores=std::thread::hardware_concurrency();
    size_t memoryBytes=0; // Optional: the host may fill this from the OS API.
    int sampleRate=48000;
    int maxAudioFrames=defaultAudioQuantum;
    bool realtime=true;
};

inline size_t recommendedBackgroundWorkers(unsigned logicalCores=std::thread::hardware_concurrency()) noexcept {
    if(logicalCores<=1)return 1;
    return std::min<size_t>(maxBackgroundWorkers,logicalCores-1);
}

inline bool validMachineProfile(const MachineProfile& profile) noexcept {
    return profile.logicalCores>0 && profile.sampleRate>=8000 && profile.sampleRate<=192000 &&
        profile.maxAudioFrames>0 && profile.maxAudioFrames<=8192;
}

// Audio processing is Float32 and bounded by the current block. This estimate
// is intentionally conservative and useful for showing a warning before a
// project is opened, not for allocating the realtime graph itself.
inline size_t estimatedGraphScratchBytes(size_t nodes,size_t edges,int maxFrames=defaultAudioQuantum) noexcept {
    if(nodes>4096||edges>16384||maxFrames<=0)return 0;
    constexpr size_t bytesPerNode=64*1024;
    constexpr size_t bytesPerEdge=128;
    return nodes*bytesPerNode+edges*bytesPerEdge+size_t(maxFrames)*sizeof(float)*2;
}

} // namespace tri::performance
