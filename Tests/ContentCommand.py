"""Black-box tests of the device-free content compiler."""
import json
from pathlib import Path
import shutil
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory

exe = Path(sys.argv[1]).resolve()
samples = Path(sys.argv[2]).resolve()


def call(root, path, *options, error=None):
    result = subprocess.run([exe, root, path, *options], capture_output=True, timeout=30)
    assert result.returncode == (1 if error else 0), (result.stdout, result.stderr)
    data = json.loads(result.stdout)
    if error:
        assert not data["ok"] and data["error"]["code"] == error, data
        return data["error"]
    assert data["ok"]
    return data["result"]


for path in samples.rglob("*"):
    if path.suffix in (".png", ".glb", ".wav"):
        name = path.relative_to(samples).as_posix()
        assert call(samples, name, "strict=true")["dependencies"] == [name]

with TemporaryDirectory() as tmp:
    root = Path(tmp)
    path = root / "building.gltf"
    tri = struct.pack("<15f", 0,0,0, 1,0,0, 0,1,0, 0,0, 1,0, 0,1)
    doc = dict(asset=dict(version="2.0"), buffers=[dict(uri="tri.bin", byteLength=len(tri))],
               bufferViews=[dict(buffer=0, byteLength=36), dict(buffer=0, byteOffset=36, byteLength=24)],
               accessors=[dict(bufferView=i, count=3, type=t, componentType=5126)
                          for i, t in enumerate(("VEC3", "VEC2"))],
               images=[dict(uri="wall.png")], textures=[dict(source=0)],
               materials=[dict(normalTexture=dict(index=0), pbrMetallicRoughness=dict(baseColorTexture=dict(index=0)))],
               meshes=[dict(primitives=[dict(attributes=dict(POSITION=0, TEXCOORD_0=1), material=0)])],
               nodes=[dict(name="facade", mesh=0)], scenes=[dict(nodes=[0])])
    path.write_text(json.dumps(doc))
    error = call(root, path.name, error="input.missing")
    assert error["path"].endswith("buffers/0/uri") and "facade" in error["message"] and "tri.bin" in error["message"]
    (root / "tri.bin").write_bytes(tri)
    error = call(root, path.name, error="input.missing")
    assert error["path"].endswith("images/0/uri") and "facade" in error["message"] and "wall.png" in error["message"]
    shutil.copyfile(samples / "Art/pip.png", root / "wall.png")
    result = call(root, path.name, "strict=true", "scale=2", "origin=center")
    assert result["dependencies"] == ["building.gltf", "tri.bin", "wall.png"]
    model = result["model"]
    assert model["bounds"] == [[-1,-1,0],[1,1,0]]
    assert [i["srgb"] for i in model["images"]] == [True, False]
    assert [s["usage"] for s in model["materials"][0]["textures"]] == ["color", "normal"]
    assert call(root, "wall.png", "usage=data")["image"]["srgb"] is False
    call(root, path.name, "scale=nan", error="value.invalid")
    doc["materials"][0]["occlusionTexture"] = dict(index=0)
    path.write_text(json.dumps(doc))
    result = call(root, path.name, "strict=true")
    assert [s["role"] for s in result["model"]["materials"][0]["textures"]] == ["baseColor", "normal", "occlusion"]
    doc["extensionsUsed"] = ["KHR_materials_transmission"]  # Optional, and not understood.
    path.write_text(json.dumps(doc))
    assert "KHR_materials_transmission" in call(root, path.name)["losses"][0]["what"]
    call(root, path.name, "strict=true", error="format.unsupported")
    doc["images"][0]["uri"] = "%2e%2e/wall.png"
    path.write_text(json.dumps(doc))
    call(root, path.name, error="path.outside")
    (root / "bad.wav").write_bytes((samples / "Sounds/spark.wav").read_bytes()[:-2])
    call(root, "bad.wav", error="input.corrupt")
    (root / "bad.png").write_bytes(b"not PNG")
    call(root, "bad.png", error="input.corrupt")
