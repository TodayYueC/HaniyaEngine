"""Run the G04 resident-scene probe. Preserve every measured frame and each round's tails."""
import argparse
import csv
import json
import math
import platform
import statistics
import subprocess
from pathlib import Path


def distribution(values):
    ordered = sorted(values)
    median = statistics.median(ordered)
    return {
        "p50": median,
        "p95": ordered[math.ceil(.95 * len(ordered)) - 1],
        "p99": ordered[math.ceil(.99 * len(ordered)) - 1],
        "max": ordered[-1],
        "stutters": sum(x > 2 * median for x in ordered),
    }


def summarize(path):
    groups = {}
    with path.open(encoding="utf-8", newline="") as stream:
        for row in csv.DictReader(stream):
            key = row["adapter"], row["name"], row["variant"]
            groups.setdefault(key, []).append(row)
    if not groups:
        raise ValueError(f"{path}: no samples")
    results = []
    for (adapter, name, variant), rows in groups.items():
        if [int(r["frame"]) for r in rows] != list(range(200)):
            raise ValueError(f"{path}: missing or duplicate frames for {name} {variant}")
        if any(int(r["instances"]) != 10000 or int(r["draws"]) < 1 for r in rows):
            raise ValueError(f"{path}: incomplete workload")
        result = dict(adapter=adapter, name=name, variant=variant, frames=len(rows))
        for field in ("record_ms", "submit_ms", "wait_ms", "total_ms", "gpu_ms"):
            values = [float(r[field]) for r in rows]
            if not all(math.isfinite(v) and v >= 0 for v in values):
                raise ValueError(f"{path}: invalid {field}")
            result[field] = distribution(values)
        results.append(result)
    adapters = {(i, name) for i, name, _ in groups}
    if set(groups) != {(i, name, v) for i, name in adapters for v in ("shared", "distinct")}:
        raise ValueError(f"{path}: incomplete variant set")
    return results


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("renderer", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=False)
    rounds = []
    for i in range(1, 4):
        path = args.output / f"round-{i}.csv"
        subprocess.run([args.renderer.resolve(), "--benchmark", path], check=True)
        results = summarize(path)
        if rounds and [(r["adapter"], r["name"]) for r in results] != [
                (r["adapter"], r["name"]) for r in rounds[0]]:
            raise ValueError("adapter set changed between rounds")
        rounds.append(results)
    report = dict(platform=platform.platform(), workload="resident-10000", rounds=rounds)
    (args.output / "summary.json").write_text(json.dumps(report, indent=2), encoding="utf-8")


if __name__ == "__main__":
    main()
