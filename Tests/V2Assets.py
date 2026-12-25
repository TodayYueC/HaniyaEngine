"""M2-E through the real renderer: every asset format used from TypeScript, files that change format
without a change of code, and a model that looks the same whether a script or a .glb made it."""
import json
import math
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile

from Pictures import Picture, close

PROJECT = {"format": 2, "id": "88888888888888888888888888888888", "name": "Assets", "entry": "dist/main.js",
           "limits": {"resourceMemoryMiB": 2048}}

BARE = """
import { asset, defineAsset, defineScene, defineSystem } from "@haniya/engine";
const tree = defineAsset("tree", () => asset.model("Models/surface.glb"));
defineScene("s", s => { s.add("tree", { model: tree }); s.add("camera", { lens: {}, position: [0, 0, 5] }); });
defineSystem({ name: "b.main", run(ctx) {
  const { meshes, materials } = ctx.model(tree);
  ctx.metric("parts", meshes.length); ctx.metric("bare", materials.filter(m => m.key.includes("withoutUv")).length);
} });
"""

FORMATS = """
import { asset, defineSystem, geometry, CanvasTexture, Transform, MeshInstance, Lens } from "@haniya/engine";
const names = ["png", "jpg", "bmp", "tga", "gif", "hdr"];
const pictures = names.map((ext) => asset.texture(`Art/wall.${ext}`, { filter: "nearest", wrap: "clamp" }));
const ground = asset.texture("Art/wall.8k");
const any = asset.texture("Art/any", { filter: "nearest" });
if (asset.texture("Art/any", { filter: "nearest" }) !== any) throw new Error("the same file twice must give one node");
const house = asset.model("Models/house.obj");
asset.font("Fonts/both.ttc", { key: "han", face: 1 });
const sounds = ["wav", "ogg", "mp3", "flac"].map((ext) => asset.sound(`Sounds/spark.${ext}`));
defineSystem({ name: "a.main", reads: [], writes: [Transform, MeshInstance, Lens], run(ctx) {
  if (ctx.tick !== 0n) return;
  const cam = ctx.spawn(); ctx.setTransform(cam, { position: [0, 0, 10] }); ctx.add(cam, Lens, { orthographic: true, height: 8 });
  const quad = ctx.createMesh(geometry.panel({ width: 1.2, height: 1 }));
  const show = (texture, x, y) => { const e = ctx.spawn(); ctx.setTransform(e, { position: [x, y, 0] });
    ctx.add(e, MeshInstance, { mesh: quad, materials: [ctx.createMaterial({ unlit: true, alpha: "blend", baseTexture: texture })] }); };
  pictures.forEach((picture, i) => show(ctx.texture(picture), -3.5 + i * 1.4, 3));
  show(ctx.texture(ground), -3.5, 1.5);
  show(ctx.texture(any), -2.1, 1.5);
  const sign = new CanvasTexture(240, 200);
  sign.fillStyle = "#ff0000"; sign.font = "han"; sign.fontSize = 100; sign.textAlign = "center"; sign.textBaseline = "middle";
  sign.fillText("\\u6cc9\\u6c34", 120, 100);
  ctx.metric("missing", sign.measureText("\\u6cc9\\u6c34").missing);
  show(ctx.createTexture(sign), -0.7, 1.5);
  const made = ctx.spawnModel(house, { position: [0, -2, 0], member: "house" });
  ctx.metric("nodes", made.nodes.length);
  ctx.metric("named", made.named.wall === undefined ? 0 : 1);
  ctx.metric("slots", ctx.model(house).materials.length);
  sounds.forEach((sound) => ctx.playSound(sound, { gain: 0.5 }));
} });
"""

# The same numbers as a script and as a file.
SIDE = 24


def surface():
    positions, normals, uvs, indices = [], [], [], []
    for y in range(SIDE + 1):
        for x in range(SIDE + 1):
            u, v = x / SIDE, y / SIDE
            slope = 0.5 * math.cos(u * 6)
            positions += [u * 2 - 1, v * 2 - 1, math.sin(u * 6) / 6]
            normals += [-slope / 2 / math.hypot(slope / 2, 1), 0, 1 / math.hypot(slope / 2, 1)]
            uvs += [u * 2, v * 2]
    for y in range(SIDE):
        for x in range(SIDE):
            a = y * (SIDE + 1) + x
            indices += [a, a + 1, a + SIDE + 2, a, a + SIDE + 2, a + SIDE + 1]
    single = lambda values: list(struct.unpack(f"<{len(values)}f", struct.pack(f"<{len(values)}f", *values)))
    return single(positions), single(normals), single(uvs), indices


SPIN = [0, math.sin(0.3), 0, math.cos(0.3)]
MODEL = f"""
const nodes = [{{ position: [-1.25, 0.5, 0], rotation: {json.dumps(SPIN)}, scale: [1, 1.5, 1], parent: -1, material: 0 }},
               {{ position: [2.5, 0, 0], rotation: [0, 0, 0, 1], scale: [-0.5, 0.5, 0.5], parent: 0, material: 1 }}];
"""
LOOK = """
import { asset, defineSystem, defineAsset, gen, Transform, MeshInstance, Lens, Light, Mat4, Box3 } from "@haniya/engine";
import { data, nodes } from "./data.js";
const wall = asset.texture("Art/wall.png", { filter: "nearest", wrap: "mirror" });
const flat = asset.texture("Art/wall.bmp", { usage: "data", filter: "nearest", wrap: "mirror" });
const file = asset.model("Models/surface.glb");
const near = (a, b) => a.every((v, i) => Math.abs(v - b[i]) < 1e-5);
defineSystem({ name: "l.main", reads: [MeshInstance], writes: [Transform, MeshInstance, Lens, Light], run(ctx) {
  if (ctx.tick === 0n) { ctx.setRenderSettings({ levelOfDetail: 0 });  // The models themselves are compared.
    const cam = ctx.spawn(); ctx.setTransform(cam, { position: [0, 0, 6] }); ctx.add(cam, Lens, { fovY: 0.8 });
    const sun = ctx.spawn(); ctx.setTransform(sun, { rotation: [-0.35, 0.2, 0, Math.sqrt(1 - 0.35 * 0.35 - 0.04)] }); ctx.add(sun, Light, { kind: "directional", intensity: 3, castShadows: true });
  }
  const imported = ctx.action("imported") > 0;
  if (ctx.tick !== 0n && !(imported && ctx.tick === 1n)) return;
  if (imported) {
    ctx.query([MeshInstance], (q) => ctx.destroy(q.entities[0]));  // Its child goes with it.
    ctx.spawnModel(file, { position: [0, 0.25, 0] });
    return;
  }
  const mesh = ctx.createMesh(data);
  const materials = [
    ctx.createMaterial({ baseTexture: ctx.texture(wall), roughness: 0.35, metallic: 0.5, clearcoat: 0.5, clearcoatRoughness: 0.1 }),
    ctx.createMaterial({ baseColor: [1, 0.5, 0.25, 1], roughness: 1, metallic: 1, doubleSided: true, metallicRoughnessTexture: { texture: ctx.texture(flat), scale: [2, 1], offset: [0.25, 0] }, emissive: [0.1, 0, 0.2] })];
  const shown = ctx.spawn(); ctx.setTransform(shown, { position: [0, 0.25, 0] });
  const made = [], worlds = [];
  const points = [];
  for (const node of nodes) {
    const e = ctx.spawn(); ctx.setTransform(e, node); ctx.setParent(e, node.parent < 0 ? shown : made[node.parent]);
    ctx.add(e, MeshInstance, { mesh, materials: [materials[node.material]] });
    const local = Mat4.compose(node.position, node.rotation, node.scale);
    const world = node.parent < 0 ? local : Mat4.multiply(worlds[node.parent], local);
    made.push(e); worlds.push(world);
    for (let i = 0; i < data.positions.length; i += 3) points.push(Mat4.transformPoint(world, [data.positions[i], data.positions[i + 1], data.positions[i + 2]]));
  }
  const box = Box3.fromPoints(points), bounds = ctx.model(file).bounds;
  ctx.metric("bounds", near(bounds.min, box.min) && near(bounds.max, box.max) ? 1 : 0);
} });
"""


def glb(wall, flat, bare=False):
    """bare: the first mesh has a second part with the same material and no texture coordinates."""
    positions, normals, uvs, indices = surface()
    parts = [struct.pack(f"<{len(v)}f", *v) for v in (positions, normals, uvs)] + [struct.pack(f"<{len(indices)}I", *indices), wall, flat]
    views, blob = [], b""
    for part in parts:
        views.append({"buffer": 0, "byteOffset": len(blob), "byteLength": len(part)})
        blob += part + b"\0" * (-len(part) % 4)
    count = len(positions) // 3
    doc = {"asset": {"version": "2.0"}, "buffers": [{"byteLength": len(blob)}], "bufferViews": views,
           "extensionsUsed": ["KHR_texture_transform", "KHR_materials_clearcoat"],
           "accessors": [{"bufferView": 0, "componentType": 5126, "count": count, "type": "VEC3"},
                         {"bufferView": 1, "componentType": 5126, "count": count, "type": "VEC3"},
                         {"bufferView": 2, "componentType": 5126, "count": count, "type": "VEC2"},
                         {"bufferView": 3, "componentType": 5125, "count": len(indices), "type": "SCALAR"}],
           "samplers": [{"wrapS": 33648, "wrapT": 33648, "magFilter": 9728, "minFilter": 9728}],
           "images": [{"bufferView": 4, "mimeType": "image/png"}, {"bufferView": 5}],
           "textures": [{"source": 0, "sampler": 0}, {"source": 1, "sampler": 0}],
           "materials": [{"pbrMetallicRoughness": {"baseColorTexture": {"index": 0}, "roughnessFactor": 0.35, "metallicFactor": 0.5},
                          "extensions": {"KHR_materials_clearcoat": {"clearcoatFactor": 0.5, "clearcoatRoughnessFactor": 0.1}}},
                         {"doubleSided": True, "emissiveFactor": [0.1, 0, 0.2], "pbrMetallicRoughness": {"baseColorFactor": [1, 0.5, 0.25, 1],
                          "metallicRoughnessTexture": {"index": 1, "extensions": {"KHR_texture_transform": {"scale": [2, 1], "offset": [0.25, 0]}}}}}],
           "meshes": [{"primitives": [{"attributes": {"POSITION": 0, "NORMAL": 1, "TEXCOORD_0": 2}, "indices": 3, "material": m}]} for m in (0, 1)],
           "nodes": [{"mesh": 0, "translation": [-1.25, 0.5, 0], "rotation": SPIN, "scale": [1, 1.5, 1], "children": [1]},
                     {"mesh": 1, "translation": [2.5, 0, 0], "scale": [-0.5, 0.5, 0.5]}],
           "scenes": [{"nodes": [0]}]}
    if bare:
        doc["materials"][0]["name"] = "bark"
        doc["meshes"][0]["name"] = "tree"
        doc["meshes"][0]["primitives"].append({"attributes": {"POSITION": 0, "NORMAL": 1}, "indices": 3, "material": 0})
    text = json.dumps(doc).encode()
    text += b" " * (-len(text) % 4)
    return struct.pack("<4sIIII", b"glTF", 2, 28 + len(text) + len(blob), len(text), 0x4E4F534A) + text + struct.pack("<II", len(blob), 0x004E4942) + blob


def collection(*fonts):
    """A .ttc or .otc: the fonts one after another with their table offsets moved."""
    head = struct.pack(">4sII", b"ttcf", 0x00010000, len(fonts))
    at, starts, body = 12 + 4 * len(fonts), [], b""
    for font in fonts:
        moved = bytearray(font)
        for i in range(struct.unpack(">H", font[4:6])[0]):
            field = 12 + i * 16 + 8
            moved[field:field + 4] = struct.pack(">I", struct.unpack(">I", font[field:field + 4])[0] + at)
        starts.append(at)
        body += moved + b"\0" * (-len(moved) % 4)
        at += len(moved) + -len(moved) % 4
    return head + struct.pack(f">{len(fonts)}I", *starts) + body


def main():
    flags = [a for a in sys.argv[1:] if a.startswith("--")]
    haniya, writer, sans, han, repo, *keep = [a for a in sys.argv[1:] if not a.startswith("--")]
    repo = Path(repo)
    with tempfile.TemporaryDirectory(prefix="haniya-assets-") as td:
        root = Path(td)
        for name in ("dist", "Art", "Models", "Fonts", "Sounds"):
            (root / name).mkdir()
        subprocess.run([writer, "--write", str(root / "Art")], check=True, timeout=60)
        shutil.copy(root / "Art/wall.png", root / "Art/any.png")
        (root / "Fonts/both.ttc").write_bytes(collection(Path(sans).read_bytes(), Path(han).read_bytes()))
        shutil.copy(repo / "Samples/Sounds/spark.wav", root / "Sounds")
        for ext in ("ogg", "mp3", "flac"):
            shutil.copy(repo / f"Tests/Fixtures/spark.{ext}", root / "Sounds")
        (root / "Models/house.mtl").write_text("newmtl brick\nillum 0\nKd 1 1 1\nmap_Kd ../Art/wall.gif\nnewmtl wire\nillum 0\nKd 0 1 0\n")
        (root / "Models/house.obj").write_text(
            "mtllib house.mtl\no wall\nv -1 0 0\nv 1 0 0\nv 1 2 0\nv 0 1 0\nv -1 2 0\nvt 0 0\nvt 1 0\nvt 1 1\nvt .5 .5\nvt 0 1\n"
            "usemtl brick\nf 1/1 2/2 3/3 4/4 5/5\nusemtl wire\nv 1.5 0 0\nv 1.5 2 0\nl 6 7\n")
        (root / "Models/surface.glb").write_bytes(glb((root / "Art/wall.png").read_bytes(), (root / "Art/wall.bmp").read_bytes()))
        (root / "project.haniya").write_text(json.dumps(PROJECT), encoding="utf8")

        def run(code, ops):
            (root / "dist/main.js").write_text(code, encoding="utf8")
            request = root / "request.json"
            request.write_text(json.dumps({"viewport": [640, 512], "ops": ops}), encoding="utf8")
            done = subprocess.run([haniya, "v2", *flags, str(root), str(request)], capture_output=True, text=True, encoding="utf8", timeout=120)
            return done, json.loads(done.stdout)["result"]["results"] if done.returncode == 0 else None

        step = {"op": "step"}
        images = [root / f"{name}.png" for name in ("formats", "script", "file")]
        done, out = run(FORMATS, [step, {"op": "audio"}, {"op": "describe"}, step, {"op": "capture", "path": str(images[0])}])
        assert done.returncode == 0, done.stdout[-3000:] + done.stderr[-3000:]
        picture = Picture(images[0])
        if keep:
            shutil.copy(images[0], Path(keep[0]) / "assets-formats.png")

        def world(x, y):  # 64 pixels per unit, centre at 320, 256.
            return picture.rgb(round(320 + x * 64), round(256 - y * 64))

        corners = [(-0.3, 0.25, (255, 0, 0)), (0.3, 0.25, (0, 255, 0)), (-0.3, -0.25, (0, 0, 255)), (0.3, -0.25, (255, 255, 255))]
        places = [(-3.5 + i * 1.4, 3) for i in range(5)] + [(-2.1, 1.5)]
        for i, (x, y) in enumerate(places):
            for dx, dy, color in corners:
                assert close(world(x + dx, y + dy), color, 12), (i, dx, dy, world(x + dx, y + dy))
        # HDR: 6.5 is white and 0.25 linear is 137 in sRGB.
        assert close(world(3.2, 3.25), (255, 137, 137), 4), world(3.2, 3.25)
        assert abs(world(-3.5, 1.9)[0] - 25) < 12 and abs(world(-3.5, 1.1)[0] - 230) < 12, (world(-3.5, 1.9), world(-3.5, 1.1))
        red = sum(1 for x in range(237, 314) for y in range(128, 192) if close(picture.rgb(x, y), (255, 0, 0), 40))
        assert 120 < red < 2000, red  # Two characters, 32 pixels high.
        # The OBJ: a notch in the wall, its picture, and a line with its own material.
        assert close(world(-0.8, -0.3), (255, 0, 0), 8) and close(world(0.8, -1.8), (255, 255, 255), 8), (world(-0.8, -0.3), world(0.8, -1.8))
        assert close(world(0, -0.4), world(0, 0.8), 2), "the concave notch must be open"
        assert any(close(picture.rgb(x, 320), (0, 255, 0), 8) for x in range(413, 420)), "no line"
        metrics = out[0]["metrics"]
        assert metrics["missing"] == 0 and metrics["named"] == 1 and metrics["slots"] == 2, metrics
        assert [cue["cue"] for cue in out[1]["cues"]] == [f"Sounds/spark.{ext}" for ext in ("wav", "ogg", "mp3", "flac")], out[1]
        assert set(out[2]["assetFormats"]["image"]) >= {"png", "jpeg", "bmp", "tga", "gif", "hdr"}, out[2]["assetFormats"]

        # The same code with another format: the script names the file without its extension.
        colors = []
        for ext in ("jpg", "gif"):
            for old in (root / "Art").glob("any.*"):
                old.unlink()
            (root / f"Art/any.{ext}").write_bytes((root / f"Art/wall.{ext}").read_bytes())
            again = root / f"again-{ext}.png"
            done, out = run(FORMATS, [step, step, {"op": "capture", "path": str(again)}])
            assert done.returncode == 0, done.stdout[-3000:]
            colors.append(Picture(again).rgb(320 - 134 - 19, 256 - 96 - 16))
        assert all(close(color, (255, 0, 0), 12) for color in colors), colors

        # One model, made by a script and read from a file.
        positions, normals, uvs, indices = surface()
        (root / "dist/data.js").write_text(MODEL + f"export {{ nodes }};\nexport const data = {{ positions: new Float32Array({positions}), "
            f"normals: new Float32Array({normals}), uvs: new Float32Array({uvs}), indices: new Uint32Array({indices}) }};\n")
        done, out = run(LOOK, [step, {"op": "capture", "path": str(images[1])}, {"op": "action", "name": "imported", "value": 1}, step,
                               {"op": "capture", "path": str(images[2])}])
        assert done.returncode == 0, done.stdout[-3000:] + done.stderr[-3000:]
        for image in images[1:] if keep else []:
            shutil.copy(image, Path(keep[0]) / ("assets-" + image.name))
        assert out[0]["metrics"]["bounds"] == 1, "bounds differ"
        a, b = Picture(images[1]), Picture(images[2])
        drawn = sum(1 for x in range(0, 640, 4) for y in range(0, 512, 4) if a.rgb(x, y) != a.rgb(2, 2))
        assert drawn > 2000, drawn
        # The file's nodes go through a matrix, which rounds the last bit of a rotation differently.
        off = [(x, y) for x in range(640) for y in range(512) if a.rgb(x, y) != b.rgb(x, y)]
        assert len(off) < 20 and all(close(a.rgb(x, y), b.rgb(x, y), 1) for x, y in off), off

        # Errors name the file, what is wrong and the line of the script.
        for name, content, says in [("Art/wall.png", b"\x89PNG\r\n\x1a\n", "png"), ("Art/wall.png", None, "not found"),
                                    ("Art/wall.png", (root / "Art/wall.jpg").read_bytes(), "the content is jpeg"),
                                    ("Sounds/spark.ogg", (root / "Art/wall.png").read_bytes(), "expected a sound")]:
            keepit = (root / name).read_bytes()
            (root / name).unlink() if content is None else (root / name).write_bytes(content)
            done, _ = run(FORMATS, [step])
            text = done.stdout + done.stderr
            assert done.returncode and name in text and says in text and "main.js" in text, text
            (root / name).write_bytes(keepit)
        shutil.copy(root / "Art/wall.png", root / "Art/any.png")
        done, _ = run(FORMATS, [step])
        assert done.returncode and "write the extension" in done.stdout + done.stderr, done.stdout

        # A part without texture coordinates goes without the pictures of its material, and every command says so.
        (root / "Models/surface.glb").write_bytes(glb((root / "Art/wall.png").read_bytes(), (root / "Art/wall.bmp").read_bytes(), bare=True))
        (root / "project.haniya").write_text(json.dumps(PROJECT), encoding="utf8")
        says = "the part tree (mesh/tree/primitive/1) has no texture coordinates, so it shows the material bark (material/bark) without its textures: baseColor"
        for _ in range(2):  # Also when the result is known already.
            done, out = run(BARE, [step, {"op": "capture", "path": str(root / f"bare{_}.png")}])
            assert done.returncode == 0 and any(says in w for w in json.loads(done.stdout)["result"].get("warnings", [])), done.stdout[-3000:]
            assert out[0]["metrics"] == {"parts": 3, "bare": 1}, out[0]
        for _ in range(2):
            built = json.loads(subprocess.run([haniya, "build", str(root)], capture_output=True, text=True, encoding="utf8", timeout=120).stdout)
            assert built["ok"] and any(says in w for w in built["result"].get("warnings", [])), json.dumps(built)[:3000]
    print("assets passed")


if __name__ == "__main__":
    main()
