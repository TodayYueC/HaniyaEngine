"""G04 report. Use RenderTrials.py first; --probe adds GPU stages and 2x reference renders."""
import argparse
import csv
import json
import math
import statistics
import subprocess
from pathlib import Path

import flip_evaluator
import numpy as np

from RendererSamples import distribution


def pixels(path, scale=1):
    rgba = np.fromfile(path, dtype=np.uint8).reshape(540 * scale, 960 * scale, 4)
    rgb = np.ascontiguousarray(rgba[:, :, :3], dtype=np.float32) / 255
    if scale > 1:
        # Renderers gamma-encode UNORM with 1/2.2. Resolve subpixels in linear space.
        rgb = (rgb ** 2.2).reshape(540, scale, 960, scale, 3).mean(axis=(1, 3)) ** (1 / 2.2)
    if not np.isfinite(rgb).all() or rgb.std() < .01:
        raise ValueError(f"{path}: empty or corrupt frame")
    return rgb


def flip(reference, image):
    _, mean, _ = flip_evaluator.evaluate(reference, image, "LDR", applyMagma=False, parameters={"ppd": 67})
    if not 0 <= mean <= 1:
        raise ValueError("invalid FLIP score")
    return mean


def probe(root, exe, scene, adapters):
    dest = root / "profiles"
    dest.mkdir()
    for kind in range(1, 5):
        subprocess.run([exe, adapters[0], str(kind), scene, dest / f"S{kind}-ref.csv", "1", "--reference"], check=True)
        for adapter in adapters:
            for repeat in range(1, 4):
                target = dest / f"S{kind}-{adapter}-{repeat}.csv"
                subprocess.run([exe, adapter, str(kind), scene, target, "24", "--stages"], check=True)


def read_csv(path):
    with path.open(newline="") as f:
        return list(csv.DictReader(f))


def profile(path):
    grouped = {}
    for row in read_csv(path):
        if int(row["frame"]) >= 0:
            grouped.setdefault(row["stage"], []).append(float(row["gpu_ms"]))
    frames = [r for r in read_csv(path.with_suffix("")) if int(r["frame"]) >= 0]
    if (sum(r.get("drain", "0") == "0" for r in frames) != 24 or not grouped
            or any(len(v) != len(frames) for v in grouped.values())):
        raise ValueError(f"incomplete profile {path}")
    return {key: distribution(v) for key, v in grouped.items()}


def summarize(path, kind):
    rows = read_csv(path)
    if [int(row["frame"]) for row in rows] != list(range(-5, len(rows)-5)) or len(rows) <= 5:
        raise ValueError(f"{path}: incomplete samples")
    run = json.loads(path.with_suffix(".json").read_text(encoding="utf-8"))
    run["first_frame_ms"] = float(rows[0]["total_ms"])
    rows = rows[5:]
    streamed = kind == 4 and "drain" in rows[0]
    if (kind == 1 and float(rows[-1]["phase"]) < .95) or (kind != 1 and not streamed and len(rows) != 120):
        raise ValueError(f"{path}: incomplete workload")
    if streamed:
        if len(rows) < 120 or any(int(r["drain"]) != (i >= 120) or int(r["requested"]) != min(i // 3 + 1, 40)
                                  for i, r in enumerate(rows)):
            raise ValueError(f"{path}: invalid request sequence")
        events = read_csv(Path(str(path) + ".stream"))
        visible = [i for i, row in enumerate(rows) if int(row["visible"]) != (int(rows[i-1]["visible"]) if i else 0)]
        if len(events) != 40 or len(visible) != 40:
            raise ValueError(f"{path}: expected 40 visible batches")
        for i, event in enumerate(events):
            if (int(event["version"]) != i+1 or int(event["request_frame"]) != 3*i
                    or int(event["visible_frame"]) != visible[i] or int(rows[visible[i]]["visible"]) != i+1
                    or visible[i] < 3*i or not event["digest"]):
                raise ValueError(f"{path}: inconsistent batch {i+1}")
        run["stream"] = dict(batches=len(events), last_visible=visible[-1], drain_frames=len(rows)-120,
                             drain_ms=sum(float(r["total_ms"]) for r in rows[120:]),
                             latency_ms=distribution([float(e["latency_ms"]) for e in events]),
                             worker_ms=distribution([float(e["worker_ms"]) for e in events]),
                             slowest=max(events, key=lambda e: float(e["latency_ms"])))
    run["frames"] = len(rows)
    for field in rows[0]:
        if field in ("frame", "phase"):
            continue
        if all(r[field] == "" for r in rows):
            run[field] = None
            continue
        values = [float(r[field]) for r in rows]
        if not all(math.isfinite(x) and x >= 0 for x in values):
            raise ValueError(f"{path}: invalid {field}")
        run[field] = distribution(values) if field.endswith("_ms") else max(values)
    run["within_budget"] = run["total_ms"]["p99"] <= (66.67 if kind == 4 else 33.33)
    if "cpu_ms" in run:
        cpu, gpu, heap = [(14, 17, 96), (5, 28, 448), (17, 13, 96), (14, 33, 512)][kind-1]
        run["budget_checks"] = {
            "total": run["within_budget"], "cpu": run["cpu_ms"]["p99"] <= cpu,
            "gpu": run["gpu_ms"]["p99"] <= gpu,
            "heap": None if run["device_bytes"] is None else run["device_bytes"] <= heap * 1048576,
        }
    if kind == 4:
        totals = [float(r["total_ms"]) for r in rows]
        median = statistics.median(totals)
        run["hitches"] = sum(t > 2 * median for t in totals)
        if "budget_checks" in run:
            run["budget_checks"]["hitches"] = run["hitches"] <= 1
        if streamed:
            run["budget_checks"]["visible_by_end"] = visible[-1] < 120
        run["reload_ms"] = distribution([float(r["total_ms"]) for r in rows[:120] if int(r["frame"]) % 3 == 0])
        run["steady_ms"] = distribution([float(r["total_ms"]) for r in rows[:120] if int(r["frame"]) % 3])
    return run


def report(root, adapters):
    results = {}
    for kind in range(1, 5):
        prefix = f"S{kind}"
        ref = pixels(root / "profiles" / f"{prefix}-ref.csv.rgba", 2)
        gl = pixels(root / f"{prefix}-GL-1.csv.rgba")
        for backend in ["GL", *adapters]:
            key = f"{prefix}-{backend}"
            runs = []
            for i in range(1, 4):
                path = root / f"{key}-{i}.csv"
                sample = summarize(path, kind)
                if backend != "GL":
                    sample["stages"] = profile(root / "profiles" / (path.name + ".stages"))
                image = pixels(root / (path.name + ".rgba"))
                sample["flip_ref"] = flip(ref, image)
                sample["flip_gl"] = flip(gl, image)
                runs.append(sample)
            results[key] = runs
            print(key, "P99", [round(x["total_ms"]["p99"], 2) for x in runs],
                  "FLIP", round(runs[0]["flip_ref"], 4), round(runs[0]["flip_gl"], 4))
    (root / "summary.json").write_text(json.dumps(results, indent=2, allow_nan=False), encoding="utf-8")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    parser.add_argument("--probe", nargs=2, type=Path, metavar=("EXE", "SCENE"))
    parser.add_argument("--adapters", nargs="+", default=["0", "1"])
    parser.add_argument("--timings-only", action="store_true", help="Summarize available CSV runs without claiming image parity")
    args = parser.parse_args()
    if args.probe:
        probe(args.root, *args.probe, args.adapters)
    if args.timings_only:
        samples = sorted(args.root.glob("S[1-4]-*-*.csv"))
        if not samples:
            parser.error("no frame CSVs found")
        runs = {path.stem: summarize(path, int(path.name[1])) for path in samples}
        (args.root / "timings.json").write_text(json.dumps(runs, indent=2, allow_nan=False), encoding="utf-8")
        for name, run in runs.items():
            print(name, round(run["total_ms"]["p99"], 3), run.get("budget_checks"))
    else:
        report(args.root, args.adapters)
