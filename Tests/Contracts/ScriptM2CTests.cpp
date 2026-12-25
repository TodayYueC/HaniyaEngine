// M2-C3 TypeScript host tests: setAtmosphere, setRenderPipeline, compileShader(compute/pass/storageTextures),
// Publish-phase guards, raw-number handle rejection, and strict enum/number validation.
#include <haniya/render/Components.hpp>
#include <haniya/render/Resources.hpp>
#include <haniya/script/Host.hpp>
#include <haniya/world/Simulation.hpp>

#include <cmath>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using namespace haniya;

void check(bool cond, const char* msg) {
    if (!cond) throw std::runtime_error(msg);
}

struct M2CHarness {
    world::World world;
    world::Simulation sim{world, 1.0f / 60.0f};
    render::Resources res;
    std::vector<script::ShaderCompileRequest> shaders;
    std::optional<script::AtmosphereDesc> atmosphere;
    int atmosphereCalls = 0;
    script::RenderPipelineDesc pipeline;
    int pipelineCalls = 0;
    bool enableCallbacks = true;
    std::unique_ptr<script::Host> host;

    explicit M2CHarness(bool enable = true) : enableCallbacks(enable) {
        if (auto e = render::install(world)) throw std::runtime_error(e->message);
    }

    world::Status runOnce(std::string code) {
        script::Services svc;
        svc.resources = &res;
        if (enableCallbacks) {
            svc.compileShader = [this](const script::ShaderCompileRequest& req) -> world::Status {
                shaders.push_back(req);
                return {};
            };
            svc.setAtmosphere = [this](const std::optional<script::AtmosphereDesc>& a) -> world::Status {
                ++atmosphereCalls;
                atmosphere = a;
                return {};
            };
            svc.setRenderPipeline = [this](const script::RenderPipelineDesc& p) -> world::Status {
                ++pipelineCalls;
                pipeline = p;
                return {};
            };
        }
        auto h = script::Host::load(sim, {{"main.js", std::move(code)}}, "main.js", {}, std::move(svc));
        if (auto* err = std::get_if<world::Error>(&h)) return *err;
        host = std::move(std::get<std::unique_ptr<script::Host>>(h));
        if (auto e = sim.start()) return e;
        auto rep = sim.step();
        if (auto* err = std::get_if<world::Error>(&rep)) return *err;
        return {};
    }
};

void testAtmosphereAndPipelineRoundTrip() {
    M2CHarness h;
    auto err = h.runOnce(R"(
        import { defineSystem } from "@haniya/engine";
        defineSystem({ name: "m2c.ok", phase: "PreGame", run(ctx) {
            const lutTex = ctx.createTexture({ width: 16, height: 1, srgb: false, pixels: new Uint8Array(64) });
            const outTex = ctx.createTexture({ width: 32, height: 32, usage: ["renderTarget", "sampled"] });
            const buf = ctx.createBuffer({ size: 64, usage: ["storage"] });
            ctx.compileShader({ name: "cs_sim", mode: "compute", storageTextures: ["imgOut"], buffers: ["pBuf"], code: "" });
            ctx.compileShader({ name: "ps_edge", mode: "pass", textures: ["edge"], outputs: { albedo: "vec4", id: "uint" }, code: "" });
            ctx.setAtmosphere({
                hdr: true,
                toneMap: "acesFilmic",
                exposure: 1.25,
                bloom: { enabled: true, threshold: 1.5, softKnee: 0.4, intensity: 0.3, iterations: 4 },
                fog: { enabled: true, density: 0.02, start: 5, end: 120, height: -2, heightFalloff: 0.3, color: [0.2, 0.3, 0.5], sunScatter: 0.5, sunColor: [1, 0.9, 0.8] },
                sky: { mode: "gradient", zenith: [0.1, 0.2, 0.5], horizon: [0.4, 0.6, 0.8], ground: [0.1, 0.1, 0.1], sunDirection: [0, 1, 0], sunColor: [1, 1, 1], sunIntensity: 3.0, exposure: 1.1 },
                ibl: { enabled: true, intensity: 0.9, envSize: 64, irradianceSize: 16, prefilterSize: 64, version: 2 },
                lut: { texture: lutTex, intensity: 0.75 }
            });
            ctx.setRenderPipeline({
                targets: [{ name: "half", scale: 0.5, format: "rgba16f", usage: ["renderTarget", "sampled", "storage"] }],
                passes: [
                    { name: "sim", kind: "compute", slot: "beforeOpaque", shader: "cs_sim", dispatch: [4, 2, 1],
                      storageTextures: { imgOut: { target: "half", mip: 0, layer: 0, access: "write" } },
                      buffers: { pBuf: { buffer: buf, access: "readWrite" } } },
                    { name: "mon", kind: "graphics", slot: "offscreen", renderScene: true, outputTexture: outTex,
                      clearColor: [0, 0, 1, 1], camera: { transform: { position: [0, 1, 5] }, lens: { orthographic: true, height: 4, near: 0.2, far: 100, layers: 6 } } },
                    { name: "comp", kind: "graphics", slot: "beforePost", shader: "ps_edge", after: ["sim"],
                      draw: { vertices: 6, instances: 10 }, blend: "alpha", cull: "back", depthTest: true, depthWrite: false,
                      uniforms: { k: 0.5 }, textures: { edge: { target: "half", filter: "nearest", wrap: "clamp" } } },
                    { name: "many", shader: "ps_edge", depthTarget: "sceneDepth", clearDepth: false, depthCompare: "greater", channels: "",
                      stencil: { compare: "notEqual", reference: 200, readMask: 15, pass: "incrementWrap" },
                      outputs: { albedo: { texture: outTex, mip: 0, layer: 2, clearColor: [0, 0, 0, 1], channels: "rb",
                                           blend: { color: { src: "dstColor", dst: "zero", op: "max" } } }, id: "half" } }
                ]
            });
        } });
    )");
    check(!err, err ? err->message.c_str() : "");
    check(h.shaders.size() == 2, "expected 2 compiled shaders");
    check(h.shaders[0].mode == render::ShaderMode::Compute && h.shaders[0].storageTextures.size() == 1 && h.shaders[0].storageTextures[0] == render::ShaderTexture("imgOut"),
          "compute shader request mismatch");
    check(h.shaders[1].mode == render::ShaderMode::Pass, "pass shader mode mismatch");
    check(h.atmosphereCalls == 1 && h.atmosphere.has_value(), "atmosphere not delivered");
    check(h.atmosphere->toneMap == script::ToneMapKind::ACESFilmic && std::abs(h.atmosphere->exposure - 1.25f) < 1e-5f,
          "atmosphere toneMap/exposure mismatch");
    check(h.atmosphere->ibl.envSize == 64 && h.atmosphere->ibl.version == 2 && static_cast<bool>(h.atmosphere->lut.texture),
          "atmosphere ibl/lut mismatch");
    check(h.pipelineCalls == 1 && h.pipeline.targets.size() == 1 && h.pipeline.passes.size() == 4, "pipeline counts mismatch");
    check(h.pipeline.passes[0].kind == script::PassKind::Compute && h.pipeline.passes[0].dispatch[0] == 4, "compute pass mismatch");
    check(h.pipeline.passes[1].renderScene && h.pipeline.passes[1].camera.has_value() && h.pipeline.passes[1].camera->lens.nearPlane == 0.2f,
          "offscreen pass camera mismatch");
    check(h.pipeline.passes[1].camera->lens.layers == 6u, "offscreen pass camera layers mismatch");
    check(h.pipeline.passes[2].draw.instances == 10 && h.pipeline.passes[2].blend == render::BlendMode::AlphaBlend, "graphics pass mismatch");
    check(h.shaders[1].outputs == std::vector<render::ShaderOutput>{{"albedo", render::UniformType::Vec4}, {"id", render::UniformType::Uint}}, "shader outputs");
    const auto& many = h.pipeline.passes[3];
    check(many.depthName() == "sceneDepth" && many.clearDepth == false && many.pixels.depthCompare == render::CompareOp::Greater && many.pixels.channels == 0, "pass depth and channels");
    check(many.pixels.stencil == render::StencilState{render::CompareOp::NotEqual, 200, 15, 255, render::StencilOp::Keep, render::StencilOp::Keep, render::StencilOp::IncrementWrap}, "pass stencil");
    const auto& albedo = many.outputs.at("albedo");
    const render::BlendPart part{render::BlendFactor::DstColor, render::BlendFactor::Zero, render::BlendOp::Max};
    check(albedo.texture && albedo.layer == 2 && albedo.clearColor && albedo.channels == 5 && albedo.blendState == render::BlendState{part, part}, "pass output");
    check(many.outputs.at("id").target == "half", "an output by the name of a target");

    M2CHarness wrong;
    const auto refused = wrong.runOnce(R"(
        import { defineSystem } from "@haniya/engine";
        defineSystem({ name: "m2c.wrong", phase: "PreGame", run(ctx) {
            ctx.setRenderPipeline({ passes: [{ name: "p", shader: "x", stencil: { reference: 300 } }] });
        } });
    )");
    check(refused && refused->message.find("0 to 255") != std::string::npos, "a stencil value that does not fit");

    // Reset with null.
    M2CHarness h2;
    auto err2 = h2.runOnce(R"(
        import { defineSystem } from "@haniya/engine";
        defineSystem({ name: "m2c.reset", phase: "PreGame", run(ctx) {
            ctx.setAtmosphere({});
            ctx.setAtmosphere(null);
            ctx.setRenderPipeline(null);
        } });
    )");
    check(!err2, err2 ? err2->message.c_str() : "");
    check(h2.atmosphereCalls == 2 && !h2.atmosphere.has_value(), "setAtmosphere(null) did not reset");
    check(h2.pipelineCalls == 1 && h2.pipeline.empty(), "setRenderPipeline(null) did not reset");
}

// A package adds passes without touching those of the game, and takes only its own away.
void testPipelineParts() {
    M2CHarness h;
    const auto err = h.runOnce(R"(
        import { defineSystem } from "@haniya/engine";
        defineSystem({ name: "parts", phase: "PreGame", run(ctx) {
            const pass = (name, more) => ({ passes: [{ name, shader: "x", ...more }] });
            ctx.setRenderPipeline(pass("light"), { part: "kit" });
            ctx.setRenderPipeline({ scene: "transparent", ...pass("game", { after: ["light"] }) });
            ctx.setRenderPipeline(pass("glow"), { part: "other" });
            ctx.setRenderPipeline(pass("light2"), { part: "kit" });
            let said = "";
            try { ctx.setRenderPipeline(pass("glow"), { part: "third" }); } catch (e) { said = e.message; }
            if (!said.includes("two parts of the render pipeline have a pass named glow")) throw new Error("the same name twice: " + said);
            ctx.setRenderPipeline(null, { part: "other" });
        } });
    )");
    check(!err, err ? err->message.c_str() : "");
    check(h.pipeline.passes.size() == 2 && h.pipeline.passes[0].name == "game" && h.pipeline.passes[1].name == "light2" && h.pipeline.scene != script::RenderPipelineDesc{}.scene,
          "the parts of the pipeline");
}

// Part of a texture is another; the rest and the handle stay.
void testTexturePart() {
    M2CHarness h;
    const auto err = h.runOnce(R"(
        import { defineSystem } from "@haniya/engine";
        defineSystem({ name: "patch", phase: "PreGame", run(ctx) {
            const t = ctx.createTexture({ width: 4, height: 3, pixels: new Uint8Array(48).fill(1) });
            ctx.updateTexture(t, { x: 1, y: 1, width: 2, height: 1, pixels: new Uint8Array(8).fill(9) });
            ctx.updateTexture(t, { x: 3, y: 2, width: 1, height: 1, pixels: new Uint8Array(4).fill(7) });
            const wrong = (words, region) => {
                let said = "";
                try { ctx.updateTexture(t, region); } catch (e) { said = e.message; }
                if (!said.includes(words)) throw new Error(`expected "${words}", not "${said}"`);
            };
            wrong("not all inside", { x: 3, y: 0, width: 2, height: 1, pixels: new Uint8Array(8) });
            wrong("have 8 bytes, not 4", { x: 0, y: 0, width: 2, height: 1, pixels: new Uint8Array(4) });
            wrong("not all inside", { x: 0, y: 0, width: 1, height: 1, layer: 1, pixels: new Uint8Array(4) });
            wrong("TypedArray", { x: 0, y: 0, width: 1, height: 1 });
        } });
    )");
    check(!err, err ? err->message.c_str() : "");
    std::shared_ptr<const render::TextureData> found;
    for (const auto& data : h.res.textures()) if (data->width == 4 && data->height == 3) found = data;
    check(found != nullptr, "no texture of 4 x 3");
    for (std::size_t i = 0; i < 48; ++i) {
        const auto x = i / 4 % 4, y = i / 16;
        check(found->pixels[i] == (y == 1 && (x == 1 || x == 2) ? 9 : x == 3 && y == 2 ? 7 : 1), "pixels of a changed texture");
    }
}

void testRejections() {
    auto expectFail = [](std::string code, world::ErrorCode expected, bool enableCb = true) {
        M2CHarness h(enableCb);
        auto err = h.runOnce(std::move(code));
        check(err.has_value(), "expected error");
        check(err->code == expected, ("unexpected error code: " + err->path + ": " + err->message).c_str());
    };

    // Publish phase rejection.
    expectFail(R"(import { defineSystem } from "@haniya/engine";
        defineSystem({ name: "p1", phase: "Publish", run(ctx) { ctx.setAtmosphere({}); } });)", world::ErrorCode::Locked);
    expectFail(R"(import { defineSystem } from "@haniya/engine";
        defineSystem({ name: "p2", phase: "Publish", run(ctx) { ctx.setRenderPipeline({}); } });)", world::ErrorCode::Locked);
    // Unset callbacks -> Unsupported.
    expectFail(R"(import { defineSystem } from "@haniya/engine";
        defineSystem({ name: "u1", phase: "PreGame", run(ctx) { ctx.setAtmosphere({}); } });)", world::ErrorCode::Unsupported, false);
    expectFail(R"(import { defineSystem } from "@haniya/engine";
        defineSystem({ name: "u2", phase: "PreGame", run(ctx) { ctx.setRenderPipeline({}); } });)", world::ErrorCode::Unsupported, false);
    // Raw JS number handles rejected.
    expectFail(R"(import { defineSystem } from "@haniya/engine";
        defineSystem({ name: "n1", phase: "PreGame", run(ctx) { ctx.setAtmosphere({ lut: { texture: 123 } }); } });)", world::ErrorCode::InvalidValue);
    expectFail(R"(import { defineSystem } from "@haniya/engine";
        defineSystem({ name: "n2", phase: "PreGame", run(ctx) { ctx.setRenderPipeline({ passes: [{ name: "a", outputTexture: 42 }] }); } });)", world::ErrorCode::InvalidValue);
    expectFail(R"(import { defineSystem } from "@haniya/engine";
        defineSystem({ name: "n3", phase: "PreGame", run(ctx) { ctx.setRenderPipeline({ passes: [{ name: "a", buffers: { b: 7 } }] }); } });)", world::ErrorCode::InvalidValue);
    // Invalid enums / non-finite numbers.
    expectFail(R"(import { defineSystem } from "@haniya/engine";
        defineSystem({ name: "e1", phase: "PreGame", run(ctx) { ctx.setAtmosphere({ toneMap: "filmic" }); } });)", world::ErrorCode::InvalidValue);
    expectFail(R"(import { defineSystem } from "@haniya/engine";
        defineSystem({ name: "e2", phase: "PreGame", run(ctx) { ctx.setAtmosphere({ exposure: Number.NaN }); } });)", world::ErrorCode::InvalidValue);
    expectFail(R"(import { defineSystem } from "@haniya/engine";
        defineSystem({ name: "e3", phase: "PreGame", run(ctx) { ctx.setRenderPipeline({ passes: [{ name: "a", slot: "invalidSlot" }] }); } });)", world::ErrorCode::InvalidValue);
    expectFail(R"(import { defineSystem } from "@haniya/engine";
        defineSystem({ name: "e4", phase: "PreGame", run(ctx) { ctx.compileShader({ name: "s", mode: "geometry", code: "" }); } });)", world::ErrorCode::InvalidValue);
}

}  // namespace

void runScriptM2CTests() {
    testAtmosphereAndPipelineRoundTrip();
    testPipelineParts();
    testTexturePart();
    testRejections();
}
