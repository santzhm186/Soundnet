#include "../src/OfflineRender.hpp"
#include "../src/WavFile.hpp"
#include "../platform/resources/AudioFile.hpp"
#include "../platform/ProjectEnvironment.hpp"
#include "../platform/windows/ProjectStore.hpp"
#if defined(_WIN32) && defined(SOUNDNET_HAS_WASAPI)
#include "../platform/audio/WasapiOutput.hpp"
#include <chrono>
#include <thread>
#endif
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace {

tri::GraphSpec demoGraph() {
    tri::GraphSpec graph;
    tri::GraphNode noise;
    noise.id=1;
    noise.type=tri::nodeTypeForKey("soundnet.noise");
    noise.key="soundnet.noise";
    noise.x=40;
    noise.y=40;
    noise.parameters[tri::nodeParamIdForKey(noise.type,"noise.level")]=0.12f;
    noise.parameters[tri::nodeParamIdForKey(noise.type,"noise.type")]=0.f;

    tri::GraphNode output;
    output.id=2;
    output.type=tri::nodeTypeForKey("soundnet.audio-output");
    output.key="soundnet.audio-output";
    output.nodeVersion=tri::nodeSpec(output.type)->nodeVersion;
    output.stateVersion=tri::nodeSpec(output.type)->stateVersion;
    output.x=320;
    output.y=40;
    output.parameters[tri::nodeParamIdForKey(output.type,"output.master")]=0.8f;
    output.parameters[tri::nodeParamIdForKey(output.type,"output.width")]=1.f;

    graph.nodes={std::move(noise),std::move(output)};
    tri::GraphEdge edge;
    edge.source=1;
    edge.target=2;
    edge.sourcePortId="audio";
    edge.portId="audio";
    graph.edges.push_back(std::move(edge));
    graph.projectId="portable-demo";
    return graph;
}

bool readBytes(const char* path,std::vector<uint8_t>& bytes,std::string& why) {
    std::ifstream input(std::filesystem::u8path(path),std::ios::binary);
    if(!input) { why="无法打开文件。"; return false; }
    input.seekg(0,std::ios::end);
    const std::streamoff size=input.tellg();
    if(size<0 || size>static_cast<std::streamoff>(tri::audiofile::maxFileBytes)) {
        why="文件不存在、不可读取或超过 256 MiB。";
        return false;
    }
    input.seekg(0,std::ios::beg);
    bytes.resize(static_cast<size_t>(size));
    if(!bytes.empty()) input.read(reinterpret_cast<char*>(bytes.data()),size);
    if(!input && !bytes.empty()) { why="读取文件失败。"; return false; }
    return true;
}

int renderGraph(tri::GraphSpec graph,const char* path,double seconds,double rate,int bits) {
    if(bits!=16&&bits!=24&&bits!=32) {
        std::fprintf(stderr,"Soundnet: 位深必须是 16、24 或 32。\n");
        return 2;
    }
    tri::offline::Result result;
    std::string why;
    if(!tri::offline::render(std::move(graph),seconds,rate,result,why)) {
        std::fprintf(stderr,"Soundnet: %s\n",why.c_str());
        return 1;
    }
    if(!tri::wav::write(path,result.left,result.right,result.rate,why,bits)) {
        std::fprintf(stderr,"Soundnet: %s\n",why.c_str());
        return 1;
    }
    const double peak=result.peak>0 ? 20*std::log10(result.peak) : -120;
    std::printf("PASS: rendered %.2f s at %.1f kHz / %d-bit to %s (peak %.1f dBFS)\n",
                seconds,rate/1000.,bits,path,peak);
    return 0;
}

#if defined(_WIN32) && defined(SOUNDNET_HAS_WASAPI)
void renderRealtime(void* context,float* left,float* right,int frames) noexcept {
    static_cast<tri::Engine*>(context)->render(nullptr,nullptr,left,right,frames);
}
int playDemo(double seconds) {
    if(!(seconds>=.1&&seconds<=60)) {
        std::fprintf(stderr,"Soundnet: 播放时长需在 0.1–60 秒之间。\n");return 1;
    }
    tri::win32::WasapiOutput output;
    std::string why;double rate=0;int maxFrames=0;
    if(!output.open(rate,maxFrames,why)) {
        std::fprintf(stderr,"Soundnet: %s\n",why.c_str());return 1;
    }
    auto engine=std::make_unique<tri::Engine>();
    if(!engine->setGraph(demoGraph())) {
        std::fprintf(stderr,"Soundnet: 无法准备 Windows 演示图。\n");return 1;
    }
    engine->prepare(rate);
    if(!output.start(engine.get(),renderRealtime,why)) {
        std::fprintf(stderr,"Soundnet: %s\n",why.c_str());return 1;
    }
    const auto end=std::chrono::steady_clock::now()+std::chrono::duration<double>(seconds);
    while(std::chrono::steady_clock::now()<end && output.playbackStatus(why))
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    output.stop();engine->panic();
    if(!output.playbackStatus(why)) {
        std::fprintf(stderr,"Soundnet: %s\n",why.c_str());return 1;
    }
    std::printf("PASS: Windows WASAPI demo played %.2f s at %.0f Hz (render block <= %d frames)\n",
                seconds,rate,maxFrames);
    return 0;
}
#else
int playDemo(double) {
    std::fprintf(stderr,"Soundnet: WASAPI output is available only in the Windows build.\n");
    return 2;
}
#endif

int inspectWav(const char* path) {
    std::vector<uint8_t> bytes;
    std::string why;
    if(!readBytes(path,bytes,why)) {
        std::fprintf(stderr,"Soundnet: %s\n",why.c_str());
        return 1;
    }
    tri::AudioSample sample;
    if(!tri::audiofile::parse(bytes.data(),bytes.size(),sample,why)) {
        std::fprintf(stderr,"Soundnet: %s\n",why.c_str());
        return 1;
    }
    std::printf("OK: %s, %.0f Hz, %d channel%s, %zu frame%s, %.2f MiB decoded\n",
                path,sample.rate,sample.channels,sample.channels==1?"":"s",
                sample.frames(),sample.frames()==1?"":"s",
                double(sample.samples.size()*sizeof(float))/(1024.*1024.));
    return 0;
}

int selfTest() {
    const std::string problems=tri::registryProblems();
    if(!problems.empty()) {
        std::fprintf(stderr,"Soundnet: node registry is inconsistent:\n%s",problems.c_str());
        return 1;
    }
    tri::offline::Result result;
    std::string why;
    if(!tri::offline::render(demoGraph(),0.25,48000,result,why)) {
        std::fprintf(stderr,"Soundnet: portable render failed: %s\n",why.c_str());
        return 1;
    }
    if(result.left.size()!=12000 || result.right.size()!=12000 || result.peak<=0 ||
       !std::all_of(result.left.begin(),result.left.end(),[](float value){return std::isfinite(value);})) {
        std::fprintf(stderr,"Soundnet: portable render returned invalid audio.\n");
        return 1;
    }
    std::printf("PASS: portable registry and offline graph check (%zu stereo frames)\n",result.left.size());
    return 0;
}

void printHelp() {
    std::printf(
        "Soundnet portable host\n"
        "Usage:\n"
        "  soundnet-portable --self-test\n"
        "  soundnet-portable --validate project.json\n"
        "  soundnet-portable --export project.json output.wav seconds [rate] [bits]\n"
        "  soundnet-portable --render-demo output.wav [seconds] [rate] [bits]\n"
        "  soundnet-portable --play-demo [seconds]  (Windows/WASAPI)\n"
        "  soundnet-portable --inspect-wav input.wav\n"
        "  soundnet-portable --version\n");
}

template<class T>
bool number(const std::string& text,T& result) {
    const auto* end=text.data()+text.size();
    const auto parsed=std::from_chars(text.data(),end,result);
    if(parsed.ec==std::errc{} && parsed.ptr==end && std::isfinite(result))return true;
    std::fprintf(stderr,"Soundnet: invalid numeric argument '%s'\n",text.c_str());
    return false;
}

int run(const std::vector<std::string>& args) {
    const auto count=args.size();
    if(!count || (count==1 && args[0]=="--help")) {
        printHelp();
        return 0;
    }
    const auto& command=args[0];
    if(count==1 && command=="--version") {
        std::printf("Soundnet portable host 3.0.0 (graph SDK 2)\n");
        return 0;
    }
    if(count==1 && command=="--self-test")return selfTest();
    if(count<=2 && command=="--play-demo") {
        double seconds=5;
        if(count==2 && !number(args[1],seconds))return 2;
        return playDemo(seconds);
    }
    if(count==2 && command=="--inspect-wav")return inspectWav(args[1].c_str());
    const bool demo=command=="--render-demo";
    if((demo && count>=2 && count<=5) || (command=="--validate" && count==2) ||
       (command=="--export" && count>=4 && count<=6)) {
        tri::GraphSpec graph;
        tri::ProjectEnvironment env;
        if(demo) {
            graph=demoGraph();
            env.exportBits=16;
        } else {
            std::string why;
            tri::CompiledGraph plan;
            const auto input=std::filesystem::u8path(args[1]);
            if(!tri::projectstore::load(input,graph,why) ||
               !tri::compileGraph(graph,plan,&why) || !tri::projectEnvironment(graph,env,&why)) {
                std::fprintf(stderr,"Soundnet: %s: %s\n",args[1].c_str(),why.c_str());
                return 1;
            }
            if(command=="--validate") {
                std::printf("OK: %s, %zu nodes, %zu edges\n",args[1].c_str(),graph.nodes.size(),graph.edges.size());
                return 0;
            }
            std::error_code error;
            if(std::filesystem::equivalent(input,std::filesystem::u8path(args[2]),error)) {
                std::fprintf(stderr,"Soundnet: refusing to overwrite the input project.\n");
                return 2;
            }
        }
        const size_t output=demo?1:2;
        double seconds=2;
        int rate=static_cast<int>(env.sampleRate), bits=env.exportBits;
        if((count>output+1 && !number(args[output+1],seconds)) ||
           (count>output+2 && !number(args[output+2],rate)) ||
           (count>output+3 && !number(args[output+3],bits)))return 2;
        return renderGraph(std::move(graph),args[output].c_str(),seconds,rate,bits);
    }
    printHelp();
    return 2;
}

} // namespace

#ifdef _WIN32
int wmain(int argc,wchar_t** argv) {
#else
int main(int argc,char** argv) {
#endif
    try {
        std::vector<std::string> args;
        for(int i=1;i<argc;++i)args.push_back(std::filesystem::path(argv[i]).u8string());
        return run(args);
    } catch(const std::exception& error) {
        std::fprintf(stderr,"Soundnet: %s\n",error.what());
        return 1;
    }
}
