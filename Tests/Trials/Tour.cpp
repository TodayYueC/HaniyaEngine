#include "Tour.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <fstream>
#include <sstream>

namespace trial {
namespace {
using Json = nlohmann::json;
using Path = std::filesystem::path;
using Label = haniya::text::Label;

#ifndef HANIYA_TOUR_REPLAY
void write(const Path& path, const std::string& data) {
    std::ofstream stream;
    stream.exceptions(std::ios::failbit | std::ios::badbit);
    stream.open(path, std::ios::binary);
    stream << data;
    stream.close();
}

struct Snapshot {
    std::shared_ptr<const r::Frame> frame;
    std::string pixels;
    std::vector<std::uint32_t> ids;
};

Snapshot observe(Tour& tour, std::uint64_t number) {
    auto frame = take(r::extract(tour.world, tour.resources, number));
    if (!frame->skipped.empty()) throw std::runtime_error("incomplete tour snapshot");
    auto& gpu = tour.backend;
    check(gpu.cache().prepare(*frame));
    Sample sample{};
    gpu.draw(*frame, sample);
    std::ostringstream color;
    gpu.capture(color);
    auto ids = gpu.captureIds(*frame);
    gpu.cache().complete(number, tour.resources);
    if (ids.size() != width * height || color.str().size() != width * height * 4)
        throw std::runtime_error("incomplete tour readback");
    return {std::move(frame), color.str(), std::move(ids)};
}

std::size_t differences(const Snapshot& a, const Snapshot& b, r::EntityHandle only = {}) {
    std::size_t count = 0;
    for (std::size_t i = 0; i < a.ids.size(); ++i) {
        if (a.pixels.compare(i * 4, 4, b.pixels, i * 4, 4) == 0) continue;
        const auto* item = b.frame->item(b.ids[i]);
        if (only.valid() && (!item || item->entity != only))
            throw std::runtime_error("edit changed a different object");
        ++count;
    }
    if (!count) throw std::runtime_error("tour edit produced no visible change");
    return count;
}
#endif
}

void Tour::change(r::EntityHandle target, const std::string& text) {
    if (labels) {
        auto* label = world.find<Label>(target);
        if (!label) throw std::runtime_error("saved station no longer exists");
        label->text = text;
        check(labels->update(world));
    } else {
        auto* instance = world.find<r::MeshInstance>(target);
        if (!instance || instance->materials[0] != windows) throw std::runtime_error("stale window selection");
        auto material = *resources.material(windows);
        material.shader = "window";
        auto tx = resources.begin();
        auto handle = take(tx.material(material));
        check(tx.commit());
        instance->materials[0] = handle;
    }
}

void Tour::reopen(const Path& folder) {
    Json edit;
    std::ifstream(folder / (labels ? "station.json" : "window.json")) >> edit;
    if (!labels) {
        std::string code;
#ifndef HANIYA_TOUR_REPLAY
        std::ifstream in(folder / "window.slang", std::ios::binary);
        if (!in) throw std::runtime_error("missing saved shader");
        code.assign(std::istreambuf_iterator<char>(in), {});
#endif
        check(backend.windowShader(code));
        world.find<r::Light>(sunlight)->intensity = edit.at("intensity").get<float>();
    }
    change({world.id(), edit.at("slot"), edit.at("generation")}, edit.value("text", ""));
}

#ifndef HANIYA_TOUR_REPLAY
void Tour::save(const Path& folder, std::uint64_t number) {
    const auto stem = folder / (labels ? "station" : "window");
    for (const auto* ext : {".json", ".rgba", ".ids", ".slang"})
        if (std::filesystem::exists(stem.string() + ext))
            throw std::runtime_error("tour destination already contains an edit");
    auto initial = observe(*this, number++);
    std::vector<unsigned> coverage(initial.frame->items.size() + 1);
    for (auto id : initial.ids) ++coverage.at(id);
    const r::DrawItem* selected = nullptr;
    for (const auto& item : initial.frame->items) {
        if (!item.pick || !coverage[item.pick]) continue;
        if (labels ? !world.has<Label>(item.entity) : item.material != windows) continue;
        if (!selected || coverage[item.pick] > coverage[selected->pick]) selected = &item;
    }
    if (!selected) throw std::runtime_error("no visible edit target");
    const auto target = selected->entity;
    Json edit{{"slot", target.slot}, {"generation", target.generation}, {"pick", selected->pick},
              {"visiblePixels", coverage[selected->pick]}};
    Snapshot saved;
    if (labels) {
        const std::string name = "Central";
        edit["oldText"] = world.find<Label>(target)->text;
        edit["text"] = name;
        change(target, name);
        saved = observe(*this, number++);
        edit["textPixels"] = differences(initial, saved);
    } else {
        auto& sun = *world.find<r::Light>(sunlight);
        sun.intensity *= .55f;
        edit["intensity"] = sun.intensity;
        auto lit = observe(*this, number++);
        edit["lightPixels"] = differences(initial, lit);
        check(backend.windowShader("float4 shade(Surface s) { return standard(s); }"));
        change(target, {});
        auto before = observe(*this, number++);
        auto error = backend.windowShader("float4 shade(Surface s) {\n return missingColor;\n}");
        if (!error || error->path != "shader.window" || !error->message.starts_with("line 2:"))
            throw std::runtime_error("missing shader error location");
        edit["diagnostic"] = "window.slang: " + error->message;
        auto failed = observe(*this, number++);
        if (failed.pixels != before.pixels || failed.ids != before.ids)
            throw std::runtime_error("failed compile changed frame");
        const std::string fixed = "float4 shade(Surface s) {\n return float4(1, .22, .04, 1);\n}\n";
        check(backend.windowShader(fixed));
        saved = observe(*this, number++);
        if (saved.ids != before.ids) throw std::runtime_error("shader repair changed selection");
        edit["shaderPixels"] = differences(before, saved, target);
        write(stem.string() + ".slang", fixed);
    }
    write(stem.string() + ".rgba", saved.pixels);
    write(stem.string() + ".ids", std::string(reinterpret_cast<const char*>(saved.ids.data()), saved.ids.size() * 4));
    write(stem.string() + ".json", edit.dump(2));
}
#endif
}
