"""M1-C: End-to-end Vulkan v2 observation + Vulkan player smoke/resize/no-audio verification."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile


def main():
    haniya = Path(sys.argv[1]).resolve()
    player = Path(sys.argv[2]).resolve() if len(sys.argv) > 2 else None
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
            {"op": "recordFinish", "path": str(replay)},
            {"op": "replay", "path": str(replay)},
            {"op": "input", "keysDown": [7]},       # hold 'D'
            {"op": "step", "count": 2},             # hero moves +20 in X
            {"op": "input", "focus": False},        # focus lost clears held 'D' (no sticky input)
            {"op": "step", "count": 2},             # hero must NOT move further
            {"op": "reload", "modules": [{"path": "dist/main.js", "code": "const x = (\n"}]},
            {"op": "query", "x": 100, "y": 90},     # hero at moved X (-80 + 20 = -60 -> pixel 100, 90)
        ]
        req.write_text(json.dumps({"seed": 7, "viewport": [320, 180], "ops": ops}), encoding="utf8")

        proc = subprocess.run([str(haniya), "v2", str(project), str(req)], capture_output=True, text=True, timeout=120)
        assert proc.returncode == 0, f"haniya v2 failed (rc={proc.returncode:#x}):\n{proc.stdout}\n{proc.stderr}"
        resp = json.loads(proc.stdout)
        assert resp["ok"], resp
        res = resp["result"]["results"]
        assert len(res) == len(ops)

        desc, dts_r, _, step0, cap, hero_q, clip_in, clip_out, _, _, audio_r, _, rep_r, _, step_move, _, step_blur, bad_reload, moved_q = res
        assert "declare module \"@haniya/engine\"" in dts_r["dts"]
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
        assert rep_r["matches"] is True and rep_r["rebound"] is False and rep_r["compared"] == 3, rep_r
        assert bad_reload["ok"] is False and "dist/main.js:" in bad_reload["diagnostic"]["path"], bad_reload
        assert moved_q["id"] > 0 and moved_q["hit"]["origin"]["member"] == "hero", moved_q

        if player and player.is_file():
            env = dict(os.environ, SDL_AUDIODRIVER="nonexistent")
            p1 = subprocess.run([str(player), "--smoke", str(project)], capture_output=True, text=True, env=env, timeout=60)
            assert p1.returncode == 0, f"player --smoke failed:\n{p1.stdout}\n{p1.stderr}"
            p2 = subprocess.run([str(player), "--hidden", "--ticks", "3", "--resize", "640x360", str(project)],
                                capture_output=True, text=True, env=env, timeout=60)
            assert p2.returncode == 0, f"player --resize failed:\n{p2.stdout}\n{p2.stderr}"
    print("V2VulkanCommand: all passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
