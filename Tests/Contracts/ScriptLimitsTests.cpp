// M2-G: adjustable budgets, unlimited commands and slots, releasing resources, reading every
// built-in component, and the script side of input, window and sound.
#include "ScriptRig.hpp"
#include <chrono>
#include <cstdio>
#include <functional>

namespace {
double milliseconds(const std::function<void()>& work) {
    const auto from = std::chrono::steady_clock::now();
    work();
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count();
}

void budgetsNameTheirSetting() {
    {
        Rig rig;
        Budget b;
        b.memory = std::size_t(8) << 20;
        rig.system("const keep = []; for (;;) keep.push(new Float64Array(65536));", b);
        const auto e = rig.failStep();
        CHECK(e.code == base::ErrorCode::Exhausted && has(e.message, "limits.scriptMemoryMiB") && has(e.message, "8"));
    }
    {
        Rig rig;
        Budget b;
        b.interrupts = 300;
        rig.system("for (;;) {}", b);
        const auto e = rig.failStep();
        CHECK(e.code == base::ErrorCode::Exhausted && has(e.message, "limits.scriptStepMegaOps"));
    }
    {
        Rig rig;
        Budget b;
        b.loadInterrupts = 300;
        const auto e = rig.load("for (;;) {}", b);
        CHECK(e && e->code == base::ErrorCode::Exhausted && has(e->message, "limits.scriptLoadMegaOps"));
    }
    {
        Rig rig;
        Budget b;
        b.maxStack = 256 * 1024;
        rig.system("const down = (n) => n ? 1 + down(n - 1) : 0; down(1e6);", b);
        CHECK(has(rig.failStep().message, "limits.scriptStackKiB"));
    }
    {   // The old default stack was 1 MiB; this recursion needs several.
        Rig rig;
        rig.system("const down = (n) => n ? 1 + down(n - 1) : 0; assert(down(10000) === 10000, 'depth');");
        rig.step();
    }
    {   // Resource memory.
        Rig rig;
        render::Limits limits;
        limits.bytes = std::size_t(16) << 20;
        rig.resources.setLimits(limits);
        rig.system("ctx.createTexture({ width: 4096, height: 4096, format: 'rgba8', pixels: new Uint8Array(4096 * 4096 * 4) });");
        const auto e = rig.failStep();
        CHECK(has(e.message, "limits.resourceMemoryMiB") && has(e.message, "16"));
    }
}

void largeWork() {
    {   // 100,000 entities with components in one step; the old limit was 65,536 commands.
        Rig rig;
        rig.system(R"(if (ctx.tick > 0n) return;
          const mesh = ctx.createMesh(tri), material = ctx.createMaterial({ unlit: true });
          for (let i = 0; i < 100000; i++) {
            const e = ctx.spawn();
            ctx.setTransform(e, { position: [i, 0, 0] });
            ctx.add(e, MeshInstance, { mesh, material });
          })");
        const double ms = milliseconds([&] { rig.step(); });
        CHECK(rig.world.size() == 100000);
        std::printf("spawn 100000 entities in one step: %.0f ms\n", ms);
    }
    {
        Rig rig;
        rig.system("ctx.createTexture({ width: 4096, height: 4096, format: 'rgba8', pixels: new Uint8Array(4096 * 4096 * 4).fill(7) });");
        rig.step();
        CHECK(rig.resources.stats().textures == 1 && rig.resources.stats().bytes >= 4096u * 4096 * 4);
    }
    {   // A size the device cannot hold names the device's number.
        Rig rig;
        render::Limits limits;
        limits.textureSize = 1024;
        rig.resources.setLimits(limits);
        rig.system("ctx.createTexture({ width: 2048, height: 4, format: 'rgba8', pixels: new Uint8Array(2048 * 16) });");
        CHECK(has(rig.failStep().message, "1024"));
    }
    {   // 40 material slots on one mesh.
        Rig rig;
        rig.system(R"(
          if (ctx.tick > 0n) return assert(ctx.get(first(ctx, MeshInstance), MeshInstance).materials.length === 40, "slots");
          const positions = [], indices = [], submeshes = [], materials = [];
          for (let i = 0; i < 40; i++) {
            positions.push(i,0,0, i+1,0,0, i,1,0);
            indices.push(3*i, 3*i+1, 3*i+2);
            submeshes.push({ first: 3*i, count: 3, slot: i });
            materials.push(ctx.createMaterial({ unlit: true, baseColor: [i/40, 0, 0, 1] }));
          }
          const e = ctx.spawn();
          ctx.add(e, MeshInstance, { mesh: ctx.createMesh({ positions, indices, submeshes }), materials });)");
        rig.step();
        rig.step();
    }
}

// createMaterial and replaceMaterial can start from another material, also several times in one step.
void materialsFromOthers() {
    Rig rig;
    rig.system(R"(
      const g = globalThis;
      if (ctx.tick === 0n) {
        g.dot = ctx.createTexture({ width: 1, height: 1, pixels: new Uint8Array(4) });
        g.base = ctx.createMaterial({ baseColor: [0.2, 0.4, 0.6, 1], metallic: 0.5, specularColor: [0.1, 0.2, 0.3], alpha: "blend",
          baseTexture: { texture: g.dot, scale: [2, 2] }, normalTexture: g.dot, shader: "one", uniforms: { a: 1, b: 2 } });
        g.copy = ctx.createMaterial({ from: g.base, shader: "two", alpha: "opaque", uniforms: { b: 5 }, baseTexture: g.dot, normalTexture: null });
        ctx.replaceMaterial(g.base, { from: g.base, metallic: 0.75 });
        ctx.replaceMaterial(g.base, { from: g.base, roughness: 0.25 });
        ctx.metric("base", Number(g.base & 0xffffffffn)); ctx.metric("copy", Number(g.copy & 0xffffffffn));
        let stale = false;
        try { ctx.createMaterial({ from: 77n }); } catch (e) { stale = /handle/.test(e.message); }
        assert(stale, "an unknown source is refused");
      })");
    rig.step();
    const auto read = [&](const char* name) { return *rig.resources.material({std::uint32_t(rig.host->metrics().at(name)), 1}); };
    const auto base = read("base"), copy = read("copy");
    CHECK(base.metallic == 0.75f && base.roughness == 0.25f && base.shader == "one" && base.normalTexture && base.uv.size() == 1);
    CHECK(copy.metallic == 0.5f && copy.baseColor.b == 0.6f && copy.specularColor.y == 0.2f && copy.shader == "two");
    CHECK(copy.alpha == render::AlphaMode::Opaque && copy.uniforms.size() == 2 && copy.uniforms.at("b") != base.uniforms.at("b"));
    CHECK(copy.baseTexture == base.baseTexture && copy.uv.empty() && !copy.normalTexture);
}

void releasing() {
    Rig rig;
    rig.system(R"(
      const g = globalThis;
      if (ctx.tick === 0n) {
        g.tex = ctx.createTexture({ width: 2, height: 2, format: "rgba8", pixels: new Uint8Array(16) });
        g.mat = ctx.createMaterial({ baseTexture: g.tex });
        g.mesh = ctx.createMesh(tri);
        g.buf = ctx.createBuffer({ usage: ['storage'], data: new Float32Array(8) });
        g.e = ctx.spawn();
        ctx.add(g.e, MeshInstance, { mesh: g.mesh, material: g.mat });
      } else if (ctx.tick === 1n) {
        ctx.releaseMesh(g.mesh); ctx.releaseMaterial(g.mat); ctx.releaseTexture(g.tex); ctx.releaseBuffer(g.buf);
      } else if (ctx.tick === 2n) {
        g.e = first(ctx, MeshInstance);
        const s = ctx.resourceStats();
        assert(s.meshes === 1 && s.materials === 1 && s.textures === 1, "still drawn with: " + JSON.stringify(s));
        assert(s.releasing === 3, "releasing " + s.releasing);
        assert(ctx.get(g.e, MeshInstance).mesh === g.mesh, "the entity keeps it");
        let refused = false;
        try { ctx.add(ctx.spawn(), MeshInstance, { mesh: g.mesh, material: g.mat }); } catch { refused = true; }
        assert(refused, "a released handle takes no new users");
        ctx.destroy(g.e);
      } else {
        const s = ctx.resourceStats();
        assert(s.meshes === 0 && s.materials === 0 && s.textures === 0 && s.buffers === 0 && s.releasing === 0 && s.bytes === 0, JSON.stringify(s));
      })");
    for (int i = 0; i < 4; ++i) rig.step();
    CHECK(rig.resources.stats().bytes == 0);

    {   // Twice is a mistake worth reporting.
        Rig twice;
        twice.system("const t = ctx.createTexture({ width: 1, height: 1, format: 'rgba8', pixels: new Uint8Array(4) }); ctx.releaseTexture(t); ctx.releaseTexture(t);");
        CHECK(twice.failStep().code == base::ErrorCode::StaleHandle);
    }
    {   // The engine frees a mesh that a script released before, and another mesh takes its place.
        render::Resources resources;
        render::MeshData triangle;
        triangle.positions = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
        triangle.normals = {{0, 0, 1}, {0, 0, 1}, {0, 0, 1}};
        triangle.indices = {0, 1, 2};
        const auto create = [&] {
            auto tx = resources.begin();
            const auto mesh = ok(tx.mesh(triangle, "mesh"));
            ok(tx.commit());
            return mesh;
        };
        const auto release = [&](render::MeshHandle mesh) {
            auto tx = resources.begin();
            ok(tx.release(mesh));
            ok(tx.commit());
        };
        const auto first = create();
        release(first);
        ok(resources.release(first));
        CHECK(!resources.releasing() && resources.stats().releasing == 0);
        const auto second = create();
        CHECK(second.slot == first.slot && second.generation != first.generation);
        release(second);
        CHECK(resources.stats().releasing == 1);
        for (int i = 0; i < 3; ++i) CHECK(resources.sweep([&](auto& marker) { marker.use(second); }) == 0 && resources.known(second));
        CHECK(resources.sweep([](auto&) {}) == 1 && !resources.known(second) && resources.stats().bytes == 0);
        // The same while the release is not committed yet.
        const auto third = create();
        {
            auto tx = resources.begin();
            ok(tx.release(third));
            ok(resources.release(third));
            ok(tx.commit());
        }
        CHECK(!resources.releasing() && resources.stats().bytes == 0);
    }
    {   // 1,000 textures of 2048 x 2048 would need 16 GiB at once; released ones make room.
        Rig many;
        render::Limits limits;
        limits.bytes = std::size_t(64) << 20;
        many.resources.setLimits(limits);
        many.system("const p = globalThis.p ??= new Uint8Array(2048 * 2048 * 4); for (let i = 0; i < 2; i++) ctx.releaseTexture(ctx.createTexture({ width: 2048, height: 2048, format: 'rgba8', pixels: p }));");
        for (int i = 0; i < 100; ++i) many.step();
        CHECK(many.resources.stats().bytes == 0 && many.resources.stats().textures == 0);
    }
}

void readingComponents() {
    Rig rig;
    rig.system(R"(
      const g = globalThis;
      if (ctx.tick === 0n) {
        g.mesh = ctx.createMesh(tri);
        g.mats = [ctx.createMaterial({ unlit: true }), ctx.createMaterial({ unlit: true })];
        g.e = ctx.spawn();
        ctx.setTransform(g.e, { position: [1, 2, 3] });
        ctx.add(g.e, MeshInstance, { mesh: g.mesh, materials: g.mats, tint: [1, 0.5, 0.25, 1], params: [1, 2, 3, 4], layers: 5, pickable: false });
        ctx.add(g.e, Canvas, { layer: 2, order: -1, scissor: [0, 0, 0.5, 1] });
        ctx.add(g.e, Light, { kind: "spot", color: [1, 0.5, 0], intensity: 3, range: 9, layers: 6 });
        ctx.add(g.e, Lens, { fovY: 0.75, near: 0.5, far: 50, order: 3 });
        ctx.add(g.e, Stats, { hp: 7, at: [1, 1, 1] });
        return;
      }
      if (ctx.tick === 1n) {
        g.e = first(ctx, MeshInstance);
        const m = ctx.get(g.e, MeshInstance);
        assert(m.mesh === g.mesh && m.materials.length === 2 && m.materials[1] === g.mats[1], "materials");
        assert(m.tint[1] === 0.5 && m.params[3] === 4 && m.layers === 5 && m.pickable === false && m.castShadows === true, "instance fields");
        assert(ctx.get(g.e, Transform).position[2] === 3, "transform");
        const c = ctx.get(g.e, Canvas);
        assert(c.layer === 2 && c.order === -1 && c.scissor[2] === 0.5, "canvas");
        const l = ctx.get(g.e, Light);
        assert(l.kind === "spot" && l.intensity === 3 && l.range === 9 && l.color[1] === 0.5 && l.layers === 6, "light");
        const lens = ctx.get(g.e, Lens);
        assert(lens.fovY === 0.75 && lens.near === 0.5 && lens.far === 50 && lens.order === 3 && lens.orthographic === false && lens.projection === null, "lens");
        ctx.set(g.e, Lens, { projection: Mat4.perspective(1, 2, 0.5, 50) });
        assert(ctx.has(g.e, Light) && ctx.has(g.e, Canvas), "present");
        const s = ctx.get(g.e, Stats);
        assert(s.hp === 7 && s.at[0] === 1 && s.alive === true, "custom");
        ctx.set(g.e, Stats, { hp: 9 });
        ctx.set(g.e, Light, { intensity: 4 });
        ctx.set(g.e, Light, { layers: 2 });
        ctx.query([MeshInstance, Light, Lens, Canvas], (q) => {
          assert(q.count === 1 && q.Light.kind[0] === "spot" && q.Lens.order[0] === 3 && q.Canvas.layer[0] === 2, "columns");
          q.MeshInstance.tint[0] = 0.125;
          q.Lens.far[0] = 60;
        });
        ctx.remove(g.e, Canvas);
        return;
      }
      assert(!ctx.has(g.e, Canvas) && ctx.get(g.e, Canvas) === undefined, "absent");
      const s = ctx.get(g.e, Stats);
      assert(s.hp === 9 && s.at[2] === 1, "set keeps other fields");
      const l = ctx.get(g.e, Light);
      assert(l.intensity === 4 && l.kind === "spot", "light patch");
      assert(ctx.get(g.e, MeshInstance).tint[0] === 0.125 && ctx.get(g.e, MeshInstance).materials.length === 2, "column write");
      assert(ctx.get(g.e, Lens).far === 60, "lens column");
      const p = ctx.get(g.e, Lens).projection;
      assert(p.length === 16 && p[11] === -1 && Math.abs(p[5] - 2 * p[0]) < 1e-6 && l.layers === 2, "projection and layers");
      const refused = (projection) => { try { ctx.set(g.e, Lens, { projection }); } catch (e) { return String(e); } return ""; };
      assert(refused([1, 2]).includes("16 numbers") && refused(new Array(16).fill(0)).includes("inverse"), "a matrix that shows nothing");
      ctx.set(g.e, Lens, { projection: null });
      assert(ctx.get(g.e, Lens).projection === null, "without a matrix again");)",
               {}, "const Stats = defineComponent('g.Stats', { hp: f32(1), at: vec3([0, 0, 0]), alive: bool(true) });\n", ", Stats");
    for (int i = 0; i < 3; ++i) rig.step();
}

void inputWindowAndSound() {
    Rig rig;
    rig.system(R"(
      const g = globalThis;
      if (ctx.tick === 0n) {
        assert(ctx.input.gamepads.length === 0 && ctx.input.touches.length === 0, "nothing yet");
        g.a = ctx.playSound("music", { gain: 2, loop: true, bus: "music", fadeIn: 1, rate: 0.5, priority: 3 });
        g.b = ctx.playSound("hit");
        assert(typeof g.a === "bigint" && g.a !== g.b, "handles");
        return;
      }
      const [pad] = ctx.input.gamepads;
      assert(pad.index === 1 && pad.name === "Pad" && pad.down("south") && pad.pressed("south") && !pad.down("east"), "buttons");
      assert(pad.axis("leftX") === 0.5 && pad.axis("rightTrigger") === 1, "axes");
      const [x, y] = pad.stick("left", 0.2);
      assert(Math.abs(x - 0.375) < 1e-6 && y === 0, "dead zone " + x);
      let unknown = "";
      try { pad.down("A"); } catch (e) { unknown = e.message; }
      assert(unknown.includes("south"), "names: " + unknown);
      const [t] = ctx.input.touches;
      assert(t.id === 9 && t.x === 10 && t.phase === "moved" && ctx.input.mouseLocked, "touch");
      ctx.rumble(1, { low: 0.5, seconds: 0.25 });
      ctx.setWindow({ mouseLocked: true, cursor: "hidden", maxFps: 144 });
      ctx.stopSound(g.b); ctx.pauseSound(g.a); ctx.resumeSound(g.a);
      ctx.setSound(g.a, { gain: 0.5, rate: 2, fade: 3 });
      ctx.setBus("music", { gain: 0.25, fade: 2 });)");
    rig.step();
    auto in = rig.host->input();
    in.gamepads.resize(2);
    in.gamepads[1].connected = true;
    in.gamepads[1].name = "Pad";
    in.gamepads[1].down = in.gamepads[1].pressed = 1;
    in.gamepads[1].axes = {.5f, 0, 0, 0, 0, 1};
    in.touches.push_back({9, 10, 20, 1, 2, 1, script::TouchState::Phase::Moved});
    in.mouseLocked = true;
    rig.host->setInput(in);
    rig.step();
    CHECK(rig.sounds.size() == 2 && rig.sounds[0].gain == 2 && rig.sounds[0].loop && rig.sounds[0].bus == "music" && rig.sounds[0].priority == 3);
    CHECK(rig.controls.size() == 5 && rig.controls[0].kind == script::SoundControl::Kind::Stop && rig.controls[0].id == rig.sounds[1].id);
    CHECK(rig.controls[3].gain == .5f && rig.controls[3].fade == 3 && !rig.controls[3].pan && rig.controls[4].bus == "music");
    CHECK(rig.windows.size() == 1 && rig.windows[0].mouseLocked == true && rig.windows[0].maxFps == 144.0f && !rig.windows[0].vsync);
    CHECK(rig.rumbles.size() == 1 && rig.rumbles[0].gamepad == 1 && rig.rumbles[0].low == .5f);

    const std::pair<const char*, const char*> wrong[] = {
        {"ctx.playSound('a', { gain: -1 });", "gain"}, {"ctx.playSound('a', { rate: 0 });", "rate"},
        {"ctx.stopSound(77n);", "stopSound"}, {"ctx.setWindow({ cursor: 'arrow' });", "pointer"},
        {"ctx.setWindow({ width: 100 });", "height"}, {"ctx.rumble(0, { low: 2, seconds: 1 });", "low"}};
    for (const auto& [code, part] : wrong) {
        Rig bad;
        bad.system(code);
        const auto e = bad.failStep();
        CHECK(has(e.path + " " + e.message, part));
    }
}
}  // namespace

int main() {
    try {
        budgetsNameTheirSetting();
        largeWork();
        materialsFromOthers();
    releasing();
        readingComponents();
        inputWindowAndSound();
        std::puts("script limits tests passed");
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "FAILED: %s\n", e.what());
        return 1;
    }
}
