#include "CustomPasses.hpp"
#include "RendererInternal.hpp"

#include <haniya/render/ViewOrder.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstring>
#include <map>
#include <tuple>
#include <unordered_map>

namespace haniya::renderer {
using render::DrawItem;
using render::Frame;
using namespace detail;

namespace {
// Only fold the canonical label quads. Hand-authored distance fields with arbitrary
// topology, vertex colours or normals continue through the ordinary mesh path.
bool glyphRun(const Frame& frame, const DrawItem& item) {
    if (!item.canvas || !frame.materials[item.materialIndex].second.distanceField) return false;
    const auto& m = *item.data;
    if (!m.layout.empty()) return false;
    if (item.first || !item.count || item.count != m.indices.size() || item.count % 6 ||
        m.positions.size() != item.count / 6 * 4 || m.uvs.size() != m.positions.size() ||
        m.normals.size() != m.positions.size() || !m.colors.empty()) return false;
    for (std::uint32_t i = 0; i < item.count; i += 6) {
        const auto v = i / 6 * 4;
        const std::array indices{v, v + 1, v + 2, v, v + 2, v + 3};
        if (!std::equal(indices.begin(), indices.end(), m.indices.begin() + i)) return false;
        const auto a = m.positions[v], b = m.positions[v + 2];
        const auto u = m.uvs[v], t = m.uvs[v + 2];
        if (a.z != 0 || b.z != 0 || m.positions[v + 1] != render::Vec3{b.x, a.y, 0} ||
            m.positions[v + 3] != render::Vec3{a.x, b.y, 0} ||
            m.uvs[v + 1] != render::Vec2{t.x, u.y} || m.uvs[v + 3] != render::Vec2{u.x, t.y}) return false;
        for (auto j = v; j < v + 4; ++j)
            if (m.normals[j] != render::Vec3{0, 0, 1}) return false;
    }
    return true;
}
}

// ---------------------------------------------------------------------------------------------
// Materials

Materials::Materials(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
Materials::~Materials() = default;

namespace {
// Check the actual OpEntryPoint as well as the label: swapped modules can have valid SPIR-V headers.
bool matchesEntry(const gpu::CompiledEntry& entry) {
    const auto& words = entry.spirv;
    if (words.size() < 5 || words[0] != 0x07230203u)
        return false;
    const unsigned model = entry.stage == gpu::Stage::Vertex ? 0 : entry.stage == gpu::Stage::Fragment ? 4 : 5;
    bool found = false;
    for (std::size_t i = 5; i < words.size();) {
        const auto count = words[i] >> 16;
        if (!count || count > words.size() - i)
            return false;
        if ((words[i] & 0xffff) == 15 && count >= 4 && words[i + 1] == model &&
            (count - 3) * sizeof(std::uint32_t) > entry.name.size() &&
            std::memcmp(&words[i + 3], entry.name.c_str(), entry.name.size() + 1) == 0)
            found = true;
        i += count;
    }
    return found;
}

Status validateModule(const std::string& path, const gpu::CompiledShader& shader, const std::vector<gpu::EntryPoint>& required) {
    for (const auto& point : required) {
        const auto* entry = shader.find(point.name);
        if (!entry)
            return Error{ErrorCode::InvalidValue, path + "." + point.name, "missing shader variant"};
        if (entry->stage != point.stage || !matchesEntry(*entry))
            return Error{ErrorCode::InvalidValue, path + "." + point.name, "invalid SPIR-V or mismatched entry point/stage"};
    }
    if (shader.entries.size() != required.size())
        return Error{ErrorCode::InvalidValue, path, "unexpected or duplicate shader variant"};
    return {};
}
}

Status Materials::Impl::validate() const {
    auto standard = entries.find("");
    if (standard == entries.end())
        return Error{ErrorCode::InvalidValue, "shader.standard", "missing standard material"};
    if (auto error = validateModule("shader.standard", standard->second.shader, detail::standardPoints))
        return error;
    for (const auto& [name, material] : entries)
        if (!name.empty())
            if (auto error = validateModule("shader." + name, material.shader, material.requiredPoints))
                return error;
    if (auto error = validateModule("shader.culling", cull, detail::cullPoints))
        return error;
    if (auto error = validateModule("shader.clusters", clusters, detail::clusterPoints))
        return error;
    if (auto error = validateModule("shader.ibl", ibl, detail::iblPoints))
        return error;
    return validateModule("shader.atmosphere", atmosphere, detail::atmospherePoints);
}

Result<std::unique_ptr<Materials>> Materials::Impl::load(std::unique_ptr<Impl> impl) {
    if (auto error = impl->validate())
        return *error;
    return std::unique_ptr<Materials>(new Materials(std::move(impl)));
}

bool Materials::hasEffect(std::string_view name) const {
    return impl_->effects.contains(name);
}

bool Materials::has(std::string_view name) const {
    return !name.empty() && impl_->entries.contains(name);
}

std::size_t Materials::compilations() const {
    return impl_->compilations;
}

// ---------------------------------------------------------------------------------------------
// Renderer

namespace {
render::Vec3 normalized(render::Vec3 v) {
    const float length = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
    return length > 0 ? render::Vec3{v.x / length, v.y / length, v.z / length} : render::Vec3{0, 0, -1};
}
float dotOf(render::Vec3 a, render::Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
render::Vec3 crossOf(render::Vec3 a, render::Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }

// One cascade: an orthographic box along the light that holds the bounding sphere of the view
// slice [near, far], snapped to whole texels so it does not shimmer as the camera moves, and
// stretched towards the light to keep every caster in front of it.
CascadeGpu fitCascade(const render::ViewItem& view, float aspect, float near, float far, render::Vec3 forward, const render::Bounds* casters,
                      std::uint32_t size) {
    std::array<render::Vec3, 8> corners;
    for (int k = 0; k < 8; ++k) {
        const float d = k < 4 ? near : far;
        float hh, hw;
        if (view.lens.orthographic) {
            hh = view.lens.height * .5f;
            hw = hh * aspect;
        } else {
            hh = d * std::tan(view.lens.fovY * .5f);
            hw = hh * aspect;
        }
        corners[k] = view.world.point({k & 1 ? hw : -hw, k & 2 ? hh : -hh, -d});
    }
    render::Vec3 center{};
    for (const auto& c : corners)
        center = center + c * (1.0f / 8);
    float radius = 0;
    for (const auto& c : corners) {
        const auto d = c - center;
        radius = std::max(radius, std::sqrt(dotOf(d, d)));
    }
    radius = std::ceil(radius * 16) / 16;
    forward = normalized(forward);
    const render::Vec3 hint = std::abs(forward.y) < .99f ? render::Vec3{0, 1, 0} : render::Vec3{1, 0, 0};
    const auto right = normalized(crossOf(forward, hint));
    const auto up = crossOf(right, forward);
    const float texel = 2 * radius / static_cast<float>(size);
    const float cx = std::floor(dotOf(center, right) / texel) * texel, cy = std::floor(dotOf(center, up) / texel) * texel;
    const float cz = dotOf(center, forward);
    float nearest = -radius;
    if (casters)
        for (int k = 0; k < 8; ++k) {
            const render::Vec3 p{k & 1 ? casters->high.x : casters->low.x, k & 2 ? casters->high.y : casters->low.y,
                                 k & 4 ? casters->high.z : casters->low.z};
            nearest = std::min(nearest, dotOf(p, forward) - cz);
        }
    const float depth = radius - nearest;
    CascadeGpu c{};
    const float rows[4][4] = {{right.x / radius, right.y / radius, right.z / radius, -cx / radius},
                              {up.x / radius, up.y / radius, up.z / radius, -cy / radius},
                              {forward.x / depth, forward.y / depth, forward.z / depth, (-cz - nearest) / depth},
                              {0, 0, 0, 1}};
    std::memcpy(c.rows, rows, sizeof rows);
    c.info[0] = texel;
    c.info[1] = radius;
    return c;
}

// The lens viewport in pixels, rounded like the CPU pick expects, clipped to the target.
Rect pixels(const render::Lens& lens, std::uint32_t w, std::uint32_t h) {
    const auto& v = lens.viewport;
    long x = std::lround(v[0] * static_cast<float>(w)), y = std::lround(v[1] * static_cast<float>(h));
    long width = std::lround(v[2] * static_cast<float>(w)), height = std::lround(v[3] * static_cast<float>(h));
    const long right = std::min<long>(x + width, w), bottom = std::min<long>(y + height, h);
    x = std::max<long>(x, 0);
    y = std::max<long>(y, 0);
    if (right <= x || bottom <= y)
        return {};
    return {static_cast<std::int32_t>(x), static_cast<std::int32_t>(y), static_cast<std::uint32_t>(right - x),
            static_cast<std::uint32_t>(bottom - y)};
}

// Rows of projection * view for Vulkan clip space (depth 0..1, +y up before the flipped viewport).
void viewRows(const render::ViewItem& view, float aspect, float out[4][4]) {
    const auto& lens = view.lens;
    const float n = lens.nearPlane, f = lens.farPlane;
    float p[4][4]{};
    if (lens.orthographic) {
        const float hh = lens.height * .5f, hw = hh * aspect;
        p[0][0] = 1 / hw;
        p[1][1] = 1 / hh;
        p[2][2] = 1 / (n - f);
        p[2][3] = n / (n - f);
        p[3][3] = 1;
    } else {
        const float t = 1 / std::tan(lens.fovY * .5f);
        p[0][0] = t / aspect;
        p[1][1] = t;
        p[2][2] = f / (n - f);
        p[2][3] = n * f / (n - f);
        p[3][2] = -1;
    }
    const auto inv = view.world.inverse().value_or(render::Affine{});
    const float v[4][4] = {{inv.axis[0].x, inv.axis[1].x, inv.axis[2].x, inv.origin.x},
                           {inv.axis[0].y, inv.axis[1].y, inv.axis[2].y, inv.origin.y},
                           {inv.axis[0].z, inv.axis[1].z, inv.axis[2].z, inv.origin.z},
                           {0, 0, 0, 1}};
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c) {
            float sum = 0;
            for (int k = 0; k < 4; ++k)
                sum += p[r][k] * v[k][c];
            out[r][c] = sum;
        }
}

Instance instanceOf(const DrawItem& item) {
    Instance o{};
    const auto& w = item.world;
    for (int r = 0; r < 3; ++r) {
        const float* axis0 = &w.axis[0].x;
        const float* axis1 = &w.axis[1].x;
        const float* axis2 = &w.axis[2].x;
        const float* origin = &w.origin.x;
        o.rows[r][0] = axis0[r];
        o.rows[r][1] = axis1[r];
        o.rows[r][2] = axis2[r];
        o.rows[r][3] = origin[r];
    }
    // Normals use the inverse transpose: its rows are the columns of the inverse.
    if (auto inv = w.inverse())
        for (int r = 0; r < 3; ++r) {
            o.normals[r][0] = inv->axis[r].x;
            o.normals[r][1] = inv->axis[r].y;
            o.normals[r][2] = inv->axis[r].z;
        }
    else
        for (int r = 0; r < 3; ++r)
            o.normals[r][r] = 1;
    const float tint[4] = {item.tint.r, item.tint.g, item.tint.b, item.tint.a};
    std::copy(tint, tint + 4, o.tint);
    std::copy(item.params.begin(), item.params.end(), o.params);
    const float low[4] = {item.bounds.low.x, item.bounds.low.y, item.bounds.low.z, 0};
    const float high[4] = {item.bounds.high.x, item.bounds.high.y, item.bounds.high.z, 0};
    std::copy(low, low + 4, o.low);
    std::copy(high, high + 4, o.high);
    return o;
}

// Clip-space planes (x, y, z) . p + w >= 0 of a view: left, right, bottom, top, near (z >= 0), far.
void planesOf(const float m[4][4], float out[6][4]) {
    for (int c = 0; c < 4; ++c) {
        out[0][c] = m[3][c] + m[0][c];
        out[1][c] = m[3][c] - m[0][c];
        out[2][c] = m[3][c] + m[1][c];
        out[3][c] = m[3][c] - m[1][c];
        out[4][c] = m[2][c];
        out[5][c] = m[3][c] - m[2][c];
    }
}

bool colourTarget(gpu::Format f) {
    using gpu::Format;
    return f == Format::RGBA8Unorm || f == Format::BGRA8Unorm || f == Format::RGBA8Srgb || f == Format::BGRA8Srgb ||
           f == Format::RGBA16Float || f == Format::RGBA32Float;
}
}

Renderer::Impl::Impl(gpu::Device& d) : device(&d), poolStorage(std::make_unique<detail::TexturePool>(d)) {}

Renderer::Impl::~Impl() {
    for (auto& [key, p] : pipelines)
        device->destroy(p);
    for (auto p : cullers)
        if (p)
            device->destroy(p);
    if (clusterer)
        device->destroy(clusterer);
    for (auto& [key, p] : effectPipelines)
        device->destroy(p);
    for (auto& [key, p] : skyPipelines)
        device->destroy(p);
    if (sampler)
        device->destroy(sampler);
    if (depth)
        device->destroy(depth);
    if (scene)
        device->destroy(scene);
}

Result<std::uint32_t> Renderer::Impl::linearSampler() {
    if (!sampler) {
        HANIYA_TRY(created, device->createSampler({gpu::Filter::Linear, gpu::Filter::Linear, gpu::AddressMode::Clamp, 1.0f, "effect sampler"}));
        sampler = created;
        samplerSlot = std::get<std::uint32_t>(device->bindless(sampler));
    }
    return samplerSlot;
}

Result<gpu::PipelineHandle> Renderer::Impl::clusterPipeline() {
    if (!clusterer) {
        const auto* entry = materials->clusters.find("clusterMain");
        HANIYA_TRY(p, device->createPipeline(gpu::ComputePipelineDesc{{entry->spirv, entry->name}, sizeof(ClusterConstants), "cluster lights"}));
        clusterer = p;
    }
    return clusterer;
}

Result<std::array<gpu::PipelineHandle, 3>> Renderer::Impl::cullPipelines() {
    static constexpr const char* names[3] = {"flagMain", "scanMain", "scatterMain"};
    for (int i = 0; i < 3; ++i)
        if (!cullers[i]) {
            const auto* entry = materials->cull.find(names[i]);
            gpu::ComputePipelineDesc d{{entry->spirv, entry->name}, sizeof(CullConstants), std::string("culling ") + names[i]};
            HANIYA_TRY(p, device->createPipeline(d));
            cullers[i] = p;
        }
    return cullers;
}

namespace {
Renderer::Impl::SlotKey slotKey(const DrawItem& item) {
    return {item.entity.world, item.entity.slot, item.entity.generation, item.part, item.first, item.count};
}
}

void Renderer::Impl::reconcileSlots(const Frame& frame) {
        if (layout.size() == frame.items.size() && std::equal(layout.begin(), layout.end(), frame.items.begin(),
            [](const SlotKey& key, const DrawItem& item) { return key == slotKey(item); })) return;
        // Only membership and order edits require an index. Reclaim removed slots
        // before assigning new ones so a full replacement need not grow the buffer.
        ++slotLayout;
        std::map<SlotKey, std::uint32_t> old;
        for (std::size_t i = 0; i < layout.size(); ++i) old.emplace(layout[i], orderedSlots[i]);
        layout.resize(frame.items.size());
        orderedSlots.assign(layout.size(), UINT32_MAX);
        for (std::size_t i = 0; i < layout.size(); ++i) {
            layout[i] = slotKey(frame.items[i]);
            if (auto it = old.find(layout[i]); it != old.end()) {
                orderedSlots[i] = it->second;
                old.erase(it);
            }
        }
        for (const auto& entry : old) freeSlots.push_back(entry.second);
        for (auto& slot : orderedSlots) {
            if (slot != UINT32_MAX) continue;
            if (freeSlots.empty()) slot = slotCount++;
            else {
                slot = freeSlots.back();
                freeSlots.pop_back();
            }
        }
    }

Result<std::span<const std::uint32_t>> Renderer::Impl::updateScene(const Frame& frame, gpu::CommandList& list, Stats& stats) {
        if (pendingScene) {
            const auto state = pendingScene->load(std::memory_order_acquire);
            if (state == gpu::SubmissionState::Submitted) {
                pendingScene.reset();
            } else if (state == gpu::SubmissionState::Abandoned || pendingScene != list.submissionState()) {
                // A different open list can still be discarded. Make this one
                // independently correct instead of assuming the earlier copies ran.
                onGpu.clear();
                residentSnapshot = 0;
                pendingScene.reset();
            }
        }
        const bool same = residentSnapshot && residentSnapshot == frame.snapshot;
        const bool delta = residentSnapshot && residentSnapshot == frame.changesFrom;
        residentSnapshot = 0; // After a failed upload retry from the complete snapshot.
        if (!same && !delta) reconcileSlots(frame);
        next.resize(slotCount);

        if (!scene || slotCount > sceneCapacity) {
            const std::uint32_t capacity = std::max({64u, slotCount, sceneCapacity * 2});
            HANIYA_TRY(grown, device->createBuffer({std::uint64_t{capacity} * sizeof(Instance), gpu::Storage | gpu::TransferDestination,
                                                   gpu::Memory::Device, "scene instances"}));
            if (scene)
                list.release(scene);  // earlier lists, submitted first, still read it
            scene = grown;
            sceneSlot = std::get<std::uint32_t>(device->bindless(scene));
            sceneCapacity = capacity;
            onGpu.clear();  // everything is copied again
        }
        list.use(scene);

        // Changed slots, merged into runs across small gaps, staged in one host-visible buffer.
        std::vector<std::pair<std::uint32_t, std::uint32_t>> runs;  // [first, end)
        changedSlots.clear();
        const auto update = [&](std::size_t i) {
            const auto s = orderedSlots[i];
            next[s] = instanceOf(frame.items[i]);
            ++stats.rebuiltInstances;
            if (s >= onGpu.size() || std::memcmp(&onGpu[s], &next[s], sizeof(Instance)) != 0)
                changedSlots.push_back(s);
        };
        if (delta) {
            for (auto i : frame.changedItems) update(i);
        } else if (!same) {
            for (std::size_t i = 0; i < frame.items.size(); ++i) update(i);
        }
        if (!std::is_sorted(changedSlots.begin(), changedSlots.end()))
            std::sort(changedSlots.begin(), changedSlots.end());
        for (auto s : changedSlots) {
            if (!runs.empty() && s - runs.back().second <= 8)
                runs.back().second = s + 1;
            else
                runs.push_back({s, s + 1});
        }
        stats.uploadedInstances = changedSlots.size();
        if (runs.empty()) {
            residentSnapshot = frame.snapshot;
            return std::span<const std::uint32_t>(orderedSlots);
        }
        std::vector<Instance> staged;
        for (auto [first, last] : runs)
            staged.insert(staged.end(), next.begin() + first, next.begin() + last);
        HANIYA_TRY(staging, device->createBuffer({staged.size() * sizeof(Instance), gpu::TransferSource, gpu::Memory::Upload, "scene changes"},
                                                 bytesOf(staged)));
        std::uint64_t offset = 0;
        for (auto [first, last] : runs) {
            const std::uint64_t bytes = std::uint64_t{last - first} * sizeof(Instance);
            list.copyBuffer(staging, offset, scene, std::uint64_t{first} * sizeof(Instance), bytes);
            offset += bytes;
        }
        list.release(staging);
        list.barrier();
        pendingScene = list.submissionState();
        onGpu.resize(slotCount);
        for (auto [first, last] : runs)
            std::copy(next.begin() + first, next.begin() + last, onGpu.begin() + first);
        residentSnapshot = frame.snapshot;
        return std::span<const std::uint32_t>(orderedSlots);
    }

Result<Stats> Renderer::Impl::record(const Frame& frame, gpu::CommandList& list, gpu::TextureHandle target, const Options& options, bool ids) {
        HANIYA_TRY(desc, device->describe(target));
        if (!(desc.usage & gpu::RenderTarget))
            return Error{ErrorCode::InvalidValue, "renderer.target", "texture '" + desc.label + "' is not a render target"};
        if (ids ? desc.format != gpu::Format::R32Uint : !colourTarget(desc.format))
            return Error{ErrorCode::InvalidValue, "renderer.target",
                         ids ? "pick ids need an R32Uint target" : "colour needs an 8-bit, 16-bit or 32-bit float RGBA target"};
        const std::uint32_t width = desc.width, height = desc.height;
        if (!depth || depthWidth != width || depthHeight != height) {
            if (depth)
                device->destroy(depth);
            depth = {};
            HANIYA_TRY(created, device->createTexture({width, height, gpu::Format::D32Float,
                                                       gpu::DepthTarget | gpu::Sampled | gpu::CopySource, "renderer depth"}));
            depth = created;
            depthWidth = width;
            depthHeight = height;
        }

        Stats stats;
        list.timestamp("start");
        auto pushFallback = [&](const std::string& tag) {
            if (std::find(stats.fallbacks.begin(), stats.fallbacks.end(), tag) == stats.fallbacks.end())
                stats.fallbacks.push_back(tag);
        };
        if (!ids)
            for (const auto& [handle, material] : frame.materials) {
                if (material.shader.empty()) continue;
                const auto it = materials->entries.find(material.shader);
                if (it == materials->entries.end() ||
                    (it->second.mode == ShaderMode::Hooks && hasHook(it->second.hooks, ShaderHook::Sky)))
                    pushFallback("shader." + material.shader);
            }
        std::string activeSky, activeFog;
        if (!ids && !options.skyShader.empty()) {
            const auto it = materials->entries.find(options.skyShader);
            if (it != materials->entries.end() && it->second.mode == ShaderMode::Hooks && hasHook(it->second.hooks, ShaderHook::Sky))
                activeSky = options.skyShader;
            else
                pushFallback("shader." + options.skyShader);
        }
        if (!ids && !options.fogShader.empty()) {
            const auto it = materials->entries.find(options.fogShader);
            if (it != materials->entries.end() && it->second.mode == ShaderMode::Hooks &&
                hasHook(it->second.hooks, ShaderHook::Fog) && it->second.extraBytes == 0 && materials->fogCompiler)
                activeFog = options.fogShader;
            else
                pushFallback("shader." + options.fogShader);
        }

        const bool useM2C = !ids && (options.atmosphere.has_value() || !options.pipeline.empty());
        if (useM2C && options.atmosphere)
            if (auto e = AtmosphereState::validate(*options.atmosphere)) return *e;
        const bool hasDefaultSky = !ids && activeSky.empty() && options.atmosphere.has_value() &&
                                   options.atmosphere->sky.mode != SkyMode::None;
        const bool useBuiltinFog = !ids && options.atmosphere.has_value() && options.atmosphere->fog.enabled;

        // Device objects of every item that may be drawn; a missing one means the frame was not prepared.
        std::vector<const GpuDevice::Impl::Object*> meshes(frame.meshes.size());
        for (std::size_t i = 0; i < meshes.size(); ++i) {
            meshes[i] = objects->find(cache->object(frame.meshes[i].first, frame.meshSources[i].version));
            if (!meshes[i] || !meshes[i]->buffer)
                return Error{ErrorCode::StaleHandle, "device", "frame " + std::to_string(frame.key.frame) + " was not prepared"};
        }

        HANIYA_TRY(packed, packMaterials(frame, 0));
        auto& materialData = packed.materials;
        auto& textures = packed.textures;
        // View preparation and command recording interleave. Each split ends one interval
        // and starts the next at the same instant.
        using Clock = std::chrono::steady_clock;
        auto phaseStart = options.measureCpu ? Clock::now() : Clock::time_point{};
        auto finishPhase = [&](double& ms) {
            if (options.measureCpu) {
                const auto now = Clock::now();
                ms += std::chrono::duration<double, std::milli>(now - phaseStart).count();
                phaseStart = now;
            }
        };
        // The resident scene: one instance slot per item, updated by copies recorded in this list.
        HANIYA_TRY(itemSlots, updateScene(frame, list, stats));
        finishPhase(stats.residentMs);
        list.timestamp("resident");

        // What each view draws: records (instance slots) in draw order, grouped into batches that
        // share a mesh range, material and handedness. Layers and pick filtering happen here; the
        // frustum test happens on the GPU.
        auto& works = plans[ids ? 1 : 0];
        std::size_t workCount = 0;
        const bool custom = !activeSky.empty() || !activeFog.empty() || useM2C ||
                            std::any_of(frame.materials.begin(), frame.materials.end(),
                                        [](const auto& m) { return !m.second.shader.empty(); });
        auto acquire = [&](bool canvas, bool shadow, std::uint32_t layers, bool allowReuse,
                           bool offscreen = false, std::size_t offscreenIdx = 0) -> Work& {
            if (works.size() == workCount) works.emplace_back();
            auto& w = works[workCount++];
            const bool reuse = allowReuse && !custom && !offscreen && !w.offscreen && w.layout && w.layout == frame.batchLayout &&
                               w.slots == slotLayout && w.canvas == canvas && w.shadow == shadow && w.layers == layers;
            if (!reuse) {
                w = Work{};
                w.layout = frame.batchLayout;
                w.slots = slotLayout;
                w.layers = layers;
                w.canvas = canvas;
                w.shadow = shadow;
                w.offscreen = offscreen;
                w.offscreenIndex = offscreenIdx;
            }
            return w;
        };
        std::vector<bool> claimedView(frame.views.size(), false);
        if (useM2C)
            for (const auto& p : options.pipeline.passes)
                if (p.kind == PassKind::Graphics && p.renderScene && p.viewIndex) {
                    if (*p.viewIndex >= frame.views.size())
                        return Error{ErrorCode::OutOfRange, "pipeline.pass." + p.name + ".viewIndex", "viewIndex exceeds frame views"};
                    claimedView[*p.viewIndex] = true;
                }
        auto emitViewWork = [&](Work& w, const render::ViewItem& view, bool canvas) {
            const std::uint32_t from = canvas ? frame.canvasBegin : 0;
            const std::uint32_t to = canvas ? static_cast<std::uint32_t>(frame.items.size()) : frame.canvasBegin;
            w.view = &view;
            w.aspect = static_cast<float>(w.rect.width) / static_cast<float>(w.rect.height);
            viewRows(view, w.aspect, w.rows);
            w.eye = view.world.origin;
            if (!w.batches.empty()) return;
            w.records.reserve(std::size_t(to - from) * 4);
            auto visible = [&](const DrawItem& item) { return (item.layers & view.lens.layers) && (!ids || item.pick); };
            auto emit = [&](std::uint32_t i, std::uint32_t end, Kind kind, auto indexOf) {
                while (i < end) {
                    const auto source = indexOf(i++);
                    const auto& item = frame.items[source];
                    if (!visible(item)) continue;
                    const auto first = static_cast<std::uint32_t>(w.records.size() / 4);
                    const bool glyphs = glyphRun(frame, item);
                    auto append = [&](std::uint32_t k) {
                        const auto& current = frame.items[k];
                        if (!glyphs) {
                            w.records.insert(w.records.end(), {itemSlots[k], current.pick, current.materialIndex, 0});
                            return;
                        }
                        const auto& m = *current.data;
                        for (std::size_t v = 0; v < m.positions.size(); v += 4) {
                            const auto a = m.positions[v], b = m.positions[v + 2];
                            const auto u = m.uvs[v], t = m.uvs[v + 2];
                            w.glyphs.push_back({{a.x, a.y, b.x, b.y}, {u.x, u.y, t.x, t.y}});
                            w.records.insert(w.records.end(), {itemSlots[k], current.pick, current.materialIndex,
                                                              std::uint32_t(w.glyphs.size())});
                        }
                    };
                    append(source);
                    while (i < end) {
                        const auto next = indexOf(i);
                        const auto& candidate = frame.items[next];
                        if (!visible(candidate)) break;
                        if (glyphs) {
                            if (item.material != candidate.material || !glyphRun(frame, candidate) ||
                                item.hasScissor != candidate.hasScissor || (item.hasScissor && item.scissor != candidate.scissor) ||
                                (item.world.determinant() < 0) != (candidate.world.determinant() < 0)) break;
                        } else if (!batchable(frame, item, candidate, ids) || glyphRun(frame, candidate)) break;
                        append(next);
                        ++i;
                    }
                    w.batches.push_back({first, static_cast<std::uint32_t>(w.records.size() / 4), glyphs ? 6u : item.count, item.first});
                    w.itemOf.push_back(source);
                    w.kinds.push_back(kind);
                }
            };
            const auto direct = [](std::uint32_t i) { return i; };
            if (canvas) {
                emit(from, to, ids ? Kind::IdsCanvas : Kind::Canvas, direct);
            } else {
                emit(from, frame.blendedBegin, ids ? Kind::Ids : Kind::Opaque, direct);
                const auto kind = ids ? Kind::Ids : Kind::Blended;
                if (render::needsBlendOrder(frame, view)) {
                    const auto order = render::blendOrderForView(frame, view);
                    emit(0, static_cast<std::uint32_t>(order.size()), kind, [&](auto i) { return order[i].index; });
                } else {
                    emit(frame.blendedBegin, to, kind, direct);
                }
            }
        };
        auto plan = [&](bool canvas) {
            for (std::size_t vi = 0; vi < frame.views.size(); ++vi) {
                if (!canvas && claimedView[vi]) continue;
                const auto& view = frame.views[vi];
                const auto rect = pixels(view.lens, width, height);
                if (rect.width == 0 || rect.height == 0) continue;
                auto& w = acquire(canvas, false, view.lens.layers, canvas || !render::needsBlendOrder(frame, view));
                w.rect = rect;
                emitViewWork(w, view, canvas);
            }
        };
        if (options.threeD && (frame.canvasBegin || !activeSky.empty() || hasDefaultSky || !options.pipeline.empty()))
            plan(false);
        std::vector<render::ViewItem> offscreenViews;
        if (useM2C) {
            offscreenViews.reserve(options.pipeline.passes.size());
            for (std::size_t pi = 0; pi < options.pipeline.passes.size(); ++pi) {
                const auto& p = options.pipeline.passes[pi];
                if (p.kind != PassKind::Graphics || !p.renderScene) continue;
                HANIYA_TRY(ext, offscreenPassExtent(*this, frame, options, p, width, height));
                const render::ViewItem* vptr = nullptr;
                if (p.camera) {
                    if (auto e = render::validate(p.camera->lens)) return *e;
                    offscreenViews.push_back({{}, p.camera->world, p.camera->lens});
                    vptr = &offscreenViews.back();
                } else if (p.viewIndex) {
                    vptr = &frame.views[*p.viewIndex];
                } else if (!frame.views.empty()) {
                    vptr = &frame.views[0];
                } else {
                    return Error{ErrorCode::MissingInput, "pipeline.pass." + p.name, "renderScene pass requires a camera or frame view"};
                }
                auto& w = acquire(false, false, vptr->lens.layers, false, true, pi);
                w.rect = {0, 0, ext.first, ext.second};
                emitViewWork(w, *vptr, false);
            }
        }
        if (options.canvas && frame.canvasBegin < frame.items.size())
            plan(true);


        // Cascaded shadows for the first directional light that casts them, fitted to the first 3D
        // view: three cascades side by side in one depth atlas, drawn from the opaque casters.
        std::uint32_t shadowLight = UINT32_MAX;
        std::array<CascadeGpu, cascadeCount> cascades{};
        const Work* mainView = nullptr;
        for (const auto& w : std::span(works).first(workCount))
            if (!w.canvas && !w.offscreen) {
                mainView = &w;
                break;
            }
        if (!ids && options.shadows && mainView && options.shadowSize > 0)
            for (std::size_t i = 0; i < frame.lights.size(); ++i)
                if (frame.lights[i].light.kind == render::LightKind::Directional && frame.lights[i].light.castShadows) {
                    shadowLight = static_cast<std::uint32_t>(i);
                    break;
                }
        if (shadowLight != UINT32_MAX) {
            const auto& view = *mainView->view;
            const float aspect = mainView->aspect;
            std::optional<render::Bounds> casters;
            for (std::uint32_t i = 0; i < frame.blendedBegin; ++i)
                if (frame.items[i].castShadows) {
                    const auto& b = frame.items[i].bounds;
                    if (!casters)
                        casters = b;
                    casters->low = {std::min(casters->low.x, b.low.x), std::min(casters->low.y, b.low.y), std::min(casters->low.z, b.low.z)};
                    casters->high = {std::max(casters->high.x, b.high.x), std::max(casters->high.y, b.high.y), std::max(casters->high.z, b.high.z)};
                }
            const float near = view.lens.nearPlane, far = std::max(near * 1.01f, std::min(view.lens.farPlane, options.shadowDistance));
            float split = near;
            for (std::uint32_t c = 0; c < cascadeCount; ++c) {
                const float t = static_cast<float>(c + 1) / cascadeCount;
                // Practical split: mostly logarithmic, partly uniform.
                const float splitEnd = .75f * near * std::pow(far / near, t) + .25f * (near + (far - near) * t);
                cascades[c] = fitCascade(view, aspect, split, splitEnd, frame.lights[shadowLight].direction, casters ? &*casters : nullptr,
                                         options.shadowSize);
                split = splitEnd;
                auto& w = acquire(false, true, 0, true);
                w.rect = {static_cast<std::int32_t>(c * options.shadowSize), 0, options.shadowSize, options.shadowSize};
                std::memcpy(w.rows, cascades[c].rows, sizeof w.rows);
                if (!w.batches.empty()) continue;
                for (std::uint32_t i = 0; i < frame.blendedBegin;) {
                    const auto& item = frame.items[i];
                    if (!item.castShadows) {
                        ++i;
                        continue;
                    }
                    std::uint32_t j = i + 1;
                    const auto& matI = frame.materials[item.materialIndex].second;
                    const auto& shI = shaderOf(frame, item, Kind::Shadow);
                    const bool mirI = item.world.determinant() < 0;
                    while (j < frame.blendedBegin && frame.items[j].castShadows && frame.items[j].mesh == item.mesh &&
                           frame.items[j].meshVersion == item.meshVersion && frame.items[j].first == item.first &&
                           frame.items[j].count == item.count &&
                           shaderOf(frame, frame.items[j], Kind::Shadow) == shI &&
                           frame.materials[frame.items[j].materialIndex].second.polygonOffset == matI.polygonOffset &&
                           frame.materials[frame.items[j].materialIndex].second.cull == matI.cull &&
                           (!matI.cull || *matI.cull == render::CullMode::None || (frame.items[j].world.determinant() < 0) == mirI))
                        ++j;
                    const auto first = static_cast<std::uint32_t>(w.records.size() / 4);
                    for (std::uint32_t k = i; k < j; ++k)
                        w.records.insert(w.records.end(), {itemSlots[k], frame.items[k].pick, frame.items[k].materialIndex, 0});
                    w.batches.push_back({first, static_cast<std::uint32_t>(w.records.size() / 4), item.count, item.first});
                    w.itemOf.push_back(i);
                    w.kinds.push_back(Kind::Shadow);
                    i = j;
                }
            }
        }

        works.resize(workCount);
        std::vector<std::byte> frameData(sizeof(Header) + frame.lights.size() * sizeof(LightGpu));
        Header header{};
        const float ambient[4] = {options.ambient.x, options.ambient.y, options.ambient.z, options.time};
        std::copy(ambient, ambient + 4, header.ambient);
        header.pad[0] = static_cast<std::uint32_t>(frame.key.tick);
        header.pad[1] = width;
        header.pad[2] = height;
        // Directional lights first, so that shading loops over them and then the cluster's list.
        std::vector<std::uint32_t> lightOrder;
        for (int pass = 0; pass < 2; ++pass)
            for (std::uint32_t i = 0; i < frame.lights.size(); ++i)
                if ((frame.lights[i].light.kind == render::LightKind::Directional) == (pass == 0))
                    lightOrder.push_back(i);
        const auto directionalCount = static_cast<std::uint32_t>(
            std::count_if(frame.lights.begin(), frame.lights.end(), [](const auto& l) { return l.light.kind == render::LightKind::Directional; }));
        header.lightCount = static_cast<std::uint32_t>(frame.lights.size());
        header.directionalCount = directionalCount;
        header.shadowLight = UINT32_MAX;
        for (std::uint32_t k = 0; k < lightOrder.size(); ++k)
            if (lightOrder[k] == shadowLight)
                header.shadowLight = k;
        header.cascades = cascadeCount;
        header.shadowSize = options.shadowSize;
        std::copy(cascades.begin(), cascades.end(), header.cascade);
        if (mainView && mainView->view) {
            header.env.fogSunDir[3] = mainView->view->lens.nearPlane;
            header.env.fogSunColor[3] = mainView->view->lens.farPlane;
            header.env.cameraExtra[0] = mainView->view->lens.orthographic ? 1.0f : 0.0f;
        }
        SkyParamsGpu skyParams{};
        gpu::BufferHandle skyParamsBuf{};
        if (useM2C && options.atmosphere) {
            skyParams = AtmosphereState::resolveSkyParams(*options.atmosphere, frame);
            const auto& f = options.atmosphere->fog;
            header.env.iblFog0[2] = f.enabled ? 1.0f : 0.0f;
            header.env.iblFog0[3] = f.density;
            header.env.fog1[0] = f.start; header.env.fog1[1] = f.end;
            header.env.fog1[2] = f.height; header.env.fog1[3] = f.heightFalloff;
            header.env.fogColor[0] = f.color.x; header.env.fogColor[1] = f.color.y;
            header.env.fogColor[2] = f.color.z; header.env.fogColor[3] = f.sunScatter;
            header.env.fogSunDir[0] = skyParams.sunDir[0]; header.env.fogSunDir[1] = skyParams.sunDir[1]; header.env.fogSunDir[2] = skyParams.sunDir[2];
            header.env.fogSunColor[0] = f.sunColor.x; header.env.fogSunColor[1] = f.sunColor.y; header.env.fogSunColor[2] = f.sunColor.z;
        }
        auto transient = [&](std::span<const std::byte> data, std::uint64_t size, std::uint32_t usage, const char* label) -> Result<gpu::BufferHandle> {
            HANIYA_TRY(b, device->createBuffer({std::max<std::uint64_t>(size, 4), usage, gpu::Memory::Device, label}, data));
            list.use(b);
            list.release(b);
            return b;
        };
        auto slotOf = [&](gpu::BufferHandle b) { return std::get<std::uint32_t>(device->bindless(b)); };
        if (useM2C && options.atmosphere) {
            HANIYA_TRY(spb, transient(std::as_bytes(std::span(&skyParams, 1)), sizeof(skyParams), gpu::Storage, "sky params"));
            skyParamsBuf = spb;
        }
        PassGraph m2cGraph;
        std::vector<GraphTexture> iblReads;
        if (useM2C && options.atmosphere && options.atmosphere->ibl.enabled && !ibl)
            ibl = std::make_unique<IblState>(*device);
        std::memcpy(frameData.data(), &header, sizeof header);
        for (std::size_t i = 0; i < lightOrder.size(); ++i) {
            const auto& l = frame.lights[lightOrder[i]];
            const bool directional = l.light.kind == render::LightKind::Directional;
            const auto v = directional ? l.direction : l.position;
            LightGpu g{{v.x, v.y, v.z, static_cast<float>(static_cast<int>(l.light.kind))},
                       {l.light.color.x * l.light.intensity, l.light.color.y * l.light.intensity, l.light.color.z * l.light.intensity,
                        l.light.range},
                       {l.direction.x, l.direction.y, l.direction.z, std::cos(l.light.outer)},
                       {std::cos(l.light.inner), 0, 0, 0}};
            std::memcpy(frameData.data() + sizeof(Header) + i * sizeof(LightGpu), &g, sizeof g);
        }

        // Per-frame buffers belong to the list, which destroys them once it has run.
        if (!packed.extraBytes.empty()) {
            HANIYA_TRY(extraBuf, transient(packed.extraBytes, packed.extraBytes.size(), gpu::Storage, "frame material uniforms"));
            const auto extraSlot = slotOf(extraBuf);
            for (auto& g : materialData) g.extraBuffer = extraSlot;
        }
        HANIYA_TRY(materialBuffer, transient(bytesOf(materialData), materialData.size() * sizeof(MaterialGpu), gpu::Storage, "frame materials"));
        HANIYA_TRY(frameBuffer, device->createBuffer({std::max<std::uint64_t>(frameData.size(), 4), gpu::Storage | gpu::TransferDestination, gpu::Memory::Device, "frame lights"}));
        list.use(frameBuffer);
        list.release(frameBuffer);
        const std::uint32_t frameBufSlot = slotOf(frameBuffer);
        if (useM2C && options.atmosphere && options.atmosphere->ibl.enabled) {
            HANIYA_TRY(reads, ibl->prepare(m2cGraph, list, *materials, *options.atmosphere, skyParams, skyParamsBuf,
                                           activeSky, options.ambient, frameBufSlot, header.env, stats));
            iblReads = std::move(reads);
            std::memcpy(frameData.data(), &header, sizeof header);
        }
        if (auto up = device->upload(frameBuffer, frameData); std::holds_alternative<Error>(up))
            return std::get<Error>(up);
        for (const auto* mesh : meshes)
            list.use(mesh->buffer);
        for (const auto* t : textures)
            list.use(t->texture);
        for (const auto* bObj : packed.buffers)
            list.use(bObj->buffer);
        for (const auto& b : frame.buffers)
            if (const auto* obj = objects->find(cache->object(b.handle, b.version)); obj && obj->buffer)
                list.use(obj->buffer);

        // GPU culling: flag the records inside each view's frustum, prefix-sum them per block,
        // then compact the visible slots in draw order and write one indirect draw per batch.
        std::vector<float> planes(std::max<std::size_t>(works.size(), 1) * 24);
        if (options.frustumCulling)
            for (std::size_t v = 0; v < works.size(); ++v)
                planesOf(works[v].rows, reinterpret_cast<float(*)[4]>(planes.data() + v * 24));
        HANIYA_TRY(planeBuffer, transient(bytesOf(planes), planes.size() * sizeof(float), gpu::Storage, "frame frustums"));
        std::vector<CullConstants> culls;
        for (std::size_t v = 0; v < works.size(); ++v) {
            auto& w = works[v];
            if (w.records.empty())
                continue;
            const auto count = static_cast<std::uint32_t>(w.records.size() / 4);
            const std::uint32_t blocks = (count + cullGroup - 1) / cullGroup;
            if (!w.buffers) {
                auto b = std::make_unique<Buffers>();
                b->device = device;
                auto allocate = [&](gpu::BufferHandle& handle, std::uint64_t bytes, const char* label,
                                    std::span<const std::byte> data = {}, std::uint32_t extra = 0) -> Status {
                    HANIYA_TRY(created, device->createBuffer({bytes, gpu::Storage | extra, gpu::Memory::Device, label}, data));
                    handle = created;
                    return {};
                };
                if (auto e = allocate(b->records, count * 16ull, "view records", bytesOf(w.records))) return *e;
                if (auto e = allocate(b->batches, bytesOf(w.batches).size(), "view batches", bytesOf(w.batches))) return *e;
                if (auto e = allocate(b->scratch, (count + blocks + 1) * 4ull, "view cull scratch")) return *e;
                if (auto e = allocate(b->visible, count * 16ull, "view visible")) return *e;
                if (auto e = allocate(b->args, w.batches.size() * 20ull, "view draws", {}, gpu::Indirect)) return *e;
                if (!w.glyphs.empty())
                    if (auto e = allocate(b->glyphs, bytesOf(w.glyphs).size(), "view glyphs", bytesOf(w.glyphs))) return *e;
                w.buffers = std::move(b);
            }
            const auto& b = *w.buffers;
            for (auto handle : {b.records, b.batches, b.scratch, b.visible, b.args, b.glyphs})
                if (handle) list.use(handle);
            w.visible = slotOf(b.visible);
            culls.push_back({slotOf(planeBuffer), static_cast<std::uint32_t>(v), slotOf(b.records), sceneSlot, slotOf(b.scratch), w.visible,
                             slotOf(b.args), slotOf(b.batches), count, static_cast<std::uint32_t>(w.batches.size()), 0, 0});
        }
        if (!culls.empty()) {
            finishPhase(stats.viewsMs);
            list.timestamp("prepare");
            HANIYA_TRY(cullPasses, cullPipelines());
            for (int phase = 0; phase < 3; ++phase) {
                list.setPipeline(cullPasses[phase]);
                for (const auto& c : culls) {
                    list.pushConstants(std::as_bytes(std::span(&c, 1)));
                    const std::uint32_t blocks = (c.count + cullGroup - 1) / cullGroup;
                    ++stats.dispatches;
                    if (phase == 0)
                        list.dispatch(blocks);
                    else if (phase == 1)
                        list.dispatch(1);
                    else
                        list.dispatch(std::max(blocks, (c.batchCount + cullGroup - 1) / cullGroup));
                }
                list.barrier();
            }
            list.timestamp("cull");
            finishPhase(stats.commandsMs);
        }

        // Clustered lighting: one view record per camera, and its cluster light lists built on the GPU.
        std::vector<ViewGpu> viewData;
        std::vector<const render::ViewItem*> viewOf;
        for (auto& w : works) {
            if (w.shadow)
                continue;
            auto at = std::find(viewOf.begin(), viewOf.end(), w.view);
            w.viewIndex = static_cast<std::uint32_t>(at - viewOf.begin());
            if (at != viewOf.end())
                continue;
            viewOf.push_back(w.view);
            const auto& lens = w.view->lens;
            const auto inv = w.view->world.inverse().value_or(render::Affine{});
            ViewGpu v{};
            const float rows[3][4] = {{inv.axis[0].x, inv.axis[1].x, inv.axis[2].x, inv.origin.x},
                                      {inv.axis[0].y, inv.axis[1].y, inv.axis[2].y, inv.origin.y},
                                      {inv.axis[0].z, inv.axis[1].z, inv.axis[2].z, inv.origin.z}};
            std::memcpy(v.rows, rows, sizeof rows);
            const float t = std::tan(lens.fovY * .5f);
            v.lens[0] = lens.orthographic ? lens.height * .5f * w.aspect : t * w.aspect;
            v.lens[1] = lens.orthographic ? lens.height * .5f : t;
            v.depth[0] = lens.nearPlane;
            v.depth[1] = lens.farPlane;
            v.depth[3] = lens.orthographic ? 1.0f : 0.0f;
            const float viewport[4] = {static_cast<float>(w.rect.x), static_cast<float>(w.rect.y), static_cast<float>(w.rect.width),
                                       static_cast<float>(w.rect.height)};
            std::copy(viewport, viewport + 4, v.viewport);
            v.base = static_cast<std::uint32_t>(viewData.size()) * clustersPerView;
            viewData.push_back(v);
        }
        const bool clustered = options.clusteredLights && !ids && !viewData.empty() && directionalCount < frame.lights.size();
        std::uint32_t viewsSlot = noTexture, clusterSlot = noTexture;
        const std::array<std::byte, 4> zero{};
        if (clustered) {
            HANIYA_TRY(views, transient(bytesOf(viewData), viewData.size() * sizeof(ViewGpu), gpu::Storage, "frame views"));
            HANIYA_TRY(lists, transient(zero, 4 + std::uint64_t{clustersPerView} * clusterLights * 4 * viewData.size(),
                                        gpu::Storage | gpu::TransferSource, "cluster lights"));
            finishPhase(stats.viewsMs);
            HANIYA_TRY(clusterPass, clusterPipeline());
            viewsSlot = slotOf(views);
            list.setPipeline(clusterPass);
            for (std::uint32_t v = 0; v < viewData.size(); ++v) {
                const ClusterConstants c{slotOf(frameBuffer), viewsSlot, slotOf(lists), v, header.lightCount, directionalCount, 0, 0};
                list.pushConstants(std::as_bytes(std::span(&c, 1)));
                ++stats.dispatches;
                list.dispatch((clustersPerView + 63) / 64);
            }
            list.barrier();
            if (options.clusterOverflow)
                list.copyBuffer(lists, 0, options.clusterOverflow, 0, 4);
            clusterSlot = slotOf(lists);
            list.timestamp("cluster");
        } else {
            if (options.clusterOverflow) {
                HANIYA_TRY(empty, transient(zero, 4, gpu::TransferSource, "no cluster overflow"));
                list.copyBuffer(empty, 0, options.clusterOverflow, 0, 4);
            }
            finishPhase(stats.viewsMs);
        }

        // Effects that exist run on the 3D image; missing ones are reported and left out.
        std::vector<std::string> effects;
        if (!ids)
            for (const auto& name : options.effects) {
                if (materials->effects.contains(name))
                    effects.push_back(name);
                else if (std::find(stats.fallbacks.begin(), stats.fallbacks.end(), "effect." + name) == stats.fallbacks.end())
                    stats.fallbacks.push_back("effect." + name);
            }
        const bool unorm = desc.format == gpu::Format::RGBA8Unorm || desc.format == gpu::Format::BGRA8Unorm;
        const bool post = !ids && options.threeD && !effects.empty();
        // `clear` is the colour as an 8-bit UNORM target shows it; a linear target gets it decoded.
        auto clearOf = [&](bool linear) {
            if (ids)
                return std::array<float, 4>{0, 0, 0, 0};
            const auto& c = options.clear;
            if (linear && unorm)
                return std::array<float, 4>{std::pow(c.r, 2.2f), std::pow(c.g, 2.2f), std::pow(c.b, 2.2f), c.a};
            return std::array<float, 4>{c.r, c.g, c.b, c.a};
        };

        Constants constants{};
        constants.views = viewsSlot;
        constants.clusters = clusterSlot;
        constants.materials = slotOf(materialBuffer);
        constants.instances = sceneSlot;
        constants.frame = slotOf(frameBuffer);
        const bool unlit = !ids && !custom && !useBuiltinFog && std::all_of(frame.materials.begin(), frame.materials.end(),
                                                        [](const auto& m) { return m.second.unlit; });
        enum class Which { All, ThreeD, OpaqueOnly, TransparentOnly, Canvas, Shadow, Offscreen };
        // Records the chosen views into the open pass.
        auto drawWorks = [&](gpu::CommandList& l, Which which, gpu::Format format, bool encode, std::array<float, 4> clear,
                             std::uint32_t shadowMap, std::size_t offscreenIdx = SIZE_MAX) -> Status {
            gpu::PipelineHandle current{};
            bool clockwise = false;
            const GpuDevice::Impl::Object* boundMesh = nullptr;
            // Keep the descriptor index in range even if the driver prefetches it before
            // the shader's branch. Slot zero can also be a real atlas, so use a separate flag.
            constants.hasShadowMap = shadowMap != noTexture;
            constants.shadowMap = constants.hasShadowMap ? shadowMap : 0;
            for (const auto& w : works) {
                if (which == Which::Offscreen) {
                    if (!w.offscreen || w.offscreenIndex != offscreenIdx) continue;
                } else {
                    if (w.offscreen) continue;
                    if ((which == Which::Shadow) != w.shadow) continue;
                    if ((which == Which::ThreeD || which == Which::OpaqueOnly || which == Which::TransparentOnly) && w.canvas) continue;
                    if (which == Which::Canvas && !w.canvas) continue;
                }
                constants.encode = (encode ? 1u : 0u) | (w.canvas ? 2u : 0u);
                l.setViewport(static_cast<float>(w.rect.x), static_cast<float>(w.rect.y), static_cast<float>(w.rect.width),
                              static_cast<float>(w.rect.height));
                Rect currentScissor = w.rect;
                l.setScissor(currentScissor.x, currentScissor.y, currentScissor.width, currentScissor.height);
                if (!w.canvas && !w.shadow && which != Which::TransparentOnly) {
                    l.clearRect(clear, 1.0f, w.rect.x, w.rect.y, w.rect.width, w.rect.height);
                    const bool drawOffSky = !w.offscreen || options.pipeline.passes[w.offscreenIndex].renderSky;
                    if (!ids && drawOffSky && !activeSky.empty() && w.view) {
                        HANIYA_TRY(skyPipe, skyPipeline(activeSky, format));
                        l.setPipeline(skyPipe);
                        current = skyPipe;
                        clockwise = false;
                        const auto rAxis = normalized(w.view->world.axis[0]);
                        const auto uAxis = normalized(w.view->world.axis[1]);
                        const auto fAxis = normalized(w.view->world.axis[2] * -1.0f);
                        const float tanY = w.view->lens.orthographic ? 0.0f : std::tan(w.view->lens.fovY * 0.5f);
                        SkyConstants sc{};
                        sc.right[0] = rAxis.x; sc.right[1] = rAxis.y; sc.right[2] = rAxis.z;
                        sc.up[0] = uAxis.x; sc.up[1] = uAxis.y; sc.up[2] = uAxis.z;
                        sc.forward[0] = fAxis.x; sc.forward[1] = fAxis.y; sc.forward[2] = fAxis.z;
                        sc.eye[0] = w.eye.x; sc.eye[1] = w.eye.y; sc.eye[2] = w.eye.z;
                        sc.lens[0] = tanY * w.aspect; sc.lens[1] = tanY;
                        sc.lens[2] = w.view->lens.orthographic ? 1.0f : 0.0f;
                        sc.frame = constants.frame;
                        sc.encode = encode;
                        l.pushConstants(std::as_bytes(std::span(&sc, 1)));
                        l.draw(3);
                        ++stats.drawCalls;
                        ++stats.inputTriangles;
                    } else if (!ids && drawOffSky && hasDefaultSky && w.view && skyParamsBuf) {
                        if (!atm) atm = std::make_unique<AtmosphereState>(*device);
                        if (auto e = atm->drawDefaultSky(l, *materials, format, *w.view, w.aspect, slotOf(skyParamsBuf), encode, stats))
                            return e;
                        current = {};
                        clockwise = false;
                    }
                }
                std::memcpy(constants.view, w.rows, sizeof w.rows);
                constants.eye[0] = w.eye.x;
                constants.eye[1] = w.eye.y;
                constants.eye[2] = w.eye.z;
                constants.visible = w.visible;
                constants.viewRecord = w.viewIndex;
                for (std::size_t b = 0; b < w.batches.size(); ++b) {
                    if (which == Which::OpaqueOnly && w.kinds[b] != Kind::Opaque) continue;
                    if (which == Which::TransparentOnly && w.kinds[b] != Kind::Blended) continue;
                    const auto& item = frame.items[w.itemOf[b]];
                    Rect wantScissor = w.rect;
                    if (w.canvas && item.hasScissor) {
                        const float nx0 = std::clamp(item.scissor[0], 0.0f, 1.0f);
                        const float ny0 = std::clamp(item.scissor[1], 0.0f, 1.0f);
                        const float nx1 = std::clamp(item.scissor[0] + item.scissor[2], nx0, 1.0f);
                        const float ny1 = std::clamp(item.scissor[1] + item.scissor[3], ny0, 1.0f);
                        const long rx0 = w.rect.x, ry0 = w.rect.y;
                        const long rx1 = rx0 + static_cast<long>(w.rect.width), ry1 = ry0 + static_cast<long>(w.rect.height);
                        const long sx0 = std::clamp(rx0 + std::lround(nx0 * static_cast<float>(w.rect.width)), rx0, rx1);
                        const long sy0 = std::clamp(ry0 + std::lround(ny0 * static_cast<float>(w.rect.height)), ry0, ry1);
                        const long sx1 = std::clamp(rx0 + std::lround(nx1 * static_cast<float>(w.rect.width)), sx0, rx1);
                        const long sy1 = std::clamp(ry0 + std::lround(ny1 * static_cast<float>(w.rect.height)), sy0, ry1);
                        wantScissor = {static_cast<std::int32_t>(sx0), static_cast<std::int32_t>(sy0),
                                       static_cast<std::uint32_t>(sx1 - sx0), static_cast<std::uint32_t>(sy1 - sy0)};
                    }
                    if (wantScissor.x != currentScissor.x || wantScissor.y != currentScissor.y ||
                        wantScissor.width != currentScissor.width || wantScissor.height != currentScissor.height) {
                        l.setScissor(wantScissor.x, wantScissor.y, wantScissor.width, wantScissor.height);
                        currentScissor = wantScissor;
                    }
                    const auto& material = frame.materials[item.materialIndex].second;
                    HANIYA_TRY(handle, pipeline(shaderOf(frame, item, w.kinds[b]), w.kinds[b], material, format, unlit && !w.shadow, activeFog));
                    if (handle.index != current.index || handle.generation != current.generation) {
                        l.setPipeline(handle);
                        current = handle;
                        clockwise = false;
                    }
                    // A mirrored transform turns the winding over; the front face follows it.
                    const bool mirrored = item.world.determinant() < 0;
                    if (mirrored != clockwise) {
                        l.setFrontFace(mirrored);
                        clockwise = mirrored;
                    }
                    const auto* mesh = meshes[item.meshIndex];
                    if (mesh != boundMesh) {
                        l.setIndexBuffer(mesh->buffer, 0, mesh->wideIndices);
                        boundMesh = mesh;
                    }
                    const bool glyphs = w.records[4 * w.batches[b].first + 3] != 0;
                    constants.vertices = glyphs ? slotOf(w.buffers->glyphs) : mesh->bufferSlot;
                    constants.vertexBase = glyphs ? 1u : mesh->vertexBase; // mesh offsets are 16-byte aligned
                    l.pushConstants(std::as_bytes(std::span(&constants, 1)));
                    l.drawIndexedIndirect(w.buffers->args, b * 20, 1, 20);
                    if (options.traceBatches && !w.shadow) stats.batchItems.push_back(w.itemOf[b]);
                    ++stats.drawCalls;
                    stats.inputTriangles += std::size_t(w.batches[b].indexCount / 3) * (w.batches[b].end - w.batches[b].first);
                    stats.instances += w.batches[b].end - w.batches[b].first;
                }
            }
            return {};
        };

        // Passes: M2-C unified PassGraph when atmosphere or custom pipeline is active; otherwise
        // the exact legacy Graph path for 100% backward compatibility.
        Result<std::vector<std::string>> ran;
        if (useM2C) {
            HANIYA_TRY(linSmp, linearSampler());
            const bool hasCanvasWork = std::any_of(works.begin(), works.end(), [](const Work& w) { return w.canvas; });
            PipelineRunContext pctx{
                frame, list, target, desc, options, stats, packed, effects, shadowLight, frameBufSlot,
                skyParamsBuf, skyParams, activeSky, linSmp, mainView, hasCanvasWork,
                !iblReads.empty(), std::move(iblReads), &m2cGraph,
                [&](gpu::CommandList& l, gpu::TextureHandle shTex) -> Status {
                    l.beginPass({{}, gpu::DepthAttachment{shTex, 1.0f}});
                    auto d = drawWorks(l, Which::Shadow, desc.format, false, {}, noTexture);
                    l.endPass();
                    return d;
                },
                [&](gpu::CommandList& l, gpu::TextureHandle colTex, gpu::TextureHandle depTex,
                    gpu::Format fmt, bool enc, bool doOpaque, bool doTransparent, bool inlineCanvas, std::uint32_t sm) -> Status {
                    const bool clearPass = doOpaque;
                    const auto clr = clearOf(!enc);
                    l.beginPass({{{colTex, clearPass ? std::optional<std::array<float, 4>>(clr) : std::nullopt}},
                                 gpu::DepthAttachment{depTex, clearPass ? std::optional<float>(1.0f) : std::nullopt}});
                    const Which w = (doOpaque && doTransparent) ? (inlineCanvas ? Which::All : Which::ThreeD)
                                  : doOpaque ? Which::OpaqueOnly : Which::TransparentOnly;
                    auto d = drawWorks(l, w, fmt, enc, clr, sm);
                    l.endPass();
                    return d;
                },
                [&](gpu::CommandList& l, std::size_t pi, gpu::TextureHandle colTex, gpu::TextureHandle depTex,
                    gpu::Format fmt, bool enc, std::uint32_t sm) -> Status {
                    const auto& p = options.pipeline.passes[pi];
                    const auto clr = p.clearColor ? std::array<float, 4>{p.clearColor->r, p.clearColor->g, p.clearColor->b, p.clearColor->a}
                                                  : clearOf(!enc);
                    l.beginPass({{{colTex, clr}}, gpu::DepthAttachment{depTex, 1.0f}});
                    auto d = drawWorks(l, Which::Offscreen, fmt, enc, clr, sm, pi);
                    l.endPass();
                    return d;
                },
                [&](gpu::CommandList& l, gpu::TextureHandle colTex, gpu::TextureHandle depTex) -> Status {
                    l.beginPass({{{colTex, std::nullopt}}, gpu::DepthAttachment{depTex, std::nullopt}});
                    auto d = drawWorks(l, Which::Canvas, desc.format, unorm, clearOf(false), noTexture);
                    l.endPass();
                    return d;
                },
            };
            ran = recordPipelineGraph(*this, pctx);
        } else {
            detail::Graph graph;
            const auto finalImage = graph.import(target);
            const auto depthImage = graph.import(depth);
            const gpu::TextureDesc hdr{width, height, gpu::Format::RGBA16Float, gpu::RenderTarget | gpu::Sampled, "scene colour"};
            const auto sceneImage = post ? graph.create(hdr) : finalImage;
            std::vector<detail::GraphTexture> sceneReads;
            detail::GraphTexture shadowImage;
            if (shadowLight != UINT32_MAX) {
                shadowImage = graph.create({cascadeCount * options.shadowSize, options.shadowSize, gpu::Format::D32Float,
                                            gpu::DepthTarget | gpu::Sampled, "shadow cascades"});
                sceneReads.push_back(shadowImage);
                graph.pass("shadows", {}, {shadowImage}, [&](gpu::CommandList& l) -> Status {
                    l.beginPass({{}, gpu::DepthAttachment{graph[shadowImage], 1.0f}});
                    auto drawn = drawWorks(l, Which::Shadow, desc.format, false, {}, noTexture);
                    l.endPass();
                    return drawn;
                });
            }
            graph.pass(ids ? "ids" : post ? "scene" : "frame", sceneReads, {sceneImage, depthImage}, [&](gpu::CommandList& l) -> Status {
                std::uint32_t shadowMap = noTexture;
                if (shadowImage) {
                    HANIYA_TRY(slot, device->bindless(graph[shadowImage]));
                    shadowMap = slot;
                }
                const auto clear = clearOf(post);
                l.beginPass({{{graph[sceneImage], clear}}, gpu::DepthAttachment{depth, 1.0f}});
                auto drawn = drawWorks(l, post ? Which::ThreeD : Which::All, post ? hdr.format : desc.format, !post && unorm, clear, shadowMap);
                l.endPass();
                return drawn;
            });
            if (post) {
                auto source = sceneImage;
                for (std::size_t k = 0; k < effects.size(); ++k) {
                    const bool last = k + 1 == effects.size();
                    const auto destination = last ? finalImage : graph.create(hdr);
                    graph.pass("effect " + effects[k], {source}, {destination}, [&, k, last, source, destination](gpu::CommandList& l) -> Status {
                        HANIYA_TRY(handle, effectPipeline(effects[k], last ? desc.format : hdr.format));
                        HANIYA_TRY(sampler, linearSampler());
                        HANIYA_TRY(image, device->bindless(graph[source]));
                        l.beginPass({{{graph[destination], std::nullopt}}, std::nullopt});
                        l.setPipeline(handle);
                        const EffectConstants c{image, sampler, last && unorm, 0, {1.0f / static_cast<float>(width), 1.0f / static_cast<float>(height)}, {}};
                        l.pushConstants(std::as_bytes(std::span(&c, 1)));
                        l.draw(3);
                        ++stats.inputTriangles;
                        l.endPass();
                        ++stats.drawCalls;
                        return {};
                    });
                    source = destination;
                }
                if (std::any_of(works.begin(), works.end(), [](const Work& w) { return w.canvas; }))
                    graph.pass("canvas", {}, {finalImage, depthImage}, [&](gpu::CommandList& l) -> Status {
                        l.beginPass({{{target, std::nullopt}}, gpu::DepthAttachment{depth, std::nullopt}});
                        auto drawn = drawWorks(l, Which::Canvas, desc.format, unorm, clearOf(false), noTexture);
                        l.endPass();
                        return drawn;
                    });
            }
            ran = graph.execute(list, pool);
        }
        pool.endFrame();
        if (auto* error = std::get_if<Error>(&ran))
            return *error;
        if (options.depthReadback)
            list.copyTextureToBuffer(depth, options.depthReadback);
        stats.passes = std::get<std::vector<std::string>>(std::move(ran));
        finishPhase(stats.commandsMs);
        return stats;
    }

Renderer::Renderer(gpu::Device& device, GpuDevice& objects, render::DeviceCache& cache, Materials& materials)
    : impl_(std::make_unique<Impl>(device)) {
    impl_->objects = objects.impl_.get();
    impl_->cache = &cache;
    impl_->materials = materials.impl_.get();
}

Renderer::~Renderer() = default;

Result<Stats> Renderer::draw(const Frame& frame, gpu::CommandList& list, gpu::TextureHandle target, const Options& options) {
    return impl_->record(frame, list, target, options, false);
}

Result<Stats> Renderer::drawIds(const Frame& frame, gpu::CommandList& list, gpu::TextureHandle target, const Options& options) {
    return impl_->record(frame, list, target, options, true);
}
}
