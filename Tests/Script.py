"""Exercise script state, limits, packaging and recording compatibility without a window."""
import json
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory


def call(*args, ok=True):
    result = subprocess.run([sys.argv[1], *args], capture_output=True, timeout=10)
    data = json.loads(result.stdout)
    if data["ok"] != ok or result.returncode != int(not ok):
        raise RuntimeError((args, result.returncode, data, result.stderr))
    return data["result" if ok else "error"]


samples = Path(__file__).resolve().parents[1] / "Samples"
original = samples / "Glide.json"
route = samples / "Glide.replay.json"
with TemporaryDirectory() as folder:
    root = Path(folder)
    subprocess.run([sys.argv[2], original, root], check=True, timeout=10)
    scene = root / "scene.json"
    scene.write_bytes(original.read_bytes())
    script = root / "Scripts/Glide.lua"
    assert call("assets",scene)["scripts"] == [{"path":"Scripts/Glide.lua","bytes":script.stat().st_size}]
    recording = root / "bound.json"
    call("bind",scene,route,recording)
    first = call("simulate",scene,recording,"--tick","1")
    assert first["metrics"]["speed"] == 20
    assert call("simulate",scene,route,"--tick","61")["metrics"]["speed"] == 220
    end = call("simulate",scene,recording)
    assert end == call("simulate",original,route)
    assert end["game"]["state"] == "won" and end["game"]["events"][-1]["tick"] == 239
    assert end["metrics"]["speed"] == 0 and end["metrics"]["distanceToExit"] < .001
    script.write_text("return function() velocity('player',-10000,0,0) return 0,0 end")
    assert "does not match" in call("simulate",scene,recording,ok=False)
    blocked = call("simulate",scene,route,"--tick","1")
    assert blocked["contacts"][0]["obstacle"] == "west"
    for code, expected in [
        ("while true do end", "budget"),
        ("return function() while true do end end", "budget"),
        ("return function() local x='xx' for i=1,24 do x=x..x end end", "memory"),
        ("return function() return 2,0 end", "input axes"),
        ("return function() velocity('west',1,2,3) end", "kinematic"),
        ("return function() tint('unknown',0,0,0) end", "unknown entity"),
        ("return function() metric('value',0/0) end", "metric"),
        ("return 1", "tick function"),
    ]:
        script.write_text(code)
        assert expected in call("simulate",scene,route,ok=False)
    script.write_text("this is invalid")
    assert "Glide.lua" in call("assets",scene,ok=False)
    patch = root / "repair.json"
    patch.write_text(json.dumps(dict(revision=0,ops=[dict(op="script",path=None)])))
    fixed = call("apply",scene,patch)
    assert "script" not in fixed and call("assets",scene)["scripts"] == []
    patch.write_text(json.dumps(dict(revision=1,ops=[dict(op="script",path="../bad.lua")])))
    call("apply",scene,patch,ok=False)
    assert call("inspect",scene) == fixed
