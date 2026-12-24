"""M3-D: what shaders draw once in a build looks as they do in every frame: textures, surfaces with and without a mesh, skies with their light and
colour tables. What an image cannot hold is an error at its line, exported models carry the images, and a release draws nothing again."""
import json
import pathlib
import subprocess
import sys
import tempfile

from Pictures import Picture

HEAD = """import { bake, defineAsset, defineMaterial, defineScene, defineShader, defineSky, defineSystem, gen, Quat } from "@haniya/engine";
const live = %s;
const drawn = (width, height, pixel, more) => gen.image({ width, height, ...more,
  pixels: new Uint8Array(Array.from({ length: width * height }, (_, i) => pixel(i %% width, Math.floor(i / width))).flat()) });
"""
STAGE = """
defineSystem({ name: "stage", run(ctx) { if (ctx.tick === 0n) { ctx.setRenderSettings({ antialias: {} }); start(ctx); } } });
"""
CAMERA = 'scene.add("camera", { lens: { fovY: 0.9 }, position: [0, 0, 5] });'
SUN = 'scene.add("sun", { light: { kind: "directional", intensity: 3 }, rotation: Quat.fromEuler(-0.7, 0.5, 0) });'
WAVES = """
float waves(float2 uv) { return sin(uv.x * 12.566) * cos(uv.y * 12.566); }
void surface(inout Surface s, SurfaceContext ctx) {
    float h = waves(s.uv);
    s.albedo.rgb *= lerp(float3(0.8, 0.25, 0.1), float3(0.1, 0.4, 0.7), h * 0.5 + 0.5);
    s.roughness = 0.35 + 0.3 * h;
    s.metallic = s.uv.x > 0.5 ? 1.0 : 0.0;
    s.occlusion = 0.8;
    s.emissive = float3(0.0, 0.0, 0.2) * saturate(h);
    s.normal = bentNormal(s, normalize(float3(-cos(s.uv.x * 12.566) * cos(s.uv.y * 12.566) * 0.5, -sin(s.uv.x * 12.566) * sin(s.uv.y * 12.566) * 0.5, 1)));
}"""


class Bench:
    def __init__(self, haniya, player, flags, root):
        self.haniya, self.player, self.flags, self.root = haniya, player, flags, root

    def project(self, name, main, shaders=()):
        folder = self.root/name
        for file, text in {"dist/main.js": main, **{f"Shaders/{n}": t for n, t in dict(shaders).items()},
                           "project.haniya": json.dumps({"format": 2, "id": "8" * 32, "name": name, "entry": "dist/main.js"})}.items():
            (folder/file).parent.mkdir(parents=True, exist_ok=True)
            (folder/file).write_text(text, encoding="utf8")
        return folder

    def call(self, *args):
        r = subprocess.run([str(a) for a in args], capture_output=True, text=True, encoding="utf8", timeout=600)
        return r.returncode, json.loads(r.stdout), r.stderr

    def ask(self, project, ops):
        (self.root/"request.json").write_text(json.dumps({"viewport": [480, 270], "ops": ops}), encoding="utf8")
        return self.call(self.haniya, "v2", *self.flags, project, self.root/"request.json")

    def picture(self, project):
        out = self.root/f"{len(list(self.root.glob('*.png')))}.png"
        code, answer, errors = self.ask(project, [{"op": "step", "count": 3}, {"op": "capture", "path": str(out)}])
        assert code == 0, (project, answer, errors)
        picture = Picture(out)
        n = picture.channels
        return [[tuple(row[i:i + 3]) for i in range(0, len(row), n)] for row in picture.rows]

    def error(self, name, main, *parts, shaders=()):
        code, answer, _ = self.ask(self.project(name, main, shaders), [{"op": "step"}])
        assert code != 0 and all(p in answer["error"] for p in parts), (name, parts, answer)


def differences(a, b, left=0):
    return sorted(abs(x - y) for one, other in zip(a, b) for p, q in zip(one[left:], other[left:]) for x, y in zip(p, q))


def near(a, b, mean, most, what, left=0):
    d = differences(a, b, left)
    average, high = sum(d) / len(d), d[int(len(d) * 0.995)]
    assert len({p for row in a for p in row}) > 100, f"{what}: the picture shows nothing"
    assert average <= mean and high <= most, f"{what}: mean {average:.2f}, 99.5% {high}"
    print(f"{what}: mean {average:.2f}, 99.5% below {high}")


def main():
    flags = [a for a in sys.argv[1:] if a.startswith("--")]
    haniya, player = [a for a in sys.argv[1:] if not a.startswith("--")]
    with tempfile.TemporaryDirectory(prefix="haniya-bake-") as folder:
        b = Bench(haniya, player, flags, pathlib.Path(folder))

        def both(name, body, mean, most, shaders=()):
            pictures = [b.picture(b.project(f"{name}-{live}", HEAD % live + body + STAGE, shaders)) for live in ("true", "false")]
            near(*pictures, mean, most, name)
            return pictures[1]

        shapes = 'const plate = defineAsset("plate", () => gen.plane({ width: 2.2, depth: 2.2 })), ball = defineAsset("ball", () => gen.sphere({ radius: 1, segments: 64, rings: 32 }));\n'
        things = f"""defineScene("start", (scene) => {{
  scene.add("plate", {{ mesh: plate, material, position: [-1.3, 0, 0], rotation: Quat.fromEuler(0.9, 0.3, 0.2) }});
  scene.add("ball", {{ mesh: ball, material, position: [1.4, 0, 0] }});
  {CAMERA} {SUN}
}});\n"""
        waves = shapes + f"""const waves = defineShader({{ name: "waves", hooks: ["surface"], code: `{WAVES}` }});
const from = {{ baseColor: [0.9, 1, 0.8, 1], doubleSided: true }};
const material = defineMaterial("waves", live ? {{ ...from, shader: waves }} : bake.material({{ ...from, shader: waves, width: 512, height: 512 }}));
""" + things + "function start() {}\n"
        baked = both("surface", waves, 1.0, 12)

        # Light brighter than white, and a coat with a normal of its own.
        both("bright and coated", waves.replace("s.emissive = float3(0.0, 0.0, 0.2) * saturate(h);", """s.emissive = float3(0.5, 3.0, 4.0) * smoothstep(0.7, 0.9, h);
    s.clearcoat = saturate(h * 2.0); s.clearcoatRoughness = 0.2; s.clearcoatNormal = bentNormal(s, normalize(float3(0.3 * h, 0.0, 1.0)));""")
             .replace("const from = {", "const from = { clearcoat: 1,").replace("height: 512 }))", 'height: 512, maps: ["baseColor", "normal", "orm", "emissive", "clearcoat", "clearcoatNormal"] }))'), 1.0, 12)

        # Cloth, brushed metal and thin films, set by a file that the shader includes, on a material that has nothing of the kind itself.
        layers = {"layered.shader.json": '{"hooks": ["surface"]}', "layered.slang": '#include "lib/layers.slang"\nvoid surface(inout Surface s, SurfaceContext ctx) { layer(s, s.uv.x * 3.0); }\n',
                  "lib/layers.slang": """void layer(inout Surface s, float x) {
    if (x < 1.0) { s.sheen = float3(0.9, 0.3, 0.1) * s.uv.y; s.sheenRoughness = 0.3 + 0.5 * s.uv.y; s.albedo.rgb *= 0.2; }
    else if (x < 2.0) { s.metallic = 1.0; s.roughness = 0.35; s.anisotropy = 0.8 * s.uv.y; s.anisotropyDirection = bentNormal(s, float3(0.6, 0.8, 0.0)); }
    else { s.metallic = 1.0; s.roughness = 0.4; s.iridescence = 1.0; s.iridescenceThickness = 100.0 + 500.0 * s.uv.y; }
}"""}
        layered = shapes + """const from = { baseColor: [0.6, 0.6, 0.6, 1], iridescenceThickness: [100, 600] };
const material = defineMaterial("layered", live ? { ...from, shader: "layered" } : bake.material({ ...from, shader: "layered", width: 512, height: 512, maps: ["baseColor", "orm", "sheen", "anisotropy", "iridescence"] }));
""" + things + "function start() {}\n"
        both("layered", layered, 1.0, 14, layers)
        b.error("film too thick", HEAD % "false" + STAGE + layered.replace("[100, 600]", "[100, 300]"), "makes a film of", "iridescenceThickness: [100, 300]", shaders=layers)
        b.error("no such field", HEAD % "false" + STAGE + layered.replace(', "sheen", ', ", "), "sheen", shaders=layers)
        b.error("image in the way", HEAD % "false" + STAGE + layered.replace('from, shader: "layered", w', 'from, sheenColorTexture: drawn(4, 4, () => [255, 0, 0, 255]), shader: "layered", w'),
                    "sheenColorTexture would be replaced", shaders=layers)
        both("other images stay", waves.replace("const from = {", "const spots = defineAsset('spots', () => drawn(8, 8, (x, y) => [255, 255, 255, (x ^ y) & 1 ? 255 : 0]));\nconst from = { sheenColor: [0.4, 0.4, 0.9], sheenRoughnessTexture: spots, specularTexture: spots,"), 1.0, 12)

        # Colours by position, on the mesh that wears them.
        both("on a mesh", shapes + f"""const cells = defineShader({{ name: "cells", hooks: ["surface"], code: `void surface(inout Surface s, SurfaceContext ctx) {{
  s.albedo.rgb = 0.5 + 0.4 * sin(s.position * 5.0) * abs(s.normal.zxy + 0.2); s.roughness = 0.6; }}` }});
const wearing = (name, mesh) => defineMaterial(name, live ? {{ shader: cells }} : bake.material({{ shader: cells, width: 512, height: 512, mesh }}));
const a = wearing("a", plate), c = wearing("c", ball);
defineScene("start", (scene) => {{ scene.add("group", {{ position: [0, 0, 0] }}); scene.add("ball", {{ mesh: ball, material: c }}); {CAMERA} {SUN} }});
function start() {{}}
""", 1.0, 12)

        # A pass as a texture: files, uniforms and other content as its input.
        shaders = {"rings.shader.json": '{"mode": "pass", "uniforms": {"count": "float"}, "textures": ["under"]}', "lib/pick.slang": "float ring(float d) { return 0.5 + 0.5 * cos(d); }\n",
                   "rings.slang": '#include "lib/pick.slang"\nfloat4 effect(float2 uv) { return float4(sample_under(uv).rgb * ring(length(uv - 0.5) * u.count), 1); }\n'}
        both("texture", """const under = defineAsset("under", () => drawn(64, 64, (x, y) => [x * 4, y * 4, 128, 255]));
const rings = live ? null : defineAsset("rings", bake.texture({ shader: "rings", width: 256, height: 256, uniforms: { count: 40 }, textures: { under } }));
function start(ctx) {
  const texture = live ? ctx.renderTexture({ width: 256, height: 256, shader: "rings", uniforms: { count: 40 }, textures: { under: ctx.texture(under) }, srgb: true }) : ctx.texture(rings);
  const camera = ctx.spawn(); ctx.add(camera, Transform, { position: [0, 0, 2.2] }); ctx.add(camera, Lens, { fovY: 0.9 });
  const it = ctx.spawn(); ctx.add(it, Transform, {}); ctx.add(it, MeshInstance, { mesh: ctx.createMesh(geometry.box({ width: 1.6, height: 1.6, depth: 1.6 })), material: ctx.createMaterial({ baseTexture: texture, unlit: true }) });
}
import { geometry, Lens, MeshInstance, Transform } from "@haniya/engine";
""", 0.6, 6, shaders)

        # Skies: a shader, the engine's own, and what a panorama shows where.
        mirror = shapes + """const material = defineMaterial("mirror", { metallic: 1, roughness: 0.3 }), chalk = defineMaterial("chalk", { roughness: 1 });
""" + things.replace('mesh: plate, material', 'mesh: ball, material: chalk').replace(SUN, "")
        dusk = """const dusk = defineShader({ name: "dusk", hooks: ["sky"], code: `float3 sky(float3 dir, EnvContext env) {
  return lerp(float3(1.6, 0.5, 0.2), float3(0.1, 0.2, 0.7), saturate(dir.y * 0.5 + 0.5)) + float3(0, 1.5, 0) * pow(saturate(dir.x), 8.0) + float3(2, 0, 2) * pow(saturate(dir.z), 8.0); }` });
"""
        plain = "fog: { enabled: false }, bloom: { enabled: false }"
        both("sky", mirror + dusk + f"""const baked = live || defineSky("dusk", {{ shader: dusk, size: 256 }});
function start(ctx) {{ ctx.setAtmosphere({{ {plain}, sky: live ? {{ shader: dusk }} : {{ baked }} }}); }}
""", 1.2, 8)
        both("a cube as the sky", mirror + dusk + f"""defineSky("dusk", {{ shader: dusk, size: 256 }});
function start(ctx) {{ ctx.setAtmosphere({{ {plain}, sky: live ? {{ texture: ctx.texture("dusk/sky") }} : {{ baked: "dusk" }} }}); }}
""", 1.2, 8)
        look = 'mode: "rayleighMie", sunDirection: [0.4, 0.5, 0.6], sunColor: [1, 0.9, 0.7]'
        both("the engine's sky", mirror + f"""const baked = live || defineSky("day", {{ {look} }});
function start(ctx) {{ ctx.setAtmosphere({{ {plain}, sky: live ? {{ {look}, sunIntensity: 1 }} : {{ baked: "day" }} }}); }}
""", 1.5, 10)
        # Red to the left of the middle, green to the right, blue above.
        code = HEAD % "false" + mirror.replace(CAMERA, CAMERA) + f"""const around = defineAsset("around", () => drawn(256, 128, (x, y) => y < 40 ? [0, 0, 255, 255] : x < 128 ? [255, 0, 0, 255] : [0, 255, 0, 255]));
const baked = defineSky("around", {{ panorama: around, size: 128 }});
function start(ctx) {{ ctx.setAtmosphere({{ {plain}, toneMap: "none", sky: {{ baked }} }}); }}
"""
        seen = b.picture(b.project("panorama", code + STAGE))
        left, right = seen[135][3], seen[135][-4]
        assert left[0] > 200 > 60 > left[1] and right[1] > 200 > 60 > right[0], (left, right)

        both("grade", mirror + dusk + f"""const film = defineShader({{ name: "film", mode: "pass", uniforms: {{ warm: "float" }}, code: `float4 effect(float2 uv) {{
  float3 c = source(uv).rgb; return float4(lerp(c, c * c * (3 - 2 * c), 0.8) * float3(1, 0.95, 1 - u.warm), 1); }}` }});
const table = live || defineAsset("film", bake.grade({{ shader: film, uniforms: {{ warm: 0.3 }} }}));
function start(ctx) {{
  ctx.setAtmosphere({{ {plain}, sky: {{ shader: dusk }}, lut: live ? {{}} : {{ baked: ctx.texture(table) }} }});
  if (live) ctx.setRenderPipeline({{ passes: [{{ name: "film", shader: "film", uniforms: {{ warm: 0.3 }}, slot: "afterPost" }}] }});
}}
""", 0.7, 3)

        # Green of a normal map points up in the picture: light from above meets a normal that leans up.
        light = {}
        for lean in (178, 78):
            code = HEAD % "false" + shapes + f"""const leaning = defineAsset("leaning", () => drawn(4, 4, () => [128, {lean}, 235, 255], {{ usage: "normal" }}));
const wall = defineAsset("wall", () => gen.box({{ width: 9, height: 9, depth: 1 }}));
const material = defineMaterial("lean", {{ roughness: 1, normalTexture: leaning }});
defineScene("start", (scene) => {{
  scene.add("wall", {{ mesh: wall, material, position: [0, 0, -2] }});
  scene.add("sun", {{ light: {{ kind: "directional", intensity: 0.5 }}, rotation: Quat.fromEuler(-0.8, 0, 0) }}); {CAMERA}
}});
function start() {{}}
"""
            light[lean] = b.picture(b.project(f"lean{lean}", code + STAGE))[135][240][1]
        assert light[178] > light[78] + 30, light

        # What an image cannot hold is said where it is written.
        def surface(code, more="", first=shapes):
            return HEAD % "false" + first + f"""const it = defineShader({{ name: "it", hooks: ["surface"], code: `{code}` }});
defineMaterial("m", bake.material({{ shader: it, width: 64, height: 64{more} }}));\nfunction start() {{}}\n""" + STAGE
        by_place = "void surface(inout Surface s, SurfaceContext ctx) { s.albedo.rgb = frac(s.position); }"
        b.error("time", surface("void surface(inout Surface s, SurfaceContext ctx) {\n s.albedo.rgb = passTime(); }"), "line 2: passTime: a baked image has no time")
        b.error("eye", surface("void surface(inout Surface s, SurfaceContext ctx) { s.albedo.rgb = ctx.viewDir; }"), "viewDir", "SurfaceContext has material and frontFace")
        b.error("place", surface(by_place), "give mesh")
        b.error("shared", surface(by_place, ", mesh: box", shapes + 'const box = defineAsset("box", () => gen.box());\n'), "allowSharedUv")
        b.error("moves", HEAD % "false" + 'defineShader({ name: "both", hooks: ["surface", "vertex"], code: "void surface(inout Surface s, SurfaceContext c) {} void vertex(inout Vertex v, VertexContext c) {}" });\n'
                'defineMaterial("m", bake.material({ shader: "both", width: 4, height: 4 }));\nfunction start() {}\n' + STAGE, "other hooks")
        b.error("neighbours", HEAD % "false" + 'defineShader({ name: "blur", mode: "pass", code: "float4 effect(float2 uv) { return source(uv + 0.1); }" });\ndefineAsset("t", bake.grade({ shader: "blur" }));\nfunction start() {}\n' + STAGE,
                "other places of the picture")
        b.error("late", HEAD % "false" + 'function start() { bake.texture({ shader: "x", width: 4, height: 4 }); }\n' + STAGE, "ctx.renderTexture")
        b.error("name", HEAD % "false" + 'defineAsset("t", bake.texture({ shader: "nowhere", width: 4, height: 4 }));\nfunction start() {}\n' + STAGE, "Shaders/nowhere.slang")

        # A release holds the images: nothing is drawn or compiled for them again, and a changed shader draws them again.
        project = b.root/"surface-false"
        def build(target=None):
            code, answer, errors = b.call(haniya, "build", "--cache", b.root/"cache", *(["--out", target] if target else []), project)
            assert code == 0 and answer["result"]["ok"], (answer, errors)
            return answer["result"]
        first = build(b.root/"release")
        near(b.picture(b.root/"release"), baked, 0.01, 1, "release")
        r = subprocess.run([player, "--startup", "--data", str(b.root/"data"), str(b.root/"release")], capture_output=True, text=True, encoding="utf8", timeout=600)
        assert r.returncode == 0 and r.stdout, (r.returncode, r.stdout, r.stderr)
        assert json.loads(r.stdout.splitlines()[-1])["content"]["evaluated"] == [0, 0, 0], r.stdout
        again = build()
        assert again["count"]["built"] == 0, again
        source = (project/"dist/main.js")
        source.write_text(source.read_text(encoding="utf8").replace("0.8, 0.25, 0.1", "0.1, 0.8, 0.1"), encoding="utf8")
        assert build()["count"]["built"] >= 2, "the changed shader was not drawn again"
        changed = differences(b.picture(project), baked)
        assert sum(changed) / len(changed) > 3

        # A model wears the images in other programs too, and here it looks as before.
        glb = b.root/"loaded"/"Models"/"ball.glb"
        glb.parent.mkdir(parents=True)
        (b.root/"edit.json").write_text(json.dumps({"op": "export", "object": "start", "member": "ball", "file": str(glb)}), encoding="utf8")
        before = b.picture(project)
        code, answer, errors = b.call(haniya, "edit", project, b.root/"edit.json")
        assert code == 0 and not answer["result"]["results"][0].get("losses"), (answer, errors)
        worn = b.project("loaded", HEAD % "false" + f"""import {{ asset }} from "@haniya/engine";
const plate = defineAsset("plate", () => gen.plane({{ width: 2.2, depth: 2.2 }})), it = defineAsset("it", asset.model("Models/ball.glb"));
defineScene("start", (scene) => {{ scene.add("ball", {{ model: it, position: [1.4, 0, 0] }}); {CAMERA} {SUN} }});\nfunction start() {{}}\n""" + STAGE)
        near(b.picture(worn), before, 0.6, 6, "the exported model", left=260)
    print("bake passed")


if __name__ == "__main__":
    main()
