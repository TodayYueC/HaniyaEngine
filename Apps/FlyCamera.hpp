#pragma once
// The preview's own camera: flies wherever it looks and leaves the game's camera alone.
#include "V2Pipeline.hpp"
#include <haniya/platform/Window.hpp>
#include <haniya/render/Frame.hpp>
#include <algorithm>
#include <cmath>
#include <set>

namespace haniya {
struct FlyCamera {
    bool on = false;
    base::Vec3 position;
    float yaw = 0, pitch = 0;  // Radians; both 0 look along -Z.
    float speed = 5;           // Metres per second.

    void start(const base::Affine& from) {
        const auto forward = from.axis[2];
        const float length = std::sqrt(base::dot(forward, forward));
        position = from.origin;
        yaw = std::atan2(forward.x, forward.z);
        pitch = -std::asin(std::clamp(forward.y / length, -1.f, 1.f));
        begin();
    }
    void begin() {
        on = true;
        held_.clear();
    }

    // True for events that steer it.
    bool take(const platform::Event& event) {
        if (const auto* key = std::get_if<platform::KeyEvent>(&event)) {
            if (key->down) held_.insert(key->scancode);
            else held_.erase(key->scancode);
            return true;
        }
        if (const auto* move = std::get_if<platform::MouseMoveEvent>(&event)) {
            yaw -= move->dx * .0025f;
            pitch = std::clamp(pitch - move->dy * .0025f, -1.55f, 1.55f);
            return true;
        }
        if (const auto* wheel = std::get_if<platform::WheelEvent>(&event)) {
            speed = std::clamp(speed * std::pow(1.2f, wheel->y), .01f, 10000.f);
            return true;
        }
        if (std::holds_alternative<platform::FocusEvent>(event)) held_.clear();
        return std::holds_alternative<platform::MouseButtonEvent>(event) || std::holds_alternative<platform::TextEvent>(event);
    }

    void update(float seconds) {
        const auto axis = [&](char more, char less) { return float(held(more)) - float(held(less)); };
        const auto world = matrix();
        const auto move = world.axis[0] * axis('D', 'A') - world.axis[2] * axis('W', 'S') + base::Vec3{0, axis('E', 'Q'), 0};
        const bool fast = held_.contains(std::uint16_t(platform::Key::LeftShift));
        position = position + move * (speed * (fast ? 4.f : 1.f) * seconds);
    }

    base::Affine matrix() const {
        const float cy = std::cos(yaw / 2), sy = std::sin(yaw / 2), cp = std::cos(pitch / 2), sp = std::sin(pitch / 2);
        world::Transform t;
        t.position = position;
        t.rotation = {cy * sp, sy * cp, -sy * sp, cy * cp};
        return v2pipeline::transformToAffine(t);
    }

private:
    bool held(char letter) const { return held_.contains(std::uint16_t(std::uint16_t(platform::Key::A) + letter - 'A')); }
    std::set<std::uint16_t> held_;
};
}  // namespace haniya
