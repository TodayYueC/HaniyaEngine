"""M2-G through the real renderer: many material slots, large textures, and memory after releasing."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import wave

PROJECT = {"format": 2, "id": "66666666666666666666666666666666", "name": "Limits", "entry": "dist/main.js",
           "limits": {"resourceMemoryMiB": 512}}
CHURN = int(os.environ.get("HANIYA_CHURN", 1000))

MAIN = """
import { defineSystem, Transform, MeshInstance, Lens } from "@haniya/engine";
const pixels = new Uint8Array(2048 * 2048 * 4);
let churn = 0n, last = 0n;
defineSystem({
  name: "l.main", reads: [Transform], writes: [Transform, MeshInstance, Lens],
  run(ctx) {
    if (ctx.tick === 0n) {
      const cam = ctx.spawn();
      ctx.setTransform(cam, { position: [0, 0, 10] });
      ctx.add(cam, Lens, { orthographic: true, height: 10 });
      // Forty columns, each with its own slot and colour.
      const positions = [], normals = [], indices = [], submeshes = [], materials = [];
      for (let i = 0; i < 40; i++) {
        const x = -8 + i * 0.4, v = i * 4;
        positions.push(x, 0, 0, x + 0.4, 0, 0, x + 0.4, 4, 0, x, 4, 0);
        for (let n = 0; n < 4; n++) normals.push(0, 0, 1);
        indices.push(v, v + 1, v + 2, v, v + 2, v + 3);
        submeshes.push({ first: i * 6, count: 6, slot: i });
        materials.push(ctx.createMaterial({ name: "slot" + i, unlit: true, baseColor: [i % 2, (i >> 1) % 2, (i >> 2) % 2, 1] }));
      }
      ctx.add(ctx.spawn(), MeshInstance, { mesh: ctx.createMesh({ name: "columns", positions, normals, indices, submeshes }), materials });
      // One quad wears each texture in turn.
      churn = ctx.createMaterial({ name: "churn", unlit: true });
      ctx.add(ctx.spawn(), MeshInstance, { material: churn, mesh: ctx.createMesh({ name: "quad", positions: [-2,-4,0, 2,-4,0, 2,-1,0, -2,-1,0],
        normals: [0,0,1, 0,0,1, 0,0,1, 0,0,1], uvs: [0,1, 1,1, 1,0, 0,0], indices: [0,1,2, 0,2,3] }) });
      return;
    }
    if (ctx.action("big") > 0) {
      const big = new Uint32Array(4096 * 4096).fill(0xff0080ff);
      const next = ctx.createTexture({ width: 4096, height: 4096, format: "rgba8", pixels: new Uint8Array(big.buffer) });
      ctx.replaceMaterial(churn, { name: "churn", unlit: true, baseTexture: next });
      last = next;
    }
    if (ctx.action("churn") > 0) {
      new Uint32Array(pixels.buffer).fill((0xff000000 | Number(ctx.tick) * 40503) >>> 0, 0, 2048 * 64);
      const next = ctx.createTexture({ width: 2048, height: 2048, format: "rgba8", pixels });
      ctx.replaceMaterial(churn, { name: "churn", unlit: true, baseTexture: next });
      if (last) ctx.releaseTexture(last);
      last = next;
    }
    if (ctx.action("drop") > 0) {
      ctx.replaceMaterial(churn, { name: "churn", unlit: true });
      if (last) ctx.releaseTexture(last);
      last = 0n;
    }
  },
});
"""


CONTROLS = """
import { defineSystem } from "@haniya/engine";
let hum = 0n;
defineSystem({ name: "c.main", run(ctx) {
  if (ctx.tick === 0n) {
    try { ctx.playSound("hmm"); } catch (e) { console.log(e.message); }
    ctx.setWindow({ mouseLocked: true, cursor: "hidden", vsync: false, maxFps: 90 });
    hum = ctx.playSound("hum", { loop: true, bus: "music", gain: 1.5, fadeIn: 0.5 });
  }
  const [pad] = ctx.input.gamepads, [touch] = ctx.input.touches;
  ctx.metric("locked", ctx.input.mouseLocked ? 1 : 0);
  ctx.metric("pads", ctx.input.gamepads.length);
  ctx.metric("touch", touch ? ["began", "moved", "held", "ended"].indexOf(touch.phase) : -1);
  ctx.metric("dx", touch ? touch.dx : 0);
  if (!pad) return;
  ctx.metric("stick", pad.stick("left", 0)[0]);
  if (pad.pressed("south")) { ctx.rumble(pad.index, { low: 1, seconds: 0.25 }); ctx.setSound(hum, { rate: 2, fade: 1 }); }
  if (pad.released("south")) ctx.stopSound(hum, { fadeOut: 1 });
} });
"""


def controls(haniya, flags, d):
    """Controllers, touch, window requests and sound control through the command an AI uses, then a replay of them."""
    (d / "dist/main.js").write_text(CONTROLS, encoding="utf8")
    (d / "project.haniya").write_text(json.dumps({**PROJECT, "sounds": {"hum": "hum.wav"}}), encoding="utf8")
    with wave.open(str(d / "hum.wav"), "wb") as w:
        w.setparams((1, 2, 48000, 0, "NONE", ""))
        w.writeframes(b"\x00\x10" * 4800)
    pad = lambda x, buttons: {"op": "input", "gamepads": [None, {"name": "Pad", "axes": [x], "buttons": buttons}]}
    finger = lambda x: {"op": "input", "touches": [{"id": 4, "x": x, "y": 5}]}
    step, sounds = {"op": "step"}, {"op": "audio"}
    ops = [{"op": "recordStart"}, step, {"op": "window"}, sounds, pad(0.5, [0]), finger(10), step, {"op": "window"}, sounds,
           pad(1, []), finger(16), step, sounds, {"op": "input", "gamepads": [], "touches": []}, step, step,
           {"op": "recordFinish", "path": str(d / "c.replay")}, {"op": "replay", "path": str(d / "c.replay")}]
    request = d / "controls.json"
    request.write_text(json.dumps({"viewport": [64, 64], "ops": ops}), encoding="utf8")
    run = subprocess.run([str(haniya), "v2", *flags, str(d), str(request)], capture_output=True, text=True, timeout=120)
    assert run.returncode == 0, f"{run.stdout[-3000:]}\n{run.stderr[-3000:]}"
    r = json.loads(run.stdout)["result"]["results"]
    assert r[2]["window"] == {"mouseLocked": True, "cursor": "hidden", "vsync": False, "maxFps": 90}, r[2]
    assert 'there is no sound "hmm"; sounds are hum' in r[1]["log"], r[1]
    cue = r[3]["cues"][0]
    assert cue["loop"] and cue["bus"] == "music" and cue["gain"] == 1.5 and cue["fadeIn"] == 0.5, cue
    m = r[6]["metrics"]
    assert m["locked"] == 1 and m["pads"] == 1 and m["touch"] == 0 and m["stick"] == 0.5, m
    assert r[7]["rumble"][0]["gamepad"] == 1 and r[7]["rumble"][0]["low"] == 1, r[7]
    assert r[8]["controls"][0]["op"] == "set" and r[8]["controls"][0]["sound"] == cue["sounds"][0] and r[8]["controls"][0]["rate"] == 2, r[8]
    m = r[11]["metrics"]
    assert m["touch"] == 1 and m["dx"] == 6 and m["stick"] == 1, m
    assert r[12]["controls"][0]["op"] == "stop" and r[12]["controls"][0]["fade"] == 1, r[12]
    assert r[14]["metrics"]["touch"] == 3 and r[14]["metrics"]["pads"] == 0 and r[15]["metrics"]["touch"] == -1, r[14:16]
    assert r[-1]["matches"] and not r[-1]["rebound"] and r[-1]["compared"] == 5, r[-1]


def main():
    flags = [a for a in sys.argv[1:] if a.startswith("--")]
    haniya = Path([a for a in sys.argv[1:] if not a.startswith("--")][0]).resolve()
    with tempfile.TemporaryDirectory(prefix="haniya-v2-limits-") as td:
        d = Path(td)
        (d / "dist").mkdir()
        (d / "project.haniya").write_text(json.dumps(PROJECT), encoding="utf8")
        (d / "dist/main.js").write_text(MAIN, encoding="utf8")
        one = lambda name: [{"op": "action", "name": name, "value": 1}, {"op": "step"}, {"op": "action", "name": name, "value": 0}]
        columns = [{"op": "query", "x": round(19.6 + 7.2 * i), "y": 54} for i in range(40)]
        # A few warm-up rounds first, so pools and caches exist when the baseline is taken.
        ops = [{"op": "step"}, *columns, {"op": "query", "x": 160, "y": 135}]
        warm = []
        for _ in range(8):
            warm += one("churn") + [{"op": "query", "x": 160, "y": 135}]
        settle = one("drop") + [{"op": "step"}, {"op": "query", "x": 160, "y": 135}, {"op": "step"}, {"op": "query", "x": 160, "y": 135}, {"op": "memory"}]
        ops += warm + settle
        base_at = len(ops) - 1
        for _ in range(CHURN):
            ops += one("churn") + [{"op": "query", "x": 160, "y": 135}]
        ops += settle
        end_at = len(ops) - 1
        ops += one("big") + [{"op": "query", "x": 160, "y": 135}]
        request = d / "request.json"
        request.write_text(json.dumps({"viewport": [320, 180], "ops": ops}), encoding="utf8")
        run = subprocess.run([str(haniya), "v2", *flags, str(d), str(request)], capture_output=True, text=True, timeout=600)
        assert run.returncode == 0, f"{run.stdout[-3000:]}\n{run.stderr[-3000:]}"
        result = json.loads(run.stdout)["result"]
        res = result["results"]
        for i, q in enumerate(res[1:41]):
            assert q["hit"] and q["hit"]["material"] == f"slot{i}", (i, q)
            want = [255 * (i % 2), 255 * ((i >> 1) % 2), 255 * ((i >> 2) % 2)]
            assert q["rgba"][:3] == want, (i, q["rgba"], want)
        big = res[-1]
        assert big["hit"]["material"] == "churn" and big["rgba"][0] == 255 and big["rgba"][2] == 0, big["rgba"]
        assert abs(big["rgba"][1] - 128) <= 1, big["rgba"]  # sRGB decode, then encode, in 8 bits
        base, end = res[base_at], res[end_at]
        mib = 1 << 20
        grown = {k: (end[k] - base[k]) / mib for k in ("processBytes", "gpuBytes")}
        print(f"{result['device']}: {CHURN} textures of 2048x2048 created and released; "
              f"process {base['processBytes'] / mib:.0f} -> {end['processBytes'] / mib:.0f} MiB, "
              f"GPU {base['gpuBytes'] / mib:.0f} -> {end['gpuBytes'] / mib:.0f} MiB")
        assert end["resources"] == base["resources"] and end["resources"]["textures"] == 0, (base, end)
        # The upload allocator keeps or returns one 64 MiB staging block depending on timing; 16,000 MiB passed through.
        assert grown["processBytes"] < 96 and grown["gpuBytes"] < 32, grown
        controls(haniya, flags, d)
    print("V2Limits: all passed")


if __name__ == "__main__":
    main()
