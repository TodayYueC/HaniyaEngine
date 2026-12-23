"""M3-N: a game uses npm packages that only calculate: old and new module forms, packages of packages, types; the license comes
with the release, and what needs a browser or Node.js is refused with a reason. The packages here are written by the test."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "Tools"))
from V2Common import find_ts_tool

MAIN = """import { defineAsset, defineSystem, gen } from "@haniya/engine";
import noise, { scale } from "@tiny/noise";
import * as path from "old-path";
import { twice } from "old-path/lib/twice.js";
import { step } from "./deep/step";
const box = defineAsset("box", () => gen.box({ width: noise(3) * scale }));
defineSystem({ name: "game.report", run(ctx) {
  ctx.metric("noise", noise(2));
  ctx.metric("path", path.length([[0, 0], [3, 4]]));
  ctx.metric("twice", twice(21));
  ctx.metric("step", step(1));
  ctx.metric("same", path.counter === noise.counter ? 1 : 0);
} });
export { box };
"""


def package(modules, name, files, **about):
    folder = modules / name
    for path, text in files.items():
        (folder / path).parent.mkdir(parents=True, exist_ok=True)
        (folder / path).write_text(text, encoding="utf8")
    (folder / "package.json").write_text(json.dumps({"name": name, "version": "1.2.3", **about}), encoding="utf8")


def main():
    if not (find_ts_tool(ROOT, "tsc", "HANIYA_TSC", required=False) and find_ts_tool(ROOT, "esbuild", "HANIYA_ESBUILD", required=False)):
        print("NpmPackages: tsc or esbuild is not installed")
        return 77
    exe, flags = Path(sys.argv[1]).resolve(), sys.argv[2:]
    with tempfile.TemporaryDirectory(prefix="haniya-npm-") as d:
        root = Path(d)
        game, modules = root / "game", root / "game/node_modules"

        def haniya(*args):
            done = subprocess.run([str(exe), *map(str, args)], capture_output=True, text=True, encoding="utf8", timeout=300)
            return json.loads(done.stdout)

        def build(good=True, *args):
            done = subprocess.run([sys.executable, "-X", "utf8", str(ROOT / "Tools/BuildTs.py"), str(game), "--dts", str(root / "engine.d.ts"), *args],
                                  capture_output=True, text=True, encoding="utf8", timeout=300)
            assert (done.returncode == 0) is good, done.stdout + done.stderr
            return done.stdout + done.stderr

        def metrics(project):
            (root / "request.json").write_text('{"ops": [{"op": "step"}]}', encoding="utf8")
            said = haniya("v2", *flags, project, root / "request.json")
            assert said["ok"], said
            return said["result"]["results"][0]["metrics"]

        assert haniya("new", game)["ok"] and haniya("dts", "--out", root / "engine.d.ts")["ok"]
        (game / "src/main.test.ts").unlink()
        main_ts = game / "src/main.ts"
        main_ts.write_text(MAIN, encoding="utf8")
        (game / "src/deep").mkdir()
        (game / "src/deep/step.ts").write_text('import { scale } from "@tiny/noise";\nexport const step = (x: number) => x + scale;\n', encoding="utf8")
        assert "npm install @tiny/noise" in build(good=False), "a missing package is not explained"

        package(modules, "counter", {"index.js": "let n = 0;\nmodule.exports = () => ++n;\nmodule.exports.made = {};\n", "COPYING": "Counter is free.\n"}, main="index.js")
        package(modules, "@tiny/noise", {
            "esm/index.js": "import counter from 'counter';\nconst noise = x => x * 0.5;\nnoise.counter = counter.made;\nexport default noise;\nexport const scale = 4;\n",
            "esm/index.d.ts": "declare const noise: { (x: number): number; counter: object };\nexport default noise;\nexport const scale: number;\n",
            "browser.js": "document.title = 'wrong file';\n", "LICENSE.md": "Tiny license, all of it.\n"},
            type="module", license="MIT", author="Ada", exports={".": {"types": "./esm/index.d.ts", "browser": "./browser.js", "import": "./esm/index.js"}})
        package(modules, "old-path", {
            "index.js": "var counter = require('counter');\nexports.counter = counter.made;\nexports.length = function (p) { return Math.hypot(p[1][0] - p[0][0], p[1][1] - p[0][1]); };\n"
                        "if (process.env.NODE_ENV !== 'production') throw new Error('development');\n",
            "index.d.ts": "export const counter: object;\nexport function length(points: number[][]): number;\n",
            "lib/twice.js": "exports.twice = x => 2 * x;\n", "lib/twice.d.ts": "export function twice(x: number): number;\n"}, main="./index.js", licenses=[{"type": "BSD"}])
        said = build()
        assert "counter" not in said, "the license of counter is in COPYING"
        expected = {"noise": 1, "path": 5, "twice": 42, "step": 5, "same": 1}
        assert metrics(game) == expected, metrics(game)
        assert not (game / ".haniya").exists()
        build(True, "--check")
        # The places of the game's own code are where they were.
        assert (game / "dist/main.js").read_text(encoding="utf8").splitlines()[1].startswith("import noise, { scale } from \"./npm/@tiny/noise.js\"")
        assert '"../npm/@tiny/noise.js"' in (game / "dist/deep/step.js").read_text(encoding="utf8")

        done = haniya("build", "--cache", root / "cache", "--scripts", "interpreted", "--out", root / "out", game)
        assert done["ok"], done
        text = (root / "out/licenses/npm.txt").read_text(encoding="utf8")
        for part in ("@tiny/noise 1.2.3", "License: MIT", "Author: Ada", "Tiny license, all of it.", "Counter is free.", "License: BSD"):
            assert part in text, f"{part} is missing:\n{text}"
        assert metrics(root / "out") == expected and not (root / "out/node_modules").exists()

        # A package without a license is worth a word; one that is not used any more goes away.
        package(modules, "quiet", {"index.js": "export const one = 1;\n", "index.d.ts": "export const one: number;\n"}, main="index.js", type="module")
        main_ts.write_text('import { one } from "quiet";\nconsole.log(one);\n', encoding="utf8")
        assert "quiet 1.2.3 does not state a license" in build()
        assert not (game / "dist/npm/old-path.js").exists() and (game / "dist/npm/quiet.js").exists()

        package(modules, "disk", {"index.js": "import { readFileSync } from 'node:fs';\nexport const read = readFileSync;\n", "index.d.ts": "export const read: unknown;\n"}, main="index.js")
        before = (game / "dist/main.js").read_bytes()
        main_ts.write_text('import { read } from "disk";\nconsole.log(read);\n', encoding="utf8")
        said = build(good=False)
        assert 'the package disk needs "fs", which only exists in Node.js' in said, said
        assert (game / "dist/main.js").read_bytes() == before
        package(modules, "page", {"index.js": "export const title = document.title;\n", "index.d.ts": "export const title: string;\n"}, main="index.js", type="module", license="MIT")
        main_ts.write_text('import { title } from "page";\nconsole.log(title);\n', encoding="utf8")
        build()
        said = haniya("v2", *flags, game, root / "request.json")
        assert not said["ok"] and "dist/npm/page.js:" in said["error"] and "only browsers have it" in said["error"], said
        main_ts.write_text('import { defineSystem } from "@haniya/engine";\ndefineSystem({ name: "a", run() { (globalThis as any).x; eval("setTimeout(1)"); } });\n', encoding="utf8")
        build()
        said = haniya("v2", *flags, game, root / "request.json")
        assert not said["ok"] and "a game has no timers" in said["error"], said
    print("NpmPackages: packages run, reload and ship with their licenses")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
