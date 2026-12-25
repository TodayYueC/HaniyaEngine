#include <haniya/authoring/Overrides.hpp>
#include <haniya/content/Graph.hpp>
#include <haniya/content/Geometry.hpp>
#include <haniya/gameapi/Modules.hpp>
#include <haniya/render/Components.hpp>
#include <algorithm>
#include <array>
#include <fstream>
#include <iostream>
#include <random>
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
    c::Graph small("small", {2});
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
    reject({c::Contour(2049)});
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
    // Past the eight slots meshes used to stop at.
    auto sixteen = take(c::combine(eight,eight));
    CHECK(sixteen.meshes[0].data.submeshes.size() == 16 && sixteen.meshes[0].data.submeshes.back().slot == 15 && !c::validate(sixteen));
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
    auto clockErr = modules->reload({input});
    CHECK(clockErr && clockErr->code == c::ErrorCode::Undeclared && clockErr->message.find("foundry.lua:6") != std::string::npos);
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

void p01AuditAndOperators() {
    // 1. C++ Request audit, declared files, upstream rename cache hit, and evaluatedByLifetime.
    auto reg = c::Registry::standard();
    std::map<std::string, std::vector<std::uint8_t>, std::less<>> files{
        {"Data/scale.bin", {2}},
        {"Data/secret.bin", {99}},
    };
    c::FileReader reader = [&](std::string_view p) -> c::Result<std::vector<std::uint8_t>> {
        auto it = files.find(p);
        if (it == files.end()) return c::Error{c::ErrorCode::MissingInput, std::string(p), "not found"};
        return it->second;
    };
    ok(reg.add("game.from_file", {1, {{"bias", 0}}, 0, [](const c::Request& r) -> c::Result<c::Value> {
        auto data = r.readFile("Data/scale.bin");
        if (auto* err = std::get_if<c::Error>(&data)) return *err;
        const float w = float(std::get<std::vector<std::uint8_t>>(data)[0]) + float(r.params.at("bias"));
        c::ModelAsset m;
        haniya::render::MeshData md;
        md.positions = {{0,0,0},{w,0,0},{w,1,0},{0,1,0}};
        md.normals = {{0,0,1},{0,0,1},{0,0,1},{0,0,1}};
        md.uvs = {{0,0},{1,0},{1,1},{0,1}};
        md.indices = {0,1,2,0,2,3};
        m.meshes.push_back({"mesh/body","body",std::move(md),{0}});
        m.materials.push_back({"material/surface","surface",{},{}});
        m.nodes.push_back({"node/body","body",-1,{},{0}});
        ok(c::normalize(m));
        return c::Value{std::move(m)};
    }}));
    ok(reg.add("game.bad_file", {1, {}, 0, [](const c::Request& r) -> c::Result<c::Value> {
        auto data = r.readFile("Data/secret.bin");
        if (auto* err = std::get_if<c::Error>(&data)) return *err;
        return c::Error{c::ErrorCode::InvalidValue, "bad", "should have failed"};
    }}));
    ok(reg.add("game.bad_clock", {1, {}, 0, [](const c::Request& r) -> c::Result<c::Value> {
        return r.readClock("wall clock");
    }}));
    ok(reg.add("game.bad_tick", {1, {}, 0, [](const c::Request& r) -> c::Result<c::Value> {
        auto t = r.readTick();
        if (auto* err = std::get_if<c::Error>(&t)) return *err;
        return c::Error{c::ErrorCode::InvalidValue, "bad", "should have failed"};
    }}));

    c::Graph gr("audit");
    c::Node fileNode{"a", "game.from_file", {}, {}, c::Lifetime::Static, 0, "test:1"};
    fileNode.declaredFiles = {"Data/scale.bin"};
    auto one = [](const c::Node& n) { return std::span<const c::Node>(&n, 1); };
    ok(gr.update(reg, one(fileNode), 1, {}, reader));
    CHECK(gr.evaluated() == 1 && gr.evaluatedByLifetime(c::Lifetime::Static) == 1);
    const auto d1 = gr.products().at("a").fingerprint;
    ok(gr.update(reg, one(fileNode), 99, {5}, reader));
    CHECK(gr.evaluated() == 0 && gr.cached() == 1);
    files["Data/scale.bin"] = {4};
    ok(gr.update(reg, one(fileNode), 99, {5}, reader));
    CHECK(gr.evaluated() == 1 && gr.products().at("a").fingerprint != d1);

    // Upstream rename / rule rewrite with identical output -> downstream cache hit.
    std::vector<c::Node> chain{
        {"src_v1", "box", {{"width", 2}}, {}, c::Lifetime::Static, 0, "t:1"},
        {"smoothed", "smooth", {}, {"src_v1"}, c::Lifetime::Static, 0, "t:2"},
    };
    ok(gr.update(reg, chain));
    CHECK(gr.evaluated() == 2);
    const auto oldSmoothed = gr.products().at("smoothed").value;
    chain[0].key = "src_v2";
    chain[1].inputs = {"src_v2"};
    ok(gr.update(reg, chain));
    CHECK(gr.evaluated() == 0 && gr.products().at("smoothed").value == oldSmoothed);

    // A wrong parameter: what the operator takes, or what this one expects.
    const auto refused = [&](c::Node n) { return gr.update(reg, one(n))->message; };
    c::Node misnamed{"m", "box", {}, {}, c::Lifetime::Static, 0, "t:3"};
    misnamed.arrays["size"] = {2, 2, 2};
    CHECK(refused(misnamed).starts_with("size is not a parameter of box, which takes ") && refused(misnamed).find("width") != std::string::npos);
    misnamed.arrays.clear();
    misnamed.options["width"] = "2";
    CHECK(refused(misnamed) == "parameter width of box expects a number");

    // Audit rejections in C++ Request.
    c::Node badF{"bf", "game.bad_file", {}, {}, c::Lifetime::Static, 0, "t:10"};
    CHECK(gr.update(reg, one(badF), 0, {}, reader)->code == c::ErrorCode::Undeclared);
    c::Node badC{"bc", "game.bad_clock", {}, {}, c::Lifetime::Static, 0, "t:11"};
    CHECK(gr.update(reg, one(badC), 0, {}, reader)->code == c::ErrorCode::Undeclared);
    c::Node badT{"bt", "game.bad_tick", {}, {}, c::Lifetime::Load, 0, "t:12"};
    CHECK(gr.update(reg, one(badT), 0, {}, reader)->code == c::ErrorCode::Undeclared);

    // 2. Lua custom operators, fluent api.gen, full audit, multi-slot manual override, and Authoring bridge.
    w::World world;
    w::Simulation sim(world);
    r::Resources res;
    ok(r::install(world));
    ok(w::installOrigins(world));
    g::Services svc;
    svc.resources = &res;
    svc.readFile = reader;
    svc.registerOperators = [](c::Registry& regOut) -> c::Status {
        return regOut.add("host.unit", {1, {{"w", 1}}, 0, [](const c::Request& req) -> c::Result<c::Value> {
            const float w = float(req.params.at("w"));
            c::ModelAsset m;
            r::MeshData md;
            md.positions = {{0,0,0},{w,0,0},{w,w,0},{0,w,0}};
            md.normals = {{0,0,1},{0,0,1},{0,0,1},{0,0,1}};
            md.uvs = {{0,0},{1,0},{1,1},{0,1}};
            md.indices = {0,1,2,0,2,3};
            m.meshes.push_back({"mesh/body","body",std::move(md),{0}});
            m.materials.push_back({"material/surface","surface",{},{}});
            m.nodes.push_back({"node/body","body",-1,{},{0}});
            ok(c::normalize(m));
            return c::Value{std::move(m)};
        }});
    };

    const std::string baseLua = R"(
local CONST_BIAS = 0.5
return {
    name = "demo",
    register = function(api)
        api.operator{
            name = "demo.wedge",
            version = 1,
            params = {scale = 1},
            output = "model",
            summary = "Deterministic Lua wedge.",
            evaluate = function(req)
                local bytes = req:file("Data/scale.bin")
                local s = req.params.scale * (string.byte(bytes, 1) * 0.25) + CONST_BIAS
                local sorted = {}
                for k, v in pairs({b = 2, a = 1}) do sorted[#sorted + 1] = k .. v end
                assert(sorted[1] == "a1" and sorted[2] == "b2")
                local r = req:random() * 0.01
                return req:mesh{
                    positions = {0,0,0, s+r,0,0, 0,s,0},
                    indices = {1,2,3},
                    uvs = {0,0, 1,0, 0,1}
                }
            end
        }
        local a = api.gen["demo.wedge"]{scale = 1, files = {"Data/scale.bin"}}
        local b = api.gen["host.unit"]{w = 2}
        local both = a:combine(b)
        api.generator("pair", both, {seed = 4294967300, member = {"B17", "east", "W03"}})
        api.generator{key = "rawimg", op = "image", params = {width = 2, height = 1},
                      arrays = {pixels = {255,0,0,255, 0,255,0,255}}}
        api.system{
            name = "demo.build", phase = "pregame",
            writes = {"core.Transform", "core.MeshInstance"},
            run = function(ctx)
                if ctx.tick ~= 0 then return end
                local m = ctx:generated("pair")
                local info = ctx:generatedData("pair")
                assert(info.kind == "model" and info.triangles == 3)
                local img = ctx:generatedData("rawimg")
                assert(img.kind == "image" and img.width == 2 and img.pixels[1] == 255)
                ctx:spawn({
                    ["core.Transform"] = {position = {1, 2, 3}},
                    ["core.MeshInstance"] = {mesh = m.mesh, materials = m.materials, tint = {0.4, 0.5, 0.6, 1}}
                }, "B17/east/W03")
            end
        }
    end
}
)";
    auto mods = take(g::Modules::load(sim, {{"demo", "Modules/demo.lua", baseLua}}, {}, svc));
    const auto desc = mods->describe();
    CHECK(desc.find("\"demo.wedge\"") != std::string::npos && desc.find("\"host.unit\"") != std::string::npos);
    CHECK(desc.find("\"B17\"") != std::string::npos && desc.find("api.operator") != std::string::npos);
    ok(sim.start());
    auto st = take(sim.step());
    CHECK(st.spawned.size() == 1);
    const auto ent = st.spawned[0];
    CHECK(w::originOf(world, ent)->member == "B17/east/W03");
    auto* inst = world.find<r::MeshInstance>(ent);
    CHECK(inst && inst->materials[0] && inst->materials[1]);

    // Override slot 0 manually while leaving slot 1 on the generated material.
    auto tx = res.begin();
    const auto customMat = take(tx.material({{0.1f, 0.2f, 0.9f, 1.f}}, "manual_slot0"));
    ok(tx.commit());
    inst->materials[0] = customMat;
    const auto oldSlot1 = inst->materials[1];
    const auto oldMesh = inst->mesh;

    // Reorder generators -> 0 semantic change, live handles stay identical.
    auto reordered = baseLua;
    const auto p1 = reordered.find("api.generator(\"pair\"");
    const auto p2 = reordered.find("api.generator{key = \"rawimg\"");
    const auto p3 = reordered.find("api.system{");
    reordered = reordered.substr(0, p1) + reordered.substr(p2, p3 - p2) + reordered.substr(p1, p2 - p1) + reordered.substr(p3);
    ok(mods->reload({{"demo", "Modules/demo.lua", reordered}}));
    CHECK(world.find<r::MeshInstance>(ent)->mesh == oldMesh);
    CHECK(world.find<r::MeshInstance>(ent)->materials[0] == customMat);

    // Change parameter -> mesh & slot 1 update, manual slot 0 override & tint & transform & origin stay intact.
    auto edited = baseLua;
    edited.replace(edited.find("scale = 1,"), 10, "scale = 2,");
    ok(mods->reload({{"demo", "Modules/demo.lua", edited}}));
    inst = world.find<r::MeshInstance>(ent);
    CHECK(inst->mesh != oldMesh && !res.mesh(oldMesh));
    CHECK(inst->materials[0] == customMat);
    CHECK(inst->materials[1] != oldSlot1 && !res.material(oldSlot1));
    CHECK(inst->tint == r::Color{0.4f, 0.5f, 0.6f, 1.f});
    CHECK(std::as_const(world).find<w::Transform>(ent)->position == r::Vec3{1, 2, 3});
    CHECK(w::originOf(world, ent)->member == "B17/east/W03");

    // Audit failures in Lua operators and register: every forbidden access must return Undeclared with file:line.
    auto expectAudit = [&](const std::string& snippet, c::ErrorCode expected = c::ErrorCode::Undeclared) {
        auto bad = baseLua;
        bad.replace(bad.find("local r = req:random() * 0.01"), 29, snippet);
        auto err = mods->reload({{"demo", "Modules/demo.lua", bad}});
        CHECK(err && err->code == expected && err->message.find("demo.lua:") != std::string::npos);
    };
    expectAudit("local r = os.time()");
    expectAudit("local r = io.open('x')");
    expectAudit("local r = math.random()");
    expectAudit("local r = req:file('Data/secret.bin')");
    expectAudit("local r = req.tick");
    expectAudit("local r = debug.getinfo(1)");
    expectAudit("local r = tostring({})");
    expectAudit("LEAK = 1; local r = 0");
    expectAudit("local r = UNKNOWN_GLOBAL");
    expectAudit("local r = next({})");

    // Capturing mutable table upvalue or mutating primitive upvalue must fail with Undeclared.
    {
        auto bad = std::string("local STATE = {v = 1}\n") + baseLua;
        bad.replace(bad.find("local r = req:random() * 0.01"), 29, "local r = STATE.v");
        auto err = mods->reload({{"demo", "Modules/demo.lua", bad}});
        CHECK(err && err->code == c::ErrorCode::Undeclared);
    }
    {
        auto bad = baseLua;
        bad.replace(bad.find("local r = req:random() * 0.01"), 29, "CONST_BIAS = CONST_BIAS + 1; local r = 0");
        auto err = mods->reload({{"demo", "Modules/demo.lua", bad}});
        CHECK(err && err->code == c::ErrorCode::Undeclared);
    }
    // Dynamic lifetime in Lua is explicitly rejected with Unsupported mentioning P05.
    {
        auto bad = baseLua;
        bad.replace(bad.find("seed = 4294967300,"), 18, "lifetime = 'dynamic',");
        auto err = mods->reload({{"demo", "Modules/demo.lua", bad}});
        CHECK(err && err->code == c::ErrorCode::Unsupported && err->message.find("P05") != std::string::npos);
    }
    // Mutating an api.gen expression must fail.
    {
        auto bad = baseLua;
        bad.replace(bad.find("local both = a:combine(b)"), 25, "a.op = 'box'; local both = a:combine(b)");
        auto err = mods->reload({{"demo", "Modules/demo.lua", bad}});
        CHECK(err && err->message.find("immutable") != std::string::npos);
    }

    // 3. Bridge between content::Graph derived AssetId and authoring::Collection / Overrides.
    namespace au = haniya::authoring;
    namespace sc = haniya::schema;
    std::mt19937 rng{123};
    const auto genObj = au::generateId<au::ObjectId>(rng);
    const std::array<std::string_view, 3> keyA{"B17", "east", "W03"};
    const std::array<std::string_view, 1> keyB{"B17"};
    const auto idA = c::deriveAssetId(genObj, keyA);
    const auto idB = c::deriveAssetId(genObj, keyB);
    CHECK(idA != idB && idA == c::deriveAssetId(genObj, keyA));
    au::Generator genMeta{genObj, "demo.wedge", 1, 42, {}, false};
    au::Instance instA{{"B17", "east", "W03"}, idA, {}, {{"material", std::string("white")}}};
    au::Instance instB{{"B17"}, idB, {}, {{"material", std::string("white")}}};
    au::Collection col1(genMeta, {instA, instB});
    au::Overrides ov;
    const au::FieldRef ref{col1.member(0), "material"};
    ov.set(col1, ref, std::string("blue"));
    au::Collection colReordered(genMeta, {instB, instA});
    CHECK(ov.reconcile(colReordered).empty());
    CHECK(ov.effective(colReordered, ref.member).fields.at("material") == sc::Value(std::string("blue")));
    instA.fields["material"] = std::string("yellow");
    au::Collection colConflict(genMeta, {instA, instB});
    CHECK(ov.reconcile(colConflict).size() == 1);
    ov.keep(colConflict, ref);
    CHECK(ov.reconcile(colConflict).empty());
    CHECK(ov.effective(colConflict, ref.member).fields.at("material") == sc::Value(std::string("blue")));
}

int main(int argc, char** argv) try {
    CHECK(argc == 2);
    graph();
    contours();
    geometry();
    module(argv[1]);
    p01AuditAndOperators();
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
