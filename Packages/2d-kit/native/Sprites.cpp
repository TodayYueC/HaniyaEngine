// What sprites show: names become frames, clips go on, and the instances follow.
#include "Lights.hpp"
#include "Maps.hpp"
#include <algorithm>
#include <chrono>

namespace kit {
using namespace haniya::ext;
namespace {
constexpr auto F = HANIYA_DTYPE_F32;
constexpr auto B = HANIYA_DTYPE_U8;
// The second number of the instance, for the shader.
constexpr float kFlipX = 1, kFlipY = 2, kTiles = 4, kGlow = 8, kUnlit = 32768;
}

Kit::Kit(const HaniyaHostApi* api)
    : host(api), maps(std::make_unique<Maps>(*this)), lights(std::make_unique<Lights>(*this)),
      sprites("kit2d.Sprite", {textColumn("image"), textColumn("look"), {"flipX", B}, {"flipY", B}, {"size", F, 2}, textColumn("fill"), {"color", F, 4}, {"layers", HANIYA_DTYPE_I32}, {"glow", F}}),
      animations("kit2d.SpriteAnimation", {textColumn("clip"), {"time", F, 1, true}, {"speed", F}, {"playing", B, 1, true}, textColumn("then")}) {}
Kit::~Kit() = default;

void Kit::atlas(const std::string& key) {
    for (auto& a : atlases) if (a->key == key) return void(a->version = 0);
    atlases.push_back(std::make_unique<Atlas>());
    atlases.back()->key = key;
}

void Kit::clip(const std::string& name, const std::string& what) {
    const auto j = Json::parse(what);
    Clip c;
    c.name = name, c.loops = j.at("loop");
    j.at("images").get_to(c.images);
    float end = 0;
    for (const float seconds : j.at("seconds")) c.ends.push_back(end += seconds);
    if (c.images.empty() || c.ends.size() != c.images.size()) wrong("clip " + name + " needs at least one picture, and a time for each");
    if (j.contains("cues")) for (const auto& [at, cue] : j["cues"].items()) c.cues.emplace_back(std::uint32_t(std::stoul(at)), cue);
    std::ranges::sort(c.cues);
    if (!c.cues.empty() && c.cues.back().first >= c.images.size()) wrong("clip " + name + " has " + std::to_string(c.images.size()) + " pictures, and no number " + std::to_string(c.cues.back().first) + " for \"" + c.cues.back().second + "\"");
    clips[name] = std::move(c);
    renewed_ = true;
}

const Spot* Kit::findSpot(std::string_view image) const {
    const auto it = spots.find(image);
    return it == spots.end() ? nullptr : &it->second;
}
const Spot& Kit::spot(std::string_view image) const {
    if (const auto* found = findSpot(image)) return *found;
    // Names that begin alike help more than a list of hundreds.
    std::string near;
    int count = 0;
    for (const auto& a : atlases)
        for (const auto& name : a->names) {
            const auto stem = image.substr(0, image.find('/'));
            if (count < 6 && (name.find(stem) != name.npos || stem.find(std::string_view(name).substr(0, name.find('/'))) != stem.npos)) near += (count++ ? ", " : "") + name;
        }
    wrong("there is no picture \"" + std::string(image) + "\"" + (near.empty() ? "; sprites.atlas and tiles.set give their names, a grid as name/0, name/1 and so on" : "; there are " + near), HANIYA_EXT_MISSING);
}

void Kit::read(const HaniyaSystemCtx*, Atlas& a, std::uint32_t index) {
    for (auto it = spots.begin(); it != spots.end();) it->second.atlas == index ? it = spots.erase(it) : ++it;
    for (std::uint32_t i = 0; i < a.names.size(); ++i)
        if (const auto [it, fresh] = spots.try_emplace(a.names[i], Spot{index, i}); !fresh)
            wrong("two pictures have the name " + a.names[i] + ", in " + atlases[it->second.atlas]->key + " and in " + a.key, HANIYA_EXT_CONFLICT);
}

void Kit::load(const HaniyaSystemCtx* ctx) {
    for (std::uint32_t i = 0; i < atlases.size(); ++i) {
        auto& a = *atlases[i];
        HaniyaBufferView bytes{};
        std::uint64_t version = 0;
        const auto key = a.key + ".frames";
        call([&](HaniyaExtError* err) { return ctx->data(ctx->ctx, key.c_str(), &bytes, &version, err); });
        if (version == a.version) continue;
        const auto j = Json::parse(std::string_view(static_cast<const char*>(bytes.data), bytes.count));
        a.pageWidth = j.at("width"), a.pageHeight = j.at("height"), a.pages = j.at("pages");
        j.at("names").get_to(a.names);
        a.frames.clear(), a.reach = 0, a.changes = 0;
        for (const auto& f : j.at("frames")) {
            Frame o;
            for (std::size_t k = 0; k < sizeof(Frame) / sizeof(float); ++k) reinterpret_cast<float*>(&o)[k] = f[k];
            a.reach = std::max({a.reach, std::abs(o.x0) * o.unit, std::abs(o.x1) * o.unit, std::abs(o.y0) * o.unit, std::abs(o.y1) * o.unit});
            a.frames.push_back(o);
        }
        read(ctx, a, i);
        for (const auto& c : j.at("clips")) clip(c.at("name"), c.dump());
        a.version = version, renewed_ = true;
    }
    if (renewed_) {
        for (auto& [name, c] : clips) {
            c.spots.clear();
            for (const auto& image : c.images) {
                const auto* at = findSpot(image);
                if (!at) wrong("clip " + name + ": there is no picture \"" + image + "\"", HANIYA_EXT_MISSING);
                c.spots.push_back(*at);
            }
        }
        reach = 0;
        for (const auto& a : atlases) reach = std::max(reach, a->reach);
        sprites.forget(), shown_.clear();
        renewed_ = false;
    }
    maps->load(ctx);
}

void Kit::forget() {
    sprites.forget(), animations.forget(), shown_.clear();
    structure_ = ~0ull;
}

std::uint32_t Kit::frame(Entity entity, std::string& clip, float& time) const {
    const auto row = animations.row(entity);
    if (row < 0) return ~0u;
    clip = animations.text(AnimationColumn::Clip, std::size_t(row)), time = animations.number(AnimationColumn::Time, std::size_t(row));
    const auto it = clips.find(clip);
    if (it == clips.end()) return ~0u;
    const auto& ends = it->second.ends;
    return std::uint32_t(std::min<std::ptrdiff_t>(std::ranges::upper_bound(ends, time) - ends.begin(), std::ptrdiff_t(ends.size()) - 1));
}

void Kit::animate(const HaniyaSystemCtx* ctx) {
    const auto start = std::chrono::steady_clock::now();
    advance(ctx);
    milliseconds = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}

void Kit::advance(const HaniyaSystemCtx* ctx) {
    using namespace AnimationColumn;
    animations.read(ctx);
    sprites.read(ctx);
    followed.clear();
    for (const auto entity : sprites.gone()) shown_.take(entity);

    // Which frame an animation is at now, by the row of its sprite.
    std::vector<const Spot*> moving(sprites.size(), nullptr);
    std::string_view lastName;  // Rows with the same clip often lie side by side.
    const kit::Clip* last = nullptr;
    for (std::size_t row = 0; row < animations.size(); ++row) {
        const auto name = animations.text(AnimationColumn::Clip, row);
        if (name.empty()) continue;
        const auto entity = animations.entity(row);
        const auto find = [&](std::string_view of) -> const kit::Clip& {
            const auto it = clips.find(of);
            if (it != clips.end()) return it->second;
            std::string names;
            for (const auto& [known, c] : clips) names += (names.empty() ? "" : ", ") + known;
            wrong(nameOf(ctx, entity) + ": there is no clip \"" + std::string(of) + "\"" + (names.empty() ? "; sprites.clip makes them" : "; there are " + names), HANIYA_EXT_MISSING);
        };
        if (!last || name != lastName) last = &find(name), lastName = name;
        const auto* c = last;
        float time = animations.number(Time, row), before = time;
        const bool other = animations.state(row) == Row::Changed && animations.changed(row, AnimationColumn::Clip) && !animations.changed(row, Time);
        if (other) time = 0;
        const auto length = c->ends.back();
        const auto cue = [&](float from, float to) {  // Cues lie where their pictures begin.
            for (const auto& [at, what] : c->cues) {
                const float when = at ? c->ends[at - 1] : 0;
                if (when >= from && when < to)
                    call([&](HaniyaExtError* err) { return emit(ctx, "kit2d.Cue", {{"entity", makeU64(entity)}, {"clip", makeString(c->name)}, {"cue", makeString(what)}}, err); });
            }
        };
        if (animations.flag(Playing, row)) {
            const float step = animations.number(Speed, row) * float(ctx->dt);
            if (other) {
                // Another clip begins with this step.
            } else if (step >= 0) {
                time = before + step;
                if (time < length) cue(before, time);
                else {
                    cue(before, length);
                    if (c->loops) {
                        time = std::fmod(time, length);
                        cue(0, time);
                    } else {
                        const std::string next(animations.text(Then, row));
                        call([&](HaniyaExtError* err) { return emit(ctx, "kit2d.Ended", {{"entity", makeU64(entity)}, {"clip", makeString(c->name)}}, err); });
                        time = length;
                        if (next.empty()) animations.set(Playing, row, false);
                        else followed.emplace_back(entity, next);
                    }
                }
            } else {
                time = before + step;
                if (time < 0) {
                    if (c->loops) time = length + std::fmod(time, length);
                    else {
                        time = 0, animations.set(Playing, row, false);
                        call([&](HaniyaExtError* err) { return emit(ctx, "kit2d.Ended", {{"entity", makeU64(entity)}, {"clip", makeString(c->name)}}, err); });
                    }
                }
            }
        }
        if (time != animations.number(Time, row)) animations.set(Time, row, time);
        const auto at = std::size_t(std::ranges::upper_bound(c->ends, time) - c->ends.begin());
        if (const auto sprite = sprites.row(entity); sprite >= 0) moving[std::size_t(sprite)] = &c->spots[std::min(at, c->spots.size() - 1)];
    }

    // Rows whose instance has to change. Which sprites have one is asked again only when something came or went.
    using namespace SpriteColumn;
    std::vector<std::uint32_t> rows;
    const bool asks = ctx->structure != structure_, relit = std::exchange(litBefore_, lit) != lit;
    for (std::size_t row = 0; row < sprites.size(); ++row) {
        const auto entity = sprites.entity(row);
        auto* s = shown_.find(entity);
        const bool changed = !s || relit || sprites.state(row) != Row::Same;
        if (!s) s = &shown_.add(entity);
        if (changed || moving[row]) {
            const auto image = sprites.text(Image, row);
            Spot now{~0u, 0};
            if (moving[row]) now = *moving[row];
            else if (!image.empty()) {
                if (const auto* found = findSpot(image)) now = *found;
                else try {
                    (void)spot(image);
                } catch (const Failure& f) { wrong(nameOf(ctx, entity) + ": " + f.message, f.code); }
            }
            const bool differs = now.atlas != s->spot.atlas || now.frame != s->spot.frame;
            s->spot = now;
            if (changed || differs) rows.push_back(std::uint32_t(row));
        }
        if (asks && !s->dressed && (rows.empty() || rows.back() != row)) rows.push_back(std::uint32_t(row));
    }
    structure_ = ctx->structure;
    bare.clear();
    if (rows.empty()) return;

    const auto numbers = [&](std::size_t row, const Shown& s, float params[4], float color[4]) {
        const V2 size = *reinterpret_cast<const V2*>(sprites.at<float>(Size, row));
        const auto fill = sprites.text(Fill, row);
        if (!fill.empty() && fill != "stretch" && fill != "tile") wrong(nameOf(ctx, sprites.entity(row)) + ": Sprite.fill is \"stretch\" or \"tile\", not \"" + std::string(fill) + "\"");
        params[0] = float(s.spot.frame), params[2] = size.x, params[3] = size.y;
        params[1] = (sprites.flag(FlipX, row) ? kFlipX : 0) + (sprites.flag(FlipY, row) ? kFlipY : 0) + (fill == "tile" ? kTiles : 0) + kGlow * std::round(std::clamp(sprites.number(Glow, row), 0.f, 255.f) * 16) + (*sprites.at<std::int32_t>(Layers, row) & lit ? 0 : kUnlit);
        std::copy_n(sprites.at<float>(Color, row), 4, color);
        reach = std::max({reach, std::abs(size.x), std::abs(size.y)});
    };
    std::uint32_t atlas = ~0u;
    std::string_view look;
    std::uint64_t paint = 0;
    const auto dress = [&](std::size_t row, const Shown& s) -> std::uint64_t {
        if (s.spot.atlas == ~0u) return 0;
        if (const auto name = sprites.text(Look, row); s.spot.atlas != atlas || name != look) {
            const auto it = materials.find(std::to_string(s.spot.atlas) + "/" + std::string(name));
            atlas = s.spot.atlas, look = name, paint = it == materials.end() ? 0 : it->second;
        }
        return paint;
    };
    std::vector<std::uint64_t> who;
    for (const auto row : rows) who.push_back(sprites.entity(row));
    std::vector<HaniyaInstance> all(rows.size());
    call([&](HaniyaExtError* err) { return ctx->instances(ctx->ctx, who.data(), who.size(), all.data(), err); });
    std::size_t count = 0;
    for (std::size_t i = 0; i < rows.size(); ++i) {
        auto& s = *shown_.find(who[i]);
        auto m = all[i];
        const auto material = dress(rows[i], s);
        s.dressed = !m.missing && (material || s.spot.atlas == ~0u);
        if (!s.dressed) {
            if (s.spot.atlas == ~0u) continue;
            Bare b{s.entity, s.spot.atlas, std::string(sprites.text(Look, rows[i])), {}, {}, std::uint32_t(*sprites.at<std::int32_t>(Layers, rows[i]))};
            numbers(rows[i], s, b.params, b.color);
            bare.push_back(std::move(b));
            continue;
        }
        numbers(rows[i], s, m.params, m.tint);
        if (material) m.material = material, m.mesh = quad;
        else m.params[1] = -1;  // Nothing to be seen.
        m.layers = std::uint32_t(*sprites.at<std::int32_t>(Layers, rows[i]));
        who[count] = who[i], all[count++] = m;
    }
    call([&](HaniyaExtError* err) { return ctx->set_instances(ctx->ctx, who.data(), count, all.data(), err); });
}
}
