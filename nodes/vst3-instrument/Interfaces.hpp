#pragma once
#include "Configuration.hpp"
#include "vendor/pluginterfaces/base/ibstream.h"
#include "vendor/pluginterfaces/gui/iplugview.h"
#include "vendor/pluginterfaces/vst/ivstaudioprocessor.h"
#include "vendor/pluginterfaces/vst/ivsteditcontroller.h"
#include "vendor/pluginterfaces/vst/ivstevents.h"
#include "vendor/pluginterfaces/vst/ivsthostapplication.h"
#include "vendor/pluginterfaces/vst/ivstmidicontrollers.h"
#include "vendor/pluginterfaces/vst/ivstparameterchanges.h"
#include <atomic>
#include <variant>

namespace tri::nodes::vst3_instrument {
namespace sb = Steinberg;
namespace vst = Steinberg::Vst;

inline bool equalID(const sb::TUID a, const sb::TUID b) {
    return std::memcmp(a, b, sizeof(sb::TUID)) == 0;
}

template<class Interface, const sb::TUID& ID, class Impl>
class HostObject : public Interface {
    std::atomic<sb::uint32> refs{1};
public:
    sb::uint32 PLUGIN_API addRef() final { return refs.fetch_add(1, std::memory_order_relaxed) + 1; }
    sb::uint32 PLUGIN_API release() final {
        const auto previous = refs.fetch_sub(1, std::memory_order_acq_rel);
        if (previous == 1) delete static_cast<Impl*>(this);
        return previous - 1;
    }
    sb::tresult PLUGIN_API queryInterface(const sb::TUID iid, void** object) final {
        if (!object) return sb::kInvalidArgument;
        *object = nullptr;
        if (!equalID(iid, ID) && !equalID(iid, sb::FUnknown_iid)) return sb::kNoInterface;
        *object = static_cast<Interface*>(this);
        addRef();
        return sb::kResultOk;
    }
};

template<class Interface>
sb::IPtr<Interface> query(sb::FUnknown* source, const sb::TUID iid) {
    void* object = nullptr;
    if (source && source->queryInterface(iid, &object) == sb::kResultOk)
        return sb::owned(static_cast<Interface*>(object));
    return {};
}

template<class Interface>
sb::IPtr<Interface> createInstance(sb::IPluginFactory* factory, const sb::TUID cid, const sb::TUID iid) {
    void* object = nullptr;
    if (factory->createInstance(cid, iid, &object) == sb::kResultOk)
        return sb::owned(static_cast<Interface*>(object));
    return {};
}

class Stream final : public HostObject<sb::IBStream, sb::IBStream_iid, Stream> {
    Bytes bytes;
    size_t position = 0;
    bool limitExceeded = false;
public:
    explicit Stream(Bytes data = {}) : bytes(std::move(data)) {}
    Bytes take() { return std::move(bytes); }
    bool overflow() const { return limitExceeded; }
    void rewind() { position = 0; }
    sb::tresult PLUGIN_API read(void* buffer, sb::int32 size, sb::int32* actual) override {
        if (actual) *actual = 0;
        if (size < 0 || (!buffer && size)) return sb::kInvalidArgument;
        if (position >= bytes.size() || size == 0) return sb::kResultOk;
        const auto count = std::min(bytes.size() - position, size_t(size));
        std::memcpy(buffer, bytes.data() + position, count);
        position += count;
        if (actual) *actual = sb::int32(count);
        return sb::kResultOk;
    }
    sb::tresult PLUGIN_API write(void* buffer, sb::int32 size, sb::int32* actual) override {
        if (actual) *actual = 0;
        if (size < 0 || (!buffer && size)) return sb::kInvalidArgument;
        if (size_t(size) > stateLimit - position) {
            limitExceeded = true;
            return sb::kOutOfMemory;
        }
        if (size == 0) return sb::kResultOk;
        bytes.resize(std::max(bytes.size(), position + size_t(size)));
        std::memcpy(bytes.data() + position, buffer, size_t(size));
        position += size_t(size);
        if (actual) *actual = size;
        return sb::kResultOk;
    }
    sb::tresult PLUGIN_API seek(sb::int64 value, sb::int32 mode, sb::int64* result) override {
        sb::int64 start = 0;
        if (mode == kIBSeekCur) start = sb::int64(position);
        else if (mode == kIBSeekEnd) start = sb::int64(bytes.size());
        else if (mode != kIBSeekSet) return sb::kInvalidArgument;
        if (value < -start || value > sb::int64(stateLimit) - start) return sb::kInvalidArgument;
        position = size_t(start + value);
        return tell(result);
    }
    sb::tresult PLUGIN_API tell(sb::int64* result) override {
        if (result) *result = sb::int64(position);
        return sb::kResultOk;
    }
};

class Attributes final : public HostObject<vst::IAttributeList, vst::IAttributeList_iid, Attributes> {
    using Value = std::variant<sb::int64, double, std::u16string, Bytes>;
    std::map<std::string, Value, std::less<>> values;
    template<class T> const T* get(AttrID id) const {
        if (!id) return nullptr;
        const auto entry = values.find(id);
        return entry == values.end() ? nullptr : std::get_if<T>(&entry->second);
    }
    template<class T> sb::tresult set(AttrID id, T value) {
        if (!id) return sb::kInvalidArgument;
        values.insert_or_assign(id, std::move(value));
        return sb::kResultOk;
    }
public:
    sb::tresult PLUGIN_API setInt(AttrID id, sb::int64 value) override { return set(id, value); }
    sb::tresult PLUGIN_API getInt(AttrID id, sb::int64& value) override {
        if (auto* data = get<sb::int64>(id)) { value = *data; return sb::kResultOk; }
        return sb::kResultFalse;
    }
    sb::tresult PLUGIN_API setFloat(AttrID id, double value) override { return set(id, value); }
    sb::tresult PLUGIN_API getFloat(AttrID id, double& value) override {
        if (auto* data = get<double>(id)) { value = *data; return sb::kResultOk; }
        return sb::kResultFalse;
    }
    sb::tresult PLUGIN_API setString(AttrID id, const vst::TChar* value) override {
        return value ? set(id, std::u16string(value)) : sb::kInvalidArgument;
    }
    sb::tresult PLUGIN_API getString(AttrID id, vst::TChar* out, sb::uint32 size) override {
        auto* data = get<std::u16string>(id);
        const size_t length = size / sizeof(vst::TChar);
        if (!out || !length || !data) return sb::kResultFalse;
        const auto count = std::min(data->size(), length - 1);
        std::copy_n(data->begin(), count, out);
        out[count] = 0;
        return sb::kResultOk;
    }
    sb::tresult PLUGIN_API setBinary(AttrID id, const void* data, sb::uint32 size) override {
        if (!size) return set(id, Bytes{});
        if (!data) return sb::kInvalidArgument;
        const auto* begin = static_cast<const uint8_t*>(data);
        return set(id, Bytes(begin, begin + size));
    }
    sb::tresult PLUGIN_API getBinary(AttrID id, const void*& out, sb::uint32& size) override {
        if (auto* data = get<Bytes>(id)) {
            out = data->data(); size = sb::uint32(data->size()); return sb::kResultOk;
        }
        return sb::kResultFalse;
    }
};

class Message final : public HostObject<vst::IMessage, vst::IMessage_iid, Message> {
    std::string id;
    sb::IPtr<Attributes> attributes = sb::owned(new Attributes);
public:
    sb::FIDString PLUGIN_API getMessageID() override { return id.c_str(); }
    void PLUGIN_API setMessageID(sb::FIDString value) override { id = value ? value : ""; }
    vst::IAttributeList* PLUGIN_API getAttributes() override { return attributes; }
};

class Application final : public HostObject<vst::IHostApplication, vst::IHostApplication_iid, Application> {
public:
    sb::tresult PLUGIN_API getName(vst::String128 name) override {
        constexpr char16_t value[] = u"Soundnet";
        std::copy_n(value, std::size(value), name);
        return sb::kResultOk;
    }
    sb::tresult PLUGIN_API createInstance(sb::TUID cid, sb::TUID iid, void** object) override {
        if (!object) return sb::kInvalidArgument;
        *object = nullptr;
        if (equalID(cid, vst::IMessage_iid) && equalID(iid, vst::IMessage_iid))
            *object = static_cast<vst::IMessage*>(new Message);
        else if (equalID(cid, vst::IAttributeList_iid) && equalID(iid, vst::IAttributeList_iid))
            *object = static_cast<vst::IAttributeList*>(new Attributes);
        return *object ? sb::kResultOk : sb::kNoInterface;
    }
};
}
