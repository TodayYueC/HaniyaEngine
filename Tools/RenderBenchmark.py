"""Reproduce the static-camera A/B render benchmark with a fixed workload."""
import json
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory


def measure(name, path, *args):
    data = subprocess.check_output([sys.argv[1], "profile", path, "120", *args])
    report = json.loads(data)["result"]
    print(json.dumps({"name":name, **report}), flush=True)
    if report["differentColorPixels"] or report["differentIdPixels"]:
        raise RuntimeError(f"image mismatch: {name}")


samples = Path(__file__).resolve().parents[1] / "Samples"
measure("valley-start", samples / "Valley.json")
measure("valley-end", samples / "Valley.json", samples / "Valley.replay.json")
with TemporaryDirectory() as folder:
    path = Path(folder) / "grid.json"
    for kind in ("box","rect"):
        objects = []
        for x in range(-32,32):
            for y in range(-32,32):
                position = [x,0,y] if kind == "box" else [480+x*48,270+y*48,0]
                size = [.8,.8,.8] if kind == "box" else [40,40,1]
                objects.append(dict(id=f"{x}:{y}",kind=kind,position=position,size=size,color="#69CAC4"))
        path.write_text(json.dumps(dict(version=1,revision=0,entities=objects)))
        measure(kind + "-4096", path)
