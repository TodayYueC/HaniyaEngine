"""G04-D3: python Tests/AssetPack.py <assetpack-exe> [<old-assetpack-exe>]."""
import hashlib
import json
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory


valley = Path(__file__).resolve().parents[1] / "Samples/Valley.json"


def run(tool, *args, error=None):
    result = subprocess.run([tool, *args], capture_output=True, timeout=30)
    if error is None:
        assert result.returncode == 0, (args, result.stderr)
    else:
        assert result.returncode == 1 and error in result.stderr, (args, result)
        assert b"Packed " not in result.stdout


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def snapshot(root):
    # Include directories so a failed run cannot leave even an empty staging tree.
    return {p.relative_to(root).as_posix(): None if p.is_dir() else digest(p)
            for p in root.rglob("*")}


def pack(tool, scene, root):
    dest = root / "game"
    manifest = root / "dependencies.json"
    run(tool, scene, dest, manifest)
    assert dest.is_dir()
    edges = json.loads(manifest.read_bytes())
    # Both fixtures have only direct references. Check closure even without a legacy binary.
    expected = {("entities/" + e["id"] + "/model", e["model"])
                for e in json.loads(scene.read_bytes())["entities"] if "model" in e}
    assert len(edges) == len(expected)
    assert {(e["field"], e["to"]) for e in edges} == expected
    assert all(e["from"] == "scene.json" and e["kind"] == "model" for e in edges)
    files = {p: h for p, h in snapshot(dest).items() if h is not None}
    assert files == {name: digest(scene.parent / name) for _, name in expected}
    return edges, files


def failures(tool, root, files):
    dest = root / "install"
    manifest = root / "dependencies.json"
    source = root / "source"
    source.mkdir()
    scene = source / "input.json"
    model = (valley.parent / "Models/fox.glb").read_bytes()
    (source / "short.glb").write_bytes(model[:20])
    (root / "outside.glb").write_bytes(model)
    entity = dict(id="tree", kind="box", position=[0, 0, 0], size=[2, 2, 2], color="#FFFFFF")

    def reject(scene, output=dest, refs=manifest, error=b"Asset pack failed:"):
        before = snapshot(root)
        run(tool, scene, output, refs, error=error)
        assert snapshot(root) == before, (scene, output, refs)

    for fields, error in [(dict(model="missing.glb"), b"missing.glb"),
                          (dict(model="short.glb"), b"short.glb"),
                          (dict(model="../outside.glb"), b"model"),
                          (dict(parent="absent"), b"missing parent")]:
        scene.write_text(json.dumps(dict(version=1, revision=0, entities=[dict(entity, **fields)])))
        reject(scene, error=error)

    # A late manifest error must also undo creation of the entire destination.
    reject(valley, root / "new" / "game", root / "absent" / "refs.json")
    first, *_, last = sorted(files)
    (dest / first).parent.mkdir(parents=True)
    (dest / first).write_bytes(b"old model")
    (dest / "player").write_bytes(b"preserve me")
    manifest.write_bytes(b"old references")
    (dest / last).mkdir()
    reject(valley)
    (dest / last).rmdir()
    reject(valley, refs=source)
    reject(valley, refs=dest / first)
    if sys.platform == "win32":
        # An open handle denies rename of the last output, after assets were published.
        with manifest.open("rb"):
            reject(valley)

    run(tool, valley, dest)
    assert manifest.read_bytes() == b"old references"
    assert (dest / "player").read_bytes() == b"preserve me"
    assert all(digest(dest / name) == value for name, value in files.items())
    run(tool, valley, dest, manifest)
    assert json.loads(manifest.read_bytes())
    assert (dest / "player").read_bytes() == b"preserve me"


if __name__ == "__main__":
    if len(sys.argv) not in (2, 3):
        sys.exit(__doc__)
    tool = Path(sys.argv[1]).resolve()
    with TemporaryDirectory() as folder:
        root = Path(folder)
        empty = root / "empty.json"
        empty.write_text('{"version":1,"revision":0,"entities":[]}')
        def compare(scene):
            result = pack(tool, scene, root / scene.stem)
            if len(sys.argv) == 3:
                assert result == pack(Path(sys.argv[2]).resolve(), scene, root / ("legacy-" + scene.stem))
            return result[1]

        compare(empty)
        failures(tool, root, compare(valley))
