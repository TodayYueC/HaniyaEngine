// G04 workloads. Both backends consume the same World and extracted Frame.
#include "RenderTrial.hpp"
#include "Engine/Glb.hpp"
#include <haniya/render/TextureQueue.hpp>
#include <haniya/text/Labels.hpp>
#include <nlohmann/json.hpp>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <numbers>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>
#include "TrialInput.hpp"
#include "Tour.hpp"

namespace trial {
namespace t = haniya::text;
using Pose = haniya::world::Transform;
using Q = haniya::base::Quat;
using Json = nlohmann::json;
using Path = std::filesystem::path;
constexpr float tau = 2 * std::numbers::pi_v<float>;

Q pitch(float a) {
    return {std::sin(a / 2), 0, 0, std::cos(a / 2)};
}
Q yaw(float a) {
    return {0, std::sin(a / 2), 0, std::cos(a / 2)};
}

void quad(r::MeshData &m, float x, float y, r::Color color = {}) {
    const auto i = unsigned(m.positions.size());
    m.positions.insert(m.positions.end(), {{x, y, 0}, {x + 1, y, 0}, {x + 1, y + 1, 0}, {x, y + 1, 0}});
    m.uvs.insert(m.uvs.end(), {{0, 1}, {1, 1}, {1, 0}, {0, 0}});
    m.colors.insert(m.colors.end(), 4, color);
    m.indices.insert(m.indices.end(), {i, i + 1, i + 2, i, i + 2, i + 3});
}
template <class T> void readArray(std::ifstream &in, std::vector<T> &v, std::size_t count) {
    v.resize(count);
    in.read(reinterpret_cast<char *>(v.data()), std::streamsize(count * sizeof(T)));
}

struct Scene {
    int kind;
    Lighting lighting;
    r::World world;
    r::Resources resources;
    r::EntityHandle camera;
    r::EntityHandle sunlight;
    r::MaterialHandle windows;
    r::MeshHandle plane;
    std::unique_ptr<t::Library> fonts;
    std::unique_ptr<t::Labels> labels;
    std::vector<r::EntityHandle> trains;
    std::unique_ptr<TrialInput> input;
    Json data;
    std::vector<r::TextureHandle> textures;
    std::vector<r::MaterialHandle> materials;
    std::vector<std::pair<r::EntityHandle, int>> props;
    std::size_t cursor = 0;
    double uploadMs = 0, readMs = 0;
    struct Request {
        int frame;
        Clock::time_point requested;
        std::uint64_t digest{};
        double workerMs{};
        int visible = -1;
        double latency{};
    };
    std::vector<Request> requests;
    std::size_t admitted = 0;
    std::uint64_t published = 0;
    std::optional<r::TextureReplacement> pending;
    std::vector<std::shared_ptr<const r::TextureData>> retired;
    std::unique_ptr<r::TextureQueue> queue; // join before destroying stream and source metadata

    Scene(int scene, const Path &path, Lighting mode) : kind(scene), lighting(mode) {
        check(r::install(world));
        camera = entity({});
        r::Lens lens;
        lens.orthographic = kind == 3;
        lens.height = 180;
        check(world.add(camera, lens));
        r::MeshData m;
        quad(m, -.5f, -.5f);
        plane = mesh(std::move(m));
        if (kind == 1)
            street();
        else if (kind == 3)
            transit();
        else
            bistro(path);
    }
    r::EntityHandle entity(Pose pose) {
        auto e = take(world.create());
        check(world.setTransform(e, pose));
        return e;
    }
    r::MeshHandle mesh(r::MeshData m) {
        if (lighting == Lighting::Matched) {
            // The comparison renderer's vertex stream is RGBA8. Give both
            // renderers the same representable values in this diagnostic group.
            const auto u8 = [](float c) { return std::round(std::clamp(c, 0.f, 1.f) * 255.f) / 255.f; };
            for (auto& c : m.colors) c = {u8(c.r),u8(c.g),u8(c.b),u8(c.a)};
        }
        auto tx = resources.begin();
        auto h = take(tx.mesh(std::move(m)));
        check(tx.commit());
        return h;
    }
    r::MaterialHandle material(r::Color c, bool unlit = false) {
        r::MaterialData m;
        m.baseColor = c;
        m.unlit = unlit || lighting == Lighting::Unlit || lighting == Lighting::Matched;
        auto tx = resources.begin();
        auto h = take(tx.material(m));
        check(tx.commit());
        return h;
    }
    r::EntityHandle place(Pose p, r::MeshHandle h, r::MaterialHandle mat, int layer = -1, r::Color tint = {}) {
        auto e = entity(p);
        r::MeshInstance i;
        i.mesh = h;
        i.materials[0] = mat;
        i.tint = tint;
        i.castShadows = layer < 0;
        check(world.add(e, i));
        if (layer >= 0)
            check(world.add(e, r::Canvas{layer, 0}));
        return e;
    }
    void sun(bool shadow) {
        r::Light l;
        l.castShadows = shadow;
        l.intensity = 2;
        sunlight = entity({{}, yaw(.55f) * pitch(-.95f)});
        check(world.add(sunlight, l));
    }
    void street() {
        // Street's painted avenues and box buildings, with tiled facades on both sides.
        r::MeshData box;
        for (int face = 0; face < 6; ++face) {
            auto q = face < 4 ? yaw(face * tau / 4) : pitch(face == 4 ? tau / 4 : -tau / 4);
            quad(box, -.5f, -.5f);
            for (auto j = box.positions.size() - 4; j < box.positions.size(); ++j) {
                box.positions[j].z = .5f;
                box.positions[j] = haniya::base::rotate(q, box.positions[j]);
            }
        }
        auto cube = mesh(std::move(box));
        auto wall = material({.44f, .49f, .55f}), glass = material({.09f, .27f, .48f});
        windows = glass;
        auto asphalt = material({.12f, .13f, .15f}), paint = material({1, .85f, .52f});
        place({{0, -.1f, 0}, {}, {230, .2f, 360}}, cube, asphalt);
        for (int lane = 0; lane < 5; ++lane) {
            const float x = (lane - 2) * 42.f;
            for (int k = -30; k < 30; ++k)
                place({{x, .01f, 6.f * k}, pitch(-tau / 4), {.16f, 3, 1}}, plane, paint);
            for (int k = 0; k < 20; ++k)
                for (int side : {-1, 1}) {
                    const float z = 16.f * k - 152, h = 27.f + (k * 13 + lane * 17 + side) % 10;
                    place({{x + side * 13.f, h / 2, z}, {}, {12, h, 14}}, cube, wall);
                    for (int j = 0; j < 250; ++j) {
                        auto e = place({{x + side * 6.98f, (j / 10 + .5f) * h / 25, z + (j % 10 - 4.5f) * 1.34f},
                                        yaw(-side * tau / 4),
                                        {1, .78f, 1}},
                                       plane, glass);
                        world.find<r::MeshInstance>(e)->castShadows = false;
                    }
                }
        }
        r::MeshData tree;
        const auto model = haniya::loadGlb(Path(HANIYA_SAMPLES) / "Models/spruce.glb");
        for (auto &v : model.vertices) {
            tree.indices.push_back(unsigned(tree.positions.size()));
            tree.positions.push_back({v.position[0], v.position[1], v.position[2]});
            tree.normals.push_back({v.normal[0], v.normal[1], v.normal[2]});
            tree.colors.push_back({v.color[0], v.color[1], v.color[2]});
        }
        auto spruce = mesh(std::move(tree));
        auto white = material({});
        for (int j = 0; j < 500; ++j)
            place({{(j % 5 - 2) * 42.f + (j % 2 ? 5.f : -5.f), 2, 3.f * (j / 5) - 150}, {}, {3, 4, 3}}, spruce, white);
        sun(true);
        for (int j = 0; j < 64; ++j) {
            r::Light l;
            l.kind = r::LightKind::Point;
            l.intensity = 8;
            l.color = {1, .57f, .23f};
            l.range = 18;
            check(world.add(entity({{(j % 5 - 2) * 42.f, 5, 23.f * (j / 5) - 138}}), l));
        }
    }
    void transit() {
        check(t::install(world));
        fonts = take(t::Library::create());
        const auto font = take(fonts->loadFile(HANIYA_FONT_SANS));
        labels = take(t::Labels::create(*fonts, resources));
        auto flat = material({}, true);
        // Chunked tiles share geometry. Four local lights per district are baked into tile colours.
        r::MeshData tiles;
        for (int y = 0; y < 32; ++y)
            for (int x = 0; x < 32; ++x) {
                float dx = float(x % 16 - 8), dy = float(y % 16 - 8);
                float f = std::exp(-(dx * dx + dy * dy) / 28) + ((x + y) % 2) * .06f;
                quad(tiles, float(x), float(y), {.015f + f * .06f, .03f + f * .13f, .07f + f * .19f});
            }
        auto chunk = mesh(std::move(tiles));
        for (int i = 0; i < 256; ++i)
            place({{32.f * (i % 16) - 256, 32.f * (i / 16) - 256, 0}}, chunk, flat, 0);
        for (int i = 0; i < 100000; ++i)
            place({{float(i % 400) - 200, 2.f * (i / 400) - 250, 0}, {}, {.45f, .65f, 1}}, plane, flat, 1, {.14f, .34f, .44f});
        // Transit loops, with one moving train and four stops each.
        for (int i = 0; i < 500; ++i) {
            const float x = 16.f * (i % 25) - 192, y = 20.f * (i / 25) - 190;
            for (int j = 0; j < 4; ++j) {
                const float sx = j < 2 ? -6.f : 6.f, sy = j == 1 || j == 2 ? 3.f : -3.f;
                place({{x + (j % 2 ? 0 : sx), y + (j % 2 ? sy : 0), 0}, {}, j % 2 ? r::Vec3{12, .25f, 1} : r::Vec3{.25f, 6, 1}}, plane,
                      flat, 2, {.1f, .85f, .58f});
                auto e = entity({{x + sx - 1, y + sy + 1, 0}});
                t::Label label;
                label.font = font;
                label.text = "S" + std::to_string(i * 4 + j);
                label.size = 1.35f;
                check(world.add(e, label));
                check(world.add(e, r::Canvas{4, 0}));
            }
            trains.push_back(place({}, plane, flat, 3, {1, .42f, .06f}));
        }
        check(labels->update(world));
        if (labels->stats().labels != 2000)
            throw std::runtime_error("missing labels");
    }

    r::TextureData loadTexture(std::size_t id, std::size_t budget = SIZE_MAX) {
        const auto &spec = std::as_const(data).at("textures").at(id);
        r::TextureData d;
        d.width = spec.at(0);
        d.height = spec.at(1);
        d.srgb = spec.at(2);
        const auto size = std::size_t(d.width) * d.height * 4;
        if (!d.width || !d.height || d.width > 16384 || d.height > 16384 || size > budget)
            throw std::runtime_error("invalid source texture dimensions");
        auto bytes = input->read(spec.at(3).get<std::size_t>(), size);
        d.pixels.assign(bytes.begin(), bytes.end());
        if (lighting == Lighting::Matched) {
            // Diagnostic only. Supply identical linear texels to both backends rather
            // than comparing GL's approximate pow(2.2) with hardware sRGB decoding.
            d.filter = r::Filter::Nearest;
            if (d.srgb) {
                static const auto table = [] {
                    std::array<std::uint8_t,256> result{};
                    for (unsigned i = 0; i < result.size(); ++i) {
                        const auto c = i/255.;
                        result[i] = std::uint8_t(std::lround(255*(c <= .04045 ? c/12.92 : std::pow((c+.055)/1.055,2.4))));
                    }
                    return result;
                }();
                for (std::size_t i = 0; i < size; i += 4)
                    for (unsigned j = 0; j < 3; ++j) d.pixels[i+j] = table[d.pixels[i+j]];
                d.srgb = false;
            }
        }
        return d;
    }
    r::MaterialData surface(int id, const std::vector<r::TextureHandle> &handles) {
        const auto &spec = data.at("materials").at(id);
        auto c = spec.at("color").get<std::array<float, 4>>();
        r::MaterialData m;
        m.baseColor = {c[0], c[1], c[2], c[3]};
        m.metallic = spec.at("metallic");
        m.roughness = spec.at("roughness");
        m.doubleSided = spec.at("double");
        m.cutoff = spec.at("cutoff");
        if (spec.at("alpha") == "BLEND")
            m.alpha = r::AlphaMode::Blend;
        if (spec.at("alpha") == "MASK")
            m.alpha = r::AlphaMode::Mask;
        int base = spec.at("base"), normal = spec.at("normal");
        if (base >= 0)
            m.baseTexture = handles.at(base);
        if (normal >= 0)
            m.normalTexture = handles.at(normal);
        m.unlit = lighting == Lighting::Unlit || lighting == Lighting::Matched;
        return m;
    }
    void bistro(const Path &path) {
        std::ifstream(path / "scene.json") >> data;
        input = std::make_unique<TrialInput>(path / "data.bin");
        std::ifstream stream;
        stream.exceptions(std::ios::failbit | std::ios::badbit);
        stream.open(path / "data.bin", std::ios::binary);
        std::vector<r::MeshHandle> meshes;
        auto tx = resources.begin();
        for (const auto &desc : data.at("meshes")) {
            r::MeshData m;
            std::size_t n = desc.at(0);
            readArray(stream, m.positions, n);
            readArray(stream, m.normals, n);
            readArray(stream, m.uvs, n);
            readArray(stream, m.indices, desc.at(1));
            meshes.push_back(take(tx.mesh(std::move(m))));
        }
        while (textures.size() < data.at("textures").size())
            textures.push_back(take(tx.texture(loadTexture(int(textures.size())))));
        while (materials.size() < data.at("materials").size())
            materials.push_back(take(tx.material(surface(int(materials.size()), textures))));
        check(tx.commit());
        std::vector<r::EntityHandle> nodes;
        for (const auto &node : data.at("nodes")) {
            auto pos = node.value("translation", std::array<float, 3>{});
            auto rot = node.value("rotation", std::array<float, 4>{0, 0, 0, 1});
            auto scale = node.value("scale", std::array<float, 3>{1, 1, 1});
            Pose p{{pos[0], pos[1], pos[2]}, {rot[0], rot[1], rot[2], rot[3]}, {scale[0], scale[1], scale[2]}};
            if (node.contains("mesh")) {
                int index = node.at("mesh"), mat = data.at("meshes").at(index).at(2);
                nodes.push_back(place(p, meshes.at(index), materials.at(mat)));
                props.emplace_back(nodes.back(), mat);
            } else
                nodes.push_back(entity(p));
        }
        for (std::size_t i = 0; i < nodes.size(); ++i)
            for (auto child : data.at("nodes").at(i).value("children", std::vector<int>{}))
                check(world.setParent(nodes.at(child), nodes[i], false));
        sun(false);
    }
    void startStreaming(Backend& backend) {
        if (textures.size() < 16) throw std::runtime_error("streaming requires at least 16 textures");
        queue = std::make_unique<r::TextureQueue>(r::TextureQueue::Limits{3, 66u << 20, 16, true},
            [this](std::uint64_t, std::size_t index, std::size_t budget, std::stop_token) {
                return loadTexture(index, budget);
            }, backend.mipFilter());
    }
    // The worker never touches the world. Backpressure retains logical requests,
    // not additional pixel buffers. At most one version becomes visible per frame.
    void streamStep(Backend& backend, int frame, bool request, int frames) {
        const auto prior = published;
        if (request) requests.push_back({frame, Clock::now()});
        // A batch needs its own visible frame. Once the backlog fills every
        // remaining frame we must finish the oldest upload now, not coalesce it
        // with its successor or postpone the wait until after measurement.
        const bool deadline = frames && (frame >= frames ||
            requests.size() - published >= static_cast<std::size_t>(frames - frame));
        while (admitted < requests.size()) {
            std::array<std::size_t, 16> indices;
            std::size_t bytes = 0;
            for (std::size_t j = 0; j < indices.size(); ++j) {
                indices[j] = (cursor + j) % textures.size();
                const auto& tex = *resources.texture(textures[indices[j]]);
                bytes += tex.pixels.size();
                if (backend.mipFilter()) bytes += r::mipBytes(tex.width, tex.height);
            }
            const auto result = queue->submit(admitted + 1, indices, bytes);
            if (result == r::TextureQueue::Submit::Busy) break;
            if (result != r::TextureQueue::Submit::Accepted) throw std::runtime_error("texture queue rejected batch");
            cursor += indices.size();
            ++admitted;
        }
        if (pending && pending->staged() && deadline) backend.waitUploads();
        if (pending && pending->staged() && backend.uploadsReady()) {
            publish(*pending);
            pending.reset();
        }
        if (!pending) {
            auto batch = deadline && published == prior ? queue->waitTake() : queue->tryTake();
            if (!batch) return;
            if (batch->failure != r::TextureQueue::Failure::None || batch->version != published + 1)
                throw std::runtime_error("failed or unordered background texture batch " + std::to_string(batch->version));
            auto& trace = requests.at(batch->version - 1);
            readMs = batch->readerMs;
            trace.workerMs = batch->prepareMs;
            trace.digest = batch->digest;
            pending.emplace(resources, std::move(*batch));
        }
        if (!pending->staged()) {
            const auto start = Clock::now();
            const auto budget = backend.mipFilter() ? 11u : 8u;
            check(pending->stage(backend.cache(), (deadline && prior == published ? 2 * budget : budget) << 20));
            if (pending->staged()) backend.sealUploads();
            uploadMs += ms(Clock::now() - start);
        }
        // Charge final CPU and device waits to the measured interval. Any remaining
        // backlog still gets distinct drain frames, never coalesced publications.
        if (deadline && prior == published && pending->staged()) {
            backend.waitUploads();
            publish(*pending);
            pending.reset();
        }
    }
    void publish(r::TextureReplacement& batch) {
        auto next = textures;
        retired.reserve(batch.indices().size());
        for (std::size_t j = 0; j < batch.indices().size(); ++j)
            next.at(batch.indices()[j]) = batch.handles()[j];
        auto replacements = materials;
        for (std::size_t i = 0; i < materials.size(); ++i) {
            auto m = surface(int(i), next);
            const auto &prev = *resources.material(materials[i]);
            if (m.baseTexture != prev.baseTexture || m.normalTexture != prev.normalTexture)
                replacements[i] = take(batch.material(m));
        }
        check(batch.publish(published, true));
        for (auto [e, i] : props)
            world.find<r::MeshInstance>(e)->materials[0] = replacements[i];
        for (std::size_t i = 0; i < materials.size(); ++i)
            if (materials[i] != replacements[i])
                check(resources.release(materials[i]));
        for (std::size_t i = 0; i < textures.size(); ++i)
            if (textures[i] != next[i]) {
                retired.push_back(resources.share(textures[i]));
                check(resources.release(textures[i]));
            }
        textures.swap(next);
        materials.swap(replacements);
    }
    void step(float phase) {
        Pose p;
        if (kind == 1) {
            p = {{2 * std::sin(phase * tau), 7 + 3 * std::sin(phase * tau), 165 - 320 * phase},
                 yaw(.16f * std::sin(phase * tau * 2)) * pitch(.08f)};
        } else if (kind == 3) {
            p.position = {29 * std::sin(phase * tau), 88 * std::cos(phase * tau), 10};
            for (int i = 0; i < int(trains.size()); ++i) {
                float d = std::fmod(phase * 144 + i * .69f, 36.f);
                float x = d < 6 ? -6 : d < 18 ? d - 12 : d < 24 ? 6 : 30 - d;
                float y = d < 6 ? d - 3 : d < 18 ? 3 : d < 24 ? 21 - d : -3;
                check(world.setTransform(trains[i], {{16.f * (i % 25) - 192 + x, 20.f * (i / 25) - 190 + y, 0}}));
            }
        } else {
            p = {{-26.43f + 4 * std::sin(phase * tau), 3.16f, 11.17f}, yaw(-1.86f + .32f * std::sin(phase * tau))};
        }
        check(world.setTransform(camera, p));
    }
};

// Separate, deliberately untimed run. Compare both extractors at the same
// publication boundary, including asynchronous texture replacements.
void evidence(Backend& backend, Scene& scene, const r::Frame& frame, const std::string& prefix) {
    std::ostringstream color, referenceColor;
    backend.capture(color);
    const auto ids = backend.captureIds(frame);
    auto full = take(r::extract(scene.world, scene.resources, frame.key.frame));
    Sample ignored;
    backend.draw(*full,ignored);
    backend.capture(referenceColor);
    auto referenceIds = backend.captureIds(*full);
    auto write = [&](const char* extension, const char* data, std::size_t size) {
        std::ofstream file;
        file.exceptions(std::ios::badbit | std::ios::failbit);
        file.open(prefix + extension,std::ios::binary);
        file.write(data,std::streamsize(size));
        file.close();
    };
    const auto pixels = color.str();
    write(".rgba",pixels.data(),pixels.size());
    write(".ids",reinterpret_cast<const char*>(ids.data()),ids.size()*sizeof(std::uint32_t));
    if (pixels != referenceColor.str() || ids != referenceIds) {
        const auto reference = referenceColor.str();
        write(".full.rgba",reference.data(),reference.size());
        write(".full.ids",reinterpret_cast<const char*>(referenceIds.data()),referenceIds.size()*sizeof(std::uint32_t));
        throw std::runtime_error(prefix + ": incremental colour or ID mismatch");
    }
    auto sources = Json::array();
    std::vector<bool> seen(frame.items.size()+1);
    for (auto id : ids) {
        if (!id || seen.at(id)) continue;
        seen[id] = true;
        const auto* item = frame.item(id);
        const auto* other = full->item(id);
        if (!item || !other || item->entity != other->entity || item->mesh != other->mesh ||
            item->meshVersion != other->meshVersion || item->material != other->material ||
            item->slot != other->slot || item->part != other->part ||
            item->first != other->first || item->count != other->count)
            throw std::runtime_error(prefix + ": source mismatch at pick " + std::to_string(id));
        sources.push_back({id,item->entity.slot,item->entity.generation,item->mesh.slot,item->mesh.generation,
                           item->meshVersion,item->material.slot,item->material.generation,item->slot,item->part,
                           item->first,item->count});
    }
    const auto report = Json{{"world",frame.key.world},{"frame",frame.key.frame},{"published",scene.published},
                             {"sources",std::move(sources)}}.dump();
    write(".sources.json",report.data(),report.size());
    std::cout << "matched " << prefix << " visible_batch=" << scene.published << std::endl;
}

void run(Backend &backend, int kind, const Path &path, const Path &output, int frames, Clock::time_point start,
         bool profile, bool fullExtraction, Lighting lighting, int slowFrame, TourMode tourMode) {
    auto &cache = backend.cache();
    std::ofstream csv;
    csv.exceptions(std::ios::badbit | std::ios::failbit);
    csv.open(output);
    csv << "frame,phase,simulation_ms,stream_ms,extract_ms,prepare_ms,record_ms,submit_ms,wait_ms,gpu_ms,total_ms,draws,dispatches,"
           "input_triangles,device_bytes,uploaded_bytes,objects,cpu_ms,transforms_ms,sort_ms,read_ms,decode_ms,upload_ms,"
           "rebuilt_items,cache_hits,cache_misses,allocations,resident_ms,views_ms,commands_ms,rebuilt_instances,ring_bytes,overflow_clusters,"
           "requested,visible,backlog,queue_bytes,drain\n";
    std::ofstream stages;
    if (profile) {
        stages.exceptions(std::ios::failbit | std::ios::badbit);
        stages.open(output.string() + ".stages");
        stages << "frame,stage,gpu_ms\n";
    }
    auto ready = Clock::now();
    Scene scene(kind, path, lighting);
    Tour edit{backend, scene.world, scene.resources, scene.labels.get(), scene.sunlight, scene.windows};
    if (tourMode == TourMode::Replay) edit.reopen(path);
    if (kind == 4) scene.startStreaming(backend);
    r::FrameExtractor extractor;
    auto loaded = Clock::now();
    std::cout << "backend_ms=" << ms(ready - start) << " scene_ms=" << ms(loaded - ready) << std::endl;
    auto tour = loaded;
    for (int i = -5;; ++i) {
        if (i == 0)
            tour = Clock::now();
        float phase = i <= 0 ? 0.f : frames ? float(i) / frames : float(ms(Clock::now() - tour) / 60000.);
        const bool draining = phase >= 1;
        if (draining) {
            if (scene.published == scene.requests.size()) break;
            if (Clock::now() - scene.requests.back().requested > std::chrono::seconds(30))
                throw std::runtime_error("texture stream did not drain");
            phase = frames ? float(frames - 1) / frames : 1.f;
        }
        Sample s;
        scene.uploadMs = scene.readMs = 0;
        const auto before = cache.stats();
        const auto allocations = allocationCount();
        auto bytes = backend.bytes();
        auto a = Clock::now();
        scene.step(phase);
        auto b = Clock::now();
        const auto previouslyVisible = scene.published;
        if (kind == 4 && i >= 0)
            scene.streamStep(backend, i, !draining && i % 3 == 0, frames);
        auto c = Clock::now();
        r::ExtractionStats extraction;
        const auto number = std::uint64_t(i + 6);
        auto frame = take(fullExtraction ? r::extract(scene.world, scene.resources, number, &extraction)
                                         : extractor.extract(scene.world, scene.resources, number, &extraction));
        if (!frame->skipped.empty() || frame->items.empty())
            throw std::runtime_error("incomplete frame");
        if (!scene.retired.empty()) scene.queue->retire(std::move(scene.retired));
        auto d = Clock::now();
        double uploadMs;
        check(cache.prepare(*frame, &uploadMs));
        auto e = Clock::now();
        backend.draw(*frame, s);
        if (slowFrame >= 0 && (i == 0 || i == frames/2 || i == frames-1 || i == slowFrame ||
            (scene.published != previouslyVisible && (scene.published == 1 || scene.published == std::uint64_t((frames+2)/3)))))
            evidence(backend,scene,*frame,output.string()+"."+std::to_string(i));
        cache.complete(frame->key.frame, scene.resources);
        if (scene.queue && frames && i >= frames-1 && scene.published == scene.requests.size())
            scene.queue->close(); // Include the last retirement and thread join in this frame.
        auto end = Clock::now();
        if (scene.published && scene.requests[scene.published - 1].visible < 0) {
            auto& trace = scene.requests[scene.published - 1];
            trace.visible = i;
            trace.latency = ms(end - trace.requested);
        }
        const auto allocated = allocationCount() - allocations;
        const auto after = cache.stats();
        if (!s.draws || !std::isfinite(s.gpu) || s.gpu <= 0)
            throw std::runtime_error("missing GPU work");
        csv << i << ',' << phase << ',' << ms(b - a) << ',' << ms(c - b) << ',' << ms(d - c) << ',' << ms(e - d) << ',' << s.record
            << ',' << s.submit << ',' << s.wait << ',' << s.gpu << ',' << ms(end - a) << ',' << s.draws << ',' << s.dispatches << ','
            << s.triangles << ',';
        if (s.detailed) csv << s.allocated << ',' << backend.bytes() - bytes;
        else csv << ',';
        // Bistro input is predecoded RGBA; leave decode_ms empty, not a fictitious zero.
        csv << ',' << after.live << ',' << ms(e - a) + s.record + s.submit << ',' << extraction.transformsMs << ','
            << extraction.sortMs << ',' << scene.readMs << ",," << uploadMs + scene.uploadMs << ',' << extraction.rebuiltItems << ','
            << after.cacheHits - before.cacheHits << ',' << after.cacheMisses - before.cacheMisses << ',' << allocated << ',';
        if (s.detailed)
            csv << s.resident << ',' << s.views << ',' << s.commands << ',' << s.rebuiltInstances << ',' << s.ringUsed << ',' << s.overflow;
        else csv << ",,,,,";
        csv << ',' << scene.requests.size() << ',' << scene.published << ',' << scene.requests.size() - scene.published
            << ',' << (scene.queue ? scene.queue->stats().reservedBytes : 0) << ',' << draining << '\n';
        if (profile)
            backend.writeStages(stages, i);
        if (i == -1) {
            std::ofstream image;
            image.exceptions(std::ios::badbit | std::ios::failbit);
            image.open(output.string() + ".rgba", std::ios::binary);
            backend.capture(image);
        }
    }
    csv.close();
#ifndef HANIYA_TOUR_REPLAY
    if (tourMode == TourMode::Edit) {
        scene.step(0);
        edit.save(output.parent_path(), frames + 6);
    }
#endif
    if (scene.queue) {
        const auto stats = scene.queue->stats();
        std::cout << "peak_queue_bytes=" << stats.peakBytes << " retire_ms=" << stats.retirementMs << '\n';
        std::ofstream log;
        log.exceptions(std::ios::failbit | std::ios::badbit);
        log.open(output.string() + ".stream");
        log << "version,request_frame,visible_frame,worker_ms,latency_ms,digest\n";
        for (std::size_t i = 0; i < scene.requests.size(); ++i) {
            const auto& r = scene.requests[i];
            if (r.visible < r.frame) throw std::runtime_error("incomplete texture publication");
            log << i + 1 << ',' << r.frame << ',' << r.visible << ',' << r.workerMs << ',' << r.latency << ',' << r.digest << '\n';
        }
        log.close();
    }
}
} // namespace trial

int main(int argc, char **argv) try {
    const bool stages = argc == 7 && std::string(argv[6]) == "--stages";
    const bool reference = argc == 7 && std::string(argv[6]) == "--reference";
    const bool matchedFull = argc == 7 && std::string_view(argv[6]) == "--matched-full";
    const bool full = matchedFull || (argc == 7 && std::string_view(argv[6]) == "--full-extraction");
    const bool matchedEvidence = argc == 7 && std::string_view(argv[6]).starts_with("--matched-evidence=");
    const auto tour = argc == 7 && std::string_view(argv[6]) == "--edit-tour" ? trial::TourMode::Edit :
                      argc == 7 && std::string_view(argv[6]) == "--replay-tour" ? trial::TourMode::Replay : trial::TourMode::None;
    const bool verify = matchedEvidence || (argc == 7 && std::string_view(argv[6]).starts_with("--evidence="));
    auto lighting = trial::Lighting::Normal;
    if (argc == 7) {
        const std::string arg = argv[6];
        if (arg == "--all-lights") lighting = trial::Lighting::AllLights;
        if (arg == "--no-shadows") lighting = trial::Lighting::NoShadows;
        if (arg == "--unlit") lighting = trial::Lighting::Unlit;
        if (arg == "--matched" || matchedFull || matchedEvidence) lighting = trial::Lighting::Matched;
    }
    const bool diagnostic = lighting != trial::Lighting::Normal;
    if (argc != 6 && tour == trial::TourMode::None && !full && !verify && lighting != trial::Lighting::Matched &&
        !((stages || reference || diagnostic) && std::string(argv[1]) != "GL"))
        throw std::runtime_error("RenderTrial GL|adapter scene(1-4) inputDir output.csv frames(0=60s) "
                                 "[--stages|--reference|--full-extraction|--all-lights|--no-shadows|--unlit|"
                                 "--evidence=frame|--matched|--matched-full|--matched-evidence=frame|--edit-tour|--replay-tour]");
    if (diagnostic) std::cout << "diagnostic only: " << argv[6] << '\n';
    int kind = std::stoi(argv[2]), frames = std::stoi(argv[5]);
    if (lighting == trial::Lighting::Matched && (kind == 4 || !frames))
        throw std::runtime_error("matched diagnostics require a fixed S1-S3 workload");
    if (tour != trial::TourMode::None && ((kind != 1 && kind != 3) || frames != 120 || std::string_view(argv[1]) == "GL"))
        throw std::runtime_error("edit and replay require Vulkan and a 120-frame S1 or S3 tour");
#ifdef HANIYA_TOUR_REPLAY
    if (tour != trial::TourMode::Replay) throw std::runtime_error("this package only replays saved tours");
#endif
    const int slowFrame = verify ? std::stoi(std::string(argv[6]).substr(matchedEvidence ? 19 : 11)) :
                          tour != trial::TourMode::None ? 0 : -1;
    if (verify && (slowFrame < 0 || slowFrame >= frames)) throw std::runtime_error("invalid evidence phase");
    if (kind < 1 || kind > 4 || frames < 0 || std::filesystem::exists(argv[4]))
        throw std::runtime_error("bad scene, frame count or existing output");
    auto start = trial::Clock::now();
    std::unique_ptr<trial::Backend> backend;
    if (std::string(argv[1]) == "GL") {
#ifdef HANIYA_TRIAL_OPENGL
        backend = trial::createOpenGL(lighting == trial::Lighting::Matched);
#else
        throw std::runtime_error("OpenGL backend not built; configure with HANIYA_RENDER_OPENGL=ON");
#endif
    } else {
#ifdef HANIYA_TRIAL_VULKAN
        backend = trial::createVulkan(std::stoi(argv[1]), stages, reference, lighting);
#else
        throw std::runtime_error("Vulkan backend not built; configure with HANIYA_RENDER_VULKAN=ON");
#endif
    }
    trial::run(*backend, kind, argv[3], argv[4], frames, start, stages, full, lighting, slowFrame, tour);
    return 0;
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}
