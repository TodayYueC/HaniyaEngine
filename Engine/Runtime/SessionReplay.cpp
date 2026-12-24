// Recording a session and checking recordings against a fresh one.
#include <haniya/runtime/Session.hpp>
#include "ActionMap.hpp"
#include "InputCodec.hpp"

namespace haniya::runtime {

Status Session::recordStart(std::uint64_t every) {
    if (simulation_->tick().value != 0)
        return Error{ErrorCode::Locked, "record", "recording must start before the first tick"};
    recorder_ = std::make_unique<world::Recorder>(*simulation_, every);
    lastRecordedInput_.reset();
    lastRecordedSystem_.reset();
    if (const auto& own = actionMap_->changed(); !own.empty()) recorder_->change({"input", "bindings", encodeBindings(own)});
    return {};
}

// Only what differs from the step before is stored.
void Session::recordInput() {
    const auto& input = host_->input();
    if (auto system = encodeSystemInfo(input.system); lastRecordedSystem_ != system) {
        recorder_->change({"input", "system", system});
        lastRecordedSystem_ = std::move(system);
    }
    if (auto state = encodeInputState(input); lastRecordedInput_ != state) {
        recorder_->change({"input", "state", state});
        lastRecordedInput_ = std::move(state);
    }
}

Result<world::Recording> Session::recordFinish() {
    if (!recorder_) return Error{ErrorCode::InvalidValue, "record", "recording is not active"};
    auto rec = recorder_->finish(host_->bindings());
    recorder_.reset();
    lastRecordedInput_.reset();
    return rec;
}

void seeNothing(HostCallbacks& callbacks) {
    if (!callbacks.compileShader) callbacks.compileShader = [](const auto&) -> Status { return {}; };
    if (!callbacks.setAtmosphere) callbacks.setAtmosphere = [](const auto&) -> Status { return {}; };
    if (!callbacks.setRenderPipeline) callbacks.setRenderPipeline = [](const auto&) -> Status { return {}; };
    if (!callbacks.setRenderSettings) callbacks.setRenderSettings = [](const auto&) -> Status { return {}; };
    if (!callbacks.painter.paint) callbacks.painter.paint = [](const content::BakeJob& job, const content::Request&) { return content::blankImage(job); };
    if (!callbacks.renderTexture)
        callbacks.renderTexture = [](const script::TextureJob& job, render::Resources&) -> Result<std::vector<std::uint8_t>> {
            return std::vector<std::uint8_t>(std::size_t(job.data.width) * job.data.height * render::bytesPerTexel(job.data.format));
        };
}

Result<world::ReplayReport> Session::verifyReplay(const world::Recording& recording, HostCallbacks callbacks) const {
    seeNothing(callbacks);
    callbacks.print = nullptr;
    callbacks.device = callbacks_.device;
    callbacks.savedBindings.clear();  // Those of the recording apply; the values of actions are recorded too.
    callbacks.saveBindings = nullptr;
    callbacks.replays = true;
    auto fresh = Session::open(manifest_.manifestPath, recording.seed, std::move(callbacks), budget_);
    if (auto* err = std::get_if<Error>(&fresh)) return *err;
    auto& s = *std::get<std::unique_ptr<Session>>(fresh);
    auto applyChange = [&](const world::Change& c) -> Result<world::Binding> {
        const auto is = [&](const char* name) { return c.binding.kind == "input" && c.binding.name == name; };
        if (is("state")) {
            auto decoded = decodeInputState(c.binding.value);
            if (auto* err = std::get_if<Error>(&decoded)) return *err;
            auto& next = std::get<script::InputState>(decoded);
            next.system = s.input().system;
            s.setInput(next);
            return c.binding;
        }
        if (is("system")) {
            auto decoded = decodeSystemInfo(c.binding.value);
            if (auto* err = std::get_if<Error>(&decoded)) return *err;
            auto next = s.input();
            next.system = std::get<script::SystemInfo>(std::move(decoded));
            s.setInput(next);
            return c.binding;
        }
        if (is("arrived")) {
            auto decoded = decodeArrivals(c.binding.value);
            if (auto* err = std::get_if<Error>(&decoded)) return *err;
            auto& arrived = std::get<0>(decoded);
            if (auto err = s.host_->deliver(arrived)) return *err;
            return world::Binding{c.binding.kind, c.binding.name, encodeArrivals(arrived)};  // Tasks ran again.
        }
        if (is("bindings")) {
            auto decoded = parseBindings(c.binding.value, "replay.bindings");
            if (auto* err = std::get_if<Error>(&decoded)) return *err;
            if (auto lost = s.actionMap_->restore(std::get<ActionMap::Map>(std::move(decoded))); !lost.empty()) return lost.front();
            return c.binding;
        }
        return Error{ErrorCode::Unsupported, "replay.change", "unsupported recorded change: " + c.binding.kind};
    };
    return world::replay(recording, s.simulation(), [&] { return s.host().bindings(); }, applyChange,
                         [&] { return s.syncLabels(); });
}

}  // namespace haniya::runtime
