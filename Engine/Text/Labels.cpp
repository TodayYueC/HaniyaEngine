#include <haniya/text/Labels.hpp>

#include <algorithm>
#include <cstring>
#include <cmath>
#include <unordered_map>

namespace haniya::text {
namespace {
bool finite(float v) { return std::isfinite(v); }

// What a label's mesh depends on; layers and picking go to the instance instead, and so does the colour unless parts have their own.
std::uint64_t shapeKey(const Label& l, const Library& library) {
    base::Hasher h;
    Label shape = l;
    shape.color = {}, shape.layers = 1, shape.pickable = true;
    hashValue(h, shape);
    h.u64(library.fallbackVersion(l.font)).u64(library.growth());
    for (const auto& s : l.spans) if (s.font) h.u64(library.fallbackVersion(*s.font));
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
        bool coloured = false;             // Its colours are in the mesh.
        std::optional<render::Color> color{};  // The one that is there.
        std::vector<std::uint32_t> pages;  // One for each slot of the mesh.
    };
    struct Sheet {
        render::TextureHandle texture;
        render::MaterialHandle material;
        std::uint64_t version = ~0ull;
    };
    Library* library{};
    render::Resources* resources{};
    std::unordered_map<std::uint32_t, Entry> entries;  // by entity slot
    std::vector<Sheet> sheets;  // For each page.
    std::vector<Skipped> skipped;
    Stats stats;

    ~Impl() {
        for (auto& [slot, e] : entries)
            if (e.mesh)
                (void)resources->release(e.mesh);
        for (const auto& s : sheets) {
            if (s.material)
                (void)resources->release(s.material);
            if (s.texture)
                (void)resources->release(s.texture);
        }
    }

    // The glyphs of each page after those of the one before. Within a page they keep the order of the text.
    render::MeshData meshOf(const Layout& layout, const Label& label, Entry& entry) const {
        render::MeshData m;
        entry.pages.clear();
        const bool edged = std::ranges::any_of(label.spans, [](const Span& s) { return s.edge || s.shadow; });
        entry.coloured = edged || std::ranges::any_of(layout.quads, [](const Quad& q) { return q.coloured; }) || std::ranges::any_of(label.spans, [](const Span& s) { return s.color.has_value(); });
        constexpr float distance = float(Library::pixelsPerEm) * 128 / (255 * float(Library::spread));  // Of what the pages hold, for each em.
        entry.color = entry.coloured ? std::optional(label.color) : std::nullopt;
        for (const auto& q : layout.quads)
            if (std::ranges::find(entry.pages, q.page) == entry.pages.end()) entry.pages.push_back(q.page);
        for (std::uint32_t slot = 0; slot < entry.pages.size(); ++slot) {
            const auto size = static_cast<float>(library->atlas(entry.pages[slot]).width);
            const auto begin = static_cast<std::uint32_t>(m.indices.size());
            const auto add = [&](const Quad& q, float x, float y, const render::Color* color, render::Vec2 edge) {
                const auto first = static_cast<std::uint32_t>(m.positions.size());
                const float u0 = q.ax / size, u1 = (q.ax + q.aw) / size, v0 = q.ay / size, v1 = (q.ay + q.ah) / size;  // v0 is the glyph's top
                m.positions.insert(m.positions.end(), {{q.x0 + x, q.y0 + y, 0}, {q.x1 + x, q.y0 + y, 0}, {q.x1 + x, q.y1 + y, 0}, {q.x0 + x, q.y1 + y, 0}});
                m.uvs.insert(m.uvs.end(), {{u0, v1}, {u1, v1}, {u1, v0}, {u0, v0}});
                m.normals.insert(m.normals.end(), 4, render::Vec3{0, 0, 1});
                m.indices.insert(m.indices.end(), {first, first + 1, first + 2, first, first + 2, first + 3});
                if (color) m.colors.insert(m.colors.end(), 4, *color);
                if (edged) m.uvs1.insert(m.uvs1.end(), 4, edge);
            };
            // Shadows are behind the edges, and those behind all letters.
            const auto behind = [&](auto&& of) {
                for (const auto& q : layout.quads)
                    if (edged && q.page == entry.pages[slot] && !q.coloured) of(q, label.spans[q.span]);
            };
            const auto shown = [&](const std::array<float, 4>& c) { return render::Color{c[0], c[1], c[2], c[3] * label.color.a}; };
            behind([&](const Quad& q, const Span& s) {
                if (!s.shadow) return;
                const float em = label.size, soft = s.shadow->blur / s.scale * distance;
                const auto color = shown(s.shadow->color);
                add(q, s.shadow->x * em, s.shadow->y * em, &color, {s.edge ? s.edge->width / s.scale * distance : 0, soft});
            });
            behind([&](const Quad& q, const Span& s) {
                if (!s.edge) return;
                const auto color = shown(s.edge->color);
                add(q, 0, 0, &color, {s.edge->width / s.scale * distance, 0});
            });
            for (const auto& q : layout.quads) {
                if (q.page != entry.pages[slot]) continue;
                render::Color color = label.color;
                if (q.span < label.spans.size())
                    if (const auto& own = label.spans[q.span].color) color = shown(*own);
                if (q.coloured) color = {1, 1, 1, color.a};  // It has its own.
                add(q, 0, 0, entry.coloured ? &color : nullptr, {});
            }
            m.submeshes.push_back({begin, static_cast<std::uint32_t>(m.indices.size()) - begin, slot});
        }
        return m;
    }
    void dress(render::MeshInstance& instance, const Entry& entry) const {
        for (std::size_t slot = 0; slot < entry.pages.size(); ++slot) instance.materials[slot] = sheets[entry.pages[slot]].material;
    }
    // Colours in the mesh are those that the label had then.
    bool current(const Entry& entry, const Label& label) const { return entry.key == shapeKey(label, *library) && (!entry.coloured || entry.color == label.color); }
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
    for (std::uint64_t growth = ~0ull; growth != d.library->growth();) {
        growth = d.library->growth();
        for (const auto e : labelled) {
            const auto& label = *world.find<Label>(e);
            const auto found = d.entries.find(e.slot);
            if (layouts.contains(e.slot) || validate(label) ||
                (found != d.entries.end() && found->second.entity == e && d.current(found->second, label)))
                continue;
            layouts.emplace(e.slot, label.spans.empty() ? d.library->layout(label.text, label.font, label.style()) : d.library->layout(label.spans, label.font, label.style()));
        }
    }

    // Lay out what changed; meshes are created or replaced in one transaction with the atlas.
    auto tx = d.resources->begin();
    std::vector<Impl::Entry> changes;
    for (const auto e : labelled) {
        const auto& label = *world.find<Label>(e);
        const auto found = d.entries.find(e.slot);
        auto entry = found != d.entries.end() && found->second.entity == e
            ? found->second : Impl::Entry{e};
        if (auto error = validate(label)) {
            d.skipped.push_back({e, *error});
            continue;
        }
        if (entry.laidOut && d.current(entry, label))
            continue;
        const auto& layout = layouts.at(e.slot);
        if (auto* error = std::get_if<Error>(&layout)) {
            d.skipped.push_back({e, *error});
            continue;
        }
        auto data = d.meshOf(std::get<Layout>(layout), label, entry);
        entry.key = shapeKey(label, *d.library);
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
    // New glyphs go into the texture of their page; a page that grew gets a larger one.
    auto sheets = d.sheets;
    std::uint64_t changed = 0;
    sheets.resize(d.library->pages());
    for (std::size_t page = 0; page < sheets.size(); ++page) {
        const auto view = d.library->atlas(page);
        auto& sheet = sheets[page];
        if (view.version == sheet.version || view.version == 0)
            continue;
        ++changed;
        sheet.version = view.version;
        const auto* before = sheet.texture ? d.resources->texture(sheet.texture) : nullptr;
        if (before && before->width == view.width && before->height == view.height && view.x0 < view.x1 && view.y0 < view.y1) {
            const render::TextureRegion region{view.x0, view.y0, view.x1 - view.x0, view.y1 - view.y0, 0};
            const std::size_t texel = view.coloured ? 4 : 1, row = region.width * texel;
            std::vector<std::uint8_t> pixels(row * region.height);
            for (std::uint32_t y = 0; y < region.height; ++y)
                std::memcpy(pixels.data() + y * row, view.pixels.data() + (std::size_t(region.y + y) * view.width + region.x) * texel, row);
            if (auto error = tx.updateTexture(sheet.texture, region, std::as_bytes(std::span(pixels))))
                return error;
            continue;
        }
        render::TextureData texture;
        texture.width = view.width;
        texture.height = view.height;
        texture.format = view.coloured ? render::PixelFormat::RGBA8 : render::PixelFormat::R8;
        texture.srgb = view.coloured;
        texture.wrap = render::Wrap::Clamp;
        texture.pixels.assign(view.pixels.begin(), view.pixels.end());
        if (sheet.texture) {
            if (auto error = tx.replace(sheet.texture, std::move(texture)))
                return error;
            continue;
        }
        auto atlas = tx.texture(std::move(texture), "glyph atlas");
        if (auto* error = std::get_if<Error>(&atlas))
            return *error;
        render::MaterialData m;
        m.baseTexture = std::get<render::TextureHandle>(atlas);
        m.alpha = render::AlphaMode::Blend;
        m.unlit = true;
        m.distanceField = !view.coloured;
        auto material = tx.material(std::move(m), "label");
        if (auto* error = std::get_if<Error>(&material))
            return *error;
        sheet.texture = std::get<render::TextureHandle>(atlas), sheet.material = std::get<render::MaterialHandle>(material);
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
    d.sheets = std::move(sheets);
    d.stats.pages = d.sheets.size();
    d.stats.atlases += changed;
    if (changed)
        d.library->clean();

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
                    d.dress(*instance, it->second);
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
        d.dress(instance, entry);
        if (!entry.coloured) instance.tint = label.color;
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
    return {};
}

const std::vector<Labels::Skipped>& Labels::skipped() const {
    return impl_->skipped;
}

Labels::Stats Labels::stats() const {
    return impl_->stats;
}

render::MaterialHandle Labels::material(std::size_t page) const {
    return page < impl_->sheets.size() ? impl_->sheets[page].material : render::MaterialHandle{};
}
}
