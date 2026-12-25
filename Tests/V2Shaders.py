"""M3-D: shaders in releases. Files, defineShader, ctx.compileShader and renderTexture look in the player as they do in the project, without a compiler;
what the build cannot have seen is said, and build.shaderCompiler brings the compiler along."""
import json
import pathlib
import shutil
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
MAIN = """import { defineShader, defineSystem, geometry, Lens, Light, MeshInstance, Transform } from "@haniya/engine";
const paint = defineShader({ name: "paint", hooks: ["surface"], uniforms: { tint: "vec3" },
  code: `#include "lib/stripes.slang"
void surface(inout Surface s, SurfaceContext ctx) { s.albedo.rgb = u.tint * stripes(s.uv); }` });
defineSystem({ name: "stage", run(ctx) {
  if (ctx.tick === 0n) {
    ctx.setRenderSettings({ antialias: {} });
    const camera = ctx.spawn(); ctx.add(camera, Transform, { position: [0, 0, 5] }); ctx.add(camera, Lens, { fovY: 0.9 });
    const sun = ctx.spawn(); ctx.add(sun, Transform, { rotation: [-0.3826834, 0, 0, 0.9238795] }); ctx.add(sun, Light, { kind: "directional", intensity: 3 });
    ctx.compileShader({ name: "weave", mode: "pass", code: "float4 effect(float2 uv) { return float4(frac(uv * 6), 0, 1); }" });
    const woven = ctx.renderTexture({ width: 64, height: 64, shader: "weave" });
    const mesh = ctx.createMesh(geometry.box({ width: 1.5, height: 1.5, depth: 1.5 }));
    const materials = [ctx.createMaterial({ shader: paint, uniforms: { tint: [1, 0.4, 0.1] } }), ctx.createMaterial({ shader: "glow" }), ctx.createMaterial({ baseTexture: woven })];
    materials.forEach((material, i) => {
      const box = ctx.spawn(); ctx.add(box, Transform, { position: [i * 1.9 - 1.9, 0, 0], rotation: [0, 0.3826834, 0, 0.9238795] }); ctx.add(box, MeshInstance, { mesh, material });
    });
    ctx.setAtmosphere({ sky: { shader: "dusk" }, fog: { enabled: true, shader: "haze" } });
  }
  if (ctx.tick === LATEn) ctx.compileShader({ name: "late", mode: "pass", code: "float4 effect(float2 uv) { return 1; }" });
} });
"""
SHADERS = {
    "lib/stripes.slang": "float stripes(float2 uv) { return frac(uv.x * 4) < 0.5 ? 1 : 0.3; }\n",
    "glow.slang": "void surface(inout Surface s, SurfaceContext ctx) { s.emissive = float3(0.1, 0.5, 0.9) * s.uv.y; }\n",
    "glow.shader.json": '{"mode": "hooks", "hooks": ["surface"]}',
    "haze.slang": "float3 fog(float3 color, float distance, float3 position, EnvContext env) { return lerp(color, float3(0.6, 0.5, 0.7), saturate(distance * 0.08)); }\n",
    "haze.shader.json": '{"mode": "hooks", "hooks": ["fog"]}',
    "dusk.slang": "float3 sky(float3 dir, EnvContext env) { return lerp(float3(0.8, 0.4, 0.2), float3(0.1, 0.1, 0.4), saturate(dir.y + 0.5)); }\n",
    "dusk.shader.json": '{"mode": "hooks", "hooks": ["sky"]}',
}


def run(*args, code=0):
    r = subprocess.run([str(a) for a in args], capture_output=True, text=True, encoding="utf8", timeout=600)
    assert r.returncode == code, f"{args}: exit {r.returncode}\n{r.stdout[-3000:]}{r.stderr[-3000:]}"
    return r


def make(folder, late, build):
    for name, text in {"dist/main.js": MAIN.replace("LATE", str(late)), **{f"Shaders/{n}": t for n, t in SHADERS.items()},
                       "project.haniya": json.dumps({"format": 2, "id": "7" * 32, "name": "Shaders", "entry": "dist/main.js", "build": build})}.items():
        (folder/name).parent.mkdir(parents=True, exist_ok=True)
        (folder/name).write_text(text, encoding="utf8")
    return folder


def mistakes(haniya, flags, d):
    """Compiled shaders are kept for the next run, and mistakes are told by runs that draw nothing, too."""
    project = make(d/"kept", 100, {"cache": str(d/"kept-cache")})
    material = """import { defineAsset, defineMaterial, defineSystem, defineTest, gen, MeshInstance, Transform } from "@haniya/engine";
defineMaterial("ore", { shader: "warm", uniforms: { UNIFORMS } });
defineAsset("lump", () => gen.box());
defineMaterial("later", { shader: "warm" });  // Nothing is drawn with it, so it may still get what it lacks.
defineSystem({ name: "mine", run(ctx) { if (ctx.tick === 0n) { const e = ctx.spawn(); ctx.add(e, Transform, {}); ctx.add(e, MeshInstance, { mesh: ctx.mesh("lump"), material: ctx.material("ore") }); } } });
defineTest("one", function* () { yield 1; });
"""
    (project/"dist/ore.test.js").write_text(material.replace("UNIFORMS", "heat: 2"), encoding="utf8")
    (project/"Shaders/warm.slang").write_text('#include "lib/heat.slang"\nvoid surface(inout Surface s, SurfaceContext ctx) { s.albedo.rgb *= heated(u.heat); }\n', encoding="utf8")
    (project/"Shaders/warm.shader.json").write_text('{"mode": "hooks", "hooks": ["surface"], "uniforms": {"heat": "float"}}', encoding="utf8")
    include = project/"Shaders/lib/heat.slang"
    include.write_text("float heated(float x) { return x; }\n", encoding="utf8")
    products = lambda: sum(1 for p in (d/"kept-cache").rglob("*") if p.is_file())
    test = lambda code=0: run(haniya, "test", *flags, project, code=code).stdout
    test()
    kept = products()
    test()
    assert kept > 8 and products() == kept, f"{kept} files in the cache became {products()}"
    include.write_text("float heated(float x) { return y; }\n", encoding="utf8")
    assert "lib/heat.slang:1" in test(1), "a mistake in an included file was hidden by what was kept"
    include.write_text("float heated(float x) { return x * x; }\n", encoding="utf8")
    test()
    assert products() > kept
    (project/"dist/ore.test.js").write_text(material.replace("UNIFORMS", ""), encoding="utf8")
    assert "missing required uniform 'heat'" in test(2)
    # One value for whatever has an input of that name.
    main = project/"dist/main.js"
    main.write_text(main.read_text(encoding="utf8").replace("ctx.setRenderSettings(", "ctx.setUniforms({ heat: 2 }); ctx.setRenderSettings("), encoding="utf8")
    test()
    (project/"dist/ore.test.js").unlink()

    def ask(ops):
        (d/"ask.json").write_text(json.dumps({"viewport": [64, 64], "ops": ops}), encoding="utf8")
        return run(haniya, "v2", *flags, project, d/"ask.json", code=1).stdout
    assert "1 left, 2 middle, 3 right" in ask([{"op": "input", "mouseDown": [0]}])
    capture = {"op": "capture", "path": str(d/"twice.png")}
    assert "is there already" in ask([{"op": "input", "mouseDown": ["right"]}, {"op": "step", "count": 1}, capture, capture])
    # Told to, it takes the place of the old one, also under a name that is not ASCII, and a failure leaves that as it is.
    old = b"not a picture"
    for name in ("twice.png", "图片.png"):
        (d/name).write_bytes(old)
        again = {**capture, "path": str(d/name), "overwrite": True}
        (d/(name + ".new")).mkdir()  # Where the new one is made, so that it cannot be.
        (d/(name + ".new")/"kept").touch()
        assert "cannot write" in ask([{"op": "step"}, again]) and (d/name).read_bytes() == old
        shutil.rmtree(d/(name + ".new"))
        (d/"ask.json").write_text(json.dumps({"viewport": [64, 64], "ops": [{"op": "step"}, again, again]}), encoding="utf8")
        run(haniya, "v2", *flags, project, d/"ask.json")
        assert (d/name).read_bytes().startswith(b"\x89PNG") and not (d/(name + ".new")).exists()


def main():
    flags = [a for a in sys.argv[1:] if a.startswith("--")]
    haniya, player, with_compiler = [a for a in sys.argv[1:] if not a.startswith("--")]
    with tempfile.TemporaryDirectory(prefix="haniya-shaders-") as folder:
        d = pathlib.Path(folder)

        def build(project, name):
            report = json.loads(run(haniya, "build", "--cache", d/"cache", "--out", d/name, project).stdout)["result"]
            assert report["ok"], report
            return d/name, report["released"]

        def picture(project, name, gpu, steps=3):
            (d/"request.json").write_text(json.dumps({"viewport": [320, 180], "ops": [{"op": "step", "count": steps}, {"op": "capture", "path": str(d/name)}]}), encoding="utf8")
            r = subprocess.run([haniya, "v2", *flags, "--gpu", str(gpu), str(project), str(d/"request.json")], capture_output=True, text=True, encoding="utf8", timeout=600)
            if r.returncode and gpu and "adapter" in r.stdout + r.stderr:
                return None, None
            assert not r.returncode, r.stdout + r.stderr
            answer = json.loads(r.stdout)["result"]
            assert not answer["results"][-1].get("fallbacks"), answer
            return (d/name).read_bytes(), answer["device"]

        project = make(d/"project", 100, {})
        release, about = build(project, "release")
        assert len(about["notes"]) == 1 and "defineShader" in about["notes"][0] and "weave" in about["notes"][0], about
        assert not (release/"Shaders").exists() and b"stripes" not in (release/"built/shaders.bin").read_bytes()
        devices = []
        for gpu in range(16):
            here, device = picture(project, f"project{gpu}.png", gpu)
            if not here:
                break
            there, _ = picture(release, f"release{gpu}.png", gpu)
            assert here == there, f"{device}: the release looks different"
            print("  same picture on", device)
            devices.append(device)
        assert gpu, "no graphics card"

        # In the player: all is there until something comes that no build has seen.
        data = ("--data", d/"data")
        run(player, "--hidden", "--ticks", "50", *data, release)
        # Software drivers keep the header of the cache alone.
        assert (d/"data/pipelines.bin").stat().st_size >= (32 if "llvmpipe" in devices[0] else 1000)
        failed = run(player, "--hidden", "--ticks", "110", *data, release, code=1)
        assert "shader.late" in failed.stderr and "build.shaderCompiler" in failed.stderr, failed.stderr
        run(player, "--server", "--ticks", "110", *data, release)
        refused = run(player, "--hidden", "--ticks", "5", *data, project, code=1)
        assert "haniya build" in refused.stderr, refused.stderr
        library = release/"built/shaders.bin"
        whole = library.read_bytes()
        library.write_bytes(whole[:-1] + b"?")
        assert "built/shaders.bin" in run(player, "--hidden", "--ticks", "5", *data, release, code=1).stderr
        library.unlink()
        assert "built/shaders.bin" in run(player, "--hidden", "--ticks", "5", *data, release, code=1).stderr

        # A game that writes shaders while it runs says so, and its player can compile.
        own = make(d/"own", 100, {"shaderCompiler": True})
        release, about = build(own, "own-release")
        assert not about["notes"], about
        run(with_compiler, "--hidden", "--ticks", "110", *data, release)
        packed = json.loads(run(haniya, "pack", "--cache", d/"cache", "--out", d/"pack", own).stdout)["result"]["released"]["package"]
        assert any("slang" in p.name for p in (d/"pack").iterdir()) and packed["start"]["firstPictureMs"] > 0, packed
        run(haniya, "pack", "--cache", d/"cache", "--out", d/"small", project)
        assert not any("slang" in p.name for p in (d/"small").rglob("*"))
        mistakes(haniya, flags, d)
    print("V2Shaders: all passed")


if __name__ == "__main__":
    main()
