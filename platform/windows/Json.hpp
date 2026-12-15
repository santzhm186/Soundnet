#pragma once
// A deliberately small JSON value/parser/writer for the Windows project
// adapter. It accepts UTF-8 JSON only and keeps all input and output bounded;
// it is not intended to be a general-purpose JSON implementation.
#include "../Utf8.hpp"
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace tri::projectstore::json {

struct Limits {
    size_t maxBytes=64ull*1024*1024;
    size_t maxDepth=64;
    size_t maxStringBytes=4ull*1024*1024;
    size_t maxContainerEntries=1000000;
    size_t maxValues=1000000;
};

struct Value {
    enum class Type { Null, Boolean, Number, String, Array, Object };
    using Array=std::vector<Value>;
    using Object=std::map<std::string,Value>;

    Type type=Type::Null;
    bool booleanValue=false;
    double numberValue=0.0;
    std::string stringValue;
    Array arrayValue;
    Object objectValue;

    Value()=default;
    explicit Value(bool value):type(Type::Boolean),booleanValue(value) {}

    static Value null() { return Value{}; }
    static Value boolean(bool value) { return Value(value); }
    static Value number(double value) {
        Value result;result.type=Type::Number;result.numberValue=value;return result;
    }
    static Value string(std::string value) {
        Value result;result.type=Type::String;result.stringValue=std::move(value);return result;
    }
    static Value array() { Value result;result.type=Type::Array;return result; }
    static Value object() { Value result;result.type=Type::Object;return result; }

    bool is(Type wanted) const noexcept { return type==wanted; }
    bool isNull() const noexcept { return type==Type::Null; }
    bool isBoolean() const noexcept { return type==Type::Boolean; }
    bool isNumber() const noexcept { return type==Type::Number; }
    bool isString() const noexcept { return type==Type::String; }
    bool isArray() const noexcept { return type==Type::Array; }
    bool isObject() const noexcept { return type==Type::Object; }

    const Value* find(std::string_view key) const {
        if(type!=Type::Object)return nullptr;
        const auto found=objectValue.find(std::string(key));
        return found==objectValue.end()?nullptr:&found->second;
    }
    Value* find(std::string_view key) {
        if(type!=Type::Object)return nullptr;
        const auto found=objectValue.find(std::string(key));
        return found==objectValue.end()?nullptr:&found->second;
    }
};

using tri::utf8::isValidUtf8;

namespace detail {

inline void appendCodePoint(std::string& output,uint32_t codePoint) {
    if(codePoint<=0x7f) {
        output.push_back(static_cast<char>(codePoint));
    } else if(codePoint<=0x7ff) {
        output.push_back(static_cast<char>(0xc0|(codePoint>>6)));
        output.push_back(static_cast<char>(0x80|(codePoint&0x3f)));
    } else if(codePoint<=0xffff) {
        output.push_back(static_cast<char>(0xe0|(codePoint>>12)));
        output.push_back(static_cast<char>(0x80|((codePoint>>6)&0x3f)));
        output.push_back(static_cast<char>(0x80|(codePoint&0x3f)));
    } else {
        output.push_back(static_cast<char>(0xf0|(codePoint>>18)));
        output.push_back(static_cast<char>(0x80|((codePoint>>12)&0x3f)));
        output.push_back(static_cast<char>(0x80|((codePoint>>6)&0x3f)));
        output.push_back(static_cast<char>(0x80|(codePoint&0x3f)));
    }
}

class Parser {
    std::string_view input_;
    Limits limits_;
    size_t position_=0;
    size_t values_=0;
    std::string* why_=nullptr;

    bool fail(const char* message) {
        if(why_ && why_->empty())*why_=std::string(message)+" at byte "+std::to_string(position_);
        return false;
    }
    bool fail(std::string message) {
        if(why_ && why_->empty())*why_=std::move(message);
        return false;
    }
    void whitespace() {
        while(position_<input_.size()) {
            const char c=input_[position_];
            if(c==' '||c=='\t'||c=='\r'||c=='\n')++position_;
            else break;
        }
    }
    bool consume(char expected) {
        if(position_>=input_.size()||input_[position_]!=expected)return fail("expected JSON token");
        ++position_;return true;
    }
    static int hexDigit(char c) {
        if(c>='0'&&c<='9')return c-'0';
        if(c>='a'&&c<='f')return c-'a'+10;
        if(c>='A'&&c<='F')return c-'A'+10;
        return -1;
    }
    bool unicodeUnit(uint16_t& unit) {
        if(position_+4>input_.size())return fail("incomplete Unicode escape");
        uint16_t result=0;
        for(int i=0;i<4;++i) {
            const int digit=hexDigit(input_[position_++]);
            if(digit<0)return fail("invalid Unicode escape");
            result=uint16_t((result<<4)|uint16_t(digit));
        }
        unit=result;return true;
    }
    bool parseString(std::string& output) {
        output.clear();
        if(!consume('"'))return false;
        while(position_<input_.size()) {
            const unsigned char c=static_cast<unsigned char>(input_[position_++]);
            if(c=='"') {
                if(!isValidUtf8(output))return fail("invalid UTF-8 string");
                if(output.size()>limits_.maxStringBytes)return fail("JSON string exceeds size limit");
                return true;
            }
            if(c<0x20)return fail("control character in JSON string");
            if(c!='\\') {
                output.push_back(static_cast<char>(c));
            } else {
                if(position_>=input_.size())return fail("incomplete JSON escape");
                const char escape=input_[position_++];
                switch(escape) {
                    case '"':output.push_back('"');break;
                    case '\\':output.push_back('\\');break;
                    case '/':output.push_back('/');break;
                    case 'b':output.push_back('\b');break;
                    case 'f':output.push_back('\f');break;
                    case 'n':output.push_back('\n');break;
                    case 'r':output.push_back('\r');break;
                    case 't':output.push_back('\t');break;
                    case 'u': {
                        uint16_t unit=0;
                        if(!unicodeUnit(unit))return false;
                        uint32_t codePoint=unit;
                        if(unit>=0xd800 && unit<=0xdbff) {
                            if(position_+2>input_.size()||input_[position_]!='\\'||input_[position_+1]!='u')
                                return fail("unpaired UTF-16 surrogate");
                            position_+=2;
                            uint16_t low=0;
                            if(!unicodeUnit(low)||low<0xdc00||low>0xdfff)
                                return fail("invalid UTF-16 surrogate pair");
                            codePoint=0x10000u+((uint32_t(unit)-0xd800u)<<10)+(uint32_t(low)-0xdc00u);
                        } else if(unit>=0xdc00 && unit<=0xdfff) {
                            return fail("unpaired UTF-16 surrogate");
                        }
                        appendCodePoint(output,codePoint);
                        break;
                    }
                    default:return fail("unknown JSON escape");
                }
            }
            if(output.size()>limits_.maxStringBytes)return fail("JSON string exceeds size limit");
        }
        return fail("unterminated JSON string");
    }
    bool parseNumber(Value& output) {
        const size_t start=position_;
        if(position_<input_.size()&&input_[position_]=='-')++position_;
        if(position_>=input_.size())return fail("incomplete JSON number");
        if(input_[position_]=='0') {
            ++position_;
            if(position_<input_.size()&&input_[position_]>='0'&&input_[position_]<='9')
                return fail("leading zero in JSON number");
        } else if(input_[position_]>='1'&&input_[position_]<='9') {
            while(position_<input_.size()&&input_[position_]>='0'&&input_[position_]<='9')++position_;
        } else return fail("invalid JSON number");
        if(position_<input_.size()&&input_[position_]=='.') {
            ++position_;
            const size_t fractionStart=position_;
            while(position_<input_.size()&&input_[position_]>='0'&&input_[position_]<='9')++position_;
            if(position_==fractionStart)return fail("JSON number needs fraction digits");
        }
        if(position_<input_.size()&&(input_[position_]=='e'||input_[position_]=='E')) {
            ++position_;
            if(position_<input_.size()&&(input_[position_]=='+'||input_[position_]=='-'))++position_;
            const size_t exponentStart=position_;
            while(position_<input_.size()&&input_[position_]>='0'&&input_[position_]<='9')++position_;
            if(position_==exponentStart)return fail("JSON number needs exponent digits");
        }
        // The user's Windows locale may use a comma decimal separator.
        const char* end=input_.data()+position_;
        double value=0;
        const auto parsed=std::from_chars(input_.data()+start,end,value);
        if(parsed.ec!=std::errc{}||parsed.ptr!=end||!std::isfinite(value))
            return fail("JSON number is outside finite range");
        output=Value::number(value);return true;
    }
    bool parseValue(Value& output,size_t depth) {
        if(depth>limits_.maxDepth)return fail("JSON nesting exceeds depth limit");
        if(++values_>limits_.maxValues)return fail("JSON value count exceeds limit");
        whitespace();
        if(position_>=input_.size())return fail("unexpected end of JSON");
        switch(input_[position_]) {
            case 'n':
                if(input_.substr(position_,4)!="null")return fail("invalid JSON literal");
                position_+=4;output=Value::null();return true;
            case 't':
                if(input_.substr(position_,4)!="true")return fail("invalid JSON literal");
                position_+=4;output=Value::boolean(true);return true;
            case 'f':
                if(input_.substr(position_,5)!="false")return fail("invalid JSON literal");
                position_+=5;output=Value::boolean(false);return true;
            case '"': {
                std::string parsed;
                if(!parseString(parsed))return false;
                output=Value::string(std::move(parsed));return true;
            }
            case '[': {
                ++position_;output=Value::array();whitespace();
                if(position_<input_.size()&&input_[position_]==']'){++position_;return true;}
                while(true) {
                    if(output.arrayValue.size()>=limits_.maxContainerEntries)
                        return fail("JSON array exceeds entry limit");
                    Value item;
                    if(!parseValue(item,depth+1))return false;
                    output.arrayValue.push_back(std::move(item));
                    whitespace();
                    if(position_>=input_.size())return fail("unterminated JSON array");
                    if(input_[position_]==']'){++position_;return true;}
                    if(!consume(','))return false;
                    whitespace();
                }
            }
            case '{': {
                ++position_;output=Value::object();whitespace();
                if(position_<input_.size()&&input_[position_]=='}'){++position_;return true;}
                while(true) {
                    if(output.objectValue.size()>=limits_.maxContainerEntries)
                        return fail("JSON object exceeds entry limit");
                    std::string key;
                    if(!parseString(key))return false;
                    if(output.objectValue.find(key)!=output.objectValue.end())
                        return fail("duplicate JSON object key");
                    whitespace();
                    if(!consume(':'))return false;
                    Value item;
                    if(!parseValue(item,depth+1))return false;
                    output.objectValue.emplace(std::move(key),std::move(item));
                    whitespace();
                    if(position_>=input_.size())return fail("unterminated JSON object");
                    if(input_[position_]=='}'){++position_;return true;}
                    if(!consume(','))return false;
                    whitespace();
                }
            }
            default:
                if(input_[position_]=='-'||(input_[position_]>='0'&&input_[position_]<='9'))
                    return parseNumber(output);
                return fail("unexpected JSON character");
        }
    }

public:
    Parser(std::string_view input,Limits limits,std::string& why)
        :input_(input),limits_(limits),why_(&why) {}
    bool parse(Value& output) {
        if(input_.size()>limits_.maxBytes)return fail("JSON input exceeds size limit");
        if(input_.substr(0,3)=="\xef\xbb\xbf")position_=3; // Windows UTF-8 BOM
        whitespace();
        if(!parseValue(output,0))return false;
        whitespace();
        if(position_!=input_.size())return fail("trailing data after JSON value");
        return true;
    }
};

class Writer {
    const Limits limits_;
    std::string& output_;
    std::string* why_;
    size_t values_=0;

    bool fail(const char* message) {
        if(why_ && why_->empty())*why_=message;
        return false;
    }
    bool append(std::string_view value) {
        if(value.size()>limits_.maxBytes-output_.size())return fail("JSON output exceeds size limit");
        output_.append(value.data(),value.size());return true;
    }
    bool append(char value) {
        if(output_.size()>=limits_.maxBytes)return fail("JSON output exceeds size limit");
        output_.push_back(value);return true;
    }
    bool writeString(std::string_view value) {
        if(value.size()>limits_.maxStringBytes)return fail("JSON string exceeds size limit");
        if(!isValidUtf8(value))return fail("cannot write invalid UTF-8 string");
        if(!append('"'))return false;
        static constexpr char hex[]="0123456789abcdef";
        for(unsigned char c:value) {
            switch(c) {
                case '"':if(!append("\\\""))return false;break;
                case '\\':if(!append("\\\\"))return false;break;
                case '\b':if(!append("\\b"))return false;break;
                case '\f':if(!append("\\f"))return false;break;
                case '\n':if(!append("\\n"))return false;break;
                case '\r':if(!append("\\r"))return false;break;
                case '\t':if(!append("\\t"))return false;break;
                default:
                    if(c<0x20) {
                        char escaped[6]={'\\','u','0','0',hex[c>>4],hex[c&0xf]};
                        if(!append(std::string_view(escaped,sizeof(escaped))))return false;
                    } else if(!append(static_cast<char>(c)))return false;
                    break;
            }
        }
        return append('"');
    }
    bool writeValue(const Value& value,size_t depth) {
        if(depth>limits_.maxDepth)return fail("JSON nesting exceeds depth limit");
        if(++values_>limits_.maxValues)return fail("JSON value count exceeds limit");
        switch(value.type) {
            case Value::Type::Null:return append("null");
            case Value::Type::Boolean:return append(value.booleanValue?"true":"false");
            case Value::Type::Number: {
                if(!std::isfinite(value.numberValue))return fail("cannot write non-finite JSON number");
                char number[48];
                const auto formatted=std::to_chars(number,number+sizeof(number),value.numberValue);
                if(formatted.ec!=std::errc{})return fail("cannot format JSON number");
                return append(std::string_view(number,static_cast<size_t>(formatted.ptr-number)));
            }
            case Value::Type::String:return writeString(value.stringValue);
            case Value::Type::Array:
                if(!append('['))return false;
                for(size_t i=0;i<value.arrayValue.size();++i) {
                    if(i&&!append(','))return false;
                    if(!writeValue(value.arrayValue[i],depth+1))return false;
                }
                return append(']');
            case Value::Type::Object:
                if(!append('{'))return false;
                for(auto it=value.objectValue.begin();it!=value.objectValue.end();++it) {
                    if(it!=value.objectValue.begin()&&!append(','))return false;
                    if(!writeString(it->first)||!append(':')||!writeValue(it->second,depth+1))return false;
                }
                return append('}');
        }
        return fail("unknown JSON value type");
    }

public:
    Writer(const Limits& limits,std::string& output,std::string& why)
        :limits_(limits),output_(output),why_(&why) {}
    bool write(const Value& value) { return writeValue(value,0); }
};

} // namespace detail

inline bool parse(std::string_view input,Value& output,std::string& why,const Limits& limits=Limits{}) {
    why.clear();
    detail::Parser parser(input,limits,why);
    Value parsed;
    if(!parser.parse(parsed))return false;
    output=std::move(parsed);return true;
}

inline bool write(const Value& value,std::string& output,std::string& why,const Limits& limits=Limits{}) {
    why.clear();output.clear();
    detail::Writer writer(limits,output,why);
    if(!writer.write(value)){output.clear();return false;}
    return true;
}

} // namespace tri::projectstore::json
