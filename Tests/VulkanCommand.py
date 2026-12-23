"""Verify that mask pixels, member IDs, coverage and material sources agree without a window."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile


def call(*args, ok=True):
    proc = subprocess.run([sys.argv[1], *args], capture_output=True, timeout=40)
    response = json.loads(proc.stdout)
    assert proc.returncode == int(not ok) and response["ok"] == ok, (args, response, proc.stderr)
    return response["result" if ok else "error"]


samples = Path(__file__).resolve().parents[1] / "Samples"
with tempfile.TemporaryDirectory() as folder:
    path = Path(folder)
    scene = samples / "Harbor.json"
    description = call("describe", "v1")
    assert description["display"]["graphicsAvailable"]
    mask = path / "ids.png"
    report = call("observe", scene, mask)
    assert report["render"]["backend"] == "vulkan" and not report["render"]["fallbacks"]
    assert sum(item["pixels"] for item in report["objects"]) + report["backgroundPixels"] == 960 * 540
    members = {item["id"]: item for item in report["objects"]}
    assert members["charge"]["bounds"] == [31, 70, 108, 10]
    for name in ("charge", "player"):
        item = members[name]
        pick = call("pick", scene, *map(str, item["sample"]))
        assert pick["id"] == name and pick["source"] == item["source"]
        source = pick["source"]
        assert source["material"] and source["mesh"] and source["version"] and 0 <= source["depth"] <= 1
    original = mask.read_bytes()
    assert original.startswith(b"\x89PNG\r\n\x1a\n")
    call("capture", scene, mask, ok=False)
    assert mask.read_bytes() == original
    win = call("capture", samples/"Switchback.json", path/"win.png", samples/"Switchback.replay.json")
    assert win["game"]["state"] == "won" and win["frameKey"]["tick"] == win["ticks"] == 436
    before = call("observe", samples/"Switchback.json", "-", samples/"Switchback.replay.json", "--tick", "0")
    assert before["frameKey"]["tick"] == 0
    assert call("pick", samples/"Switchback.json", "160", "132")["id"] == "player"
    assert call("pick", samples/"Switchback.json", "800", "132", samples/"Switchback.replay.json")["id"] == "player"
    assert call("profile", scene, "2")["differentIdPixels"] == 0
