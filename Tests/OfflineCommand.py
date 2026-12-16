"""Exercise the device-free host. Optionally compare pure results with a desktop binary."""
import json
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory


def call(*args, status=0, compare=True):
    result = None
    for exe in sys.argv[1:3] if compare else sys.argv[1:2]:
        proc = subprocess.run([exe, *args], capture_output=True, timeout=20,
                              env=dict(os.environ, DISPLAY="", WAYLAND_DISPLAY=""))
        data = json.loads(proc.stdout)
        assert proc.returncode == status and data["ok"] == (status == 0), (args, data, proc.stderr)
        assert result is None or result == data, (args, result, data)
        result = data
    return result["result"] if status == 0 else result


with TemporaryDirectory() as folder:
    root = Path(folder)
    scene, before = root / "scene.json", root / "before.json"
    replay, recording = root / "walk.json", root / "recording.json"
    proposal, suite = root / "proposal.json", root / "suite.json"
    image = root / "output.png"
    spec = call("describe", compare=False)
    assert spec["display"]["graphicsAvailable"] is False
    original = call("init", scene, compare=False)
    before.write_bytes(scene.read_bytes())
    assert call("inspect", scene) == original
    assert call("assets", scene)["revision"] == 0
    samples = Path(__file__).resolve().parents[1] / "Samples"
    assert call("assets", samples / "Switchback.json")["sounds"]
    replay.write_text(json.dumps(spec["replay"]))
    assert call("bind", scene, replay, recording, compare=False)["ticks"] == 60
    assert call("simulate", scene, recording, "--tick", "0")["scene"] == call("world", scene)
    final = call("simulate", scene, recording)
    assert final == call("simulate", scene, replay) and final["ticks"] == 60
    assert "past replay end" in call("simulate", scene, replay, "--tick", "61", status=1)["error"]

    proposal.write_text(json.dumps(dict(revision=0, actions=[
        dict(op="select", id="player"), dict(op="set", changes=dict(color="#DFA072"))])))
    preview = call("session", scene, proposal)
    assert not preview.pop("saved") and preview["changes"]

    def check(prop, expected, *options, status=0, compare=True):
        assertion = dict(tick=60, property=prop, id="player", equals=expected)
        suite.write_text(json.dumps(dict(version=1, cases=[
            dict(name="walk", replay=replay.name, checks=[assertion])])))
        return call("check", scene, suite, "--proposal", proposal, *options, status=status, compare=compare)

    report = check("color", "#DFA072")
    assert report["proposal"] == preview and not report["saved"] and report["readbacks"] == 0
    failed = check("color", "#000000", "--save", status=2)
    assert not failed["result"]["saved"] and failed["result"]["failures"][0]["actual"] == "#DFA072"
    unavailable = check("pixels", 0, "--save", status=1, compare=False)
    assert "graphics" in unavailable["error"] and "result" not in unavailable
    for args in (("capture", scene, image, replay), ("observe", scene, image), ("pick", scene, "0", "0"),
                 ("profile", scene, "1"), ("editor-shot", scene, image), ("studio", scene, image),
                 ("edit", scene), ("projects",), ("projects-shot", image), ("feedback", scene, proposal)):
        error = call(*args, status=1, compare=False)
        assert "graphics" in error["error"] and "result" not in error, (args, error)
    assert not image.exists() and scene.read_bytes() == before.read_bytes()
    assert check("color", "#DFA072", "--save", compare=False)["saved"]
    assert call("diff", scene, before)["changes"] == preview["changes"]
    assert "conflict" in call("session", scene, proposal, status=1)["error"]
