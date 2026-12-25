"""M4-B: the packages physics-jolt and physics-box2d in games: what happens in them, going back to the bit, across runs, and in releases."""
import json
import pathlib
import shutil
import sys
import tempfile

from V2Scenes import haniya, play

ROOT = pathlib.Path(__file__).resolve().parents[1]
LOOK = [960, 540]


def make(exe, d, case, package):
    project = d / case
    haniya(exe, "new", project, "--name", case)
    (project / "src/main.test.ts").unlink()
    shutil.copy(ROOT / f"Tests/Fixtures/Physics/{case}.ts", project / "src/main.ts")
    if case == "basics":
        (project / "assets").mkdir(exist_ok=True)
        shutil.copy(ROOT / "Samples/Models/lodge.glb", project / "assets/lodge.glb")
    manifest = json.loads((project / "project.haniya").read_text(encoding="utf8"))
    manifest["packages"] = {f"@haniya/{package}": "^1.0"}
    (project / "project.haniya").write_text(json.dumps(manifest, indent=2), encoding="utf8")
    haniya(exe, "scripts", project)  # Checks the types of the packages as well.
    return project


def hold(*keys):
    return {"op": "input", "keysDown": [f"Key{k}" for k in keys]}


def steps(count=1, **more):
    return {"op": "step", "count": count, **more}


def told(results, word="told"):
    """What the scripts said, by the step in which they did."""
    return [json.loads(line[len(word) + 1:]) for r in results for line in r.get("log", "").split("\n") if line.startswith(word + " ")]


def close(a, b, by=0.05):
    return all(abs(x - y) <= by for x, y in zip(a, b))


def basics(exe, flags, project, d, name="basics"):
    shot = lambda n: {"op": "capture", "path": str(d / f"{name}{n}.png")}
    results = play(exe, flags, project, d, [steps(120), hold("T"), steps(), hold(), steps(179, render=True), shot(1), hold("R", "T", "D"), steps(render=True), shot(2),
                                            {"op": "package", "name": "@haniya/physics-jolt", "question": {"penetrations": 0.03}}], viewport=LOOK)["results"]
    before, now = told(results)
    asked, = told(results, "asked")
    # A tower of ten stands, one box holds on the slope and the other has slid off it.
    assert close(now["crate0"], [0, 0.5, 0]) and close(now["crate9"], [0, 9.5, 0], 0.1), now
    assert now["rough"][1] > 3 and now["smooth"][1] < 0.6, now
    assert (now["entered"], now["left"]) == (1, 0) and now["strongest"] > 500, now
    # Layers: what may not meet does not. A ball falls through a ring that was baked in convex parts.
    assert now["stopped"][1] > 2 and now["through"][1] < 0.3 and now["dropped"][1] < 0.5, now
    assert now["carried"][0] > 3 and now["rider"][1] > 3.5 and now["bullet"][0] > 16, now
    assert now["visitor"][1] > 1, "fell through a model from a file"
    assert before["guest"] > 2 and 1 < now["guest"] < before["guest"] - 0.9, (before["guest"], now["guest"])
    assert close(asked["down"][:1], [10]) and asked["down"][1] and asked["none"] is None and asked["many"][1] is None and close([asked["many"][0], asked["many"][2]], [10, 17.9]), asked
    assert close([asked["wide"], asked["debris"], asked["sensors"]], [9.5, 19.5, 18]) and asked["inside"] == 10 and asked["touching"] == 2, asked
    assert not now["deep"] and results[-1]["answer"]["penetrations"] == [], results[-1]
    assert (d / f"{name}1.png").read_bytes() != (d / f"{name}2.png").read_bytes(), "the shapes were not drawn"
    return before, now, asked


def machines(exe, flags, project, d):
    results = play(exe, flags, project, d, [steps(200), hold("T"), steps(), hold(), steps(197), hold("F"), steps(), hold(), steps(20), hold("X"), steps(), hold(), steps(100),
                                            hold("T"), steps(), {"op": "package", "name": "@haniya/physics-jolt"}])["results"]
    a, b = told(results)
    assert 2.3 < a["bridge"][1] < 2.95 and close(a["hanging"], [-3, 4, 0]) and not a["broke"] and b["broke"] == 1, (a, b)
    assert close(a["fan"], [0, 0, 3]) and close(a["piston"], [6, 3, -8]), a
    assert a["grounded"] and a["walker"][1] > 1 and a["crate"][0] > 11, a
    assert a["speed"] > 4 and a["wheel"][0] and a["car"][2] < 14 and abs(b["speed"]) < 0.1 and b["car"][0] < 15, (a, b)
    state = results[-1]["answer"]
    assert (state["vehicles"], state["characters"], state["soft"], state["joints"]) == (1, 2, 2, 25), state


def sheets(exe, flags, project, d):
    """Cloth that comes and goes every ten steps leaves nothing behind."""
    results = play(exe, flags, project, d, [steps(31), {"op": "memory"}, steps(300), {"op": "memory"}])["results"]
    first, last = (r["resources"] for r in results if "resources" in r)
    assert first == last, (first, last)


def flat(exe, flags, project, d):
    results = play(exe, flags, project, d, [steps(30), hold("T"), steps(), hold(), steps(200), hold("T"), steps(), hold("F"), steps(), hold(), steps(5), hold("T"), steps(),
                                            {"op": "package", "name": "@haniya/physics-box2d", "question": {"penetrations": 0.4}}])["results"]
    a, b, c = told(results)
    assert a["root"] == 12, "a table that was kept with gen.data"
    assert close(b["top"], [-240, 119.9], 6) and 14 < b["star"][1] < 19 and close([b["star"][1]], [b["fromMesh"][1]], 0.1), b
    assert a["riser"][1] > 110 and close([b["riser"][1]], [97], 0.2) and close([b["swing"][1]], [97], 0.2), "a platform that is solid from above only"
    assert b["ghost"][1] < -500 and b["car"][0] > 200 and close([b["seesaw"]], [-0.4], 0.02) and b["runner"][1] > 30, b
    assert b["entered"] and b["stood"] > 50 and (b["broke"], c["broke"]) == (0, 1), (b, c)
    assert close(a["down"], [188.1, 0, 1], 0.2) and b["all"] >= 8 and b["box"] == 2 and b["contacts"] >= 3, (a, b)
    assert results[-1]["answer"]["penetrations"] == [], results[-1]


def traces(results):
    out = []
    for r in results:
        out.append(dict(line.split()[1:] for line in r.get("log", "").split("\n") if line.startswith("trace")))
    return [t for t in out if t]


def again(exe, flags, project, d):
    """From four moments, falling, driving and at rest: gone on from again, every bit is the same. And from a file, in another run."""
    ops = []
    for wait in (12, 100, 180, 200):
        ops += [steps(wait), hold("C", "L"), steps(), hold("L"), steps(90), hold("V"), steps(), hold("L"), steps(91), hold()]
    seen = traces(play(exe, flags, project, d, ops)["results"])
    assert len(seen) == 12, len(seen)
    for i in range(0, 12, 3):
        first, second = seen[i] | seen[i + 1], seen[i + 2]
        assert len(second) == 91 and second == {k: first.get(k) for k in second}, f"{project.name} goes on differently after going back at step {min(map(int, second))}"
    first = traces(play(exe, flags, project, d, [steps(100), hold("C", "L"), steps(), hold("L", "S"), steps(90)], data=str(d / "kept"))["results"])
    second = traces(play(exe, flags, project, d, [steps(30), hold("O"), steps(), hold(), steps(20, render=True), hold("L"), steps(50)], data=str(d / "kept"))["results"])
    first = first[0] | first[1]
    assert len(second[0]) == 50 and second[0] == {k: first.get(k) for k in second[0]}, f"{project.name} goes on differently in another run"


def released(release, library, other, authors):
    """The library that the game uses with its licences, and nothing of the other one."""
    files = [p for p in release.rglob("*") if p.is_file()]
    names = [p.relative_to(release).as_posix() for p in files]
    licences = "".join(p.read_text(encoding="utf8") for p in files if "licenses/packages" in p.as_posix())
    assert any(library in n for n in names) and not any(other in n.lower() for n in names), names
    assert all(a in licences for a in authors), licences[:2000]


def main():
    flags = [a for a in sys.argv[1:] if a.startswith("--")]
    exe = pathlib.Path(next(a for a in sys.argv[1:] if not a.startswith("--"))).resolve()
    with tempfile.TemporaryDirectory(prefix="haniya-physics-") as folder:
        d = pathlib.Path(folder)
        project = make(exe, d, "basics", "physics-jolt")
        played = basics(exe, flags, project, d)
        release = d / "Release"
        haniya(exe, "build", "--cache", d / "cache", "--out", release, project)
        assert basics(exe, flags, release, d, "release") == played, "the release plays differently"
        released(release, "physics_jolt", "box2d", ["Jorrit Rouwe", "Khaled Mamou"])

        project = make(exe, d, "machines", "physics-jolt")
        machines(exe, flags, project, d)
        again(exe, flags, project, d)

        sheets(exe, flags, make(exe, d, "sheets", "physics-jolt"), d)

        project = make(exe, d, "flat", "physics-box2d")
        flat(exe, flags, project, d)
        again(exe, flags, project, d)
        release = d / "Release2D"
        haniya(exe, "build", "--cache", d / "cache", "--out", release, project)
        flat(exe, flags, release, d)
        released(release, "physics_box2d", "jolt", ["Erin Catto"])
    print("physics ok")


if __name__ == "__main__":
    main()
