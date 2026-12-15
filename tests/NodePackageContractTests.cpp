#include "../platform/NodePackage.hpp"
#include <cassert>
#include <cstdio>
#include <cstring>

int main() {
    tri::NodePackageAPI api;
    assert(api.size==sizeof(tri::NodePackageAPI));
    assert(api.abi==tri::nodePackageABI);
    assert(api.sdk==tri::nodeSDKVersion);
    assert(api.abiTag&&*api.abiTag);
#ifdef _WIN32
    assert(std::strstr(api.abiTag,"Windows")!=nullptr);
#else
    assert(std::strstr(api.abiTag,"macOS")!=nullptr || std::strstr(api.abiTag,"Unix")!=nullptr);
#endif
    puts("PASS: node package ABI is platform/toolchain qualified");
}
