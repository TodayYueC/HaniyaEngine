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
    std::vector<std::string> slow;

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
        watch = take(cook::reuseGenerators(take(runtime::loadProject(path)), fonts, [this](std::vector<std::string> lines) { slow = std::move(lines); }));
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

// Functions of the engine and of the language under names of the project are what they are; one made while loading is not
// known. That such content is made every time is said when it takes long.
void namedFunctions() {
    Game game;
    game.change("dist/numbers.js", "export const height = 3;", "import { Scalar } from \"@haniya/engine\";\nconst { clamp, lerp } = Scalar, tools = { round: Math.round };\n"
                                   "export const height = tools.round(clamp(lerp(2, 4, .5), 0, 9));\nexport const at = (x) => tools.round(lerp(clamp(x, 0, 1), 3, .5));");
    game.change("dist/main.js", "import { height }", "import { height, at }");
    game.change("dist/main.js", "width: 1, height })", "width: at(1), height })");
    game.start();
    runs(game.reload(), 1, "a function of the engine under another name made generators run");
    game.change("dist/numbers.js", "{ clamp, lerp } = Scalar", "{ clamp } = Scalar, lerp = ((k) => (a, b) => a + (b - a) * k)(.5)");
    game.reload();
    runs(game.reload(), 3, "a function made while loading was taken for known");
    need(game.slow.empty(), "what takes no time was called slow");
    game.change("dist/numbers.js", "(x) => tools", "(x) => { for (let i = 0; i < 1e8; ++i); return 1; }, was = (x) => tools");
    game.reload();
    need(game.slow.size() == 1 && game.slow[0].find("lerp of dist/numbers.js, which holds a function made while loading") != std::string::npos,
         "slow content was not told: " + (game.slow.empty() ? "nothing" : game.slow[0]));
}

// A helper that makes assets is called with other calls among its arguments: all of them decide, not only the last one.
void nestedCalls() {
    Game game;
    game.change("dist/numbers.js", "export const unrelated = 1;", "import { defineAsset, gen } from \"@haniya/engine\";\nexport const kit = { row(key, o) { defineAsset(key, () => gen.box({ width: o.first + o.more.length })); } };");
    game.change("dist/main.js", "import { height }", "import { height, kit }");
    game.change("dist/main.js", "export const read", "kit.row(\"row\", { first: 1, more: Array.from({ length: 2 }, () => 0), last: Math.max(1, 2) });\nexport const read");
    game.start();
    runs(game.reload(), 1, "an unchanged helper made generators run");
    game.change("dist/main.js", "first: 1", "first: 5");
    runs(game.reload(), 2, "a value beside a call among the arguments changed unseen");
    game.change("dist/main.js", "length: 2", "length: 3");
    runs(game.reload(), 2, "a value in a call among the arguments changed unseen");
}

// What generators leave in variables is there for the next ones and for the game, whether they ran or not.
void memories() {
    Game game;
    game.write("dist/numbers.js", R"(import { SeededRng } from "@haniya/engine";
let grid;
export const times = { made: 0 };
export const cells = () => {
  if (grid) return grid;
  times.made += 1;
  return (grid = Float32Array.from({ length: 1000 }, (_, i) => Math.fround(Math.sin(i))));
};
export const known = new Map(), order = [], seen = new Set();
export const random = new SeededRng(5n);
export const look = () => JSON.stringify([grid ? [...grid].reduce((a, b) => a + b, 0) : "none", times, [...known], order, [...seen], random.state]);
export const shared = { inner: [1] };
export const alias = shared.inner;
)");
    game.write("dist/main.js", R"(import { defineAsset, defineScene, defineSystem, gen } from "@haniya/engine";
import { alias, cells, known, look, order, random, seen, shared } from "./numbers.js";
export const plain = defineAsset("plain", () => gen.box({ width: 1 + cells()[1] }));
export const read = defineAsset("read", () => { known.set("a", { at: [1, -0, 1 / 0] }); order.push(cells().length); seen.add("x"); return gen.box({ width: 2 }); });
export const any = defineAsset("any", () => gen.box({ width: 1 + random.next() + order.length + known.get("a").at.length }));
export const land = defineScene("land", (scene) => { scene.add("a", { mesh: plain }); });
defineSystem({ name: "tell", run() { console.log(look(), random.next()); } });
)");
    const auto told = [&](bool cached) {
        if (cached) return game.start(), game.session->host().log();
        game.session = take(runtime::Session::open(game.path, 1, {}));
        game.step();
        return game.session->host().log();
    };
    const auto without = told(false), first = told(true);
    runs(game.ran(), 4, "not every generator ran at first");
    const auto second = told(true);
    runs(game.ran(), 0, "generators that keep something for the next ones ran again");
    need(first == without && second == without, "the game found other variables: " + second + " instead of " + without);
    // One of them runs again and finds what the one before it left.
    game.change("dist/main.js", "width: 1 + random", "width: 2 + random");
    (void)told(true);
    runs(game.ran(), 1, "a change of one of them");
    // Nothing is made anew that something else refers to.
    game.change("dist/main.js", "gen.box({ width: 1 + cells()[1] })", "(shared.inner.push(2), gen.box({ width: alias.length }))");
    (void)told(true);
    (void)told(true);
    runs(game.ran(), 1, "a list that two variables hold was made twice");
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
        namedFunctions();
        nestedCalls();
        memories();
        mistakes();
    } catch (const std::exception& e) {
        std::fprintf(stderr, "FAIL: %s\n", e.what());
        return 1;
    }
    std::puts("Reuse: only generators whose code, values, files or globals changed ran again");
    return 0;
}
