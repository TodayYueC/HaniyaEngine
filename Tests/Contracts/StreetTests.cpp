// R06: one Lua module generates a street, places an imported model and adds a light and a lens.
// Bad indices, bad buffer lengths, missing files and failed commits leave no resources behind.
#include <Graphics/ModelImport.hpp>
#include <haniya/gameapi/Modules.hpp>
#include <haniya/render/Components.hpp>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>

using namespace haniya;
using gameapi::Modules;
using gameapi::Source;
using haniya::world::Error;
using haniya::world::Simulation;
using haniya::world::World;

#define CHECK(...) do { if (!(__VA_ARGS__)) throw std::runtime_error(std::string(#__VA_ARGS__) + " @ line " + std::to_string(__LINE__)); } while(false)

namespace {
std::filesystem::path samples;

const char* street = R"(-- A straight street: asphalt and a lane line in one mesh, houses from a model file.
local function road(segments, width, length)
    local pos, uv, asphalt, line = {}, {}, {}, {}
    local function vertex(x, y, z, u, v)
        pos[#pos + 1] = x; pos[#pos + 1] = y; pos[#pos + 1] = z
        uv[#uv + 1] = u; uv[#uv + 1] = v
        return #pos // 3
    end
    local function quad(list, a, b, c, d)
        for _, i in ipairs{a, b, d, a, d, c} do list[#list + 1] = i end
    end
    for i = 0, segments - 1 do
        local z0, z1 = -i * length, -(i + 1) * length
        local h = width / 2
        quad(asphalt, vertex(-h, 0, z0, 0, i), vertex(h, 0, z0, 1, i), vertex(-h, 0, z1, 0, i + 1), vertex(h, 0, z1, 1, i + 1))
        quad(line, vertex(-0.1, 0.01, z0, 0, 0), vertex(0.1, 0.01, z0, 1, 0), vertex(-0.1, 0.01, z1 + 1, 0, 1), vertex(0.1, 0.01, z1 + 1, 1, 1))
    end
    local indices = {}
    table.move(asphalt, 1, #asphalt, 1, indices)
    table.move(line, 1, #line, #indices + 1, indices)
    return {positions = pos, uvs = uv, indices = indices,
            submeshes = {{first = 1, count = #asphalt, slot = 1}, {first = #asphalt + 1, count = #line, slot = 2}}}
end

return {
    name = "street",
    register = function(api)
        api.system{
            name = "street.build", phase = "pregame",
            writes = {"core.Transform", "core.MeshInstance", "core.Light", "core.Lens", "core.Canvas"},
            run = function(ctx)
                if ctx.tick ~= 0 then return end
                local data = road(10, 6, 4)
                data.name = "road"
                local mesh = ctx:mesh(data)
                local asphalt = ctx:material{name = "asphalt", base_color = {0.08, 0.08, 0.09}, roughness = 0.9}
                local paint = ctx:material{name = "paint", base_color = {1, 0.8, 0.1}, roughness = 0.5}
                ctx:spawn{["core.Transform"] = {}, ["core.MeshInstance"] = {mesh = mesh, materials = {asphalt, paint}}}
                local house = ctx:model("Models/lodge.glb")
                for k, x in ipairs{-8, 8, -8} do
                    local again = ctx:model("Models/lodge.glb")
                    assert(again.mesh == house.mesh)
                    ctx:spawn{["core.Transform"] = {position = {x, 0, -k * 12}},
                              ["core.MeshInstance"] = {mesh = house.mesh, materials = house.materials, tint = {1, 0.9, 0.8, 1}}}
                end
                ctx:spawn{["core.Transform"] = {rotation = {-0.3826834, 0, 0, 0.9238795}}, ["core.Light"] = {kind = "directional", intensity = 3}}
                ctx:spawn{["core.Transform"] = {position = {0, 5, 10}}, ["core.Lens"] = {fov = 1.0, far = 200}}
                -- A minimap: a second camera in the corner and a 2D marker on its own layer.
                ctx:spawn{["core.Transform"] = {position = {0, 50, 0}, rotation = {-0.7071068, 0, 0, 0.7071068}},
                          ["core.Lens"] = {orthographic = true, height = 40, viewport = {0.75, 0, 0.25, 0.25}, order = 1, layers = 3}}
                local marker = ctx:material{name = "marker", shader = "pulse", params = {2, 0.5}, base_color = {1, 0, 0}}
                ctx:spawn{["core.Transform"] = {position = {0, 1, 0}},
                          ["core.MeshInstance"] = {mesh = mesh, materials = {marker, marker}, layers = 2, params = {0.25, 0, 0, 1}},
                          ["core.Canvas"] = {layer = 5, order = -1}}
                ctx:metric("road_triangles", #data.indices / 3)
                ctx:metric("house_height", house.high.y - house.low.y)
                --FAULT
            end,
        }
        api.system{
            name = "street.look", phase = "postgame", reads = {"core.MeshInstance", "core.Canvas", "core.Lens"},
            run = function(ctx)
                if ctx.tick ~= 1 then return end
                local count, canvases, corner = 0, 0, 0
                for id = 1, 64 do
                    for generation = 1, 2 do
                        local entity = (generation << 32) | (id - 1)
                        local instance = ctx:alive(entity) and ctx:get(entity, "core.MeshInstance")
                        if instance then count = count + 1 end
                        local canvas = ctx:alive(entity) and ctx:get(entity, "core.Canvas")
                        if canvas then
                            assert(canvas.layer == 5 and canvas.order == -1 and instance.params[1] == 0.25 and instance.params[4] == 1)
                            canvases = canvases + 1
                        end
                        local lens = ctx:alive(entity) and ctx:get(entity, "core.Lens")
                        if lens and lens.order == 1 then
                            assert(lens.viewport[1] == 0.75 and lens.viewport[4] == 0.25)
                            corner = corner + 1
                        end
                    end
                end
                ctx:metric("instances_seen", count)
                ctx:metric("canvases_seen", canvases)
                ctx:metric("corner_cameras", corner)
            end,
        }
    end,
}
)";

struct Street {
    World world;
    Simulation simulation{world};
    render::Resources resources;
    std::unique_ptr<Modules> modules;
    explicit Street(const std::string& fault = "", bool importer = true) {
        if (auto error = render::install(world)) throw std::runtime_error(error->message);
        std::string text = street;
        text.replace(text.find("--FAULT"), 7, fault);
        gameapi::Services services{&resources, {}};
        if (importer) services.importModel = [](std::string_view path) { return importModel(samples, path); };
        auto loaded = Modules::load(simulation, {{"street", "Modules/street.lua", text}}, {}, std::move(services));
        if (auto* error = std::get_if<Error>(&loaded)) throw std::runtime_error(error->path + ": " + error->message);
        modules = std::move(std::get<std::unique_ptr<Modules>>(loaded));
        if (auto error = simulation.start()) throw std::runtime_error(error->message);
    }
    // Runs the build tick and returns the error message, or empty on success.
    std::string build() {
        auto result = simulation.step();
        if (auto* error = std::get_if<Error>(&result)) return error->message;
        return {};
    }
    bool clean() const {
        const auto s = resources.stats();
        return s.meshes == 0 && s.materials == 0 && s.textures == 0 && s.pending == 0 && s.bytes == 0 && world.size() == 0;
    }
};

bool contains(const std::string& text, std::string_view part) { return text.find(part) != std::string::npos; }

void builds() {
    Street s;
    const auto error = s.build();
    if (!error.empty()) throw std::runtime_error(error);
    const auto stats = s.resources.stats();
    CHECK(stats.meshes == 2 && stats.materials == 4 && stats.pending == 0);
    CHECK(s.world.size() == 8);
    CHECK(s.modules->metrics().at("road_triangles") == 40);
    CHECK(s.modules->metrics().at("house_height") > 0);
    std::size_t instances = 0, lights = 0, lenses = 0;
    for (const auto h : s.world.pool(*s.world.typeNamed("core.MeshInstance"))->handles()) {
        const auto* instance = s.world.find<render::MeshInstance>(h);
        CHECK(!render::validate(*instance, s.resources));
        ++instances;
        if (s.world.find<render::Canvas>(h)) {
            const auto* marker = s.resources.material(instance->materials[0]);
            CHECK(marker->shader == "pulse" && marker->params[0] == 2 && marker->params[1] == .5f && marker->params[2] == 0);
            CHECK(instance->layers == 2 && s.world.find<render::Canvas>(h)->layer == 5 && instance->params[3] == 1);
        } else if (s.resources.name(instance->mesh) == "road") {
            const auto* road = s.resources.mesh(instance->mesh);
            CHECK(road->submeshes.size() == 2 && road->normals.size() == road->positions.size());
            const auto b = render::bounds(*road);
            CHECK(b.low.x == -3 && b.high.x == 3 && b.low.z == -40 && b.high.z == 0);
            CHECK(s.resources.name(instance->materials[1]) == "paint");
        } else {
            CHECK(s.resources.name(instance->mesh) == "Models/lodge.glb" && instance->tint.g == 0.9f);
        }
    }
    for (const auto h : s.world.pool(*s.world.typeNamed("core.Light"))->handles()) {
        CHECK(s.world.find<render::Light>(h)->intensity == 3);
        ++lights;
    }
    lenses = s.world.pool(*s.world.typeNamed("core.Lens"))->size();
    CHECK(instances == 5 && lights == 1 && lenses == 2);
    CHECK(s.build().empty());
    CHECK(s.modules->metrics().at("instances_seen") == 5);
    CHECK(s.modules->metrics().at("canvases_seen") == 1 && s.modules->metrics().at("corner_cameras") == 1);
    CHECK(contains(s.modules->describe(), "ctx:mesh{positions") && contains(s.modules->describe(), "core.MeshInstance {mesh"));
}

void rejects() {
    auto expect = [](const std::string& fault, std::string_view text, bool importer = true) {
        Street s(fault, importer);
        const auto error = s.build();
        if (!contains(error, text)) throw std::runtime_error("expected '" + std::string(text) + "', got '" + error + "'");
        if (!s.clean()) throw std::runtime_error("resources or entities left after: " + error);
    };
    // Every failure happens after the road, materials and the model were created in the same run.
    expect("ctx:mesh{positions = {0, 0, 0, 1, 0, 0, 0, 0, 1}, indices = {1, 2, 9}}",
           "Modules/street.lua:57: mesh.indices[3]: index 9 is outside 1..3 (indices start at 1)");
    expect("ctx:mesh{positions = {0, 0, 0, 1, 0, 0, 0, 0}, indices = {1, 2, 3}}", "mesh.positions: 8 numbers is not a multiple of 3");
    expect("ctx:mesh{positions = {0, 0, 0, 1, 0, 0, 0, 0, 1}, uvs = {0, 0, 1}, indices = {1, 2, 3}}",
           "mesh.uvs: 3 numbers for 3 vertices, expected 6");
    expect("ctx:mesh{positions = {0, 0, 0, 1, 0, 0, 0, 0, 1}, indices = {1, 2}}", "mesh.indices: 2 indices is not a multiple of 3");
    expect("ctx:mesh{positions = {0, 0, 0, 1, 0, 0, 0, 0, 1}, indices = {1, 2, 3}, submeshes = {{first = 1, count = 6}}}",
           "mesh.submeshes[1]: range is outside the indices");
    expect("ctx:model('Models/missing.glb')", "model Models/missing.glb: missing asset or outside scene root");
    expect("ctx:model('../CMakeLists.txt')", "outside scene root");
    expect("ctx:spawn{['core.MeshInstance'] = {mesh = asphalt}}", "core.MeshInstance.mesh: expected a mesh id, got a material id");
    expect("ctx:spawn{['core.MeshInstance'] = {mesh = mesh, materials = {asphalt}}}",
           "core.MeshInstance.materials[2]: the mesh uses this slot but no material is given");
    expect("ctx:material{base_color = {1, 1, 1}, roughness = 3}", "material.roughness: must be within 0..1");
    expect("ctx:material{shine = 1}", "material has no field shine");
    expect("ctx:texture{width = 2, height = 2, pixels = {255, 255}}", "texture.pixels: has 2 bytes, expected 16");
    expect("ctx:spawn{['core.Light'] = {kind = 'spot', inner = 1, outer = 0.5}}", "core.Light.outer: spot angles");
    expect("ctx:spawn{['core.Lens'] = {near = 5, far = 1}}", "core.Lens.far: needs 0 < near < far");
    expect("ctx:spawn{['core.Lens'] = {viewport = {0, 0, 1}}}", "core.Lens.viewport: expected 4 numbers, got 3");
    expect("ctx:spawn{['core.Lens'] = {viewport = {0.5, 0, 0.75, 1}}}", "core.Lens.viewport: must be a non-empty rectangle inside 0..1");
    expect("ctx:spawn{['core.Canvas'] = {layer = 1.5}}", "core.Canvas.layer: expected a 32-bit integer");
    expect("ctx:material{params = {1, 2, 3, 4, 5}}", "material.params: expected at most 4 numbers, got 5");
    expect("ctx:material{params = {0, 1 / 0}}", "material.params[2]: expected a finite number");
    // The run succeeds but the group commit fails: staged resources are rolled back with it.
    expect("ctx:destroy((7 << 32) | 50)", "slot 50 generation 7 is no longer alive");
    expect("", "model import is not enabled for this game", false);
}

void disabled() {
    World world;
    Simulation simulation(world);
    auto loaded = Modules::load(simulation, {{"bare", "Modules/bare.lua", R"(return {name = "bare", register = function(api)
        api.system{name = "bare.make", run = function(ctx) ctx:material{} end}
    end})"}});
    auto modules = std::move(std::get<std::unique_ptr<Modules>>(loaded));
    CHECK(!simulation.start());
    auto result = simulation.step();
    CHECK(std::holds_alternative<Error>(result) &&
          contains(std::get<Error>(result).message, "rendering is not enabled for this game"));
}

void imports() {
    auto result = importModel(samples, "Models/lodge.glb");
    CHECK(std::holds_alternative<render::ModelData>(result));
    const auto& model = std::get<render::ModelData>(result);
    CHECK(!render::validate(model.mesh) && model.materials.size() == 1);
    CHECK(model.mesh.indices.size() % 3 == 0 && model.mesh.positions.size() < model.mesh.indices.size());
    const auto b = render::bounds(model.mesh);
    CHECK(std::abs(b.low.x + b.high.x) < 1e-3f && b.high.y > b.low.y);
    auto missing = importModel(samples, "Models/none.obj");
    CHECK(std::holds_alternative<Error>(missing));
}
}

int main(int argc, char** argv) {
    try {
        if (argc < 2) throw std::runtime_error("usage: StreetTests <Samples dir>");
        samples = argv[1];
        imports();
        builds();
        rejects();
        disabled();
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
}
