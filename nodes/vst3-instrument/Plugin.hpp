#pragma once
#include "Module.hpp"
#include "ProcessBuffers.hpp"
#include <cmath>
#include <thread>

namespace tri::nodes::vst3_instrument {
inline void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

class EditHandler final : public HostObject<vst::IComponentHandler, vst::IComponentHandler_iid, EditHandler> {
    const std::thread::id owner = std::this_thread::get_id();
    const bool editing;
public:
    std::map<vst::ParamID, vst::ParamValue> pending;
    explicit EditHandler(bool editing) : editing(editing) {}
    sb::tresult PLUGIN_API beginEdit(vst::ParamID) override { return sb::kResultOk; }
    sb::tresult PLUGIN_API endEdit(vst::ParamID) override { return sb::kResultOk; }
    sb::tresult PLUGIN_API performEdit(vst::ParamID id, vst::ParamValue value) override {
        if (!editing || std::this_thread::get_id() != owner || !std::isfinite(value))
            return sb::kResultFalse;
        pending[id] = std::clamp(value, 0., 1.);
        return sb::kResultOk;
    }
    sb::tresult PLUGIN_API restartComponent(sb::int32 flags) override {
        // No graph changes are made by a draft. Its state is applied by a
        // Soundnet transaction, which creates and configures a new processor.
        constexpr auto handled = vst::kParamValuesChanged | vst::kParamTitlesChanged |
            vst::kMidiCCAssignmentChanged | vst::kLatencyChanged;
        return (flags & ~handled) == 0 ? sb::kResultOk : sb::kNotImplemented;
    }
};

class Plugin {
    static constexpr auto noParameter = vst::ParamID(-1);
    static constexpr size_t maxMidiInput = 12288;
    static constexpr int midiChannels = 16, noteCount = 128, controllerCount = vst::kPitchBend + 1;
    struct AudioBusses {
        std::vector<vst::AudioBusBuffers> data;
        std::vector<std::vector<float*>> channels;

        void prepare(vst::IComponent& component, vst::BusDirection direction, int enabled) {
            const auto count = component.getBusCount(vst::kAudio, direction);
            require(count >= 0 && count <= 256, "VST3 音频总线数量无效。");
            data.resize(size_t(count));
            channels.resize(size_t(count));
            for (int i = 0; i < count; ++i) {
                vst::BusInfo info{};
                require(component.getBusInfo(vst::kAudio, direction, i, info) == sb::kResultOk &&
                    info.channelCount >= 0 && info.channelCount <= 64, "VST3 音频总线布局无效。");
                const auto result = component.activateBus(vst::kAudio, direction, i, i == enabled);
                // An already configured bus or older SDK can return false for a no-op.
                require(i != enabled || result == sb::kResultOk || (info.flags & vst::BusInfo::kDefaultActive),
                    "无法启用 VST3 主音频输出。");
                auto& pointers = channels[size_t(i)];
                pointers.assign(size_t(info.channelCount), nullptr);
                auto& bus = data[size_t(i)];
                bus.channelBuffers32 = pointers.data();
                bus.numChannels = info.channelCount;
                bus.silenceFlags = 0;
            }
        }
    };

    sb::IPtr<vst::IComponent> component;
    sb::IPtr<vst::IAudioProcessor> processor;
    sb::IPtr<vst::IEditController> controller;
    sb::IPtr<vst::IConnectionPoint> componentConnection, controllerConnection;
    sb::IPtr<EditHandler> handler;
    bool componentReady = false, controllerReady = false;
    bool componentConnected = false, controllerConnected = false;
    bool activated = false, processing = false;
    std::array<std::array<vst::ParamID, controllerCount>, midiChannels> midiMapping{};
    std::array<std::array<bool, noteCount>, midiChannels> held{};
    // The three hold pedals can retain a voice after its Note Off.
    static constexpr std::array<int, 3> holdCC = {64, 66, 69};
    std::array<std::array<bool, holdCC.size()>, midiChannels> pedals{};
    std::array<bool, midiChannels> bent{}, pressured{};
    bool overflow = false;
    sb::IPtr<EventList> events = sb::owned(new EventList(32768));
    sb::IPtr<ParameterChanges> changes = sb::owned(new ParameterChanges);
    AudioBusses audioIn, audioOut;
    int eventBus = -1, mainOutput = -1;
    int maxFrames = 0;
    double rate = 48000;
    std::vector<float> left, right;

    void initialize(const Module& module, const std::string& id, const Preset& preset, bool editing) {
        require(std::any_of(module.classes().begin(), module.classes().end(),
            [&](const auto& entry) { return entry.id == id; }), "找不到该 VST3 音源类别。");
        sb::TUID cid{};
        for (size_t i = 0; i < sizeof(cid); ++i)
            cid[i] = char((hexDigit(id[i * 2]) << 4) | hexDigit(id[i * 2 + 1]));
        component = createInstance<vst::IComponent>(module.factory(), cid, vst::IComponent_iid);
        require(component && component->initialize(module.host()) == sb::kResultOk, "无法初始化 VST3 音源。");
        componentReady = true;
        processor = query<vst::IAudioProcessor>(component, vst::IAudioProcessor_iid);
        require(processor && processor->canProcessSampleSize(vst::kSample32) == sb::kResultOk,
            "该 VST3 音源需要 Soundnet 未提供的音频处理格式。");
        controller = query<vst::IEditController>(component, vst::IEditController_iid);
        if (!controller && component->getControllerClassId(cid) == sb::kResultOk) {
            controller = createInstance<vst::IEditController>(module.factory(), cid, vst::IEditController_iid);
            if (controller && controller->initialize(module.host()) == sb::kResultOk)
                controllerReady = true;
            else controller = nullptr;
        }
        if (controller) {
            handler = sb::owned(new EditHandler(editing));
            controller->setComponentHandler(handler);
        }
        if (controllerReady) {
            componentConnection = query<vst::IConnectionPoint>(component, vst::IConnectionPoint_iid);
            controllerConnection = query<vst::IConnectionPoint>(controller, vst::IConnectionPoint_iid);
            if (componentConnection && controllerConnection) {
                componentConnected = componentConnection->connect(controllerConnection) == sb::kResultOk;
                controllerConnected = controllerConnection->connect(componentConnection) == sb::kResultOk;
            }
        }
        if (!preset.component.empty()) {
            auto stream = sb::owned(new Stream(preset.component));
            require(component->setState(stream) == sb::kResultOk, "VST3 音源无法恢复已保存的音色。");
            if (controller) {
                stream->rewind();
                controller->setComponentState(stream);
            }
        } else if (controller) {
            auto stream = sb::owned(new Stream);
            if (component->getState(stream) == sb::kResultOk && !stream->overflow()) {
                stream->rewind();
                controller->setComponentState(stream);
            }
        }
        if (controller && !preset.controller.empty()) {
            auto stream = sb::owned(new Stream(preset.controller));
            const auto result = controller->setState(stream);
            require(result == sb::kResultOk || result == sb::kNotImplemented, "VST3 编辑器无法恢复已保存的状态。");
        }
    }

    int mainBus(vst::MediaType type, bool output) const {
        const auto direction = output ? vst::kOutput : vst::kInput;
        const auto count = component->getBusCount(type, direction);
        require(count >= 0 && count <= 256, "VST3 总线数量无效。");
        int fallback = -1;
        for (int i = 0; i < count; ++i) {
            vst::BusInfo info{};
            if (component->getBusInfo(type, direction, i, info) != sb::kResultOk) continue;
            if (type == vst::kAudio && (info.channelCount != 1 && info.channelCount != 2)) continue;
            if (info.busType == vst::kMain) return i;
            if (fallback < 0) fallback = i;
        }
        return fallback;
    }

    void prepareMidi(bool editing) {
        auto mapping = query<vst::IMidiMapping>(controller, vst::IMidiMapping_iid);
        std::vector<vst::ParamID> ids;
        for (int channel = 0; channel < midiChannels; ++channel) {
            auto& entries = midiMapping[size_t(channel)];
            entries.fill(noParameter);
            for (int number = 0; mapping && number < controllerCount; ++number) {
                vst::ParamID id = noParameter;
                if (mapping->getMidiControllerAssignment(eventBus, channel, number, id) == sb::kResultOk &&
                    id != noParameter) {
                    entries[size_t(number)] = id;
                    ids.push_back(id);
                }
            }
        }
        if (editing && controller) {
            const auto count = std::clamp(controller->getParameterCount(), 0, 65536);
            for (int i = 0; i < count; ++i) {
                vst::ParameterInfo info{};
                if (controller->getParameterInfo(i, info) == sb::kResultOk) ids.push_back(info.id);
            }
        }
        std::sort(ids.begin(), ids.end());
        ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
        changes->prepare(ids, editing ? 1 : maxFrames);
    }

    void stop() {
        if (processing) { processor->setProcessing(false); processing = false; }
        if (activated) { component->setActive(false); activated = false; }
    }

    void beginBlock() noexcept {
        events->clear();
        changes->clear();
        overflow = false;
    }

    void addNote(int channel, int pitch, int velocity, int frame, bool on) noexcept {
        vst::Event event{};
        event.busIndex = eventBus;
        event.sampleOffset = frame;
        const int noteID = channel * noteCount + pitch;
        if (on) {
            event.type = vst::Event::kNoteOnEvent;
            event.noteOn = {sb::int16(channel), sb::int16(pitch), 0.f, velocity / 127.f, 0, noteID};
        } else {
            event.type = vst::Event::kNoteOffEvent;
            event.noteOff = {sb::int16(channel), sb::int16(pitch), velocity / 127.f, noteID, 0.f};
        }
        overflow |= events->addEvent(event) != sb::kResultOk;
    }

    void addControl(int channel, int number, double value, int frame) noexcept {
        auto id = midiMapping[size_t(channel)][size_t(number)];
        if (id != noParameter) changes->add(id, frame, value);
    }

    void releasePedals(int channel, int frame) noexcept {
        for (size_t i = 0; i < holdCC.size(); ++i)
            if (pedals[size_t(channel)][i]) {
                addControl(channel, holdCC[i], 0, frame);
                pedals[size_t(channel)][i] = false;
            }
    }

    void releaseNotes(int channel, int frame) noexcept {
        auto& notes = held[size_t(channel)];
        for (int pitch = 0; pitch < noteCount; ++pitch)
            if (notes[size_t(pitch)]) {
                addNote(channel, pitch, 0, frame, false);
                notes[size_t(pitch)] = false;
            }
    }

    void midi(const KernelMidiEvent& message, int frames) noexcept {
        const auto [frame, status, a, b] = message;
        if (frame < 0 || frame >= frames || a >= 128 || b >= 128) return;
        const int channel = status & 15;
        const auto index = size_t(channel);
        switch (status & 0xf0) {
        case 0x80:
        case 0x90: {
            const bool on = (status & 0xf0) == 0x90 && b;
            if (on && held[index][a]) addNote(channel, a, 0, frame, false);
            addNote(channel, a, b, frame, on);
            // Keep held state in sync with delivered events if this block fills.
            if (!overflow) held[index][a] = on;
            break;
        }
        case 0xa0: {
            vst::Event event{};
            event.busIndex = eventBus;
            event.sampleOffset = frame;
            event.type = vst::Event::kPolyPressureEvent;
            event.polyPressure = {sb::int16(channel), sb::int16(a), b / 127.f, channel * noteCount + a};
            overflow |= events->addEvent(event) != sb::kResultOk;
            break;
        }
        case 0xb0:
            addControl(channel, a, b / 127., frame);
            for (size_t i = 0; i < holdCC.size(); ++i)
                if (a == holdCC[i]) pedals[index][i] = b >= 64;
            if (a == 120 || a >= 123) releaseNotes(channel, frame);
            if (a == 120 || a == 121) releasePedals(channel, frame);
            break;
        case 0xd0:
            addControl(channel, vst::kAfterTouch, a / 127., frame);
            pressured[index] = a != 0;
            break;
        case 0xe0: {
            const int value = (b << 7) | a;
            addControl(channel, vst::kPitchBend, value / 16383., frame);
            bent[index] = value != 8192;
            break;
        }
        }
    }

    bool render(int frames, uint64_t position, bool playing) noexcept {
        auto& bus = audioOut.data[size_t(mainOutput)];
        bus.silenceFlags = 0;
        std::fill_n(left.data(), frames, 0.f);
        std::fill_n(right.data(), frames, 0.f);
        vst::ProcessContext context{};
        context.state = playing ? vst::ProcessContext::kPlaying : 0;
        context.sampleRate = rate;
        context.projectTimeSamples = vst::TSamples(std::min(position, uint64_t(INT64_MAX)));
        vst::ProcessData data;
        data.processMode = vst::kRealtime;
        data.symbolicSampleSize = vst::kSample32;
        data.numSamples = frames;
        data.numInputs = sb::int32(audioIn.data.size());
        data.numOutputs = sb::int32(audioOut.data.size());
        data.inputs = audioIn.data.data();
        data.outputs = audioOut.data.data();
        data.inputEvents = events;
        data.inputParameterChanges = changes;
        data.processContext = &context;
        if (processor->process(data) != sb::kResultOk) return false;
        if (bus.silenceFlags & 1) std::fill_n(left.data(), frames, 0.f);
        if (bus.numChannels == 1) std::copy_n(left.data(), frames, right.data());
        else if (bus.silenceFlags & 2) std::fill_n(right.data(), frames, 0.f);
        return true;
    }

public:
    static std::unique_ptr<Plugin> open(const std::string& location, const std::string& id,
                                       const Preset& preset, bool editing = false) {
        auto plugin = std::make_unique<Plugin>();
        plugin->initialize(Module::installed(location), id, preset, editing);
        return plugin;
    }

    ~Plugin() {
        stop();
        if (controller) controller->setComponentHandler(nullptr);
        if (componentConnected) componentConnection->disconnect(controllerConnection);
        if (controllerConnected) controllerConnection->disconnect(componentConnection);
        if (controllerReady) controller->terminate();
        if (componentReady) component->terminate();
    }

    void prepare(double sampleRate, int frames, bool editing = false) {
        stop();
        held = {}; pedals = {}; pressured = {}; bent = {};
        rate = sampleRate; maxFrames = frames;
        require(frames > 0 && std::isfinite(rate) && rate > 0, "VST3 处理设置无效。");
        mainOutput = mainBus(vst::kAudio, true);
        eventBus = mainBus(vst::kEvent, false);
        require(mainOutput >= 0 && eventBus >= 0, "该插件必须提供 MIDI 输入和单声道或立体声输出。");
        vst::ProcessSetup setup{vst::kRealtime, vst::kSample32, maxFrames, rate};
        require(processor->setupProcessing(setup) == sb::kResultOk, "无法设置 VST3 音源的采样率或处理块。");
        audioIn.prepare(*component, vst::kInput, -1);
        audioOut.prepare(*component, vst::kOutput, mainOutput);
        const auto eventInputs = component->getBusCount(vst::kEvent, vst::kInput);
        for (int i = 0; i < eventInputs; ++i)
            component->activateBus(vst::kEvent, vst::kInput, i, i == eventBus);
        auto& bus = audioOut.channels[size_t(mainOutput)];
        require(bus.size() == 1 || bus.size() == 2, "VST3 音频总线布局无效。");
        left.resize(size_t(maxFrames)); right.resize(size_t(maxFrames));
        bus[0] = left.data();
        if (bus.size() > 1) bus[1] = right.data();
        prepareMidi(editing);
        require(component->setActive(true) == sb::kResultOk, "无法启用 VST3 音源。");
        activated = true;
        const auto result = processor->setProcessing(true);
        require(result == sb::kResultOk || result == sb::kNotImplemented, "VST3 音源无法开始处理。");
        processing = true;
    }

    sb::IPtr<sb::IPlugView> editorView() {
        return controller ? sb::owned(controller->createView(vst::ViewType::kEditor)) : nullptr;
    }

    void tickEditor() {
        beginBlock();
        if (handler) {
            for (const auto& [id, value] : handler->pending) changes->add(id, 0, value);
            handler->pending.clear();
        }
        render(1, 0, false);
    }

    Preset savePreset() {
        tickEditor();
        auto data = sb::owned(new Stream);
        auto editor = sb::owned(new Stream);
        const auto result = component->getState(data);
        const auto editResult = controller ? controller->getState(editor) : sb::kNotImplemented;
        require(!data->overflow() && !editor->overflow(), "VST3 音色状态超过 12 MiB。");
        require(result == sb::kResultOk && (editResult == sb::kResultOk || editResult == sb::kNotImplemented),
            "VST3 音源无法保存当前音色。");
        return {data->take(), editResult == sb::kResultOk ? editor->take() : Bytes{}};
    }

    void process(const KernelContext& context, KernelOutput& output) noexcept {
        const auto frames = context.frames;
        if (!processing || frames <= 0 || frames > maxFrames) return;
        beginBlock();
        const auto* input = context.input("notes");
        const auto count = input && input->midi ? input->midiCount : 0;
        if (count > maxMidiInput) {
            reset(false);
            return;
        }
        for (size_t i = 0; i < count && !overflow; ++i) midi(input->midi[i], frames);
        // Deliver queued releases even when there is no room for new notes.
        // Then flush every key mentioned in the block to recover a known state.
        if (overflow) {
            render(frames, context.framePosition, context.playing);
            for (size_t i = 0; i < count; ++i) {
                const auto& event = input->midi[i];
                if ((event.status & 0xf0) == 0x90 && event.a < noteCount)
                    held[event.status & 15][event.a] = true;
            }
            reset(false);
            return;
        }
        if (!render(frames, context.framePosition, context.playing)) return;
        if (output.left) std::copy_n(left.data(), frames, output.left);
        if (output.right) std::copy_n(right.data(), frames, output.right);
    }

    void reset(bool removed) noexcept {
        if (!processing) return;
        beginBlock();
        for (int channel = 0; channel < midiChannels; ++channel) {
            releasePedals(channel, 0);
            releaseNotes(channel, 0);
            if (bent[size_t(channel)]) addControl(channel, vst::kPitchBend, 8192. / 16383., 0);
            if (pressured[size_t(channel)]) addControl(channel, vst::kAfterTouch, 0, 0);
        }
        bent = {}; pressured = {};
        if (!removed && (events->getEventCount() || changes->getParameterCount())) render(1, 0, false);
        processor->setProcessing(false);
        processing = !removed;
        if (processing) processor->setProcessing(true);
    }
};
}
