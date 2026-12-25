// Shapes for colliders, shared by all that ask for the same.
#include "Physics.hpp"
#include "Plan.hpp"
#include <Jolt/Core/StreamWrapper.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/CompoundShape.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/Shape/CylinderShape.h>
#include <Jolt/Physics/Collision/Shape/DecoratedShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/ScaledShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <bit>
#include <cmath>
#include <sstream>

namespace physics {
namespace {
template<class T> void put(std::string& key, T value) { key.append(reinterpret_cast<const char*>(&value), sizeof(value)); }
// Two of the same kind far from each other come out a hair different; they still share a shape.
void rounded(std::string& key, float value) { put(key, std::int64_t(std::llround(double(value) * 1e4))); }
void rounded(std::string& key, Vec3 v) { rounded(key, v.GetX()), rounded(key, v.GetY()), rounded(key, v.GetZ()); }

struct Mesh {
    Entity entity;
    std::uint64_t mesh, version;
    JPH::Mat44 matrix;  // Into the space of the collider's entity, without its position and rotation but with its scale.
};

// The meshes that an entity shows, without those of parts that collide or move by themselves.
std::vector<Mesh> shownBy(Physics& p, const HaniyaSystemCtx* ctx, Entity entity, const Pose& world) {
    struct Look {
        Physics& p;
        Entity root;
        JPH::Mat44 back;
        std::vector<Mesh> found;
    } look{p, entity, JPH::Mat44::sInverseRotationTranslation(world.rotation, world.position), {}};
    haniya::ext::call([&](HaniyaExtError* err) {
        return ctx->shown(ctx->ctx, entity, [](void* user, const HaniyaShown* one) -> int32_t {
            auto& l = *static_cast<Look*>(user);
            const auto has = [&](const Table& t) { return t.row(one->entity) >= 0; };
            if (one->entity != l.root && (has(l.p.tables.colliders) || has(l.p.tables.bodies) || has(l.p.tables.characters) || has(l.p.tables.wheels) || has(l.p.tables.softs))) return HANIYA_EXT_MISSING;
            if (one->mesh) l.found.push_back({one->entity, one->mesh, one->version, l.back * JPH::Mat44::sLoadFloat4x4(reinterpret_cast<const JPH::Float4*>(one->matrix))});
            return HANIYA_EXT_OK;
        }, &look, err);
    });
    return std::move(look.found);
}

HaniyaMeshDesc geometry(const HaniyaSystemCtx* ctx, std::uint64_t mesh) {
    HaniyaMeshDesc d{};
    haniya::ext::call([&](HaniyaExtError* err) { return ctx->geometry(ctx->ctx, mesh, &d, err); });
    return d;
}

void density(JPH::Shape& shape, float value) {
    switch (shape.GetType()) {
    case JPH::EShapeType::Convex: static_cast<JPH::ConvexShape&>(shape).SetDensity(value); break;
    case JPH::EShapeType::Compound:
        for (const auto& part : static_cast<JPH::CompoundShape&>(shape).GetSubShapes()) density(const_cast<JPH::Shape&>(*part.mShape), value);
        break;
    case JPH::EShapeType::Decorated: density(const_cast<JPH::Shape&>(*static_cast<JPH::DecoratedShape&>(shape).GetInnerShape()), value); break;
    default: break;
    }
}
constexpr char kSignature[8] = {'H', 'J', 'o', 'l', 't', '5', '7', '1'};
}

RefConst<JPH::Shape> made(const JPH::ShapeSettings& settings) {
    const auto result = settings.Create();
    if (result.HasError()) wrong(std::string(result.GetError()));
    return result.Get();
}

RefConst<JPH::Shape> meshShape(std::span<const JPH::Float3> points, std::span<const std::uint32_t> indices, bool mirrored) {
    JPH::MeshShapeSettings settings;
    settings.mTriangleVertices.assign(points.begin(), points.end());
    settings.mIndexedTriangles.reserve(indices.size() / 3);
    for (std::size_t i = 0; i + 2 < indices.size(); i += 3)
        settings.mIndexedTriangles.push_back({indices[i], indices[i + (mirrored ? 2 : 1)], indices[i + (mirrored ? 1 : 2)], 0});
    settings.Sanitize();
    if (settings.mIndexedTriangles.empty()) wrong("the mesh has no triangle with an area to collide with");
    return made(settings);
}

RefConst<JPH::Shape> hullShape(std::span<const Vec3> points, float density) {
    JPH::ConvexHullShapeSettings settings(points.data(), int(points.size()));
    settings.SetDensity(density);
    return made(settings);
}

std::string packShape(const JPH::Shape& shape) {
    std::ostringstream text(std::ios::binary);
    text.write(kSignature, sizeof(kSignature));
    JPH::StreamOutWrapper out(text);
    JPH::Shape::ShapeToIDMap shapes;
    JPH::Shape::MaterialToIDMap materials;
    shape.SaveWithChildren(out, shapes, materials);
    return std::move(text).str();
}

Ref<JPH::Shape> unpackShape(const void* bytes, std::size_t size, const std::string& what, float value) {
    if (size < sizeof(kSignature) || std::memcmp(bytes, kSignature, sizeof(kSignature)) != 0)
        wrong(what + " is no collision data of this physics package; gen.collision makes it");
    std::istringstream text(std::string(static_cast<const char*>(bytes) + sizeof(kSignature), size - sizeof(kSignature)), std::ios::binary);
    JPH::StreamInWrapper in(text);
    JPH::Shape::IDToShapeMap shapes;
    JPH::Shape::IDToMaterialMap materials;
    const auto result = JPH::Shape::sRestoreWithChildren(in, shapes, materials);
    if (result.HasError()) wrong(what + ": " + std::string(result.GetError()));
    auto shape = result.Get();
    density(*shape, value);
    return shape;
}

template<class Make> RefConst<JPH::Shape> Shapes::cached(std::string key, Make&& make) {
    auto& kept = cache_[std::move(key)];
    if (!kept) kept = make();
    return kept;
}

void Shapes::put(const std::string& name, RefConst<JPH::Shape> shape) { named_[name] = {std::move(shape), versions_++ | std::uint64_t(1) << 63}; }
std::uint64_t Shapes::versionOf(const HaniyaSystemCtx* ctx, const std::string& name) const {
    if (const auto own = named_.find(name); own != named_.end()) return own->second.version;
    HaniyaBufferView view{};
    std::uint64_t version = 0;
    haniya::ext::call([&](HaniyaExtError* err) { return ctx->data(ctx->ctx, name.c_str(), &view, &version, err); });
    return version;
}
bool Shapes::drop(const std::string& name) { return named_.erase(name) != 0; }
void Shapes::tidy() {
    std::erase_if(cache_, [](const auto& one) { return !one.second || one.second->GetRefCount() == 1; });
}

RefConst<JPH::Shape> Shapes::baked(const HaniyaSystemCtx* ctx, const std::string& name, float value, Vec3 scale, Placed& placed) {
    RefConst<JPH::Shape> shape;
    std::string key = "baked ";
    if (const auto own = named_.find(name); own != named_.end()) {
        shape = own->second.shape;
        placed.version = own->second.version;
    } else {
        HaniyaBufferView view{};
        haniya::ext::call([&](HaniyaExtError* err) { return ctx->data(ctx->ctx, name.c_str(), &view, &placed.version, err); });
        shape = cached("data " + name + '\0' + std::to_string(placed.version) + ' ' + std::to_string(value), [&] { return RefConst<JPH::Shape>(unpackShape(view.data, view.count, name, value)); });
    }
    if (scale.IsClose(Vec3::sReplicate(1))) return shape;
    if (!shape->IsValidScale(scale))
        wrong("the baked shape " + name + " cannot have the scale " + std::to_string(scale.GetX()) + ", " + std::to_string(scale.GetY()) + ", " + std::to_string(scale.GetZ()) + "; give it the same in all directions, or bake the scaled model");
    rounded(key += name + '\0' + std::to_string(placed.version) + ' ' + std::to_string(value), scale);
    return cached(std::move(key), [&] { return made(JPH::ScaledShapeSettings(shape, scale)); });
}

Made Shapes::of(Physics& p, const HaniyaSystemCtx* ctx, std::size_t row, const Pose& world, Placed& placed) {
    const auto& t = p.tables.colliders;
    const auto kind = t.text(collider::Shape, row);
    const auto name = std::string(t.text(collider::Baked, row));
    const float density = t.number(collider::Density, row);
    const Vec3 scale = world.scale, center = scale * vec(t.at<float>(collider::Center, row));
    if (!(density > 0)) wrong("Collider.density must be above 0");
    placed.shows.clear(), placed.meshes.clear(), placed.versions.clear(), placed.matrices.clear(), placed.version = 0;
    if (!name.empty()) return {baked(ctx, name, density, scale, placed), center};

    const bool mesh = kind == "mesh", hull = kind == "hull";
    if (!mesh && !hull && kind != "box" && kind != "sphere" && kind != "capsule" && kind != "cylinder")
        wrong("Collider.shape is '" + std::string(kind) + "'; expected box, sphere, capsule, cylinder, hull or mesh");
    Vec3 size = vec(t.at<float>(collider::Size, row));
    const bool fit = size == Vec3::sZero();
    if (!fit && size.ReduceMin() <= 0) wrong("Collider.size needs three numbers above 0, or [0, 0, 0] to fit what the entity shows");
    std::string key;
    std::vector<Mesh> meshes;
    if (mesh || hull || fit) {
        meshes = shownBy(p, ctx, t.entity(row), world);
        if (meshes.empty()) wrong(mesh || hull ? "Collider.shape is '" + std::string(kind) + "', but the entity shows no mesh" : std::string("Collider.size is 0, which fits the shape to what the entity shows, but it shows no mesh"));
        if (p.plan)
            if (const auto was = p.plan->fits.find(placed.entity); was != p.plan->fits.end() && was->second.matrices.size() == meshes.size())
                for (std::size_t i = 0; i < meshes.size(); ++i) meshes[i].matrix = was->second.matrices[i];
        for (const auto& m : meshes) {
            placed.matrices.push_back(m.matrix);
            placed.shows.push_back(m.entity), placed.meshes.push_back(m.mesh), placed.versions.push_back(m.version);
            ::physics::put(key, m.mesh), ::physics::put(key, m.version);
            for (JPH::uint c = 0; c < 4; ++c) rounded(key, m.matrix.GetColumn3(c));
        }
    }
    Vec3 middle = center;
    if (fit && !mesh && !hull) {
        const Quat turn = quat(t.at<float>(collider::Turn, row), "Collider.turn");
        JPH::AABox bounds;
        for (const auto& m : meshes) {
            const auto g = geometry(ctx, m.mesh);
            const auto into = JPH::Mat44::sRotation(turn.Conjugated()) * m.matrix;
            for (std::uint32_t i = 0; i < g.vertex_count; ++i) bounds.Encapsulate(into * vec(g.positions + i * 3));
        }
        size = Vec3::sMax(bounds.GetSize(), Vec3::sReplicate(1e-3f));  // A plane gets a thin box.
        middle += turn * bounds.GetCenter();
    } else if (!fit) size *= scale.Abs();

    if (mesh || hull) {
        ::physics::put(key, mesh ? 'm' : 'h');
        if (hull) ::physics::put(key, density);
        return {cached(std::move(key), [&]() -> RefConst<JPH::Shape> {
            std::vector<JPH::Float3> points;
            std::vector<std::uint32_t> indices;
            std::vector<Vec3> cloud;
            for (const auto& m : meshes) {
                const auto g = geometry(ctx, m.mesh);
                if (mesh && g.topology != HANIYA_TRIANGLES) continue;
                const auto first = std::uint32_t(points.size());
                for (std::uint32_t i = 0; i < g.vertex_count; ++i) {
                    const Vec3 at = m.matrix * vec(g.positions + i * 3);
                    if (hull) cloud.push_back(at);
                    else points.emplace_back(at.GetX(), at.GetY(), at.GetZ());
                }
                const bool mirrored = m.matrix.GetDeterminant3x3() < 0;
                for (std::uint32_t i = 0; mesh && i + 2 < g.index_count; i += 3)
                    for (const auto k : {0u, mirrored ? 2u : 1u, mirrored ? 1u : 2u}) indices.push_back(first + g.indices[i + k]);
            }
            return hull ? hullShape(cloud, density) : meshShape(points, indices, false);
        }), center};
    }

    key.assign(kind);
    rounded(key, size);
    ::physics::put(key, density);
    return {cached(std::move(key), [&]() -> RefConst<JPH::Shape> {
        const Vec3 half = size * 0.5f;
        const float wide = std::max(half.GetX(), half.GetZ()), round = std::min(JPH::cDefaultConvexRadius, half.ReduceMin() * 0.5f);
        const auto with = [&](auto&& settings) {
            settings.SetDensity(density);
            return made(settings);
        };
        if (kind == "box") return with(JPH::BoxShapeSettings(half, round));
        if (kind == "sphere") return with(JPH::SphereShapeSettings(half.ReduceMax()));
        if (kind == "cylinder") return with(JPH::CylinderShapeSettings(half.GetY(), wide, std::min(round, wide * 0.5f)));
        if (half.GetY() <= wide * 1.0001f) return with(JPH::SphereShapeSettings(wide));
        return with(JPH::CapsuleShapeSettings(half.GetY() - wide, wide));
    }), middle};
}
}
