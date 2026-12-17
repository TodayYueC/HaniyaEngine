#include "ModuleCommand.hpp"
#include "VulkanObservation.hpp"
#include <haniya/base/Digest.hpp>
#include <haniya/gameapi/Modules.hpp>

#include <algorithm>
#include <charconv>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <stdexcept>

namespace haniya {
namespace {
namespace fs = std::filesystem;
using Json = nlohmann::json;
constexpr std::uint32_t width = 320, height = 180;

template<class T> T require(base::Result<T> result) {
    if (auto* error = std::get_if<base::Error>(&result))
        throw std::runtime_error(error->path + ": " + error->message);
    return std::get<T>(std::move(result));
}
void check(const world::Status& status) {
    if (status) throw std::runtime_error(status->path + ": " + status->message);
}

std::string readText(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) throw std::runtime_error("cannot read " + file.string());
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

std::vector<fs::path> files(const fs::path& dir, std::string_view extension) {
    std::vector<fs::path> paths;
    for (const auto& entry : fs::directory_iterator(dir))
        if (entry.is_regular_file() && entry.path().extension().string() == extension)
            paths.push_back(entry.path());
    std::sort(paths.begin(), paths.end());
    return paths;
}

renderer::ShaderSource shaderSource(const std::string& name, std::string code) {
    renderer::ShaderSource source{name, std::move(code), {}};
    if (source.code.starts_with("// params:")) {
        std::istringstream names(source.code.substr(10, source.code.find('\n') - 10));
        for (std::string param; std::getline(names, param, ',');) {
            param.erase(0, param.find_first_not_of(" \t"));
            param.erase(param.find_last_not_of(" \t\r") + 1);
            if (!param.empty()) source.params.push_back(std::move(param));
        }
    }
    return source;
}

Json diagnostic(const base::Error& error) {
    return {{"code", base::codeName(error.code)}, {"path", error.path}, {"message", error.message}};
}

struct Shader {
    fs::path file;
    std::uint64_t version{}; // Successful publications of this name, not compile attempts.

    Json compile(renderer::Materials& materials, const std::string& name, std::string code) {
        auto error = materials.compile(shaderSource(name, std::move(code)));
        if (!error) ++version;
        Json result{{"name", name}, {"ok", !error}, {"shaderVersion", version}};
        if (error) {
            auto detail = diagnostic(*error);
            detail["file"] = "Shaders/" + file.filename().string();
            // MaterialCompiler maps Slang's #line back to "line N: ..." in the project file.
            const auto& message = error->message;
            if (message.starts_with("line ")) {
                unsigned line{};
                const auto end = message.data() + message.size();
                auto [ptr, ec] = std::from_chars(message.data() + 5, end, line);
                if (ec == std::errc{} && ptr != end && *ptr == ':') detail["line"] = line;
            } else if (error->path == "shader." + name && error->code != base::ErrorCode::Script) {
                // Invalid parameter names/counts come from the first-line declaration.
                detail["line"] = 1;
            }
            result["diagnostic"] = std::move(detail);
        }
        return result;
    }
};

std::uint64_t number(const Json& value, std::uint64_t maximum) {
    if (!value.is_number_integer() || value < 0 || value.get<std::uint64_t>() > maximum)
        throw std::invalid_argument("expected integer in 0.." + std::to_string(maximum));
    return value.get<std::uint64_t>();
}

Json frameInfo(const ObservedFrame& image) {
    const auto& key = image.frame->key;
    base::Hasher hash;
    hash.text({reinterpret_cast<const char*>(image.rgba.data()), image.rgba.size()});
    Json result{{"frameKey", {{"world", key.world}, {"frame", key.frame}, {"tick", key.tick}}},
                {"colorHash", base::hex(hash.value())}, {"fallbacks", image.stats.fallbacks},
                {"skipped", Json::array()}};
    for (const auto& skipped : image.frame->skipped)
        result["skipped"].push_back(diagnostic(skipped.error));
    return result;
}

// Compare actual attachments after re-rendering the same immutable frame. Count all
// differences outside the original shader's visible ID mask, including background.
Json differences(const ObservedFrame& before, const ObservedFrame& after, const std::string& name) {
    std::size_t changed = 0, outside = 0;
    for (std::size_t i = 0; i < before.ids.size(); ++i) {
        if (std::memcmp(before.rgba.data() + 4*i, after.rgba.data() + 4*i, 4) == 0) continue;
        ++changed;
        const auto* item = before.frame->item(before.ids[i]);
        if (!item || before.frame->materials.at(item->materialIndex).second.shader != name) ++outside;
    }
    return {{"changedPixels", changed}, {"outsideShaderPixels", outside},
            {"sameIds", before.ids == after.ids}, {"sameDepth", before.depth == after.depth}};
}

struct Session {
    render::Resources resources;
    world::World scene;
    world::Simulation simulation{scene};
    std::unique_ptr<gameapi::Modules> modules;
    render::FrameExtractor extractor;
    std::unique_ptr<gpu::Instance> instance = require(gpu::Instance::create({}));
    std::unique_ptr<gpu::Device> device = require(instance->createDevice());
    std::unique_ptr<gpu::ShaderCompiler> compiler = require(gpu::ShaderCompiler::create());
    std::unique_ptr<renderer::Materials> materials = require(renderer::Materials::create(*compiler));
    VulkanObservation observation{*device, *materials, resources, width, height};
    std::map<std::string, Shader> shaders;
    std::vector<gameapi::Source> sources;
    ObservedFrame image;
    std::uint64_t sequence{};

    Json start(const fs::path& root, std::uint64_t seed) {
        for (const auto& file : files(root / "Modules", ".lua"))
            sources.push_back({file.stem().string(), "Modules/" + file.filename().string(), readText(file)});
        if (sources.empty()) throw std::invalid_argument("expected Modules/*.lua");
        check(render::install(scene));
        check(world::installOrigins(scene));
        check(simulation.seed(seed));
        modules = require(gameapi::Modules::load(simulation, sources, {}, {&resources, {}}));
        check(simulation.start());
        Json initial = Json::array();
        if (fs::exists(root / "Shaders")) {
            for (const auto& file : files(root / "Shaders", ".slang")) {
                const auto name = file.stem().string();
                auto& shader = shaders[name];
                shader.file = file;
                initial.push_back(shader.compile(*materials, name, readText(file)));
            }
        }
        return initial;
    }

    ObservedFrame draw(std::shared_ptr<const render::Frame> frame) {
        check(observation.enqueue(frame));
        return require(observation.read(frame->key));
    }

    Json query(const Json& op) const {
        const auto& frame = *image.frame;
        Json result = frameInfo(image);
        result["hit"] = nullptr;
        std::size_t index = 0;
        if (op.contains("mesh")) {
            const auto name = op.at("mesh").get<std::string>();
            for (; index < image.ids.size(); ++index) {
                const auto* item = frame.item(image.ids[index]);
                if (item && frame.meshes.at(item->meshIndex).second == name) break;
            }
            if (index == image.ids.size()) return result;
        } else {
            index = number(op.at("y"), height - 1) * width + number(op.at("x"), width - 1);
        }
        const auto id = image.ids.at(index);
        result["pixel"] = {index % width, index / width};
        result["id"] = id;
        result["depth"] = image.depth.at(index);
        const auto* rgba = image.rgba.data() + 4*index;
        result["rgba"] = {rgba[0], rgba[1], rgba[2], rgba[3]};
        if (const auto* item = frame.item(id)) {
            const auto& shader = frame.materials.at(item->materialIndex).second.shader;
            const auto entry = shaders.find(shader);
            auto& hit = result["hit"];
            hit = {{"entitySlot", item->entity.slot}, {"generation", item->entity.generation},
                   {"mesh", frame.meshes.at(item->meshIndex).second}, {"meshVersion", item->meshVersion},
                   {"slot", item->slot}, {"material", frame.materialNames.at(item->materialIndex)},
                   {"materialSlot", item->material.slot}, {"materialGeneration", item->material.generation},
                   {"shader", shader}, {"shaderVersion", entry == shaders.end() ? 0 : entry->second.version},
                   {"origin", nullptr}};
            // No stepping between extraction, readback and this lookup.
            if (auto* origin = world::originOf(scene, item->entity)) {
                hit["origin"] = {{"module", origin->module}, {"system", origin->system},
                                 {"location", origin->location}, {"tick", origin->tick.value}};
                if (!origin->member.empty()) hit["origin"]["member"] = origin->member;
            }
        }
        return result;
    }

    Json run(const Json& op) {
        const auto kind = op.at("op").get<std::string>();
        if (kind == "describe") return Json::parse(modules->describe());
        if (kind == "reloadModule") {
            auto candidate = sources;
            const auto name = op.at("name").get<std::string>();
            auto it = std::find_if(candidate.begin(), candidate.end(), [&](const auto& m) { return m.name == name; });
            if (it == candidate.end()) throw std::invalid_argument("unknown module: " + name);
            it->text = op.at("code").get<std::string>();
            if (auto error = modules->reload(candidate))
                return {{"ok",false},{"diagnostic",diagnostic(*error)}};
            image = {};
            sources = std::move(candidate);
            return {{"ok",true},{"reloads",modules->reloads()}};
        }
        if (kind == "action") {
            if (!op.at("value").is_number()) throw std::invalid_argument("expected numeric action value");
            check(simulation.actions().queue(simulation.tick(), op.at("name").get<std::string>(), op.at("value").get<float>()));
            return {{"tick", simulation.tick().value}};
        }
        if (kind == "step") {
            auto count = number(op.at("count"), 1000000);
            if (count) image = {};
            for (; count; --count) require(simulation.step());
            return {{"tick", simulation.tick().value}};
        }
        if (kind != "query" && kind != "reload") throw std::invalid_argument("unknown module op: " + kind);
        if (!image.frame)
            image = draw(require(extractor.extract(scene, resources, ++sequence, nullptr, simulation.tick().value)));
        if (kind == "query") return query(op);

        const auto name = op.at("name").get<std::string>();
        auto it = shaders.find(name);
        if (it == shaders.end()) throw std::invalid_argument("unknown project shader: " + name);
        auto& shader = it->second;
        auto result = shader.compile(*materials, name, op.contains("code") ? op.at("code").get<std::string>() : readText(shader.file));
        auto next = draw(image.frame);
        result.update(frameInfo(next));
        result.update(differences(image, next, name));
        image = std::move(next);
        return result;
    }
};
}

nlohmann::json moduleCommand(int argc, char** argv) {
    if (argc != 4) throw std::invalid_argument("module <project> <request.json>");
    const auto request = Json::parse(readText(argv[3]));
    const auto& ops = request.at("ops");
    if (!ops.is_array()) throw std::invalid_argument("expected ops array");
    Session session;
    Json result{{"backend", "vulkan"}, {"device", session.device->adapter().name},
                {"viewport", {width, height}}, {"results", Json::array()}};
    result["shaders"] = session.start(argv[2], number(request.value("seed", Json(1)), UINT64_MAX));
    for (const auto& op : ops) {
        auto item = session.run(op);
        item["op"] = op.at("op");
        result["results"].push_back(std::move(item));
    }
    return result;
}
}
