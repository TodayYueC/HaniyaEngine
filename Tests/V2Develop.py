"""M2-I: the commands an AI develops with. `haniya profile` finds a slow system that was put in on purpose, `haniya test`
reports where, on what and with which values a check failed, debug lines show in captures only, and controls that the
player changed are there again after a restart."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile

from Pictures import Picture

PROJECT = {"format": 2, "id": "88888888888888888888888888888888", "name": "Develop", "entry": "dist/main.js",
           "actions": {"right": ["key:KeyD", "pad:leftX"], "jump": ["key:Space"], "slow": []}}

MAIN = r"""
import { defineSystem, defineComponent, f32, i32, geometry, Transform, MeshInstance, Lens, Light } from "@haniya/engine";
export const Hero = defineComponent("game.Hero", { speed: f32(3), jumps: i32(0) });
let slow = false;
defineSystem({ name: "game.scene", writes: [Transform, MeshInstance, Lens, Light, Hero], run(ctx) {
  if (ctx.tick !== 0n) return;
  const box = ctx.createMesh(geometry.box({})), grey = ctx.createMaterial({ baseColor: [0.5, 0.5, 0.5, 1], unlit: true });
  const camera = ctx.spawn(); ctx.setTransform(camera, { position: [0, 0, 10] }); ctx.add(camera, Lens, { fovY: 0.8 });
  const hero = ctx.spawn({ member: "hero" }); ctx.setTransform(hero, { position: [0, 0, 0] });
  ctx.add(hero, MeshInstance, { mesh: box, material: grey }); ctx.add(hero, Hero, {});
  for (let i = 0; i < 2; i++) { const e = ctx.spawn({ member: "twin" }); ctx.setTransform(e, { position: [i * 2 - 1, 3, 0] }); }
} });
defineSystem({ name: "game.move", after: ["game.scene"], writes: [Transform, Hero], run(ctx) {
  const found = []; ctx.query([Hero, Transform], (b) => { for (let i = 0; i < b.count; i++) found.push(b.entities[i]); });
  for (const e of found) {
    const t = ctx.get(e, Transform), h = ctx.get(e, Hero);
    ctx.setTransform(e, { ...t, position: [t.position[0] + ctx.action("right") * h.speed * ctx.dt, t.position[1], t.position[2]] });
    if (ctx.actionPressed("jump")) ctx.set(e, Hero, { jumps: h.jumps + 1 });
    ctx.debug.box(t.position, [2, 2, 2], { color: [1, 0, 0] });
    if (ctx.tick === 1n) ctx.debug.line([-3, 2, 0], [3, 2, 0], { color: [0, 1, 0], seconds: 0.05 });
  }
} });
defineSystem({ name: "game.enemies", run(ctx) {
  if (ctx.action("slow") === 0) return;
  let sum = 0;
  ctx.measure("find paths", () => { for (let i = 0; i < 300000; i++) sum += Math.sqrt(i); });
  ctx.metric("sum", sum);
} });
"""

TESTS = r"""
import { defineTest, Transform } from "@haniya/engine";
import { Hero } from "./main.js";
defineTest("walks right while the key is held", function* (t) {
  yield;
  const hero = t.find("hero");
  t.hold("key:KeyD");
  yield 60;
  t.near(t.get(hero, Transform).position[0], 3, 0.001, "distance");
  t.release("key:KeyD");
  yield 30;
  t.check(hero, Transform, { position: [3, 0, 0] }, 0.001);
});
defineTest("a tap jumps once", function* (t) {
  yield 2;
  t.press("jump"); yield 5;
  t.press("key:Space"); yield 5;
  t.check(t.find("hero"), Hero, { jumps: 2 });
  const hit = yield { op: "query", x: 320, y: 180 };
  t.equal(hit.hit.origin.member, "hero", "what is in the middle");
  yield* t.until((ctx) => ctx.tick === 20n, 30, "tick 20");
});
defineTest("fails on purpose", function* (t) {
  yield 5;
  t.hold("right"); yield 10;
  t.check(t.find("hero"), Hero, { speed: 3, jumps: 7 });
});
defineTest("says how long it takes", { maxSteps: 40, arguments: ["--easy"] }, function* (t) {
  yield 1;
  t.equal(t.ctx.input.launch.arguments, ["--easy"]);
  yield 60;
});
defineTest("has a bug", function* (t) { yield 3; t.find("twin"); });
defineTest("changes the world", function* (t) { yield 1; t.ctx.destroy(t.find("hero")); });
"""


def haniya(exe, *args, fails=False):
    run = subprocess.run([str(exe), *map(str, args)], capture_output=True, text=True, encoding="utf8", timeout=240)
    out = json.loads(run.stdout)
    assert (run.returncode != 0) == fails and out["ok"] != fails, f"{args}: {run.returncode}\n{run.stdout[-3000:]}\n{run.stderr[-2000:]}"
    return out["result"] if "result" in out else out["error"]


def tests(exe, flags, d):
    r = haniya(exe, "test", *flags, d, fails=True)
    by = {t["test"]: t for t in r["tests"]}
    assert r["passed"] == 2 and r["failed"] == 4, r
    assert by["walks right while the key is held"]["passed"] and by["walks right while the key is held"]["steps"] == 91, by
    failure = by["fails on purpose"]["failure"]
    assert failure["step"] == 15 and failure["what"] == "game.Hero.jumps" and failure["expected"] == 7 and failure["actual"] == 0, failure
    assert '"hero"' in failure["object"] and "game.scene at dist/main.js:" in failure["object"], failure
    line = 1 + TESTS[:TESTS.index("speed: 3, jumps: 7")].count("\n")
    assert failure["location"].startswith(f"dist/game.test.js:{line}:"), failure
    assert by["says how long it takes"]["failure"]["expected"] == 40 and by["says how long it takes"]["steps"] == 40, by["says how long it takes"]
    assert "2 entities were spawned with" in by["has a bug"]["failure"]["error"] and by["has a bug"]["failure"]["step"] == 3, by["has a bug"]
    assert "cannot change it" in by["changes the world"]["failure"]["error"] or "not change it" in by["changes the world"]["failure"]["error"], by
    only = haniya(exe, "test", *flags, d, "tap")
    assert only["passed"] == 1 and len(only["tests"]) == 1, only
    # Outside `haniya test` the module with the tests is not even loaded.
    r = request(exe, flags, d, [{"op": "step"}, {"op": "describe"}])
    assert "test" not in json.dumps(r[1]["components"]) and r[0]["tick"] == 1


def request(exe, flags, d, ops, **more):
    path = d / "request.json"
    path.write_text(json.dumps({"viewport": [640, 360], "ops": ops, **more}), encoding="utf8")
    return haniya(exe, "v2", *flags, d, path)["results"]


def profile(exe, flags, d):
    slow = d / "slow.json"
    slow.write_text(json.dumps({"ops": [{"op": "action", "name": "slow", "value": 1}]}), encoding="utf8")
    r = haniya(exe, "profile", *flags, "--size", "640x360", "--warmup", 5, "--steps", 20, "--request", slow, d)
    print("\n".join(r["findings"]))
    top = r["systems"][0]
    line = 1 + MAIN[:MAIN.index('defineSystem({ name: "game.enemies"')].count("\n")
    assert top["name"] == "game.enemies" and top["source"].startswith(f"dist/main.js:{line}:"), top
    assert r["parts"][0]["name"] == "game.enemies / find paths" and r["parts"][0]["averageMs"] > 0.8 * top["averageMs"], r["parts"]
    assert "game.enemies" in r["findings"][1] and "find paths" in r["findings"][1], r["findings"]
    assert r["steps"] == 20 and len(r["frames"]["rows"]) == 20 and len(r["detail"]["rows"]) == 20, r["frames"]
    assert r["gpu"]["averageMs"] > 0 and r["passes"] and r["draws"]["calls"] >= 1 and r["memory"]["gpuBytes"] > 0, r
    total = sum(p["averageMs"] for p in r["passes"])
    assert total <= r["gpu"]["averageMs"] * 1.05 + 0.02, (total, r["gpu"])
    fast = haniya(exe, "profile", *flags, "--size", "640x360", "--warmup", 5, "--steps", 20, d)
    assert fast["cpu"]["averageMs"] < r["cpu"]["averageMs"] / 2 and not fast["parts"], (fast["cpu"], r["cpu"])


def lines(exe, flags, d):
    capture = lambda name: {"op": "capture", "path": str(d / name)}
    one = request(exe, flags, d, [{"op": "step", "count": 2}, capture("shown.png"), {"op": "debug", "visible": False}, capture("hidden.png"),
                                  {"op": "debug", "visible": True}, {"op": "step", "count": 3}, capture("still.png"), {"op": "step"}, capture("later.png")])
    assert one[1]["colorHash"] != one[3]["colorHash"], one

    def coloured(name, channel):
        p = Picture(d / name)
        return sum(1 for row in p.rows for x in range(0, len(row), p.channels) if row[x + channel] > 200 and row[x + 1 - channel] < 60)

    seen = {name: (coloured(name + ".png", 0), coloured(name + ".png", 1)) for name in ("shown", "hidden", "still", "later")}
    print("line pixels (red, green):", seen)
    assert seen["shown"][0] > 300 and seen["shown"][1] > 200 and seen["hidden"] == (0, 0), seen
    # The box is drawn anew each step; the green line was drawn once, for 0.05 s: three steps more.
    assert seen["still"] == seen["shown"] and seen["later"] == (seen["shown"][0], 0), seen


def rebinding(exe, flags, d):
    (d / "dist/main.js").write_text(MAIN + r"""
defineSystem({ name: "game.menu", run(ctx) {
  if (ctx.input.keyPressed("F1")) ctx.rebind("jump", ["key:KeyE"]);
  ctx.metric("jump", ctx.action("jump"));
  if (ctx.input.keyPressed("F2")) ctx.quit();
} });""", encoding="utf8")
    key = lambda *names: {"op": "input", "keysDown": list(names)}
    first = request(exe, flags, d, [key("F1"), {"op": "step"}, key("KeyE"), {"op": "step"}, {"op": "window"}, key("F2"), {"op": "step", "count": 100}])
    assert first[3]["metrics"]["jump"] == 1 and first[4]["bindings"] == {"jump": ["key:KeyE"]}, first[3:5]
    assert first[6]["tick"] == 3, first[6]  # It ended with the step that asked for it.
    again = request(exe, flags, d, [key("Space"), {"op": "step"}, key("KeyE"), {"op": "step"}], bindings=first[4]["bindings"])
    assert again[1]["metrics"]["jump"] == 0 and again[3]["metrics"]["jump"] == 1, again


def main():
    flags = [a for a in sys.argv[1:] if a.startswith("--")]
    exe = Path([a for a in sys.argv[1:] if not a.startswith("--")][0]).resolve()
    with tempfile.TemporaryDirectory(prefix="haniya-v2-develop-") as td:
        d = Path(td)
        (d / "dist").mkdir()
        (d / "project.haniya").write_text(json.dumps(PROJECT), encoding="utf8")
        (d / "dist/main.js").write_text(MAIN, encoding="utf8")
        (d / "dist/game.test.js").write_text(TESTS, encoding="utf8")
        for check in (tests, profile, lines, rebinding):
            check(exe, flags, d)
    print("V2Develop: all passed")


if __name__ == "__main__":
    main()
