#include "Presentation.hpp"
#include "Engine/AssetInspection.hpp"
#include "Engine/AssetPath.hpp"
#include "Engine/Model.hpp"
#include "Engine/Simulation.hpp"

#include <charconv>
#include <cmath>
#include <map>
#include <numbers>
#include <stdexcept>
#include <tuple>
#include <utility>

namespace haniya::v1 {
namespace {
namespace fs = std::filesystem;
using V = base::Vec3;
using render::MeshData;
constexpr float pi = std::numbers::pi_v<float>;
constexpr float radians = pi / 180;

[[noreturn]] void fail(const base::Error& e) {
    throw std::runtime_error(std::string(base::codeName(e.code)) + " " + e.path + ": " + e.message);
}

void check(render::Status status) {
    if (status) fail(*status);
}

template<class T> T get(render::Result<T> result) {
    if (auto* error = std::get_if<base::Error>(&result)) fail(*error);
    return std::get<T>(std::move(result));
}

V vec(const Vec3& p) { return {p[0], p[1], p[2]}; }

float linear(float c) {
    return c <= .04045f ? c / 12.92f : std::pow((c + .055f) / 1.055f, 2.4f);
}

render::Color tint(const std::string& text) {
    unsigned rgb = 0x9bb2d3;
    if (text.size() == 7 && text.front() == '#') {
        const auto end = text.data() + text.size();
        const auto parsed = std::from_chars(text.data() + 1, end, rgb, 16);
        if (parsed.ec != std::errc{} || parsed.ptr != end) rgb = 0x9bb2d3;
    }
    auto channel = [](unsigned c) { return linear(float(c & 255) / 255); };
    return {channel(rgb >> 16), channel(rgb >> 8), channel(rgb)};
}

MeshData box() {
    MeshData m;
    const V axes[]{{1,0,0}, {0,1,0}, {0,0,1}};
    for (int i = 0; i < 3; ++i) {
        for (float sign : {-1.f, 1.f}) {
            const auto n = axes[i] * sign, p = n * .5f;
            const auto u = axes[(i+1)%3] * .5f, v = axes[(i+2)%3] * (.5f * sign);
            const auto a = std::uint32_t(m.positions.size());
            m.positions.insert(m.positions.end(), {p-u-v, p+u-v, p+u+v, p-u+v});
            m.normals.insert(m.normals.end(), 4, n);
            m.indices.insert(m.indices.end(), {a,a+1,a+2, a,a+2,a+3});
        }
    }
    return m;
}

MeshData sphere() {
    MeshData m;
    constexpr unsigned slices = 40, stacks = 20;
    for (unsigned j = 0; j <= stacks; ++j) {
        const float lat = pi * (float(j)/stacks - .5f);
        const float radius = j && j < stacks ? std::cos(lat) : 0;
        for (unsigned i = 0; i < slices; ++i) {
            const float lon = 2*pi*i/slices;
            const V n{radius*std::cos(lon), std::sin(lat), radius*std::sin(lon)};
            m.positions.push_back(n * .5f);
            m.normals.push_back(n);
            if (!j) continue;
            const auto a = (j-1)*slices + i, b = (j-1)*slices + (i+1)%slices;
            if (j != 1) m.indices.insert(m.indices.end(), {a,a+slices,b});
            if (j != stacks) m.indices.insert(m.indices.end(), {b,a+slices,b+slices});
        }
    }
    return m;
}

MeshData disc() {
    MeshData m;
    m.positions.push_back({});
    constexpr unsigned segments = 64;
    for (unsigned i = 0; i < segments; ++i) {
        const float a = 2*pi*i/segments;
        m.positions.push_back({.5f*std::cos(a), .5f*std::sin(a), 0});
        m.indices.insert(m.indices.end(), {0, i+1, (i+1)%segments+1});
    }
    m.normals.resize(m.positions.size(), {0,0,1});
    return m;
}

MeshData quad(unsigned columns, unsigned rows, unsigned frame, bool flip) {
    MeshData m;
    m.positions = {{-.5f,.5f,0}, {-.5f,-.5f,0}, {.5f,-.5f,0}, {.5f,.5f,0}};
    m.normals.resize(4, {0,0,1});
    m.indices = {0,1,2, 0,2,3};
    const unsigned x = frame % columns, y = frame / columns;
    float left = float(x)/columns, right = float(x+1)/columns;
    if (flip) std::swap(left, right);
    const float top = float(y)/rows, bottom = float(y+1)/rows;
    m.uvs = {{left,top}, {left,bottom}, {right,bottom}, {right,top}};
    return m;
}

MeshData model(const fs::path& file) {
    // v1 stores the final dimensions on the entity, not in the imported vertex stream.
    const auto geometry = loadGeometry(file);
    MeshData m;
    for (const auto& v : geometry.vertices) {
        m.indices.push_back(std::uint32_t(m.positions.size()));
        m.positions.push_back(vec(v.position));
        m.normals.push_back(vec(v.normal));
        m.colors.push_back({linear(v.color[0]), linear(v.color[1]), linear(v.color[2])});
    }
    return m;
}

world::Transform lookAt(V position, V target) {
    auto back = position - target;
    if (!(length(back) > 0)) throw std::invalid_argument("v1 camera position equals target");
    back = back * (1 / length(back));
    const V up = std::abs(back.y) > .99999f ? V{0,0,-1} : V{0,1,0};
    auto right = cross(up, back);
    right = right * (1 / length(right));
    auto pose = world::Transform::decompose({{right, cross(back, right), back}, position});
    if (!pose) throw std::invalid_argument("invalid v1 camera orientation");
    return *pose;
}

bool visible(const Entity& e) {
    return e.size[0] > 0 && (e.kind == "sphere" || e.kind == "disc" ||
        (e.size[1] > 0 && (e.kind == "rect" || (e.kind == "box" && e.size[2] > 0))));
}

world::Transform transform(const Entity& e, const world::Transform& camera, const render::Lens& lens) {
    const float w = e.size[0];
    if (e.flat()) {
        // Canvas uses the same view projection as 3D. Put the 960x540 logical surface
        // one unit in front of the eye, reversing v1's downward Y and clockwise angles.
        const float unit = (lens.orthographic ? lens.height : 2*std::tan(lens.fovY*.5f)) / 540;
        const V local{(e.position[0]-480)*unit, (270-e.position[1])*unit, -1};
        const float angle = e.kind == "rect" ? -e.rotation[2]*radians : 0;
        return {camera.position + rotate(camera.rotation, local),
                camera.rotation * base::axisAngle({0,0,1}, angle),
                {w*unit, (e.kind == "disc" ? w : e.size[1])*unit, 1}};
    }
    if (e.kind == "sphere") return {vec(e.position), {}, {w,w,w}};
    const auto& a = e.rotation;
    return {vec(e.position), base::axisAngle({0,0,1}, a[2]*radians) *
            base::axisAngle({0,1,0}, a[1]*radians) * base::axisAngle({1,0,0}, a[0]*radians), vec(e.size)};
}
}

struct Presentation::Impl {
    struct Binding {
        render::EntityHandle handle;
        std::string id, kind, modelPath, texture;
        render::MeshHandle mesh;
        render::MaterialHandle material;
        unsigned columns = 1, rows = 1;
    };
    render::Resources resources;
    render::World world;
    render::FrameExtractor extractor;
    render::EntityHandle camera;
    std::vector<Binding> bindings;
    std::map<std::tuple<unsigned,unsigned,unsigned,bool>, render::MeshHandle> poses;
    bool solids = false;

    Impl(const Scene& scene, const fs::path& file) {
        check(render::install(world));
        const auto root = fs::weakly_canonical(fs::absolute(file).parent_path());
        auto tx = resources.begin();
        std::map<std::string, render::MeshHandle> meshes;
        std::map<std::string, render::MaterialHandle> materials;
        std::map<std::string, std::pair<int,int>> dimensions;
        bindings.reserve(scene.entities.size());
        for (const auto& e : scene.entities) {
            Binding b{get(world.create()), e.id, e.kind, e.model, e.texture, {}, {}};
            if (e.animation && (e.kind != "rect" || e.texture.empty()))
                throw std::invalid_argument(e.id + ": sprite animation requires a textured rect");
            if (e.flat()) {
                check(world.add(b.handle, render::Canvas{0, std::int32_t(bindings.size())}));
            } else {
                solids = true;
            }
            const auto name = !e.texture.empty() ? e.texture : e.flat() ? "v1.canvas" : "v1.surface";
            auto& material = materials[name];
            if (!material) {
                render::MaterialData data;
                data.unlit = e.flat();
                if (!e.texture.empty()) {
                    const auto image = decodeSpriteImage(resolveAsset(root, e.texture));
                    dimensions[name] = {image.width, image.height};
                    render::TextureData texture;
                    texture.width = image.width;
                    texture.height = image.height;
                    texture.filter = render::Filter::Nearest;
                    texture.wrap = render::Wrap::Clamp;
                    texture.pixels.assign(image.pixels.get(), image.pixels.get() + image.width*image.height*4);
                    data.baseTexture = get(tx.texture(std::move(texture), name));
                    data.alpha = render::AlphaMode::Mask;
                    data.cutoff = .5f / 255; // Canvas still blends; discard only fully transparent pixels for IDs.
                }
                material = get(tx.material(data, name));
            }
            b.material = material;
            if (e.animation) {
                const auto [width,height] = dimensions.at(name);
                checkSpriteGrid(e, width, height);
                b.columns = e.animation->columns;
                b.rows = e.animation->rows;
            } else {
                const auto& key = e.model.empty() ? e.kind : e.model;
                auto& mesh = meshes[key];
                if (!mesh) {
                    MeshData data;
                    if (!e.model.empty()) data = model(resolveAsset(root, e.model));
                    else if (e.kind == "box") data = box();
                    else if (e.kind == "sphere") data = sphere();
                    else if (e.kind == "disc") data = disc();
                    else if (e.kind == "rect") data = quad(1,1,0,false);
                    else throw std::invalid_argument(e.id + ": unsupported v1 shape " + e.kind);
                    mesh = get(tx.mesh(std::move(data), key));
                }
                b.mesh = mesh;
            }
            bindings.push_back(std::move(b));
        }
        check(tx.commit());
        camera = get(world.create());
        check(world.add(camera, render::Lens{}));
        if (solids) {
            const auto sun = get(world.create());
            check(world.setTransform(sun, lookAt({-.48f,.84f,.25f}, {})));
            render::Light light;
            light.intensity = 3;
            check(world.add(sun, light));
        }
    }

    render::MeshHandle sprite(const Binding& b, Pose pose) {
        if (pose.frame >= std::uint64_t(b.columns)*b.rows)
            throw std::invalid_argument(b.id + ": animation frame outside sprite sheet");
        auto& mesh = poses[{b.columns,b.rows,pose.frame,pose.flipped}];
        if (!mesh) {
            auto tx = resources.begin();
            const auto handle = get(tx.mesh(quad(b.columns,b.rows,pose.frame,pose.flipped), "v1.sprite"));
            check(tx.commit());
            mesh = handle;
        }
        return mesh;
    }

    void setPose(render::EntityHandle handle, const world::Transform& pose) {
        const auto* previous = std::as_const(world).find<world::Transform>(handle);
        if (!previous || *previous != pose) check(world.setTransform(handle, pose));
    }

    void sync(const Scene& scene) {
        if (scene.entities.size() != bindings.size())
            throw std::invalid_argument("v1 scene entity count changed; recreate Presentation");
        const auto& rig = scene.camera;
        const auto eye = solids ? lookAt(vec(rig.position), vec(rig.target)) : world::Transform{{0,0,1}};
        render::Lens lens;
        lens.nearPlane = .01f;
        lens.orthographic = !solids || rig.orthographic;
        lens.height = solids ? rig.span : 540;
        lens.fovY = rig.fov * radians;
        check(render::validate(lens));
        setPose(camera, eye);
        *world.find<render::Lens>(camera) = lens;
        for (std::size_t i = 0; i < bindings.size(); ++i) {
            const auto& b = bindings[i];
            const auto& e = scene.entities[i];
            if (e.id != b.id || e.kind != b.kind || e.texture != b.texture || e.model != b.modelPath ||
                bool(e.animation) != !b.mesh ||
                (e.animation && (e.animation->columns != b.columns || e.animation->rows != b.rows)))
                throw std::invalid_argument(b.id + ": v1 scene binding changed; recreate Presentation");
            auto* instance = world.find<render::MeshInstance>(b.handle);
            if (!visible(e)) {
                if (instance) check(world.remove<render::MeshInstance>(b.handle));
                continue;
            }
            setPose(b.handle, transform(e, eye, lens));
            render::MeshInstance draw;
            draw.mesh = b.mesh ? b.mesh : sprite(b, e.pose);
            draw.materials[0] = b.material;
            draw.tint = tint(e.color);
            draw.castShadows = false;
            if (instance) *instance = draw;
            else check(world.add(b.handle, draw));
        }
    }
};

Presentation::Presentation(const Scene& scene, const fs::path& file)
    : impl_(std::make_unique<Impl>(scene, file)) {}
Presentation::~Presentation() = default;

std::shared_ptr<const render::Frame> Presentation::frame(const Simulation& simulation, std::uint64_t number, const Overlay& overlay) {
    impl_->sync(simulation.world());
    if (overlay) overlay(impl_->world, impl_->camera);
    auto snapshot = get(impl_->extractor.extract(impl_->world, impl_->resources, number, nullptr, simulation.ticks()));
    if (!snapshot->skipped.empty()) fail(snapshot->skipped.front().error);
    return snapshot;
}

render::Resources& Presentation::resources() { return impl_->resources; }

std::shared_ptr<const render::Frame> Presentation::editorFrame(const Scene& view, std::uint64_t number) {
    impl_->sync(view);
    auto snapshot = get(impl_->extractor.extract(impl_->world, impl_->resources, number));
    if (!snapshot->skipped.empty()) fail(snapshot->skipped.front().error);
    return snapshot;
}

std::string Presentation::entityId(render::EntityHandle handle) const {
    if (handle.slot >= impl_->bindings.size()) return {};
    const auto& binding = impl_->bindings[handle.slot];
    return binding.handle == handle ? binding.id : std::string{};
}
}
