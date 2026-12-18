// M2-A Script TypedArray bindings, branded BufferHandle, partial updates & in-place reload tests.
#include <haniya/script/Host.hpp>
#include <haniya/render/Components.hpp>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
using namespace haniya;
using namespace haniya::script;

void check(bool cond, const char* msg) {
    if (!cond) throw std::runtime_error(std::string("ScriptM2Tests failed: ") + msg);
}

template<class T> T ok(Result<T> r) {
    if (auto* e = std::get_if<Error>(&r))
        throw std::runtime_error(std::string(base::codeName(e->code)) + " " + e->path + ": " + e->message);
    return std::get<T>(std::move(r));
}

void testTypedArrayResourcesAndUpdates() {
    world::World w;
    check(!render::install(w), "render::install");
    world::Simulation sim(w);
    render::Resources res;
    Services svc;
    svc.resources = &res;
    const std::string code = R"(
import { defineSystem, MeshInstance, Transform } from "@haniya/engine";

let mLayout = 0n;
let mShort = 0n;
let buf = 0n;
let tex = 0n;

defineSystem({
  name: "m2a.setup",
  phase: "PreGame",
  writes: [Transform, MeshInstance],
  run(ctx) {
    if (ctx.tick === 0n) {
      // Explicit VertexLayout with Float32 + Uint8 + Uint16 streams.
      const s0 = new Float32Array([-1, -1, 0,  1, -1, 0,  0, 1, 0]);
      const s1 = new Uint8Array([255, 0, 0, 255,  0, 255, 0, 255,  0, 0, 255, 255]);
      const s2 = new Uint16Array([1, 2, 3]);
      mLayout = ctx.createMesh({
        name: "customLayout",
        layout: {
          streams: [{ stride: 12 }, { stride: 4 }, { stride: 2 }],
          attributes: [
            { name: "position", format: "f32", components: 3, offset: 0, stream: 0 },
            { name: "color", format: "u8norm", components: 4, offset: 0, stream: 1 },
            { name: "aTag", format: "u16", components: 1, offset: 0, stream: 2 },
          ],
        },
        streams: [s0, s1, s2],
        vertexCount: 3,
        indices: new Uint16Array([0, 1, 2]),
      });

      // Shorthand attributes mesh.
      mShort = ctx.createMesh({
        name: "shorthand",
        positions: new Float32Array([0, 0, 0,  1, 0, 0,  0, 1, 0]),
        indices: new Uint32Array([0, 1, 2]),
        attributes: {
          aPhase: { data: new Float32Array([0.1, 0.2, 0.3]), components: 1 },
          aMask: { data: new Uint32Array([1, 2, 3]), components: 1 },
        },
      });

      // Multi-format/dimension textures.
      tex = ctx.createTexture({
        name: "hdr",
        width: 2, height: 2,
        format: "r32f",
        pixels: new Float32Array([1.0, 2.0, 3.0, 4.0]),
      });
      ctx.createTexture({
        name: "cube",
        width: 2, height: 2,
        format: "rgba8",
        dimension: "cube",
        pixels: new Uint8Array(2 * 2 * 6 * 4),
      });
      ctx.createTexture({
        name: "arr",
        width: 2, height: 2,
        format: "rgba16f",
        dimension: "2dArray",
        layers: 2,
        pixels: new Uint16Array(2 * 2 * 2 * 4),
      });
      ctx.createTexture({
        name: "rt",
        width: 4, height: 4,
        format: "rgba16f",
        usage: ["renderTarget", "sampled"],
      });

      // Branded BufferHandle (bigint).
      const init = new Float32Array([1, 2, 3, 4]);
      buf = ctx.createBuffer({ name: "ssbo", usage: ["storage", "transferDst"], data: init });
      if (typeof buf !== "bigint") throw new Error("BufferHandle must be bigint");

      const mat = ctx.createMaterial({ name: "m", baseTexture: tex });
      const e = ctx.spawn();
      ctx.add(e, Transform, {});
      ctx.add(e, MeshInstance, { mesh: mLayout, material: mat });
      ctx.metric("created", 1);
    } else if (ctx.tick === 1n) {
      // Partial updates + replaceTexture.
      ctx.updateMesh(mLayout, {
        vertices: { offset: 0, stream: 0, data: new Float32Array([-2, -1, 0]) },
        indices: { offset: 0, data: new Uint32Array([0, 2, 1]) },
      });
      ctx.updateBuffer(buf, 4, new Float32Array([99]));
      ctx.replaceTexture(tex, {
        width: 2, height: 2, format: "r32f",
        pixels: new Float32Array([5.0, 6.0, 7.0, 8.0]),
      });
      ctx.metric("updated", 1);
    }
  }
});
)";
    auto host = ok(Host::load(sim, {{"main.js", code}}, "main.js", {}, svc));
    check(!sim.start(), "start");
    ok(sim.step());
    check(res.stats().meshes == 2, "2 meshes created");
    check(res.stats().textures == 4, "4 textures created");
    check(res.stats().buffers == 1, "1 buffer created");
    ok(sim.step());
    check(host->metrics().at("updated") == 1.0, "step 1 updated");
}

void testRejectionsAndPublishGuard() {
    world::World w;
    check(!render::install(w), "render::install");
    world::Simulation sim(w);
    render::Resources res;
    Services svc;
    svc.resources = &res;
    const std::string code = R"(
import { defineSystem } from "@haniya/engine";

function expectThrow(fn, label) {
  let threw = false;
  try { fn(); } catch (_) { threw = true; }
  if (!threw) throw new Error("expected throw: " + label);
}

defineSystem({
  name: "m2a.reject",
  phase: "PreGame",
  run(ctx) {
    const b = ctx.createBuffer({ usage: ["storage"], size: 16 });
    expectThrow(() => ctx.updateBuffer(123, 0, new Uint8Array(4)), "raw number buffer handle");
    expectThrow(() => ctx.updateBuffer(b, 16, new Uint8Array(4)), "oob updateBuffer");
    expectThrow(() => ctx.updateMesh(123, { vertices: { offset: 0, data: new Float32Array([1]) } }), "raw number mesh handle");
    expectThrow(() => ctx.createTexture({ width: 2, height: 2, format: "r32f", srgb: true, pixels: new Float32Array(4) }), "srgb float");
    expectThrow(() => ctx.createTexture({ width: 2, height: 2, format: "bogus", pixels: new Uint8Array(16) }), "invalid format");
    ctx.metric("rejected_ok", 1);
  }
});

defineSystem({
  name: "m2a.publish_guard",
  phase: "Publish",
  run(ctx) {
    expectThrow(() => ctx.createBuffer({ usage: ["storage"], size: 16 }), "createBuffer in Publish");
    expectThrow(() => ctx.createTexture({ width: 1, height: 1, pixels: new Uint8Array(4) }), "createTexture in Publish");
    ctx.metric("publish_ok", 1);
  }
});
)";
    auto host = ok(Host::load(sim, {{"main.js", code}}, "main.js", {}, svc));
    check(!sim.start(), "start");
    ok(sim.step());
    check(host->metrics().at("rejected_ok") == 1.0, "rejections passed");
    check(host->metrics().at("publish_ok") == 1.0, "publish guard passed");
}

void testInPlaceHotReloadHandleStability() {
    world::World w;
    check(!render::install(w), "render::install");
    world::Simulation sim(w);
    render::Resources res;
    Services svc;
    svc.resources = &res;
    const std::string v1 = R"(
import { defineAsset, defineSystem, gen } from "@haniya/engine";
defineAsset("tex", gen.checker({ width: 4, height: 4, tile: 2 }), { seed: 1n });
defineSystem({ name: "s", run(ctx) { ctx.metric("th", Number(ctx.texture("tex") & 0xffffffffn)); ctx.metric("tg", Number(ctx.texture("tex") >> 32n)); } });
)";
    const std::string v2 = R"(
import { defineAsset, defineSystem, gen } from "@haniya/engine";
defineAsset("tex", gen.checker({ width: 8, height: 8, tile: 2 }), { seed: 1n });
defineSystem({ name: "s", run(ctx) { ctx.metric("th", Number(ctx.texture("tex") & 0xffffffffn)); ctx.metric("tg", Number(ctx.texture("tex") >> 32n)); } });
)";
    auto host = ok(Host::load(sim, {{"main.js", v1}}, "main.js", {}, svc));
    check(!sim.start(), "start");
    ok(sim.step());
    const double slot1 = host->metrics().at("th"), gen1 = host->metrics().at("tg");
    check(!host->reload({{"main.js", v2}}, "main.js"), "reload v2");
    ok(sim.step());
    check(host->metrics().at("th") == slot1 && host->metrics().at("tg") == gen1, "texture handle stable across reload");
    const render::TextureHandle th{static_cast<std::uint32_t>(slot1), static_cast<std::uint32_t>(gen1)};
    check(res.version(th) == 2 && res.texture(th)->width == 8, "texture replaced in place");
}
}  // namespace

void runScriptM2Tests() {
    testTypedArrayResourcesAndUpdates();
    testRejectionsAndPublishGuard();
    testInPlaceHotReloadHandleStability();
}
