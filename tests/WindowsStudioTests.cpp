#include "../platform/windows/WindowsStudio.hpp"
#include "../platform/NodeSpec.hpp"
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <limits>
#include <string>
#include <vector>

namespace {
using tri::GraphNode;
using tri::InstanceID;
using tri::win32::WindowsStudio;

const GraphNode* nodeByKey(const tri::GraphSpec& graph,const char* key) {
    for(const auto& node:graph.nodes) if(node.key==key) return &node;
    return nullptr;
}

bool sameDocumentShape(const tri::GraphSpec& a,const tri::GraphSpec& b) {
    if(a.projectId!=b.projectId||a.environmentRequired!=b.environmentRequired||
       a.nodes.size()!=b.nodes.size()||a.edges.size()!=b.edges.size()) return false;
    for(size_t i=0;i<a.nodes.size();++i) {
        const auto& x=a.nodes[i];
        const auto& y=b.nodes[i];
        if(x.id!=y.id||x.type!=y.type||x.key!=y.key||x.parameters!=y.parameters||
           x.texts!=y.texts||x.x!=y.x||x.y!=y.y) return false;
    }
    for(size_t i=0;i<a.edges.size();++i) {
        const auto& x=a.edges[i];
        const auto& y=b.edges[i];
        if(x.source!=y.source||x.target!=y.target||x.portId!=y.portId||
           x.sourcePortId!=y.sourcePortId) return false;
    }
    return true;
}

void newGraphHasEnvironmentNodes() {
    WindowsStudio studio;
    assert(studio.graph().environmentRequired);
    const auto* timecode=nodeByKey(studio.graph(),"soundnet.timecode");
    const auto* settings=nodeByKey(studio.graph(),"soundnet.project-settings");
    assert(timecode&&settings);
    assert(timecode->type==tri::nodeTypeForKey("soundnet.timecode"));
    assert(settings->type==tri::nodeTypeForKey("soundnet.project-settings"));
    assert(!studio.dirty());
    assert(studio.path().empty());
    assert(!studio.removeNode(timecode->id));
    assert(!studio.addNode("soundnet.project-settings"));
    assert(!studio.dirty()&&!studio.canUndo());
}

void invalidEditPreservesDocument() {
    WindowsStudio studio;
    const tri::GraphSpec before=studio.graph();
    tri::GraphSpec invalid=before;
    assert(!invalid.nodes.empty());
    invalid.nodes.front().id=invalid.nodes.back().id;
    std::string why;
    assert(!studio.applyGraph(invalid,why));
    assert(!why.empty());
    assert(sameDocumentShape(studio.graph(),before));
    assert(!studio.diagnostic().empty());
}

void editNodesEdgesAndParameters() {
    WindowsStudio studio;
    std::string why;
    InstanceID noise=0,output=0;
    assert(studio.addNode("soundnet.noise",noise,64.f,32.f,why));
    assert(noise!=0&&studio.selected()==noise&&studio.dirty());
    assert(studio.addNode("soundnet.audio-output",output,320.f,32.f,why));
    assert(output!=0&&output!=noise);

    const int level=tri::nodeParamIdForKey(tri::nodeTypeForKey("soundnet.noise"),"noise.level");
    assert(level>=0);
    assert(!studio.setParameter(noise,level,std::numeric_limits<float>::quiet_NaN(),why));
    assert(!studio.setParameter(noise,"noise.type",0.5f,why));
    assert(studio.setParameter(noise,level,.15f,why));
    assert(studio.graph().nodes.back().id==output || studio.graph().nodes.front().id==output);
    assert(studio.setParameter(noise,"noise.level",.20f,why));

    assert(studio.connect(noise,"audio",output,"audio",why));
    assert(studio.graph().edges.size()==1);
    assert(studio.disconnect(output,"audio",why));
    assert(studio.graph().edges.empty());
    assert(studio.undo(why)&&studio.graph().edges.size()==1);
    assert(studio.redo(why)&&studio.graph().edges.empty());
    assert(studio.connect(noise,output,"audio","audio",why));
    assert(studio.graph().edges.size()==1);
    assert(studio.disconnect(noise,"audio",output,"audio",why));
    assert(studio.graph().edges.empty());

    assert(studio.removeNode(noise,why));
    assert(studio.selected()==output);
    assert(!studio.removeNode(noise,why));
}

void documentHistoryAndSavePoints() {
    namespace fs=std::filesystem;
    WindowsStudio studio;
    std::string why;
    const auto settings=nodeByKey(studio.graph(),"soundnet.project-settings")->id;
    assert(!studio.undo(why)&&!studio.redo(why));
    const auto id=studio.addNode("soundnet.noise",16.f,32.f);
    assert(id&&studio.canUndo()&&!studio.canRedo());
    assert(studio.undo(why)&&!studio.dirty()&&!studio.selected());
    assert(studio.redo(why)&&studio.dirty()&&studio.selected()==id);
    const auto root=fs::temp_directory_path()/fs::u8path("Soundnet 工程 "+std::to_string(
        std::chrono::steady_clock::now().time_since_epoch().count()));
    const auto path=root/fs::u8path("工程.json");
    assert(fs::create_directory(root));
    assert(studio.saveProject(path,why)&&!studio.dirty()&&studio.path()==path);
    assert(!studio.setText(settings,"project.folder","D:/wrong-folder",why));
    assert(studio.moveNode(id,16,32,why)&&!studio.dirty());
    assert(!studio.moveNode(id,std::numeric_limits<float>::infinity(),0,why));
    assert(studio.moveNode(id,42,18,why)&&studio.dirty());
    const auto edited=studio.graph();
    assert(!studio.openProject(root/"missing.json",why));
    assert(!studio.saveProject(root,why));
    assert(sameDocumentShape(studio.graph(),edited)&&studio.dirty()&&studio.path()==path);
    assert(studio.undo(why)&&!studio.dirty()&&studio.canRedo());
    assert(studio.undo(why)&&studio.dirty());
    assert(studio.redo(why)&&!studio.dirty());
    assert(studio.setParameter(id,"noise.type",1.f,why)&&!studio.canRedo());
    assert(studio.saveProject(why)&&!studio.dirty());
    assert(studio.undo(why)&&studio.dirty());
    assert(studio.moveNode(id,4,5,why)&&studio.dirty()&&!studio.canRedo());
    assert(studio.openProject(path,why)&&!studio.dirty()&&!studio.canUndo()&&!studio.canRedo());
    const auto* noise=nodeByKey(studio.graph(),"soundnet.noise");
    assert(noise&&noise->x==16&&noise->y==32);
    assert(tri::graphParamValue(*noise,tri::nodeParamIdForKey(noise->type,"noise.type"))==1);
    assert(studio.newProject(why)&&studio.path().empty()&&!studio.dirty());
    assert(fs::remove(path));
    assert(fs::remove(root));
}

void textValidationAndBoundedHistory() {
    WindowsStudio studio;
    const auto id=studio.addNode("soundnet.ace-step");
    assert(id);
    std::string why;
    assert(studio.setText(id,"ace.prompt","中文提示",why));
    assert(!studio.setText(id,"ace.prompt",std::string(4097,'a'),why));
    assert(!studio.setText(id,"ace.prompt",std::string("\xff"),why));
    assert(nodeByKey(studio.graph(),"soundnet.ace-step")->texts.at("ace.prompt")=="中文提示");
    for(int i=1;i<=40;++i)assert(studio.moveNode(id,float(i),10,why));
    int count=0;
    while(studio.canUndo()) {assert(studio.undo(why));++count;}
    assert(count>0&&count<40&&studio.dirty());
    while(studio.canRedo()) assert(studio.redo(why));
    assert(nodeByKey(studio.graph(),"soundnet.ace-step")->x==40);
}

void playbackAndRenderAreSafeWithoutDevice() {
    WindowsStudio studio;
    assert(!studio.playing());
    studio.stop();
    studio.panic();
    assert(!studio.playing());

    std::vector<float> left(32,1.f),right(32,1.f);
    WindowsStudio::renderCallback(&studio,left.data(),right.data(),int(left.size()));
    for(size_t i=0;i<left.size();++i) assert(std::isfinite(left[i])&&std::isfinite(right[i]));
    WindowsStudio::renderCallback(&studio,nullptr,nullptr,int(left.size()));
    studio.render(nullptr,nullptr,int(left.size()));

    std::string why;
    // Automated checks must never open the user's audio device.
    assert(studio.pollPlayback(why)&&why.empty());
    assert(studio.selfTest(why));
#if !defined(SOUNDNET_HAS_WASAPI)
    assert(!studio.start(why)&&!why.empty());
#endif
    studio.panic();
    assert(!studio.playing());
}

} // namespace

int main() {
    newGraphHasEnvironmentNodes();
    invalidEditPreservesDocument();
    editNodesEdgesAndParameters();
    documentHistoryAndSavePoints();
    textValidationAndBoundedHistory();
    playbackAndRenderAreSafeWithoutDevice();
    std::puts("PASS: Windows studio document creation, validation-preserving edits, descriptor-based graph editing, playback state, and null-input rendering.");
}
