"""Prepare the pinned Niagara Bistro geometry and DDS textures for G04 only."""
import argparse
import json
from pathlib import Path

import numpy as np
from PIL import Image


def prepare(source, output):
    scene = json.loads((source / "bistro.gltf").read_bytes())
    binary = (source / "bistro.bin").read_bytes()
    if len(binary) != scene["buffers"][0]["byteLength"]:
        raise ValueError("Bistro geometry buffer is incomplete")

    def read(index):
        a = scene["accessors"][index]
        v = scene["bufferViews"][a["bufferView"]]
        components = {"VEC3": 3, "VEC2": 2, "SCALAR": 1}[a["type"]]
        dtype = np.dtype({5126: "<f4", 5123: "<u2", 5125: "<u4"}[a["componentType"]])
        stride = v.get("byteStride", components * dtype.itemsize)
        offset = v.get("byteOffset", 0) + a.get("byteOffset", 0)
        data = np.ndarray((a["count"], components), dtype, binary, offset, (stride, dtype.itemsize))
        if v["buffer"] != 0 or not np.isfinite(data).all():
            raise ValueError(f"invalid accessor {index}")
        if "min" in a and not (np.allclose(data.min(0), a["min"], atol=1e-5)
                               and np.allclose(data.max(0), a["max"], atol=1e-5)):
            raise ValueError(f"invalid bounds for accessor {index}")
        return data

    output.mkdir(exist_ok=True, parents=True)
    manifest = dict(nodes=scene["nodes"], meshes=[], materials=[], textures=[])
    with (output / "data.bin").open("wb") as stream:
        for mesh in scene["meshes"]:
            primitive, = mesh["primitives"]
            pos, normal, uv = [read(primitive["attributes"][key]) for key in ("POSITION", "NORMAL", "TEXCOORD_0")]
            indices = read(primitive["indices"]).astype("<u4")
            if (primitive["mode"] != 4 or len(indices) % 3 or indices.max() >= len(pos)
                    or len(pos) != len(normal) or len(pos) != len(uv)):
                raise ValueError(mesh["name"])
            manifest["meshes"].append([len(pos), len(indices), primitive["material"]])
            for array in (pos, normal, uv, indices):
                stream.write(array.tobytes())

        slots = {}

        def texture(info, srgb):
            if not info:
                return -1
            index = scene["textures"][info["index"]]["extensions"]["MSFT_texture_dds"]["source"]
            key = (index, srgb)
            if key not in slots:
                path = source / scene["images"][index]["uri"]
                with Image.open(path) as image:
                    image.thumbnail((512, 512), Image.Resampling.LANCZOS)
                    slots[key] = len(slots)
                    manifest["textures"].append([image.width, image.height, srgb, stream.tell()])
                    stream.write(image.convert("RGBA").tobytes())
            return slots[key]

        for mat in scene["materials"]:
            ext = mat.get("extensions", {})
            pbr = ext.get("KHR_materials_pbrSpecularGlossiness", {})
            mr = mat.get("pbrMetallicRoughness", {})
            color = list(mr.get("baseColorFactor", pbr.get("diffuseFactor", [1]*4)))
            color[3] *= 1 - ext.get("KHR_materials_transmission", {}).get("transmissionFactor", 0)
            # The runtime uses metallic-roughness. Retain diffuse and approximate specular strength.
            specular = max(pbr.get("specularFactor", [1]*3))
            manifest["materials"].append(dict(
                color=color, metallic=mr.get("metallicFactor", max(0, min(1, (specular - .04) / .96))),
                roughness=mr.get("roughnessFactor", 1 - pbr.get("glossinessFactor", 1)), double=mat.get("doubleSided", False),
                alpha="BLEND" if color[3] < 1 else mat.get("alphaMode", "OPAQUE"), cutoff=mat.get("alphaCutoff", .5),
                base=texture(mr.get("baseColorTexture", pbr.get("diffuseTexture")), True), normal=texture(mat.get("normalTexture"), False)))
    (output / "scene.json").write_text(json.dumps(manifest), encoding="utf-8")
    print({key: len(value) for key, value in manifest.items()})


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("source", "output"):
        parser.add_argument(name, type=Path)
    args = parser.parse_args()
    prepare(args.source, args.output)
