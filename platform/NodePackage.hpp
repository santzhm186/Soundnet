#pragma once
#include "NodeDescriptor.hpp"
#include <cstddef>
#define SOUNDNET_STRINGIFY_INNER(x) #x
#define SOUNDNET_STRINGIFY(x) SOUNDNET_STRINGIFY_INNER(x)
namespace tri {
inline constexpr unsigned nodePackageABI=2;
// Package code is only ABI-compatible within the same platform/toolchain
// contract. A Windows DLL must never be accepted as a macOS libc++ package.
#if defined(_WIN32)
#  if defined(_MSC_VER)
inline constexpr const char* nodeABITag="Soundnet-SDK2-Windows-MSVC" SOUNDNET_STRINGIFY(_MSC_VER);
#  elif defined(__clang_major__)
inline constexpr const char* nodeABITag="Soundnet-SDK2-Windows-clang" SOUNDNET_STRINGIFY(__clang_major__);
#  else
inline constexpr const char* nodeABITag="Soundnet-SDK2-Windows-unknown-compiler";
#  endif
#elif defined(__APPLE__)
inline constexpr const char* nodeABITag="Soundnet-SDK2-macOS-libc++-clang" SOUNDNET_STRINGIFY(__clang_major__);
#elif defined(__clang_major__)
inline constexpr const char* nodeABITag="Soundnet-SDK2-Unix-libc++-clang" SOUNDNET_STRINGIFY(__clang_major__);
#else
inline constexpr const char* nodeABITag="Soundnet-SDK2-Unix-unknown-compiler";
#endif
// Only this symbol is located by name. Its version/layout are checked before
// invoking a module. C++ and Cocoa use the platform SDK's pinned ABI/toolchain.
struct NodePackageAPI {
    uint32_t size=sizeof(NodePackageAPI);
    uint32_t abi=nodePackageABI;
    uint32_t sdk=nodeSDKVersion;
    uint32_t descriptorSize=sizeof(NodeSpec);
    uint32_t moduleSize=sizeof(NodeModule);
    uint32_t configSize=sizeof(KernelConfig);
    uint32_t contextSize=sizeof(KernelContext);
    uint32_t editorContextSize=0;
    const char* abiTag=nodeABITag;
    const char* key=nullptr;
    NodeModule (*module)()=nullptr;
    void* editor=nullptr;
};
using NodePackageEntry=const NodePackageAPI*(*)();
}
