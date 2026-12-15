#include "../platform/ProjectPath.hpp"
#include <cassert>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

int main() {
    using namespace tri::projectpath;
    namespace fs=std::filesystem;
    std::string why;
    assert(safeRelative("Song.assets/sample.wav",&why));
    assert(safeRelative("编曲 1.assets/钢琴 🎹.wav",&why));
    for(const std::string value:{"", "../escape.wav", "a/../escape.wav", "a\\escape.wav",
                                  "C:/escape.wav", "/absolute.wav", "a//b.wav", "a/./b.wav",
                                  "a:stream.wav", "x/.. /clip", "x/name.", "AUX.wav",
                                  "x/CoM1.mid", "x/nul .txt", "x/CONOUT$", "x/a?.wav",
                                  "x/.hidden/","x/\xC0\x80", "x/\xED\xA0\x80"})
        assert(!safeRelative(value,&why)&&!why.empty());
    assert(!safeRelative(std::string("a\0b",3),&why));

    const auto root=fs::temp_directory_path()/("soundnet-path-"+std::to_string(
        std::chrono::steady_clock::now().time_since_epoch().count()));
    std::error_code error;
    assert(fs::create_directory(root,error));
    assert(fs::create_directory(root/"Song.assets",error));
    const auto canonicalRoot=fs::canonical(root);
    assert(resolve(root,"Song.assets/sample.wav",&why).parent_path()==canonicalRoot/"Song.assets");
    assert(resolve(root,"../outside.wav",&why).empty());
    assert(resolve(root,"Song.assets\\outside.wav",&why).empty());
    assert(resolve(root,"编曲 1.assets/钢琴 🎹.wav",&why)==canonicalRoot/utf8Path("编曲 1.assets/钢琴 🎹.wav"));
    assert(resolve(canonicalRoot.root_path(),"folder/file.wav",&why)==canonicalRoot.root_path()/"folder"/"file.wav");

    // Creating a directory link may require Windows Developer Mode.
    fs::create_directory_symlink(root.parent_path(),root/"link",error);
    if(!error)assert(resolve(root,"link/escape.wav",&why).empty());

    const auto manifest=root/utf8Path("编曲 🎹.json");
    assert(atomicWriteText(manifest,"first",why));
    assert(atomicWriteText(manifest,"{\"version\":6}\n",why));
    assert(!atomicWriteText(root/"Song.assets","cannot replace a directory",why));
    assert(fs::is_directory(root/"Song.assets"));
    for(const auto& entry:fs::directory_iterator(root))assert(entry.path().extension()!=".tmp");
    std::ifstream input(manifest,std::ios::binary);
    std::string text((std::istreambuf_iterator<char>(input)),std::istreambuf_iterator<char>());
    assert(text=="{\"version\":6}\n");
    input.close();
    const std::vector<uint8_t> bytes={0,1,2,255};
    assert(atomicWrite(root/"Song.assets"/"clip.mid",bytes,why));
    std::ifstream asset(root/"Song.assets"/"clip.mid",std::ios::binary);
    std::vector<uint8_t> read((std::istreambuf_iterator<char>(asset)),std::istreambuf_iterator<char>());
    assert(read==bytes);
    asset.close();
    fs::remove_all(root,error);
    assert(!error);
    puts("PASS: UTF-8 relative project paths, traversal checks and atomic replacement");
}
