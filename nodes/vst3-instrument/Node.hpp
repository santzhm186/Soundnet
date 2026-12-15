#pragma once
#include "../../platform/NodeDescriptor.hpp"
#include "Kernel.hpp"
// soundnet-module: soundnet.vst3-instrument
// soundnet-platform: macos

namespace tri::nodes::vst3_instrument {
inline NodeModule module() {
    NodeSpec spec{nodeKey, typeID, "VST3 音源", "发声", 1, 1, true, true,
        CapStream | CapBypassable, TimeMode::Stream, 0,
        {detail::pin("notes", "音符", Signal::Midi, RoleMain, 0)},
        {detail::pout("audio", "音频", Signal::Audio, RoleMain)}};
    spec.texts = {
        {"bundle", "VST3 插件包", "", 4096, false, true, true},
        {"class", "VST3 音源类别", "", 32, false, true, true},
        {"name", "VST3 音源名", "", 256, false, true, true}
    };
    for (size_t i = 0; i < stateKeys.size(); ++i)
        spec.texts.push_back({stateKeys[i], "VST3 音色状态", "", i == 0 ? stateChunkBytes : 256 * 1024,
            false, true, true, "vst3state"});
    spec.validateConfig = validate;
    spec.kernelFactory = create;
    return {std::move(spec), {}, {
        {"VST3 音源", "VST3 Instrument"}, {"发声", "Sound Sources"}, {"音符", "Notes"}, {"音频", "Audio"},
        {"选择 VST3…", "Choose VST3…"}, {"编辑音色…", "Edit Sound…"},
        {"尚未选择音源。", "No instrument selected."},
        {"在 VST3 安装目录中找不到插件。", "Plug-in not found in the VST3 installation folders."},
        {"选择已安装的 VST3 插件", "Choose an installed VST3 plug-in"},
        {"未找到已安装的 VST3 插件。", "No installed VST3 plug-ins found."},
        {"选择音源类别", "Choose an instrument class"},
        {"此插件没有可用的 VST3 音源类别。", "This plug-in has no available VST3 instrument class."},
        {"选择", "Choose"}, {"取消", "Cancel"}, {"好", "OK"}, {"用户", "User"}, {"系统", "System"},
        {"应用音色", "Apply Sound"}, {"音色将在应用后通过工程的 MIDI 连线发声。",
            "After applying, use the project's MIDI connection to hear the sound."},
        {"该音源没有可用的 macOS 原生编辑器。", "The instrument does not provide a usable native macOS editor."},
        {"此节点已改变，音色未应用。", "The node has changed. Sound changes were discarded."},
        {"VST3 音色状态超过 12 MiB。", "The VST3 sound state exceeds 12 MiB."},
        {"VST3 音色状态无效。", "The VST3 sound state is invalid."},
        {"VST3 插件标识无效。", "The VST3 plug-in identifier is invalid."},
        {"无法使用 macOS 的插件加载接口。", "The macOS plug-in loader is unavailable."},
        {"无法读取 VST3 插件包。", "The VST3 bundle could not be read."},
        {"无法加载 VST3 插件。", "The VST3 plug-in could not be loaded."},
        {"VST3 插件入口无效。", "The VST3 bundle entry point is invalid."},
        {"VST3 插件工厂不可用。", "The VST3 plug-in factory is unavailable."},
        {"找不到该 VST3 音源类别。", "The VST3 instrument class could not be found."},
        {"无法初始化 VST3 音源。", "The VST3 instrument could not be initialized."},
        {"该 VST3 音源需要 Soundnet 未提供的音频处理格式。", "The instrument requires an unsupported audio format."},
        {"VST3 音源无法恢复已保存的音色。", "The VST3 instrument could not restore the saved sound."},
        {"VST3 编辑器无法恢复已保存的状态。", "The VST3 editor could not restore the saved state."},
        {"VST3 音源无法保存当前音色。", "The VST3 instrument could not save the current sound."},
        {"该插件必须提供 MIDI 输入和单声道或立体声输出。", "The plug-in must provide MIDI input and mono or stereo output."},
        {"无法设置 VST3 音源的采样率或处理块。", "The VST3 instrument rejected the sample rate or block size."},
        {"无法启用 VST3 音源。", "The VST3 instrument could not be activated."},
        {"VST3 总线数量无效。", "The VST3 bus count is invalid."},
        {"VST3 音频总线数量无效。", "The VST3 audio bus count is invalid."},
        {"VST3 音频总线布局无效。", "The VST3 audio bus layout is invalid."},
        {"无法启用 VST3 主音频输出。", "The VST3 main audio output could not be enabled."},
        {"VST3 处理设置无效。", "The VST3 processing settings are invalid."},
        {"VST3 音源无法开始处理。", "The VST3 instrument could not start processing."}
    }};
}
}
