// FBX of every version from 2000 on, text and binary, with ufbx. Meshes, hierarchy, materials, lines, lights and cameras;
// everything arrives in meters with +Y up.
#include "Fbx.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace haniya::formats {
namespace {
using namespace fbx;

[[noreturn]] void failed(const ufbx_error& e) {
    std::string why(text(e.description));
    if (e.info_length) why += why.empty() ? std::string(e.info, e.info_length) : " (" + std::string(e.info, e.info_length) + ")";
    const bool memory = e.type == UFBX_ERROR_MEMORY_LIMIT || e.type == UFBX_ERROR_OUT_OF_MEMORY || e.type == UFBX_ERROR_ALLOCATION_LIMIT;
    fail(memory ? ErrorCode::OutOfRange : e.type == UFBX_ERROR_UNSUPPORTED_VERSION ? ErrorCode::Unsupported : ErrorCode::Corrupt, {},
         memory ? why + "; raise limits.resourceMemoryMiB in project.haniya" : why);
}

Scene open(std::string_view bytes, ufbx_load_opts& options) {
    options.file_format = UFBX_FILE_FORMAT_FBX;
    options.ignore_animation = true;
    options.use_blender_pbr_material = true;
    ufbx_error error;
    Scene scene(ufbx_load_memory(bytes.data(), bytes.size(), &options, &error));
    if (!scene) failed(error);
    return scene;
}

assets::Scan scanFbx(std::string_view bytes) {
    ufbx_load_opts options{};
    options.ignore_geometry = true;
    const auto scene = open(bytes, options);
    assets::Scan out;
    for (const auto* texture : scene->textures) {
        if (texture->type != UFBX_TEXTURE_FILE || texture->content.size || (texture->video && texture->video->content.size)) continue;
        const auto field = "textures/" + std::string(text(texture->name));
        auto places = placesOf(fileOf(*texture));
        if (places.empty()) places = placesOf(text(texture->absolute_filename));
        for (auto& place : places) out.references.push_back({field, std::move(place), assets::Kind::Image});
    }
    return out;
}

const char* axisName(ufbx_coordinate_axis axis) {
    static constexpr const char* names[]{"+X", "-X", "+Y", "-Y", "+Z", "-Z"};
    return axis < UFBX_COORDINATE_AXIS_UNKNOWN ? names[axis] : "+Y";
}

struct Builder {
    const ufbx_scene& scene;
    const Settings& settings;
    std::vector<Loss>& losses;
    bool blender;
    ModelAsset model{};
    Looks looks;
    Keys keys{};
    // Meshes that several nodes show, unless each wears something of its own.
    std::map<std::pair<const ufbx_element*, std::vector<const ufbx_material*>>, std::vector<std::uint32_t>> meshes{};
    double used = 0;

    Builder(const Source& source, const Settings& s, std::vector<Loss>& l, const ufbx_scene& read, bool fromBlender)
        : scene(read), settings(s), losses(l), blender(fromBlender), looks(source, s, l, model) {}

    std::vector<std::uint32_t> shown(const ufbx_node& node) {
        const auto* what = node.attrib;
        if (!what) return {};
        const auto type = what->type;
        if (type == UFBX_ELEMENT_NURBS_TRIM_SURFACE || type == UFBX_ELEMENT_PROCEDURAL_GEOMETRY) losses.push_back({"nodes/" + std::string(text(node.name)), "geometry of this kind is left out; convert it to a mesh"});
        if (type != UFBX_ELEMENT_MESH && type != UFBX_ELEMENT_LINE_CURVE && type != UFBX_ELEMENT_NURBS_CURVE && type != UFBX_ELEMENT_NURBS_SURFACE) return {};
        const auto [it, added] = meshes.try_emplace({what, {node.materials.begin(), node.materials.end()}});
        if (!added) return it->second;
        // Meshes are often without a name of their own; the first node that shows one gives it.
        const auto key = keys.add("mesh", what->name.length ? text(what->name) : text(node.name), what->typed_id);
        ufbx_error error;
        if (type == UFBX_ELEMENT_MESH) it->second = addMesh(model, *node.mesh, node.materials, key, looks, settings, used, losses);
        else if (type == UFBX_ELEMENT_LINE_CURVE) it->second = addCurve(model, *ufbx_as_line_curve(what), node.materials, key, looks);
        else if (type == UFBX_ELEMENT_NURBS_CURVE) {
            const std::unique_ptr<ufbx_line_curve, decltype(&ufbx_free_line_curve)> curve(ufbx_tessellate_nurbs_curve(ufbx_as_nurbs_curve(what), nullptr, &error), &ufbx_free_line_curve);
            if (!curve) failed(error);
            it->second = addCurve(model, *curve, node.materials, key, looks);
        } else {
            const std::unique_ptr<ufbx_mesh, decltype(&ufbx_free_mesh)> surface(ufbx_tessellate_nurbs_surface(ufbx_as_nurbs_surface(what), nullptr, &error), &ufbx_free_mesh);
            if (!surface) failed(error);
            it->second = addMesh(model, *surface, node.materials, key, looks, settings, used, losses);
        }
        return it->second;
    }

    void light(const ufbx_light& from, const std::string& name, content::ObjectData& to) {
        auto& light = to.light.emplace();
        light.castShadows = from.cast_shadows;
        // Blender writes no colour for white light, though its files say that this would mean light gray.
        const auto& own = from.props.props;
        const bool given = !blender || std::any_of(own.begin(), own.end(), [](const ufbx_prop& p) { return text(p.name) == "Color"; });
        const auto color = given ? vec(from.color) : base::Vec3{1, 1, 1};
        // Blender says how many watts a lamp gives off in all directions, or how many arrive from the sun, and white gives back
        // a pi-th of them. In other programs an intensity of 1 makes white 1, as it does here.
        constexpr float pi = std::numbers::pi_v<float>;
        const float strength = std::max(0.f, float(from.intensity)) * settings.lightScale * (!blender ? 1 : from.type == UFBX_LIGHT_DIRECTIONAL ? 1 / pi : .25f / (pi * pi));
        if (from.type == UFBX_LIGHT_DIRECTIONAL) {
            light.color = color, light.intensity = strength;
            return;
        }
        light.kind = from.type == UFBX_LIGHT_SPOT ? render::LightKind::Spot : render::LightKind::Point;
        setLamp(light, color, strength, 0);
        if (light.kind == render::LightKind::Spot) {
            const float half = std::numbers::pi_v<float> / 360;
            light.outer = std::clamp(float(from.outer_angle) * half, .01f, 1.57f);
            light.inner = std::clamp(float(from.inner_angle) * half, 0.f, light.outer);
        }
        if (from.type == UFBX_LIGHT_AREA || from.type == UFBX_LIGHT_VOLUME) losses.push_back({name, "a light with an area shines from its centre (planned for M4-H)"});
        else if (!blender && from.decay != UFBX_LIGHT_DECAY_QUADRATIC) losses.push_back({name, "falls off with the square of the distance here, but not in the other program"});
    }

    void camera(const ufbx_camera& from, content::ObjectData& to) const {
        const float meters = scene.metadata.space_conversion == UFBX_SPACE_CONVERSION_ADJUST_TRANSFORMS ? float(scene.settings.unit_meters) : 1;
        auto& lens = to.lens.emplace();
        lens.orthographic = from.projection_mode == UFBX_PROJECTION_MODE_ORTHOGRAPHIC;
        if (lens.orthographic) lens.height = float(from.orthographic_size.y);
        else lens.fovY = float(from.field_of_view_deg.y) * std::numbers::pi_v<float> / 180;
        lens.nearPlane = std::max(1e-3f, float(from.near_plane) * meters);
        lens.farPlane = std::max(lens.nearPlane * 2, float(from.far_plane) * meters);
    }

    void nodes() {
        std::vector<std::pair<const ufbx_node*, std::int32_t>> todo;
        const auto below = [&](const ufbx_node& node, std::int32_t self) {
            // Of several versions for different distances the first is the finest; the engine makes its own coarser ones.
            const auto* levels = node.attrib_type == UFBX_ELEMENT_LOD_GROUP ? ufbx_as_lod_group(node.attrib) : nullptr;
            if (levels && node.children.count > 1) losses.push_back({"nodes/" + std::string(text(node.name)), "the finest of " + std::to_string(node.children.count) + " levels of detail is used"});
            for (auto i = levels ? std::min<std::size_t>(1, node.children.count) : node.children.count; i > 0; --i) todo.emplace_back(node.children.data[i - 1], self);
        };
        below(*scene.root_node, -1);
        while (!todo.empty()) {
            const auto [from, parent] = todo.back();
            todo.pop_back();
            NodeAsset node;
            node.name = text(from->name);
            node.key = keys.add("node", node.name, from->typed_id);
            node.parent = parent;
            const auto& m = from->node_to_parent;
            for (int k = 0; k < 3; ++k) node.local.axis[std::size_t(k)] = vec(m.cols[k]);
            node.local.origin = vec(m.cols[3]);
            node.meshes = shown(*from);
            content::ObjectData object;
            object.visible = from->visible;
            if (from->light && settings.lights) light(*from->light, node.key, object);
            if (from->camera && settings.cameras) camera(*from->camera, object);
            if (object != content::ObjectData{}) node.object = std::move(object);
            const auto self = std::int32_t(model.nodes.size());
            model.nodes.push_back(std::move(node));
            below(*from, self);
        }
    }

    void about() {
        auto& facts = model.facts;
        facts.units = unitName(double(scene.settings.unit_meters));
        const auto& axes = scene.settings.axes;
        facts.up = axisName(axes.up), facts.front = axisName(axes.front);
        if (axes.up != UFBX_COORDINATE_AXIS_POSITIVE_Y || axes.front != UFBX_COORDINATE_AXIS_POSITIVE_Z || axes.right != UFBX_COORDINATE_AXIS_POSITIVE_X)
            facts.axisConversion = facts.up + " up, " + facts.front + " front to +Y up, +Z front";
        if (scene.lights.count && !settings.lights) losses.push_back({"lights", std::to_string(scene.lights.count) + " light(s) left out; { lights: true } brings them along"});
        if (scene.cameras.count && !settings.cameras) losses.push_back({"cameras", std::to_string(scene.cameras.count) + " camera(s) left out; { cameras: true } brings them along"});
        if (scene.anim_curves.count || scene.anim_values.count) losses.push_back({"animations", "animation left out (planned for M4-C)"});
        for (const auto& warning : scene.metadata.warnings) losses.push_back({"file", std::string(text(warning.description)) + (warning.count > 1 ? " (" + std::to_string(warning.count) + " times)" : "")});
    }
};

Value readFbx(const Source& source, const Settings& settings, std::vector<Loss>& losses) {
    ufbx_load_opts peek{};
    peek.ignore_all_content = true;
    const auto exporter = open(source.bytes, peek)->metadata.exporter;
    const bool blender = exporter == UFBX_EXPORTER_BLENDER_BINARY || exporter == UFBX_EXPORTER_BLENDER_ASCII;

    ufbx_load_opts options{};
    options.temp_allocator.memory_limit = options.result_allocator.memory_limit = std::max<std::size_t>(settings.limit.bytes, 1);
    options.target_axes = options.target_camera_axes = options.target_light_axes = ufbx_axes_right_handed_y_up;
    options.target_unit_meters = 1;
    // Blender writes meters as centimeters with nodes a hundred times as large, which cancel out; elsewhere nodes stay as they are.
    options.space_conversion = blender ? UFBX_SPACE_CONVERSION_ADJUST_TRANSFORMS : UFBX_SPACE_CONVERSION_MODIFY_GEOMETRY;
    options.geometry_transform_handling = UFBX_GEOMETRY_TRANSFORM_HANDLING_MODIFY_GEOMETRY;
    options.inherit_mode_handling = UFBX_INHERIT_MODE_HANDLING_COMPENSATE;
    options.geometry_transform_helper_name = {"geometry", 8};
    options.scale_helper_name = {"scale", 5};
    options.generate_missing_normals = true;
    const auto scene = open(source.bytes, options);
    Builder reader(source, settings, losses, *scene, blender);
    reader.about();
    reader.nodes();
    require(!reader.model.nodes.empty(), "nodes", "the file has no objects");
    if (auto error = normalize(reader.model, settings.scale, settings.origin)) throw *error;
    return std::move(reader.model);
}

const formats::Reader all[]{{"fbx", readFbx, scanFbx}};
}
const std::span<const Reader> readers = all;
}
