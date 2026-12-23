"""M1-B / Stage 1: Verify single-source @haniya/engine .d.ts with strict `tsc --noEmit` (skipLibCheck=false)."""
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile


def find_tsc(root: Path):
    env = os.environ.get("HANIYA_TSC")
    if env and Path(env).is_file():
        return [env]
    local_bin = root / "Tools" / "ts" / "node_modules" / ".bin"
    for name in ("tsc.cmd", "tsc"):
        p = local_bin / name
        if p.is_file():
            return [str(p)]
    found = shutil.which("tsc")
    if found:
        return [found]
    return None


def main():
    root = Path(__file__).resolve().parents[1]
    script_tests = Path(sys.argv[1]).resolve()
    tsc = find_tsc(root)
    if not tsc:
        print("SKIP: tsc not installed (install Tools/ts devDependencies to run typecheck)")
        return 77

    with tempfile.TemporaryDirectory(prefix="haniya-tsc-") as td:
        d = Path(td)
        dts_path = d / "haniya-engine.d.ts"
        subprocess.run([str(script_tests), "--dump-dts", str(dts_path)], check=True, timeout=30)
        dts_text = dts_path.read_text(encoding="utf8")
        assert 'declare module "@haniya/engine"' in dts_text
        assert "[component: string]: any" not in dts_text
        assert ": any" not in dts_text and "<any>" not in dts_text
        assert not re.search(r"\bany\b", dts_text), "found forbidden 'any' token in .d.ts"

        tsconfig = {
            "compilerOptions": {
                "target": "ES2022",
                "module": "ESNext",
                "moduleResolution": "bundler",
                "strict": True,
                "noEmit": True,
                "skipLibCheck": False,
            },
            "include": ["haniya-engine.d.ts", "check.ts"],
        }
        (d / "tsconfig.json").write_text(json.dumps(tsconfig), encoding="utf8")

        def run_case(code: str):
            (d / "check.ts").write_text(code, encoding="utf8")
            return subprocess.run([*tsc, "-p", str(d / "tsconfig.json")], capture_output=True, text=True, timeout=60)

        # 1. Valid TypeScript program must pass tsc --noEmit --strict (skipLibCheck=false) with exit code 0.
        ok_run = run_case(
            'import { defineComponent, defineSystem, defineAsset, gen, group, f32, vec3, entity, str, NULL_ENTITY,\n'
            '  Transform, MeshInstance, Canvas, Light, Lens, type EntityId, type BufferHandle, type StepContext } from "@haniya/engine";\n'
            'const Vel = defineComponent("game.Vel", { speed: f32(3), dir: vec3([1, 0, 0]), target: entity(NULL_ENTITY), tag: str("a") });\n'
            'const tiles = gen.checker({ width: 16, height: 16, tile: 4 }, { seed: 7n });\n'
            'const box = group("g").add("b", gen.paint(gen.box({ width: 1, height: 1, depth: 1 }), tiles));\n'
            'defineAsset("a", box, { lifetime: "static", seed: 42n });\n'
            'defineSystem({ name: "game.move", phase: "PreGame", reads: [Vel, Transform], writes: [Vel, Transform, MeshInstance, Canvas, Light, Lens], run(ctx: StepContext) {\n'
            '  const e: EntityId = ctx.spawn({ member: ["x"] });\n'
            '  ctx.add(e, Vel, { speed: 5, dir: [0, 1, 0], target: NULL_ENTITY, tag: "ok" });\n'
            '  ctx.add(e, Light, { kind: "point", intensity: 2, range: 8 });\n'
            '  ctx.add(e, Canvas, { layer: 1, order: 2, scissor: [0, 0, 0.5, 1] });\n'
            '  ctx.add(e, Lens, { orthographic: true, height: 10 });\n'
            '  ctx.add(e, MeshInstance, { mesh: ctx.mesh(box.key), material: ctx.material(box.key) });\n'
            '  const cm = ctx.createMesh({ layout: { streams: [{ stride: 12 }], attributes: [{ name: "position", format: "f32", components: 3, offset: 0 }] }, streams: [new Float32Array(9)], vertexCount: 3, indices: new Uint16Array([0, 1, 2]) });\n'
            '  const sm = ctx.createMesh({ positions: new Float32Array(9), indices: [0, 1, 2], attributes: { aPhase: { data: new Float32Array(3), components: 1 } } });\n'
            '  ctx.updateMesh(cm, { vertices: { offset: 0, data: new Float32Array(3) } });\n'
            '  const ft = ctx.createTexture({ width: 2, height: 2, format: "rgba16f", dimension: "2dArray", layers: 2, pixels: new Uint16Array(32) });\n'
            '  ctx.replaceTexture(ft, { width: 2, height: 2, format: "r32f", pixels: new Float32Array(4) });\n'
            '  const bh: BufferHandle = ctx.createBuffer({ usage: ["storage", "transferDst"], data: new Float32Array(4) });\n'
            '  ctx.updateBuffer(bh, 0, new Float32Array(2));\n'
            '  ctx.compileShader({ name: "toon", mode: "hooks", hooks: ["vertex", "light", "ambient"], uniforms: { cutoff: "float", m: "mat4" }, textures: ["ramp"], buffers: ["pal"], attributes: ["aPhase"], code: "" });\n'
            '  ctx.compileShader({ name: "sim", mode: "compute", storageTextures: ["outImg"], buffers: ["pal"], code: "" });\n'
            '  ctx.compileShader({ name: "edge", mode: "pass", textures: ["inTex"], code: "" });\n'
            '  ctx.setAtmosphere({ toneMap: "agx", exposure: 1.0, bloom: { enabled: true, intensity: 0.2 }, sky: { mode: "rayleighMie" }, ibl: { enabled: true, envSize: 64 }, lut: { texture: ft, intensity: 0.5 } });\n'
            '  ctx.setAtmosphere(null);\n'
            '  ctx.setRenderPipeline({ targets: [{ name: "half", scale: 0.5, format: "rgba16f", usage: ["renderTarget", "sampled", "storage"] }], passes: [{ name: "p0", kind: "compute", slot: "beforeOpaque", shader: "sim", dispatch: [4, 1, 1], storageTextures: { outImg: { target: "half", access: "write" } }, buffers: { pal: { buffer: bh, access: "readWrite" } } }, { name: "p1", kind: "graphics", slot: "beforePost", shader: "edge", after: ["p0"], textures: { inTex: "half" } }] });\n'
            '  ctx.setRenderPipeline(null);\n'
            '  const mh = ctx.createMaterial({ normalTexture: ft, normalScale: 0.5, metallicRoughnessTexture: ft, occlusionTexture: ft, occlusionStrength: 0.8, emissiveTexture: ft, emissive: [0.2, 0.1, 0], blend: "additive", depthTest: false, depthWrite: false, cull: "front", polygonOffset: { factor: 1, units: 1 }, displacementBounds: [1, 1, 1], shader: "toon", uniforms: { cutoff: 0.5, tint: [1, 0, 0], flag: true, m: { type: "mat4", value: [1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1] } }, textures: { ramp: { texture: ft, filter: "nearest", wrap: "clamp" } }, buffers: { pal: bh } });\n'
            '  ctx.replaceMaterial(mh, { blend: "multiply", cull: "none" });\n'
            '  if (sm === cm) ctx.metric("m", 1);\n'
            '  ctx.set(e, MeshInstance, { tint: [1, 0.5, 0.25, 1] });\n'
            '  ctx.set(e, Canvas, { scissor: null });\n'
            '  ctx.remove(e, Light);\n'
            '  ctx.query([Vel, Transform], (q) => {\n'
            '    for (let i = 0; i < q.count; i++) {\n'
            '      q.Vel.speed[i] += 1;\n'
            '      q.Transform.position[i * 3] += q.Vel.dir[i * 3];\n'
            '      const s: string = q.Vel.tag[i];\n'
            '      if (s.length > 0) ctx.metric("s", q.Vel.speed[i]);\n'
            '    }\n'
            '  });\n'
            '} });\n'
        )
        assert ok_run.returncode == 0, f"valid TS failed:\n{ok_run.stdout}\n{ok_run.stderr}"

        # 1b. M2-G: component reads, releases, controllers, touch, window and sound.
        reads = run_case(
            'import { defineComponent, defineSystem, f32, vec3, Transform, MeshInstance, Canvas, Light, Lens,\n'
            '  type EntityId, type Gamepad, type SoundHandle, type LightKind, type ResourceStats } from "@haniya/engine";\n'
            'const Vel = defineComponent("game.Vel", { speed: f32(3), dir: vec3([1, 0, 0]) });\n'
            'let music: SoundHandle | undefined;\n'
            'defineSystem({ name: "g.read", reads: [Vel, Transform, MeshInstance, Canvas, Light, Lens], writes: [Vel, Light, Lens], run(ctx) {\n'
            '  ctx.query([MeshInstance, Light, Lens, Canvas], (q) => {\n'
            '    const kind: LightKind = q.Light.kind[0]; q.Lens.far[0] = 10; const tint: number = q.MeshInstance.tint[0];\n'
            '    const e: EntityId = q.entities[0] as EntityId;\n'
            '    if (ctx.has(e, Light) && kind === "spot" && tint > 0) ctx.set(e, Light, { intensity: 2 });\n'
            '    const m = ctx.get(e, MeshInstance); if (m) { ctx.releaseMesh(m.mesh); for (const h of m.materials) ctx.releaseMaterial(h); }\n'
            '    const v = ctx.get(e, Vel); if (v) { v.speed += v.dir[1]; ctx.set(e, Vel, v); }\n'
            '  });\n'
            '  const pad: Gamepad | undefined = ctx.input.gamepads[0];\n'
            '  if (pad?.pressed("south")) { const [x, y] = pad.stick("left"); ctx.rumble(pad.index, { low: Math.abs(x + y), seconds: 0.1 }); }\n'
            '  for (const t of ctx.input.touches) if (t.phase === "began") ctx.metric("x", t.x);\n'
            '  ctx.setWindow({ mouseLocked: true, cursor: "hidden", fullscreen: false, vsync: true, maxFps: 120, title: "t", width: 640, height: 360 });\n'
            '  music ??= ctx.playSound("theme", { loop: true, bus: "music", fadeIn: 2, gain: 1.5, rate: 0.9, priority: 2, startAt: 1 });\n'
            '  ctx.setSound(music, { gain: 0.5, fade: 1 }); ctx.pauseSound(music); ctx.resumeSound(music); ctx.stopSound(music, { fadeOut: 1 });\n'
            '  ctx.setBus("music", { gain: 0.5, paused: false, fade: 1 });\n'
            '  const s: ResourceStats = ctx.resourceStats(); ctx.metric("bytes", s.bytes);\n'
            '} });\n'
        )
        assert reads.returncode == 0, f"M2-G TS failed:\n{reads.stdout}\n{reads.stderr}"

        # 1c. M2-D: math, random numbers, curves, drawn textures, geometry and shader-made textures.
        library = run_case(
            'import { defineSystem, defineAsset, gen, geometry, Scalar, Vec2, Vec3, Vec4, Quat, Mat4, Ray, Box3, SeededRng, Curve, CanvasTexture, DataTexture, Transform,\n'
            '  type Mesh, type RayHit, type TextureHandle, type TransformState } from "@haniya/engine";\n'
            'const p: Vec3 = Vec3.add([1, 2, 3], Vec3.of(1)); const q: Quat = Quat.fromEuler(0, Scalar.radians(90), 0); const v2: Vec2 = Vec2.normalize([3, 4]); const v4: Vec4 = Vec4.scale(q, 2);\n'
            'const m: Mat4 = Mat4.compose(p, q); const t: TransformState = Mat4.decompose(m); const inv: Mat4 | null = Mat4.invert(m);\n'
            'const rng = new SeededRng("level"); const pick: string = rng.pick(["a", "b"]); const save: Vec4 = rng.state; rng.state = save;\n'
            'const line: Vec3[] = Curve.catmullRom<Vec3>([[0, 0, 0], [1, 0, 0]], { segments: 4 });\n'
            'const sign = new CanvasTexture(256, 64); sign.fillStyle = sign.createLinearGradient(0, 0, 1, 1).addColorStop(0, "#fff"); sign.lineJoin = "round";\n'
            'sign.roundRect(0, 0, 8, 8, [1, 2, 3, 4]); sign.fill("evenodd"); sign.fillText(pick, 0, 0, { maxWidth: 10 }); const w: number = sign.measureText("x").width;\n'
            'const data = new DataTexture({ width: 2, height: 2, format: "rgba16f" }).fill((x, y) => [x, y, v2[0], w]);\n'
            'const body: Mesh = geometry.merge([geometry.sphere({ radius: 2 }), geometry.extrude({ rings: [[[0, 0], [1, 0], [1, 1]]], depth: 1 })]);\n'
            'const hit: RayHit | null = geometry.raycast(body, Ray.of([0, 0, 9], [0, 0, -1]), { maxDistance: 20 }); const size: Vec3 = Box3.size(Box3.fromPoints(body.positions));\n'
            'defineAsset("sign", gen.paint(gen.mesh(body), gen.image(sign)));\n'
            'defineSystem({ name: "l.s", reads: [Transform], run(ctx) {\n'
            '  const a: TextureHandle = ctx.createTexture(sign); ctx.replaceTexture(a, data); ctx.createMesh(body);\n'
            '  const b = ctx.renderTexture({ width: 64, height: 64, shader: "noise", uniforms: { scale: 4 }, textures: { base: a }, srgb: false }); ctx.renderTexture({ width: 64, height: 64, shader: "noise", into: b });\n'
            '  ctx.metric("x", t.position[0] + v4[0] + size[0] + line.length + (hit?.distance ?? 0) + (inv ? inv[0] : 0) + ctx.measureText("x", { font: "title" }).width);\n'
            '} });\n'
        )
        assert library.returncode == 0, f"M2-D TS failed:\n{library.stdout}\n{library.stderr}"

        # 1d. M2-H and M2-I: render settings, events, actions, text input, debug drawing and tests.
        develop = run_case(
            'import { defineSystem, defineComponent, defineEvent, defineTest, Transform, Key, f32, str, vec3, entity,\n'
            '  type EntityId, type KeyName, type ActionBinding } from "@haniya/engine";\n'
            'const Hero = defineComponent("game.Hero", { speed: f32(3) }); const Hit = defineEvent("game.Hit", { power: f32(1), at: vec3(), who: entity(), tag: str("") });\n'
            'let hero: EntityId | undefined;\n'
            'defineSystem({ name: "g.all", reads: [Hit, Hero, Transform], writes: [Hit, Transform], run(ctx) {\n'
            '  hero ??= ctx.spawn(); ctx.emit(Hit, { power: 2, who: hero }); for (const hit of ctx.events(Hit)) { const p: number = hit.power + hit.at[1]; ctx.metric(hit.tag, p); }\n'
            '  ctx.setRenderSettings({ antialias: { taa: true, msaa: 4 }, renderScale: 0.75 }); ctx.skipInterpolation(hero);\n'
            '  const key: KeyName = "KeyW"; if (ctx.input.keyPressed(key) || ctx.input.keyDown(Key.Space) || ctx.actionPressed("jump")) ctx.metric("a", ctx.action("right"));\n'
            '  const list: readonly ActionBinding[] = ctx.actionBindings("jump"); if (list.length === 0) ctx.rebind("jump", ["key:Space", "pad:south"]); ctx.rebind("jump", null); const unsaved: string | null = ctx.input.bindingsError; if (unsaved) ctx.metric("unsaved", unsaved.length);\n'
            '  ctx.setTextInput({ x: 1, y: 2, width: 100, height: 20 }); ctx.setTextInput(null); ctx.setClipboard(ctx.input.composition?.text ?? ctx.input.language);\n'
            '  ctx.debug.box([0, 0, 0], [1, 1, 1], { color: [1, 0, 0], seconds: 2 }); const n: number = ctx.measure("part", () => 3); if (n > 3) ctx.quit();\n'
            '} });\n'
            'defineTest("walks", function* (t) {\n'
            '  yield 2; const e = t.find("hero"); t.hold("key:KeyD"); yield; t.check(e, Hero, { speed: 3 }, 0.1); t.near(t.get(e, Transform)!.position, [1, 0, 0], 0.01);\n'
            '  const picked = yield { op: "query", x: 1, y: 2 }; t.equal(picked, { hit: null }); yield* t.until((ctx) => ctx.tick > 9n, 20, "tick 10");\n'
            '});\n'
        )
        assert develop.returncode == 0, f"M2-H/M2-I TS failed:\n{develop.stdout}\n{develop.stderr}"

        # 2. Negative cases: each must be caught by tsc with expected error code and line.
        negatives = [
            ("raw number as EntityId",
             'import { defineSystem, type EntityId } from "@haniya/engine";\n'
             'defineSystem({ name: "g.bad", run(ctx) {\n  const bad: EntityId = 12345;\n  ctx.destroy(bad);\n} });\n',
             "TS2322", "(3,"),
            ("a vector is not a quaternion",
             'import { Quat, Vec3 } from "@haniya/engine";\n'
             'Quat.multiply(Vec3.of(1), Quat.identity());\n',
             "TS2345", "(2,"),
            ("misspelt canvas setting",
             'import { CanvasTexture } from "@haniya/engine";\n'
             'new CanvasTexture(1, 1).lineWitdh = 3;\n',
             "TS2551", "(2,"),
            ("unknown generator parameter",
             'import { geometry } from "@haniya/engine";\n'
             'geometry.sphere({ radus: 1 });\n',
             "TS2561", "(2,"),
            ("unknown gamepad button",
             'import { defineSystem } from "@haniya/engine";\n'
             'defineSystem({ name: "g.bad", run(ctx) { ctx.input.gamepads[0].down("A"); } });\n',
             "TS2345", "(2,"),
            ("a texture is not a sound",
             'import { defineSystem } from "@haniya/engine";\n'
             'defineSystem({ name: "g.bad", run(ctx) { ctx.stopSound(ctx.texture("a")); } });\n',
             "TS2345", "(2,"),
            ("wrong property on Light",
             'import { defineSystem, Light } from "@haniya/engine";\n'
             'defineSystem({ name: "g.bad", run(ctx) { ctx.add(ctx.spawn(), Light, { orthographic: true }); } });\n',
             "TS2769", "(2,"),
            ("wrong property on custom component",
             'import { defineComponent, defineSystem, f32 } from "@haniya/engine";\n'
             'const Hero = defineComponent("smoke.Hero", { x: f32(0) });\n'
             'defineSystem({ name: "g.bad", run(ctx) { ctx.add(ctx.spawn(), Hero, { orthographic: true }); } });\n',
             "TS2769", "(3,"),
            ("non-existent column in query batch",
             'import { defineComponent, defineSystem, f32 } from "@haniya/engine";\n'
             'const Hero = defineComponent("smoke.Hero", { x: f32(0) });\n'
             'defineSystem({ name: "g.bad", run(ctx) { ctx.query([Hero], (q) => { q.Hero.nonExistent[0] = "oops"; }); } });\n',
             "TS2339", "(3,"),
            ("missing required mesh on MeshInstance.add",
             'import { defineSystem, MeshInstance } from "@haniya/engine";\n'
             'defineSystem({ name: "g.bad", run(ctx) { ctx.add(ctx.spawn(), MeshInstance, {}); } });\n',
             "TS2769", "(2,"),
            ("raw number as BufferHandle",
             'import { defineSystem, type BufferHandle } from "@haniya/engine";\n'
             'defineSystem({ name: "g.bad", run(ctx) {\n  const bad: BufferHandle = 99;\n  ctx.updateBuffer(bad, 0, new Uint8Array(4));\n} });\n',
             "TS2322", "(3,"),
            ("raw number in material.buffers",
             'import { defineSystem } from "@haniya/engine";\n'
             'defineSystem({ name: "g.bad", run(ctx) {\n  ctx.createMaterial({ buffers: { pal: 99 } });\n} });\n',
             "TS2322", "(3,"),
            ("raw number as atmosphere.lut.texture",
             'import { defineSystem } from "@haniya/engine";\n'
             'defineSystem({ name: "g.bad", run(ctx) {\n  ctx.setAtmosphere({ lut: { texture: 42 } });\n} });\n',
             "TS2322", "(3,"),
            ("raw number as pipeline.passes.outputTexture",
             'import { defineSystem } from "@haniya/engine";\n'
             'defineSystem({ name: "g.bad", run(ctx) {\n  ctx.setRenderPipeline({ passes: [{ name: "a", outputTexture: 42 }] });\n} });\n',
             "TS2322", "(3,"),
            ("wrong type in an event",
             'import { defineEvent, defineSystem, f32 } from "@haniya/engine";\nconst Hit = defineEvent("g.Hit", { power: f32(1) });\n'
             'defineSystem({ name: "g.bad", writes: [Hit], run(ctx) { ctx.emit(Hit, { power: "much" }); } });\n',
             "TS2322", "(3,"),
            ("misspelt key",
             'import { defineSystem } from "@haniya/engine";\n'
             'defineSystem({ name: "g.bad", run(ctx) { ctx.input.keyDown("KeyWW"); } });\n',
             "TS2345", "(2,"),
            ("misspelt field in a test",
             'import { defineComponent, defineTest, f32 } from "@haniya/engine";\nconst Hero = defineComponent("g.Hero", { x: f32(0) });\n'
             'defineTest("t", function* (t) { yield; t.check(t.find("hero"), Hero, { y: 1 }); });\n',
             "TS2353", "(3,"),
            ("object sent without JSON",
             'import { defineSystem } from "@haniya/engine";\n'
             'defineSystem({ name: "g.bad", run(ctx) {\n  const link = ctx.net.join("127.0.0.1:7777"); if (link.state === "open") link.send(JSON.stringify({ x: 1 }), { reliable: false });\n'
             '  for (const m of link.receive()) console.log(typeof m === "string" ? JSON.parse(m) : m.length);\n  link.send({ x: 1 });\n} });\n',
             "TS2", "(5,"),
            ("invalid toneMap literal",
             'import { defineSystem } from "@haniya/engine";\n'
             'defineSystem({ name: "g.bad", run(ctx) {\n  ctx.setAtmosphere({ toneMap: "filmic" });\n} });\n',
             "TS2322", "(3,"),
        ]
        for label, code, err_code, line_tok in negatives:
            res = run_case(code)
            out = res.stdout + res.stderr
            assert res.returncode != 0, f"tsc failed to reject: {label}\n{out}"
            assert err_code in out and line_tok in out, f"expected {err_code} at {line_tok} for {label}, got:\n{out}"

        # 3. Headless BuildTs.py test with SampleExtension (ECS system reading/writing TS component demo.Val) + stale cleanup.
        if len(sys.argv) >= 6:
            sys.path.insert(0, str(root / "Tools"))
            from V2Common import find_ts_tool
            if find_ts_tool(root, "esbuild", "HANIYA_ESBUILD", required=False):
                sample_ext = Path(sys.argv[3]).resolve()
                build_dir = Path(sys.argv[4]).resolve()
                config = sys.argv[5]
                ext_proj = d / "ext_proj"
                (ext_proj / "src").mkdir(parents=True)
                (ext_proj / "project.haniya").write_text(json.dumps({
                    "format": 2,
                    "id": "55555555555555555555555555555555",
                    "name": "ExtBuildTs",
                    "version": "0.1.0",
                    "entry": "dist/main.js",
                    "modulesDir": "dist",
                    "extensions": [f"Extensions/{sample_ext.stem}"],
                }), encoding="utf8")
                (ext_proj / "src" / "main.ts").write_text(
                    'import { defineComponent, defineSystem, defineAsset, f32, gen, ext } from "@haniya/engine";\n'
                    'const Val = defineComponent("demo.Val", { x: f32(0) });\n'
                    'defineAsset("quad", gen.ext_quad({ width: 2, height: 2 }));\n'
                    'defineSystem({ name: "demo.run", reads: [Val], writes: [Val], run(ctx) {\n'
                    '  const a = new Float32Array([1, 2]);\n'
                    '  ctx.metric("s", ext.scaleAdd(a, 2, 1));\n'
                    '} });\n',
                    encoding="utf8",
                )
                base_cmd = [
                    sys.executable, str(root / "Tools" / "BuildTs.py"), str(ext_proj),
                    "--build-dir", str(build_dir), "--config", config,
                    "--ext-dir", str(sample_ext.parent),
                ]
                r1 = subprocess.run(base_cmd, capture_output=True, text=True, timeout=60)
                assert r1.returncode == 0, f"BuildTs with SampleExtension failed:\n{r1.stdout}{r1.stderr}"
                assert (ext_proj / "dist" / "main.js").is_file()
                r2 = subprocess.run([*base_cmd, "--check"], capture_output=True, text=True, timeout=60)
                assert r2.returncode == 0, f"BuildTs --check with SampleExtension failed:\n{r2.stdout}{r2.stderr}"
                stale = ext_proj / "dist" / "stale.js"
                stale.write_text("export const stale = 1;\n", encoding="utf8")
                r3 = subprocess.run(base_cmd, capture_output=True, text=True, timeout=60)
                assert r3.returncode == 0 and not stale.exists(), f"BuildTs did not clean stale.js:\n{r3.stdout}{r3.stderr}"
                # The scripts kept in the repository are the ones its sources give.
                bay = [sys.executable, str(root / "Tools" / "BuildTs.py"), str(root / "Samples" / "Games" / "StylizedBay"),
                       "--build-dir", str(build_dir), "--config", config, "--check"]
                r4 = subprocess.run(bay, capture_output=True, text=True, timeout=60)
                assert r4.returncode == 0, f"StylizedBay: {r4.stdout}{r4.stderr}"
            else:
                print("SKIP: BuildTs extension check skipped (esbuild not installed)")
        print(f"ScriptTypecheck: valid TS + {len(negatives)} negative cases passed (skipLibCheck=False)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
