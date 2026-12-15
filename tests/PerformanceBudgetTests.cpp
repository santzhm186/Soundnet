#include "../platform/PerformanceBudget.hpp"
#include <cassert>
#include <cstdio>

int main() {
    using namespace tri::performance;
    ProjectSize size;
    size.manifestBytes=maxProjectManifestBytes;
    size.assetBytes=maxProjectAssetBytes;
    size.nodeCount=4096;size.edgeCount=16384;size.resourceCount=maxProjectResourceEntries;
    assert(size.withinBudget());
    ++size.manifestBytes;assert(!size.withinBudget());
    assert(recommendedBackgroundWorkers(1)==1);
    assert(recommendedBackgroundWorkers(32)==maxBackgroundWorkers);
    MachineProfile profile;assert(validMachineProfile(profile));
    profile.maxAudioFrames=0;assert(!validMachineProfile(profile));
    assert(estimatedGraphScratchBytes(2,1)>0);
    assert(estimatedGraphScratchBytes(4097,1)==0);
    puts("PASS: project size, worker, audio block and scratch budgets");
}
