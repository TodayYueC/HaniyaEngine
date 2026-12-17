"""Run with: python Tests/ModuleCommand.py <path-to-haniya>"""
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


def run(exe, project, seed, ops):
    request = project.parent / "request.json"
    request.write_text(json.dumps({"seed": seed, "ops": ops}), encoding="utf-8")
    proc = subprocess.run([exe, "module", project, request], capture_output=True, timeout=120)
    assert proc.returncode == 0, (proc.stdout, proc.stderr)
    response = json.loads(proc.stdout)
    assert response["ok"], response
    data = response["result"]
    assert data["backend"] == "vulkan" and data["viewport"] == [320, 180], data
    assert all(s["ok"] for s in data["shaders"]), data["shaders"]
    results = data["results"]
    assert [r["op"] for r in results] == [o["op"] for o in ops]
    for result in results:
        if "frameKey" in result:
            assert not result["fallbacks"] and not result["skipped"], result
    return results


def check_hit(project, result, module, mesh):
    hit = result["hit"]
    assert result["id"] > 0 and 0 <= result["depth"] <= 1, result
    assert hit["mesh"] == mesh and hit["meshVersion"] > 0 and hit["materialGeneration"] > 0
    file = f"Modules/{module}.lua"
    lines = (project / file).read_text(encoding="utf-8").splitlines()
    line = next(i for i, text in enumerate(lines, 1) if "-- " + mesh in text)
    assert hit["origin"] == {"module": module, "system": module + ".build",
                             "location": f"{file}:{line}", "tick": 0}, hit


def street(exe, project):
    source = (project / "Shaders/glow.slang").read_text(encoding="utf-8")
    broken = source.replace("* strength", "* missingStrength")
    line = next(i for i, text in enumerate(broken.splitlines(), 1) if "missingStrength" in text)
    fixed = source.replace("* strength", "* strength * 0.0")
    signal = {"op": "query", "mesh": "signal"}
    results = run(exe, project, 2024, [
        {"op": "step", "count": 60}, signal,
        {"op": "action", "name": "glow", "value": 1}, {"op": "step", "count": 1},
        {"op": "action", "name": "glow", "value": 0}, {"op": "step", "count": 30},
        signal, {"op": "reload", "name": "glow", "code": broken}, signal,
        {"op": "reload", "name": "glow", "code": fixed}, signal,
        {"op": "reload", "name": "glow"}, signal,
    ])
    plain = results[1]
    before, failure, unchanged, repair, after, restore, restored = results[6:]
    check_hit(project, plain, "street", "signal")
    check_hit(project, before, "street", "signal")
    assert plain["hit"]["material"] == "signal" and plain["frameKey"]["tick"] == 60
    assert before["hit"]["material"] == "signal glow" and before["hit"]["shader"] == "glow"
    assert 0 < before["depth"] < 1 and before["frameKey"]["tick"] == 91
    assert before["frameKey"]["frame"] > plain["frameKey"]["frame"]
    assert all(r["frameKey"] == before["frameKey"] for r in results[6:])
    assert not failure["ok"] and failure["diagnostic"]["file"] == "Shaders/glow.slang"
    assert failure["diagnostic"]["line"] == line and failure["diagnostic"]["message"]
    assert failure["changedPixels"] == 0 and unchanged == before
    assert failure["shaderVersion"] == before["hit"]["shaderVersion"] == 1
    assert repair["ok"] and repair["changedPixels"] > 0 and before["rgba"] != after["rgba"]
    assert repair["colorHash"] == after["colorHash"] != before["colorHash"]
    assert repair["shaderVersion"] == after["hit"]["shaderVersion"] == 2
    assert restore["ok"] and restore["shaderVersion"] == 3
    assert restored["colorHash"] == before["colorHash"]
    for result in (failure, repair, restore):
        assert result["sameIds"] and result["sameDepth"] and result["outsideShaderPixels"] == 0


def transit(exe, project):
    _, stop, train, background = run(exe, project, 77, [
        {"op": "step", "count": 60}, {"op": "query", "mesh": "stop"},
        {"op": "query", "mesh": "train"}, {"op": "query", "x": 0, "y": 0},
    ])
    check_hit(project, stop, "transit", "stop")
    check_hit(project, train, "transit", "train")
    assert train["hit"]["material"] == "train" and stop["hit"]["material"] == "stop"
    assert train["frameKey"] == stop["frameKey"] == background["frameKey"]
    assert train["id"] != stop["id"] and background["id"] == 0 and background["hit"] is None


def foundry(exe, project):
    request = json.loads((project / "observe.json").read_bytes())
    file = project / "Modules/foundry.lua"
    source = file.read_text(encoding="utf8")
    def edit(tile):
        return {"op": "reloadModule", "name": "foundry", "code": source.replace("tile=8", f"tile={tile}")}
    query_crate, query_sign = request["ops"][-2:]
    results = run(exe, project, request["seed"], request["ops"] + [
        edit(0), {"op": "step", "count": 1}, query_sign,
        edit(4), {"op": "describe"}, query_sign, query_crate, edit(8), query_sign,
    ])
    description, _, crate, sign, failed, _, unchanged, repair, changed, image, same_crate, restore, restored = results
    assert not failed["ok"] and "foundry.lua:6" in json.dumps(failed["diagnostic"])
    assert unchanged["colorHash"] == sign["colorHash"] and unchanged["hit"] == sign["hit"]
    assert repair["ok"] and restore["ok"] and restore["reloads"] == 2
    assert same_crate["hit"] == crate["hit"] and same_crate["rgba"] == crate["rgba"]
    assert image["frameKey"]["tick"] == unchanged["frameKey"]["tick"] == restored["frameKey"]["tick"]
    assert restored["colorHash"] == sign["colorHash"]
    assert description["operators"]["paint"]["inputs"] == 2
    assert description["operators"]["paint"]["owner"] == "builtin"
    assert description["operators"]["box"]["output"] == "model"
    graph = {node["key"]:node for node in description["generators"]}
    assert graph["sign"]["inputs"] == ["board", "tiles"]
    for key, item in (("sign", sign), ("crate", crate)):
        assert item["hit"]["origin"]["member"] == key
        assert item["hit"]["mesh"] == key and item["id"] > 0
    assert crate["frameKey"] == sign["frameKey"] and crate["id"] != sign["id"]
    assert file.read_text(encoding="utf8") == source
    assert image["colorHash"] != sign["colorHash"] and image["id"] == sign["id"]
    for node in changed["generators"]:
        old = graph[node["key"]]
        assert old["id"] == node["id"]
        assert (old["recipe"] != node["recipe"]) == (node["key"] in {"tiles", "sign"})
        assert (old["digest"] != node["digest"]) == (node["key"] in {"tiles", "sign"})


def cutout(exe, project):
    request = json.loads((project / "observe.json").read_bytes())
    source = (project / "Modules/cutout.lua").read_text(encoding="utf8")
    broken = source.replace("2,-2, 2,1", "2,1, 2,-2")
    edits = [{"op":"reloadModule", "name":"cutout", "code":broken},
             {"op":"step", "count":1}, {"op":"query", "mesh":"housing"}]
    _, badge, housing, left, right, failure, _, after = run(exe, project, request["seed"], request["ops"] + edits)
    assert not failure["ok"] and "self-intersection" in json.dumps(failure["diagnostic"])
    assert after["colorHash"] == housing["colorHash"] and after["hit"] == housing["hit"]
    assert badge["hit"]["origin"]["member"] == "badge"
    assert housing["hit"]["origin"]["member"] == "housing"
    assert badge["id"] != housing["id"]
    for hole in (left, right):
        assert hole["id"] == 0 and hole["hit"] is None


if __name__ == "__main__":
    executable = Path(sys.argv[1]).resolve()
    games = Path(__file__).resolve().parents[1] / "Samples/Games"
    with tempfile.TemporaryDirectory() as temp:
        street(executable, shutil.copytree(games / "Street", Path(temp) / "one"))
        transit(executable, shutil.copytree(games / "Transit", Path(temp) / "two"))
        foundry(executable, shutil.copytree(games / "Foundry", Path(temp) / "three"))
        cutout(executable, shutil.copytree(games / "Cutout", Path(temp) / "four"))
