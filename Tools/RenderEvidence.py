"""Replay measured slow phases on a 120-step timeline. Never use these runs for timings."""
import argparse
import csv
import hashlib
import json
from pathlib import Path
import subprocess


def capture(exe, scene, samples, output, kind, backend):
    name = f"S{kind}-{backend}"
    rows = []
    for path in sorted(samples.glob(f"{name}-*.csv")):
        with path.open(newline="") as stream:
            rows.extend(r for r in csv.DictReader(stream) if int(r["frame"]) >= 0 and not int(r.get("drain", 0)))
    if not rows:
        raise RuntimeError(f"no measured frames for {name}")
    slowest = max(rows, key=lambda row: float(row["total_ms"]))
    phase = min(119, round(120 * float(slowest["phase"])))
    trace = output / f"{name}.csv"
    subprocess.run([exe, backend, str(kind), scene, trace, "120", f"--evidence={phase}"], check=True)
    captures = {}
    for report in sorted(output.glob(f"{trace.name}.*.sources.json")):
        data = json.loads(report.read_bytes())
        prefix = report.name.removesuffix(".sources.json")
        number = int(prefix.split(".")[-1])
        if data["frame"] != number + 6:
            raise ValueError(f"wrong snapshot for {prefix}")
        images = {}
        for ext in ("rgba", "ids"):
            pixels = (output / f"{prefix}.{ext}").read_bytes()
            if len(pixels) != 960 * 540 * 4:
                raise ValueError(f"bad extent for {prefix}")
            images[ext] = hashlib.sha256(pixels).hexdigest()
        captures[number] = dict(**images, members=len(data["sources"]), published=data["published"])
    if not {0, 60, 119, phase}.issubset(captures):
        raise ValueError(f"missing phase for {name}")
    if kind == 4 and not {0, 1, 40}.issubset({r["published"] for r in captures.values()}):
        raise ValueError(f"incomplete S4 evidence for {name}")
    return dict(measured_phase=float(slowest["phase"]), replay_index=phase, frames=captures)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("exe", "scene", "samples", "output"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--backends", nargs="+", default=["0", "1"])
    parser.add_argument("--scenes", nargs="+", type=int, default=[1, 2, 3, 4])
    args = parser.parse_args()
    args.output.mkdir(parents=True)
    results = {}
    for kind in args.scenes:
        for backend in args.backends:
            results[f"S{kind}-{backend}"] = capture(args.exe.resolve(), args.scene, args.samples,
                                                     args.output, kind, backend)
            (args.output / "evidence.json").write_text(json.dumps(results, indent=2), encoding="utf-8")
