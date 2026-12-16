"""Collect G04 samples sequentially, measuring process memory externally (requires psutil)."""
import argparse
import csv
import hashlib
import json
from pathlib import Path
import platform
import subprocess
import time

import psutil


def digest(path):
    with path.open("rb") as f:
        sha = hashlib.sha256()
        for block in iter(lambda: f.read(1048576), b""):
            sha.update(block)
    return sha.hexdigest()


def provenance(args):
    repo = Path(__file__).resolve().parents[1]
    def git(*args):
        return subprocess.check_output(["git", *args], cwd=repo).decode("utf8").strip()
    inputs = [repo / "Samples/Models/spruce.glb"] if 1 in args.scenes else []
    if set(args.scenes) & {2, 4}:
        inputs.extend([args.scene / "scene.json", args.scene / "data.bin"])
    return dict(commit=git("rev-parse", "HEAD"), status=git("status", "--porcelain"),
                platform=platform.platform(), machine=platform.node(), config=args.exe.parent.name,
                executable=digest(args.exe), inputs={p.name: digest(p) for p in inputs},
                workload="fixed" if args.fixed else "wall-clock S1; fixed S2-S4",
                seed="deterministic", backends=args.backends, scenes=args.scenes, repeats=args.repeats,
                extraction="full" if args.full_extraction else "incremental")


def collect(exe, scene, root, backend, kind, repeat, fixed=False, full_extraction=False):
    path = root / f"S{kind}-{backend}-{repeat}.csv"
    frames = 0 if kind == 1 and not fixed else 120
    start = time.perf_counter()
    with path.with_suffix(".log").open("w", encoding="utf-8") as log:
        options = ["--full-extraction"] if full_extraction else []
        with psutil.Popen([str(exe.resolve()), backend, str(kind), str(scene), str(path), str(frames), *options],
                          stdout=log, stderr=subprocess.STDOUT) as child:
            peak = 0
            while child.poll() is None:
                try:
                    info = child.memory_info()
                    peak = max(peak, getattr(info, "peak_wset", info.rss))
                except psutil.NoSuchProcess:
                    break
                time.sleep(.025)
            if child.wait():
                raise RuntimeError(path.with_suffix(".log").read_text(errors="replace"))
    seconds = time.perf_counter() - start
    with path.open(newline="") as f:
        rows = list(csv.DictReader(f))
    if not rows or [int(r["frame"]) for r in rows] != list(range(-5, len(rows)-5)):
        raise ValueError(f"{path}: broken sequence")
    if kind == 4 and "drain" in rows[0]:
        if len(rows) < frames + 5 or any(int(r["drain"]) != (int(r["frame"]) >= frames) for r in rows):
            raise ValueError(f"{path}: invalid drain boundary")
        if any(int(r["requested"]) != min(40, int(r["frame"]) // 3 + 1) for r in rows[5:]):
            raise ValueError(f"{path}: request cadence changed")
        if int(rows[-1]["visible"]) != 40 or int(rows[-1]["backlog"]):
            raise ValueError(f"{path}: missing final texture batch")
    elif frames and len(rows) != frames + 5:
        raise ValueError(f"{path}: incomplete run")
    if not frames and (seconds < 60 or float(rows[-1]["phase"]) < .95):
        raise ValueError(f"{path}: incomplete tour")
    info = dict(peak_rss=peak, seconds=seconds, log=path.with_suffix(".log").read_text(errors="replace"))
    path.with_suffix(".json").write_text(json.dumps(info, indent=2), encoding="utf-8")
    print(path, len(rows)-5, round(seconds, 2), flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("exe", "scene", "output"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--backends", nargs="+", default=["GL", "0", "1"])
    parser.add_argument("--scenes", nargs="+", type=int, default=[1, 2, 3, 4])
    parser.add_argument("--fixed", action="store_true", help="120 fixed phases including S1; not a wall-clock run")
    parser.add_argument("--repeats", type=int, default=3)
    parser.add_argument("--full-extraction", action="store_true", help="Run the original snapshot extraction path")
    args = parser.parse_args()
    if args.repeats < 1:
        parser.error("repeats must be positive")
    metadata = provenance(args)
    args.output.mkdir(parents=True)
    (args.output / "environment.json").write_text(json.dumps(metadata, indent=2), encoding="utf8")
    for kind in args.scenes:
        for backend in args.backends:
            for repeat in range(1, args.repeats + 1):
                collect(args.exe, args.scene, args.output, backend, kind, repeat, args.fixed, args.full_extraction)
