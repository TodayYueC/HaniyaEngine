// The whole simulation as text, and a world that goes on from it exactly as it would have.
#include "Physics.hpp"
#include "Plan.hpp"
#include <type_traits>

namespace physics {
namespace {
constexpr std::uint32_t kFormat = 1;

struct Writer {
    std::string bytes;
    std::vector<Entity>& entities;
    std::unordered_map<Entity, std::uint32_t> known{};
    template<class T> void put(const T& v) {
        static_assert(std::is_trivially_copyable_v<T>);
        bytes.append(reinterpret_cast<const char*>(&v), sizeof(T));
    }
    void put(const std::string& v) { put(std::uint64_t(v.size())), bytes += v; }
    std::uint32_t numberOf(Entity e) {
        if (!e) return ~0u;
        const auto [at, fresh] = known.try_emplace(e, std::uint32_t(entities.size()));
        if (fresh) entities.push_back(e);
        return at->second;
    }
    void entity(Entity e) { put(numberOf(e)); }
    template<class List, class Each> void list(const List& all, Each&& each) {
        put(std::uint32_t(all.size()));
        for (const auto& one : all) each(one);
    }
    template<class T> void plain(const std::vector<T>& all) { list(all, [&](const T& v) { put(v); }); }
    void vector(Vec3 v) { put(v.GetX()), put(v.GetY()), put(v.GetZ()); }
    void quat(Quat q) { put(q.GetX()), put(q.GetY()), put(q.GetZ()), put(q.GetW()); }
};
struct Reader {
    std::string_view bytes;
    const std::vector<Entity>& entities;
    void take(void* to, std::size_t size) {
        if (bytes.size() < size) wrong("the saved physics is damaged");
        std::memcpy(to, bytes.data(), size);
        bytes.remove_prefix(size);
    }
    template<class T> T get() {
        T v;
        take(&v, sizeof(T));
        return v;
    }
    std::string text() {
        const auto size = get<std::uint64_t>();
        if (size > bytes.size()) wrong("the saved physics is damaged");
        std::string out(bytes.substr(0, std::size_t(size)));
        bytes.remove_prefix(std::size_t(size));
        return out;
    }
    Entity named(std::uint64_t at) const {
        if (std::uint32_t(at) == ~0u) return 0;
        if (at >= entities.size()) wrong("the saved physics is damaged");
        return entities[std::size_t(at)];
    }
    Entity entity() { return named(get<std::uint32_t>()); }
    template<class Each> void list(Each&& each) {
        for (auto n = get<std::uint32_t>(); n--;) each();
    }
    template<class T> std::vector<T> plain() {
        std::vector<T> out;
        list([&] { out.push_back(get<T>()); });
        return out;
    }
    Vec3 vector() {
        const auto x = get<float>(), y = get<float>(), z = get<float>();
        return {x, y, z};
    }
    Quat quat() {
        const auto x = get<float>(), y = get<float>(), z = get<float>(), w = get<float>();
        return {x, y, z, w};
    }
};
}

std::string Physics::save(std::vector<Entity>& entities) {
    Writer w{{}, entities};
    w.put(kFormat);
    w.vector(gravity);
    w.plain(sequences), w.plain(freeIds), w.put(nextCharacter);
    std::vector<const Thing*> all;
    things.each([&](Thing& t) { if (!t.id.IsInvalid()) all.push_back(&t); });
    std::sort(all.begin(), all.end(), [](auto* a, auto* b) { return a->id < b->id; });
    w.list(all, [&](const Thing* t) {
        w.entity(t->entity), w.put(t->id), w.vector(t->pose.position), w.quat(t->pose.rotation);
        w.list(t->colliders, [&](Entity e) { w.entity(e); });
        w.put(t->carried);
    });
    // Everything that holds bodies, in the order in which it is solved.
    std::unordered_map<const JPH::Constraint*, Entity> owners;
    joints.each([&](Hinged& j) { if (j.joint) owners[j.joint] = j.entity; });
    cars.each([&](Driven& c) { if (c.constraint) owners[c.constraint] = c.entity; });
    w.list(system->GetConstraints(), [&](const Ref<JPH::Constraint>& c) { w.entity(owners.at(c)); });
    std::vector<const Hinged*> held;
    joints.each([&](Hinged& j) { if (j.framed) held.push_back(&j); });
    w.list(held, [&](const Hinged* j) {
        w.entity(j->entity);
        for (const auto v : {j->frame.a, j->frame.xa, j->frame.ya, j->frame.b, j->frame.xb, j->frame.yb}) w.vector(v);
        w.put(j->frame.length);
    });
    std::vector<const Driven*> driven;
    cars.each([&](Driven& c) { driven.push_back(&c); });
    w.list(driven, [&](const Driven* c) {
        w.entity(c->entity);
        w.list(c->wheels, [&](const Driven::Rest& r) { w.entity(r.entity), w.vector(r.position), w.quat(r.rotation); });
    });
    std::vector<const Placed*> fits;
    placed.each([&](Placed& one) { fits.push_back(&one); });
    w.list(fits, [&](const Placed* one) {
        w.entity(one->entity), w.vector(one->pose.position), w.quat(one->pose.rotation), w.vector(one->pose.scale);
        w.plain(one->matrices);
    });
    std::vector<const Sheet*> soft;
    sheets.each([&](Sheet& s) { soft.push_back(&s); });
    w.list(soft, [&](const Sheet* s) {
        w.entity(s->entity), w.put(s->mesh);
        w.plain(s->points), w.plain(s->triangles);
        w.list(s->rest, [&](Vec3 v) { w.vector(v); });
        w.vector(s->scale);
    });
    w.list(crowd.mCharacters, [&](const JPH::CharacterVirtual* c) {
        const auto& one = *walkers.find(c->GetUserData());
        w.entity(one.entity), w.put(c->GetID().GetValue()), w.put(one.height), w.put(one.radius);
    });
    w.list(contacts.touching(), [&](const Contacts::Touch& t) {
        w.put(t.pair), w.entity(t.a), w.entity(t.b), w.entity(t.aPart), w.entity(t.bPart), w.put(t.sensor);
    });
    w.list(awake, [&](Entity e) { w.entity(e); });
    w.list(pushes, [&](const Push& p) { w.put(p.kind), w.entity(p.entity), w.vector(p.value), w.vector(p.at), w.put(p.hasPoint); });
    JPH::StateRecorderImpl state;
    system->SaveState(state);
    for (const auto* c : crowd.mCharacters) c->SaveState(state);
    w.put(state.GetData());
    // What the game changes after the last step and before this is saved must be noticed after it is restored, too.
    std::string known;
    tables.each([&](Table& t) { t.save(known, [&](Entity e) { return w.numberOf(e); }); });
    w.put(known);
    return std::move(w.bytes);
}

void Physics::restore(std::string_view blob, std::vector<Entity> entities) {
    auto next = std::make_unique<Plan>();
    next->tick = tick;
    Reader r{blob, entities};
    if (r.get<std::uint32_t>() != kFormat) wrong("the physics was saved by another version of @haniya/physics-jolt");
    next->gravity = r.vector();
    next->sequences = r.plain<std::uint8_t>(), next->freeIds = r.plain<std::uint32_t>(), next->nextCharacter = r.get<std::uint32_t>();
    std::uint32_t order = 0;
    r.list([&] {
        const auto e = r.entity();
        Plan::Kept kept{r.get<JPH::BodyID>(), order++, r.vector(), {}, {}};
        kept.rotation = r.quat();
        r.list([&] { kept.colliders.push_back(r.entity()); });
        if (r.get<bool>()) next->carried.push_back(e);
        if (e) next->things[e] = std::move(kept);
        else next->freeIds.push_back(kept.id.GetIndex()), next->whole = false;
    });
    r.list([&] { next->jointOrder.push_back(r.entity()); });
    r.list([&] {
        const auto e = r.entity();
        auto& j = next->joints[e];
        for (auto* v : {&j.frame.a, &j.frame.xa, &j.frame.ya, &j.frame.b, &j.frame.xb, &j.frame.yb}) *v = r.vector();
        j.frame.length = r.get<float>();
    });
    r.list([&] {
        auto& wheels = next->wheels[r.entity()];
        r.list([&] {
            const auto e = r.entity();
            const auto p = r.vector();
            wheels.push_back({e, p, r.quat()});
        });
    });
    r.list([&] {
        auto& fit = next->fits[r.entity()];
        fit.pose.position = r.vector(), fit.pose.rotation = r.quat(), fit.pose.scale = r.vector();
        fit.matrices = r.plain<JPH::Mat44>();
    });
    r.list([&] {
        const auto e = r.entity();
        auto& s = next->sheets[e];
        s.entity = e, s.mesh = r.get<std::uint64_t>();
        s.points = r.plain<std::uint32_t>(), s.triangles = r.plain<std::uint32_t>();
        r.list([&] { s.rest.push_back(r.vector()); });
        s.scale = r.vector();
    });
    r.list([&] {
        const auto e = r.entity();
        next->characterOrder.push_back(e);
        next->characters[e] = r.get<std::uint32_t>();
        const auto height = r.get<float>();
        next->sizes[e] = {height, r.get<float>()};
    });
    r.list([&] {
        const auto pair = r.get<JPH::SubShapeIDPair>();
        const auto a = r.entity(), b = r.entity(), aPart = r.entity(), bPart = r.entity();
        next->touching.push_back({pair, a, b, aPart, bPart, r.get<bool>()});
    });
    r.list([&] { next->awake.push_back(r.entity()); });
    r.list([&] {
        const auto kind = r.get<Push::Kind>();
        const auto e = r.entity();
        const auto value = r.vector(), at = r.vector();
        const bool point = r.get<bool>();
        if (e) next->pushes.push_back({kind, e, value, at, point});
    });
    next->state = r.text();
    next->known = r.text();
    next->entities = entities;
    plan = std::move(next);
}

void Physics::beginRestore() {
    clear();
    gravity = plan->gravity, sequences = plan->sequences, freeIds = plan->freeIds, nextCharacter = plan->nextCharacter, pushes = plan->pushes;
}

void Physics::finishRestore() {
    const auto done = std::move(plan);
    const auto lost = [&] { host.log(1, "physics: what was saved does not fit the restored world, so its bodies start with the speeds in their components"); };
    if (!done->whole) return lost();
    std::vector<JPH::Constraint*> now, then;
    for (const auto& c : system->GetConstraints()) now.push_back(c);
    for (const auto e : done->jointOrder) {
        if (const auto* j = joints.find(e); j && j->joint) then.push_back(j->joint);
        else if (const auto* c = cars.find(e); c && c->constraint) then.push_back(c->constraint);
    }
    if (then.size() != done->jointOrder.size() || then.size() != now.size() || crowd.mCharacters.size() != done->characterOrder.size()) return lost();
    std::vector<Ref<JPH::Constraint>> alive(now.begin(), now.end());
    if (!now.empty()) system->RemoveConstraints(now.data(), int(now.size())), system->AddConstraints(then.data(), int(then.size()));
    JPH::StateRecorderImpl state;
    state.WriteBytes(done->state.data(), done->state.size());
    state.Rewind();
    if (!system->RestoreState(state)) return lost();
    for (auto* c : crowd.mCharacters) c->RestoreState(state);
    if (state.IsFailed()) return lost();
    for (const auto e : done->carried) if (auto* t = things.find(e)) t->carried = true;
    awake = done->awake;
    std::sort(awake.begin(), awake.end());
    contacts.clear();
    for (const auto& t : done->touching) contacts.restore(t);
    for (const auto& [e, was] : done->things)
        if (auto* t = things.find(e)) t->pose.position = was.position, t->pose.rotation = was.rotation;
    std::string_view known = done->known;
    const Reader names{{}, done->entities};
    tables.each([&](Table& t) { t.load(known, [&](std::uint64_t at) { return names.named(at); }); });
    resumed = true;
}
}
