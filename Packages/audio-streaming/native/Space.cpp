// From where a sound comes to the ears, how loud and how clear.
#include "Score.hpp"

namespace audio {
namespace {
float smooth(float t) { t = std::clamp(t, 0.f, 1.f); return t * t * (3 - 2 * t); }

float distance(const Manner& m, float d) {
    const float near = std::max(m.near, 0.01f);
    if (m.curve == Curve::None) return 1;
    if (m.curve == Curve::Linear) return m.far > near ? std::clamp((m.far - d) / (m.far - near), 0.f, 1.f) : float(d <= near);
    return near / std::max(d, near) * (1 - smooth((d - m.far * 0.7f) / (m.far * 0.3f)));  // As in nature, but it ends somewhere.
}
}

void Score::arrive(Sound& s) const {
    Aim a;
    const float gain = s.gain.now, muffled = std::clamp(s.muffled.now, 0.f, 1.f);
    float cut = 24000, pan = std::clamp(s.pan.now, -1.f, 1.f);
    s.away = 0, s.doppler = 1;
    a.send = 0;
    float level = gain;
    if (s.place != Place::Flat && ears.there) {
        V3 to = ears.turned.back(s.at - ears.at);  // x to the right, y up, -z ahead.
        if (ears.flat) to.z = 0;
        const float d = length(to);
        s.away = d;
        level *= distance(s.how, d);
        if (s.how.outside < 1 && s.how.inner < 2 * kPi && d > 1e-4f) {  // Louder where it points to, along its -z.
            const V3 ahead = s.turned.turn({0, 0, -1});
            const float angle = 2 * std::acos(std::clamp(dot(ahead, (ears.at - s.at) * (1 / std::max(length(ears.at - s.at), 1e-4f))), -1.f, 1.f));
            const float t = s.how.outer > s.how.inner ? (angle - s.how.inner) / (s.how.outer - s.how.inner) : float(angle > s.how.inner);
            level *= 1 + (s.how.outside - 1) * smooth(t);
        }
        if (s.how.doppler > 0 && d > 1e-3f && s.known) {
            const V3 line = (s.at - ears.at) * (1 / std::max(length(s.at - ears.at), 1e-3f));
            const float most = options.fast * 0.5f;
            const auto along = [&](V3 v) { return length(v) > options.fast ? 0.f : std::clamp(dot(v, line) * s.how.doppler, -most, most); };  // Nothing jumps that fast.
            s.doppler = (options.fast + along(ears.velocity)) / (options.fast + along(s.velocity));
        }
        const float air = s.how.air > 0 ? d * s.how.air / 80 : 0;
        cut = cut / (1 + air);
        const float point = std::clamp(1 - s.how.spread, 0.f, 1.f) * (s.how.near > 0 ? std::clamp(d / (s.how.near * 0.5f), 0.f, 1.f) : 1);  // Inside of it, it is everywhere.
        a.together = std::clamp(1 - s.how.spread, 0.f, 1.f);
        const float side = d > 1e-4f ? to.x / d : 0, behind = d > 1e-4f ? std::max(to.z / d, 0.f) : 0;
        if (ears.flat) pan = std::clamp(to.x / std::max(ears.height, 0.01f), -1.f, 1.f) * point;
        else if (options.headphones) {
            pan = side * 0.35f * point;
            for (std::size_t c = 0; c < 2; ++c) {
                const float x = std::clamp(c ? side : -side, -1.f, 1.f), angle = std::acos(x);  // Between the way to the sound and this ear.
                constexpr float around = 0.0875f / 343;
                a.later[c] = around * (1 + (angle < kPi / 2 ? -x : angle - kPi / 2)) * point;
                a.shade[c] = 1 + (0.05f + 0.95f * std::cos(angle * 1.2f)) * point;
            }
        } else pan = side * 0.92f * point;
        cut *= 1 - 0.35f * behind * point;
        a.send = std::max(s.how.reverb, 0.f) * gain * std::sqrt(distance(s.how, d));  // A room answers from everywhere, so it fades slower than what comes straight.
    } else if (s.place != Place::Flat) level = 0;
    if (muffled > 0) cut = std::min(cut, 20000.f) * std::pow(0.02f, muffled), level *= 1 - 0.4f * muffled, a.send *= 1 - 0.4f * muffled;
    const float angle = (pan + 1) * kPi / 4;
    a.left = level * std::cos(angle), a.right = level * std::sin(angle);
    a.cut = std::max(cut, 40.f);
    a.rate = s.rate.now * s.doppler;
    s.loud = std::max(level, a.send * 0.3f);
    s.aim = a;
}

void Score::rooms(const HaniyaSystemCtx* ctx) {
    rooms_.read(ctx);
    std::array<InRoom, kRooms> now{};
    std::vector<HaniyaPose> poses(rooms_.size());
    if (rooms_.size()) haniya::ext::call([&](HaniyaExtError* err) { return ctx->poses(ctx->ctx, rooms_.entities().data(), rooms_.size(), poses.data(), err); });
    for (std::size_t row = 0; ears.there && row < rooms_.size(); ++row) {
        const auto& p = poses[row];
        const V3 in = Quat{p.rotation[0], p.rotation[1], p.rotation[2], p.rotation[3]}.back(ears.at - V3{p.position[0], p.position[1], p.position[2]});
        const float* size = rooms_.at<float>(RoomColumn::Size, row);
        const float out = std::max({std::abs(in.x) - size[0] / 2, std::abs(in.y) - size[1] / 2, std::abs(in.z) - size[2] / 2});
        const float edge = std::max(rooms_.number(RoomColumn::Edge, row), 0.01f), level = rooms_.number(RoomColumn::Level, row) * smooth(1 - out / edge);
        if (level <= 0) continue;
        InRoom one{rooms_.entity(row), {rooms_.number(RoomColumn::Decay, row), rooms_.number(RoomColumn::Damping, row), rooms_.number(RoomColumn::Scale, row), rooms_.number(RoomColumn::Before, row)}, level};
        for (auto& other : now) if (one.level > other.level) std::swap(one, other);
    }
    // A room keeps its reverb while one walks to the next.
    std::array<InRoom, kRooms> slots{};
    for (auto& room : now) {
        if (!room.entity) continue;
        for (std::size_t i = 0; i < kRooms; ++i) if (inside_[i].entity == room.entity) slots[i] = room, room.entity = 0;
    }
    for (auto& room : now)
        if (room.entity)
            for (auto& slot : slots) if (!slot.entity) { slot = room; break; }
    std::array<RoomSound, kRooms> out;
    bool same = true;
    for (std::size_t i = 0; i < kRooms; ++i) {
        out[i] = {slots[i].settings, slots[i].level};
        same = same && slots[i].entity == inside_[i].entity && slots[i].level == inside_[i].level && slots[i].settings == inside_[i].settings;
    }
    if (!same) message_.rooms = out;
    inside_ = slots;
}
}
