// What native systems read of the world beside their queries: places, meshes, text and data.
#include "ContentView.hpp"
#include "Staging.hpp"
#include <haniya/render/Components.hpp>
#include <haniya/render/Pose.hpp>
#include <haniya/world/Replay.hpp>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace haniya::extensions {
namespace {
using world::Affine;
using world::EntityHandle;
using world::Transform;

WorldAccess& self(void* ctx) { return *static_cast<WorldAccess*>(ctx); }
int32_t refuse(HaniyaExtError* err, const Error& error) { return extensions::refuse(err, codeOf(error.code), error.path.empty() ? error.message : error.path + ": " + error.message); }

std::uint64_t numberOf(EntityHandle h) { return (std::uint64_t(h.generation) << 32) | h.slot; }
template<class Tag> std::uint64_t numberOf(render::Handle<Tag> h) { return (std::uint64_t(h.generation) << 32) | h.slot; }
EntityHandle entityOf(const WorldAccess& w, std::uint64_t number) { return {w.step.view().id(), std::uint32_t(number), std::uint32_t(number >> 32)}; }

Result<Transform> placeOf(WorldAccess& w, EntityHandle e) {
    if (!w.step.alive(e)) return Error{ErrorCode::StaleHandle, "entity", "does not exist any more"};
    if (!w.step.parent(e)) {
        if (w.step.violation()) return *w.step.violation();
        const auto* own = w.step.read<Transform>(e);
        return own ? *own : Transform{};
    }
    auto matrix = w.step.worldTransform(e);
    if (auto* error = std::get_if<Error>(&matrix)) return *error;
    return content::nearest(std::get<Affine>(matrix));
}

int32_t entities(void* ctx, const char* component, const std::uint64_t** out, std::size_t* count, HaniyaExtError* err) {
    if (!component || !out || !count) return extensions::refuse(err, HANIYA_EXT_INVALID_VALUE, "invalid entities arguments");
    auto& w = self(ctx);
    const auto all = script::Host::entitiesOf(w.step, component);
    if (auto* error = std::get_if<Error>(&all)) return refuse(err, *error);
    auto& kept = w.entities.emplace_back();
    for (const auto e : std::get<0>(all)) kept.push_back(numberOf(e));
    *out = kept.data(), *count = kept.size();
    return HANIYA_EXT_OK;
}

int32_t texts(void* ctx, const char* component, const char* field, const HaniyaText** out, std::size_t* count, HaniyaExtError* err) {
    if (!component || !field || !out || !count) return extensions::refuse(err, HANIYA_EXT_INVALID_VALUE, "invalid texts arguments");
    auto& w = self(ctx);
    const auto all = script::Host::textsOf(w.step, component, field);
    if (auto* error = std::get_if<Error>(&all)) return refuse(err, *error);
    auto& kept = w.texts.emplace_back();
    for (const auto& text : std::get<0>(all)) kept.push_back({text.data(), text.size()});
    *out = kept.data(), *count = kept.size();
    return HANIYA_EXT_OK;
}

int32_t poses(void* ctx, const std::uint64_t* list, std::size_t count, HaniyaPose* out, HaniyaExtError* err) {
    auto& w = self(ctx);
    for (std::size_t i = 0; i < count; ++i) {
        const auto place = placeOf(w, entityOf(w, list[i]));
        if (auto* error = std::get_if<Error>(&place)) return refuse(err, *error);
        out[i] = poseOf(std::get<Transform>(place));
    }
    return HANIYA_EXT_OK;
}

int32_t setPoses(void* ctx, const std::uint64_t* list, std::size_t count, const HaniyaPose* from, HaniyaExtError* err) {
    auto& w = self(ctx);
    for (std::size_t i = 0; i < count; ++i) {
        const auto e = entityOf(w, list[i]);
        if (!w.step.alive(e)) return extensions::refuse(err, HANIYA_EXT_MISSING, "the entity does not exist any more");
        const auto* own = w.step.read<Transform>(e);
        const auto& p = from[i];
        Transform next{{p.position[0], p.position[1], p.position[2]}, {p.rotation[0], p.rotation[1], p.rotation[2], p.rotation[3]}, own ? own->scale : world::Vec3{1, 1, 1}};
        if (const auto up = w.step.parent(e)) {
            auto above = w.step.worldTransform(*up);
            if (auto* error = std::get_if<Error>(&above)) return refuse(err, *error);
            const auto back = std::get<Affine>(above).inverse();
            if (!back) return extensions::refuse(err, HANIYA_EXT_INVALID_VALUE, "a parent has no size, so nothing below it can be placed");
            const auto scale = next.scale;
            next.scale = {1, 1, 1};
            // Its own rotation, without what an uneven scale of the parent would make of it.
            const auto over = content::nearest(std::get<Affine>(above));
            const base::Quat q{-over.rotation.x, -over.rotation.y, -over.rotation.z, over.rotation.w};
            const auto turned = q * next.rotation;
            const float n = base::norm(turned);
            next = {back->point(next.position), {turned.x / n, turned.y / n, turned.z / n, turned.w / n}, scale};
        }
        if (auto error = w.step.setTransform(e, next)) return refuse(err, *error);
    }
    return HANIYA_EXT_OK;
}

std::uint64_t moves(void* ctx) { return self(ctx).step.view().moves(); }

int32_t changes(void* ctx, const std::uint64_t* list, std::size_t count, std::uint64_t since, std::uint8_t* out, HaniyaExtError* err) {
    auto& w = self(ctx);
    if (!w.step.declared("core.Transform", false)) return extensions::refuse(err, HANIYA_EXT_INVALID_VALUE, "the system must read core.Transform");
    const auto& world = w.step.view();
    for (std::size_t i = 0; i < count; ++i) {
        const auto e = entityOf(w, list[i]);
        if (!w.step.alive(e)) return extensions::refuse(err, HANIYA_EXT_MISSING, "the entity does not exist any more");
        out[i] = std::uint8_t((world.movedSince(e, since) ? 1 : 0) | (world.changedSince(e, since) ? 2 : 0));
    }
    return HANIYA_EXT_OK;
}

int32_t parents(void* ctx, const std::uint64_t* list, std::size_t count, std::uint64_t* out, HaniyaExtError* err) {
    auto& w = self(ctx);
    for (std::size_t i = 0; i < count; ++i) {
        const auto e = entityOf(w, list[i]);
        if (!w.step.alive(e)) return extensions::refuse(err, HANIYA_EXT_MISSING, "the entity does not exist any more");
        const auto up = w.step.parent(e);
        out[i] = up ? numberOf(*up) : 0;
    }
    return w.step.violation() ? refuse(err, *w.step.violation()) : HANIYA_EXT_OK;
}

int32_t shown(void* ctx, std::uint64_t entity, HaniyaShownFn run, void* user, HaniyaExtError* err) {
    auto& w = self(ctx);
    const auto* resources = w.manager.host->resources();
    const std::function<int32_t(EntityHandle)> visit = [&](EntityHandle e) -> int32_t {
        HaniyaShown item{};
        item.struct_size = sizeof(item);
        item.entity = numberOf(e);
        auto matrix = w.step.worldTransform(e);
        if (auto* error = std::get_if<Error>(&matrix)) return refuse(err, *error);
        const auto& m = std::get<Affine>(matrix);
        const float columns[]{m.axis[0].x, m.axis[0].y, m.axis[0].z, 0, m.axis[1].x, m.axis[1].y, m.axis[1].z, 0, m.axis[2].x, m.axis[2].y, m.axis[2].z, 0, m.origin.x, m.origin.y, m.origin.z, 1};
        std::copy(std::begin(columns), std::end(columns), item.matrix);
        const auto* mesh = w.step.read<render::MeshInstance>(e);
        if (w.step.violation()) return refuse(err, *w.step.violation());
        if (mesh && resources && resources->mesh(mesh->mesh)) item.mesh = numberOf(mesh->mesh), item.version = resources->version(mesh->mesh);
        const auto said = run(user, &item);
        if (said == HANIYA_EXT_MISSING) return HANIYA_EXT_OK;
        if (said != HANIYA_EXT_OK) return said;
        for (const auto below : w.step.children(e)) if (const auto code = visit(below)) return code;
        return HANIYA_EXT_OK;
    };
    const auto e = entityOf(w, entity);
    if (!run || !w.step.alive(e)) return extensions::refuse(err, HANIYA_EXT_MISSING, "the entity does not exist any more");
    return visit(e);
}

int32_t meshes(void* ctx, const std::uint64_t* list, std::size_t count, std::uint64_t* meshes, std::uint64_t* versions, HaniyaExtError* err) {
    auto& w = self(ctx);
    const auto* resources = w.manager.host->resources();
    for (std::size_t i = 0; i < count; ++i) {
        const auto* shows = w.step.read<render::MeshInstance>(entityOf(w, list[i]));
        const bool there = shows && resources && resources->mesh(shows->mesh);
        meshes[i] = there ? numberOf(shows->mesh) : 0, versions[i] = there ? resources->version(shows->mesh) : 0;
    }
    return w.step.violation() ? refuse(err, *w.step.violation()) : HANIYA_EXT_OK;
}

int32_t geometry(void* ctx, std::uint64_t number, HaniyaMeshDesc* out, HaniyaExtError* err) {
    auto& w = self(ctx);
    const auto* resources = w.manager.host->resources();
    render::MeshHandle handle;
    handle.slot = std::uint32_t(number), handle.generation = std::uint32_t(number >> 32);
    const auto* mesh = resources ? resources->mesh(handle) : nullptr;
    if (!mesh || !out) return extensions::refuse(err, HANIYA_EXT_MISSING, "there is no such mesh");
    *out = ContentView::positions(*mesh, w.positions.emplace_back());
    return HANIYA_EXT_OK;
}

// Content of a kind by its key, held until the system returns; null after saying what is wrong.
template<class T> const T* loaded(WorldAccess& w, const char* key, const char* kind, std::uint64_t* version, HaniyaExtError* err, int32_t& code) {
    const auto& host = *w.manager.host;
    auto value = host.content(key);
    code = HANIYA_EXT_MISSING;
    if (!value) return extensions::refuse(err, code, std::string(key) + (host.declares(key) ? " is not loaded; call ctx.assets.load for it first" : " is not defined; defineAsset does that")), nullptr;
    const auto* found = std::get_if<T>(value.get());
    code = found ? HANIYA_EXT_OK : HANIYA_EXT_INVALID_VALUE;
    if (!found) return extensions::refuse(err, code, std::string(key) + " is " + std::string(content::valueKind(*value)) + " content, not " + kind), nullptr;
    if (version) *version = host.contentVersion(key);
    w.held.push_back(std::move(value));
    return found;
}

int32_t data(void* ctx, const char* key, HaniyaBufferView* out, std::uint64_t* version, HaniyaExtError* err) {
    if (!key || !out) return extensions::refuse(err, HANIYA_EXT_INVALID_VALUE, "invalid data arguments");
    int32_t code;
    if (const auto* found = loaded<content::DataAsset>(self(ctx), key, "data", version, err, code)) *out = {found->bytes.data(), found->bytes.size(), HANIYA_DTYPE_U8, 0};
    return code;
}

int32_t sound(void* ctx, const char* key, HaniyaSoundDesc* out, std::uint64_t* version, HaniyaExtError* err) {
    if (!key || !out) return extensions::refuse(err, HANIYA_EXT_INVALID_VALUE, "invalid sound arguments");
    int32_t code;
    if (const auto* found = loaded<content::SoundAsset>(self(ctx), key, "a sound", version, err, code)) *out = ContentView::soundOf(*found);
    return code;
}

int32_t hold(void* ctx, const char* key, HaniyaHeld* out, HaniyaExtError* err) {
    if (!key || !out) return extensions::refuse(err, HANIYA_EXT_INVALID_VALUE, "invalid hold arguments");
    auto value = self(ctx).manager.host->content(key);
    if (!value) return extensions::refuse(err, HANIYA_EXT_MISSING, std::string(key) + " is not loaded");
    using Held = std::shared_ptr<const content::Value>;
    *out = {new Held(std::move(value)), [](void* held) { delete static_cast<Held*>(held); }};
    return HANIYA_EXT_OK;
}

int32_t rig(void* ctx, const char* key, const HaniyaRig** out, std::uint64_t* version, HaniyaExtError* err) {
    if (!key || (!out && !version)) return extensions::refuse(err, HANIYA_EXT_INVALID_VALUE, "invalid rig arguments");
    auto& w = self(ctx);
    const auto& host = *w.manager.host;
    if (!out && (*version = host.contentVersion(key)) != 0) return HANIYA_EXT_OK;
    int32_t code;
    if (const auto* model = loaded<content::ModelAsset>(w, key, "a model", version, err, code); model && out) *out = &w.rigs.emplace_back(*model).get();
    return code;
}

int32_t pose(void* ctx, std::uint64_t entity, const float** joints, std::size_t* jointCount, const float** morphs, std::size_t* morphCount, HaniyaExtError* err) {
    if (!joints || !jointCount || !morphs || !morphCount) return extensions::refuse(err, HANIYA_EXT_INVALID_VALUE, "invalid pose arguments");
    auto& w = self(ctx);
    const auto* own = w.step.read<render::Pose>(entityOf(w, entity));
    if (w.step.violation()) return refuse(err, *w.step.violation());
    const auto* data = own ? own->data.get() : nullptr;
    *joints = data && !data->joints.empty() ? &data->joints[0].axis[0].x : nullptr, *jointCount = data ? data->joints.size() : 0;
    *morphs = data ? data->morphs.data() : nullptr, *morphCount = data ? data->morphs.size() : 0;
    if (data) w.poses.push_back(own->data);
    return HANIYA_EXT_OK;
}

int32_t setPose(void* ctx, std::uint64_t entity, const float* joints, std::size_t jointCount, const float* morphs, std::size_t morphCount, HaniyaExtError* err) {
    if ((jointCount && !joints) || (morphCount && !morphs)) return extensions::refuse(err, HANIYA_EXT_INVALID_VALUE, "invalid set_pose arguments");
    auto& w = self(ctx);
    auto* own = w.step.write<render::Pose>(entityOf(w, entity));
    if (w.step.violation()) return refuse(err, *w.step.violation());
    if (!own) return extensions::refuse(err, HANIYA_EXT_MISSING, "the entity has no core.Pose; add one first");
    auto next = std::make_shared<render::PoseData>();
    next->joints.resize(jointCount);
    if (jointCount) std::memcpy(next->joints.data(), joints, jointCount * sizeof(Affine));
    if (morphCount) next->morphs.assign(morphs, morphs + morphCount);
    if (auto error = render::validate(*next)) return refuse(err, *error);
    own->data = std::move(next);
    return HANIYA_EXT_OK;
}

int32_t transforms(void* ctx, const std::uint64_t* list, std::size_t count, HaniyaPose* out, HaniyaExtError* err) {
    auto& w = self(ctx);
    for (std::size_t i = 0; i < count; ++i) {
        const auto* own = w.step.read<Transform>(entityOf(w, list[i]));
        if (w.step.violation()) return refuse(err, *w.step.violation());
        if (!own) return extensions::refuse(err, HANIYA_EXT_MISSING, "the entity does not exist any more or has no core.Transform");
        out[i] = poseOf(*own);
    }
    return HANIYA_EXT_OK;
}

int32_t setTransforms(void* ctx, const std::uint64_t* list, std::size_t count, const HaniyaPose* from, HaniyaExtError* err) {
    auto& w = self(ctx);
    for (std::size_t i = 0; i < count; ++i)
        if (auto error = w.step.setTransform(entityOf(w, list[i]), transformOf(from[i]))) return refuse(err, *error);
    return HANIYA_EXT_OK;
}

template<class Tag> render::Handle<Tag> handleOf(std::uint64_t number) { return {std::uint32_t(number), std::uint32_t(number >> 32)}; }

int32_t instances(void* ctx, const std::uint64_t* list, std::size_t count, HaniyaInstance* out, HaniyaExtError* err) {
    auto& w = self(ctx);
    for (std::size_t i = 0; i < count; ++i) {
        const auto* m = w.step.read<render::MeshInstance>(entityOf(w, list[i]));
        if (w.step.violation()) return refuse(err, *w.step.violation());
        auto& o = out[i] = {};
        if (!m) {
            o.missing = 1;
            continue;
        }
        o.mesh = numberOf(m->mesh), o.material = numberOf(m->materials[0]), o.layers = m->layers, o.cast_shadows = m->castShadows, o.pickable = m->pickable;
        o.tint[0] = m->tint.r, o.tint[1] = m->tint.g, o.tint[2] = m->tint.b, o.tint[3] = m->tint.a;
        std::ranges::copy(m->params, o.params);
    }
    return HANIYA_EXT_OK;
}

int32_t setInstances(void* ctx, const std::uint64_t* list, std::size_t count, const HaniyaInstance* from, HaniyaExtError* err) {
    auto& w = self(ctx);
    const auto* resources = w.manager.host->resources();
    for (std::size_t i = 0; i < count; ++i) {
        auto* m = w.step.write<render::MeshInstance>(entityOf(w, list[i]));
        if (w.step.violation()) return refuse(err, *w.step.violation());
        if (!m) return extensions::refuse(err, HANIYA_EXT_MISSING, "the entity has no core.MeshInstance");
        const auto& o = from[i];
        const auto mesh = handleOf<render::MeshTag>(o.mesh);
        const auto material = handleOf<render::MaterialTag>(o.material);
        if (resources && ((mesh && mesh != m->mesh && !resources->usable(mesh)) || (material && material != m->materials[0] && !resources->usable(material))))
            return extensions::refuse(err, HANIYA_EXT_MISSING, "a mesh or material of set_instances was released or never made");
        for (const float v : o.tint) if (!std::isfinite(v)) return extensions::refuse(err, HANIYA_EXT_INVALID_VALUE, "a tint of set_instances is no number");
        for (const float v : o.params) if (!std::isfinite(v)) return extensions::refuse(err, HANIYA_EXT_INVALID_VALUE, "params of set_instances are no numbers");
        if (o.tint[3] < 0 || o.tint[3] > 1) return extensions::refuse(err, HANIYA_EXT_OUT_OF_RANGE, "alpha of a tint is from 0 to 1");
        m->mesh = mesh, m->materials[0] = material, m->tint = {o.tint[0], o.tint[1], o.tint[2], o.tint[3]};
        std::copy_n(o.params, 4, m->params.begin());
        m->layers = o.layers, m->castShadows = o.cast_shadows != 0, m->pickable = o.pickable != 0;
    }
    return HANIYA_EXT_OK;
}

int32_t textVersion(void* ctx, const char* component, const char* field, std::uint64_t* out, HaniyaExtError* err) {
    if (!component || !field || !out) return extensions::refuse(err, HANIYA_EXT_INVALID_VALUE, "invalid text_version arguments");
    const auto version = script::Host::textVersion(self(ctx).step, component, field);
    if (auto* error = std::get_if<Error>(&version)) return refuse(err, *error);
    *out = std::get<0>(version);
    return HANIYA_EXT_OK;
}

int32_t name(void* ctx, std::uint64_t number, HaniyaText* out) {
    auto& w = self(ctx);
    const auto e = entityOf(w, number);
    const auto* origin = w.step.alive(e) ? world::originOf(w.step.view(), e) : nullptr;
    w.name = "entity " + std::to_string(number);
    if (origin) {
        const auto place = w.manager.host->source(origin->location);
        const auto called = origin->member.empty() ? origin->object : origin->object.empty() ? origin->member : origin->object + "/" + origin->member;
        w.name = called.empty() ? w.name + (place.empty() ? "" : " of " + place) : called + (place.empty() ? "" : " (" + place + ")");
    }
    *out = {w.name.data(), w.name.size()};
    return HANIYA_EXT_OK;
}
}  // namespace

void WorldAccess::offer(HaniyaSystemCtx& to) {
    to.entities = extensions::entities, to.texts = extensions::texts;
    to.poses = extensions::poses, to.set_poses = setPoses, to.parents = extensions::parents;
    to.moves = extensions::moves, to.changes = extensions::changes;
    to.shown = extensions::shown, to.meshes = extensions::meshes, to.geometry = extensions::geometry;
    to.data = extensions::data, to.sound = extensions::sound, to.hold = extensions::hold, to.name = extensions::name;
    to.rig = extensions::rig, to.pose = extensions::pose, to.set_pose = setPose;
    to.transforms = extensions::transforms, to.set_transforms = setTransforms;
    to.instances = extensions::instances, to.set_instances = setInstances, to.text_version = extensions::textVersion;
}
}  // namespace haniya::extensions
