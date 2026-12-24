"""M3-O: the small games in Samples/Basics. dist/ belongs to src/, their own tests pass, and a recording of each plays the
same again, with background tasks run anew and files taken from the recording."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile

from StylizedBay import REPO, haniya

KEYS = {"EndlessMap": ["KeyW", "KeyA"], "SavedGame": ["Space", "KeyD", "KeyK"], "LiveMusic": ["KeyW", "Space"], "Together": ["KeyH", "KeyD"],
        "NoiseVolume": ["KeyD", "KeyW"], "InkCartoon": ["KeyD", "KeyW"], "LanternHall": ["KeyD", "KeyA"],
        "MirrorPond": ["KeyD", "KeyA"], "WindyMeadow": ["KeyD", "Space"], "BakedLook": ["KeyL", "KeyL"]}


def main():
    exe, flags = Path(sys.argv[1]), sys.argv[2:]
    for game in sorted(p for p in (REPO / "Samples/Basics").iterdir() if (p / "project.haniya").exists()):
        built = subprocess.run([sys.executable, str(REPO / "Tools/BuildTs.py"), str(game), "--check", "--build-dir", str(exe.parent)],
                               capture_output=True, encoding="utf8", timeout=300)
        assert built.returncode == 0, built.stdout + built.stderr
        played = haniya(exe, "test", *flags, game)
        assert played["passed"] and not played["failed"], played
        with tempfile.TemporaryDirectory() as d:
            d = Path(d)
            ops = [{"op": "recordStart", "every": 1}, {"op": "step", "count": 20}, {"op": "input", "mouse": [280, 260], "keysDown": KEYS.get(game.name, [])},
                   {"op": "step", "count": 200}, {"op": "recordFinish", "path": str(d / "run.replay")}, {"op": "replay", "path": str(d / "run.replay")}]
            (d / "request.json").write_text(json.dumps({"seed": 1, "viewport": [640, 360], "ops": ops}), encoding="utf8")
            replay = haniya(exe, "v2", *flags, game, d / "request.json")["results"][-1]
        assert replay["matches"] and not replay.get("rebound"), replay
        print(f"{game.name}: {played['passed']} tests, {replay['compared']} steps the same in a replay")


if __name__ == "__main__":
    main()
