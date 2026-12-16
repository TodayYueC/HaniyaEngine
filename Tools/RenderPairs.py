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


def attachment_diff(args, kind):
    # Keep readback outside every timed round. Compare source identity even
    # when two overlapping objects have exactly the same displayed colour.
    root = args.output / f"S{kind}-attachments"
    root.mkdir()
    for name, device in (("gl", "GL"), ("vk", args.adapter)):
        subprocess.run([args.exe.resolve(), device, str(kind), args.scene, root / f"{name}.csv",
                        "120", "--matched-evidence=0"], check=True)
    result = {}
    for i in (0, 60, 119):
        def load(name, ext):
            return np.fromfile(root / f"{name}.csv.{i}.{ext}", dtype="<u4").reshape(540, 960)
        ids = load("gl", "ids") != load("vk", "ids")
        rgba = load("gl", "rgba") ^ load("vk", "rgba")
        rgb = (rgba & 0xffffff) != 0
        result[i] = dict(ids=int(ids.sum()), rgb=int(rgb.sum()), alpha=int((rgba >> 24 != 0).sum()),
                         rgb_same_id=int((rgb & ~ids).sum()))
    return result


def compare(args, kind):
    variants = ["gl", "full", "incremental"]
    runs = {name: [] for name in variants}
    for i in range(args.repeats):
        pictures = {}
        shift = i % len(variants)
        for name in variants[shift:] + variants[:shift]:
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
    no_regression = {key: medians["incremental"][key] <= medians["gl"][key] for key in ("cpu_ms","gpu_ms")}
    attachments = attachment_diff(args, kind) if args.attachments else None
    return dict(runs=runs, median_p50=medians, same_device=same_device, exact_start=same_start,
                no_regression=no_regression, comparable_start=same_device and same_start,
                attachment_differences=attachments)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("exe", "scene", "output"):
        parser.add_argument(key, type=Path)
    parser.add_argument("--adapter", required=True, help="Vulkan adapter corresponding to the GL device")
    parser.add_argument("--scenes", nargs="+", choices=(1,2,3), type=int, default=[1,2,3])
    parser.add_argument("--repeats", type=int, default=3)
    parser.add_argument("--attachments", action="store_true", help="Capture separate cross-backend ID and colour diagnostics")
    args = parser.parse_args()
    if args.repeats < 3 or args.repeats % 3:
        parser.error("use complete sets of three rotated orders")
    args.output.mkdir(parents=True)
    report = {}
    for kind in args.scenes:
        report[f"S{kind}"] = compare(args, kind)
        (args.output/"pairs.json").write_text(json.dumps(report, indent=2, allow_nan=False), encoding="utf8")
