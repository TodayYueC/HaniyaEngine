#include <haniya/content/Graph.hpp>
#include <haniya/content/Geometry.hpp>
#include <haniya/gameapi/Modules.hpp>
#include <haniya/render/Components.hpp>
#include <algorithm>
#include <array>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace c = haniya::content;
namespace g = haniya::gameapi;
namespace r = haniya::render;
namespace w = haniya::world;
#define CHECK(...) do { if (!(__VA_ARGS__)) throw std::runtime_error(#__VA_ARGS__ " at " + std::to_string(__LINE__)); } while(false)

template<class T> T take(c::Result<T> result) {
    if (auto* e = std::get_if<c::Error>(&result)) throw std::runtime_error(e->path + ": " + e->message);
    return std::get<T>(std::move(result));
}
void ok(c::Status status) {
    if (status) throw std::runtime_error(status->path + ": " + status->message);
}

void graph() {
    auto registry = c::Registry::standard();
    std::vector<c::Node> nodes{
        {"sign","paint",{},{"board","pattern"},c::Lifetime::Load,0,"scene.lua:3"},
        {"pattern","checker",{{"width",4},{"height",4},{"tile",1}},{},c::Lifetime::Load,42,"scene.lua:4"},
        {"board","panel",{{"width",2}},{}},
        {"crate","box",{{"height",4}},{}}
    };
    c::Graph plan("foundry");
    ok(plan.update(registry,nodes,11));
    CHECK(plan.evaluated() == 4);
    auto old = plan.products();
    const auto& shape = std::get<c::ModelAsset>(*old.at("crate").value);
    CHECK(shape.facts.bounds.high.y == 2 && shape.meshes[0].data.positions.size() == 24);
    auto mesh = shape.meshes[0].data;
    ok(r::computeNormals(mesh));
    CHECK(mesh.normals == shape.meshes[0].data.normals);
    ok(c::smoothNormals(mesh));
    CHECK(mesh.uvs == shape.meshes[0].data.uvs && mesh.indices == shape.meshes[0].data.indices);
    CHECK(mesh.normals != shape.meshes[0].data.normals);
    for (std::size_t i = 0; i < mesh.positions.size(); ++i) {
        CHECK(std::abs(length(mesh.normals[i])-1) < 1e-5f);
        for (std::size_t j = 0; j < i; ++j)
            if (mesh.positions[i] == mesh.positions[j]) CHECK(mesh.normals[i] == mesh.normals[j]);
    }
    c::Collector collector;
    ok(old.at("sign").publish("sign",collector));
    CHECK(collector.models.at("sign").images.size() == 1);
    std::reverse(nodes.begin(),nodes.end());
    ok(plan.update(registry,nodes,11));
    CHECK(!plan.evaluated() && plan.products().at("sign").value == old.at("sign").value);
    nodes[1].params["width"] = 6;
    ok(plan.update(registry,nodes,11));
    CHECK(plan.evaluated() == 2 && plan.products().at("sign").id == old.at("sign").id);
    CHECK(plan.products().at("crate").value == old.at("crate").value);
    CHECK(std::get<c::ModelAsset>(*old.at("sign").value).facts.bounds.high.x == 1);
    CHECK(std::get<c::ModelAsset>(*plan.products().at("sign").value).facts.bounds.high.x == 3);
    ok(plan.update(registry,nodes,15));
    CHECK(plan.evaluated() == 2);
    c::Graph again("foundry");
    ok(again.update(registry,nodes,15));
    CHECK(again.products().at("sign").recipe == plan.products().at("sign").recipe);
    CHECK(*again.products().at("sign").value == *plan.products().at("sign").value);

    auto committed = plan.products().at("sign").value;
    nodes[3].lifetime = c::Lifetime::Static;
    CHECK(plan.update(registry,nodes)->code == c::ErrorCode::Undeclared);
    nodes[3].lifetime = c::Lifetime::Load;
    nodes[3].inputs[1] = "sign";
    auto cycle = plan.update(registry,nodes);
    CHECK(cycle && cycle->code == c::ErrorCode::Cycle && cycle->message.find("sign -> sign") != std::string::npos);
    nodes[3].inputs[1] = "unknown";
    CHECK(plan.update(registry,nodes)->code == c::ErrorCode::Undeclared);
    nodes[3].inputs[1] = "pattern";
    nodes[2].params["tile"] = 0;
    auto invalid = plan.update(registry,nodes);
    CHECK(invalid && invalid->path.find("scene.lua:4") != std::string::npos);
    CHECK(plan.products().at("sign").value == committed);
    nodes[2].params["tile"] = 1;
    c::Graph small("small", 2);
    CHECK(small.update(registry,nodes)->code == c::ErrorCode::OutOfRange && small.products().empty());

    ok(registry.add("game.flash",{1,{},0,[](const c::Request& request) -> c::Result<c::Value> {
        c::ImageAsset image;
        image.texture.width = image.texture.height = 1;
        image.texture.pixels = {std::uint8_t(request.tick->value),0,0,255};
        return c::Value{image};
    }}));
    nodes.push_back({"light","game.flash",{},{},c::Lifetime::Dynamic});
    ok(plan.update(registry,nodes,15,{17}));
    CHECK(plan.evaluated() == 1);
    ok(plan.update(registry,nodes,15,{17}));
    CHECK(plan.evaluated() == 0);
    ok(plan.update(registry,nodes,15,{18}));
    CHECK(plan.evaluated() == 1 && std::get<c::ImageAsset>(*plan.products().at("light").value).texture.pixels[0] == 18);
}

void contours() {
    using Rings = std::vector<c::Contour>;
    using Point = std::array<float,3>;
    auto verify = [](const Rings& rings, float area, float depth) {
        auto m = take(c::polygon(rings,depth));
        std::map<std::pair<Point,Point>,int> edges;
        double top = 0, volume = 0;
        for (std::size_t i = 0; i < m.indices.size(); i += 3) {
            auto a = m.positions[m.indices[i]], b = m.positions[m.indices[i+1]], d = m.positions[m.indices[i+2]];
            auto normal = cross(b-a,d-a);
            if (normal.z > 0) top += normal.z/2;
            volume += dot(a,cross(b,d))/6.;
            for (int j = 0; j < 3; ++j) {
                auto v = m.indices[i+j];
                CHECK(dot(normal,m.normals[v]) > 0);
                CHECK(m.uvs[v].x >= 0 && m.uvs[v].x <= 1 && m.uvs[v].y >= 0 && m.uvs[v].y <= 1);
                auto p = m.positions[v], q = m.positions[m.indices[i+(j+1)%3]];
                ++edges[{{p.x,p.y,p.z},{q.x,q.y,q.z}}];
            }
        }
        CHECK(std::abs(top-area) < 1e-5 && std::abs(volume-area*depth) < 1e-5);
        if (depth > 0)
            for (const auto& [edge,count] : edges)
                CHECK(count == 1 && edges.at({edge.second,edge.first}) == 1);
    };
    c::Contour outer{{0,0},{5,0},{5,4},{0,4}}, hole{{1,1},{3,1},{3,3},{1,3}};
    verify({outer,hole},16,0);
    verify({outer,hole},16,2);
    std::reverse(outer.begin(),outer.end());
    verify({outer,hole},16,2);
    verify({{{0,0},{3,0},{3,1},{1,1},{1,3},{0,3}}},5,3);
    auto reject = [](const Rings& rings) { CHECK(std::holds_alternative<c::Error>(c::polygon(rings))); };
    reject({});
    reject({{{0,0},{1,1},{0,1},{1,0}}});
    reject({{{0,0},{1,0},{1,0},{0,1}}});
    reject({outer,{{5,1},{4,1},{4,2}}});
    reject({outer,{{6,1},{7,1},{7,2}}});
    reject({outer,hole,{{1.5f,1.5f},{2,2},{1.5f,2}}});
    reject({c::Contour(c::maxContourPoints+1)});
}

void geometry() {
    const c::Cubic curve{{0,1,0},{1,1,-2},{-1,1,-4},{0,1,-6}};
    CHECK(curve.point(0) == curve.a && curve.point(1) == curve.d);
    auto strip = take(c::ribbon(curve,.5f,32));
    CHECK(strip.positions.size() == 66 && strip.indices.size() == 192);
    CHECK(strip.uvs.front() == r::Vec2{0,0} && strip.uvs.back() == r::Vec2{1,1});
    for (std::size_t i = 0; i < strip.positions.size(); i += 2) {
        auto distance = haniya::base::length(strip.positions[i]-strip.positions[i+1]);
        CHECK(std::abs(distance-.5f) < 1e-5f);
        if (i) CHECK(strip.uvs[i].y > strip.uvs[i-2].y);
    }
    for (std::size_t i = 0; i < strip.indices.size(); i += 3) {
        auto a = strip.positions[strip.indices[i]], b = strip.positions[strip.indices[i+1]];
        CHECK(cross(b-a,strip.positions[strip.indices[i+2]]-a).y > 0);
    }
    CHECK(std::holds_alternative<c::Error>(c::ribbon({},1,8)));
    CHECK(std::holds_alternative<c::Error>(c::ribbon(curve,0,8)));
    CHECK(std::holds_alternative<c::Error>(c::ribbon(curve,1,0)));
    CHECK(std::holds_alternative<c::Error>(c::ribbon(curve,40,32)));
    c::Graph graph("geometry");
    const auto registry = c::Registry::standard();
    std::vector<c::Node> nodes{
        {"strip","ribbon",{{"control1",1},{"control2",-1},{"length",6},{"width",.5}},{}},
        {"pattern","checker",{},{}},
        {"painted","paint",{},{"strip","pattern"}},
        {"both","combine",{},{"painted","painted"}}
    };
    ok(graph.update(registry,nodes));
    const auto& model = std::get<c::ModelAsset>(*graph.products().at("both").value);
    const auto& mesh = model.meshes[0].data;
    CHECK(mesh.submeshes == std::vector<r::Submesh>{{0,96,0},{96,96,1}});
    CHECK(mesh.indices[96] == 34 && mesh.uvs.size() == mesh.positions.size());
    CHECK(model.materials[0].textures[0].image == 0 && model.materials[1].textures[0].image == 1);
    auto four = take(c::combine(model,model));
    auto eight = take(c::combine(four,four));
    CHECK(std::get<c::Error>(c::combine(eight,model)).code == c::ErrorCode::OutOfRange);
}

void module(const char* path) {
    std::ifstream file(path);
    CHECK(file.good());
    const std::string source(std::istreambuf_iterator<char>{file},{});
    g::Source input{"foundry","Modules/foundry.lua",source};
    w::World world;
    w::Simulation simulation(world);
    r::Resources resources;
    ok(r::install(world));
    ok(w::installOrigins(world));
    auto modules = take(g::Modules::load(simulation,{input},{},{&resources,{}}));
    const auto before = modules->describe();
    CHECK(before.find("ctx:generated") != std::string::npos);
    ok(simulation.seed(77));
    ok(simulation.start());
    auto step = take(simulation.step());
    CHECK(step.spawned.size() == 4);
    CHECK(w::originOf(world,step.spawned[0])->member == "crate");
    CHECK(w::originOf(world,step.spawned[1])->member == "sign");
    CHECK(world.has<r::Canvas>(step.spawned[1]));
    auto* draw = world.find<r::MeshInstance>(step.spawned[1]);
    CHECK(draw && resources.mesh(draw->mesh));
    auto* mat = resources.material(draw->materials[0]);
    CHECK(mat && resources.texture(mat->baseTexture));
    const auto oldMesh = draw->mesh;
    const auto oldTexture = mat->baseTexture;
    const auto oldPixels = resources.share(oldTexture);
    const auto oldCrate = world.find<r::MeshInstance>(step.spawned[0])->mesh;
    const auto bytes = resources.stats().bytes;
    draw->tint = {.25f,.5f,.75f,1};
    const auto bindings = modules->bindings();
    // Same fixture runs in the Windows and Linux matrices. These diagnostics
    // freeze normalized content, not the machine's handles or source location.
    auto bound = [&](const char* id, const char* digest) {
        return std::find(bindings.begin(),bindings.end(),w::Binding{"generator",id,digest}) != bindings.end();
    };
    CHECK(bound("8a77ef1acc26924e0eb09352da4739eb","ce6d6870a8751ce4"));
    CHECK(bound("6388aae2f4d52120637bd0c336d984f7","9f38f6b14903d29d"));
    const auto position = input.text.find("tile=8");
    CHECK(position != input.text.npos);
    input.text.replace(position,6,"tile=0");
    auto error = modules->reload({input});
    CHECK(error && error->path.find("foundry.lua:6") != std::string::npos);
    CHECK(modules->bindings() == bindings && !modules->reloads());
    CHECK(world.find<r::MeshInstance>(step.spawned[1])->mesh == oldMesh);
    input.text = source;
    input.text.replace(position,6,"tile=os.time()");
    CHECK(modules->reload({input}));
    CHECK(modules->bindings() == bindings);
    input.text = source;
    input.text.replace(position,6,"tile=4");
    ok(modules->reload({input}));
    CHECK(modules->reloads() == 1 && modules->bindings() != bindings);
    draw = world.find<r::MeshInstance>(step.spawned[1]);
    CHECK(draw->mesh != oldMesh && !resources.mesh(oldMesh) && !resources.texture(oldTexture));
    CHECK(draw->tint == r::Color{.25f,.5f,.75f,1});
    CHECK(world.find<r::MeshInstance>(step.spawned[0])->mesh == oldCrate);
    const auto newTexture = resources.material(draw->materials[0])->baseTexture;
    CHECK(oldPixels->pixels != resources.texture(newTexture)->pixels);
    CHECK(resources.stats().bytes == bytes && !resources.stats().pending);
    const auto after = draw->mesh;
    input.text.replace(input.text.find("key=\"sign\""),10,"key=\"other\"");
    CHECK(modules->reload({input})->code == c::ErrorCode::Conflict);
    CHECK(world.find<r::MeshInstance>(step.spawned[1])->mesh == after && !resources.stats().pending);
    CHECK(take(simulation.step()).spawned.empty());
}

int main(int argc, char** argv) try {
    CHECK(argc == 2);
    graph();
    contours();
    geometry();
    module(argv[1]);
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
