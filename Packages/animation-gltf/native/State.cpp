// All that plays as bytes, and entities that go on from them exactly as they would have.
#include "Animation.hpp"
#include <haniya/ext_save.hpp>

namespace anim {
namespace {
using haniya::ext::Reader;
using haniya::ext::Writer;
constexpr std::uint32_t kFormat = 1;

template<class IO, class T> void masked(IO& io, T& all) { io.list(all, [&](auto& m) { io.text(m.joint), io(m.weight); }); }
template<class IO, class T> void group(IO& io, T& g) {
    io.list(g.clips, [&](auto& p) { io.text(p.name), io(p.share); });
    io(g.phase), io(g.speed), io(g.weight), io(g.fade), io(g.leave), io(g.loop), io(g.ended);
}
template<class IO, class T> void layer(IO& io, T& l) {
    io(l.number), io(l.weight), io(l.shown), io(l.toward), io(l.rate), io(l.additive), io.text(l.from);
    io.list(l.groups, [&](auto& g) { group(io, g); });
    masked(io, l.mask);
}
// Goals last for one step, and clips and joints are found again by their names.
template<class IO, class T> void one(IO& io, T& a) {
    io.entity(a.entity);
    io.list(a.layers, [&](auto& l) { layer(io, l); });
    masked(io, a.shapes);
    io.list(a.feet.all, [&](auto& f) { io.text(f.joint), io(f.height), io(f.normal), io(f.wanted), io(f.wantedNormal); });
    io(a.posed);
    io.list(a.joints, [&](auto& m) { io(m); });
    io.list(a.morphs, [&](auto& m) { io(m); });
    io.text(a.feet.hips), io(a.feet.weight), io(a.feet.toward), io(a.feet.speed), io(a.feet.drop);
}
}

std::string Animation::save(std::vector<Entity>& entities) {
    Writer w{{}, entities};
    w(kFormat);
    std::vector<const Animator*> known;
    all.each([&](Animator& a) { known.push_back(&a); });
    w.list(known, [&](const Animator* a) { one(w, *a); });
    return std::move(w.bytes);
}

void Animation::restore(std::string_view bytes, std::vector<Entity> entities) {
    Reader r{bytes, entities};
    std::uint32_t format = 0;
    r(format);
    if (format != kFormat) wrong("the animations were saved by another version of @haniya/animation-gltf");
    saved_ = std::make_unique<Saved>(std::string(bytes), std::move(entities), tick);
}

void Animation::applyRestore() {
    const auto from = std::move(saved_);
    Reader r{from->bytes, from->entities};
    std::uint32_t format = 0;
    std::vector<Animator> known;
    r(format), r.list(known, [&](Animator& a) { one(r, a); });
    all.clear(), table.forget(), drivers.forget(), waiting_.clear();
    structure_ = ~0ull;
    for (auto& a : known) {
        if (const auto entity = a.entity) all.add(entity) = std::move(a);
    }
}
}
