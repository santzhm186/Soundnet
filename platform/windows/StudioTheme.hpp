#pragma once
// Shared design tokens and GDI+ surface helpers for Soundnet Studio (Windows).
// All colors, tonal steps, and stage accents derive from one unified satin
// pewter-slate, deep mahogany, and burnished antique-brass studio palette.

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string_view>

namespace Gdiplus {
using std::max;
using std::min;
}
#include <objidl.h>
#include <gdiplus.h>

#include "../NodeDescriptor.hpp"
#include "../NodeSpec.hpp"
#include "../../ui/CanvasZones.hpp"

namespace tri::win32::theme {

struct Rgb {
    uint8_t r;
    uint8_t g;
    uint8_t b;
};

constexpr Rgb hex(uint32_t value) noexcept {
    return {
        static_cast<uint8_t>((value >> 16) & 0xFFu),
        static_cast<uint8_t>((value >> 8) & 0xFFu),
        static_cast<uint8_t>(value & 0xFFu)
    };
}

constexpr COLORREF colorRef(Rgb c) noexcept {
    return RGB(c.r, c.g, c.b);
}

inline Gdiplus::Color gdip(Rgb c, uint8_t alpha = 255) noexcept {
    return Gdiplus::Color(alpha, c.r, c.g, c.b);
}

constexpr Rgb blend(Rgb a, Rgb b, double t) noexcept {
    const double u = t < 0.0 ? 0.0 : (t > 1.0 ? 1.0 : t);
    const auto mix = [u](uint8_t x, uint8_t y) -> uint8_t {
        return static_cast<uint8_t>(x + (y - x) * u + 0.5);
    };
    return {mix(a.r, b.r), mix(a.g, b.g), mix(a.b, b.b)};
}

// ---------------------------------------------------------------------------
// Core palette tokens: layered depth planes (Far Canvas -> Mid Chassis ->
// Fore Sculpted Pewter Cards & Luminous Signal Accents)
// ---------------------------------------------------------------------------
inline constexpr Rgb kBgCanvas          = hex(0x3C2424); // Deep mahogany studio anchor
inline constexpr Rgb kBgCanvasDeep      = hex(0x2F2222); // Grounded studio backdrop
inline constexpr Rgb kBgSurface         = hex(0x4C3920); // Warm bronze active surface
inline constexpr Rgb kBgTitleBar        = hex(0x363230); // Brushed dark pewter caption
inline constexpr Rgb kBgToolbarTop      = hex(0x55514D); // Brushed pewter upper deck
inline constexpr Rgb kBgToolbarBottom   = hex(0x423E3B); // Brushed pewter lower deck
inline constexpr Rgb kBgSidebar         = hex(0x413D3A); // Satin slate-pewter sidebar
inline constexpr Rgb kBgSidebarAlt      = hex(0x474340); // Subtle alternating row tint
inline constexpr Rgb kBgPanelCard       = hex(0x514C48); // Elevated inspector module card
inline constexpr Rgb kBgInput           = hex(0x2B2726); // Recessed editable input well
inline constexpr Rgb kBgInputReadOnly   = hex(0x383432); // Recessed read-only field
inline constexpr Rgb kBgStatusBar       = hex(0x34302E); // Bottom studio telemetry rail
inline constexpr Rgb kBgTransportWell   = hex(0x2D2827); // Recessed metallic transport bay

// Sculpted satin hardware buttons & elevated foreground node cards
inline constexpr Rgb kButtonTop         = hex(0x66625E);
inline constexpr Rgb kButtonBottom      = hex(0x524E4B);
inline constexpr Rgb kButtonHoverTop    = hex(0x76716C);
inline constexpr Rgb kButtonHoverBottom = hex(0x615C58);
inline constexpr Rgb kButtonPress       = hex(0x44403D);
inline constexpr Rgb kButtonDisabled    = hex(0x484441);

inline constexpr Rgb kCardTop           = hex(0x68635E); // Lifted satin aluminum-pewter top
inline constexpr Rgb kCardBottom        = hex(0x504B47); // Satin pewter lower face
inline constexpr Rgb kCardHeader        = hex(0x736E69); // Distinct machined header band
inline constexpr Rgb kCardSelectedTop   = hex(0x725E48); // Illuminated antique-bronze selected
inline constexpr Rgb kCardSelectedBot   = hex(0x554636); // Warm grounded selected base
inline constexpr Rgb kCardMissingTop    = hex(0x5E3C39);
inline constexpr Rgb kCardMissingBot    = hex(0x472D2B);

// Borders, hairlines, and satin metallic specular highlights
inline constexpr Rgb kBorderMuted       = hex(0x7B7572);
inline constexpr Rgb kBorderSubtle      = hex(0x5C5855);
inline constexpr Rgb kBorderMetal       = hex(0xA19E9B);
inline constexpr Rgb kHighlightSheen    = hex(0xC0BDB9);
inline constexpr Rgb kShadowDeep        = hex(0x160F0F);

// Typography ink (contrast-safe on dark & mid-satin studio surfaces)
inline constexpr Rgb kTextPrimary       = hex(0xEBE1D5); // Warm ivory parchment
inline constexpr Rgb kTextBright        = hex(0xF4F0EC); // High-clarity ivory heading
inline constexpr Rgb kTextMuted         = hex(0xC8C5B3); // Lifted sage-linen secondary
inline constexpr Rgb kTextSubtle        = hex(0xA8A594); // Warm stone tertiary metadata
inline constexpr Rgb kTextDisabled      = hex(0x88837F); // Disabled control ink

// Semantic accents & signal colors
inline constexpr Rgb kAccentPrimary     = hex(0xCEA773); // Burnished antique brass
inline constexpr Rgb kAccentBright      = hex(0xE6C7A1); // Warm champagne highlight
inline constexpr Rgb kAccentSecondary   = hex(0xD59A9A); // Dusty rose-copper
inline constexpr Rgb kSignalOk          = hex(0x92B48A); // Sage moss (Audio / Playing)
inline constexpr Rgb kSignalWarn        = hex(0xCCA775); // Warm amber (MIDI / Unsaved)
inline constexpr Rgb kSignalDanger      = hex(0xDD9B8B); // Terracotta coral (Trigger / Panic)
inline constexpr Rgb kSignalClock       = hex(0x9CB4CC); // Cool slate-mist (Timecode / Effects)
inline constexpr Rgb kSignalMistLight   = hex(0xB4CCCC); // Pale cool studio ambient wash

// Four softly blended canvas stage zones (balanced warm-cool tonal span)
inline constexpr std::array<Rgb, soundnet::canvas::stageCount> kStageBandBase = {{
    hex(0x4D392A), // Stage::Notes   — warm walnut bronze
    hex(0x442C2D), // Stage::Sources — signature mahogany plum
    hex(0x31454C), // Stage::Effects — cool slate-mist shadow
    hex(0x3B4636)  // Stage::Output  — weathered olive-sage
}};

inline constexpr std::array<Rgb, soundnet::canvas::stageCount> kStageAccent = {{
    kAccentBright,    // 音符源区
    kAccentSecondary, // 音源区
    kSignalMistLight, // 效果区
    kSignalOk         // 输出区
}};

inline constexpr std::array<const wchar_t*, soundnet::canvas::stageCount> kStageTitle = {{
    L"音符源区",
    L"音源区",
    L"效果区",
    L"输出区"
}};

// ---------------------------------------------------------------------------
// Descriptor-driven stage, category, and signal mapping (no per-node branches)
// ---------------------------------------------------------------------------
inline bool isMediaPort(const tri::PortSpec& port) noexcept {
    return port.signal == tri::Signal::Midi || port.signal == tri::Signal::Audio;
}

inline bool isFixedAudioClip(const tri::NodeSpec& spec) noexcept {
    return spec.assetKind && std::strcmp(spec.assetKind, "audio") == 0 &&
           spec.timeMode == tri::TimeMode::Timed && !(spec.capabilities & tri::CapTask) &&
           std::none_of(spec.inputs.begin(), spec.inputs.end(), isMediaPort);
}

inline soundnet::canvas::Stage canvasStage(int type) noexcept {
    using soundnet::canvas::Stage;
    const auto* spec = tri::nodeSpec(type);
    if (!spec || spec->environmentRole != tri::EnvironmentRole::None) return Stage::Free;
    if (spec->capabilities & tri::CapOutputSink) return Stage::Output;
    const std::string_view category = spec->category ? spec->category : "";
    if (category == "音符" || isFixedAudioClip(*spec)) return Stage::Notes;
    if (category == "发声") return Stage::Sources;
    if (category == "声音处理") return Stage::Effects;
    if (category == "走带与控制") return Stage::Free;

    const bool mediaIn = std::any_of(spec->inputs.begin(), spec->inputs.end(), isMediaPort);
    if (std::any_of(spec->inputs.begin(), spec->inputs.end(),
                    [](const auto& port) { return port.role == tri::RoleOutput; }))
        return Stage::Output;
    if (category == "工程与 I/O" || category == "输入" || category == "输出") {
        if (mediaIn && category != "输入") return Stage::Output;
        if (!mediaIn && std::any_of(spec->outputs.begin(), spec->outputs.end(), isMediaPort) &&
            !spec->assetKind && !(spec->capabilities & tri::CapTask))
            return Stage::Notes;
    }
    if (std::any_of(spec->outputs.begin(), spec->outputs.end(),
                    [](const auto& port) { return port.signal == tri::Signal::Audio; })) {
        return std::any_of(spec->inputs.begin(), spec->inputs.end(),
                           [](const auto& port) { return port.signal == tri::Signal::Audio; })
                   ? Stage::Effects
                   : Stage::Sources;
    }
    if (std::any_of(spec->outputs.begin(), spec->outputs.end(),
                    [](const auto& port) { return port.signal == tri::Signal::Midi; }))
        return Stage::Notes;
    return Stage::Free;
}

inline Rgb signalColor(tri::Signal signal) noexcept {
    switch (signal) {
        case tri::Signal::Audio:   return kSignalOk;
        case tri::Signal::Midi:    return kAccentBright;
        case tri::Signal::Trigger: return kSignalDanger;
        case tri::Signal::Clock:   return kSignalClock;
        default:                   return kTextMuted;
    }
}

inline Rgb categoryAccent(const char* category) noexcept {
    if (!category) return kTextMuted;
    const std::string_view cat(category);
    if (cat == "音符") return kAccentPrimary;
    if (cat == "发声") return kAccentSecondary;
    if (cat == "声音处理") return kSignalClock;
    if (cat == "走带与控制") return kAccentBright;
    if (cat == "工程与 I/O") return kSignalOk;
    return kBorderMetal;
}

inline const wchar_t* shortCategoryTag(const char* category) noexcept {
    if (!category) return L"节点";
    const std::string_view cat(category);
    if (cat == "音符") return L"音符";
    if (cat == "发声") return L"发声";
    if (cat == "声音处理") return L"处理";
    if (cat == "走带与控制") return L"控制";
    if (cat == "工程与 I/O") return L"I/O";
    return L"其他";
}

inline int categorySortOrder(const char* category) noexcept {
    if (!category) return 9;
    const std::string_view cat(category);
    if (cat == "音符") return 0;
    if (cat == "发声") return 1;
    if (cat == "声音处理") return 2;
    if (cat == "走带与控制") return 3;
    if (cat == "工程与 I/O") return 4;
    return 5;
}

inline Rgb nodeAccent(const tri::NodeSpec* spec) noexcept {
    if (!spec) return kSignalDanger;
    if (spec->environmentRole == tri::EnvironmentRole::Timecode) return kSignalClock;
    if (spec->environmentRole == tri::EnvironmentRole::ProjectSettings) return kHighlightSheen;
    const auto stage = canvasStage(spec->type);
    if (stage != soundnet::canvas::Stage::Free) return kStageAccent[int(stage)];
    return categoryAccent(spec->category);
}

// ---------------------------------------------------------------------------
// GDI+ geometry helpers
// ---------------------------------------------------------------------------
inline void addRoundedRect(Gdiplus::GraphicsPath& path, float x, float y, float w, float h, float radius) {
    const float r = std::max(0.0f, std::min(radius, std::min(w, h) * 0.5f));
    if (r <= 0.5f) {
        path.AddRectangle(Gdiplus::RectF(x, y, w, h));
        return;
    }
    const float d = r * 2.0f;
    path.AddArc(x, y, d, d, 180.0f, 90.0f);
    path.AddArc(x + w - d, y, d, d, 270.0f, 90.0f);
    path.AddArc(x + w - d, y + h - d, d, d, 0.0f, 90.0f);
    path.AddArc(x, y + h - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
}

inline void fillRoundedRect(Gdiplus::Graphics& g, float x, float y, float w, float h, float r,
                            const Gdiplus::Brush& brush) {
    Gdiplus::GraphicsPath path;
    addRoundedRect(path, x, y, w, h, r);
    g.FillPath(&brush, &path);
}

inline void strokeRoundedRect(Gdiplus::Graphics& g, float x, float y, float w, float h, float r,
                              const Gdiplus::Pen& pen) {
    Gdiplus::GraphicsPath path;
    addRoundedRect(path, x, y, w, h, r);
    g.DrawPath(&pen, &path);
}

inline void addTopRoundedRect(Gdiplus::GraphicsPath& path, float x, float y, float w, float h, float radius) {
    const float r = std::max(0.0f, std::min(radius, std::min(w * 0.5f, h)));
    if (r <= 0.5f) {
        path.AddRectangle(Gdiplus::RectF(x, y, w, h));
        return;
    }
    const float d = r * 2.0f;
    path.AddArc(x, y, d, d, 180.0f, 90.0f);
    path.AddArc(x + w - d, y, d, d, 270.0f, 90.0f);
    path.AddLine(x + w, y + r, x + w, y + h);
    path.AddLine(x + w, y + h, x, y + h);
    path.CloseFigure();
}

} // namespace tri::win32::theme
#endif
