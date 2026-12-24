"""Games open on another thread: the window answers meanwhile, shows window.loading, and closes at once when it is asked to."""
import ctypes
import json
import pathlib
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from Pictures import write_png  # noqa: E402

ROOT = pathlib.Path(__file__).resolve().parents[1]
GAME = """import { defineAsset, defineMaterial, defineSystem, gen, Lens, MeshInstance, Transform } from "@haniya/engine";
const busy = (i) => { let x = i; for (let k = 0; k < %d; ++k) x = (x * 1664525 + 1013904223) >>> 0; return x; };
const boxes = Array.from({ length: 20 }, (_, i) => defineAsset("box" + i, () => gen.box({ width: 1 + busy(i) %% 7, height: 1, depth: 1 }), { lifetime: "load" }));
const plain = defineMaterial("plain", { unlit: true });
defineSystem({ name: "s", run(ctx) {
  if (ctx.tick === 0n) {
    const camera = ctx.spawn(); ctx.add(camera, Transform, { position: [0, 0, 9] }); ctx.add(camera, Lens, {});
    boxes.forEach((b) => { const e = ctx.spawn(); ctx.add(e, Transform, {}); ctx.add(e, MeshInstance, { mesh: ctx.mesh(b), material: ctx.material(plain) }); });
  }
  if (ctx.tick === 3n) { console.log("plays"); }
} });
"""


def project(folder, title, rounds, loading):
    (folder / "dist").mkdir(parents=True)
    (folder / "Art").mkdir()
    (folder / "dist/main.js").write_text(GAME % rounds, encoding="utf8")
    write_png(folder / "Art/title.png", 64, 32, bytes([200, 120, 40, 255]) * (64 * 32))
    save(folder, title, loading)
    return folder


def save(folder, title, loading):
    (folder / "project.haniya").write_text(json.dumps({
        "format": 2, "id": "0123456789abcdef0123456789abcd77", "name": "Loading", "entry": "dist/main.js",
        "window": {"title": title, "width": 480, "height": 270, "loading": loading}}), encoding="utf8")


def refused(haniya, folder, title, loading, part):
    save(folder, title, loading)
    r = subprocess.run([haniya, "build", "--scripts", "interpreted", "--out", folder.parent / "refused", folder], capture_output=True, text=True, encoding="utf8", timeout=300)
    assert r.returncode and part in r.stdout, f"{loading}: {r.stdout[-800:]}"


def close_early(player, folder, title, data):
    """What Windows itself does to find out whether a program hangs."""
    user = ctypes.windll.user32
    user.FindWindowW.restype = ctypes.c_void_p
    user.SendMessageTimeoutW.argtypes = [ctypes.c_void_p, ctypes.c_uint, ctypes.c_size_t, ctypes.c_ssize_t, ctypes.c_uint, ctypes.c_uint, ctypes.c_void_p]
    user.PostMessageW.argtypes = [ctypes.c_void_p, ctypes.c_uint, ctypes.c_size_t, ctypes.c_ssize_t]
    game = subprocess.Popen([player, "--data", data, folder / "project.haniya"], stdout=subprocess.PIPE, text=True)
    try:
        start, window = time.monotonic(), None
        while not window and time.monotonic() - start < 60:
            window = user.FindWindowW(None, title)
            time.sleep(.01)
        assert window, "the window did not come"
        answer = ctypes.c_size_t()
        # The first answer waits for the graphics device.
        assert user.SendMessageTimeoutW(window, 0, 0, 0, 0, 60000, ctypes.byref(answer))
        slowest = 0
        for _ in range(60):
            asked = time.monotonic()
            assert user.SendMessageTimeoutW(window, 0, 0, 0, 0, 5000, ctypes.byref(answer)), "the window hangs while the game opens"
            slowest = max(slowest, time.monotonic() - asked)
            time.sleep(.03)
        assert game.poll() is None, "the game was still opening"
        user.PostMessageW(window, 0x10, 0, 0)
        asked = time.monotonic()
        assert game.wait(20) == 0
        assert "plays" not in game.stdout.read(), "it was given up"
        print(f"  slowest answer {slowest * 1000:.0f} ms, closed after {time.monotonic() - asked:.2f} s")
        return slowest
    finally:
        if game.poll() is None:
            game.kill()


def main():
    haniya, player = (pathlib.Path(p) for p in sys.argv[1:3])
    flags_of_validation = sys.argv[3:]
    with tempfile.TemporaryDirectory(prefix="haniya-loading-") as tmp:
        tmp = pathlib.Path(tmp)
        good = {"image": "Art/title.png", "fit": "contain", "background": "#102030", "bar": "#ffcc00"}
        quick = project(tmp / "quick", "Loading quick", 10, good)
        (quick / "Art/notes.txt").write_text("no picture", encoding="utf8")
        refused(haniya, quick, "t", {"image": "Art/none.png"}, "Art/none.png")
        refused(haniya, quick, "t", {"image": "Art/notes.txt"}, "window.loading.image")
        refused(haniya, quick, "t", {"image": "../title.png"}, "window.loading.image")
        refused(haniya, quick, "t", {"background": "red"}, "window.loading.background")
        refused(haniya, quick, "t", {"colour": "#ffffff"}, "window.loading.colour")
        assert not (tmp / "refused").exists()
        save(quick, "Loading quick", good)
        release = tmp / "release"
        r = subprocess.run([haniya, "build", "--scripts", "interpreted", "--out", release, quick], capture_output=True, text=True, encoding="utf8", timeout=300)
        assert r.returncode == 0, r.stdout[-2000:]
        assert (release / "Art/title.png").read_bytes() == (quick / "Art/title.png").read_bytes()
        for folder in (quick, release):
            for flags in (["--hidden"], []):
                r = subprocess.run([player, *flags, "--ticks", "5", "--data", tmp / "data", folder / "project.haniya"], capture_output=True, text=True, encoding="utf8", timeout=120)
                assert r.returncode == 0 and "plays" in r.stdout, f"{folder} {flags}: {r.stdout}{r.stderr}"
        # Two threads use the graphics card while a visible window opens a game.
        r = subprocess.run([haniya, "preview", *flags_of_validation, "--events", "1", ROOT / "Samples/Basics/LanternHall"], capture_output=True, text=True, encoding="utf8", timeout=300)
        assert r.returncode == 0 and '"started"' in r.stdout, r.stdout[-2000:] + r.stderr[-2000:]
        (release / "Art/title.png").write_bytes(b"nothing")
        r = subprocess.run([player, "--hidden", "--ticks", "5", "--data", tmp / "data", release / "project.haniya"], capture_output=True, text=True, encoding="utf8", timeout=120)
        assert r.returncode and "window.loading.image" in r.stderr, r.stderr
        if sys.platform == "win32":
            slow = project(tmp / "slow", "Loading slow", 40_000_000, good)
            assert close_early(player, slow, "Loading slow", tmp / "data") < 1
        else:
            print("  the window's answers are measured on Windows only")
    print("Loading passed")


if __name__ == "__main__":
    main()
