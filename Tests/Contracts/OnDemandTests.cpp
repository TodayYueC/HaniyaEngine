// Assets with onDemand: loaded beside the running game, let go again, and the same from a project as from its release.
#include "GameUnderTest.hpp"
#include <haniya/script/Thread.hpp>
#include <haniya/cook/Project.hpp>
#include <atomic>
#include <iostream>
#include <random>
#include <thread>

using namespace haniya;
using namespace haniya::test;

namespace {
constexpr const char* triangle = R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],"nodes":[{"mesh":0,"name":"tri"}],"meshes":[{"primitives":[{"attributes":{"POSITION":0},"indices":1}]}],
"accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[0,0,0],"max":[1,1,0]},{"bufferView":1,"componentType":5123,"count":3,"type":"SCALAR"}],
"bufferViews":[{"buffer":0,"byteLength":36},{"buffer":0,"byteOffset":36,"byteLength":6}],"buffers":[{"byteLength":42,"uri":"data:application/octet-stream;base64,AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAAAAABAAIA"}]})";

const char* code = R"js(import { asset, defineAsset, defineMaterial, defineSystem, gen, geometry, MeshInstance, Transform } from "@haniya/engine";
import { hills } from "./hills.js";
const tri = asset.model("Art/tri.gltf");
const boss = defineAsset("boss", tri, { onDemand: true });
const dots = defineAsset("dots", gen.checker({ width: 64, height: 64 }), { onDemand: true });
const shared = defineMaterial("dotted", { baseTexture: dots, roughness: 0.5 }, { onDemand: true });
const other = defineMaterial("dottedToo", { baseTexture: dots, roughness: 0.25 }, { onDemand: true });
defineAsset("here", gen.box({ width: 1, height: 1, depth: 1 }));
defineAsset("broken", () => { throw new RangeError("no such hill"); }, { onDemand: true, lifetime: "load" });
let calls = 0;
const seeded = defineAsset("seeded", (g) => { ++calls; return gen.box({ width: 1 + Number(g.sessionSeed), height: 1, depth: 1 }); }, { onDemand: true, lifetime: "load" });
const text = defineAsset("fromFile", (g) => gen.box({ width: Number(g.readText("Art/width.txt")), height: 2, depth: 2 }), { onDemand: true, lifetime: "load", files: ["Art/width.txt"] });
const flat = () => gen.image({ width: 1, height: 1, pixels: new Uint8Array([128, 128, 255, 255]) });
const grown = defineMaterial("grown", () => ({ baseTexture: dots, normalTexture: flat(), roughness: 0.75 }), { onDemand: true, lifetime: "load" });
const grownToo = defineMaterial("grownToo", () => ({ normalTexture: flat() }), { onDemand: true, lifetime: "load" });

const say = (...words) => console.log(...words);
const tries = (what) => { try { what(); say("ACCEPTED"); } catch (e) { say(`refused ${e.__haniyaPath}: ${e.message}`); } };
const wide = (ctx, key) => { const b = ctx.model(key).bounds; return (b.max[0] - b.min[0]).toFixed(2); };
let first, second, all, broken, cancelled, entity;
defineSystem({ name: "s", run(ctx) {
  const a = ctx.assets;
  if (ctx.tick === 0n) {
    say(a.loaded(boss), a.loaded("Art/tri.gltf"), a.loaded("here"), a.loaded(shared), a.load("here").state);
    tries(() => ctx.mesh("boss"));
    tries(() => ctx.spawnModel(tri));
    tries(() => a.load("nothing"));
    tries(() => a.unload("here"));
    first = a.load(boss);
    say(first.state, first.progress);
    all = a.load([shared, other, seeded, text, hills, grown, grownToo]);
    broken = a.load("broken");
    cancelled = a.load("Art/tri.gltf");
    cancelled.cancel();
    say(cancelled.state, cancelled.error.code);
  }
  if (first.state === "done" && !entity) {
    say("boss", wide(ctx, boss), ctx.assets.loaded("Art/tri.gltf"));
    entity = ctx.spawnModel(boss).root;
    a.unload(boss);
    say(a.loaded(boss));  // At the end of the step.
  }
  if (all.state === "done") {
    const color = (m) => ctx.model("here") && ctx.material(m) !== 0n;
    say("all", all.progress, color(shared), color(other), color(grown), wide(ctx, seeded), wide(ctx, text), wide(ctx, hills), calls);
    all = { state: "seen" };
  }
  if (broken.state === "failed") { say("broken", broken.error.code, broken.error.message); broken = {}; }
  for (const each of [first, all, second]) if (each?.state === "failed" && each !== cancelled) say("lost", each.error.message);
  if (ctx.tick === 5n) {
    say(a.loaded(boss), ctx.resourceStats().textures);
    a.unload(shared);
    a.unload([grown, seeded, grownToo]);
  }
  if (ctx.tick === 6n) { say(a.loaded(shared), a.loaded(other), a.loaded(dots), ctx.resourceStats().textures); a.unload(other); }
  if (ctx.tick === 7n) { say(a.loaded(dots), ctx.resourceStats().textures); second = a.load([grown, seeded, boss, grownToo]); }
  if (second?.state === "done") { say("again", wide(ctx, seeded), wide(ctx, boss), ctx.resourceStats().textures); second = {}; }
} });
)js";
const char* hills = R"js(import { defineAsset, gen } from "@haniya/engine";
export const hills = defineAsset("hills", () => gen.box({ width: 9, height: 1, depth: 1 }), { onDemand: true, lifetime: "load" });
)js";

void write(const fs::path& root) {
    put(root / "Art/tri.gltf", triangle);
    put(root / "Art/width.txt", "3.5");
    put(root / "dist/hills.js", hills);
}

void testLoading(const fs::path& tmp) {
    write(tmp / "game");
    Game game(tmp / "game", code, tmp / "user", true, R"(,"limits":{"taskThreads":1})");  // So that generators run after others in the same heap.
    const auto before = game.session->resources().stats();
    check(!game.session->recordStart(), "records");
    const auto log = game.log(12);
    check(log.find("ACCEPTED") == log.npos, log);
    expect(log, "false false true false done\n");
    expect(log, "refused boss: is not loaded; it is declared with onDemand");
    expect(log, "refused Art/tri.gltf: is not loaded");
    expect(log, "refused nothing: content asset not found");
    expect(log, "refused here: is loaded with the game");
    expect(log, "waiting 0\n");
    expect(log, "failed cancelled\n");
    expect(log, "boss 1.00 false\ntrue\n");
    expect(log, "all 1 true true true 8.00 3.50 9.00 0\n");
    expect(log, "broken failed ");
    expect(log, "main.js:");
    expect(log, "no such hill");
    expect(log, "false 3\n");
    expect(log, "false true true 1\n");
    expect(log, "false 0\n");
    expect(log, "again 8.00 1.00 3\n");
    check(before.meshes == 1 && before.textures == 0, "nothing on demand is there from the start");
    const auto report = ok(game.session->verifyReplay(ok(world::decode(world::encode(ok(game.session->recordFinish()))))));
    check(report.matches() && !report.rebound(), "a replay loads the same");

    cook::BuildOptions options;
    options.cache = tmp / "cache";
    options.out = tmp / "release";
    options.scripts = cook::BuildOptions::Scripts::Interpreted;
    auto built = cook::build(tmp / "game", {}, options);
    const auto* wrong = std::get_if<base::Error>(&built);
    if (auto* done = std::get_if<cook::Report>(&built); done && done->error) wrong = &*done->error;
    check(wrong && (wrong->path + wrong->message).find("no such hill") != std::string::npos, "the build finds a broken generator");
    std::string whole = code;
    const std::string breaks = "throw new RangeError(\"no such hill\");";
    whole.replace(whole.find(breaks), breaks.size(), "return gen.box({ width: 1, height: 1, depth: 1 });");
    put(tmp / "game/dist/main.js", whole);
    built = cook::build(tmp / "game", {}, options);
    ok(built);
    if (const auto& e = std::get<cook::Report>(built).error) throw std::runtime_error(e->path + ": " + e->message);
    check(!fs::exists(tmp / "release/Art/tri.gltf") && fs::exists(tmp / "release/Art/width.txt"), "what loads on demand is packed");
    runtime::HostCallbacks callbacks;
    callbacks.waitForRequests = true;
    auto release = ok(runtime::Session::open(tmp / "release", 7, std::move(callbacks)));
    for (int i = 0; i < 12; ++i) ok(release->step());
    auto same = log;
    const auto from = same.find("broken failed");
    same.erase(from, same.find('\n', from) + 1 - from);
    check(release->host().log() == same, "the release says\n" + release->host().log() + "and the project\n" + log);
}

// Steps go on, a reload keeps what was asked for, and the game can end in the middle.
void testBeside(const fs::path& tmp) {
    const std::string text = R"js(import { defineAsset, defineSystem, gen } from "@haniya/engine";
const slow = defineAsset("slow", () => { let x = 1; for (let i = 0; i < 2e7; ++i) x = (x * 1664525 + 1013904223) >>> 0; return gen.box({ width: 1 + (x % 2) * 0, height: 1, depth: 1 }); }, { onDemand: true, lifetime: "load" });
let loading;
defineSystem({ name: "s", run(ctx) {
  if (!loading) loading = ctx.assets.load(slow);
  if (loading.state === "done") { console.log("done at", ctx.tick > 3n, ctx.assets.loaded(slow)); }
} });)js";
    {
        Game game(tmp / "beside", text, tmp / "user", false);
        for (int i = 0; i < 5; ++i) ok(game.session->step());
        check(game.session->host().log().empty(), "steps do not wait");
        for (int i = 0; i < 2000 && game.session->host().log().empty(); ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            ok(game.session->step());
        }
        expect(game.session->host().log(), "done at true true");
        check(!game.session->reload(), "reloads");
        check(game.session->host().content("slow") != nullptr, "a reload keeps what was asked for");
    }
    Game game(tmp / "ends", text, tmp / "user", false);
    ok(game.session->step());
}

// Many requests at once for things made of the same part.
void testMany(const fs::path& tmp) {
    Game game(tmp / "many", R"js(import { defineAsset, defineMaterial, defineSystem, gen } from "@haniya/engine";
const common = defineAsset("common", gen.checker({ width: 512, height: 512 }), { onDemand: true });
const names = Array.from({ length: 200 }, (_, i) => defineMaterial("m" + i, { baseTexture: common, roughness: i / 200 }, { onDemand: true }));
let rounds = 0, loading;
defineSystem({ name: "s", run(ctx) {
  if (!loading) { loading = names.map((n) => ctx.assets.load(n)); return; }
  if (loading.some((l) => l.state === "waiting")) return;
  if (loading.some((l) => l.state === "failed")) throw new Error(loading.find((l) => l.state === "failed").error.message);
  const { textures, materials } = ctx.resourceStats();
  if (textures !== 1 || materials !== 200) throw new Error(`${textures} textures, ${materials} materials`);
  ctx.assets.unload(names);
  loading = undefined;
  if (++rounds === 5) console.log("five rounds");
} });)js", tmp / "user", false);
    for (int i = 0; i < 5000 && game.session->host().log().empty(); ++i) {
        ok(game.session->step());
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    expect(game.session->host().log(), "five rounds");
    ok(game.session->step());
}

// The graphics card gets an asset before the game hears of it, but nobody waits for a picture that cannot come.
void testCard(const fs::path& tmp) {
    const std::string text = R"js(import { defineAsset, defineMaterial, defineSystem, gen } from "@haniya/engine";
const dots = defineAsset("dots", gen.checker({ width: 64, height: 64 }), { onDemand: true });
const box = defineAsset("box", gen.box({ width: 1, height: 1, depth: 1 }), { onDemand: true });
const dotted = defineMaterial("dotted", { baseTexture: dots, shader: "sparks" }, { onDemand: true });
let loading;
defineSystem({ name: "s", run(ctx) {
  if (!loading) loading = [ctx.assets.load(box), ctx.assets.load(dotted)];
  else if (loading.every((l) => l.state === "done")) { console.log("both there"); loading = [loading[0], { state: "over" }]; }
} });)js";
    struct Card { std::atomic<int> meshes{}, textures{}, materials{}, inside{}; std::atomic<bool> has{}; };
    const auto run = [&](const char* name, bool waits, Card& card) {
        return Game(tmp / name, text, tmp / "user", waits, "", [&](runtime::HostCallbacks& callbacks) {
            callbacks.prepareGpu = [&](const script::Arriving& what, const std::function<bool()>& stopped) {
                ++card.inside;
                card.meshes += int(what.meshes.size()), card.textures += int(what.textures.size());
                for (const auto& material : what.materials) card.materials += material.shader == "sparks";
                while (!card.has && !stopped()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
                --card.inside;
            };
        });
    };
    {
        Card card;
        auto game = run("card", false, card);
        for (int i = 0; i < 2000 && !(card.meshes == 1 && card.textures == 1); ++i) ok(game.session->step()), std::this_thread::sleep_for(std::chrono::milliseconds(1));
        check(card.meshes == 1 && card.textures == 1, "it is asked to take them");
        for (int i = 0; i < 20; ++i) ok(game.session->step());
        check(game.session->host().log().empty() && card.inside > 0, "the game hears nothing before it has them");
        card.has = true;
        for (int i = 0; i < 2000 && game.session->host().log().empty(); ++i) ok(game.session->step()), std::this_thread::sleep_for(std::chrono::milliseconds(1));
        expect(game.session->host().log(), "both there");
        check(card.materials == 1, "materials say what they are drawn with");
    }
    Card never;
    expect(run("waits", true, never).log(6), "both there");  // Steps wait for what was asked for.
    {
        auto game = run("closed", false, never);
        for (int i = 0; i < 2000 && !never.inside; ++i) ok(game.session->step()), std::this_thread::sleep_for(std::chrono::milliseconds(1));
        check(never.inside > 0, "something is under way when the game ends");
    }
    check(never.inside == 0, "it ends with the game");
}

// A game that another thread opens says how far it is, can be given up, and then belongs to the thread that moves it here.
void testOpening(const fs::path& tmp) {
    const std::string text = R"js(import { defineAsset, defineSystem, gen } from "@haniya/engine";
const boxes = Array.from({ length: 30 }, (_, i) => defineAsset("b" + i, gen.box({ width: 1 + i, height: 1, depth: 1 })));
const deep = (n) => n ? deep(n - 1) + 1 : 0;
defineSystem({ name: "s", run(ctx) { console.log("depth", deep(2000), ctx.mesh(boxes[29]) !== 0n); } });)js";
    const auto opening = std::make_shared<script::Opening>();
    std::unique_ptr<Game> game;
    const auto stack = script::Budget{}.threadStack();
    { const script::Thread opener(stack, [&] { game = std::make_unique<Game>(tmp / "opened", text, tmp / "user", true, "", [&](auto& c) { c.opening = opening; }); }); }
    check(game != nullptr && opening->all >= 30 && opening->there == opening->all, std::to_string(opening->there) + " of " + std::to_string(opening->all));
    check(!game->session->host().moveHere(), "it moves");
    expect(game->log(2), "depth 2000 true");
    check(!game->session->reload(), "it reloads here");
    expect(game->log(2), "depth 2000 true");

    for (const bool scripts : {true, false}) {
        const auto given = std::make_shared<script::Opening>();
        std::string error;
        const auto endless = scripts ? "for (;;);" : text;
        if (!scripts) given->stop = true;
        {
            const script::Thread opener(stack, [&] {
                try {
                    Game never(tmp / "given", endless, tmp / "user", true, R"(,"limits":{"scriptLoadMegaOps":1000000})", [&](auto& c) { c.opening = given; });
                } catch (const std::exception& e) {
                    error = e.what();
                }
            });
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
            given->stop = true;
        }
        check(!error.empty(), "opening ends when it is given up");
    }
}

void testDamage(const fs::path& tmp) {
    auto bytes = get(tmp / "release/built/content.bin");
    const auto opened = [&](const std::string& content) {
        put(tmp / "damaged/built/content.bin", content);
        runtime::HostCallbacks callbacks;
        callbacks.waitForRequests = true;
        return runtime::Session::open(tmp / "damaged", 7, std::move(callbacks));
    };
    fs::copy(tmp / "release", tmp / "damaged", fs::copy_options::recursive);
    ok(opened(bytes));
    std::size_t found = 0, places = 0;
    for (std::size_t at = 0; at < bytes.size(); at += std::max<std::size_t>(1, bytes.size() / 200), ++places) {
        auto changed = bytes;
        changed[at] = char(changed[at] ^ 0x10);
        auto session = opened(changed);
        if (auto* error = std::get_if<base::Error>(&session)) {
            check(error->path.starts_with("built/content.bin"), error->path + ": " + error->message);
            ++found;
            continue;
        }
        // Damage in what is loaded later shows when it is. Nobody reads the bytes between chunks.
        for (int i = 0; i < 12; ++i) ok(std::get<0>(session)->step());
        if (std::get<0>(session)->host().log().find("differs from what the build wrote") != std::string::npos) ++found;
    }
    check(found > places * 9 / 10, std::to_string(found) + " of " + std::to_string(places) + " changes are seen");
    for (const auto& cut : {bytes.substr(0, bytes.size() / 2), bytes.substr(0, 10), std::string{}, bytes + "x"}) {
        auto session = opened(cut);
        const auto* error = std::get_if<base::Error>(&session);
        check(error && error->code == base::ErrorCode::Corrupt, "a file of another length is refused");
    }
}
}  // namespace

int main() {
    const auto tmp = fs::temp_directory_path() / ("haniya-ondemand-" + std::to_string(std::random_device{}()));
    int result = 0;
    try {
        testLoading(tmp);
        testBeside(tmp);
        testMany(tmp);
        testCard(tmp);
        testOpening(tmp);
        testDamage(tmp);
        std::cout << "OnDemandTests passed\n";
    } catch (const std::exception& e) {
        std::cerr << "OnDemandTests failed: " << e.what() << "\n";
        result = 1;
    }
    std::error_code ec;
    fs::remove_all(tmp, ec);
    return result;
}
