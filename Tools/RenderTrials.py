"""Collect G04 samples sequentially, measuring process memory externally (requires psutil)."""
import argparse
import csv
import json
from pathlib import Path
import subprocess
import time

import psutil


def collect(exe, scene, root, backend, kind, repeat):
    path = root / f"S{kind}-{backend}-{repeat}.csv"
    frames = 0 if kind == 1 else 120
    start = time.perf_counter()
    with path.with_suffix(".log").open("w", encoding="utf-8") as log:
        with psutil.Popen([str(exe.resolve()), backend, str(kind), str(scene), str(path), str(frames)],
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
    if frames and len(rows) != frames + 5:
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
    args = parser.parse_args()
    args.output.mkdir(parents=True)
    for kind in args.scenes:
        for backend in args.backends:
            for repeat in range(1, 4):
                collect(args.exe, args.scene, args.output, backend, kind, repeat)
