"""Compare color and ID readbacks against unculled rendering, never gate on timings."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile


def profile(scene, *args):
    raw = subprocess.check_output([sys.argv[1], "profile", scene, "3", *args], timeout=45)
    report = json.loads(raw)["result"]
    assert report["differentColorPixels"] == report["differentIdPixels"] == 0, report
    assert report["baseline"]["render"]["culled3D"] == 0
    for variant in ("baseline", "culled"):
        assert report[variant]["cpuSubmitUs"]["p95"] >= report[variant]["cpuSubmitUs"]["p50"]
    return report


def shape(kind, name, position, size):
    return dict(kind=kind, id=name, position=position, size=size, color="#123456")


samples = Path(__file__).resolve().parents[1] / "Samples"
valley = samples / "Valley.json"
for report in (profile(valley), profile(valley, samples / "Valley.replay.json")):
    assert report["culled"]["render"]["modelDraws"] < report["baseline"]["render"]["modelDraws"]
profile(samples / "Orchard.json")
profile(samples / "Harbor.json")

with tempfile.TemporaryDirectory() as folder:
    path = Path(folder) / "clip.json"
    objects = [
        shape("box", "center", [0,0,0], [1,1,1]),
        shape("box", "left", [-4.3,0,0], [2,1,1]),
        shape("sphere", "right", [4.3,0,0], [2,1,1]),
        shape("sphere", "above", [0,6,0], [1,1,1]),
        shape("box", "behind", [0,0,10], [1,1,1]),
        shape("box", "far", [0,0,-2000], [1,1,1]),
        shape("rect", "corner", [960,540,0], [4,4,1]),
        shape("disc", "bottom", [20,542,0], [12,1,1]),
        shape("disc", "below", [20,550,0], [12,1,1]),
        shape("rect", "off", [-6,20,0], [8,8,1])
    ]
    for mode in ("perspective", "orthographic"):
        camera = dict(position=[0,0,5], target=[0,0,0], projection=mode, fov=44, span=4)
        path.write_text(json.dumps(dict(version=1,revision=0,entities=objects,camera=camera)))
        result = profile(path)
        stats = result["culled"]["render"]
        assert stats["submitted2D"] == stats["culled2D"] == 2, stats
        assert stats["submitted3D"] == stats["culled3D"] == 3, stats
        assert stats["triangles3D"] == 1544, stats
