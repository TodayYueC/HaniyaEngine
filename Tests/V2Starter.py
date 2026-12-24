"""M1-E: End-to-end verification of Samples/Games/Starter (BuildTs, PackV2, gameplay, replay, pick, hot-reload)."""
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import zipfile


def main() -> int:
    val_flags = [a for a in sys.argv[1:] if a in ("--validation", "--require-validation")]
    pos_args = [a for a in sys.argv[1:] if a not in ("--validation", "--require-validation")]
    haniya = Path(pos_args[0]).resolve()
    _player = Path(pos_args[1]).resolve()
    starter_ext = Path(pos_args[2]).resolve()
    build_dir = Path(pos_args[3]).resolve()
    config = pos_args[4] if len(pos_args) > 4 else "Release"
    repo = Path(__file__).resolve().parents[1]
    starter = repo / "Samples" / "Games" / "Starter"
    v2smoke = repo / "Tests" / "Fixtures" / "V2Smoke"

    # 1. Verify TypeScript --check when BOTH tsc and esbuild are available.
    sys.path.insert(0, str(repo / "Tools"))
    from V2Common import find_ts_tool
    if find_ts_tool(repo, "tsc", "HANIYA_TSC", required=False) and find_ts_tool(repo, "esbuild", "HANIYA_ESBUILD", required=False):
        for proj in (v2smoke, starter):
            cmd = [
                sys.executable, str(repo / "Tools" / "BuildTs.py"), str(proj),
                "--build-dir", str(build_dir), "--config", config,
                "--ext-dir", str(starter_ext.parent), "--check",
            ]
            r = subprocess.run(cmd, capture_output=True, text=True, timeout=120)
            assert r.returncode == 0, f"BuildTs --check failed for {proj.name}:\n{r.stdout}{r.stderr}"
    else:
        print("SKIP: BuildTs --check skipped (requires both tsc and esbuild)")

    with tempfile.TemporaryDirectory(prefix="haniya-v2-starter-") as td:
        d = Path(td)
        pkg_dir = d / "StarterPkg"
        zip_path = d / "Starter.zip"

        # 2. Pack standalone Starter and verify in clean extracted dir (NoOpenGL + --smoke + --hidden + --startup).
        pack_cmd = [
            sys.executable, str(repo / "Tools" / "PackV2.py"), str(starter),
            "--build-dir", str(build_dir), "--config", config,
            "--ext-dir", str(starter_ext.parent),
            "--out", str(pkg_dir), "--zip", str(zip_path), "--verify",
        ]
        pr = subprocess.run(pack_cmd, capture_output=True, text=True, timeout=180)
        assert pr.returncode == 0, f"PackV2.py failed:\n{pr.stdout}{pr.stderr}"
        pack_info = json.loads(pr.stdout.strip().splitlines()[-1])
        assert pack_info["playerBytes"] > 0 and pack_info["zipBytes"] > 0, pack_info
        assert pack_info["startup"]["firstPresentMs"] >= 0, pack_info

        with zipfile.ZipFile(zip_path, "r") as zf:
            names = set(zf.namelist())
        ext_entry = f"Extensions/{starter_ext.name}"
        for req in ("project.haniya", "dist/main.js", "dist/rules.js", ext_entry,
                    "Sounds/start.wav", "Sounds/pickup.wav", "Sounds/hit.wav",
                    "licenses/quickjs-ng.txt", "licenses/earcut.txt", "licenses/meshoptimizer.txt", "manifest.json"):
            assert req in names, f"missing {req} in Starter.zip"
        for name in names:
            low = name.lower()
            assert not low.endswith(".ts") and "node_modules" not in low, f"forbidden entry {name}"
            assert not Path(name).name.lower().startswith(("tsc", "esbuild", "slang", "libslang")), f"forbidden tool {name}"

        # 3. Headless AI observation on the packed standalone Starter: gameplay, cues, replay, PNGs, GPU pick, hot-reload.
        title_png = d / "title.png"
        play_png = d / "play.png"
        replay_path = d / "starter.replay"
        req_path = d / "request.json"
        main_code = (pkg_dir / "dist" / "main.js").read_text(encoding="utf8")
        rules_code = (pkg_dir / "dist" / "rules.js").read_text(encoding="utf8")
        patched_rules = rules_code.replace("WIN_SCORE = 5", "WIN_SCORE = 1")
        assert patched_rules != rules_code, "expected WIN_SCORE = 5 in dist/rules.js"
        defeat_rules = rules_code.replace("MAX_HP = 3", "MAX_HP = 1").replace("HIT_RADIUS = 22", "HIT_RADIUS = 400")
        assert defeat_rules != rules_code and "MAX_HP = 1" in defeat_rules and "HIT_RADIUS = 400" in defeat_rules

        ops = [
            {"op": "describe"},
            {"op": "recordStart"},
            {"op": "step", "count": 2},
            {"op": "capture", "path": str(title_png)},
            {"op": "input", "keysDown": [44]},
            {"op": "step", "count": 1},
            {"op": "input", "keysDown": []},
            {"op": "audio"},
            {"op": "input", "mouse": [260, 90], "mouseDown": [1]},
            {"op": "step", "count": 3},
            {"op": "input", "mouseDown": [], "keysDown": [7]},
            {"op": "step", "count": 15},
            {"op": "audio"},
            {"op": "capture", "path": str(play_png)},
            {"op": "query", "mesh": "player_body"},
            {"op": "recordFinish", "path": str(replay_path)},
            {"op": "replay", "path": str(replay_path)},
            {"op": "reload", "modules": [
                {"path": "dist/main.js", "code": main_code},
                {"path": "dist/rules.js", "code": patched_rules},
            ]},
            {"op": "step", "count": 1},
            {"op": "input", "keysDown": [21]},
            {"op": "step", "count": 1},
            {"op": "input", "keysDown": []},
            {"op": "step", "count": 1},
            {"op": "reload", "modules": [
                {"path": "dist/main.js", "code": main_code},
                {"path": "dist/rules.js", "code": defeat_rules},
            ]},
            {"op": "input", "keysDown": [21]},
            {"op": "step", "count": 1},
            {"op": "input", "keysDown": []},
            {"op": "audio"},
            {"op": "reload", "modules": [
                {"path": "dist/main.js", "code": main_code},
                {"path": "dist/rules.js", "code": "export const WIN_SCORE = (\n"},
            ]},
            {"op": "step", "count": 1},
        ]
        req_path.write_text(json.dumps({"seed": 42, "viewport": [320, 180], "ops": ops}), encoding="utf8")
        vr = subprocess.run([str(haniya), "v2", *val_flags, str(pkg_dir / "project.haniya"), str(req_path)],
                            capture_output=True, text=True, timeout=120)
        assert vr.returncode == 0, f"haniya v2 failed:\n{vr.stdout}{vr.stderr}"
        resp = json.loads(vr.stdout)
        assert resp["ok"], resp
        res = resp["result"]["results"]
        (desc, _, title_step, title_cap, _, start_step, _, start_audio,
         _, mouse_step, _, move_step, pickup_audio, play_cap, pick_q,
         rec_fin, rep_r, good_reload, won_step,
         _, _, _, restart_step, defeat_reload, _, defeat_step, _, hit_audio,
         bad_reload, after_bad) = res

        assert any(f["name"] == "starter_step_hazards" for f in desc.get("nativeFunctions", [])), desc
        assert title_step["metrics"]["mode"] == 0 and title_step["metrics"]["titleW"] > 0, title_step
        assert "ext.pulse" in title_step["metrics"], title_step
        assert start_step["metrics"]["mode"] == 1, start_step
        assert any(c["cue"] == "start" for c in start_audio["cues"]), start_audio
        assert mouse_step["metrics"]["px"] > 0, f"mouse steer did not move player: {mouse_step}"
        assert move_step["metrics"]["score"] >= 1, f"expected shard pickup: {move_step}"
        assert any(c["cue"] == "pickup" for c in pickup_audio["cues"]), pickup_audio
        assert title_png.is_file() and play_png.is_file()
        assert title_cap["colorHash"] != play_cap["colorHash"], "title and gameplay frames must differ"
        assert pick_q["id"] > 0 and pick_q["hit"]["origin"]["member"] == "player", pick_q
        assert "dist/main.js:" in pick_q["hit"]["origin"]["location"], pick_q
        assert rec_fin["ticks"] == 21, rec_fin
        assert rep_r["matches"] is True and rep_r["rebound"] is False and rep_r["compared"] == 21, rep_r
        assert good_reload["ok"] is True, good_reload
        assert won_step["metrics"]["winScore"] == 1 and won_step["metrics"]["mode"] == 2, won_step
        assert restart_step["metrics"]["mode"] == 1 and restart_step["metrics"]["score"] == 0 and restart_step["metrics"]["hp"] == 3, restart_step
        assert defeat_reload["ok"] is True, defeat_reload
        assert defeat_step["metrics"]["mode"] == 3 and defeat_step["metrics"]["hp"] == 0, defeat_step
        assert any(c["cue"] == "hit" for c in hit_audio["cues"]), hit_audio
        assert bad_reload["ok"] is False and "dist/rules.js:" in bad_reload["diagnostic"]["path"], bad_reload
        assert after_bad["metrics"]["mode"] == 3 and after_bad["metrics"]["hp"] == 0, after_bad

    print("V2Starter: all passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
