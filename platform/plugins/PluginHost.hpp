#pragma once
// Host-neutral contract for instrument/effect plugins.
//
// The graph and realtime rules must not depend on a GUI toolkit or on a
// particular plugin SDK. A VST3 adapter can implement this contract later (or
// live in a separately licensed package) without changing project files or
// node DSP code. The built-in sampler remains the dependency-free instrument
// path and is available on every host.
#include "../NodeKernel.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace tri::plugins {

enum class Format : uint8_t { VST3, CLAP, BuiltIn };
enum class Kind : uint8_t { Instrument, Effect, Analyzer };

struct PluginID {
    Format format=Format::VST3;
    std::string value;
    bool valid() const {return !value.empty() && value.size()<=256;}
    bool operator<(const PluginID& other) const {
        if(format!=other.format)return format<other.format;
        return value<other.value;
    }
    bool operator==(const PluginID& other) const {return format==other.format&&value==other.value;}
};

// A location is discovery/runtime data, never a project identity. Projects
// persist PluginID and state; a user can move an installed plugin without
// rewriting every project that uses it.
struct Candidate {
    PluginID id;
    Kind kind=Kind::Effect;
    std::filesystem::path location;
    std::string name;
    std::string vendor;
    bool hasEditor=false;
    bool valid() const {return id.valid()&&!location.empty()&&!name.empty();}
};

struct ParameterInfo {
    std::string id;
    std::string name;
    float minimum=0,maximum=1,defaultValue=0;
    bool automatable=true;
    bool discrete=false;
    bool valid() const {
        return !id.empty()&&id.size()<=128&&minimum<=defaultValue&&
            defaultValue<=maximum&&std::isfinite(minimum)&&std::isfinite(maximum)&&
            std::isfinite(defaultValue);
    }
};

struct PluginState {
    static constexpr size_t maxBytes=16*1024*1024;
    PluginID id;
    uint32_t formatVersion=1;
    std::vector<uint8_t> bytes;
    bool valid() const {return id.valid()&&bytes.size()<=maxBytes;}
};

// This is the only object allowed to cross the audio boundary. The adapter
// must retain all scratch memory during prepare(); process() may not allocate,
// lock, touch files, call a scanner, or wait for a UI/background task.
struct ProcessContext {
    double sampleRate=48000;
    int frames=0;
    const float* inputLeft=nullptr;
    const float* inputRight=nullptr;
    float* outputLeft=nullptr;
    float* outputRight=nullptr;
    const KernelMidiEvent* midi=nullptr;
    size_t midiCount=0;
    KernelMidiEvent* outputMidi=nullptr;
    size_t outputMidiCapacity=0;
    size_t outputMidiCount=0;
    bool playing=false;
    uint64_t framePosition=0;

    bool emitMidi(KernelMidiEvent event) noexcept {
        if(!outputMidi||outputMidiCount>=outputMidiCapacity)return false;
        outputMidi[outputMidiCount++]=event;
        return true;
    }
};

class Instance {
public:
    virtual ~Instance()=default;
    virtual void prepare(double sampleRate,int maxFrames)=0;
    virtual void reset() noexcept=0;
    virtual bool setParameter(const std::string& id,float value,std::string& why)=0;
    virtual void process(ProcessContext& context) noexcept=0;
    // State transfer belongs to the control thread. A plugin adapter must not
    // call these methods from process().
    virtual bool saveState(PluginState& state,std::string& why)=0;
    virtual bool loadState(const PluginState& state,std::string& why)=0;
};

class Adapter {
public:
    virtual ~Adapter()=default;
    virtual Format format() const noexcept=0;
    virtual std::vector<Candidate> scan(const std::vector<std::filesystem::path>& roots,
                                        std::string& why) const=0;
    virtual std::unique_ptr<Instance> create(const Candidate& candidate,
                                              double sampleRate,int maxFrames,
                                              std::string& why) const=0;
};

inline std::string environmentValue(const char* key) {
#ifdef _WIN32
    wchar_t* value=nullptr;
    size_t length=0;
    if(_wdupenv_s(&value,&length,std::filesystem::u8path(key).c_str()) || !value)return {};
    std::unique_ptr<wchar_t,decltype(&std::free)> storage(value,&std::free);
    return std::filesystem::path(value).u8string();
#else
    const char* value=std::getenv(key);
    return value?std::string(value):std::string{};
#endif
}

inline std::vector<std::filesystem::path> splitSearchPath(const char* raw) {
    std::vector<std::filesystem::path> result;
    if(!raw||!*raw)return result;
#ifdef _WIN32
    constexpr char separator=';';
#else
    constexpr char separator=':';
#endif
    std::string value(raw),part;
    for(char c:value) {
        if(c==separator) {if(!part.empty())result.emplace_back(std::filesystem::u8path(part));part.clear();}
        else part.push_back(c);
    }
    if(!part.empty())result.emplace_back(std::filesystem::u8path(part));
    return result;
}

inline std::vector<std::filesystem::path> defaultVst3Roots() {
    const std::string custom=environmentValue("SOUNDNET_VST3_PATH");
    if(!custom.empty()) {
        auto roots=splitSearchPath(custom.c_str());
        if(!roots.empty())return roots;
    }
    std::vector<std::filesystem::path> roots;
#ifdef _WIN32
    const std::string common=environmentValue("CommonProgramFiles");
    if(!common.empty())roots.emplace_back(std::filesystem::u8path(common)/"VST3");
    const std::string common64=environmentValue("CommonProgramW6432");
    if(!common64.empty())roots.emplace_back(std::filesystem::u8path(common64)/"VST3");
    const std::string local=environmentValue("LOCALAPPDATA");
    if(!local.empty())roots.emplace_back(std::filesystem::u8path(local)/"Programs/Common/VST3");
#elif defined(__APPLE__)
    const std::string home=environmentValue("HOME");
    if(!home.empty())roots.emplace_back(std::filesystem::path(home)/"Library/Audio/Plug-Ins/VST3");
    roots.emplace_back("/Library/Audio/Plug-Ins/VST3");
#else
    const std::string home=environmentValue("HOME");
    if(!home.empty()) {
        roots.emplace_back(std::filesystem::path(home)/".vst3");
        roots.emplace_back(std::filesystem::path(home)/".local/lib/vst3");
    }
    roots.emplace_back("/usr/lib/vst3");
    roots.emplace_back("/usr/local/lib/vst3");
#endif
    std::sort(roots.begin(),roots.end());
    roots.erase(std::unique(roots.begin(),roots.end()),roots.end());
    return roots;
}

// Discovery is intentionally conservative. It identifies bundle candidates;
// only a format adapter may load code and inspect the factory. Symlinks and
// duplicate paths are ignored so a bad install cannot make a scan unbounded.
inline std::vector<std::filesystem::path> discoverVst3Bundles(
        const std::vector<std::filesystem::path>& roots,size_t maxCandidates=2048) {
    std::vector<std::filesystem::path> result;
    std::set<std::filesystem::path> seen;
    std::error_code error;
    for(const auto& root:roots) {
        if(result.size()>=maxCandidates||root.empty()||!std::filesystem::is_directory(root,error))continue;
        error.clear();
        std::filesystem::recursive_directory_iterator iterator(
            root,std::filesystem::directory_options::skip_permission_denied,error);
        const auto end=std::filesystem::recursive_directory_iterator{};
        for(;iterator!=end&&result.size()<maxCandidates;iterator.increment(error)) {
            if(error){error.clear();continue;}
            const auto& entry=*iterator;
            const auto status=entry.symlink_status(error);
            if(error || std::filesystem::is_symlink(status)) {
                iterator.disable_recursion_pending();
                error.clear();
                continue;
            }
            const bool directory=std::filesystem::is_directory(status);
#ifdef _WIN32
            if(!directory && !std::filesystem::is_regular_file(status))continue;
#else
            if(!directory)continue;
#endif
            std::string extension=entry.path().extension().u8string();
            for(char& character:extension)
                if(character>='A'&&character<='Z')character=char(character-'A'+'a');
            if(extension==".vst3") {
                auto canonical=std::filesystem::weakly_canonical(entry.path(),error);
                if(error){error.clear();canonical=entry.path();}
                if(seen.insert(canonical).second)result.push_back(std::move(canonical));
                if(directory)iterator.disable_recursion_pending();
            }
        }
    }
    std::sort(result.begin(),result.end());
    return result;
}

// A host keeps adapters and candidates on the control thread. The current
// instance is handed to a node only after prepare() succeeds, which makes
// plugin replacement atomic from the graph's point of view.
class Host {
    std::vector<std::shared_ptr<const Adapter>> adapters;
    std::vector<Candidate> candidates;
public:
    void addAdapter(std::shared_ptr<const Adapter> adapter) {
        if(adapter)adapters.push_back(std::move(adapter));
    }
    const std::vector<Candidate>& catalog() const noexcept {return candidates;}
    bool refresh(const std::vector<std::filesystem::path>& roots,std::string& why) {
        why.clear();
        std::vector<Candidate> next;
        std::set<PluginID> ids;
        for(const auto& adapter:adapters) {
            auto found=adapter->scan(roots,why);
            if(!why.empty())return false;
            for(auto& candidate:found) {
                if(!candidate.valid()||!ids.insert(candidate.id).second) {
                    why="插件扫描发现重复或无效的插件身份。";
                    return false;
                }
                next.push_back(std::move(candidate));
            }
        }
        std::sort(next.begin(),next.end(),[](const Candidate& a,const Candidate& b){return a.id<b.id;});
        candidates=std::move(next);
        return true;
    }
    std::unique_ptr<Instance> create(const PluginID& id,double sampleRate,int maxFrames,
                                     std::string& why) const {
        auto found=std::find_if(candidates.begin(),candidates.end(),[&](const Candidate& c){return c.id==id;});
        if(found==candidates.end()){why="找不到已扫描的插件。";return nullptr;}
        for(const auto& adapter:adapters)if(adapter->format()==id.format)
            return adapter->create(*found,sampleRate,maxFrames,why);
        why="没有安装该插件格式的适配器。";
        return nullptr;
    }
};

} // namespace tri::plugins
