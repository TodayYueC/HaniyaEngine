// C01: windowless importer interface, rooted reads, source metadata, subresource maps, the
// dependency reader and its reverse index. Links haniya_assets only: no window, device or JSON
// library is available to this test.
#include <haniya/assets/Dependencies.hpp>
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>

using namespace haniya::assets;
using haniya::base::AssetId;
using haniya::base::ErrorCode;
namespace fs = std::filesystem;

#define CHECK(...) do { if (!(__VA_ARGS__)) throw std::runtime_error(std::string(#__VA_ARGS__) + " @ line " + std::to_string(__LINE__)); } while(false)

namespace {
template<class T> T value(Result<T> result) {
    if (auto* error = std::get_if<Error>(&result)) throw std::runtime_error(error->path + ": " + error->message);
    return std::get<T>(std::move(result));
}
template<class T> Error failure(Result<T> result) {
    CHECK(std::holds_alternative<Error>(result));
    return std::get<Error>(std::move(result));
}

fs::path native(std::string_view utf8) { return fs::path(std::u8string(utf8.begin(), utf8.end())); }

struct Fixture {
    fs::path root;
    Fixture() {
        std::random_device device;
        root = fs::temp_directory_path() / ("Haniya assets " + std::to_string(device()));
        fs::create_directories(root);
    }
    ~Fixture() {
        std::error_code ignored;
        fs::remove_all(root, ignored);
    }
    void write(std::string_view path, std::string_view bytes) const {
        const auto file = root / native(path);
        fs::create_directories(file.parent_path());
        std::ofstream(file, std::ios::binary).write(bytes.data(), std::streamsize(bytes.size()));
    }
    SourceRoot source(std::uint64_t limit = SourceRoot::defaultLimit) const { return value(SourceRoot::open(root, limit)); }
};

std::string u32(std::uint32_t v) {
    std::string out(4, '\0');
    for (int i = 0; i < 4; ++i) out[std::size_t(i)] = char((v >> (8 * i)) & 0xFF);
    return out;
}

std::string glb(std::string json, std::string bin, std::int64_t lengthDelta = 0) {
    while (json.size() % 4) json += ' ';
    while (bin.size() % 4) bin += '\0';
    const auto total = 12 + 8 + json.size() + (bin.empty() ? 0 : 8 + bin.size());
    auto out = "glTF" + u32(2) + u32(std::uint32_t(std::int64_t(total) + lengthDelta)) + u32(std::uint32_t(json.size())) + "JSON" + json;
    if (!bin.empty()) out += u32(std::uint32_t(bin.size())) + std::string("BIN\0", 4) + bin;
    return out;
}

const std::string png = std::string("\x89PNG\r\n\x1a\n", 8) + "pixels";
const std::string hero = R"({"asset":{"version":"2.0"},
  "buffers":[{"uri":"sub%20dir/hero.bin","byteLength":12},{"uri":"sub dir/hero.bin","byteLength":12},
             {"uri":"data:application/octet-stream;base64,AAAA","byteLength":3}],
  "images":[{"uri":"../Art/skin.png"},{"bufferView":0,"mimeType":"image/png"}],
  "meshes":[{"name":"Body"},{"name":"Body"},{}],"materials":[{"name":"Skin"}],
  "nodes":[{"name":"Root"},{"name":"Arm"}]})";
const std::string level = R"({"version":1,"revision":3,"entities":[
  {"id":"player","kind":"box","model":"Models/hero.gltf"},
  {"id":"tree","kind":"box","model":"Models/tree.glb"},
  {"id":"crate","kind":"box","model":"Models/crate.obj"},
  {"id":"sign","kind":"rect","texture":"Art/sign.png"},
  {"id":"ground","kind":"box","model":null}],
  "script":"Scripts/level.lua","audio":{"collect":{"path":"Sounds/pick.wav","gain":1},"finish":null}})";

void project(const Fixture& f) {
    f.write("Level.json", level);
    f.write("Models/hero.gltf", hero);
    f.write("Models/sub dir/hero.bin", std::string(12, 'x'));
    f.write("Models/tree.glb", glb(R"({"asset":{"version":"2.0"},"buffers":[{"byteLength":4}],"meshes":[{"name":"Trunk"}]})", "abcd"));
    f.write("Models/crate.obj", "mtllib crate.mtl\no Crate\nv 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n");
    f.write("Models/crate.mtl", "newmtl Wood\nmap_Kd -bm 1 ../Art/wood.png\n");
    f.write("Art/skin.png", png);
    f.write("Art/sign.png", png);
    f.write("Art/wood.png", png);
    f.write("Scripts/level.lua", "-- level\n");
    f.write("Sounds/pick.wav", std::string("RIFF\0\0\0\0WAVEfmt ", 16));
    f.write("Models/hero.gltf.meta", "haniya-meta 1\nid 0123456789abcdef0123456789abcdef\nimporter gltf 1\n"
                                     "set units 0.01\nsub mesh/Body 00000000000000000000000000000002\n"
                                     "sub mesh/Gone 00000000000000000000000000000003\n");
    f.write("Unreferenced.png", png);
}

bool has(const std::vector<std::string>& list, std::string_view item) {
    return std::find(list.begin(), list.end(), item) != list.end();
}

const Error* errorAt(const Graph& graph, std::string_view path) {
    for (const auto& error : graph.errors)
        if (error.path == path) return &error;
    return nullptr;
}

// One extra reference from the in-memory level, as an unsaved edit would add.
Graph withExtra(const Fixture& f, std::string uri, Kind kind, std::string field = "entities/ghost/model") {
    auto source = f.source();
    const auto importers = Importers::standard();
    const std::vector<Entry> entries{{{}, "entry", "Level.json", {}}, {"Level.json", field, std::move(uri), kind}};
    return collect(source, importers, entries);
}

void paths() {
    CHECK(value(resolve("Level.json", "Models/a.glb")) == "Models/a.glb");
    CHECK(value(resolve("Models/hero.gltf", "sub dir/hero.bin")) == "Models/sub dir/hero.bin");
    CHECK(value(resolve("Models/hero.gltf", "../Art/./skin.png")) == "Art/skin.png");
    CHECK(value(resolve({}, "a/b/../c.png")) == "a/c.png");
    CHECK(failure(resolve("Models/hero.gltf", "../../x.bin")).code == ErrorCode::OutsideRoot);
    CHECK(failure(resolve({}, "/etc/passwd")).code == ErrorCode::OutsideRoot);
    for (const auto* bad : {"a\\b.png", "C:x.png", "a//b.png", "a /b.png", "a./b.png", "", ".", "a/..", "x\n.png"})
        CHECK(failure(resolve({}, bad)).code == ErrorCode::InvalidValue);
    CHECK(haniya::base::codeName(ErrorCode::MissingInput) == "input.missing");
    CHECK(haniya::base::codeName(ErrorCode::CaseConflict) == "path.case");
}

void registry() {
    auto importers = Importers::standard();
    CHECK(importers.find("Art/A.PNG")->name() == "png");
    CHECK(importers.find("Models/x.Gltf")->kind() == Kind::Model);
    CHECK(importers.find("Models/x.fbx") == nullptr && importers.find("Makefile") == nullptr);
    CHECK(importers.find("dir.png/file") == nullptr);
    CHECK(extension("a/b.tar.GZ") == ".gz");
    struct Probe final : Importer {
        std::string_view n;
        std::vector<std::string_view> e;
        Probe(std::string_view name, std::vector<std::string_view> exts) : n(name), e(std::move(exts)) {}
        std::string_view name() const noexcept override { return n; }
        std::uint32_t version() const noexcept override { return 7; }
        Kind kind() const noexcept override { return Kind::Model; }
        std::vector<std::string_view> extensions() const override { return e; }
        Result<Scan> scan(std::string_view) const override { return Scan{}; }
    };
    CHECK(failure(importers.add(std::make_unique<Probe>("gltf", std::vector<std::string_view>{".x"}))).code == ErrorCode::Conflict);
    CHECK(failure(importers.add(std::make_unique<Probe>("fbx", std::vector<std::string_view>{".fbx", ".obj"}))).code == ErrorCode::Conflict);
    CHECK(value(importers.add(std::make_unique<Probe>("fbx", std::vector<std::string_view>{".fbx"}))));
    CHECK(importers.find("m.FBX")->version() == 7);
}

void listing() {
    Fixture f;
    project(f);
    auto source = f.source();
    const auto importers = Importers::standard();
    const auto graph = collect(source, importers, "Level.json");
    if (!graph.ok()) throw std::runtime_error(graph.errors.front().path + ": " + graph.errors.front().message);
    const std::vector<std::string> expected{"Art/sign.png", "Art/skin.png", "Art/wood.png", "Level.json", "Models/crate.mtl",
                                            "Models/crate.obj", "Models/hero.gltf", "Models/sub dir/hero.bin",
                                            "Models/tree.glb", "Scripts/level.lua", "Sounds/pick.wav"};
    CHECK(graph.files() == expected);
    CHECK(graph.files(Kind::Image) == (std::vector<std::string>{"Art/sign.png", "Art/skin.png", "Art/wood.png"}));
    CHECK(graph.nodes.at("Models/tree.glb").importer == "glb" && graph.nodes.at("Level.json").kind == Kind::Scene);
    CHECK(graph.nodes.at("Models/sub dir/hero.bin").bytes == 12);

    // Reverse index: both spellings of the buffer reach one file; the shared texture lists its referrers.
    const auto buffer = graph.referrers("Models/sub dir/hero.bin");
    CHECK(buffer.size() == 2 && buffer[0].field == "buffers/0/uri" && buffer[1].field == "buffers/1/uri");
    CHECK(buffer[0].from == "Models/hero.gltf" && buffer[0].kind == Kind::Buffer);
    CHECK(graph.dependents("Art/wood.png") == (std::vector<std::string>{"Level.json", "Models/crate.mtl", "Models/crate.obj"}));
    CHECK(graph.closure("Models/hero.gltf") == (std::vector<std::string>{"Art/skin.png", "Models/sub dir/hero.bin"}));
    CHECK(graph.closure("Level.json").size() == expected.size() - 1);
    const auto fields = graph.references("Level.json");
    CHECK(fields.size() == 6 && fields.front().field == "audio/collect/path" && fields.back().field == "script");
    CHECK(std::any_of(fields.begin(), fields.end(), [](const Edge& e) {
        return e.field == "entities/sign/texture" && e.to == "Art/sign.png" && e.kind == Kind::Image; }));

    // Subresources, with unique keys for duplicate and missing names.
    std::vector<std::string> keys;
    for (const auto& part : graph.nodes.at("Models/hero.gltf").subresources) keys.push_back(part.key);
    for (const auto* key : {"mesh/Body", "mesh/Body#1", "mesh/#2", "material/Skin", "node/Root", "node/Arm", "image/#0", "image/#1"})
        CHECK(has(keys, key));
    CHECK(graph.nodes.at("Level.json").subresources.size() == 5);
    CHECK(graph.nodes.at("Models/crate.obj").subresources.front().key == "object/Crate");
    CHECK(graph.nodes.at("Models/crate.mtl").subresources.front().key == "material/Wood");

    // Source metadata sits beside its source and is reconciled against the scan.
    const auto& node = graph.nodes.at("Models/hero.gltf");
    CHECK(node.meta && node.meta->id.text() == "0123456789abcdef0123456789abcdef");
    CHECK(node.meta->settings.at("units") == "0.01");
    CHECK(node.stale == std::vector<std::string>{"mesh/Gone"} && has(node.unmapped, "mesh/Body#1") && !has(node.unmapped, "mesh/Body"));
    CHECK(graph.metadata() == std::vector<std::string>{"Models/hero.gltf.meta"});

    // Reads went through the root and only touched referenced inputs.
    CHECK(source.reads().contains("Models/hero.gltf.meta") && !source.reads().contains("Unreferenced.png"));
    CHECK(source.probes().contains("Art/wood.png.meta") && !source.reads().contains("Art/wood.png.meta"));
    for (const auto& path : source.reads()) CHECK(graph.nodes.contains(path) || path.ends_with(".meta"));

    // An unsaved document gives the same result through in-memory entries.
    const std::vector<Entry> memory{{"Level.json", "entities/player/model", "Models/hero.gltf", Kind::Model},
                                    {"Level.json", "entities/tree/model", "Models/tree.glb", Kind::Model},
                                    {"Level.json", "entities/crate/model", "Models/crate.obj", Kind::Model},
                                    {"Level.json", "entities/sign/texture", "Art/sign.png", Kind::Image},
                                    {"Level.json", "script", "Scripts/level.lua", Kind::Script},
                                    {"Level.json", "audio/collect/path", "Sounds/pick.wav", Kind::Sound}};
    auto again = f.source();
    const auto unsaved = collect(again, importers, memory);
    auto files = graph.files();
    files.erase(std::find(files.begin(), files.end(), "Level.json"));
    CHECK(unsaved.ok() && unsaved.files() == files && unsaved.edges == graph.edges);
    CHECK(!again.reads().contains("Level.json"));
}

void failures() {
    Fixture f;
    project(f);
    auto expect = [&](const Graph& graph, std::string_view path, ErrorCode code, std::string_view text) {
        const auto* error = errorAt(graph, path);
        if (!error) throw std::runtime_error("no error at " + std::string(path));
        if (error->code != code || error->message.find(text) == std::string::npos)
            throw std::runtime_error(std::string(path) + ": " + error->message);
    };
    // A missing input names the referring field; the walk goes on and the edge stays visible.
    auto graph = withExtra(f, "Models/missing.glb", Kind::Model);
    expect(graph, "Level.json#entities/ghost/model", ErrorCode::MissingInput, "Models/missing.glb");
    CHECK(graph.errors.size() == 1 && graph.nodes.size() == 11 && graph.referrers("Models/missing.glb").size() == 1);
    expect(withExtra(f, "Models/Hero.gltf", Kind::Model), "Level.json#entities/ghost/model", ErrorCode::CaseConflict, "Models/hero.gltf");
    expect(withExtra(f, "models/hero.gltf", Kind::Model), "Level.json#entities/ghost/model", ErrorCode::CaseConflict, "Models");
    expect(withExtra(f, "../outside.glb", Kind::Model), "Level.json#entities/ghost/model", ErrorCode::OutsideRoot, "leaves the root");
    expect(withExtra(f, "Models/tree.glb", Kind::Image, "entities/ghost/texture"), "Level.json#entities/ghost/texture",
           ErrorCode::InvalidValue, "is model, expected image");
    expect(withExtra(f, "Models/a.fbx", Kind::Model), "Level.json#entities/ghost/model", ErrorCode::Unsupported, "no importer");
    expect(withExtra(f, "Models", Kind::Model), "Level.json#entities/ghost/model", ErrorCode::Unsupported, "no importer");

    // Wrong buffer length, escaping and remote URIs inside a model; both buffer spellings report.
    f.write("Models/sub dir/hero.bin", std::string(11, 'x'));
    graph = withExtra(f, "Art/skin.png", Kind::Image, "entities/ghost/texture");
    expect(graph, "Models/hero.gltf#buffers/0/uri", ErrorCode::OutOfRange, "fewer than the 12 required");
    expect(graph, "Models/hero.gltf#buffers/1/uri", ErrorCode::OutOfRange, "11 bytes");
    f.write("Models/sub dir/hero.bin", std::string(12, 'x'));
    auto model = [&](std::string text) {
        f.write("Models/hero.gltf", text);
        return withExtra(f, "Art/skin.png", Kind::Image, "entities/ghost/texture");
    };
    auto replaced = [&](std::string_view from, std::string_view to) {
        auto text = hero;
        text.replace(text.find(from), from.size(), to);
        return model(text);
    };
    expect(replaced("sub%20dir/hero.bin", "../../hero.bin"), "Models/hero.gltf#buffers/0/uri", ErrorCode::OutsideRoot, "leaves the root");
    expect(replaced("sub%20dir/hero.bin", "https://example.com/hero.bin"), "Models/hero.gltf#buffers/0/uri", ErrorCode::Unsupported, "external URL");
    expect(replaced("sub%20dir/hero.bin", "sub%2"), "Models/hero.gltf#buffers/0/uri", ErrorCode::Corrupt, "percent");
    expect(replaced("sub%20dir/hero.bin", "sub\\\\hero.bin"), "Models/hero.gltf#buffers/0/uri", ErrorCode::InvalidValue, "unportable");
    expect(replaced(R"("byteLength":12})", R"("byteLength":-1})"), "Models/hero.gltf#buffers/0/byteLength", ErrorCode::Corrupt, "non-negative");
    expect(replaced(R"("version":"2.0")", R"("version":"1.0")"), "Models/hero.gltf#asset/version", ErrorCode::Unsupported, "2.x");
    expect(replaced(R"("name":"Skin")", R"("name":"Skin","name":"Hide")"), "Models/hero.gltf", ErrorCode::Corrupt, "duplicate member");
    expect(model("{\"asset\":{\"version\":\"2.0\"},}"), "Models/hero.gltf", ErrorCode::Corrupt, "expected member name");
    expect(model("{\"asset\":{\"version\":\"2.0\",\"x\":\"\xC0\xAF\"}}"), "Models/hero.gltf", ErrorCode::Corrupt, "UTF-8");
    expect(model("{\"asset\":{\"version\":\"2.0\",\"x\":\"\\ud800\"}}"), "Models/hero.gltf", ErrorCode::Corrupt, "surrogate");
    expect(model(std::string(200, '[') + std::string(200, ']')), "Models/hero.gltf", ErrorCode::Corrupt, "too deep");
    CHECK(model("{\"asset\":{\"version\":\"2.0\"},\"x\":\"\\u00e9\\ud83d\\ude00\",\"n\":-1.5e3}").ok());
    f.write("Models/hero.gltf", hero);

    // Container, signature and metadata faults are reported on the faulty file.
    auto file = [&](std::string_view path, std::string bytes) {
        f.write(path, bytes);
        return withExtra(f, "Art/skin.png", Kind::Image, "entities/ghost/texture");
    };
    expect(file("Models/tree.glb", glb(R"({"asset":{"version":"2.0"}})", "", 4)), "Models/tree.glb", ErrorCode::Corrupt, "length field");
    expect(file("Models/tree.glb", glb(R"({"asset":{"version":"2.0"},"buffers":[{"byteLength":8}]})", "abcd")),
           "Models/tree.glb#buffers/0", ErrorCode::Corrupt, "shorter than byteLength");
    expect(file("Models/tree.glb", "not a model"), "Models/tree.glb", ErrorCode::Corrupt, "GLB header");
    f.write("Models/tree.glb", glb(R"({"asset":{"version":"2.0"}})", ""));
    expect(file("Art/sign.png", "GIF89a"), "Art/sign.png", ErrorCode::Corrupt, "not a PNG image");
    f.write("Art/sign.png", png);
    expect(file("Sounds/pick.wav", "RIFF"), "Sounds/pick.wav", ErrorCode::Corrupt, "WAVE");
    f.write("Sounds/pick.wav", std::string("RIFF\0\0\0\0WAVEfmt ", 16));
    expect(file("Models/crate.mtl", "newmtl Wood\nmap_Kd\n"), "Models/crate.mtl#line 2", ErrorCode::Corrupt, "without a file");
    f.write("Models/crate.mtl", "newmtl Wood\nmap_Kd ../Art/wood.png\n");
    expect(file("Level.json", R"({"version":2,"entities":[]})"), "Level.json", ErrorCode::Unsupported, "version 1 scene");
    f.write("Level.json", level);
    expect(file("Models/hero.gltf.meta", "haniya-meta 1\nid 0123456789abcdef0123456789abcdef\nimporter glb 1\n"),
           "Models/hero.gltf.meta", ErrorCode::Conflict, "names importer glb");
    expect(file("Models/hero.gltf.meta", "haniya-meta 2\n"), "Models/hero.gltf.meta", ErrorCode::Unsupported, "line 1");

    // Read limits apply before any content is read.
    auto small = f.source(16);
    const auto importers = Importers::standard();
    graph = collect(small, importers, "Level.json");
    expect(graph, "Level.json", ErrorCode::OutOfRange, "read limit");
    CHECK(small.reads().empty());

    // Links are never followed, even to a file inside the root.
    std::error_code ec;
    fs::create_symlink(f.root / "Art/wood.png", f.root / "Art/link.png", ec);
    if (!ec) expect(withExtra(f, "Art/link.png", Kind::Image, "entities/ghost/texture"), "Level.json#entities/ghost/texture",
                    ErrorCode::OutsideRoot, "not followed");
    else std::cout << "symbolic links unavailable; link case skipped\n";
    CHECK(failure(SourceRoot::open(f.root / "Missing")).code == ErrorCode::MissingInput);
}

void metadata() {
    Meta meta{*AssetId::decode("0123456789abcdef0123456789abcdef"), "gltf", 1,
              {{"units", "0.01"}, {"source.tool", "Blender 4.1"}, {"preset", ""}},
              {{"mesh/Body Left%", *AssetId::decode("00000000000000000000000000000002")}}};
    const auto text = encodeMeta(meta);
    CHECK(text.find("set source.tool Blender%204.1\n") != std::string::npos);
    CHECK(text.find("sub mesh/Body%20Left%25 ") != std::string::npos && text.find("set preset %\n") != std::string::npos);
    const auto back = value(decodeMeta(text, "a.meta"));
    CHECK(encodeMeta(back) == text && back.settings.at("preset").empty() && back.subresources.contains("mesh/Body Left%"));
    auto bad = [](std::string text, ErrorCode code, std::string_view message) {
        const auto error = failure(decodeMeta(text, "x.meta"));
        CHECK(error.code == code && error.path == "x.meta" && error.message.find(message) != std::string::npos);
    };
    const std::string head = "haniya-meta 1\nid 0123456789abcdef0123456789abcdef\nimporter gltf 1\n";
    bad("", ErrorCode::Unsupported, "line 1");
    bad(head + "colour red\n", ErrorCode::Corrupt, "line 4: unknown line");
    bad(head + "set units 1\nset units 2\n", ErrorCode::Conflict, "line 5: duplicate setting units");
    bad(head + "set Units 1\n", ErrorCode::Corrupt, "malformed setting");
    bad(head + "sub mesh/A 0123456789ABCDEF0123456789ABCDEF\n", ErrorCode::InvalidId, "line 4");
    bad(head + "sub mesh/A 00000000000000000000000000000000\n", ErrorCode::InvalidId, "line 4");
    bad(head + "sub mesh/A 0123456789abcdef0123456789abcdef\n", ErrorCode::Conflict, "reuses an ID");
    bad(head + "set units 1", ErrorCode::Corrupt, "final newline");
    bad("haniya-meta 1\nimporter gltf 1\n", ErrorCode::Corrupt, "missing id");

    // Reconcile keeps surviving IDs, issues new ones and reports removals.
    unsigned next = 16;
    const IdSource counter = [&] {
        char text[33];
        std::snprintf(text, sizeof text, "%032x", next++);
        return *AssetId::decode(text);
    };
    Scan scan;
    scan.subresources = {{"mesh/Body", "mesh", "Body", 0}, {"mesh/Head", "mesh", "Head", 1}};
    const auto importers = Importers::standard();
    const auto& gltf = *importers.find("x.gltf");
    auto previous = meta;
    previous.subresources = {{"mesh/Body", *AssetId::decode("00000000000000000000000000000002")},
                             {"mesh/Tail", *AssetId::decode("00000000000000000000000000000003")}};
    const auto kept = reconcile(previous, gltf, scan, counter);
    CHECK(!kept.created && kept.meta.id == meta.id && kept.meta.settings == meta.settings);
    CHECK(kept.meta.subresources.at("mesh/Body").text() == "00000000000000000000000000000002");
    CHECK(kept.meta.subresources.at("mesh/Head").text() == "00000000000000000000000000000010");
    CHECK(kept.added == std::vector<std::string>{"mesh/Head"} && kept.removed == std::vector<std::string>{"mesh/Tail"});
    const auto fresh = reconcile(std::nullopt, gltf, scan, counter);
    CHECK(fresh.created && fresh.meta.id.text() == "00000000000000000000000000000011" && fresh.added.size() == 2);
    CHECK(fresh.meta.importer == "gltf" && fresh.meta.version == 1);
    const auto random = randomIds();
    CHECK(random() != random());
}

void samples(const fs::path& directory) {
    auto source = value(SourceRoot::open(directory));
    const auto importers = Importers::standard();
    for (const auto* scene : {"Valley.json", "Switchback.json", "Harbor.json", "Orchard.json", "Glide.json"}) {
        const auto graph = collect(source, importers, scene);
        if (!graph.ok()) throw std::runtime_error(std::string(scene) + ": " + graph.errors.front().path + ": " + graph.errors.front().message);
    }
    const auto valley = collect(source, importers, "Valley.json");
    CHECK(has(valley.files(), "Models/spruce.glb") && valley.referrers("Models/spruce.glb").size() > 1);
    CHECK(has(collect(source, importers, "Switchback.json").files(Kind::Sound), "Sounds/spark.wav"));
    CHECK(has(collect(source, importers, "Glide.json").files(), "Scripts/Glide.lua"));
    CHECK(collect(source, importers, "Games/Street/Modules/street.lua").ok());
}

std::string slurp(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    std::stringstream text;
    text << in.rdbuf();
    return text.str();
}

void command(const fs::path& tool) {
    Fixture f;
    project(f);
    const auto out = f.root / "out.json";
    auto run = [&](std::string args) {
        auto line = "\"" + tool.string() + "\" " + args + " > \"" + out.string() + "\"";
#ifdef _WIN32
        line = "\"" + line + "\"";
#endif
        return std::system(line.c_str());
    };
    const auto root = "\"" + f.root.string() + "\"";
    CHECK(run("list " + root + " Level.json") == 0);
    auto text = slurp(out);
    CHECK(text.starts_with("{\"ok\":true") && text.find("\"path\":\"Models/sub dir/hero.bin\"") != std::string::npos);
    CHECK(text.find("\"id\":\"0123456789abcdef0123456789abcdef\"") != std::string::npos);
    CHECK(run("referrers " + root + " Art/wood.png Level.json") == 0);
    text = slurp(out);
    CHECK(text.find("\"dependents\":[\"Level.json\",\"Models/crate.mtl\",\"Models/crate.obj\"]") != std::string::npos);
    f.write("Art/wood.png", "bad");
    CHECK(run("list " + root + " Level.json") != 0);
    text = slurp(out);
    CHECK(text.find("\"code\":\"input.corrupt\",\"path\":\"Art/wood.png\"") != std::string::npos);
    CHECK(run("list") != 0);
}
}

int main(int argc, char** argv) try {
    if (argc != 3) throw std::invalid_argument("usage: AssetsTests Samples haniya_assets");
    paths();
    registry();
    listing();
    failures();
    metadata();
    samples(argv[1]);
    command(argv[2]);
    std::cout << "assets tests passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
