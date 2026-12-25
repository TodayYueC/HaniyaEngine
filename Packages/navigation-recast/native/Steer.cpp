// How a walker goes along its way: corners, the others, walls and links.
#include "Navigation.hpp"

namespace nav {
namespace {
V3 level(V3 v) noexcept { return {v.x, 0, v.z}; }
V3 unit(V3 v) noexcept {
    const float n = length(v);
    return n > 1e-6f ? v * (1 / n) : V3{};
}
}

void Crowd::neighbours() {
    // Squares as wide as anybody looks.
    float wide = 0.5f;
    for (const auto* w : list_) wide = std::max(wide, w->radius * kSight);
    grid_.clear();
    const auto at = [&](float v) { return int(std::floor(v / wide)); };
    for (std::uint32_t i = 0; i < list_.size(); ++i) grid_[{at(list_[i]->at.x), at(list_[i]->at.z)}].push_back(i);
    all_.workers.all(list_.size(), 16, [&](std::size_t me, std::size_t) {
        auto& w = *list_[me];
        w.others.clear();
        if (w.doing == Doing::Crossing) return;
        struct Near { float distance; std::uint32_t who; };
        std::vector<Near> near;
        const float sight = w.radius * kSight;
        for (int z = at(w.at.z) - 1; z <= at(w.at.z) + 1; ++z)
            for (int x = at(w.at.x) - 1; x <= at(w.at.x) + 1; ++x) {
                const auto it = grid_.find({x, z});
                if (it == grid_.end()) continue;
                for (const auto other : it->second) {
                    const auto& o = *list_[other];
                    if (other == me || std::fabs(o.at.y - w.at.y) >= (w.height + o.height) / 2) continue;
                    if (const float d = flat(o.at - w.at); d < sight + o.radius) near.push_back({d, other});
                }
            }
        std::sort(near.begin(), near.end(), [](const Near& a, const Near& b) { return a.distance != b.distance ? a.distance < b.distance : a.who < b.who; });
        for (std::size_t i = 0; i < std::min<std::size_t>(near.size(), kNeighbours); ++i) w.others.push_back(near[i].who);
    });
}

void Crowd::steer(Walker& w, dtNavMeshQuery& query) {
    w.wanted = {};
    if (w.doing != Doing::Walking || !w.going || w.arrived) return;
    w.corners = w.way.findCorners(w.corner, w.flags, w.polygons, 4, &query, w.filter);
    if (!w.corners) return;
    w.way.optimizePathVisibility(&w.corner[3 * std::min(1, w.corners - 1)], w.radius * 30, &query, w.filter);
    if (++w.steps % 32 == 0) w.way.optimizePathTopology(&query, w.filter);

    const int last = w.corners - 1;
    const V3 end = vec(&w.corner[last * 3]);
    const float left = flat(end - w.at);
    if (w.flags[last] & DT_STRAIGHTPATH_OFFMESH_CONNECTION && left < std::max(w.radius, w.mesh->settings.radius) + w.speed * 0.05f) {
        dtPolyRef both[2];
        V3 from, to;
        if (w.way.moveOverOffmeshConnection(w.polygons[last], both, raw(from), raw(to), &query)) {
            const auto* link = w.mesh->net().getOffMeshConnectionByRef(both[1]);
            w.link = w.began = link ? link->userId : 0;
            w.start = w.at, w.from = from, w.to = to;
            w.crossed = 0, w.crossing = w.speed > 0 ? std::max(length(to - w.at) / w.speed, 1e-3f) : 1e-3f;
            w.doing = Doing::Crossing;
            return;
        }
    }
    // A little inside of the corner, towards the one after it.
    const V3 first = level(vec(&w.corner[0]) - w.at), second = level(vec(&w.corner[3 * std::min(1, last)]) - w.at);
    const V3 way = unit(first - unit(second) * (length(first) * 0.5f));
    const bool ends = w.flags[last] & DT_STRAIGHTPATH_END && !w.cut;
    // It stops where it wants to be: v² = 2as.
    const float slow = ends && w.acceleration > 0 ? std::min(w.speed, std::sqrt(2 * w.acceleration * 0.8f * std::max(left - w.near * 0.5f, 0.f)) + 0.05f) : w.speed;
    w.wanted = way * slow;
    if (w.apart <= 0) return;
    V3 away;
    int count = 0;
    for (const auto other : w.others) {
        const V3 d = level(w.at - list_[other]->at);
        const float far = length(d), sight = (w.radius + list_[other]->radius) * 2;
        if (far < 1e-4f || far > sight) continue;
        away = away + d * (w.apart * (1 - (far / sight) * (far / sight)) / far), ++count;
    }
    if (!count) return;
    w.wanted = w.wanted + away * (1 / float(count));
    if (const float n = length(w.wanted); n > slow && n > 0) w.wanted = w.wanted * (slow / n);
}

void Crowd::avoid(Walker& w, std::size_t thread, dtNavMeshQuery& query) {
    w.next = w.wanted;
    if (w.doing != Doing::Walking || !w.avoids || w.wanted == V3{} || (w.others.empty())) return;
    auto& around = *avoidance_[thread];
    around.reset();
    for (const auto other : w.others) {
        const auto& o = *list_[other];
        around.addCircle(raw(o.at), o.radius, raw(o.velocity), raw(o.wanted));
    }
    dtLocalBoundary walls;
    walls.update(w.way.getFirstPoly(), raw(w.at), w.radius * kSight, &query, w.filter);
    for (int i = 0; i < walls.getSegmentCount(); ++i) {
        const float* s = walls.getSegment(i);
        if (dtTriArea2D(raw(w.at), s, s + 3) >= 0) around.addSegment(s, s + 3);
    }
    constexpr dtObstacleAvoidanceParams how{0.4f, 2, 0.75f, 0.75f, 2.5f, 2.5f, 33, 7, 2, 3};
    around.sampleVelocityAdaptive(raw(w.at), w.radius, length(w.wanted), raw(w.velocity), raw(w.wanted), raw(w.next), &how);
    w.next.y = 0;
}

void Crowd::move(Walker& w, float seconds) {
    if (w.doing == Doing::Crossing) {
        w.crossed += seconds;
        const float t = std::min(w.crossed / w.crossing, 1.f);
        const V3 at = w.start + (w.to - w.start) * t;
        w.velocity = (w.to - w.start) * (1 / w.crossing);
        if (w.moves) w.at = at;
        return;
    }
    if (!w.moves) {
        // Somebody else moves it; this is what they shall do.
        if (w.doing == Doing::Lost) return void(w.velocity = {});
        const V3 change = w.next - level(w.velocity);
        const float n = length(change), most = w.acceleration > 0 ? w.acceleration * seconds : n;
        w.velocity = n > most ? level(w.velocity) + change * (most / n) : w.next;
        return;
    }
    const V3 change = w.next - level(w.velocity);
    const float n = length(change), most = w.acceleration > 0 ? w.acceleration * seconds : n;
    w.velocity = n > most ? level(w.velocity) + change * (most / n) : w.next;
    if (w.doing != Doing::Lost) w.at = w.at + w.velocity * seconds;
}

// Those that are in each other's place make room.
void Crowd::part(Walker& w) {
    w.push = {};
    if (w.doing == Doing::Crossing || w.doing == Doing::Lost || !w.moves) return;
    int count = 0;
    for (const auto other : w.others) {
        const auto& o = *list_[other];
        V3 d = level(w.at - o.at);
        const float far = length(d), deep = w.radius + o.radius - far;
        if (deep <= 0 || o.doing == Doing::Crossing) continue;
        // Exactly in one place: each to its own side.
        if (far < 1e-4f) d = w.number > o.number ? V3{1, 0, 0} : V3{-1, 0, 0}, w.push = w.push + d * 0.01f;
        // Who stands by the game's will does not give way: all of it is up to this one.
        else w.push = w.push + d * (deep * (o.moves ? 0.5f : 1.f) * 0.7f / far);
        ++count;
    }
    if (count) w.push = w.push * (1 / float(count));
}

void Crowd::land(Walker& w, float seconds, dtNavMeshQuery& query) {
    if (w.doing == Doing::Lost) return;
    if (w.doing == Doing::Crossing) {
        const bool there = w.moves ? w.crossed >= w.crossing : flat(w.to - w.at) < w.radius + w.speed * seconds && std::fabs(w.to.y - w.at.y) < w.height;
        // Who is moved by others may fall short; it is looked for on the ground again.
        const bool failed = !w.moves && w.crossed > w.crossing * 3 + 1;
        if (!there && !failed) return;
        w.doing = Doing::Walking, w.link = 0;
        if (w.moves) w.at = w.to, w.velocity = level(w.velocity);
        if (failed || !query.isValidPolyRef(w.way.getFirstPoly(), w.filter)) w.placed = false, w.asks = w.going;
        if (!w.going) w.doing = Doing::Idle;
        return;
    }
    if (w.moves) {
        const V3 before = w.at;
        w.way.movePosition(raw(w.at), &query, w.filter);
        w.at = vec(w.way.getPos());
        // Along a wall it is as slow as it really was.
        if (const V3 lost = level(w.at - before); seconds > 0 && length(lost) > 1e-4f) {
            const V3 dir = unit(lost);
            if (const float into = dot(w.velocity, dir); into < 0) w.velocity = w.velocity - dir * into;
        }
    }
    if (w.turns > 0 && length(level(w.velocity)) > 0.1f * std::max(w.speed, 0.1f)) {
        const V3 to = unit(level(w.velocity));
        const float now = dtMathAtan2f(w.turned.x, w.turned.z);
        float by = dtMathAtan2f(to.x, to.z) - now;
        if (by > 3.14159265f) by -= 6.28318531f;
        if (by < -3.14159265f) by += 6.28318531f;
        const float most = w.turns * seconds, angle = now + std::clamp(by, -most, most);
        w.turning = true, w.turned = {dtMathSinf(angle), 0, dtMathCosf(angle)};
    }
}

void Crowd::arrive(Walker& w, float seconds) {
    if (w.doing != Doing::Walking || !w.going || w.arrived || w.asks || w.cut) return void(w.held = 0);
    w.held = length(level(w.velocity)) < w.speed * 0.3f ? w.held + seconds : 0;
    const float left = flat(vec(w.way.getTarget()) - w.at);
    bool there = left <= std::max(w.near, 0.02f) && w.way.getPathCount() <= 4;
    // Where many go to one place, there is no room for all in it. Those who come up to one that is there, and no further, are there as well.
    if (!there && w.near > 0 && left < w.radius * 3 * std::sqrt(float(list_.size())))
        for (const auto other : w.others) {
            const auto& o = *list_[other];
            const float touch = w.radius + o.radius, apart = flat(o.at - w.at);
            if (o.arrived && o.moves && flat(o.goal - w.goal) < w.radius && (apart < touch * 1.1f || (w.held > 0.5f && apart < touch * 2))) there = true;
        }
    if (there) w.told = w.arrived = true, w.doing = Doing::Idle;
}
}
