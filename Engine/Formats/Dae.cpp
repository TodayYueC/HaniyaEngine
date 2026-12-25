// COLLADA 1.4 and 1.5, with pugixml. Meshes, hierarchy, materials, lights and cameras; everything arrives in meters with +Y up.
// Skins, morphs and animations are in DaeRig.cpp.
#include "Dae.hpp"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <numbers>

namespace haniya::formats {
namespace {
using namespace dae;
constexpr float degree = std::numbers::pi_v<float> / 180;

assets::Scan scanDae(std::string_view bytes) {
    const File file(bytes);
    assets::Scan out;
    eachIn(file.root(), "library_images", "image", [&](dae::Node image) {
        for (auto& place : placesOf(imageFile(image))) out.references.push_back({"images/" + nameOf(image), std::move(place), assets::Kind::Image});
    });
    return out;
}

base::Affine turned(base::Vec3 axis, float angle) {
    const float size = base::length(axis);
    if (size == 0) return {};
    world::Transform t;
    axis = axis * (std::sin(angle / 2) / size);
    t.rotation = {axis.x, axis.y, axis.z, std::cos(angle / 2)};
    return t.matrix();
}

struct Builder {
    const File& file;
    const Settings& settings;
    std::vector<Loss>& losses;
    ModelAsset model{};
    Looks looks;
    Keys keys{};
    std::map<std::string, std::vector<std::uint32_t>> meshes{};
    std::vector<dae::Node> inside{};  // Of the nodes being read: one that shows itself has no end.
    float meters = 1;
    double used = 0;
    std::size_t lights = 0, cameras = 0, count = 0;
    Places places{};
    Values moment{};  // Numbers to use instead of those of the file.
    std::set<std::string> unknown{};  // Materials that are not there.

    Builder(const File& f, const Source& source, const Settings& s, std::vector<Loss>& l) : file(f), settings(s), losses(l), looks(f, source, s, l, model) {}

    std::vector<float> numbers(dae::Node node, std::size_t size) const {
        const auto it = moment.find(node);
        return it == moment.end() ? file.numbers(node, size) : it->second;
    }

    base::Affine matrix(dae::Node node) const {
        const auto v = numbers(node, 16);  // Rows, one after another.
        base::Affine out;
        for (std::size_t k = 0; k < 3; ++k) out.axis[k] = {v[k], v[4 + k], v[8 + k]};
        out.origin = base::Vec3{v[3], v[7], v[11]} * meters;
        if (v[12] != 0 || v[13] != 0 || v[14] != 0 || v[15] != 1) fail(ErrorCode::Corrupt, file.at(node), "the last row of a matrix has to be 0 0 0 1");
        return out;
    }

    base::Affine transform(dae::Node node) const {
        base::Affine out;
        for (const auto step : node.children()) {
            const std::string_view kind = step.name();
            if (kind == "matrix") out = out * matrix(step);
            else if (kind == "translate") {
                const auto v = numbers(step, 3);
                base::Affine t;
                t.origin = base::Vec3{v[0], v[1], v[2]} * meters;
                out = out * t;
            } else if (kind == "rotate") {
                const auto v = numbers(step, 4);
                out = out * turned({v[0], v[1], v[2]}, v[3] * degree);
            } else if (kind == "scale") {
                const auto v = numbers(step, 3);
                base::Affine t;
                for (std::size_t k = 0; k < 3; ++k) t.axis[k] = t.axis[k] * v[k];
                out = out * t;
            } else if (kind == "lookat") {
                const auto v = numbers(step, 9);
                const base::Vec3 eye{v[0], v[1], v[2]}, up{v[6], v[7], v[8]};
                auto back = eye - base::Vec3{v[3], v[4], v[5]};
                auto right = base::cross(up, back);
                if (base::length(back) == 0 || base::length(right) == 0) fail(ErrorCode::Corrupt, file.at(step), "looks nowhere");
                back = back * (1 / base::length(back)), right = right * (1 / base::length(right));
                base::Affine t;
                t.axis = {right, base::cross(back, right), back};
                t.origin = eye * meters;
                out = out * t;
            } else if (kind == "skew") {
                // Moves what lies along the second axis by the tangent of the angle along the first.
                const auto v = numbers(step, 7);
                const base::Vec3 along{v[4], v[5], v[6]}, by{v[1], v[2], v[3]};
                const float slope = std::tan(v[0] * degree) / std::max(1e-12f, base::length(along) * base::length(by));
                base::Affine t;
                t.axis[0] = t.axis[0] + by * (along.x * slope), t.axis[1] = t.axis[1] + by * (along.y * slope), t.axis[2] = t.axis[2] + by * (along.z * slope);
                out = out * t;
            }
        }
        return out;
    }

    Shown shown(dae::Node instance, dae::Node geometry) {
        Shown out{geometry, {}, {}, {}, {}};
        for (const auto bind : instance.child("bind_material").child("technique_common").children("instance_material")) {
            const std::string symbol = bind.attribute("symbol").value();
            const std::string target = bind.attribute("target").value();
            out.materials[symbol] = file.seek(target);
            if (!out.materials[symbol] && unknown.insert(target).second) losses.push_back({file.at(bind), "material '" + target + "' is not in the file; using plain white"});
            for (const auto input : bind.children("bind_vertex_input"))
                out.sets[symbol][input.attribute("semantic").value()] = input.attribute("input_set").as_string("0");
        }
        return out;
    }

    std::vector<std::uint32_t> mesh(const Shown& what, dae::Node instance) {
        std::string once = what.geometry.attribute("id").value();
        for (const auto& [symbol, material] : what.materials) once += "|" + symbol + "=" + material.attribute("id").value();
        if (what.skin) once += "|" + std::to_string(instance.offset_debug());  // Every one has a skeleton of its own.
        if (what.morph) once += "|" + std::to_string(what.morph.offset_debug());
        const auto [it, added] = meshes.try_emplace(once);
        if (!added) return it->second;
        it->second = addMesh(model, file, what, keys.add("mesh", nameOf(what.geometry), meshes.size() - 1), meters, looks, settings, used, losses);
        if (what.skin || what.morph) places.meshes.push_back({what.skin, what.morph, what.skin ? *jointsOf(file, instance, what.skin) : std::vector<dae::Node>{}, it->second});
        return it->second;
    }

    void light(dae::Node from, const std::string& where, content::ObjectData& to) {
        const auto common = file.need(from, "technique_common");
        const auto kind = common.first_child();
        const std::string_view name = kind.name();
        if (name == "ambient") return losses.push_back({where, "light from everywhere is a setting of the whole world here; it is left out"});
        auto& light = to.light.emplace();
        const auto v = kind.child("color") ? file.numbers(kind.child("color"), 3) : std::vector<float>{1, 1, 1};
        const base::Vec3 color{toLinear(v[0]), toLinear(v[1]), toLinear(v[2])};
        if (name == "directional") return void((light.color = color, light.intensity = settings.lightScale));
        light.kind = name == "spot" ? render::LightKind::Spot : render::LightKind::Point;
        const auto number = [&](const char* element, float otherwise) { return kind.child(element) ? file.numbers(kind.child(element), 1)[0] : otherwise; };
        const float square = number("quadratic_attenuation", 0);
        setLamp(light, color, (square > 0 ? meters * meters / square : 1) * settings.lightScale, 0);
        if (square <= 0) {
            losses.push_back({where, "falls off with the square of the distance here, but not in the file"});
        }
        if (light.kind == render::LightKind::Spot) {
            light.outer = std::clamp(number("falloff_angle", 180) * degree / 2, .01f, 1.57f);
            light.inner = number("falloff_exponent", 0) > 0 ? 0 : light.outer * .9f;
        }
    }

    void camera(dae::Node from, content::ObjectData& to) const {
        const auto common = file.need(file.need(from, "optics"), "technique_common");
        const bool flat = bool(common.child("orthographic"));
        const auto kind = flat ? common.child("orthographic") : file.need(common, "perspective");
        const auto number = [&](const char* element) { return kind.child(element) ? std::optional(file.numbers(kind.child(element), 1)[0]) : std::nullopt; };
        const float aspect = number("aspect_ratio").value_or(16.f / 9);
        auto& lens = to.lens.emplace();
        lens.orthographic = flat;
        if (flat) lens.height = 2 * meters * number("ymag").value_or(number("xmag").value_or(1) / aspect);
        else if (const auto y = number("yfov")) lens.fovY = *y * degree;
        else lens.fovY = 2 * std::atan(std::tan(number("xfov").value_or(60) * degree / 2) / aspect);
        lens.nearPlane = std::max(1e-3f, number("znear").value_or(.1f) * meters);
        lens.farPlane = std::max(lens.nearPlane * 2, number("zfar").value_or(1000) * meters);
    }

    void add(dae::Node from, std::int32_t parent, const base::Affine& before) {
        if (std::find(inside.begin(), inside.end(), from) != inside.end()) fail(ErrorCode::Corrupt, file.at(from), "a node shows itself");
        inside.push_back(from);
        const auto self = std::int32_t(model.nodes.size());
        {
            NodeAsset node;
            node.name = nameOf(from);
            node.key = keys.add("node", node.name, count++);
            node.parent = parent;
            node.local = before * transform(from);
            model.nodes.push_back(std::move(node));
            places.nodes[from].push_back({self, before});
        }
        afford(settings, file.at(from), used + double(model.nodes.size()) * sizeof(NodeAsset));
        const auto show = [&](const Shown& what, dae::Node instance, const base::Affine* bind) {
            const auto parts = mesh(what, instance);
            if (!bind || *bind == base::Affine{}) {
                auto& all = model.nodes[std::size_t(self)].meshes;
                return void(all.insert(all.end(), parts.begin(), parts.end()));
            }
            NodeAsset node;  // Where a skin holds its mesh.
            node.name = "geometry";
            node.key = keys.add("node", model.nodes[std::size_t(self)].name + "/geometry", count++);
            node.parent = self;
            node.local = *bind;
            node.meshes = parts;
            model.nodes.push_back(std::move(node));
        };
        content::ObjectData object;
        const auto target = [&](dae::Node instance) { return file.find(instance.attribute("url").value(), instance); };
        for (const auto child : from.children()) {
            const std::string_view kind = child.name();
            if (kind == "instance_geometry") show(shown(child, target(child)), child, nullptr);
            else if (kind == "instance_controller") {
                auto controller = target(child);
                base::Affine bind;
                dae::Node skinned, morphed;
                while (std::string_view(controller.name()) == "controller") {
                    const auto skin = controller.child("skin"), morph = controller.child("morph");
                    if (skin && jointsOf(file, child, skin)) skinned = skin;
                    else if (skin) losses.push_back({file.at(child), "a joint of its skin is not in the file; the mesh keeps its rest pose"});
                    if (morph) morphed = morph;
                    if (const auto shape = skin.child("bind_shape_matrix"); shape && !skinned) bind = bind * matrix(shape);
                    if (!skin && !morph) fail(ErrorCode::Corrupt, file.at(controller), "a controller without skin or morph");
                    controller = file.find((skin ? skin : morph).attribute("source").value(), skin ? skin : morph);
                }
                auto what = shown(child, controller);
                what.skin = skinned, what.morph = morphed;
                show(what, child, &bind);
            } else if (kind == "instance_light") {
                ++lights;
                if (settings.lights) light(target(child), file.at(child), object);
            } else if (kind == "instance_camera") {
                ++cameras;
                if (settings.cameras) camera(target(child), object);
            } else if (kind == "instance_node") add(target(child), self, {});
            else if (kind == "node") add(child, self, {});
        }
        if (object != content::ObjectData{}) model.nodes[std::size_t(self)].object = std::move(object);
        inside.pop_back();
    }

    void scene() {
        const auto root = file.root();
        const auto asset = root.child("asset");
        std::string unit = asset.child("unit").attribute("meter").as_string("1");
        std::replace(unit.begin(), unit.end(), ',', '.');  // As older exporters write it in some languages.
        std::from_chars(unit.data(), unit.data() + unit.size(), meters = 0);
        require(meters > 0 && std::isfinite(meters), file.at(asset), "expected a unit larger than 0");
        const std::string_view up = asset.child("up_axis").text().as_string("Y_UP");
        auto& facts = model.facts;
        facts.units = unitName(double(meters));
        base::Affine upright;
        if (up == "Z_UP") {
            upright.axis = {base::Vec3{1, 0, 0}, base::Vec3{0, 0, -1}, base::Vec3{0, 1, 0}};
            facts.up = "+Z", facts.front = "-Y", facts.axisConversion = "+Z up, -Y front to +Y up, +Z front";
        } else if (up == "X_UP") {
            upright.axis = {base::Vec3{0, 1, 0}, base::Vec3{-1, 0, 0}, base::Vec3{0, 0, 1}};
            facts.up = "+X", facts.front = "+Z", facts.axisConversion = "+X up, +Z front to +Y up, +Z front";
        }
        dae::Node shownScene;
        if (const auto instance = root.child("scene").child("instance_visual_scene")) shownScene = file.find(instance.attribute("url").value(), instance);
        else shownScene = root.child("library_visual_scenes").child("visual_scene");
        if (!shownScene) fail(ErrorCode::Corrupt, file.at(root), "the file has no scene");
        for (const auto node : shownScene.children("node")) add(node, -1, upright);
        require(!model.nodes.empty(), file.at(shownScene), "the scene is empty");
        if (lights && !settings.lights) losses.push_back({"library_lights", std::to_string(lights) + " light(s) left out; { lights: true } brings them along"});
        if (cameras && !settings.cameras) losses.push_back({"library_cameras", std::to_string(cameras) + " camera(s) left out; { cameras: true } brings them along"});
        places.transform = [this](dae::Node node, const Values& values) {
            moment = values;
            const auto out = transform(node);
            moment.clear();
            return out;
        };
        readRig(model, file, places, meters, settings, losses);
    }
};

Value readDae(const Source& source, const Settings& settings, std::vector<Loss>& losses) {
    const File file(source.bytes);
    Builder builder(file, source, settings, losses);
    builder.scene();
    if (auto error = normalize(builder.model, settings.scale, settings.origin)) throw *error;
    return std::move(builder.model);
}

const Reader all[]{{"dae", readDae, scanDae}};
}
const std::span<const Reader> readers = all;
}
