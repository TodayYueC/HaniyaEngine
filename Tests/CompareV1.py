"""Test two command endpoints against identical immutable v1 fixtures."""
from pathlib import Path
import hashlib
import json
import subprocess
import sys
import tempfile

samples = Path(__file__).resolve().parents[1]/"Samples"
names = ["Harbor","Switchback","Glide","Orchard","Valley"]


def manifest():
    paths = [samples/(n+".json") for n in names]
    paths += [samples/(n+".replay.json") for n in names[1:]]
    paths += [samples/"Switchback.loss.json",samples/"Scripts/Glide.lua"]
    return {p.relative_to(samples).as_posix():hashlib.sha256(
        p.read_bytes().replace(b"\r\n",b"\n")).hexdigest() for p in paths}


def compare(a,b,path):
    if type(a) is not type(b):
        raise ValueError(f"{path}: {type(a)} != {type(b)}")
    if isinstance(a,dict):
        if a.keys()!=b.keys():
            raise ValueError(f"{path}: fields differ {a.keys() ^ b.keys()}")
        for key in sorted(a):
            compare(a[key],b[key],path+"."+key)
    elif isinstance(a,list):
        if len(a)!=len(b):
            raise ValueError(f"{path}: length {len(a)} != {len(b)}")
        for i,pair in enumerate(zip(a,b)):
            compare(*pair,f"{path}[{i}]")
    elif a!=b:
        raise ValueError(f"{path}: {a!r} != {b!r}")


def run(exe,*args):
    p = subprocess.run([exe,*args],check=True,capture_output=True,timeout=30)
    return json.loads(p.stdout)["result"]


def main(ref,candidate):
    frozen = json.loads((samples.parent/"Compatibility/V1/Inputs.json").read_bytes())
    compare(frozen,manifest(),"input")
    for name in names:
        scene = samples/(name+".json")
        for op in ("inspect","world"):
            compare(run(ref,op,scene),run(candidate,op,scene),name+"."+op)
        for suffix in ("replay","loss"):
            tape = samples/f"{name}.{suffix}.json"
            if tape.exists():
                args = ("simulate",scene,tape)
                compare(run(ref,*args),run(candidate,*args),name+"."+suffix)
    with tempfile.TemporaryDirectory() as temp:
        bad = Path(temp)/"bad.json"
        bad.write_text('{"version":1,"revision":0,"entities":[],"unknown":1}',encoding="utf8")
        for exe in (ref,candidate):
            p = subprocess.run([exe,"inspect",bad],capture_output=True,timeout=10)
            if p.returncode!=1 or "unknown" not in json.loads(p.stdout)["error"]:
                raise ValueError(f"{exe}: missing invalid field diagnostic")
    compare(frozen,manifest(),"after")
    try:
        compare({"items":[{"x":1}]},{"items":[{"x":2}]},"test")
    except ValueError as e:
        if "test.items[0].x" in str(e):
            return
    raise RuntimeError("first-difference diagnostic failed")


if __name__=="__main__":
    main(*sys.argv[1:])
