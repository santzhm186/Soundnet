#pragma once
#include "../../platform/NodeDescriptor.hpp"
#include <algorithm>
#include <array>
#include <filesystem>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace tri::nodes::vst3_instrument {
inline constexpr char nodeKey[] = "soundnet.vst3-instrument";
inline constexpr int typeID = nodeTypeID(nodeKey);
inline constexpr size_t stateChunkBytes = maxPortableTextBytes;
inline constexpr std::array<const char*, 3> stateKeys = {"state0", "state1", "state2"};
inline constexpr size_t stateLimit = stateChunkBytes / 4 * 3;
using Bytes = std::vector<uint8_t>;
namespace fs = std::filesystem;

inline bool validLocation(std::string_view location) {
    const auto colon = location.find(':');
    if (colon == location.npos || (location.substr(0, colon) != "user" && location.substr(0, colon) != "system"))
        return false;
    auto path = fs::path(location.substr(colon + 1));
    if (path.is_absolute() || path.extension() != ".vst3" || location.find('\0') != location.npos)
        return false;
    for (const auto& part : path)
        if (part == "." || part == ".." || part.empty()) return false;
    return true;
}

inline int hexDigit(char ch) {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    return -1;
}

struct Preset {
    Bytes component;
    Bytes controller;
};

inline constexpr std::string_view base64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

inline std::string encode(const Preset& preset) {
    if (preset.component.size() + preset.controller.size() + 4 > stateLimit)
        throw std::runtime_error("VST3 音色状态超过 12 MiB。");
    Bytes raw;
    const auto size = uint32_t(preset.component.size());
    for (int shift : {24, 16, 8, 0}) raw.push_back(uint8_t(size >> shift));
    raw.insert(raw.end(), preset.component.begin(), preset.component.end());
    raw.insert(raw.end(), preset.controller.begin(), preset.controller.end());
    std::string encoded;
    encoded.reserve((raw.size() + 2) / 3 * 4);
    for (size_t i = 0; i < raw.size(); i += 3) {
        const bool second = i + 1 < raw.size(), third = i + 2 < raw.size();
        const uint32_t word = (uint32_t(raw[i]) << 16) |
            (second ? uint32_t(raw[i + 1]) << 8 : 0) | (third ? raw[i + 2] : 0);
        encoded.push_back(base64[(word >> 18) & 63]);
        encoded.push_back(base64[(word >> 12) & 63]);
        encoded.push_back(second ? base64[(word >> 6) & 63] : '=');
        encoded.push_back(third ? base64[word & 63] : '=');
    }
    return encoded;
}

inline Preset decode(const KernelConfig& config) {
    std::string encoded;
    for (size_t i = 0; i < stateKeys.size(); ++i) {
        const auto& chunk = config.text(stateKeys[i]);
        if (chunk.size() > stateChunkBytes - encoded.size() ||
            (i > 0 && !chunk.empty() && config.text(stateKeys[i - 1]).size() != 256 * 1024))
            throw std::runtime_error("VST3 音色状态无效。");
        encoded += chunk;
    }
    if (encoded.empty()) return {};
    Bytes raw;
    raw.reserve(encoded.size() / 4 * 3);
    for (size_t i = 0; i < encoded.size(); i += 4) {
        unsigned word = 0;
        size_t count = 0;
        for (; count < 4 && i + count < encoded.size(); ++count) {
            const auto value = base64.find(encoded[i + count]);
            if (value == base64.npos) break;
            word = (word << 6) | unsigned(value);
        }
        if (i + 4 > encoded.size() || count < 2 ||
            (count != 4 && (i + 4 != encoded.size() || encoded.find_first_not_of('=', i + count) != encoded.npos)))
            throw std::runtime_error("VST3 音色状态无效。");
        word <<= 6 * (4 - count);
        raw.push_back(uint8_t(word >> 16));
        if (count >= 3) raw.push_back(uint8_t(word >> 8));
        if (count == 4) raw.push_back(uint8_t(word));
    }
    if (raw.size() < 4) throw std::runtime_error("VST3 音色状态无效。");
    const uint32_t size = (uint32_t(raw[0]) << 24) | (uint32_t(raw[1]) << 16) |
        (uint32_t(raw[2]) << 8) | raw[3];
    if (size > raw.size() - 4) throw std::runtime_error("VST3 音色状态无效。");
    return {Bytes(raw.begin() + 4, raw.begin() + 4 + size), Bytes(raw.begin() + 4 + size, raw.end())};
}

inline bool validate(const KernelConfig& config, std::string& why) {
    const auto& location = config.text("bundle");
    const auto& cid = config.text("class");
    if (location.empty() ? !cid.empty() :
        (!validLocation(location) || cid.size() != 32 ||
         !std::all_of(cid.begin(), cid.end(), [](char ch) { return hexDigit(ch) >= 0; }))) {
        why = "VST3 插件标识无效。";
        return false;
    }
    try {
        if (location.empty() && std::any_of(stateKeys.begin(), stateKeys.end(), [&](auto key) {
            return !config.text(key).empty();
        })) throw std::runtime_error("VST3 音色状态无效。");
        decode(config);
    } catch (const std::runtime_error& error) {
        why = error.what();
        return false;
    }
    return true;
}
}
