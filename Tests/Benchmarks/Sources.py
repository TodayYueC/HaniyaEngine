"""E01: a street of 96 houses in 3D and a world of tiles in 2D, each made by code, from imported files, and mixed. What the
build writes is measured: pictures, draw calls, triangles, memory and the time of frames. They should be the same, wherever
content comes from.

python Tests/Benchmarks/Sources.py <haniya> <result.json> [--gpu <index or name>] [--rounds 7] [--size 1920x1080]
"""
import argparse
import json
from pathlib import Path
import shutil
import statistics
import struct
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
from Pictures import Picture  # noqa: E402

VARIANTS = ("coded", "imported", "mixed")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("haniya")
    parser.add_argument("result")
    parser.add_argument("--gpu", default="0")
    parser.add_argument("--rounds", type=int, default=7)
    parser.add_argument("--size", default="1920x1080")
    args = parser.parse_args()
    args.haniya = str(Path(args.haniya).resolve())
    size = [int(n) for n in args.size.split("x")]

    def haniya(*command):
        done = subprocess.run([args.haniya, *map(str, command)], capture_output=True, text=True, encoding="utf8", timeout=900)
        said = json.loads(done.stdout)
        assert done.returncode == 0 and said["ok"], (command, done.stdout[-2000:], done.stderr[-2000:])
        return said["result"]

    out = {"gpu": args.gpu, "size": size, "rounds": args.rounds, "worlds": {}}
    with tempfile.TemporaryDirectory(prefix="haniya-e01-") as folder:
        root = Path(folder)
        for world in ("Block", "Board"):
            project = root / world
            shutil.copytree(HERE / world, project, ignore=shutil.ignore_patterns("dist", ".haniya"))
            haniya("scripts", project)
            export(haniya, project, world)
            manifest = json.loads((project / "project.haniya").read_text(encoding="utf8"))
            found = {}
            for name in VARIANTS:
                manifest["entry"], manifest["source"] = f"dist/{name}.js", f"src/{name}.ts"
                (project / "project.haniya").write_text(json.dumps(manifest), encoding="utf8")
                released = haniya("build", "--cache", root / "cache", "--out", root / f"{world}-{name}", project)["released"]
                assert released["onLoad"]["generators"]["static"] == 0, released
                found[name] = {"contentBytes": released["contentBytes"], "releaseBytes": released["bytes"], "cpu": [], "gpu": []}
            for name in VARIANTS:
                request = root / "request.json"
                shot = root / f"{world}-{name}.png"
                ops = [{"op": "settings", "settings": {"antialias": {}}}, {"op": "step", "count": 200}, {"op": "capture", "path": str(shot)}, {"op": "memory"}]
                request.write_text(json.dumps({"viewport": size, "ops": ops}), encoding="utf8")
                said = haniya("v2", "--gpu", args.gpu, root / f"{world}-{name}", request)
                out["device"], found[name]["gpuBytes"] = said["device"], said["results"][-1]["gpuBytes"]
                a, b = Picture(root / f"{world}-coded.png"), Picture(shot)
                # A file holds turned things as matrices, so the last bit of a place can be another and an edge falls on the pixel beside it.
                apart = [max(abs(p - q) for p, q in zip(a.rgb(x, y), b.rgb(x, y))) for y in range(size[1]) for x in range(size[0])]
                found[name]["pixelsUnlikeCoded"], found[name]["largestDifferenceToCoded"] = sum(d > 8 for d in apart), max(apart)
            for _ in range(args.rounds):  # In turns, so that whatever else the computer does meets all of them.
                for name in VARIANTS:
                    seen = haniya("profile", "--gpu", args.gpu, "--size", args.size, "--warmup", 120, "--steps", 600, root / f"{world}-{name}")
                    found[name]["draws"] = seen["draws"]
                    for side in ("cpu", "gpu"):
                        found[name][side].append(seen[side]["medianMs"])
            for name in VARIANTS:
                for side in ("cpu", "gpu"):
                    rounds = found[name][side]
                    found[name][side] = {"medianMs": statistics.median(rounds), "rounds": rounds}
                    found[name][side]["toCoded"] = round(found[name][side]["medianMs"] / found["coded"][side]["medianMs"] - 1, 4)
                print(world, name, {k: v for k, v in found[name].items() if k not in ("cpu", "gpu")}, *(f"{s} {found[name][s]['medianMs']} ms ({found[name][s]['toCoded']:+.1%})" for s in ("cpu", "gpu")))
            out["worlds"][world] = found
    Path(args.result).write_text(json.dumps(out, indent=1) + "\n", encoding="utf8")


def export(haniya, project, world):
    """The files that the imported and the mixed one use, written by the engine from the coded one."""
    objects = ("houses", "streets", "trees") if world == "Block" else ("tiles", "being0", "being1", "being2", "being3")
    folder = project / ("Models" if world == "Block" else "Exported")
    folder.mkdir()
    for name in objects:
        haniya("edit", project, json.dumps({"op": "export", "object": world.lower(), "member": name, "file": f"{folder.name}/{name}.glb"}))
    if world == "Block":
        return
    (project / "Art").mkdir()
    for file in folder.glob("*.glb"):
        data = file.read_bytes()
        length = struct.unpack_from("<I", data, 12)[0]
        doc, binary = json.loads(data[20:20 + length]), 28 + length
        for material in doc["materials"]:
            image = doc["images"][doc["textures"][material["pbrMetallicRoughness"]["baseColorTexture"]["index"]]["source"]]
            view = doc["bufferViews"][image["bufferView"]]
            start = binary + view.get("byteOffset", 0)
            (project / "Art" / f"{material['name'].split('.')[0]}.png").write_bytes(data[start:start + view["byteLength"]])
    shutil.rmtree(folder)


if __name__ == "__main__":
    main()
