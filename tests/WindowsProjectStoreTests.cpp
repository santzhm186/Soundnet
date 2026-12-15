#include "../platform/windows/ProjectStore.hpp"
#include <cassert>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

int main() {
    namespace fs=std::filesystem;
    using tri::GraphSpec;
    using tri::projectpath::utf8Path;
    using tri::win32::ProjectStore;
    std::string why;

    GraphSpec v4;
    const auto example=std::filesystem::path("examples")/"three-voice-arrangement.v4.json";
    assert(ProjectStore::load(example,v4,why));
    assert(v4.projectId=="three-voice-arrangement");
    assert(!v4.documentExtras.empty()); // "groups" in this v4 sample
    assert(v4.environmentRequired);
    assert(v4.nodes.size()==9);
    assert(v4.edges.size()==8);
    assert(v4.nodes[0].key=="soundnet.progression");
    assert(v4.nodes[0].parameters.size()==12);
    assert(v4.edges[0].portId=="notes");
    size_t timecode=0,settings=0;
    for(const auto& node:v4.nodes) {
        const auto* spec=tri::nodeSpecForKey(node.key.c_str());
        if(spec&&spec->environmentRole==tri::EnvironmentRole::Timecode)++timecode;
        if(spec&&spec->environmentRole==tri::EnvironmentRole::ProjectSettings)++settings;
    }
    assert(timecode==1&&settings==1);

    std::string encoded;
    assert(ProjectStore::encode(v4,encoded,why));
    assert(encoded.find("\"version\":6")!=std::string::npos);
    GraphSpec roundTrip;
    assert(ProjectStore::decode(encoded,roundTrip,why));
    assert(roundTrip.projectId==v4.projectId);
    assert(roundTrip.documentExtras==v4.documentExtras);
    assert(roundTrip.nodes.size()==v4.nodes.size());
    assert(roundTrip.edges.size()==v4.edges.size());
    assert(roundTrip.nodes[0].key==v4.nodes[0].key);
    assert(roundTrip.nodes[0].parameters==v4.nodes[0].parameters);
    assert(roundTrip.edges[0].sourcePortId=="notes");

    GraphSpec fresh=ProjectStore::newGraph();
    assert(fresh.environmentRequired);
    assert(fresh.projectId.size()>0);
    assert(fresh.nodes.size()==2);
    assert(fresh.nodes[0].key=="soundnet.timecode");
    assert(fresh.nodes[1].key=="soundnet.project-settings");

    const std::string unknown=R"({
      "version":4,"projectId":"placeholder","settings":{"environmentRequired":false,"zoom":0.75},
      "nodes":[{"id":41,"x":12.5,"y":-8,"nodeKey":"future.vendor-node","name":"钢琴 \ud83c\udfb9",
                 "nodeVersion":9,"stateVersion":7,"parameters":{"future.detune":1.25},"texts":{"prompt":"保留"}},
               {"id":42,"x":112,"y":-8,"nodeKey":"soundnet.audio-output","name":"监听"}],
      "edges":[{"source":41,"sourcePort":"new.audio","target":42,"port":"audio","color":"green"}]
    })";
    GraphSpec placeholder;
    assert(ProjectStore::decode(unknown,placeholder,why));
    assert(placeholder.nodes.size()==2&&placeholder.nodes[0].unavailable);
    assert(placeholder.nodes[0].key=="future.vendor-node");
    assert(placeholder.nodes[0].id==41&&placeholder.nodes[0].x==12.5f);
    assert(placeholder.nodes[0].nodeVersion==9&&placeholder.nodes[0].stateVersion==7);
    assert(!placeholder.nodes[0].unavailableReason.empty());

    placeholder.nodes[0].x=21.5f;
    const auto saved=ProjectStore::encode(placeholder,&why);
    assert(saved.find("\"future.detune\":1.25")!=std::string::npos);
    assert(saved.find("\"name\":\"钢琴 🎹\"")!=std::string::npos);
    assert(saved.find("\"name\":\"监听\"")!=std::string::npos);
    assert(saved.find("\"color\":\"green\"")!=std::string::npos);
    assert(saved.find("\"zoom\":0.75")!=std::string::npos);
    GraphSpec reopened;
    assert(ProjectStore::decode("\xef\xbb\xbf"+saved,reopened,why));
    assert(reopened.nodes[0].x==21.5f&&reopened.nodes[0].unavailable);
    assert(reopened.nodes[0].texts.at("prompt")=="保留");
    assert(reopened.edges[0].sourcePortId=="new.audio");

    GraphSpec unchanged=roundTrip;
    for(const auto* key:{"asset","assetRef","textRefs","resources","resourceRefs",
                          "resourceCollections","textResourceTypes"}) {
        std::string withAsset=saved;
        withAsset.insert(withAsset.find("\"id\":41"),std::string("\"")+key+"\":{},");
        assert(!ProjectStore::decode(withAsset,unchanged,why));
        assert(why.find(key)!=std::string::npos);
        assert(unchanged.projectId==roundTrip.projectId);
    }
    assert(!ProjectStore::load(fs::path("examples")/"sampler-pluck.json",unchanged,why));
    assert(why.find("asset")!=std::string::npos);
    assert(!ProjectStore::decode(R"({"version":4,"nodes":[{"id":1,"x":0,"y":0,
        "nodeKey":"soundnet.midi-clip","nodeVersion":2,"texts":{"clip.score":"CDEF"}}],"edges":[]})",unchanged,why));
    assert(why.find("clip.score")!=std::string::npos);
    assert(!ProjectStore::decode(R"({"version":6,"nodes":[],"nodes":[],"edges":[]})",unchanged,why));
    const auto badSurrogate=R"({"version":6,"projectId":"\ud800","nodes":[],"edges":[]})";
    const auto embeddedNull=R"({"version":6,"projectId":"\u0000","nodes":[],"edges":[]})";
    assert(!ProjectStore::decode(badSurrogate,unchanged,why));
    assert(!ProjectStore::decode(embeddedNull,unchanged,why));
    assert(!ProjectStore::decode(R"({"version":6,"nodes":[],"edges":[],"settings":{"environmentRequired":true}})",unchanged,why));

    assert(!ProjectStore::decode("{\"version\":4,",unchanged,why));
    assert(unchanged.nodes.size()==roundTrip.nodes.size());
    std::string oversized(tri::performance::maxProjectManifestBytes+1,' ');
    assert(!ProjectStore::decode(oversized,unchanged,why));

    const auto root=fs::temp_directory_path()/("soundnet-store-"+std::to_string(
        std::chrono::steady_clock::now().time_since_epoch().count()));
    std::error_code error;
    assert(fs::create_directory(root,error));
    const auto manifest=root/utf8Path("编曲 🎹")/utf8Path("乐曲.json");
    auto read=[&](const fs::path& file) {
        std::ifstream input(file,std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(input),std::istreambuf_iterator<char>());
    };
    auto folder=[](const GraphSpec& graph) -> std::string {
        for(const auto& node:graph.nodes)if(node.key=="soundnet.project-settings")
            return node.texts.at("project.folder");
        return {};
    };
    assert(ProjectStore::save(manifest,v4,why));
    assert(folder(v4)==manifest.parent_path().u8string());
    assert(read(manifest)==encoded);
    assert(encoded.find("project.folder")==std::string::npos);

    GraphSpec changed=v4;
    changed.projectId="changed";
    assert(ProjectStore::save(manifest,changed,why));
    const auto secondText=read(manifest);
    assert(secondText!=encoded&&secondText.find("changed")!=std::string::npos);

    assert(!ProjectStore::save(root/".."/"escape.json",v4,why));
    assert(!ProjectStore::save(root/"NUL.json",v4,why));
    assert(!ProjectStore::save(root/"Song.json:alternate",v4,why));
    assert(!ProjectStore::save(manifest.parent_path(),v4,why));
    assert(folder(v4)==manifest.parent_path().u8string());
    auto withAsset=v4;
    withAsset.nodes[0].clip.lengthBeats=2;
    assert(!ProjectStore::save(manifest,withAsset,why));
    assert(read(manifest)==secondText);

    const auto moved=root/utf8Path("备份.json");
    fs::rename(manifest,moved);
    assert(ProjectStore::load(moved,reopened,why));
    assert(reopened.projectId=="changed"&&folder(reopened)==root.u8string());
    assert(ProjectStore::save(manifest,reopened,why));
    assert(folder(reopened)==manifest.parent_path().u8string());
    fs::remove_all(root,error);
    assert(!error);

    puts("PASS: Windows v4/v6 graph persistence, bounded validation, placeholders and atomic save");
}
