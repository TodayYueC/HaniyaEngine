"""M4-I: @haniya/2d-kit to the pixel: sprites, clips, panels, tiles that change, move and find their neighbours, ways and outlines, light and
shadows, zooming, hexagons and hills, files of Aseprite and Tiled, going back, what is refused, and a release."""
import base64
import json
import pathlib
import shutil
import struct
import sys
import tempfile
import zlib

from Pictures import Picture, close, write_png
from V2Physics import hold, steps, told
from V2Scenes import haniya, play

ROOT = pathlib.Path(__file__).resolve().parents[1]
SIZE = [320, 180]
RED, GREEN, BLUE, WHITE, GRAY, YELLOW, CYAN = (255, 0, 0), (0, 255, 0), (0, 0, 255), (255, 255, 255), (128, 128, 128), (255, 255, 0), (0, 255, 255)


def files(project):
    """What Aseprite and Tiled would have written."""
    (project / "Art").mkdir(exist_ok=True)
    (project / "Maps/Pictures").mkdir(parents=True, exist_ok=True)
    solid = lambda *c: bytes([*c, 255])
    write_png(project / "Art/dog.png", 8, 4, b"".join((solid(255, 0, 0) if x < 4 else solid(0, 0, 255)) for _ in range(4) for x in range(8)))
    frame = lambda i, ms: {"filename": f"dog {i}.ase", "frame": {"x": i * 4, "y": 0, "w": 4, "h": 4}, "rotated": False, "trimmed": True, "spriteSourceSize": {"x": 2, "y": 10, "w": 4, "h": 4}, "sourceSize": {"w": 16, "h": 16}, "duration": ms}
    (project / "Art/dog.json").write_text(json.dumps({"frames": [frame(0, 100), frame(1, 50)], "meta": {"image": "dog.png", "frameTags": [{"name": "run", "from": 0, "to": 1, "direction": "pingpong"}, {"name": "sit", "from": 1, "to": 1, "direction": "forward", "repeat": "2"}],
        "slices": [{"name": "feet", "keys": [{"frame": 0, "bounds": {"x": 0, "y": 0, "w": 16, "h": 16}, "pivot": {"x": 0, "y": 16}}]}]}}), encoding="utf8")
    colors = [solid(0, 255, 0), solid(255, 0, 0), solid(0, 0, 255), solid(255, 255, 0)]
    write_png(project / "Maps/Pictures/rocks.png", 64, 16, b"".join(colors[x // 16] for _ in range(16) for x in range(64)))
    (project / "Maps/rocks.tsx").write_text("""<?xml version="1.0" encoding="UTF-8"?>
<tileset version="1.10" name="rocks" tilewidth="16" tileheight="16" tilecount="4" columns="4">
 <!-- What it looks like -->
 <image source="Pictures/rocks.png" width="64" height="16"/>
 <tile id="1" type="boulder"><properties><property name="hard" type="int" value="3"/><property name="solid" type="bool" value="true"/><property name="says" value="&lt;ouch&gt;"/></properties></tile>
 <tile id="2"><objectgroup draworder="index"><object id="1" x="0" y="8" width="16" height="8"/></objectgroup></tile>
 <tile id="3"><animation><frame tileid="3" duration="200"/><frame tileid="0" duration="200"/></animation></tile>
</tileset>""", encoding="utf8")
    inner = {"name": "inner", "tilewidth": 16, "tileheight": 16, "tilecount": 4, "columns": 4, "image": "Pictures/rocks.png", "imagewidth": 64, "imageheight": 16, "margin": 0, "spacing": 0, "tiles": [{"id": 0, "type": "moss"}]}
    pack = lambda *n: struct.pack(f"<{len(n)}I", *n)
    floor = [5, 5, 5, 5, 5, 6, 5, 5, 5, 5, 5, 5 | 0x80000000]  # Rows from the top; the first tile of inner is 5.
    rocks = [0, 0, 0, 0, 0, 2, 3, 0, 0, 0, 0, 0]
    objects = [{"id": 7, "name": "door", "type": "exit", "x": 16, "y": 16, "width": 32, "height": 16, "properties": [{"name": "to", "type": "string", "value": "town"}]}, {"id": 8, "name": "path", "x": 0, "y": 48, "polyline": [{"x": 0, "y": 0}, {"x": 16, "y": -16}]}]
    layer = lambda name, cells: {"name": name, "type": "tilelayer", "width": 4, "height": 3, "encoding": "base64", "compression": "zlib", "data": base64.b64encode(zlib.compress(pack(*cells))).decode()}
    (project / "Maps/cave.tmj").write_text(json.dumps({"orientation": "orthogonal", "width": 4, "height": 3, "tilewidth": 16, "tileheight": 16, "infinite": False, "tilesets": [{"firstgid": 1, "source": "rocks.tsx"}, {"firstgid": 5, **inner}],
        "layers": [layer("floor", floor), {"name": "over", "type": "group", "opacity": 0.5, "layers": [layer("rocks", rocks)]}, {"name": "things", "type": "objectgroup", "objects": objects}]}), encoding="utf8")
    text = lambda cells: ",\n".join(",".join(map(str, cells[i:i + 4])) for i in range(0, 12, 4))
    zipped = zlib.compressobj(9, zlib.DEFLATED, 31)
    gz = base64.b64encode(zipped.compress(pack(*rocks)) + zipped.flush()).decode()
    third = [1 if n else 0 for n in floor]
    (project / "Maps/cavern.tmx").write_text(f"""<?xml version="1.0" encoding="UTF-8"?>
<map version="1.10" orientation="orthogonal" renderorder="right-down" width="4" height="3" tilewidth="16" tileheight="16" infinite="0">
 <tileset firstgid="1" source="rocks.tsx"/>
 <layer id="1" name="floor" width="4" height="3"><data encoding="csv">
{text(third)}
</data></layer>
 <group id="4" name="over" opacity="0.5"><layer id="2" name="rocks" width="4" height="3"><data encoding="base64" compression="gzip">
   {gz}
  </data></layer></group>
 <objectgroup id="3" name="things"><object id="7" name="door" type="exit" x="16" y="16" width="32" height="16"><properties><property name="to" value="town"/></properties></object>
  <object id="8" name="path" x="0" y="48"><polyline points="0,0 16,-16"/></object></objectgroup>
</map>""", encoding="utf8")


def make(exe, d):
    project = d / "town"
    haniya(exe, "new", project, "--name", "Town", "--template", "2d")
    (project / "src/main.test.ts").unlink()
    shutil.copy(ROOT / "Tests/Fixtures/Kit2D/town.ts", project / "src/main.ts")
    files(project)
    manifest = json.loads((project / "project.haniya").read_text(encoding="utf8"))
    manifest["packages"] = {"@haniya/2d-kit": "^1.0"}
    (project / "project.haniya").write_text(json.dumps(manifest), encoding="utf8")
    haniya(exe, "scripts", project)
    return project


def press(*keys, then=1):
    return [hold(), steps(), hold(*keys), steps(), hold(), steps(then)]


def shot(d, name):
    return {"op": "capture", "path": str(d / f"{name}.png"), "overwrite": True}


def at(picture, x, y):
    """The pixel in the middle of a place in the world, at zoom 1."""
    return picture.rgb(int(x * 16), 179 - int(y * 16))


def same(picture, x, y, color, tolerance=2):
    got = at(picture, x, y)
    assert close(got, color, tolerance), f"at {x}, {y}: {got}, not {color}"


def seen(exe, flags, project, d):
    results = play(exe, flags, project, d, [steps(2), shot(d, "seen"), {"op": "step", "count": 6}, shot(d, "later")], viewport=SIZE)["results"]
    p = Picture(d / "seen.png")
    # A square of 4 x 4 pixels hangs below its place to the right, and mirrored to the left. Nothing of what lies beside it in the page shines through.
    for x in range(10):
        for y in range(10):
            inside = 1 <= x < 5 and 5 <= y < 9
            same(p, 1 + (x - 1 + 0.5) / 16, 2 + (y - 9 + 0.5) / 16, RED if inside else GREEN)
    for x in range(-6, 6):
        same(p, 2 + (x + 0.5) / 16, 2 - 2.5 / 16, GREEN)  # Green on green.
    # A panel of 32 x 16 keeps its border of 2, and its middle of 2 x 2 is stretched or repeated.
    same(p, 4 + 0.5 / 16, 1 + 0.5 / 16, RED), same(p, 4 + 1.5 / 16, 1.5, RED), same(p, 6 - 1.5 / 16, 1.5, RED), same(p, 6 + 0.5 / 16, 1.5, GREEN)
    # The upper left corner of the middle is blue, then green to the right and below.
    same(p, 4.5, 1.7, BLUE), same(p, 5.5, 1.7, GREEN), same(p, 4.5, 1.3, GREEN), same(p, 5.5, 1.3, BLUE)
    checks = [at(p, 4 + (2.5 + i) / 16, 2.5 + 7.5 / 16) for i in range(12)]
    assert all(close(c, wanted, 2) for i, c in enumerate(checks) for wanted in [(GREEN, BLUE)[(i + (not close(checks[0], GREEN, 2))) % 2]]), checks
    # Aseprite cut the empty edges away; the picture is where it was: 2 to the right, and 10 down of 16, from the lower left corner.
    same(p, 6.5 + 2.5 / 16, 1 + 5.5 / 16, RED), same(p, 6.5 + 1.5 / 16, 1 + 5.5 / 16, GREEN), same(p, 6.5 + 2.5 / 16, 1 + 6.5 / 16, GREEN), same(p, 6.5 + 5.5 / 16, 1 + 2.5 / 16, RED)
    # Tiles to the last pixel, the slope, and hedges that know their neighbours: a row of three with one below the first.
    for x in range(16):
        same(p, 2 + (x + 0.5) / 16, 9.5, WHITE if x in (0, 15) else BLUE)
    same(p, 8.8, 3.2, GRAY), same(p, 8.2, 3.8, GREEN), same(p, 7.5, 5.5, GRAY)
    for (x, y), color in {(2.5, 3.97): RED, (2.5, 3.03): YELLOW, (2.03, 3.5): RED, (2.97, 3.5): YELLOW, (3.5, 3.03): RED, (3.03, 3.5): YELLOW, (4.97, 3.5): RED, (2.5, 2.97): YELLOW, (2.5, 2.03): RED}.items():
        same(p, x, y, color)
    # What stands lower is in front.
    same(p, 17.5 + 0.5 / 16, 9 - 1.5 / 16, BLUE), same(p, 17.5 + 0.5 / 16, 9 + 0.5 / 16, WHITE)
    water = [at(Picture(d / f"{n}.png"), 14.5, 4.5) for n in ("seen", "later")]
    assert sorted(water) == sorted([BLUE, CYAN]), water
    assert at(p, 8.5, 10.4)[0] in range(126, 131), at(p, 8.5, 10.4)
    return results


def asked(exe, flags, project, d):
    results = play(exe, flags, project, d, [steps(60), *press("Q"), *press("G"), {"op": "package", "name": "@haniya/2d-kit", "question": {"names": True}}], viewport=SIZE)["results"]
    said = told(results)
    cues = [s["cue"] for s in said if "cue" in s]
    # Pictures of 3, 3, 6 and 6 steps: told once a round, and heard in the step after.
    left = [t for t, _, cue in cues if cue == "left"]
    assert [b - a for a, b in zip(left, left[1:])] == [18] * (len(left) - 1) and len(left) >= 3 and {c for _, c, _ in cues} == {"walk"}, cues
    assert [s["ended"][1] for s in said if "ended" in s] == ["fall"], said
    first, lines, ways, about, changed = [s for s in said if "cue" not in s and "ended" not in s]
    tile = first["at"]
    assert tile["tile"] == 5 and tile["solid"] and tile["data"] == {"hard": 3} and first["empty"] is None and first["cell"] == [7, 4] and first["middle"] == [7.5, 4.5] and first["solid"] == [True, False], first
    assert first["row"][:6] == [-1, first["row"][1], -1, -1, -1, -1] and all(n >= 8 for n in (first["row"][1], *first["row"][7:10])), first["row"]
    # The wall of four is one line. The slope beside it touches only its corner, and is another.
    wall, slope = (next(sorted(line["points"]) for line in lines["outlines"] if line["closed"] and p in line["points"]) for p in ([7, 7], [9, 4]))
    assert wall == [[7, 3], [7, 7], [8, 3], [8, 7]] and slope == [[8, 3], [9, 3], [9, 4]], lines["outlines"]
    assert lines["box"] == [{"points": lines["box"][0]["points"], "closed": True}] and sorted(lines["box"][0]["points"]) == [[7, 5], [7, 7], [8, 5], [8, 7]], lines["box"]
    way = ways["way"]
    assert way["complete"] and way["cells"][0] == [5, 5] and way["cells"][-1] == [9, 5] and max(y for _, y in way["cells"]) == 7 and ways["square"] == 8 and ways["wall"] is None and ways["near"]["cells"][-1] == [6, 5] and not ways["near"]["complete"], ways
    assert max(ways["dry"]) == 8 and max(ways["never"]) == 8, ways
    m = about["about"]
    assert m["bounds"] == {"x": 0, "y": 0, "width": 20, "height": 11} and [l["name"] for l in m["layers"]] == ["ground", "things"] and m["objects"][0]["data"] == {"gold": 5} and m["cell"] == [1, 1], m
    assert about["picture"]["width"] == 0.375 and about["dog"][0]["width"] == 1 and about["dog"][1]["images"] == ["dog/0", "dog/1"] and close(about["dog"][1]["ends"], [0.1, 0.15], 0.001), about
    assert changed["state"]["clip"] == "walk" and changed["state"]["image"].startswith("guy/"), changed
    answer = next(r["answer"] for r in results if r["op"] == "package")
    assert "guy/3" in answer["names"]["art"] and set(answer["clips"]) == {"walk", "fall", "sway", "dog/run", "dog/sit"} and answer["sprites"] == 10, answer


def changing(exe, flags, project, d):
    results = play(exe, flags, project, d, [steps(2), *press("K"), *press("E"), shot(d, "changed"), *press("G"), *press("N"), shot(d, "flash"), *press("R", then=3), shot(d, "back"), *press("G"), *press("X"), shot(d, "hidden")], viewport=SIZE)["results"]
    p = Picture(d / "changed.png")
    same(p, 9.2, 9.2, GRAY), same(p, 9.8, 9.8, GREEN), same(p, 10.8, 9.8, GRAY), same(p, 10.2, 9.2, GREEN)
    same(p, 7.5, 6.5, GREEN), same(p, 1.03, 0.5, WHITE), same(p, 0.5, 0.5, BLUE)
    same(p, 4.97, 3.5, YELLOW), same(p, 3.5, 3.03, YELLOW), same(p, 5.97, 3.5, RED)  # The hedge went on to the right and down.
    same(Picture(d / "flash.png"), 1 + 0.5 / 16, 2 - 0.5 / 16, WHITE)
    back, before = Picture(d / "back.png"), Picture(d / "seen.png")
    for x, y in ((9.2, 9.2), (7.5, 6.5), (0.5, 0.5), (4.97, 3.5), (7.5, 5.5), (8.8, 3.2)):
        same(back, x, y, at(before, x, y))
    same(Picture(d / "hidden.png"), 7.5, 5.5, GREEN)
    changes = [s for s in told(results) if "changed" in s]
    assert changes[0]["changed"][:2] == [None, 1] and changes[1]["changed"][0]["tile"] == 5 and changes[1]["changed"][1] is None, changes


def lit(exe, flags, project, d):
    play(exe, flags, project, d, [steps(2), *press("L", then=3), shot(d, "lit"), *press("O", then=3), shot(d, "day")], viewport=SIZE)
    p, day = Picture(d / "lit.png"), Picture(d / "day.png")
    bright = lambda x, y: sum(at(p, x, y))
    night = bright(9.5, 5.5)
    assert 70 < night < 110, night  # Behind the wall there is only the night: a tenth of green.
    assert bright(6.5, 5.5) > 2 * night and bright(9, 10.5) > night * 1.2, (bright(6.5, 5.5), bright(9, 10.5))
    assert at(p, 7.2, 5.5)[0] > 100 > at(p, 7.8, 5.5)[0], "a wall is lit on its side"
    assert bright(3.2, 9.3) < bright(3, 6.5) / 2, "the round one has no shadow"
    assert bright(4.5, 1.7) > 250, "what glows by itself is dark"
    left, right = at(p, 8.32, 10.4), at(p, 8.7, 10.4)
    assert left[0] > right[0] * 1.3, ("the side turned to the light is not brighter", left, right)
    face = p.rgb(30, 180 - 25)
    assert max(face) > 200 and face == day.rgb(30, 180 - 25), ("lamps shine on the interface", face)
    for x, y in ((9.5, 5.5), (6.5, 5.5), (7.5, 5.5)):
        same(day, x, y, at(Picture(d / "seen.png"), x, y))


def calm(exe, flags, project, d):
    """At any size and place a pixel of the art has its own colour, one of a neighbour, or something between them; nothing foreign, nothing that comes and goes."""
    ops = [steps(2), *press("Z", then=2), shot(d, "zoom"), {"op": "input", "keysDown": []}]
    play(exe, flags, project, d, ops, viewport=[317, 171])
    p = Picture(d / "zoom.png")
    # The frame of white pixels is there on all four sides of the tile, each three wide, whatever the window.
    row = [p.rgb(x, 85) for x in range(317)]
    colors = {c for c in row}
    assert all(c[0] in range(0, 256) and (c == GREEN or c == GRAY or close(c, YELLOW, 0) or c[1] >= 126 or c in (WHITE, BLUE, RED)) for c in colors), colors
    # A middle that repeats shows nothing of its border where it begins anew, at any size.
    play(exe, flags, project, d, [steps(2), *press("Z", then=2), shot(d, "repeated")], viewport=[633, 357])
    p = Picture(d / "repeated.png")
    for x in range(int((4 + 2 / 16 - 10) * 48 + 316.5) + 2, int((5 - 2 / 16 - 10) * 48 + 316.5) - 1):
        for y in range(int(178.5 - (3.25 - 2 / 16 - 5.625) * 48) + 2, int(178.5 - (2.5 + 2 / 16 - 5.625) * 48) - 1):
            assert p.rgb(x, y)[0] < 5, (x, y, p.rgb(x, y))
    play(exe, flags, project, d, [steps(2), *press("F", then=3), shot(d, "follow")], viewport=SIZE)
    follow = Picture(d / "follow.png")  # The limits hold the camera where it began.
    same(follow, 7.5, 5.5, GRAY)


def shapes(exe, flags, project, d):
    said = told(play(exe, flags, project, d, [steps(2), *press("M", "T", then=3), *press("Y")], viewport=SIZE)["results"])
    said = {k: v for s in said for k, v in s.items() if k not in ("cue", "ended")}
    for name in ("hive", "hill"):
        assert said[name]["lost"] == 0 and said[name]["way"]["complete"] and len(said[name]["lines"]) == 1 and said[name]["lines"][0][0], (name, said[name])
        cells = said[name]["way"]["cells"]
        assert cells[0] == [2, 2] and cells[-1] == [6, 2] and max(y for _, y in cells) == 7, cells  # Through the gap in the uppermost row.
    for name in ("cave", "cavern"):
        m = said[name]["about"]
        assert [(l["name"], l["alpha"]) for l in m["layers"]] == [("floor", 1), ("over/rocks", 0.5)] and m["bounds"] == {"x": 0, "y": 0, "width": 4, "height": 3}, m
        door, path = m["objects"]
        assert door["at"] == [2, 1.5] and door["size"] == [2, 1] and door["data"] == {"to": "town"} and door["kind"] == "exit" and path["points"] == [[0, 0], [1, 1]] and not path["closed"], m["objects"]
        rock = said[name]["rock"]
        assert rock["tile"] == 1 and rock["kind"] == "boulder" and rock["solid"] and rock["data"] == {"hard": 3, "says": "<ouch>"}, rock
        # A whole one, and beside it one of which the lower half is solid.
        assert len(said[name]["lines"]) == 1 and sorted(said[name]["lines"][0]["points"]) == [[1, 1], [1, 2], [2, 1.5], [2, 2], [3, 1], [3, 1.5]], said[name]["lines"]
    assert said["cave"]["cells"] == [0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0] and said["cave"]["about"]["sets"] == ["rocks", "inner"] and said["cave"]["corner"]["kind"] == "moss", said["cave"]


def refused(exe, flags, project, d):
    path = project / "src/main.ts"
    whole = path.read_text(encoding="utf8")

    def says(old, new, *words, op=()):
        assert old in whole, old
        path.write_text(whole.replace(old, new, 1), encoding="utf8")
        file = d / "refused.json"
        file.write_text(json.dumps({"viewport": SIZE, "ops": [steps(3), *op]}), encoding="utf8")
        text = json.dumps(haniya(exe, "v2", *flags, project, file, code=1), ensure_ascii=False)
        assert all(w in text for w in words), (words, text[-1500:])
    says('{ image: name, flipX', '{ image: "guy/7" + name.slice(9), flipX', "guy/7", "guy/0, guy/1")
    says('clip: "walk" }', 'clip: "wolk" }', "wolk", "walk")
    says('h: { terrain: "hedge" }', 'h: { terrain: "wood" }', "wood")
    says('"..o....', '"..Q....', "Q", "legend", "things")
    says('grid: [8, 8], pivot', 'grid: [64, 8], pivot', "64 x 8", "32 x 8")
    says('map: "yard1" }', 'map: "yard7" }', "yard7")
    path.write_text(whole, encoding="utf8")


def released(exe, flags, project, d):
    release = d / "release"
    report = haniya(exe, "build", "--cache", d / "cache", "--out", release, project)
    assert report, report
    before = (d / "seen.png").read_bytes()
    play(exe, flags, release, d, [steps(2), shot(d, "seen")], viewport=SIZE)
    assert (d / "seen.png").read_bytes() == before, "the release looks different"
    assert "Lohmann" in (release / "licenses/packages/haniya-2d-kit.txt").read_text(encoding="utf8")


def main():
    exe, *flags = sys.argv[1:]
    exe = pathlib.Path(exe).resolve()
    with tempfile.TemporaryDirectory(prefix="haniya-kit2d-") as name:
        d = pathlib.Path(name)
        project = make(exe, d)
        for check in (seen, asked, changing, lit, calm, shapes, refused, released):
            check(exe, flags, project, d)
            print("PASS", check.__name__, flush=True)


if __name__ == "__main__":
    main()
