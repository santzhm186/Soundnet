#pragma once
#include <string>
#include <string_view>

namespace tri::utf8 {

inline bool isValidUtf8(std::string_view value,std::string* why=nullptr) {
    auto fail=[&](const char* message) {
        if(why)*why=message;
        return false;
    };
    for(size_t i=0;i<value.size();) {
        const unsigned char first=static_cast<unsigned char>(value[i]);
        if(first<=0x7f) {++i;continue;}
        if(first>=0xc2 && first<=0xdf) {
            if(i+1>=value.size())return fail("invalid UTF-8 sequence");
            const unsigned char second=static_cast<unsigned char>(value[i+1]);
            if(second<0x80 || second>0xbf)return fail("invalid UTF-8 sequence");
            i+=2;continue;
        }
        if(first>=0xe0 && first<=0xef) {
            if(i+2>=value.size())return fail("invalid UTF-8 sequence");
            const unsigned char second=static_cast<unsigned char>(value[i+1]);
            const unsigned char third=static_cast<unsigned char>(value[i+2]);
            if(third<0x80 || third>0xbf ||
               (first==0xe0 && second<0xa0) ||
               (first==0xed && second>0x9f) || second<0x80 || second>0xbf)
                return fail("invalid UTF-8 sequence");
            i+=3;continue;
        }
        if(first>=0xf0 && first<=0xf4) {
            if(i+3>=value.size())return fail("invalid UTF-8 sequence");
            const unsigned char second=static_cast<unsigned char>(value[i+1]);
            const unsigned char third=static_cast<unsigned char>(value[i+2]);
            const unsigned char fourth=static_cast<unsigned char>(value[i+3]);
            if(third<0x80 || third>0xbf || fourth<0x80 || fourth>0xbf ||
               second<0x80 || second>0xbf ||
               (first==0xf0 && second<0x90) ||
               (first==0xf4 && second>0x8f))
                return fail("invalid UTF-8 sequence");
            i+=4;continue;
        }
        return fail("invalid UTF-8 sequence");
    }
    return true;
}

} // namespace tri::utf8
