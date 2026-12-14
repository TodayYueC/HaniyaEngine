"""End-to-end install, reproducible ZIP, read-only verification and failure atomicity."""
import copy
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import zipfile


root = Path(__file__).resolve().parents[1]
samples = root / "Samples"
settings = ["--reuse-build","--build-dir",sys.argv[1],"--config",sys.argv[2] or "Release"]
graphics = "--graphics" in sys.argv


def call(*args, ok=True):
    run = subprocess.run([sys.executable,root/"Tools/Export.py",*args],
                         capture_output=True,timeout=90)
    doc = json.loads(run.stdout)
    if doc["ok"] != ok or run.returncode != int(not ok):
        raise RuntimeError((doc,run.stderr))
    return doc["result" if ok else "error"]


with tempfile.TemporaryDirectory(prefix="Export Test ") as folder:
    path = Path(folder)
    first, second = path/"one.zip", path/"two.zip"
    source = samples/"Switchback.json"
    verify = ["--replay",samples/"Switchback.replay.json"] if graphics else ["--package-only"]
    result = call("build",source,first,*settings,*verify)
    assert result["runtime"] == ("smoke and win passed" if graphics else "not run")
    duplicate = call("build",source,second,*settings,"--package-only")
    assert duplicate["sha256"] == result["sha256"]
    call("build",source,first,*settings,"--package-only",ok=False)
    assert call("verify",first)["sha256"] == result["sha256"]
    with zipfile.ZipFile(first) as original:
        assert "Sounds/spark.wav" in original.namelist()
        assert "licenses/lua.txt" in original.namelist()
        assert not any("haniya.exe" in n or n.endswith(".py") for n in original.namelist())
        for omitted in ("licenses/LICENSE","Sounds/clear.wav",None):
            corrupt = path / "invalid.zip"
            with zipfile.ZipFile(corrupt,"w") as modified:
                for item in original.infolist():
                    if item.filename == omitted:
                        continue
                    data = original.read(item)
                    if omitted is None and item.filename == "Sounds/spark.wav":
                        data = data[:-1] + bytes([data[-1]^1])
                    # ZipFile updates header offsets on the supplied ZipInfo.
                    modified.writestr(copy.copy(item),data)
            error = call("verify",corrupt,ok=False)
            assert ("disagree" if omitted else "SHA-256 mismatch") in error, error
    failure = path / "failed.zip"
    if graphics:
        call("build",source,failure,*settings,"--replay",samples/"Switchback.loss.json",ok=False)
        assert not failure.exists()
    missing = path / "missing.json"
    missing.write_bytes(source.read_bytes())
    call("build",missing,failure,*settings,"--package-only",ok=False)
    assert not failure.exists()
    assert not list(path.glob(".haniya-*"))
