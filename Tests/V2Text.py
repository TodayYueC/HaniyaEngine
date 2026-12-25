"""M4-E: text of any language, with parts that look different, emoji in their colours, and @haniya/text-extended: markup, icons, links,
letters one by one, what text fields need, going back, and a release that brings the font it uses."""
import json
import pathlib
import subprocess
import sys
import tempfile

from Pictures import Picture
from V2Scenes import haniya

PACKAGE = "@haniya/text-extended"
SIZE = [640, 360]
MAIN = """import { Canvas, CanvasTexture, Lens, Transform, defineScene, defineSystem, gen, geometry, MeshInstance, type EntityId, type WorldState } from "@haniya/engine";
import { RichText, TextIcon, boxesOf, caretAt, indexAt, moved, text } from "@haniya/text-extended";
const coin = new CanvasTexture(32, 32); coin.clear("#00ff00");
text.emoji();
text.icon("coin", gen.image(coin), { width: 1, height: 1, depth: 0 });
text.look("gold", { color: "#fc3" });
text.look("link", { color: "#6cf" });
defineScene("main", (s) => {
  s.add("eye", { lens: { orthographic: true, height: 360 }, position: [0, 0, 10] });
  s.add("rich", { position: [-310, 100, 0] }).with(RichText, { text: "Pay [icon=coin] or [link=shop]visit the shop[/], [gold]متجر[/] 🎉", size: 30, maxWidth: 280 });
  s.add("typed", { position: [0, 100, 0] }).with(RichText, { text: "一个字一个字 [icon=coin] 出现", size: 30, shown: 0, speed: 30 });
  s.add("long", { position: [0, 40, 0] }).with(RichText, { text: "Nobody needs to read all of this, because it is far too long.", size: 30, maxWidth: 300, maxLines: 2 });
});
let saved: WorldState | undefined;
const of = (ctx: any, starts: string): EntityId => { let found!: EntityId; ctx.query([RichText], (q: any) => { for (const e of q.entities) if (ctx.get(e, RichText).text.startsWith(starts)) found = e; }); return found; };
defineSystem({ name: "game", writes: [RichText, Transform, Canvas], reads: [Lens, TextIcon], run(ctx) {
  if (ctx.tick === 0n) {
    const put = (y: number, content: any, more = {}) => { const e = ctx.spawn(); ctx.setTransform(e, { position: [-310, y, 0] }); ctx.setLabel(e, { text: content, size: 40, baseline: "top", ...more }); };
    put(175, ["😀", { text: " W", color: [0, 0, 1, 1] }, { width: 40, height: 20 }, { text: "I", outline: { width: 5, color: [1, 0, 0, 1] } }]);
    const c = new CanvasTexture(200, 60); c.fontSize = 40; c.textBaseline = "top"; c.fillStyle = "#fff"; c.fillText("😀", 0, 0); c.fillText([{ text: "I", color: "#f0f" }], 100, 0);
    const e = ctx.spawn(); ctx.setTransform(e, { position: [100, 145, 0] });
    ctx.add(e, MeshInstance, { mesh: ctx.createMesh(geometry.box({ width: 200, height: 60, depth: 1 })), material: ctx.createMaterial({ unlit: true, alpha: "blend", baseTexture: ctx.createTexture(c) }) });
  }
  if (ctx.input.keyPressed("KeyF")) {
    // A text field of three lines, the middle one read from the right: every place has a caret, and a click on the caret finds it again.
    const lines = ctx.layoutText("The quick brown\\nمرحبا abc\\n\\nend 😀.", { size: 10, maxWidth: 60 });
    let at = 0; const way = [0];
    for (;;) { const next = moved(lines, at, lines.lines[caretAt(lines, at).line]!.rtl ? "left" : "right"); if (next === at) break; way.push(at = next); }
    const lost = way.filter((a) => { const c = caretAt(lines, a); return caretAt(lines, indexAt(lines, c.x, (c.top + c.bottom) / 2)).x !== c.x; });  // Two places may have the same caret where the direction changes.
    const down = moved(lines, 2, "down"), up = moved(lines, down, "up", caretAt(lines, 2).x);
    console.log(JSON.stringify({ way, lost, up, home: moved(lines, 6, "home"), end: moved(lines, 0, "end"), boxes: boxesOf(lines, 2, 12).length, lines: lines.lines.length }));
    console.log(JSON.stringify({ fit: text.fit(ctx, "Some [size=2]big[/] text", { size: 100 }, { width: 300, height: 80 }), letters: text.length(ctx, "a[icon=coin]👨‍👩‍👧[[") }));
    console.log(JSON.stringify(["[nothing]x[/]", "[gold]x", "x[/]", "[size=big]x[/]", "[icon=key]", "[gold]x[/link]", "[color=reddish]x[/]", "[gold"].map((m) => { try { text.parse(m, 1); return "fine"; } catch (e) { return (e as Error).message; } })));
  }
  if (ctx.input.keyPressed("KeyI")) { let icons = 0; ctx.query([TextIcon], (q) => { icons += q.count; }); console.log(`icons ${icons}`); }
  if (ctx.input.keyPressed("KeyS")) saved = JSON.parse(JSON.stringify(ctx.capture([RichText], [RichText, Transform], { packages: true })));
  if (ctx.input.keyPressed("KeyC")) ctx.set(of(ctx, "Pay"), RichText, { text: "Paid" });
  if (ctx.input.keyPressed("KeyR")) ctx.restore(saved!, { replace: [RichText] });
  if (ctx.input.keyPressed("KeyD")) ctx.remove(of(ctx, "Pay"), RichText);
  if (ctx.input.keyPressed("KeyL")) {
    const e = of(ctx, "Pay"), box = text.links(e)[0]!.boxes[0]!;
    const hit = text.linkAt(ctx, -310 + (box.left + box.right) / 2, 100 + (box.top + box.bottom) / 2);
    console.log(hit?.name, hit?.entity === e, text.linkAt(ctx, -309, 101));
  }
} });
"""


class Game:
    def __init__(self, exe, flags, project, d):
        self.exe, self.flags, self.project, self.d = exe, flags, project, d

    def play(self, *ops):
        file = self.d / "request.json"
        file.write_text(json.dumps({"viewport": SIZE, "ops": [{"op": "step", "count": 2}, *ops]}), encoding="utf8")
        return haniya(self.exe, "v2", *self.flags, self.project, file)["results"][1:]


ASK = {"op": "package", "name": PACKAGE}


def press(key, steps=2):
    return [{"op": "input", "keysDown": [key]}, {"op": "step"}, {"op": "input", "keysDown": []}, {"op": "step", "count": steps}]


COUNT = press("KeyI", 1)


def icons(results):
    return [int(r["log"].split()[-1]) for r in results if r.get("log", "").startswith("icons ")]


def texts(result):
    return {t["text"][:3]: t for t in result["answer"]["texts"]}


def count(picture, box, like):
    x0, y0, x1, y1 = box
    return sum(like(*picture.rgb(x, y)) for y in range(y0, y1) for x in range(x0, x1))


def make(exe, d):
    project = d / "letters"
    haniya(exe, "new", project, "--name", "Letters")
    (project / "src/main.ts").write_text(MAIN, encoding="utf8")
    (project / "src/main.test.ts").unlink()
    settings = json.loads((project / "project.haniya").read_text(encoding="utf8"))
    settings["packages"] = {PACKAGE: "^1.0"}
    (project / "project.haniya").write_text(json.dumps(settings), encoding="utf8")
    return project


def seen(game):
    """Labels, a canvas and rich text in one picture."""
    file = game.d / f"seen-{game.project.name}.png"
    results = game.play({"op": "step", "count": 60}, {"op": "capture", "path": str(file)}, ASK)
    shown, p = texts(results[-1]), Picture(file)
    yellow, blue = lambda r, g, b: r > 180 and g > 130 and b < 120, lambda r, g, b: b > 150 and r < 90 and g < 90
    red, green = lambda r, g, b: r > 180 and g < 110 and b < 110, lambda r, g, b: g > 180 and r < 90 and b < 90
    top = (10, 5, 180, 70)
    label = count(p, (10, 5, 60, 70), yellow)
    canvas = count(p, (320, 5, 370, 70), yellow)
    assert label > 700 and abs(label - canvas) < label * 0.2, (label, canvas)  # The same face, twice.
    assert count(p, top, blue) > 100 and count(p, top, red) > 250, "colours or the outline of a label are missing"
    assert count(p, (420, 5, 470, 70), lambda r, g, b: r > 200 and b > 200 and g < 60) > 40, "the colour of a part on a canvas is missing"
    icon = count(p, (10, 45, 310, 130), green)
    assert 700 < icon < 1000, f"an icon of 30 x 30 has {icon} pixels"
    assert shown["Pay"]["lines"] == 2 and shown["Pay"]["missing"] == 4 and [link["name"] for link in shown["Pay"]["links"]] == ["shop"], shown["Pay"]  # No font has Arabic here.
    assert shown["Nob"]["lines"] == 2 and shown["Nob"]["text"] != "" and len(shown["Nob"]["text"]) < 50, shown["Nob"]
    return file.read_bytes()


def typing(game):
    """Half a second shows fifteen letters at thirty in a second; what is not seen yet keeps its place."""
    results = game.play({"op": "step", "count": 13}, ASK, *COUNT, {"op": "step", "count": 30}, ASK, *COUNT)
    before, after = (texts(r)["一个字"] for r in results if "answer" in r)
    assert 5 <= before["shown"] <= 8 and after["shown"] == after["letters"] == 11 and before["lines"] == after["lines"], (before, after)
    assert icons(results) == [1, 2], f"icons before and after the letters came to them: {icons(results)}"


def fields(game):
    said = next(r["log"] for r in game.play(*press("KeyF")) if r.get("log")).splitlines()
    way, sizes, wrong = map(json.loads, said)
    assert way["lost"] == [] and way["way"][-1] == 34 and 32 not in way["way"] and way["up"] == 2 and way["home"] == 0 and way["end"] == 9 and way["lines"] == 5 and way["boxes"] == 2, way
    assert 25 < sizes["fit"] < 32 and sizes["letters"] == 4, sizes
    for message, part in zip(wrong, ("no tag", "no end", "ends nothing", "needs a number", 'no icon "key"', "has to end first", "is not a colour", "without")):
        assert part in message and "character" in message, message


def again(game):
    """Back to a saved state: texts and their icons are there once."""
    results = game.play({"op": "step", "count": 40}, *COUNT, ASK, *press("KeyL"), *press("KeyS"), *press("KeyC"), *COUNT, ASK, *press("KeyR", 3), *COUNT, ASK, *press("KeyD"), *COUNT, ASK)
    assert "shop true undefined" in [r.get("log") for r in results], results
    assert icons(results) == [2, 1, 2, 1], results
    states = [texts(r) for r in results if "answer" in r]
    assert "Pai" in states[1] and "Pay" not in states[1] and "Pay" not in states[3], states
    assert states[2]["Pay"]["links"] == states[0]["Pay"]["links"] and len(states[2]) == 3, states[2]


def refused(game):
    """What is wrong says where, and nothing is drawn wrongly instead."""
    main = game.project / "src/main.ts"
    for old, new, expected in (('{ width: 40, height: 20 }', '{ text: "x", width: 40 }', "setLabel.text[2]"), ("width: 5, color", "width: 50, color", "span 3: an outline"),
                               ('{ text: " W", color: [0, 0, 1, 1] }', '{ text: " W", color: [0, 0, 1, 2] }', "setLabel.text[1].color"), ("text.emoji();", 'text.icon("x", gen.image(coin)); text.look("a b", {});', "cannot be a tag")):
        assert old in MAIN, old
        main.write_text(MAIN.replace(old, new, 1), encoding="utf8")
        file = game.d / "request.json"
        file.write_text(json.dumps({"viewport": SIZE, "ops": [{"op": "step"}]}), encoding="utf8")
        r = subprocess.run([str(game.exe), "v2", *game.flags, str(game.project), str(file)], capture_output=True, text=True, encoding="utf8", timeout=600)
        assert r.returncode and expected in json.loads(r.stdout).get("error", r.stdout), (expected, r.stdout[-1500:])
    main.write_text(MAIN, encoding="utf8")


def released(game, picture):
    build = lambda out: haniya(game.exe, "build", "--cache", game.d / "cache", "--out", out, game.project)
    release = game.d / "release"
    build(release)
    assert seen(Game(game.exe, game.flags, release, game.d)) == picture, "the release looks different"
    assert "SIL Open Font License" in (release / "licenses/packages/haniya-text-extended.txt").read_text(encoding="utf8")
    size = lambda folder: sum(f.stat().st_size for f in folder.rglob("*") if f.is_file())
    (game.project / "src/main.ts").write_text(MAIN.replace("text.emoji();", ""), encoding="utf8")
    build(game.d / "plain")
    assert size(release) - size(game.d / "plain") > 3_000_000, "the font comes along unused"


def main():
    exe, *flags = sys.argv[1:]
    exe = pathlib.Path(exe).resolve()
    with tempfile.TemporaryDirectory(prefix="haniya-text-") as name:
        d = pathlib.Path(name)
        game = Game(exe, flags, make(exe, d), d)
        picture = seen(game)
        print("PASS seen")
        for check in (typing, fields, again, refused):
            check(game)
            print("PASS", check.__name__)
        released(game, picture)
        print("PASS released")


if __name__ == "__main__":
    main()
