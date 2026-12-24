// The build graph and its cache: keys, reuse, failure, cancelling and several users at once.
#include <haniya/base/Sha256.hpp>
#include <haniya/content/Codec.hpp>
#include <haniya/cook/Builder.hpp>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <thread>
#ifdef _WIN32
#include <process.h>
#else
#include <sys/wait.h>
#include <unistd.h>
#endif

using namespace haniya;
namespace c = haniya::content;
namespace fs = std::filesystem;
#define CHECK(...) do { if (!(__VA_ARGS__)) throw std::runtime_error(#__VA_ARGS__ " at " + std::to_string(__LINE__)); } while (false)

namespace {
template<class T> T take(base::Result<T> result) {
    if (auto* e = std::get_if<base::Error>(&result)) throw std::runtime_error(e->path + ": " + e->message);
    return std::get<T>(std::move(result));
}
void ok(const cook::Status& status) {
    if (status) throw std::runtime_error(status->path + ": " + status->message);
}

struct Folder {
    fs::path path;
    explicit Folder(const char* name) : path(fs::temp_directory_path() / ("haniya-cook-" + std::string(name) + "-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()))) { fs::create_directories(path); }
    ~Folder() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

std::string textOf(const cook::Bytes& bytes) { return {bytes.begin(), bytes.end()}; }
cook::Bytes bytesOf(std::string_view text) { return {text.begin(), text.end()}; }

void sha() {
    CHECK(base::sha256(std::string_view{}) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    CHECK(base::sha256(std::string_view("abc")) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CHECK(base::sha256(std::string_view("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq")) ==
          "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    const std::string million(1000000, 'a');
    CHECK(base::sha256(million) == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
    base::Sha256 parts;
    for (std::size_t at = 0, step = 1; at < million.size(); at += step, step = step % 190 + 1) parts.raw(std::string_view(million).substr(at, step));
    CHECK(parts.hex() == base::sha256(million));
}

// Every field differs from its default, so one the codec forgets shows up.
void codec() {
    c::ModelAsset model;
    model.nodes = {{"root", "Root", -1, {{base::Vec3{1, 2, 3}, {4, 5, 6}, {7, 8, 9}}, {10, 11, 12}}, {0}, true}};
    auto& mesh = model.meshes.emplace_back(c::MeshAsset{"m", "Mesh", {}, {0}}).data;
    mesh.positions = {{1, 2, 3}, {4, 5, 6}, {7, 8, 10}};
    mesh.normals = {{0, 1, 0}, {0, 1, 0}, {0, -0.f, 1}};
    mesh.uvs = mesh.uvs1 = {{.1f, .2f}, {.3f, .4f}, {.5f, .6f}};
    mesh.colors = {{.1f, .2f, .3f, .4f}, {}, {}};
    mesh.tangents = {{1, 0, 0, -1}, {1, 0, 0, 1}, {1, 0, 0, 1}};
    mesh.indices = {0, 1, 2};
    mesh.submeshes = {{0, 3, 1}};
    mesh.layout.streams = {{12}};
    mesh.layout.attributes = {{"position", render::AttributeFormat::F16, 4, 8, 2}};
    mesh.vertexStreams = {{1, 2, 3}, {}};
    mesh.topology = render::Topology::Lines;
    mesh.vertexCount = 3;
    c::MaterialAsset material{"mat", "Material", {}, {{"baseColor", 1, c::Usage::Data, "rgba"}}};
    auto& m = material.data;
    m.baseColor = {.1f, .2f, .3f, .4f};
    m.metallic = .5f, m.roughness = .6f, m.emissive = {1, 2, 3}, m.alpha = render::AlphaMode::Mask, m.cutoff = .7f;
    m.doubleSided = m.unlit = m.distanceField = true;
    m.shader = "toon", m.params = {1, 2, 3, 4}, m.normalScale = 2, m.occlusionStrength = .3f, m.ior = 1.4f, m.specular = .2f;
    m.specularColor = {.1f, .2f, .3f}, m.clearcoat = .4f, m.clearcoatRoughness = .5f, m.clearcoatNormalScale = .6f;
    m.sheenColor = {.3f, .2f, .1f}, m.sheenRoughness = .7f, m.anisotropy = .8f, m.anisotropyRotation = .9f, m.iridescence = .1f, m.iridescenceIor = 1.7f, m.iridescenceThickness = {12, 34};
    m.uv[render::MaterialTexture::Normal] = {1, {.1f, .2f}, {2, 3}, .4f};
    m.pointSize = 3, m.lineWidth = 2, m.blend = render::BlendMode::Additive, m.depthTest = false, m.depthWrite = false, m.cull = render::CullMode::Front;
    m.pixels = {render::BlendState{{render::BlendFactor::Zero, render::BlendFactor::One}, {}}, 3, render::CompareOp::Always, render::StencilState{render::CompareOp::Less, 9}};
    m.polygonOffset = {1, 2}, m.displacementBounds = {1, 2, 3}, m.uniforms["wind"] = render::UniformValue::fromVec4(1, 2, 3, 4);
    model.materials = {material};
    c::ImageAsset image;
    image.texture.width = 1, image.texture.height = 2, image.texture.format = render::PixelFormat::RG8, image.texture.srgb = false;
    image.texture.filter = render::Filter::Nearest, image.texture.wrap = render::Wrap::Clamp, image.texture.wrapV = render::Wrap::Mirror;
    image.texture.mipmaps = false, image.texture.pixels = {1, 2, 3, 4}, image.texture.mipPixels = {5}, image.texture.layers = 2;
    image.texture.dimension = render::TextureDimension::Tex2DArray, image.texture.usage = render::TextureUsage::Storage;
    image.usage = c::Usage::Normal, image.sourceFormat = "rg8", image.sourceChannels = 2, image.bitDepth = 8, image.alpha = true;
    model.images = {image};
    model.facts = {"centimeter", .01f, "+Z", "-Y", "z-up", "center", {1, 2, 3}, {{-1, -2, -3}, {4, 5, 6}}};
    c::SoundAsset sound{48000, 2, 3, .5, "pcm16", std::pair<std::uint64_t, std::uint64_t>{1, 2}, {.1f, -.2f, .3f, 0, 0, 1}};
    c::FontAsset font{{1, 2, 3}, 1, 2, "ttc", "Sans"};
    c::ContourSet profile{{{{1, 2}, {3, 4}}}, false};
    for (const auto& value : {c::Value(model), c::Value(image), c::Value(sound), c::Value(font), c::Value(profile)}) {
        const auto bytes = c::encode(value);
        CHECK(take(c::decodeValue(bytes, "x")) == value && c::encode(take(c::decodeValue(bytes, "x"))) == bytes);
        for (std::size_t size = 0; size < bytes.size(); size += 1 + size / 9)
            CHECK(std::get<base::Error>(c::decodeValue({bytes.data(), size}, "x")).code == base::ErrorCode::Corrupt);
    }
    c::Node node{"key", "mesh", {{"w", 1.5}}, {"a", "b"}, c::Lifetime::Dynamic, 7, "main.ts:1:2", {{{1, 2}}}, {{"o", "p"}},
                 {{"arr", {1, 2}}}, {"f.txt"}, {"group", "key"}, true, {{"positions", {1, 2, 3, 4}}}};
    const auto again = take(c::decodeNodes(c::encode(std::vector{node, node}), "x"));
    CHECK(again.size() == 2 && c::encode(again) == c::encode(std::vector{node, node}));
    CHECK(again[1].key == "key" && again[1].blobs == node.blobs && again[1].arrays == node.arrays && again[1].memberPath == node.memberPath &&
          again[1].internal && again[1].seed == 7 && again[1].lifetime == c::Lifetime::Dynamic && again[1].rings == node.rings);
    auto other = c::encode(c::Value(font));
    other[4] = 99;
    CHECK(std::get<base::Error>(c::decodeValue(other, "x")).message.find("layout 99") != std::string::npos);
}

// Files in memory, and nodes that join their inputs and files into one text.
struct Bench {
    std::map<std::string, std::string> files;
    std::atomic<int> runs{0};
    std::atomic<bool> cancel{false};
    cook::Node join(const std::string& id, std::vector<std::string> inputs = {}, std::vector<std::string> reads = {}, cook::Values params = {}) {
        auto own = params;
        for (const auto& path : reads) params.emplace_back("path " + path, "read");  // What a node may ask for follows from its values.
        cook::Node node{id, "content", "join", "1", std::move(params), 0, std::move(inputs), id + ".ts:1"};
        node.run = [this, reads, all = std::move(own)](cook::Context& context) -> cook::Result<cook::Made> {
            ++runs;
            std::string out;
            for (const auto& [name, value] : all) out += name + "=" + value + ";";
            for (const auto& input : context.inputs) out += "(" + textOf(*input) + ")";
            for (const auto& path : reads) {
                const auto& file = context.read(path);
                out += std::holds_alternative<cook::Bytes>(file) ? textOf(std::get<0>(file)) : "-";
            }
            return cook::Made{bytesOf(out), "note of " + std::to_string(out.size())};
        };
        return node;
    }
    struct Done {
        std::map<std::string, cook::Outcome> outcomes;
        std::map<std::string, std::string> products;
        std::map<std::string, cook::Known> known;
        std::optional<base::Error> error;
        int count(cook::State state) const {
            return int(std::count_if(outcomes.begin(), outcomes.end(), [&](const auto& o) { return o.second.state == state; }));
        }
    };
    Done build(cook::Store& store, std::vector<cook::Node> nodes, unsigned jobs = 4, const std::map<std::string, cook::Known>& before = {}) {
        cook::Sources sources([this](std::string_view path) -> cook::Result<cook::Bytes> {
            const auto it = files.find(std::string(path));
            if (it == files.end()) return base::Error{base::ErrorCode::MissingInput, std::string(path), "file not found"};
            return bytesOf(it->second);
        });
        cook::Builder builder(store, sources, {"test", "release", jobs, &cancel});
        ok(builder.run(std::move(nodes), before));
        Done out{builder.outcomes(), {}, {}, builder.firstError()};
        for (const auto& [id, outcome] : out.outcomes) {
            out.known[id] = {outcome.key, outcome.inputs};
            if (!outcome.product.empty()) out.products[id] = textOf(*take(builder.product(id)));
        }
        return out;
    }
};
using cook::State;

void reuse() {
    Folder folder("reuse");
    auto store = take(cook::Store::open(folder.path));
    Bench bench;
    bench.files = {{"a.txt", "A"}, {"b.txt", "B"}};
    const auto graph = [&](std::string width = "1", std::string name = "left") {
        return std::vector{bench.join("top", {name, "right"}), bench.join(name, {}, {"a.txt"}, {{"width", width}}),
                           bench.join("right", {}, {"b.txt", "b.meta"}), bench.join("other", {}, {}, {{"x", "1"}})};
    };
    const auto first = bench.build(*store, graph());
    CHECK(bench.runs == 4 && first.count(State::Built) == 4 && first.products.at("top") == "(width=1;A)(B-)");
    CHECK(first.outcomes.at("top").reason == "first build" && first.outcomes.at("right").note == "note of 2");
    const auto second = bench.build(*store, graph());
    CHECK(bench.runs == 4 && second.count(State::Reused) == 4 && second.products == first.products);
    CHECK(second.outcomes.at("right").note == "note of 2" && second.outcomes.at("top").key == first.outcomes.at("top").key);

    // One parameter: only what depends on it runs, and the report says why.
    const auto wider = bench.build(*store, graph("2"), 4, second.known);
    CHECK(bench.runs == 6 && wider.outcomes.at("left").reason == "param width changed from 1 to 2");
    CHECK(wider.outcomes.at("top").reason == "input 1 left changed" && wider.outcomes.at("other").state == State::Reused);
    // Back again: the old results are still there.
    CHECK(bench.build(*store, graph()).count(State::Reused) == 4 && bench.runs == 6);
    // Another name for the same input changes nothing for whoever reads it.
    const auto renamed = bench.build(*store, graph("1", "links"));
    CHECK(bench.runs == 6 && renamed.products.at("top") == first.products.at("top"));

    // A file that was looked for and missing is part of the key.
    bench.files["b.meta"] = "!";
    const auto met = bench.build(*store, graph(), 4, second.known);
    CHECK(met.products.at("right") == "B!" && met.outcomes.at("right").reason == "file b.meta exists now" && bench.runs == 8);
    bench.files.erase("b.meta");
    CHECK(bench.build(*store, graph()).count(State::Reused) == 4);
    // A file that changes without changing the product stops there.
    bench.files["b.txt"] = "C";
    const auto changed = bench.build(*store, graph(), 4, second.known);
    CHECK(changed.outcomes.at("right").reason == "file b.txt changed" && changed.products.at("top") == "(width=1;A)(C-)");
    // A new version of a tool, another platform and another quality are new keys.
    auto newer = graph();
    for (auto& node : newer) node.version = "2";
    const auto version = bench.build(*store, newer, 4, second.known);
    CHECK(version.count(State::Built) >= 3 && version.outcomes.at("other").reason == "version changed from 1 to 2");
}

void failures() {
    Folder folder("failures");
    auto store = take(cook::Store::open(folder.path));
    Bench bench;
    cook::Sources none([](std::string_view path) -> cook::Result<cook::Bytes> { return base::Error{base::ErrorCode::MissingInput, std::string(path), ""}; });
    const auto refuse = [&](std::vector<cook::Node> nodes) {
        cook::Builder builder(*store, none, {"test"});
        const auto error = builder.run(std::move(nodes), {});
        CHECK(error && bench.runs == 0);
        return *error;
    };
    const auto cycle = refuse({bench.join("start", {"a"}), bench.join("a", {"b"}), bench.join("b", {"c"}), bench.join("c", {"a"}), bench.join("free")});
    CHECK(cycle.code == base::ErrorCode::Cycle && cycle.message == "a -> b -> c -> a");
    CHECK(refuse({bench.join("self", {"self"})}).message == "self -> self");
    CHECK(refuse({bench.join("a", {"nobody"})}).message == "missing input nobody");
    CHECK(refuse({bench.join("a"), bench.join("a")}).code == base::ErrorCode::Conflict);

    // An error stops only what needs the node, and is the same for every number of threads.
    for (const unsigned jobs : {1u, 2u, 8u}) {
        auto bad = bench.join("bad", {}, {}, {{"i", "1"}}), worse = bench.join("worse", {}, {}, {{"i", "2"}});
        bad.run = [](cook::Context&) -> cook::Result<cook::Made> { return base::Error{base::ErrorCode::InvalidValue, "bad.ts:3", "no"}; };
        worse.run = [](cook::Context&) -> cook::Result<cook::Made> { throw std::runtime_error("thrown"); };
        const auto done = bench.build(*store, {bad, worse, bench.join("needs", {"bad"}), bench.join("more", {"needs"}), bench.join("fine")}, jobs);
        CHECK(done.error && done.error->path == "bad.ts:3" && done.count(State::Failed) == 2 && done.count(State::Blocked) == 2);
        CHECK(done.products.at("fine").empty() && done.outcomes.at("worse").error->message == "thrown");
    }
}

void damage() {
    Folder folder("damage");
    Bench bench;
    bench.files["a.txt"] = std::string(5000, 'x');
    const auto graph = [&] { return std::vector{bench.join("a", {}, {"a.txt"}), bench.join("b", {"a"})}; };
    std::map<std::string, std::string> right;
    {
        auto store = take(cook::Store::open(folder.path));
        right = bench.build(*store, graph()).products;
        CHECK(bench.runs == 2);
    }
    // Any file of the cache cut short, altered or gone: found out and made again.
    std::vector<fs::path> files;
    for (const auto& entry : fs::recursive_directory_iterator(folder.path / "v1"))
        if (entry.is_regular_file() && entry.path().filename() != "lock") files.push_back(entry.path());
    CHECK(files.size() == 6);  // Two products, results and lists of files.
    for (const auto& file : files)
        for (int how = 0; how < 3; ++how) {
            if (how == 0) fs::resize_file(file, fs::file_size(file) / 2);
            if (how == 1) std::fstream(file, std::ios::in | std::ios::out | std::ios::binary).put('?');
            if (how == 2) fs::remove(file);
            auto store = take(cook::Store::open(folder.path));
            const int before = bench.runs;
            CHECK(bench.build(*store, graph()).products == right && bench.runs == before + 1);
            CHECK(bench.build(*store, graph()).count(State::Reused) == 2);
        }
    // Files a killed process left unfinished are never taken for products.
    std::ofstream(folder.path / "v1/unfinished/half") << "half";
    auto store = take(cook::Store::open(folder.path));
    CHECK(bench.build(*store, graph()).count(State::Reused) == 2);
}

void cancelling() {
    Folder folder("cancel");
    auto store = take(cook::Store::open(folder.path));
    Bench bench;
    std::vector<cook::Node> nodes;
    for (int i = 0; i < 20; ++i) nodes.push_back(bench.join("n" + std::to_string(100 + i), i ? std::vector{"n" + std::to_string(99 + i)} : std::vector<std::string>{}, {}, {{"i", std::to_string(i)}}));
    auto stopping = nodes;
    stopping[9].run = [&, run = nodes[9].run](cook::Context& context) {
        bench.cancel = true;
        return run(context);
    };
    const auto stopped = bench.build(*store, stopping);
    CHECK(bench.runs == 10 && stopped.count(State::Built) == 10 && stopped.count(State::Cancelled) == 10 && !stopped.error);
    bench.cancel = false;
    const auto rest = bench.build(*store, nodes);
    CHECK(bench.runs == 20 && rest.count(State::Reused) == 10 && rest.count(State::Built) == 10);
}

void threads() {
    Bench bench;
    std::vector<cook::Node> nodes;
    for (int i = 0; i < 200; ++i) {
        std::vector<std::string> inputs;
        for (int j : {i / 2, i / 3, i - 7}) if (j >= 0 && j < i) inputs.push_back("n" + std::to_string(j));
        // Every tenth node is the same work under another name.
        nodes.push_back(bench.join("n" + std::to_string(i), i < 20 ? std::vector<std::string>{} : inputs, {"f" + std::to_string(i % 5)}, {{"i", std::to_string(i % 10 ? i : 0)}}));
    }
    bench.files = {{"f0", "0"}, {"f1", "1"}, {"f3", "3"}};
    std::map<std::string, std::string> products, keys;
    int runs = 0;
    for (const unsigned jobs : {1u, 3u, 16u}) {
        Folder folder("threads");
        auto store = take(cook::Store::open(folder.path));
        bench.runs = 0;
        const auto done = bench.build(*store, nodes, jobs);
        std::map<std::string, std::string> now;
        for (const auto& [id, outcome] : done.outcomes) now[id] = outcome.key;
        if (products.empty()) products = done.products, keys = now, runs = bench.runs;
        CHECK(done.products == products && now == keys && bench.runs == runs && runs < 200);
    }
    // A tool that cannot run twice at a time never does.
    std::atomic<int> inside{0}, most{0};
    std::vector<cook::Node> alone;
    for (int i = 0; i < 12; ++i) {
        auto& node = alone.emplace_back(bench.join("a" + std::to_string(i), {}, {}, {{"i", std::to_string(i)}}));
        node.alone = true;
        node.run = [&](cook::Context&) -> cook::Result<cook::Made> {
            most = std::max(most.load(), ++inside);
            std::this_thread::yield();
            --inside;
            return cook::Made{};
        };
    }
    Folder folder("alone");
    auto store = take(cook::Store::open(folder.path));
    CHECK(bench.build(*store, alone, 8).count(State::Built) == 12 && most == 1);
}

void reclaiming() {
    Folder folder("reclaim");
    Bench bench;
    const auto graph = [&](const std::string& name) {
        std::vector<cook::Node> nodes;
        for (int i = 0; i < 4; ++i) {
            bench.files[name + std::to_string(i)] = name + std::to_string(i) + std::string(10000, 'x');
            nodes.push_back(bench.join(name + std::to_string(i), {}, {name + std::to_string(i)}));
        }
        return nodes;
    };
    auto old = take(cook::Store::open(folder.path));
    (void)bench.build(*old, graph("old"));
    {
        auto store = take(cook::Store::open(folder.path));
        (void)bench.build(*store, graph("new"));
        const auto busy = store->reclaim(0);  // `old` still has the cache open.
        CHECK(busy.busy && busy.files == 0);
        old.reset();
        const auto done = store->reclaim(0);  // Its own products stay, whatever the limit says.
        CHECK(!done.busy && done.files == 12 && done.after > 40000 && done.after < 50000);
        CHECK(bench.build(*store, graph("new")).count(State::Reused) == 4);
    }
    auto store = take(cook::Store::open(folder.path));
    CHECK(bench.build(*store, graph("old")).count(State::Built) == 4);
    CHECK(store->reclaim(1ull << 40).files == 0);
    CHECK(fs::exists(folder.path / ".gitignore"));
}

// Several processes build the same thing in one cache; some are killed on the way.
std::vector<cook::Node> shared(Bench& bench) {
    std::vector<cook::Node> nodes;
    for (int i = 0; i < 60; ++i) {
        auto& node = nodes.emplace_back(bench.join("n" + std::to_string(i), i < 6 ? std::vector<std::string>{} : std::vector{"n" + std::to_string(i / 2)}, {}, {{"i", std::to_string(i)}}));
        node.run = [run = node.run](cook::Context& context) {
            auto made = run(context);
            std::get<cook::Made>(made).product.resize(60000, 'z');
            return made;
        };
    }
    return nodes;
}
int child(const char* folder, int stop) {
    Bench bench;
    auto nodes = shared(bench);
    if (stop) nodes[std::size_t(stop)].run = [](cook::Context&) -> cook::Result<cook::Made> { std::_Exit(3); };
    auto store = take(cook::Store::open(folder));
    const auto done = bench.build(*store, nodes);
    if (done.error) std::cerr << done.error->path << ": " << done.error->message << "\n";
    return done.count(State::Built) + done.count(State::Reused) == 60 ? 0 : 1;
}
void processes(const char* self) {
    Folder folder("processes");
    std::vector<std::intptr_t> running;
    for (int i = 0; i < 6; ++i) {
        const auto stop = std::to_string(i % 2 ? i * 9 : 0);
#ifdef _WIN32
        running.push_back(_spawnl(_P_NOWAIT, self, "CookTests", "child", folder.path.string().c_str(), stop.c_str(), nullptr));
#else
        const auto pid = fork();
        if (!pid) {
            execl(self, self, "child", folder.path.c_str(), stop.c_str(), nullptr);
            _exit(9);
        }
        running.push_back(pid);
#endif
    }
    for (std::size_t i = 0; i < running.size(); ++i) {
        int code = -1;
#ifdef _WIN32
        CHECK(_cwait(&code, running[i], 0) == running[i]);
#else
        CHECK(waitpid(pid_t(running[i]), &code, 0) == running[i]);
        code = WIFEXITED(code) ? WEXITSTATUS(code) : -1;
#endif
        // Another process may have made the node first that would have ended this one.
        if (code != 0 && !(i % 2 && code == 3)) throw std::runtime_error("process " + std::to_string(i) + " ended with " + std::to_string(code));
    }
    Bench bench;
    auto store = take(cook::Store::open(folder.path));
    const auto here = bench.build(*store, shared(bench));
    CHECK(here.count(State::Reused) == 60);
    Folder fresh("fresh");
    auto clean = take(cook::Store::open(fresh.path));
    CHECK(bench.build(*clean, shared(bench), 1).products == here.products);
}
}  // namespace

int main(int argc, char** argv) try {
    if (argc == 4 && std::string_view(argv[1]) == "child") return child(argv[2], std::atoi(argv[3]));
    sha();
    codec();
    reuse();
    failures();
    damage();
    cancelling();
    threads();
    reclaiming();
    processes(argv[0]);
    std::cout << "Cook contracts passed\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
