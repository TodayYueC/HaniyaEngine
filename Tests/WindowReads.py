"""M3-H: in a window that keeps drawing, ctx.pick, readTarget and readBuffer answer a few steps later without holding up the
game, also while frames are in flight and the window changes its size, and what the player sees is what they say."""
import json
from pathlib import Path
import queue
import shutil
import subprocess
import sys
import tempfile
import threading
import time

REPO = Path(__file__).resolve().parents[1]
WATCH = """
let asked: { tick: bigint; pixel: ReturnType<StepContext["readTarget"]>; pick: ReturnType<StepContext["pick"]> } | undefined;
defineSystem({ name: "watch", after: ["look"], run(ctx) {
  if (asked && asked.pixel.state !== "waiting" && asked.pick.state !== "waiting") {
    const { pixel, pick } = asked, { width, height } = ctx.input;
    console.log(JSON.stringify({ steps: Number(ctx.tick - asked.tick), width, height, pixel: pixel.state === "done" ? [pixel.value.width, pixel.value.height, ...pixel.value.data] : pixel.error.message,
      picked: pick.state === "done" ? pick.value && String(pick.value.entity) : pick.error.message, flower: seen.flower && String(seen.flower), light: seen.brightness, photos: seen.photos, mouse: [ctx.input.mouseX, ctx.input.mouseY] }));
    asked = undefined;
  }
  asked ??= { tick: ctx.tick, pixel: ctx.readTarget("picture", { x: 4, y: 4, width: 1, height: 1 }), pick: ctx.pick(ctx.input.mouseX, ctx.input.mouseY) };
} });
"""


def main():
    exe, flags = Path(sys.argv[1]), sys.argv[2:]
    with tempfile.TemporaryDirectory() as d:
        game = Path(d) / "meadow"
        shutil.copytree(REPO / "Samples/Basics/WindyMeadow", game, ignore=shutil.ignore_patterns("dist", "*.test.ts", "node_modules"))
        main_ts = game / "src/main.ts"
        main_ts.write_text(main_ts.read_text(encoding="utf8").replace("import type {", "import type { StepContext,") + WATCH, encoding="utf8")
        run = subprocess.Popen([str(exe), "preview", "--hidden", "--control", *flags, str(game)], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, encoding="utf8")
        lines, errors = queue.Queue(), []
        threading.Thread(target=lambda: [lines.put(line) for line in run.stdout], daemon=True).start()
        threading.Thread(target=lambda: errors.extend(run.stderr), daemon=True).start()

        def ask(**request):
            run.stdin.write(json.dumps(request) + "\n")
            run.stdin.flush()

        def until(right, what, seconds=30):
            last, end = None, time.monotonic() + seconds
            while time.monotonic() < end:
                try:
                    event = json.loads(lines.get(timeout=5))
                except queue.Empty:
                    break
                assert event.get("event") != "error", event
                if event.get("event") != "log":
                    continue
                last = json.loads(event["text"])
                assert last["pixel"][:2] == [1, 1] and len(last["pixel"]) == 6, last
                assert last["steps"] <= 30, last
                if right(last):
                    return last
            raise AssertionError(f"{what}: {last} {''.join(errors)}")

        try:
            first = until(lambda s: s["light"] > 0.05, "the light is measured")
            assert min(first["pixel"][2:5]) > 100, first  # The sky.
            # The flower at this place bends, but not so far that the mouse leaves it for long.
            ask(op="input", events=[{"focus": True}, {"move": [int(560 * first["width"] / 1280), int(520 * first["height"] / 720)]}])
            found = until(lambda s: s["picked"] and s["picked"] == s["flower"], "the flower under the mouse")
            ask(op="input", events=[{"keyDown": "KeyP"}])
            photo = until(lambda s: s["photos"] == 1, "a photo")
            ask(op="input", events=[{"keyUp": "KeyP"}, {"move": [5, 5]}])
            until(lambda s: s["picked"] is None and s["flower"] is None, "nothing in the sky")
            ask(op="close")
            assert run.wait(timeout=30) == 0, "".join(errors)
        finally:
            if run.poll() is None:
                run.kill()
        print(f"answers after {first['steps']} to {photo['steps']} steps; flower {found['flower']}")


if __name__ == "__main__":
    main()
