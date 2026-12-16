"""Collect one physical GPU's G04 budget, extraction and same-device GL comparison in sequence."""
import argparse
import json
import math
from pathlib import Path
import subprocess
import sys

from RenderTrials import digest

TOOLS = Path(__file__).resolve().parent


def read(path):
    return json.loads(path.read_bytes())


def assess(samples, evidence, pairs, adapter):
    """Identify missing data as failures. This only qualifies the selected device."""
    meta = read(samples / "environment.json")
    runs = read(samples / "timings.json")
    frames = read(evidence / "evidence.json")
    compare = read(pairs / "pairs.json")
    issues = []
    if (adapter not in meta["backends"] or meta["repeats"] != 3 or meta["extraction"] != "incremental"
            or set(meta["scenes"]) != {1, 2, 3, 4}
            or meta["workload"] != "wall-clock S1; fixed S2-S4"):
        issues.append("unexpected sampling protocol")
    if read(pairs / "binaries.json")["candidate"] != meta["executable"]:
        issues.append("different candidate binaries")
    devices = set()
    for kind in range(1, 5):
        key = f"S{kind}-{adapter}"
        for repeat in (1, 2, 3):
            name = f"{key}-{repeat}"
            run = runs[name]
            device, driver = run["log"].splitlines()[:2]
            devices.add((device, driver))
            if kind == 1 and run["seconds"] < 60 or kind != 1 and run["frames"] != 120:
                issues.append(f"{name}: incomplete run")
            required = ["cpu", "gpu", "heap", "total"]
            if kind == 4:
                required.extend(["visible_by_end", "hitches"])
                stream = run["stream"]
                if stream["batches"] != 40 or stream["drain_frames"] or stream["last_visible"] >= 120:
                    issues.append(f"{name}: incomplete streaming")
            for check in required:
                if run["budget_checks"].get(check) is not True:
                    issues.append(f"{name}: {check}")
        group = frames[key]
        if not {"0", "60", "119", str(group["replay_index"])}.issubset(group["frames"]):
            issues.append(f"{key}: missing phase")
        for phase, capture in group["frames"].items():
            source = read(evidence / f"{key}.csv.{phase}.sources.json")
            if (source["frame"] != int(phase) + 6 or source["published"] != capture["published"]
                    or len(source["sources"]) != capture["members"]):
                issues.append(f"{key}: source snapshot mismatch at {phase}")
            for ext in ("ids", "rgba"):
                if capture[ext] != digest(evidence / f"{key}.csv.{phase}.{ext}"):
                    issues.append(f"{key}: invalid {ext} at {phase}")
        if kind == 4:
            if not {0, 1, 40}.issubset({x["published"] for x in group["frames"].values()}):
                issues.append(f"{key}: missing publication evidence")
            continue
        pair = compare[f"S{kind}"]
        for check in ("same_device", "exact_start", "exact_rgba", "exact_picking"):
            if pair.get(check) is not True:
                issues.append(f"{key}: {check}")
        for metric in ("cpu_ms", "gpu_ms"):
            old, new = (pair["median_p50"][name][metric] for name in ("gl", "incremental"))
            if not (math.isfinite(old) and 0 < new <= old and pair["no_regression"].get(metric) is True):
                issues.append(f"{key}: {metric} slower than GL")
        if any(len(pair["runs"][name]) != 3 for name in ("gl", "incremental")):
            issues.append(f"{key}: missing paired runs")
        phases = {"0", "60", "119", str(pair["slow_frame"])}
        if not phases.issubset(pair["attachment_differences"]):
            issues.append(f"{key}: missing paired captures")
        for sample in pair["runs"]["incremental"]:
            devices.add((sample["device"], sample["driver"]))
    if len(devices) != 1:
        issues.append("adapter or driver changed")
    for device, driver in devices:
        if any(word in (device + driver).lower() for word in ("llvmpipe", "lavapipe", "swiftshader", "software rasterizer")):
            issues.append("software device")
    if meta["platform"].startswith("Linux") and any(x in meta["platform"].lower() for x in ("microsoft", "wsl")):
        issues.append("WSL is not native Linux")
    return dict(platform=meta["platform"], devices=sorted(devices), commit=meta["commit"],
                executable=meta["executable"], status=meta["status"], inputs=meta["inputs"],
                adapter=adapter, issues=issues)


def collect(args):
    def run(tool, *argv):
        subprocess.run([sys.executable, TOOLS / tool, *argv], check=True)

    samples, evidence, pairs = (args.output / name for name in ("samples", "evidence", "pairs"))
    args.output.mkdir(parents=True)
    try:
        run("RenderTrials.py", args.exe, args.scene, samples, "--backends", args.adapter)
        run("RenderReport.py", samples, "--timings-only")
        run("RenderEvidence.py", args.exe, args.scene, samples, evidence, "--backends", args.adapter)
        run("RenderPairs.py", args.exe, args.scene, pairs, "--adapter", args.adapter, "--attachments")
        report = assess(samples, evidence, pairs, args.adapter)
    except (OSError, ValueError, KeyError, subprocess.CalledProcessError) as error:
        report = dict(adapter=args.adapter, issues=[str(error)])
    (args.output / "hardware.json").write_text(json.dumps(report, indent=2), encoding="utf8")
    if report["issues"]:
        raise SystemExit("\n".join(report["issues"]))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("exe", "scene", "output"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--adapter", required=True, help="Vulkan index for the active OpenGL GPU")
    collect(parser.parse_args())
