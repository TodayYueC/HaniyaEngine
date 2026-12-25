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

void testM2BMaterialAndShaderBindings() {
    world::World w;
    check(!render::install(w), "render::install");
    world::Simulation sim(w);
    render::Resources res;
    std::vector<ShaderCompileRequest> compiled;
    Services svc;
    svc.resources = &res;
    svc.compileShader = [&](const ShaderCompileRequest& req) -> Status {
        compiled.push_back(req);
        return {};
    };
    const std::string code = R"(
import { defineSystem, geometry } from "@haniya/engine";
let matH = 0n, kept, round, again;
const kernel = { positions: new Float32Array([1, 2, 3, 4, 5, 6, 7, 8, 8]) };
const mustRefuse = (fn, why) => { try { fn(); } catch (e) { if (e.message.includes(why)) return; throw e; } throw new Error("expected: " + why); };
defineSystem({
  name: "m2b",
  phase: "PreGame",
  run(ctx) {
    if (ctx.tick === 0n) {
      ctx.compileShader({
        name: "toon",
        mode: "hooks",
        hooks: ["vertex", "light"],
        uniforms: { threshold: "float", tint: "vec3", mat: "mat4", pair: "ivec2", flag: "bool" },
        textures: ["ramp"],
        buffers: ["palette"],
        attributes: ["aPhase"],
        code: "void vertex(inout VertexInput v, DrawContext ctx) {}"
      });
      const t = ctx.createTexture({ width: 2, height: 2, pixels: new Uint8Array(16) });
      const b = ctx.createBuffer({ usage: ["storage", "transferDst"], data: new Float32Array(4) });
      matH = ctx.createMaterial({
        name: "m2b_mat",
        baseTexture: t,
        normalTexture: t,
        normalScale: 0.75,
        metallicRoughnessTexture: t,
        occlusionTexture: t,
        occlusionStrength: 0.5,
        emissiveTexture: t,
        emissive: [0.1, 0.2, 0.3],
        blend: "additive",
        depthTest: false,
        depthWrite: false,
        cull: "front",
        polygonOffset: { factor: 1.5, units: 2.0 },
        displacementBounds: [0.5, 1.0, 0.25],
        shader: "toon",
        uniforms: {
          threshold: 0.4,
          tint: [1, 0.5, 0.25],
          flag: true,
          pair: { type: "ivec2", value: [-3, 7] },
          mat: { type: "mat4", value: [1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1] },
        },
        textures: { ramp: { texture: t, filter: "nearest", wrap: "clamp" } },
        buffers: { palette: b },
      });
      ctx.metric("mat_slot", Number(matH & 0xffffffffn));
      ctx.metric("mat_gen", Number(matH >> 32n));

      const mustThrow = (fn) => { let ok = false; try { fn(); } catch { ok = true; } if (!ok) throw new Error("expected throw"); };
      mustThrow(() => ctx.createMaterial({ buffers: { palette: 123 } }));
      mustThrow(() => ctx.createMaterial({ textures: { ramp: 456 } }));
      mustThrow(() => ctx.createMaterial({ blend: "bogus" }));
      mustThrow(() => ctx.createMaterial({ cull: "bogus" }));
      // Review fixes: RG8 & RGBA8+Storage default srgb=false; explicit srgb:true throws; components:259 rejected; atomic updateMesh.
      const tRg = ctx.createTexture({ width: 2, height: 2, format: "rg8", pixels: new Uint8Array(8) });
      const tSt = ctx.createTexture({ width: 2, height: 2, format: "rgba8", usage: ["storage", "sampled"] });
      ctx.metric("rg_slot", Number(tRg & 0xffffffffn)); ctx.metric("rg_gen", Number(tRg >> 32n));
      ctx.metric("st_slot", Number(tSt & 0xffffffffn)); ctx.metric("st_gen", Number(tSt >> 32n));
      mustThrow(() => ctx.createTexture({ width: 2, height: 2, format: "rg8", srgb: true, pixels: new Uint8Array(8) }));
      mustThrow(() => ctx.createTexture({ width: 2, height: 2, format: "rgba8", usage: ["storage"], srgb: true }));
      mustThrow(() => ctx.createMesh({
        layout: { streams: [{ stride: 12 }], attributes: [{ name: "position", format: "f32", components: 259, offset: 0 }] },
        streams: [new Float32Array(9)], vertexCount: 3, indices: [0, 1, 2],
      }));
      mustThrow(() => ctx.createMesh({
        positions: new Float32Array([0,0,0, 1,0,0, 0,1,0]), indices: [0, 1, 2],
        attributes: { aBad: { data: new Float32Array(9), components: 259 } },
      }));
      const am = ctx.createMesh({ positions: new Float32Array([1,2,3, 4,5,6, 7,8,9]), indices: [0, 1, 2] });
      const grid = geometry.sphere({ radius: 1, segments: 32, rings: 16 });
      const lod = ctx.createMesh({ ...grid, levels: true });
      round = lod;
      kept = ctx.createMesh({ positions: kernel.positions, indices: [0, 1, 2],
        attributes: { aPhase: { data: new Float32Array([0.1, 0.2, 0.3]), components: 1 }, aMask: { data: new Uint32Array([7, 8, 9]), components: 1 } } });
      ctx.metric("lod_slot", Number(lod & 0xffffffffn)); ctx.metric("lod_gen", Number(lod >> 32n));
      mustThrow(() => ctx.createMesh({ ...grid, levels: 1 }));
      mustThrow(() => ctx.createMesh({ positions: [0,0,0, 1,0,0, 0,1,0], indices: [0, 1, 9], levels: true }));
      mustThrow(() => ctx.createMesh({ positions: [0,0,0, 1,0,0], indices: [0, 1], topology: "lines", levels: true }));
      ctx.metric("am_slot", Number(am & 0xffffffffn)); ctx.metric("am_gen", Number(am >> 32n));
      mustThrow(() => ctx.updateMesh(am, { vertices: { offset: 0, data: new Float32Array([9,9,9]) }, indices: { offset: 0, data: 123 } }));
      ctx.metric("rej_ok", 1);
    } else if (ctx.tick === 1n) {
      // What readMesh gives is what createMesh got, and can be given to it again.
      const same = (a, b) => a.length === b.length && Array.from(b).every((v, i) => Math.abs(a[i] - v) < 1e-6);
      const need = (ok, what) => { if (!ok) throw new Error("readMesh: " + what); };
      const own = ctx.readMesh(kept);
      need(same(own.positions, kernel.positions) && same(own.indices, [0, 1, 2]) && !("normals" in own), "positions");
      need(same(own.attributes.aPhase.data, [0.1, 0.2, 0.3]) && own.attributes.aMask.data instanceof Uint32Array && same(own.attributes.aMask.data, [7, 8, 9]) &&
        own.attributes.aMask.format === "u32" && own.attributes.aMask.components === 1, "attributes");
      own.positions[0] = 5;
      again = ctx.createMesh(own);
      const ball = ctx.readMesh(round), grid = geometry.sphere({ radius: 1, segments: 32, rings: 16 });
      need(same(ball.positions, grid.positions) && same(ball.normals, grid.normals) && same(ball.uvs, grid.uvs) && ball.indices.length === grid.indices.length, "a sphere with levels");
      mustRefuse(() => ctx.readMesh(again), "from the next one on");
      ctx.replaceMaterial(matH, { blend: "multiply", displacementBounds: [2, 2, 2] });
      ctx.metric("rep_ok", 1);
    } else if (ctx.tick === 2n) {
      const own = ctx.readMesh(again);
      if (own.positions[0] !== 5 || own.attributes.aMask.data[2] !== 9) throw new Error("readMesh: given back");
      ctx.releaseMesh(again);
      ctx.metric("read_ok", 1);
    }
  }
});
defineSystem({
  name: "m2b_pub",
  phase: "Publish",
  run(ctx) {
    let threw = false;
    try { ctx.compileShader({ name: "bad", code: "" }); } catch { threw = true; }
    if (!threw) throw new Error("compileShader in Publish should throw");
    ctx.metric("pub_ok", 1);
  }
});
)";
    auto host = ok(Host::load(sim, {{"main.js", code}}, "main.js", {}, svc));
    check(!sim.start(), "start");
    ok(sim.step());
    check(compiled.size() == 1 && compiled[0].name == "toon" && compiled[0].mode == render::ShaderMode::Hooks && compiled[0].hooks == (render::ShaderHook::Vertex | render::ShaderHook::Light),
          "compileShader forwarded");
    check(compiled[0].uniforms.size() == 5 && compiled[0].textures.size() == 1 &&
              compiled[0].buffers.size() == 1 && compiled[0].attributes.size() == 1,
          "compileShader bindings forwarded");
    const render::MaterialHandle mh{static_cast<std::uint32_t>(host->metrics().at("mat_slot")),
                                    static_cast<std::uint32_t>(host->metrics().at("mat_gen"))};
    const auto* md = res.material(mh);
    check(md != nullptr, "material exists");
    check(md->normalScale == 0.75f && md->occlusionStrength == 0.5f && md->emissive.z == 0.3f, "PBR slots");
    check(md->blend == render::BlendMode::Additive && !md->depthTest && md->depthWrite == false &&
              md->cull == render::CullMode::Front && md->polygonOffset.factor == 1.5f && md->displacementBounds.y == 1.0f,
          "pipeline state and displacementBounds");
    check(md->uniforms.size() == 5 && md->textures.size() == 1 && md->buffers.size() == 1, "named bindings");
    check(md->textures.at("ramp").filter == render::Filter::Nearest && md->textures.at("ramp").wrap == render::Wrap::Clamp,
          "texture binding sampler override");
    check(host->metrics().at("rej_ok") == 1.0 && host->metrics().at("pub_ok") == 1.0, "rejections + Publish guard");
    const render::TextureHandle rgH{static_cast<std::uint32_t>(host->metrics().at("rg_slot")),
                                    static_cast<std::uint32_t>(host->metrics().at("rg_gen"))};
    const render::TextureHandle stH{static_cast<std::uint32_t>(host->metrics().at("st_slot")),
                                    static_cast<std::uint32_t>(host->metrics().at("st_gen"))};
    const render::MeshHandle amH{static_cast<std::uint32_t>(host->metrics().at("am_slot")),
                                 static_cast<std::uint32_t>(host->metrics().at("am_gen"))};
    check(!res.texture(rgH)->srgb && !res.texture(stH)->srgb, "rg8 and rgba8+storage default srgb=false");
    const render::MeshHandle lodH{static_cast<std::uint32_t>(host->metrics().at("lod_slot")),
                                  static_cast<std::uint32_t>(host->metrics().at("lod_gen"))};
    check(!res.mesh(lodH)->levels.empty(), "createMesh makes levels of detail when asked");
    check(res.mesh(amH)->positions[0].x == 1.0f, "atomic updateMesh leaves vertices intact on bad indices");

    ok(sim.step());
    check(host->metrics().at("rep_ok") == 1.0 && res.version(mh) == 2 &&
              res.material(mh)->blend == render::BlendMode::Multiply && res.material(mh)->displacementBounds.x == 2.0f,
          "replaceMaterial in place");
    ok(sim.step());
    check(host->metrics().at("read_ok") == 1.0, "readMesh of a mesh made from one that was read");
}
}  // namespace

void runScriptM2Tests() {
    testTypedArrayResourcesAndUpdates();
    testRejectionsAndPublishGuard();
    testInPlaceHotReloadHandleStability();
    testM2BMaterialAndShaderBindings();
}
