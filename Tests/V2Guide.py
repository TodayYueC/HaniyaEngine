"""M3-N: somebody who knows only the name of the program finds everything about v2 in what it prints, and what it prints works."""
import json
from pathlib import Path
import re
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]


def request_of(folder, content):
    file = folder / "request.json"
    file.write_text(json.dumps(content), encoding="utf8")
    return file


def main():
    exe, flags = Path(sys.argv[1]).resolve(), sys.argv[2:]

    def call(*args, good=True, cwd=None):
        done = subprocess.run([str(exe), *map(str, args)], capture_output=True, text=True, encoding="utf8", timeout=300, cwd=cwd)
        said = json.loads(done.stdout)
        assert said["ok"] is good, f"{args}: {said} {done.stderr}"
        return said["result"] if good else said

    # Without a word, with "describe" and after any error, the way leads to v2.
    start = call()
    assert start == call("describe") and set(start["commands"]) == {"build", "describe", "dts", "edit", "new", "pack", "preview", "profile", "relay", "scripts", "serve", "test", "trace", "v2", "verify"}
    assert ".lua" not in json.dumps({k: v for k, v in start.items() if k != "old"}) and "scene.json" not in json.dumps(start)
    assert "commands" in call("describe", "v1") and "simulate scene replay" in call("describe", "v1")["commands"]
    lost = call("fly", good=False)
    assert "no command fly" in lost["error"] and "preview" in lost["error"] and lost["help"] == "haniya describe", lost
    for command in set(start["commands"]) - {"describe", "dts"}:
        said = call(command, good=False)
        assert said["error"].startswith(f"usage: haniya {command} ") and said["help"] == f"haniya describe {command}", said
    assert "project.haniya not found" in call("preview", ROOT / "Tests", good=False)["error"]

    # The guide knows every operation the code has, and no other.
    v2 = call("describe", "v2")
    code = (ROOT / "Apps/V2HostOps.cpp").read_text(encoding="utf8")
    assert set(re.findall(r'kind == "(\w+)"', code)) == set(v2["operations"])
    assert all(about["takes"]["op"] == name for name, about in v2["operations"].items())
    edits = call("describe", "edit")["requests"]
    code = "".join(p.read_text(encoding="utf8") for p in (ROOT / "Engine/Operations").rglob("*.cpp"))
    assert set(edits) == {name for name in re.findall(r'op == "(\w+)"', code)}, set(re.findall(r'op == "(\w+)"', code))

    found = call("dts", "--find", "capsule")["declarations"]
    assert found and all("capsule" in each for each in found) and sum(map(len, found)) < 4000
    assert "no declaration" in call("dts", "--find", "nothing like this", good=False)["error"]

    # The options of a packed game are those that its program reads.
    code = (ROOT / "Apps/V2VulkanPlayer.cpp").read_text(encoding="utf8")
    said = {option.split()[0] for option in call("describe", "player")["options"]}
    assert said == set(re.findall(r'a == "(--[a-z]*)"', code)) - {"--v2", "--smoke"}, said
    assert "player" not in start and "describe player" in start["more"]

    # Shaders: what the guide says about files is what the program reads, and every hook there is has its place.
    shaders = call("describe", "shaders")
    code = (ROOT / "Apps/V2Shaders.hpp").read_text(encoding="utf8")
    assert set(shaders["beside"]) | {"params"} == set(re.findall(r'meta.contains\("(\w+)"\)', code))
    assert set(shaders["hooks"]) == set(shaders["kinds"]["hooks"]), shaders["kinds"]
    named = "\n".join(shaders["types"])
    assert "struct Surface {" in named and "uint layers;" in named and "// towards the camera" in named and "_haniya" not in named
    assert any("float3 worldPosition(float2 uv, float depth);" in f for f in shaders["functions"]['pass and compute with #include "haniya/scene.slang"'])
    assert len(json.dumps(shaders)) < 30000

    with tempfile.TemporaryDirectory(prefix="haniya guide 向导 ") as d:
        root = Path(d)
        game = root / "Mein Spiel \"1\"" if sys.platform != "win32" else root / "我的 Game"
        made = call("new", game)
        assert "src/main.ts" in made["files"] and json.loads((game / "project.haniya").read_text(encoding="utf8"))["name"] == game.name
        assert "not empty" in call("new", game, good=False)["error"]
        text = root / "engine.d.ts"
        call("dts", "--out", text, game)
        assert '"left"' in text.read_text(encoding="utf8") and "defineScene" in text.read_text(encoding="utf8"), "the actions of the project are missing"
        assert "3d or 2d" in call("new", "--template", "4d", root / "other", good=False)["error"]
        call("new", "--template", "2d", root / "flat")
        # A test makes dist/ itself, here and whenever a source has changed.
        for made in (root / "flat", game):
            tested = call("test", *flags, made)
            assert tested["passed"] == 1 and tested["failed"] == 0 and tested["typescript"]["changed"] == 4, tested
            assert "typescript" not in call("test", *flags, made)
        assert (game / ".haniya/engine.d.ts").read_bytes() == text.read_bytes()
        code = (game / "src/main.ts").read_text(encoding="utf8")
        (game / "src/main.ts").write_text(code + "const wrong: number = 'text';\nconsole.log(`new code ${wrong}`);\n", encoding="utf8")
        place = f"src/main.ts:{code.count(chr(10)) + 1}:7: TS2322"
        assert place in call("test", *flags, game, good=False)["error"]
        looked = call("v2", *flags, game, request_of(root, {"ops": [{"op": "step"}]}))  # Looking does not wait for the types.
        assert looked["typescript"]["changed"] and "new code text" in json.dumps(looked["log"]), looked
        assert place in call("build", "--cache", root / "cache", game, good=False)["error"]
        (game / "src/main.ts").write_text(code, encoding="utf8")
        # Without source maps nobody knows who wrote dist/, so it is not touched, and the answer says that it is old.
        for each in (game / "dist").glob("*.map"):
            each.unlink()
        looked = call("v2", *flags, game, request_of(root, {"ops": [{"op": "step"}]}))
        assert "dist/main.js is not what its source gives" in looked["typescript"]["outOfDate"] and "new code text" in json.dumps(looked["log"]), looked
        call("scripts", game)

        # Every operation as the guide writes it, in one game.
        (game / "Shaders").mkdir()
        (game / "Shaders/water.slang").write_text("void surface(inout Surface s, SurfaceContext ctx) { s.albedo = float4(0, 0, 1, 1); }\n", encoding="utf8")
        said = call("v2", *flags, game, request_of(root, {"ops": [{"op": "step"}]}), good=False)
        assert "Shaders/water.slang:1:" in said["error"] and "no water.shader.json" in said["error"], said
        (game / "Shaders/water.shader.json").write_text('{"mode": "hooks", "hooks": ["surface"], "uniform": {}}', encoding="utf8")
        said = call("v2", *flags, game, request_of(root, {"ops": [{"op": "step"}]}), good=False)
        assert "Shaders/water.shader.json" in said["error"] and 'unknown field "uniform"' in said["error"], said
        (game / "Shaders/water.shader.json").write_text('{"mode": "hooks", "hooks": ["surface"]}', encoding="utf8")
        # Every example of the guide compiles, one with code from a shared file.
        (game / "Shaders/lib").mkdir()
        (game / "Shaders/lib/shared.slang").write_text("#pragma once\nfloat half(float v) { return v * 0.5; }\n", encoding="utf8")
        examples = {**shaders["hooks"], **{kind: shaders[kind] for kind in ("pass", "compute", "raw")}}
        for name, about in examples.items():
            extra = '#include "lib/shared.slang"\n' if name == "surface" else ""
            (game / f"Shaders/guide_{name}.slang").write_text(extra + about["example"], encoding="utf8")
            (game / f"Shaders/guide_{name}.shader.json").write_text(json.dumps(about["beside"]), encoding="utf8")
        first = ["recordStart"]
        last = ["recordFinish", "replay"]  # The pictures come from settings that are tried in between.
        names = first + [n for n in v2["operations"] if n not in first + last + ["package"]] + last  # The game has no packages; see Tests/Packages.py.
        request = request_of(root, {**v2["example"], "ops": [v2["operations"][n]["takes"] for n in names]})
        results = {r["op"]: r for r in call("v2", *flags, game, request, cwd=root)["results"]}
        assert results["shader"]["ok"] and results["reload"]["ok"], (results["shader"], results["reload"])
        assert results["query"]["hit"]["origin"]["location"].startswith("src/main.ts:"), results["query"]["hit"]
        # Requests of the scene in the order of the guide; those about files that do not exist say so.
        for request in edits.values():
            done = subprocess.run([str(exe), "edit", "--dry-run", str(game), json.dumps(request)], capture_output=True, text=True, encoding="utf8", timeout=300, cwd=root)
            said = json.loads(done.stdout)
            assert said["ok"] or not re.search(r"unknown|no operation|no field|takes no", said["error"]), (request, said)
        assert call("edit", game, json.dumps(edits["set"]))
        out = root / "out"
        call("build", "--cache", root / "cache", "--scripts", "interpreted", "--out", out, game)
        (root / "picture.png").unlink()
        assert call("v2", *flags, out, request_of(root, v2["example"]), cwd=root)["results"][2]["hit"]["mesh"]
    print("V2Guide: from nothing to a released game with what the program says")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
