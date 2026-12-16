"""Verify the static model pipeline independently of the scene's source directory."""
import json
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory


def call(*args, ok=True):
    run = subprocess.run([sys.argv[1], *args], capture_output=True, timeout=30)
    response = json.loads(run.stdout)
    if run.returncode != int(not ok) or response["ok"] != ok:
        raise RuntimeError((args, response, run.stderr))
    return response["result" if ok else "error"]


sample = Path(__file__).resolve().parents[1] / "Samples/Valley.json"
route = sample.with_name("Valley.replay.json")
with TemporaryDirectory() as folder:
    destination = Path(folder)
    subprocess.run([sys.argv[2], sample, destination], check=True, timeout=30)
    installed = destination / "scene.json"
    installed.write_bytes(sample.read_bytes())
    manifest = call("assets", installed)
    # Identical apart from the scene's own name, which the reference list records as written.
    original = call("assets", sample)
    for reference in original["dependencies"]["references"]:
        assert reference.pop("from") == "Valley.json"
    for reference in manifest["dependencies"]["references"]:
        assert reference.pop("from") == "scene.json"
    assert manifest == original
    listed = {f["path"] for f in manifest["dependencies"]["files"]}
    assert listed == {p.relative_to(destination).as_posix() for p in destination.rglob("*")
                      if p.is_file() and p.name != "scene.json"}
    models = {m["path"]:m for m in manifest["models"]}
    assert len(models["Models/spruce.glb"]["entities"]) > 1
    assert all(m["triangles"] > 0 for m in models.values())
    for name in models:
        assert (destination / name).read_bytes() == (sample.parent / name).read_bytes()
    final = call("simulate", installed, route)
    assert final["game"]["state"] == "won" and final["game"]["collected"] == 5
    if "--graphics" in sys.argv:
        report = call("observe", installed)
        player = next(o for o in report["objects"] if o["id"] == "player")
        assert player["pixels"] > 100
        x, y = player["sample"]
        assert call("pick", installed, str(x), str(y))["id"] == "player"
        for index, level in enumerate((sample, installed)):
            image = destination / f"scene{index}.png"
            assert call("capture", level, image, route)["game"] == final["game"]
        assert (destination / "scene0.png").read_bytes() == (destination / "scene1.png").read_bytes()
        # A solid box fills its corners while the imported spruce silhouette does not.
        fixture = destination / "single.json"
        box = dict(id="tree",kind="box",position=[0,0,0],size=[2,2,2],color="#FFFFFF")
        scene = dict(version=1,revision=0,entities=[box],
                     camera=dict(projection="orthographic",position=[0,0,5],span=4))
        fixture.write_text(json.dumps(scene))
        full = call("observe",fixture)["objects"][0]["pixels"]
        box["model"] = "Models/spruce.glb"
        fixture.write_text(json.dumps(scene))
        actual = call("observe",fixture)["objects"][0]["pixels"]
        assert 0 < actual < full == 270*270
        box.update(size=[1,3,1],rotation=[0,0,90])
        fixture.write_text(json.dumps(scene))
        rotated = call("observe",fixture)["objects"][0]
        assert rotated["bounds"][2] > rotated["bounds"][3]*2
        box.update(rotation=[20,30,65],position=[4,0,0])
        fixture.write_text(json.dumps(scene))
        profile = call("profile",fixture,"2")
        assert profile["differentColorPixels"] == profile["differentIdPixels"] == 0
        assert profile["culled"]["render"]["modelDraws"] == 1
    patch = destination / "bad.json"
    (destination / "bad.glb").write_bytes(b"not a model")
    for path in ("bad.glb", "../fox.glb", "missing.glb", "Models/tree.png"):
        patch.write_text(json.dumps(dict(revision=0,ops=[dict(op="set",id="player",changes=dict(model=path))])))
        call("apply", installed, patch, ok=False)
        assert installed.read_bytes() == sample.read_bytes()
