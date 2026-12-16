#include <haniya/render/Frame.hpp>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <map>
#include <tuple>

namespace haniya::render {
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
    if (v.lens.orthographic) {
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
    const float stretch = v.lens.orthographic ? 1.f : base::length(direction);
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
    float best = std::numeric_limits<float>::infinity();
    std::uint32_t triangleIndex = 0;
    for (std::uint32_t i = item.first; i < item.first + item.count; i += 3) {
        const float t = triangle(o, d, mesh.positions[mesh.indices[i]], mesh.positions[mesh.indices[i + 1]],
                                 mesh.positions[mesh.indices[i + 2]]);
        if (t >= ray.near && t <= ray.far && t < best) {
            best = t;
            triangleIndex = i;
        }
    }
    if (!std::isfinite(best)) return {};
    Hit hit;
    hit.frame = frame.key;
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
    std::vector<Hit> top;
    for (const auto& item : items)
        if (auto hit = hitItem(*this, item, *ray)) (item.canvas ? top : hits).push_back(std::move(*hit));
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

Result<std::shared_ptr<const Frame>> extract(World& world, const Resources& resources, std::uint64_t frameNumber,
                                             ExtractionStats* stats) {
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
    frame->key = {world.id(), frameNumber, 0};
    auto affine = [&](EntityHandle h) -> std::optional<Affine> {
        auto m = world.worldTransform(h);
        if (auto* a = std::get_if<Affine>(&m)) return *a;
        return std::nullopt;
    };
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

    std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint32_t> materialIndex, meshIndex;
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
        const auto m = affine(h);
        if (!m) {
            frame->skipped.push_back({h, Error{ErrorCode::MissingComponent, "core.Transform", "instance has no transform"}});
            continue;
        }
        auto data = resources.share(instance.mesh);
        const auto meshKey = std::pair{instance.mesh.slot, instance.mesh.generation};
        auto [meshIt, newMesh] = meshIndex.try_emplace(meshKey, std::uint32_t(frame->meshes.size()));
        if (newMesh) frame->meshes.emplace_back(instance.mesh, resources.name(instance.mesh));
        const auto bounds = resources.rangeBounds(instance.mesh);
        for (std::size_t part = 0; part < bounds.size(); ++part) {
            const auto range = data->submeshes.empty() ? Submesh{0, std::uint32_t(data->indices.size()), 0} : data->submeshes[part];
            const auto material = instance.materials[range.slot];
            auto [it, inserted] = materialIndex.try_emplace(std::pair{material.slot, material.generation}, std::uint32_t(frame->materials.size()));
            if (inserted) {
                const auto& materialData = *resources.material(material);
                frame->materials.emplace_back(material, materialData);
                frame->materialNames.push_back(resources.name(material));
                for (auto texture : {materialData.baseTexture, materialData.normalTexture}) {
                    if (!texture) continue;
                    const bool listed = std::any_of(frame->textures.begin(), frame->textures.end(),
                                                    [&](const auto& t) { return t.first == texture; });
                    if (!listed)
                        if (auto shared = resources.share(texture)) frame->textures.emplace_back(texture, std::move(shared));
                }
            }
            DrawItem item;
            item.entity = h;
            item.mesh = instance.mesh;
            item.meshVersion = resources.version(instance.mesh);
            item.meshIndex = meshIt->second;
            item.data = data;
            item.slot = range.slot;
            item.first = range.first;
            item.count = range.count;
            item.material = material;
            item.materialIndex = it->second;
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
            }
            item.bounds = transformBounds(bounds[part], *m);
            const bool blend = frame->materials[it->second].second.alpha == AlphaMode::Blend || instance.tint.a < 1;
            (item.canvas ? canvas : blend ? blended : opaque).push_back(std::move(item));
        }
    }
    // Opaque: group identical draws; ties by entity slot so the order never depends on pools.
    auto batchKey = [](const DrawItem& i) {
        return std::tuple{i.materialIndex, i.mesh.slot, i.mesh.generation, i.meshVersion, i.first, i.count};
    };
    const auto itemsStart = start();
    std::sort(opaque.begin(), opaque.end(), [&](const DrawItem& a, const DrawItem& b) {
        return std::tuple_cat(batchKey(a), std::tuple{a.entity.slot}) < std::tuple_cat(batchKey(b), std::tuple{b.entity.slot});
    });
    // Blended: back to front from the first view.
    const Vec3 eye = frame->views.empty() ? Vec3{} : frame->views.front().world.origin;
    auto depth = [&](const DrawItem& i) {
        const auto c = (i.bounds.low + i.bounds.high) * .5f - eye;
        return base::dot(c, c);
    };
    std::sort(blended.begin(), blended.end(), [&](const DrawItem& a, const DrawItem& b) {
        const float da = depth(a), db = depth(b);
        return da != db ? da > db : std::pair{a.entity.slot, a.slot} < std::pair{b.entity.slot, b.slot};
    });
    std::stable_sort(canvas.begin(), canvas.end(), [](const DrawItem& a, const DrawItem& b) {
        return std::tuple{a.layer, a.order, a.entity.slot, a.slot} < std::tuple{b.layer, b.order, b.entity.slot, b.slot};
    });
    if (stats) stats->sortMs += elapsedMs(itemsStart);
    frame->blendedBegin = std::uint32_t(opaque.size());
    frame->canvasBegin = std::uint32_t(opaque.size() + blended.size());
    if (!frame->canvasBegin) {
        frame->items = std::move(canvas);
    } else {
        frame->items = std::move(opaque);
        frame->items.reserve(frame->items.size() + blended.size() + canvas.size());
        for (auto& i : blended) frame->items.push_back(std::move(i));
        for (auto& i : canvas) frame->items.push_back(std::move(i));
    }
    for (std::uint32_t i = 0; i < frame->items.size(); ++i) {
        auto& item = frame->items[i];
        item.pick = item.pickable ? i + 1 : 0;
        if (i < frame->blendedBegin) {
            if (frame->batches.empty() || batchKey(frame->items[frame->batches.back().begin]) != batchKey(item))
                frame->batches.push_back({i, i + 1});
            else
                frame->batches.back().end = i + 1;
        }
    }
    if (stats) stats->rebuiltItems = frame->items.size();
    return std::shared_ptr<const Frame>(std::move(frame));
}

Status resolve(const Hit& hit, const World& world, const Resources& resources) {
    auto expired = [&](std::string why) {
        return Error{ErrorCode::Expired, "frame." + std::to_string(hit.frame.frame),
                     "hit on entity slot " + std::to_string(hit.entity.slot) + " " + why};
    };
    if (hit.frame.world != world.id()) return expired("belongs to another world");
    if (world.check(hit.entity)) return expired("names an entity that was destroyed or replaced");
    const auto* instance = world.find<MeshInstance>(hit.entity);
    if (!instance) return expired("names an entity that no longer draws a mesh");
    if (!(instance->mesh == hit.mesh)) return expired("names an entity that now draws another mesh");
    if (resources.version(hit.mesh) != hit.meshVersion) return expired("names a mesh that changed after the frame");
    if (!(instance->materials[hit.slot] == hit.material)) return expired("names a material slot that changed after the frame");
    return {};
}
}
