"""No display, window manager or input device is required for the edit API."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

samples = Path(__file__).resolve().parents[1] / "Samples"
env = dict(os.environ, DISPLAY="", WAYLAND_DISPLAY="")


def call(*args, ok=True):
    run = subprocess.run([sys.argv[1], *args], capture_output=True, timeout=15, env=env)
    response = json.loads(run.stdout)
    if response["ok"] != ok or run.returncode != int(not ok):
        raise RuntimeError((args, response, run.stderr))
    return response["result" if ok else "error"]


with tempfile.TemporaryDirectory() as folder:
    path = Path(folder)
    scene = path / "scene.json"
    plan = path / "actions.json"
    source = (samples / "Harbor.json").read_bytes()
    scene.write_bytes(source)
    report = call("session",scene,samples/"Harbor.review.json")
    assert report["saved"] is False and scene.read_bytes() == source
    assert report["queries"][0]["entity"]["id"] == "lamp"
    assert len(report["changes"]) == 3 and report["selected"] == "tower"
    actions = [{"op":"select","id":"roof"},{"op":"duplicate"},{"op":"reparent","parent":None},
               {"op":"set","changes":{"color":"#AABBCC"}},{"op":"undo"},{"op":"redo"},{"op":"inspect"}]
    plan.write_text(json.dumps(dict(revision=0,actions=actions)))
    result = call("session",scene,plan)
    assert result["queries"][0]["entity"]["color"] == "#AABBCC"
    assert result["queries"][0]["entity"]["id"] == "roof_1"
    assert scene.read_bytes() == source
    for op in ({"op":"set","changes":{"size":[0,0,0]}},{"op":"save"},{"op":"select","id":"missing"},
               {"op":"set","changes":{"model":"absent.glb"}}):
        plan.write_text(json.dumps(dict(revision=0,actions=actions+[op])))
        call("session",scene,plan,"--save",ok=False)
        assert scene.read_bytes() == source
    plan.write_text(json.dumps(dict(revision=0,actions=actions)))
    saved = call("session",scene,plan,"--save")
    assert saved["saved"] and saved["changes"] == result["changes"]
    assert call("inspect",scene)["revision"] == 1
    assert "conflict" in call("session",scene,plan,"--save",ok=False)
