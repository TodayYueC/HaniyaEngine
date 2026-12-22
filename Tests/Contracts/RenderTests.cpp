// Render descriptions: validation, transactional resources and the drawing components.
#include <haniya/render/Components.hpp>
#include <haniya/world/Simulation.hpp>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>

using namespace haniya::render;
using haniya::world::Phase;
using haniya::world::Simulation;
using haniya::world::StepContext;
using haniya::world::Transform;

#define CHECK(...) do { if (!(__VA_ARGS__)) throw std::runtime_error(std::string(#__VA_ARGS__) + " @ line " + std::to_string(__LINE__)); } while(false)

namespace {
template<class T> T value(Result<T> result) {
    if (auto* error = std::get_if<Error>(&result)) throw std::runtime_error(error->path + ": " + error->message);
    return std::get<T>(std::move(result));
}
template<class T> const Error* failure(const Result<T>& result) { return std::get_if<Error>(&result); }

MeshData quad() {
    MeshData m;
    m.positions = {{0, 0, 0}, {1, 0, 0}, {1, 0, -1}, {0, 0, -1}};
    m.uvs = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
    m.indices = {0, 1, 2, 0, 2, 3};
    return m;
}

void meshes() {
    CHECK(!validate(quad()));
    auto expect = [](MeshData m, std::string_view path, std::string_view text) {
        const auto error = validate(m);
        if (!error || error->path != path || error->message.find(text) == std::string::npos)
            throw std::runtime_error("expected " + std::string(path) + ": " + std::string(text) + ", got " +
                                     (error ? error->path + ": " + error->message : "success"));
    };
    auto m = quad();
    m.indices[4] = 9;
    expect(m, "mesh.indices[4]", "index 9 is outside 4 vertices");
    m = quad();
    m.indices.pop_back();
    expect(m, "mesh.indices", "5 indices is not a multiple of 3");
    m = quad();
    m.uvs.pop_back();
    expect(m, "mesh.uvs", "has 3 entries for 4 positions");
    m = quad();
    m.positions[2].y = NAN;
    expect(m, "mesh.positions[2]", "not finite");
    m = quad();
    m.tangents = {{1, 0, 0, 1}, {1, 0, 0, -1}, {0, 1, 0, 1}, {0, 0, 1, -1}};
    CHECK(!validate(m) && bytes(m) == bytes(quad()) + 4 * sizeof(Vec4));
    m.tangents.pop_back();
    expect(m, "mesh.tangents", "has 3 entries for 4 positions");
    m = quad();
    m.tangents = {{1, 0, 0, 1}, {0, 0, 0, 1}, {1, 0, 0, 1}, {1, 0, 0, 1}};
    expect(m, "mesh.tangents[1]", "nonzero xyz");
    m = quad();
    m.tangents = {{1, 0, 0, 1}, {1, 0, 0, 0.5f}, {1, 0, 0, 1}, {1, 0, 0, 1}};
    expect(m, "mesh.tangents[1]", "w in {-1, 1}");
    m = quad();
    m.tangents = {{NAN, 0, 0, 1}, {1, 0, 0, 1}, {1, 0, 0, 1}, {1, 0, 0, 1}};
    expect(m, "mesh.tangents[0]", "finite");
    m = quad();
    m.submeshes = {{0, 3, 0}, {3, 6, 1}};
    expect(m, "mesh.submeshes[1]", "outside the indices");
    m.submeshes = {{0, 3, 900}};
    CHECK(!validate(m));  // Any number of material slots.
    expect(MeshData{}, "mesh.positions", "no vertices");

    m = quad();
    CHECK(!computeNormals(m) && m.normals.size() == 4);
    for (const auto& n : m.normals) CHECK(std::abs(n.y - 1) < 1e-6f);
    const auto b = bounds(m);
    CHECK(b.low == Vec3{0, 0, -1} && b.high == Vec3{1, 0, 0});
    MeshData degenerate;
    degenerate.positions = {{0, 0, 0}, {0, 0, 0}, {0, 0, 0}};
    degenerate.indices = {0, 1, 2};
    CHECK(!computeNormals(degenerate) && degenerate.normals[0] == Vec3{0, 1, 0});
}

void textures() {
    TextureData t;
    t.width = 2;
    t.height = 2;
    t.pixels.assign(16, 255);
    CHECK(!validate(t));
    t.pixels.pop_back();
    const auto error = validate(t);
    CHECK(error && error->message == "has 15 bytes, expected 16");
    t.format = PixelFormat::R8;
    t.pixels.assign(4, 0);
    CHECK(!validate(t));
    t.width = 0;
    CHECK(validate(t) && validate(t)->code == ErrorCode::OutOfRange);
    MaterialData m;
    CHECK(!validate(m));
    m.roughness = 2;
    CHECK(validate(m) && validate(m)->path == "material.roughness");
}

void transactions() {
    Resources resources;
    TextureData pixels;
    pixels.width = pixels.height = 1;
    pixels.pixels = {255, 255, 255, 255};
    MeshHandle road;
    MaterialHandle paint;
    TextureHandle grain;
    {
        auto txn = resources.begin();
        road = value(txn.mesh(quad(), "road"));
        grain = value(txn.texture(pixels, "grain"));
        MaterialData m;
        m.baseTexture = grain;  // Usable inside the same transaction.
        paint = value(txn.material(m, "paint"));
        // Not visible before commit.
        CHECK(!resources.mesh(road) && resources.check(road)->message == "mesh is not committed yet");
        CHECK(resources.stats().pending == 3 && resources.stats().meshes == 0);
        CHECK(!txn.commit());
    }
    CHECK(resources.mesh(road) && resources.material(paint) && resources.name(road) == "road");
    CHECK(resources.stats().meshes == 1 && resources.stats().textures == 1 && resources.stats().pending == 0);
    const auto committedBytes = resources.stats().bytes;
    CHECK(committedBytes == bytes(quad()) + 4 + sizeof(MaterialData));

    // A failed creation leaves the transaction usable; dropping it rolls back everything.
    MeshHandle leaked;
    {
        auto txn = resources.begin();
        leaked = value(txn.mesh(quad(), "temp"));
        auto bad = quad();
        bad.indices[0] = 40;
        CHECK(failure(txn.mesh(bad))->path == "mesh.indices[0]");
        MaterialData m;
        m.baseTexture = TextureHandle{grain.slot, grain.generation + 1};
        CHECK(failure(txn.material(m))->path == "material.base_texture");
    }
    CHECK(resources.stats().meshes == 1 && resources.stats().bytes == committedBytes && resources.stats().pending == 0);
    CHECK(resources.check(leaked)->code == haniya::base::ErrorCode::StaleHandle);
    // The reused slot gets a new generation, so the rolled back handle never resolves.
    auto txn = resources.begin();
    const auto reused = value(txn.mesh(quad()));
    CHECK(!txn.commit());
    CHECK(reused.slot == leaked.slot && reused.generation != leaked.generation && !resources.mesh(leaked));

    // Pending textures of another transaction are not usable.
    auto a = resources.begin(), b = resources.begin();
    const auto other = value(a.texture(pixels));
    MaterialData uses;
    uses.baseTexture = other;
    CHECK(failure(b.material(uses))->path == "material.base_texture");
    a.rollback();
    CHECK(a.commit()->code == ErrorCode::Locked);

    CHECK(resources.release(grain)->code == ErrorCode::Conflict);
    CHECK(!resources.release(paint) && !resources.release(grain));
    CHECK(resources.release(grain)->code == ErrorCode::StaleHandle);
    CHECK(!resources.release(road) && resources.check(road));
    CHECK(resources.check(MeshHandle{})->code == ErrorCode::InvalidId);
}

void versionBounds() {
    Resources resources;
    auto tx = resources.begin();
    auto data = quad();
    data.positions.push_back({50, 0, 0});  // Unreferenced outlier.
    data.uvs.push_back({});
    auto mesh = value(tx.mesh(data));
    CHECK(resources.rangeBounds(mesh).empty());
    CHECK(!tx.commit());
    CHECK(resources.rangeBounds(mesh).size() == 1 && resources.rangeBounds(mesh)[0].high.x == 1);
    data.indices[0] = 4;
    data.submeshes = {{0, 3, 0}, {3, 3, 1}};
    {
        auto rollback = resources.begin();
        CHECK(!rollback.replace(mesh, data));
        CHECK(resources.rangeBounds(mesh)[0].high.x == 1);
    }
    CHECK(resources.rangeBounds(mesh)[0].high.x == 1);
    auto change = resources.begin();
    CHECK(!change.replace(mesh, data) && !change.commit());
    auto ranges = resources.rangeBounds(mesh);
    CHECK(ranges.size() == 2 && ranges[0].high.x == 50 && ranges[1].high.x == 1);
    CHECK(!resources.release(mesh) && resources.rangeBounds(mesh).empty());
}

void budgets() {
    Limits limits;
    limits.bytes = bytes(quad()) * 2 + 10;
    limits.vertices = 4;
    Resources resources(limits);
    auto txn = resources.begin();
    CHECK(!failure(txn.mesh(quad())) && !failure(txn.mesh(quad())));
    const auto third = txn.mesh(quad());
    const auto* error = failure(third);
    CHECK(error && error->code == ErrorCode::Exhausted && error->message.find("budget") != std::string::npos);
    txn.rollback();
    CHECK(resources.stats().bytes == 0);
    auto big = quad();
    big.positions.push_back({});
    big.uvs.push_back({});
    auto second = resources.begin();
    CHECK(failure(second.mesh(big))->code == ErrorCode::Exhausted);
}

void components() {
    World world;
    CHECK(!install(world) && world.hasComponentName("core.MeshInstance") && world.hasComponentName("core.Lens"));
    CHECK(install(world));  // Twice is a duplicate registration.
    Light light;
    CHECK(!validate(light));
    light.kind = LightKind::Spot;
    light.inner = .6f;
    light.outer = .5f;
    CHECK(validate(light)->path == "core.Light.outer");
    light.kind = LightKind::Point;
    light.range = 0;
    CHECK(validate(light)->path == "core.Light.range");
    Lens lens;
    CHECK(!validate(lens));
    lens.farPlane = .05f;
    CHECK(validate(lens)->path == "core.Lens.far");
    lens = {};
    lens.orthographic = true;
    lens.height = 0;
    CHECK(validate(lens)->path == "core.Lens.height");

    Resources resources;
    auto txn = resources.begin();
    auto twoSlots = quad();
    twoSlots.submeshes = {{0, 3, 0}, {3, 3, 2}};
    const auto mesh = value(txn.mesh(twoSlots));
    const auto material = value(txn.material({}));
    CHECK(!txn.commit());
    MeshInstance instance;
    instance.mesh = mesh;
    instance.materials[0] = material;
    const auto error = validate(instance, resources);
    CHECK(error && error->path == "core.MeshInstance.materials[2]");
    instance.materials[2] = material;
    CHECK(!validate(instance, resources));
    CHECK(!resources.release(mesh) && validate(instance, resources)->path == "core.MeshInstance.mesh");
}

void observers() {
    World world;
    Simulation simulation(world);
    std::vector<bool> seen;
    simulation.observeCommits([&](bool ok) { seen.push_back(ok); });
    int tick = 0;
    CHECK(!simulation.addSystem({"spawner", Phase::PreGame, {}, {}, {}, {}, [&](StepContext& ctx) -> Status {
        if (tick++ == 1) {
            auto t = ctx.commands().spawn();
            ctx.commands().setTransform(t, Transform{});
            ctx.commands().setTransform(t, Transform{});  // Second add of the same component fails at commit.
            ctx.commands().destroy(EntityHandle{world.id(), 99, 1});
        }
        return {};
    }}));
    CHECK(!simulation.start());
    CHECK(!failure(simulation.step()));
    CHECK(failure(simulation.step()));
    CHECK(seen == (std::vector<bool>{true, false}));
}
}

int main() {
    try {
        meshes();
        textures();
        transactions();
        versionBounds();
        budgets();
        components();
        observers();
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
}
