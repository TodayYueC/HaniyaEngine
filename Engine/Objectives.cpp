#include "Objectives.hpp"
#include "Rotation.hpp"
#include <algorithm>
#include <cmath>

namespace haniya {
namespace {
// First normalized time at which the player center enters the closed volume.
// A negative result denotes a miss, including for a stationary player outside.
double entry(const Entity& zone, Vec3 start, Vec3 end) {
    const int dims = zone.flat() ? 2 : 3;
    if (zone.kind == "disc" || zone.kind == "sphere") {
        const double radius = zone.size[0] * .5;
        double a = 0, b = 0, c = -radius * radius;
        for (int i = 0; i < dims; ++i) {
            const double d = double(end[i]) - start[i];
            const double p = double(start[i]) - zone.position[i];
            a += d * d;
            b += p * d;
            c += p * p;
        }
        if (c <= 0) return 0;
        const double discriminant = b*b - a*c;
        if (b >= 0 || discriminant < 0) return -1;
        const double t = c / (-b + std::sqrt(discriminant));
        return t <= 1 ? t : -1;
    }
    const auto axes = rotation(zone.rotation).axes;
    double first = 0, last = 1;
    for (int i = 0; i < dims; ++i) {
        double p = 0, d = 0;
        for (int a = 0; a < dims; ++a) {
            p += (double(start[a]) - zone.position[a])*axes[i][a];
            d += (double(end[a]) - start[a])*axes[i][a];
        }
        const double half = .5 * zone.size[i];
        if (d == 0) {
            if (std::abs(p) > half) return -1;
            continue;
        }
        const double t1 = (-half - p) / d, t2 = (half - p) / d;
        first = std::max(first, std::min(t1,t2));
        last = std::min(last, std::max(t1,t2));
        if (first > last) return -1;
    }
    return first;
}
}

Objectives::Objectives(const Scene& world) {
    for (std::size_t i = 0; i < world.entities.size(); ++i) {
        const auto trigger = world.entities[i].trigger;
        if (trigger == Trigger::None) continue;
        zones_.push_back({i});
        if (trigger == Trigger::Collect) ++required_;
    }
    hits_.reserve(zones_.size());
    if (active()) events_.reserve(required_ + 1);
}

void Objectives::update(Scene& world, std::size_t player, Vec3 start,
                        std::span<const Contact> contacts, std::uint64_t tick) {
    if (!active() || outcome_ != Outcome::Playing) return;
    auto segment = [&](Vec3 end) {
        hits_.clear();
        for (std::size_t i = 0; i < zones_.size(); ++i) {
            if (zones_[i].taken) continue;
            const auto time = entry(world.entities[zones_[i].entity], start, end);
            if (time >= 0) hits_.push_back({time,i});
        }
        std::sort(hits_.begin(), hits_.end(), [](Hit a, Hit b) {
            return a.time == b.time ? a.zone < b.zone : a.time < b.time;
        });
        for (auto hit : hits_) {
            auto& zone = zones_[hit.zone];
            auto& entity = world.entities[zone.entity];
            if (entity.trigger == Trigger::Finish && collected_ != required_) continue;
            events_.push_back({tick, zone.entity, entity.trigger});
            if (entity.trigger == Trigger::Collect) {
                ++collected_;
                zone.taken = true;
                entity.color = "#426078";
            } else {
                outcome_ = entity.trigger == Trigger::Finish ? Outcome::Won : Outcome::Lost;
                return;
            }
        }
        start = end;
    };
    // Sweeping the chord instead of these legs would cut through corners when sliding.
    for (const auto& contact : contacts) {
        if (contact.mover != player) continue;
        segment(contact.position);
        if (outcome_ != Outcome::Playing) return;
    }
    segment(world.entities.at(player).position);
}
}
