#include <haniya/render/Projection.hpp>
#include <haniya/render/Frame.hpp>
#include <haniya/render/ViewOrder.hpp>
#include <haniya/base/Parallel.hpp>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <limits>
#include <map>
#include <numeric>
#include <tuple>

namespace haniya::render {
struct Between {
    Motion* motion = nullptr;
    float alpha = 1;
    std::optional<Affine> transform(const World& world, EntityHandle h) const {
        if (motion)
            if (auto blended = motion->at(h, alpha)) return blended;
        const auto* m = world.cachedTransform(h);
        return m ? std::optional(*m) : std::nullopt;
    }
    Posed pose(const World& world, EntityHandle h, const MeshData& mesh) const {
        auto posed = poseOf(world, h, mesh);
        if (motion && posed) posed.data = motion->pose(posed.entity, posed.data, alpha);
        return posed;
    }
};

struct ItemWriter {
    DrawItems& items;
    DrawItem& operator[](std::size_t index) const {
        auto& block = items.blocks_[index / DrawItems::blockSize];
        if (block.use_count() > 1) block = std::make_shared<DrawItems::Block>(*block);  // The snapshot before has it, too.
        return (*block)[index % DrawItems::blockSize];
    }
    void add(DrawItem&& item) const {
        if (items.size_++ % DrawItems::blockSize == 0) {
            items.blocks_.push_back(std::make_shared<DrawItems::Block>());
            items.blocks_.back()->reserve(DrawItems::blockSize);
        }
        items.blocks_.back()->push_back(std::move(item));
    }
};

namespace {
using world::Transform;

Bounds transformBounds(const Bounds& local, const Affine& m) {
    Bounds out{};
    bool first = true;
    for (int i = 0; i < 8; ++i) {
        const Vec3 corner{(i & 1) ? local.high.x : local.low.x, (i & 2) ? local.high.y : local.low.y,
                          (i & 4) ? local.high.z : local.low.z};
        const auto p = m.point(corner);
        if (first) {
            out.low = out.high = p;
            first = false;
        }
        out.low = {std::min(out.low.x, p.x), std::min(out.low.y, p.y), std::min(out.low.z, p.z)};
        out.high = {std::max(out.high.x, p.x), std::max(out.high.y, p.y), std::max(out.high.z, p.z)};
    }
    return out;
}

// A skin in a pose stands where the entity with the pose does.
EntityHandle standsAt(EntityHandle own, const Posed& posed, const MeshData& mesh) {
    return posed && !posed.data->joints.empty() && !mesh.skin.empty() ? posed.entity : own;
}
Bounds boundsOf(const Resources& resources, const DrawItem& item, const Posed* posed, Vec3 displacement) {
    if (posed && *posed) return transformBounds(bentBounds(*item.data, *resources.measures(item.mesh), item.part, *posed->data, displacement), item.world);
    const auto& local = resources.rangeBounds(item.mesh)[item.part];
    return transformBounds({local.low - displacement, local.high + displacement}, item.world);
}

bool slab(const Bounds& b, Vec3 o, Vec3 d, float far) {
    float t0 = 0, t1 = far;
    const float lo[3]{b.low.x, b.low.y, b.low.z}, hi[3]{b.high.x, b.high.y, b.high.z}, oo[3]{o.x, o.y, o.z}, dd[3]{d.x, d.y, d.z};
    for (int a = 0; a < 3; ++a) {
        if (std::abs(dd[a]) < 1e-12f) {
            if (oo[a] < lo[a] || oo[a] > hi[a]) return false;
            continue;
        }
        float n = (lo[a] - oo[a]) / dd[a], f = (hi[a] - oo[a]) / dd[a];
        if (n > f) std::swap(n, f);
        t0 = std::max(t0, n);
        t1 = std::min(t1, f);
        if (t0 > t1) return false;
    }
    return true;
}

// Möller–Trumbore, both faces. Returns the ray parameter or a negative value.
float triangle(Vec3 o, Vec3 d, Vec3 a, Vec3 b, Vec3 c) {
    const auto e1 = b - a, e2 = c - a;
    const auto p = base::cross(d, e2);
    const float det = base::dot(e1, p);
    if (std::abs(det) < 1e-12f) return -1;
    const float inv = 1 / det;
    const auto s = o - a;
    const float u = base::dot(s, p) * inv;
    if (u < 0 || u > 1) return -1;
    const auto q = base::cross(s, e1);
    const float v = base::dot(d, q) * inv;
    if (v < 0 || u + v > 1) return -1;
    return base::dot(e2, q) * inv;
}

struct Ray {
    Vec3 origin, direction;  // Direction has unit length.
    float near{}, far{};
    std::uint32_t layers{};
};

std::optional<Ray> rayOf(const Frame& frame, std::size_t view, float x, float y, float aspect) {
    if (view >= frame.views.size() || !std::isfinite(x) || !std::isfinite(y) || !(aspect > 0)) return {};
    const auto& v = frame.views[view];
    Vec3 origin{}, direction{0, 0, -1};
    if (v.lens.projection) {
        // Straight lines stay straight, so two points give the line of sight; it begins at the eye where there is one.
        const auto near = seenAt(v.lens, aspect, x, y, v.lens.nearPlane), far = seenAt(v.lens, aspect, x, y, v.lens.farPlane);
        direction = (far - near) * (1 / (v.lens.farPlane - v.lens.nearPlane));
        origin = near - direction * v.lens.nearPlane;
    } else if (v.lens.orthographic) {
        origin = {x * v.lens.height * .5f * aspect, y * v.lens.height * .5f, 0};
    } else {
        const float t = std::tan(v.lens.fovY * .5f);
        direction = {x * t * aspect, y * t, -1};
    }
    Ray ray;
    ray.origin = v.world.point(origin);
    const auto d = v.world.direction(direction);
    const float length = base::length(d);
    if (!(length > 0)) return {};
    ray.direction = d * (1 / length);
    // Perspective rays are longer than the view axis; scale near and far along the ray.
    const float stretch = isParallel(v.lens) ? 1.f : base::length(direction);
    ray.near = v.lens.nearPlane * stretch;
    ray.far = v.lens.farPlane * stretch;
    ray.layers = v.lens.layers;
    return ray;
}

std::optional<Hit> hitItem(const Frame& frame, const DrawItem& item, const Ray& ray) {
    if (!item.pick || !(item.layers & ray.layers) || !slab(item.bounds, ray.origin, ray.direction, ray.far)) return {};
    const auto inverse = item.world.inverse();
    if (!inverse) return {};
    const auto o = inverse->point(ray.origin), d = inverse->direction(ray.direction);
    const auto& mesh = *item.data;
    // A ray never meets a line or a point exactly. The ID pass picks what was drawn of them.
    if (mesh.topology != Topology::Triangles) return {};
    float best = std::numeric_limits<float>::infinity();
    std::uint32_t triangleIndex = 0;
    std::vector<Vec3> moved;
    if (item.pose && frame.poses[item.pose - 1]) moved = bent(mesh, *frame.poses[item.pose - 1].data);
    const auto position = [&](std::uint32_t v) { return moved.empty() ? vertexPosition(mesh, v) : moved[v]; };
    for (std::uint32_t i = item.first; i < item.first + item.count; i += 3) {
        const float t = triangle(o, d, position(mesh.indices[i]), position(mesh.indices[i + 1]), position(mesh.indices[i + 2]));
        if (t >= ray.near && t <= ray.far && t < best) {
            best = t;
            triangleIndex = i;
        }
    }
    if (!std::isfinite(best)) return {};
    Hit hit;
    hit.frame = frame.key;
    hit.store = frame.store;
    hit.pick = item.pick;
    hit.entity = item.entity;
    hit.mesh = item.mesh;
    hit.meshVersion = item.meshVersion;
    hit.meshName = frame.meshes[item.meshIndex].second;
    hit.materialName = frame.materialNames[item.materialIndex];
    hit.slot = item.slot;
    hit.material = item.material;
    hit.triangle = triangleIndex;
    hit.distance = best;
    hit.position = ray.origin + ray.direction * best;
    return hit;
}
}

const DrawItem* Frame::item(std::uint32_t pick) const {
    if (!pick || pick > items.size()) return nullptr;
    const auto& i = items[pick - 1];
    return i.pick == pick ? &i : nullptr;
}

std::vector<Hit> Frame::pickAll(std::size_t view, float x, float y, float aspect) const {
    std::vector<Hit> hits;
    const auto ray = rayOf(*this, view, x, y, aspect);
    if (!ray) return hits;
    const float u = (x + 1.f) * .5f, v = (1.f - y) * .5f;
    std::vector<Hit> top;
    for (const auto& item : items) {
        if (item.canvas && item.hasScissor) {
            const auto& s = item.scissor;
            if (u < s[0] || u > s[0] + s[2] || v < s[1] || v > s[1] + s[3]) continue;
        }
        if (auto hit = hitItem(*this, item, *ray)) (item.canvas ? top : hits).push_back(std::move(*hit));
    }
    std::stable_sort(hits.begin(), hits.end(), [](const Hit& a, const Hit& b) { return a.distance < b.distance; });
    // Canvas items are drawn last; later in the canvas order is on top.
    std::reverse(top.begin(), top.end());
    top.insert(top.end(), std::make_move_iterator(hits.begin()), std::make_move_iterator(hits.end()));
    return top;
}

Result<Hit> Frame::pick(std::size_t view, float x, float y, float aspect) const {
    if (view >= views.size()) return Error{ErrorCode::OutOfRange, "view", "frame has " + std::to_string(views.size()) + " views"};
    auto hits = pickAll(view, x, y, aspect);
    if (hits.empty()) return Error{ErrorCode::InvalidValue, "pick", "no pickable surface under the position"};
    return std::move(hits.front());
}

namespace {
auto canvasKey(const DrawItem& i) {
    return std::tuple{i.layer, i.order, i.entity.slot, i.slot, i.part};
}

auto batchKey(const DrawItem& i) {
    return std::tuple{i.geometry, i.first, i.count, i.materialIndex};
}
// Meshes stay together across materials that differ in textures and values only: a renderer draws them at once.
auto opaqueKey(const Frame& frame, const DrawItem& i) {
    return std::tuple_cat(std::tuple{frame.materialGroups[i.materialIndex]}, batchKey(i), std::tuple{i.entity.slot});
}

void assignPicksAndBatches(Frame& frame) {
    const ItemWriter items{frame.items};
    for (std::uint32_t i = 0; i < frame.items.size(); ++i) {
        auto& item = items[i];
        item.pick = item.pickable ? i + 1 : 0;
        if (i >= frame.blendedBegin) continue;
        if (frame.batches.empty() || batchKey(frame.items[frame.batches.back().begin]) != batchKey(item))
            frame.batches.push_back({i, i + 1});
        else
            frame.batches.back().end = i + 1;
    }
}

using ResourceIndices = std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint32_t>;
std::uint32_t addMaterial(Frame& frame, ResourceIndices& indices, MaterialHandle material, const Resources& resources) {
    auto [it, inserted] = indices.try_emplace(std::pair{material.slot, material.generation}, std::uint32_t(frame.materials.size()));
    if (inserted) {
        const auto& data = *resources.material(material);
        const auto same = std::find_if(frame.materials.begin(), frame.materials.end(), [&](const auto& m) { return m.second.shader == data.shader && samePipeline(m.second, data); });
        frame.materialGroups.push_back(std::uint32_t(same - frame.materials.begin()));
        frame.materials.emplace_back(material, data);
        frame.materialNames.push_back(resources.name(material));
        frame.materialVersions.push_back(resources.version(material));
        auto addTex = [&](TextureHandle texture) {
            if (!texture) return;
            const bool listed = std::any_of(frame.textures.begin(), frame.textures.end(),
                                            [&](const auto& t) { return t.first == texture; });
            if (!listed)
                if (auto shared = resources.share(texture)) {
                    frame.textures.emplace_back(texture, std::move(shared));
                    frame.textureVersions.push_back(resources.version(texture));
                    frame.textureDeltas.push_back(resources.textureDeltas(texture));
                }
        };
        for (std::size_t i = 0; i < materialTextureCount; ++i) addTex(data.texture(MaterialTexture(i)));
        for (const auto& [k, tb] : data.textures) { (void)k; addTex(tb.texture); }
        for (const auto& [k, bh] : data.buffers) {
            (void)k;
            if (!bh) continue;
            const bool listed = std::any_of(frame.buffers.begin(), frame.buffers.end(),
                                            [&](const auto& b) { return b.handle == bh; });
            if (!listed)
                if (auto shared = resources.share(bh))
                    frame.buffers.push_back({bh, resources.version(bh), std::move(shared), resources.bufferDeltas(bh)});
        }
    }
    return it->second;
}

auto blendOrder(const Frame& frame) {
    return [depth = ViewDepth(frame.views.empty() ? Affine{} : frame.views.front().world)](const DrawItem& a, const DrawItem& b) {
        const float da = depth(a.bounds), db = depth(b.bounds);
        return da != db ? da > db : std::tuple{a.entity.slot, a.slot, a.part} < std::tuple{b.entity.slot, b.slot, b.part};
    };
}

// Puts the items from `first` on into this order, and returns it.
std::vector<std::uint32_t> arrange(DrawItems& all, std::uint32_t first, std::vector<std::uint32_t> order) {
    const auto last = first + std::uint32_t(order.size());
    auto from = order;
    const ItemWriter items{all};
    // Apply each permutation cycle once. Don't sort the large records themselves.
    for (auto i = first; i < last; ++i) {
        if (order[i - first] == i) continue;
        auto saved = std::move(items[i]);
        auto dst = i;
        while (order[dst - first] != i) {
            const auto src = order[dst - first];
            items[dst] = std::move(items[src]);
            order[dst - first] = dst;
            dst = src;
        }
        items[dst] = std::move(saved);
        order[dst - first] = dst;
    }
    for (auto i = first; i < last; ++i) items[i].pick = all[i].pickable ? i + 1 : 0;
    return from;
}

// Where the items were before; empty when they stay.
template<class Less>
std::vector<std::uint32_t> reorder(DrawItems& all, std::uint32_t first, std::uint32_t last, Less less) {
    if (std::is_sorted(all.begin() + first, all.begin() + last, less)) return {};
    std::vector<std::uint32_t> order(last - first);
    std::iota(order.begin(), order.end(), first);
    std::sort(order.begin(), order.end(), [&](auto a, auto b) { return less(all[a], all[b]); });
    return arrange(all, first, std::move(order));
}

// The same for what is laid over each other, with the depths side by side: the items themselves are far apart in memory.
std::vector<std::uint32_t> reorderBlended(Frame& frame) {
    struct Key {
        float depth;
        std::uint32_t index;
    };
    const auto first = frame.blendedBegin, last = frame.canvasBegin;
    const auto& all = frame.items;
    const ViewDepth depth(frame.views.empty() ? Affine{} : frame.views.front().world);
    std::vector<Key> keys(last - first);
    constexpr std::size_t share = 4096;
    base::parallel((keys.size() + share - 1) / share, [&](std::size_t part) {
        for (auto i = part * share; i < std::min(keys.size(), (part + 1) * share); ++i) keys[i] = {depth(all[first + i].bounds), first + std::uint32_t(i)};
    });
    const auto less = [&](const Key& x, const Key& y) {
        if (x.depth != y.depth) return x.depth > y.depth;
        const auto &a = all[x.index], &b = all[y.index];
        return std::tuple{a.entity.slot, a.slot, a.part} < std::tuple{b.entity.slot, b.slot, b.part};
    };
    if (std::is_sorted(keys.begin(), keys.end(), less)) return {};
    std::sort(keys.begin(), keys.end(), less);
    std::vector<std::uint32_t> order(keys.size());
    for (std::size_t i = 0; i < keys.size(); ++i) order[i] = keys[i].index;
    return arrange(frame.items, first, std::move(order));
}

// One item as it is now. False when the frame has to be made anew.
template<class Seen>
bool refreshItem(Frame& frame, const Frame& old, std::size_t i, const World& world, const Resources& resources, bool verifyResources, const Between& between,
                 const std::vector<std::uint8_t>& bent, Seen& seen) {
    const auto& prior = old.items[i];
    const auto* source = world.find<MeshInstance>(prior.entity);
    if (!source || source->mesh != prior.mesh) return false;
    const bool rebind = source->materials[prior.slot] != prior.material;
    if (verifyResources && !rebind && !resources.material(prior.material)) return false;
    const auto* posed = prior.pose ? &frame.poses[prior.pose - 1] : nullptr;
    const auto m = between.transform(world, posed ? standsAt(prior.entity, *posed, *prior.data) : prior.entity);
    if (!m) return false;
    const auto* canvas = world.find<Canvas>(prior.entity);
    if (prior.canvas != bool(canvas)) return false;
    const bool moved = (posed && bent[prior.pose - 1]) || *m != prior.world;
    const bool order = canvas && (canvas->layer != prior.layer || canvas->order != prior.order);
    const bool clipChanged = canvas && (canvas->clip != prior.hasScissor || (canvas->clip && canvas->scissor != prior.scissor));
    const bool style = source->tint != prior.tint || source->params != prior.params;
    if (!moved && !order && !clipChanged && !style && !rebind && source->pickable == prior.pickable &&
        source->layers == prior.layers && source->castShadows == prior.castShadows) return true;
    auto& item = ItemWriter{frame.items}[i];
    seen.compatible &= !clipChanged && source->pickable == prior.pickable && source->layers == prior.layers &&
                       source->castShadows == prior.castShadows &&
                       (m->determinant() < 0) == (prior.world.determinant() < 0);
    if (clipChanged) {
        item.hasScissor = canvas->clip;
        item.scissor = canvas->scissor;
    }
    if (style || rebind) {
        if (validate(*source, resources)) return false;
        seen.materials |= rebind;
        seen.opacity |= !canvas && (source->tint.a < 1) != (prior.tint.a < 1);
        item.material = source->materials[prior.slot];
        item.tint = source->tint;
        item.params = source->params;
    }
    if (order) {
        item.layer = canvas->layer;
        item.order = canvas->order;
        seen.canvas = true;
    }
    if (moved || rebind) {
        item.world = *m;
        const auto* mat = resources.material(item.material);
        item.bounds = boundsOf(resources, item, posed, mat ? mat->displacementBounds : Vec3{});
        seen.moved |= moved && !canvas;
    }
    item.layers = source->layers;
    item.castShadows = source->castShadows;
    item.pickable = source->pickable;
    item.pick = item.pickable ? std::uint32_t(i + 1) : 0;
    seen.changed.push_back(std::uint32_t(i));
    return true;
}

// The resource stamp guards submesh validity. Recheck every entity and published component
// field: structural edits can preserve pool size and writes through pointers have no stamp.
bool refreshItems(Frame& frame, const Frame& old, World& world, const Resources& resources, ExtractionStats* stats,
                  bool verifyResources, const Between& between) {
    if (verifyResources) {
        for (std::size_t i = 0; i < old.meshes.size(); ++i)
            if (resources.version(old.meshes[i].first) != old.meshSources[i].version) return false;
    }
    const auto look = [](const Frame& f) { return ViewDepth(f.views.empty() ? Affine{} : f.views.front().world).forward; };
    frame.items = old.items;
    frame.poses = old.poses;
    std::vector<std::uint8_t> bent(old.poses.size());
    for (std::size_t i = 0; i < old.poses.size(); ++i) {
        const auto& mesh = *old.meshSources[old.poses[i].meshIndex].data;
        auto& posed = frame.poses[i];
        static_cast<Posed&>(posed) = between.pose(world, posed.shown, mesh);
        bent[i] = posed.data != old.poses[i].data;
        if (posed && bent[i] && fits(*posed.data, mesh)) return false;
    }
    // Whole blocks of items, which each belong to one thread.
    constexpr std::size_t share = DrawItems::blockSize * 8;
    struct Seen {
        bool failed = false, canvas = false, materials = false, opacity = false, moved = false, compatible = true;
        std::vector<std::uint32_t> changed;
    };
    std::vector<Seen> parts((old.items.size() + share - 1) / share);
    base::parallel(parts.size(), [&](std::size_t part) {
        auto& seen = parts[part];
        const auto last = std::min(old.items.size(), (part + 1) * share);
        for (auto i = part * share; i < last && !seen.failed; ++i) seen.failed = !refreshItem(frame, old, i, world, resources, verifyResources, between, bent, seen);
    });
    bool canvasChanged = false, materialsChanged = false, opacityChanged = false, compatible = true, blendChanged = look(frame) != look(old);
    std::size_t rebuilt = 0;
    for (const auto& seen : parts) {
        if (seen.failed) return false;
        canvasChanged |= seen.canvas, materialsChanged |= seen.materials, opacityChanged |= seen.opacity, blendChanged |= seen.moved, compatible &= seen.compatible;
        rebuilt += seen.changed.size();
        frame.changedItems.insert(frame.changedItems.end(), seen.changed.begin(), seen.changed.end());
    }
    // What the materials are and hold may have changed while the instances still name the same.
    bool renewed = false;
    if (verifyResources && !materialsChanged) {
        for (std::size_t i = 0; i < old.materials.size(); ++i) {
            if (resources.version(old.materials[i].first) == old.materialVersions[i]) continue;
            const auto* now = resources.material(old.materials[i].first);
            if (!now || now->displacementBounds != old.materials[i].second.displacementBounds) return false;
            renewed = true;
        }
        for (std::size_t i = 0; i < old.textures.size(); ++i) renewed |= resources.version(old.textures[i].first) != old.textureVersions[i];
        for (const auto& b : old.buffers) renewed |= resources.version(b.handle) != b.version;
    }
    frame.meshes = old.meshes;
    frame.meshSources = old.meshSources;
    if (!materialsChanged && !renewed) {
        frame.materials = old.materials;
        frame.materialNames = old.materialNames;
        frame.materialGroups = old.materialGroups;
        frame.materialVersions = old.materialVersions;
        frame.textures = old.textures;
        frame.textureVersions = old.textureVersions;
        frame.textureDeltas = old.textureDeltas;
        frame.buffers = old.buffers;
    }
    frame.blendedBegin = old.blendedBegin;
    frame.canvasBegin = old.canvasBegin;
    if (materialsChanged || renewed) {
        // Texture streaming commonly replaces a whole set of materials one for
        // one. Preserve indices and batches unless a binding splits, merges or
        // changes alpha class. Newly published meshes took the full path above.
        std::vector<MaterialHandle> mapped(old.materials.size());
        bool bijection = true;
        for (const auto& item : frame.items) {
            auto& dest = mapped[item.materialIndex];
            if (dest && dest != item.material) { bijection = false; break; }
            dest = item.material;
        }
        if (bijection) {
            ResourceIndices table;
            for (std::size_t i = 0; i < mapped.size(); ++i) {
                if (addMaterial(frame, table, mapped[i], resources) != i) {
                    bijection = false;
                    break;
                }
                opacityChanged |= frame.materials[i].second.isBlended() != old.materials[i].second.isBlended();
            }
            bijection = bijection && frame.materialGroups == old.materialGroups;
        }
        if (bijection) {
            // The layout holds as long as only what textures and buffers contain is new.
            compatible &= !materialsChanged && frame.materialVersions == old.materialVersions;
            materialsChanged = false;
        } else {
            materialsChanged = true;
            frame.materials.clear();
            frame.materialNames.clear();
            frame.materialGroups.clear();
            frame.materialVersions.clear();
            frame.textures.clear();
            frame.textureVersions.clear();
            frame.textureDeltas.clear();
            frame.buffers.clear();
        }
    }
    using Clock = std::chrono::steady_clock;
    auto start = stats ? Clock::now() : Clock::time_point{};
    if (materialsChanged) {
        // The full extractor numbers materials by first use in entity/range order.
        std::vector<std::uint32_t> order(frame.items.size());
        std::iota(order.begin(), order.end(), 0u);
        std::sort(order.begin(), order.end(), [&](auto a, auto b) {
            const auto& x = frame.items[a];
            const auto& y = frame.items[b];
            return std::pair{x.entity.slot, x.part} < std::pair{y.entity.slot, y.part};
        });
        if (stats) stats->sortMs += std::chrono::duration<double, std::milli>(Clock::now() - start).count();
        ResourceIndices indices;
        for (auto i : order) {
            auto& item = ItemWriter{frame.items}[i];
            item.materialIndex = addMaterial(frame, indices, item.material, resources);
        }
        if (stats) start = Clock::now();
    }
    if (materialsChanged || opacityChanged) {
        const auto blended = [&](const DrawItem& i) {
            return i.tint.a < 1 || frame.materials[i.materialIndex].second.isBlended();
        };
        const auto byDepth = blendOrder(frame);
        (void)reorder(frame.items, 0, frame.canvasBegin, [&](const DrawItem& a, const DrawItem& b) {
            if (blended(a) != blended(b)) return !blended(a);
            if (blended(a)) return byDepth(a, b);
            return opaqueKey(frame, a) < opaqueKey(frame, b);
        });
        frame.blendedBegin = std::uint32_t(std::find_if(frame.items.begin(), frame.items.begin() + frame.canvasBegin,
                                                        blended) - frame.items.begin());
    } else {
        frame.batches = old.batches;
        // Most camera and object motion leaves the depth order as it was, and with it every layout.
        if (blendChanged)
            if (auto from = reorderBlended(frame); !from.empty()) frame.reordered.push_back({frame.blendedBegin, std::move(from)});
    }
    if (canvasChanged) {
        auto from = reorder(frame.items, frame.canvasBegin, std::uint32_t(frame.items.size()), [](const DrawItem& a, const DrawItem& b) { return canvasKey(a) < canvasKey(b); });
        if (!from.empty()) frame.reordered.push_back({frame.canvasBegin, std::move(from)});
    }
    if (stats) {
        stats->rebuiltItems = rebuilt;
        stats->sortMs += std::chrono::duration<double, std::milli>(Clock::now() - start).count();
    }
    if (materialsChanged || opacityChanged) assignPicksAndBatches(frame);
    if (materialsChanged || opacityChanged) {
        frame.changedItems.clear();
        frame.reordered.clear();
        return true;
    }
    frame.changesFrom = old.snapshot;
    if (compatible && frame.reordered.empty()) frame.batchLayout = old.batchLayout;
    for (const auto& [first, from] : frame.reordered) {
        std::vector<std::uint32_t> now(from.size());
        for (std::uint32_t i = 0; i < from.size(); ++i) now[from[i] - first] = first + i;
        for (auto& item : frame.changedItems) if (item >= first && item - first < now.size()) item = now[item - first];
    }
    return true;
}

void markJumps(Frame& frame, Motion* motion) {
    if (!motion || !motion->anyJumped()) return;
    frame.cut = motion->cameraJumped();
    for (std::uint32_t i = 0; i < frame.items.size(); ++i)
        if (motion->jumped(frame.items[i].entity)) frame.jumps.push_back(i);
    motion->clearJumps();
}

Result<std::shared_ptr<const Frame>> extractImpl(World& world, const Resources& resources, std::uint64_t frameNumber,
                                                 ExtractionStats* stats, const Frame* old, std::uint64_t tick = 0,
                                                 bool verifyResources = false, const Between& between = {}) {
    if (stats) *stats = {};
    if (world.locked()) return Error{ErrorCode::Locked, "frame", "extract between steps, not while the world is borrowed"};
    for (auto name : {"core.MeshInstance", "core.Light", "core.Lens"})
        if (!world.hasComponentName(name)) return Error{ErrorCode::MissingComponent, "frame", std::string(name) + " is not installed"};
    using Clock = std::chrono::steady_clock;
    const auto start = [&] { return stats ? Clock::now() : Clock::time_point{}; };
    const auto elapsedMs = [](Clock::time_point since) {
        return std::chrono::duration<double, std::milli>(Clock::now() - since).count();
    };
    const auto transformsStart = start();
    world.updateTransforms();
    if (stats) stats->transformsMs = elapsedMs(transformsStart);
    auto frame = std::make_shared<Frame>();
    static std::atomic<std::uint64_t> sequence{1};
    frame->snapshot = sequence.fetch_add(1, std::memory_order_relaxed);
    frame->batchLayout = frame->snapshot;
    frame->store = resources.id();
    frame->uniforms = resources.sharedUniforms();
    frame->key = {world.id(), frameNumber, tick};
    auto affine = [&](EntityHandle h) { return between.transform(world, h); };
    auto sorted = [&](const char* name) {
        std::vector<EntityHandle> handles;
        for (auto h : world.pool(*world.typeNamed(name))->handles()) handles.push_back(h);
        const auto handlesStart = start();
        std::sort(handles.begin(), handles.end(), [](EntityHandle a, EntityHandle b) { return a.slot < b.slot; });
        if (stats) stats->sortMs += elapsedMs(handlesStart);
        return handles;
    };
    for (auto h : sorted("core.Lens")) {
        const auto m = affine(h);
        if (!m) continue;
        frame->views.push_back({h, *m, *world.find<Lens>(h)});
        if (between.motion) between.motion->lens(h, between.alpha, frame->views.back().lens);
    }
    const auto viewsStart = start();
    std::stable_sort(frame->views.begin(), frame->views.end(),
                     [](const ViewItem& a, const ViewItem& b) { return a.lens.order < b.lens.order; });
    if (stats) stats->sortMs += elapsedMs(viewsStart);
    for (auto h : sorted("core.Light")) {
        const auto m = affine(h);
        if (!m) continue;
        auto direction = m->direction({0, 0, -1});
        const float l = base::length(direction);
        frame->lights.push_back({h, *world.find<Light>(h), m->origin, l > 0 ? direction * (1 / l) : Vec3{0, 0, -1}});
    }

    if (old && old->skipped.empty()) {
        if (refreshItems(*frame, *old, world, resources, stats, verifyResources, between)) {
            markJumps(*frame, between.motion);
            return std::shared_ptr<const Frame>(std::move(frame));
        }
        frame->items = DrawItems{};
        frame->poses.clear();
        frame->changedItems.clear();
        frame->meshes.clear();
        frame->meshSources.clear();
        frame->materials.clear();
        frame->materialNames.clear();
        frame->materialGroups.clear();
        frame->materialVersions.clear();
        frame->textures.clear();
        frame->textureVersions.clear();
        frame->textureDeltas.clear();
        frame->buffers.clear();
    }
    ResourceIndices materialIndex, meshIndex;
    std::map<const MeshData*, std::uint32_t> geometry;
    std::vector<DrawItem> opaque, blended, canvas;
    auto handles = sorted("core.MeshInstance");
    const auto canvasType = world.typeNamed("core.Canvas");
    const auto canvasCount = canvasType ? world.pool(*canvasType)->handles().size() : 0;
    canvas.reserve(std::min(handles.size(), canvasCount));
    opaque.reserve(handles.size() - std::min(handles.size(), canvasCount));
    for (auto h : handles) {
        const auto& instance = *world.find<MeshInstance>(h);
        if (auto error = validate(instance, resources)) {
            frame->skipped.push_back({h, *error});
            continue;
        }
        auto data = resources.share(instance.mesh);
        const auto posed = between.pose(world, h, *data);
        if (posed)
            if (auto error = fits(*posed.data, *data)) {
                frame->skipped.push_back({h, *error});
                continue;
            }
        const auto m = affine(standsAt(h, posed, *data));
        if (!m) {
            frame->skipped.push_back({h, Error{ErrorCode::MissingComponent, "core.Transform", "instance has no transform"}});
            continue;
        }
        const auto meshKey = std::pair{instance.mesh.slot, instance.mesh.generation};
        auto [meshIt, newMesh] = meshIndex.try_emplace(meshKey, std::uint32_t(frame->meshes.size()));
        if (newMesh) {
            frame->meshes.emplace_back(instance.mesh, resources.name(instance.mesh));
            frame->meshSources.push_back({resources.version(instance.mesh), data, resources.meshDeltas(instance.mesh)});
        }
        const auto first = geometry.try_emplace(data.get(), meshIt->second).first->second;
        if (data->bends()) frame->poses.push_back({posed, h, meshIt->second});
        const auto parts = resources.rangeBounds(instance.mesh).size();
        for (std::size_t part = 0; part < parts; ++part) {
            const auto range = data->submeshes.empty() ? Submesh{0, std::uint32_t(data->indices.size()), 0} : data->submeshes[part];
            const auto material = instance.materials[range.slot];
            DrawItem item;
            item.entity = h;
            item.mesh = instance.mesh;
            item.meshVersion = resources.version(instance.mesh);
            item.meshIndex = meshIt->second;
            item.geometry = first;
            item.data = data;
            item.slot = range.slot;
            item.part = std::uint32_t(part);
            item.pose = data->bends() ? std::uint32_t(frame->poses.size()) : 0;
            item.first = range.first;
            item.count = range.count;
            item.material = material;
            item.materialIndex = addMaterial(*frame, materialIndex, material, resources);
            item.world = *m;
            item.tint = instance.tint;
            item.layers = instance.layers;
            item.castShadows = instance.castShadows;
            item.pickable = instance.pickable;
            item.params = instance.params;
            if (const auto* c = world.find<Canvas>(h)) {
                item.canvas = true;
                item.layer = c->layer;
                item.order = c->order;
                item.hasScissor = c->clip;
                item.scissor = c->scissor;
            }
            const auto& matData = frame->materials[item.materialIndex].second;
            item.bounds = boundsOf(resources, item, &posed, matData.displacementBounds);
            const bool blend = matData.isBlended() || instance.tint.a < 1;
            (item.canvas ? canvas : blend ? blended : opaque).push_back(std::move(item));
        }
    }
    // Opaque: group draws that can go together; ties by entity slot so the order never depends on pools.
    const auto itemsStart = start();
    std::sort(opaque.begin(), opaque.end(), [&](const DrawItem& a, const DrawItem& b) {
        return opaqueKey(*frame, a) < opaqueKey(*frame, b);
    });
    // Blended: back to front from the first view.
    std::sort(blended.begin(), blended.end(), blendOrder(*frame));
    std::stable_sort(canvas.begin(), canvas.end(), [](const DrawItem& a, const DrawItem& b) {
        return canvasKey(a) < canvasKey(b);
    });
    if (stats) stats->sortMs += elapsedMs(itemsStart);
    frame->blendedBegin = std::uint32_t(opaque.size());
    frame->canvasBegin = std::uint32_t(opaque.size() + blended.size());
    const ItemWriter items{frame->items};
    for (auto* part : {&opaque, &blended, &canvas})
        for (auto& item : *part) items.add(std::move(item));
    assignPicksAndBatches(*frame);
    if (stats) stats->rebuiltItems = frame->items.size();
    markJumps(*frame, between.motion);
    return std::shared_ptr<const Frame>(std::move(frame));
}
}

Result<std::shared_ptr<const Frame>> extract(World& world, const Resources& resources, std::uint64_t frameNumber,
                                             ExtractionStats* stats) {
    return extractImpl(world, resources, frameNumber, stats, nullptr);
}

Result<std::shared_ptr<const Frame>> FrameExtractor::extract(World& world, const Resources& resources,
                                                             std::uint64_t number, ExtractionStats* stats, std::uint64_t tick,
                                                             Motion* motion, float alpha) {
    const bool reuse = previous_ && previous_->key.world == world.id() &&
                       instances_ == world.count<MeshInstance>() && previous_->store == resources.id();
    auto result = extractImpl(world, resources, number, stats, reuse ? previous_.get() : nullptr, tick,
                              revision_ != resources.revision(), {motion, alpha});
    if (auto* frame = std::get_if<std::shared_ptr<const Frame>>(&result)) {
        previous_ = *frame;
        instances_ = world.count<MeshInstance>();
        revision_ = resources.revision();
    }
    return result;
}

Status resolve(const Hit& hit, const World& world, const Resources& resources) {
    auto expired = [&](std::string why) {
        return Error{ErrorCode::Expired, "frame." + std::to_string(hit.frame.frame),
                     "hit on entity slot " + std::to_string(hit.entity.slot) + " " + why};
    };
    if (hit.frame.world != world.id()) return expired("belongs to another world");
    if (hit.store != resources.id()) return expired("belongs to another resource store");
    if (world.check(hit.entity)) return expired("names an entity that was destroyed or replaced");
    const auto* instance = world.find<MeshInstance>(hit.entity);
    if (!instance) return expired("names an entity that no longer draws a mesh");
    if (!(instance->mesh == hit.mesh)) return expired("names an entity that now draws another mesh");
    if (resources.version(hit.mesh) != hit.meshVersion) return expired("names a mesh that changed after the frame");
    if (!(instance->materials[hit.slot] == hit.material)) return expired("names a material slot that changed after the frame");
    return {};
}
}
