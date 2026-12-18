#include "V2Command.hpp"
#include "Png.hpp"
#include "V2PipelineJson.hpp"
#include "V2Shaders.hpp"
#include "V2Text.hpp"
#include "VulkanObservation.hpp"
#include <haniya/base/Digest.hpp>
#include <haniya/runtime/Session.hpp>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#elif defined(__linux__)
#include <unistd.h>
#endif

namespace haniya {
namespace {
namespace fs = std::filesystem;
using Json = nlohmann::json;

fs::path executableDirectory(const char* argv0) {
#ifdef _WIN32
    wchar_t buf[MAX_PATH * 4];
    const DWORD n = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(std::size(buf)));
    if (n > 0 && n < std::size(buf)) return fs::path(buf).parent_path();
#elif defined(__linux__)
    char buf[4096];
    const ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (n > 0) { buf[n] = '\0'; return fs::path(buf).parent_path(); }
#endif
    std::error_code ec;
    const auto p = fs::absolute(fs::path(argv0 ? argv0 : ""), ec);
    return ec ? fs::current_path() : p.parent_path();
}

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
        {"iblRebuilds", img.stats.iblRebuilds},
        {"fallbacks", img.stats.fallbacks},
        {"skipped", std::move(skipped)},
    };
}

std::string envLoader() {
#if defined(_MSC_VER)
    char* value = nullptr;
    std::size_t size = 0;
    std::string out;
    if (_dupenv_s(&value, &size, "HANIYA_VULKAN_LOADER") == 0 && value) {
        out = value;
        std::free(value);
    }
    return out;
#else
    const char* value = std::getenv("HANIYA_VULKAN_LOADER");
    return value ? value : "";
#endif
}

struct V2ObsHost {
    std::uint32_t width = 320, height = 180;
    std::unique_ptr<gpu::Instance> instance;
    std::unique_ptr<gpu::Device> device;
    std::unique_ptr<gpu::ShaderCompiler> compiler;
    std::unique_ptr<renderer::Materials> materials;
    std::unique_ptr<V2TextBridge> textBridge;
    std::unique_ptr<runtime::Session> session;
    std::unique_ptr<VulkanObservation> observation;
    ObservedFrame image;
    std::uint64_t sequence{};
    bool hasMouse{false};
    std::string skyShader_, fogShader_;
    float envTime_{0.0f};
    std::optional<renderer::Atmosphere> atmosphere_;
    renderer::RenderPipelineDesc pipeline_;

    explicit V2ObsHost(const gpu::InstanceOptions& opts)
        : instance(require(gpu::Instance::create(opts))),
          device(require(instance->createDevice())),
          compiler(require(gpu::ShaderCompiler::create())),
          materials(require(renderer::Materials::create(*compiler))) {}

    void open(const char* argv0, const fs::path& projectPath, std::uint64_t seed) {
        const auto manifest = require(runtime::loadProject(projectPath));
        check(v2shaders::loadProjectShaders(manifest, *materials));
        const fs::path exeDir = executableDirectory(argv0);
        textBridge = std::make_unique<V2TextBridge>(exeDir / "fonts/NotoSans-Regular.ttf",
                                                    exeDir / "fonts/NotoSansSC-Regular.otf");
        auto callbacks = textBridge->callbacks(manifest);
        callbacks.compileShader = [this](const script::ShaderCompileRequest& req) -> world::Status {
            return materials->compile(v2shaders::requestToShaderSource(req));
        };
        callbacks.setAtmosphere = [this](const std::optional<script::AtmosphereDesc>& desc) -> world::Status {
            atmosphere_ = desc ? std::optional<renderer::Atmosphere>(v2pipeline::toRendererAtmosphere(*desc)) : std::nullopt;
            if (observation) observation->setAtmosphere(atmosphere_);
            return {};
        };
        callbacks.setRenderPipeline = [this](const script::RenderPipelineDesc& desc) -> world::Status {
            pipeline_ = v2pipeline::toRendererPipeline(desc);
            if (observation) observation->setRenderPipeline(pipeline_);
            return {};
        };
        session = require(runtime::Session::open(manifest.manifestPath, seed, std::move(callbacks)));
        script::InputState in = session->input();
        in.width = in.logicalWidth = width;
        in.height = in.logicalHeight = height;
        session->setInput(in);
        observation = std::make_unique<VulkanObservation>(*device, *materials, session->resources(), width, height);
        observation->setEnvironment(skyShader_, fogShader_, envTime_);
        observation->setAtmosphere(atmosphere_);
        observation->setRenderPipeline(pipeline_);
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
            Json m = session->host().metrics();
            for (const auto& [k, v] : session->extensions().metrics()) m[k] = v;
            doc["metrics"] = std::move(m);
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
            observation->setEnvironment(skyShader_, fogShader_, envTime_);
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
                    std::array<std::uint8_t, script::InputState::keyCount> next{};
                    for (const auto& k : op.at("keysDown")) {
                        if (!k.is_number_integer()) throw std::invalid_argument("keysDown expects integer scancodes");
                        const auto code = k.get<std::int64_t>();
                        if (code < 0 || code >= static_cast<std::int64_t>(script::InputState::keyCount))
                            throw std::invalid_argument("scancode out of range");
                        next[static_cast<std::size_t>(code)] = 1;
                    }
                    for (std::size_t i = 0; i < script::InputState::keyCount; ++i) {
                        if (!in.keysDown[i] && next[i]) in.keysPressed[i] = 1;
                        if (in.keysDown[i] && !next[i]) in.keysReleased[i] = 1;
                    }
                    in.keysDown = next;
                }
                if (op.contains("mouse")) {
                    const float mx = op.at("mouse").at(0).get<float>();
                    const float my = op.at("mouse").at(1).get<float>();
                    if (hasMouse) { in.mouseDx += mx - in.mouseX; in.mouseDy += my - in.mouseY; }
                    in.mouseX = mx;
                    in.mouseY = my;
                    hasMouse = true;
                }
                if (op.contains("mouseDown")) {
                    std::array<std::uint8_t, script::InputState::mouseButtonCount> next{};
                    for (const auto& b : op.at("mouseDown")) {
                        if (!b.is_number_integer()) throw std::invalid_argument("mouseDown expects integer buttons");
                        const auto btn = b.get<std::int64_t>();
                        if (btn < 0 || btn >= static_cast<std::int64_t>(script::InputState::mouseButtonCount))
                            throw std::invalid_argument("mouse button out of range");
                        next[static_cast<std::size_t>(btn)] = 1;
                    }
                    for (std::size_t i = 0; i < script::InputState::mouseButtonCount; ++i) {
                        if (!in.mouseDown[i] && next[i]) in.mousePressed[i] = 1;
                        if (in.mouseDown[i] && !next[i]) in.mouseReleased[i] = 1;
                    }
                    in.mouseDown = next;
                }
                if (op.contains("wheel")) {
                    in.wheelX += op.at("wheel").at(0).get<float>();
                    in.wheelY += op.at("wheel").at(1).get<float>();
                }
                if (op.contains("text")) in.text += op.at("text").get<std::string>();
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
            Json m = session->host().metrics();
            for (const auto& [k, v] : session->extensions().metrics()) m[k] = v;
            return {{"tick", session->simulation().tick().value}, {"metrics", std::move(m)}};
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
                const float t = op.at("time").get<float>();
                if (!std::isfinite(t)) throw std::invalid_argument("env.time must be finite");
                envTime_ = t;
            }
            observation->setEnvironment(skyShader_, fogShader_, envTime_);
            image = {};
            return {{"skyShader", skyShader_}, {"fogShader", fogShader_}, {"time", envTime_}};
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
    bool validation = false;
    bool requireValidation = false;
    std::vector<const char*> positional;
    for (int i = 2; i < argc; ++i) {
        const std::string_view arg = argv[i];
        if (arg == "--validation") {
            validation = true;
        } else if (arg == "--require-validation") {
            validation = true;
            requireValidation = true;
        } else if (arg.starts_with("--")) {
            throw std::invalid_argument("v2 [--validation] [--require-validation] <project.haniya|dir> <request.json>");
        } else {
            positional.push_back(argv[i]);
        }
    }
    if (positional.size() != 2)
        throw std::invalid_argument("v2 [--validation] [--require-validation] <project.haniya|dir> <request.json>");

    const auto request = Json::parse(readText(positional[1]));
    const auto& ops = request.at("ops");
    if (!ops.is_array()) throw std::invalid_argument("expected ops array");

    gpu::InstanceOptions instOpts;
    if (validation) {
        instOpts.validation = true;
        instOpts.loader = envLoader();
    }
    V2ObsHost host(instOpts);
    if (requireValidation && !host.instance->validating())
        throw std::runtime_error("vulkan validation layer required (--require-validation) but unavailable");

    if (request.contains("viewport")) {
        const auto& vp = request.at("viewport");
        if (!vp.is_array() || vp.size() != 2) throw std::invalid_argument("viewport must be [width, height]");
        host.width = vp.at(0).get<std::uint32_t>();
        host.height = vp.at(1).get<std::uint32_t>();
        if (host.width == 0 || host.height == 0 || host.width > 4096 || host.height > 4096)
            throw std::invalid_argument("viewport must be 1..4096");
    }
    host.open(argv[0], positional[0], request.value("seed", std::uint64_t{1}));
    Json result{{"backend", "vulkan"}, {"device", host.device->adapter().name},
                {"viewport", {host.width, host.height}}, {"results", Json::array()}};
    for (const auto& op : ops) {
        auto item = host.run(op);
        item["op"] = op.at("op");
        result["results"].push_back(std::move(item));
    }
    // Tear down GPU objects while session/resources stay alive so destruction-time VVL issues are captured.
    host.image = {};
    host.observation.reset();
    host.materials.reset();
    if (host.device) (void)host.device->waitIdle();
    host.device.reset();
    if (validation) {
        const auto d = host.instance->diagnostics();
        if (d.errors > 0 || d.warnings > 0) {
            std::ostringstream msg;
            msg << "vulkan validation failed: " << d.errors << " error(s), " << d.warnings << " warning(s)";
            const std::size_t show = std::min<std::size_t>(d.messages.size(), 8);
            for (std::size_t i = 0; i < show; ++i) msg << "\n  " << d.messages[i];
            throw std::runtime_error(msg.str());
        }
    }
    return result;
}

}  // namespace haniya
