"""M4-M: the games in Samples/Games that are played from the title to the end. dist/ belongs to src/, their own tests play the
whole game with the inputs of a player, and the packed game, alone in an empty folder, goes the same way to its end.
A graphics card made of software draws a few steps a second: there the packed game only follows the short tests."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile

from StylizedBay import REPO, haniya
from V2Release import adapters


def main():
    exe, name, flags = Path(sys.argv[1]), sys.argv[2], sys.argv[3:]
    game = REPO / "Samples/Games" / name
    haniya(exe, "scripts", "--check", game)
    with tempfile.TemporaryDirectory(prefix=f"haniya-{name}-") as d:
        d = Path(d)
        played = haniya(exe, "test", *flags, "--record", d / "played", game)
        assert played["passed"] and not played["failed"], played
        packed = haniya(exe, "pack", "--out", d / name, game)["released"]["package"]
        slow = "llvmpipe" in adapters(exe, flags, game, d)[0]
        followed = [test for test in played["tests"] if not slow or test["steps"] <= 1500]
        assert followed, "a game needs a short test as well"
        for test in followed:
            r = subprocess.run([str(d / name / packed["program"]), "--hidden", "--data", str(d / "data"), "--replay", test["replay"]], cwd=d, capture_output=True, encoding="utf8", timeout=600)
            assert r.returncode == 0, r.stdout[-2000:] + r.stderr[-2000:]
            said = json.loads(r.stdout.splitlines()[-1])["replay"]
            assert said["matches"] and said["step"] == test["steps"], said
            print(f"{name}: {test['test']}, {test['steps']} steps, the same in the packed game")


if __name__ == "__main__":
    main()
