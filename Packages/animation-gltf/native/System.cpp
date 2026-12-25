// The life of what is animated: from the components to a pose, once a step.
#include "Animation.hpp"
#include <bit>
#include <chrono>

namespace anim {
using haniya::ext::call;
using haniya::ext::nameOf;
using haniya::ext::textColumn;

std::initializer_list<haniya::ext::Column> Animation::columns() {
    static const std::initializer_list<haniya::ext::Column> all{textColumn("model"), textColumn("sources"), textColumn("names"), textColumn("motion"),
                                                                {"turns", HANIYA_DTYPE_U8, 1}, textColumn("start"), {"speed", HANIYA_DTYPE_F32, 1}};
    return all;
}

Layer& Animator::layer(int number) {
    auto it = std::lower_bound(layers.begin(), layers.end(), number, [](const Layer& l, int n) { return l.number < n; });
    if (it == layers.end() || it->number != number) {
        it = layers.insert(it, Layer{});
        it->number = number;
    }
    return *it;
}

void Animator::bind() {
    const auto& m = model();
    if (!motion.empty()) m.need(motion);
    for (auto& layer : layers) {
        for (auto& group : layer.groups)
            for (auto& p : group.clips) p.clip = &library->need(p.name);
        if (!layer.from.empty()) library->need(layer.from);
        layer.joints.clear();
        if (layer.mask.empty()) continue;
        layer.joints.assign(m.joints.size(), 0);
        std::vector<bool> named(m.joints.size());
        for (const auto& part : layer.mask) {
            const auto at = std::size_t(m.need(part.joint));
            layer.joints[at] = part.weight, named[at] = true;
        }
        for (std::size_t i = 0; i < m.joints.size(); ++i)
            if (!named[i] && m.joints[i].parent >= 0) layer.joints[i] = layer.joints[std::size_t(m.joints[i].parent)];
    }
    for (const auto& s : shapes) (void)m.morph(s.joint);
    for (const auto& f : feet.all) m.need(f.joint);
    goals.clear(), aheadBy = -1, fresh = true;
    if (joints.size() != m.joints.size() || morphs.size() != m.morphs.size()) joints.clear(), morphs.clear(), posed = false;
}

Animator& Animation::need(Entity entity) const {
    if (auto* a = all.find(entity); a && a->library) return *a;
    wrong("this entity has no Animator that has come to life; anim.add gives it one, which works from the end of the step on", HANIYA_EXT_MISSING);
}

void Animation::later(Entity entity, std::function<void(Animator&)> run) {
    if (auto* a = all.find(entity); a && a->library) run(*a), a->aheadBy = -1;
    else waiting_.push_back({entity, std::move(run), tick});
}

void Animation::look(const HaniyaSystemCtx* ctx) {
    table.read(ctx);
    for (const auto entity : table.gone()) (void)all.take(entity);
    for (std::size_t row = 0; row < table.size(); ++row) {
        const auto entity = table.entity(row);
        auto* a = all.find(entity);
        const bool begins = !a;
        if (begins) a = &all.add(entity);
        try {
            auto library = libraries.find(ctx, std::string(table.text(animator::Model, row)), std::string(table.text(animator::Sources, row)), std::string(table.text(animator::Names, row)));
            const bool other = a->library != library || a->motion != table.text(animator::Motion, row);
            a->library = std::move(library);
            a->motion = table.text(animator::Motion, row), a->turns = table.flag(animator::Turns, row), a->speed = table.number(animator::Speed, row);
            if (const auto start = table.text(animator::Start, row); begins && !start.empty()) a->layer(0).groups.push_back({{{std::string(start)}}});
            if (other) a->bind();
        } catch (const haniya::ext::Failure& f) {
            wrong(nameOf(ctx, entity) + ": " + f.message, f.code);
        }
    }
    const auto waiting = std::move(waiting_);
    waiting_.clear();
    for (const auto& [entity, run, since] : waiting) {
        auto* a = all.find(entity);
        if (!a && since == tick) {  // What anim.add gives comes with the end of the step.
            waiting_.push_back({entity, run, since});
            continue;
        }
        if (!a) wrong(nameOf(ctx, entity) + " was told to play something and has no Animator; anim.add gives it one", HANIYA_EXT_MISSING);
        run(*a);
    }
}

void Animation::lookDrivers(const HaniyaSystemCtx* ctx) {
    drivers.read(ctx);
    for (std::size_t row = 0; row < drivers.size(); ++row) {
        const auto of = *drivers.at<Entity>(drives::Of, row);
        const float weight = drivers.number(drives::Weight, row);
        if (!of || weight <= 0) continue;
        auto* a = all.find(of);
        try {
            if (!a) wrong(nameOf(ctx, of) + " has no Animator", HANIYA_EXT_MISSING);
            a->driven.push_back({a->model().need(drivers.text(drives::Joint, row)), drivers.entity(row), weight});
        } catch (const haniya::ext::Failure& f) {
            wrong(nameOf(ctx, drivers.entity(row)) + ": its Drives: " + f.message, f.code);
        }
    }
    if (drivers.size())
        for (const auto entity : table.entities()) {
            auto& list = all.find(entity)->driven;
            std::stable_sort(list.begin(), list.end(), [](const Driven& x, const Driven& y) { return x.joint < y.joint; });
        }
}

void Animation::begin(const HaniyaSystemCtx* ctx) {
    tick = ctx->tick;
    if (saved_) applyRestore();
    look(ctx);
}

void Animation::update(const HaniyaSystemCtx* ctx) {
    const auto start = std::chrono::steady_clock::now();
    if (saved_ && saved_->since == ctx->tick) return;  // What this step does is put back when it ends.
    look(ctx), lookDrivers(ctx);
    for (const auto entity : table.entities()) {
        try {
            pose(ctx, *all.find(entity), ctx->dt);
        } catch (const haniya::ext::Failure& f) {
            wrong(nameOf(ctx, entity) + ": " + f.message, f.code);
        }
    }
    if (ctx->structure != structure_) findBones(ctx), structure_ = ctx->structure;
    std::vector<Entity> moved;
    std::vector<HaniyaPose> places;
    place(ctx, moved, places);
    if (!moved.empty()) call([&](HaniyaExtError* err) { return ctx->set_transforms(ctx->ctx, moved.data(), moved.size(), places.data(), err); });
    milliseconds = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    ctx->set_metric(ctx->ctx, "animation.ms", milliseconds);
    ctx->set_metric(ctx->ctx, "animation.animated", double(table.size()));
}

void Animation::pose(const HaniyaSystemCtx* ctx, Animator& a, float seconds) {
    const auto& model = a.model();
    std::vector<Passed> passed;
    advance(a, a.layers, seconds, &marks, &passed);
    Pose now;
    blend(a, a.layers, now);
    std::vector<Matrix> joints;
    model.stand(now, joints);
    if (!a.goals.empty()) {
        HaniyaPose at{};
        call([&](HaniyaExtError* err) { return ctx->poses(ctx->ctx, &a.entity, 1, &at, err); });
        const auto here = std::bit_cast<Place>(at);
        const auto from = inverse(matrix(here));
        const auto turn = back(here.turn);
        for (auto& g : a.goals) {  // Asked for in the world.
            const auto point = [&](std::size_t i) {
                const auto p = from.point({g.values[i], g.values[i + 1], g.values[i + 2]});
                g.values[i] = p.x, g.values[i + 1] = p.y, g.values[i + 2] = p.z;
            };
            const auto rotation = [&](std::size_t i, bool change) {
                auto q = turn * Quat{g.values[i], g.values[i + 1], g.values[i + 2], g.values[i + 3]};
                if (change) q = q * here.turn;
                g.values[i] = q.x, g.values[i + 1] = q.y, g.values[i + 2] = q.z, g.values[i + 3] = q.w;
            };
            if (g.kind == Goal::Reach) point(0), point(10), rotation(5, false);
            if (g.kind == Goal::Look) point(0);
            if (g.kind == Goal::Move) {
                const auto d = from.direction({g.values[0], g.values[1], g.values[2]});
                g.values = {d.x, d.y, d.z};
            }
            if (g.kind == Goal::Turn && g.values[5] != 0) rotation(0, true);
            pursue(model, g, now, joints);
        }
        a.goals.clear();
    }
    stand(a, seconds, now, joints);
    follow(ctx, a, now);
    if (!a.driven.empty()) model.stand(now, joints), a.driven.clear();
    const bool same = !a.fresh && a.joints.size() == joints.size() && a.morphs == now.morphs && (joints.empty() || std::memcmp(a.joints.data(), joints.data(), joints.size() * sizeof(Matrix)) == 0);
    a.joints = std::move(joints), a.morphs = std::move(now.morphs), a.fresh = false, a.posed = true;
    if (!same)
        call([&](HaniyaExtError* err) {
            return ctx->set_pose(ctx->ctx, a.entity, a.joints.empty() ? nullptr : &a.joints[0].axis[0].x, a.joints.size(), a.morphs.data(), a.morphs.size(), err);
        });
    tell(ctx, a.entity, passed);
}

void Animation::follow(const HaniyaSystemCtx* ctx, Animator& a, Pose& pose) {
    if (a.driven.empty()) return;
    const auto& model = a.model();
    std::vector<Entity> list{a.entity};
    for (const auto& d : a.driven) list.push_back(d.by);
    std::vector<HaniyaPose> at(list.size());
    call([&](HaniyaExtError* err) { return ctx->poses(ctx->ctx, list.data(), list.size(), at.data(), err); });
    const auto here = [&](std::size_t i) { return std::bit_cast<Place>(at[i]); };
    const auto into = inverse(matrix(here(0)));
    std::vector<Matrix> joints;
    for (std::size_t i = 0; i < a.driven.size(); ++i) {
        const auto [joint, by, weight] = a.driven[i];
        model.stand(pose, joints);
        const int up = model.joints[std::size_t(joint)].parent;
        auto body = here(i + 1);
        body.scale = {1, 1, 1};  // Bodies have their size by themselves.
        auto next = placeOf(inverse(up < 0 ? model.base : joints[std::size_t(up)]) * into * matrix(body));
        auto& own = pose.joints[std::size_t(joint)];
        next.scale = own.scale;
        own = mix(own, next, weight);
    }
}

void Animation::tell(const HaniyaSystemCtx* ctx, Entity entity, const std::vector<Passed>& passed) {
    using namespace haniya::ext;
    for (const auto& p : passed)
        call([&](HaniyaExtError* err) {
            const auto layer = makeF64(p.layer);
            if (p.name.empty()) return emit(ctx, "animation.Ended", {{"entity", makeU64(entity)}, {"clip", makeString(p.clip)}, {"layer", layer}}, err);
            return emit(ctx, "animation.Mark", {{"entity", makeU64(entity)}, {"clip", makeString(p.clip)}, {"name", makeString(p.name)}, {"layer", layer}, {"weight", makeF64(p.weight)}}, err);
        });
}

void Animation::findBones(const HaniyaSystemCtx* ctx) {
    bones_.clear();
    std::map<Entity, int> joints;
    const char* component = "core.Bone";
    call([&](HaniyaExtError* err) {
        return haniya::ext::query(ctx, {&component, 1}, [&](const HaniyaBatch& batch) -> int32_t {
            const auto which = haniya::ext::column<int32_t>(batch, component, "joint", err);
            for (std::uint32_t i = 0; i < batch.count; ++i) joints.emplace(batch.entities[i], which[i]);
            return HANIYA_EXT_OK;
        }, err);
    });
    for (const auto& [entity, joint] : joints) {
        Bone b{entity, 0, joint, -1, {}};
        bool found = false;
        for (Entity at = entity; !b.of;) {
            Entity up = 0;
            call([&](HaniyaExtError* err) { return ctx->parents(ctx->ctx, &at, 1, &up, err); });
            if (!up) break;
            if (all.find(up)) b.of = up;
            else if (const auto it = joints.find(up); it != joints.end() && !found) b.above = it->second, found = true;
            else if (!found) b.between.push_back(up);
            at = up;
        }
        if (b.of) bones_.push_back(std::move(b));  // The others belong to something without an Animator.
    }
}

void Animation::place(const HaniyaSystemCtx* ctx, std::vector<Entity>& moved, std::vector<HaniyaPose>& places) {
    for (const auto& b : bones_) {
        const auto& a = *all.find(b.of);
        if (std::size_t(b.joint) >= a.joints.size()) wrong(nameOf(ctx, b.entity) + ": its Bone names joint " + std::to_string(b.joint) + ", and " + a.model().key + " has " + std::to_string(a.joints.size()), HANIYA_EXT_OUT_OF_RANGE);
        auto parent = b.above >= 0 ? a.joints[std::size_t(b.above)] : Matrix{};
        if (!b.between.empty()) {
            std::vector<HaniyaPose> own(b.between.size());
            call([&](HaniyaExtError* err) { return ctx->transforms(ctx->ctx, b.between.data(), own.size(), own.data(), err); });
            for (auto i = own.size(); i-- > 0;) parent = parent * matrix(std::bit_cast<Place>(own[i]));
        }
        moved.push_back(b.entity), places.push_back(std::bit_cast<HaniyaPose>(placeOf(inverse(parent) * a.joints[std::size_t(b.joint)])));
    }
}
}
