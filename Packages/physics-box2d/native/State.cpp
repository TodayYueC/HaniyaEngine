// The whole simulation as bytes, and a world that goes on from them exactly as it would have.
#include "Physics2D.hpp"
#include <cstring>
#include <type_traits>

namespace physics2d {
namespace {
constexpr std::uint32_t kFormat = 1;
struct Reader {
    std::string_view bytes;
    const std::vector<Entity>& entities;
    template<class T> void operator()(T& v) {
        static_assert(std::is_trivially_copyable_v<T>);
        if (bytes.size() < sizeof(T)) wrong("the saved physics is damaged");
        std::memcpy(&v, bytes.data(), sizeof(T));
        bytes.remove_prefix(sizeof(T));
    }
    Entity named(std::uint64_t at) const {
        if (std::uint32_t(at) == ~0u) return 0;
        if (at >= entities.size()) wrong("the saved physics is damaged");
        return entities[std::size_t(at)];
    }
    void entity(Entity& e) {
        std::uint32_t at = 0;
        (*this)(at);
        e = named(at);
    }
    template<class List, class Each> void list(List& all, Each&& each) {
        std::uint32_t n = 0;
        (*this)(n);
        for (all.clear(); n--;) {
            typename List::value_type one{};
            each(one);
            all.push_back(std::move(one));
        }
    }
};
struct Writer {
    std::string bytes;
    std::vector<Entity>& entities;
    std::unordered_map<Entity, std::uint32_t> known{};
    template<class T> void operator()(const T& v) {
        static_assert(std::is_trivially_copyable_v<T>);
        bytes.append(reinterpret_cast<const char*>(&v), sizeof(T));
    }
    std::uint32_t numberOf(Entity e) {
        if (!e) return ~0u;
        const auto [at, fresh] = known.try_emplace(e, std::uint32_t(entities.size()));
        if (fresh) entities.push_back(e);
        return at->second;
    }
    void entity(const Entity& e) { (*this)(numberOf(e)); }
    template<class List, class Each> void list(const List& all, Each&& each) {
        (*this)(std::uint32_t(all.size()));
        for (const auto& one : all) each(one);
    }
};
// The same words write and read.
template<class IO, class T> void thing(IO& io, T& t) {
    io.entity(t.entity), io(t.id), io(t.role), io(t.pose), io(t.moved), io(t.carried), io(t.below);
    io.list(t.colliders, [&](auto& e) { io.entity(e); });
    io.list(t.held, [&](auto& e) { io.entity(e); });
}
template<class IO, class T> void part(IO& io, T& p) {
    io.entity(p.entity), io.entity(p.owner), io(p.pose), io(p.chain), io(p.version);
    io.list(p.shapes, [&](auto& id) { io(id); });
    io.list(p.shows, [&](auto& e) { io.entity(e); });
}
template<class IO, class T> void held(IO& io, T& j) { io.entity(j.entity), io.entity(j.a), io.entity(j.b), io(j.own), io(j.other), io(j.length), io(j.framed), io(j.id); }
template<class IO, class T> void info(IO& io, T& i) { io(i.generation), io.entity(i.owner), io.entity(i.part), io(i.sensor), io(i.oneWay); }
template<class IO, class T> void touch(IO& io, T& t) { io(t.a), io(t.b), io.entity(t.entityA), io.entity(t.entityB), io.entity(t.partA), io.entity(t.partB), io(t.sensor); }
template<class IO, class T> void pushed(IO& io, T& p) { io(p.kind), io.entity(p.entity), io(p.value), io(p.at), io(p.hasPoint); }
}

std::string Physics2D::save(std::vector<Entity>& entities) {
    Writer w{{}, entities};
    w(kFormat), w(settings.unitsPerMetre), w(gravity), w(ground);
    std::vector<const Thing*> all;
    things.each([&](Thing& t) { all.push_back(&t); });
    w.list(all, [&](const Thing* t) { thing(w, *t); });
    std::vector<const Placed*> parts;
    placed.each([&](Placed& p) { parts.push_back(&p); });
    w.list(parts, [&](const Placed* p) { part(w, *p); });
    std::vector<const Hinged*> hinges;
    joints.each([&](Hinged& j) { hinges.push_back(&j); });
    w.list(hinges, [&](const Hinged* j) { held(w, *j); });
    w.list(infos, [&](const ShapeInfo& i) { info(w, i); });
    std::vector<Touch> touches;
    for (const auto& [key, t] : touching) touches.push_back(t);
    w.list(touches, [&](const Touch& t) { touch(w, t); });
    w.list(pushes, [&](const Push& p) { pushed(w, p); });
    std::string known;
    tables.each([&](Table& t) { t.save(known, [&](Entity e) { return w.numberOf(e); }); });
    w(std::uint64_t(known.size())), w.bytes += known;
    std::string image(std::size_t(b2World_GetSnapshot(world, nullptr, 0)), '\0');
    b2World_GetSnapshot(world, reinterpret_cast<std::uint8_t*>(image.data()), int(image.size()));
    return w.bytes + image;
}

void Physics2D::restore(std::string_view bytes, std::vector<Entity> entities) {
    Reader r{bytes, entities};
    std::uint32_t format = 0;
    r(format);
    if (format != kFormat) wrong("the physics was saved by another version of @haniya/physics-box2d");
    saved = std::make_unique<Saved>(Saved{tick, std::string(bytes), std::move(entities)});
}

void Physics2D::applyRestore() {
    const auto from = std::move(saved);
    Reader r{from->bytes, from->entities};
    std::uint32_t format = 0;
    r(format), r(settings.unitsPerMetre), r(gravity), r(ground);
    std::vector<Thing> all;
    std::vector<Placed> parts;
    std::vector<Hinged> hinges;
    std::vector<ShapeInfo> shapes;
    std::vector<Touch> touches;
    std::vector<Push> waiting;
    r.list(all, [&](Thing& t) { thing(r, t); });
    r.list(parts, [&](Placed& p) { part(r, p); });
    r.list(hinges, [&](Hinged& j) { held(r, j); });
    r.list(shapes, [&](ShapeInfo& i) { info(r, i); });
    r.list(touches, [&](Touch& t) { touch(r, t); });
    r.list(waiting, [&](Push& p) { pushed(r, p); });
    std::uint64_t size = 0;
    r(size);
    if (size > r.bytes.size()) wrong("the saved physics is damaged");
    auto known = r.bytes.substr(0, std::size_t(size));
    const auto image = r.bytes.substr(std::size_t(size));
    clear();
    if (!b2World_RestoreFromSnapshot(world, reinterpret_cast<const std::uint8_t*>(image.data()), int(image.size()))) {
        start();  // Everything is made anew from the components, below.
        host.log(1, "physics: what was saved comes from another Box2D, so the bodies start with the speeds in their components");
        return;
    }
    // Another run may have another number for its world.
    const auto here = [&](auto& id) { if (B2_IS_NON_NULL(id)) id.world0 = std::uint16_t(world.index1 - 1); };
    here(ground);
    for (auto& j : hinges)
        if (here(j.id); j.entity) joints.add(j.entity) = std::move(j);
        else if (B2_IS_NON_NULL(j.id)) b2DestroyJoint(j.id);
    for (auto& p : parts) {
        here(p.chain);
        for (auto& s : p.shapes) here(s);
        p.meshes.assign(p.shows.size(), 0), p.versions.assign(p.shows.size(), 0);
        if (p.entity) placed.add(p.entity) = std::move(p);
    }
    for (auto& t : all) {
        here(t.id);
        if (!t.entity) {  // The game has lost it since.
            b2DestroyBody(t.id);
            continue;
        }
        auto& to = things.add(t.entity);
        to = std::move(t);
        b2Body_SetUserData(to.id, &to);
    }
    joints.each([](Hinged& j) { if (B2_IS_NON_NULL(j.id) && !b2Joint_IsValid(j.id)) j.id = b2_nullJointId; });
    infos = std::move(shapes), pushes = std::move(waiting);
    for (const auto& t : touches) touching.emplace(std::pair(t.a, t.b), t), ++pairs[pairOf(t)];
    tables.each([&](Table& t) { t.load(known, [&](std::uint64_t at) { return r.named(at); }); });
    resumed = true;
}
}
