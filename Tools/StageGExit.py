"""Run the live G tours, bake the saved project, replay a detached ZIP and exercise player rollback."""
import argparse
import csv
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys
import zipfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "Tests"))
from NoOpenGL import GL, elf_imports, pe_imports

SUFFIX = ".exe" if sys.platform == "win32" else ""
SCENES = {1: "window", 3: "station"}


def run(*args, cwd=ROOT):
    subprocess.run(list(map(str, args)), cwd=cwd, check=True, timeout=900)


def binary(build, name):
    exe = build / (name + SUFFIX)
    return exe if exe.exists() else build / "Release" / exe.name


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def ensure(condition, message):
    if not condition:
        raise RuntimeError(message)


def verify_trace(trace):
    with trace.open(newline="") as stream:
        rows = list(csv.DictReader(stream))
    ensure([int(row["frame"]) for row in rows] == list(range(-5, 120)), f"incomplete tour {trace}")
    return {"frames": 120, "peak_bytes": max(int(row["device_bytes"]) for row in rows[5:])}


def prepare(build, out, adapter):
    project = out / "project"
    project.mkdir()
    reports = {}
    for scene, name in SCENES.items():
        for mode in ("edit", "replay"):
            trace = project / f"{mode}{scene}.csv"
            run(binary(build, "RenderTrial"), adapter, scene, project, trace, 120, f"--{mode}-tour")
            verify_trace(trace)
        edit = json.loads((project / f"{name}.json").read_bytes())
        for ext in ("rgba", "ids"):
            ensure(digest(project / f"{name}.{ext}") == digest(project / f"replay{scene}.csv.0.{ext}"),
                   f"{name} changed after reopening")
        reports[name] = edit
    return project, reports


def package(build, out, project):
    # Only the build tree gets source code. A fresh ZIP receives baked code and runtime data.
    source = build / "tour/Release/project"
    source.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(project / "window.slang", source / "window.slang")
    run("cmake", "--build", build, "--config", "Release", "--target", "RenderReplay", "--parallel", 4)
    replay = binary(build, "RenderReplay")
    imports = pe_imports(replay) if SUFFIX else elf_imports(replay)
    ensure(not any(lib.lower().startswith(GL) or "slang" in lib.lower() for lib in imports), str(imports))
    stage = out / "installed"
    run("cmake", "--install", build, "--config", "Release", "--component", "Player", "--prefix", stage)
    archive = out / "Tour.zip"
    with zipfile.ZipFile(archive, "x", compression=zipfile.ZIP_DEFLATED) as z:
        z.write(replay, replay.name)
        for file in sorted((stage / "licenses").iterdir()):
            z.write(file, file.relative_to(stage))
        z.write(stage / "fonts/NotoSans-Regular.ttf", "fonts/NotoSans-Regular.ttf")
        z.write(ROOT / "Samples/Models/spruce.glb", "Models/spruce.glb")
        for name in SCENES.values():
            z.write(project / f"{name}.json", f"{name}.json")
    folder = out / "detached"
    with zipfile.ZipFile(archive) as z:
        z.extractall(folder)
    player = folder / replay.name
    player.chmod(0o755)
    return player


def replay_tours(player, out, project, adapter, reports):
    for scene, name in SCENES.items():
        trace = out / f"package{scene}.csv"
        run(player, adapter, scene, ".", trace, 120, "--replay-tour", cwd=player.parent)
        report = verify_trace(trace)
        for frame in (0, 60, 119):
            for ext in ("rgba", "ids", "sources.json"):
                suffix = f".{frame}.{ext}"
                old = project / f"replay{scene}.csv{suffix}"
                new = out / (trace.name + suffix)
                ensure(digest(old) == digest(new), f"package mismatch {new}")
                report[f"{frame}.{ext}"] = digest(new)
        reports[name]["package"] = report


def rollback(candidate, legacy, out):
    samples = ROOT / "Samples"
    replay = samples / "Valley.replay.json"
    scene = samples / "Valley.json"
    before = {p: digest(p) for p in samples.rglob("*") if p.is_file()}
    installs = {}
    for backend, build in (("opengl", legacy), ("vulkan", candidate)):
        archive = out / f"{backend}.zip"
        run(sys.executable, ROOT / "Tools/Export.py", "build", scene, archive,
            "--build-dir", build, "--reuse-build", "--replay", replay)
        folder = out / backend
        with zipfile.ZipFile(archive) as z:
            ensure(("licenses/raylib.txt" in z.namelist()) == (backend == "opengl"), "unexpected package backend")
            z.extractall(folder)
        player = folder / ("player" + SUFFIX)
        player.chmod(0o755)
        installs[backend] = player
    order = ["opengl", "vulkan", "opengl"]
    for index, backend in enumerate(order):
        # Each launch starts in a clean working directory with an independent install.
        cwd = out / f"launch-{index}"
        cwd.mkdir()
        run(installs[backend], "--verify-win", replay, cwd=cwd)
    ensure(before == {p: digest(p) for p in samples.rglob("*") if p.is_file()}, "sample project changed")
    return order


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("vulkan", type=Path, help="Vulkan-only Release build with player, tools and RenderTrial")
    parser.add_argument("output", type=Path)
    parser.add_argument("--legacy", type=Path, help="Also test switching back to this OpenGL player build")
    parser.add_argument("--adapter", type=int, required=True)
    args = parser.parse_args()
    build, out = args.vulkan.resolve(), args.output.resolve()
    out.mkdir(parents=True)
    project, reports = prepare(build, out, args.adapter)
    player = package(build, out, project)
    replay_tours(player, out, project, args.adapter, reports)
    if args.legacy:
        reports["rollback"] = rollback(build, args.legacy.resolve(), out)
    (out / "exit.json").write_text(json.dumps(reports, indent=2), encoding="utf8")
