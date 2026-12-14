"""Measure simulation only. Excludes startup, scene parsing and GPU work."""
import json
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

with TemporaryDirectory() as folder:
    path = Path(folder) / "bench.json"
    for kind in ("rect", "box"):
        for count in (1000, 10000, 50000):
            entities = [
                dict(id=str(i), kind=kind, position=[i % 100, i // 100, 0],
                     size=[1, 1, 1], velocity=[1, -1, 0], color="#FFFFFF")
                for i in range(count)
            ]
            path.write_text(json.dumps(dict(version=1, revision=0, entities=entities)))
            data = subprocess.check_output([sys.argv[1], "bench", path, "1200"])
            print(json.dumps({"kind": kind, **json.loads(data)["result"]}))
