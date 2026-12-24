"""M3-E: the development package alone, on a computer without compiler, Python and Node.js: a new game of each kind is made,
tested, looked at, packed and verified. The packed game runs without the package, and what is wrong with one is named."""
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import zipfile

from Pictures import Picture

ROOT = Path(__file__).resolve().parents[1]
WINDOWS = sys.platform == "win32"


def bare():
    """The variables of a computer that has no tools for programmers."""
    kept = {k: v for k, v in os.environ.items() if k.lower() not in ("path", "programfiles(x86)", "pythonpath", "node_path", "haniya_cc", "cc", "cxx", "vulkan_sdk")}
    system = os.environ.get("SystemRoot", "")
    return {**kept, "PATH": f"{system}\\System32;{system}" if WINDOWS else "/nowhere"}


def main():
    build_dir, config, *flags = sys.argv[1:]
    with tempfile.TemporaryDirectory(prefix="haniya kit 开发包 ", ignore_cleanup_errors=True) as folder:
        root = Path(folder)
        kit = root / "HaniyaEngine"
        done = subprocess.run(["cmake", "--install", build_dir, "--config", config, "--component", "Kit", "--prefix", str(kit)], capture_output=True, text=True, encoding="utf8", errors="replace", timeout=300)
        assert done.returncode == 0, done.stdout + done.stderr
        exe = kit / ("haniya.exe" if WINDOWS else "haniya")
        environment = bare()

        def haniya(*args, good=True):
            done = subprocess.run([str(exe), *map(str, args)], capture_output=True, text=True, encoding="utf8", timeout=600, env=environment, cwd=root)
            assert done.stdout, (args, done.returncode, done.stderr[-2000:])
            said = json.loads(done.stdout)
            assert said["ok"] is good, (args, said, done.stderr[-2000:])
            return said["result"] if good else said["error"]

        # What the package says about itself is there.
        folders = haniya()["folders"]
        assert set(folders) == {"haniya", "guide", "examples", "largerExample", "extensionHeaders"} and all(Path(p).exists() and Path(p).is_relative_to(kit) for p in folders.values()), folders
        for text in (kit / "README.md", kit / "Docs/GameDevelopment.md"):
            for link in re.findall(r"\]\(([^)#]+)(?:#[^)]*)?\)", text.read_text(encoding="utf8")):
                assert link.startswith("http") or (text.parent / link).exists(), f"{text.name} leads to {link}, which is not in the package"
        names = {p.relative_to(kit).as_posix() for p in kit.rglob("*") if p.is_file()}
        for needed in ("licenses/typescript.txt", "licenses/esbuild.txt", "licenses/slang.txt", "licenses/miniz.txt", "licenses/acorn.txt", "licenses/quickjs-ng.txt", "LICENSE"):
            assert needed in names, needed
        assert not [n for n in names if n.endswith((".py", ".map", ".pdb")) or "/dist/" in n or n.startswith("Engine/") and not n.endswith((".h", ".hpp"))]

        for kind in ("3d", "2d"):
            game = root / f"Game {kind}"
            haniya("new", "--template", kind, game)
            assert haniya("test", *flags, game)["passed"] == 1
            (root / "request.json").write_text(json.dumps({"viewport": [640, 360], "ops": [{"op": "step", "count": 30}, {"op": "capture", "path": f"{kind}.png"}]}), encoding="utf8")
            haniya("v2", *flags, game, root / "request.json")
            shot = Picture(root / f"{kind}.png")
            assert (shot.width, shot.height) == (640, 360) and len({shot.rgb(x, y) for x in range(0, 640, 20) for y in range(0, 360, 20)}) > 20, "the picture is empty"
            released = haniya("pack", "--cache", root / "cache", "--out", root / f"out/{kind}", game)["released"]
            assert released["scripts"] == "interpreted" and any("no C compiler was found" in note for note in released["notes"]), released
            assert released["package"]["start"]["firstPictureMs"] > 0 and released["package"]["program"].startswith(f"Game {kind}"), released

        # A sample of the package is packed, too.
        shutil.copytree(kit / "Samples/Games/Starter", root / "Starter")
        starter = haniya("pack", "--cache", root / "cache", "--out", root / "out/starter", root / "Starter")["released"]["package"]
        assert len(starter["notes"]) == 1 and "starter_ext" in starter["notes"][0], starter["notes"]

        # The package is gone, and the game plays. It says which computer it was made on nowhere.
        archive = root / "out/2d.zip"
        elsewhere = root / "elsewhere"
        with zipfile.ZipFile(archive) as z:
            assert z.testzip() is None
            z.extractall(elsewhere)
            rights = {i.filename: i.external_attr >> 16 for i in z.infolist()}
        program = next(p for p in elsewhere.iterdir() if p.stem == "Game 2d" or p.name == "Game 2d")
        assert rights[program.name] & 0o111 and not rights["project.haniya"] & 0o111
        program.chmod(0o755)
        shutil.move(kit, root / "hidden")
        if not WINDOWS and not {"DISPLAY", "WAYLAND_DISPLAY"} & environment.keys():
            environment["SDL_VIDEO_DRIVER"] = "offscreen"
        played = subprocess.run([str(program), "--hidden", "--ticks", "30", "--data", str(root / "data")], capture_output=True, text=True, encoding="utf8", timeout=120, env=environment, cwd=root)
        assert played.returncode == 0, played.stdout + played.stderr
        shutil.move(root / "hidden", kit)

        # Something is wrong with a package: verify says what, and a failed pack leaves the last one alone.
        def changed(change):
            with zipfile.ZipFile(archive) as old, zipfile.ZipFile(root / "changed.zip", "w") as new:
                files = {n: old.read(n) for n in old.namelist()}
                change(files)
                for name, data in files.items():
                    new.writestr(name, data)
            return haniya("verify", root / "changed.zip", good=False)

        haniya("verify", archive)
        assert "built/content.bin is not the file that was packed" in changed(lambda f: f.update({"built/content.bin": f["built/content.bin"][:-1] + b"?"}))
        assert "licenses/quickjs-ng.txt is missing" in changed(lambda f: f.pop("licenses/quickjs-ng.txt"))
        assert "src/main.ts is not in manifest.json" in changed(lambda f: f.update({"src/main.ts": b""}))
        before = archive.read_bytes()
        source = root / "Game 2d/src/main.ts"
        source.write_text(source.read_text(encoding="utf8") + 'defineSystem({ name: "late", run(ctx) { if (ctx.tick > 20n) throw new Error("it breaks later"); } });\n', encoding="utf8")
        said = haniya("pack", "--cache", root / "cache", "--out", root / "out/2d", root / "Game 2d", good=False)
        assert "it breaks later" in said, said
        assert archive.read_bytes() == before and sorted(p.name for p in (root / "out").iterdir()) == sorted(f"{n}{e}" for n in ("2d", "3d", "starter") for e in ("", ".zip", ".map.json"))
    print("Kit: made, tested and packed games without other tools")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
