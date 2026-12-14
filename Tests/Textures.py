"""Exercise scene-relative PNG loading, packaging, and transparent pixel ownership."""
import json
from pathlib import Path
from struct import pack
import subprocess
import sys
from tempfile import TemporaryDirectory
import zlib


def chunk(tag, data):
    return pack(">I", len(data)) + tag + data + pack(">I", zlib.crc32(tag + data))


def png():
    header = pack(">IIBBBBB", 2, 2, 8, 6, 0, 0, 0)
    # Clear top left, translucent top right, opaque bottom row.
    pixels = bytes([0, 255,0,0,0, 0,255,0,127, 0, 0,0,255,255, 255,255,255,255])
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header)
            + chunk(b"IDAT", zlib.compress(pixels)) + chunk(b"IEND", b""))


def call(*args, ok=True):
    process = subprocess.run([sys.argv[1], *args], capture_output=True, timeout=15)
    data = json.loads(process.stdout)
    if data["ok"] != ok or process.returncode != int(not ok):
        raise RuntimeError((args, data))
    return data["result" if ok else "error"]


with TemporaryDirectory() as folder:
    root = Path(folder) / "project"
    art = root / "Art"
    art.mkdir(parents=True)
    texture = art / "test.png"
    texture.write_bytes(png())
    (art / "unused.png").write_bytes(png())
    (art / "bad.png").write_bytes(b"not png")
    scene = root / "input.json"
    patch = root / "patch.json"
    tile = dict(id="tile",kind="rect",position=[100,100,0],size=[40,40,1],color="#FFFFFF")
    sprite = dict(tile,id="hero",texture="Art/test.png")
    clone = dict(sprite,id="clone",position=[300,100,0])
    scene.write_text(json.dumps(dict(version=1,revision=0,entities=[tile,sprite,clone])))
    metadata = call("assets",scene)["textures"]
    assert metadata == [dict(path="Art/test.png",width=2,height=2,rgbaBytes=16,entities=["hero","clone"])]
    original = scene.read_bytes()
    sheet = dict(columns=1,rows=3,idle=dict(first=0,count=2,ticks=1))
    patch.write_text(json.dumps(dict(revision=0,ops=[dict(op="set",id="clone",changes=dict(animation=sheet))])))
    assert "grid" in call("apply",scene,patch,ok=False)
    assert scene.read_bytes() == original
    for invalid in ("../test.png", "Art/bad.png", "missing.png", "/abs.png", "a\\b.png", "test.jpg"):
        patch.write_text(json.dumps(dict(revision=0,ops=[dict(op="set",id="hero",changes=dict(texture=invalid))])))
        call("apply", scene, patch, ok=False)
        assert scene.read_bytes() == original
    package = Path(folder) / "bundle"
    subprocess.run([sys.argv[2], scene, package], check=True)
    assert (package / "Art/test.png").read_bytes() == png()
    assert not (package / "Art/unused.png").exists()
    installed = package / "scene.json"
    installed.write_bytes(original)
    texture.unlink()
    call("assets", scene, ok=False)
    assert call("assets", installed)["textures"] == metadata
    if "--graphics" in sys.argv:
        frame = call("observe", installed)
        assert [e["pixels"] for e in frame["objects"]] == [400,1200,1200]
        assert call("pick", installed, "85", "85")["id"] == "tile"
        assert call("pick", installed, "115", "85")["id"] == "hero"
        assert call("pick", installed, "285", "85")["id"] is None
        call("capture", installed, package / "render.png")
        # Two 2x1 frames; the first has a transparent left half. Move left to flip it.
        sheet.update(rows=2, faceMotion=True,move=dict(first=0,count=2,ticks=1))
        actor = dict(sprite,id="player",animation=sheet)
        installed.write_text(json.dumps(dict(version=1,revision=0,entities=[tile,actor])))
        replay = package / "move.json"
        replay.write_text('[{"ticks":1,"right":-1,"forward":0}]')
        assert call("pick",installed,"85","100")["id"] == "tile"
        assert call("pick",installed,"85","100",replay)["id"] == "player"
        assert call("pick",installed,"110","100",replay)["id"] == "tile"
        state = call("observe",installed,"-",replay)
        assert state["poses"] == [{"id":"player","frame":0,"clip":"move","flipped":True}]
        assert state["objects"][1]["bounds"] == [76,80,20,40]
        replay.write_text('[{"ticks":2,"right":-1,"forward":0}]')
        state = call("observe",installed,"-",replay)
        assert state["objects"][1]["pixels"] == 1600
        assert state["poses"] == call("simulate",installed,replay)["poses"]
        assert state["poses"] == call("capture",installed,package / "pose.png",replay)["poses"]
        actor.update(rotation=[0,0,90],size=[40,20,1])
        installed.write_text(json.dumps(dict(version=1,revision=0,entities=[tile,actor])))
        replay.write_text('[{"ticks":1,"right":-1,"forward":0}]')
        assert call("observe",installed)["objects"][1]["bounds"] == [90,100,20,20]
        rotated = call("observe",installed,"-",replay)
        assert rotated["objects"][1]["bounds"] == [86,80,20,20]
        assert call("pick",installed,"94","88",replay)["id"] == "player"
        actor.update(rotation=[1,0,0])
        installed.write_text(json.dumps(dict(version=1,revision=0,entities=[tile,actor])))
        assert "rotation" in call("inspect",installed,ok=False)
