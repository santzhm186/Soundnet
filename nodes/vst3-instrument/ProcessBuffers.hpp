#pragma once
#include "Interfaces.hpp"

namespace tri::nodes::vst3_instrument {
class EventList final : public HostObject<vst::IEventList, vst::IEventList_iid, EventList> {
    std::vector<vst::Event> events;
public:
    // SDK 2 graph input can deliver 12,288 MIDI messages in a block,
    // including reconciliation. Retriggering a held key can use two events.
    explicit EventList(size_t capacity) { events.reserve(capacity); }
    void clear() noexcept { events.clear(); }
    sb::int32 PLUGIN_API getEventCount() override { return sb::int32(events.size()); }
    sb::tresult PLUGIN_API getEvent(sb::int32 index, vst::Event& event) override {
        if (index < 0 || size_t(index) >= events.size()) return sb::kInvalidArgument;
        event = events[size_t(index)];
        return sb::kResultOk;
    }
    sb::tresult PLUGIN_API addEvent(vst::Event& event) override {
        if (events.size() == events.capacity()) return sb::kOutOfMemory;
        if (events.empty() || events.back().sampleOffset <= event.sampleOffset) {
            events.push_back(event);
        } else {
            const auto position = std::upper_bound(events.begin(), events.end(), event.sampleOffset,
                [](auto frame, const auto& current) { return frame < current.sampleOffset; });
            events.insert(position, event);
        }
        return sb::kResultOk;
    }
};

class ParameterQueue final : public HostObject<vst::IParamValueQueue, vst::IParamValueQueue_iid, ParameterQueue> {
    struct Point { sb::int32 frame; vst::ParamValue value; };
    std::vector<Point> points;
    vst::ParamID id;
public:
    ParameterQueue(vst::ParamID id, size_t frames) : id(id) { points.reserve(frames); }
    void clear() noexcept { points.clear(); }
    vst::ParamID PLUGIN_API getParameterId() override { return id; }
    sb::int32 PLUGIN_API getPointCount() override { return sb::int32(points.size()); }
    sb::tresult PLUGIN_API getPoint(sb::int32 index, sb::int32& frame, vst::ParamValue& value) override {
        if (index < 0 || size_t(index) >= points.size()) return sb::kInvalidArgument;
        const auto& point = points[size_t(index)];
        frame = point.frame; value = point.value;
        return sb::kResultOk;
    }
    sb::tresult PLUGIN_API addPoint(sb::int32 frame, vst::ParamValue value, sb::int32& index) override {
        const auto it = std::lower_bound(points.begin(), points.end(), frame,
            [](const Point& point, auto target) { return point.frame < target; });
        index = sb::int32(it - points.begin());
        if (it != points.end() && it->frame == frame) {
            it->value = value;
        } else {
            if (points.size() == points.capacity()) return sb::kOutOfMemory;
            points.insert(it, Point{frame, value});
        }
        return sb::kResultOk;
    }
};

class ParameterChanges final :
    public HostObject<vst::IParameterChanges, vst::IParameterChanges_iid, ParameterChanges> {
    std::vector<sb::IPtr<ParameterQueue>> queues;
    std::vector<ParameterQueue*> active;
    std::vector<sb::int32> indices;
public:
    void prepare(const std::vector<vst::ParamID>& ids, int frames) {
        queues.clear();
        for (auto id : ids) queues.push_back(sb::owned(new ParameterQueue(id, size_t(frames))));
        active.clear();
        active.reserve(ids.size());
        indices.assign(ids.size(), -1);
    }
    void clear() noexcept {
        for (auto* queue : active) queue->clear();
        active.clear();
        std::fill(indices.begin(), indices.end(), -1);
    }
    sb::int32 PLUGIN_API getParameterCount() override { return sb::int32(active.size()); }
    vst::IParamValueQueue* PLUGIN_API getParameterData(sb::int32 index) override {
        return index >= 0 && size_t(index) < active.size() ? active[size_t(index)] : nullptr;
    }
    vst::IParamValueQueue* PLUGIN_API addParameterData(const vst::ParamID& id, sb::int32& index) override {
        const auto it = std::lower_bound(queues.begin(), queues.end(), id,
            [](const auto& queue, auto target) { return queue->getParameterId() < target; });
        if (it == queues.end() || (*it)->getParameterId() != id) return nullptr;
        auto& activeIndex = indices[size_t(it - queues.begin())];
        if (activeIndex < 0) {
            activeIndex = sb::int32(active.size());
            active.push_back(*it);
        }
        index = activeIndex;
        return *it;
    }
    void add(vst::ParamID id, int frame, vst::ParamValue value) noexcept {
        sb::int32 index = 0;
        if (auto* queue = addParameterData(id, index)) queue->addPoint(frame, value, index);
    }
};
}
