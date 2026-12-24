#pragma once
// D-005: text in the world. A core.Label describes text on an entity; Labels turns every label into
// a mesh of glyph quads with the shared distance-field atlas material, and keeps the entity's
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
};

inline void hashValue(base::Hasher& h, const Label& l) noexcept {
    h.text(l.text).f32(l.size).u64(std::uint64_t(l.align)).f32(l.lineHeight).f32(l.maxWidth);
    render::hashValue(h, l.color);
    h.u64(l.font).u64(l.layers).boolean(l.pickable);
    if (l.baseline != Baseline::Alphabetic) h.u64(std::uint64_t(l.baseline));  // Recordings from before it was there stay right.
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
        std::uint64_t atlases = 0;  // atlas textures made so far
    };

    // Uses `library` for fonts and glyphs and creates meshes, the atlas texture and the label
    // material in `resources`. Both must outlive the Labels.
    static Result<std::unique_ptr<Labels>> create(Library& library, render::Resources& resources);
    // Releases what it created. Instances still naming those meshes are skipped by extraction.
    ~Labels();
    Labels(const Labels&) = delete;
    Labels& operator=(const Labels&) = delete;

    // Brings every label up to date: lays out labels whose text, font or style changed, replaces
    // the atlas texture when new glyphs were rendered, sets each label entity's core.MeshInstance
    // (a label owns it), and removes what it made for labels that are gone. A label that cannot
    // be laid out (unknown font, bad UTF-8, full atlas) keeps its last mesh and is listed in
    // skipped(). Fails only when the world or resources refuse a change.
    Status update(World& world);
    const std::vector<Skipped>& skipped() const;
    Stats stats() const;
    render::MaterialHandle material() const;  // the current atlas material

    struct Impl;

private:
    explicit Labels(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};
}
