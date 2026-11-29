#include "Node.hpp"
#include <cassert>
#include <iostream>

using namespace tri;
using namespace tri::nodes::vst3_instrument;

static KernelConfig makeConfig(const std::string& bundle, const std::string& id, const Preset& preset) {
    KernelConfig config;
    config.texts["bundle"] = bundle;
    config.texts["class"] = id;
    const auto state = encode(preset);
    for (size_t i = 0; i < stateKeys.size() && i * stateChunkBytes < state.size(); ++i)
        config.texts[stateKeys[i]] = state.substr(i * stateChunkBytes, stateChunkBytes);
    return config;
}

static void configuration() {
    assert(validLocation("system:Steinberg/Retrologue.vst3"));
    for (auto location : {"system:../bad.vst3", "system:/tmp/bad.vst3", "user:dir/./bad.vst3",
                          "other:bad.vst3", "system:bad.vst3/extra", "/tmp/bad.vst3"})
        assert(!validLocation(location));
    std::string why;
    assert(validate({}, why));
    const Preset input{Bytes(1014333, 213), Bytes(263000, 127)};
    auto config = makeConfig("system:Example.vst3", "123456789ABCDEFFEDCBA98765432100", input);
    assert(validate(config, why));
    auto loaded = decode(config);
    assert(loaded.component == input.component && loaded.controller == input.controller);
    auto state=config.texts["state0"];
    config.texts["state0"][17] = '=';
    assert(!validate(config, why));
    config.texts["state0"]=state.substr(0,256*1024);
    config.texts["state1"]=state.substr(256*1024,256*1024);
    config.texts["state2"]=state.substr(512*1024,256*1024);
    config.texts["state1"].clear();
    assert(!validate(config, why));
    config.texts.clear();
    config.texts["state2"] = "AAAA";
    assert(!validate(config, why));
    bool tooLong = false;
    try { encode({Bytes(stateLimit, 0), {}}); }
    catch (const std::runtime_error&) { tooLong = true; }
    assert(tooLong);

    auto stream = sb::owned(new Stream);
    sb::int64 pos = -1;
    uint8_t bytes[] = {11, 22, 33};
    assert(stream->write(bytes, 3, nullptr) == sb::kResultOk);
    assert(stream->seek(-2, sb::IBStream::kIBSeekEnd, &pos) == sb::kResultOk && pos == 1);
    sb::int32 actual = 0;
    assert(stream->read(bytes, 3, &actual) == sb::kResultOk && actual == 2 && bytes[0] == 22 && bytes[1] == 33);
    assert(stream->seek(-4, sb::IBStream::kIBSeekCur, &pos) == sb::kInvalidArgument);
    assert(stream->seek(stateLimit, sb::IBStream::kIBSeekSet, &pos) == sb::kResultOk);
    assert(stream->write(bytes, 1, nullptr) == sb::kOutOfMemory && stream->overflow());
}

static void processBuffers() {
    EventList events(3);
    for (int frame : {12, 4, 12}) {
        vst::Event event{};
        event.sampleOffset = frame;
        assert(events.addEvent(event) == sb::kResultOk);
    }
    vst::Event event{};
    assert(events.addEvent(event) == sb::kOutOfMemory);
    assert(events.getEvent(0, event) == sb::kResultOk && event.sampleOffset == 4);
    assert(events.getEvent(2, event) == sb::kResultOk && event.sampleOffset == 12);
    assert(events.getEvent(3, event) == sb::kInvalidArgument);
    events.clear();
    assert(events.getEventCount() == 0);

    ParameterChanges changes;
    changes.prepare({1, 5}, 2);
    changes.add(5, 10, 0.4);
    changes.add(5, 3, 0.8);
    changes.add(5, 3, 0.2);
    changes.add(22, 3, 0.6);
    assert(changes.getParameterCount() == 1);
    auto* queue = changes.getParameterData(0);
    assert(queue->getParameterId() == 5 && queue->getPointCount() == 2);
    sb::int32 frame = -1;
    vst::ParamValue value = 0;
    assert(queue->getPoint(0, frame, value) == sb::kResultOk && frame == 3 && value == 0.2);
    changes.clear();
    assert(changes.getParameterCount() == 0 && queue->getPointCount() == 0);
}

struct Block {
    static constexpr int size = 128;
    std::array<float, size> left{}, right{};
    KernelOutput output{"audio", left.data(), right.data()};
    KernelInput notes{"notes"};
    KernelContext context;

    Block() {
        context.inputs = &notes;
        context.inputCount = 1;
        context.outputs = &output;
        context.outputCount = 1;
        context.playing = true;
    }
    float render(NodeKernel& kernel, int frames, const KernelMidiEvent* events = nullptr, size_t count = 0) {
        left.fill(100.f); right.fill(100.f);
        notes.midi = events; notes.midiCount = count;
        context.frames = frames;
        kernel.process(context);
        context.framePosition += frames;
        float peak = 0;
        for (int i = 0; i < frames; ++i) {
            assert(std::isfinite(left[size_t(i)]) && std::isfinite(right[size_t(i)]));
            peak = std::max({peak, std::abs(left[size_t(i)]), std::abs(right[size_t(i)])});
        }
        if (frames < size) assert(left[size_t(frames)] == 100.f && right[size_t(frames)] == 100.f);
        return peak;
    }
};

static void emptyAndMissing() {
    const auto descriptor = module().spec;
    assert(descriptor.inputs.front().signal == Signal::Midi && descriptor.outputs.front().signal == Signal::Audio);
    auto kernel = descriptor.kernelFactory();
    kernel->prepare(48000, Block::size);
    kernel->configure({});
    Block block;
    KernelMidiEvent key{0, 0x90, 60, 100};
    assert(block.render(*kernel, 19, &key, 1) == 0);
    kernel->configure(makeConfig("system:Soundnet Missing Test.vst3", "123456789ABCDEFFEDCBA98765432100", {}));
    kernel->reset(KernelResetReason::Stop);
    assert(block.render(*kernel, 37, &key, 1) == 0);
}

static void installedInstrument(const std::string& location) {
    const auto& classes = Module::installed(location).classes();
    assert(!classes.empty());
    auto draft = Plugin::open(location, classes.front().id, {}, true);
    draft->prepare(48000, Block::size, true);
    const auto config = makeConfig(location, classes.front().id, draft->savePreset());
    auto first = create(), second = create();
    for (auto* instance : {first.get(), second.get()}) {
        instance->prepare(48000, Block::size);
        instance->configure(config);
    }
    Block played, idle;
    KernelMidiEvent key{37, 0x90, 60, 100};
    float peak = played.render(*first, 83, &key, 1);
    for (int i = 0; i < 80; ++i) {
        peak = std::max(peak, played.render(*first, 128));
        assert(idle.render(*second, 128) < 0.0001f);
    }
    assert(peak > 0.002f);
    first->reset(KernelResetReason::Stop);
    float tail = 0;
    for (int i = 0; i < 900; ++i) tail = played.render(*first, 128);
    assert(tail < peak * 0.1f);
    played.context.bypassed = true;
    assert(played.render(*first, 71, &key, 1) == 0);
    std::cout << "PASS: real VST3 " << classes.front().name << ", peak " << peak << '\n';
}

int main() {
    configuration();
    processBuffers();
    emptyAndMissing();
    if (auto* location = std::getenv("SOUNDNET_VST3_TEST_BUNDLE")) installedInstrument(location);
    std::cout << "PASS: VST3 node configuration, buffers and silent fallback\n";
}
