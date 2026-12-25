// Operators of an extension that take other content, and its fonts. ExtensionContentTests <extension> <fixtures>
#include "FontTables.hpp"
#include "ModelSupport.hpp"
#include <haniya/content/Geometry.hpp>
#include <haniya/extensions/Loader.hpp>
#include <haniya/render/Half.hpp>
#include <haniya/script/Host.hpp>
#include <iostream>

namespace {
using namespace modeltest;

// Everything a project has before its scripts run.
struct Project {
    fs::path root;
    world::World world;
    world::Simulation simulation{world, 1.f / 60};
    content::Registry registry = content::Registry::standard();
    std::shared_ptr<assets::Importers> importers = std::make_shared<assets::Importers>(importers::standard());
    script::Services services;
    extensions::ExtensionManager extensions;
    std::map<std::string, std::string> files;

    explicit Project(const fs::path& library) : root(fs::temp_directory_path() / "haniya-extension-content") {
        fs::create_directories(root);
        fs::copy_file(library, root / library.filename(), fs::copy_options::overwrite_existing);
        if (auto error = extensions.load({root, library.filename().string()}, simulation, registry, importers, services)) throw std::runtime_error(error->path + ": " + error->message);
        check(!importers::addOperators(registry, importers), "operators");
        content::Operator pattern;  // A picture in blocks, and one with 16-bit floats.
        pattern.version = 1, pattern.outputKind = "image", pattern.defaults["blocks"] = 0;
        pattern.evaluate = [](const content::Request& r) -> content::Result<content::Value> {
            content::ImageAsset out;
            out.usage = content::Usage::Data;
            auto& t = out.texture;
            t.width = t.height = 4, t.srgb = false, t.wrap = render::Wrap::Clamp;
            if (r.params.at("blocks") != 0) {
                t.format = render::PixelFormat::BC4;
                t.pixels = {255, 0, 0x49, 0x92, 0x24, 0x49, 0x92, 0x24};  // All take the second value, 0.
                t.pixels[2] = t.pixels[3] = t.pixels[4] = 0;              // The upper half the first.
            } else {
                t.format = render::PixelFormat::RG16F;
                for (int i = 0; i < 16; ++i) for (const auto half : {render::toHalf(.5f), render::toHalf(2)}) t.pixels.push_back(std::uint8_t(half)), t.pixels.push_back(std::uint8_t(half >> 8));
            }
            return content::Value{std::move(out)};
        };
        check(!registry.add("pattern", pattern), "pattern");
    }
    ~Project() {
        extensions.unloadAll();
        std::error_code ignored;
        fs::remove_all(root, ignored);
    }
    struct Made {
        std::map<std::string, std::shared_ptr<const content::Value>> values;
        std::map<std::string, std::vector<content::Loss>> losses;
        base::Error error{};
        const ModelAsset& model(const std::string& key) const { return std::get<ModelAsset>(*values.at(key)); }
        const content::ImageAsset& image(const std::string& key) const { return std::get<content::ImageAsset>(*values.at(key)); }
        const content::FontAsset& font(const std::string& key) const { return std::get<content::FontAsset>(*values.at(key)); }
    };
    static content::Node node(std::string key, std::string op, std::vector<std::string> inputs = {}, content::Params params = {}, content::Options options = {}) {
        content::Node n;
        n.key = std::move(key), n.op = std::move(op), n.inputs = std::move(inputs), n.params = std::move(params), n.options = std::move(options);
        return n;
    }
    Made make(const std::vector<content::Node>& nodes) {
        content::Graph graph("test");
        Made out;
        const auto read = [&](std::string_view name) -> base::Result<std::vector<std::uint8_t>> {
            const auto it = files.find(std::string(name));
            if (it == files.end()) return base::Error{ErrorCode::MissingInput, std::string(name), "no such file"};
            return std::vector<std::uint8_t>(it->second.begin(), it->second.end());
        };
        if (auto error = graph.update(registry, nodes, 0, {}, read)) return out.error = *error, out;
        for (const auto& [key, product] : graph.products()) {
            out.values[key] = product.value;
            if (product.losses) out.losses[key] = *product.losses;
        }
        return out;
    }
    void refused(const std::vector<content::Node>& nodes, ErrorCode code, const std::string& says) {
        const auto made = make(nodes);
        const auto text = std::string(base::codeName(made.error.code)) + " " + made.error.path + ": " + made.error.message;
        check(made.error.code == code && text.find(says) != text.npos, "expected \"" + says + "\", got " + text);
    }
};

const std::string lamp = R"({"asset":{"version":"2.0"},"extensionsUsed":["KHR_lights_punctual","KHR_materials_clearcoat"],
    "extensions":{"KHR_lights_punctual":{"lights":[{"type":"point","intensity":100,"range":3}]}},
    "buffers":[{"byteLength":84,"uri":"data:application/octet-stream;base64,B"}],
    "bufferViews":[{"buffer":0,"byteLength":36},{"buffer":0,"byteOffset":36,"byteLength":24},{"buffer":0,"byteOffset":60,"byteLength":24}],
    "accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[0,0,0],"max":[1,1,0]},{"bufferView":1,"componentType":5126,"count":3,"type":"VEC2"},{"bufferView":2,"componentType":5125,"count":6,"type":"SCALAR"}],
    "images":[{"uri":"ramps.png"}],"textures":[{"source":0}],
    "materials":[{"name":"paint","pbrMetallicRoughness":{"baseColorFactor":[1,0.5,0.25,1],"baseColorTexture":{"index":0}},"extensions":{"KHR_materials_clearcoat":{"clearcoatFactor":0.5,"clearcoatTexture":{"index":0}}}}],
    "meshes":[{"name":"sign","primitives":[{"attributes":{"POSITION":0,"TEXCOORD_0":1},"indices":2,"material":0}]}],
    "nodes":[{"name":"post","translation":[0,1,0],"children":[1,2]},{"name":"left","mesh":0},{"name":"right","mesh":0,"translation":[3,0,0],"extensions":{"KHR_lights_punctual":{"light":0}}}],"scenes":[{"nodes":[0]}]})";

void models(Project& p, const fs::path& fixtures) {
    std::string text = lamp;
    const auto bytes = raw<float>({0, 0, 0, 1, 0, 0, 0, 1, 0}) + raw<float>({0, 0, 1, 0, 0, 1}) + raw<std::uint32_t>({0, 1, 2, 2, 1, 0});
    text.replace(text.find("base64,B") + 7, 1, base64(bytes));
    p.files = {{"lamp.gltf", text}, {"ramps.png", slurp(fixtures / "Formats/ramps.png")}};
    const auto file = Project::node("lamp", "asset.model", {}, {{"lights", 1}}, {{"path", "lamp.gltf"}});
    const auto made = p.make({file, Project::node("floor", "plane", {}, {{"width", 8}}), Project::node("all", "scatter", {"floor", "lamp", "floor"}, {{"count", 2}}),
                              Project::node("tall", "taller", {"lamp"}, {{"factor", 3}})});
    check(made.error.message.empty(), made.error.path + ": " + made.error.message);

    const auto& all = made.model("all");
    // The floor once and beneath four copies; two lamps of three nodes each.
    check(all.meshes.size() == made.model("lamp").meshes.size() + 2 && all.images.size() == made.model("lamp").images.size(), "copies share their meshes and pictures: " + std::to_string(all.images.size()));
    const auto placed = std::find_if(all.nodes.begin(), all.nodes.end(), [](const auto& n) { return n.name == "copy1.1"; });
    check(placed != all.nodes.end() && placed[1].name == "post" && all.nodes[std::size_t(placed[1].parent)].name == "copy1.1" && placed[3].name == "right" &&
              all.nodes[std::size_t(placed[3].parent)].name == "post" && placed[3].object->light->range == 3 && placed->local.origin.x == 2, "a model below its place, with its light");
    const auto paint = std::find_if(all.materials.begin(), all.materials.end(), [](const auto& m) { return m.name == "paint"; });
    check(paint != all.materials.end() && paint->data.clearcoat == .5f && paint->textures.size() == 2, "materials with all they have");

    const auto& tall = made.model("tall");
    const auto shape = shapeOf(made.model("lamp"));
    check(near(shape.high, {4, 2, 0}) && tall.nodes.size() == 3 && tall.nodes[1].meshes == tall.nodes[2].meshes, "the nodes of the lamp");
    const auto& mesh = tall.meshes.at(0).data;
    check(near(render::vertexPosition(mesh, 2), {0, 3, 0}) && near(render::attributeValue(mesh, *render::findAttribute(mesh.layout, "aSway"), 2)[0], 1) &&
              render::findAttribute(mesh.layout, "uv") && render::findAttribute(mesh.layout, "normal"), "stretched, with values of its own");
    const auto& blue = tall.materials.at(tall.meshes.at(0).materials.at(0));
    check(blue.data.baseColor.r == 0 && blue.data.baseColor.b == .25f && blue.data.clearcoat == .5f && blue.textures.size() == 2, "like the material it was made from");
    // Such values come in again, so that this extension gives them a second time.
    p.refused({file, Project::node("tall", "taller", {"lamp"}), Project::node("twice", "taller", {"tall"})}, ErrorCode::InvalidValue, "duplicate attribute name 'aSway'");
}

// Characters go through an extension with their joints, clips and shapes.
void rigs(Project& p, const fs::path& fixtures) {
    p.files = {{"walker.glb", slurp(fixtures / "Formats/models/walker.glb")}};
    const auto file = Project::node("w", "asset.model", {}, {}, {{"path", "walker.glb"}});
    const auto made = p.make({file, Project::node("s", "slower", {"w"}), Project::node("t", "twins", {"w"}), Project::node("p", "partly", {"w"})});
    check(made.error.message.empty(), made.error.path + ": " + made.error.message);
    const auto &w = made.model("w"), &s = made.model("s"), &t = made.model("t"), &part = made.model("p");
    const auto& rig = w.rig;
    check(s.rig.joints.size() == rig.joints.size() + 1 && s.rig.joints.back().name == "Tail" && s.rig.morphs == rig.morphs && s.clips.size() == w.clips.size(), "a rig with one joint more");
    for (std::size_t i = 0; i < w.clips.size(); ++i) {
        const auto &a = w.clips[i], &b = s.clips[i];
        check(b.name == "Slow" + a.name && b.seconds == a.seconds * 2 && b.tracks.size() == a.tracks.size(), "slower clips");
        for (std::size_t k = 0; k < a.tracks.size(); ++k) check(b.tracks[k].values == a.tracks[k].values && b.tracks[k].times.back() == a.tracks[k].times.back() * 2 && b.tracks[k].of == a.tracks[k].of, "their tracks");
    }
    check(s.nodes.back().name == "tail" && s.nodes.back().joint == int(rig.joints.size()), "a node on the new joint");
    for (std::size_t i = 0; i < w.meshes.size(); ++i) check(s.meshes[i].data.skin == w.meshes[i].data.skin && s.meshes[i].data.morphs == w.meshes[i].data.morphs, "what bends the meshes");
    check(part.rig == rig && part.clips == w.clips && part.meshes.at(0).data.skin == w.meshes[0].data.skin && part.meshes[0].data.morphs == w.meshes[0].data.morphs, "a rig that is handed on");
    // The two do not share joints, and each stands in its place.
    check(t.rig.joints.size() == 2 * rig.joints.size() && t.meshes.size() == 2 * w.meshes.size(), "joints for each");
    const auto &one = t.meshes[0].data, &two = t.meshes[w.meshes.size()].data;
    check(one.skin.binds[0].joint + rig.joints.size() == two.skin.binds[0].joint, "bound to their own");
    const auto a = shapeOf(t), b = shapeOf(w);
    check(near(a.low, b.low - base::Vec3{1, 0, 0}, 1e-3f) && near(a.high, b.high + base::Vec3{1, 0, 0}, 1e-3f), "side by side");
    p.refused({Project::node("m", "box"), Project::node("s", "slower", {"m"})}, ErrorCode::InvalidValue, "the model has no rig");
    p.refused({Project::node("m", "box"), Project::node("w", "wrong", {"m"}, {{"which", 7}})}, ErrorCode::OutOfRange, "joint");
    p.refused({Project::node("m", "box"), Project::node("w", "wrong", {"m"}, {{"which", 8}})}, ErrorCode::OutOfRange, "joint");
}

void pictures(Project& p) {
    const auto pattern = Project::node("p", "pattern"), blocks = Project::node("b", "pattern", {}, {{"blocks", 1}});
    const auto made = p.make({pattern, blocks, Project::node("alone", "blend_images", {"p"}), Project::node("both", "blend_images", {"p", "b"})});
    check(made.error.message.empty(), made.error.path + ": " + made.error.message);
    const auto value = [&](const char* key, std::size_t texel, std::size_t channel) {
        float v;
        std::memcpy(&v, &made.image(key).texture.pixels[(texel * 4 + channel) * 4], 4);
        return v;
    };
    check(value("alone", 5, 0) == .5f && value("alone", 5, 1) == -1 && value("alone", 5, 2) == 1 && value("alone", 5, 3) == 1, "half floats, with what they lack as 0 and 1");
    check(value("both", 0, 0) == 0 && value("both", 0, 1) == 0 && value("both", 15, 0) == .5f && value("both", 15, 1) == 2, "a mask in blocks, whose one channel shows as gray");
    check(made.image("both").texture.wrap == render::Wrap::Clamp && made.image("both").usage == content::Usage::Data, "the settings of the picture stay");
    p.refused({pattern, Project::node("x", "blend_images")}, ErrorCode::InvalidValue, "needs 1..2 inputs");
    p.refused({pattern, Project::node("x", "blend_images", {"p", "p", "p"})}, ErrorCode::InvalidValue, "needs 1..2 inputs");
}

void sounds(Project& p, const fs::path& fixtures) {
    p.files = {{"spark.ogg", slurp(fixtures / "spark.ogg")}};
    const auto made = p.make({Project::node("s", "asset.sound", {}, {}, {{"path", "spark.ogg"}}), Project::node("back", "backwards", {"s"}), Project::node("again", "backwards", {"back"})});
    check(made.error.message.empty(), made.error.message);
    const auto &s = std::get<content::SoundAsset>(*made.values.at("s")), &back = std::get<content::SoundAsset>(*made.values.at("back"));
    check(back.samples != s.samples && back.sampleRate == s.sampleRate && std::get<content::SoundAsset>(*made.values.at("again")).samples == s.samples, "a sound turned around twice");
}

void fonts(Project& p) {
    p.files = {{"a.shp", "SHP124"}, {"plain", "SHP12"}, {"cut.shp", "SHP"}};
    const auto file = [](const char* path, double face) { return Project::node("f", "asset.font", {}, {{"face", face}}, {{"path", path}}); };
    const auto made = p.make({file("a.shp", 1), Project::node("made", "shape_font", {}, {{"wide", 1.5}}), Project::node("same", "same_font", {"made"})});
    check(made.error.message.empty(), made.error.path + ": " + made.error.message);
    check(made.font("f").sourceFormat == "shapes" && made.losses.at("f").at(0).what == "hints are left out", "a font file of the extension");
    check(made.font("made").family == "Shapes" && made.font("same").bytes == made.font("made").bytes, "a font handed on");
    const fonttest::Font font{made.font("made").bytes}, second{made.font("f").bytes};
    check(second.advance('A') == 4 * 2048 && font.advance('A') == 3072 && font.advance(' ') == 1536, "advances");
    constexpr double em = 2048.0 * 2048;
    check(std::abs(font.area('A') / em - (.5 - .08)) < .001 && font.contours('A').size() == 2, "a letter with a hole");
    check(std::abs(font.area('C') / em - .5) < .001 && font.contours('C').size() == 2, "a letter from a picture: " + std::to_string(font.area('C') / em));
    check(font.contours('B').at(0).size() == 8 && !font.bytes("kern").empty() && font.contours(' ').empty(), "curves and kerning");
    // Of the eight points of B every second one is beside the curve.
    const auto b = font.table("glyf") + font.number(font.table("loca") + font.glyph('B') * 4, 4) + 14;
    for (std::size_t i = 0; i < 8; ++i) check(font.number(b + i, 1) == (i % 2 ? 0u : 1u), "points beside the curve");
    check(p.make({file("plain", 0)}).error.message.empty(), "the content tells the format");
    p.refused({file("a.shp", 2)}, ErrorCode::OutOfRange, "no such face");
    p.refused({file("cut.shp", 0)}, ErrorCode::Corrupt, "not a SHP1 file");
}

void data(Project& p) {
    const auto box = Project::node("m", "box");
    const auto made = p.make({box, Project::node("c", "corners", {"m"}), Project::node("r", "reversed", {"c"}), Project::node("again", "reversed", {"r"})});
    check(made.error.message.empty(), made.error.path + ": " + made.error.message);
    const auto of = [&](const char* key) { return std::get<content::DataAsset>(*made.values.at(key)); };
    check(of("c").bytes.size() == 24 * 12 && of("c").type == "content_ext corners" && of("again").type == "content_ext corners reversed reversed", "corners as bytes");
    check(of("r").bytes != of("c").bytes && of("again").bytes == of("c").bytes, "bytes turned around twice");
    p.refused({box, Project::node("r", "reversed", {"m"})}, ErrorCode::InvalidValue, "expected data, got model");
}

// A native system that puts things at places of the world, below parents that are turned and larger.
void places(Project& p) {
    const auto quarter = [](float x, float y, float z) { return base::Quat{x * .70710678f, y * .70710678f, z * .70710678f, .70710678f}; };
    std::vector<world::EntityHandle> all;
    for (int i = 0; i < 3; ++i) all.push_back(std::get<world::EntityHandle>(p.world.create()));
    check(!p.world.setTransform(all[0], {{1, 2, 3}, quarter(0, 0, 1), {2, 2, 2}}) && !p.world.setTransform(all[1], {{0, 1, 0}, quarter(1, 0, 0), {1, 3, 1}}) &&
              !p.world.setTransform(all[2], {{0, 0, 1}, quarter(0, 1, 0), {1, 1, 1}}), "transforms");
    check(!p.world.setParent(all[1], all[0], false) && !p.world.setParent(all[2], all[1], false), "parents");
    std::vector<world::Vec3> before;
    for (const auto e : all) before.push_back(std::get<world::Affine>(p.world.worldTransform(e)).origin);
    check(!p.simulation.start(), "start");
    const auto step = p.simulation.step();
    if (auto* error = std::get_if<base::Error>(&step)) throw std::runtime_error(error->path + ": " + error->message);
    for (std::size_t i = 0; i < all.size(); ++i) check(near(std::get<world::Affine>(p.world.worldTransform(all[i])).origin, before[i] + world::Vec3{0, 1, 0}), "one higher");
}

void mistakes(Project& p) {
    const auto box = Project::node("m", "box");
    const auto wrong = [](double which) { return Project::node("w", "wrong", {"m"}, {{"which", which}}); };
    p.refused({box, wrong(0)}, ErrorCode::OutOfRange, "input 1: has no such material");
    p.refused({box, wrong(1)}, ErrorCode::OutOfRange, "input 8: there is no such input");
    p.refused({box, wrong(2)}, ErrorCode::InvalidValue, "is shown by no node");
    p.refused({box, wrong(3)}, ErrorCode::InvalidValue, "is like a material that was not handed over before");
    p.refused({box, wrong(4)}, ErrorCode::InvalidValue, "shows a mesh that was not handed over before");
    p.refused({box, wrong(5)}, ErrorCode::InvalidValue, "handed over no mesh");
    check(p.make({box, wrong(6)}).error.message.empty(), "what is right");
    p.refused({box, Project::node("p", "pattern"), Project::node("w", "scatter", {"m", "m", "p"})}, ErrorCode::InvalidValue, "input 3 (p) expected model, got image");
    p.refused({Project::node("w", "scatter")}, ErrorCode::InvalidValue, "needs 1 or more inputs");
}

void declarations(Project& p) {
    const auto dts = script::Host::generateDtsFor(p.registry, p.services);
    for (const char* line : {"/** Copies of things on a ground. Takes ground (model), things (model, optional) and more of the last. */\n    scatter(...args: (ContentNode | (NodeOptions & { count?: number",
                             "/** Takes in (font). */\n    same_font(in0: ContentNode, params?: NodeOptions", "    taller(model: ContentNode, params?: NodeOptions & { factor?: number"})
        check(dts.find(line) != dts.npos, std::string("declared: ") + line + "\n" + dts.substr(dts.find("scatter(") - 200, 500));
}
}

int main(int argc, char** argv) try {
    check(argc == 3, "usage: ExtensionContentTests <extension> <fixtures>");
    Project project(argv[1]);
    models(project, argv[2]);
    rigs(project, argv[2]);
    pictures(project);
    sounds(project, argv[2]);
    fonts(project);
    data(project);
    places(project);
    mistakes(project);
    declarations(project);
    std::cout << "ExtensionContentTests: all passed\n";
} catch (const std::exception& error) {
    std::cerr << "ExtensionContentTests: " << error.what() << "\n";
    return 1;
}
