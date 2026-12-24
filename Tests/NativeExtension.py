"""M3-H: C++ extensions with the engine's own Vulkan device. Samples/Extensions/HardwareRays traces rays through acceleration
structures of the engine's meshes and draws with a pipeline of its own; a graphics card without ray tracing plays it without.
Extensions that ask for what is not there, or fail, are named with the reason."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time

REPO = Path(__file__).resolve().parents[1]
PROJECT = {"format": 2, "id": "88888888888888888888888888888888", "name": "Native", "entry": "main.js", "extensions": ["native_test"]}
MAIN = """import { defineSystem } from "@haniya/engine";
defineSystem({ name: "native", run(ctx) {
  if (ctx.tick !== 0n) return;
  const seen = ctx.createTexture({ width: 1, height: 1, pixels: new Uint8Array([1, 2, 3, 4]) });
  globalThis.stored = ctx.createTexture({ name: "stored", width: 8, height: 8, srgb: false, usage: ["storage", "sampled", "transferDst"], pixels: new Uint8Array(256) });
  const data = ctx.createBuffer({ size: 64, usage: ["storage"] });
  ctx.setRenderPipeline({ passes: [{ name: "strange", kind: "compute", native: PASS, textures: { seen }, storageTextures: { stored }, buffers: { data },
    uniforms: { many: { type: "mat4", value: Array.from({ length: 16 }, (_, i) => i + 1) } } }] });
} });
defineSystem({ name: "check", after: ["native"], run(ctx) {
  if (ctx.tick === 1n) globalThis.read = ctx.readTexture(globalThis.stored);
  if (ctx.tick === 2n) ctx.metric("blue", globalThis.read.value.data[2]);
} });
"""


def where(command, environment):
    """Where a program was killed, on systems with gdb."""
    if not shutil.which("gdb"):
        return ""
    seen = subprocess.run(["gdb", "-batch", "-ex", "run", "-ex", "thread apply all backtrace 24", "--args", *map(str, command)], capture_output=True, encoding="utf8", errors="replace",
                          timeout=600, env={**os.environ, **environment})
    return seen.stdout[-9000:]


def main():
    exe, player, sample, wrong, flags = Path(sys.argv[1]), Path(sys.argv[2]), Path(sys.argv[3]), Path(sys.argv[4]), sys.argv[5:]
    with tempfile.TemporaryDirectory() as d:
        d = Path(d)

        def haniya(*args, **environment):
            done = subprocess.run([str(a) for a in (exe, *args)], capture_output=True, encoding="utf8", timeout=300, env={**os.environ, **environment})
            assert done.stdout, f"{args}: exit {done.returncode} without an answer\n{done.stderr[-3000:]}{where((exe, *args), environment) if done.returncode < 0 else ''}"
            return json.loads(done.stdout), done.stderr

        # The sample, on every graphics card.
        source = REPO / "Samples/Extensions/HardwareRays"
        built = subprocess.run([sys.executable, str(REPO / "Tools/BuildTs.py"), str(source), "--check", "--build-dir", str(exe.parent), "--ext-dir", str(sample.parent)],
                               capture_output=True, encoding="utf8", timeout=300)
        assert built.returncode == 0, built.stdout + built.stderr
        game = d / "game"
        shutil.copytree(source, game)
        shutil.copy(sample, game / "Extensions" / sample.name)
        ops = [{"op": "recordStart", "every": 1}, {"op": "step", "count": 30}, {"op": "input", "keysDown": ["Space"]}, {"op": "step", "count": 30}, {"op": "capture", "path": str(d / "wires.png")},
               {"op": "recordFinish", "path": str(d / "run.replay")}, {"op": "replay", "path": str(d / "run.replay")}, {"op": "step", "count": 2}]
        (d / "request.json").write_text(json.dumps({"seed": 1, "viewport": [640, 360], "ops": ops}), encoding="utf8")
        kinds = {}
        for gpu in range(8):
            played, errors = haniya("test", *flags, "--gpu", str(gpu), game)
            if not played["ok"] and "adapter" in played["error"]:
                break
            assert played["ok"] and played["result"]["passed"] == 2 and not played["result"]["failed"], (played, errors)
            answer, errors = haniya("v2", *flags, "--gpu", str(gpu), game, d / "request.json")
            (d / "wires.png").unlink(missing_ok=True)
            assert answer["ok"], (answer, errors)
            result = answer["result"]
            assert result["results"][-2]["matches"], result["results"][-2]
            kinds[result["device"]] = "traced" if result["results"][-1]["metrics"]["rays"] else "without rays"
        assert kinds, "no graphics card"

        # In a window, with frames in flight, and started again without closing it.
        window = subprocess.Popen([str(exe), "preview", "--hidden", "--control", "--record", str(d / "seen"), *flags, str(game)], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                  stderr=subprocess.PIPE, text=True, encoding="utf8", env={**os.environ, "SDL_AUDIO_DRIVER": "dummy"})  # Not every computer has a sound card.
        try:
            assert json.loads(window.stdout.readline())["event"] == "started"
            time.sleep(1)
            main_ts = game / "src/main.ts"
            main_ts.write_text(main_ts.read_text(encoding="utf8").replace("f32(0.5)", "f32(0.7)"), encoding="utf8")
            while (event := json.loads(window.stdout.readline()))["event"] == "checked":
                pass
            assert event["event"] == "reloaded", event
            time.sleep(1)
            _, errors = window.communicate(json.dumps({"op": "close"}) + "\n", timeout=60)
            assert window.returncode == 0 and not errors, errors
        finally:
            window.kill()
        served = subprocess.run([str(player), "--server", "--ticks", "20", "--data", str(d / "data"), str(game)], capture_output=True, encoding="utf8", timeout=120)
        assert served.returncode == 0, served.stdout + served.stderr

        # What goes wrong is said, and where.
        test = d / "test"
        test.mkdir()
        (test / "project.haniya").write_text(json.dumps(PROJECT), encoding="utf8")
        shutil.copy(wrong, test / ("native_test" + wrong.suffix))
        (d / "short.json").write_text(json.dumps({"viewport": [64, 64], "ops": [{"op": "step", "count": 3}, {"op": "capture", "path": str(d / "x.png")}]}), encoding="utf8")

        def play(mode, name="test"):
            (test / "main.js").write_text(MAIN.replace("PASS", json.dumps(name)), encoding="utf8")
            (d / "x.png").unlink(missing_ok=True)
            return haniya("v2", *flags, test, d / "short.json", HANIYA_NATIVE_TEST=mode)

        good, errors = play("")
        assert good["ok"] and good["result"]["results"][0]["metrics"]["blue"] == 255 and "later ran before stop" in errors, (good, errors)
        for mode, *words in [("missing", "native_test.test", "has no VK_HANIYA_dreams"), ("old", "VkPhysicalDeviceVulkan12Features"), ("broken", "nonsense"), ("size", "struct_size"),
                             ("start", "not today"), ("record", "pipeline.pass.strange", "no more ideas"), ("silent", "gave no reason"), ("ask", "no image 'paper'"),
                             ("without", "'test' is not available", "VK_HANIYA_dreams")]:
            bad, errors = play(mode)
            assert not bad["ok"] and all(word in bad["error"] for word in words), (mode, bad, errors)
        bad, _ = play("", "tset")
        assert not bad["ok"] and "no extension of this project records 'tset'; there are test" in bad["error"], bad
    print("; ".join(f"{name}: {how}" for name, how in kinds.items()))


if __name__ == "__main__":
    main()
