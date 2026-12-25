// What plays, for ctx.capture and ctx.restore. The sounds go on from where they were.
#include "Score.hpp"

namespace audio {
namespace {
using namespace haniya::ext;
template<class IO> void one(IO& io, Fade& f) { io(f.now), io(f.to), io(f.left); }
template<class IO> void one(IO& io, Sound& s) {
    io(s.id), io.text(s.key), io.text(s.bus), io.entity(s.entity), io.entity(s.speaker), io(s.place), io(s.at), io(s.velocity), io(s.turned), io(s.known), io(s.how);
    one(io, s.gain), one(io, s.rate), one(io, s.pan), one(io, s.muffled);
    io(s.loops), io(s.paused), io(s.seconds), io(s.after), io(s.mark), io(s.fadeIn), io(s.loud), io(s.doppler);
}
template<class IO> void one(IO& io, EffectSettings& e) { io(e.kind), io(e.v), io.text(e.by); }
// A map as a list of pairs, which the reader turns back.
template<class IO, class Map, class Each> void map(IO& io, Map& m, Each&& each) {
    using Pair = std::pair<typename Map::key_type, typename Map::mapped_type>;
    std::vector<Pair> all;
    if constexpr (!IO::reads) all.assign(m.begin(), m.end());
    io.list(all, [&](auto& p) { each(const_cast<Pair&>(p)); });
    if constexpr (IO::reads) m = Map(std::make_move_iterator(all.begin()), std::make_move_iterator(all.end()));
}
}

std::string Score::save(std::vector<Entity>& entities) {
    Writer io{{}, entities};
    io(next), io(ears);
    map(io, sounds, [&](auto& p) { io(p.first), one(io, p.second); });
    map(io, paused, [&](auto& p) { io.text(p.first), io(p.second); });
    map(io, effects_, [&](auto& p) { io.text(p.first), io.list(p.second, [&](auto& e) { one(io, const_cast<EffectSettings&>(e)); }); });
    io.list(ended_, [&](const Entity& e) { io.entity(e); });
    speakers_.save(io.bytes, [&](std::uint64_t e) { return std::uint64_t(io.numberOf(e)); });
    return std::move(io.bytes);
}

void Score::restore(std::string_view bytes, std::vector<Entity> entities) { restoring_ = std::make_unique<Saved>(Saved{std::string(bytes), std::move(entities)}); }

void Score::back() {
    const auto kept = std::move(restoring_);
    Reader io{kept->bytes, kept->entities};
    io(next), io(ears);
    map(io, sounds, [&](auto& p) { io(p.first), one(io, p.second); });
    map(io, paused, [&](auto& p) { io.text(p.first), io(p.second); });
    map(io, effects_, [&](auto& p) { io.text(p.first), io.list(p.second, [&](auto& e) { one(io, e); }); });
    io.list(ended_, [&](Entity& e) { io.entity(e); });
    speakers_.load(io.bytes, [&](std::uint64_t e) { return io.named(e); });
    own_.clear();
    for (auto s = sounds.begin(); s != sounds.end();) {
        auto& v = s->second;
        const auto made = put.find(v.key);
        if (made != put.end() && made->second->live) s = sounds.erase(s);  // What was written once does not come again.
        else {
            if (v.speaker) own_[v.speaker] = v.id;
            ++s;
        }
    }
    message_ = {}, message_.silence = true, message_.buses = effects_, message_.rooms = std::array<RoomSound, kRooms>{};
    inside_ = {};
}
}
