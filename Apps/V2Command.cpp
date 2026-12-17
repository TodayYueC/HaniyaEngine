#include "V2Command.hpp"
#include "Png.hpp"
#include "V2Text.hpp"
#include "VulkanObservation.hpp"
#include <haniya/base/Digest.hpp>
#include <haniya/runtime/Session.hpp>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace haniya {
namespace {
namespace fs = std::filesystem;
using Json = nlohmann::json;

template<class T> T require(base::Result<T> r) {
    if (auto* e = std::get_if<base::Error>(&r))
        throw std::runtime_error(std::string(base::codeName(e->code)) + " " + e->path + ": " + e->message);
    return std::get<T>(std::move(r));
}
void check(const std::optional<base::Error>& e) {
    if (e) throw std::runtime_error(std::string(base::codeName(e->code)) + " " + e->path + ": " + e->message);
}

std::string readText(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) throw std::runtime_error("cannot read " + file.string());
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

Json diag(const base::Error& e) {
    return {{"code", base::codeName(e.code)}, {"path", e.path}, {"message", e.message}};
}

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
        {"fallbacks", img.stats.fallbacks},
        {"skipped", std::move(skipped)},
    };
}

struct V2ObsHost {
    std::uint32_t width = 320, height = 180;
    std::unique_ptr<gpu::Instance> instance = require(gpu::Instance::create({}));
    std::unique_ptr<gpu::Device> device = require(instance->createDevice());
    std::unique_ptr<gpu::ShaderCompiler> compiler = require(gpu::ShaderCompiler::create());
    std::unique_ptr<renderer::Materials> materials = require(renderer::Materials::create(*compiler));
    std::unique_ptr<V2TextBridge> textBridge;
    std::unique_ptr<runtime::Session> session;
    std::unique_ptr<VulkanObservation> observation;
    ObservedFrame image;
    std::uint64_t sequence{};

    void open(const fs::path& exePath, const fs::path& projectPath, std::uint64_t seed) {
        const auto manifest = require(runtime::loadProject(projectPath));
        const fs::path exeDir = exePath.parent_path();
        textBridge = std::make_unique<V2TextBridge>(exeDir / "fonts/NotoSans-Regular.ttf",
                                                    exeDir / "fonts/NotoSansSC-Regular.otf");
        session = require(runtime::Session::open(manifest.manifestPath, seed, textBridge->callbacks(manifest)));
        script::InputState in = session->input();
        in.width = in.logicalWidth = width;
        in.height = in.logicalHeight = height;
        session->setInput(in);
        observation = std::make_unique<VulkanObservation>(*device, *materials, session->resources(), width, height);

        const fs::path shDir = manifest.root / manifest.shadersDir;
        std::error_code ec;
        if (fs::is_directory(shDir, ec)) {
            for (const auto& entry : fs::directory_iterator(shDir, ec)) {
                if (entry.is_regular_file(ec) && entry.path().extension() == ".slang") {
                    renderer::ShaderSource src{entry.path().stem().string(), readText(entry.path()), {}};
                    (void)materials->compile(std::move(src));
                }
            }
        }
    }

    void ensureFrame() {
        if (image.frame) return;
        auto frame = require(session->extract(++sequence));
        check(observation->enqueue(frame));
        image = require(observation->read(frame->key));
    }

    Json query(const Json& op) {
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
                    {"location", orig->location}, {"tick", orig->tick.value}
                };
                if (!orig->member.empty()) hit["origin"]["member"] = orig->member;
            }
            result["hit"] = std::move(hit);
        }
        return result;
    }

    Json run(const Json& op) {
        const auto kind = op.at("op").get<std::string>();
        if (kind == "describe") {
            auto doc = Json::parse(session->host().describe());
            doc["metrics"] = session->host().metrics();
            return doc;
        }
        if (kind == "dts") return {{"dts", session->host().generateDts()}};
        if (kind == "viewport") {
            width = op.at("width").get<std::uint32_t>();
            height = op.at("height").get<std::uint32_t>();
            if (width == 0 || height == 0 || width > 4096 || height > 4096)
                throw std::invalid_argument("viewport must be 1..4096");
            image = {};
            observation = std::make_unique<VulkanObservation>(*device, *materials, session->resources(), width, height);
            auto in = session->input();
            in.width = in.logicalWidth = width;
            in.height = in.logicalHeight = height;
            session->setInput(in);
            return {{"viewport", {width, height}}};
        }
        if (kind == "input") {
            auto in = session->input();
            if (op.contains("focus") && !op.at("focus").get<bool>()) {
                in.clearOnFocusLost();
            } else {
                if (op.contains("focus")) in.focused = op.at("focus").get<bool>();
                if (op.contains("keysDown")) {
                    in.keysDown.fill(0);
                    for (const auto& k : op.at("keysDown")) {
                        const auto code = k.get<std::size_t>();
                        if (code < script::InputState::keyCount) in.keysDown[code] = 1;
                    }
                }
                if (op.contains("mouse")) {
                    in.mouseX = op.at("mouse").at(0).get<float>();
                    in.mouseY = op.at("mouse").at(1).get<float>();
                }
                if (op.contains("mouseDown")) {
                    in.mouseDown.fill(0);
                    for (const auto& b : op.at("mouseDown")) {
                        const auto btn = b.get<std::size_t>();
                        if (btn < script::InputState::mouseButtonCount) in.mouseDown[btn] = 1;
                    }
                }
                if (op.contains("wheel")) {
                    in.wheelX = op.at("wheel").at(0).get<float>();
                    in.wheelY = op.at("wheel").at(1).get<float>();
                }
            }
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
            if (count) image = {};
            for (std::uint64_t i = 0; i < count; ++i) {
                (void)require(session->step());
                auto in = session->input();
                in.beginStep();
                session->setInput(in);
            }
            return {{"tick", session->simulation().tick().value}, {"metrics", session->host().metrics()}};
        }
        if (kind == "capture") {
            ensureFrame();
            const std::string outPath = op.at("path").get<std::string>();
            writePng(image.rgba, outPath, static_cast<int>(width), static_cast<int>(height));
            auto meta = frameMeta(image);
            meta["image"] = outPath;
            return meta;
        }
        if (kind == "query") return query(op);
        if (kind == "audio") {
            Json cues = Json::array();
            for (const auto& c : session->drainAudio())
                cues.push_back({{"tick", c.tick.value}, {"cue", c.cue}, {"gain", c.gain}, {"pan", c.pan}});
            return {{"cues", std::move(cues)}};
        }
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
        if (kind == "recordStart") {
            check(session->recordStart(op.value("every", std::uint64_t{1})));
            return {{"ok", true}};
        }
        if (kind == "recordFinish") {
            auto rec = require(session->recordFinish());
            const std::string text = world::encode(rec);
            if (op.contains("path")) {
                std::ofstream out(op.at("path").get<std::string>(), std::ios::binary);
                if (!out) throw std::runtime_error("cannot write replay file");
                out << text;
            }
            return {{"ticks", rec.ticks}, {"bytes", text.size()}};
        }
        if (kind == "replay") {
            auto rec = require(world::decode(readText(op.at("path").get<std::string>())));
            auto rep = require(session->verifyReplay(rec, textBridge->callbacks(session->manifest())));
            Json out = {{"matches", rep.matches()}, {"rebound", rep.rebound()}, {"compared", rep.compared}};
            if (rep.divergedAt) {
                out["divergedAt"] = rep.divergedAt->value;
                Json parts = Json::array();
                for (const auto& p : rep.parts) parts.push_back(p.name);
                out["parts"] = std::move(parts);
            }
            if (rep.error) out["error"] = diag(*rep.error);
            if (rep.rebound()) {
                Json mm = Json::array();
                for (const auto& m : rep.mismatches) mm.push_back({{"what", m.what}, {"name", m.name}});
                out["mismatches"] = std::move(mm);
            }
            return out;
        }
        throw std::invalid_argument("unknown v2 op: " + kind);
    }
};
}  // namespace

Json v2Command(int argc, char** argv) {
    if (argc != 4) throw std::invalid_argument("v2 <project.haniya|dir> <request.json>");
    const auto request = Json::parse(readText(argv[3]));
    const auto& ops = request.at("ops");
    if (!ops.is_array()) throw std::invalid_argument("expected ops array");
    V2ObsHost host;
    if (request.contains("viewport")) {
        host.width = request.at("viewport").at(0).get<std::uint32_t>();
        host.height = request.at("viewport").at(1).get<std::uint32_t>();
    }
    host.open(argv[0], argv[2], request.value("seed", std::uint64_t{1}));
    Json result{{"backend", "vulkan"}, {"device", host.device->adapter().name},
                {"viewport", {host.width, host.height}}, {"results", Json::array()}};
    for (const auto& op : ops) {
        auto item = host.run(op);
        item["op"] = op.at("op");
        result["results"].push_back(std::move(item));
    }
    return result;
}

}  // namespace haniya
