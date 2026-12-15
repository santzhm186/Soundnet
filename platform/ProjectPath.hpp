#pragma once
// Portable filesystem primitives for the v6 project adapter. Asset references
// are UTF-8, forward-slash, relative paths inside the project root.
#include "Utf8.hpp"
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>
#ifdef _WIN32
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#  include <io.h>
#endif

namespace tri::projectpath {

// Apply Windows name restrictions on every platform so a moved project keeps
// referring to the same files. Win32 normalizes trailing dots/spaces and treats
// device names as special even when followed by a file extension.
inline bool safeComponent(std::string_view component) {
    if(component.empty() || component.back()=='.' || component.back()==' ')return false;
    for(unsigned char c:component)
        if(c<0x20 || std::string_view("<>:\"/\\|?*").find(char(c))!=std::string_view::npos)return false;
    auto stem=component.substr(0,component.find('.'));
    while(!stem.empty() && stem.back()==' ')stem.remove_suffix(1);
    if(stem.size()>7)return true;
    std::string name(stem);
    for(char& c:name)if(c>='a'&&c<='z')c=char(c-'a'+'A');
    if(name=="CON" || name=="PRN" || name=="AUX" || name=="NUL" ||
       name=="CONIN$" || name=="CONOUT$")return false;
    if(name.compare(0,3,"COM")==0 || name.compare(0,3,"LPT")==0) {
        const auto suffix=name.substr(3);
        if((suffix.size()==1 && suffix[0]>='1' && suffix[0]<='9') ||
           suffix=="¹" || suffix=="²" || suffix=="³")return false;
    }
    return true;
}

inline bool safeRelative(std::string_view value,std::string* why=nullptr) {
    if(why)why->clear();
    if(value.empty()||value.size()>4096||!utf8::isValidUtf8(value)) {
        if(why)*why="工程素材引用必须是有效的 UTF-8 相对路径。";
        return false;
    }
    while(true) {
        const size_t slash=value.find('/');
        if(!safeComponent(value.substr(0,slash))) {
            if(why)*why="工程素材引用含非法路径段或设备名称。";
            return false;
        }
        if(slash==std::string_view::npos)return true;
        value.remove_prefix(slash+1);
    }
}

inline std::filesystem::path utf8Path(std::string_view value) {
    return std::filesystem::u8path(value.begin(),value.end());
}

inline std::filesystem::path resolve(const std::filesystem::path& projectRoot,
                                     std::string_view relative,std::string* why=nullptr) {
    if(!safeRelative(relative,why))return {};
    std::error_code error;
    const auto root=std::filesystem::weakly_canonical(projectRoot,error);
    if(error || root.empty()) {if(why)*why="无法解析工程根目录。";return {};}
    const auto candidate=std::filesystem::weakly_canonical(root/utf8Path(relative),error);
    if(error) {if(why)*why="无法解析工程素材路径。";return {};}
    // Compare canonical components, including the volume root. A symlink into
    // a similarly named sibling must not satisfy a text prefix comparison.
    auto part=candidate.begin();
    for(const auto& expected:root) {
        if(expected.empty())continue;
        if(part==candidate.end()||*part!=expected) {
            if(why)*why="工程素材引用越过工程根目录。";
            return {};
        }
        ++part;
    }
    if(part==candidate.end()) {if(why)*why="工程素材不能指向工程根目录。";return {};}
    return candidate;
}

namespace detail {
inline bool writeFile(const std::filesystem::path& target,const void* data,size_t size,
                      std::string& why) {
    why.clear();
    std::error_code error;
    if(!target.has_filename()||target.native().find(std::filesystem::path::value_type{})!=std::string::npos) {
        why="工程目标文件无效。";return false;
    }
    const auto parent=target.parent_path();
    if(!parent.empty())std::filesystem::create_directories(parent,error);
    if(error) {why="无法创建工程目录："+error.message();return false;}

    // An ASCII temporary basename avoids converting a non-ASCII filename via
    // the current Windows code page and works even for long project names.
    static std::atomic<uint64_t> serial{0};
    const auto now=std::chrono::steady_clock::now().time_since_epoch().count();
    const auto temporary=parent/(".soundnet-"+std::to_string(now)+"-"+
        std::to_string(serial.fetch_add(1,std::memory_order_relaxed))+".tmp");
    // Exclusive create prevents clobbering a file owned by another writer.
#ifdef _WIN32
    std::FILE* output=nullptr;
    if(_wfopen_s(&output,temporary.c_str(),L"wbx")!=0)output=nullptr;
#else
    std::FILE* output=std::fopen(temporary.c_str(),"wbx");
#endif
    if(!output) {why="无法创建工程临时文件。";return false;}
    bool written=(size==0 || std::fwrite(data,1,size,output)==size) && std::fflush(output)==0;
#ifdef _WIN32
    if(written)written=_commit(_fileno(output))==0;
#endif
    if(std::fclose(output)!=0 || !written) {
        why="写入工程临时文件失败。";
        std::filesystem::remove(temporary,error);return false;
    }
#ifdef _WIN32
    if(!MoveFileExW(temporary.c_str(),target.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)) {
        const auto code=GetLastError();
        why="无法原子替换工程文件（Windows 错误 "+std::to_string(code)+"）。";
        std::filesystem::remove(temporary,error);return false;
    }
#else
    std::filesystem::rename(temporary,target,error);
    if(error) {
        why="无法原子替换工程文件："+error.message();
        std::filesystem::remove(temporary,error);return false;
    }
#endif
    return true;
}
} // namespace detail

inline bool atomicWrite(const std::filesystem::path& target,const std::vector<uint8_t>& bytes,
                        std::string& why) {
    return detail::writeFile(target,bytes.data(),bytes.size(),why);
}

inline bool atomicWriteText(const std::filesystem::path& target,std::string_view text,
                            std::string& why) {
    return detail::writeFile(target,text.data(),text.size(),why);
}

} // namespace tri::projectpath
