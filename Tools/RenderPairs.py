"""Alternate GL and Vulkan at shared settings. Diagnostic only, never replaces full-budget runs."""
import argparse
import csv
import json
from pathlib import Path
import statistics
import subprocess

import numpy as np
from RenderReport import pixels, flip
from RendererSamples import distribution


def run(exe, scene, output, kind, adapter, variant, repeat):
    path = output / f"S{kind}-{variant}-{repeat}.csv"
    selector = "GL" if variant == "gl" else adapter
    flag = "--matched" if variant == "incremental" else "--matched-full"
    result = subprocess.run([exe, selector, str(kind), scene, path, "120", flag],
                            stdout=subprocess.PIPE, text=True, check=True)
    path.with_suffix(".log").write_text(result.stdout, encoding="utf8")
    device = result.stdout.splitlines()[1].strip()
    with path.open(newline="") as stream:
        rows = list(csv.DictReader(stream))
    if [int(r["frame"]) for r in rows] != list(range(-5, 120)):
        raise ValueError(f"incomplete sequence: {path}")
    sample = {key: distribution([float(r[key]) for r in rows[5:]]) for key in ("cpu_ms", "gpu_ms", "total_ms")}
    sample.update(device=device, driver=result.stdout.splitlines()[2])
    return sample, pixels(Path(str(path) + ".rgba"))


def compare(args, kind):
    variants = ["gl", "full", "incremental"]
    runs = {name: [] for name in variants}
    for i in range(3):
        pictures = {}
        for name in variants[i:] + variants[:i]:
            sample, pictures[name] = run(args.exe.resolve(), args.scene, args.output, kind, args.adapter, name, i+1)
            runs[name].append(sample)
        for name in variants:
            image = pictures[name]
            runs[name][-1].update(different_pixels=int(np.count_nonzero(np.any(image != pictures["gl"], axis=2))),
                                  flip=flip(pictures["gl"], image))
        if not np.array_equal(pictures["full"], pictures["incremental"]):
            raise ValueError(f"S{kind}: changing extraction changed the image")
    medians = {name: {key: statistics.median(s[key]["p50"] for s in samples) for key in ("cpu_ms", "gpu_ms")}
               for name, samples in runs.items()}
    same_device = len({s["device"] for samples in runs.values() for s in samples}) == 1
    same_start = not any(s["different_pixels"] for samples in runs.values() for s in samples)
    print(f"S{kind}", medians, f"same device={same_device}, exact starting RGB={same_start}", flush=True)
    return dict(runs=runs, median_p50=medians, same_device=same_device, exact_start=same_start)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("exe", "scene", "output"):
        parser.add_argument(key, type=Path)
    parser.add_argument("--adapter", required=True, help="Vulkan adapter corresponding to the GL device")
    args = parser.parse_args()
    args.output.mkdir(parents=True)
    report = {}
    for kind in (1, 2, 3):
        report[f"S{kind}"] = compare(args, kind)
        (args.output/"pairs.json").write_text(json.dumps(report, indent=2, allow_nan=False), encoding="utf8")
