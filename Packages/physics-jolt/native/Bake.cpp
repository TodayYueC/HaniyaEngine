// gen.collision: the shape of a model, made while the game is built.
#include "Physics.hpp"
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>
#define ENABLE_VHACD_IMPLEMENTATION 1
#ifdef _MSC_VER
#pragma warning(push, 0)
#endif
#include <VHACD.h>
#ifdef _MSC_VER
#pragma warning(pop)
#endif

namespace physics {
namespace {
using namespace haniya::ext;

struct Soup {
    std::vector<JPH::Float3> points;
    std::vector<std::uint32_t> indices;
};
// All meshes of a model where its nodes put them.
Soup soupOf(const HaniyaContentView& model) {
    Soup out;
    std::vector<JPH::Mat44> places;
    for (const auto& node : nodesOf(model)) {
        auto m = JPH::Mat44::sLoadFloat4x4(reinterpret_cast<const JPH::Float4*>(node.matrix));
        if (node.parent >= 0) m = places[std::size_t(node.parent)] * m;
        places.push_back(m);
        for (std::uint32_t i = 0; i < node.mesh_count; ++i) {
            const auto& mesh = model.meshes[node.meshes[i]];
            if (mesh.topology != HANIYA_TRIANGLES) continue;
            const auto first = std::uint32_t(out.points.size());
            const bool mirrored = m.GetDeterminant3x3() < 0;
            for (std::uint32_t v = 0; v < mesh.vertex_count; ++v) {
                const Vec3 p = m * vec(mesh.positions + v * 3);
                out.points.emplace_back(p.GetX(), p.GetY(), p.GetZ());
            }
            for (std::uint32_t k = 0; k + 2 < mesh.index_count; k += 3)
                for (const auto one : {0u, mirrored ? 2u : 1u, mirrored ? 1u : 2u}) out.indices.push_back(first + mesh.indices[k + one]);
        }
    }
    if (out.indices.empty()) wrong("the model has no triangles to collide with");
    return out;
}

RefConst<JPH::Shape> parts(const Soup& soup, std::uint32_t most, std::uint32_t detail, std::uint32_t corners) {
    std::vector<double> points;
    for (const auto& p : soup.points) points.insert(points.end(), {p.x, p.y, p.z});
    VHACD::IVHACD::Parameters how;
    how.m_maxConvexHulls = most;
    how.m_resolution = detail;
    how.m_maxNumVerticesPerCH = corners;
    how.m_asyncACD = false;  // The same result every time.
    struct Free { void operator()(VHACD::IVHACD* v) const { v->Clean(), v->Release(); } };
    const std::unique_ptr<VHACD::IVHACD, Free> split(VHACD::CreateVHACD());
    if (!split->Compute(points.data(), std::uint32_t(points.size() / 3), soup.indices.data(), std::uint32_t(soup.indices.size() / 3), how) || !split->GetNConvexHulls())
        wrong("the model could not be split into convex parts");
    JPH::StaticCompoundShapeSettings all;
    RefConst<JPH::Shape> only;
    for (std::uint32_t i = 0; i < split->GetNConvexHulls(); ++i) {
        VHACD::IVHACD::ConvexHull hull;
        split->GetConvexHull(i, hull);
        std::vector<Vec3> cloud;
        for (const auto& p : hull.m_points) cloud.emplace_back(float(p.mX), float(p.mY), float(p.mZ));
        try {
            only = hullShape(cloud, 1000);
        } catch (const Failure&) {
            continue;  // Too flat to be a body: the parts beside it cover its place.
        }
        all.AddShape(Vec3::sZero(), Quat::sIdentity(), only);
    }
    if (all.mSubShapes.empty()) wrong("the model is too flat for convex parts; use the kind mesh");
    return all.mSubShapes.size() == 1 ? only : made(all);
}

int32_t collision(void*, const HaniyaOpRequest* r, const HaniyaContentOutput* out, HaniyaExtError* err) {
    return caught(err, [&] {
        const auto soup = soupOf(r->inputs[0]);
        const auto kind = optionOf(r, "kind");
        RefConst<JPH::Shape> shape;
        if (kind == "mesh") shape = meshShape(soup.points, soup.indices, false);
        else if (kind == "hull") {
            std::vector<Vec3> cloud;
            for (const auto i : soup.indices) cloud.emplace_back(soup.points[i]);
            shape = hullShape(cloud, 1000);
        } else shape = parts(soup, std::uint32_t(paramOf(r, "parts", 32)), std::uint32_t(paramOf(r, "detail", 100000)), std::uint32_t(paramOf(r, "corners", 32)));
        const auto bytes = packShape(*shape);
        out->data(out->ctx, "physics-jolt collision", bytes.data(), bytes.size());
    });
}
}

int32_t registerBaking(const Host& host, HaniyaExtError* err) {
    static const HaniyaOpParamDesc params[]{{"parts", 32}, {"detail", 100000}, {"corners", 32}};
    static const char* const kinds[]{"mesh", "hull", "parts", nullptr};
    static const HaniyaOpOptionDesc options[]{{"kind", "mesh", kinds}};
    static const HaniyaOpInputDesc inputs[]{{"model", HANIYA_CONTENT_MODEL, 0}};
    HaniyaOperatorDesc d{};
    d.name = "collision", d.version = 1, d.output = HANIYA_CONTENT_DATA;
    d.summary = "The shape of a model for Collider.baked: its triangles, for what never moves, its hull, or convex parts, for what does.";
    d.params = params, d.param_count = 3, d.options = options, d.option_count = 1, d.inputs = inputs, d.input_count = 1;
    d.evaluate = collision;
    return host.registerOperator(d, err);
}
}
