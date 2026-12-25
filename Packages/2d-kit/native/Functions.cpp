// The entries of the library, and what scripts ask about sprites and clips.
#include "Lights.hpp"
#include "Maps.hpp"
#include <algorithm>
#include <array>

namespace kit {
using haniya::ext::makeBuffer;
using haniya::ext::makeString;
namespace {
void atlas(Kit& k, const Args& a, HaniyaValue&) { k.atlas(a.text(0)); }
void clip(Kit& k, const Args& a, HaniyaValue&) { k.clip(a.text(0), a.text(1)); }
void quad(Kit& k, const Args& a, HaniyaValue&) { k.quad = a.entity(0); }
void material(Kit& k, const Args& a, HaniyaValue&) { k.material(std::uint32_t(a.whole(0)), a.text(1), a.entity(2)); }
void forgetMaterials(Kit& k, const Args&, HaniyaValue&) { k.materials.clear(), k.sprites.forget(); }

// For each atlas: version, frames, width, height, pages, changes; first how far the largest reaches.
void atlases(Kit& k, const Args&, HaniyaValue& out) {
    auto& n = k.answers.counts;
    n.assign(1, k.reach);
    for (const auto& a : k.atlases) n.insert(n.end(), {double(a->version), double(a->frames.size()), double(a->pageWidth), double(a->pageHeight), double(a->pages), double(a->changes)});
    out = makeBuffer(std::span<const double>(n));
}
void frames(Kit& k, const Args& a, HaniyaValue& out) {
    const auto& f = k.atlases.at(std::size_t(a.whole(0)))->frames;
    out = makeBuffer(std::span<const float>(reinterpret_cast<const float*>(f.data()), f.size() * sizeof(Frame) / sizeof(float)));
}
void names(Kit& k, const Args&, HaniyaValue& out) {
    Json all = Json::array();
    for (const auto& x : k.atlases) all.push_back({{"key", x->key}, {"names", x->names}});
    out = makeString(k.answers.text = all.dump());
}
void clips(Kit& k, const Args&, HaniyaValue& out) {
    Json all = Json::object();
    for (const auto& [name, c] : k.clips) all[name] = {{"images", c.images}, {"ends", c.ends}, {"loop", c.loops}};
    out = makeString(k.answers.text = all.dump());
}
// Sprites that have no MeshInstance: atlas, layers and the numbers of it; who they are and their looks are asked next.
void bare(Kit& k, const Args&, HaniyaValue& out) {
    auto& n = k.answers.counts;
    n.clear();
    for (const auto& b : k.bare) n.insert(n.end(), {double(b.atlas), double(b.layers), b.params[0], b.params[1], b.params[2], b.params[3], b.color[0], b.color[1], b.color[2], b.color[3]});
    out = makeBuffer(std::span<const double>(n));
}
void bareWho(Kit& k, const Args&, HaniyaValue& out) {
    k.answers.entities.clear();
    for (const auto& b : k.bare) k.answers.entities.push_back(b.entity);
    out = makeBuffer(std::span<const std::uint64_t>(k.answers.entities));
}
void bareLooks(Kit& k, const Args&, HaniyaValue& out) {
    k.answers.text.clear();
    for (const auto& b : k.bare) k.answers.text += b.look + "\n";
    out = makeString(k.answers.text);
}
void followed(Kit& k, const Args&, HaniyaValue& out) {
    Json all = Json::array();
    for (const auto& [entity, clip] : k.followed) all.push_back({std::to_string(entity), clip});
    out = makeString(k.answers.text = k.followed.empty() ? "" : all.dump());
}
// What the picture of this name is like; empty when there is none.
void picture(Kit& k, const Args& a, HaniyaValue& out) {
    auto& n = k.answers.numbers;
    n.clear();
    if (const auto* s = k.findSpot(a.text(0))) {
        const auto& f = k.atlases[s->atlas]->frames[s->frame];
        n = {float(s->atlas), float(s->frame), f.width * f.unit, f.height * f.unit, f.pivotX * f.unit, f.pivotY * f.unit, f.unit};
    }
    out = makeBuffer(std::span<const float>(n));
}
void sprite(Kit& k, const Args& a, HaniyaValue& out) {
    const auto entity = a.entity(0);
    const auto row = k.sprites.row(entity);
    k.answers.text.clear();
    if (row >= 0) {
        std::string name;
        float time = 0;
        const auto at = k.frame(entity, name, time);
        Json j{{"image", at == ~0u ? std::string(k.sprites.text(SpriteColumn::Image, std::size_t(row))) : k.clips.find(name)->second.images[at]}};
        if (at != ~0u) j["clip"] = name, j["number"] = at, j["time"] = time;
        k.answers.text = j.dump();
    }
    out = makeString(k.answers.text);
}
void milliseconds(Kit& k, const Args&, HaniyaValue& out) {
    k.answers.numbers = {float(k.milliseconds), float(k.lights->milliseconds), float(k.sprites.size()), float(k.animations.size()), float(k.lights->lights.size() / 16), float(k.lights->lines.size() / 8)};
    out = makeBuffer(std::span<const float>(k.answers.numbers));
}
void forget(Kit& k, const Args&, HaniyaValue&) { k.forget(), k.lights->forget(); }

void lightShape(Kit& k, const Args& a, HaniyaValue&) { k.lights->shape(a.text(0), a.span<float>(1)); }
void lightsSeen(Kit& k, const Args& a, HaniyaValue&) { std::copy_n(a.span<float>(0).begin(), 4, k.lights->seen); }
void litLayers(Kit& k, const Args& a, HaniyaValue&) { k.lit = a.whole(0); }
void lightTable(Kit& k, const Args&, HaniyaValue& out) { out = makeBuffer(std::span<const float>(k.lights->lights)); }
void lightLines(Kit& k, const Args&, HaniyaValue& out) { out = makeBuffer(std::span<const float>(k.lights->lines)); }

constexpr Entry kFunctions[]{
    {"kit2d_atlas", "(key: string) => void", run<atlas>},
    {"kit2d_clip", "(name: string, what: string) => void", run<clip>},
    {"kit2d_quad", "(mesh: bigint) => void", run<quad>},
    {"kit2d_material", "(atlas: number, look: string, material: bigint) => void", run<material>},
    {"kit2d_forgetMaterials", "() => void", run<forgetMaterials>},
    {"kit2d_atlases", "() => Float64Array", run<atlases>},
    {"kit2d_frames", "(atlas: number) => Float32Array", run<frames>},
    {"kit2d_names", "() => string", run<names>},
    {"kit2d_clips", "() => string", run<clips>},
    {"kit2d_bare", "() => Float64Array", run<bare>},
    {"kit2d_bareWho", "() => BigUint64Array", run<bareWho>},
    {"kit2d_bareLooks", "() => string", run<bareLooks>},
    {"kit2d_followed", "() => string", run<followed>},
    {"kit2d_picture", "(name: string) => Float32Array", run<picture>},
    {"kit2d_sprite", "(entity: bigint) => string", run<sprite>},
    {"kit2d_measured", "() => Float32Array", run<milliseconds>},
    {"kit2d_forget", "() => void", run<forget>},
    {"kit2d_lightShape", "(name: string, points: Float32Array) => void", run<lightShape>},
    {"kit2d_lightsSeen", "(area: Float32Array) => void", run<lightsSeen>},
    {"kit2d_litLayers", "(layers: number) => void", run<litLayers>},
    {"kit2d_lights", "() => Float32Array", run<lightTable>},
    {"kit2d_lightLines", "() => Float32Array", run<lightLines>},
};

template<void (*fn)(Kit&, const HaniyaSystemCtx*)> std::int32_t system(void* user, const HaniyaSystemCtx* ctx, HaniyaExtError* err) {
    return safely(err, [&] { fn(*static_cast<Kit*>(user), ctx); });
}
void load(Kit& k, const HaniyaSystemCtx* ctx) { k.load(ctx); }
void animate(Kit& k, const HaniyaSystemCtx* ctx) { k.animate(ctx); }
void light(Kit& k, const HaniyaSystemCtx* ctx) { k.lights->gather(ctx); }

std::int32_t start(const HaniyaHostApi* api, HaniyaExtensionDesc* desc, HaniyaExtError* err) {
    auto own = std::make_unique<Kit>(api);
    if (!own->host.valid()) return haniya::ext::fail(err, HANIYA_EXT_UNSUPPORTED, "2d-kit was built for another version of HaniyaEngine");
    auto& host = own->host;
    if (const auto code = registerAtlas(host, err)) return code;
    if (const auto code = registerAll(*own, kFunctions, err)) return code;
    if (const auto code = registerMapFunctions(*own, err)) return code;
    constexpr HaniyaEventField cue[]{{"entity", HANIYA_FIELD_ENTITY}, {"clip", HANIYA_FIELD_STRING}, {"cue", HANIYA_FIELD_STRING}};
    constexpr HaniyaEventField ended[]{{"entity", HANIYA_FIELD_ENTITY}, {"clip", HANIYA_FIELD_STRING}};
    if (const auto code = host.registerEvent("kit2d.Cue", cue, err)) return code;
    if (const auto code = host.registerEvent("kit2d.Ended", ended, err)) return code;
    constexpr const char* loads[]{"kit2d.TileMap"};
    constexpr const char* animates[]{"kit2d.Sprite", "kit2d.SpriteAnimation"};
    constexpr const char* writes[]{"kit2d.SpriteAnimation", "core.MeshInstance", "kit2d.Cue", "kit2d.Ended"};
    constexpr const char* lit[]{"kit2d.Light2D", "kit2d.Occluder2D", "kit2d.TileMap", "core.Transform"};
    constexpr const char* late[]{"kit2d.dress"};
    constexpr const char* others[]{"text-extended.show?", "physics.soft?", "animation.update?"};  // Packages that write the same components.
    if (const auto code = host.registerSystem("kit2d.load", HANIYA_PHASE_BEGIN, loads, {}, system<load>, own.get(), {}, {}, err)) return code;
    if (const auto code = host.registerSystem("kit2d.animate", HANIYA_PHASE_POST_GAME, animates, writes, system<animate>, own.get(), others, late, err)) return code;
    if (const auto code = host.registerSystem("kit2d.light", HANIYA_PHASE_POST_GAME, lit, {}, system<light>, own.get(), std::array{"kit2d.see"}, std::array{"kit2d.shine"}, err)) return code;
    desc->struct_size = sizeof(*desc);
    desc->name = "kit2d", desc->version = "1.0.0", desc->license = "MIT", desc->state = own.release();
    return HANIYA_EXT_OK;
}
}
}

extern "C" HANIYA_EXT_EXPORT std::int32_t haniya_extension_register(const HaniyaHostApi* host, HaniyaExtensionDesc* desc, HaniyaExtError* err) { return kit::start(host, desc, err); }
extern "C" HANIYA_EXT_EXPORT void haniya_extension_unregister(void* state) { delete static_cast<kit::Kit*>(state); }
