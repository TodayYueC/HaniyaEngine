"""M2-F: Samples/Games/StylizedBay. Its own tests play a whole evening. Then the loop of an AI without a window: look at the
picture, pick a pixel and follow it to the TypeScript that made it, change the shader of what was picked, and check that
this changed and nothing else did, neither in the picture nor in the game."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile

from Pictures import Picture

REPO = Path(__file__).resolve().parents[1]
BAY = REPO / "Samples/Games/StylizedBay"
SIZE = (640, 360)
CALM = [{"op": "settings", "settings": {"antialias": {}}}]  # One frame is one picture, without a history.


def haniya(exe, *args, ok=True):
    r = subprocess.run([str(exe), *map(str, args)], capture_output=True, encoding="utf8", timeout=300)
    try:
        answer = json.loads(r.stdout)
    except ValueError:
        raise AssertionError(f"{args}: exit {r.returncode}\n{r.stdout[-2000:]}{r.stderr[-2000:]}") from None
    assert (r.returncode == 0 and answer["ok"]) == ok, answer
    return answer["result"]


def request(exe, flags, d, ops):
    path = d / "request.json"
    path.write_text(json.dumps({"seed": 1, "viewport": SIZE, "ops": ops}), encoding="utf8")
    return haniya(exe, "v2", *flags, BAY, path)["results"]


def play(exe, flags, d):
    r = haniya(exe, "test", *flags, BAY)
    print("played:", ", ".join(f"{t['test']} ({t['steps']} steps)" for t in r["tests"]))
    assert r["passed"] >= 3 and not r["failed"], r


def loop(exe, flags, d):
    shot = lambda name: {"op": "capture", "path": str(d / name)}
    grid = [(x, y) for y in range(8, SIZE[1], 16) for x in range(8, SIZE[0], 16)]
    seen = request(exe, flags, d, [*CALM, {"op": "step", "count": 60}, shot("before.png"), *({"op": "query", "x": x, "y": y} for x, y in grid)])[3:]
    assert not seen[0]["fallbacks"] and not seen[0]["skipped"], seen[0]
    hits = {at: r["hit"] for at, r in zip(grid, seen)}
    members = {h["origin"]["member"].split("/")[0] for h in hits.values() if h}
    print("in the picture:", sorted(members))
    assert {"boat", "sea", "ground", "village"} <= members, members

    # What was picked leads to the line that made it, to its material and by that to the shader.
    sea = next(h for h in hits.values() if h and h["origin"]["member"] == "sea")
    assert sea["material"] == "look.water" and sea["origin"]["object"] and not sea["origin"]["system"], sea
    file, line = sea["origin"]["location"].split(":")[:2]
    assert (BAY / file).suffix in (".ts", ".js") and "add(" in (BAY / file).read_text("utf8").splitlines()[int(line) - 1], sea

    source, side = (BAY / "Shaders/water.slang").read_text("utf8"), json.loads((BAY / "Shaders/water.shader.json").read_text("utf8"))
    change = "    s.roughness = lerp(0.12, 0.9, foam);"
    assert source.count(change) == 1
    shader = lambda code: {"op": "shader", "name": "water", "code": code, **side}
    red = source.replace(change, change + "\n    s.albedo = float4(0.9, 0.05, 0.02, 1.0);")
    broken = source.replace(change, change + "\n    s.albedo = nothing;")
    where = broken[:broken.index("s.albedo = nothing")].count("\n") + 1
    record, stop, check = {"op": "recordStart"}, {"op": "recordFinish", "path": str(d / "replay.json")}, {"op": "replay", "path": str(d / "replay.json")}
    r = request(exe, flags, d, [*CALM, record, {"op": "step", "count": 60}, shader(red), shot("red.png"), shader(broken), shot("kept.png"), shader(source), shot("back.png"), stop, check])
    after, failed, kept, back, replay = r[3], r[5], r[6], r[8], r[10]
    assert r[4]["colorHash"] == kept["colorHash"] != seen[0]["colorHash"], "a broken shader keeps the last one that worked"
    message = json.dumps(failed)
    assert after["ok"] and not failed["ok"] and "water" in message and str(where) in message and "nothing" in message, failed
    assert back["colorHash"] == seen[0]["colorHash"], "the old shader gives exactly the old picture"
    assert replay["matches"], replay

    before, now = Picture(d / "before.png"), Picture(d / "red.png")
    distance = {at: max(abs(a - b) for a, b in zip(before.rgb(*at), now.rgb(*at))) for at in grid}
    water = [distance[at] for at in grid if hits[at] and hits[at]["origin"]["member"] == "sea"]
    rest = [distance[at] for at in grid if not hits[at] or hits[at]["origin"]["member"].split("/")[0] in ("ground", "boat", "village")]
    print(f"changed: {sum(v > 40 for v in water)} of {len(water)} points of the sea, {sum(v > 12 for v in rest)} of {len(rest)} elsewhere")
    assert len(water) > 80 and sum(v > 40 for v in water) > 0.9 * len(water), sorted(water)
    # A little red light comes along through bloom; the interface over the sea is not counted on either side.
    assert len(rest) > 100 and sum(v > 12 for v in rest) <= 0.03 * len(rest), sorted(rest)


def main():
    flags = [a for a in sys.argv[1:] if a.startswith("--")]
    exe = Path([a for a in sys.argv[1:] if not a.startswith("--")][0]).resolve()
    with tempfile.TemporaryDirectory(prefix="haniya-bay-") as td:
        for check in (play, loop):
            check(exe, flags, Path(td))
    print("StylizedBay: all passed")


if __name__ == "__main__":
    main()
