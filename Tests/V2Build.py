"""haniya build: shaders and what they include, what the command reports, and samples built twice."""
import json
import pathlib
import shutil
import subprocess
import sys
import tempfile

root = pathlib.Path(__file__).resolve().parents[1]
haniya = str(pathlib.Path(sys.argv[1]).resolve())

SHADER = '''#include "lib/tint.slang"
void surface(inout Surface s, SurfaceContext c) {
    s.albedo.rgb *= tint();
}
'''


def build(project, cache, *args, code=0):
    run = subprocess.run([haniya, "build", "--cache", str(cache), *args, str(project)], capture_output=True, text=True, encoding="utf8", timeout=300)
    assert run.returncode == code, (run.returncode, run.stdout, run.stderr)
    data = json.loads(run.stdout)
    return data["result"] if "result" in data else data


def built(report):
    return sorted(n["id"] for n in report["nodes"] if n["state"] != "reused")


def products(report):
    return {n["id"]: (n["key"], n["product"]) for n in report["nodes"]}


with tempfile.TemporaryDirectory(prefix="haniya-build-") as folder:
    folder = pathlib.Path(folder)
    cache = folder/"cache"
    project = folder/"项目 one"
    (project/"dist").mkdir(parents=True)
    (project/"Shaders/lib").mkdir(parents=True)
    (project/"project.haniya").write_text(json.dumps({"format": 2, "id": "00112233445566778899aabbccddeeff", "name": "Build", "entry": "dist/main.js"}), encoding="utf8")
    (project/"dist/main.js").write_text('import { defineAsset, gen } from "@haniya/engine";\ndefineAsset("a", () => gen.box());\n', encoding="utf8")
    (project/"Shaders/paint.slang").write_text(SHADER, encoding="utf8")
    (project/"Shaders/paint.shader.json").write_text('{"hooks": ["surface"]}', encoding="utf8")
    tint = project/"Shaders/lib/tint.slang"
    tint.write_text("float3 tint() { return float3(1, 0, 0); }\n", encoding="utf8")

    first = build(project, cache, "--show", "all")
    paint = next(n for n in first["nodes"] if n["id"] == "shader:paint")
    files = {i["name"] for i in paint["inputs"] if i["name"].startswith("file ")}
    assert {"file Shaders/paint.slang", "file Shaders/paint.shader.json", "file Shaders/lib/tint.slang"} <= files, files
    assert paint["bytes"] > 1000 and paint["place"] == "Shaders/paint.slang", paint
    assert built(build(project, cache)) == []

    # A header changes: only what includes it.
    tint.write_text("float3 tint() { return float3(0, 1, 0); }\n", encoding="utf8")
    second = build(project, cache)
    assert built(second) == ["shader:paint"] and second["nodes"][0]["reason"] == "file Shaders/lib/tint.slang changed", second["nodes"]
    # The same with what describes it.
    (project/"Shaders/paint.shader.json").write_text('{"hooks": ["surface"], "uniforms": {"glow": "float"}}', encoding="utf8")
    assert built(build(project, cache)) == ["shader:paint"]

    # Mistakes are named in the file that has them, and the last good results stay.
    tint.write_text("float3 tint() {\n    return nothing;\n}\n", encoding="utf8")
    failed = build(project, cache, code=2)
    assert failed["error"]["path"].startswith("Shaders/lib/tint.slang:2:"), failed["error"]
    assert "nothing" in failed["error"]["message"], failed["error"]
    tint.write_text("float3 tint() { return float3(1, 0, 0); }\n", encoding="utf8")
    (project/"Shaders/paint.shader.json").write_text('{"hooks": ["surface"]}', encoding="utf8")
    assert built(build(project, cache)) == []

    # Questions after the build.
    last = build(project, cache, "--last", "--show", "shader:paint")
    assert [n["id"] for n in last["nodes"]] == ["shader:paint"] and last["nodes"][0]["key"] == paint["key"]
    assert "--cache" in build(project, cache, "--nonsense", code=1)["error"]

    # The cache can live where the project says, stays out of version control, and shrinks on demand.
    manifest = json.loads((project/"project.haniya").read_text(encoding="utf8"))
    manifest["build"] = {"cache": ".haniya/cache", "cacheMiB": 0}
    (project/"project.haniya").write_text(json.dumps(manifest), encoding="utf8")
    run = subprocess.run([haniya, "build", str(project)], capture_output=True, text=True, encoding="utf8", timeout=300)
    assert run.returncode == 0, run.stdout
    assert (project/".haniya/cache/.gitignore").read_text(encoding="utf8").strip() == "*"
    assert json.loads(run.stdout)["result"]["cache"]["limitMiB"] == 0

    # A real game: one and many threads in different folders give the same bytes.
    bay = root/"Samples/Games/StylizedBay"
    copy = folder/"copy"
    shutil.copytree(bay, copy)
    one = build(bay, folder/"one", "--jobs", "1", "--show", "all")
    many = build(copy, folder/"many", "--jobs", "16", "--show", "all")
    assert products(one) == products(many)
    assert built(build(copy, folder/"one")) == []
    places = copy/"dist/places.js"
    text = places.read_text(encoding="utf8")
    changed = text.replace("build.pine(i)", "build.pine(i + 10)")
    assert changed != text
    places.write_text(changed, encoding="utf8", newline="\n")
    pines = [f"{kind}:pine{i}" for kind in ("content", "generator", "levels") for i in (1, 2, 3)]
    # The bay is placed anew, because its code names the pines, and comes out the same.
    before = products(build(copy, folder/"one", "--last", "--show", "all"))["content:bay"][1]
    report = build(copy, folder/"one", "--show", "all")
    assert built(report) == sorted(["module:dist/places.js", "script", "generator:bay", "content:bay", *pines]), built(report)
    assert products(report)["content:bay"][1] == before
print("v2 build ok")
