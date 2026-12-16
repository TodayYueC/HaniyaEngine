"""Exercise scene-relative image loading, packaging, and transparent pixel ownership."""
import json
from pathlib import Path
from struct import pack
import subprocess
import sys
from tempfile import TemporaryDirectory
import zlib


def chunk(tag, data):
    return pack(">I", len(data)) + tag + data + pack(">I", zlib.crc32(tag + data))


def png(w=2, h=2):
    header = pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)
    # Clear top left, translucent top right, opaque bottom row.
    pixels = bytes([0, 255,0,0,0, 0,255,0,127, 0, 0,0,255,255, 255,255,255,255])
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header)
            + chunk(b"IDAT", zlib.compress(pixels)) + chunk(b"IEND", b""))


def jpeg():
    # Single grayscale block: zero DC difference and end-of-block.
    def segment(marker, payload):
        return bytes([255, marker]) + pack(">H", len(payload)+2) + payload
    codes = b"\x01" + bytes(16)
    return (b"\xff\xd8" + segment(0xdb, b"\0" + bytes([1])*64)
            + segment(0xc0, bytes.fromhex("08 0002 0002 01 01 11 00"))
            + segment(0xc4, b"\0" + codes + b"\x10" + codes)
            + segment(0xda, bytes.fromhex("01 01 00 00 3f 00")) + b"\x3f\xff\xd9")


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
    bmp = (pack("<2sIII", b"BM", 70, 0, 54)
           + pack("<IiiHH", 40, 2, 2, 1, 24) + bytes(40))
    tga = bytes.fromhex("000002") + bytes(9) + pack("<HHBB", 2, 2, 24, 32) + bytes(12)
    frame = bytes.fromhex("2c 0000 0000 0200 0200 00 02 02 8451 00")
    gif = (b"GIF89a" + bytes.fromhex("0200 0200 800000 000000 ffffff")
           + bytes.fromhex("21f904 01 0000 00 00") + frame + frame + b";")
    for ext, content in [("JPG", jpeg()), ("jpeg", jpeg()), ("bmp", bmp),
                         ("tga", tga), ("gif", gif), ("PNG", png())]:
        path = art / ("sample." + ext)
        path.write_bytes(content)
        entity = dict(sprite, texture="Art/" + path.name)
        scene.write_text(json.dumps(dict(version=1, revision=0, entities=[tile, entity])))
        assert call("assets", scene)["textures"] == [
            dict(path=entity["texture"], width=2, height=2, rgbaBytes=16, entities=["hero"])]
        if ext == "gif" and "--graphics" in sys.argv:
            assert call("pick", scene, "85", "85")["id"] == "tile"
        for bad in (content[:18], bmp if ext == "PNG" else png(), bytes(80)):
            path.write_bytes(bad)
            call("assets", scene, ok=False)
    for bad in (png(8193, 1), png(4097, 4096)):
        path.write_bytes(bad)
        assert "dimensions" in call("assets", scene, ok=False)
    # Keep a valid signature so the decoder's size limit, not the C01 probe, rejects it.
    with path.open("wb") as stream:
        stream.write(png())
        stream.truncate(64*1024*1024+1)
    assert "file size" in call("assets", scene, ok=False)
    path.unlink()
    scene.write_bytes(original)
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
