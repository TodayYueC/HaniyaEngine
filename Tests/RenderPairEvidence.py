"""Offline checks for RenderPairs.py. Use the same Python environment as RenderReport."""
import json
from pathlib import Path
import sys
import tempfile
import unittest

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "Tools"))
from RenderPairs import attachment_diff


class Evidence(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name)
        ids = np.zeros((540, 960), dtype="<u4")
        ids[5, 17:20] = 1
        for frame in (0, 7, 60, 119):
            for backend in ("gl", "vk", "baseline"):
                prefix = self.root / f"{backend}.csv.{frame}"
                ids.tofile(f"{prefix}.ids")
                np.full_like(ids, 0xff000000).tofile(f"{prefix}.rgba")
                self.write_sources(backend, frame, [[1] * 12])

    def write_sources(self, backend, frame, rows):
        path = self.root / f"{backend}.csv.{frame}.sources.json"
        path.write_text(json.dumps(dict(frame=frame + 6, published=0, sources=rows)), encoding="utf8")

    def test_source_change_without_colour_or_id_change(self):
        self.write_sources("gl", 7, [[1, 9] + [1] * 10])
        result = attachment_diff(self.root, 7, True)
        self.assertEqual(set(result), {0, 7, 60, 119})
        self.assertEqual(result[7]["ids"], 0)
        self.assertEqual(result[7]["rgb"], 0)
        self.assertEqual(result[7]["source_pixels_same_id"], 3)
        first = result[7]["first_pick_mismatch"]
        self.assertEqual((first["x"], first["y"]), (17, 5))
        self.assertEqual(first["gl_source"][0], 9)

    def test_incomplete_or_ambiguous_source(self):
        for rows in ([], [[1] * 12] * 2):
            self.write_sources("gl", 0, rows)
            with self.assertRaisesRegex(ValueError, "source"):
                attachment_diff(self.root, 7, False)

    def test_alpha_only_regression(self):
        with (self.root / "vk.csv.0.rgba").open("r+b") as stream:
            stream.write(bytes(4))
        frame = attachment_diff(self.root, 0, False)[0]
        self.assertEqual((frame["rgb"], frame["alpha"]), (0, 1))
        with self.assertRaisesRegex(ValueError, "baseline"):
            attachment_diff(self.root, 0, True)


if __name__ == "__main__":
    unittest.main()
