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
from RenderTrials import digest


def run(exe, scene, output, kind, adapter, variant, repeat):
    path = output / f"S{kind}-{variant}-{repeat}.csv"
    selector = "GL" if variant == "gl" else adapter
    flag = "--matched" if variant in ("incremental", "baseline") else "--matched-full"
    result = subprocess.run([exe, selector, str(kind), scene, path, "120", flag],
                            stdout=subprocess.PIPE, text=True, check=True)
    path.with_suffix(".log").write_text(result.stdout, encoding="utf8")
    device = result.stdout.splitlines()[1].strip()
    with path.open(newline="") as stream:
        rows = list(csv.DictReader(stream))
    if [int(r["frame"]) for r in rows] != list(range(-5, 120)):
        raise ValueError(f"incomplete sequence: {path}")
    sample = {key: distribution([float(r[key]) for r in rows[5:]]) for key in ("cpu_ms", "gpu_ms", "total_ms")}
    slowest = max(rows[5:], key=lambda r: float(r["total_ms"]))
    sample.update(device=device, driver=result.stdout.splitlines()[2],
                  slow_frame=int(slowest["frame"]), slow_ms=float(slowest["total_ms"]))
    return sample, pixels(Path(str(path) + ".rgba"))


def sources(path, frame, ids):
    data = json.loads(path.read_bytes())
    if data["frame"] != frame + 6 or data["published"] != 0:
        raise ValueError(f"wrong snapshot: {path}")
    records = {}
    for row in data["sources"]:
        if len(row) != 12 or row[0] in records or row[0] <= 0:
            raise ValueError(f"invalid source: {path}")
        records[row[0]] = row[1:]
    if records.keys() != set(np.unique(ids)) - {0}:
        raise ValueError(f"incomplete source map: {path}")
    return records


def capture(args, kind, slow_frame):
    # Keep readback outside every timed round.
    root = args.output / f"S{kind}-attachments"
    root.mkdir()
    captures = [("gl", "GL", args.exe), ("vk", args.adapter, args.exe)]
    if args.baseline:
        captures.append(("baseline", args.adapter, args.baseline))
    for name, device, exe in captures:
        subprocess.run([exe.resolve(), device, str(kind), args.scene, root / f"{name}.csv",
                        "120", f"--matched-evidence={slow_frame}"], check=True)
    return attachment_diff(root, slow_frame, bool(args.baseline))


def attachment_diff(root, slow_frame, baseline):
    result = {}
    for i in sorted({0, 60, 119, slow_frame}):
        def load(name, ext):
            return np.fromfile(root / f"{name}.csv.{i}.{ext}", dtype="<u4").reshape(540, 960)
        gl, vk = load("gl", "ids"), load("vk", "ids")
        left = sources(root / f"gl.csv.{i}.sources.json", i, gl)
        right = sources(root / f"vk.csv.{i}.sources.json", i, vk)
        if baseline:
            old = load("baseline", "ids")
            before = sources(root / f"baseline.csv.{i}.sources.json", i, old)
            if (before != right or not np.array_equal(old, vk)
                    or not np.array_equal(load("baseline", "rgba"), load("vk", "rgba"))):
                raise ValueError(f"{root} frame {i}: Vulkan attachments changed from baseline")
        ids = gl != vk
        changed = [key for key in left.keys() & right.keys() if left[key] != right[key]]
        source_errors = np.isin(gl, changed) & ~ids
        rgba = load("gl", "rgba") ^ load("vk", "rgba")
        rgb = (rgba & 0xffffff) != 0
        result[i] = dict(ids=int(ids.sum()), rgb=int(rgb.sum()), alpha=int((rgba >> 24 != 0).sum()),
                         rgb_same_id=int((rgb & ~ids).sum()),
                         source_pixels_same_id=int(source_errors.sum()), changed_sources=sorted(changed),
                         gl_only=sorted(left.keys() - right.keys()), vk_only=sorted(right.keys() - left.keys()))
        mismatch = ids | source_errors
        if mismatch.any():
            y, x = np.unravel_index(mismatch.argmax(), mismatch.shape)
            a, b = int(gl[y, x]), int(vk[y, x])
            result[i]["first_pick_mismatch"] = dict(x=int(x), y=int(y), gl=a, vk=b,
                                                     gl_source=left.get(a), vk_source=right.get(b))
    return result


def compare(args, kind):
    variants = ["gl", "baseline" if args.baseline else "full", "incremental"]
    runs = {name: [] for name in variants}
    for i in range(args.repeats):
        pictures = {}
        shift = i % len(variants)
        for name in variants[shift:] + variants[:shift]:
            exe = args.baseline if name == "baseline" else args.exe
            sample, pictures[name] = run(exe.resolve(), args.scene, args.output, kind, args.adapter, name, i+1)
            runs[name].append(sample)
        for name in variants:
            image = pictures[name]
            runs[name][-1].update(different_pixels=int(np.count_nonzero(np.any(image != pictures["gl"], axis=2))),
                                  flip=flip(pictures["gl"], image))
        if not np.array_equal(pictures[variants[1]], pictures["incremental"]):
            raise ValueError(f"S{kind}: Vulkan starting image differs from {variants[1]}")
    medians = {name: {key: statistics.median(s[key]["p50"] for s in samples) for key in ("cpu_ms", "gpu_ms")}
               for name, samples in runs.items()}
    # NVIDIA GL appends its bus and CPU path to the same Vulkan model name.
    same_device = len({s["device"].removesuffix("/PCIe/SSE2") for samples in runs.values() for s in samples}) == 1
    same_start = not any(s["different_pixels"] for samples in runs.values() for s in samples)
    print(f"S{kind}", medians, f"same device={same_device}, exact starting RGB={same_start}", flush=True)
    no_regression = {key: medians["incremental"][key] <= medians["gl"][key] for key in ("cpu_ms","gpu_ms")}
    slow_frame = max(runs["incremental"], key=lambda s: s["slow_ms"])["slow_frame"]
    attachments = capture(args, kind, slow_frame) if args.attachments else None
    return dict(runs=runs, median_p50=medians, same_device=same_device, exact_start=same_start,
                no_regression=no_regression, comparable_start=same_device and same_start,
                slow_frame=slow_frame, attachment_differences=attachments,
                exact_rgba=None if attachments is None else all(
                    not (d["rgb"] or d["alpha"]) for d in attachments.values()),
                exact_picking=None if attachments is None else all(
                    not (d["ids"] or d["source_pixels_same_id"]) for d in attachments.values()))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("exe", "scene", "output"):
        parser.add_argument(key, type=Path)
    parser.add_argument("--adapter", required=True, help="Vulkan adapter corresponding to the GL device")
    parser.add_argument("--baseline", type=Path, help="Rotate an older incremental Vulkan binary instead of full extraction")
    parser.add_argument("--scenes", nargs="+", choices=(1,2,3), type=int, default=[1,2,3])
    parser.add_argument("--repeats", type=int, default=3)
    parser.add_argument("--attachments", action="store_true", help="Capture separate cross-backend ID and colour diagnostics")
    parser.add_argument("--require-exact", action="store_true",
                        help="Capture attachments and fail after reporting any colour, pick or source difference")
    args = parser.parse_args()
    args.attachments |= args.require_exact
    if args.repeats < 3 or args.repeats % 3:
        parser.error("use complete sets of three rotated orders")
    args.output.mkdir(parents=True)
    binaries = {"candidate": digest(args.exe)}
    if args.baseline:
        binaries["baseline"] = digest(args.baseline)
    (args.output / "binaries.json").write_text(json.dumps(binaries, indent=2), encoding="utf8")
    report = {}
    for kind in args.scenes:
        report[f"S{kind}"] = compare(args, kind)
        (args.output/"pairs.json").write_text(json.dumps(report, indent=2, allow_nan=False), encoding="utf8")
    if args.require_exact and any(not (s["exact_start"] and s["exact_rgba"] and s["exact_picking"])
                                  for s in report.values()):
        raise SystemExit("cross-backend mismatch: see pairs.json")
