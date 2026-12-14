#pragma once
#include "Scene.hpp"

namespace haniya {
// Captures only animated entities. Fixed-tick playback has no per-frame allocation.
class SpriteAnimator {
    struct Track {
        std::size_t entity;
        Vec3 previous;
        std::uint64_t age = 0;
    };
    std::vector<Track> tracks_;
public:
    explicit SpriteAnimator(Scene& world) {
        for (std::size_t i = 0; i < world.entities.size(); ++i) {
            auto& e = world.entities[i];
            if (!e.animation) continue;
            const auto& sheet = *e.animation;
            auto valid = [&](Clip clip) {
                return clip.ticks && clip.count &&
                    std::uint64_t(clip.first) + clip.count <= std::uint64_t(sheet.columns) * sheet.rows;
            };
            if (e.texture.empty() || e.kind != "rect" || sheet.columns > 8192 || sheet.rows > 8192 ||
                !valid(sheet.idle) || (sheet.move && !valid(*sheet.move)))
                throw std::invalid_argument(e.id + ": invalid sprite animation");
            e.pose = {sheet.idle.first};
            tracks_.push_back({i,e.position});
        }
    }

    void step(Scene& world) {
        for (auto& track : tracks_) {
            auto& e = world.entities[track.entity];
            const auto& sheet = *e.animation;
            const bool horizontal = e.position[0] != track.previous[0];
            const bool moving = sheet.move && (horizontal || e.position[1] != track.previous[1]);
            if (horizontal && sheet.faceMotion) e.pose.flipped = e.position[0] < track.previous[0];
            track.age = moving != e.pose.moving ? 0 : track.age+1;
            e.pose.moving = moving;
            const auto& clip = moving ? *sheet.move : sheet.idle;
            e.pose.frame = clip.first + unsigned((track.age/clip.ticks) % clip.count);
            track.previous = e.position;
        }
    }
};

inline nlohmann::json spritePoses(const Scene& world) {
    auto result = nlohmann::json::array();
    for (const auto& e : world.entities) {
        if (e.animation)
            result.push_back({{"id",e.id}, {"clip",e.pose.moving ? "move" : "idle"},
                              {"frame",e.pose.frame}, {"flipped",e.pose.flipped}});
    }
    return result;
}
}
