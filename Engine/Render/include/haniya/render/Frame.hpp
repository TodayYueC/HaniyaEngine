#pragma once
// Immutable render snapshots. Extraction copies everything a frame needs out of the world and
// the resources, so renderers never read mutable state and an old frame can finish while the
// world and resources move on. Picking resolves to the original instance even after batching.
#include <haniya/render/Components.hpp>
#include <haniya/render/Motion.hpp>
#include <haniya/render/Pose.hpp>
#include <cstddef>
#include <memory>

namespace haniya::render {
using world::Affine;

struct FrameKey {
    std::uint64_t world{}, frame{}, tick{};
    bool operator==(const FrameKey&) const = default;
};

struct ViewItem {
    EntityHandle camera;  // Views are ordered by Lens::order, then entity slot.
    Affine world;  // Camera to world; looks along local -Z.
    Lens lens;
};

struct LightItem {
    EntityHandle entity;
    Light light;
    Vec3 position, direction;  // World space; direction is the local -Z axis.
};

// One submesh of one instance. Opaque and masked items are grouped into batches; each item keeps
// its own pick id, entity and transform so a batch never loses who is who.
struct DrawItem {
    std::uint32_t pick{};  // 1-based index into Frame::items; 0 when not pickable.
    EntityHandle entity;
    MeshHandle mesh;
    std::uint64_t meshVersion{};
    std::uint32_t meshIndex{};  // Into Frame::meshes.
    std::uint32_t geometry{};   // The first of Frame::meshes with the same data; meshes made alike are drawn together.
    std::shared_ptr<const MeshData> data;
    std::uint32_t slot{}, first{}, count{};
    MaterialHandle material;
    std::uint32_t materialIndex{};  // Into Frame::materials.
    Affine world;  // Of a skin in a pose, that of the entity with the pose.
    Color tint;
    std::uint32_t layers = 1;
    bool castShadows = true, pickable = true;
    std::array<float, 4> params{};
    bool canvas = false;
    std::int32_t layer{}, order{};
    bool hasScissor = false;
    std::array<float, 4> scissor{0, 0, 1, 1};
    Bounds bounds;  // World space.
    std::uint32_t part{};  // Submesh ordinal; multiple ranges may share a material slot.
    std::uint32_t pose{};  // 1-based index into Frame::poses, 0 for meshes that never bend.
};

// In blocks that frames share: what changes from one to the next costs the blocks of the changed items, not all of them.
// Only the extractor can write; it detaches a block before changing what an earlier snapshot has.
class DrawItems {
public:
    static constexpr std::size_t blockSize = 256;
    using value_type = DrawItem;
    class const_iterator {
    public:
        using iterator_category = std::random_access_iterator_tag;
        using value_type = DrawItem;
        using difference_type = std::ptrdiff_t;
        using pointer = const DrawItem*;
        using reference = const DrawItem&;
        const_iterator() = default;
        const_iterator(const DrawItems& items, std::size_t index) : items_(&items), index_(index) {}
        reference operator*() const noexcept { return (*items_)[index_]; }
        pointer operator->() const noexcept { return &**this; }
        reference operator[](difference_type n) const noexcept { return *(*this + n); }
        const_iterator& operator+=(difference_type n) noexcept { return index_ += std::size_t(n), *this; }
        const_iterator& operator-=(difference_type n) noexcept { return *this += -n; }
        const_iterator& operator++() noexcept { return *this += 1; }
        const_iterator& operator--() noexcept { return *this += -1; }
        const_iterator operator++(int) noexcept { auto was = *this; ++*this; return was; }
        const_iterator operator--(int) noexcept { auto was = *this; --*this; return was; }
        friend const_iterator operator+(const_iterator i, difference_type n) noexcept { return i += n; }
        friend const_iterator operator+(difference_type n, const_iterator i) noexcept { return i += n; }
        friend const_iterator operator-(const_iterator i, difference_type n) noexcept { return i -= n; }
        friend difference_type operator-(const_iterator a, const_iterator b) noexcept { return difference_type(a.index_) - difference_type(b.index_); }
        friend bool operator==(const_iterator a, const_iterator b) noexcept { return a.index_ == b.index_; }
        friend auto operator<=>(const_iterator a, const_iterator b) noexcept { return a.index_ <=> b.index_; }
    private:
        const DrawItems* items_ = nullptr;
        std::size_t index_ = 0;
    };
    const_iterator begin() const noexcept { return {*this, 0}; }
    const_iterator end() const noexcept { return {*this, size_}; }
    std::size_t size() const noexcept { return size_; }
    bool empty() const noexcept { return !size_; }
    const DrawItem& operator[](std::size_t index) const noexcept { return (*blocks_[index / blockSize])[index % blockSize]; }
    const DrawItem& at(std::size_t index) const { return blocks_.at(index / blockSize)->at(index % blockSize); }
    const DrawItem& front() const { return at(0); }
    const DrawItem& back() const { return at(size_ - 1); }
    // Blocks that are not those of the other one.
    std::size_t blocksUnlike(const DrawItems& other) const noexcept {
        std::size_t n = 0;
        for (std::size_t i = 0; i < blocks_.size(); ++i) n += i >= other.blocks_.size() || blocks_[i] != other.blocks_[i];
        return n;
    }

private:
    friend struct ItemWriter;
    using Block = std::vector<DrawItem>;
    std::vector<std::shared_ptr<Block>> blocks_;  // All full but the last.
    std::size_t size_ = 0;
};

// Items [begin, end) share mesh data, range and material and can be drawn instanced.
struct Batch {
    std::uint32_t begin{}, end{};
};

struct Skipped {
    EntityHandle entity;
    Error error;
};

struct Hit {
    FrameKey frame;
    std::uint64_t store{};
    std::uint32_t pick{};
    EntityHandle entity;
    MeshHandle mesh;
    std::uint64_t meshVersion{};
    std::string meshName, materialName;
    std::uint32_t slot{};  // Material slot of the submesh, 0-based.
    MaterialHandle material;
    std::uint32_t triangle{};  // Index of the first index of the triangle in the mesh.
    float distance{};
    Vec3 position;
};

struct Frame {
    FrameKey key;
    // Process-local identities, not replay or picking ids. A nonzero changesFrom names
    // the exact snapshot that this one comes from by putting some items in another order, then changing changedItems.
    std::uint64_t store{}, snapshot{}, changesFrom{};
    struct Reordered {
        std::uint32_t first;
        std::vector<std::uint32_t> from;  // items[first + i] was at from[i].
    };
    std::vector<Reordered> reordered;
    std::uint64_t batchLayout{}; // Shared only while order, visibility and draw compatibility match.
    std::vector<std::uint32_t> changedItems;
    std::vector<ViewItem> views;  // In entity slot order.
    std::vector<LightItem> lights;
    std::vector<std::pair<MaterialHandle, MaterialData>> materials;
    std::vector<std::string> materialNames;  // Parallel to materials.
    std::map<std::string, UniformValue> uniforms;  // For inputs that materials and passes do not set themselves.
    std::vector<std::uint32_t> materialGroups;  // Parallel to materials: the first one with the same pipeline state.
    std::vector<std::pair<MeshHandle, std::string>> meshes;  // Names at extraction time.
    struct MeshSource {
        std::uint64_t version;
        std::shared_ptr<const MeshData> data;
        std::vector<MeshDelta> deltas;
    };
    std::vector<MeshSource> meshSources;  // Parallel to meshes, one entry per live version.
    struct PosedMesh : Posed {      // Without data at rest.
        EntityHandle shown;         // The entity with the mesh.
        std::uint32_t meshIndex{};  // Into `meshes`.
    };
    std::vector<PosedMesh> poses;  // One for each entity whose mesh can bend.
    // Textures used by the frame's materials, kept alive with the frame.
    std::vector<std::pair<TextureHandle, std::shared_ptr<const TextureData>>> textures;
    std::vector<std::uint64_t> textureVersions;   // Parallel to textures (1 when omitted).
    std::vector<std::vector<TextureDelta>> textureDeltas;  // Likewise (none when omitted).
    std::vector<std::uint64_t> materialVersions;  // Parallel to materials.
    struct BufferSource {
        BufferHandle handle;
        std::uint64_t version{};
        std::shared_ptr<const BufferData> data;
        std::vector<BufferDelta> deltas;
    };
    std::vector<BufferSource> buffers;
    // Opaque and masked 3D items first, by pipeline state, mesh data and material; blended 3D items back to front from
    // the first view; canvas items last by layer, order and slot. Pick ids index this order.
    DrawItems items;
    std::vector<Batch> batches;
    std::uint32_t blendedBegin{}, canvasBegin{};
    std::vector<Skipped> skipped;  // Instances that could not be drawn, with the reason.
    // What did not move here but appeared: the views jumped to another place, or these items did.
    // Renderers that carry something over from the previous frame leave it out for them.
    bool cut = false;
    std::vector<std::uint32_t> jumps;

    const DrawItem* item(std::uint32_t pick) const;
    // Topmost pickable surface under a view's normalized device position (-1..1, +Y up): canvas
    // items by layer and order first, then 3D by distance. aspect is viewport width / height.
    // Returns value.invalid when nothing is hit.
    Result<Hit> pick(std::size_t view, float x, float y, float aspect) const;
    // Every pickable surface along the ray in the same order, for layered or translucent content.
    std::vector<Hit> pickAll(std::size_t view, float x, float y, float aspect) const;
};

struct ExtractionStats {
    double transformsMs{};  // World::updateTransforms only.
    double sortMs{};  // Handle, view and draw item sorting, excluding batching.
    std::size_t rebuiltItems{};  // Draw items built, one per emitted submesh range.
};

// Reads transforms (updating the cache), instances, lights and lenses. Instances whose mesh or
// materials are no longer live are skipped and listed, never fatal.
// Resets stats on entry. Without stats, extraction does not read the clock.
Result<std::shared_ptr<const Frame>> extract(World& world, const Resources& resources, std::uint64_t frame,
                                             ExtractionStats* stats = nullptr);

// One per publishing stream. Owns the last immutable snapshot, never pointers into the World.
// Recheck membership on structural changes, invalidate on resource publication.
class FrameExtractor {
public:
    // With a motion record the frame shows the world at `alpha` between the last two steps, and
    // Frame::cut and Frame::jumps name what jumped since the previous extraction.
    Result<std::shared_ptr<const Frame>> extract(World& world, const Resources& resources, std::uint64_t frame,
                                                ExtractionStats* stats = nullptr, std::uint64_t tick = 0,
                                                Motion* motion = nullptr, float alpha = 1);
private:
    std::shared_ptr<const Frame> previous_;
    std::size_t instances_{};
    std::uint64_t revision_{};
};

// Whether a hit from an older frame still names the same object now. A destroyed entity, a
// reused slot, a removed instance or a replaced mesh returns frame.expired.
Status resolve(const Hit& hit, const World& world, const Resources& resources);
}
