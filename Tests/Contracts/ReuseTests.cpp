// A running game that loads its scripts again: static generators run only when something they depend on is another.
#include <haniya/content/Codec.hpp>
#include <haniya/cook/Reuse.hpp>
#include <cstdio>
#include <fstream>
#include <stdexcept>

using namespace haniya;
namespace fs = std::filesystem;

namespace {
void need(bool ok, const std::string& what) {
    if (!ok) throw std::runtime_error(what);
}
void runs(std::size_t found, std::size_t expected, const std::string& what) {
    need(found == expected, what + ": " + std::to_string(found) + " ran instead of " + std::to_string(expected));
}
template <class T> T take(base::Result<T> result) {
    if (auto* error = std::get_if<base::Error>(&result)) throw std::runtime_error(error->path + ": " + error->message);
    return std::get<T>(std::move(result));
}

struct Game {
    fs::path path = fs::temp_directory_path() / "haniya-reuse";
    std::unique_ptr<runtime::Session> session;
    std::shared_ptr<script::LoadWatch> watch;

    Game() {
        fs::remove_all(path);
        write("project.haniya", R"({"format":2,"id":"0123456789abcdef0123456789abcdef","name":"Reuse","entry":"dist/main.js",
            "limits":{"scriptStackKiB":2048},"build":{"cache":"cache"}})");
        write("Art/width.txt", "2");
        write("dist/numbers.js", "export const unrelated = 1;\nexport const height = 3;\n");
        write("dist/main.js", R"(import { defineAsset, defineScene, defineSystem, gen } from "@haniya/engine";
import { height } from "./numbers.js";
export const plain = defineAsset("plain", () => gen.box({ width: 1, height }));
export const read = defineAsset("read", (g) => gen.box({ width: Number(g.readText("Art/width.txt")) }), { files: ["Art/width.txt"] });
export const any = defineAsset("any", () => gen.box({ width: 1 + Date.now() % 7 }));
export const land = defineScene("land", (scene) => { scene.add("a", { mesh: plain }); });
defineSystem({ name: "count", run() {} });
defineSystem({ name: "watched", run() { if ("__haniya_statement" in globalThis || Error.stackTraceLimit > 1000) throw new Error("still watched"); } });
)");
    }
    ~Game() {
        session.reset();
        watch.reset();
        std::error_code ec;
        fs::remove_all(path, ec);
    }
    void write(const std::string& name, std::string_view text) const {
        fs::create_directories((path / name).parent_path());
        std::ofstream(path / name, std::ios::binary) << text;
    }
    void change(const std::string& name, std::string_view from, std::string_view to) const {
        std::ifstream in(path / name, std::ios::binary);
        std::string text(std::istreambuf_iterator<char>(in), {});
        in.close();
        const auto at = text.find(from);
        need(at != text.npos, "nothing to change");
        write(name, text.replace(at, from.size(), to));
    }
    void start(const std::string& fonts = "one") {
        session.reset();
        watch = take(cook::reuseGenerators(take(runtime::loadProject(path)), fonts));
        runtime::HostCallbacks callbacks;
        callbacks.loading = watch;
        session = take(runtime::Session::open(path, 1, std::move(callbacks)));
        step();
    }
    void step() {
        (void)take(session->step());
    }
    // How many static generators ran.
    std::size_t reload() {
        const auto before = session->host().contentWork().generators[0];
        if (auto error = session->reload()) throw std::runtime_error(error->path + ": " + error->message);
        step();
        return session->host().contentWork().generators[0] - before;
    }
    std::size_t ran() const { return session->host().contentWork().generators[0]; }
};

void onlyWhatChanged() {
    Game game;
    game.start();
    runs(game.ran(), 4, "not every generator ran at first");
    // The one that read the clock without saying how long its result lasts runs every time, as it does without a cache.
    runs(game.reload(), 1, "generators ran again without a change");
    game.change("dist/numbers.js", "unrelated = 1", "unrelated = 2");
    runs(game.reload(), 1, "a value nothing uses made generators run");
    game.change("dist/numbers.js", "height = 3", "height = 4");
    runs(game.reload(), 3, "what uses the height has to run: the box, and the scene that shows it");
    game.change("dist/numbers.js", "height = 4", "height = 3");
    runs(game.reload(), 1, "an earlier result was not found again");
    game.write("Art/width.txt", "5");
    runs(game.reload(), 2, "a file that a generator reads changed unseen");
    game.start();
    runs(game.ran(), 1, "the next start made everything again");
    game.start("two");
    runs(game.ran(), 4, "other fonts can give other results");
}

// The content is the same with and without a cache.
void sameContent() {
    Game game;
    game.change("dist/main.js", "Date.now() % 7", "2");
    const auto content = [&] {
        std::vector<std::vector<std::uint8_t>> out;
        for (const char* key : {"plain", "read", "any", "land"}) {
            const auto value = game.session->host().content(key);
            need(value != nullptr, std::string("no content ") + key);
            out.push_back(content::encode(*value));
        }
        return out;
    };
    game.start();
    game.start();
    runs(game.ran(), 0, "a generator without a word about its lifetime ran though it read no clock");
    const auto cached = content();
    game.session = take(runtime::Session::open(game.path, 1, {}));
    need(game.ran() == 4 && content() == cached, "the cache gave other content");
}

// Something all modules share decides every generator after it.
void sharedChanges() {
    Game game;
    game.change("dist/numbers.js", "export const unrelated = 1;", "Math.extra = 1; export const unrelated = 1;");
    game.start();
    runs(game.reload(), 1, "an unchanged global made generators run");
    game.change("dist/numbers.js", "Math.extra = 1", "Math.extra = 2");
    runs(game.reload(), 4, "a changed global was not noticed");
}

// What is wrong is said as without a cache, and the game goes on with the last good scripts.
void mistakes() {
    Game game;
    game.start();
    game.change("dist/main.js", "gen.box({ width: 1, height })", "gen.box({ width: 1, height ))");
    auto error = game.session->reload();
    need(error && error->path.find("dist/main.js:3") != std::string::npos, "a syntax error has no place: " + (error ? error->path + " " + error->message : "none"));
    game.step();
    game.change("dist/main.js", "height ))", "height: missing })");
    error = game.session->reload();
    need(error && error->message.find("missing is not defined") != std::string::npos, "an error in a generator was lost");
    game.step();
    game.change("dist/main.js", "height: missing", "height");
    runs(game.reload(), 1, "the results from before the mistake were lost");
}
}  // namespace

int main() {
    try {
        onlyWhatChanged();
        sameContent();
        sharedChanges();
        mistakes();
    } catch (const std::exception& e) {
        std::fprintf(stderr, "FAIL: %s\n", e.what());
        return 1;
    }
    std::puts("Reuse: only generators whose code, values, files or globals changed ran again");
    return 0;
}
