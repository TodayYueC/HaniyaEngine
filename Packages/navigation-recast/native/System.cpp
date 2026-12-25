// Finds what changed in the world, and has pieces of the meshes made anew.
#include "Navigation.hpp"
#include <chrono>

namespace nav {
using haniya::ext::call;
using haniya::ext::nameOf;
namespace {
constexpr auto F = HANIYA_DTYPE_F32;
struct Pose {
    V3 position;
    float turn[4];
    V3 scale;
    V3 operator()(V3 p) const noexcept {
        p = {p.x * scale.x, p.y * scale.y, p.z * scale.z};
        const V3 q{turn[0], turn[1], turn[2]};
        const auto cross = [](V3 a, V3 b) { return V3{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; };
        const V3 t = cross(q, p) * 2;
        return position + p + t * turn[3] + cross(q, t);
    }
};
static_assert(sizeof(Pose) == sizeof(HaniyaPose));
Pose poseOf(const HaniyaSystemCtx* ctx, Entity e) {
    HaniyaPose out{};
    call([&](HaniyaExtError* err) { return ctx->poses(ctx->ctx, &e, 1, &out, err); });
    return std::bit_cast<Pose>(out);
}
}

Navigation::Navigation(const HaniyaHostApi* api)
    : host(api), crowd(*this), grounds("navigation.Ground", {textColumn("area"), {"solid", HANIYA_DTYPE_U8}}),
      blocks("navigation.Block", {textColumn("kind"), {"size", F, 3}, {"center", F, 3}, textColumn("area")}),
      links("navigation.Link", {{"from", F, 3}, {"to", F, 3}, {"both", HANIYA_DTYPE_U8}, {"radius", F}, textColumn("area")}), walking("navigation.Agent", {}) {
    configure(options);
}

void Navigation::dirty(const Box& box) { for (auto& m : meshes) m->dirty(box); }
void Navigation::dirty(const Way& way) { for (auto& m : meshes) dirty(*m, way); }
void Navigation::dirty(Mesh& m, const Way& way) {
    for (const auto& p : {way.from, way.to}) m.dirty(Cell{int(std::floor(p.x / m.settings.side())), int(std::floor(p.z / m.settings.side()))});
}
void Navigation::everything(Mesh& m) {
    for (auto& known : placed)
        known.each([&](Placed& p) {
            m.dirty(p.bounds());
            if (p.way) dirty(m, *p.way);
        });
    for (const auto& [key, source] : put) m.dirty(source->bounds);
}

void Navigation::changed(const Placed& before, const Placed& now) {
    const auto differ = [](const auto& a, const auto& b) { return (a ? a->hash : 0) != (b ? b->hash : 0); };
    if (differ(before.source, now.source) || differ(before.mark, now.mark)) dirty(before.bounds()), dirty(now.bounds()), world_ = nullptr;
    if (differ(before.way, now.way)) {
        if (before.way) dirty(*before.way);
        if (now.way) dirty(*now.way);
        world_ = nullptr;
    }
}

void Navigation::ground(const HaniyaSystemCtx* ctx, std::size_t row, Placed& p) {
    auto source = std::make_shared<Source>();
    source->area = area(std::string(grounds.text(GroundColumn::Area, row))), source->solid = grounds.flag(GroundColumn::Solid, row);
    p.parts.clear(), p.meshes.clear(), p.versions.clear();
    struct Look { Navigation& all; const HaniyaSystemCtx* ctx; Placed& p; Source& s; std::string failure; } look{*this, ctx, p, *source, {}};
    call([&](HaniyaExtError* err) {
        return ctx->shown(ctx->ctx, p.entity, [](void* user, const HaniyaShown* shown) -> int32_t {
            auto& [all, ctx, p, s, failure] = *static_cast<Look*>(user);
            // What says more about itself is not a part of this one, and nobody walks on those who walk.
            if (shown->entity != p.entity && (all.grounds.row(shown->entity) >= 0 || all.blocks.row(shown->entity) >= 0)) return HANIYA_EXT_MISSING;
            if (all.walking.row(shown->entity) >= 0) return HANIYA_EXT_MISSING;
            p.parts.push_back(shown->entity), p.meshes.push_back(shown->mesh), p.versions.push_back(shown->mesh ? shown->version : 0);
            if (!shown->mesh) return HANIYA_EXT_OK;
            HaniyaMeshDesc mesh{};
            char text[256]{};
            HaniyaExtError err{0, text, sizeof(text)};
            if (const auto code = ctx->geometry(ctx->ctx, shown->mesh, &mesh, &err)) return failure = text, code;
            if (mesh.topology != HANIYA_TRIANGLES) return HANIYA_EXT_OK;
            const float* m = shown->matrix;
            const auto first = std::uint32_t(s.points.size());
            for (std::uint32_t i = 0; i < mesh.vertex_count; ++i) {
                const float *v = mesh.positions + i * 3;
                s.points.push_back({m[0] * v[0] + m[4] * v[1] + m[8] * v[2] + m[12], m[1] * v[0] + m[5] * v[1] + m[9] * v[2] + m[13], m[2] * v[0] + m[6] * v[1] + m[10] * v[2] + m[14]});
            }
            const bool mirrored = m[0] * (m[5] * m[10] - m[6] * m[9]) - m[4] * (m[1] * m[10] - m[2] * m[9]) + m[8] * (m[1] * m[6] - m[2] * m[5]) < 0;
            const auto count = mesh.index_count ? mesh.index_count : mesh.vertex_count;
            for (std::uint32_t i = 0; i + 2 < count; i += 3)
                for (const auto k : {0u, mirrored ? 2u : 1u, mirrored ? 1u : 2u}) s.indices.push_back(first + (mesh.index_count ? mesh.indices[i + k] : i + k));
            return HANIYA_EXT_OK;
        }, &look, err);
    });
    if (!look.failure.empty()) wrong(look.failure);
    source->finish();
    p.source = std::move(source);
}

void Navigation::block(const HaniyaSystemCtx* ctx, std::size_t row, Placed& p) {
    const auto pose = poseOf(ctx, p.entity);
    const auto size = vec(blocks, BlockColumn::Size, row), center = vec(blocks, BlockColumn::Center, row);
    const auto kind = blocks.text(BlockColumn::Kind, row);
    std::vector<V3> corners;
    if (kind == "box") {
        for (int i = 0; i < 8; ++i) corners.push_back(pose(center + V3{size.x * (i & 1 ? 0.5f : -0.5f), size.y * (i & 2 ? 0.5f : -0.5f), size.z * (i & 4 ? 0.5f : -0.5f)}));
    } else if (kind == "cylinder") {
        // Twelve corners a little outside, so that nothing of the round is missed.
        constexpr float c[12]{1, 0.8660254f, 0.5f, 0, -0.5f, -0.8660254f, -1, -0.8660254f, -0.5f, 0, 0.5f, 0.8660254f};
        for (int i = 0; i < 12; ++i)
            for (const float y : {-0.5f, 0.5f}) corners.push_back(pose(center + V3{size.x * 0.5176f * c[i], size.y * y, size.z * 0.5176f * c[(i + 9) % 12]}));
    } else wrong("Block.kind is \"box\" or \"cylinder\", not \"" + std::string(kind) + "\"");
    auto mark = std::make_shared<Mark>();
    const auto name = std::string(blocks.text(BlockColumn::Area, row));
    mark->area = name.empty() ? kBlocked : area(name);
    mark->finish(corners);
    p.parts = {p.entity}, p.mark = std::move(mark);
}

void Navigation::link(const HaniyaSystemCtx* ctx, std::size_t row, Placed& p) {
    const auto pose = poseOf(ctx, p.entity);
    auto way = std::make_shared<Way>();
    way->entity = p.entity, way->from = pose(vec(links, LinkColumn::From, row)), way->to = pose(vec(links, LinkColumn::To, row));
    way->both = links.flag(LinkColumn::Both, row), way->radius = links.number(LinkColumn::Radius, row), way->area = area(std::string(links.text(LinkColumn::Area, row)));
    if (!(way->radius > 0)) wrong("Link.radius must be above 0");
    way->finish();
    p.parts = {p.entity}, p.way = std::move(way);
}

void Navigation::look(const HaniyaSystemCtx* ctx, Table& table, ByEntity<Placed>& known, int kind, std::uint64_t since) {
    for (const auto entity : table.gone())
        if (const auto old = known.take(entity)) changed(*old, {});
    const auto count = table.size();
    std::vector<std::uint8_t> happened(count);
    if (count) call([&](HaniyaExtError* err) { return ctx->changes(ctx->ctx, table.entities().data(), count, since, happened.data(), err); });
    std::vector<std::uint8_t> anew(count);
    for (std::size_t row = 0; row < count; ++row) anew[row] = !known.find(table.entity(row)) || table.state(row) != Row::Same || happened[row];
    if (kind == 0) {
        // What hangs on them is moved by itself, or gets another mesh, or its mesh another shape. All are asked at once.
        parts_.clear();
        for (std::size_t row = 0; row < count; ++row)
            if (!anew[row]) for (const auto part : known.find(table.entity(row))->parts) parts_.push_back(part);
        happened.resize(parts_.size()), shown_.resize(parts_.size()), versions_.resize(parts_.size());
        if (!parts_.empty()) {
            call([&](HaniyaExtError* err) { return ctx->changes(ctx->ctx, parts_.data(), parts_.size(), since, happened.data(), err); });
            call([&](HaniyaExtError* err) { return ctx->meshes(ctx->ctx, parts_.data(), parts_.size(), shown_.data(), versions_.data(), err); });
        }
        std::size_t at = 0;
        for (std::size_t row = 0; row < count; ++row) {
            if (anew[row]) continue;
            const auto& p = *known.find(table.entity(row));
            for (std::size_t i = 0; i < p.parts.size(); ++i, ++at) anew[row] |= happened[at] || shown_[at] != p.meshes[i] || versions_[at] != p.versions[i];
        }
    }
    for (std::size_t row = 0; row < count; ++row) {
        if (!anew[row]) continue;
        auto* p = known.find(table.entity(row));
        if (!p) p = &known.add(table.entity(row));
        const Placed before = *p;
        try {
            if (kind == 0) ground(ctx, row, *p);
            else if (kind == 1) block(ctx, row, *p);
            else link(ctx, row, *p);
        } catch (const haniya::ext::Failure& f) {
            wrong(nameOf(ctx, p->entity) + ": " + f.message, f.code);
        }
        changed(before, *p);
    }
}

void Navigation::sync(const HaniyaSystemCtx* ctx) {
    walking.read(ctx), grounds.read(ctx), blocks.read(ctx), links.read(ctx);
    const auto since = seen_;
    seen_ = ctx->moves(ctx->ctx);
    // Who has a Ground or a Block of their own decides what belongs to a Ground above them.
    look(ctx, grounds, placed[0], 0, since), look(ctx, blocks, placed[1], 1, since), look(ctx, links, placed[2], 2, since);
}

std::shared_ptr<const World> Navigation::world() {
    if (world_) return world_;
    auto next = std::make_shared<World>();
    placed[0].each([&](Placed& p) { next->sources.push_back(p.source); });
    placed[1].each([&](Placed& p) { next->marks.push_back(p.mark); });
    placed[2].each([&](Placed& p) { next->ways.push_back(p.way); });
    for (const auto& [name, source] : put) next->sources.push_back(source);
    return world_ = std::move(next);
}

Entity Navigation::linkOf(std::uint64_t id) const {
    Entity out = 0;
    const_cast<ByEntity<Placed>&>(placed[2]).each([&](const Placed& p) { if (!out && p.way && std::uint32_t(p.way->hash) == id) out = p.entity; });
    return out;
}

void Navigation::settle() {
    for (auto& m : meshes) m->finish(workers, world()), m->fresh = false;
}

void Navigation::ready(const HaniyaSystemCtx* ctx) {
    const auto start = std::chrono::steady_clock::now();
    tick = ctx->tick;
    loadBaked(ctx);
    // The step that was saved had begun already: what it does to the meshes is done, and what it finds is for the next one.
    if (saved_ && !restoring()) return applyRestore(ctx);
    sync(ctx);
    for (auto& m : meshes) m->sort();
    // A mesh is whole as soon as there is ground. After that its pieces come a few steps after what they are made of.
    auto left = std::size_t(options.pieces);
    std::size_t waiting = 0, polygons = 0;
    for (auto& m : meshes) {
        if (m->fresh && !m->waiting.empty()) m->fresh = false, m->finish(workers, world());
        left -= m->launch(workers, world(), tick, options.delay, left);
        m->settle(tick);
        waiting += m->waiting.size() + m->jobs.size(), polygons += m->polygons;
    }
    milliseconds = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    ctx->set_metric(ctx->ctx, "navigation.ms", milliseconds);
    ctx->set_metric(ctx->ctx, "navigation.waiting", double(waiting));
    ctx->set_metric(ctx->ctx, "navigation.polygons", double(polygons));
}

void Navigation::walk(const HaniyaSystemCtx* ctx) {
    if (saved_) return;
    crowd.step(ctx);
    ctx->set_metric(ctx->ctx, "navigation.walkers", double(crowd.table.size()));
    ctx->set_metric(ctx->ctx, "navigation.walkersMs", crowd.milliseconds);
}
}
