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
    if not grouped or any(len(v) != 24 for v in grouped.values()):
        raise ValueError(f"incomplete profile {path}")
    return {key: distribution(v) for key, v in grouped.items()}


def summarize(path, kind):
    rows = read_csv(path)
    if [int(row["frame"]) for row in rows] != list(range(-5, len(rows)-5)) or len(rows) <= 5:
        raise ValueError(f"{path}: incomplete samples")
    run = json.loads(path.with_suffix(".json").read_text(encoding="utf-8"))
    run["first_frame_ms"] = float(rows[0]["total_ms"])
    rows = rows[5:]
    if (kind == 1 and float(rows[-1]["phase"]) < .95) or (kind != 1 and len(rows) != 120):
        raise ValueError(f"{path}: incomplete workload")
    run["frames"] = len(rows)
    for field in rows[0]:
        if field in ("frame", "phase"):
            continue
        values = [float(r[field]) for r in rows]
        if not all(math.isfinite(x) and x >= 0 for x in values):
            raise ValueError(f"{path}: invalid {field}")
        run[field] = distribution(values) if field.endswith("_ms") else max(values)
    run["within_budget"] = run["total_ms"]["p99"] <= (66.67 if kind == 4 else 33.33)
    if kind == 4:
        run["reload_ms"] = distribution([float(r["total_ms"]) for r in rows if int(r["frame"]) % 3 == 0])
        run["steady_ms"] = distribution([float(r["total_ms"]) for r in rows if int(r["frame"]) % 3])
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
    args = parser.parse_args()
    if args.probe:
        probe(args.root, *args.probe, args.adapters)
    report(args.root, args.adapters)
