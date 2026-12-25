// The component Soft: cloth and soft bodies made of the mesh that their entity shows.
#include "Physics.hpp"
#include "Plan.hpp"
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/SoftBody/SoftBodyCreationSettings.h>
#include <Jolt/Physics/SoftBody/SoftBodyMotionProperties.h>
#include <cmath>

namespace physics {
void Physics::syncSofts(const HaniyaSystemCtx* ctx) {
    auto& T = tables.softs;
    auto& bodies = system->GetBodyInterfaceNoLock();
    for (const auto e : T.gone()) sheets.take(e), destroy(e);
    if (!T.size()) return;
    std::vector<std::uint8_t> bits(T.size());
    std::vector<std::uint64_t> meshes(T.size()), versions(T.size());
    haniya::ext::call([&](HaniyaExtError* err) { return ctx->changes(ctx->ctx, T.entities().data(), T.size(), seen, bits.data(), err); });
    haniya::ext::call([&](HaniyaExtError* err) { return ctx->meshes(ctx->ctx, T.entities().data(), T.size(), meshes.data(), versions.data(), err); });
    std::vector<Entity> order = T.entities();
    if (plan) plan->order(order);
    for (const auto e : order) {
        const auto row = std::size_t(T.row(e));
        const auto n = [&](std::size_t column) { return T.number(column, row); };
        auto* sheet = sheets.find(e);
        try {
            const auto layer = layers.of({layers.index(T.text(soft::Layer, row))}, true, false);
            const auto made = softMeshes.find(e);
            const bool own = made != softMeshes.end() && made->second == meshes[row];
            const bool other = sheet && meshes[row] != sheet->mesh && !own;
            if (sheet && !other && (T.state(row) == Row::Same || !T.changed(row, soft::Stretch, soft::Bend, soft::Mass, soft::PinMin, soft::PinMax))) {
                if (T.state(row) == Row::Changed) {
                    JPH::BodyLockWrite lock(system->GetBodyLockInterfaceNoLock(), things.find(e)->id);
                    auto& b = lock.GetBody();
                    auto& m = *static_cast<JPH::SoftBodyMotionProperties*>(b.GetMotionProperties());
                    m.SetPressure(n(soft::Pressure)), m.SetNumIterations(JPH::uint32(std::max(1.f, n(soft::Iterations)))), m.SetLinearDamping(n(soft::Damping));
                    m.SetGravityFactor(n(soft::Gravity)), m.SetVertexRadius(n(soft::Thickness));
                    b.SetFriction(n(soft::Friction)), b.SetRestitution(n(soft::Bounce));
                    bodies.SetObjectLayer(b.GetID(), layer);
                    bodies.ActivateBody(b.GetID());
                }
                if (bits[row] & 1) {
                    auto& t = *things.find(e);
                    const auto pose = poses(ctx, {&e, 1})[0];
                    if (resumed ? pose.position.IsClose(t.pose.position, 1e-10f) && sameTurn(pose.rotation, t.pose.rotation) : pose.position == t.pose.position && pose.rotation == t.pose.rotation) continue;
                    if (sheet->pinned.empty()) bodies.SetPositionAndRotation(t.id, pose.position, pose.rotation, JPH::EActivation::Activate);
                    t.pose = pose;  // Pinned points follow in movePins.
                }
                continue;
            }
            if (things.find(e) && !sheet) wrong("an entity is either Soft, or has a Body or a Collider");
            if (sheet) destroy(e), sheets.take(e);
            sheet = &sheets.add(e);
            if (plan)
                if (const auto was = plan->sheets.find(e); was != plan->sheets.end()) {
                    *sheet = was->second;
                    if (!own) sheet->mesh = meshes[row];  // Another number in another run.
                }
            auto& t = things.add(e);
            t.role = Role::Soft;
            t.pose = poses(ctx, {&e, 1})[0];
            t.parts.push_back({e, n(soft::Friction), n(soft::Bounce), Vec3::sZero(), layers.index(T.text(soft::Layer, row)), false});
            if (sheet->rest.empty()) {
                if (!meshes[row]) wrong("a Soft body needs a MeshInstance, whose mesh it bends");
                HaniyaMeshDesc g{};
                haniya::ext::call([&](HaniyaExtError* err) { return ctx->geometry(ctx->ctx, meshes[row], &g, err); });
                if (g.topology != HANIYA_TRIANGLES || !g.index_count) wrong("a Soft body needs a mesh of triangles");
                sheet->mesh = meshes[row];
                // Seams have several vertices at one place, which move as one.
                std::map<std::array<std::int64_t, 3>, std::uint32_t> at;
                for (std::uint32_t i = 0; i < g.vertex_count; ++i) {
                    const Vec3 p = t.pose.scale * vec(g.positions + i * 3);
                    const auto [found, fresh] = at.try_emplace(std::array<std::int64_t, 3>{std::llround(p.GetX() * 1e5), std::llround(p.GetY() * 1e5), std::llround(p.GetZ() * 1e5)}, std::uint32_t(sheet->rest.size()));
                    if (fresh) sheet->rest.push_back(p);
                    sheet->points.push_back(found->second);
                }
                for (std::uint32_t i = 0; i < g.index_count; ++i) sheet->triangles.push_back(g.indices[i]);
                sheet->scale = t.pose.scale;
            }
            sheet->pinned.clear();
            const Vec3 low = vec(T.at<float>(soft::PinMin, row)) * sheet->scale, high = vec(T.at<float>(soft::PinMax, row)) * sheet->scale;
            Ref<JPH::SoftBodySharedSettings> shared = new JPH::SoftBodySharedSettings;
            const float mass = n(soft::Mass) / float(sheet->rest.size());
            if (!(mass > 0)) wrong("Soft.mass must be above 0");
            const bool pins = low != high;
            for (std::uint32_t i = 0; i < sheet->rest.size(); ++i) {
                const Vec3 p = sheet->rest[i];
                const bool held = pins && Vec3::sGreaterOrEqual(p, low).TestAllXYZTrue() && Vec3::sLessOrEqual(p, high).TestAllXYZTrue();
                if (held) sheet->pinned.push_back(i);
                shared->mVertices.emplace_back(JPH::Float3(p.GetX(), p.GetY(), p.GetZ()), JPH::Float3(0, 0, 0), held ? 0.f : 1 / mass);
            }
            if (pins && sheet->pinned.empty()) wrong("no point of the mesh is between Soft.pinMin and Soft.pinMax");
            for (std::size_t i = 0; i + 2 < sheet->triangles.size(); i += 3) {
                const JPH::SoftBodySharedSettings::Face face(sheet->points[sheet->triangles[i]], sheet->points[sheet->triangles[i + 1]], sheet->points[sheet->triangles[i + 2]]);
                if (!face.IsDegenerate()) shared->AddFace(face);
            }
            const JPH::SoftBodySharedSettings::VertexAttributes attributes(n(soft::Stretch), n(soft::Stretch), n(soft::Bend) < 0 ? FLT_MAX : n(soft::Bend));
            shared->CreateConstraints(&attributes, 1, JPH::SoftBodySharedSettings::EBendType::Distance);
            shared->Optimize();
            JPH::SoftBodyCreationSettings s(shared, t.pose.position, t.pose.rotation, layer);
            s.mUserData = reinterpret_cast<std::uint64_t>(&t);
            s.mPressure = n(soft::Pressure), s.mNumIterations = JPH::uint32(std::max(1.f, n(soft::Iterations))), s.mLinearDamping = n(soft::Damping);
            s.mFriction = n(soft::Friction), s.mRestitution = n(soft::Bounce), s.mGravityFactor = n(soft::Gravity), s.mVertexRadius = n(soft::Thickness);
            s.mUpdatePosition = sheet->pinned.empty();
            s.mMakeRotationIdentity = false;
            s.mFacesDoubleSided = true;
            t.id = plan ? plan->idOf(e) : JPH::BodyID();
            if (t.id.IsInvalid()) t.id = newId();
            s.mCollisionGroup = JPH::CollisionGroup(apart, t.id.GetIndex(), 0);
            if (!bodies.CreateSoftBodyWithID(t.id, s)) wrong("the soft body could not be made");
            bodies.AddBody(t.id, JPH::EActivation::Activate);
        } catch (haniya::ext::Failure& f) {
            f.message = haniya::ext::nameOf(ctx, e) + ": " + f.message;
            throw;
        }
    }
}

void Physics::movePins(float dt) {
    sheets.each([&](Sheet& sheet) {
        if (sheet.pinned.empty()) return;
        const auto& t = *things.find(sheet.entity);
        JPH::BodyLockWrite lock(system->GetBodyLockInterfaceNoLock(), t.id);
        auto& b = lock.GetBody();
        auto& m = *static_cast<JPH::SoftBodyMotionProperties*>(b.GetMotionProperties());
        const auto back = b.GetInverseCenterOfMassTransform();
        bool moves = false;
        for (const auto i : sheet.pinned) {
            auto& v = m.GetVertex(i);
            const Vec3 target = back * JPH::RVec3(t.pose.to(sheet.rest[i])), by = target - v.mPosition;
            v.mVelocity = by.LengthSq() > 1e-12f ? by / dt : Vec3::sZero();
            moves = moves || v.mVelocity != Vec3::sZero();
        }
        if (moves) system->GetBodyInterfaceNoLock().ActivateBody(t.id);
    });
}

// Where the vertices of the mesh are now, in the space of the entity, and their normals.
bool Physics::readSoft(Entity e, std::vector<float>& positions, std::vector<float>& normals) {
    const auto* sheet = sheets.find(e);
    if (!sheet) return false;
    const auto& t = *things.find(e);
    JPH::BodyLockRead lock(system->GetBodyLockInterfaceNoLock(), t.id);
    const auto& b = lock.GetBody();
    const auto& points = static_cast<const JPH::SoftBodyMotionProperties*>(b.GetMotionProperties())->GetVertices();
    const auto into = JPH::Mat44::sInverseRotationTranslation(t.pose.rotation, t.pose.position) * b.GetCenterOfMassTransform().ToMat44();
    std::vector<Vec3> at(points.size()), normal(points.size(), Vec3::sZero());
    for (std::size_t i = 0; i < points.size(); ++i) at[i] = into * points[i].mPosition;
    for (std::size_t i = 0; i + 2 < sheet->triangles.size(); i += 3) {
        const std::uint32_t k[]{sheet->points[sheet->triangles[i]], sheet->points[sheet->triangles[i + 1]], sheet->points[sheet->triangles[i + 2]]};
        const Vec3 n = (at[k[1]] - at[k[0]]).Cross(at[k[2]] - at[k[0]]);
        for (const auto one : k) normal[one] += n;
    }
    const Vec3 size = sheet->scale;
    positions.resize(sheet->points.size() * 3), normals.resize(sheet->points.size() * 3);
    for (std::size_t i = 0; i < sheet->points.size(); ++i) {
        const Vec3 p = at[sheet->points[i]] / size, n = (normal[sheet->points[i]] * size).NormalizedOr(Vec3::sAxisY());
        for (int k = 0; k < 3; ++k) positions[i * 3 + std::size_t(k)] = p[k], normals[i * 3 + std::size_t(k)] = n[k];
    }
    return true;
}
}
