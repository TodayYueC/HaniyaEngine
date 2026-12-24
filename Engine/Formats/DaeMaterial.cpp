// Effects of COLLADA: the common profile with Lambert, Phong, Blinn and constant shading, and the bump maps and double
// sides that exporters write beside it.
#include "Dae.hpp"
#include <algorithm>
#include <cmath>

namespace haniya::formats::dae {
namespace {
// <newparam sid="..."> of the effect or its profile, which a texture goes through on its way to an image.
Node parameter(Node effect, std::string_view sid) {
    for (const auto holder : {effect, effect.child("profile_COMMON"), effect.child("profile_COMMON").child("technique")})
        for (const auto p : holder.children("newparam"))
            if (p.attribute("sid").value() == sid) return p;
    return {};
}
}

Looks::Looks(const File& file, const Source& source, const Settings& settings, std::vector<Loss>& losses, ModelAsset& model)
    : worn(model, losses), file_(file), source_(source), losses_(losses), maps_(source, settings, losses, model) {}

void Looks::picture(Node effect, Node texture, Property& out, const std::string& where) {
    // texture -> sampler2D -> surface -> image, or fewer steps: some exporters name the image at once.
    std::string_view name = texture.attribute("texture").value();
    const auto sampler = parameter(effect, name).child("sampler2D");
    if (sampler) {
        if (const auto direct = sampler.child("instance_image")) name = direct.attribute("url").value();
        else {
            name = sampler.child("source").text().get();
            if (const auto surface = parameter(effect, name).child("surface")) name = surface.child("init_from").text().get();
        }
    }
    const auto image = file_.find(name, texture);
    Map map;
    map.file = imageFile(image);
    map.where = where;
    map.places = placesOf(source_.path, map.file);
    const auto wrap = [&](const char* element) {
        const std::string_view mode = sampler.child(element).text().get();
        return mode == "CLAMP" || mode == "BORDER" || mode == "NONE" ? render::Wrap::Clamp : mode == "MIRROR" ? render::Wrap::Mirror : render::Wrap::Repeat;
    };
    map.wrap = wrap("wrap_s"), map.wrapV = wrap("wrap_t");
    // Maya and 3ds Max write how a picture repeats beside it.
    for (const auto technique : texture.child("extra").children("technique")) {
        const auto value = [&](const char* element, double otherwise) { return technique.child(element) ? technique.child(element).text().as_double(otherwise) : otherwise; };
        bool straight = true;
        const double u = value("repeatU", 1), v = value("repeatV", 1);
        if (u != 0 && v != 0) map.uv = uvFrom(u, 0, 0, v, value("offsetU", 0), value("offsetV", 0), straight);
        if (technique.child("mirrorU").text().as_int()) map.wrap = render::Wrap::Mirror;
        if (technique.child("mirrorV").text().as_int()) map.wrapV = render::Wrap::Mirror;
    }
    out.set = texture.attribute("texcoord").value();
    if (maps_.has(map)) out.map = std::move(map);
}

Looks::Property Looks::property(Node effect, Node parent, const char* name, const std::string& where) {
    Property out;
    const auto element = parent.child(name);
    if (!element) return out;
    const auto place = where + "/" + name;
    if (const auto color = element.child("color")) {
        const auto v = file_.numbers(color);
        if (v.size() < 3) fail(ErrorCode::Corrupt, file_.at(color), "a color needs 3 or 4 numbers");
        const auto channel = [&](std::size_t i) { return toLinear(std::max(0.f, v[i])); };
        out.color = render::Color{channel(0), channel(1), channel(2), v.size() > 3 ? v[3] : 1};
    } else if (const auto number = element.child("float")) out.number = file_.numbers(number, 1)[0];
    if (const auto texture = element.child("texture")) picture(effect, texture, out, place);
    return out;
}

const Materials::Draft* Looks::of(Node material, const std::map<std::string, std::string>& sets) {
    std::string key = material.attribute("id").value();
    for (const auto& [name, set] : sets) key += "|" + name + "=" + set;
    auto& draft = drafts_[key];
    if (draft) return draft.get();
    draft = std::make_unique<Materials::Draft>();
    draft->index = material ? made_++ : SIZE_MAX;
    if (!material) return draft.get();
    draft->asset.name = nameOf(material);
    const auto instance = file_.need(material, "instance_effect");
    surface(file_.find(instance.attribute("url").value(), instance), *draft, "material/" + draft->asset.name);
    for (auto& [role, name] : draft->sets)
        if (const auto it = sets.find(name); it != sets.end()) name = it->second;
    return draft.get();
}

void Looks::surface(Node effect, Materials::Draft& draft, const std::string& where) {
    const auto profile = effect.child("profile_COMMON");
    if (!profile) {
        losses_.push_back({where, "has no profile that every program reads; it becomes plain white"});
        return;
    }
    const auto technique = file_.need(profile, "technique");
    Node shading;
    for (const char* kind : {"phong", "blinn", "lambert", "constant"})
        if (!shading) shading = technique.child(kind);
    if (!shading) return;
    const std::string_view kind = shading.name();
    auto& out = draft.asset;
    auto& d = out.data;
    const auto bind = [&](const Property& from, const char* role, Usage usage, const char* channels) {
        if (!from.map) return;
        maps_.bind(out, role, *from.map, usage, channels);
        draft.sets[role] = from.set;
    };

    const auto diffuse = property(effect, shading, kind == "constant" ? "emission" : "diffuse", where);
    d.unlit = kind == "constant";
    d.baseColor = diffuse.map ? render::Color{} : diffuse.color.value_or(render::Color{});
    d.baseColor.a = 1;
    // How much shows of what is behind: a colour or picture times a number, and which of its channels says so.
    const auto transparent = property(effect, shading, "transparent", where);
    const float amount = property(effect, shading, "transparency", where).number.value_or(1);
    const std::string_view opaque = shading.child("transparent").attribute("opaque").as_string("A_ONE");
    const bool zero = opaque.ends_with("ZERO"), rgb = opaque.starts_with("RGB");
    if (transparent.color) {
        const auto& c = *transparent.color;
        const float value = (rgb ? c.r * .212671f + c.g * .71516f + c.b * .072169f : c.a) * amount;
        d.baseColor.a = std::clamp(zero ? 1 - value : value, 0.f, 1.f);
    } else if (!transparent.map && shading.child("transparency") && amount < 1) {
        d.baseColor.a = std::clamp(amount, 0.f, 1.f);  // Without the colour the number alone is meant as opacity.
    }
    if (d.baseColor.a <= 0) {  // Several exporters write this for things that are solid.
        losses_.push_back({where, "says that nothing of it can be seen; it is shown solid"});
        d.baseColor.a = 1;
    }
    if (d.baseColor.a < 1) d.alpha = render::AlphaMode::Blend;
    maps_.base(out, diffuse.map ? &*diffuse.map : nullptr, transparent.map ? &*transparent.map : nullptr, zero ? Mask::Transparency : Mask::Opacity);
    draft.sets["baseColor"] = diffuse.map ? diffuse.set : transparent.set;
    if (kind == "constant") return;

    const auto emission = property(effect, shading, "emission", where);
    if (emission.map) d.emissive = {1, 1, 1};
    else if (emission.color) d.emissive = {emission.color->r, emission.color->g, emission.color->b};
    bind(emission, "emissive", Usage::Color, "rgb");
    if (kind != "lambert") {
        // Blinn says how rough it is from 0 to 1, Phong with an exponent.
        const float shine = std::max(0.f, property(effect, shading, "shininess", where).number.value_or(20));
        d.roughness = std::clamp(kind == "blinn" && shine <= 1 ? shine : std::sqrt(2 / (shine + 2)), 0.f, 1.f);
        const auto specular = property(effect, shading, "specular", where);
        if (specular.color) {
            const base::Vec3 tint{specular.color->r, specular.color->g, specular.color->b};
            const float most = std::max({tint.x, tint.y, tint.z});
            const auto stored = file_.numbers(shading.child("specular").child("color"));
            d.specular = std::clamp(2 * std::max({stored[0], stored[1], stored[2]}), 0.f, 1.f);  // One half is an ordinary surface.
            if (most > 0) d.specularColor = tint * (1 / most);
        }
        bind(specular, "specularColor", Usage::Color, "rgb");
    }
    if (const auto ior = property(effect, shading, "index_of_refraction", where).number; ior && *ior > 1) d.ior = *ior;

    const auto extras = [&](auto&& each) {
        for (const auto holder : {effect, profile, technique})
            for (const auto extra : holder.children("extra"))
                for (const auto t : extra.children("technique")) each(t);
    };
    extras([&](Node t) {
        if (t.child("double_sided").text().as_int()) d.doubleSided = true;
        if (const auto relief = t.child("bump"); relief && relief.child("texture") && !draft.sets.contains("normal")) {
            const auto bump = property(effect, t, "bump", where);
            if (!bump.map) return;
            maps_.bump(out, *bump.map, 1);
            draft.sets["normal"] = bump.set;
        }
    });
    if (property(effect, shading, "reflective", where).map) losses_.push_back({where, "its reflection map is not used; surroundings are reflected instead"});
}
}
