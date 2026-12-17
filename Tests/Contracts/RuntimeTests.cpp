#include <haniya/runtime/Session.hpp>
#include <haniya/render/Components.hpp>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace {
using namespace haniya;
namespace fs = std::filesystem;

void check(bool cond, const char* msg) {
    if (!cond) throw std::runtime_error(std::string("RuntimeTests failed: ") + msg);
}
template<class T> T ok(base::Result<T> r) {
    if (auto* e = std::get_if<base::Error>(&r))
        throw std::runtime_error(std::string(base::codeName(e->code)) + " " + e->path + ": " + e->message);
    return std::get<T>(std::move(r));
}

void writeFile(const fs::path& p, std::string_view text) {
    fs::create_directories(p.parent_path());
    std::ofstream out(p, std::ios::binary);
    out << text;
}

void testManifestValidation(const fs::path& tmp) {
    const auto dir = tmp / "manifest";
    writeFile(dir / "dist/main.js", "import { defineSystem } from '@haniya/engine'; defineSystem({ name: 't.noop', run() {} });");

    // Bad format (isV2Project must inspect format == 2, not just extension)
    writeFile(dir / "bad_format.haniya", R"({"format":1,"id":"11111111111111111111111111111111","name":"X","entry":"dist/main.js"})");
    check(!runtime::isV2Project(dir / "bad_format.haniya"), "isV2Project rejects format != 2");
    check(std::holds_alternative<base::Error>(runtime::loadProject(dir / "bad_format.haniya")), "rejects format != 2");

    // Bad version / window field types
    writeFile(dir / "bad_ver.haniya", R"({"format":2,"id":"11111111111111111111111111111111","name":"X","version":123,"entry":"dist/main.js"})");
    check(std::holds_alternative<base::Error>(runtime::loadProject(dir / "bad_ver.haniya")), "rejects non-string version");
    writeFile(dir / "bad_win.haniya", R"({"format":2,"id":"11111111111111111111111111111111","name":"X","window":{"width":"wide"},"entry":"dist/main.js"})");
    check(std::holds_alternative<base::Error>(runtime::loadProject(dir / "bad_win.haniya")), "rejects non-int window.width");
    writeFile(dir / "bad_ext.haniya", R"({"format":2,"id":"11111111111111111111111111111111","name":"X","extensions":["../evil.dll"],"entry":"dist/main.js"})");
    check(std::holds_alternative<base::Error>(runtime::loadProject(dir / "bad_ext.haniya")), "rejects escaping extension path");

    // Bad ID
    writeFile(dir / "bad_id.haniya", R"({"format":2,"id":"not-hex","name":"X","entry":"dist/main.js"})");
    check(std::holds_alternative<base::Error>(runtime::loadProject(dir / "bad_id.haniya")), "rejects invalid ProjectId");

    // Escaping path
    writeFile(dir / "bad_path.haniya", R"({"format":2,"id":"11111111111111111111111111111111","name":"X","entry":"../outside.js"})");
    check(std::holds_alternative<base::Error>(runtime::loadProject(dir / "bad_path.haniya")), "rejects escaping entry");

    // Missing entry
    writeFile(dir / "missing.haniya", R"({"format":2,"id":"11111111111111111111111111111111","name":"X","entry":"dist/nope.js"})");
    check(std::holds_alternative<base::Error>(runtime::loadProject(dir / "missing.haniya")), "rejects missing entry");

    // Valid manifest (with extensions array)
    writeFile(dir / "project.haniya", R"({"format":2,"id":"11111111111111111111111111111111","name":"Ok","entry":"dist/main.js","tickHz":60,"extensions":["Extensions/demo"]})");
    check(runtime::isV2Project(dir), "isV2Project accepts format == 2");
    auto m = ok(runtime::loadProject(dir));
    check(m.format == 2 && m.name == "Ok" && m.entry == "dist/main.js" && m.tickHz == 60 &&
          m.extensions.size() == 1 && m.extensions[0] == "Extensions/demo", "valid manifest loaded");
}

void testInputFocusLossNoStickyKeys() {
    script::InputState in;
    in.keysDown[7] = 1;
    in.keysPressed[7] = 1;
    in.mouseDown[1] = 1;
    in.mouseDx = 12.0f;
    in.wheelY = 3.0f;
    in.text = "abc";
    in.clearOnFocusLost();
    check(!in.focused && in.keysDown[7] == 0 && in.keysPressed[7] == 0 && in.mouseDown[1] == 0 &&
          in.mouseDx == 0.0f && in.wheelY == 0.0f && in.text.empty(), "focus loss clears all held and transient input");
}

void testSessionAndReplayHeadless(const fs::path& tmp) {
    const auto dir = tmp / "headless";
    writeFile(dir / "project.haniya", R"({"format":2,"id":"22222222222222222222222222222222","name":"Headless","entry":"dist/main.js"})");
    writeFile(dir / "dist/main.js", R"(
import { defineComponent, defineSystem, f32 } from "@haniya/engine";
const Pos = defineComponent("h.Pos", { x: f32(0) });
let init = false;
defineSystem({
  name: "h.step", reads: [Pos], writes: [Pos],
  run(ctx) {
    if (!init) { init = true; ctx.add(ctx.spawn({ member: ["p"] }), Pos, { x: 1 }); }
    ctx.query([Pos], (q) => {
      for (let i = 0; i < q.count; i++) {
        q.Pos.x[i] += ctx.action("go") > 0 ? 5 : 1;
        ctx.metric("x", q.Pos.x[i]);
      }
    });
    if (ctx.action("go") > 0) ctx.playSound("beep", { gain: 0.8 });
  },
});
)");
    auto session = ok(runtime::Session::open(dir, 99));
    check(!session->recordStart(1), "recordStart");
    ok(session->step());
    check(!session->simulation().actions().queue(session->simulation().tick(), "go", 1.0f), "queue action");
    ok(session->step());
    const auto cues = session->drainAudio();
    check(cues.size() == 1 && cues[0].cue == "beep", "audio cue drained");
    ok(session->step());
    auto rec = ok(session->recordFinish());
    const std::string encoded = world::encode(rec);
    auto decoded = ok(world::decode(encoded));
    auto rep = ok(session->verifyReplay(decoded));
    check(rep.matches() && !rep.rebound() && rep.compared == 3, "headless replay matches");

    // Keyboard & mouse InputState changes across ticks must replay identically.
    const auto kdir = tmp / "input_replay";
    writeFile(kdir / "project.haniya", R"({"format":2,"id":"33333333333333333333333333333333","name":"KeyReplay","entry":"dist/main.js"})");
    writeFile(kdir / "dist/main.js", R"(
import { defineComponent, defineSystem, f32 } from "@haniya/engine";
const K = defineComponent("k.State", { x: f32(0), clicks: f32(0) });
let init = false;
defineSystem({
  name: "k.step", reads: [K], writes: [K],
  run(ctx) {
    if (!init) { init = true; ctx.add(ctx.spawn(), K, { x: 0, clicks: 0 }); }
    ctx.query([K], (q) => {
      for (let i = 0; i < q.count; i++) {
        if (ctx.input.keyDown(7)) q.State.x[i] += 10;
        if (ctx.input.mousePressed(1)) q.State.clicks[i] += 1;
      }
    });
  },
});
)");
    auto ks = ok(runtime::Session::open(kdir, 17));
    check(!ks->recordStart(1), "ks recordStart");
    ok(ks->step());
    script::InputState kin;
    kin.keysDown[7] = 1; kin.keysPressed[7] = 1; kin.mouseDown[1] = 1; kin.mousePressed[1] = 1; kin.mouseX = 42.5f;
    ks->setInput(kin);
    ok(ks->step());
    kin.beginStep();
    ks->setInput(kin);
    ok(ks->step());
    auto krec = ok(ks->recordFinish());
    auto kdec = ok(world::decode(world::encode(krec)));
    auto krep = ok(ks->verifyReplay(kdec));
    check(krep.matches() && !krep.rebound() && krep.compared == 3, "keyboard/mouse input replay matches");

    // Verify replay isolates callbacks and runs replayCb.updateLabels via afterStep without touching live callbacks.
    int liveUpdates = 0, replayUpdates = 0;
    runtime::HostCallbacks liveCb;
    liveCb.updateLabels = [&](world::World&) -> world::Status {
        ++liveUpdates;
        return {};
    };
    auto s2 = ok(runtime::Session::open(dir, 99, std::move(liveCb)));
    check(!s2->recordStart(1), "s2 recordStart");
    ok(s2->step());
    ok(s2->step());
    check(liveUpdates == 2, "live updateLabels called per step");
    auto rec2 = ok(s2->recordFinish());
    runtime::HostCallbacks replayCb;
    replayCb.updateLabels = [&](world::World&) -> world::Status {
        ++replayUpdates;
        return {};
    };
    auto rep2 = ok(s2->verifyReplay(rec2, std::move(replayCb)));
    check(rep2.matches() && !rep2.rebound() && rep2.compared == 2, "isolated callback replay matches");
    check(liveUpdates == 2 && replayUpdates == 2, "replay invokes replayCb only, never liveCb");
    ok(s2->step());
    check(liveUpdates == 3, "live session steps cleanly after replay");
}

void testCanvasScissorCpuPickAndIncremental() {
    render::Resources res;
    world::World w;
    check(!render::install(w), "install render");

    render::MeshData quad;
    quad.positions = {{-10, -5, 0}, {10, -5, 0}, {10, 5, 0}, {-10, 5, 0}};
    quad.normals = {{0, 0, 1}, {0, 0, 1}, {0, 0, 1}, {0, 0, 1}};
    quad.indices = {0, 1, 2, 0, 2, 3};
    render::MaterialData mat;
    mat.unlit = true;
    auto tx = res.begin();
    auto mh = ok(tx.mesh(quad, "q"));
    auto math = ok(tx.material(mat, "m"));
    check(!tx.commit(), "commit");

    auto cam = ok(w.create());
    check(!w.setTransform(cam, {{0, 0, 10}, {}, {1, 1, 1}}), "cam tr");
    render::Lens lens;
    lens.orthographic = true;
    lens.height = 20;
    check(!w.add(cam, lens), "add lens");

    auto item = ok(w.create());
    check(!w.setTransform(item, {{0, 0, 0}, {}, {1, 1, 1}}), "item tr");
    render::Canvas c{0, 1, true, {0.0f, 0.0f, 0.5f, 1.0f}};
    check(!w.add(item, c), "add canvas");
    render::MeshInstance mi;
    mi.mesh = mh;
    mi.materials[0] = math;
    check(!w.add(item, mi), "add mesh instance");

    render::FrameExtractor extractor;
    auto f1 = ok(extractor.extract(w, res, 1));
    // Left half (x = -0.25 -> u = 0.375) hits; right half (x = +0.25 -> u = 0.625) is clipped!
    check(std::holds_alternative<render::Hit>(f1->pick(0, -0.25f, 0.0f, 1.0f)), "inside scissor hits");
    check(std::holds_alternative<base::Error>(f1->pick(0, 0.25f, 0.0f, 1.0f)), "outside scissor clipped");

    // Incremental update when scissor widens to full viewport.
    w.find<render::Canvas>(item)->scissor = {0.0f, 0.0f, 1.0f, 1.0f};
    auto f2 = ok(extractor.extract(w, res, 2));
    check(std::holds_alternative<render::Hit>(f2->pick(0, 0.25f, 0.0f, 1.0f)), "widened scissor hits");
}
}  // namespace

int main(int argc, char** argv) {
    try {
        if (argc >= 3 && std::string_view(argv[1]) == "--dump-dts") {
            auto dts = runtime::Session::dumpDts(argv[2]);
            if (auto* e = std::get_if<base::Error>(&dts)) {
                std::cerr << base::codeName(e->code) << " " << e->path << ": " << e->message << "\n";
                return 1;
            }
            const auto& text = std::get<std::string>(dts);
            if (argc >= 4) {
                std::ofstream out(argv[3], std::ios::binary);
                if (!out) { std::cerr << "cannot write " << argv[3] << "\n"; return 1; }
                out << text;
            } else {
                std::cout << text;
            }
            return 0;
        }
        const auto tmp = fs::temp_directory_path() / "haniya-runtime-tests";
        fs::remove_all(tmp);
        testManifestValidation(tmp);
        testInputFocusLossNoStickyKeys();
        testSessionAndReplayHeadless(tmp);
        testCanvasScissorCpuPickAndIncremental();
        fs::remove_all(tmp);
        std::cout << "RuntimeTests: all passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << "\n";
        return 1;
    }
}
