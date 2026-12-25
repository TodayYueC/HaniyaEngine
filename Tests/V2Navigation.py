"""M4-E: the package navigation-recast: ways around walls and water, over ladders and bridges that come and go, ground made while the game
runs, a crowd, one that the physics moves, going back to the bit, and a baked mesh in a release."""
import json
import pathlib
import shutil
import sys
import tempfile

from V2Physics import LOOK, close, hold, released, steps, told, traces
from V2Scenes import haniya, play

ROOT = pathlib.Path(__file__).resolve().parents[1]


def make(exe, d, case, *packages):
    project = d / case
    haniya(exe, "new", project, "--name", case)
    (project / "src/main.test.ts").unlink()
    shutil.copy(ROOT / f"Tests/Fixtures/Navigation/{case}.ts", project / "src/main.ts")
    manifest = json.loads((project / "project.haniya").read_text(encoding="utf8"))
    manifest["packages"] = {f"@haniya/{p}": "^1.0" for p in ("navigation-recast", *packages)}
    (project / "project.haniya").write_text(json.dumps(manifest, indent=2), encoding="utf8")
    haniya(exe, "scripts", project)
    return project


def said(results):
    """What the scripts told, by its name; of several the list."""
    out = {}
    for one in told(results):
        tick = one.pop("tick")
        for name, value in one.items():
            out.setdefault(name, []).append((tick, value))
    return out


def press(*keys, then=0):
    return [hold(), steps(), hold(*keys), steps(), hold(), *([steps(then)] if then else [])]


def ways(exe, flags, project, d):
    results = play(exe, flags, project, d, [steps(), *press("G", "R"), *press("W", "T", then=3), hold("Q"), steps(70, render=True), {"op": "capture", "path": str(d / "village.png")},
                                            hold(), steps(830), *press("A", "P"), {"op": "package", "name": "@haniya/navigation-recast", "question": {"path": {"from": [0, 0, 10], "to": [0, 0, -10]}}},
                                            *press("D", then=20), *press("P"), *press("B", "H", then=20), *press("P"), *press("N", then=20), *press("P"), *press("F", then=20), *press("P"),
                                            *press("Y", then=700), *press("A"), *press("Z", then=60), *press("A")], viewport=LOOK)["results"]
    now = said(results)
    first = {name: all[0][1] for name, all in now.items() if all[0][0] == 1}
    # Through the door, on the ground, for people and for giants.
    assert first["across"]["complete"] and first["giants"]["complete"] and close([first["across"]["length"]], [20], 0.01) and all(abs(p[1]) < 0.01 for p in first["across"]["points"]), first
    assert first["water"]["plain"] == 10 and 14 < first["water"]["shy"] < 16 and first["water"]["kind"] == "water" and first["water"]["dry"]["area"] == "", first["water"]
    assert first["roof"]["complete"] and first["roof"]["links"] == [[True, 1]] and close(first["roof"]["points"][-1], [12, 3, 12], 0.01), first["roof"]
    assert not first["island"]["reached"] and close(first["island"]["near"]["points"][-1], [19.5, 0, -0.75], 0.6), first["island"]
    assert first["nowhere"] == [None, None, None], first["nowhere"]
    blocked, open_ = first["ray"]
    assert blocked["blocked"] and close(blocked["point"], [5, 0, 0.7], 0.1) and close(blocked["normal"], [0, 0, 1], 0.01) and not open_["blocked"] and close(open_["point"], [5, 0, 8], 0.01), first["ray"]
    assert close([first["wall"]["distance"]], [1.3], 0.1) and first["random"]["far"] <= 4 and first["random"]["different"] == 50 and first["random"]["any"], (first["wall"], first["random"])
    # The crowd comes through the door, and the one climbs onto the roof.
    crossing = now["crossing"][0][1]
    assert crossing["ladder"] and close(crossing["to"], [12, 3, 9.6], 0.3) and 0.5 < crossing["seconds"] < 1.5, crossing
    arrived = [a for t, a in now["arrived"] if t < 910]
    assert len(arrived) == 41 and all(a["reached"] for a in arrived), len(arrived)
    assert sum(close(a["at"], [12, 3, 12], 0.2) for a in arrived) == 1 and all(a["at"][2] < 0 or a["at"][1] > 2.9 for a in arrived), arrived
    answers = [n for _, n in now["now"]]
    before, shut, bridged, dropped, reopened = answers
    assert before["door"] and not before["bridge"] and before["hill"] is None, before
    # A door that closes ends every way through it; a bridge leads around it, hills came, and it goes again.
    assert not shut["door"] and shut["known"] is False, shut
    assert bridged["bridge"] and bridged["door"] and bridged["hill"][0] and bridged["hill"][2] > 28, bridged
    assert not dropped["bridge"] and not dropped["door"] and dropped["known"] is False, dropped
    assert reopened["door"] and not reopened["bridge"], reopened
    # Somewhere it cannot get to: as close as it can, and it says so.
    last = [a for _, a in now["arrived"]][-1]
    near, far = [a for _, a in now["agent"]][-2:]
    assert not last["reached"] and near["partial"] and near["arrived"] and near["at"][0] > 19 and far["partial"], (last, near, far)
    asked = next(r["answer"] for r in results if r["op"] == "package")
    assert asked["agents"] == 41 and asked["path"]["complete"] and asked["meshes"]["people"]["pieces"] > 10 and asked["meshes"]["people"]["waiting"] == 0, asked
    assert not any(r.get("skipped") for r in results), results


def moved_by_physics(exe, flags, project, d):
    now = said(play(exe, flags, project, d, [steps(), *press("E", then=30), *press("U", then=400), *press("A")])["results"])
    at = now["agent"][0][1]["at"]
    assert now["arrived"][0][1]["reached"] and close(at, [-5, 0, -6], 0.3), now


def again(exe, flags, project, d):
    """Gone on from before, with walkers on their way, pieces on theirs and a door that just moved, every bit is the same; and from a file in another run."""
    ops = [steps(), *press("G", "R"), *press("W", "T")]
    for before, wait in (((), 20), (("D",), 60), ((), 1), (("H", "F"), 30)):
        ops += [steps(wait), hold(*before), steps(), hold("C", "L"), steps(), hold("L"), steps(90), hold("V"), steps(), hold("L"), steps(91), hold()]
    seen = traces(play(exe, flags, project, d, ops)["results"])
    assert len(seen) == 12, len(seen)
    for i in range(0, 12, 3):
        first, second = seen[i] | seen[i + 1], seen[i + 2]
        wrong = [int(k) for k in second if second[k] != first.get(k)]
        assert len(second) == 91 and not wrong, f"round {i // 3} goes on differently after going back, first at step {min(wrong) if wrong else None} of {min(map(int, second))}"
    start = [steps(), *press("G", "R"), *press("W", "T", then=40), *press("D", then=1)]
    first = traces(play(exe, flags, project, d, [*start, hold("C", "L"), steps(), hold("L", "S"), steps(90)], data=str(d / "kept"))["results"])
    second = traces(play(exe, flags, project, d, [steps(30), hold("O"), steps(), hold(), steps(20, render=True), hold("L"), steps(50)], data=str(d / "kept"))["results"])
    first = first[0] | first[1]
    assert len(second[0]) == 50 and second[0] == {k: first.get(k) for k in second[0]}, "goes on differently in another run"


def plains(exe, flags, project, d):
    """A mesh that was made while the game was built is the one that the ground gives at the start, and what comes later goes on top of it."""
    results = play(exe, flags, project, d, [steps(3), *press("T"), *press("W", then=60), *press("E"), *press("G", then=300), {"op": "package", "name": "@haniya/navigation-recast"}])["results"]
    first, second = told(results)
    baked, own = first["long"]
    assert baked == own and baked["complete"] and 282 < baked["length"] < 290 and baked["off"] < 0.1 and abs(first["at"]) < 0.1, first
    around, none = second["around"]
    assert around["complete"] and around["length"] > 60 and around["off"] < 0.2 and none is None, second
    state = results[-1]["answer"]
    assert state["agents"] == 1000 and state["meshes"]["baked"]["pieces"] == 400, state
    return first, second


def wrong(exe, flags, d):
    """What is not right is said with the name of the thing and what to do."""
    project = d / "wrong"
    haniya(exe, "new", project, "--name", "wrong")
    (project / "src/main.test.ts").unlink()
    manifest = json.loads((project / "project.haniya").read_text(encoding="utf8"))
    (project / "project.haniya").write_text(json.dumps(manifest | {"packages": {"@haniya/navigation-recast": "^1.0"}}), encoding="utf8")
    for before, code, *parts in (
        ('nav.mesh("p");', 's.add("crate", {}).with(Block, { kind: "round" })', "crate", '"box" or "cylinder"', '"round"'),
        ('', 's.add("guard", {}).with(Agent)', "guard", "there is no navigation mesh yet", "nav.mesh("),
        ('nav.mesh("p");', 's.add("guard", {}).with(Agent, { mesh: "q" })', "guard", 'no navigation mesh "q"', "there are: p"),
        ('nav.mesh("p");', 's.add("guard", {}).with(Agent, { filter: "dry" })', "guard", 'no filter "dry"', "nav.filter"),
        ('nav.mesh("p", { height: 0.5, climb: 0.1, rise: 0.3 });', '', "rise is too coarse"),
        ('nav.mesh("p", { baked: "nothing" });', '', "nothing"),
    ):
        (project / "src/main.ts").write_text(f'''import {{ defineScene }} from "@haniya/engine";
import {{ Agent, Block, nav }} from "@haniya/navigation-recast";
{before}
defineScene("main", (s) => {{ {code}; }});
void [Agent, Block, nav];
''', encoding="utf8")
        (d / "wrong.json").write_text(json.dumps({"viewport": LOOK, "ops": [steps(2)]}), encoding="utf8")
        text = json.dumps(haniya(exe, "v2", *flags, project, d / "wrong.json", code=1)).replace('\\"', '"')
        assert all(p in text for p in parts), (before, code, text[-1500:])


def main():
    flags = [a for a in sys.argv[1:] if a.startswith("--")]
    exe = pathlib.Path(next(a for a in sys.argv[1:] if not a.startswith("--"))).resolve()
    with tempfile.TemporaryDirectory(prefix="haniya-navigation-") as folder:
        d = pathlib.Path(folder)
        project = make(exe, d, "village", "physics-jolt")
        ways(exe, flags, project, d)
        moved_by_physics(exe, flags, project, d)
        again(exe, flags, project, d)
        wrong(exe, flags, d)

        project = make(exe, d, "plains")
        played = plains(exe, flags, project, d)
        release = d / "Release"
        haniya(exe, "build", "--cache", d / "cache", "--out", release, project)
        assert plains(exe, flags, release, d) == played, "the release plays differently"
        released(release, "navigation_recast", "jolt", ["Mikko Mononen"])
    print("navigation ok")


if __name__ == "__main__":
    main()
