// The operations of `haniya v2`: one JSON object in, one out.
#include "Fields.hpp"
#include "V2Command.hpp"
#include "V2Host.hpp"
#include "V2InputJson.hpp"
#include "Png.hpp"
#include "Recordings.hpp"
#include "ProcessMemory.hpp"
#include "V2PipelineJson.hpp"
#include "V2Shaders.hpp"
#include <haniya/base/Digest.hpp>
#include <cmath>
#include <fstream>
#include <map>
#include <stdexcept>
#include <utility>

namespace haniya {
using Json = nlohmann::json;
using namespace v2host;

namespace {
Json frameMeta(const ObservedFrame& img) {
    const auto& key = img.frame->key;
    base::Hasher h;
    h.text({reinterpret_cast<const char*>(img.rgba.data()), img.rgba.size()});
    Json skipped = Json::array();
    for (const auto& s : img.frame->skipped) skipped.push_back(diag(s.error));
    return {
        {"frameKey", {{"world", key.world}, {"frame", key.frame}, {"tick", key.tick}}},
        {"colorHash", base::hex(h.value())},
        {"viewport", {img.width, img.height}},
        {"iblRebuilds", img.stats.iblRebuilds},
        {"fallbacks", img.stats.fallbacks},
        {"limits", img.stats.limits},
        {"skipped", std::move(skipped)},
    };
}

// Those of the operations that hand their fields on are looked at where they are read.
void checkFields(const std::string& kind, const Json& op) {
    static const std::map<std::string_view, std::vector<std::string_view>> fields = {
        {"describe", {"op"}}, {"dts", {"op"}}, {"package", {"op", "name", "question"}}, {"memory", {"op"}}, {"window", {"op"}},
        {"viewport", {"op", "width", "height"}},
        {"input", {"op", "focus", "keysDown", "mouse", "mouseDown", "wheel", "text", "composition", "language", "gamepads", "touches", "clipboard"}},
        {"action", {"op", "name", "value"}},
        {"step", {"op", "count", "render"}},
        {"capture", {"op", "path", "alpha", "overwrite"}},
        {"query", {"op", "x", "y", "mesh"}},
        {"audio", {"op", "keep", "path"}},
        {"debug", {"op", "visible"}},
        {"profile", {"op", "steps", "warmup"}},
        {"reload", {"op", "modules"}},
        {"shader", {"op", "name", "path", "code", "mode", "hooks", "params", "uniforms", "textures", "buffers", "attributes", "outputs", "storageTextures", "levels"}},
        {"env", {"op", "skyShader", "fogShader", "time"}},
        {"settings", {"op", "settings"}},
        {"recordStart", {"op", "every"}},
        {"recordFinish", {"op", "path"}},
        {"replay", {"op", "path"}},
    };
    if (const auto it = fields.find(kind); it != fields.end()) onlyFields(op, kind, it->second);
    for (const std::string_view tried : {"atmosphere", "pipeline"})
        if (kind == tried && (op.contains(tried) || op.contains("reset"))) onlyFields(op, kind, {"op", tried, "reset"});
}
}  // namespace

Json V2Host::query(const Json& op) {
    ensureFrame();
    const auto& frame = *image.frame;
    Json result = frameMeta(image);
    result["hit"] = nullptr;
    std::size_t idx = 0;
    if (op.contains("mesh")) {
        const auto name = op.at("mesh").get<std::string>();
        for (; idx < image.ids.size(); ++idx) {
            const auto* item = frame.item(image.ids[idx]);
            if (item && frame.meshes.at(item->meshIndex).second == name) break;
        }
        if (idx == image.ids.size()) return result;
    } else {
        const auto x = op.at("x").get<std::uint32_t>();
        const auto y = op.at("y").get<std::uint32_t>();
        if (x >= width || y >= height) throw std::invalid_argument("query pixel out of viewport");
        idx = std::size_t(y) * width + x;
    }
    const auto id = image.ids.at(idx);
    result["pixel"] = {idx % width, idx / width};
    result["id"] = id;
    result["depth"] = image.depth.at(idx);
    const auto* rgba = image.rgba.data() + 4 * idx;
    result["rgba"] = {rgba[0], rgba[1], rgba[2], rgba[3]};
    if (const auto* item = frame.item(id)) {
        const std::uint64_t packed = (std::uint64_t(item->entity.generation) << 32) | item->entity.slot;
        Json hit = {
            {"entitySlot", item->entity.slot},
            {"generation", item->entity.generation},
            {"entityId", std::to_string(packed)},
            {"mesh", frame.meshes.at(item->meshIndex).second},
            {"material", frame.materialNames.at(item->materialIndex)},
            {"origin", nullptr},
        };
        if (const auto* orig = world::originOf(session->world(), item->entity)) {
            hit["origin"] = {
                {"module", orig->module}, {"system", orig->system},
                {"location", session->host().source(orig->location)}, {"tick", orig->tick.value}
            };
            if (!orig->member.empty()) hit["origin"]["member"] = orig->member;
            if (!orig->scene.empty()) hit["origin"]["scene"] = orig->scene;
            if (!orig->object.empty()) hit["origin"]["object"] = orig->object;
        }
        result["hit"] = std::move(hit);
    }
    return result;
}

Json V2Host::run(const Json& op) {
    if (!op.is_object() || !op.contains("op")) throw std::invalid_argument("an operation is an object such as {\"op\": \"step\"}, not " + op.dump());
    const auto kind = op.at("op").get<std::string>();
    checkFields(kind, op);
    if (replay && (kind == "input" || kind == "action" || kind == "reload" || kind == "recordStart"))
        throw std::invalid_argument(kind + ": the recording named by \"play\" says what happens in this game");
    if (kind == "describe") {
        auto doc = Json::parse(session->host().describe());
        Json m = session->host().metrics();
        for (const auto& [k, v] : session->extensions().metrics()) m[k] = v;
        doc["metrics"] = std::move(m);
        doc["scenes"] = {{"files", Json::array()}, {"open", Json::array()}};
        for (const auto& s : session->manifest().scenes) doc["scenes"]["files"].push_back(s.name);
        for (const auto& s : session->host().openScenes()) doc["scenes"]["open"].push_back({{"name", s.name}, {"state", s.open ? "open" : "loading"}});
        doc["packages"] = Json::array();
        const auto asked = session->host().packages();
        for (const auto& p : session->manifest().packages)
            if (session->manifest().uses(p)) doc["packages"].push_back({{"name", p.name}, {"version", p.version}, {"summary", p.summary}, {"answers", std::ranges::find(asked, p.name) != asked.end()}});
        return doc;
    }
    if (kind == "package") {
        const auto answer = require(session->host().askPackage(op.at("name").get<std::string>(), op.value("question", Json()).dump()));
        return {{"tick", session->simulation().tick().value}, {"answer", Json::parse(answer)}};
    }
    if (kind == "dts") return {{"dts", session->host().generateDts()}};
    if (kind == "viewport") {
        width = op.at("width").get<std::uint32_t>();
        height = op.at("height").get<std::uint32_t>();
        checkViewport();
        image = {};
        resetObservation();
        auto in = session->input();
        in.width = in.logicalWidth = width;
        in.height = in.logicalHeight = height;
        session->setInput(in);
        return {{"viewport", {width, height}}};
    }
    if (kind == "input") {
        auto in = session->input();
        v2input::apply(op, in, hasMouse);
        if (op.contains("clipboard")) window_["clipboard"] = op.at("clipboard").get<std::string>();  // For requestClipboard.
        session->setInput(in);
        return {{"focused", in.focused}};
    }
    if (kind == "action") {
        check(session->simulation().actions().queue(
            session->simulation().tick(), op.at("name").get<std::string>(), op.at("value").get<float>()));
        return {{"tick", session->simulation().tick().value}};
    }
    if (kind == "step") {
        const auto count = op.value("count", std::uint64_t{1});
        const bool drawn = op.value("render", false);  // Every step, as a window running at the step rate does.
        for (std::uint64_t i = 0; i < count && !(replay ? session->replayed() : quit()); ++i) {
            step();
            if (drawn) ensureFrame(1, true);
        }
        Json m = session->host().metrics();
        for (const auto& [k, v] : session->extensions().metrics()) m[k] = v;
        Json out = {{"tick", session->simulation().tick().value}, {"metrics", std::move(m)}};
        if (replay)
            if (auto report = session->replayReport(); session->replayed() || report.divergedAt) out["replay"] = recordings::report(report);
        return out;
    }
    if (kind == "capture") {
        if (op.contains("alpha")) {
            const float alpha = op.at("alpha").get<float>();
            if (!(alpha >= 0 && alpha <= 1)) throw std::invalid_argument("capture.alpha must be 0..1, from the previous step to the last one");
            image = {};
            ensureFrame(alpha);
        }
        ensureFrame();
        const std::string outPath = op.at("path").get<std::string>();
        writePng(image.rgba, base::pathOf(outPath), static_cast<int>(width), static_cast<int>(height), op.value("overwrite", false));
        auto meta = frameMeta(image);
        meta["image"] = outPath;
        if (op.contains("alpha")) image = {};  // What follows looks at the present state again.
        return meta;
    }
    if (kind == "query") return query(op);
    if (kind == "audio") return audio(op);
    if (kind == "debug") {
        debugLines->visible = op.at("visible").get<bool>();
        image = {};
        return {{"visible", debugLines->visible}};
    }
    if (kind == "profile") return profile(op);
    if (kind == "memory") {
        const auto stats = session->resources().stats();
        return {{"processBytes", processMemory()}, {"gpuBytes", gpuBytes()}, {"scriptBytes", session->host().scriptBytes()},
                {"resources", {{"meshes", stats.meshes}, {"textures", stats.textures}, {"materials", stats.materials},
                               {"buffers", stats.buffers}, {"releasing", stats.releasing}, {"bytes", stats.bytes}}}};
    }
    if (kind == "window") return {{"window", window_}, {"bindings", bindings_}, {"rumble", std::exchange(rumbles_, Json::array())}};
    if (kind == "reload") {
        std::optional<std::vector<script::Source>> sources;
        if (op.contains("modules")) {
            sources.emplace();
            for (const auto& m : op.at("modules"))
                sources->push_back({m.at("path").get<std::string>(), m.at("code").get<std::string>()});
        }
        if (auto err = session->reload(std::move(sources)))
            return {{"ok", false}, {"diagnostic", diag(*err)}};
        image = {};
        return {{"ok", true}, {"reloads", session->host().reloads()}};
    }
    if (kind == "shader") {
        const auto src = v2shaders::jsonToShaderSource(op, session->manifest().root);
        if (auto err = materials->compile(src))
            return {{"ok", false}, {"diagnostic", diag(*err)}};
        image = {};
        return {{"ok", true}, {"name", src.name}};
    }
    if (kind == "env") {
        if (op.contains("skyShader"))
            skyShader_ = op.at("skyShader").is_null() ? std::string{} : op.at("skyShader").get<std::string>();
        if (op.contains("fogShader"))
            fogShader_ = op.at("fogShader").is_null() ? std::string{} : op.at("fogShader").get<std::string>();
        if (op.contains("time")) {
            envTime_.reset();
            if (!op.at("time").is_null()) envTime_ = v2pipeline::reqFinite(op, "time", 0);
        }
        image = {};
        return {{"skyShader", skyShader_}, {"fogShader", fogShader_}, {"time", envTime_.value_or(timeAt(1))}};
    }
    if (kind == "atmosphere") {
        if (op.value("reset", false) || (op.contains("atmosphere") && op.at("atmosphere").is_null())) {
            atmosphere_.reset();
        } else {
            const auto& body = op.contains("atmosphere") ? op.at("atmosphere") : op;
            atmosphere_ = v2pipeline::jsonToAtmosphere(body);
        }
        observation->setAtmosphere(atmosphere_);
        image = {};
        return {{"ok", true}, {"enabled", atmosphere_.has_value()}};
    }
    if (kind == "settings") {
        const auto next = v2pipeline::jsonToSettings(op.contains("settings") ? op.at("settings") : Json::object());
        check(runtime::checkSettings(next, v2pipeline::deviceLimits(device->adapter())));
        settings_ = next;
        image = {};
        return {{"ok", true}};
    }
    if (kind == "pipeline") {
        if (op.value("reset", false) || (op.contains("pipeline") && op.at("pipeline").is_null())) {
            pipeline_ = {};
        } else {
            const auto& body = op.contains("pipeline") ? op.at("pipeline") : op;
            pipeline_ = v2pipeline::jsonToPipeline(body);
        }
        observation->setRenderPipeline(pipeline_);
        image = {};
        return {{"ok", true}, {"targets", pipeline_.targets.size()}, {"passes", pipeline_.passes.size()}};
    }
    if (kind == "recordStart") {
        check(session->recordStart(op.value("every", std::uint64_t{1})));
        return {{"ok", true}};
    }
    if (kind == "recordFinish") {
        const auto rec = require(session->recordFinish());
        const auto bytes = op.contains("path") ? recordings::save(base::pathOf(op.at("path").get<std::string>()), rec) : world::encode(rec).size();
        return {{"ticks", rec.ticks}, {"bytes", bytes}};
    }
    if (kind == "replay") {
        const auto rec = recordings::load(base::pathOf(op.at("path").get<std::string>()));
        return recordings::report(require(session->verifyReplay(*rec, textBridge->callbacks(session->manifest()))));
    }
    throw std::invalid_argument("there is no operation " + kind + "; operations are " + operationNames());
}
}  // namespace haniya
