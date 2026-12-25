// What makes meshes bend, as scripts write and read it: skins, shapes, skeletons and clips.
#include "Internal.hpp"
#include <haniya/content/Codec.hpp>
#include <cmath>

namespace haniya::script {
namespace {
using content::Track;

Error wrong(std::string path, std::string text) { return {ErrorCode::InvalidValue, std::move(path), std::move(text)}; }

struct Property {  // Freed with the block.
    JSContext* ctx;
    JSValue value;
    Property(JSContext* c, JSValueConst of, const char* name) : ctx(c), value(JS_GetPropertyStr(c, of, name)) {}
    Property(JSContext* c, JSValueConst of, std::uint32_t index) : ctx(c), value(JS_GetPropertyUint32(c, of, index)) {}
    Property(const Property&) = delete;
    Property& operator=(const Property&) = delete;
    ~Property() { JS_FreeValue(ctx, value); }
    explicit operator bool() const { return !JS_IsUndefined(value); }
    operator JSValueConst() const { return value; }
};

template<class Each> Status eachOf(JSContext* ctx, JSValueConst list, const std::string& path, Each&& each) {
    if (!JS_IsArray(list)) return wrong(path, "expected an array");
    std::int64_t count = 0;
    JS_GetLength(ctx, list, &count);
    for (std::int64_t i = 0; i < count; ++i) {
        const Property item(ctx, list, std::uint32_t(i));
        const auto where = path + "[" + std::to_string(i) + "]";
        if (!JS_IsObject(item)) return wrong(where, "expected an object");
        if (auto error = each(item, where)) return error;
    }
    return {};
}

template<class T> Status wholes(JSContext* ctx, JSValueConst v, const std::string& path, double most, std::vector<T>& out) {
    std::vector<double> numbers;
    if (!jsReadNumbers(ctx, v, numbers)) return wrong(path, "expected whole numbers");
    out.resize(numbers.size());
    for (std::size_t i = 0; i < numbers.size(); ++i) {
        if (numbers[i] < 0 || numbers[i] > most || numbers[i] != std::floor(numbers[i])) return Error{ErrorCode::OutOfRange, path + "[" + std::to_string(i) + "]", "expected a whole number from 0 to " + std::to_string(std::uint64_t(most))};
        out[i] = T(numbers[i]);
    }
    return {};
}

Status vectors(JSContext* ctx, JSValueConst of, const char* name, const std::string& path, std::vector<base::Vec3>& out) {
    const Property v(ctx, of, name);
    if (!v) return {};
    std::vector<float> flat;
    if (!jsReadFloats(ctx, v, flat) || flat.size() % 3) return wrong(path + "." + name, "expected three numbers for each vertex");
    out.resize(flat.size() / 3);
    for (std::size_t i = 0; i < out.size(); ++i) out[i] = {flat[i * 3], flat[i * 3 + 1], flat[i * 3 + 2]};
    return {};
}

Status readSkin(JSContext* ctx, JSValueConst v, std::size_t vertices, const std::string& path, render::MeshSkin& skin) {
    if (!JS_IsObject(v)) return wrong(path, "expected { joints, weights }");
    if (auto error = wholes(ctx, Property(ctx, v, "joints"), path + ".joints", 65535, skin.joints)) return error;
    if (!jsReadFloats(ctx, Property(ctx, v, "weights"), skin.weights) || skin.weights.size() != skin.joints.size()) return wrong(path + ".weights", "expected as many numbers as there are joints");
    if (!vertices || skin.joints.empty() || skin.joints.size() % vertices) return wrong(path + ".joints", std::to_string(skin.joints.size()) + " do not share out among " + std::to_string(vertices) + " vertices");
    skin.perVertex = std::uint32_t(skin.joints.size() / vertices);
    for (const float w : skin.weights) if (!(w >= 0)) return wrong(path + ".weights", "a weight cannot be below 0");
    std::size_t most = 0;
    for (const auto j : skin.joints) most = std::max<std::size_t>(most, j + std::size_t(1));
    std::vector<std::uint32_t> binds;
    if (const Property own(ctx, v, "binds"); own) {
        if (auto error = wholes(ctx, own, path + ".binds", UINT32_MAX - 1., binds)) return error;
        if (binds.size() < most) return Error{ErrorCode::OutOfRange, path + ".joints", "names bind " + std::to_string(most - 1) + " of " + std::to_string(binds.size())};
    } else for (std::uint32_t i = 0; i < most; ++i) binds.push_back(i);
    std::vector<float> inverse;
    if (const Property own(ctx, v, "inverse"); own)
        if (!jsReadFloats(ctx, own, inverse) || inverse.size() % 12 || inverse.size() / 12 < binds.size()) return wrong(path + ".inverse", "expected 12 numbers for each joint: its axes and its place");
    for (std::size_t i = 0; i < binds.size(); ++i) {
        auto& bind = skin.binds.emplace_back();
        bind.joint = binds[i];
        if (const float* f = inverse.empty() ? nullptr : &inverse[i * 12]) bind.inverse = {{{{f[0], f[1], f[2]}, {f[3], f[4], f[5]}, {f[6], f[7], f[8]}}}, {f[9], f[10], f[11]}};
    }
    return {};
}

Status readMorphs(JSContext* ctx, JSValueConst v, const std::string& path, std::vector<render::MeshMorph>& out) {
    return eachOf(ctx, v, path, [&](JSValueConst item, const std::string& where) -> Status {
        render::MeshMorph m;
        m.channel = std::uint32_t(out.size());
        m.name = "shape" + std::to_string(out.size());
        if (auto e = jsOptString(ctx, item, "name", m.name, where + ".name")) return e;
        if (auto e = jsOptUint32(ctx, item, "channel", m.channel, where + ".channel")) return e;
        if (auto e = jsOptUint32(ctx, item, "first", m.first, where + ".first")) return e;
        if (auto e = vectors(ctx, item, "positions", where, m.positions)) return e;
        if (auto e = vectors(ctx, item, "normals", where, m.normals)) return e;
        if (auto e = vectors(ctx, item, "tangents", where, m.tangents)) return e;
        if (m.positions.empty()) return wrong(where + ".positions", "expected how far each vertex moves");
        for (const auto* list : {&m.normals, &m.tangents})
            if (!list->empty() && list->size() != m.positions.size()) return wrong(where, "normals and tangents need as many numbers as positions");
        out.push_back(std::move(m));
        return {};
    });
}

void keep(content::Node& node, const char* blob, content::ModelAsset value) { node.blobs[blob] = content::encode(content::Value{std::move(value)}); }
content::ModelAsset kept(const content::Node& node, const char* blob) {
    const auto it = node.blobs.find(blob);
    if (it == node.blobs.end()) return {};
    return std::get<content::ModelAsset>(std::get<content::Value>(content::decodeValue(it->second, blob)));
}

// Joints and tracks name each other; the numbers of the tracks are those of the list that goes along.
Status readClips(JSContext* ctx, JSValueConst v, const std::string& path, content::ModelAsset& out) {
    const auto number = [](auto& list, const std::string& name, auto&& nameOf, auto&& make) {
        for (std::size_t i = 0; i < list.size(); ++i) if (nameOf(list[i]) == name) return std::uint32_t(i);
        list.push_back(make());
        return std::uint32_t(list.size() - 1);
    };
    return eachOf(ctx, v, path, [&](JSValueConst item, const std::string& where) -> Status {
        content::Clip clip;
        if (auto e = jsOptString(ctx, item, "name", clip.name, where + ".name")) return e;
        if (clip.name.empty()) return wrong(where + ".name", "a clip needs a name");
        if (auto e = jsOptFloat(ctx, item, "seconds", clip.seconds, where + ".seconds")) return e;
        if (auto e = eachOf(ctx, Property(ctx, item, "tracks"), where + ".tracks", [&](JSValueConst each, const std::string& at) -> Status {
                Track track;
                std::string property, morph, way = "linear";
                if (auto err = jsOptString(ctx, each, "property", property, at + ".property")) return err;
                if (auto err = jsOptString(ctx, each, "morph", morph, at + ".morph")) return err;
                if (auto err = jsOptString(ctx, each, "interpolation", way, at + ".interpolation")) return err;
                if (way != "linear" && way != "step" && way != "cubic") return wrong(at + ".interpolation", "expected linear, step or cubic");
                track.between = way == "step" ? Track::Between::Step : way == "cubic" ? Track::Between::Cubic : Track::Between::Linear;
                if (const Property joint(ctx, each, "joint"); joint) {
                    double n = 0;
                    const auto name = JS_IsNumber(joint) && jsReadNumber(ctx, joint, n) ? "#" + std::to_string(std::uint64_t(n)) : JS_IsString(joint) ? jsReadString(ctx, joint) : std::string{};
                    if (name.empty()) return wrong(at + ".joint", "expected the name of a joint or its number");
                    if (property != "position" && property != "rotation" && property != "scale") return wrong(at + ".property", "expected position, rotation or scale");
                    track.of = property == "position" ? Track::Of::Position : property == "rotation" ? Track::Of::Rotation : Track::Of::Scale;
                    auto& joints = out.rig.joints;
                    if (name[0] == '#' && std::uint64_t(n) < joints.size() && JS_IsNumber(joint)) track.index = std::uint32_t(n);
                    else track.index = number(joints, name, [](const content::Joint& j) { return j.name; }, [&] { return content::Joint{name, -1, {}}; });
                } else {
                    if (morph.empty()) return wrong(at, "expected a joint or a morph");
                    track.of = Track::Of::Morph;
                    track.index = number(out.rig.morphs, morph, [](const std::string& s) { return s; }, [&] { return morph; });
                    out.rig.morphRest.resize(out.rig.morphs.size());
                }
                if (!jsReadFloats(ctx, Property(ctx, each, "times"), track.times)) return wrong(at + ".times", "expected seconds");
                if (!jsReadFloats(ctx, Property(ctx, each, "values"), track.values)) return wrong(at + ".values", "expected numbers");
                clip.tracks.push_back(std::move(track));
                return {};
            })) return e;
        out.clips.push_back(std::move(clip));
        return {};
    });
}

Status readJoints(JSContext* ctx, JSValueConst v, const std::string& path, content::Rig& rig) {
    return eachOf(ctx, v, path, [&](JSValueConst item, const std::string& where) -> Status {
        content::Joint joint;
        joint.name = "joint" + std::to_string(rig.joints.size());
        if (auto e = jsOptString(ctx, item, "name", joint.name, where + ".name")) return e;
        for (const auto& other : rig.joints) if (other.name == joint.name) return wrong(where + ".name", "another joint is named " + joint.name);
        auto rest = parseTransformJs(ctx, item);
        if (auto* error = std::get_if<Error>(&rest)) return Error{error->code, where, error->message};
        joint.rest = std::get<world::Transform>(rest);
        if (const Property parent(ctx, item, "parent"); parent && !JS_IsNull(parent)) {
            double n = -1;
            if (JS_IsNumber(parent)) jsReadNumber(ctx, parent, n);
            else {
                const auto name = jsReadString(ctx, parent);
                for (std::size_t i = 0; i < rig.joints.size(); ++i) if (rig.joints[i].name == name) n = double(i);
                if (n < 0) return wrong(where + ".parent", "no joint before this one is named " + name);
            }
            if (n < -1 || n >= double(rig.joints.size()) || n != std::floor(n)) return wrong(where + ".parent", "expected a joint before this one, or -1");
            joint.parent = std::int32_t(n);
        }
        rig.joints.push_back(std::move(joint));
        return {};
    });
}
}  // namespace

Status parseBends(JSContext* ctx, JSValueConst obj, render::MeshData& mesh) {
    const auto vertices = std::size_t(render::vertexCount(mesh));
    if (const Property skin(ctx, obj, "skin"); skin) {
        if (auto e = readSkin(ctx, skin, vertices, "mesh.skin", mesh.skin)) return e;
        if (const auto lost = content::tidy(mesh.skin)) return wrong("mesh.skin.weights", std::to_string(lost) + " vertices have no weight above 0; each has to follow a joint");
    }
    if (const Property morphs(ctx, obj, "morphs"); morphs) {
        if (auto e = readMorphs(ctx, morphs, "mesh.morphs", mesh.morphs)) return e;
        for (auto& m : mesh.morphs) {
            if (m.positions.size() + m.first > vertices) return wrong("mesh.morphs/" + m.name, "moves more vertices than the mesh has");
            content::tidy(m, vertices);
            if (m.normals.empty()) content::morphNormals(mesh, m);
        }
    }
    return {};
}

void putBends(JSContext* ctx, JSValue out, const render::MeshData& mesh) {
    const auto floats = [&](JSValue to, const char* name, const auto& values) {
        if (!values.empty()) JS_SetPropertyStr(ctx, to, name, jsNewTypedArray(ctx, JS_TYPED_ARRAY_FLOAT32, values.data(), values.size() * sizeof(values[0])));
    };
    if (!mesh.skin.empty()) {
        JSValue skin = JS_NewObject(ctx);
        std::vector<std::uint32_t> binds;
        std::vector<float> inverse;
        for (const auto& b : mesh.skin.binds) {
            binds.push_back(b.joint);
            for (const auto& v : {b.inverse.axis[0], b.inverse.axis[1], b.inverse.axis[2], b.inverse.origin}) inverse.insert(inverse.end(), {v.x, v.y, v.z});
        }
        JS_SetPropertyStr(ctx, skin, "joints", jsNewTypedArray(ctx, JS_TYPED_ARRAY_UINT16, mesh.skin.joints.data(), mesh.skin.joints.size() * 2));
        floats(skin, "weights", mesh.skin.weights);
        JS_SetPropertyStr(ctx, skin, "binds", jsNewTypedArray(ctx, JS_TYPED_ARRAY_UINT32, binds.data(), binds.size() * 4));
        floats(skin, "inverse", inverse);
        JS_SetPropertyStr(ctx, out, "skin", skin);
    }
    if (mesh.morphs.empty()) return;
    JSValue list = JS_NewArray(ctx);
    for (std::size_t i = 0; i < mesh.morphs.size(); ++i) {
        const auto& m = mesh.morphs[i];
        JSValue morph = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, morph, "name", JS_NewStringLen(ctx, m.name.data(), m.name.size()));
        JS_SetPropertyStr(ctx, morph, "channel", JS_NewUint32(ctx, m.channel));
        JS_SetPropertyStr(ctx, morph, "first", JS_NewUint32(ctx, m.first));
        floats(morph, "positions", m.positions), floats(morph, "normals", m.normals), floats(morph, "tangents", m.tangents);
        JS_SetPropertyUint32(ctx, list, std::uint32_t(i), morph);
    }
    JS_SetPropertyStr(ctx, out, "morphs", list);
}

// gen.mesh takes skin and morphs as createMesh does, gen.rig takes joints and clips; the operator gets them as one encoded model.
std::optional<Status> readRigParams(JSContext* ctx, JSValueConst obj, const std::string& key, const std::string& op, const content::Operator& desc, content::Node& node) {
    const Property v(ctx, obj, key.c_str());
    if (desc.blobs.contains("bends") && (key == "skin" || key == "morphs")) {
        auto model = kept(node, "bends");
        if (model.meshes.empty()) model.meshes.emplace_back();
        auto& mesh = model.meshes[0].data;
        const Property positions(ctx, obj, "positions");
        std::int64_t numbers = 0;
        if (JS_IsObject(positions)) JS_GetLength(ctx, positions, &numbers);
        if (auto e = key == "skin" ? readSkin(ctx, v, std::size_t(numbers) / 3, op + ".skin", mesh.skin) : readMorphs(ctx, v, op + ".morphs", mesh.morphs)) return Status{e};
        keep(node, "bends", std::move(model));
        return Status{};
    }
    if (!desc.blobs.contains("rig") || (key != "joints" && key != "clips")) return {};
    if (node.blobs.contains("rig")) return Status{};  // Read with the other one.
    content::ModelAsset model;
    if (const Property joints(ctx, obj, "joints"); joints) {
        if (auto e = readJoints(ctx, joints, op + ".joints", model.rig)) return Status{e};
        node.params["replace"] = 1;
    }
    const auto own = model.rig.joints.size();
    if (const Property clips(ctx, obj, "clips"); clips)
        if (auto e = readClips(ctx, clips, op + ".clips", model)) return Status{e};
    if (node.params.contains("replace") && model.rig.joints.size() > own) return Status{wrong(op + ".clips", "moves " + model.rig.joints[own].name + ", which is not among the joints")};
    keep(node, "rig", std::move(model));
    return Status{};
}
}
