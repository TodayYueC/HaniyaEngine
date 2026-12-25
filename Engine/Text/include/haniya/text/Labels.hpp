#pragma once
// D-005: text in the world. A core.Label describes text on an entity; Labels turns every label into
// a mesh of glyph quads with the materials of the atlas pages that it needs, and keeps the entity's
// core.MeshInstance pointing at it. From then on a label is an ordinary instance: it is culled,
// sorted, batched, drawn on the canvas with core.Canvas and picked like any other.
#include <haniya/render/Components.hpp>
#include <haniya/text/Text.hpp>

namespace haniya::text {
using render::EntityHandle;
using render::World;

// Text in the entity's local XY plane, facing +Z, its baseline on y = 0 and the alignment
// point at the origin. Size and widths are local units.
struct Label {
    std::string text;
    float size = 1;
    Align align = Align::Left;
    float lineHeight = 1.25f;
    float maxWidth = 0;
    Baseline baseline = Baseline::Alphabetic;
    render::Color color;  // straight alpha; becomes the instance tint
    FontId font = 0;
    std::uint32_t layers = 1;
    bool pickable = true;
    std::vector<Span> spans{};  // Instead of text, for parts that look different.
    Direction direction = Direction::Auto;
    bool anywhere = false;
    std::string language{};
    Style style() const { return {size, align, lineHeight, maxWidth, baseline, direction, anywhere, language}; }
};

inline void hashValue(base::Hasher& h, const Label& l) noexcept {
    h.text(l.text).f32(l.size).u64(std::uint64_t(l.align)).f32(l.lineHeight).f32(l.maxWidth);
    render::hashValue(h, l.color);
    h.u64(l.font).u64(l.layers).boolean(l.pickable);
    if (l.baseline != Baseline::Alphabetic) h.u64(std::uint64_t(l.baseline));  // Recordings from before it was there stay right.
    if (l.direction != Direction::Auto || l.anywhere || !l.language.empty()) h.u64(std::uint64_t(l.direction)).boolean(l.anywhere).text(l.language);
    for (const auto& s : l.spans) {
        h.text(s.text).u64(s.font.value_or(~FontId{})).f32(s.scale).f32(s.rise).f32(s.spacing).text(s.features).boolean(s.color.has_value()).boolean(s.object.has_value());
        if (s.color) for (const float v : *s.color) h.f32(v);
        if (s.edge) h.text("edge").f32(s.edge->width);
        if (s.edge) for (const float v : s.edge->color) h.f32(v);
        if (s.shadow) h.text("shadow").f32(s.shadow->x).f32(s.shadow->y).f32(s.shadow->blur);
        if (s.shadow) for (const float v : s.shadow->color) h.f32(v);
        if (s.object) h.f32(s.object->width).f32(s.object->height).f32(s.object->depth);
    }
}

// Registers core.Label.
Status install(World& world);
Status validate(const Label& label);

class Labels {
public:
    struct Skipped {
        EntityHandle entity;
        Error error;
    };
    struct Stats {
        std::size_t labels = 0;   // with a mesh
        std::size_t rebuilt = 0;  // laid out by the last update
        std::uint64_t atlases = 0;  // how often a page of the atlas changed so far
        std::size_t pages = 0;
    };

    // Uses `library` for fonts and glyphs and creates meshes, the atlas texture and the label
    // material in `resources`. Both must outlive the Labels.
    static Result<std::unique_ptr<Labels>> create(Library& library, render::Resources& resources);
    // Releases what it created. Instances still naming those meshes are skipped by extraction.
    ~Labels();
    Labels(const Labels&) = delete;
    Labels& operator=(const Labels&) = delete;

    // Brings every label up to date: lays out labels whose text, font or style changed, replaces
    // the textures of pages with new glyphs, sets each label entity's core.MeshInstance
    // (a label owns it), and removes what it made for labels that are gone. A label that cannot
    // be laid out (unknown font, bad UTF-8, full atlas) keeps its last mesh and is listed in
    // skipped(). Fails only when the world or resources refuse a change.
    Status update(World& world);
    const std::vector<Skipped>& skipped() const;
    Stats stats() const;
    render::MaterialHandle material(std::size_t page = 0) const;  // of a page as it is now

    struct Impl;

private:
    explicit Labels(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};
}
