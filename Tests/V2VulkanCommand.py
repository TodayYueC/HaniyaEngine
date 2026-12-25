"""M1-C / Stage 1: End-to-end Vulkan v2 observation, input replay, player resize/no-audio & missing-WAV verification."""
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile


CONTROLS = """
import { defineSystem } from "@haniya/engine";
defineSystem({ name: "c.main", run(ctx) {
  const why = ctx.input.bindingsError;
  if (ctx.tick === 1n) ctx.rebind(ACTION, ["key:KeyE"]);
  if (ctx.tick < 2n) return;
  if (ctx.actionBindings("jump")[0] !== "key:KeyE") throw new Error("the new key is not used");
  if (SAVED ? why !== null : !why || !why.includes("taken")) throw new Error("bindingsError is " + why);
  if (ctx.tick === 3n) ctx.quit();
} });
"""


def unsaved_controls(player, d, env):
    """The player's folder cannot be made because a file has its name: the game goes on, and says so."""
    (d / "dist").mkdir(parents=True)
    (d / "project.haniya").write_text(json.dumps({"format": 2, "id": "66666666666666666666666666666612", "name": "Controls", "entry": "dist/main.js",
                                                  "actions": {"jump": ["key:Space"]}}), encoding="utf8")
    taken = d / "taken"
    taken.write_text("not a folder", encoding="utf8")

    def play(data, action, saved):
        (d / "dist/main.js").write_text(CONTROLS.replace("ACTION", json.dumps(action)).replace("SAVED", json.dumps(saved)), encoding="utf8")
        return subprocess.run([str(player), "--hidden", "--ticks", "100", "--data", str(data), str(d)], capture_output=True, encoding="utf8", env=env, timeout=60)

    r = play(taken, "jump", False)
    assert r.returncode == 0 and "controls are not saved" in r.stderr and taken.as_posix() in r.stderr and "cannot be written: " in r.stderr, r
    assert taken.read_text("utf8") == "not a folder"
    r = play(taken, "jmp", False)
    assert r.returncode == 1 and "no such action" in r.stderr and "not saved" not in r.stderr, r
    r = play(d / "own", "jump", True)
    assert r.returncode == 0 and "not saved" not in r.stderr, r
    assert json.loads((d / "own/controls.json").read_text("utf8")) == {"jump": ["key:KeyE"]}


def main():
    val_flags = [a for a in sys.argv[1:] if a in ("--validation", "--require-validation")]
    pos_args = [a for a in sys.argv[1:] if a not in ("--validation", "--require-validation")]
    haniya = Path(pos_args[0]).resolve()
    player = Path(pos_args[1]).resolve() if len(pos_args) > 1 else None
    root = Path(__file__).resolve().parents[1]
    project = root / "Tests" / "Fixtures" / "V2Smoke" / "project.haniya"

    with tempfile.TemporaryDirectory(prefix="haniya-v2-vk-") as td:
        d = Path(td)
        shot = d / "frame.png"
        replay = d / "run.replay"
        req = d / "request.json"
        ops = [
            {"op": "describe"},
            {"op": "dts"},
            {"op": "recordStart"},
            {"op": "step", "count": 2},
            {"op": "capture", "path": str(shot)},
            {"op": "query", "x": 80, "y": 90},      # hero quad center
            {"op": "query", "x": 120, "y": 40},     # clipped quad inside scissor (left half)
            {"op": "query", "x": 200, "y": 40},     # clipped quad outside scissor (right half -> id == 0)
            {"op": "action", "name": "ping", "value": 1.0},
            {"op": "step", "count": 1},
            {"op": "audio"},
            {"op": "input", "keysDown": [7], "mouse": [100, 50], "mouseDown": [1]},
            {"op": "step", "count": 2},             # hero moves +20 in X
            {"op": "input", "focus": False},        # focus lost clears held 'D' (no sticky input)
            {"op": "step", "count": 2},             # hero must NOT move further
            {"op": "recordFinish", "path": str(replay)},
            {"op": "replay", "path": str(replay)},
            {"op": "reload", "modules": [{"path": "dist/main.js", "code": "const x = (\n"}]},
            {"op": "query", "x": 100, "y": 90},     # hero at moved X (-80 + 20 = -60 -> pixel 100, 90)
            {"op": "shader", "name": "v2_fog", "mode": "hooks", "hooks": ["fog"],
             "code": "float3 fog(float3 c, float d, float3 p, EnvContext env) { return lerp(c, float3(0.1, 0.2, 0.3), 0.25); }\n"},
            {"op": "env", "fogShader": "v2_fog", "time": 1.5},
            {"op": "query", "x": 100, "y": 90},
            {"op": "shader", "name": "v2_fog", "mode": "hooks", "hooks": ["fog"],
             "code": "\nfloat3 fog(float3 c, float d, float3 p, EnvContext env) { return nope_symbol; }\n"},
            {"op": "query", "x": 100, "y": 90},
            {"op": "atmosphere", "atmosphere": {"toneMap": "agx", "ibl": {"envSize": 32, "irradianceSize": 16, "prefilterSize": 32}}},
            {"op": "query", "x": 100, "y": 90},
            {"op": "atmosphere", "atmosphere": None},
            {"op": "query", "x": 100, "y": 90},
            {"op": "shader", "name": "v2_invert", "mode": "pass",
             "code": "float4 effect(float2 uv) { return float4(1.0 - source(uv).rgb, 1.0); }\n"},
            {"op": "pipeline", "pipeline": {"passes": [
                {"name": "invert", "slot": "beforePost", "shader": "v2_invert", "textures": {"sc": "sceneColor"}}]}},
            {"op": "query", "x": 100, "y": 90},
            {"op": "pipeline", "reset": True},
            {"op": "query", "x": 100, "y": 90},
            # A viewport change rebuilds the observer; atmosphere and pipeline must survive it.
            {"op": "atmosphere", "atmosphere": {"toneMap": "agx", "ibl": {"envSize": 32, "irradianceSize": 16, "prefilterSize": 32}}},
            {"op": "pipeline", "pipeline": {"passes": [
                {"name": "invert", "slot": "beforePost", "shader": "v2_invert", "textures": {"sc": "sceneColor"}}]}},
            {"op": "query", "x": 100, "y": 90},
            {"op": "viewport", "width": 320, "height": 180},
            {"op": "query", "x": 100, "y": 90},
        ]
        req.write_text(json.dumps({"seed": 7, "viewport": [320, 180], "ops": ops}), encoding="utf8")

        proc = subprocess.run([str(haniya), "v2", *val_flags, str(project), str(req)], capture_output=True, text=True, timeout=120)
        assert proc.returncode == 0, f"haniya v2 failed (rc={proc.returncode:#x}):\n{proc.stdout}\n{proc.stderr}"
        resp = json.loads(proc.stdout)
        assert resp["ok"], resp
        res = resp["result"]["results"]
        assert len(res) == len(ops)

        (desc, dts_r, _, step0, cap, hero_q, clip_in, clip_out, _, _, audio_r,
         _, step_move, _, step_blur, _, rep_r, bad_reload, moved_q,
         sh_ok, env_ok, fog_q1, sh_bad, fog_q2, atm_on, atm_q1, atm_off, atm_q2,
         inv_ok, pipe_on, pipe_q1, pipe_off, pipe_q2,
         _, _, view_q1, _, view_q2) = res
        assert 'declare module "@haniya/engine"' in dts_r["dts"]
        assert step0["metrics"]["textWidth"] > 0, step0
        assert shot.is_file() and shot.stat().st_size > 100
        assert cap["frameKey"] == hero_q["frameKey"] == clip_in["frameKey"] == clip_out["frameKey"]
        assert hero_q["id"] > 0 and hero_q["hit"]["origin"]["member"] == "hero", hero_q
        assert "dist/main.js:" in hero_q["hit"]["origin"]["location"], hero_q
        assert clip_in["id"] > 0 and clip_in["hit"]["origin"]["member"] == "clipped", clip_in
        assert clip_out["id"] == 0 and clip_out["hit"] is None, clip_out
        assert step_move["metrics"]["heroX"] == -60.0, step_move
        assert step_blur["metrics"]["heroX"] == -60.0, f"sticky key after focus loss: {step_blur}"
        assert len(audio_r["cues"]) == 1 and audio_r["cues"][0]["cue"] == "ping", audio_r
        assert rep_r["matches"] is True and rep_r["rebound"] is False and rep_r["compared"] == 7, rep_r
        assert bad_reload["ok"] is False and "dist/main.js:" in bad_reload["diagnostic"]["path"], bad_reload
        assert moved_q["id"] > 0 and moved_q["hit"]["origin"]["member"] == "hero", moved_q
        assert sh_ok["ok"] is True and sh_ok["name"] == "v2_fog", sh_ok
        assert env_ok["fogShader"] == "v2_fog" and env_ok["time"] == 1.5, env_ok
        assert sh_bad["ok"] is False and sh_bad["diagnostic"]["path"] == "shader.v2_fog", sh_bad
        assert re.search(r"line 2:\d+:", sh_bad["diagnostic"]["message"]), sh_bad
        assert fog_q2["colorHash"] == fog_q1["colorHash"], f"shader rollback changed output: {fog_q1} vs {fog_q2}"
        assert atm_on["ok"] is True and atm_on["enabled"] is True, atm_on
        assert atm_q1["iblRebuilds"] == 1, atm_q1
        assert atm_off["ok"] is True and atm_off["enabled"] is False, atm_off
        assert atm_q2["iblRebuilds"] == 0, atm_q2
        assert atm_q1["colorHash"] != fog_q2["colorHash"], f"atmosphere did not change the image: {atm_q1}"
        assert atm_q2["colorHash"] == fog_q2["colorHash"], f"atmosphere reset did not restore the image: {atm_q2}"
        assert inv_ok["ok"] is True, inv_ok
        assert pipe_on["ok"] is True and pipe_on["passes"] == 1, pipe_on
        assert pipe_q1["colorHash"] != atm_q2["colorHash"], f"pipeline did not change the image: {pipe_q1}"
        assert pipe_off["ok"] is True and pipe_off["passes"] == 0, pipe_off
        assert pipe_q2["colorHash"] == atm_q2["colorHash"], f"pipeline reset did not restore the image: {pipe_q2}"
        assert view_q1["colorHash"] not in (atm_q1["colorHash"], pipe_q1["colorHash"]), view_q1
        assert view_q2["colorHash"] == view_q1["colorHash"], f"viewport lost render state: {view_q1} vs {view_q2}"

        # Shader path traversal must fail fast.
        bad_req = d / "bad_shader_path.json"
        bad_req.write_text(json.dumps({"ops": [{"op": "shader", "name": "esc", "path": "../escape.slang"}]}), encoding="utf8")
        esc = subprocess.run([str(haniya), "v2", *val_flags, str(project), str(bad_req)], capture_output=True, text=True, timeout=60)
        assert esc.returncode != 0 and "escapes" in (esc.stdout + esc.stderr), f"path traversal should fail: {esc.stdout}\n{esc.stderr}"

        # A name that nobody reads is told, also one level further down.
        for request, name in (({"ops": [{"op": "step", "cuont": 3}]}, "cuont"), ({"ops": [], "viewprot": [64, 64]}, "viewprot"),
                              ({"ops": [{"op": "input", "keyDown": ["KeyD"]}]}, "keyDown"), ({"ops": [{"op": "atmosphere", "fog": {"densty": 1}}]}, "densty"),
                              ({"ops": [], "launch": {"sever": True}}, "sever")):
            wrong_req = d / "wrong_field.json"
            wrong_req.write_text(json.dumps(request), encoding="utf8")
            r = subprocess.run([str(haniya), "v2", *val_flags, str(project), str(wrong_req)], capture_output=True, text=True, timeout=60)
            assert r.returncode != 0 and f"there is no field {name}; fields are " in r.stdout, r.stdout

        # Malformed handle strings must not wrap around or parse as a prefix.
        for bad in ("-1", "4294967297abc", ""):
            handle_req = d / "bad_handle.json"
            handle_req.write_text(json.dumps({"ops": [{"op": "pipeline", "pipeline": {
                "passes": [{"name": "p", "outputTexture": bad}]}}]}), encoding="utf8")
            r = subprocess.run([str(haniya), "v2", *val_flags, str(project), str(handle_req)], capture_output=True, text=True, timeout=60)
            assert r.returncode != 0 and "uint64 decimal string" in (r.stdout + r.stderr), f"handle {bad!r} should fail: {r.stdout}\n{r.stderr}"

        if player and player.is_file():
            env = dict(os.environ, SDL_AUDIODRIVER="nonexistent")
            p1 = subprocess.run([str(player), "--smoke", str(project)], capture_output=True, text=True, env=env, timeout=60)
            assert p1.returncode == 0, f"player --smoke failed:\n{p1.stdout}\n{p1.stderr}"
            # Resize to a DIFFERENT size (960x540 != initial 640x360) and verify logical size updated.
            p2 = subprocess.run([str(player), "--hidden", "--ticks", "3", "--resize", "960x540", str(project)],
                                capture_output=True, text=True, env=env, timeout=60)
            assert p2.returncode == 0, f"player --resize failed:\n{p2.stdout}\n{p2.stderr}"
            size_info = json.loads(p2.stdout.strip().splitlines()[-1])
            assert size_info["logical"] == [960, 540], f"resize did not take effect: {size_info}"
            # Missing explicitly configured WAV must fail fast (not silently continue).
            bad_proj = d / "bad_wav"
            shutil.copytree(project.parent, bad_proj)
            (bad_proj / "Sounds" / "ping.wav").unlink()
            p3 = subprocess.run([str(player), "--smoke", str(bad_proj / "project.haniya")],
                                capture_output=True, text=True, env=env, timeout=60)
            assert p3.returncode != 0 and "ping" in (p3.stderr + p3.stdout), f"missing WAV should fail: {p3.stdout}\n{p3.stderr}"
            unsaved_controls(player, d / "controls", env)
    print("V2VulkanCommand: all passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
