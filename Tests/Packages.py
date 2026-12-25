"""M4-A: a game with optional packages: scripts, C++ libraries and packages that need each other; what they say while it runs, saving
and restoring what they keep; a release that comes with what it uses and nothing of packages that only builds have."""
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import zipfile

MAIN = """import { defineAsset, defineComponent, defineSystem, i32, Transform, type EntityId } from "@haniya/engine";
import { addScore, scoreOf } from "@test/score";
import { pointed } from "@test/blob";
import { wordFor } from "test-words";
const Player = defineComponent("game.Player", { id: i32(0) });
const spike = defineAsset("spike", () => pointed(1.5));
let saved: ReturnType<import("@haniya/engine").StepContext["capture"]> | null = null;
defineSystem({ name: "game.play", writes: [Player, Transform], run(ctx) {
  if (ctx.tick === 1n) for (const id of [1, 2]) ctx.add(ctx.spawnModel(spike.key).root, Player, { id });
  const players: EntityId[] = [];
  ctx.query([Player], (batch) => { for (const entity of batch.entities) players.push(entity as EntityId); });
  for (const entity of players) {
    if (ctx.tick === 2n) console.log("word", addScore(entity, ctx.get(entity, Player)!.id));
    if (ctx.tick === 5n) console.log("score", scoreOf(entity), wordFor(0));
  }
  if (ctx.tick === 3n) {
    saved = JSON.parse(JSON.stringify(ctx.capture([Player], [Player, Transform], { packages: true })));
    for (const entity of players) addScore(entity, 50);
  }
  if (ctx.tick === 4n) console.log("lost", ctx.restore(saved!, { replace: [Player] }).lost.length);
} });
"""


def main():
    exe, flags = Path(sys.argv[1]).resolve(), sys.argv[4:]
    fixtures = Path(__file__).resolve().parent / "Fixtures/Packages"
    with tempfile.TemporaryDirectory(prefix="haniya-packages ") as d:
        root = Path(d)
        game = root / "游戏"

        def haniya(*args):
            done = subprocess.run([str(exe), *map(str, args)], capture_output=True, text=True, encoding="utf8", timeout=600)
            return json.loads(done.stdout)

        def good(*args):
            said = haniya(*args)
            assert said["ok"], said
            return said["result"]

        def refused(text, *args):
            said = haniya(*args)
            assert not said["ok"] and text in json.dumps(said, ensure_ascii=False).replace('\\"', '"'), (text, said)

        def play(project, *ops):
            (root / "request.json").write_text(json.dumps({"viewport": [160, 90], "ops": ops}), encoding="utf8")
            return good("v2", *flags, project, root / "request.json")["results"]

        def settings(**changes):
            file = game / "project.haniya"
            file.write_text(json.dumps({**json.loads(file.read_text("utf8")), **changes}), encoding="utf8")

        good("new", game)
        (game / "src/main.test.ts").unlink()
        source = game / "src/main.ts"
        source.write_text(MAIN, encoding="utf8")
        for name, library in (("score", sys.argv[2]), ("blob", sys.argv[3]), ("words", None)):
            shutil.copytree(fixtures / name, game / "Packages" / name)
            if library:
                shutil.copy(library, game / "Packages" / name)

        # What is not named in project.haniya is not there, and the error says what to write.
        refused('src/main.ts imports the package "@test/score"; add it to project.haniya: "packages": {"@test/score": "^1.4.0"}', "scripts", game)
        settings(packages={"@test/score": "^1", "@test/blob": "*"})
        good("scripts", game)
        dist = {p.relative_to(game / "dist").as_posix() for p in (game / "dist").rglob("*.js")}
        assert dist == {"main.js", "packages/@test/score/index.js", "packages/test-words/index.js", "packages/test-words/names.js", "packages/@test/blob/index.js"}, dist
        assert good("scripts", game)["changed"] == 0
        good("scripts", "--check", game)

        # It runs, says what it does, and its state comes back with that of the world.
        before = [{"op": "step", "count": 4}, {"op": "package", "name": "@test/score", "question": {"over": 51}}, {"op": "step", "count": 2}, {"op": "package", "name": "@test/score"}]
        told = play(game, {"op": "describe"}, *before)
        packages = {p["name"]: p for p in told[0]["packages"]}
        assert set(packages) == {"@test/score", "@test/blob", "test-words"} and packages["@test/score"]["answers"] and not packages["@test/blob"]["answers"], packages
        assert len(told[2]["answer"]["players"]) == 1 and told[2]["answer"]["players"][0]["total"] == 52 and isinstance(told[2]["answer"]["players"][0]["entity"], str), told[2]
        one = told[2]["answer"]["players"][0]
        asked = {"op": "package", "name": "@test/score", "question": {"of": {"entity": one["entity"]}}}
        assert play(game, {"op": "step", "count": 4}, asked)[1]["answer"] == {"total": one["total"]}
        assert sorted(p["total"] for p in told[4]["answer"]["players"]) == [1, 2], told[4]
        log = "".join(r.get("log") or "" for r in told)
        assert "word one" in log and "lost 0" in log and "score 2 none" in log, log
        (root / "request.json").write_text(json.dumps({"ops": [{"op": "package", "name": "nobody"}]}), encoding="utf8")
        refused("there are test-words, @test/score", "v2", *flags, game, root / "request.json")

        # A changed package counts as changed scripts.
        words = game / "Packages/words/src/names.ts"
        words.write_text(words.read_text("utf8").replace('"one"', '"uno"'), encoding="utf8")
        assert "word uno" in json.dumps(play(game, {"op": "step", "count": 4}))
        words.write_text("export const names: number = 1;\n", encoding="utf8")
        refused("Packages/words/src/index.ts:4:", "scripts", game)
        shutil.copy(fixtures / "words/src/names.ts", words)

        # The release has the runtime packages with their licenses, and the shape of the build package but nothing else of it.
        out = root / "out/Game"
        made = good("pack", "--out", out, game)["released"]
        assert made["packages"] == {"test-words": "0.2.4", "@test/score": "1.4.0"}, made
        files = {p.relative_to(out).as_posix() for p in out.rglob("*") if p.is_file()}
        assert any(f.startswith("packages/@test/score/test_score.") for f in files) and not any("blob" in f for f in files), files
        assert "License text of score" in (out / "licenses/packages/test-score.txt").read_text("utf8")
        assert not any("blob" in name for name in zipfile.ZipFile(str(out) + ".zip").namelist())
        text = "".join(p.read_text("utf8") for p in (out / "dist").rglob("*.js"))
        assert "pointed" not in text and "gen." not in text and "definePackage" in text
        shutil.move(game / "Packages", root / "gone")
        after = play(out, *before)
        assert [a.get("answer") for a in after] == [a.get("answer") for a in told[1:]], after
        shutil.move(root / "gone", game / "Packages")

        # A build package that the game would need while it runs.
        for text, change in (("makes content while the game runs with test_blob", ('pointed(1.5));', 'pointed(1.5), { lifetime: "load" });')),
                             ("src/main.ts:20:", ("if (ctx.tick === 4n)", "if (ctx.tick === 9n) console.log(String(pointed(2)));\n  if (ctx.tick === 4n)"))):
            source.write_text(MAIN.replace(*change), encoding="utf8")
            refused(text, "build", "--out", out, game)
        source.write_text(MAIN, encoding="utf8")
        assert (out / "project.haniya").is_file()

        # Named but not used: it stays away, and the build says so.
        source.write_text(MAIN.replace('import { pointed } from "@test/blob";\n', 'import { gen } from "@haniya/engine";\n').replace("pointed(1.5)", "gen.box({ width: 1 })"), encoding="utf8")
        notes = good("build", "--out", out, game)["released"]["notes"]
        assert any("no script imports the package @test/blob" in n for n in notes), notes

        # What the packages themselves do wrong.
        about = game / "Packages/words/package.haniya"
        about.write_text(about.read_text("utf8").replace("0.2.4", "0.3.0"), encoding="utf8")
        refused("@test/score 1.4.0 wants ^0.2.1", "scripts", game)
        shutil.copy(fixtures / "words/package.haniya", about)
        entry = game / "Packages/words/src/index.ts"
        entry.write_text(entry.read_text("utf8").replace("definePackage(", "void ("), encoding="utf8")
        refused("call definePackage", "scripts", game)

        listed = good("describe", "packages", game)["packages"]
        assert {"@test/score", "@test/blob", "test-words"} <= {p["name"] for p in listed}, listed
    print("packages ok")


main()
