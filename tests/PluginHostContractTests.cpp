#include "../platform/plugins/PluginHost.hpp"
#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>

namespace {
class FakeInstance final : public tri::plugins::Instance {
public:
    void prepare(double,int) override {}
    void reset() noexcept override {}
    bool setParameter(const std::string&,float,std::string&) override {return true;}
    void process(tri::plugins::ProcessContext& context) noexcept override {
        for(int i=0;i<context.frames;++i) {
            context.outputLeft[i]=context.inputLeft?context.inputLeft[i]:0;
            context.outputRight[i]=context.inputRight?context.inputRight[i]:0;
        }
    }
    bool saveState(tri::plugins::PluginState& state,std::string&) override {
        state.id={tri::plugins::Format::VST3,"com.example.instrument"};
        state.bytes={1,2,3};
        return true;
    }
    bool loadState(const tri::plugins::PluginState& state,std::string&) override {
        return state.valid();
    }
};
class FakeAdapter final : public tri::plugins::Adapter {
public:
    tri::plugins::Format format() const noexcept override {return tri::plugins::Format::VST3;}
    std::vector<tri::plugins::Candidate> scan(const std::vector<std::filesystem::path>&,
                                               std::string& why) const override {
        why.clear();
        tri::plugins::Candidate result;
        result.id={tri::plugins::Format::VST3,"com.example.instrument"};
        result.kind=tri::plugins::Kind::Instrument;
        result.location="fake.vst3";
        result.name="Fake Instrument";
        result.vendor="Soundnet Tests";
        return {result};
    }
    std::unique_ptr<tri::plugins::Instance> create(const tri::plugins::Candidate&,
                                                    double,int,std::string& why) const override {
        why.clear();
        return std::make_unique<FakeInstance>();
    }
};
}

int main() {
    using namespace tri::plugins;
    assert(PluginState::maxBytes==16*1024*1024);
    PluginState state;
    state.id={Format::VST3,"com.example.instrument"};
    state.bytes={1,2,3};
    assert(state.valid());
    state.bytes.resize(PluginState::maxBytes+1);
    assert(!state.valid());

    const auto roots=splitSearchPath("one;two");
#ifdef _WIN32
    assert(roots.size()==2);
    const auto unicode=splitSearchPath("C:/音源 🎹;D:/Music");
    assert(unicode.size()==2&&unicode.front().u8string()=="C:/音源 🎹");
#else
    assert(roots.size()==1); // ':' is the POSIX separator; semicolon is a path character.
#endif
    namespace fs=std::filesystem;
    const auto root=fs::temp_directory_path()/("soundnet-plugins-"+std::to_string(
        std::chrono::steady_clock::now().time_since_epoch().count()));
    assert(fs::create_directory(root));
    const auto bundle=root/fs::u8path("音源 🎹.VST3");
    assert(fs::create_directories(bundle/"Contents"/"inner.vst3"));
    assert(discoverVst3Bundles({root,root})==std::vector<fs::path>{fs::canonical(bundle)});
    assert(discoverVst3Bundles({root},0).empty());
#ifdef _WIN32
    std::ofstream(root/"single.vst3").put('0');
    assert(discoverVst3Bundles({root}).size()==2);
#endif
    fs::remove_all(root);

    Host host;
    host.addAdapter(std::make_shared<FakeAdapter>());
    std::string why;
    assert(host.refresh({},why));
    assert(host.catalog().size()==1);
    auto instance=host.create(host.catalog().front().id,48000,128,why);
    assert(instance);
    instance->prepare(48000,128);
    float input[4]={.1f,.2f,.3f,.4f},left[4]{},right[4]{};
    ProcessContext context;
    context.frames=4;context.inputLeft=input;context.inputRight=input;
    context.outputLeft=left;context.outputRight=right;
    instance->process(context);
    assert(left[2]==.3f&&right[3]==.4f);
    PluginState saved;assert(instance->saveState(saved,why));assert(instance->loadState(saved,why));
    puts("PASS: plugin identity, state budget, discovery separator and realtime block contract");
}
