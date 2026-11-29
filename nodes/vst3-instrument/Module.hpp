#pragma once
#include "Interfaces.hpp"
#include <CoreFoundation/CFBundle.h>
#include <dlfcn.h>
#include <cstdlib>
#include <mutex>

namespace tri::nodes::vst3_instrument {
inline fs::path rootFor(std::string_view domain) {
    if (domain == "system") return "/Library/Audio/Plug-Ins/VST3";
    const char* home = std::getenv("HOME");
    return home && *home ? fs::path(home) / "Library/Audio/Plug-Ins/VST3" : fs::path{};
}

inline fs::path installedPath(const std::string& location) {
    if (!validLocation(location)) return {};
    const auto colon = location.find(':');
    const auto domain = location.substr(0, colon);
    for (const auto& candidateDomain : {domain, std::string(domain == "user" ? "system" : "user")}) {
        std::error_code error;
        const auto root = rootFor(candidateDomain);
        if (root.empty()) continue;
        const auto canonicalRoot = fs::canonical(root, error);
        if (error) continue;
        const auto bundle = fs::canonical(root / location.substr(colon + 1), error);
        if (error || !fs::is_directory(bundle, error) || bundle.extension() != ".vst3") continue;
        const auto relative = bundle.lexically_relative(canonicalRoot);
        if (!relative.empty() && *relative.begin() != "..") return bundle;
    }
    return {};
}

inline std::vector<std::string> installedLocations() {
    std::vector<std::string> locations;
    for (std::string domain : {"user", "system"}) {
        const auto root = rootFor(domain);
        if (root.empty()) continue;
        std::error_code error;
        auto it = fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied, error);
        for (const auto end = fs::recursive_directory_iterator{}; !error && it != end; it.increment(error)) {
            if (it->path().extension() != ".vst3") continue;
            it.disable_recursion_pending();
            if (it->is_directory(error) && !error)
                locations.push_back(domain + ":" + it->path().lexically_relative(root).string());
            error.clear();
        }
    }
    std::sort(locations.begin(), locations.end(), [](const auto& a, const auto& b) {
        return std::string_view(a).substr(a.find(':') + 1) < std::string_view(b).substr(b.find(':') + 1);
    });
    return locations;
}

// Resolve the system bundle API when a VST3 is opened. The node can also be
// registered in Soundnet's standalone C++ tools, which link no UI frameworks.
class BundleAPI {
    void* library = nullptr;
    template<class T> T resolve(const char* name) const {
        auto fn = reinterpret_cast<T>(dlsym(library, name));
        if (!fn) throw std::runtime_error("无法使用 macOS 的插件加载接口。");
        return fn;
    }
public:
    decltype(&CFURLCreateFromFileSystemRepresentation) makeURL;
    decltype(&CFBundleCreate) create;
    decltype(&CFBundleLoadExecutableAndReturnError) load;
    decltype(&CFBundleGetFunctionPointerForName) symbol;
    decltype(&CFStringCreateWithCString) makeString;
    decltype(&CFErrorCopyDescription) describe;
    decltype(&CFStringGetCString) getString;
    decltype(&CFRelease) release;

    BundleAPI() : library(dlopen("/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation",
                                 RTLD_LAZY | RTLD_LOCAL)),
        makeURL(resolve<decltype(makeURL)>("CFURLCreateFromFileSystemRepresentation")),
        create(resolve<decltype(create)>("CFBundleCreate")),
        load(resolve<decltype(load)>("CFBundleLoadExecutableAndReturnError")),
        symbol(resolve<decltype(symbol)>("CFBundleGetFunctionPointerForName")),
        makeString(resolve<decltype(makeString)>("CFStringCreateWithCString")),
        describe(resolve<decltype(describe)>("CFErrorCopyDescription")),
        getString(resolve<decltype(getString)>("CFStringGetCString")),
        release(resolve<decltype(release)>("CFRelease")) {}
};

inline std::string classID(const sb::TUID cid) {
    constexpr char digits[] = "0123456789ABCDEF";
    std::string text;
    text.reserve(32);
    for (size_t i = 0; i < sizeof(sb::TUID); ++i) {
        const auto byte = uint8_t(cid[i]);
        text.push_back(digits[byte >> 4]);
        text.push_back(digits[byte & 15]);
    }
    return text;
}

struct PluginClass {
    std::string id;
    std::string name;
};

class Module {
    using Entry = bool (*)(CFBundleRef);
    using Exit = bool (*)();
    const BundleAPI& api;
    CFBundleRef bundle = nullptr;
    Exit exit = nullptr;
    bool entered = false;
    sb::IPtr<Application> application = sb::owned(new Application);
    sb::IPtr<sb::IPluginFactory> pluginFactory;
    std::vector<PluginClass> instruments;

    template<class T> T function(const char* name) const {
        const auto key = api.makeString(nullptr, name, kCFStringEncodingASCII);
        const auto address = key ? api.symbol(bundle, key) : nullptr;
        if (key) api.release(key);
        return reinterpret_cast<T>(address);
    }

    void readClasses() {
        auto factory2 = query<sb::IPluginFactory2>(pluginFactory, sb::IPluginFactory2_iid);
        const auto count = pluginFactory->countClasses();
        for (sb::int32 i = 0; i < count; ++i) {
            sb::PClassInfo info{};
            if (pluginFactory->getClassInfo(i, &info) != sb::kResultOk ||
                std::string_view(info.category, strnlen(info.category, sizeof(info.category))) != kVstAudioEffectClass)
                continue;
            sb::PClassInfo2 extra{};
            if (factory2 && factory2->getClassInfo2(i, &extra) == sb::kResultOk) {
                const std::string subtypes(extra.subCategories, strnlen(extra.subCategories, sizeof(extra.subCategories)));
                if (!subtypes.empty() && ("|" + subtypes + "|").find("|Instrument|") == std::string::npos)
                    continue;
            }
            instruments.push_back({classID(info.cid), std::string(info.name, strnlen(info.name, sizeof(info.name)))});
        }
    }

    void open(const fs::path& path) {
        const auto& name = path.native();
        const auto url = api.makeURL(nullptr, reinterpret_cast<const UInt8*>(name.data()), name.size(), true);
        if (!url) throw std::runtime_error("无法读取 VST3 插件包。");
        bundle = api.create(nullptr, url);
        api.release(url);
        CFErrorRef error = nullptr;
        if (!bundle || !api.load(bundle, &error)) {
            char detail[1024] = {};
            if (error) {
                if (const auto description = api.describe(error)) {
                    api.getString(description, detail, sizeof(detail), kCFStringEncodingUTF8);
                    api.release(description);
                }
                api.release(error);
            }
            throw std::runtime_error(std::string("无法加载 VST3 插件。") + (detail[0] ? "\n" + std::string(detail) : ""));
        }
        const auto entry = function<Entry>("bundleEntry");
        exit = function<Exit>("bundleExit");
        const auto getFactory = function<GetFactoryProc>("GetPluginFactory");
        if (!entry || !exit || !getFactory || !entry(bundle))
            throw std::runtime_error("VST3 插件入口无效。");
        entered = true;
        pluginFactory = sb::owned(getFactory());
        if (!pluginFactory) throw std::runtime_error("VST3 插件工厂不可用。");
        if (auto factory3 = query<sb::IPluginFactory3>(pluginFactory, sb::IPluginFactory3_iid))
            factory3->setHostContext(application);
        readClasses();
    }

    explicit Module(const BundleAPI& api) : api(api) {}
public:
    ~Module() {
        pluginFactory = nullptr;
        if (entered) exit();
        if (bundle) api.release(bundle);
    }

    static const Module& installed(const std::string& location) {
        const auto path = installedPath(location);
        if (path.empty()) throw std::runtime_error("在 VST3 安装目录中找不到插件。");
        static const BundleAPI api;
        static std::mutex lock;
        // Keep a loaded vendor bundle resident. Cocoa classes registered by
        // its editor and vendor worker threads may outlive any one instance.
        static auto* modules = new std::map<fs::path, std::unique_ptr<Module>>;
        std::lock_guard<std::mutex> guard(lock);
        const auto existing = modules->find(path);
        if (existing != modules->end()) return *existing->second;
        auto module = std::unique_ptr<Module>(new Module(api));
        module->open(path);
        auto& loaded = *modules->emplace(path, std::move(module)).first->second;
        // Register after the vendor image initializes so bundleExit runs
        // before any of that image's process-wide C++ destructors.
        std::atexit([] { modules->clear(); });
        return loaded;
    }

    const std::vector<PluginClass>& classes() const { return instruments; }
    sb::IPluginFactory* factory() const { return pluginFactory; }
    vst::IHostApplication* host() const { return application; }
};
}
