"""G04 size and first-frame probe for the currently shipping Game component."""
import argparse
import json
from pathlib import Path
import subprocess
import sys
import zipfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "Tests"))
from Footprint import sample


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    output = args.output.resolve()
    output.mkdir(parents=True)
    empty = output / "empty.json"
    empty.write_text('{"version":1,"revision":0,"entities":[]}', encoding="utf-8")
    results = {}
    for scene in (empty, ROOT / "Samples" / "Valley.json"):
        path = output / (scene.stem + ".zip")
        command = [sys.executable, ROOT / "Tools" / "Export.py", "build", scene, path,
                   "--build-dir", args.build.resolve(), "--reuse-build", "--package-only"]
        subprocess.run(command, check=True)
        folder = output / scene.stem
        # Only archives just built by this invocation are executed.
        with zipfile.ZipFile(path) as archive:
            archive.extractall(folder)
        player = folder / ("player.exe" if sys.platform == "win32" else "player")
        player.chmod(0o755)
        results[scene.stem] = dict(
            player=player.stat().st_size, archive=path.stat().st_size,
            unpacked=sum(p.stat().st_size for p in folder.rglob("*") if p.is_file()),
            # Player entry -> return from first presentation, not scanout time.
            startup=[json.loads(subprocess.check_output([player, "--startup"], cwd=output, timeout=60))
                     for _ in range(3)],
            smoke=[sample(player, ["--smoke"], output) for _ in range(3)])
    (output / "sizes.json").write_text(json.dumps(results, indent=2), encoding="utf-8")


if __name__ == "__main__":
    main()
