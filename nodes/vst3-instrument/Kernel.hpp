#pragma once
#include "Plugin.hpp"
#include <cstdio>
#include <dispatch/dispatch.h>
#include <exception>
#include <pthread.h>

namespace tri::nodes::vst3_instrument {
// VST3 setup and teardown are UI-thread operations. Soundnet's offline
// renderer prepares and releases its independent engine on a worker.
template<class Work> void onMainThread(Work&& work) {
    if (pthread_main_np()) {
        work();
        return;
    }
    struct Request { Work& work; std::exception_ptr error; };
    Request request{work, {}};
    dispatch_sync_f(dispatch_get_main_queue(), &request, [](void* context) {
        auto& request = *static_cast<Request*>(context);
        try { request.work(); }
        catch (...) { request.error = std::current_exception(); }
    });
    if (request.error) std::rethrow_exception(request.error);
}

class Kernel final : public NodeKernel {
    std::unique_ptr<Plugin> plugin;
    double rate = 48000;
    int maxFrames = 0;
    bool bypassed = false;
public:
    ~Kernel() override { if (plugin) onMainThread([&] { plugin.reset(); }); }

    void prepare(double sampleRate, int frames) override {
        rate = sampleRate;
        maxFrames = frames;
        if (plugin) {
            try {
                onMainThread([&] { plugin->prepare(rate, maxFrames); });
            } catch (const std::exception& error) {
                std::fprintf(stderr, "Soundnet VST3: %s\n", error.what());
            }
        }
    }

    void configure(const KernelConfig& config) override {
        if (!plugin && config.text("bundle").empty()) return;
        try {
            onMainThread([&] {
                plugin.reset();
                if (config.text("bundle").empty()) return;
                auto prepared = Plugin::open(config.text("bundle"), config.text("class"), decode(config));
                prepared->prepare(rate, maxFrames);
                plugin = std::move(prepared);
            });
        } catch (const std::exception& error) {
            // Keep the project and its saved state editable when an instrument
            // is missing or incompatible on this Mac.
            std::fprintf(stderr, "Soundnet VST3 (%s): %s\n", config.text("bundle").c_str(), error.what());
        }
    }

    void process(KernelContext& context) noexcept override {
        auto* output = context.output("audio");
        if (!output || context.frames <= 0) return;
        if (output->left) std::fill_n(output->left, context.frames, 0.f);
        if (output->right) std::fill_n(output->right, context.frames, 0.f);
        if (!plugin) return;
        if (context.bypassed) {
            if (!bypassed) plugin->reset(false);
        } else plugin->process(context, *output);
        bypassed = context.bypassed;
    }

    void reset(KernelResetReason reason) noexcept override {
        if (plugin) plugin->reset(reason == KernelResetReason::Removed);
    }
};

inline std::unique_ptr<NodeKernel> create() { return std::make_unique<Kernel>(); }
}
