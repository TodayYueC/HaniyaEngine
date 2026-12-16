"""Offline negative tests for the single-device qualification report."""
import json
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "Tools"))
from StageGHardware import assess, digest


class Qualification(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)
        self.meta = dict(backends=["0"], repeats=3, extraction="incremental", scenes=[1, 2, 3, 4],
                         workload="wall-clock S1; fixed S2-S4", platform="Linux", executable="release",
                         commit="revision", inputs={}, status="")
        self.samples, self.evidence, self.pairs = {}, {}, {}
        for kind in range(1, 5):
            scene = f"S{kind}"
            for i in range(1, 4):
                self.samples[f"{scene}-0-{i}"] = dict(
                    log="GPU\ndriver=1", seconds=61, frames=120,
                    budget_checks=dict(cpu=True, gpu=True, heap=True, total=True, visible_by_end=True, hitches=True),
                    stream=dict(batches=40, drain_frames=0, last_visible=119))
            captures = {}
            for phase, batch in ((0, 0), (1, 1), (60, 20), (119, 40)):
                prefix = f"{scene}-0.csv.{phase}"
                capture = dict(members=1, published=batch if kind == 4 else 0)
                self.write(prefix + ".sources.json", dict(frame=phase + 6, published=capture["published"], sources=[[1]]))
                for ext in ("ids", "rgba"):
                    path = self.root / (prefix + "." + ext)
                    path.write_bytes(b"sample")
                    capture[ext] = digest(path)
                captures[str(phase)] = capture
            self.evidence[scene + "-0"] = dict(replay_index=1, frames=captures)
            self.pairs[scene] = dict(same_device=True, exact_start=True, exact_rgba=True, exact_picking=True,
                                     slow_frame=1, attachment_differences=dict.fromkeys(captures, {}),
                                     median_p50=dict(gl=dict(cpu_ms=2, gpu_ms=2), incremental=dict(cpu_ms=1, gpu_ms=1)),
                                     no_regression=dict(cpu_ms=True, gpu_ms=True),
                                     runs=dict(gl=[{}] * 3, incremental=[dict(device="GPU", driver="driver=1")] * 3))

    def write(self, name, data):
        (self.root / name).write_text(json.dumps(data), encoding="utf8")

    def issues(self):
        self.write("environment.json", self.meta)
        self.write("binaries.json", dict(candidate="release"))
        self.write("timings.json", self.samples)
        self.write("evidence.json", self.evidence)
        self.write("pairs.json", self.pairs)
        return assess(self.root, self.root, self.root, "0")["issues"]

    def test_physical_device(self):
        self.assertEqual(self.issues(), [])
        self.meta["platform"] = "Linux-microsoft-standard-WSL2"
        self.samples["S1-0-1"]["log"] = "llvmpipe\ndriver=Mesa"
        self.assertCountEqual(self.issues(), ["WSL is not native Linux", "software device", "adapter or driver changed"])

    def test_budget_and_comparison(self):
        self.samples["S1-0-2"]["budget_checks"]["heap"] = None
        self.samples["S4-0-3"]["stream"]["last_visible"] = 120
        self.pairs["S2"]["median_p50"]["incremental"]["gpu_ms"] = 3
        self.pairs["S3"]["exact_picking"] = False
        self.assertCountEqual(self.issues(), ["S1-0-2: heap", "S4-0-3: incomplete streaming",
                                              "S2-0: gpu_ms slower than GL", "S3-0: exact_picking"])

    def test_evidence(self):
        del self.evidence["S1-0"]["frames"]["1"]
        (self.root / "S2-0.csv.60.ids").write_bytes(b"changed")
        self.evidence["S3-0"]["frames"]["119"]["members"] = 0
        self.assertCountEqual(self.issues(), ["S1-0: missing phase", "S2-0: invalid ids at 60",
                                              "S3-0: source snapshot mismatch at 119"])


if __name__ == "__main__":
    unittest.main()
