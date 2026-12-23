"""Black-box contract tests. Run with --graphics on a desktop or under Xvfb."""
import json
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory


def call(*args, ok=True):
    result = subprocess.run([sys.argv[1], *args], capture_output=True, timeout=15)
    response = json.loads(result.stdout)
    if result.returncode != int(not ok) or response["ok"] != ok:
        raise RuntimeError((args, response, result.stderr))
    return response["result" if ok else "error"]


with TemporaryDirectory() as folder:
    scene = Path(folder) / "scene.json"
    patch = Path(folder) / "patch.json"
    replay = Path(folder) / "replay.json"
    spec = call("describe", "v1")
    original = call("init", scene)
    call("init", scene, ok=False)
    patch.write_text(json.dumps(spec["patch"]))
    preview = call("preview", scene, patch)
    assert call("inspect", scene) == original
    assert call("apply", scene, patch) == preview
    assert "conflict" in call("apply", scene, patch, ok=False)
    replay.write_text(json.dumps(spec["replay"]))
    result = call("simulate", scene, replay)
    assert result["ticks"] == 60
    assert abs(result["scene"]["entities"][0]["position"][0] - 410) < .001
    assert call("inspect", scene) == preview
    sample = Path(sys.argv[2])
    tracking = Path(folder) / "tracking.json"
    tracking.write_bytes(sample.read_bytes())
    camera_patch = sample.with_name("Harbor.camera.json")
    preview = call("preview", tracking, camera_patch)
    assert call("apply", tracking, camera_patch) == preview
    assert call("inspect", tracking)["camera"]["follow"] == "player"
    simulation = call("simulate", tracking, replay)
    resolved = simulation["scene"]["camera"]
    assert resolved["follow"] is None and abs(resolved["target"][0] - 1.94) < .0001
    assert abs(resolved["position"][0] + 5.06) < .0001
    for bad in ({"follow":"meter"}, {"follow":"missing"}, {"projection":"invalid"},
                {"span":0}, {"fov":180}, {"position":[0,0,0]}, {"roll":4}):
        patch.write_text(json.dumps(dict(revision=1,ops=[dict(op="camera",changes=bad)])))
        assert "camera" in call("apply", tracking, patch, ok=False)
    assert call("inspect", tracking) == preview
    flat = call("world", sample)
    assert all("parent" not in e for e in flat["entities"])
    flat_file = Path(folder) / "flat.json"
    flat_file.write_text(json.dumps(flat))
    grouped = Path(folder) / "grouped.json"
    grouped.write_bytes(sample.read_bytes())
    patch.write_text(json.dumps({"revision":0,"ops":[
        {"op":"set","id":"tower","changes":{"position":[-1,1.55,-1]}},
        {"op":"set","id":"meter","changes":{"position":[200,75,0]}}
    ]}))
    call("apply", grouped, patch)
    moved = {e["id"]:e for e in call("world", grouped)["entities"]}
    for obj in ("tower","door","stripe","gallery","roof","lamp","finial"):
        assert moved[obj]["position"][0] == -1
    assert moved["charge"]["position"] == [185,75,0]
    maze = sample.with_name("Switchback.json")
    route = sample.with_name("Switchback.replay.json")
    for level, wall, stop in [(sample, "post", 1.94), (maze, "gate1", 252)]:
        assert call("overlaps", level)["overlaps"] == []
        blocked = call("simulate", level, replay)
        assert blocked["contacts"] == [{"mover":"player", "obstacle":wall, "normal":[-1,0,0]}]
        player = next(e for e in blocked["scene"]["entities"] if e["id"] == "player")
        assert abs(player["position"][0] - stop) < .0001
    finished = call("simulate", maze, route)
    tape = Path(folder) / "bound.json"
    assert call("bind", maze, route, tape)["ticks"] == 436
    saved = tape.read_bytes()
    call("bind", maze, route, tape, ok=False)
    assert tape.read_bytes() == saved
    assert call("simulate", maze, tape) == finished
    assert "does not match" in call("simulate", sample, tape, ok=False)
    assert call("simulate", maze, tape, "--tick", "0")["ticks"] == 0
    assert call("simulate", maze, tape, "--tick", "428")["game"]["state"] == "playing"
    assert call("simulate", maze, tape, "--tick", "429")["game"]["state"] == "won"
    call("simulate", maze, tape, "--tick", "437", ok=False)
    assert finished["ticks"] == 436
    assert finished["scene"]["entities"][-1]["position"] == [800,132,0]
    assert finished["game"]["state"] == "won"
    assert finished["game"]["collected"] == finished["game"]["required"] == 3
    assert [(e["id"], e["tick"]) for e in finished["game"]["events"]] == [
        ("mark1",94), ("mark2",213), ("mark3",332), ("goal",429)]
    lost = call("simulate", maze, sample.with_name("Switchback.loss.json"))
    assert lost["scene"]["entities"][-1]["position"] == [800,132,0]
    assert lost["game"]["state"] == "lost"
    assert lost["game"]["events"][-1] == {"tick":276,"id":"red3","type":"hazard"}
    assert lost["game"]["collected"] == 2
    invalid = Path(folder) / "overlap.json"
    doc = call("inspect", maze)
    doc["entities"][-1]["position"][0] = 280
    invalid.write_text(json.dumps(doc))
    assert call("overlaps", invalid)["overlaps"] == [{"mover":"player", "obstacle":"gate1"}]
    assert "gate1" in call("simulate", invalid, replay, ok=False)
    replay.write_text('[{"ticks":-1,"right":0,"forward":0}]')
    call("simulate", scene, replay, ok=False)
    assert call("bench", sys.argv[2], "100")["ticks"] == 100
    if "--graphics" in sys.argv:
        screen = Path(folder) / "editor.png"
        unchanged = grouped.read_bytes()
        call("editor-shot",grouped,screen,"tower")
        assert screen.read_bytes()[16:24] == (1440).to_bytes(4,"big") + (900).to_bytes(4,"big")
        call("editor-shot",grouped,screen,"player",ok=False)
        assert grouped.read_bytes() == unchanged
        proposal = sample.with_name("Harbor.review.json")
        review = Path(folder) / "review.png"
        call("editor-shot",sample,review,"--review",proposal)
        assert review.stat().st_size > 8000
        stage = Path(folder) / "stage.png"
        demo = Path(folder) / "demo.png"
        pro = Path(folder) / "pro.png"
        call("editor-shot",maze,stage)
        call("editor-shot",maze,demo,"--demo","94")
        call("editor-shot",maze,pro,"--pro")
        assert stage.read_bytes() != demo.read_bytes() and stage.read_bytes() != pro.read_bytes()
        call("editor-shot",maze,Path(folder)/"invalid.png","--demo","437",ok=False)
        assert call("pick",maze,"160","132",tape,"--tick","0")["id"] == "player"
        assert call("observe",maze,"-",tape,"--tick","94")["ticks"] == 94
        before = call("capture",maze,Path(folder)/"before.png",tape,"--tick","93")
        assert before["game"]["collected"] == 0
        assert call("profile",maze,"1",tape,"--tick","94")["ticks"] == 94
        replay.write_text(json.dumps(spec["replay"]))
        frame = call("observe", tracking, "-", replay)
        assert frame["camera"] == resolved
        assert call("pick", tracking, "480", "270", replay)["id"] == "player"
        assert call("pick", tracking, "80", "75", replay)["id"] == "charge"
        assert next(e for e in frame["objects"] if e["id"] == "player")["pixels"] > 2000
        patch.write_text(json.dumps({"revision":1,"ops":[{"op":"camera","changes":{"position":[0,10,0]}}]}))
        call("apply", tracking, patch)
        assert call("pick", tracking, "480", "270")["id"] == "player"
        mask = Path(folder) / "ids.png"
        observed = call("observe", sample, mask)
        visible = {entry["id"]:entry for entry in observed["objects"]}
        assert visible["charge"]["bounds"] == [31,70,108,10]
        assert visible["charge"]["pixels"] == 1080
        assert visible["meter"]["pixels"] == 146*18 - 1080
        assert sum(e["pixels"] for e in visible.values()) + observed["backgroundPixels"] == 960*540
        assert len({tuple(e["rgb"]) for e in visible.values()}) == len(visible)
        px, py = visible["player"]["sample"]
        assert call("pick", sample, str(px), str(py))["id"] == "player"
        original_mask = mask.read_bytes()
        call("capture", sample, mask, ok=False)
        assert mask.read_bytes() == original_mask
        after = call("observe", maze, "-", route)
        assert after["ticks"] == 436 and after["objects"][-1]["bounds"] == [784,116,32,32]
        # A nearer box hides a smaller one even when the smaller one is submitted last.
        depth = Path(folder) / "depth.json"
        outer = dict(id="outside",kind="box",position=[0,0,0],size=[4,4,4],color="#000000")
        inner = dict(outer,id="inside",size=[1,1,1])
        depth.write_text(json.dumps(dict(version=1,revision=0,entities=[outer,inner])))
        front, back = call("observe", depth)["objects"]
        assert front["pixels"] > 0 and back["pixels"] == 0
        assert back["sample"] is None and back["bounds"] is None
        cover = dict(outer,id="cover",kind="rect",position=[480,270,0],size=[960,540,1])
        depth.write_text(json.dumps(dict(version=1,revision=0,entities=[cover,outer,inner])))
        assert [e["pixels"] for e in call("observe", depth)["objects"]] == [960*540,0,0]
        assert call("capture", maze, Path(folder) / "win.png", route)["game"] == finished["game"]
        assert call("pick", maze, "800", "132", route)["id"] == "player"
        image = Path(folder) / "frame.png"
        call("capture", sample, image)
        png = image.read_bytes()
        comparison = Path(folder) / "flat.png"
        call("capture", flat_file, comparison)
        assert png == comparison.read_bytes()
        assert call("pick", grouped, "185", "75")["id"] == "charge"
        assert png[:8] == b"\x89PNG\r\n\x1a\n" and len(png) > 4000
        assert call("pick", sample, "501", "266")["id"] == "player"
        assert call("pick", sample, "80", "75")["id"] == "charge"
        assert call("pick", sample, "1", "1")["id"] is None
        replay.write_text(json.dumps(spec["replay"]))
        assert call("pick", scene, "410", "80", replay)["id"] == "player"
