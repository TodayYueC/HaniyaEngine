"""End-to-end install, reproducible ZIP, read-only verification and failure atomicity."""
import copy
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import zipfile


root = Path(__file__).resolve().parents[1]
samples = root / "Samples"
settings = ["--reuse-build","--build-dir",sys.argv[1],"--config",sys.argv[2] or "Release"]
graphics = "--graphics" in sys.argv


def call(*args, ok=True):
    run = subprocess.run([sys.executable,root/"Tools/Export.py",*args],
                         capture_output=True,timeout=90)
    doc = json.loads(run.stdout)
    if doc["ok"] != ok or run.returncode != int(not ok):
        raise RuntimeError((doc,run.stderr))
    return doc["result" if ok else "error"]


with tempfile.TemporaryDirectory(prefix="Export Test ") as folder:
    path = Path(folder)
    first, second = path/"one.zip", path/"two.zip"
    source = samples/"Switchback.json"
    verify = ["--replay",samples/"Switchback.replay.json"] if graphics else ["--package-only"]
    result = call("build",source,first,*settings,*verify)
    assert result["runtime"] == ("smoke and win passed" if graphics else "not run")
    duplicate = call("build",source,second,*settings,"--package-only")
    assert duplicate["sha256"] == result["sha256"]
    call("build",source,first,*settings,"--package-only",ok=False)
    assert call("verify",first)["sha256"] == result["sha256"]
    with zipfile.ZipFile(first) as original:
        assert "Sounds/spark.wav" in original.namelist()
        assert "licenses/lua.txt" in original.namelist()
        assert not any("haniya.exe" in n or n.endswith(".py") for n in original.namelist())
        # The manifest carries the native dependency result (C01) that chose the packaged files.
        manifest = json.loads(original.read("manifest.json"))
        assert manifest["format"] == 2
        vulkan = manifest["backend"] == "vulkan"
        if vulkan:
            assert "fonts/NotoSans-Regular.ttf" in original.namelist()
            assert not any(any(label in name.lower() for label in ("raylib","glfw","slang","imgui","assetpack"))
                           for name in original.namelist())
        assert {"from":"scene.json","field":"audio/collect/path","to":"Sounds/spark.wav","kind":"sound"} \
            in manifest["dependencies"]
        for change, message in ((lambda m: m["dependencies"].pop(), "disagree"),
                                (lambda m: m["dependencies"][0].update(source="x"), "invalid dependency"),
                                (lambda m: m["dependencies"][0].update({"from":"other.json"}), "unlisted"),
                                (lambda m: m.update(format=1), "format 1"),
                                (lambda m: (m.update(format=1), m.pop("dependencies")), None)):
            edited = copy.deepcopy(manifest)
            change(edited)
            rewritten = path / "manifest.zip"
            with zipfile.ZipFile(rewritten,"w") as modified:
                for item in original.infolist():
                    data = original.read(item)
                    if item.filename == "manifest.json":
                        data = json.dumps(edited).encode()
                    modified.writestr(copy.copy(item),data)
            if message:
                assert message in call("verify",rewritten,ok=False)
            else:
                assert call("verify",rewritten)["files"] == result["files"]
        required = ["licenses/LICENSE", "Sounds/clear.wav", None]
        if vulkan:
            required.extend(["licenses/sdl3.txt", "licenses/vma.txt", "fonts/NotoSans-Regular.ttf"])
        for omitted in required:
            corrupt = path / "invalid.zip"
            with zipfile.ZipFile(corrupt,"w") as modified:
                for item in original.infolist():
                    if item.filename == omitted:
                        continue
                    data = original.read(item)
                    if omitted is None and item.filename == "Sounds/spark.wav":
                        data = data[:-1] + bytes([data[-1]^1])
                    # ZipFile updates header offsets on the supplied ZipInfo.
                    modified.writestr(copy.copy(item),data)
            error = call("verify",corrupt,ok=False)
            assert ("disagree" if omitted else "SHA-256 mismatch") in error, error
    failure = path / "failed.zip"
    if graphics:
        call("build",source,failure,*settings,"--replay",samples/"Switchback.loss.json",ok=False)
        assert not failure.exists()
    missing = path / "missing.json"
    missing.write_bytes(source.read_bytes())
    call("build",missing,failure,*settings,"--package-only",ok=False)
    assert not failure.exists()
    assert not list(path.glob(".haniya-*"))

    # Convert one existing GLB in a disposable copy. Preserve every other model.
    scene = json.loads((samples/"Valley.json").read_bytes())
    player = next(e for e in scene["entities"] if e["id"] == "player")
    original = player["model"]
    for model in {e["model"] for e in scene["entities"] if e.get("model")} - {original}:
        (path/model).parent.mkdir(exist_ok=True,parents=True)
        (path/model).write_bytes((samples/model).read_bytes())
    glb = (samples/original).read_bytes()
    n = int.from_bytes(glb[12:16],"little")
    doc = json.loads(glb[20:20+n])
    buffer = doc["buffers"][0]
    data = glb[28+n:28+n+buffer["byteLength"]]
    buffer["uri"] = "sub/fox.bin"
    # Exercise a second reference to the same file without duplicating mesh data.
    doc["buffers"].append(dict(buffer))
    player["model"] = "Models/player.gltf"
    model = path/player["model"]
    binary = model.parent/buffer["uri"]
    binary.parent.mkdir(parents=True)
    binary.write_bytes(data)
    model.write_text(json.dumps(doc),encoding="utf8")
    level = path/"fixture.json"
    level.write_text(json.dumps(scene),encoding="utf8")
    if graphics:
        exe = Path(sys.argv[1])
        name = "haniya.exe" if sys.platform == "win32" else "haniya"
        tool = exe/name
        if not tool.exists():
            tool = exe/settings[-1]/name
        for command in ("capture","observe"):
            images = []
            for index, scene_path in enumerate((samples/"Valley.json",level)):
                image = path/f"{command}{index}.png"
                subprocess.run([tool,command,scene_path,image],check=True,timeout=30,capture_output=True)
                images.append(image.read_bytes())
            assert images[0] == images[1], command
    package = path/"external.zip"
    flags = ["--replay",samples/"Valley.replay.json"] if graphics else ["--package-only"]
    result = call("build",level,package,*settings,*flags)
    assert result["runtime"] == ("smoke and win passed" if graphics else "not run")
    with zipfile.ZipFile(package) as archive:
        name = "Models/sub/fox.bin"
        assert archive.namelist().count(name) == 1 and archive.read(name) == data
        with zipfile.ZipFile(path/"broken.zip","w") as broken:
            for item in archive.infolist():
                if item.filename != name:
                    broken.writestr(copy.copy(item),archive.read(item))
    call("verify",path/"broken.zip",ok=False)

    for invalid in ("missing","short","escape"):
        if invalid == "missing":
            binary.rename(path/"outside.bin")
        elif invalid == "short":
            binary.write_bytes(data[:-1])
        else:
            binary.write_bytes(data)
            buffer["uri"] = "../outside.bin"
            model.write_text(json.dumps(doc),encoding="utf8")
        call("build",level,failure,*settings,"--package-only",ok=False)
        assert not failure.exists() and not list(path.glob(".haniya-*"))
        assert call("verify",package)["sha256"] == result["sha256"]
