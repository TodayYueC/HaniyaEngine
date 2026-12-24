#include <haniya/text/Labels.hpp>

#include <cmath>
#include <unordered_map>

namespace haniya::text {
namespace {
bool finite(float v) { return std::isfinite(v); }

// What a label's mesh depends on; colour, layers and picking go to the instance instead.
std::uint64_t shapeKey(const Label& l, const Library& library) {
    base::Hasher h;
    h.text(l.text).f32(l.size).u64(std::uint64_t(l.align)).f32(l.lineHeight).f32(l.maxWidth).u64(std::uint64_t(l.baseline)).u64(l.font).u64(library.fallbackVersion(l.font)).u64(library.atlas().width);
    return h.value();
}
}

Status install(World& world) {
    return world.registerComponent<Label>("core.Label");
}

Status validate(const Label& l) {
    if (!finite(l.size) || l.size <= 0)
        return Error{ErrorCode::OutOfRange, "core.Label.size", "must be above 0"};
    if (!finite(l.lineHeight) || l.lineHeight <= 0)
        return Error{ErrorCode::OutOfRange, "core.Label.line_height", "must be above 0"};
    if (!finite(l.maxWidth) || l.maxWidth < 0)
        return Error{ErrorCode::OutOfRange, "core.Label.max_width", "must be 0 (no wrapping) or above"};
    const auto& c = l.color;
    if (!finite(c.r) || !finite(c.g) || !finite(c.b) || c.r < 0 || c.g < 0 || c.b < 0 || !(c.a >= 0 && c.a <= 1))
        return Error{ErrorCode::InvalidValue, "core.Label.color", "must be finite, not negative, with alpha within 0..1"};
    if (!l.layers)
        return Error{ErrorCode::InvalidValue, "core.Label.layers", "is on no layer"};
    return {};
}

struct Labels::Impl {
    struct Entry {
        EntityHandle entity;
        render::MeshHandle mesh;  // empty while the label has nothing to draw
        std::uint64_t key = 0;
        bool laidOut = false;
    };
    Library* library{};
    render::Resources* resources{};
    std::unordered_map<std::uint32_t, Entry> entries;  // by entity slot
    render::TextureHandle atlas;
    render::MaterialHandle material;
    std::uint64_t atlasVersion = ~0ull;
    std::vector<Skipped> skipped;
    Stats stats;

    ~Impl() {
        for (auto& [slot, e] : entries)
            if (e.mesh)
                (void)resources->release(e.mesh);
        if (material)
            (void)resources->release(material);
        if (atlas)
            (void)resources->release(atlas);
    }

    render::MeshData meshOf(const Layout& layout) const {
        render::MeshData m;
        const auto view = library->atlas();
        const float w = static_cast<float>(view.width), h = static_cast<float>(view.height);
        for (const auto& q : layout.quads) {
            const auto first = static_cast<std::uint32_t>(m.positions.size());
            const float u0 = q.ax / w, u1 = (q.ax + q.aw) / w, v0 = q.ay / h, v1 = (q.ay + q.ah) / h;  // v0 is the glyph's top
            m.positions.insert(m.positions.end(), {{q.x0, q.y0, 0}, {q.x1, q.y0, 0}, {q.x1, q.y1, 0}, {q.x0, q.y1, 0}});
            m.uvs.insert(m.uvs.end(), {{u0, v1}, {u1, v1}, {u1, v0}, {u0, v0}});
            m.normals.insert(m.normals.end(), 4, render::Vec3{0, 0, 1});
            m.indices.insert(m.indices.end(), {first, first + 1, first + 2, first, first + 2, first + 3});
        }
        return m;
    }
};

Labels::Labels(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
Labels::~Labels() = default;

Result<std::unique_ptr<Labels>> Labels::create(Library& library, render::Resources& resources) {
    auto impl = std::make_unique<Impl>();
    impl->library = &library;
    impl->resources = &resources;
    return std::unique_ptr<Labels>(new Labels(std::move(impl)));
}

Status Labels::update(World& world) {
    auto& d = *impl_;
    d.skipped.clear();
    d.stats.rebuilt = 0;
    std::vector<EntityHandle> labelled;
    if (auto error = world.each<const Label>([&](EntityHandle e, const Label&) { labelled.push_back(e); }))
        return error;

    // Place the glyphs of changed labels before any mesh is built: when the atlas grows, places stay
    // but every label needs new coordinates.
    std::unordered_map<std::uint32_t, Result<Layout>> layouts;
    for (std::uint32_t width = 0; width != d.library->atlas().width;) {
        width = d.library->atlas().width;
        for (const auto e : labelled) {
            const auto& label = *world.find<Label>(e);
            const auto found = d.entries.find(e.slot);
            if (layouts.contains(e.slot) || validate(label) ||
                (found != d.entries.end() && found->second.entity == e && found->second.key == shapeKey(label, *d.library)))
                continue;
            layouts.emplace(e.slot, d.library->layout(label.text, label.font, {label.size, label.align, label.lineHeight, label.maxWidth, label.baseline}));
        }
    }

    // Lay out what changed; meshes are created or replaced in one transaction with the atlas.
    auto tx = d.resources->begin();
    std::vector<Impl::Entry> changes;
    for (const auto e : labelled) {
        const auto& label = *world.find<Label>(e);
        const auto found = d.entries.find(e.slot);
        auto entry = found != d.entries.end() && found->second.entity == e
            ? found->second : Impl::Entry{e, {}, 0, false};
        if (auto error = validate(label)) {
            d.skipped.push_back({e, *error});
            continue;
        }
        const auto key = shapeKey(label, *d.library);
        if (entry.laidOut && entry.key == key)
            continue;
        const auto& layout = layouts.at(e.slot);
        if (auto* error = std::get_if<Error>(&layout)) {
            d.skipped.push_back({e, *error});
            continue;
        }
        auto data = d.meshOf(std::get<Layout>(layout));
        entry.key = key;
        entry.laidOut = true;
        if (data.indices.empty()) {
            entry.mesh = {};
        } else if (entry.mesh) {
            if (auto error = tx.replace(entry.mesh, std::move(data)))
                return error;
        } else {
            auto mesh = tx.mesh(std::move(data), "label");
            if (auto* error = std::get_if<Error>(&mesh))
                return *error;
            entry.mesh = std::get<render::MeshHandle>(mesh);
        }
        changes.push_back(entry);
    }
    // New glyphs: a new atlas texture and material; the old ones go once nothing uses them.
    const auto view = d.library->atlas();
    auto oldAtlas = d.atlas;
    auto oldMaterial = d.material;
    auto nextAtlas = oldAtlas;
    auto nextMaterial = oldMaterial;
    const bool newAtlas = view.version != d.atlasVersion && view.version != 0;
    if (newAtlas) {
        render::TextureData texture;
        texture.width = view.width;
        texture.height = view.height;
        texture.format = render::PixelFormat::R8;
        texture.srgb = false;
        texture.wrap = render::Wrap::Clamp;
        texture.pixels.assign(view.pixels.begin(), view.pixels.end());
        const auto* before = oldAtlas ? d.resources->texture(oldAtlas) : nullptr;
        if (before && before->width == view.width && view.x0 < view.x1 && view.y0 < view.y1)
            texture.append = {oldAtlas, view.x0, view.y0, view.x1, view.y1};
        auto atlas = tx.texture(std::move(texture), "glyph atlas");
        if (auto* error = std::get_if<Error>(&atlas))
            return *error;
        render::MaterialData m;
        nextAtlas = std::get<render::TextureHandle>(atlas);
        m.baseTexture = nextAtlas;
        m.alpha = render::AlphaMode::Blend;
        m.unlit = true;
        m.distanceField = true;
        auto material = tx.material(std::move(m), "label");
        if (auto* error = std::get_if<Error>(&material))
            return *error;
        nextMaterial = std::get<render::MaterialHandle>(material);
    }
    if (auto error = tx.commit())
        return error;

    // Publish handles and keys only once every staged resource is live.
    for (const auto& entry : changes) {
        auto& previous = d.entries[entry.entity.slot];
        if (previous.mesh && previous.mesh != entry.mesh)
            (void)d.resources->release(previous.mesh);
        previous = entry;
    }
    d.stats.rebuilt = changes.size();
    d.atlas = nextAtlas;
    d.material = nextMaterial;
    if (newAtlas) {
        d.atlasVersion = view.version;
        ++d.stats.atlases;
        d.library->clean();
    }

    // Instances follow the meshes; labels that went away give theirs up.
    d.stats.labels = 0;
    auto failure = d.skipped.begin();
    for (const auto e : labelled) {
        if (failure != d.skipped.end() && failure->entity == e) {
            ++failure;
            // Preserve the last valid instance, including its tint and layer mask.
            const auto it = d.entries.find(e.slot);
            if (it != d.entries.end() && it->second.entity == e && it->second.mesh) {
                ++d.stats.labels;
                if (auto* instance = world.find<render::MeshInstance>(e))
                    instance->materials[0] = d.material;
            }
            continue;
        }
        auto& entry = d.entries.at(e.slot);
        const auto& label = *world.find<Label>(e);
        auto* existing = world.find<render::MeshInstance>(e);
        if (!entry.mesh) {
            if (existing && entry.laidOut)
                if (auto error = world.remove<render::MeshInstance>(e))
                    return error;
            continue;
        }
        ++d.stats.labels;
        render::MeshInstance instance;
        instance.mesh = entry.mesh;
        instance.materials[0] = d.material;
        instance.tint = label.color;
        instance.layers = label.layers;
        instance.castShadows = false;
        instance.pickable = label.pickable;
        if (existing) {
            instance.params = existing->params;
            *existing = instance;
        } else if (auto error = world.add(e, instance)) {
            return error;
        }
    }
    for (auto it = d.entries.begin(); it != d.entries.end();) {
        const auto& entry = it->second;
        if (world.find<Label>(entry.entity)) {
            ++it;
            continue;
        }
        if (auto* instance = world.find<render::MeshInstance>(entry.entity); instance && entry.mesh && instance->mesh == entry.mesh)
            if (auto error = world.remove<render::MeshInstance>(entry.entity))
                return error;
        if (entry.mesh)
            (void)d.resources->release(entry.mesh);
        it = d.entries.erase(it);
    }
    if (newAtlas && oldMaterial) {
        (void)d.resources->release(oldMaterial);
        (void)d.resources->release(oldAtlas);
    }
    return {};
}

const std::vector<Labels::Skipped>& Labels::skipped() const {
    return impl_->skipped;
}

Labels::Stats Labels::stats() const {
    return impl_->stats;
}

render::MaterialHandle Labels::material() const {
    return impl_->material;
}
}
