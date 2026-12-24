// Models written as .glb and read back: nothing the engine knows may get lost, and other programs must
// find valid glTF.
#include <haniya/import/Import.hpp>
#include <haniya/content/Graph.hpp>
#include <nlohmann/json.hpp>
#include <iostream>
#include <stdexcept>

namespace {
using namespace haniya;
using namespace content;
using Json = nlohmann::json;

void check(bool cond, const std::string& what) {
    if (!cond) throw std::runtime_error(what);
}
template<class T> T ok(base::Result<T> r) {
    if (auto* e = std::get_if<base::Error>(&r)) throw std::runtime_error(e->path + ": " + e->message);
    return std::get<T>(std::move(r));
}
ImageAsset image(render::PixelFormat format, Usage usage, std::uint8_t seed) {
    ImageAsset out;
    out.texture.width = 3, out.texture.height = 2;
    out.texture.format = format;
    out.usage = usage;
    out.texture.srgb = usage == Usage::Color && format == render::PixelFormat::RGBA8;
    out.texture.pixels.resize(6 * render::bytesPerTexel(format));
    for (std::size_t i = 0; i < out.texture.pixels.size(); ++i) out.texture.pixels[i] = std::uint8_t(seed + i * 7 % 50);
    out.sourceFormat = "rgba8", out.sourceChannels = 4, out.bitDepth = 8, out.alpha = true;
    return out;
}
render::MeshData triangle() {
    render::MeshData m;
    m.positions = {{0, 0, 0}, {1, 0, 0}, {0, 1.1f, 0}, {.3f, .2f, 5}};
    m.normals = {{0, 0, 1}, {0, .6f, .8f}, {.36f, .48f, .8f}, {1, 0, 0}};
    m.uvs = {{0, 0}, {1, 0}, {0, 1}, {.123f, .456f}};
    m.uvs1 = m.uvs;
    m.colors = {{1, 1, 1, 1}, {.1f, .2f, .3f, .4f}, {0, 0, 0, 1}, {1, 0, 0, .5f}};
    m.indices = {0, 1, 2, 0, 2, 3, 1, 2, 3};
    return m;
}

ModelAsset everything() {
    ModelAsset out;
    out.images = {image(render::PixelFormat::RGBA8, Usage::Color, 3), image(render::PixelFormat::R16F, Usage::Data, 0), image(render::PixelFormat::RGBA8, Usage::Normal, 90)};
    out.images[0].texture.wrap = render::Wrap::Clamp;
    out.images[0].texture.wrapV = render::Wrap::Mirror;
    out.images[2].texture.filter = render::Filter::Nearest;
    out.images[2].texture.mipmaps = false;

    MaterialAsset water{"material/look.water", "look.water", {}, {}};
    auto& w = water.data;
    w.shader = "water";
    w.params = {1, .1f, 3, 4};
    w.baseColor = {2, .5f, .1f, 1};
    w.emissive = {.5f, 7, .3f};
    w.blend = render::BlendMode::Additive;
    w.alpha = render::AlphaMode::Blend;
    w.depthWrite = false;
    w.cull = render::CullMode::Front;
    w.polygonOffset = {-1, 2};
    w.displacementBounds = {0, 1.5f, 0};
    w.pixels.blend = render::BlendState{{render::BlendFactor::DstColor, render::BlendFactor::OneMinusSrcAlpha, render::BlendOp::Max}, {}};
    w.pixels.channels = 7, w.pixels.depthCompare = render::CompareOp::Greater;
    w.pixels.stencil = render::StencilState{render::CompareOp::NotEqual, 3, 15, 240, render::StencilOp::Zero, render::StencilOp::Invert, render::StencilOp::IncrementWrap};
    w.uniforms = {{"uDepth", render::UniformValue::fromFloat(.1f)}, {"uTurn", render::UniformValue::fromMat3({1, 2, 3, 4, 5, 6, 7, 8, .9f})}, {"uCount", render::UniformValue::fromInt(-3)},
                  {"uMask", render::UniformValue::fromUint(4000000000u)}, {"uOn", render::UniformValue::fromBool(true)}};
    w.textures["heights"].filter = render::Filter::Nearest;
    w.textures["heights"].wrap = render::Wrap::Clamp;
    water.textures = {{"baseColor", 0, Usage::Color, "rgba", false}, {"heights", 1, Usage::Data, "rgba", true}};
    w.uv[render::MaterialTexture::Base] = {1, {.1f, .2f}, {3, 4}, .5f};

    MaterialAsset plain{"material/stone", "stone", {}, {}};
    plain.data.roughness = .3f, plain.data.metallic = .7f, plain.data.normalScale = .4f, plain.data.ior = 1.33f, plain.data.clearcoat = .5f, plain.data.clearcoatRoughness = .2f;
    plain.data.specular = .3f, plain.data.alpha = render::AlphaMode::Mask, plain.data.cutoff = .25f, plain.data.doubleSided = true;
    plain.data.sheenColor = {.1f, 0, .2f}, plain.data.sheenRoughness = .7f, plain.data.anisotropy = .6f, plain.data.anisotropyRotation = -1, plain.data.iridescence = .4f, plain.data.iridescenceThickness = {150, 250};
    w.sheenRoughness = .2f, w.anisotropyRotation = 2, w.iridescenceIor = 1.6f;  // Kept although nothing shows them.
    plain.textures = {{"baseColor", 0, Usage::Color, "rgba", false}, {"normal", 2, Usage::Normal, "rgb", false}};
    out.materials = {water, plain};

    MeshAsset split{"mesh/split", "split", triangle(), {0, 1, 1}};
    split.data.submeshes = {{0, 3, 2}, {3, 6, 0}};
    MeshAsset packed{"mesh/packed", "packed", {}, {1}};
    auto& p = packed.data;
    p.layout.streams = {{20}, {3}};
    p.layout.attributes = {{"position", render::AttributeFormat::F32, 3, 0, 0}, {"aPhase", render::AttributeFormat::F16, 2, 12, 0}, {"color", render::AttributeFormat::U8Norm, 4, 16, 0},
                           {"aTag", render::AttributeFormat::U8Norm, 3, 0, 1}};
    p.vertexCount = 3;
    p.vertexStreams = {std::vector<std::uint8_t>(60), {1, 2, 3, 4, 5, 6, 7, 8, 9}};
    const float corners[]{0, 0, 0, 1, 0, 0, 0, 2, 0};
    for (int i = 0; i < 3; ++i) std::memcpy(p.vertexStreams[0].data() + i * 20, corners + i * 3, 12), p.vertexStreams[0][std::size_t(i * 20 + 17)] = 200;
    p.indices = {0, 1, 2};
    MeshAsset lines{"mesh/lines", "lines", triangle(), {1}};
    lines.data.topology = render::Topology::Lines;
    lines.data.indices = {0, 1, 2, 3};
    out.meshes = {split, packed, lines};

    NodeAsset house{"node/house", "house", -1, {}, {0}};
    house.local.origin = {1, 2, 3};
    house.local.axis[0] = {.9f, .1f, 0};
    ObjectData own;
    own.tint = {1, .5f, .25f, 1}, own.params = {1, 2, 3, .1f}, own.layers = 5, own.castShadows = false;
    own.components = {{"Health", {{"points", 10.}, {"alive", true}, {"kind", std::string("木")}, {"home", std::vector<double>{1, 2, .1}}, {"friend", SceneMember{"node/house/lamp"}}, {"foe", SceneMember{}}}},
                      {"Marker", {}}};
    house.object = own;
    NodeAsset lamp{"node/house/lamp", "house/lamp", 0, {}, {1, 2}};
    lamp.object.emplace();
    lamp.object->visible = false;
    lamp.object->light = render::Light{render::LightKind::Spot, {1, .5f, 2}, 40, 7, .2f, .4f, true, true, 6};
    NodeAsset eye{"node/eye", "eye", -1, {}, {}};
    eye.object.emplace();
    eye.object->lens = render::Lens{true, 1, 12, .2f, 90, 3, {.5f, 0, .5f, 1}, 4, std::array<float, 16>{1, 0, 0, 0, 0, 2, 0, 0, 0, 0, -1.5f, -1, 0, .25f, .1f, 0}};
    eye.object->canvas = render::Canvas{2, -1, true, {.1f, .2f, .3f, .4f}};
    out.nodes = {house, lamp, eye};
    check(!normalize(out), "the model is valid");
    return out;
}

ModelAsset read(const std::vector<std::uint8_t>& bytes, std::vector<Loss>& losses) {
    const auto table = importers::standard();
    importers::Source source{"house.glb", {reinterpret_cast<const char*>(bytes.data()), bytes.size()}, {}, &table};
    return std::get<ModelAsset>(ok(importers::load(table, source, assets::Kind::Model, {}, losses)));
}
Json documentOf(const std::vector<std::uint8_t>& bytes) {
    const std::size_t size = bytes[12] | bytes[13] << 8 | bytes[14] << 16 | std::size_t(bytes[15]) << 24;
    return Json::parse(bytes.begin() + 20, bytes.begin() + 20 + std::ptrdiff_t(size));
}
// The file as another program would save it: the same JSON under another name.
std::vector<std::uint8_t> resaved(const std::vector<std::uint8_t>& bytes, Json doc) {
    doc["asset"]["generator"] = "Another program";
    auto text = doc.dump();
    while (text.size() % 4) text += ' ';
    const std::size_t old = bytes[12] | bytes[13] << 8 | bytes[14] << 16 | std::size_t(bytes[15]) << 24;
    std::vector<std::uint8_t> out(bytes.begin(), bytes.begin() + 12);
    const auto word = [&](std::size_t at, std::size_t v) { for (int i = 0; i < 4; ++i) out[at + std::size_t(i)] = std::uint8_t(v >> 8 * i); };
    out.resize(16), word(12, text.size());
    out.insert(out.end(), bytes.begin() + 16, bytes.begin() + 20);
    out.insert(out.end(), text.begin(), text.end());
    out.insert(out.end(), bytes.begin() + 20 + std::ptrdiff_t(old), bytes.end());
    word(8, out.size());
    return out;
}
}

int main() try {
    const auto model = everything();
    std::vector<Loss> told, losses;
    const auto bytes = ok(importers::writeGlb(model, told));
    const auto back = read(bytes, losses);
    check(losses.empty(), "nothing is left out when the engine reads its own file, not " + (losses.empty() ? "" : losses[0].where + ": " + losses[0].what));
    check(back.nodes == model.nodes, "nodes come back");
    check(back.images == model.images, "images come back");
    for (std::size_t i = 0; i < model.materials.size(); ++i) check(back.materials[i] == model.materials[i], "material " + model.materials[i].name + " comes back");
    check(back.meshes.size() == model.meshes.size(), "as many meshes come back");
    for (std::size_t i = 0; i < model.meshes.size(); ++i) check(back.meshes[i].data == model.meshes[i].data && back.meshes[i].materials == model.meshes[i].materials, "mesh " + model.meshes[i].name + " comes back");
    std::vector<Loss> again;
    check(ok(importers::writeGlb(back, again)) == bytes, "writing it again gives the same file");

    const auto said = [&](const std::string& what) { for (const auto& l : told) if ((l.where + ": " + l.what).find(what) != std::string::npos) return true; return false; };
    for (const auto* what : {"shader water", "vertex values aPhase", "8 bits", "components", "tint", "hidden", "blending, depth, stencil and culling", "canvas"}) check(said(what), std::string("the export tells about ") + what);

    const auto doc = documentOf(bytes);
    check(doc["nodes"][0]["name"] == "house" && doc["nodes"][1].contains("extensions") && doc["cameras"][0]["type"] == "orthographic", "other programs find names, lights and cameras");
    check(doc["extensions"]["KHR_lights_punctual"]["lights"][0]["type"] == "spot", "lights are lights for others");
    check(doc["materials"][0]["pbrMetallicRoughness"]["baseColorFactor"][0] == 1 && doc["materials"][0]["alphaMode"] == "BLEND", "materials stay in the range of glTF");

    // After another program saved it, what refers to places in the file cannot be trusted; the rest can.
    std::vector<Loss> changed;
    const auto foreign = read(resaved(bytes, doc), changed);
    check(foreign.materials[0].data.shader == "water" && foreign.materials[0].textures.size() == 1 && foreign.nodes[0].object->tint == model.nodes[0].object->tint, "what stands by itself is kept");
    check(foreign.nodes[0].object->components[0].fields.at("points") == SceneValue{10.} && std::get<SceneMember>(foreign.nodes[0].object->components[0].fields.at("friend")).key.empty(), "references are dropped");
    check(!changed.empty(), "and that is said");

    // Damaged engine data names its place.
    auto broken = doc;
    broken["nodes"][0]["extras"]["haniya"]["tint"] = "red";
    std::vector<Loss> none;
    try {
        (void)read(resaved(bytes, broken), none);
        check(false, "a damaged file is refused");
    } catch (const std::exception& e) {
        check(std::string(e.what()).find("node/house/extras/haniya/tint") != std::string::npos, std::string("the error names the place, not ") + e.what());
    }

    // Only a light: no mesh and no buffer.
    ModelAsset light;
    light.nodes = {{"node/sun", "sun", -1, {}, {}}};
    light.nodes[0].object.emplace().light = render::Light{};
    check(!normalize(light), "a light alone is a model");
    none.clear();
    check(read(ok(importers::writeGlb(light, none)), none).nodes == light.nodes, "a light alone comes back");
    std::cout << "glb writing ok\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << "GltfWriteTests: " << e.what() << '\n';
    return 1;
}
